#!/usr/bin/env python3
"""Run the engine over the tactical suite and report accuracy."""
from __future__ import annotations

import json
import sys
import time

sys.path.insert(0, "ui")
from engine import Engine  # noqa: E402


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

  # noqa: E402


def main() -> int:
    path = sys.argv[1] if len(sys.argv) > 1 else "build/chesstacle"
    depth = int(sys.argv[2]) if len(sys.argv) > 2 else 10
    data = json.load(open("tests/tactics.json"))

    eng = Engine(path, options={"Book": "false", "Hash": "256"})
    eng.start()

    mate_ok = 0
    t0 = time.time()
    for i, item in enumerate(data["mates"]):
        board = chess.Board(item["fen"])
        eng.new_game()
        eng.position([], item["fen"])
        eng.go(depth=depth)
        bm = eng.wait_bestmove(timeout=30)
        ok = False
        if bm:
            try:
                move = chess.Move.from_uci(bm)
                board.push(move)
                # Mate must be announced and reachable.
                ok = eng.info.mate is not None and eng.info.mate > 0
            except ValueError:
                ok = False
        mate_ok += bool(ok)
        print(f"M{i:02d} mate={item['mate']} engine_bm={bm} score={eng.info.score_text} {'OK' if ok else 'MISS'}")

    tac_ok = 0
    for i, item in enumerate(data["tactics"]):
        board = chess.Board(item["fen"])
        eng.new_game()
        eng.position([], item["fen"])
        eng.go(depth=depth)
        bm = eng.wait_bestmove(timeout=30)
        ok = bm == item["best"]
        tac_ok += bool(ok)
        if not ok:
            print(f"T{i:02d} want={item['best']} got={bm} gap={item['gap']}")

    elapsed = time.time() - t0
    print(
        f"\nmates {mate_ok}/{len(data['mates'])}  tactics {tac_ok}/{len(data['tactics'])}"
        f"  ({elapsed:.1f}s, depth {depth})"
    )
    eng.stop()
    return 0 if mate_ok >= len(data["mates"]) * 0.7 and tac_ok >= len(data["tactics"]) * 0.6 else 1


if __name__ == "__main__":
    raise SystemExit(main())
