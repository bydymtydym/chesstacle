// Evaluation weight tuner: coordinate descent on a supervised dataset of
// positions with reference (Stockfish) scores. Own optimisation routine.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/board.hpp"
#include "../src/eval.hpp"
#include "../src/tuning.hpp"

namespace {

struct Sample {
    Position pos;
    int target;
    int phase;
};

double loss(double diff, double delta) {
    const double a = std::fabs(diff);
    return a <= delta ? 0.5 * diff * diff : delta * (a - 0.5 * delta);
}

// Defaults double as the regularisation anchor: weights are only trusted when
// they both fit the data and stay near a physically sensible value.
EvalParams g_defaults;

double regularisation() {
    double pen = 0.0;
    const auto refs = eval_param_refs();
    const int* defs[] = {&g_defaults.pawn, &g_defaults.knight, &g_defaults.bishop,
                         &g_defaults.rook, &g_defaults.queen, &g_defaults.bishopPairMg,
                         &g_defaults.bishopPairEg, &g_defaults.mobilityKnight,
                         &g_defaults.mobilityBishop, &g_defaults.mobilityRook,
                         &g_defaults.mobilityQueen, &g_defaults.doubledPawnMg,
                         &g_defaults.doubledPawnEg, &g_defaults.isolatedPawnMg,
                         &g_defaults.isolatedPawnEg, &g_defaults.rookOpenFile,
                         &g_defaults.rookSemiOpen, &g_defaults.rookSeventh,
                         &g_defaults.kingShieldMg, &g_defaults.kingOpenFileMg,
                         &g_defaults.passedMg, &g_defaults.passedEg, &g_defaults.tempo};
    for (size_t i = 0; i < refs.size(); ++i) {
        const double d = double(*refs[i].second - *defs[i]);
        pen += 0.01 * d * d;  // light pull back to the defaults
    }
    return pen;
}

double objective(const std::vector<Sample>& data) {
    double total = 0.0;
    for (const Sample& s : data) {
        const double diff = double(evaluate_white(s.pos) - s.target);
        total += loss(diff, 80.0);
    }
    return total / double(data.size()) + regularisation();
}

}  // namespace

int main(int argc, char** argv) {
    init_bitboards();
    init_eval();

    const char* path = argc > 1 ? argv[1] : "tests/eval_dataset.txt";
    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", path);
        return 2;
    }
    std::vector<Sample> data;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t cut = line.rfind('|');
        if (cut == std::string::npos) continue;
        const std::string fen = line.substr(0, cut);
        const int target = std::atoi(line.c_str() + cut + 1);
        Sample s;
        if (!s.pos.set_fen(fen)) continue;
        s.target = target;
        data.push_back(std::move(s));
    }
    std::printf("samples %zu\n", data.size());
    if (data.size() < 20) return 2;

    g_defaults = g_evalParams;
    auto refs = eval_param_refs();
    double best = objective(data);
    std::printf("start loss %.1f\n", best);

    // Bounds keep every weight in a physically sensible range.
    const int steps[] = {40, 20, 10, 5, 3, 2, 1};
    for (int pass = 0; pass < 3; ++pass) {
        double passGain = 0.0;
        for (auto& [name, ptr] : refs) {
            const int original = *ptr;
            const int scale = std::max(20, std::abs(original) * 2 / 5);
            int cur = original;
            double curLoss = best;
            for (int step : steps) {
                for (;;) {
                    int bestCandidate = cur;
                    double bestLoss = curLoss;
                    for (int dir = -1; dir <= 1; dir += 2) {
                        const int candidate = cur + dir * step;
                        if (candidate < original - scale || candidate > original + scale) continue;
                        *ptr = candidate;
                        const double value = objective(data);
                        if (value < bestLoss - 1e-9) {
                            bestLoss = value;
                            bestCandidate = candidate;
                        }
                    }
                    *ptr = cur;
                    if (bestCandidate == cur) break;
                    cur = bestCandidate;
                    curLoss = bestLoss;
                }
            }
            *ptr = cur;
            best = curLoss;
            passGain += std::abs(cur - original);
            std::printf("%-16s %6d -> %6d  loss %.1f\n", name.c_str(), original, cur, best);
        }
        std::printf("-- pass %d done, summed movement %.0f --\n\n", pass + 1, passGain);
        if (passGain < 5) break;
    }

    std::printf("\nfinal loss %.1f\n", objective(data));
    std::printf("WEIGHTS %s\n", eval_params_string().c_str());
    return 0;
}
