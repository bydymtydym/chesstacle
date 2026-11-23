#!/usr/bin/env python3
"""Time-management gate: our engine must never flag in a real clock game.

Plays two games (once as White, once as Black) against Stockfish at a short
time control and tracks our own clock from wall-clock measurements. Also
checks that a "panic" position with 150 ms left still produces a legal move.
"""
from __future__ import annotations

import os
import sys
import time


def _ensure_project_python() -> None:
    """Re-exec under .venv when this interpreter lacks the project dependencies."""
    import os as _os
    import sys as _sys
    root = _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__)))
    venv_py = _os.path.join(root, ".venv", "bin", "python")
    in_venv = _os.path.realpath(_sys.prefix) == _os.path.realpath(_os.path.join(root, ".venv"))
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



sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
from engine import Engine  # noqa: E402

START_MS = 3000
INC_MS = 50
MAX_PLIES = 160
SF_MOVETIME = 40


def play_game(our_color: chess.Color, game_no: int) -> dict:
    ours = Engine("build/chesstacle", options={"Book": "false", "Hash": "128"})
    sf = Engine("/usr/games/stockfish",
                options={"UCI_LimitStrength": "true", "UCI_Elo": "2000"})
    ours.start()
    sf.start()
    board = chess.Board()
    moves: list[str] = []
    clock_ms = {chess.WHITE: START_MS, chess.BLACK: START_MS}
    worst_move_ms = 0
    min_clock = START_MS
    forfeit = False
    illegal = False
    last_result = "*"

    try:
        ours.new_game()
        sf.new_game()
        while not board.is_game_over(claim_draw=True) and board.ply() < MAX_PLIES:
            if board.turn == our_color:
                # Tell the engine 200 ms less than we really have: that models
                # the network/scheduling overhead a bot always pays.
                my_ms = max(50, clock_ms[our_color] - 200)
                wtime = my_ms if our_color == chess.WHITE else 600_000
                btime = my_ms if our_color == chess.BLACK else 600_000
                t0 = time.monotonic()
                ours.position(moves)
                ours.go(wtime=wtime, btime=btime, winc=INC_MS, binc=INC_MS)
                bm = ours.wait_bestmove(timeout=5.0)
                elapsed_ms = int((time.monotonic() - t0) * 1000)
                worst_move_ms = max(worst_move_ms, elapsed_ms)
                if not bm or bm in ("0000", "(none)"):
                    illegal = True
                    break
                try:
                    move = chess.Move.from_uci(bm)
                except ValueError:
                    illegal = True
                    break
                if move not in board.legal_moves:
                    illegal = True
                    break
                clock_ms[our_color] -= elapsed_ms
                clock_ms[our_color] += INC_MS
                min_clock = min(min_clock, clock_ms[our_color])
                if clock_ms[our_color] <= 0:
                    forfeit = True
                    break
            else:
                sf.position(moves)
                sf.go(movetime=SF_MOVETIME)
                bm = sf.wait_bestmove(timeout=5.0)
                if not bm or bm in ("0000", "(none)"):
                    break
                try:
                    move = chess.Move.from_uci(bm)
                except ValueError:
                    break
                if move not in board.legal_moves:
                    break
            board.push(move)
            moves.append(move.uci())
        last_result = board.result(claim_draw=True)
    finally:
        ours.stop()
        sf.stop()

    return {
        "game": game_no,
        "our_color": "white" if our_color == chess.WHITE else "black",
        "plies": board.ply(),
        "result": last_result,
        "forfeit": forfeit,
        "illegal": illegal,
        "min_clock_ms": min_clock,
        "worst_move_ms": worst_move_ms,
    }


def panic_check() -> dict:
    """With 150 ms on the clock the engine still has to answer quickly."""
    eng = Engine("build/chesstacle", options={"Book": "false", "Hash": "64"})
    eng.start()
    try:
        eng.new_game()
        eng.position(["e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5a4", "g8f6"])
        t0 = time.monotonic()
        eng.go(wtime=150, btime=150, winc=0, binc=0)
        bm = eng.wait_bestmove(timeout=3.0)
        elapsed_ms = int((time.monotonic() - t0) * 1000)
        legal = False
        if bm and bm not in ("0000", "(none)"):
            try:
                legal = chess.Move.from_uci(bm) in chess.Board(
                    "r1bqkb1r/1ppp1ppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 5"
                ).legal_moves
            except ValueError:
                legal = False
        return {"bestmove": bm, "elapsed_ms": elapsed_ms, "legal": legal}
    finally:
        eng.stop()


def main() -> int:
    if not os.path.exists("build/chesstacle"):
        print("build/chesstacle missing")
        return 2
    if not os.path.exists("/usr/games/stockfish"):
        print("stockfish missing")
        return 2

    games = [play_game(chess.WHITE, 1), play_game(chess.BLACK, 2)]
    for g in games:
        print(f"game {g['game']} ({g['our_color']}): {g['plies']} plies, result {g['result']}, "
              f"min clock {g['min_clock_ms']} ms, worst move {g['worst_move_ms']} ms, "
              f"forfeit={g['forfeit']} illegal={g['illegal']}")
    p = panic_check()
    print(f"panic check: bestmove={p['bestmove']} in {p['elapsed_ms']} ms, legal={p['legal']}")

    ok = (all(not g["forfeit"] and not g["illegal"] for g in games)
          and all(g["plies"] > 10 for g in games)
          and p["legal"] and p["elapsed_ms"] < 1500)
    print("\nTIME CONTROL TEST:", "PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
