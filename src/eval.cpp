#include "eval.hpp"
#include "tuning.hpp"

#include <sstream>
#include <string>
#include <utility>
#include <vector>

EvalParams g_evalParams;

#include <algorithm>
#include <cstdlib>

namespace {

// PSTs are written from White's point of view with rank 8 first.
// White indexes them with (sq ^ 56), Black with (sq).
const int MgPst[6][64] = {
    // Pawn
    {
        0, 0, 0, 0, 0, 0, 0, 0,
        50, 50, 50, 50, 50, 50, 50, 50,
        10, 10, 20, 30, 30, 20, 10, 10,
        5, 5, 10, 25, 25, 10, 5, 5,
        0, 0, 0, 20, 20, 0, 0, 0,
        5, -5, -10, 0, 0, -10, -5, 5,
        5, 10, 10, -20, -20, 10, 10, 5,
        0, 0, 0, 0, 0, 0, 0, 0,
    },
    // Knight
    {
        -50, -40, -30, -30, -30, -30, -40, -50,
        -40, -20, 0, 0, 0, 0, -20, -40,
        -30, 0, 10, 15, 15, 10, 0, -30,
        -30, 5, 15, 20, 20, 15, 5, -30,
        -30, 0, 15, 20, 20, 15, 0, -30,
        -30, 5, 10, 15, 15, 10, 5, -30,
        -40, -20, 0, 5, 5, 0, -20, -40,
        -50, -40, -30, -30, -30, -30, -40, -50,
    },
    // Bishop
    {
        -20, -10, -10, -10, -10, -10, -10, -20,
        -10, 0, 0, 0, 0, 0, 0, -10,
        -10, 0, 5, 10, 10, 5, 0, -10,
        -10, 5, 5, 10, 10, 5, 5, -10,
        -10, 0, 10, 10, 10, 10, 0, -10,
        -10, 10, 10, 10, 10, 10, 10, -10,
        -10, 5, 0, 0, 0, 0, 5, -10,
        -20, -10, -10, -10, -10, -10, -10, -20,
    },
    // Rook
    {
        0, 0, 0, 0, 0, 0, 0, 0,
        5, 10, 10, 10, 10, 10, 10, 5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        0, 0, 0, 5, 5, 0, 0, 0,
    },
    // Queen
    {
        -20, -10, -10, -5, -5, -10, -10, -20,
        -10, 0, 0, 0, 0, 0, 0, -10,
        -10, 0, 5, 5, 5, 5, 0, -10,
        -5, 0, 5, 5, 5, 5, 0, -5,
        0, 0, 5, 5, 5, 5, 0, -5,
        -10, 5, 5, 5, 5, 5, 0, -10,
        -10, 0, 5, 0, 0, 0, 0, -10,
        -20, -10, -10, -5, -5, -10, -10, -20,
    },
    // King (middlegame)
    {
        -30, -40, -40, -50, -50, -40, -40, -30,
        -30, -40, -40, -50, -50, -40, -40, -30,
        -30, -40, -40, -50, -50, -40, -40, -30,
        -30, -40, -40, -50, -50, -40, -40, -30,
        -20, -30, -30, -40, -40, -30, -30, -20,
        -10, -20, -20, -20, -20, -20, -20, -10,
        20, 20, 0, 0, 0, 0, 20, 20,
        20, 30, 10, 0, 0, 10, 30, 20,
    },
};

const int EgPst[6][64] = {
    // Pawn
    {
        0, 0, 0, 0, 0, 0, 0, 0,
        90, 90, 90, 90, 90, 90, 90, 90,
        55, 55, 55, 55, 55, 55, 55, 55,
        35, 35, 35, 35, 35, 35, 35, 35,
        20, 20, 25, 30, 30, 25, 20, 20,
        8, 8, 12, 18, 18, 12, 8, 8,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
    },
    // Knight
    {
        -50, -30, -20, -20, -20, -20, -30, -50,
        -30, -10, 0, 0, 0, 0, -10, -30,
        -20, 0, 10, 15, 15, 10, 0, -20,
        -20, 5, 15, 20, 20, 15, 5, -20,
        -20, 0, 15, 20, 20, 15, 0, -20,
        -20, 5, 10, 15, 15, 10, 5, -20,
        -30, -10, 0, 5, 5, 0, -10, -30,
        -50, -30, -20, -20, -20, -20, -30, -50,
    },
    // Bishop
    {
        -20, -10, -10, -10, -10, -10, -10, -20,
        -10, 0, 0, 0, 0, 0, 0, -10,
        -10, 0, 5, 10, 10, 5, 0, -10,
        -10, 5, 5, 10, 10, 5, 5, -10,
        -10, 0, 10, 10, 10, 10, 0, -10,
        -10, 10, 10, 10, 10, 10, 10, -10,
        -10, 5, 0, 0, 0, 0, 5, -10,
        -20, -10, -10, -10, -10, -10, -10, -20,
    },
    // Rook
    {
        0, 0, 0, 0, 0, 0, 0, 0,
        5, 10, 10, 10, 10, 10, 10, 5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        -5, 0, 0, 0, 0, 0, 0, -5,
        0, 0, 0, 5, 5, 0, 0, 0,
    },
    // Queen
    {
        -20, -10, -10, -5, -5, -10, -10, -20,
        -10, 0, 0, 0, 0, 0, 0, -10,
        -10, 0, 5, 5, 5, 5, 0, -10,
        -5, 0, 5, 5, 5, 5, 0, -5,
        0, 0, 5, 5, 5, 5, 0, -5,
        -10, 5, 5, 5, 5, 5, 0, -10,
        -10, 0, 5, 0, 0, 0, 0, -10,
        -20, -10, -10, -5, -5, -10, -10, -20,
    },
    // King (endgame)
    {
        -50, -40, -30, -20, -20, -30, -40, -50,
        -30, -20, -10, 0, 0, -10, -20, -30,
        -30, -10, 20, 30, 30, 20, -10, -30,
        -30, -10, 30, 40, 40, 30, -10, -30,
        -30, -10, 30, 40, 40, 30, -10, -30,
        -30, -10, 20, 30, 30, 20, -10, -30,
        -30, -30, 0, 0, 0, 0, -30, -30,
        -50, -30, -30, -30, -30, -30, -30, -50,
    },
};

const int MgValue[6] = {100, 320, 335, 500, 950, 0};
const int EgValue[6] = {120, 300, 320, 530, 980, 0};

inline int mg_value(int pt) {
    switch (pt) {
        case PAWN: return g_evalParams.pawn;
        case KNIGHT: return g_evalParams.knight;
        case BISHOP: return g_evalParams.bishop;
        case ROOK: return g_evalParams.rook;
        case QUEEN: return g_evalParams.queen;
        default: return 0;
    }
}
inline int eg_value(int pt) {
    switch (pt) {
        case PAWN: return g_evalParams.pawn + 20;
        case KNIGHT: return g_evalParams.knight - 20;
        case BISHOP: return g_evalParams.bishop - 15;
        case ROOK: return g_evalParams.rook + 30;
        case QUEEN: return g_evalParams.queen + 30;
        default: return 0;
    }
}

const int PassedMg[8] = {0, 5, 10, 20, 35, 60, 100, 0};
const int PassedEg[8] = {0, 10, 20, 35, 60, 100, 160, 0};

Bitboard FileBB[8];
Bitboard FileSpan[8];
Bitboard AheadBB[2][64];

struct EvalInit {
    EvalInit() {
        for (int f = 0; f < 8; ++f) FileBB[f] = FILE_A_BB << f;
        for (int f = 0; f < 8; ++f) {
            FileSpan[f] = FileBB[f];
            if (f > 0) FileSpan[f] |= FileBB[f - 1];
            if (f < 7) FileSpan[f] |= FileBB[f + 1];
        }
        for (int sq = 0; sq < 64; ++sq) {
            Bitboard up = 0, down = 0;
            for (int r = rank_of(sq) + 1; r < 8; ++r) up |= RANK_1_BB << (8 * r);
            for (int r = rank_of(sq) - 1; r >= 0; --r) down |= RANK_1_BB << (8 * r);
            AheadBB[WHITE][sq] = up;
            AheadBB[BLACK][sq] = down;
        }
    }
} g_evalInit;

inline int relIndex(int c, int sq) { return c == WHITE ? (sq ^ 56) : sq; }

}  // namespace

void init_eval() { (void)g_evalInit; }

bool g_evalMaterialOnly = false;

int evaluate_white(const Position& pos) {
    // Evaluate from White's point of view without the tempo bonus; used by the
    // weight tuner so that both colours are fitted on the same scale.
    const int s = evaluate(pos);
    return pos.stm == WHITE ? s - g_evalParams.tempo : -(s - g_evalParams.tempo);
}
void set_eval_material_only(bool on) { g_evalMaterialOnly = on; }
bool eval_material_only() { return g_evalMaterialOnly; }

int evaluate(const Position& pos) {
    if (g_evalMaterialOnly) {
        const int mv[6] = {g_evalParams.pawn, g_evalParams.knight, g_evalParams.bishop,
                           g_evalParams.rook, g_evalParams.queen, 0};
        int s = 0;
        for (int pt = 0; pt < 5; ++pt) {
            s += mv[pt] * (popcount(pos.pieces[pt] & pos.colors[WHITE]) -
                           popcount(pos.pieces[pt] & pos.colors[BLACK]));
        }
        return (pos.stm == WHITE ? s : -s) + 10;
    }
    int mg[2] = {0, 0};
    int eg[2] = {0, 0};
    int phase = 0;
    const Bitboard occ = pos.occupancy();
    const Bitboard pawnsW = pos.pieces[PAWN] & pos.colors[WHITE];
    const Bitboard pawnsB = pos.pieces[PAWN] & pos.colors[BLACK];
    const Bitboard pawns[2] = {pawnsW, pawnsB};
    int pawnCount[2][8] = {};

    for (int c = 0; c < 2; ++c) {
        Bitboard b = pawns[c];
        while (b) pawnCount[c][file_of(pop_lsb(b))]++;
    }

    for (int c = 0; c < 2; ++c) {
        const int them = c ^ 1;
        const Bitboard own = pos.colors[c];

        for (int pt = 0; pt < 6; ++pt) {
            Bitboard b = pos.pieces[pt] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const int idx = relIndex(c, sq);
                mg[c] += mg_value(pt) + MgPst[pt][idx];
                eg[c] += eg_value(pt) + EgPst[pt][idx];
            }
        }

        // Mobility.
        {
            Bitboard b = pos.pieces[KNIGHT] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const int m = popcount(KnightAttacks[sq] & ~own);
                mg[c] += g_evalParams.mobilityKnight * m;
                eg[c] += g_evalParams.mobilityKnight * m;
            }
            b = pos.pieces[BISHOP] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const int m = popcount(bishop_attacks(sq, occ) & ~own);
                mg[c] += g_evalParams.mobilityBishop * m;
                eg[c] += g_evalParams.mobilityBishop * m;
            }
            b = pos.pieces[ROOK] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const int m = popcount(rook_attacks(sq, occ) & ~own);
                mg[c] += g_evalParams.mobilityRook * m;
                eg[c] += (g_evalParams.mobilityRook + 1) * m;
            }
            b = pos.pieces[QUEEN] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const int m = popcount(queen_attacks(sq, occ) & ~own);
                mg[c] += g_evalParams.mobilityQueen * m;
                eg[c] += (g_evalParams.mobilityQueen + 1) * m;
            }
        }

        if (popcount(pos.pieces[BISHOP] & own) >= 2) {
            mg[c] += g_evalParams.bishopPairMg;
            eg[c] += g_evalParams.bishopPairEg;
        }

        // Pawn structure.
        {
            Bitboard b = pawns[c];
            const Bitboard enemyPawns = pawns[them];
            while (b) {
                const int sq = pop_lsb(b);
                const int f = file_of(sq);
                const int r = relative_rank(c, sq);
                if (pawnCount[c][f] > 1) {
                    mg[c] += g_evalParams.doubledPawnMg;
                    eg[c] += g_evalParams.doubledPawnEg;
                }
                const bool isolated = (f == 0 || pawnCount[c][f - 1] == 0) &&
                                      (f == 7 || pawnCount[c][f + 1] == 0);
                if (isolated) {
                    mg[c] += g_evalParams.isolatedPawnMg;
                    eg[c] += g_evalParams.isolatedPawnEg;
                }
                if (!(enemyPawns & FileSpan[f] & AheadBB[c][sq])) {
                    mg[c] += PassedMg[r] * g_evalParams.passedMg / 100;
                    eg[c] += PassedEg[r] * g_evalParams.passedEg / 160;
                }
            }
        }

        // Rook placement.
        {
            Bitboard b = pos.pieces[ROOK] & own;
            while (b) {
                const int sq = pop_lsb(b);
                const Bitboard fb = FileBB[file_of(sq)];
                if (!(pos.pieces[PAWN] & fb)) {
                    mg[c] += g_evalParams.rookOpenFile;
                    eg[c] += g_evalParams.rookOpenFile / 2;
                } else if (!(pawns[c] & fb)) {
                    mg[c] += g_evalParams.rookSemiOpen;
                    eg[c] += g_evalParams.rookSemiOpen / 2;
                }
                if (relative_rank(c, sq) == 6) {
                    mg[c] += g_evalParams.rookSeventh;
                    eg[c] += g_evalParams.rookSeventh / 2;
                }
            }
        }

        // King safety (shield + open files near the king), middlegame only.
        {
            const int ksq = pos.kingSq[c];
            const int f = file_of(ksq), r = rank_of(ksq);
            const int dir = (c == WHITE) ? 1 : -1;
            int shield = 0;
            for (int df = -1; df <= 1; ++df) {
                const int nf = f + df;
                if (nf < 0 || nf > 7) continue;
                for (int dr = 1; dr <= 2; ++dr) {
                    const int nr = r + dr * dir;
                    if (nr < 0 || nr > 7) continue;
                    if (pos.board[make_square(nf, nr)] == make_piece(c, PAWN)) {
                        ++shield;
                        break;
                    }
                }
            }
            mg[c] -= (3 - shield) * g_evalParams.kingShieldMg;
            for (int df = -1; df <= 1; ++df) {
                const int nf = f + df;
                if (nf < 0 || nf > 7) continue;
                if (!(pawns[c] & FileBB[nf])) mg[c] -= g_evalParams.kingOpenFileMg;
            }
        }

        phase += 4 * popcount(pos.pieces[QUEEN] & own) +
                 2 * popcount(pos.pieces[ROOK] & own) +
                 2 * popcount(pos.pieces[BISHOP] & own) +
                 popcount(pos.pieces[KNIGHT] & own);
    }

    if (phase > 24) phase = 24;
    const int score = ((mg[WHITE] - mg[BLACK]) * phase + (eg[WHITE] - eg[BLACK]) * (24 - phase)) / 24;
    return (pos.stm == WHITE ? score : -score) + g_evalParams.tempo;
}

std::vector<std::pair<std::string, int*>> eval_param_refs() {
    EvalParams& p = g_evalParams;
    return {
        {"Pawn", &p.pawn}, {"Knight", &p.knight}, {"Bishop", &p.bishop},
        {"Rook", &p.rook}, {"Queen", &p.queen},
        {"BishopPairMg", &p.bishopPairMg}, {"BishopPairEg", &p.bishopPairEg},
        {"MobilityKnight", &p.mobilityKnight}, {"MobilityBishop", &p.mobilityBishop},
        {"MobilityRook", &p.mobilityRook}, {"MobilityQueen", &p.mobilityQueen},
        {"DoubledPawnMg", &p.doubledPawnMg}, {"DoubledPawnEg", &p.doubledPawnEg},
        {"IsolatedPawnMg", &p.isolatedPawnMg}, {"IsolatedPawnEg", &p.isolatedPawnEg},
        {"RookOpenFile", &p.rookOpenFile}, {"RookSemiOpen", &p.rookSemiOpen},
        {"RookSeventh", &p.rookSeventh},
        {"KingShieldMg", &p.kingShieldMg}, {"KingOpenFileMg", &p.kingOpenFileMg},
        {"PassedMg", &p.passedMg}, {"PassedEg", &p.passedEg}, {"Tempo", &p.tempo},
    };
}

std::string eval_params_string() {
    std::ostringstream ss;
    bool first = true;
    for (auto& [name, ptr] : eval_param_refs()) {
        if (!first) ss << ',';
        first = false;
        ss << name << '=' << *ptr;
    }
    return ss.str();
}

bool set_eval_params(const std::string& s) {
    auto refs = eval_param_refs();
    size_t pos = 0;
    while (pos < s.size()) {
        size_t comma = s.find(',', pos);
        std::string part = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        pos = (comma == std::string::npos) ? s.size() : comma + 1;
        const size_t eq = part.find('=');
        if (eq == std::string::npos) continue;
        const std::string name = part.substr(0, eq);
        const int value = std::atoi(part.c_str() + eq + 1);
        for (auto& [n, ptr] : refs)
            if (n == name) *ptr = value;
    }
    return true;
}
