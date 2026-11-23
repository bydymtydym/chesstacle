// Position representation with make/unmake.
#pragma once

#include <string>
#include <vector>

#include "bitboard.hpp"
#include "types.hpp"

struct StateInfo {
    uint64_t key;
    int castling;
    int ep;
    int halfmove;
    int captured;
    int capturedSq;
    bool isNull;
};

extern uint64_t ZobPiece[12][64];
extern uint64_t ZobCastle[16];
extern uint64_t ZobEp[8];
extern uint64_t ZobSide;

void init_zobrist();

class Position {
public:
    Bitboard pieces[PIECE_TYPE_NB];
    Bitboard colors[COLOR_NB];
    int8_t board[64];
    int stm;
    int castling;
    int ep;
    int halfmove;
    int fullmove;
    int kingSq[COLOR_NB];
    uint64_t key;
    std::vector<StateInfo> history;
    std::vector<uint64_t> keyHistory;

    Position();
    void clear();
    bool set_fen(const std::string& fen);
    std::string fen() const;
    void startpos();

    Bitboard occupancy() const { return colors[WHITE] | colors[BLACK]; }
    Bitboard occupancy(int c) const { return colors[c]; }
    bool empty(int sq) const { return board[sq] < 0; }
    int piece_at(int sq) const { return board[sq]; }
    int king_square(int c) const { return kingSq[c]; }

    bool attacked(int sq, int by) const;
    bool in_check(int c) const;
    bool in_check() const { return in_check(stm); }
    bool has_non_pawn_material(int c) const { return (non_pawn_material(c) != 0); }
    int non_pawn_material(int c) const {
        return 320 * popcount(pieces[KNIGHT] & colors[c]) +
               330 * popcount(pieces[BISHOP] & colors[c]) +
               500 * popcount(pieces[ROOK] & colors[c]) +
               900 * popcount(pieces[QUEEN] & colors[c]);
    }

    void make_move(Move m);
    void unmake_move(Move m);
    void make_null();
    void unmake_null();

    bool is_legal(Move m);
    bool is_capture(Move m) const {
        return board[move_to(m)] >= 0 || move_flag(m) == MF_EP;
    }
    bool is_promotion(Move m) const { return move_promo(m) != 0; }

    bool is_repetition(int ply = 0) const;
    bool is_draw(int ply = 0) const;
    bool insufficient_material() const;

    uint64_t compute_key() const;
    uint64_t polyglot_key() const;
    bool validate() const;
};
