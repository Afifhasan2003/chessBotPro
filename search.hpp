#pragma once

#include "types.hpp"
#include <chrono>
#include <cstdint>
#include <vector>

enum Bound : std::uint8_t {
    BOUND_NONE = 0,
    BOUND_EXACT = 1,
    BOUND_LOWER = 2,
    BOUND_UPPER = 3
};

struct TTEntry {
    std::uint64_t key = 0;
    std::int32_t score = 0;
    Move best_move{};
    std::int8_t depth = -1;
    std::uint8_t flags = 0;

    Bound bound() const { return static_cast<Bound>(flags & 3U); }
    std::uint8_t age() const { return static_cast<std::uint8_t>(flags >> 2); }
};
static_assert(sizeof(TTEntry) == 16, "TTEntry must be 16 bytes");

class Searcher {
public:
    Searcher();
    SearchResult find_best_move(Board& b, int budget_ms);
    void clear_tt();

private:
    static constexpr std::size_t TT_SIZE = 1ULL << 21; // 2,097,152 entries = 32 MB
    static constexpr std::size_t TT_MASK = TT_SIZE - 1;

    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline;
    std::uint64_t nodes = 0;
    int completed_depth = 0;
    bool stopped = false;

    std::vector<TTEntry> tt;
    std::uint8_t tt_age = 0;

    Move pv[MAX_PLY + 1][MAX_PLY + 1]{};
    int length[MAX_PLY + 1] = {};
    Move previous[MAX_PLY]{};

    Move killers[MAX_PLY][2]{};
    int history[2][NUM_SQUARES][NUM_SQUARES]{};
    int cont_history[13][NUM_SQUARES][13][NUM_SQUARES]{};

    bool check_time();
    int qsearch(Board& b, int alpha, int beta, int distance);
    int negamax(Board& b, int depth, int alpha, int beta, int distance,
                int extensions, Move prev_move, int prev_piece, bool follow_pv);
};
