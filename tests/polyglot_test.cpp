#include <cstdio>
#include <string>
#include <vector>

#include "../src/board.hpp"
#include "../src/book.hpp"
#include "../src/movegen.hpp"

int main(int argc, char** argv) {
    init_bitboards();
    Position pos;
    Book book;
    if (argc > 1) {
        if (!book.load(argv[1])) { std::printf("book load failed\n"); return 2; }
        std::printf("book entries %zu\n", book.size());
    }
    pos.startpos();
    if (argc > 2) pos.set_fen(argv[2]);
    std::printf("polyglot %016llx\n", (unsigned long long)pos.polyglot_key());
    Move m;
    if (book.loaded() && book.find_move(pos, m))
        std::printf("bookmove %s\n", move_to_uci(m).c_str());
    else
        std::printf("nomove\n");
    return 0;
}
