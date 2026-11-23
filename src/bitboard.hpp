// Bitboard attack tables and magic bitboards.
#pragma once

#include "types.hpp"

struct Magic {
    Bitboard mask;
    Bitboard magic;
    int shift;
    const Bitboard* attacks;
};

extern Bitboard PawnAttacks[2][64];
extern Bitboard KnightAttacks[64];
extern Bitboard KingAttacks[64];
extern Bitboard BetweenBB[64][64];
extern Bitboard LineBB[64][64];
extern Magic RookMagics[64];
extern Magic BishopMagics[64];

void init_bitboards();

inline Bitboard bishop_attacks(int sq, Bitboard occ) {
    const Magic& m = BishopMagics[sq];
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
}
inline Bitboard rook_attacks(int sq, Bitboard occ) {
    const Magic& m = RookMagics[sq];
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
}
inline Bitboard queen_attacks(int sq, Bitboard occ) {
    return bishop_attacks(sq, occ) | rook_attacks(sq, occ);
}

// Shifts that do not wrap around the board.
inline Bitboard shift_north(Bitboard b) { return b << 8; }
inline Bitboard shift_south(Bitboard b) { return b >> 8; }
inline Bitboard shift_east(Bitboard b) { return (b & ~FILE_H_BB) << 1; }
inline Bitboard shift_west(Bitboard b) { return (b & ~FILE_A_BB) >> 1; }
inline Bitboard shift_ne(Bitboard b) { return (b & ~FILE_H_BB) << 9; }
inline Bitboard shift_nw(Bitboard b) { return (b & ~FILE_A_BB) << 7; }
inline Bitboard shift_se(Bitboard b) { return (b & ~FILE_H_BB) >> 7; }
inline Bitboard shift_sw(Bitboard b) { return (b & ~FILE_A_BB) >> 9; }

inline Bitboard forward_bb(int color, Bitboard b) {
    return color == WHITE ? shift_north(b) : shift_south(b);
}
