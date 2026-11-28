#include "search.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "eval.hpp"
#include "movegen.hpp"
#include "output.hpp"
#include "see.hpp"

namespace {

// Late-move reduction table.  Reduction grows with search depth and with how
// late the move is, but sublinearly in both: r = 0.75 + ln(d)*ln(m)/2.25.
struct LmrTable {
    int r[64][64];
    LmrTable() {
        for (int d = 0; d < 64; ++d)
            for (int m = 0; m < 64; ++m)
                r[d][m] = (d < 2 || m < 2) ? 0
                                           : int(0.75 + std::log(double(d)) * std::log(double(m)) / 2.25);
    }
} g_lmr;

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

const int PieceValue[6] = {100, 320, 330, 500, 900, 20000};

inline int to_tt(int score, int ply) {
    if (score >= MATE_IN_MAX) return score + ply;
    if (score <= -MATE_IN_MAX) return score - ply;
    return score;
}
inline int from_tt(int score, int ply) {
    if (score >= MATE_IN_MAX) return score - ply;
    if (score <= -MATE_IN_MAX) return score + ply;
    return score;
}

}  // namespace

void TranspositionTable::resize(size_t megabytes) {
    if (megabytes < 1) megabytes = 1;
    size_t entries = megabytes * 1024 * 1024 / sizeof(TTEntry);
    size_t buckets = entries / 4;
    if (buckets < 1) buckets = 1;
    size_t pow2 = 1;
    while (pow2 * 2 <= buckets) pow2 *= 2;
    bucketMask = pow2 - 1;
    table.assign(pow2 * 4, TTEntry{0, 0, 0, 0, TT_NONE});
}

void TranspositionTable::clear() {
    std::fill(table.begin(), table.end(), TTEntry{0, 0, 0, 0, TT_NONE});
}

bool TranspositionTable::probe(uint64_t key, TTEntry& out) const {
    if (table.empty()) return false;
    const TTEntry* bucket = table.data() + (key & bucketMask) * 4;
    for (int i = 0; i < 4; ++i) {
        if (bucket[i].key == key && bucket[i].flag != TT_NONE) {
            out = bucket[i];
            return true;
        }
    }
    return false;
}

void TranspositionTable::store(uint64_t key, Move move, int score, int depth, int flag) {
    if (table.empty()) return;
    TTEntry* bucket = table.data() + (key & bucketMask) * 4;
    TTEntry* replace = nullptr;
    for (int i = 0; i < 4; ++i) {
        if (bucket[i].key == key) {
            replace = &bucket[i];
            break;
        }
        if (bucket[i].flag == TT_NONE) {
            replace = &bucket[i];
            break;
        }
    }
    if (!replace) {
        replace = &bucket[0];
        for (int i = 1; i < 4; ++i)
            if (bucket[i].depth < replace->depth) replace = &bucket[i];
    }
    if (replace->key == key && replace->depth > depth + 3 && flag != TT_EXACT) return;
    replace->key = key;
    replace->move = move;
    replace->score = int16_t(score);
    replace->depth = int8_t(std::min(depth, 127));
    replace->flag = uint8_t(flag);
}

Search::Search(bool allocateTt) {
    if (allocateTt) resize_tt(256);
    new_game();
}

void Search::resize_tt(int megabytes) { tt->resize(size_t(megabytes)); }
void Search::clear_tt() { tt->clear(); }

void Search::start_helpers(const Position& root, const SearchLimits& lim, int threads) {
    stop_helpers();
    // Stale publications from the previous move must never be adopted: the
    // move may be legal here by coincidence and plainly bad.
    sharedBestDepth->store(0, std::memory_order_relaxed);
    sharedBestMove->store(0, std::memory_order_relaxed);
    sharedBestScore->store(0, std::memory_order_relaxed);
    if (threads <= 1) return;
    helperSearches.reserve(size_t(threads - 1));
    for (int i = 0; i < threads - 1; ++i) {
        auto helper = std::make_unique<Search>(false);
        helper->share_tt_with(*this);
        helper->watch_stop(*this);
        helper->sharedBestDepth = sharedBestDepth;
        helper->sharedBestMove = sharedBestMove;
        helper->sharedBestScore = sharedBestScore;
        helper->limits = lim;
        // Helpers ignore the clock: the main thread owns time management.
        helper->limits.infinite = true;
        helper->limits.movetime = -1;
        helper->limits.wtime = -1;
        helper->limits.btime = -1;
        helper->printInfo = false;
        // Helpers must stay out of phase with the main thread, otherwise they
        // walk the exact same tree (our search is deterministic) and burn CPU
        // for nothing.  Different start depths plus a stride > 1 keeps every
        // thread on a different depth at any moment, so the transposition
        // table receives entries the others have not computed yet.
        const int startDepth = 1 + i % 3;
        const int step = 2 + (i % 2);
        Position copy = root;
        helperThreads.emplace_back([h = helper.get(), copy, startDepth, step]() mutable {
            h->helper_loop(std::move(copy), startDepth, step);
        });
        helperSearches.push_back(std::move(helper));
    }
}

void Search::helper_loop(Position root, int startDepth, int step) {
    pos = &root;
    stopFlag.store(false, std::memory_order_relaxed);
    nodes = 0;
    std::memset(killers, 0, sizeof(killers));
    std::memset(history, 0, sizeof(history));
    std::memset(counterMove, 0, sizeof(counterMove));
    std::memset(evalStack, 0, sizeof(evalStack));
    prevMove = MOVE_NONE;
    startTime = now_ms();

    Move moves[MAX_MOVES];
    const int n = generate_legal(*pos, moves);
    if (n == 0) return;

    for (int depth = startDepth; depth <= MAX_PLY - 4; depth += step) {
        if (stopped()) break;
        // Same principal-variation scheme as the main thread's root: a full
        // window on the first move, null windows afterwards.  A helper that
        // used a plain full-window search for every root move was far slower
        // than the main thread and never contributed a deeper entry.
        int best = -INF;
        int alpha = -INF;
        const int beta = INF;
        Move bestMove = moves[0];
        for (int i = 0; i < n; ++i) {
            const Move m = moves[i];
            pos->make_move(m);
            if (pos->in_check(root.stm)) {
                pos->unmake_move(m);
                continue;
            }
            int score;
            if (i == 0) {
                score = -negamax(depth - 1, -beta, -alpha, 1, true);
            } else {
                score = -negamax(depth - 1, -alpha - 1, -alpha, 1, false);
                if (score > alpha) score = -negamax(depth - 1, -beta, -alpha, 1, true);
            }
            pos->unmake_move(m);
            if (stopped()) return;
            if (score > best) {
                best = score;
                bestMove = m;
            }
            if (score > alpha) alpha = score;
        }
        if (stopped()) return;
        // Publish: only deeper iterations are interesting.
        int published = sharedBestDepth->load(std::memory_order_relaxed);
        while (depth > published &&
               !sharedBestDepth->compare_exchange_weak(published, depth, std::memory_order_relaxed)) {
        }
        if (depth >= published) {
            sharedBestMove->store(bestMove, std::memory_order_relaxed);
            sharedBestScore->store(best, std::memory_order_relaxed);
        }
    }
}

void Search::stop_helpers() {
    stopFlag.store(true, std::memory_order_relaxed);
    for (auto& t : helperThreads)
        if (t.joinable()) t.join();
    helperThreads.clear();
    helperSearches.clear();
}

uint64_t Search::helper_nodes() const {
    uint64_t total = 0;
    for (const auto& h : helperSearches) total += h->node_count();
    return total;
}

void Search::new_game() {
    tt->clear();
    std::memset(killers, 0, sizeof(killers));
    std::memset(history, 0, sizeof(history));
    std::memset(counterMove, 0, sizeof(counterMove));
    nodes = 0;
}

int64_t Search::elapsed_ms() const { return now_ms() - startTime; }

void Search::check_limits() {
    if (externalStop && externalStop->load(std::memory_order_relaxed)) {
        stopFlag.store(true, std::memory_order_relaxed);
        return;
    }
    if (limits.nodes > 0 && nodes >= limits.nodes) {
        stopFlag.store(true, std::memory_order_relaxed);
        return;
    }
    if (limits.infinite) return;
    if (hardTimeMs > 0 && elapsed_ms() >= hardTimeMs)
        stopFlag.store(true, std::memory_order_relaxed);
}

int Search::score_move(Move m, Move ttMove, int ply) const {
    if (m == ttMove) return 1 << 30;
    if (pos->is_capture(m)) {
        int victim = PAWN;
        if (move_flag(m) != MF_EP) victim = piece_type(pos->board[move_to(m)]);
        const int attacker = piece_type(pos->board[move_from(m)]);
        int s = (1 << 24) + PieceValue[victim] * 16 - PieceValue[attacker];
        if (move_promo(m)) s += PieceValue[move_promo(m)];
        // Bad captures (losing material on the exchange) go last.
        if (see(*pos, m) < 0) s -= (1 << 20);
        return s;
    }
    if (move_promo(m)) return (1 << 23) + PieceValue[move_promo(m)];
    if (m == killers[ply][0]) return (1 << 22);
    if (m == killers[ply][1]) return (1 << 22) - 1;
    if (useCounter && prevMove != MOVE_NONE &&
        m == counterMove[pos->stm][move_from(prevMove)][move_to(prevMove)])
        return (1 << 21);
    return history[pos->stm][move_from(m)][move_to(m)];
}

void Search::update_pv(int ply, Move m) {
    pv[ply][0] = m;
    const int n = pvLen[ply + 1];
    for (int i = 0; i < n; ++i) pv[ply][i + 1] = pv[ply + 1][i];
    pvLen[ply] = n + 1;
}

int Search::qsearch(int alpha, int beta, int ply) {
    pvLen[ply] = 0;
    if (stopped()) {
        stopFlag.store(true, std::memory_order_relaxed);
        return 0;
    }
    if ((++nodes & 255) == 0) check_limits();
    if (ply > selDepth) selDepth = ply;
    if (ply >= MAX_PLY - 1) return evaluate(*pos);
    if (pos->is_draw(ply)) return 0;

    const bool inCheck = pos->in_check();

    // NOTE: a transposition table inside quiescence measured ~-47 Elo in our
    // A/B runs (120 games, 80 ms/move), so it stays disabled: the depth-0
    // entries evict useful deeper ones from the 4-entry buckets.
    const int qAlphaOrig = alpha;
    const Move qttMove = MOVE_NONE;
    const int standPat = inCheck ? -INF : evaluate(*pos);
    if (!inCheck) {
        if (standPat >= beta) return standPat;
        if (standPat > alpha) alpha = standPat;
    }

    Move moves[MAX_MOVES];
    const int n = inCheck ? generate_all(*pos, moves) : generate_captures(*pos, moves);

    ScoredMove scored[MAX_MOVES];
    for (int i = 0; i < n; ++i) {
        Move m = moves[i];
        int s = 0;
        if (m == qttMove) {
            s = 1 << 28;
        } else if (pos->is_capture(m)) {
            int victim = PAWN;
            if (move_flag(m) != MF_EP) victim = piece_type(pos->board[move_to(m)]);
            s = PieceValue[victim] * 16 - PieceValue[piece_type(pos->board[move_from(m)])];
            if (move_promo(m)) s += PieceValue[move_promo(m)];
        }
        scored[i] = {m, s};
    }
    std::sort(scored, scored + n, [](const ScoredMove& a, const ScoredMove& b) {
        return a.score > b.score;
    });

    const int us = pos->stm;
    int best = standPat;
    int legal = 0;

    for (int i = 0; i < n; ++i) {
        const Move m = scored[i].move;
        if (!inCheck) {
            int victim = 0;
            if (pos->is_capture(m)) {
                victim = (move_flag(m) == MF_EP) ? 100 : PieceValue[piece_type(pos->board[move_to(m)])];
            }
            if (!move_promo(m) && standPat + victim + 200 < alpha) continue;
            // Delta pruning with SEE: skip captures that lose material even
            // when the victim looks big enough to matter.
            if (useSeePrune && pos->is_capture(m) && !move_promo(m) &&
                standPat + victim + 120 < alpha && see(*pos, m) < 0)
                continue;
        }
        pos->make_move(m);
        if (pos->in_check(us)) {
            pos->unmake_move(m);
            continue;
        }
        ++legal;
        const int score = -qsearch(-beta, -alpha, ply + 1);
        pos->unmake_move(m);
        if (stopFlag.load(std::memory_order_relaxed)) return 0;
        if (score > best) {
            best = score;
            if (score > alpha) alpha = score;
        }
        if (alpha >= beta) break;
    }

    if (inCheck && legal == 0) return -MATE + ply;

    (void)qAlphaOrig;
    return best;
}

int Search::negamax(int depth, int alpha, int beta, int ply, bool pvNode) {
    pvLen[ply] = 0;
    if (stopped()) {
        stopFlag.store(true, std::memory_order_relaxed);
        return 0;
    }
    if ((++nodes & 255) == 0) check_limits();
    if (ply > selDepth) selDepth = ply;
    if (ply >= MAX_PLY - 1) return evaluate(*pos);
    if (ply > 0 && pos->is_draw(ply)) return 0;

    const int inCheck = pos->in_check();
    if (ply == 0) extStack[0] = 0;
    if (depth <= 0) return qsearch(alpha, beta, ply);

    // Mate distance pruning.
    alpha = std::max(alpha, -MATE + ply);
    beta = std::min(beta, MATE - ply - 1);
    if (alpha >= beta) return alpha;

    const int alphaOrig = alpha;

    TTEntry tte;
    const bool ttHit = tt->probe(pos->key, tte);
    Move ttMove = ttHit ? Move(tte.move) : MOVE_NONE;
    if (ttHit && !pvNode && tte.depth >= depth && ply > 0) {
        const int sc = from_tt(tte.score, ply);
        if (tte.flag == TT_EXACT || (tte.flag == TT_ALPHA && sc <= alpha) ||
            (tte.flag == TT_BETA && sc >= beta))
            return sc;
    }

    // Internal iterative reduction: with no hash move at a deep node, search
    // one ply shallower.  A full IID re-search costs a second tree; this only
    // costs a ply and still fills the table with an ordering hint.
    if (useIID && ttMove == MOVE_NONE && depth >= 4 && pvNode) --depth;

    const int staticEval = evaluate(*pos);
    evalStack[ply] = staticEval;
    const bool improving = ply >= 2 && staticEval > evalStack[ply - 2];

    // Reverse futility pruning: if standing pat already beats beta by a margin
    // that grows with depth, the position is hopeless for the side to move.
    if (usePruning2 && !pvNode && !inCheck && depth <= 6 && std::abs(beta) < MATE_IN_MAX) {
        const int margin = 85 * depth - 30 * improving;
        if (staticEval - margin >= beta) return staticEval;
    }

    // Razoring: if we are far below alpha at shallow depth, drop into qsearch.
    if (usePruning2 && !pvNode && !inCheck && depth <= 2 && staticEval + 250 * depth < alpha) {
        const int q = qsearch(alpha, beta, ply);
        if (q <= alpha) return q;
    }

    // Null-move pruning.
    if (useNull && !pvNode && !inCheck && depth >= 3 && staticEval >= beta && beta > -MATE_IN_MAX &&
        pos->has_non_pawn_material(pos->stm)) {
        pos->make_null();
        const int R = 3 + depth / 5 + std::min(2, (staticEval - beta) / 200);
        const int sc = -negamax(depth - 1 - R, -beta, -beta + 1, ply + 1, false);
        pos->unmake_null();
        if (stopFlag.load(std::memory_order_relaxed)) return 0;
        if (sc >= beta) return sc > MATE_IN_MAX ? beta : sc;
    }

    // Counters for the pruning windows below: legal moves seen, and moves we
    // actually searched.  Pruning is only allowed once one move has been
    // searched, so a node can never be pruned down to "no legal moves".
    const bool canPrune = usePruning2 && !pvNode && !inCheck;
    const int lmpBase = improving ? 4 : 2;

    Move moves[MAX_MOVES];
    const int n = generate_all(*pos, moves);
    ScoredMove scored[MAX_MOVES];
    for (int i = 0; i < n; ++i) scored[i] = {moves[i], score_move(moves[i], ttMove, ply)};
    std::sort(scored, scored + n, [](const ScoredMove& a, const ScoredMove& b) {
        return a.score > b.score;
    });

    const int us = pos->stm;
    int bestScore = -INF;
    Move bestMove = MOVE_NONE;
    int legalCount = 0;
    int searched = 0;
    const Move parentMove = prevMove;
    const int parentTo = parentMove != MOVE_NONE ? move_to(parentMove) : 0;

    for (int i = 0; i < n; ++i) {
        const Move m = scored[i].move;
        const bool isCap = pos->is_capture(m);
        const bool isPromo = pos->is_promotion(m);

        pos->make_move(m);
        if (pos->in_check(us)) {
            pos->unmake_move(m);
            continue;
        }
        ++legalCount;
        const bool givesCheck = pos->in_check();

        // ---- move-count based pruning -------------------------------------
        // None of these may fire before a first move has been searched, and
        // never on a checking move: we must keep at least one legal reply.
        if (canPrune && searched > 0 && !givesCheck && bestScore > -MATE_IN_MAX) {
            if (!isCap && !isPromo) {
                // Futility: a quiet move cannot rescue a position this far
                // below alpha at shallow depth.
                if (depth <= 5 && staticEval + 90 + 100 * depth <= alpha) {
                    pos->unmake_move(m);
                    continue;
                }
                // Late move pruning: the tail of a long move list at shallow
                // depth almost never contains the best move.
                if (depth <= 6 && searched > lmpBase + depth * depth) {
                    pos->unmake_move(m);
                    continue;
                }
            } else if (isCap && !isPromo && depth <= 4 && see(*pos, m) < 0) {
                // Losing capture: SEE already says it drops material.
                pos->unmake_move(m);
                continue;
            }
        }

        ++searched;
        int newDepth = depth - 1;
        const int ext = extStack[ply];
        bool extended = false;
        if (useCheckExt && givesCheck && newDepth >= 1 && ext < 6) {
            ++newDepth;
            extended = true;
        }
        extStack[ply + 1] = ext + (extended ? 1 : 0);

        prevMove = m;
        int score;
        if (searched == 1) {
            score = -negamax(newDepth, -beta, -alpha, ply + 1, pvNode);
        } else {
            // Late move reduction: a quiet, late move is searched shallower
            // first; if it surprises us, the full-depth re-search runs below.
            int r = 0;
            if (useLmr && depth >= 3 && searched >= 3 && !inCheck &&
                (!isCap || see(*pos, m) < 0) && !isPromo) {
                r = g_lmr.r[std::min(depth, 63)][std::min(searched, 63)];
                if (!pvNode) ++r;
                if (givesCheck) --r;
                if (m == killers[ply][0] || m == killers[ply][1]) --r;
                r -= history[us][move_from(m)][move_to(m)] / 8000;
                r = std::max(0, std::min(r, newDepth - 1));
            }
            score = -negamax(newDepth - r, -alpha - 1, -alpha, ply + 1, false);
            if (score > alpha && r > 0)
                score = -negamax(newDepth, -alpha - 1, -alpha, ply + 1, false);
            if (score > alpha && score < beta)
                score = -negamax(newDepth, -beta, -alpha, ply + 1, true);
        }
        prevMove = parentMove;
        pos->unmake_move(m);
        if (stopFlag.load(std::memory_order_relaxed)) return 0;

        if (score > bestScore) {
            bestScore = score;
            bestMove = m;
            if (score > alpha) {
                alpha = score;
                update_pv(ply, m);
                if (score >= beta) {
                    if (!isCap) {
                        if (killers[ply][0] != m) {
                            killers[ply][1] = killers[ply][0];
                            killers[ply][0] = m;
                        }
                        int& h = history[us][move_from(m)][move_to(m)];
                        h += depth * depth;
                        if (h > 200000) h = 200000;
                        if (useCounter && parentMove != MOVE_NONE)
                            counterMove[us][move_from(parentMove)][parentTo] = m;
                    }
                    break;
                }
            }
        }
    }

    if (stopFlag.load(std::memory_order_relaxed)) return 0;
    if (legalCount == 0) return inCheck ? -MATE + ply : 0;

    const int flag = bestScore <= alphaOrig ? TT_ALPHA : (bestScore >= beta ? TT_BETA : TT_EXACT);
    tt->store(pos->key, bestMove, to_tt(bestScore, ply), depth, flag);
    return bestScore;
}

int Search::search_root(Move* rootMoves, int nRoot, int depth, int alpha, int beta, Move ttMove) {
    ScoredMove scored[MAX_MOVES];
    for (int i = 0; i < nRoot; ++i) scored[i] = {rootMoves[i], score_move(rootMoves[i], ttMove, 0)};
    std::sort(scored, scored + nRoot, [](const ScoredMove& a, const ScoredMove& b) {
        return a.score > b.score;
    });

    const int us = pos->stm;
    int bestScore = -INF;
    Move bestMove = nRoot > 0 ? scored[0].move : MOVE_NONE;
    pvLen[0] = 0;

    for (int i = 0; i < nRoot; ++i) {
        const Move m = scored[i].move;
        pos->make_move(m);
        if (pos->in_check(us)) {
            pos->unmake_move(m);
            continue;
        }
        int score;
        if (i == 0) {
            score = -negamax(depth - 1, -beta, -alpha, 1, true);
        } else {
            score = -negamax(depth - 1, -alpha - 1, -alpha, 1, false);
            if (score > alpha && score < beta)
                score = -negamax(depth - 1, -beta, -alpha, 1, true);
        }
        pos->unmake_move(m);
        // The root is not counted as a node, so the recursive check may not
        // have fired for a while: check the clock here as well.
        check_limits();
        if (stopFlag.load(std::memory_order_relaxed)) {
            // Do not throw away a move that was already searched to completion
            // at this depth: the caller may be forced to answer right now.
            rootBest = bestMove;
            return bestScore;
        }

        if (score > bestScore) {
            bestScore = score;
            bestMove = m;
            if (score > alpha) {
                alpha = score;
                update_pv(0, m);
            }
        }
    }
    rootBest = bestMove;
    return bestScore;
}

void Search::print_info(int depth, int score, int64_t elapsed) {
    const int64_t ms = std::max<int64_t>(elapsed, 1);
    const uint64_t nps = nodes * 1000 / uint64_t(ms);
    std::ostringstream ss;
    ss << "info depth " << depth << " seldepth " << selDepth << " score ";
    if (score >= MATE_IN_MAX) {
        const int mate = (MATE - score + 1) / 2;
        ss << "mate " << mate;
    } else if (score <= -MATE_IN_MAX) {
        const int mate = (MATE + score + 1) / 2;
        ss << "mate -" << mate;
    } else {
        ss << "cp " << score;
    }
    ss << " nodes " << nodes << " nps " << nps << " time " << ms << " pv";
    for (int i = 0; i < pvLen[0] && i < 32; ++i)
        ss << ' ' << move_to_uci(pv[0][i]);
    out_line(ss.str());
}

SearchResult Search::think(Position& position, const SearchLimits& searchLimits, bool info) {
    pos = &position;
    limits = searchLimits;
    printInfo = info;
    stopFlag.store(false, std::memory_order_relaxed);
    nodes = 0;
    selDepth = 0;
    rootBest = MOVE_NONE;
    std::memset(killers, 0, sizeof(killers));
    std::memset(evalStack, 0, sizeof(evalStack));
    std::memset(extStack, 0, sizeof(extStack));
    std::memset(counterMove, 0, sizeof(counterMove));
    prevMove = MOVE_NONE;
    std::memset(pv, 0, sizeof(pv));
    std::memset(pvLen, 0, sizeof(pvLen));

    startTime = now_ms();
    softTimeMs = hardTimeMs = -1;

    if (limits.movetime >= 0) {
        softTimeMs = std::max<int64_t>(5, limits.movetime - 25);
        hardTimeMs = softTimeMs;
    } else {
        const int64_t tl = (pos->stm == WHITE) ? limits.wtime : limits.btime;
        const int64_t inc = (pos->stm == WHITE) ? limits.winc : limits.binc;
        if (tl > 0) {
            // Horizon: how many of *our* moves remain before a typical game
            // ends.  A fixed 40 over-invests in the opening; measuring from the
            // game clock instead keeps the pace sane in blitz (3+2 was spending
            // ~10 s a move, which is a third of the clock).
            const int moveNo = std::max(1, pos->fullmove);
            int mtg;
            if (limits.movestogo > 0) {
                mtg = std::min(limits.movestogo, 40);
            } else if (tl < 30000) {
                mtg = 45;                       // bullet: ~0.7 s per move
            } else if (tl <= 300000) {
                mtg = 60;                       // blitz: ~2-4 s per move
            } else {
                mtg = 36 - std::min(20, moveNo / 3);
            }
            mtg = std::min(80, std::max(12, mtg));

            int64_t alloc = tl / mtg + inc * 3 / 5;
            // Even with very little time left, a few milliseconds beat depth 1.
            alloc = std::max<int64_t>(alloc, std::min<int64_t>(tl / 8, 50));
            // Never gamble more than an eighth of what is left.
            alloc = std::min(alloc, tl / 8);
            alloc = std::max<int64_t>(alloc, 5);
            softTimeMs = std::max<int64_t>(5, alloc * 3 / 4);
            // Hard limit must still leave a reserve: 1.4x the soft allocation,
            // never more than a third of the clock.
            hardTimeMs = std::max<int64_t>(8, std::min<int64_t>(alloc * 13 / 10, tl / 6));
        }
    }

    useNull = limits.useNullMove;
    useLmr = limits.useLMR;
    useAsp = limits.useAspiration;
    usePruning2 = limits.usePruning2;
    useIID = limits.useIID;
    useCounter = limits.useCounter;
    useSeePrune = limits.useSeePrune;
    useCheckExt = limits.useCheckExt;

    Move rootMoves[MAX_MOVES];
    const int nRoot = generate_legal(*pos, rootMoves);
    if (nRoot == 0) return SearchResult{MOVE_NONE, 0, 0, 0};
    Move fallback = rootMoves[0];

    const int maxDepth = limits.depth > 0 ? limits.depth : MAX_PLY - 4;
    Move best = MOVE_NONE;
    int bestScore = 0;
    int completedDepth = 0;

    TTEntry rootTT;
    Move ttMove = tt->probe(pos->key, rootTT) ? Move(rootTT.move) : MOVE_NONE;

    for (int depth = 1; depth <= maxDepth; ++depth) {
        if (limits.mode == MODE_MTDF && depth >= 1) {
            int g = (depth == 1) ? 0 : bestScore;
            int lower = -INF, upper = INF;
            int iterations = 0;
            int score = g;
            while (lower < upper) {
                const int beta = (g == lower) ? g + 1 : g;
                score = search_root(rootMoves, nRoot, depth, beta - 1, beta, ttMove);
                if (stopFlag.load(std::memory_order_relaxed)) break;
                if (score < beta) upper = score;
                else lower = score;
                g = score;
                if (++iterations > 60) break;
            }
            if (stopFlag.load(std::memory_order_relaxed)) break;
            best = rootBest;
            bestScore = score;
            completedDepth = depth;
            ttMove = best;
            if (rootBest != MOVE_NONE) {
                pv[0][0] = rootBest;
                pvLen[0] = 1;
            }
            if (printInfo) print_info(depth, score, elapsed_ms());
            // Adopt a deeper iteration that a helper finished first.
        const int helperDepth = sharedBestDepth->load(std::memory_order_relaxed);
        if (helperDepth > completedDepth) {
            const uint32_t hm = sharedBestMove->load(std::memory_order_relaxed);
            if (hm != 0) {
                const Move cand = Move(hm);
                bool legal = false;
                for (int i = 0; i < nRoot; ++i)
                    if (rootMoves[i] == cand) { legal = true; break; }
                if (legal) {
                    best = cand;
                    bestScore = sharedBestScore->load(std::memory_order_relaxed);
                    completedDepth = helperDepth;
                    ttMove = cand;
                    if (printInfo) {
                        pv[0][0] = cand;
                        pvLen[0] = 1;
                        print_info(completedDepth, bestScore, elapsed_ms());
                    }
                }
            }
        }

        if (softTimeMs > 0 && elapsed_ms() >= softTimeMs) break;
            continue;
        }
        int alpha = -INF, beta = INF;
        if (useAsp && depth >= 4 && std::abs(bestScore) < MATE_IN_MAX) {
            alpha = bestScore - 30;
            beta = bestScore + 30;
        }
        int score = -INF;
        for (int attempt = 0; attempt < 8; ++attempt) {
            score = search_root(rootMoves, nRoot, depth, alpha, beta, ttMove);
            if (stopFlag.load(std::memory_order_relaxed)) break;
            if (score <= alpha && alpha > -INF) {
                alpha = std::max(-INF, alpha - 80);
                continue;
            }
            if (score >= beta && beta < INF) {
                beta = std::min(INF, beta + 80);
                continue;
            }
            break;
        }
        if (stopFlag.load(std::memory_order_relaxed)) {
            if (rootBest != MOVE_NONE) best = rootBest;
            break;
        }

        best = rootBest;
        bestScore = score;
        completedDepth = depth;
        ttMove = best;
        if (printInfo) print_info(depth, score, elapsed_ms());

        // Adopt a deeper iteration that a helper finished first.
        const int helperDepth = sharedBestDepth->load(std::memory_order_relaxed);
        if (helperDepth > completedDepth) {
            const uint32_t hm = sharedBestMove->load(std::memory_order_relaxed);
            if (hm != 0) {
                const Move cand = Move(hm);
                bool legal = false;
                for (int i = 0; i < nRoot; ++i)
                    if (rootMoves[i] == cand) { legal = true; break; }
                if (legal) {
                    best = cand;
                    bestScore = sharedBestScore->load(std::memory_order_relaxed);
                    completedDepth = helperDepth;
                    ttMove = cand;
                    if (printInfo) {
                        pv[0][0] = cand;
                        pvLen[0] = 1;
                        print_info(completedDepth, bestScore, elapsed_ms());
                    }
                }
            }
        }

        if (softTimeMs > 0 && elapsed_ms() >= softTimeMs) break;
        if (std::abs(bestScore) >= MATE_IN_MAX) {
            const int mateDist = MATE - std::abs(bestScore);
            if (mateDist <= depth) break;
        }
    }

    // Tell the helpers to finish: they watch this flag.  Without it,
    // stop_helpers() would block until each helper reached MAX_PLY.
    stopFlag.store(true, std::memory_order_relaxed);

    if (best == MOVE_NONE) best = fallback;
    lastScore = bestScore;
    return SearchResult{best, bestScore, completedDepth, nodes};
}
