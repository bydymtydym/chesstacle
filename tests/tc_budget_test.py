#!/usr/bin/env python3
"""Time-control budget test: the engine must respect the clock it is given.

For each time control the engine plays a short game against itself over UCI and
we assert that no move exceeds the hard ceiling implied by the clock. This
catches the class of bug where a 3+2 game burned a third of the clock per move.
"""
from __future__ import annotations

import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import chess
except ModuleNotFoundError:  # pragma: no cover
    from _bootstrap import ensure

    ensure(__file__)

from engine import Engine  # noqa: E402

# (initial ms, increment ms, label, max ms per move allowed)
CASES = [
    (60000, 0, "1+0 bullet", 2500),
    (180000, 2000, "3+2 blitz", 7000),
    (600000, 5000, "10+5 rapid", 30000),
]


def main() -> int:
    failures = 0
    for tl, inc, label, cap in CASES:
        eng = Engine("build/chesstacle", options={"Book": "false", "Hash": "128"})
        eng.start()
        board = chess.Board()
        times = []
        try:
            for _ in range(6):
                eng.position([m.uci() for m in board.move_stack])
                t0 = time.monotonic()
                eng.go(wtime=tl, btime=tl, winc=inc, binc=inc)
                bm = eng.wait_bestmove(timeout=cap / 1000 + 10)
                elapsed = int((time.monotonic() - t0) * 1000)
                times.append(elapsed)
                if not bm:
                    print(f"FAIL {label}: no move after {elapsed} ms")
                    failures += 1
                    break
                board.push(chess.Move.from_uci(bm))
        finally:
            eng.stop()
        worst = max(times) if times else 0
        ok = worst <= cap and len(times) == 6
        print(f"{'ok  ' if ok else 'FAIL'} {label}: worst {worst} ms (cap {cap}), "
              f"avg {sum(times)//max(1,len(times))} ms")
        if not ok:
            failures += 1

    print()
    print("TC BUDGET TEST:", "PASSED" if failures == 0 else f"FAILED ({failures})")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
