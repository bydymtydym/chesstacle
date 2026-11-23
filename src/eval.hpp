#pragma once

#include "board.hpp"

void init_eval();
int evaluate(const Position& pos);
int evaluate_white(const Position& pos);
void set_eval_material_only(bool on);
bool eval_material_only();
