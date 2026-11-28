#!/usr/bin/env python3
"""Tournament driver: Chesstacle vs an external UCI engine at several controls.

Runs a sequence of matches with the same opening set, alternating colours, and
aggregates the result into a single table plus one PGN per control.
"""
from __future__ import annotations

import json
import math
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (label, movetime ms, games, concurrency, max cascade depth)
CONTROLS = [
    ("200 ms", 200, 40, 4),
    ("500 ms", 500, 40, 6),
    ("1000 ms", 1000, 24, 8),
]


def elo(score: float) -> float:
    if score <= 0:
        return -800.0
    if score >= 1:
        return 800.0
    return -400.0 * math.log10(1.0 / score - 1.0)


def err_95(wins: int, draws: int, losses: int) -> float:
    """Rough 95% confidence half-width on the score, in Elo."""
    n = wins + draws + losses
    if n < 2:
        return float("nan")
    s = (wins + 0.5 * draws) / n
    var = (wins * (1 - s) ** 2 + draws * (0.5 - s) ** 2 + losses * (0 - s) ** 2) / max(1, n - 1)
    se = math.sqrt(var / n)
    if se <= 0 or s <= 0 or s >= 1:
        return float("nan")
    # d(elo)/d(score) for the logistic conversion above
    deriv = 400.0 / (math.log(10) * s * (1 - s))
    return 1.96 * se * deriv


def run_match(label: str, movetime: int, games: int, conc: int,
              engine: str, opponent: str, engine_name: str, opp_name: str,
              tag: str) -> dict:
    out_json = f"/tmp/tour_{tag}_{movetime}.json"
    out_pgn = f"/tmp/tour_{tag}_{movetime}.pgn"
    cmd = [
        sys.executable, os.path.join(ROOT, "tools", "match.py"),
        "--engine", engine, "--engine-name", engine_name,
        "--engine-option", "Book=false", "--engine-option", "Threads=1",
        "--engine-option", "Hash=128",
        "--opponent", opponent, "--opponent-name", opp_name,
        "--opponent-option", "Hash=128",
        "--games", str(games), "--concurrency", str(conc),
        "--movetime", str(movetime), "--openings", "20",
        "--pgn-out", out_pgn, "--json-out", out_json,
    ]
    t0 = time.time()
    log = subprocess.run(cmd, capture_output=True, text=True)
    tail = [l for l in log.stdout.strip().splitlines() if l.strip()][-1:] or ["(no output)"]
    try:
        data = json.load(open(out_json))
    except Exception:
        data = {"wins": 0, "draws": 0, "losses": games}
    data["label"] = label
    data["elapsed"] = time.time() - t0
    data["last"] = tail[0]
    return data


def main() -> int:
    engine = os.path.join(ROOT, "build", "chesstacle")
    opponent = sys.argv[1] if len(sys.argv) > 1 else "/tmp/kestrel_build/chess/engine/kestrel"
    opp_name = sys.argv[2] if len(sys.argv) > 2 else "Kestrel"
    tag = sys.argv[3] if len(sys.argv) > 3 else opp_name.lower()

    if not os.path.exists(engine):
        print(f"missing {engine}; run make")
        return 2
    if not os.path.exists(opponent):
        print(f"missing opponent {opponent}")
        return 2

    rows = []
    for label, movetime, games, conc in CONTROLS:
        print(f"\n=== {label}: {games} games ===", flush=True)
        d = run_match(label, movetime, games, conc, engine, opponent,
                      "Chesstacle", opp_name, tag)
        w, dr, l = d["wins"], d["draws"], d["losses"]
        n = w + dr + l
        s = (w + 0.5 * dr) / max(1, n)
        e = elo(s)
        ci = err_95(w, dr, l)
        d.update(score=s, elo=e, ci=ci, n=n)
        rows.append(d)
        print(f"  +{w} ={dr} -{l}   score {s:.3f}   Elo {e:+.0f} ±{ci:.0f}"
              f"   ({d['elapsed']:.0f}s)", flush=True)

    tw = sum(r["wins"] for r in rows)
    td = sum(r["draws"] for r in rows)
    tl = sum(r["losses"] for r in rows)
    tn = tw + td + tl
    ts = (tw + 0.5 * td) / max(1, tn)

    print("\n" + "=" * 62)
    print(f"Chesstacle vs {opp_name} — tournament summary")
    print("=" * 62)
    print(f"{'control':>9} {'games':>6} {'+':>4} {'=':>4} {'-':>4} {'score':>7} {'Elo':>8}")
    for r in rows:
        print(f"{r['label']:>9} {r['n']:>6} {r['wins']:>4} {r['draws']:>4} "
              f"{r['losses']:>4} {r['score']:>7.3f} {r['elo']:>+8.0f}")
    print("-" * 62)
    print(f"{'total':>9} {tn:>6} {tw:>4} {td:>4} {tl:>4} {ts:>7.3f} {elo(ts):>+8.0f}")
    ci = err_95(tw, td, tl)
    print(f"\n95% CI on the total: ±{ci:.0f} Elo")

    summary = {"opponent": opp_name, "rows": rows,
               "total": {"wins": tw, "draws": td, "losses": tl,
                         "score": ts, "elo": elo(ts), "ci": ci}}
    path = os.path.join(ROOT, "docs", f"tournament_{tag}.json")
    json.dump(summary, open(path, "w"), indent=1, ensure_ascii=False)
    print(f"saved {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
