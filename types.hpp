#pragma once

#include <cstdint>
#include <stdexcept>

constexpr int BOARD_ROWS = 6, BOARD_COLS = 5, NUM_SQUARES = 30;
constexpr int MAX_MOVES = 128, MAX_PLY = 128, INF = 1000000, MATE_SCORE = 100000;
constexpr int MATE_THRESHOLD = MATE_SCORE - 1000;
constexpr int DRAW_PLY = 80;

enum Side { WHITE = 1, BLACK = -1 };
inline Side opposite(Side side) { return side == WHITE ? BLACK : WHITE; }

enum Piece { EMPTY, PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING };

struct Move {
    std::uint16_t bits;

    constexpr Move() : bits(0) {}
    constexpr Move(int from, int to, bool capture, bool promotion)
        : bits(from | (to << 5) | (capture << 10) | (promotion << 11)) {}

    int from() const { return bits & 31; }
    int to() const { return (bits >> 5) & 31; }
    bool is_capture() const { return bits & (1 << 10); }
    bool is_promotion() const { return bits & (1 << 11); }
    bool operator==(Move other) const { return bits == other.bits; }
};
static_assert(sizeof(Move) == 2, "Move must be 16 bits");

struct MoveList {
    Move moves[MAX_MOVES];
    int count = 0;

    void add(Move m) {
        if (count == MAX_MOVES) throw std::overflow_error("Move list full");
        moves[count++] = m;
    }
};

struct Board {
    std::int8_t sq[NUM_SQUARES] = {};
    int white_king_sq = -1, black_king_sq = -1;
    int piece_count = 0;
    Side side_to_move = WHITE;
    int ply = 0;
    std::uint64_t hash = 0;
    std::uint64_t pawn_hash = 0;
    int mg_score = 0;
    int eg_score = 0;
    int phase = 0;
};

struct Undo {
    std::int8_t moved, captured;
    std::uint64_t hash, pawn_hash;
    int mg_score, eg_score, phase;
};

struct SearchResult {
    Move move;
    int depth = 0;
    std::uint64_t nodes = 0;
    int score = 0;
};
