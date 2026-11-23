#!/usr/bin/env python3
"""Lichess bot: accept challenges and play with the Chesstacle engine.

The Lichess Bot API only works for accounts upgraded to bot status. See
docs/lichess.md for the one-time setup. Requires a token with the scopes
`bot:play`, `challenge:read`, `challenge:write`.

Usage:
    .venv/bin/python tools/lichess_bot.py --token <TOKEN> [--engine build/chesstacle]
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import threading
import time
from typing import Optional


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


import chess.pgn
import requests

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
from engine import Engine  # noqa: E402

API = "https://lichess.org"
GAME_LOG = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "games")


class LichessBot:
    def __init__(self, token: str, engine_path: str, engine_opts: dict,
                 movetime_min_ms: int = 100, movetime_max_ms: int = 8000,
                 accept_rated: bool = True, accept_casual: bool = True,
                 max_games: int = 0, challenge_users: Optional[list[str]] = None,
                 verbose: bool = True, api: str = API):
        self.token = token
        self.engine_path = engine_path
        self.engine_opts = engine_opts
        self.movetime_min_ms = movetime_min_ms
        self.movetime_max_ms = movetime_max_ms
        self.accept_rated = accept_rated
        self.accept_casual = accept_casual
        self.max_games = max_games
        self.challenge_users = challenge_users or []
        self.verbose = verbose
        self.api = api.rstrip("/")
        self.session = requests.Session()
        self.session.headers.update({
            "Authorization": f"Bearer {token}",
            "Accept": "application/x-ndjson",
            "User-Agent": "chesstacle-bot/1.0",
        })
        self.username = ""
        self.games_played = 0
        self.games: dict[str, dict] = {}
        self.lock = threading.Lock()
        self.running = True
        os.makedirs(GAME_LOG, exist_ok=True)

    # ---------------------------------------------------------------- helpers
    def log(self, *parts) -> None:
        if self.verbose:
            print(time.strftime("%H:%M:%S"), *parts, flush=True)

    def get_json(self, path: str) -> Optional[dict]:
        try:
            r = self.session.get(self.api + path, timeout=15)
            if r.status_code == 200:
                return r.json()
            self.log("GET", path, "->", r.status_code, r.text[:200])
        except requests.RequestException as exc:
            self.log("GET", path, "failed:", exc)
        return None

    def post(self, path: str, payload=None, params=None) -> Optional[requests.Response]:
        try:
            r = self.session.post(self.api + path, json=payload, params=params, timeout=15)
            if r.status_code >= 400:
                self.log("POST", path, "->", r.status_code, r.text[:200])
            return r
        except requests.RequestException as exc:
            self.log("POST", path, "failed:", exc)
            return None

    def account(self) -> Optional[dict]:
        return self.get_json("/api/account")

    def upgrade_to_bot(self) -> bool:
        r = self.post("/api/bot/account/upgrade")
        return bool(r and r.status_code == 200)

    # ---------------------------------------------------------------- events
    def stream_events(self) -> None:
        self.log("listening for events…")
        while self.running:
            try:
                with self.session.get(self.api + "/api/stream/event", stream=True,
                                      timeout=90) as resp:
                    if resp.status_code != 200:
                        self.log("event stream status", resp.status_code, resp.text[:200])
                        time.sleep(5)
                        continue
                    for raw in resp.iter_lines(decode_unicode=True):
                        if not self.running:
                            return
                        if not raw:
                            continue
                        try:
                            event = json.loads(raw)
                        except json.JSONDecodeError:
                            continue
                        self.handle_event(event)
            except requests.RequestException as exc:
                self.log("event stream dropped:", exc)
                time.sleep(3)

    def handle_event(self, event: dict) -> None:
        kind = event.get("type")
        if kind == "challenge":
            self.handle_challenge(event["challenge"])
        elif kind == "gameStart":
            game_id = event["game"]["id"]
            self.log("game start", game_id)
            t = threading.Thread(target=self.play_game, args=(game_id,), daemon=True)
            t.start()
        elif kind == "gameFinish":
            self.log("game finished", event["game"]["id"])
        elif kind == "challengeDeclined":
            self.log("challenge declined", event.get("challenge", {}).get("id"))

    def handle_challenge(self, ch: dict) -> None:
        cid = ch["id"]
        challenger = ch.get("challenger", {}).get("name", "?")
        speed = ch.get("speed", "?")
        rated = ch.get("rated", False)
        variant = ch.get("variant", {}).get("key", "standard")
        time_control = ch.get("timeControl", {})
        limit = time_control.get("limit", 0) or 0
        increment = time_control.get("increment", 0) or 0

        ok = True
        reason = ""
        if variant != "standard":
            ok, reason = False, "variant"
        elif rated and not self.accept_rated:
            ok, reason = False, "rated"
        elif not rated and not self.accept_casual:
            ok, reason = False, "casual"
        elif limit and limit < 10:
            ok, reason = False, "ultra-fast"
        elif self.max_games and self.games_played >= self.max_games:
            ok, reason = False, "limit reached"

        if ok:
            r = self.post(f"/api/challenge/{cid}/accept")
            if r is not None and r.status_code in (200, 201):
                self.log(f"accepted {speed} challenge from {challenger} "
                         f"({limit}+{increment}, rated={rated})")
                return
            self.log("accept failed for", cid)
        else:
            self.post(f"/api/challenge/{cid}/decline", payload={"reason": "generic"})
            self.log(f"declined challenge from {challenger}: {reason}")

    # ---------------------------------------------------------------- play
    def play_game(self, game_id: str) -> None:
        board = chess.Board()
        my_color: Optional[chess.Color] = None
        engine = Engine(self.engine_path, name="chesstacle")
        try:
            engine.start()
            for k, v in self.engine_opts.items():
                engine.setoption(k, v)
            engine.new_game()

            with self.session.get(self.api + f"/api/bot/game/stream/{game_id}", stream=True,
                                  timeout=90) as resp:
                if resp.status_code != 200:
                    self.log("game stream status", resp.status_code)
                    return
                for raw in resp.iter_lines(decode_unicode=True):
                    if not raw or not self.running:
                        continue
                    try:
                        data = json.loads(raw)
                    except json.JSONDecodeError:
                        continue
                    kind = data.get("type")
                    if kind == "gameFull":
                        my_color = chess.WHITE if data["white"]["id"] == self.username else chess.BLACK
                        self.log(f"game {game_id}: playing {'white' if my_color else 'black'}"
                                 f" vs {'black' if my_color else 'white'}"
                                 f" ({data.get('speed')})")
                        state = data.get("state", {})
                        if not self.game_ready(board, state, my_color, game_id):
                            break
                        if self.maybe_move(engine, board, state, my_color, game_id):
                            continue
                    elif kind == "gameState":
                        if not self.game_ready(board, data, my_color, game_id):
                            break
                        if self.maybe_move(engine, board, data, my_color, game_id):
                            continue
        except requests.RequestException as exc:
            self.log("game stream error:", exc)
        finally:
            engine.stop()
            with self.lock:
                self.games_played += 1
            self.log(f"game {game_id} over (played={self.games_played})")

    def game_ready(self, board: chess.Board, state: dict, my_color, game_id) -> bool:
        """Apply stream moves to the board. Returns False when the game is over."""
        status = state.get("status", "started")
        moves = state.get("moves", "")
        mvlist = moves.split() if moves else []
        # Rebuild from scratch to stay in sync with the server.
        board.reset()
        for uci in mvlist:
            try:
                board.push_uci(uci)
            except ValueError:
                self.log("bad move from server:", uci)
                return False
        if status != "started":
            self.save_game(game_id, board, state)
            self.log(f"game {game_id} finished: {status} moves={board.ply()} "
                     f"black={state.get('btime')} white={state.get('wtime')}")
            return False
        return True

    def maybe_move(self, engine: "Engine", board: chess.Board, state: dict,
                   my_color, game_id) -> bool:
        if board.turn != my_color:
            return False
        wtime = state.get("wtime")
        btime = state.get("btime")
        if not wtime or not btime:
            # Correspondence / clockless game: use a fixed per-move budget.
            return self._request_move(engine, board, game_id, self.movetime_min_ms * 10,
                                      my_color)

        winc = state.get("winc") or 0
        binc = state.get("binc") or 0
        # Leave a margin for HTTP round-trips and process scheduling; the
        # engine manages its own clock from what is left.
        margin = 200
        if my_color == chess.WHITE:
            wtime = max(50, wtime - margin)
        else:
            btime = max(50, btime - margin)

        eng_clock = wtime if my_color == chess.WHITE else btime
        engine.position([m.uci() for m in board.move_stack])
        engine.go(wtime=wtime, btime=btime, winc=winc, binc=binc)

        # Wait as long as the clock allows minus a safety margin.  An earlier
        # version gave up after a fixed budget and then submitted nothing at
        # all, which stalled the game and silently burned our clock.
        wait_s = max(0.2, eng_clock / 1000.0 - 0.3)
        bm = engine.wait_bestmove(timeout=wait_s)
        if bm is None:
            # Out of patience, not out of time: ask for the best move so far.
            self.log(f"{game_id}: engine slow, sending stop")
            bm = engine.stop_search()
        if bm is None:
            # Last resort: any legal move beats losing on time.
            bm = next(iter(board.legal_moves)).uci()
            self.log(f"{game_id}: FALLBACK move {bm}")
        return self._submit_move(engine, board, game_id, bm, my_color)

    def _request_move(self, eng: "Engine", board: chess.Board, game_id: str,
                      movetime: int, my_color) -> bool:
        # No ucinewgame per move: keep the transposition table warm for the
        # whole game (it is cleared once at game start in play_game()).
        eng.position([m.uci() for m in board.move_stack])
        eng.go(movetime=movetime)
        bm = eng.wait_bestmove(timeout=movetime / 1000 + 20)
        return self._submit_move(eng, board, game_id, bm, my_color, movetime)

    def _submit_move(self, eng: "Engine", board: chess.Board, game_id: str,
                     bm, my_color, movetime: Optional[int] = None) -> bool:
        if not bm or bm in ("0000", "(none)"):
            self.log("engine gave no move in", game_id)
            return False
        try:
            move = chess.Move.from_uci(bm)
        except ValueError:
            self.log("engine produced invalid move:", bm)
            return False
        if move not in board.legal_moves:
            self.log("engine produced illegal move:", bm, "in", board.fen())
            return False
        r = self.post(f"/api/bot/game/{game_id}/move/{bm}")
        if r is None or r.status_code >= 300:
            self.log("move rejected", bm, r.status_code if r else "-")
            return False
        timing = f"  ({movetime} ms)" if movetime else ""
        self.log(f"{game_id}: {board.fullmove_number}{'.' if my_color else '...'} {bm}"
                 f"{timing}")
        return True

    def save_game(self, game_id: str, board: chess.Board, state: dict) -> None:
        """Fetch the authoritative PGN from Lichess; fall back to the local board."""
        path = os.path.join(GAME_LOG, f"{game_id}.pgn")
        try:
            r = requests.get(f"{self.api}/game/export/{game_id}",
                             headers={"Authorization": f"Bearer {self.token}",
                                      "Accept": "application/x-chess-pgn",
                                      "User-Agent": "chesstacle-bot/1.0"},
                             timeout=20)
            if r.status_code == 200 and r.text.strip().startswith("[Event"):
                with open(path, "w") as fh:
                    fh.write(r.text if r.text.endswith("\n") else r.text + "\n")
                self.log("saved", path)
                return
            self.log("PGN export returned", r.status_code)
        except requests.RequestException as exc:
            self.log("PGN export failed:", exc)
        try:
            pgn = chess.pgn.Game.from_board(board)
            pgn.headers["Event"] = "Lichess bot game"
            pgn.headers["Site"] = f"https://lichess.org/{game_id}"
            pgn.headers["Result"] = board.result(claim_draw=True)
            with open(path, "w") as fh:
                fh.write(str(pgn) + "\n")
            self.log("saved local PGN", path)
        except Exception as exc:  # pragma: no cover
            self.log("could not save pgn:", exc)

    # ---------------------------------------------------------------- main
    def run(self) -> int:
        acc = self.account()
        if not acc:
            self.log("no account for this token")
            return 2
        self.username = acc.get("username", "")
        self.log(f"logged in as {self.username} (title={acc.get('title') or '-'})")
        for user in self.challenge_users:
            r = self.post("/api/challenge/" + user, payload={
                "rated": False, "clock.limit": 180, "clock.increment": 2,
                "color": "random", "variant": "standard",
            })
            self.log("challenge", user, "->", r.status_code if r else "-")
        self.stream_events()
        return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--token", default=os.environ.get("LICHESS_TOKEN", ""))
    ap.add_argument("--engine", default="build/chesstacle")
    ap.add_argument("--option", action="append", default=[], help="UCI KEY=VALUE")
    ap.add_argument("--threads", type=int, default=0,
                    help="search threads (0 = pick automatically)")
    ap.add_argument("--accept-rated", action="store_true", default=True)
    ap.add_argument("--no-casual", action="store_true")
    ap.add_argument("--max-games", type=int, default=0)
    ap.add_argument("--challenge", action="append", default=[])
    ap.add_argument("--upgrade", action="store_true", help="upgrade this account to bot")
    ap.add_argument("--bot-account", default="")
    args = ap.parse_args()
    if not args.token:
        print("token required (--token or LICHESS_TOKEN)", file=sys.stderr)
        return 2
    opts = {}
    for item in args.option:
        if "=" in item:
            k, v = item.split("=", 1)
            opts[k] = v
    if args.threads > 0:
        opts["Threads"] = str(args.threads)
    bot = LichessBot(args.token, args.engine, opts,
                     accept_rated=args.accept_rated,
                     accept_casual=not args.no_casual,
                     max_games=args.max_games,
                     challenge_users=args.challenge)
    if args.upgrade:
        print("upgrade:", bot.upgrade_to_bot())
    return bot.run()


if __name__ == "__main__":
    raise SystemExit(main())
