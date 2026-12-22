#include "search.hpp"
#include "eval.hpp"
#include "movegen.hpp"

#include <algorithm>
#include <cstdlib>

namespace {
int priority(const Board& b, Move m, Move pv) {
    if (m == pv) return 1000000;
    int score = m.is_promotion() ? 100000 : 0;
    if (m.is_capture()) {
        const int victim = MATERIAL[std::abs(b.sq[m.to()])];
        const int attacker = std::abs(b.sq[m.from()]);
        // Even a 20-centipawn victim difference outweighs any attacker difference.
        score += 100 * victim - (attacker == KING ? 1000 : MATERIAL[attacker]);
    }
    return score;
}

void order_moves(const Board& b, MoveList& list, Move pv) {
    int scores[MAX_MOVES];
    for (int i = 0; i < list.count; ++i) {
        const Move m = list.moves[i];
        const int score = priority(b, m, pv);
        int j = i;
        while (j > 0 && scores[j - 1] < score) {
            scores[j] = scores[j - 1];
            list.moves[j] = list.moves[j - 1];
            --j;
        }
        scores[j] = score;
        list.moves[j] = m;
    }
}
}

int Searcher::negamax(Board& b, int depth, int alpha, int beta, int distance, bool follow_pv) {
    if ((++nodes & 1023) == 0 && Clock::now() >= deadline) {
        stopped = true;
        return 0;
    }
    length[distance] = 0;
    if (is_insufficient_material(b)) return 0;
    const bool leaf = depth == 0 || b.ply >= DRAW_PLY;
    MoveList list;
    if (!leaf) generate_legal_moves(b, list);
    // A mating move on ply 80 still wins. Check terminal positions at the horizon too.
    if (leaf ? !has_legal_move(b) : list.count == 0)
        return in_check(b, b.side_to_move) ? -(MATE_SCORE - distance) : 0;
    if (b.ply >= DRAW_PLY) return 0;
    if (depth == 0) return evaluate(b);

    const Move preferred = follow_pv ? previous[distance] : Move{};
    order_moves(b, list, preferred);
    int best = -INF;
    for (int i = 0; i < list.count; ++i) {
        const Move m = list.moves[i];
        const Undo undo = make_move(b, m);
        const int score = -negamax(b, depth - 1, -beta, -alpha, distance + 1, m == preferred);
        unmake_move(b, m, undo);
        if (stopped) return 0;
        if (score > best) {
            best = score;
            pv[distance][0] = m;
            std::copy_n(pv[distance + 1], length[distance + 1], pv[distance] + 1);
            length[distance] = 1 + length[distance + 1];
        }
        alpha = std::max(alpha, best);
        if (alpha >= beta) break;
    }
    return best;
}

SearchResult Searcher::find_best_move(Board& b, int budget_ms) {
    deadline = Clock::now() + std::chrono::milliseconds(budget_ms);
    nodes = 0;
    stopped = false;
    SearchResult result;
    MoveList legal;
    generate_legal_moves(b, legal);
    if (!legal.count) {
        if (in_check(b, b.side_to_move)) result.score = -MATE_SCORE;
        return result;
    }
    if (is_insufficient_material(b) || b.ply >= DRAW_PLY) return result;
    result.move = legal.moves[0];
    for (int depth = 1; depth <= DRAW_PLY - b.ply; ++depth) {
        if (Clock::now() >= deadline) break;
        const int score = negamax(b, depth, -INF, INF, 0, depth > 1);
        if (stopped || Clock::now() >= deadline) break;
        result.move = pv[0][0];
        result.score = score;
        result.depth = depth;
        std::copy_n(pv[0], length[0], previous);
        if (length[0] < DRAW_PLY) previous[length[0]] = Move{};
        if (std::abs(score) >= MATE_SCORE - DRAW_PLY) break;
    }
    result.nodes = nodes;
    return result;
}
