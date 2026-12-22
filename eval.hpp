#pragma once

#include "types.hpp"

constexpr int MATERIAL[] = {0, 100, 320, 300, 500, 900, 0};
int evaluate(const Board& b);
int see(const Board& b, Move m);
