// Perft test suite (move generator correctness).
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/board.hpp"
#include "../src/movegen.hpp"

namespace {

struct Case {
    const char* fen;
    std::vector<uint64_t> expected;  // index 0 == depth 1
};

const Case CASES[] = {
    {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
     {20, 400, 8902, 197281, 4865609, 119060324}},
    {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
     {48, 2039, 97862, 4085603, 193690690}},
    {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
     {14, 191, 2812, 43238, 674624, 11030083}},
    {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
     {6, 264, 9467, 422333, 15833292}},
    {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
     {44, 1486, 62379, 2103487, 89941194}},
    {"r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
     {46, 2079, 89890, 3894594, 164075551}},
};

uint64_t perft(Position& pos, int depth) {
    if (depth == 0) return 1;
    Move list[MAX_MOVES];
    const int n = generate_legal(pos, list);
    if (depth == 1) return uint64_t(n);
    uint64_t nodes = 0;
    for (int i = 0; i < n; ++i) {
        pos.make_move(list[i]);
        nodes += perft(pos, depth - 1);
        pos.unmake_move(list[i]);
    }
    return nodes;
}

void divide(Position& pos, int depth) {
    Move list[MAX_MOVES];
    const int n = generate_legal(pos, list);
    uint64_t total = 0;
    for (int i = 0; i < n; ++i) {
        pos.make_move(list[i]);
        const uint64_t cnt = perft(pos, depth - 1);
        pos.unmake_move(list[i]);
        total += cnt;
        std::printf("%s %llu\n", move_to_uci(list[i]).c_str(), (unsigned long long)cnt);
    }
    std::printf("total %llu\n", (unsigned long long)total);
}

}  // namespace

int main(int argc, char** argv) {
    init_bitboards();

    if (argc >= 3 && std::strcmp(argv[1], "-divide") == 0) {
        Position pos;
        if (!pos.set_fen(argv[2])) {
            std::printf("bad fen\n");
            return 2;
        }
        const int depth = argc >= 4 ? std::atoi(argv[3]) : 1;
        divide(pos, depth);
        return 0;
    }

    int failures = 0;
    for (const Case& c : CASES) {
        Position pos;
        if (!pos.set_fen(c.fen)) {
            std::printf("FEN parse failure: %s\n", c.fen);
            ++failures;
            continue;
        }
        pos.validate();
        std::printf("FEN %s\n", c.fen);
        for (size_t d = 0; d < c.expected.size(); ++d) {
            const auto t0 = std::chrono::steady_clock::now();
            const uint64_t got = perft(pos, int(d + 1));
            const auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            const bool ok = got == c.expected[d];
            std::printf("  depth %zu: %llu expected %llu %s (%.0f ms)\n", d + 1,
                        (unsigned long long)got, (unsigned long long)c.expected[d],
                        ok ? "OK" : "FAIL", ms);
            if (!ok) ++failures;
            pos.validate();
        }
    }
    std::printf(failures ? "\nPERFT: %d FAILURES\n" : "\nPERFT: ALL PASSED\n", failures);
    return failures ? 1 : 0;
}
