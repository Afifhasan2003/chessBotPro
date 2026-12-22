#include "eval.hpp"
#include <cstdlib>

namespace {
// White's view, ranks 6 down to 1. Black uses the reflected rank.
constexpr int PST[7][NUM_SQUARES] = {
    {},
    { // Pawn
          0,  0,  0,  0,  0,
        145,155,160,155,145,
         48, 58, 65, 58, 48,
         10, 17, 22, 17, 10,
          0,  4,  6,  4,  0,
          0,  0,  0,  0,  0
    },
    { // Knight
        -40,-25,-20,-25,-40,
        -20,  0,  8,  0,-20,
        -12, 20, 30, 20,-12,
        -12, 20, 30, 20,-12,
        -20,  0,  8,  0,-20,
        -40,-25,-20,-25,-40
    },
    { // Bishop
        -15, -8, -5, -8,-15,
         -8, 10,  8, 10, -8,
          0, 12, 18, 12,  0,
          0, 12, 18, 12,  0,
         -8, 10,  8, 10, -8,
        -15, -8, -5, -8,-15
    },
    { // Rook
          5,  6,  8,  6,  5,
         12, 16, 18, 16, 12,
          0,  4,  8,  4,  0,
          0,  4,  8,  4,  0,
         -4,  0,  4,  0, -4,
          0,  3,  5,  3,  0
    },
    { // Queen
        -10, -6, -4, -6,-10,
         -4,  3,  6,  3, -4,
          0,  6, 10,  6,  0,
          0,  6, 10,  6,  0,
         -4,  3,  6,  3, -4,
        -10, -6, -4, -6,-10
    },
    { // King
        -30,-35,-40,-35,-30,
        -25,-30,-35,-30,-25,
        -20,-25,-30,-25,-20,
        -15,-20,-25,-20,-15,
          4,  0, -8,  0,  4,
         15, 10,  0, 10, 15
    }
};
}

int evaluate(const Board& b) {
    int score = 0;
    for (int sq = 0; sq < NUM_SQUARES; ++sq) {
        const int piece = b.sq[sq];
        if (!piece) continue;
        const int type = std::abs(piece);
        const int mirrored = (BOARD_ROWS - 1 - sq / BOARD_COLS) * BOARD_COLS + sq % BOARD_COLS;
        const int value = MATERIAL[type] + PST[type][piece > 0 ? sq : mirrored];
        score += piece > 0 ? value : -value;
    }
    return score * b.side_to_move;
}
