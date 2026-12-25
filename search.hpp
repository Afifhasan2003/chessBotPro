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

struct alignas(64) TTBucket {
    TTEntry slots[4];
};
static_assert(sizeof(TTBucket) == 64, "TTBucket must be 64 bytes");

class Searcher {
public:
    Searcher();
    SearchResult find_best_move(Board& b, int budget_ms,
                                const std::vector<std::uint64_t>& history = {});
    void clear_tt();

private:
    static constexpr std::size_t TT_BUCKETS = 1ULL << 19; // 524,288 buckets * 64 B = 32 MB
    static constexpr std::size_t TT_MASK = TT_BUCKETS - 1;
    static constexpr std::size_t CORR_SIZE = 16384;

    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline;
    std::uint64_t nodes = 0;
    int completed_depth = 0;
    bool stopped = false;

    bool root_first_done = false;
    int root_best_score = -INF;
    Move root_best_move{};

    std::vector<TTBucket> tt;
    std::uint8_t tt_age = 0;

    Move pv[MAX_PLY + 1][MAX_PLY + 1]{};
    int length[MAX_PLY + 1] = {};
    Move previous[MAX_PLY]{};
    int eval_stack[MAX_PLY]{};
    std::uint64_t rep_stack[MAX_PLY]{};
    std::vector<std::uint64_t> game_history;
    Side root_side = WHITE;
    int contempt = 0;

    Move killers[MAX_PLY][2]{};
    Move countermoves[NUM_SQUARES][NUM_SQUARES]{};
    int history[2][NUM_SQUARES][NUM_SQUARES]{};
    int cont_history[13][NUM_SQUARES][13][NUM_SQUARES]{};
    int followup_history[13][NUM_SQUARES][13][NUM_SQUARES]{};
    int cap_history[13][NUM_SQUARES][7]{};
    int corr_history[2][CORR_SIZE]{};

    bool check_time();
    int draw_score(const Board& b) const;
    bool is_repetition(std::uint64_t key, int distance) const;
    TTEntry* probe_tt(std::uint64_t key);
    void store_tt(std::uint64_t key, int ply, int depth, int distance,
                  int score, Bound bound, Move best_move);
    int qsearch(Board& b, int alpha, int beta, int distance);
    int negamax(Board& b, int depth, int alpha, int beta, int distance,
                int extensions, Move prev_move, int prev_piece,
                Move prev2_move, int prev2_piece, bool follow_pv, bool allow_null,
                Move excluded_move = Move{});
};
