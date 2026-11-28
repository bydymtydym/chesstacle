// Alpha-beta search with transposition table.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include "board.hpp"
#include "types.hpp"

enum SearchMode : int { MODE_PVS = 0, MODE_MTDF = 1 };

struct SearchLimits {
    int64_t wtime = -1;
    int64_t btime = -1;
    int64_t winc = 0;
    int64_t binc = 0;
    int64_t movetime = -1;
    int movestogo = 0;
    int depth = 0;
    uint64_t nodes = 0;
    bool infinite = false;
    int mode = MODE_PVS;
    bool useNullMove = true;
    bool useLMR = true;
    bool useAspiration = true;
    bool usePruning2 = true;
    bool useIID = true;
    bool useCounter = true;
    bool useSeePrune = false;
    bool useCheckExt = true;
};

struct SearchResult {
    Move best = MOVE_NONE;
    int score = 0;
    int depth = 0;
    uint64_t nodes = 0;
};

enum TTFlag : uint8_t { TT_NONE = 0, TT_EXACT = 1, TT_ALPHA = 2, TT_BETA = 3 };

struct TTEntry {
    uint64_t key;
    uint32_t move;
    int16_t score;
    int8_t depth;
    uint8_t flag;
};
static_assert(sizeof(TTEntry) == 16, "TT entry must stay 16 bytes");

class TranspositionTable {
public:
    void resize(size_t megabytes);
    void clear();
    bool probe(uint64_t key, TTEntry& out) const;
    void store(uint64_t key, Move move, int score, int depth, int flag);
    size_t entries() const { return table.size(); }

private:
    std::vector<TTEntry> table;
    size_t bucketMask = 0;
};

class Search {
public:
    // `allocateTt = false` is for helper threads: they immediately share the
    // main search's table, and allocating (and zeroing!) a 256 MB table per
    // helper cost ~40 ms of start-up latency each.
    explicit Search(bool allocateTt = true);
    void resize_tt(int megabytes);
    void clear_tt();
    // Share one transposition table between the main search and its helpers.
    void share_tt_with(const Search& other) { tt = other.tt; }
    // Helpers observe the main search's stop flag, so one "stop" stops all.
    void watch_stop(const Search& main) { externalStop = &main.stopFlag; }
    void new_game();
    void set_defaults(int mode, bool nullMove, bool lmr, bool aspiration,
                      bool pruning2 = true, bool iid = true, bool counter = true) {
        defIID = iid;
        defCounter = counter;
        defMode = mode;
        defNull = nullMove;
        defLMR = lmr;
        defAspiration = aspiration;
        defPruning2 = pruning2;
    }
    int last_score() const { return lastScore; }
    SearchResult think(Position& pos, const SearchLimits& limits, bool printInfo = true);
    void stop() { stopFlag.store(true, std::memory_order_relaxed); }
    void reset_stop() { stopFlag.store(false, std::memory_order_relaxed); }

    // Lazy SMP: run extra searches of the same position on other threads.
    // They share the table and the main search's stop flag, so the main
    // thread's stop ends everything.
    void start_helpers(const Position& root, const SearchLimits& limits, int threads);
    void stop_helpers();
    uint64_t helper_nodes() const;
    bool stopped() const {
        return stopFlag.load(std::memory_order_relaxed) ||
               (externalStop && externalStop->load(std::memory_order_relaxed));
    }
    uint64_t node_count() const { return nodes; }

private:
    struct ScoredMove {
        Move move;
        int score;
    };

    int negamax(int depth, int alpha, int beta, int ply, bool pvNode);
    void helper_loop(Position root, int startDepth, int step);
    int qsearch(int alpha, int beta, int ply);
    int search_root(Move* rootMoves, int nRoot, int depth, int alpha, int beta, Move ttMove);
    void update_pv(int ply, Move m);
    int score_move(Move m, Move ttMove, int ply) const;
    void check_limits();
    int64_t elapsed_ms() const;
    void print_info(int depth, int score, int64_t elapsed);

    Position* pos = nullptr;
    std::shared_ptr<TranspositionTable> tt = std::make_shared<TranspositionTable>();
    const std::atomic<bool>* externalStop = nullptr;
    SearchLimits limits;
    std::atomic<bool> stopFlag{false};

    uint64_t nodes = 0;
    int selDepth = 0;
    int64_t startTime = 0;
    int64_t softTimeMs = -1;
    int64_t hardTimeMs = -1;
    bool printInfo = true;

    int evalStack[MAX_PLY];
    // Number of depth extensions already applied along the current line: a
    // check extension must not be able to keep the depth from ever falling.
    int extStack[MAX_PLY];
    Move counterMove[2][64][64];
    Move killers[MAX_PLY][2];
    int history[2][64][64];
    Move pv[MAX_PLY][MAX_PLY];
    int pvLen[MAX_PLY];
    Move rootBest = MOVE_NONE;
    int defMode = MODE_PVS;
    bool defNull = true;
    bool defLMR = true;
    bool defAspiration = true;
    int lastScore = 0;
    bool useNull = true;
    bool useLmr = true;
    bool useAsp = true;
    bool usePruning2 = true;
    bool defPruning2 = true;
    bool useIID = true;
    bool defIID = true;
    bool useCounter = true;
    bool defCounter = true;
    bool useSeePrune = false;
    bool defSeePrune = false;
    bool useCheckExt = true;
    Move prevMove = MOVE_NONE;
    std::vector<std::thread> helperThreads;
    std::vector<std::unique_ptr<Search>> helperSearches;
    // Results published by helpers.  A helper that finishes a deeper root
    // iteration than the main thread has found something worth using, and the
    // main thread adopts it instead of waiting for its own slower iteration.
    std::shared_ptr<std::atomic<int>> sharedBestDepth = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::atomic<uint32_t>> sharedBestMove = std::make_shared<std::atomic<uint32_t>>(0);
    std::shared_ptr<std::atomic<int>> sharedBestScore = std::make_shared<std::atomic<int>>(0);
};
