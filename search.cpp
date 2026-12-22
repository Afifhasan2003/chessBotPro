#include "search.hpp"
#include "eval.hpp"
#include "movegen.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int MAX_CHECK_EXTENSIONS = 8;
constexpr int MAX_HISTORY = 16384;
constexpr int DELTA_MARGIN = 200;

int side_index(Side s) { return s == WHITE ? 0 : 1; }

int score_to_tt(int score, int distance) {
    if (score > MATE_THRESHOLD) return score + distance;
    if (score < -MATE_THRESHOLD) return score - distance;
    return score;
}

int score_from_tt(int score, int distance) {
    if (score > MATE_THRESHOLD) return score - distance;
    if (score < -MATE_THRESHOLD) return score + distance;
    return score;
}

bool is_mate_score(int score) {
    return std::abs(score) > MATE_THRESHOLD;
}

bool tt_mate_safe_for_ply(int raw_tt_score, int ply) {
    const int remaining = MATE_SCORE - std::abs(raw_tt_score);
    return remaining >= 0 && ply + remaining <= DRAW_PLY;
}

void update_history(int& entry, int delta) {
    const int clamped = std::clamp(delta, -MAX_HISTORY, MAX_HISTORY);
    entry += clamped - entry * std::abs(clamped) / MAX_HISTORY;
}

int score_move(const Board& b, Move m, Move tt_move, Move pv_move,
               const Move killers[2], int prev_piece, int prev_to,
               const int history[2][NUM_SQUARES][NUM_SQUARES],
               const int cont_history[13][NUM_SQUARES][13][NUM_SQUARES]) {
    if (m == tt_move) return 2000000;
    if (m == pv_move) return 1900000;
    if (m.is_promotion()) {
        const int victim = m.is_capture() ? MATERIAL[std::abs(b.sq[m.to()])] : 0;
        return 1500000 + victim;
    }
    if (m.is_capture()) {
        const int victim = MATERIAL[std::abs(b.sq[m.to()])];
        const int attacker = std::abs(b.sq[m.from()]);
        const int see_score = see(b, m);
        if (see_score >= 0) {
            return 1000000 + 100 * victim - (attacker == KING ? 1000 : MATERIAL[attacker]);
        }
        return -100000 + see_score;
    }
    if (m == killers[0]) return 900000;
    if (m == killers[1]) return 850000;
    const int sidx = side_index(b.side_to_move);
    int h = history[sidx][m.from()][m.to()];
    if (prev_piece != 0) {
        const int mp = b.sq[m.from()] + 6;
        h += cont_history[prev_piece + 6][prev_to][mp][m.to()];
    }
    return h;
}

int score_qmove(const Board& b, Move m) {
    if (m.is_promotion()) {
        const int victim = m.is_capture() ? MATERIAL[std::abs(b.sq[m.to()])] : 0;
        return 1500000 + victim;
    }
    const int victim = MATERIAL[std::abs(b.sq[m.to()])];
    const int attacker = std::abs(b.sq[m.from()]);
    return 1000000 + 100 * victim - (attacker == KING ? 1000 : MATERIAL[attacker]);
}

void pick_best(MoveList& list, int scores[MAX_MOVES], int start) {
    int best_idx = start;
    int best_score = scores[start];
    for (int i = start + 1; i < list.count; ++i) {
        if (scores[i] > best_score) {
            best_score = scores[i];
            best_idx = i;
        }
    }
    if (best_idx != start) {
        std::swap(list.moves[start], list.moves[best_idx]);
        std::swap(scores[start], scores[best_idx]);
    }
}
}

Searcher::Searcher() : tt(TT_SIZE) {}

void Searcher::clear_tt() {
    std::fill(tt.begin(), tt.end(), TTEntry{});
    tt_age = 0;
}

bool Searcher::check_time() {
    if (completed_depth >= 1 && ((++nodes & 1023) == 0) && Clock::now() >= deadline) {
        stopped = true;
        return true;
    }
    if (completed_depth == 0) ++nodes;
    return false;
}

int Searcher::qsearch(Board& b, int alpha, int beta, int distance) {
    if (check_time()) return 0;
    if (is_insufficient_material(b)) return 0;
    const bool check = in_check(b, b.side_to_move);
    if (b.ply >= DRAW_PLY) {
        if (check && !has_legal_move(b)) return -(MATE_SCORE - distance);
        return 0;
    }
    if (distance >= MAX_PLY - 1) return evaluate(b);

    MoveList list;
    int scores[MAX_MOVES];
    const Side us = b.side_to_move;

    if (check) {
        generate_pseudo_legal_moves(b, list);
        for (int i = 0; i < list.count; ++i) {
            const Move m = list.moves[i];
            scores[i] = (m.is_capture() || m.is_promotion()) ? score_qmove(b, m) : 0;
        }
        int legal_count = 0;
        int best = -INF;
        for (int i = 0; i < list.count; ++i) {
            pick_best(list, scores, i);
            const Move m = list.moves[i];
            const Undo undo = make_move(b, m);
            if (in_check(b, us)) {
                unmake_move(b, m, undo);
                continue;
            }
            ++legal_count;
            const int score = -qsearch(b, -beta, -alpha, distance + 1);
            unmake_move(b, m, undo);
            if (stopped) return 0;
            if (score > best) best = score;
            if (score >= beta) return beta;
            if (score > alpha) alpha = score;
        }
        return legal_count == 0 ? -(MATE_SCORE - distance) : best;
    }

    const int stand_pat = evaluate(b);
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;

    generate_captures_and_promotions(b, list);
    for (int i = 0; i < list.count; ++i) {
        scores[i] = score_qmove(b, list.moves[i]);
    }
    for (int i = 0; i < list.count; ++i) {
        pick_best(list, scores, i);
        const Move m = list.moves[i];
        if (!m.is_promotion()) {
            const int victim = MATERIAL[std::abs(b.sq[m.to()])];
            if (alpha < MATE_THRESHOLD && stand_pat + victim + DELTA_MARGIN < alpha) {
                continue;
            }
            if (see(b, m) < 0) continue;
        }
        const Undo undo = make_move(b, m);
        if (in_check(b, us)) {
            unmake_move(b, m, undo);
            continue;
        }
        const int score = -qsearch(b, -beta, -alpha, distance + 1);
        unmake_move(b, m, undo);
        if (stopped) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int Searcher::negamax(Board& b, int depth, int alpha, int beta, int distance,
                      int extensions, Move prev_move, int prev_piece, bool follow_pv) {
    if (check_time()) return 0;
    length[distance] = 0;
    if (is_insufficient_material(b)) return 0;

    const bool check = in_check(b, b.side_to_move);
    if (b.ply >= DRAW_PLY) {
        if (check && !has_legal_move(b)) return -(MATE_SCORE - distance);
        return 0;
    }
    if (distance >= MAX_PLY - 1) return evaluate(b);

    // Check extension (capped per branch to avoid perpetual-check explosion).
    if (check && extensions < MAX_CHECK_EXTENSIONS && distance < MAX_PLY - 2) {
        ++depth;
        ++extensions;
    }

    if (depth <= 0) return qsearch(b, alpha, beta, distance);

    const int orig_alpha = alpha;
    const bool is_root = distance == 0;
    TTEntry& tte = tt[b.hash & TT_MASK];
    Move tt_move{};
    if (tte.key == b.hash) {
        if (is_pseudo_legal(b, tte.best_move)) {
            tt_move = tte.best_move;
        }
        if (!is_root && tte.depth >= depth) {
            const Bound bound = tte.bound();
            const bool mate = is_mate_score(tte.score);
            const bool safe = mate
                ? tt_mate_safe_for_ply(tte.score, b.ply)
                : (b.ply + depth < DRAW_PLY);
            if (safe && bound != BOUND_NONE) {
                const int tt_score = score_from_tt(tte.score, distance);
                if (bound == BOUND_EXACT) return tt_score;
                if (bound == BOUND_LOWER && tt_score >= beta) return tt_score;
                if (bound == BOUND_UPPER && tt_score <= alpha) return tt_score;
            }
        }
    }

    MoveList list;
    generate_pseudo_legal_moves(b, list);
    const Move pv_move = follow_pv ? previous[distance] : Move{};
    const int prev_to = prev_piece != 0 ? prev_move.to() : 0;
    int scores[MAX_MOVES];
    for (int i = 0; i < list.count; ++i) {
        scores[i] = score_move(b, list.moves[i], tt_move, pv_move,
                               killers[distance], prev_piece, prev_to,
                               history, cont_history);
    }

    const Side us = b.side_to_move;
    const int sidx = side_index(us);
    Move quiet_tried[MAX_MOVES];
    int quiet_pieces[MAX_MOVES];
    int quiet_count = 0;

    int legal_count = 0;
    int best = -INF;
    Move best_move{};

    for (int i = 0; i < list.count; ++i) {
        pick_best(list, scores, i);
        const Move m = list.moves[i];
        const int moved_piece = b.sq[m.from()];
        const Undo undo = make_move(b, m);
        if (in_check(b, us)) {
            unmake_move(b, m, undo);
            continue;
        }
        ++legal_count;
        const int score = -negamax(b, depth - 1, -beta, -alpha, distance + 1,
                                   extensions, m, moved_piece, follow_pv && m == pv_move);
        unmake_move(b, m, undo);
        if (stopped) return 0;

        if (score > best) {
            best = score;
            best_move = m;
            pv[distance][0] = m;
            std::copy_n(pv[distance + 1], length[distance + 1], pv[distance] + 1);
            length[distance] = 1 + length[distance + 1];
        }
        if (score > alpha) alpha = score;
        if (alpha >= beta) {
            if (!m.is_capture() && !m.is_promotion()) {
                if (!(killers[distance][0] == m)) {
                    killers[distance][1] = killers[distance][0];
                    killers[distance][0] = m;
                }
                const int bonus = std::min(depth * depth * 16, 1600);
                update_history(history[sidx][m.from()][m.to()], bonus);
                if (prev_piece != 0) {
                    update_history(cont_history[prev_piece + 6][prev_to][moved_piece + 6][m.to()], bonus);
                }
                for (int q = 0; q < quiet_count; ++q) {
                    const Move qm = quiet_tried[q];
                    const int qp = quiet_pieces[q];
                    update_history(history[sidx][qm.from()][qm.to()], -bonus);
                    if (prev_piece != 0) {
                        update_history(cont_history[prev_piece + 6][prev_to][qp + 6][qm.to()], -bonus);
                    }
                }
            }
            break;
        }
        if (!m.is_capture() && !m.is_promotion() && quiet_count < MAX_MOVES) {
            quiet_tried[quiet_count] = m;
            quiet_pieces[quiet_count] = moved_piece;
            ++quiet_count;
        }
    }

    if (legal_count == 0) {
        return check ? -(MATE_SCORE - distance) : 0;
    }

    // Store to TT with ply-80 GHI protection.
    Bound bound = BOUND_EXACT;
    if (best <= orig_alpha) bound = BOUND_UPPER;
    else if (best >= beta) bound = BOUND_LOWER;

    const int tt_score = score_to_tt(best, distance);
    const bool mate = is_mate_score(tt_score);
    const bool store_bound = mate
        ? tt_mate_safe_for_ply(tt_score, b.ply)
        : (b.ply + depth < DRAW_PLY);

    const bool replace = (tte.key != b.hash) || (tte.age() != tt_age) ||
                         (store_bound && depth >= tte.depth);
    if (replace) {
        if (store_bound) {
            tte.key = b.hash;
            tte.score = tt_score;
            tte.best_move = best_move;
            tte.depth = static_cast<std::int8_t>(depth);
            tte.flags = static_cast<std::uint8_t>((tt_age << 2) | bound);
        } else if (tte.key != b.hash || tte.bound() == BOUND_NONE) {
            // Preserve move hint without storing a ply-80-tainted score bound.
            tte.key = b.hash;
            tte.score = 0;
            tte.best_move = best_move;
            tte.depth = -1;
            tte.flags = static_cast<std::uint8_t>((tt_age << 2) | BOUND_NONE);
        }
    }

    return best;
}

SearchResult Searcher::find_best_move(Board& b, int budget_ms) {
    deadline = Clock::now() + std::chrono::milliseconds(budget_ms);
    nodes = 0;
    completed_depth = 0;
    stopped = false;
    tt_age = static_cast<std::uint8_t>((tt_age + 1) & 63U);

    std::memset(killers, 0, sizeof(killers));
    for (int s = 0; s < 2; ++s) {
        for (int f = 0; f < NUM_SQUARES; ++f) {
            for (int t = 0; t < NUM_SQUARES; ++t) {
                history[s][f][t] /= 2;
            }
        }
    }

    SearchResult result;
    MoveList legal;
    generate_legal_moves(b, legal);
    if (!legal.count) {
        if (in_check(b, b.side_to_move)) result.score = -MATE_SCORE;
        return result;
    }
    if (is_insufficient_material(b) || b.ply >= DRAW_PLY) {
        result.move = legal.moves[0];
        return result;
    }

    result.move = legal.moves[0];
    const int max_depth = std::min(MAX_PLY - 16, DRAW_PLY - b.ply);
    for (int depth = 1; depth <= max_depth; ++depth) {
        if (depth > 1 && Clock::now() >= deadline) break;
        const int score = negamax(b, depth, -INF, INF, 0, 0, Move{}, 0, depth > 1);
        if (stopped || (depth > 1 && Clock::now() >= deadline)) break;
        result.move = pv[0][0];
        result.score = score;
        result.depth = depth;
        completed_depth = depth;
        std::copy_n(pv[0], length[0], previous);
        if (length[0] < MAX_PLY) previous[length[0]] = Move{};
        if (std::abs(score) > MATE_THRESHOLD) break;
    }

    // Safety net: guarantee the returned move is strictly legal.
    bool found_legal = false;
    for (int i = 0; i < legal.count; ++i) {
        if (legal.moves[i] == result.move) {
            found_legal = true;
            break;
        }
    }
    if (!found_legal) result.move = legal.moves[0];
    result.nodes = nodes;
    return result;
}
