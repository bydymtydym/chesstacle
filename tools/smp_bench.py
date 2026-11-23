#!/usr/bin/env python3
#!/usr/bin/env python3
"""Measure how search depth scales with thread count at a fixed time budget."""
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

POSITIONS = [
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3",
    "r2qkb1r/pp2pppp/2n2n2/2pp4/3P1B2/2P1PN2/PP1N1PPP/R2QKB1R w KQkq - 0 7",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
]


def measure(threads: int, movetime_ms: int) -> tuple[int, float]:
    eng = Engine("build/chesstacle", options={"Book": "false", "Hash": "256",
                                              "Threads": str(threads)})
    eng.start()
    depths = []
    total_ms = 0.0
    try:
        for fen in POSITIONS:
            eng.new_game()
            eng.position([], fen)
            t0 = time.monotonic()
            eng.go(movetime=movetime_ms)
            eng.wait_bestmove(timeout=movetime_ms / 1000 + 20)
            total_ms += (time.monotonic() - t0) * 1000
            depths.append(eng.info.depth)
    finally:
        eng.stop()
    return sum(depths) / len(depths), total_ms / len(POSITIONS)


def main() -> int:
    movetime = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
    print(f"{'threads':>8} {'avg depth':>10} {'avg ms':>8}")
    base = None
    for t in (1, 2, 4, 8):
        depth, ms = measure(t, movetime)
        if t == 1:
            base = depth
        print(f"{t:>8} {depth:>10.1f} {ms:>8.0f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
