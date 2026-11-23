#!/usr/bin/env python3
"""Ladder: find the Stockfish level where our engine scores ~50%.

Runs 20-game matches per level with the same openings and time control, then
reports the interpolated crossing point. Uses only local resources.
"""
from __future__ import annotations

import json
import math
import os
import subprocess
import sys

LEVELS = [1800, 2000, 2200, 2400, 2600, 2800]


def play(level: int, games: int, movetime: int, tag: str) -> dict:
    out = f"/tmp/ladder_{tag}_{level}.json"
    cmd = [sys.executable, "tools/match.py", "--games", str(games),
           "--concurrency", "8", "--movetime", str(movetime),
           "--opponent-option", "UCI_LimitStrength=true",
           "--opponent-option", f"UCI_Elo={level}",
           "--json-out", out]
    subprocess.run(cmd, check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        return json.load(open(out))
    except Exception:
        return {"wins": 0, "draws": 0, "losses": games}


def score_of(d: dict) -> float:
    n = d.get("wins", 0) + d.get("draws", 0) + d.get("losses", 0)
    if not n:
        return 0.0
    return (d["wins"] + 0.5 * d["draws"]) / n


def main() -> int:
    movetime = int(sys.argv[1]) if len(sys.argv) > 1 else 200
    games = int(sys.argv[2]) if len(sys.argv) > 2 else 20
    tag = f"{movetime}ms"
    rows = []
    for level in LEVELS:
        d = play(level, games, movetime, tag)
        s = score_of(d)
        elo = -400 * math.log10(1 / s - 1) if 0 < s < 1 else (400.0 if s >= 1 else -400.0)
        rows.append((level, s, elo, d))
        print(f"level {level}: score {s:.3f} ({d['wins']}+{d['draws']}={d['losses']})"
              f"  rel {elo:+.0f}", flush=True)
    # Interpolate the first level where the score drops below 0.5.
    est = None
    for (l1, s1, _, _), (l2, s2, _, _) in zip(rows, rows[1:]):
        if s1 >= 0.5 >= s2 and s1 != s2:
            est = l1 + (s1 - 0.5) / (s1 - s2) * (l2 - l1)
            break
    print()
    if est is None:
        print("crossing point outside the tested range")
    else:
        print(f"estimated equal-strength Stockfish level: ~{est:.0f}")
    json.dump({"movetime": movetime, "games": games,
               "rows": [{"level": r[0], "score": r[1], "rel": r[2]} for r in rows],
               "crossing": est}, open(f"/tmp/ladder_{tag}.json", "w"), indent=1)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
