#include "board.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <cstring>
#include <mutex>
#include <sstream>

#include "movegen.hpp"

uint64_t ZobPiece[12][64];
uint64_t ZobCastle[16];
uint64_t ZobEp[8];
uint64_t ZobSide;

namespace {

std::array<int, 64> CastleMask;

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

std::once_flag g_zobristOnce;

void init_zobrist_impl() {
    CastleMask.fill(15);
    CastleMask[SQ_E1] = 12;
    CastleMask[SQ_A1] = 13;
    CastleMask[SQ_H1] = 14;
    CastleMask[SQ_E8] = 3;
    CastleMask[SQ_A8] = 7;
    CastleMask[SQ_H8] = 11;

    uint64_t seed = 0x1234567890ABCDEFULL;
    for (int p = 0; p < 12; ++p)
        for (int s = 0; s < 64; ++s) ZobPiece[p][s] = splitmix64(seed);
    for (int i = 0; i < 8; ++i) ZobEp[i] = splitmix64(seed);
    uint64_t castleBit[4];
    for (int i = 0; i < 4; ++i) castleBit[i] = splitmix64(seed);
    for (int m = 0; m < 16; ++m) {
        uint64_t h = 0;
        for (int b = 0; b < 4; ++b)
            if (m & (1 << b)) h ^= castleBit[b];
        ZobCastle[m] = h;
    }
    ZobSide = splitmix64(seed);
}

}  // namespace

void init_zobrist() { std::call_once(g_zobristOnce, init_zobrist_impl); }

Position::Position() { clear(); }

void Position::clear() {
    init_zobrist();
    std::memset(pieces, 0, sizeof(pieces));
    std::memset(colors, 0, sizeof(colors));
    std::memset(board, -1, sizeof(board));
    stm = WHITE;
    castling = 0;
    ep = -1;
    halfmove = 0;
    fullmove = 1;
    kingSq[WHITE] = kingSq[BLACK] = SQ_NONE;
    key = 0;
    history.clear();
    keyHistory.clear();
}

void Position::startpos() {
    set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

bool Position::set_fen(const std::string& fen) {
    clear();
    std::istringstream ss(fen);
    std::string boardStr, sideStr, castleStr, epStr;
    if (!(ss >> boardStr >> sideStr >> castleStr >> epStr)) return false;

    int rank = 7, file = 0;
    for (char c : boardStr) {
        if (c == '/') {
            --rank;
            file = 0;
            if (rank < 0) return false;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            file += c - '0';
        } else {
            int pc = -1;
            const int color = std::isupper(static_cast<unsigned char>(c)) ? WHITE : BLACK;
            switch (std::tolower(static_cast<unsigned char>(c))) {
                case 'p': pc = make_piece(color, PAWN); break;
                case 'n': pc = make_piece(color, KNIGHT); break;
                case 'b': pc = make_piece(color, BISHOP); break;
                case 'r': pc = make_piece(color, ROOK); break;
                case 'q': pc = make_piece(color, QUEEN); break;
                case 'k': pc = make_piece(color, KING); break;
                default: return false;
            }
            if (rank < 0 || file > 7) return false;
            const int sq = make_square(file, rank);
            board[sq] = int8_t(pc);
            pieces[piece_type(pc)] |= square_bb(sq);
            colors[color] |= square_bb(sq);
            if (piece_type(pc) == KING) kingSq[color] = sq;
            ++file;
        }
    }
    if (rank != 0 || kingSq[WHITE] == SQ_NONE || kingSq[BLACK] == SQ_NONE) return false;

    stm = (sideStr == "w") ? WHITE : BLACK;

    if (castleStr.find('K') != std::string::npos) castling |= WHITE_KING_SIDE;
    if (castleStr.find('Q') != std::string::npos) castling |= WHITE_QUEEN_SIDE;
    if (castleStr.find('k') != std::string::npos) castling |= BLACK_KING_SIDE;
    if (castleStr.find('q') != std::string::npos) castling |= BLACK_QUEEN_SIDE;

    if (epStr != "-" && epStr.size() >= 2) {
        const int f = epStr[0] - 'a';
        const int r = epStr[1] - '1';
        if (f < 0 || f > 7 || r < 0 || r > 7) return false;
        const int sq = make_square(f, r);
        // Normalise: only keep an ep square a pawn can actually capture on.
        if (PawnAttacks[stm][sq] & pieces[PAWN] & colors[stm ^ 1]) ep = sq;
    }

    int hm = 0, fm = 1;
    ss >> hm >> fm;
    halfmove = std::max(0, hm);
    fullmove = std::max(1, fm);

    key = compute_key();
    keyHistory.clear();
    keyHistory.push_back(key);
    history.clear();
    return true;
}

std::string Position::fen() const {
    std::string out;
    for (int r = 7; r >= 0; --r) {
        int emptyRun = 0;
        for (int f = 0; f < 8; ++f) {
            const int pc = board[make_square(f, r)];
            if (pc < 0) {
                ++emptyRun;
                continue;
            }
            if (emptyRun) {
                out += char('0' + emptyRun);
                emptyRun = 0;
            }
            static const char letters[] = "pnbrqk";
            char c = letters[piece_type(pc)];
            if (piece_color(pc) == WHITE) c = char(std::toupper(static_cast<unsigned char>(c)));
            out += c;
        }
        if (emptyRun) out += char('0' + emptyRun);
        if (r) out += '/';
    }
    out += ' ';
    out += (stm == WHITE ? 'w' : 'b');
    out += ' ';
    if (castling & WHITE_KING_SIDE) out += 'K';
    if (castling & WHITE_QUEEN_SIDE) out += 'Q';
    if (castling & BLACK_KING_SIDE) out += 'k';
    if (castling & BLACK_QUEEN_SIDE) out += 'q';
    if (!castling) out += '-';
    out += ' ';
    if (ep == -1) {
        out += '-';
    } else {
        out += char('a' + file_of(ep));
        out += char('1' + rank_of(ep));
    }
    out += ' ';
    out += std::to_string(halfmove);
    out += ' ';
    out += std::to_string(fullmove);
    return out;
}

bool Position::attacked(int sq, int by) const {
    if (PawnAttacks[by ^ 1][sq] & pieces[PAWN] & colors[by]) return true;
    if (KnightAttacks[sq] & pieces[KNIGHT] & colors[by]) return true;
    if (KingAttacks[sq] & pieces[KING] & colors[by]) return true;
    const Bitboard occ = occupancy();
    const Bitboard diag = pieces[BISHOP] | pieces[QUEEN];
    if (bishop_attacks(sq, occ) & diag & colors[by]) return true;
    const Bitboard orth = pieces[ROOK] | pieces[QUEEN];
    if (rook_attacks(sq, occ) & orth & colors[by]) return true;
    return false;
}

bool Position::in_check(int c) const {
    assert(kingSq[c] != SQ_NONE);
    return attacked(kingSq[c], c ^ 1);
}

void Position::make_move(Move m) {
    const int from = move_from(m);
    const int to = move_to(m);
    const int flag = move_flag(m);
    const int promo = move_promo(m);
    const int us = stm;
    const int them = us ^ 1;
    const int pc = board[from];
    assert(pc >= 0);
    const int pt = piece_type(pc);

    StateInfo st;
    st.key = key;
    st.castling = castling;
    st.ep = ep;
    st.halfmove = halfmove;
    st.captured = -1;
    st.capturedSq = -1;
    st.isNull = false;
    history.push_back(st);

    if (ep != -1) key ^= ZobEp[file_of(ep)];

    int captured = -1;
    int capturedSq = -1;
    if (flag == MF_EP) {
        capturedSq = (us == WHITE) ? to - 8 : to + 8;
        captured = board[capturedSq];
        assert(piece_type(captured) == PAWN);
    } else if (board[to] >= 0) {
        capturedSq = to;
        captured = board[to];
    }

    history.back().captured = captured;
    history.back().capturedSq = capturedSq;

    if (captured >= 0) {
        key ^= ZobPiece[captured][capturedSq];
        colors[them] ^= square_bb(capturedSq);
        pieces[piece_type(captured)] ^= square_bb(capturedSq);
        board[capturedSq] = -1;
    }

    key ^= ZobPiece[pc][from];
    colors[us] ^= square_bb(from) | square_bb(to);
    pieces[pt] ^= square_bb(from);
    board[from] = -1;

    if (promo) {
        const int npc = make_piece(us, promo);
        key ^= ZobPiece[npc][to];
        pieces[promo] ^= square_bb(to);
        board[to] = int8_t(npc);
    } else {
        key ^= ZobPiece[pc][to];
        pieces[pt] ^= square_bb(to);
        board[to] = int8_t(pc);
    }

    if (flag == MF_CASTLE) {
        int rfrom = SQ_H1, rto = SQ_F1;
        if (to == SQ_G8) { rfrom = SQ_H8; rto = SQ_F8; }
        else if (to == SQ_C8) { rfrom = SQ_A8; rto = SQ_D8; }
        else if (to == SQ_C1) { rfrom = SQ_A1; rto = SQ_D1; }
        const int rook = make_piece(us, ROOK);
        key ^= ZobPiece[rook][rfrom] ^ ZobPiece[rook][rto];
        colors[us] ^= square_bb(rfrom) | square_bb(rto);
        pieces[ROOK] ^= square_bb(rfrom) | square_bb(rto);
        board[rfrom] = -1;
        board[rto] = int8_t(rook);
    }

    if (pt == KING) kingSq[us] = to;

    halfmove = (pt == PAWN || captured >= 0) ? 0 : halfmove + 1;

    if (castling) {
        key ^= ZobCastle[castling];
        castling &= CastleMask[from] & CastleMask[to];
        key ^= ZobCastle[castling];
    }

    ep = -1;
    if (pt == PAWN && ((to - from) == 16 || (from - to) == 16)) {
        const int epsq = (from + to) / 2;
        if (PawnAttacks[us][epsq] & pieces[PAWN] & colors[them]) {
            ep = epsq;
            key ^= ZobEp[file_of(ep)];
        }
    }

    stm = them;
    key ^= ZobSide;
    if (us == BLACK) ++fullmove;
    keyHistory.push_back(key);
}

void Position::unmake_move(Move m) {
    const int from = move_from(m);
    const int to = move_to(m);
    const int flag = move_flag(m);
    const int promo = move_promo(m);

    const StateInfo st = history.back();
    history.pop_back();
    keyHistory.pop_back();

    stm ^= 1;
    const int us = stm;
    const int them = us ^ 1;
    if (stm == BLACK) --fullmove;

    if (flag == MF_CASTLE) {
        int rfrom = SQ_H1, rto = SQ_F1;
        if (to == SQ_G8) { rfrom = SQ_H8; rto = SQ_F8; }
        else if (to == SQ_C8) { rfrom = SQ_A8; rto = SQ_D8; }
        else if (to == SQ_C1) { rfrom = SQ_A1; rto = SQ_D1; }
        const int rook = make_piece(us, ROOK);
        colors[us] ^= square_bb(rfrom) | square_bb(rto);
        pieces[ROOK] ^= square_bb(rfrom) | square_bb(rto);
        board[rfrom] = int8_t(rook);
        board[rto] = -1;
    }

    const int pcNow = board[to];
    assert(pcNow >= 0);
    const int pieceOnTo = piece_type(pcNow);
    const int restoreType = promo ? PAWN : pieceOnTo;

    board[to] = -1;
    colors[us] ^= square_bb(to);
    pieces[pieceOnTo] ^= square_bb(to);

    const int orig = make_piece(us, restoreType);
    board[from] = int8_t(orig);
    colors[us] ^= square_bb(from);
    pieces[restoreType] ^= square_bb(from);
    if (restoreType == KING) kingSq[us] = from;

    if (st.captured >= 0) {
        board[st.capturedSq] = int8_t(st.captured);
        colors[them] ^= square_bb(st.capturedSq);
        pieces[piece_type(st.captured)] ^= square_bb(st.capturedSq);
    }

    castling = st.castling;
    ep = st.ep;
    halfmove = st.halfmove;
    key = st.key;
}

void Position::make_null() {
    StateInfo st;
    st.key = key;
    st.castling = castling;
    st.ep = ep;
    st.halfmove = halfmove;
    st.captured = -1;
    st.capturedSq = -1;
    st.isNull = true;
    history.push_back(st);

    if (ep != -1) key ^= ZobEp[file_of(ep)];
    ep = -1;
    stm ^= 1;
    key ^= ZobSide;
    keyHistory.push_back(key);
}

void Position::unmake_null() {
    const StateInfo st = history.back();
    history.pop_back();
    keyHistory.pop_back();
    stm ^= 1;
    key = st.key;
    castling = st.castling;
    ep = st.ep;
    halfmove = st.halfmove;
}

bool Position::is_legal(Move m) {
    Move list[MAX_MOVES];
    const int n = generate_legal(*this, list);
    for (int i = 0; i < n; ++i)
        if (list[i] == m) return true;
    return false;
}

bool Position::is_repetition(int ply) const {
    (void)ply;
    const int n = int(keyHistory.size());
    if (n < 3) return false;
    const int limit = std::min(halfmove, n - 1);
    const uint64_t cur = keyHistory[n - 1];
    for (int i = 2; i <= limit; i += 2)
        if (keyHistory[n - 1 - i] == cur) return true;
    return false;
}

bool Position::insufficient_material() const {
    if (pieces[PAWN] || pieces[ROOK] || pieces[QUEEN]) return false;
    const int wn = popcount(pieces[KNIGHT] & colors[WHITE]);
    const int wb = popcount(pieces[BISHOP] & colors[WHITE]);
    const int bn = popcount(pieces[KNIGHT] & colors[BLACK]);
    const int bb = popcount(pieces[BISHOP] & colors[BLACK]);
    if (wn + wb + bn + bb <= 1) return true;
    if (wn == 0 && bn == 0 && wb == 1 && bb == 1) {
        const int wc = lsb(pieces[BISHOP] & colors[WHITE]) ^ lsb(pieces[BISHOP] & colors[BLACK]);
        const bool sameColor = (((wc >> 3) ^ wc) & 1) == 0;
        if (sameColor) return true;
    }
    return false;
}

bool Position::is_draw(int ply) const {
    if (halfmove >= 100) return true;
    if (is_repetition(ply)) return true;
    if (insufficient_material()) return true;
    return false;
}

uint64_t Position::compute_key() const {
    uint64_t h = 0;
    for (int sq = 0; sq < 64; ++sq)
        if (board[sq] >= 0) h ^= ZobPiece[board[sq]][sq];
    h ^= ZobCastle[castling];
    if (ep != -1) h ^= ZobEp[file_of(ep)];
    if (stm == BLACK) h ^= ZobSide;
    return h;
}

uint64_t Position::polyglot_key() const {
    static uint64_t poly[781] = {
#include "polyglot_keys.inc"
    };
    uint64_t h = 0;
    for (int sq = 0; sq < 64; ++sq) {
        const int pc = board[sq];
        if (pc < 0) continue;
        const int idx = 64 * (piece_type(pc) * 2 + (piece_color(pc) == WHITE ? 1 : 0)) + sq;
        h ^= poly[idx];
    }
    if (castling & WHITE_KING_SIDE) h ^= poly[768];
    if (castling & WHITE_QUEEN_SIDE) h ^= poly[769];
    if (castling & BLACK_KING_SIDE) h ^= poly[770];
    if (castling & BLACK_QUEEN_SIDE) h ^= poly[771];
    if (ep != -1 && (PawnAttacks[stm][ep] & pieces[PAWN] & colors[stm ^ 1]))
        h ^= poly[772 + file_of(ep)];
    if (stm == WHITE) h ^= poly[780];
    return h;
}

bool Position::validate() const {
    Bitboard occ = 0;
    for (int c = 0; c < 2; ++c) {
        Bitboard unionBB = 0;
        for (int pt = 0; pt < 6; ++pt) {
            const Bitboard b = pieces[pt] & colors[c];
            unionBB |= b;
            assert(!(occ & b));
        }
        assert(unionBB == colors[c]);
        occ |= colors[c];
    }
    for (int sq = 0; sq < 64; ++sq) {
        [[maybe_unused]] const bool occBit = ((occ >> sq) & 1) != 0;
        if (board[sq] >= 0) {
            assert(occBit);
            assert(colors[piece_color(board[sq])] & square_bb(sq));
            assert(pieces[piece_type(board[sq])] & square_bb(sq));
        } else {
            assert(!occBit);
        }
    }
    assert(kingSq[WHITE] != SQ_NONE && kingSq[BLACK] != SQ_NONE);
    assert(board[kingSq[WHITE]] == make_piece(WHITE, KING));
    assert(board[kingSq[BLACK]] == make_piece(BLACK, KING));
    assert(compute_key() == key);
    return true;
}
