#pragma once

#include "board.hpp"

void generate_legal_moves(Board& b, MoveList& list);
bool has_legal_move(Board& b);
std::uint64_t perft(Board& b, int depth);
std::uint64_t perft_divide(Board& b, int depth);
