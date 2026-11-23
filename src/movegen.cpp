#include "movegen.hpp"

#include <cassert>

namespace {

template <bool CAPTURES_ONLY>
int generate(const Position& pos, Move* list) {
    const int us = pos.stm;
    const int them = us ^ 1;
    const Bitboard occ = pos.occupancy();
    const Bitboard empty = ~occ;
    const Bitboard enemy = pos.colors[them];
    const Bitboard promoRank = (us == WHITE) ? RANK_8_BB : RANK_1_BB;
    const int up = (us == WHITE) ? 8 : -8;
    int n = 0;

    const Bitboard pawns = pos.pieces[PAWN] & pos.colors[us];

    // Pawn captures and en passant.
    {
        Bitboard b = pawns;
        while (b) {
            const int from = pop_lsb(b);
            Bitboard targets = PawnAttacks[us][from] & enemy;
            while (targets) {
                const int to = pop_lsb(targets);
                if (square_bb(to) & promoRank) {
                    for (int p = KNIGHT; p <= QUEEN; ++p) list[n++] = make_move(from, to, p);
                } else {
                    list[n++] = make_move(from, to);
                }
            }
            if (pos.ep != -1 && (PawnAttacks[us][from] & square_bb(pos.ep))) {
                list[n++] = make_move(from, pos.ep, 0, MF_EP);
            }
        }
    }

    // Pawn pushes and promotions.
    {
        Bitboard push1 = (us == WHITE) ? (pawns << 8) : (pawns >> 8);
        push1 &= empty;
        Bitboard b = push1;
        while (b) {
            const int to = pop_lsb(b);
            const int from = to - up;
            if (square_bb(to) & promoRank) {
                for (int p = KNIGHT; p <= QUEEN; ++p) list[n++] = make_move(from, to, p);
            } else if (!CAPTURES_ONLY) {
                list[n++] = make_move(from, to);
            }
        }
        if (!CAPTURES_ONLY) {
            const Bitboard rank3 = (us == WHITE) ? RANK_3_BB : RANK_6_BB;
            Bitboard push2 = (us == WHITE) ? ((push1 & rank3) << 8) : ((push1 & rank3) >> 8);
            push2 &= empty;
            b = push2;
            while (b) {
                const int to = pop_lsb(b);
                list[n++] = make_move(to - 2 * up, to);
            }
        }
    }

    const Bitboard own = pos.colors[us];
    const Bitboard diagSliders = pos.pieces[BISHOP] | pos.pieces[QUEEN];
    const Bitboard orthSliders = pos.pieces[ROOK] | pos.pieces[QUEEN];

    // Knights.
    {
        Bitboard b = pos.pieces[KNIGHT] & own;
        while (b) {
            const int from = pop_lsb(b);
            Bitboard att = KnightAttacks[from] & ~own;
            while (att) {
                const int to = pop_lsb(att);
                if (CAPTURES_ONLY && !(square_bb(to) & enemy)) continue;
                list[n++] = make_move(from, to);
            }
        }
    }

    // Bishops.
    {
        Bitboard b = pos.pieces[BISHOP] & own;
        while (b) {
            const int from = pop_lsb(b);
            Bitboard att = bishop_attacks(from, occ) & ~own;
            while (att) {
                const int to = pop_lsb(att);
                if (CAPTURES_ONLY && !(square_bb(to) & enemy)) continue;
                list[n++] = make_move(from, to);
            }
        }
    }

    // Rooks.
    {
        Bitboard b = pos.pieces[ROOK] & own;
        while (b) {
            const int from = pop_lsb(b);
            Bitboard att = rook_attacks(from, occ) & ~own;
            while (att) {
                const int to = pop_lsb(att);
                if (CAPTURES_ONLY && !(square_bb(to) & enemy)) continue;
                list[n++] = make_move(from, to);
            }
        }
    }

    // Queens.
    {
        Bitboard b = pos.pieces[QUEEN] & own;
        while (b) {
            const int from = pop_lsb(b);
            Bitboard att = (bishop_attacks(from, occ) | rook_attacks(from, occ)) & ~own;
            while (att) {
                const int to = pop_lsb(att);
                if (CAPTURES_ONLY && !(square_bb(to) & enemy)) continue;
                list[n++] = make_move(from, to);
            }
        }
    }

    // King.
    {
        const int from = pos.kingSq[us];
        Bitboard att = KingAttacks[from] & ~own;
        while (att) {
            const int to = pop_lsb(att);
            if (CAPTURES_ONLY && !(square_bb(to) & enemy)) continue;
            list[n++] = make_move(from, to);
        }
    }

    if (!CAPTURES_ONLY) {
        // Castling.  Requires empty path, no check on the king's start or
        // transit squares, and a rook that actually sits on its home square.
        if ((us == WHITE) && (pos.kingSq[WHITE] == SQ_E1)) {
            if ((pos.castling & WHITE_KING_SIDE) && !(occ & (square_bb(SQ_F1) | square_bb(SQ_G1))) &&
                (pos.board[SQ_H1] == make_piece(WHITE, ROOK)) && !pos.attacked(SQ_E1, them) &&
                !pos.attacked(SQ_F1, them) && !pos.attacked(SQ_G1, them))
                list[n++] = make_move(SQ_E1, SQ_G1, 0, MF_CASTLE);
            if ((pos.castling & WHITE_QUEEN_SIDE) &&
                !(occ & (square_bb(SQ_B1) | square_bb(SQ_C1) | square_bb(SQ_D1))) &&
                (pos.board[SQ_A1] == make_piece(WHITE, ROOK)) && !pos.attacked(SQ_E1, them) &&
                !pos.attacked(SQ_D1, them) && !pos.attacked(SQ_C1, them))
                list[n++] = make_move(SQ_E1, SQ_C1, 0, MF_CASTLE);
        } else if ((us == BLACK) && (pos.kingSq[BLACK] == SQ_E8)) {
            if ((pos.castling & BLACK_KING_SIDE) && !(occ & (square_bb(SQ_F8) | square_bb(SQ_G8))) &&
                (pos.board[SQ_H8] == make_piece(BLACK, ROOK)) && !pos.attacked(SQ_E8, them) &&
                !pos.attacked(SQ_F8, them) && !pos.attacked(SQ_G8, them))
                list[n++] = make_move(SQ_E8, SQ_G8, 0, MF_CASTLE);
            if ((pos.castling & BLACK_QUEEN_SIDE) &&
                !(occ & (square_bb(SQ_B8) | square_bb(SQ_C8) | square_bb(SQ_D8))) &&
                (pos.board[SQ_A8] == make_piece(BLACK, ROOK)) && !pos.attacked(SQ_E8, them) &&
                !pos.attacked(SQ_D8, them) && !pos.attacked(SQ_C8, them))
                list[n++] = make_move(SQ_E8, SQ_C8, 0, MF_CASTLE);
        }
    }

    (void)diagSliders;
    (void)orthSliders;
    assert(n <= MAX_MOVES);
    return n;
}

}  // namespace

int generate_all(const Position& pos, Move* list) { return generate<false>(pos, list); }
int generate_captures(const Position& pos, Move* list) { return generate<true>(pos, list); }

int generate_legal(Position& pos, Move* list) {
    Move pseudo[MAX_MOVES];
    const int n = generate_all(pos, pseudo);
    const int us = pos.stm;
    int k = 0;
    for (int i = 0; i < n; ++i) {
        pos.make_move(pseudo[i]);
        if (!pos.in_check(us)) list[k++] = pseudo[i];
        pos.unmake_move(pseudo[i]);
    }
    return k;
}
