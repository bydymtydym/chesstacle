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

## PST fitting: a failed experiment worth recording

I moved the piece-square tables into a generated include and wrote
`tools/pst_fit.cpp`: coordinate descent over half-tables (files a-d, mirrored),
starting from the shipped values, regularised towards them, fitted on 6000
positions scored by Stockfish at depth 10, with a held-out validation split.

| Setting | train loss | validation loss |
|---|---|---|
| shipped tables | 22512.9 | 21621.9 |
| fitted, reg 0.02 | 20161.7 | 20337.8 (−5.9%) |
| fitted, reg 0.2 | 20257.4 | 20212.1 (−6.5%) |

The fit improved held-out evaluation error by 6.5%, and the resulting engine
still passed tactics 23/24 and 30/30. It then lost a 200-game match against the
shipped tables **+9 =2 −189 (score 0.050, −512 Elo)**.

Why: minimising squared error against Stockfish's centipawns is not the same
objective as playing well. The fitted tables saturate at the bounds
(rook −250, pawn −134) and destroy structural priors that matter more than raw
correlation: the fitted pawn table rewards a8 and h8, punishes central pawns in
the middlegame, and the endgame pawn table inverts the passed-pawn bonus.

Verdict: shipped tables stay. The tool and the dataset remain in the repository
because the negative result is the useful part, and because a future fit should
be validated by *match play*, never by evaluation error alone.

## Lazy SMP: implementation notes and measured behaviour

Implemented in `Search::start_helpers` / `helper_loop`: helper threads share the
transposition table and the main thread's stop flag, search the same root with
proper PVS, and publish their best move whenever they complete a root iteration
deeper than anything published before. The main thread adopts such a result if
it is legal and deeper than its own.

Two implementation bugs were found and fixed along the way, both of which would
have hurt real games:

- each helper constructed its own `Search`, which allocated and zeroed a
  256 MB transposition table before immediately discarding it. With 8 threads
  this cost 268 ms of start-up latency (535 ms with 16) and ~2 GB of pointless
  allocation. Helpers now construct without a table.
- `think()` returned without publishing its stop flag, so `stop_helpers()`
  waited for helpers that kept deepening to MAX_PLY. This showed up as
  `TimeoutError` after ~150 moves of a game and is now fixed by setting the flag
  before returning.

Measured scaling (5 positions, 1 s per position, avg reported depth):

| Threads | avg depth |
|---|---|
| 1 | 13.6 |
| 2 | 13.6–13.8 |
| 4 | 14.0 |
| 8 | 13.8–14.2 |

Match results, SMP8 against the same engine restricted to one thread:

| Time per move | Result |
|---|---|
| 150 ms, 8 games (stopped early) | 1W 2D 5L |
| 150 ms, 60 games (earlier build) | 3W 4D 2L (stopped early) |

A third bug, found by a regression test: the publication slots
(`sharedBestDepth/Move/Score`) were not reset between searches, so a helper's
result from the previous move could be adopted. A move that is legal in the new
position by coincidence would then be played for the wrong reason. They are now
cleared in `start_helpers`; `tests/smp_stale_test.py` guards it.

At short time controls the parallelism does not pay for itself: the search is
too shallow for helpers to complete a deeper root iteration, and they compete
for cache. The option is kept because it is correct and stable (408 consecutive
plies with 8 threads, no crashes, no illegal moves), but the default is
`Threads 1`; `demo.sh` uses 4 only because a demo is a CPU showcase rather than
a strength measurement.

## Evaluation terms added after the first release

| Term | Match | Score | Elo | Verdict |
|---|---|---|---|---|
| knight outpost (pawn-defended, no enemy pawn can attack it) | 200 games | 0.547 | +33 | kept |
| early-queen penalty (queen off the back rank while ≥3 minors are home) | 200 games | 0.500 | ±0 | removed (neutral complexity) |

The outpost term was added in the middlegame/endgame split (+25/+10 cp) and is
implemented with bitboard pawn-attack masks, so each knight costs two bitboard
operations rather than a ray scan.

## Optimisation round, 28 Nov (all rejected)

Baseline `d9c5db6` (pruning fixed: 391 805 nodes on the 5-position probe,
3.2 MN/s, depth 27 in 3 s). Six candidate changes were built in separate
worktrees and matched against that baseline at 200 ms/move with the shared
20-opening set. Every one of them measured at or below the baseline, so none
was kept — the tree stayed at `d9c5db6`.

| Variant | Change | Games | Score | Elo | Verdict |
|---|---|---|---|---|---|
| A | gravity history + history-scaled LMR | 100×2 | 0.483 | −12 | noise |
| B | connected pawns, passer rook-support and king proximity | 100 | 0.469 | −23 | noise/worse |
| C | ProbCut (4 plies shallower, β+220) | 120 | 0.442 | −41 | rejected |
| D | check-extension cap 6 → 2 | 100 | 0.490 | −7 | noise |
| E | extra LMR ply beyond move 6 | 100 | 0.420 | −56 | rejected |
| — | all of A+B+tuning combined | 80 | 0.263 | −179 | rejected |

The combined run is the useful warning: individually neutral changes do not
compose. A history *malus* for quiet moves that fail to raise alpha was the
single most damaging piece (−179 Elo when bundled), and dropping only that
piece brought the bundle back to −12.

Statistical floor: with 100 games the 95% interval is roughly ±55 Elo, so a
"+30" claim needs 400+ games. Nothing in this round cleared that bar, and the
honest conclusion is that `d9c5db6` is at a local optimum for these knobs —
further gains need a different axis (evaluation tuning on real games, or
better move ordering built from the search tree itself).
