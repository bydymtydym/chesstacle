#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "board.hpp"

// Polyglot (.bin) opening book reader.
class Book {
public:
    bool load(const std::string& path);
    bool loaded() const { return !entries.empty(); }
    size_t size() const { return entries.size(); }
    const std::string& path() const { return filePath; }
    bool find_move(Position& pos, Move& out);

private:
    struct Entry {
        uint64_t key;
        uint16_t raw;
        uint16_t weight;
        uint32_t learn;
    };
    std::vector<Entry> entries;
    std::string filePath;
    std::mt19937_64 rng{0x9E3779B97F4A7C15ULL};
};
