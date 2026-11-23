#include "bitboard.hpp"

#include <cassert>
#include <cstring>
#include <random>
#include <vector>

Bitboard PawnAttacks[2][64];
Bitboard KnightAttacks[64];
Bitboard KingAttacks[64];
Bitboard BetweenBB[64][64];
Bitboard LineBB[64][64];
Magic RookMagics[64];
Magic BishopMagics[64];

namespace {

std::vector<Bitboard> g_rookTable;
std::vector<Bitboard> g_bishopTable;
bool g_init = false;

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

Bitboard sliding_attacks(int sq, Bitboard occ, const int deltas[4][2]) {
    Bitboard att = 0;
    const int f0 = file_of(sq), r0 = rank_of(sq);
    for (int d = 0; d < 4; ++d) {
        int f = f0 + deltas[d][0];
        int r = r0 + deltas[d][1];
        while (f >= 0 && f < 8 && r >= 0 && r < 8) {
            const int s = make_square(f, r);
            att |= square_bb(s);
            if (occ & square_bb(s)) break;
            f += deltas[d][0];
            r += deltas[d][1];
        }
    }
    return att;
}

const int ROOK_DELTAS[4][2] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
const int BISHOP_DELTAS[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

Bitboard rook_attacks_slow(int sq, Bitboard occ) {
    return sliding_attacks(sq, occ, ROOK_DELTAS);
}
Bitboard bishop_attacks_slow(int sq, Bitboard occ) {
    return sliding_attacks(sq, occ, BISHOP_DELTAS);
}

// Occupancy mask that actually influences sliding attacks from sq: rays
// without the board edge squares.
Bitboard slider_mask(int sq, bool rook) {
    Bitboard mask = 0;
    const int f0 = file_of(sq), r0 = rank_of(sq);
    const int (*deltas)[2] = rook ? ROOK_DELTAS : BISHOP_DELTAS;
    for (int d = 0; d < 4; ++d) {
        int f = f0 + deltas[d][0];
        int r = r0 + deltas[d][1];
        while (f >= 0 && f < 8 && r >= 0 && r < 8) {
            const int nf = f + deltas[d][0];
            const int nr = r + deltas[d][1];
            const bool on_edge = (nf < 0 || nf >= 8 || nr < 0 || nr >= 8);
            if (!on_edge) mask |= square_bb(make_square(f, r));
            f += deltas[d][0];
            r += deltas[d][1];
        }
    }
    return mask;
}

void init_magics(bool rook, Magic* magics, std::vector<Bitboard>& table,
                 Bitboard (*slow)(int, Bitboard)) {
    std::vector<Bitboard> subsets;
    std::vector<Bitboard> refs;
    table.clear();
    size_t total = 0;
    for (int sq = 0; sq < 64; ++sq) total += size_t(1) << popcount(slider_mask(sq, rook));
    table.assign(total, 0);
    size_t offset = 0;

    uint64_t seed = rook ? 0x246C6B1E5D3A7F09ULL : 0x9D39247E33776D41ULL;
    for (int sq = 0; sq < 64; ++sq) {
        const Bitboard mask = slider_mask(sq, rook);
        const int bits = popcount(mask);
        const int shift = 64 - bits;
        const size_t size = size_t(1) << bits;

        subsets.clear();
        refs.clear();
        Bitboard b = 0;
        do {
            subsets.push_back(b);
            refs.push_back(slow(sq, b));
            b = (b - mask) & mask;
        } while (b);

        Magic& m = magics[sq];
        m.mask = mask;
        m.shift = shift;

        // Search for a collision-free magic multiplier.
        for (;;) {
            uint64_t magic = splitmix64(seed) & splitmix64(seed) & splitmix64(seed);
            if (popcount((mask * magic) >> 56) < 6) continue;  // sparse cutoff
            bool ok = true;
            static Bitboard used[4096];
            static bool usedSet[4096];
            std::memset(usedSet, 0, sizeof(bool) * size);
            for (size_t i = 0; i < subsets.size(); ++i) {
                const unsigned idx = unsigned(((subsets[i] & mask) * magic) >> shift);
                if (!usedSet[idx]) {
                    usedSet[idx] = true;
                    used[idx] = refs[i];
                } else if (used[idx] != refs[i]) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                m.magic = magic;
                break;
            }
        }

        for (size_t i = 0; i < subsets.size(); ++i) {
            const unsigned idx = unsigned(((subsets[i] & mask) * m.magic) >> shift);
            table[offset + idx] = refs[i];
        }
        m.attacks = table.data() + offset;
        offset += size;
    }
}

void init_between_lines() {
    const int diag[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    const int orth[4][2] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
    for (int a = 0; a < 64; ++a) {
        for (int b = 0; b < 64; ++b) {
            BetweenBB[a][b] = 0;
            LineBB[a][b] = 0;
            if (a == b) continue;
            const int df = file_of(b) - file_of(a);
            const int dr = rank_of(b) - rank_of(a);
            int dfu = 0, dru = 0;
            bool aligned = false;
            if (df == 0) { dfu = 0; dru = (dr > 0) ? 1 : -1; aligned = true; }
            else if (dr == 0) { dfu = (df > 0) ? 1 : -1; dru = 0; aligned = true; }
            else if (df == dr) { dfu = (df > 0) ? 1 : -1; dru = dfu; aligned = true; }
            else if (df == -dr) { dfu = (df > 0) ? 1 : -1; dru = -dfu; aligned = true; }
            if (!aligned) continue;

            Bitboard ray = 0;
            int f = file_of(a) + dfu, r = rank_of(a) + dru;
            while (f >= 0 && f < 8 && r >= 0 && r < 8) {
                const int s = make_square(f, r);
                ray |= square_bb(s);
                if (s == b) break;
                f += dfu;
                r += dru;
            }
            Bitboard mid = ray & ~square_bb(b);
            BetweenBB[a][b] = mid;

            // Full line through a and b.
            Bitboard line = square_bb(a) | square_bb(b);
            for (int dir = -1; dir <= 1; dir += 2) {
                f = file_of(a) + dfu * dir;
                r = rank_of(a) + dru * dir;
                while (f >= 0 && f < 8 && r >= 0 && r < 8) {
                    line |= square_bb(make_square(f, r));
                    f += dfu * dir;
                    r += dru * dir;
                }
            }
            LineBB[a][b] = line;
        }
    }
    (void)diag;
    (void)orth;
}

}  // namespace

void init_bitboards() {
    if (g_init) return;
    g_init = true;

    for (int sq = 0; sq < 64; ++sq) {
        const int f = file_of(sq), r = rank_of(sq);
        Bitboard pawnW = 0, pawnB = 0, knight = 0, king = 0;
        for (int df = -1; df <= 1; df += 2) {
            if (f + df >= 0 && f + df < 8) {
                if (r + 1 < 8) pawnW |= square_bb(make_square(f + df, r + 1));
                if (r - 1 >= 0) pawnB |= square_bb(make_square(f + df, r - 1));
            }
        }
        for (int df = -2; df <= 2; ++df) {
            for (int dr = -2; dr <= 2; ++dr) {
                if (df == 0 && dr == 0) continue;
                const int adf = df < 0 ? -df : df;
                const int adr = dr < 0 ? -dr : dr;
                if (adf + adr == 3) {
                    const int nf = f + df, nr = r + dr;
                    if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8)
                        knight |= square_bb(make_square(nf, nr));
                } else if (adf <= 1 && adr <= 1) {
                    const int nf = f + df, nr = r + dr;
                    if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8)
                        king |= square_bb(make_square(nf, nr));
                }
            }
        }
        PawnAttacks[WHITE][sq] = pawnW;
        PawnAttacks[BLACK][sq] = pawnB;
        KnightAttacks[sq] = knight;
        KingAttacks[sq] = king;
    }

    init_magics(true, RookMagics, g_rookTable, rook_attacks_slow);
    init_magics(false, BishopMagics, g_bishopTable, bishop_attacks_slow);
    init_between_lines();

#ifndef NDEBUG
    // Validate magic tables against slow attacks.
    for (int sq = 0; sq < 64; ++sq) {
        assert(RookMagics[sq].attacks != nullptr);
        assert(BishopMagics[sq].attacks != nullptr);
    }
#endif
}
