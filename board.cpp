#include "board.hpp"
#include <cstdlib>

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
    return b;
}

Undo make_move(Board& b, Move m) {
    const Undo undo{b.sq[m.from()], b.sq[m.to()]};
    b.sq[m.from()] = EMPTY;
    b.sq[m.to()] = m.is_promotion() ? b.side_to_move * QUEEN : undo.moved;
    if (undo.moved == KING) b.white_king_sq = m.to();
    if (undo.moved == -KING) b.black_king_sq = m.to();
    if (undo.captured) --b.piece_count;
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
