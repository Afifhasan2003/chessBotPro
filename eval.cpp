#include "eval.hpp"
#include "board.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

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

namespace {
int see_piece_value(int piece) {
    constexpr int VALUES[] = {0, 100, 320, 300, 500, 900, 20000};
    return VALUES[std::abs(piece)];
}

int find_least_valuable_attacker(const std::int8_t sq[NUM_SQUARES], int target, Side by) {
    const int row = target / BOARD_COLS, col = target % BOARD_COLS;
    // Check in ascending order of piece value: Pawn, Bishop, Knight, Rook, Queen, King.
    // Note: Bishop (300) < Knight (320) in MATERIAL[].
    for (int dc : {-1, 1}) {
        const int r = row + by, c = col + dc;
        if (inside(r, c) && sq[square(r, c)] == by * PAWN) return square(r, c);
    }
    int best_sq = -1;
    int best_val = 30000;
    for (Offset step : KNIGHT_STEPS) {
        const int r = row + step.row, c = col + step.col;
        if (inside(r, c) && sq[square(r, c)] == by * KNIGHT) {
            if (MATERIAL[KNIGHT] < best_val) {
                best_val = MATERIAL[KNIGHT];
                best_sq = square(r, c);
            }
        }
    }
    for (int d = 0; d < 8; ++d) {
        const Offset step = DIRECTIONS[d];
        int r = row + step.row, c = col + step.col;
        for (int dist = 1; inside(r, c); ++dist, r += step.row, c += step.col) {
            const int s = square(r, c);
            const int p = by * sq[s];
            if (!p) continue;
            const bool valid = (p == QUEEN) || (p == (d < 4 ? ROOK : BISHOP)) || (dist == 1 && p == KING);
            if (valid) {
                const int val = see_piece_value(p);
                if (val < best_val) {
                    best_val = val;
                    best_sq = s;
                }
            }
            break;
        }
    }
    return best_sq;
}
}

int see(const Board& b, Move m) {
    std::int8_t local[NUM_SQUARES];
    std::memcpy(local, b.sq, sizeof(local));

    const int from = m.from(), to = m.to();
    const int promo_gain = m.is_promotion() ? (MATERIAL[QUEEN] - MATERIAL[PAWN]) : 0;
    int gain[32];
    int d = 0;
    gain[0] = see_piece_value(local[to]) + promo_gain;
    const std::int8_t moved = m.is_promotion()
        ? static_cast<std::int8_t>(b.side_to_move * QUEEN)
        : local[from];
    local[from] = EMPTY;
    local[to] = moved;

    Side stm = opposite(b.side_to_move);
    while (++d < 32) {
        const int atk_sq = find_least_valuable_attacker(local, to, stm);
        if (atk_sq < 0) break;
        const int captured_val = see_piece_value(local[to]);
        const bool was_king = std::abs(local[to]) == KING;
        const int atk_piece = local[atk_sq];
        const bool promotes = std::abs(atk_piece) == PAWN &&
            (to / BOARD_COLS) == (stm == WHITE ? 0 : BOARD_ROWS - 1);
        gain[d] = captured_val - gain[d - 1] + (promotes ? (MATERIAL[QUEEN] - MATERIAL[PAWN]) : 0);
        if (was_king) {
            ++d;
            break;
        }
        // If even winning the piece uncontested cannot beat standing pat, stop early (exact).
        if (gain[d] <= -gain[d - 1]) break;
        local[atk_sq] = EMPTY;
        local[to] = promotes ? static_cast<std::int8_t>(stm * QUEEN) : static_cast<std::int8_t>(atk_piece);
        stm = opposite(stm);
    }

    while (--d > 0) {
        gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
    }
    return gain[0];
}

bool see_ge(const Board& b, Move m, int threshold) {
    const int from = m.from(), to = m.to();
    const int promo_gain = m.is_promotion() ? (MATERIAL[QUEEN] - MATERIAL[PAWN]) : 0;
    int balance = see_piece_value(b.sq[to]) + promo_gain - threshold;
    if (balance < 0) return false;
    const int moved_val = m.is_promotion() ? MATERIAL[QUEEN] : see_piece_value(b.sq[from]);
    balance -= moved_val;
    // If recapture would land on the opponent's promotion rank, fall back to full see().
    const int opp_promo_row = b.side_to_move == WHITE ? BOARD_ROWS - 1 : 0;
    if (balance >= 0 && (to / BOARD_COLS) != opp_promo_row) return true;
    return see(b, m) >= threshold;
}
