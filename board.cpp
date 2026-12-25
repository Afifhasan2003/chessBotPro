#include "board.hpp"
#include "eval.hpp"
#include <cstdlib>

namespace {
std::uint64_t splitmix64(std::uint64_t& state) {
    std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

struct ZobristTables {
    std::uint64_t piece[13][NUM_SQUARES]{};
    std::uint64_t side = 0;

    ZobristTables() {
        std::uint64_t seed = 0x51A7C0FFEE123456ULL;
        for (int p = 0; p < 13; ++p) {
            if (p == 6) continue;
            for (int sq = 0; sq < NUM_SQUARES; ++sq) {
                piece[p][sq] = splitmix64(seed);
            }
        }
        side = splitmix64(seed);
    }
};

const ZobristTables& zobrist() {
    static const ZobristTables tables;
    return tables;
}
}

std::uint64_t compute_hash(const Board& b) {
    const auto& z = zobrist();
    std::uint64_t h = 0;
    for (int i = 0; i < NUM_SQUARES; ++i) {
        if (b.sq[i]) h ^= z.piece[b.sq[i] + 6][i];
    }
    if (b.side_to_move == BLACK) h ^= z.side;
    return h;
}

std::uint64_t compute_pawn_hash(const Board& b) {
    const auto& z = zobrist();
    std::uint64_t h = 0;
    for (int i = 0; i < NUM_SQUARES; ++i) {
        if (std::abs(b.sq[i]) == PAWN) h ^= z.piece[b.sq[i] + 6][i];
    }
    return h;
}

Board board_from_string(const std::string& position, Side side, int ply) {
    if (position.size() != NUM_SQUARES || ply < 0)
        throw std::invalid_argument("Invalid board size or ply");
    Board b;
    b.side_to_move = side;
    b.ply = ply;
    const std::string symbols = ".PNBRQKpnbrqk";
    for (int i = 0; i < NUM_SQUARES; ++i) {
        const auto index = symbols.find(position[i]);
        if (index == std::string::npos) throw std::invalid_argument("Unknown piece");
        if (index == 0) continue;
        int piece = static_cast<int>(index);
        if (piece > KING) piece = KING - piece;
        b.sq[i] = static_cast<std::int8_t>(piece);
        ++b.piece_count;
        if (std::abs(piece) == KING) {
            int& king = piece > 0 ? b.white_king_sq : b.black_king_sq;
            if (king != -1) throw std::invalid_argument("Duplicate king");
            king = i;
        }
    }
    if (b.white_king_sq < 0 || b.black_king_sq < 0)
        throw std::invalid_argument("Missing king");
    b.hash = compute_hash(b);
    b.pawn_hash = compute_pawn_hash(b);
    compute_eval_state(b, b.mg_score, b.eg_score, b.phase);
    return b;
}

Undo make_move(Board& b, Move m) {
    const auto& z = zobrist();
    const int from = m.from(), to = m.to();
    const Undo undo{b.sq[from], b.sq[to], b.hash, b.pawn_hash, b.mg_score, b.eg_score, b.phase};
    const std::int8_t placed = m.is_promotion()
        ? static_cast<std::int8_t>(b.side_to_move * QUEEN)
        : undo.moved;

    b.hash ^= z.piece[undo.moved + 6][from];
    if (std::abs(undo.moved) == PAWN) b.pawn_hash ^= z.piece[undo.moved + 6][from];
    update_eval_piece(b, undo.moved, from, -1);
    if (undo.captured) {
        b.hash ^= z.piece[undo.captured + 6][to];
        if (std::abs(undo.captured) == PAWN) b.pawn_hash ^= z.piece[undo.captured + 6][to];
        update_eval_piece(b, undo.captured, to, -1);
        --b.piece_count;
    }
    b.hash ^= z.piece[placed + 6][to];
    if (std::abs(placed) == PAWN) b.pawn_hash ^= z.piece[placed + 6][to];
    update_eval_piece(b, placed, to, 1);
    b.hash ^= z.side;

    b.sq[from] = EMPTY;
    b.sq[to] = placed;
    if (undo.moved == KING) b.white_king_sq = to;
    if (undo.moved == -KING) b.black_king_sq = to;
    b.side_to_move = opposite(b.side_to_move);
    ++b.ply;
    return undo;
}

void unmake_move(Board& b, Move m, Undo undo) {
    b.sq[m.from()] = undo.moved;
    b.sq[m.to()] = undo.captured;
    if (undo.moved == KING) b.white_king_sq = m.from();
    if (undo.moved == -KING) b.black_king_sq = m.from();
    if (undo.captured) ++b.piece_count;
    b.side_to_move = opposite(b.side_to_move);
    --b.ply;
    b.hash = undo.hash;
    b.pawn_hash = undo.pawn_hash;
    b.mg_score = undo.mg_score;
    b.eg_score = undo.eg_score;
    b.phase = undo.phase;
}

bool is_square_attacked(const Board& b, int target, Side by) {
    const int row = target / BOARD_COLS, col = target % BOARD_COLS;
    // Trace pawn attacks backwards from the target.
    for (int dc : {-1, 1}) {
        if (inside(row + by, col + dc) && b.sq[square(row + by, col + dc)] == by * PAWN)
            return true;
    }
    for (Offset step : KNIGHT_STEPS) {
        const int r = row + step.row, c = col + step.col;
        if (inside(r, c) && b.sq[square(r, c)] == by * KNIGHT) return true;
    }
    for (int d = 0; d < 8; ++d) {
        const Offset step = DIRECTIONS[d];
        int r = row + step.row, c = col + step.col;
        for (int distance = 1; inside(r, c); ++distance, r += step.row, c += step.col) {
            const int piece = by * b.sq[square(r, c)];
            if (!piece) continue;
            if (piece == QUEEN || piece == (d < 4 ? ROOK : BISHOP) ||
                (distance == 1 && piece == KING)) return true;
            break;
        }
    }
    return false;
}

bool in_check(const Board& b, Side side) {
    const int king = side == WHITE ? b.white_king_sq : b.black_king_sq;
    return is_square_attacked(b, king, opposite(side));
}

bool is_insufficient_material(const Board& b) { return b.piece_count == 2; }

std::string move_to_uci(Move m) {
    if (!m.bits) return "0000";
    std::string result;
    for (int sq : {m.from(), m.to()}) {
        result += static_cast<char>('a' + sq % BOARD_COLS);
        result += static_cast<char>('6' - sq / BOARD_COLS);
    }
    return result;
}
