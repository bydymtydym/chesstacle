#include "see.hpp"

#include <algorithm>
#ifdef SEE_TRACE
#include <cstdio>
#endif

namespace {

const int PieceSee[6] = {100, 320, 330, 500, 900, 20000};

// All pieces of `by` that attack `sq` with the given occupancy.
Bitboard attackers_to(const Position& pos, int sq, Bitboard occ, int by, Bitboard excluded) {
    const Bitboard own = pos.colors[by] & ~excluded;
    const Bitboard rooksQueens = (pos.pieces[ROOK] | pos.pieces[QUEEN]) & own;
    const Bitboard bishopsQueens = (pos.pieces[BISHOP] | pos.pieces[QUEEN]) & own;
    return (PawnAttacks[by ^ 1][sq] & pos.pieces[PAWN] & own) |
           (KnightAttacks[sq] & pos.pieces[KNIGHT] & own) |
           (KingAttacks[sq] & pos.pieces[KING] & own) |
           (bishop_attacks(sq, occ) & bishopsQueens) |
           (rook_attacks(sq, occ) & rooksQueens);
}

// Least valuable attacker of `sq` for `by`, as a (pieceType, square) pair.
// Returns {-1, -1} when there is none.
std::pair<int, int> least_attacker(const Position& pos, int sq, Bitboard occ, int by,
                                   Bitboard excluded) {
    const Bitboard att = attackers_to(pos, sq, occ, by, excluded);
    if (!att) return {-1, -1};
    for (int pt = PAWN; pt <= KING; ++pt) {
        const Bitboard cand = att & pos.pieces[pt];
        if (cand) return {pt, lsb(cand)};
    }
    return {-1, -1};
}

}  // namespace

int see_value(int pieceType) { return PieceSee[pieceType]; }

int see(const Position& pos, Move m) {
    const int from = move_from(m);
    const int to = move_to(m);
    const int flag = move_flag(m);
    const int promo = move_promo(m);

    // Value of the first capture (what the side to move wins right away).
    int gain[32];
    int capturedValue = 0;
    if (flag == MF_EP) {
        capturedValue = PieceSee[PAWN];
    } else if (pos.board[to] >= 0) {
        capturedValue = PieceSee[piece_type(pos.board[to])];
    }
    gain[0] = capturedValue + (promo ? PieceSee[promo] - PieceSee[PAWN] : 0);

    Bitboard occ = pos.occupancy();
    const int occupantType = promo ? promo : piece_type(pos.board[from]);

    occ ^= square_bb(from);
    occ |= square_bb(to);
    Bitboard excluded = square_bb(from);
    if (flag == MF_EP) {
        const int capSq = pos.stm == WHITE ? to - 8 : to + 8;
        occ ^= square_bb(capSq);
        excluded |= square_bb(capSq);
    }
    // The captured piece's square is `to` for normal captures; it now holds
    // our piece, so mask it out of the enemy's attacker set by colour, not
    // by square (the square itself never attacks itself).
    excluded |= square_bb(to) & ~pos.colors[pos.stm];

    int side = pos.stm ^ 1;
    int movedType = occupantType;
    int lastGain = gain[0];
    int depthIndex = 0;

    for (;;) {
        const auto [pt, sq] = least_attacker(pos, to, occ, side, excluded);
        if (pt < 0) break;
        if (depthIndex >= 29) break;

        ++depthIndex;
        gain[depthIndex] = PieceSee[movedType] - gain[depthIndex - 1];
#ifdef SEE_TRACE
        std::printf("  recapture by type %d on sq %d -> gain %d\n", pt, sq, gain[depthIndex]);
#endif
        if (std::max(-gain[depthIndex - 1], gain[depthIndex]) < 0) break;

        occ &= ~square_bb(sq);
        excluded |= square_bb(sq);
        movedType = pt;
        side ^= 1;
        lastGain = gain[depthIndex];
    }
    (void)lastGain;

#ifdef SEE_TRACE
    for (int i = 0; i <= depthIndex; ++i) std::printf("  gain[%d]=%d\n", i, gain[i]);
#endif
    for (int i = depthIndex; i > 0; --i)
        gain[i - 1] = -std::max(-gain[i - 1], gain[i]);
    return gain[0];
}
