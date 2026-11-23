#!/usr/bin/env python3
"""Run the engine over the tactical suite and report accuracy."""
from __future__ import annotations

import json
import sys
import time

sys.path.insert(0, "ui")
from engine import Engine  # noqa: E402

import chess  # noqa: E402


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
