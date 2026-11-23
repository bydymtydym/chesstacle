#!/usr/bin/env python3
"""Build a supervised evaluation dataset: positions + Stockfish scores.

Positions come from Polyglot-book openings followed by a few random/engine
plies, which keeps them in normal middlegame territory.
"""
from __future__ import annotations

import argparse
import json
import os
import random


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


import chess.engine
import chess.polyglot

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--count", type=int, default=600)
    ap.add_argument("--depth", type=int, default=12)
    ap.add_argument("--book", default="book/gm2001.bin")
    ap.add_argument("--out", default="tests/eval_dataset.txt")
    ap.add_argument("--stockfish", default="/usr/games/stockfish")
    ap.add_argument("--seed", type=int, default=11)
    args = ap.parse_args()
    rng = random.Random(args.seed)

    sf = chess.engine.SimpleEngine.popen_uci(args.stockfish, setpgrp=True)
    sf.configure({"Threads": 4, "Hash": 512})
    reader = chess.polyglot.open_reader(args.book) if os.path.exists(args.book) else None

    lines = []
    seen = set()
    attempts = 0
    while len(lines) < args.count and attempts < args.count * 40:
        attempts += 1
        board = chess.Board()
        if reader:
            for _ in range(rng.randint(4, 10)):
                entries = list(reader.find_all(board))
                if not entries:
                    break
                total = sum(e.weight for e in entries)
                pick = rng.uniform(0, total)
                acc = 0.0
                chosen = entries[-1]
                for e in entries:
                    acc += e.weight
                    if acc >= pick:
                        chosen = e
                        break
                board.push(chosen.move)
        # Random-ish development to reach varied middlegames.
        for _ in range(rng.randint(0, 16)):
            moves = list(board.legal_moves)
            if not moves or board.is_game_over():
                break
            board.push(rng.choice(moves))
        if board.is_game_over() or board.is_check():
            continue
        if board.fen() in seen:
            continue
        seen.add(board.fen())
        info = sf.analyse(board, chess.engine.Limit(depth=args.depth))
        score = info["score"].pov(chess.WHITE)
        cp = score.score(mate_score=8000)
        if cp is None or abs(cp) > 2500:
            continue
        lines.append(f"{board.fen()} | {cp}")

    sf.quit()
    if reader:
        reader.close()
    with open(args.out, "w") as f:
        f.write("# fen | stockfish eval (cp, white pov)\n")
        for line in lines:
            f.write(line + "\n")
    print(f"wrote {len(lines)} samples to {args.out} (attempts {attempts})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
