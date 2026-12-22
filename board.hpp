#pragma once

#include "types.hpp"
#include <string>

constexpr char START_BOARD[] = "kqbnr" "ppppp" "....." "....." "PPPPP" "RNBQK";

struct Offset { int row, col; };
// Orthogonal directions precede diagonals for rook and bishop rays.
constexpr Offset DIRECTIONS[] = {
    {-1,0}, {1,0}, {0,-1}, {0,1}, {-1,-1}, {-1,1}, {1,-1}, {1,1}
};
constexpr Offset KNIGHT_STEPS[] = {
    {-2,-1}, {-2,1}, {-1,-2}, {-1,2}, {1,-2}, {1,2}, {2,-1}, {2,1}
};

inline bool inside(int row, int col) {
    return row >= 0 && row < BOARD_ROWS && col >= 0 && col < BOARD_COLS;
}
inline int square(int row, int col) { return row * BOARD_COLS + col; }

Board board_from_string(const std::string& position, Side side = WHITE, int ply = 0);
std::uint64_t compute_hash(const Board& b);
std::uint64_t compute_pawn_hash(const Board& b);
Undo make_move(Board& b, Move m);
void unmake_move(Board& b, Move m, Undo undo);
bool is_square_attacked(const Board& b, int target, Side by);
bool in_check(const Board& b, Side side);
bool is_insufficient_material(const Board& b);
std::string move_to_uci(Move m);
