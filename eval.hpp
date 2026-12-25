#pragma once

#include "types.hpp"

constexpr int MATERIAL[] = {0, 100, 320, 300, 500, 900, 0};
constexpr int MAX_PHASE = 16;
constexpr int PHASE_WEIGHT[] = {0, 0, 1, 1, 2, 4, 0};

void update_eval_piece(Board& b, int piece, int sq, int sign);
void compute_eval_state(const Board& b, int& mg, int& eg, int& phase);
int evaluate(const Board& b);
int see(const Board& b, Move m);
bool see_ge(const Board& b, Move m, int threshold);
