// Pseudo-legal and legal move generation.
#pragma once

#include "board.hpp"
#include "types.hpp"

int generate_all(const Position& pos, Move* list);
int generate_captures(const Position& pos, Move* list);
int generate_legal(Position& pos, Move* list);
