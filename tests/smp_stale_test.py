#!/usr/bin/env python3
"""Regression: with helper threads, no move may be stale or illegal."""
import sys
import os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'ui'))
from engine import Engine
try:
    import chess
except ModuleNotFoundError:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from _bootstrap import ensure
    ensure(__file__)



eng = Engine("build/chesstacle", options={"Book": "false", "Threads": "4", "Hash": "64"})
eng.start()
board = chess.Board()
started = False
ok = True
for move_no in range(12):
    eng.position([m.uci() for m in board.move_stack])
    eng.go(movetime=150)
    bm = eng.wait_bestmove(timeout=10)
    if not bm or bm in ("0000", "(none)"):
        print("no move at", board.fen()); ok = False; break
    mv = chess.Move.from_uci(bm)
    if mv not in board.legal_moves:
        print("ILLEGAL", bm, "at", board.fen()); ok = False; break
    board.push(mv)
    print(f"{move_no+1:2d}. {bm} depth {eng.info.depth}")
eng.stop()
print("SMP STALE-MOVE TEST:", "PASSED" if ok else "FAILED")
