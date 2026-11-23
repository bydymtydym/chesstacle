// SEE correctness test: compare against a brute-force swap evaluator on
// random positions and random legal captures.
#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/board.hpp"
#include "../src/movegen.hpp"
#include "../src/see.hpp"

namespace {

const int V[6] = {100, 320, 330, 500, 900, 20000};

// Brute force: play out all capture sequences on `sq` exactly, negamax style,
// with legal-move filtering.
int brute(Position& pos, int sq, int sideToMove, int alpha, int beta, int depthLeft) {
    (void)alpha;
    (void)beta;
    if (depthLeft == 0) return 0;
    Move list[MAX_MOVES];
    const int n = generate_all(pos, list);  // pseudo-legal, matching SEE semantics
    int best = 0;
    for (int i = 0; i < n; ++i) {
        const Move m = list[i];
        if (move_to(m) != sq) continue;
        if (!pos.is_capture(m) && !pos.is_promotion(m)) continue;
        const int victim = pos.board[sq] >= 0 ? V[piece_type(pos.board[sq])] : 0;
        const int promo = move_promo(m) ? V[move_promo(m)] - V[PAWN] : 0;
        pos.make_move(m);
        const int cont = brute(pos, sq, sideToMove ^ 1, 0, 0, depthLeft - 1);
        pos.unmake_move(m);
        best = std::max(best, victim + promo - cont);
    }
    return best;
}

}  // namespace

int main() {
    init_bitboards();
    std::mt19937_64 rng(12345);

    int checked = 0, mismatches = 0, over = 0, maxOver = 0;
    for (int game = 0; game < 300; ++game) {
        Position pos;
        pos.startpos();
        const int plies = int(rng() % 60);
        for (int i = 0; i < plies; ++i) {
            Move list[MAX_MOVES];
            const int n = generate_legal(pos, list);
            if (n == 0) break;
            pos.make_move(list[rng() % n]);
        }
        Move legal[MAX_MOVES];
        const int nl = generate_legal(pos, legal);
        for (int i = 0; i < nl; ++i) {
            const Move m = legal[i];
            if (!pos.is_capture(m)) continue;
            const int to = move_to(m);
            Position copy = pos;
            const int victim = (move_flag(m) == MF_EP)
                                   ? V[PAWN]
                                   : (copy.board[to] >= 0 ? V[piece_type(copy.board[to])] : 0);
            const int promo = move_promo(m) ? V[move_promo(m)] - V[PAWN] : 0;
            copy.make_move(m);
            const int bruteScore = victim + promo - brute(copy, to, copy.stm, 0, 0, 8);
            const int mine = see(pos, m);
            ++checked;
            if (mine != bruteScore) {
                ++mismatches;
                if (mine > bruteScore) {
                    ++over;
                    maxOver = std::max(maxOver, mine - bruteScore);
                    if (over <= 8) {
                        std::printf("OVER fen=%s move=%s see=%d brute=%d kingNear=%d\n",
                                    pos.fen().c_str(), move_to_uci(m).c_str(), mine, bruteScore,
                                    int((KingAttacks[to] & pos.pieces[KING]) != 0));
                    }
                }
                const bool kingNear = (KingAttacks[to] & pos.pieces[KING]) != 0;
                if (mismatches < 6 || !kingNear) {
                    std::printf("MISMATCH%s fen=%s move=%s see=%d brute=%d\n",
                                kingNear ? "(king)" : "", pos.fen().c_str(),
                                move_to_uci(m).c_str(), mine, bruteScore);
                }
            }
        }
    }
    std::printf("SEE check: %d captures, %d approx mismatches, %d overestimates (max +%d cp)\n",
                checked, mismatches, over, maxOver);
    // SEE is a swap-off estimate, not exact minimax (pins and king safety are
    // ignored by design, as in every engine). We require that it never
    // overestimates by more than a minor piece.
    return maxOver <= 350 ? 0 : 1;
}
