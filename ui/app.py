#!/usr/bin/env python3
"""Interactive terminal chess UI (pseudo-graphics + optional Sixel board)."""
from __future__ import annotations

import argparse
import os
import queue
import select
import threading
import shutil
import signal
import sys
import termios
import time
import tty


def _ensure_project_python() -> None:
    """Re-exec under .venv when this interpreter lacks the project dependencies.

    The machine's `python3` does not have python-chess installed; the project
    keeps its dependencies in .venv. Running `python3 ui/app.py` therefore
    silently re-launches itself with the virtualenv interpreter.
    """
    import os as _os
    import sys as _sys
    root = _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__)))
    venv_py = _os.path.join(root, ".venv", "bin", "python")
    venv_dir = _os.path.join(root, ".venv")
    in_venv = _os.path.realpath(_sys.prefix) == _os.path.realpath(venv_dir)
    if _os.path.exists(venv_py) and not in_venv:
        _os.execv(venv_py, [venv_py, _os.path.abspath(__file__), *_sys.argv[1:]])
    _sys.exit(
        "python-chess is not installed for this interpreter.\n"
        "Run ./run.sh instead, or create the environment:\n"
        "  python3 -m venv .venv && .venv/bin/pip install -r requirements.txt"
    )

try:
    import chess
except ModuleNotFoundError:
    _ensure_project_python()



sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import keymap  # noqa: E402
import render  # noqa: E402
from engine import Engine  # noqa: E402

RESET = "\x1b[0m"
BOLD = "\x1b[1m"
DIM = "\x1b[2m"
INV = "\x1b[7m"
CLEAR = "\x1b[2J\x1b[H"
HIDE_CURSOR = "\x1b[?25l"
SHOW_CURSOR = "\x1b[?25h"

W = (245, 245, 245)
G = (140, 200, 130)
Y = (230, 200, 90)
R = (220, 110, 110)
B = (120, 170, 230)

KEY_UP = keymap.KEY_UP
KEY_DOWN = keymap.KEY_DOWN
KEY_RIGHT = keymap.KEY_RIGHT
KEY_LEFT = keymap.KEY_LEFT


def c(rgb, text):
    if isinstance(rgb, str):
        return f"{rgb}{text}{RESET}"
    return f"\x1b[38;2;{rgb[0]};{rgb[1]};{rgb[2]}m{text}{RESET}"


class App:
    def __init__(self, args):
        self.args = args
        self.engine_path = args.engine
        self.board = chess.Board()
        self.moves: list[str] = []
        self.san_moves: list[str] = []
        self.last_move: chess.Move | None = None
        self.cursor = chess.E2
        self.selected: int | None = None
        self.flipped = False
        self.sixel = (not args.no_sixel) and render.sixel_supported()
        self.message = ""
        self.demo = args.demo
        self.delay = args.delay
        self.engine_side = chess.BLACK if args.human_color == "white" else chess.WHITE
        self.human_color = chess.WHITE if args.human_color == "white" else chess.BLACK
        self.engine: Engine | None = None
        self.opponent: Engine | None = None
        self.thinking = False
        self.thinking_started = 0.0
        self.last_info_draw = 0.0
        self.dirty = True
        self.running = True
        self.depth = args.depth
        self.movetime = args.movetime
        self.show_help = False
        self.keylog = os.environ.get("CHESS_KEYLOG", "")
        self.keys = keymap.KeyParser()
        self._keyqueue: "queue.Queue[str]" = queue.Queue()
        self.board_px = args.board_px
        self.auto_play_at = 0.0
        self.game_result = ""
        self.engine_scores: list[tuple[int, float]] = []

    # ---------------------------------------------------------------- setup
    def start(self):
        threads = self.args.threads
        if threads <= 0:
            # Measured: our Lazy SMP does not beat a single thread at the time
            # controls this UI uses, so 1 is the honest default. Pass
            # --threads N to experiment.
            threads = 1
        self.threads = threads
        self.engine = Engine(self.engine_path,
                             options={"Book": "true" if self.args.book else "false",
                                      "Threads": str(threads)})
        try:
            self.engine.start()
        except Exception as exc:  # pragma: no cover
            print(f"failed to start engine {self.engine_path}: {exc}")
            raise SystemExit(1)

        if self.demo == "sf":
            self.opponent = Engine(self.args.stockfish, options={"UCI_LimitStrength": "true",
                                                                 "UCI_Elo": str(self.args.sf_elo),
                                                                 "Threads": "1"})
            self.opponent.start()
            self.opponent.setoption("Threads", "1")
            self.opponent.new_game()
        self.engine.new_game()
        self.new_game()

    def new_game(self):
        if self.engine:
            self.engine.new_game()
        if self.opponent:
            self.opponent.new_game()
        self.board = chess.Board()
        self.moves = []
        self.san_moves = []
        self.last_move = None
        self.cursor = chess.E2
        self.selected = None
        self.game_result = ""
        self.engine_scores = []
        self.message = "New game"
        self.dirty = True
        self.thinking = False
        self.auto_play_at = time.time() + 0.3

    # ---------------------------------------------------------------- moving
    def push(self, move: chess.Move) -> None:
        san = self.board.san(move)
        self.board.push(move)
        self.moves.append(move.uci())
        self.san_moves.append(san)
        self.last_move = move
        self.selected = None
        self.dirty = True
        self.check_game_end()

    def check_game_end(self):
        if self.board.is_checkmate():
            self.game_result = "Checkmate — " + ("Black" if self.board.turn == chess.WHITE else "White") + " wins"
        elif self.board.is_stalemate():
            self.game_result = "Stalemate"
        elif self.board.is_insufficient_material():
            self.game_result = "Draw — insufficient material"
        elif self.board.is_seventyfive_moves():
            self.game_result = "Draw — 75-move rule"
        elif self.board.is_fivefold_repetition():
            self.game_result = "Draw — fivefold repetition"
        elif self.board.can_claim_threefold_repetition():
            self.game_result = "Draw available — threefold repetition"
        if self.game_result:
            self.message = self.game_result

    def engine_turn(self) -> bool:
        if self.game_result:
            return False
        if self.demo == "eve":
            return True
        if self.demo == "sf":
            return True
        return self.board.turn == self.engine_side

    def which_engine(self) -> Engine:
        if self.demo == "eve":
            return self.engine
        if self.demo == "sf":
            return self.engine if self.board.turn == self.engine_side else self.opponent
        return self.engine

    def start_engine_search(self):
        eng = self.which_engine()
        # Deliberately no ucinewgame here: the transposition table carries over
        # between moves of the same game, which is worth real strength.  It is
        # cleared in new_game()/toggle_demo() instead.
        eng.position(self.moves)
        if self.movetime:
            eng.go(movetime=self.movetime)
        else:
            eng.go(depth=self.depth)
        self.thinking = True
        self.thinking_started = time.time()
        self.dirty = True

    def poll_engine(self):
        if not self.thinking:
            return
        eng = self.which_engine()
        bm = eng.wait_bestmove(timeout=0)
        if bm is None:
            if time.time() - self.thinking_started > 120:
                self.thinking = False
                self.message = "engine timeout"
                eng.stop_search()
            return
        self.thinking = False
        if bm in ("0000", "(none)", None) or not bm:
            self.message = "engine returned no move"
            return
        try:
            move = chess.Move.from_uci(bm)
        except ValueError:
            self.message = f"engine illegal move {bm}"
            return
        if move not in self.board.legal_moves:
            self.message = f"engine illegal move {bm}"
            return
        info = eng.info
        score = info.score_cp / 100 if info.score_cp is not None else None
        if self.board.turn == chess.WHITE and score is not None:
            self.engine_scores.append((len(self.moves), score))
        self.push(move)
        self.message = f"engine: {bm}  d{info.depth} {info.score_text}"
        self.auto_play_at = time.time() + self.delay

    # ---------------------------------------------------------------- input
    def _input_loop(self) -> None:
        """Read stdin in its own thread and queue complete keys.

        Keeping this off the drawing thread matters: if the main loop is busy
        rendering, an escape sequence that arrives in pieces would see its
        grace period expire before the follow-up bytes are read.
        """
        while self.running:
            try:
                r, _, _ = select.select([sys.stdin], [], [], 0.02)
            except (OSError, ValueError):
                return
            now = time.monotonic()
            if r:
                try:
                    data = os.read(sys.stdin.fileno(), 64)
                except OSError:
                    return
                if not data:
                    return
                if self.keylog:
                    with open(self.keylog, "a") as fh:
                        fh.write(repr(data) + "\n")
                self.keys.feed(data, now)
            while True:
                key = self.keys.next_key(time.monotonic())
                if key is None:
                    break
                if self.keylog:
                    with open(self.keylog, "a") as fh:
                        fh.write(f"KEY {key!r}\n")
                self._keyqueue.put(key)

    def read_key(self, timeout: float = 0.05):
        """Return the next queued key, or None."""
        try:
            return self._keyqueue.get(timeout=timeout)
        except queue.Empty:
            return None

    def handle_key(self, key: str):
        if not key:
            return
        if key in (KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT):
            df = {KEY_UP: 0, KEY_DOWN: 0, KEY_LEFT: -1, KEY_RIGHT: 1}[key]
            dr = {KEY_UP: 1, KEY_DOWN: -1, KEY_LEFT: 0, KEY_RIGHT: 0}[key]
            if self.flipped:
                df, dr = -df, -dr
            f = min(7, max(0, chess.square_file(self.cursor) + df))
            r = min(7, max(0, chess.square_rank(self.cursor) + dr))
            self.cursor = chess.square(f, r)
            self.dirty = True
            return
        if key in ("\r", "\n"):
            self.click_square(self.cursor)
            return
        if key == " ":
            self.click_square(self.cursor)
            return
        if key in ("q", "\x03", "\x04"):
            self.running = False
            return
        if key == "n":
            self.new_game()
            return
        if key == "u":
            self.undo()
            return
        if key == "f":
            self.flipped = not self.flipped
            self.dirty = True
            return
        if key == "t":
            self.sixel = not self.sixel
            self.dirty = True
            return
        if key == "d":
            self.toggle_demo()
            return
        if key == "h" or key == "?":
            self.show_help = not self.show_help
            self.dirty = True
            return
        if key == "a":
            self.depth = min(30, self.depth + 1)
            self.message = f"depth {self.depth}"
            self.dirty = True
            return
        if key == "z":
            self.depth = max(1, self.depth - 1)
            self.message = f"depth {self.depth}"
            self.dirty = True
            return
        if key.isalpha():
            self.message = f"unknown key {key!r} (h for help)"

    def click_square(self, sq: int):
        if self.game_result:
            return
        if self.selected is None:
            piece = self.board.piece_at(sq)
            if piece and piece.color == self.board.turn:
                if self.demo in ("eve", "sf"):
                    self.message = "demo mode — press d to take over"
                    return
                self.selected = sq
                self.dirty = True
            return
        move = chess.Move(self.selected, sq)
        promo_needed = any(
            m.from_square == self.selected and m.to_square == sq and m.promotion
            for m in self.board.legal_moves
        )
        if promo_needed:
            move = chess.Move(self.selected, sq, chess.QUEEN)
        if move in self.board.legal_moves:
            self.push(move)
            self.selected = None
            self.auto_play_at = time.time() + 0.15
        else:
            piece = self.board.piece_at(sq)
            if piece and piece.color == self.board.turn:
                self.selected = sq
            else:
                self.selected = None
                self.message = "illegal move"
            self.dirty = True

    def undo(self):
        if self.thinking:
            return
        for _ in range(2 if self.demo == "pve" else 1):
            if self.board.move_stack:
                self.board.pop()
                self.moves.pop()
                self.san_moves.pop()
        self.last_move = self.board.peek() if self.board.move_stack else None
        self.game_result = ""
        self.selected = None
        self.dirty = True
        self.message = "undo"

    def toggle_demo(self):
        if self.demo == "pve":
            self.demo = "eve"
        elif self.demo == "eve":
            self.demo = "pve"
        else:
            self.demo = "pve"
        self.message = f"mode: {self.demo}"
        self.dirty = True
        self.auto_play_at = time.time() + 0.2
        if self.engine:
            self.engine.new_game()
        if self.opponent:
            self.opponent.new_game()

    # ---------------------------------------------------------------- drawing
    def eval_bar(self, width: int = 18) -> list[str]:
        score = None
        if self.engine and self.engine.info.score_cp is not None and self.thinking:
            score = self.engine.info.score_cp / 100
        elif self.engine_scores:
            score = self.engine_scores[-1][1]
        if self.engine and self.engine.info.mate is not None:
            score = 20.0 if self.engine.info.mate > 0 else -20.0
        lines = []
        if score is None:
            return ["eval --" ]
        score = max(-8.0, min(8.0, score))
        frac = (score + 8) / 16
        filled = int(round(frac * width))
        bar = "\u2588" * filled + "\u2591" * (width - filled)
        col = W if abs(score) < 0.4 else (G if score > 0 else R)
        lines.append(c(col, bar))
        lines.append(f"{score:+.2f}")
        return lines

    def panel_lines(self, height: int) -> list[str]:
        eng_info = self.engine.info if self.engine else None
        out: list[str] = []
        out.append(c(Y, BOLD + "Chesstacle"))
        mode = {"pve": "you vs engine", "eve": "engine vs engine", "sf": "engine vs Stockfish"}[self.demo]
        out.append(c(W, mode))
        out.append("")
        side = "White" if self.board.turn == chess.WHITE else "Black"
        out.append(f"turn: {c(W if self.board.turn == chess.WHITE else B, side)}")
        out.append(f"move: {len(self.board.move_stack) // 2 + 1}  thr {self.threads}")
        if self.board.is_check():
            out.append(c(R, "CHECK"))
        out.append("")
        out.append(c(W, "eval"))
        out.extend(self.eval_bar())
        out.append("")
        if eng_info and self.thinking:
            out.append(f"depth {eng_info.depth}/{eng_info.seldepth}")
            out.append(f"score {eng_info.score_text}")
            out.append(f"nps   {eng_info.nps / 1e6:.2f}M")
            out.append("pv")
            pv = eng_info.pv[:6]
            out.append("  " + " ".join(pv) if pv else "  ...")
        elif eng_info and eng_info.depth:
            out.append(f"last d{eng_info.depth} {eng_info.score_text}")
        out.append("")
        out.append(c(W, "moves"))
        start = max(0, len(self.san_moves) // 2 - 5)
        for i in range(start * 2, min(len(self.san_moves), start * 2 + 16), 2):
            w = self.san_moves[i]
            b = self.san_moves[i + 1] if i + 1 < len(self.san_moves) else ""
            out.append(f"{i // 2 + 1:2d}. {w:<7s}{b}")
        out.append("")
        if self.message:
            out.append(c(DIM, self.message[:40]))
        return out

    def draw(self):
        h, w = shutil.get_terminal_size((100, 34))
        lines: list[str] = [HIDE_CURSOR]
        if self.sixel:
            try:
                cell_w, cell_h = render._terminal_cell_pixels()
                cell_w = min(max(cell_w, 6), 20)
                panel_cols = 36
                if self.board_px:
                    size = self.board_px
                elif w >= 150:
                    size = 800
                elif w >= 110:
                    size = 640
                elif w >= 80:
                    size = 480
                else:
                    size = 320
                size = (size // 8) * 8
                img = render.render_board_image(
                    self.board, size, self.last_move, self.flipped, self.selected,
                    cursor=None if self.demo in ("eve", "sf") else self.cursor,
                )
                data = render.image_to_sixel(img)
                panel = self.panel_lines(h)
                f = sys.stdout
                f.write(CLEAR)
                for i, line in enumerate(panel[: max(6, h - 4)]):
                    f.write(f"\x1b[{i + 1};1H{line}\x1b[K")
                hint_row = min(h - 1, max(9, len(panel)) + 1)
                f.write(f"\x1b[{hint_row};1H" + c(DIM, "arrows move \u00b7 enter/space select \u00b7 n new \u00b7 u undo \u00b7 d demo \u00b7 f flip \u00b7 t sixel \u00b7 a/z depth \u00b7 q quit") + "\x1b[K")
                if self.show_help:
                    f.write(f"\x1b[{min(h, hint_row + 1)};1H" + c(DIM, "Sixel board on: t toggles the text board.") + "\x1b[K")
                f.write(f"\x1b[1;{panel_cols + 1}H")
                f.flush()
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
                f.write(f"\x1b[{h};1H")
                f.flush()
                return
            except Exception as exc:
                self.sixel = False
                self.message = f"sixel failed: {exc}"
        board_lines = render.render_text_board(
            self.board, self.cursor, self.selected, self.last_move, self.flipped,
            show_coords=True,
        )
        panel = self.panel_lines(h)
        out = [CLEAR]
        row = 0
        for i, bl in enumerate(board_lines):
            out.append(f"\x1b[{i + 1};1H{bl}")
        start_row = 0
        for i, pl in enumerate(panel[: max(len(board_lines), h) - 2]):
            out.append(f"\x1b[{start_row + i + 1};28H{pl}\x1b[K")
        out.append(f"\x1b[{len(board_lines) + 1};1H" + c(DIM, "arrows · enter select · n new · u undo · d demo · f flip · t sixel · a/z depth · q quit") + "\x1b[K")
        sys.stdout.write("".join(out))
        sys.stdout.flush()

    # ---------------------------------------------------------------- loop
    def run(self):
        old = termios.tcgetattr(sys.stdin.fileno())
        reader = None
        try:
            tty.setcbreak(sys.stdin.fileno())
            reader = threading.Thread(target=self._input_loop, daemon=True)
            reader.start()
            sys.stdout.write(CLEAR + HIDE_CURSOR)
            sys.stdout.flush()
            while self.running:
                key = self.read_key(0.03)
                if key:
                    self.handle_key(key)
                    if not self.running:
                        break
                if not self.thinking and not self.game_result and self.engine_turn():
                    if time.time() >= self.auto_play_at:
                        self.start_engine_search()
                self.poll_engine()
                now = time.time()
                if self.dirty or (self.thinking and now - self.last_info_draw > 0.25):
                    self.draw()
                    self.last_info_draw = now
                    self.dirty = False
        finally:
            self.running = False
            if reader is not None:
                reader.join(timeout=0.5)
            termios.tcsetattr(sys.stdin.fileno(), termios.TCSADRAIN, old)
            sys.stdout.write(SHOW_CURSOR + RESET + "\x1b[2J\x1b[H")
            sys.stdout.flush()
            if self.engine:
                self.engine.stop()
            if self.opponent:
                self.opponent.stop()


def main() -> int:
    ap = argparse.ArgumentParser(description="Chesstacle terminal UI")
    ap.add_argument("--engine", default="build/chesstacle")
    ap.add_argument("--demo", choices=["pve", "eve", "sf"], default="pve")
    ap.add_argument("--human-color", choices=["white", "black"], default="white")
    ap.add_argument("--depth", type=int, default=8)
    ap.add_argument("--movetime", type=int, default=0)
    ap.add_argument("--delay", type=float, default=0.7)
    ap.add_argument("--no-sixel", action="store_true")
    ap.add_argument("--board-px", type=int, default=0, help="force Sixel board size in pixels")
    ap.add_argument("--threads", type=int, default=0,
                    help="search threads (0 = pick automatically, 1 = single)")
    ap.add_argument("--book", action="store_true", default=True)
    ap.add_argument("--stockfish", default="/usr/games/stockfish")
    ap.add_argument("--sf-elo", type=int, default=1800)
    ap.add_argument("--play", default="", help="comma separated SAN moves to preload (demo)")
    args = ap.parse_args()
    if args.movetime == 0:
        args.movetime = None

    app = App(args)
    app.start()
    if args.play:
        for san in args.play.split(","):
            try:
                app.push(app.board.parse_san(san))
            except Exception:
                break
    app.run()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
