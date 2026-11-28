#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include "bitboard.hpp"
#include "board.hpp"
#include "book.hpp"
#include "eval.hpp"
#include "tuning.hpp"
#include "movegen.hpp"
#include "output.hpp"
#include "search.hpp"
#include "types.hpp"

namespace {

std::string trim(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

bool apply_uci_move(Position& pos, const std::string& text) {
    Move m;
    if (!uci_to_move(text, m)) return false;
    const int from = move_from(m), to = move_to(m);
    const int pc = pos.piece_at(from);
    if (pc < 0) return false;
    if (piece_type(pc) == KING && (to - from == 2 || from - to == 2))
        m = make_move(from, to, 0, MF_CASTLE);
    else if (piece_type(pc) == PAWN && to == pos.ep && file_of(from) != file_of(to))
        m = make_move(from, to, 0, MF_EP);
    if (!pos.is_legal(m)) return false;
    pos.make_move(m);
    return true;
}

class UCI {
public:
    UCI() {
        init_bitboards();
        init_eval();
        pos.startpos();
        search.resize_tt(hashMb);
        if (!bookFile.empty()) book.load(bookFile);
    }

    void loop();
    void run_bench();

private:
    void handle_position(std::istringstream& is);
    void handle_go(std::istringstream& is);
    void stop_search();
    void print_board() const;

    Position pos;
    Search search;
    Book book;
    std::thread worker;
    std::atomic<bool> searching{false};
    bool bookEnabled = true;
    int mode = MODE_PVS;
    int threads = 1;
    bool useNull = true, useLMR = true, useAspiration = true, usePruning2 = false;
    bool useIID = true, useCounter = true, useSeePrune = false;
    bool useCheckExt = true;
    std::string bookFile = "book/gm2001.bin";
    int hashMb = 256;
};

void UCI::stop_search() {
    search.stop();
    if (worker.joinable()) worker.join();
    searching.store(false);
}

void UCI::print_board() const {
    std::ostringstream ss;
    ss << "\n  +---+---+---+---+---+---+---+---+\n";
    for (int r = 7; r >= 0; --r) {
        ss << (r + 1) << ' ';
        for (int f = 0; f < 8; ++f) {
            const int pc = pos.board[make_square(f, r)];
            static const char letters[] = "PNBRQK";
            char c = '.';
            if (pc >= 0) {
                c = letters[piece_type(pc)];
                if (piece_color(pc) == BLACK) c = char(std::tolower(c));
            }
            ss << "| " << c << ' ';
        }
        ss << "|\n  +---+---+---+---+---+---+---+---+\n";
    }
    ss << "    a   b   c   d   e   f   g   h\n";
    ss << "Fen: " << pos.fen() << "\nKey: " << std::hex << pos.key << std::dec
       << "\nCheckers:";
    ss << "\n";
    out_line(ss.str());
}

void UCI::handle_position(std::istringstream& is) {
    stop_search();
    std::string token;
    is >> token;
    if (token == "startpos") {
        pos.startpos();
        is >> token;
    } else if (token == "fen") {
        std::string fen;
        for (int i = 0; i < 6 && (is >> token); ++i) fen += token + " ";
        if (!pos.set_fen(fen)) {
            out_line("info string invalid fen");
            pos.startpos();
            return;
        }
        is >> token;
    } else {
        return;
    }
    if (token == "moves") {
        std::string mv;
        while (is >> mv) {
            if (!apply_uci_move(pos, mv)) {
                out_line("info string illegal move " + mv);
                break;
            }
        }
    }
}

void UCI::handle_go(std::istringstream& is) {
    stop_search();
    SearchLimits lim;
    lim.mode = mode;
    lim.useNullMove = useNull;
    lim.useLMR = useLMR;
    lim.useAspiration = useAspiration;
    lim.usePruning2 = usePruning2;
    lim.useIID = useIID;
    lim.useCounter = useCounter;
    lim.useSeePrune = useSeePrune;
    lim.useCheckExt = useCheckExt;
    std::string tok;
    while (is >> tok) {
        if (tok == "wtime") is >> lim.wtime;
        else if (tok == "btime") is >> lim.btime;
        else if (tok == "winc") is >> lim.winc;
        else if (tok == "binc") is >> lim.binc;
        else if (tok == "movestogo") is >> lim.movestogo;
        else if (tok == "depth") is >> lim.depth;
        else if (tok == "nodes") is >> lim.nodes;
        else if (tok == "movetime") is >> lim.movetime;
        else if (tok == "infinite") lim.infinite = true;
        else if (tok == "ponder") { /* not supported */ }
        else if (tok == "searchmoves") { /* not supported */ }
    }

    // Robustness for sloppy GUIs: a bare `go`, or a clock given for only one
    // side, must not turn into an unbounded search.
    if (!lim.infinite && lim.depth == 0 && lim.nodes == 0 && lim.movetime < 0) {
        const int64_t mine = (pos.stm == WHITE) ? lim.wtime : lim.btime;
        const int64_t theirs = (pos.stm == WHITE) ? lim.btime : lim.wtime;
        if (mine <= 0) {
            if (theirs > 0)
                lim.movetime = std::clamp<int64_t>(theirs / 20, 100, 3000);
            else
                lim.movetime = 3000;
        }
    }

    if (bookEnabled && !lim.infinite && lim.depth == 0 && lim.movetime < 0 && lim.nodes == 0) {
        Move bm;
        if (book.find_move(pos, bm)) {
            out_line("info string book " + move_to_uci(bm));
            out_line("bestmove " + move_to_uci(bm));
            return;
        }
    }

    searching.store(true);
    const Position root = pos;
    const int nthreads = threads;
    worker = std::thread([this, lim, root, nthreads]() {
        search.reset_stop();
        search.start_helpers(root, lim, nthreads);
        SearchResult r = search.think(pos, lim, true);
        search.stop_helpers();
        out_line("bestmove " + move_to_uci(r.best));
        searching.store(false);
    });
}

void UCI::run_bench() {
    static const char* fens[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
        "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
        "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    };
    uint64_t total = 0;
    const int64_t t0 = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    for (const char* fen : fens) {
        if (!pos.set_fen(fen)) continue;
        SearchLimits lim;
        lim.depth = 13;
        const SearchResult r = search.think(pos, lim, false);
        total += r.nodes;
    }
    const int64_t t1 = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const int64_t ms = std::max<int64_t>(1, t1 - t0);
    out_line("bench nodes " + std::to_string(total) + " time " + std::to_string(ms) +
             " nps " + std::to_string(total * 1000 / uint64_t(ms)));
    pos.startpos();
}

void UCI::loop() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream is(line);
        std::string cmd;
        if (!(is >> cmd)) continue;

        if (cmd == "uci") {
            out_line("id name Chesstacle 1.0");
            out_line("id author Chesstacle");
            out_line("option name Hash type spin default 256 min 1 max 4096");
            out_line("option name Threads type spin default 1 min 1 max 32");
            out_line("option name Book type check default true");
            out_line("option name BookFile type string default book/gm2001.bin");
            out_line("option name Variant type combo default pvs var pvs var mtdf var classic var fast");
            out_line("option name UseNull type check default true");
            out_line("option name LMR type check default true");
            out_line("option name CheckExt type check default true");
            out_line("option name Pruning type check default false");
            out_line("option name IID type check default true");
            out_line("option name CounterMove type check default true");
            out_line("option name SeePrune type check default false");
            out_line("option name Eval type combo default full var full var material");
            out_line("option name Weights type string default " + eval_params_string());
            out_line("uciok");
        } else if (cmd == "isready") {
            out_line("readyok");
        } else if (cmd == "ucinewgame") {
            stop_search();
            search.new_game();
            pos.startpos();
        } else if (cmd == "position") {
            handle_position(is);
        } else if (cmd == "go") {
            handle_go(is);
        } else if (cmd == "stop") {
            stop_search();
        } else if (cmd == "quit" || cmd == "exit") {
            stop_search();
            break;
        } else if (cmd == "setoption") {
            std::string rest;
            std::getline(is, rest);
            const size_t nPos = rest.find("name ");
            const size_t vPos = rest.find(" value ");
            if (nPos == std::string::npos) continue;
            std::string name, value;
            if (vPos == std::string::npos) {
                name = trim(rest.substr(nPos + 5));
            } else {
                name = trim(rest.substr(nPos + 5, vPos - (nPos + 5)));
                value = trim(rest.substr(vPos + 7));
            }
            if (name == "Hash") {
                stop_search();
                hashMb = std::clamp(std::atoi(value.c_str()), 1, 4096);
                search.resize_tt(hashMb);
            } else if (name == "Threads") {
                stop_search();
                threads = std::clamp(std::atoi(value.c_str()), 1, 32);
            } else if (name == "Book") {
                bookEnabled = (value == "true");
            } else if (name == "BookFile") {
                bookFile = value;
                if (!book.load(bookFile))
                    out_line("info string could not load book " + bookFile);
                else
                    out_line("info string book loaded: " + std::to_string(book.size()) + " entries");
            } else if (name == "Variant") {
                if (value == "mtdf") {
                    mode = MODE_MTDF;
                    useNull = true;
                    useLMR = true;
                    useAspiration = true;
                } else if (value == "fast") {
                    mode = MODE_PVS;
                    useNull = true;
                    useLMR = true;
                    useAspiration = true;
                    usePruning2 = true;
                } else if (value == "classic") {
                    mode = MODE_PVS;
                    useNull = false;
                    useLMR = false;
                    useAspiration = false;
                    usePruning2 = false;
                } else {
                    mode = MODE_PVS;
                    useNull = true;
                    useLMR = true;
                    useAspiration = true;
                    usePruning2 = false;
                }
                search.set_defaults(mode, useNull, useLMR, useAspiration,
                                    usePruning2, useIID, useCounter);
            } else if (name == "Weights") {
                set_eval_params(value);
            } else if (name == "Pruning") {
                usePruning2 = (value == "true");
            } else if (name == "IID") {
                useIID = (value == "true");
            } else if (name == "CounterMove") {
                useCounter = (value == "true");
            } else if (name == "SeePrune") {
                useSeePrune = (value == "true");
            } else if (name == "CheckExt") {
                useCheckExt = (value == "true");
            } else if (name == "UseNull") {
                useNull = (value == "true");
            } else if (name == "LMR") {
                useLMR = (value == "true");
            } else if (name == "Eval") {
                set_eval_material_only(value == "material");
            } else if (name == "Clear Hash") {
                search.clear_tt();
            }
        } else if (cmd == "d") {
            print_board();
        } else if (cmd == "bench" || cmd == "perft") {
            run_bench();
        } else if (cmd == "params") {
            out_line("info string " + eval_params_string());
        } else if (cmd == "eval") {
            out_line("info string eval " + std::to_string(evaluate(pos)) + " cp");
        }
    }
    stop_search();
}

}  // namespace

int main(int argc, char** argv) {
    UCI uci;
    if (argc > 1 && std::strcmp(argv[1], "bench") == 0) {
        uci.run_bench();
        return 0;
    }
    uci.loop();
    return 0;
}
