#!/usr/bin/env python3
"""Measure what keeping the transposition table across moves is worth.

Two engine processes search the same sequence of game positions at a fixed
depth. One sends `ucinewgame` before every move (a cold hash), the other keeps
the table warm for the whole game, which is what the UI and the Lichess bot do.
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


import chess.polyglot

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
from engine import Engine  # noqa: E402

DEPTH = 10
PLIES = 24


def opening_positions(n: int) -> list[list[str]]:
    reader = chess.polyglot.open_reader("book/gm2001.bin")
    board = chess.Board()
    out = [[]]
    for _ in range(n):
        entries = list(reader.find_all(board))
        if not entries:
            break
        entry = max(entries, key=lambda e: e.weight)
        board.push(entry.move)
        out.append([m.uci() for m in board.move_stack])
    reader.close()
    return out


def search(engine: Engine, moves: list[str], cold: bool) -> tuple[int, int, str | None]:
    if cold:
        engine.new_game()
    engine.position(moves)
    t0 = time.monotonic()
    engine.go(depth=DEPTH)
    bm = engine.wait_bestmove(timeout=60)
    elapsed = int((time.monotonic() - t0) * 1000)
    return engine.info.nodes, elapsed, bm


def main() -> int:
    positions = opening_positions(PLIES)
    warm = Engine("build/chesstacle", options={"Book": "false", "Hash": "128"})
    cold = Engine("build/chesstacle", options={"Book": "false", "Hash": "128"})
    warm.start()
    cold.start()
    warm.new_game()
    cold.new_game()

    warm_nodes = cold_nodes = 0
    warm_ms = cold_ms = 0
    same_moves = 0
    try:
        for i, moves in enumerate(positions[1:], start=1):
            n_c, ms_c, bm_c = search(cold, moves, cold=True)
            n_w, ms_w, bm_w = search(warm, moves, cold=False)
            cold_nodes += n_c
            warm_nodes += n_w
            cold_ms += ms_c
            warm_ms += ms_w
            same_moves += int(bm_c == bm_w)
            print(f"ply {i:2d}: cold {n_c:8d} nodes/{ms_c:5d} ms   warm {n_w:8d} nodes/"
                  f"{ms_w:5d} ms   {'same' if bm_c == bm_w else 'DIFF ' + str(bm_c) + '/' + str(bm_w)}")
    finally:
        warm.stop()
        cold.stop()

    print(f"\ntotal cold: {cold_nodes} nodes, {cold_ms} ms")
    print(f"total warm: {warm_nodes} nodes, {warm_ms} ms")
    print(f"node saving: {(1 - warm_nodes / max(1, cold_nodes)) * 100:.1f}%")
    print(f"time saving: {(1 - warm_ms / max(1, cold_ms)) * 100:.1f}%")
    print(f"identical best moves: {same_moves}/{len(positions) - 1}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
