#!/usr/bin/env python3
"""Indirect comparison: both engines measured against the same Stockfish ladder.

Each engine plays N games at each Stockfish `UCI_Elo` level, with identical
openings, colours and time control. The crossing point where an engine scores
50% is its "equal-strength Stockfish level" — a common yardstick that lets two
engines be compared without playing each other.

Usage:
    python3 tools/sf_ladder_compare.py [--movetime 200] [--games 20]
"""
from __future__ import annotations

import argparse
import json
import math
import os
import subprocess
import sys
import concurrent.futures

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEVELS = [2000, 2200, 2400, 2600, 2800]


def elo_of(score: float) -> float:
    if score <= 0.0:
        return -800.0
    if score >= 1.0:
        return 800.0
    return -400.0 * math.log10(1.0 / score - 1.0)


def run_one(engine_path: str, engine_name: str, level: int, movetime: int,
            games: int, conc: int, tag: str) -> dict:
    out = f"/tmp/ladder_{tag}_{level}.json"
    pgn = f"/tmp/ladder_{tag}_{level}.pgn"
    cmd = [
        sys.executable, os.path.join(ROOT, "tools", "match.py"),
        "--engine", engine_path, "--engine-name", engine_name,
        "--engine-option", "Book=false", "--engine-option", "Threads=1",
        "--engine-option", "Hash=128",
        "--opponent", "/usr/games/stockfish", "--opponent-name", "Stockfish",
        "--opponent-option", "UCI_LimitStrength=true",
        "--opponent-option", f"UCI_Elo={level}",
        "--games", str(games), "--concurrency", str(conc),
        "--movetime", str(movetime), "--openings", "20",
        "--pgn-out", pgn, "--json-out", out,
    ]
    subprocess.run(cmd, capture_output=True, text=True)
    try:
        d = json.load(open(out))
    except Exception:
        d = {"wins": 0, "draws": 0, "losses": games}
    n = d["wins"] + d["draws"] + d["losses"]
    d["score"] = (d["wins"] + 0.5 * d["draws"]) / max(1, n)
    d["level"] = level
    d["n"] = n
    return d


def crossing(rows: list[dict]) -> float | None:
    """Interpolate the level where the score crosses 0.5."""
    ordered = sorted(rows, key=lambda r: r["level"])
    for a, b in zip(ordered, ordered[1:]):
        s1, s2 = a["score"], b["score"]
        if s1 >= 0.5 >= s2 and s1 != s2:
            return a["level"] + (s1 - 0.5) / (s1 - s2) * (b["level"] - a["level"])
    if ordered and ordered[0]["score"] < 0.5:
        return float(ordered[0]["level"]) - 200.0
    if ordered and ordered[-1]["score"] >= 0.5:
        return float(ordered[-1]["level"]) + 200.0
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--movetime", type=int, default=200)
    ap.add_argument("--games", type=int, default=20)
    ap.add_argument("--conc", type=int, default=6)
    ap.add_argument("--chesstacle", default=os.path.join(ROOT, "build", "chesstacle"))
    ap.add_argument("--kestrel", default="/tmp/kestrel_build/chess/engine/kestrel")
    args = ap.parse_args()

    engines = [
        ("Chesstacle", args.chesstacle, "chesstacle"),
        ("Kestrel", args.kestrel, "kestrel"),
    ]
    for name, path, _ in engines:
        if not os.path.exists(path):
            print(f"missing engine: {name} at {path}")
            return 2

    # Run all (engine, level) cells in parallel: each cell fills the 20 cores
    # on its own, so we serialise cells but parallelise games inside each.
    results: dict[str, list[dict]] = {}
    for name, path, tag in engines:
        rows = []
        print(f"\n=== {name} ===", flush=True)
        for level in LEVELS:
            d = run_one(path, name, level, args.movetime, args.games,
                        args.conc, tag)
            rows.append(d)
            print(f"  SF{level}: +{d['wins']} ={d['draws']} -{d['losses']}"
                  f"   score {d['score']:.3f}   Elo {elo_of(d['score']):+.0f}",
                  flush=True)
        results[name] = rows
        c = crossing(rows)
        print(f"  → equal-strength Stockfish level: "
              f"{'~%.0f' % c if c is not None else 'outside range'}", flush=True)

    print("\n" + "=" * 66)
    print(f"Indirect comparison vs Stockfish ({args.movetime} ms/move, "
          f"{args.games} games/cell)")
    print("=" * 66)
    header = f"{'SF level':>10}" + "".join(f"{n:>14}" for n, _, _ in engines)
    print(header)
    for i, level in enumerate(LEVELS):
        row = f"{level:>10}"
        for name, _, _ in engines:
            row += f"{results[name][i]['score']:>14.3f}"
        print(row)
    print("-" * 66)
    row = f"{'crossing':>10}"
    for name, _, _ in engines:
        c = crossing(results[name])
        row += f"{('~%.0f' % c) if c is not None else 'n/a':>14}"
    print(row)

    summary = {
        "movetime": args.movetime, "games": args.games, "levels": LEVELS,
        "engines": {n: {"rows": results[n], "crossing": crossing(results[n])}
                    for n, _, _ in engines},
    }
    path = os.path.join(ROOT, "docs", "sf_ladder_compare.json")
    json.dump(summary, open(path, "w"), indent=1)
    print(f"\nsaved {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
