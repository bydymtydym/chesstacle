// Core types for the Chesstacle engine.
#pragma once

#include <cstdint>
#include <string>

using Bitboard = uint64_t;
using Move = uint32_t;

enum Color : int { WHITE = 0, BLACK = 1, COLOR_NB = 2 };

enum PieceType : int {
    PAWN = 0,
    KNIGHT,
    BISHOP,
    ROOK,
    QUEEN,
    KING,
    PIECE_TYPE_NB = 6
};

enum Square : int {
    SQ_A1, SQ_B1, SQ_C1, SQ_D1, SQ_E1, SQ_F1, SQ_G1, SQ_H1,
    SQ_A2, SQ_B2, SQ_C2, SQ_D2, SQ_E2, SQ_F2, SQ_G2, SQ_H2,
    SQ_A3, SQ_B3, SQ_C3, SQ_D3, SQ_E3, SQ_F3, SQ_G3, SQ_H3,
    SQ_A4, SQ_B4, SQ_C4, SQ_D4, SQ_E4, SQ_F4, SQ_G4, SQ_H4,
    SQ_A5, SQ_B5, SQ_C5, SQ_D5, SQ_E5, SQ_F5, SQ_G5, SQ_H5,
    SQ_A6, SQ_B6, SQ_C6, SQ_D6, SQ_E6, SQ_F6, SQ_G6, SQ_H6,
    SQ_A7, SQ_B7, SQ_C7, SQ_D7, SQ_E7, SQ_F7, SQ_G7, SQ_H7,
    SQ_A8, SQ_B8, SQ_C8, SQ_D8, SQ_E8, SQ_F8, SQ_G8, SQ_H8,
    SQ_NONE = 64
};

enum File : int { FILE_A, FILE_B, FILE_C, FILE_D, FILE_E, FILE_F, FILE_G, FILE_H };

constexpr Bitboard FILE_A_BB = 0x0101010101010101ULL;
constexpr Bitboard FILE_B_BB = FILE_A_BB << 1;
constexpr Bitboard FILE_C_BB = FILE_A_BB << 2;
constexpr Bitboard FILE_D_BB = FILE_A_BB << 3;
constexpr Bitboard FILE_E_BB = FILE_A_BB << 4;
constexpr Bitboard FILE_F_BB = FILE_A_BB << 5;
constexpr Bitboard FILE_G_BB = FILE_A_BB << 6;
constexpr Bitboard FILE_H_BB = FILE_A_BB << 7;
constexpr Bitboard RANK_1_BB = 0xFFULL;
constexpr Bitboard RANK_2_BB = RANK_1_BB << 8;
constexpr Bitboard RANK_3_BB = RANK_1_BB << 16;
constexpr Bitboard RANK_4_BB = RANK_1_BB << 24;
constexpr Bitboard RANK_5_BB = RANK_1_BB << 32;
constexpr Bitboard RANK_6_BB = RANK_1_BB << 40;
constexpr Bitboard RANK_7_BB = RANK_1_BB << 48;
constexpr Bitboard RANK_8_BB = RANK_1_BB << 56;

// Castling rights bits.  Order intentionally matches Polyglot's index order.
enum CastlingRight : int {
    WHITE_KING_SIDE = 1,
    WHITE_QUEEN_SIDE = 2,
    BLACK_KING_SIDE = 4,
    BLACK_QUEEN_SIDE = 8,
    CASTLING_NONE = 0
};

enum MoveFlag : int { MF_NORMAL = 0, MF_EP = 1, MF_CASTLE = 2 };

constexpr Move MOVE_NONE = 0;
constexpr Move MOVE_NULL = 1;  // encoded as a1b1? unused; kept distinct from NONE
constexpr int MAX_MOVES = 256;
constexpr int MAX_PLY = 128;

constexpr int MATE = 30000;
constexpr int MATE_IN_MAX = MATE - MAX_PLY;
constexpr int INF = 32000;
constexpr int VALUE_DRAW = 0;

inline constexpr int make_piece(int c, int pt) { return c * 6 + pt; }
inline constexpr int piece_color(int pc) { return pc / 6; }
inline constexpr int piece_type(int pc) { return pc % 6; }

inline constexpr int file_of(int sq) { return sq & 7; }
inline constexpr int rank_of(int sq) { return sq >> 3; }
inline constexpr int make_square(int f, int r) { return (r << 3) | f; }
inline constexpr bool is_ok(int sq) { return sq >= 0 && sq < 64; }
inline constexpr int relative_rank(int c, int sq) { return c == WHITE ? rank_of(sq) : 7 - rank_of(sq); }
inline constexpr Bitboard square_bb(int sq) { return 1ULL << sq; }

inline constexpr Move make_move(int from, int to, int promo = 0, int flag = MF_NORMAL) {
    return Move(from) | (Move(to) << 6) | (Move(promo) << 12) | (Move(flag) << 15);
}
inline constexpr int move_from(Move m) { return int(m) & 63; }
inline constexpr int move_to(Move m) { return (int(m) >> 6) & 63; }
inline constexpr int move_promo(Move m) { return (int(m) >> 12) & 7; }
inline constexpr int move_flag(Move m) { return (int(m) >> 15) & 3; }

std::string square_name(int sq);
std::string move_to_uci(Move m);
bool uci_to_move(const std::string& s, Move& out);

// Number of set bits.
inline int popcount(Bitboard b) { return __builtin_popcountll(b); }
inline int lsb(Bitboard b) { return __builtin_ctzll(b); }
inline int msb(Bitboard b) { return 63 - __builtin_clzll(b); }
inline int pop_lsb(Bitboard& b) {
    int s = lsb(b);
    b &= b - 1;
    return s;
}

// Directions
constexpr int DELTA_N = 8;
constexpr int DELTA_E = 1;
constexpr int DELTA_S = -8;
constexpr int DELTA_W = -1;
