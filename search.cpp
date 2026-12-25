#include "search.hpp"
#include "eval.hpp"
#include "movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int MAX_CHECK_EXTENSIONS = 8;
constexpr int MAX_HISTORY = 16384;
constexpr int DELTA_MARGIN = 200;
constexpr int NMP_REDUCTION = 2;

struct LMRTable {
    int r[MAX_PLY][MAX_MOVES]{};
    LMRTable() {
        for (int d = 1; d < MAX_PLY; ++d) {
            for (int m = 1; m < MAX_MOVES; ++m) {
                r[d][m] = static_cast<int>(0.75 + std::log(d) * std::log(m) / 2.25);
            }
        }
    }
};

const LMRTable LMR;

std::uint64_t side_zobrist_key() {
    Board w, bl;
    w.side_to_move = WHITE;
    bl.side_to_move = BLACK;
    return compute_hash(w) ^ compute_hash(bl);
}

const std::uint64_t SIDE_KEY = side_zobrist_key();

bool has_non_pawn_material(const Board& b, Side s) {
    for (int i = 0; i < NUM_SQUARES; ++i) {
        const int p = b.sq[i];
        if (p != 0 && (p > 0 ? WHITE : BLACK) == s) {
            const int pt = std::abs(p);
            if (pt != PAWN && pt != KING) return true;
        }
    }
    return false;
}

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

int score_move(const Board& b, Move m, Move pv_move,
               const Move killers[2], Move countermove,
               int prev_piece, int prev_to,
               int prev2_piece, int prev2_to,
               const int history[2][NUM_SQUARES][NUM_SQUARES],
               const int cont_history[13][NUM_SQUARES][13][NUM_SQUARES],
               const int followup_history[13][NUM_SQUARES][13][NUM_SQUARES],
               const int cap_history[13][NUM_SQUARES][7]) {
    if (m == pv_move) return 1900000;
    if (m.is_promotion()) {
        const int victim = m.is_capture() ? MATERIAL[std::abs(b.sq[m.to()])] : 0;
        return 1500000 + victim;
    }
    if (m.is_capture()) {
        const int victim_type = std::abs(b.sq[m.to()]);
        const int victim = MATERIAL[victim_type];
        const int moved = b.sq[m.from()];
        const int attacker = std::abs(moved);
        const int ch = cap_history[moved + 6][m.to()][victim_type];
        if (see_ge(b, m, 0)) {
            return 1000000 + 100 * victim - (attacker == KING ? 1000 : MATERIAL[attacker]) + ch / 8;
        }
        return -100000 + see(b, m) + ch / 8;
    }
    if (m == killers[0]) return 900000;
    if (m == killers[1]) return 850000;
    if (countermove.bits && m == countermove) return 825000;
    const int sidx = side_index(b.side_to_move);
    int h = history[sidx][m.from()][m.to()];
    const int mp = b.sq[m.from()] + 6;
    if (prev_piece != 0) {
        h += cont_history[prev_piece + 6][prev_to][mp][m.to()];
    }
    if (prev2_piece != 0) {
        h += followup_history[prev2_piece + 6][prev2_to][mp][m.to()];
    }
    return h;
}

int score_qmove(const Board& b, Move m, Move tt_move,
                const int cap_history[13][NUM_SQUARES][7]) {
    if (m == tt_move) return 2000000;
    if (m.is_promotion()) {
        const int victim = m.is_capture() ? MATERIAL[std::abs(b.sq[m.to()])] : 0;
        return 1500000 + victim;
    }
    const int victim_type = std::abs(b.sq[m.to()]);
    const int victim = MATERIAL[victim_type];
    const int moved = b.sq[m.from()];
    const int attacker = std::abs(moved);
    const int ch = cap_history[moved + 6][m.to()][victim_type];
    return 1000000 + 100 * victim - (attacker == KING ? 1000 : MATERIAL[attacker]) + ch / 8;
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

Searcher::Searcher() : tt(TT_BUCKETS) {}

void Searcher::clear_tt() {
    std::fill(tt.begin(), tt.end(), TTBucket{});
    std::memset(countermoves, 0, sizeof(countermoves));
    std::memset(corr_history, 0, sizeof(corr_history));
    tt_age = 0;
}

int Searcher::draw_score(const Board& b) const {
    return (b.side_to_move == root_side) ? -contempt : contempt;
}

bool Searcher::is_repetition(std::uint64_t key, int distance) const {
    for (int i = distance - 2; i >= 0; i -= 2) {
        if (rep_stack[i] == key) return true;
    }
    for (std::uint64_t h : game_history) {
        if (h == key) return true;
    }
    return false;
}

bool Searcher::check_time() {
    ++nodes;
    if (completed_depth >= 1 && ((nodes & 1023) == 0) && Clock::now() >= deadline) {
        stopped = true;
        return true;
    }
    return false;
}

TTEntry* Searcher::probe_tt(std::uint64_t key) {
    TTBucket& bucket = tt[key & TT_MASK];
    for (int i = 0; i < 4; ++i) {
        if (bucket.slots[i].key == key) return &bucket.slots[i];
    }
    return nullptr;
}

void Searcher::store_tt(std::uint64_t key, int ply, int depth, int distance,
                        int score, Bound bound, Move best_move) {
    const int tt_score = score_to_tt(score, distance);
    const bool mate = is_mate_score(tt_score);
    const bool store_bound = mate
        ? tt_mate_safe_for_ply(tt_score, ply)
        : (ply + depth < DRAW_PLY);

    TTBucket& bucket = tt[key & TT_MASK];
    // 1. Update matching key in-place.
    for (int i = 0; i < 4; ++i) {
        TTEntry& e = bucket.slots[i];
        if (e.key == key) {
            if (store_bound) {
                if (e.bound() == BOUND_NONE || e.age() != tt_age || depth >= e.depth) {
                    e.score = tt_score;
                    e.best_move = best_move;
                    e.depth = static_cast<std::int8_t>(depth);
                    e.flags = static_cast<std::uint8_t>((tt_age << 2) | bound);
                }
            } else if (best_move.bits && e.bound() == BOUND_NONE) {
                e.best_move = best_move;
                e.flags = static_cast<std::uint8_t>((tt_age << 2) | BOUND_NONE);
            }
            return;
        }
    }

    if (!store_bound && !best_move.bits) return;

    // 2. Choose victim slot: empty / BOUND_NONE first, else lowest depth - 8 * age_diff.
    int victim = 0;
    int worst_quality = 1000000;
    for (int i = 0; i < 4; ++i) {
        const TTEntry& e = bucket.slots[i];
        if (e.key == 0 || e.bound() == BOUND_NONE) {
            victim = i;
            worst_quality = -1000000;
            break;
        }
        const int age_diff = static_cast<int>((tt_age - e.age()) & 63U);
        const int quality = static_cast<int>(e.depth) - 8 * age_diff;
        if (quality < worst_quality) {
            worst_quality = quality;
            victim = i;
        }
    }

    TTEntry& out = bucket.slots[victim];
    if (store_bound) {
        out.key = key;
        out.score = tt_score;
        out.best_move = best_move;
        out.depth = static_cast<std::int8_t>(depth);
        out.flags = static_cast<std::uint8_t>((tt_age << 2) | bound);
    } else if (out.key == 0 || out.bound() == BOUND_NONE) {
        // Only place move-hint-only entry in empty/boundless slot so we don't evict real bounds.
        out.key = key;
        out.score = 0;
        out.best_move = best_move;
        out.depth = -1;
        out.flags = static_cast<std::uint8_t>((tt_age << 2) | BOUND_NONE);
    }
}

int Searcher::qsearch(Board& b, int alpha, int beta, int distance) {
    if (check_time()) return 0;
    if (is_insufficient_material(b)) return draw_score(b);
    const bool check = in_check(b, b.side_to_move);
    if (b.ply >= DRAW_PLY) {
        if (check && !has_legal_move(b)) return -(MATE_SCORE - distance);
        return 0;
    }
    if (distance >= MAX_PLY - 1) return evaluate(b);

    Move tt_move{};
    const int orig_alpha = alpha;
    const bool q_tt_safe = b.ply + 8 < DRAW_PLY;
    if (TTEntry* tte = probe_tt(b.hash)) {
        if (is_pseudo_legal(b, tte->best_move)) tt_move = tte->best_move;
        const Bound bound = tte->bound();
        if (bound != BOUND_NONE && tte->depth >= 0) {
            const bool mate = is_mate_score(tte->score);
            const bool safe = mate ? tt_mate_safe_for_ply(tte->score, b.ply) : q_tt_safe;
            if (safe) {
                const int tt_score = score_from_tt(tte->score, distance);
                if (bound == BOUND_EXACT) return tt_score;
                if (bound == BOUND_LOWER && tt_score >= beta) return tt_score;
                if (bound == BOUND_UPPER && tt_score <= alpha) return tt_score;
            }
        }
    }

    MoveList list;
    int scores[MAX_MOVES];
    const Side us = b.side_to_move;

    if (check) {
        generate_pseudo_legal_moves(b, list);
        for (int i = 0; i < list.count; ++i) {
            const Move m = list.moves[i];
            scores[i] = (m == tt_move || m.is_capture() || m.is_promotion())
                ? score_qmove(b, m, tt_move, cap_history) : 0;
        }
        int legal_count = 0;
        int best = -INF;
        Move best_move{};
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
            if (score > best) {
                best = score;
                best_move = m;
            }
            if (score >= beta) {
                if (q_tt_safe || is_mate_score(score)) {
                    store_tt(b.hash, b.ply, 0, distance, score, BOUND_LOWER, m);
                }
                return beta;
            }
            if (score > alpha) alpha = score;
        }
        if (legal_count == 0) return -(MATE_SCORE - distance);
        if (q_tt_safe || is_mate_score(best)) {
            const Bound bound = best <= orig_alpha ? BOUND_UPPER : BOUND_EXACT;
            store_tt(b.hash, b.ply, 0, distance, best, bound, best_move);
        }
        return best;
    }

    const int stand_pat = evaluate(b);
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;

    generate_captures_and_promotions(b, list);
    for (int i = 0; i < list.count; ++i) {
        scores[i] = score_qmove(b, list.moves[i], tt_move, cap_history);
    }
    int best = stand_pat;
    Move best_move{};
    for (int i = 0; i < list.count; ++i) {
        pick_best(list, scores, i);
        const Move m = list.moves[i];
        if (!m.is_promotion()) {
            const int victim = MATERIAL[std::abs(b.sq[m.to()])];
            if (alpha < MATE_THRESHOLD && stand_pat + victim + DELTA_MARGIN < alpha) {
                continue;
            }
            if (!see_ge(b, m, 0)) continue;
        }
        const Undo undo = make_move(b, m);
        if (in_check(b, us)) {
            unmake_move(b, m, undo);
            continue;
        }
        const int score = -qsearch(b, -beta, -alpha, distance + 1);
        unmake_move(b, m, undo);
        if (stopped) return 0;
        if (score > best) {
            best = score;
            best_move = m;
        }
        if (score >= beta) {
            if (q_tt_safe || is_mate_score(score)) {
                store_tt(b.hash, b.ply, 0, distance, score, BOUND_LOWER, m);
            }
            return beta;
        }
        if (score > alpha) alpha = score;
    }
    if (q_tt_safe || is_mate_score(best)) {
        const Bound bound = best <= orig_alpha ? BOUND_UPPER : BOUND_EXACT;
        store_tt(b.hash, b.ply, 0, distance, best, bound, best_move);
    }
    return alpha;
}

int Searcher::negamax(Board& b, int depth, int alpha, int beta, int distance,
                      int extensions, Move prev_move, int prev_piece,
                      Move prev2_move, int prev2_piece, bool follow_pv, bool allow_null,
                      Move excluded_move) {
    if (check_time()) return 0;
    length[distance] = 0;
    rep_stack[distance] = b.hash;
    if (is_insufficient_material(b)) return draw_score(b);

    const bool check = in_check(b, b.side_to_move);
    if (b.ply >= DRAW_PLY) {
        if (check && !has_legal_move(b)) return -(MATE_SCORE - distance);
        return 0;
    }
    if (distance > 0 && !excluded_move.bits && is_repetition(b.hash, distance)) {
        const int ds = draw_score(b);
        if (contempt > 0) {
            return (b.side_to_move == root_side) ? (ds - 25) : (ds + 25);
        }
        return ds;
    }
    if (distance >= MAX_PLY - 1) return evaluate(b);

    // Mate Distance Pruning (100% exact).
    if (distance > 0) {
        alpha = std::max(alpha, -(MATE_SCORE - distance));
        beta = std::min(beta, MATE_SCORE - distance - 1);
        if (alpha >= beta) return alpha;
    }

    // Check extension (capped per branch to avoid perpetual-check explosion).
    if (check && extensions < MAX_CHECK_EXTENSIONS && distance < MAX_PLY - 2) {
        ++depth;
        ++extensions;
    }

    if (depth <= 0) return qsearch(b, alpha, beta, distance);

    const int orig_alpha = alpha;
    const bool is_root = distance == 0;
    Move tt_move{};
    int tt_score = 0;
    int tt_depth = -1;
    Bound tt_bound = BOUND_NONE;
    bool tt_safe = false;
    if (!excluded_move.bits) {
        if (TTEntry* tte = probe_tt(b.hash)) {
            if (is_pseudo_legal(b, tte->best_move)) {
                tt_move = tte->best_move;
            }
            const Bound bound = tte->bound();
            const bool mate = is_mate_score(tte->score);
            const bool safe = mate
                ? tt_mate_safe_for_ply(tte->score, b.ply)
                : (b.ply + depth < DRAW_PLY);
            tt_depth = tte->depth;
            tt_bound = bound;
            tt_safe = safe && bound != BOUND_NONE;
            tt_score = score_from_tt(tte->score, distance);
            if (!is_root && tte->depth >= depth && tt_safe) {
                if (bound == BOUND_EXACT) return tt_score;
                if (bound == BOUND_LOWER && tt_score >= beta) return tt_score;
                if (bound == BOUND_UPPER && tt_score <= alpha) return tt_score;
            }
        }
    }

    // Internal Iterative Reductions (IIR): reduce depth by 1 if no TT move at depth >= 4.
    if (!excluded_move.bits && depth >= 4 && !tt_move.bits) {
        --depth;
    }

    const int raw_eval = check ? -INF : evaluate(b);
    const int corr = check ? 0 : corr_history[side_index(b.side_to_move)][b.pawn_hash & (CORR_SIZE - 1)] / 16;
    const int static_eval = check ? -INF : std::clamp(raw_eval + corr, -MATE_THRESHOLD + 1, MATE_THRESHOLD - 1);
    eval_stack[distance] = static_eval;
    const bool improving = !check &&
        (distance < 2 || eval_stack[distance - 2] == -INF || static_eval >= eval_stack[distance - 2]);

    // Reverse Futility Pruning (RFP) at low depth, guarded against DRAW_PLY.
    if (!is_root && !excluded_move.bits && !check && depth <= 5 && b.ply + depth < DRAW_PLY &&
        !is_mate_score(beta) && !is_mate_score(alpha)) {
        const int rfp_margin = (improving ? 65 : 90) * depth;
        if (static_eval - rfp_margin >= beta) {
            return static_eval;
        }
    }

    // Null Move Pruning (NMP) guarded against zugzwang and DRAW_PLY.
    if (!is_root && !excluded_move.bits && !check && allow_null && depth >= 3 && b.ply + 1 < DRAW_PLY &&
        !is_mate_score(beta) && has_non_pawn_material(b, b.side_to_move) &&
        static_eval >= beta) {
        const std::uint64_t saved_hash = b.hash;
        b.side_to_move = opposite(b.side_to_move);
        ++b.ply;
        b.hash ^= SIDE_KEY;
        const int null_score = -negamax(b, depth - 1 - NMP_REDUCTION, -beta, -beta + 1,
                                        distance + 1, extensions, Move{}, 0,
                                        prev_move, prev_piece, false, false);
        b.side_to_move = opposite(b.side_to_move);
        --b.ply;
        b.hash = saved_hash;
        if (stopped) return 0;
        if (null_score >= beta) {
            return is_mate_score(null_score) ? beta : null_score;
        }
    }

    const Side us = b.side_to_move;
    const int sidx = side_index(us);
    const Move pv_move = follow_pv ? previous[distance] : Move{};
    const int prev_from = prev_piece != 0 ? prev_move.from() : 0;
    const int prev_to = prev_piece != 0 ? prev_move.to() : 0;
    const int prev2_to = prev2_piece != 0 ? prev2_move.to() : 0;
    const Move countermove = prev_piece != 0 ? countermoves[prev_from][prev_to] : Move{};

    Move quiet_tried[MAX_MOVES];
    int quiet_pieces[MAX_MOVES];
    int quiet_count = 0;
    Move cap_tried[MAX_MOVES];
    int cap_moved[MAX_MOVES];
    int cap_victims[MAX_MOVES];
    int cap_count = 0;

    int legal_count = 0;
    int best = -INF;
    Move best_move{};
    bool cutoff = false;

    auto record_cutoff = [&](Move m, int moved_piece, int victim_type) {
        const int bonus = std::min(depth * depth * 16, 1600);
        if (!m.is_capture() && !m.is_promotion()) {
            if (!(killers[distance][0] == m)) {
                killers[distance][1] = killers[distance][0];
                killers[distance][0] = m;
            }
            if (prev_piece != 0) {
                countermoves[prev_from][prev_to] = m;
            }
            update_history(history[sidx][m.from()][m.to()], bonus);
            if (prev_piece != 0) {
                update_history(cont_history[prev_piece + 6][prev_to][moved_piece + 6][m.to()], bonus);
            }
            if (prev2_piece != 0) {
                update_history(followup_history[prev2_piece + 6][prev2_to][moved_piece + 6][m.to()], bonus);
            }
            for (int q = 0; q < quiet_count; ++q) {
                const Move qm = quiet_tried[q];
                const int qp = quiet_pieces[q];
                update_history(history[sidx][qm.from()][qm.to()], -bonus);
                if (prev_piece != 0) {
                    update_history(cont_history[prev_piece + 6][prev_to][qp + 6][qm.to()], -bonus);
                }
                if (prev2_piece != 0) {
                    update_history(followup_history[prev2_piece + 6][prev2_to][qp + 6][qm.to()], -bonus);
                }
            }
        } else if (m.is_capture()) {
            update_history(cap_history[moved_piece + 6][m.to()][victim_type], bonus);
            for (int c = 0; c < cap_count; ++c) {
                update_history(cap_history[cap_moved[c] + 6][cap_tried[c].to()][cap_victims[c]], -bonus);
            }
        }
    };

    int tt_ext = 0;
    auto search_move = [&](Move m) -> bool {
        const int moved_piece = b.sq[m.from()];
        const int victim_type = m.is_capture() ? std::abs(b.sq[m.to()]) : 0;
        const Undo undo = make_move(b, m);
        __builtin_prefetch(&tt[b.hash & TT_MASK]);
        if (in_check(b, us)) {
            unmake_move(b, m, undo);
            return false;
        }
        ++legal_count;
        const bool gives_check = in_check(b, b.side_to_move);
        const int ext = (m == tt_move) ? tt_ext : 0;
        int score;
        if (legal_count == 1) {
            score = -negamax(b, depth - 1 + ext, -beta, -alpha, distance + 1,
                             extensions + ext, m, moved_piece,
                             prev_move, prev_piece, follow_pv && m == pv_move, true);
        } else {
            int new_depth = depth - 1;
            const bool is_quiet = !m.is_capture() && !m.is_promotion();
            if (depth >= 3 && legal_count >= 3 && is_quiet && !check && !gives_check &&
                !(m == killers[distance][0]) && !(m == killers[distance][1])) {
                int r = LMR.r[std::min(depth, MAX_PLY - 1)][std::min(legal_count, MAX_MOVES - 1)];
                if (!improving) ++r;
                const int hist_score = history[sidx][m.from()][m.to()] +
                    (prev_piece != 0 ? cont_history[prev_piece + 6][prev_to][moved_piece + 6][m.to()] : 0);
                if (hist_score > 4000) --r;
                else if (hist_score < -2000) ++r;
                new_depth = std::clamp(depth - 1 - r, 1, depth - 1);
            }
            score = -negamax(b, new_depth, -alpha - 1, -alpha, distance + 1,
                             extensions, m, moved_piece,
                             prev_move, prev_piece, false, true);
            if (!stopped && score > alpha && new_depth < depth - 1) {
                score = -negamax(b, depth - 1, -alpha - 1, -alpha, distance + 1,
                                 extensions, m, moved_piece,
                                 prev_move, prev_piece, false, true);
            }
            if (!stopped && score > alpha && score < beta) {
                score = -negamax(b, depth - 1, -beta, -alpha, distance + 1,
                                 extensions, m, moved_piece,
                                 prev_move, prev_piece, follow_pv && m == pv_move, true);
            }
        }
        unmake_move(b, m, undo);
        if (stopped) return true;

        if (is_root) {
            if (legal_count == 1) root_first_done = true;
            if (score > root_best_score) {
                root_best_score = score;
                root_best_move = m;
            }
        }
        if (score > best) {
            best = score;
            best_move = m;
            pv[distance][0] = m;
            std::copy_n(pv[distance + 1], length[distance + 1], pv[distance] + 1);
            length[distance] = 1 + length[distance + 1];
        }
        if (score > alpha) alpha = score;
        if (alpha >= beta) {
            record_cutoff(m, moved_piece, victim_type);
            cutoff = true;
            return true;
        }
        if (!m.is_capture() && !m.is_promotion() && quiet_count < MAX_MOVES) {
            quiet_tried[quiet_count] = m;
            quiet_pieces[quiet_count] = moved_piece;
            ++quiet_count;
        } else if (m.is_capture() && cap_count < MAX_MOVES) {
            cap_tried[cap_count] = m;
            cap_moved[cap_count] = moved_piece;
            cap_victims[cap_count] = victim_type;
            ++cap_count;
        }
        return false;
    };

    // Staged TT move: try validated TT move BEFORE generating moves or running SEE.
    if (tt_move.bits && !(tt_move == excluded_move)) {
        if (!is_root && !excluded_move.bits && depth >= 7 && tt_depth >= depth - 3 &&
            tt_safe && (tt_bound == BOUND_LOWER || tt_bound == BOUND_EXACT) &&
            !is_mate_score(tt_score) && b.ply + depth < DRAW_PLY &&
            distance < MAX_PLY - 2 && extensions < MAX_CHECK_EXTENSIONS) {
            const int singular_beta = tt_score - 2 * depth;
            const int singular_depth = (depth - 1) / 2;
            const int se_score = negamax(b, singular_depth, singular_beta - 1, singular_beta,
                                         distance, extensions, prev_move, prev_piece,
                                         prev2_move, prev2_piece, false, false, tt_move);
            if (stopped) return 0;
            if (se_score < singular_beta) {
                tt_ext = 1;
            }
        }
        if (search_move(tt_move)) {
            if (stopped) return 0;
        }
    }

    if (!cutoff) {
        MoveList list;
        generate_pseudo_legal_moves(b, list);
        int scores[MAX_MOVES];
        for (int i = 0; i < list.count; ++i) {
            const Move m = list.moves[i];
            if (m == tt_move || m == excluded_move) {
                scores[i] = -INF;
            } else {
                scores[i] = score_move(b, m, pv_move, killers[distance], countermove,
                                       prev_piece, prev_to, prev2_piece, prev2_to,
                                       history, cont_history, followup_history, cap_history);
            }
        }
        for (int i = 0; i < list.count; ++i) {
            pick_best(list, scores, i);
            const Move m = list.moves[i];
            if (m == tt_move || m == excluded_move) continue;
            if (search_move(m)) {
                if (stopped) return 0;
                break;
            }
        }
    }

    if (legal_count == 0) {
        return excluded_move.bits ? alpha : (check ? -(MATE_SCORE - distance) : draw_score(b));
    }

    Bound bound = BOUND_EXACT;
    if (best <= orig_alpha) bound = BOUND_UPPER;
    else if (best >= beta) bound = BOUND_LOWER;

    if (!excluded_move.bits) {
        store_tt(b.hash, b.ply, depth, distance, best, bound, best_move);
        if (!check && !is_mate_score(best) &&
            (bound == BOUND_EXACT ||
             (bound == BOUND_LOWER && best > static_eval) ||
             (bound == BOUND_UPPER && best < static_eval))) {
            int& ce = corr_history[side_index(b.side_to_move)][b.pawn_hash & (CORR_SIZE - 1)];
            const int target = std::clamp((best - raw_eval) * 16, -4096, 4096);
            const int weight = std::min(depth * depth + 1, 64);
            ce = (ce * (256 - weight) + target * weight) / 256;
        }
    }
    return best;
}

SearchResult Searcher::find_best_move(Board& b, int budget_ms,
                                      const std::vector<std::uint64_t>& hist_hashes) {
    deadline = Clock::now() + std::chrono::milliseconds(budget_ms);
    nodes = 0;
    completed_depth = 0;
    stopped = false;
    tt_age = static_cast<std::uint8_t>((tt_age + 1) & 63U);
    game_history = hist_hashes;
    root_side = b.side_to_move;
    const int root_eval = evaluate(b);
    if (root_eval >= 0) {
        contempt = 20;
    } else if (root_eval > -150) {
        contempt = 20 + root_eval * 20 / 150;
    } else {
        contempt = 0;
    }

    std::memset(killers, 0, sizeof(killers));
    for (int s = 0; s < 2; ++s) {
        for (int f = 0; f < NUM_SQUARES; ++f) {
            for (int t = 0; t < NUM_SQUARES; ++t) {
                history[s][f][t] /= 2;
            }
        }
    }
    for (int pp = 0; pp < 13; ++pp) {
        for (int pt = 0; pt < NUM_SQUARES; ++pt) {
            for (int mp = 0; mp < 13; ++mp) {
                for (int mt = 0; mt < NUM_SQUARES; ++mt) {
                    cont_history[pp][pt][mp][mt] /= 2;
                    followup_history[pp][pt][mp][mt] /= 2;
                }
            }
        }
    }
    for (int mp = 0; mp < 13; ++mp) {
        for (int mt = 0; mt < NUM_SQUARES; ++mt) {
            for (int vt = 0; vt < 7; ++vt) {
                cap_history[mp][mt][vt] /= 2;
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
    // Only-move instant exit: return immediately after depth 1.
    const int max_depth = (legal.count == 1) ? 1 : std::min(MAX_PLY - 16, DRAW_PLY - b.ply);
    for (int depth = 1; depth <= max_depth; ++depth) {
        if (depth > 1 && Clock::now() >= deadline) break;

        int delta = 50;
        int alpha = -INF;
        int beta = INF;
        if (depth >= 4 && !is_mate_score(result.score)) {
            alpha = std::max(-INF, result.score - delta);
            beta = std::min(INF, result.score + delta);
        }

        int score = 0;
        while (true) {
            root_first_done = false;
            root_best_score = -INF;
            root_best_move = Move{};
            score = negamax(b, depth, alpha, beta, 0, 0, Move{}, 0, Move{}, 0, depth > 1, true);
            if (stopped || (depth > 1 && Clock::now() >= deadline)) break;
            if (score <= alpha && alpha > -INF) {
                alpha = (delta >= 2000 || score - delta < -MATE_THRESHOLD)
                    ? -INF : std::max(-INF, score - delta);
                delta *= 2;
            } else if (score >= beta && beta < INF) {
                beta = (delta >= 2000 || score + delta > MATE_THRESHOLD)
                    ? INF : std::min(INF, score + delta);
                delta *= 2;
            } else {
                break;
            }
        }

        if (stopped || (depth > 1 && Clock::now() >= deadline)) {
            // Partial-iteration recovery: keep a new best move that beat move #1 on full window.
            if (depth > 1 && root_first_done && root_best_move.bits && !(root_best_move == result.move)) {
                result.move = root_best_move;
                result.score = root_best_score;
            }
            break;
        }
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
