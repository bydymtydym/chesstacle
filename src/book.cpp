#include "book.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace {
uint64_t read_be64(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}
uint32_t read_be32(const unsigned char* p) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | p[i];
    return v;
}
}  // namespace

bool Book::load(const std::string& path) {
    entries.clear();
    filePath.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff len = in.tellg();
    in.seekg(0, std::ios::beg);
    if (len <= 0 || (len % 16) != 0) return false;
    std::vector<unsigned char> buf(static_cast<size_t>(len));
    if (!in.read(reinterpret_cast<char*>(buf.data()), len)) return false;

    entries.reserve(size_t(len) / 16);
    for (size_t off = 0; off + 16 <= buf.size(); off += 16) {
        const unsigned char* p = buf.data() + off;
        Entry e;
        e.key = read_be64(p);
        e.raw = uint16_t((p[8] << 8) | p[9]);
        e.weight = uint16_t((p[10] << 8) | p[11]);
        e.learn = read_be32(p + 12);
        if (e.weight > 0) entries.push_back(e);
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.key < b.key; });
    filePath = path;
    return true;
}

bool Book::find_move(Position& pos, Move& out) {
    if (entries.empty()) return false;
    const uint64_t key = pos.polyglot_key();
    auto it = std::lower_bound(entries.begin(), entries.end(), key,
                               [](const Entry& e, uint64_t k) { return e.key < k; });

    struct Candidate {
        Move move;
        int weight;
    };
    Candidate cands[128];
    int nCands = 0;
    int totalWeight = 0;

    for (; it != entries.end() && it->key == key; ++it) {
        const uint16_t raw = it->raw;
        const int to = raw & 63;
        const int from = (raw >> 6) & 63;
        const int promo = (raw >> 12) & 7;
        if (from == to || promo > QUEEN) continue;
        const int pc = pos.piece_at(from);
        if (pc < 0) continue;
        int flag = MF_NORMAL;
        if (piece_type(pc) == KING && (to - from == 2 || from - to == 2))
            flag = MF_CASTLE;
        else if (piece_type(pc) == PAWN && to == pos.ep && file_of(from) != file_of(to))
            flag = MF_EP;
        const Move m = make_move(from, to, promo, flag);
        if (!pos.is_legal(m)) continue;
        if (nCands < 128) cands[nCands++] = {m, int(it->weight)};
        totalWeight += it->weight;
    }
    if (nCands == 0 || totalWeight <= 0) return false;

    std::uniform_int_distribution<int> dist(0, totalWeight - 1);
    int pick = dist(rng);
    for (int i = 0; i < nCands; ++i) {
        pick -= cands[i].weight;
        if (pick < 0) {
            out = cands[i].move;
            return true;
        }
    }
    out = cands[nCands - 1].move;
    return true;
}
