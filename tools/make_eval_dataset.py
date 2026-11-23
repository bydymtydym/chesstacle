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

import chess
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
