#pragma once
#include <string>
#include <vector>

// Exposed evaluation weights that the tuner can adjust at runtime.
struct EvalParams {
    int pawn = 100;
    int knight = 320;
    int bishop = 335;
    int rook = 500;
    int queen = 950;
    int bishopPairMg = 30;
    int bishopPairEg = 50;
    int mobilityKnight = 4;
    int mobilityBishop = 4;
    int mobilityRook = 3;
    int mobilityQueen = 1;
    int doubledPawnMg = -10;
    int doubledPawnEg = -20;
    int isolatedPawnMg = -15;
    int isolatedPawnEg = -10;
    int rookOpenFile = 25;
    int rookSemiOpen = 12;
    int rookSeventh = 20;
    int kingShieldMg = 12;
    int kingOpenFileMg = 10;
    int passedMg = 100;
    int passedEg = 160;
    int tempo = 10;
};

extern EvalParams g_evalParams;
std::string eval_params_string();
bool set_eval_params(const std::string& s);
std::vector<std::pair<std::string, int*>> eval_param_refs();
