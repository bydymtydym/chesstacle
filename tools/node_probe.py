#!/usr/bin/env python3
"""Deterministic node-count probe: fixed depth, fixed positions.

Used to measure how much search-tree each change costs, independent of timing
noise. A good change reduces nodes at fixed depth without changing the move.
"""
from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import chess  # noqa: F401
except ModuleNotFoundError:  # pragma: no cover
    _root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    _venv = os.path.join(_root, ".venv", "bin", "python")
    if os.path.exists(_venv) and os.path.realpath(sys.prefix) != os.path.realpath(os.path.join(_root, ".venv")):
        os.execv(_venv, [_venv, os.path.abspath(__file__), *sys.argv[1:]])
    sys.exit("python-chess missing; run ./run.sh or install requirements.txt")
from engine import Engine  # noqa: E402

POSITIONS = [
    ("startpos", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
    ("italian", "r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R w KQkq - 6 6"),
    ("qgd", "rnbqkb1r/ppp2ppp/4pn2/3p4/3PP3/2N5/PPP2PPP/R1BQKBNR w KQkq - 0 4"),
    ("endgame", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"),
    ("middlegame", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10"),
]


def main() -> int:
    engine_path = sys.argv[1] if len(sys.argv) > 1 else "build/chesstacle"
    depth = int(sys.argv[2]) if len(sys.argv) > 2 else 10
    extra = {}
    for arg in sys.argv[3:]:
        if "=" in arg:
            k, v = arg.split("=", 1)
            extra[k] = v

    opts = {"Book": "false", "Hash": "256", "Threads": "1"}
    opts.update(extra)
    total = 0
    print(f"{'position':12s} {'nodes':>10s} {'ms':>7s}  bestmove")
    for name, fen in POSITIONS:
        e = Engine(engine_path, options=opts)
        e.start()
        try:
            e.position([], fen)
            e.go(depth=depth)
            bm = e.wait_bestmove(timeout=180)
            print(f"{name:12s} {e.info.nodes:10d} {e.info.time_ms:7d}  {bm}")
            total += e.info.nodes
        finally:
            e.stop()
    print(f"{'TOTAL':12s} {total:10d}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
