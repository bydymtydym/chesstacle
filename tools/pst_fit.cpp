// PST fitting: coordinate descent on the piece-square tables themselves.
//
// The tables are parameterised by 32 squares per piece type (files a-d) and
// mirrored horizontally, which halves the parameter count and enforces the
// symmetry a chess board actually has. Fitting starts from the shipped tables
// and is regularised towards them, so the result stays smooth and cannot drift
// into overfitted noise.
//
//   ./build/pst_fit tests/eval_big.txt            # fit and report
//   ./build/pst_fit tests/eval_big.txt --write    # also rewrite src/pst_tables.inc
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "../src/board.hpp"
#include "../src/eval.hpp"

extern int MgPst[6][64];
extern int EgPst[6][64];

namespace {

struct Sample {
    Position pos;
    int target;
};

const int Mirror[64] = {
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
    0, 1, 2, 3, 3, 2, 1, 0,
};

int MgBase[6][32];
int EgBase[6][32];
int MgCur[6][32];
int EgCur[6][32];

double loss(double diff, double delta) {
    const double a = std::fabs(diff);
    return a <= delta ? 0.5 * diff * diff : delta * (a - 0.5 * delta);
}

double objective(const std::vector<Sample>& data, double regWeight, double* plain = nullptr) {
    double total = 0.0;
    for (const Sample& s : data) {
        const double diff = double(evaluate_white(s.pos) - s.target);
        total += loss(diff, 100.0);
    }
    const double plainLoss = total / double(data.size());
    double reg = 0.0;
    int n = 0;
    for (int pt = 0; pt < 6; ++pt)
        for (int i = 0; i < 32; ++i) {
            const double dm = double(MgCur[pt][i] - MgBase[pt][i]);
            const double de = double(EgCur[pt][i] - EgBase[pt][i]);
            reg += dm * dm + de * de;
            n += 2;
        }
    reg /= double(n);
    if (plain) *plain = plainLoss;
    return plainLoss + regWeight * reg;
}

// Square index inside the 32-entry half-table: file 0..3, rank 0..7.
inline int half_index(int sq) { return (sq & 7) < 4 ? (sq & 7) + 8 * (sq >> 3) : (7 - (sq & 7)) + 8 * (sq >> 3); }

void apply_tables_fast() {
    for (int pt = 0; pt < 6; ++pt) {
        for (int sq = 0; sq < 64; ++sq) {
            const int h = half_index(sq);
            MgPst[pt][sq] = MgCur[pt][h];
            EgPst[pt][sq] = EgCur[pt][h];
        }
    }
}

const char* PieceNames[6] = {"Pawn", "Knight", "Bishop", "Rook", "Queen", "King"};

void read_tables() {
    for (int pt = 0; pt < 6; ++pt)
        for (int sq = 0; sq < 64; ++sq) {
            const int h = half_index(sq);
            MgCur[pt][h] = MgPst[pt][sq];
            EgCur[pt][h] = EgPst[pt][sq];
            MgBase[pt][h] = MgPst[pt][sq];
            EgBase[pt][h] = EgPst[pt][sq];
        }
}

bool write_include(const char* path) {
    FILE* f = std::fopen(path, "w");
    if (!f) return false;
    std::fprintf(f, "// Piece-square tables fitted by tools/pst_fit.cpp from a supervised\n"
                    "// dataset (positions scored by Stockfish). See docs/experiments.md.\n"
                    "#pragma once\n\n");
    for (int which = 0; which < 2; ++which) {
        std::fprintf(f, "int %sPst[6][64] = {\n",
                     which == 0 ? "Mg" : "Eg");
        for (int pt = 0; pt < 6; ++pt) {
            std::fprintf(f, "    // %s (%s)\n    {\n", PieceNames[pt],
                         which == 0 ? "middlegame" : "endgame");
            for (int r = 7; r >= 0; --r) {
                std::fprintf(f, "        ");
                for (int c = 0; c < 8; ++c) {
                    const int sq = r * 8 + c;
                    std::fprintf(f, "%4d,", which == 0 ? MgPst[pt][sq] : EgPst[pt][sq]);
                }
                std::fprintf(f, "\n");
            }
            std::fprintf(f, "    },\n");
        }
        std::fprintf(f, "};\n\n");
    }
    std::fclose(f);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    init_bitboards();
    init_eval();

    const char* path = argc > 1 ? argv[1] : "tests/eval_big.txt";
    bool write = false;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--write") == 0) write = true;
    double regWeight = 0.02;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--reg") == 0) regWeight = std::atof(argv[i + 1]);

    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", path);
        return 2;
    }

    std::vector<Sample> all;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t cut = line.rfind('|');
        if (cut == std::string::npos) continue;
        Sample s;
        if (!s.pos.set_fen(line.substr(0, cut))) continue;
        s.target = std::atoi(line.c_str() + cut + 1);
        all.push_back(std::move(s));
    }
    std::printf("samples %zu\n", all.size());
    if (all.size() < 100) return 2;

    // Deterministic split: every 5th sample is held out for validation.
    std::vector<Sample> train, valid;
    for (size_t i = 0; i < all.size(); ++i)
        ((i % 5 == 4) ? valid : train).push_back(std::move(all[i]));
    std::printf("train %zu  valid %zu\n\n", train.size(), valid.size());

    read_tables();
    apply_tables_fast();

    double plainTrain = 0.0, plainValid = 0.0;
    double best = objective(train, regWeight, &plainTrain);
    objective(valid, 0.0, &plainValid);
    std::printf("baseline: train %.1f  valid %.1f  (objective %.1f, reg %.3f)\n", plainTrain,
                plainValid, best, regWeight);

    const int steps[] = {6, 4, 3, 2, 1};
    for (int pass = 0; pass < 3; ++pass) {
        int changed = 0;
        for (int pt = 0; pt < 6; ++pt) {
            for (int which = 0; which < 2; ++which) {
                int* table = (which == 0) ? MgCur[pt] : EgCur[pt];
                for (int h = 0; h < 32; ++h) {
                    for (int step : steps) {
                        for (;;) {
                            const int current = table[h];
                            int bestValue = current;
                            double bestLoss = best;
                            for (int dir = -1; dir <= 1; dir += 2) {
                                const int candidate = current + dir * step;
                                if (candidate < -250 || candidate > 250) continue;
                                table[h] = candidate;
                                apply_tables_fast();
                                const double value = objective(train, regWeight);
                                if (value < bestLoss - 1e-9) {
                                    bestLoss = value;
                                    bestValue = candidate;
                                }
                            }
                            table[h] = bestValue;
                            apply_tables_fast();
                            if (bestValue == current) break;
                            best = bestLoss;
                            ++changed;
                        }
                    }
                }
            }
            std::printf("  fitted %-7s (pass %d)\n", PieceNames[pt], pass + 1);
            std::fflush(stdout);
        }
        double passTrain = 0.0, passValid = 0.0;
        objective(train, 0.0, &passTrain);
        objective(valid, 0.0, &passValid);
        std::printf("pass %d: %d updates, train %.1f  valid %.1f\n\n", pass + 1, changed,
                    passTrain, passValid);
        if (changed == 0) break;
    }

    double tr = 0.0, va = 0.0;
    objective(train, 0.0, &tr);
    objective(valid, 0.0, &va);
    std::printf("\nfinal: train %.1f  valid %.1f\n", tr, va);
    std::printf("baseline valid %.1f -> final valid %.1f (%+.1f%%)\n", plainValid, va,
                (va - plainValid) / std::max(1.0, plainValid) * 100.0);

    if (write) {
        if (write_include("src/pst_tables.inc"))
            std::printf("wrote src/pst_tables.inc\n");
        else
            std::printf("could not write src/pst_tables.inc\n");
    }
    return 0;
}
