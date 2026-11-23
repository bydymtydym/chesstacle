#include <cctype>
#include <string>

#include "types.hpp"

std::string square_name(int sq) {
    if (sq < 0 || sq >= 64) return "-";
    char s[3];
    s[0] = char('a' + file_of(sq));
    s[1] = char('1' + rank_of(sq));
    s[2] = 0;
    return std::string(s);
}

std::string move_to_uci(Move m) {
    if (m == MOVE_NONE) return "0000";
    std::string s = square_name(move_from(m)) + square_name(move_to(m));
    const int p = move_promo(m);
    if (p == KNIGHT) s += 'n';
    else if (p == BISHOP) s += 'b';
    else if (p == ROOK) s += 'r';
    else if (p == QUEEN) s += 'q';
    return s;
}

bool uci_to_move(const std::string& str, Move& out) {
    if (str.size() < 4) return false;
    const int f1 = str[0] - 'a';
    const int r1 = str[1] - '1';
    const int f2 = str[2] - 'a';
    const int r2 = str[3] - '1';
    if (f1 < 0 || f1 > 7 || r1 < 0 || r1 > 7) return false;
    if (f2 < 0 || f2 > 7 || r2 < 0 || r2 > 7) return false;
    int promo = 0;
    if (str.size() >= 5) {
        switch (std::tolower(static_cast<unsigned char>(str[4]))) {
            case 'n': promo = KNIGHT; break;
            case 'b': promo = BISHOP; break;
            case 'r': promo = ROOK; break;
            case 'q': promo = QUEEN; break;
            default: return false;
        }
    }
    out = make_move(make_square(f1, r1), make_square(f2, r2), promo);
    return true;
}
