#include "eval.hpp"
#include "board.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
#ifdef USE_TEXEL_WEIGHTS
#include "scratch/texel_weights.hpp"
#else
constexpr int MG_MATERIAL[7] = {0, 95, 315, 295, 485, 890, 0};
constexpr int EG_MATERIAL[7] = {0, 115, 305, 310, 535, 930, 0};

// White's view, ranks 6 down to 1. Black uses the reflected rank.
constexpr int MG_PST[7][NUM_SQUARES] = {
    {},
    { // Pawn MG
          0,  0,  0,  0,  0,
        130,140,145,140,130,
         42, 52, 60, 52, 42,
          8, 16, 22, 16,  8,
          0,  4,  6,  4,  0,
          0,  0,  0,  0,  0
    },
    { // Knight MG
        -40,-25,-20,-25,-40,
        -20,  0,  8,  0,-20,
        -12, 20, 30, 20,-12,
        -12, 20, 30, 20,-12,
        -20,  0,  8,  0,-20,
        -40,-25,-20,-25,-40
    },
    { // Bishop MG
        -15, -8, -5, -8,-15,
         -8, 10,  8, 10, -8,
          0, 12, 18, 12,  0,
          0, 12, 18, 12,  0,
         -8, 10,  8, 10, -8,
        -15, -8, -5, -8,-15
    },
    { // Rook MG
          5,  6,  8,  6,  5,
         12, 16, 18, 16, 12,
          0,  4,  8,  4,  0,
          0,  4,  8,  4,  0,
         -4,  0,  4,  0, -4,
          0,  3,  5,  3,  0
    },
    { // Queen MG
        -10, -6, -4, -6,-10,
         -4,  3,  6,  3, -4,
          0,  6, 10,  6,  0,
          0,  6, 10,  6,  0,
         -4,  3,  6,  3, -4,
        -10, -6, -4, -6,-10
    },
    { // King MG
        -35,-40,-45,-40,-35,
        -30,-35,-40,-35,-30,
        -25,-30,-35,-30,-25,
        -18,-22,-28,-22,-18,
          4,  0, -8,  0,  4,
         15, 10,  0, 10, 15
    }
};

constexpr int EG_PST[7][NUM_SQUARES] = {
    {},
    { // Pawn EG
          0,  0,  0,  0,  0,
        165,175,180,175,165,
         65, 72, 78, 72, 65,
         20, 24, 28, 24, 20,
          4,  6,  8,  6,  4,
          0,  0,  0,  0,  0
    },
    { // Knight EG
        -30,-18,-14,-18,-30,
        -16,  4, 12,  4,-16,
        -10, 16, 24, 16,-10,
        -10, 16, 24, 16,-10,
        -16,  4, 12,  4,-16,
        -30,-18,-14,-18,-30
    },
    { // Bishop EG
        -12, -6, -4, -6,-12,
         -6, 10, 12, 10, -6,
          0, 14, 18, 14,  0,
          0, 14, 18, 14,  0,
         -6, 10, 12, 10, -6,
        -12, -6, -4, -6,-12
    },
    { // Rook EG
          8, 10, 12, 10,  8,
         10, 14, 16, 14, 10,
          2,  6,  8,  6,  2,
          2,  6,  8,  6,  2,
         -2,  2,  4,  2, -2,
          0,  2,  4,  2,  0
    },
    { // Queen EG
        -12, -6, -4, -6,-12,
         -4,  6, 10,  6, -4,
          0, 10, 14, 10,  0,
          0, 10, 14, 10,  0,
         -4,  6, 10,  6, -4,
        -12, -6, -4, -6,-12
    },
    { // King EG
        -20,-10, -6,-10,-20,
        -10,  8, 14,  8,-10,
         -6, 14, 22, 14, -6,
         -6, 14, 22, 14, -6,
        -10,  8, 14,  8,-10,
        -20,-10, -6,-10,-20
    }
};
constexpr int PASSED_MG[5] = {0, 5, 14, 30, 65};
constexpr int PASSED_EG[5] = {0, 12, 28, 55, 105};
constexpr int MOBILITY_MG[7] = {0, 0, 4, 4, 3, 2, 0};
constexpr int MOBILITY_EG[7] = {0, 0, 4, 5, 4, 3, 0};
constexpr int EDGE_SQUEEZE[7] = {0, 0, 12, 8, 5, 4, 0};
constexpr int KING_ATK_SCALE[6] = {0, 0, 4, 7, 10, 12};
constexpr int SHIELD_BONUS = 10;
constexpr int SEMI_OPEN_PENALTY = 12;
constexpr int OPEN_FILE_PENALTY = 22;
#endif
constexpr int KING_ATK_WT[7] = {0, 0, 2, 2, 3, 5, 0};

int center_manhattan_dist(int sq) {
    const int r = sq / BOARD_COLS;
    const int c = sq % BOARD_COLS;
    return std::abs(2 * r - 5) + 2 * std::abs(c - 2);
}
}

void update_eval_piece(Board& b, int piece, int sq, int sign) {
    if (!piece) return;
    const int type = std::abs(piece);
    const int p_sign = piece > 0 ? 1 : -1;
    const int mirrored = (BOARD_ROWS - 1 - sq / BOARD_COLS) * BOARD_COLS + sq % BOARD_COLS;
    const int pst_sq = piece > 0 ? sq : mirrored;
    b.mg_score += sign * p_sign * (MG_MATERIAL[type] + MG_PST[type][pst_sq]);
    b.eg_score += sign * p_sign * (EG_MATERIAL[type] + EG_PST[type][pst_sq]);
    b.phase += sign * PHASE_WEIGHT[type];
}

void compute_eval_state(const Board& b, int& mg, int& eg, int& phase) {
    mg = 0;
    eg = 0;
    phase = 0;
    for (int sq = 0; sq < NUM_SQUARES; ++sq) {
        const int piece = b.sq[sq];
        if (!piece) continue;
        const int type = std::abs(piece);
        const int p_sign = piece > 0 ? 1 : -1;
        const int mirrored = (BOARD_ROWS - 1 - sq / BOARD_COLS) * BOARD_COLS + sq % BOARD_COLS;
        const int pst_sq = piece > 0 ? sq : mirrored;
        mg += p_sign * (MG_MATERIAL[type] + MG_PST[type][pst_sq]);
        eg += p_sign * (EG_MATERIAL[type] + EG_PST[type][pst_sq]);
        phase += PHASE_WEIGHT[type];
    }
}

int evaluate(const Board& b) {
    int mg = b.mg_score;
    int eg = b.eg_score;
    const int p = std::clamp(b.phase, 0, MAX_PHASE);

    const int wkr = b.white_king_sq / BOARD_COLS, wkc = b.white_king_sq % BOARD_COLS;
    const int bkr = b.black_king_sq / BOARD_COLS, bkc = b.black_king_sq % BOARD_COLS;

    bool white_pawn_file[BOARD_COLS]{};
    bool black_pawn_file[BOARD_COLS]{};
    for (int sq = 0; sq < NUM_SQUARES; ++sq) {
        if (b.sq[sq] == PAWN) white_pawn_file[sq % BOARD_COLS] = true;
        else if (b.sq[sq] == -PAWN) black_pawn_file[sq % BOARD_COLS] = true;
    }

    int atk_count[2] = {0, 0};
    int atk_weight[2] = {0, 0};
    bool imminent_promo = false;

    for (int sq = 0; sq < NUM_SQUARES; ++sq) {
        const int piece = b.sq[sq];
        if (!piece) continue;
        const int type = std::abs(piece);
        const int s_sign = piece > 0 ? 1 : -1;
        const int s_idx = piece > 0 ? 0 : 1;
        const int r = sq / BOARD_COLS, c = sq % BOARD_COLS;

        if (type == PAWN) {
            bool passed = true;
            if (piece > 0) {
                for (int rr = r - 1; rr >= 0 && passed; --rr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        const int cc = c + dc;
                        if (cc >= 0 && cc < BOARD_COLS && b.sq[square(rr, cc)] == -PAWN) {
                            passed = false;
                            break;
                        }
                    }
                }
                if (passed) {
                    const int adv = (BOARD_ROWS - 1) - r;
                    mg += PASSED_MG[adv];
                    eg += PASSED_EG[adv];
                }
                if (r == 1 && b.sq[square(0, c)] == EMPTY) imminent_promo = true;
            } else {
                for (int rr = r + 1; rr < BOARD_ROWS && passed; ++rr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        const int cc = c + dc;
                        if (cc >= 0 && cc < BOARD_COLS && b.sq[square(rr, cc)] == PAWN) {
                            passed = false;
                            break;
                        }
                    }
                }
                if (passed) {
                    const int adv = r;
                    mg -= PASSED_MG[adv];
                    eg -= PASSED_EG[adv];
                }
                if (r == 4 && b.sq[square(5, c)] == EMPTY) imminent_promo = true;
            }
            continue;
        }

        if (type == KING) continue;

        // Opponent squeeze: penalize pieces boxed onto the 6x5 perimeter.
        if (r == 0 || r == BOARD_ROWS - 1 || c == 0 || c == BOARD_COLS - 1) {
            mg -= s_sign * EDGE_SQUEEZE[type];
            eg -= s_sign * EDGE_SQUEEZE[type];
        }

        const int ekr = piece > 0 ? bkr : wkr;
        const int ekc = piece > 0 ? bkc : wkc;
        int mob = 0;
        bool hits_king_zone = false;

        if (type == KNIGHT) {
            for (Offset step : KNIGHT_STEPS) {
                const int nr = r + step.row, nc = c + step.col;
                if (!inside(nr, nc)) continue;
                const int target = b.sq[square(nr, nc)];
                if (target * s_sign <= 0) {
                    ++mob;
                    if (std::abs(nr - ekr) <= 1 && std::abs(nc - ekc) <= 1) hits_king_zone = true;
                }
            }
        } else {
            const int d_start = (type == BISHOP) ? 4 : 0;
            const int d_end = (type == ROOK) ? 4 : 8;
            for (int d = d_start; d < d_end; ++d) {
                const Offset step = DIRECTIONS[d];
                int nr = r + step.row, nc = c + step.col;
                while (inside(nr, nc)) {
                    const int target = b.sq[square(nr, nc)];
                    if (target * s_sign > 0) break;
                    ++mob;
                    if (std::abs(nr - ekr) <= 1 && std::abs(nc - ekc) <= 1) hits_king_zone = true;
                    if (target != 0) break;
                    nr += step.row;
                    nc += step.col;
                }
            }
        }

        mg += s_sign * mob * MOBILITY_MG[type];
        eg += s_sign * mob * MOBILITY_EG[type];
        if (hits_king_zone) {
            ++atk_count[s_idx];
            atk_weight[s_idx] += KING_ATK_WT[type];
        }
    }

    // Nonlinear king-zone attack bonus.
    if (atk_count[0] >= 2) {
        mg += KING_ATK_SCALE[std::min(atk_count[0], 5)] * atk_weight[0];
    }
    if (atk_count[1] >= 2) {
        mg -= KING_ATK_SCALE[std::min(atk_count[1], 5)] * atk_weight[1];
    }

    // MG king safety: pawn shield + open/semi-open files near king.
    for (int dc = -1; dc <= 1; ++dc) {
        const int wc = wkc + dc;
        if (wc >= 0 && wc < BOARD_COLS) {
            if (wkr > 0 && b.sq[square(wkr - 1, wc)] == PAWN) mg += SHIELD_BONUS;
            if (!white_pawn_file[wc]) {
                mg -= black_pawn_file[wc] ? SEMI_OPEN_PENALTY : OPEN_FILE_PENALTY;
            }
        }
        const int bc = bkc + dc;
        if (bc >= 0 && bc < BOARD_COLS) {
            if (bkr < BOARD_ROWS - 1 && b.sq[square(bkr + 1, bc)] == -PAWN) mg -= SHIELD_BONUS;
            if (!black_pawn_file[bc]) {
                mg += white_pawn_file[bc] ? SEMI_OPEN_PENALTY : OPEN_FILE_PENALTY;
            }
        }
    }

    // EG mop-up: drive losing king to corners and activate winning king.
    const int k_dist = std::abs(wkr - bkr) + std::abs(wkc - bkc);
    if (b.eg_score > 150) {
        eg += 4 * center_manhattan_dist(b.black_king_sq) + 6 * (9 - k_dist);
    } else if (b.eg_score < -150) {
        eg -= 4 * center_manhattan_dist(b.white_king_sq) + 6 * (9 - k_dist);
    }

    int score = (mg * p + eg * (MAX_PHASE - p)) / MAX_PHASE;

    // 80-ply horizon scaling: dampen balanced/marginal evals toward 0 as ply -> DRAW_PLY.
    if (b.ply >= 45 && !imminent_promo && std::abs(score) < 550) {
        const int rem = std::max(0, DRAW_PLY - b.ply);
        score = score * rem / (DRAW_PLY - 45);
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
