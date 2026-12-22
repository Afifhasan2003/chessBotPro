#include "movegen.hpp"
#include <iostream>

namespace {
// The visitor returns true to stop early, e.g. for a terminal test at a leaf.
template<class Visitor>
bool visit_legal_moves(Board& b, Visitor visit) {
    const Side us = b.side_to_move;
    for (int from = 0; from < NUM_SQUARES; ++from) {
        const int piece = us * b.sq[from];
        if (piece <= 0) continue;
        const int row = from / BOARD_COLS, col = from % BOARD_COLS;
        auto try_move = [&](int r, int c) {
            const int to = square(r, c);
            const int target = us * b.sq[to];
            if (target > 0 || target == -KING) return false;
            const bool promote = piece == PAWN && r == (us == WHITE ? 0 : BOARD_ROWS - 1);
            const Move m(from, to, target != EMPTY, promote);
            const Undo undo = make_move(b, m);
            const bool legal = !in_check(b, us);
            unmake_move(b, m, undo);
            return legal && visit(m);
        };

        if (piece == PAWN) {
            const int r = row - us;
            if (!inside(r, col)) continue;
            if (!b.sq[square(r, col)] && try_move(r, col)) return true;
            for (int c : {col - 1, col + 1}) {
                if (inside(r, c) && b.sq[square(r, c)] && try_move(r, c)) return true;
            }
        } else if (piece == KNIGHT || piece == KING) {
            const Offset* steps = piece == KNIGHT ? KNIGHT_STEPS : DIRECTIONS;
            for (int i = 0; i < 8; ++i) {
                const int r = row + steps[i].row, c = col + steps[i].col;
                if (inside(r, c) && try_move(r, c)) return true;
            }
        } else {
            const int first = piece == BISHOP ? 4 : 0;
            const int end = piece == ROOK ? 4 : 8;
            for (int d = first; d < end; ++d) {
                const Offset step = DIRECTIONS[d];
                int r = row + step.row, c = col + step.col;
                while (inside(r, c)) {
                    if (try_move(r, c)) return true;
                    if (b.sq[square(r, c)]) break;
                    r += step.row;
                    c += step.col;
                }
            }
        }
    }
    return false;
}
}

void generate_legal_moves(Board& b, MoveList& list) {
    list.count = 0;
    visit_legal_moves(b, [&](Move m) { list.add(m); return false; });
}

bool has_legal_move(Board& b) {
    return visit_legal_moves(b, [](Move) { return true; });
}

namespace {
std::uint64_t count_nodes(Board& b, int depth, bool divide) {
    if (depth < 0) throw std::invalid_argument("Negative perft depth");
    if (depth == 0) return 1;
    MoveList list;
    generate_legal_moves(b, list);
    if (!divide && depth == 1) return list.count;
    std::uint64_t total = 0;
    for (int i = 0; i < list.count; ++i) {
        const Move m = list.moves[i];
        const Undo undo = make_move(b, m);
        const auto nodes = count_nodes(b, depth - 1, false);
        unmake_move(b, m, undo);
        if (divide) std::cout << move_to_uci(m) << " " << nodes << '\n';
        total += nodes;
    }
    return total;
}
}

std::uint64_t perft(Board& b, int depth) { return count_nodes(b, depth, false); }
std::uint64_t perft_divide(Board& b, int depth) { return count_nodes(b, depth, true); }
