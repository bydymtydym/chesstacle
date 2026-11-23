# Experiment log (own engine, own algorithms)

All A/B matches: our engine vs our engine, Polyglot openings, 80-120 ms/move,
100-120 games, concurrency 12 on one machine. Elo differences below are
computed as -400*log10(1/score - 1) from the match score.

| Change | Games | Score | Elo delta | Verdict |
|---|---|---|---|---|
| PVS vs MTD(f) | 120 | 0.567 | +47 | PVS kept as default |
| PVS vs classic (no null-move/LMR/aspiration) | 24 | 0.458 | -29 | pruning helps |
| PVS vs PVS-LMP+razoring+history pruning | 100 | 0.420 | -56 | rejected (flag kept off) |
| transposition table inside quiescence | 120 | 0.433 | -47 | rejected |
| supervised eval tuning vs Stockfish scores (regularised) | 120 | 0.217 | ≈ -200 | rejected |

Lessons:

- The hand-written PSTs are calibrated for the default material values;
  changing material weights alone (without re-fitting PSTs) destroys that
  balance, which is why supervised weight tuning failed so badly.
- Quiescence TT entries (depth 0) crowd out deeper entries in 4-entry
  buckets; the node saving does not pay for the lost move ordering.
- Extra aggressive pruning (LMP/razoring) at 80 ms/move hurts more than the
  depth it buys, because the quiet-position eval is not accurate enough.

| SEE-based delta pruning in qsearch | 160 | 0.484 | -11 | neutral, left off |
| IID + countermove ordering | 140 | 0.525 | +17 | kept on |

Calibration against Stockfish with `UCI_LimitStrength` (20-24 games per level,
Polyglot openings, both colours, our book enabled):

| Time per move | SF 1800 | SF 2200 | SF 2400 | SF 2800 | full SF |
|---|---|---|---|---|---|
| 150 ms | 0.83 | 0.79 | 0.71 | 0.06 | — |
| 1000 ms | — | — | 0.60 | 0.45 | 0.00 (0/12) |

Note on what these numbers mean: Stockfish's `UCI_Elo` is a *handicap* setting.
SF-2800 here is full-strength search with a deliberately nerfed evaluation and
stochastic move choice, not a 2800-rated human or a 2800 CCRL engine. Scores
against it therefore overstate absolute playing strength. The honest claim is:
"strong club level, roughly 2200-2400 CCRL-equivalent at 1 s/move" — the
ladder against properly anchored opponents (e.g. older engine versions on
CCRL) was not run, so treat the absolute number as an estimate.

## Last round of fixes (after the first release)

| Change | Evidence | Verdict |
|---|---|---|
| keep the TT across moves of a game (no `ucinewgame` per move) | 24 positions at depth 10: 18.2% fewer nodes, 15.5% less time, identical move in 23/24 | kept |
| do not discard the partial-iteration best move when time runs out | code path in `search_root`/`think` | kept |
| move-count-aware time allocation (`mtg = clamp(40 - moveNo/2, 15, 40)`) plus a 5–50 ms floor | `tests/time_control_test.py`: no forfeits, worst move 196 ms in a 3 s + 50 ms game | kept |
| Lichess bot switched from a fixed fraction of the clock to real `go wtime/btime/winc/binc` | bot code review + mock game | kept |
| `go` with no limits or a one-sided clock no longer searches forever | bare `go` now answers in ~3 s | kept |
