#pragma once

#include "types.hpp"
#include <chrono>

class Searcher {
public:
    SearchResult find_best_move(Board& b, int budget_ms);

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline;
    std::uint64_t nodes = 0;
    bool stopped = false;

    // Each row holds the best continuation from one ply of the current search.
    Move pv[DRAW_PLY + 1][DRAW_PLY + 1];
    int length[DRAW_PLY + 1] = {};
    Move previous[DRAW_PLY];

    int negamax(Board& b, int depth, int alpha, int beta, int distance, bool follow_pv);
};
