#pragma once

#include "board.hpp"

void generate_pseudo_legal_moves(const Board& b, MoveList& list);
void generate_captures_and_promotions(const Board& b, MoveList& list);
bool is_pseudo_legal(const Board& b, Move m);
void generate_legal_moves(Board& b, MoveList& list);
bool has_legal_move(Board& b);
std::uint64_t perft(Board& b, int depth);
std::uint64_t perft_divide(Board& b, int depth);
