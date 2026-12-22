#include "movegen.hpp"
#include <cstdlib>
#include <iostream>

namespace {
template<bool CapturesAndPromosOnly, class Visitor>
bool visit_pseudo_legal_moves(const Board& b, Visitor visit) {
    const Side us = b.side_to_move;
    const int promo_row = us == WHITE ? 0 : BOARD_ROWS - 1;
    for (int from = 0; from < NUM_SQUARES; ++from) {
        const int piece = us * b.sq[from];
        if (piece <= 0) continue;
        const int row = from / BOARD_COLS, col = from % BOARD_COLS;
        auto try_move = [&](int r, int c) {
            const int to = square(r, c);
            const int target = us * b.sq[to];
            if (target > 0 || target == -KING) return false;
            const bool capture = target != EMPTY;
            const bool promote = piece == PAWN && r == promo_row;
            if constexpr (CapturesAndPromosOnly) {
                if (!capture && !promote) return false;
            }
            return visit(Move(from, to, capture, promote));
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

void generate_pseudo_legal_moves(const Board& b, MoveList& list) {
    list.count = 0;
    visit_pseudo_legal_moves<false>(b, [&](Move m) { list.add(m); return false; });
}

void generate_captures_and_promotions(const Board& b, MoveList& list) {
    list.count = 0;
    visit_pseudo_legal_moves<true>(b, [&](Move m) { list.add(m); return false; });
}

bool is_pseudo_legal(const Board& b, Move m) {
    if (!m.bits || (m.bits & ~0x0FFFU)) return false;
    const int from = m.from(), to = m.to();
    if (from >= NUM_SQUARES || to >= NUM_SQUARES || from == to) return false;
    const Side us = b.side_to_move;
    const int piece = us * b.sq[from];
    if (piece <= 0 || piece > KING) return false;
    const int target = us * b.sq[to];
    if (target > 0 || target == -KING) return false;
    const bool capture = target != EMPTY;
    if (m.is_capture() != capture) return false;

    const int fr = from / BOARD_COLS, fc = from % BOARD_COLS;
    const int tr = to / BOARD_COLS, tc = to % BOARD_COLS;
    const int dr = tr - fr, dc = tc - fc;
    const int adr = std::abs(dr), adc = std::abs(dc);

    if (piece == PAWN) {
        if (dr != -us) return false;
        const int promo_row = us == WHITE ? 0 : BOARD_ROWS - 1;
        if (m.is_promotion() != (tr == promo_row)) return false;
        if (dc == 0) return !capture;
        if (adc == 1) return capture;
        return false;
    }
    if (m.is_promotion()) return false;
    if (piece == KNIGHT) return (adr == 2 && adc == 1) || (adr == 1 && adc == 2);
    if (piece == KING) return adr <= 1 && adc <= 1;

    const bool ortho = dr == 0 || dc == 0;
    const bool diag = adr == adc;
    if (piece == ROOK && !ortho) return false;
    if (piece == BISHOP && !diag) return false;
    if (piece == QUEEN && !ortho && !diag) return false;

    const int sdr = (dr > 0) - (dr < 0);
    const int sdc = (dc > 0) - (dc < 0);
    int r = fr + sdr, c = fc + sdc;
    while (r != tr || c != tc) {
        if (b.sq[square(r, c)] != EMPTY) return false;
        r += sdr;
        c += sdc;
    }
    return true;
}

void generate_legal_moves(Board& b, MoveList& list) {
    MoveList pseudo;
    generate_pseudo_legal_moves(b, pseudo);
    list.count = 0;
    const Side us = b.side_to_move;
    for (int i = 0; i < pseudo.count; ++i) {
        const Move m = pseudo.moves[i];
        const Undo undo = make_move(b, m);
        const bool legal = !in_check(b, us);
        unmake_move(b, m, undo);
        if (legal) list.add(m);
    }
}

bool has_legal_move(Board& b) {
    const Side us = b.side_to_move;
    return visit_pseudo_legal_moves<false>(b, [&](Move m) {
        const Undo undo = make_move(b, m);
        const bool legal = !in_check(b, us);
        unmake_move(b, m, undo);
        return legal;
    });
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
