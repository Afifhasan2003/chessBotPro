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

struct TTBucket {
    TTEntry slots[2]; // [0] = depth-preferred, [1] = always-replace
};
static_assert(sizeof(TTBucket) == 32, "TTBucket must be 32 bytes");

class Searcher {
public:
    Searcher();
    SearchResult find_best_move(Board& b, int budget_ms);
    void clear_tt();

private:
    static constexpr std::size_t TT_BUCKETS = 1ULL << 20; // 1,048,576 buckets * 32 B = 32 MB
    static constexpr std::size_t TT_MASK = TT_BUCKETS - 1;

    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline;
    std::uint64_t nodes = 0;
    int completed_depth = 0;
    bool stopped = false;

    std::vector<TTBucket> tt;
    std::uint8_t tt_age = 0;

    Move pv[MAX_PLY + 1][MAX_PLY + 1]{};
    int length[MAX_PLY + 1] = {};
    Move previous[MAX_PLY]{};

    Move killers[MAX_PLY][2]{};
    int history[2][NUM_SQUARES][NUM_SQUARES]{};
    int cont_history[13][NUM_SQUARES][13][NUM_SQUARES]{};
    int cap_history[13][NUM_SQUARES][7]{};

    bool check_time();
    TTEntry* probe_tt(std::uint64_t key);
    void store_tt(std::uint64_t key, int ply, int depth, int distance,
                  int score, Bound bound, Move best_move);
    int qsearch(Board& b, int alpha, int beta, int distance);
    int negamax(Board& b, int depth, int alpha, int beta, int distance,
                int extensions, Move prev_move, int prev_piece, bool follow_pv);
};
