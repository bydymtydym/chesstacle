// Static exchange evaluation on bitboards.
#pragma once

#include "board.hpp"
#include "types.hpp"

int see_value(int pieceType);
int see(const Position& pos, Move m);
