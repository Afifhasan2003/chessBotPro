#include "eval.hpp"
#include "movegen.hpp"
#include "search.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <memory>
#include <sstream>
#include <vector>

namespace {
bool check_zobrist_and_qmovegen(Board& b, int depth, std::uint64_t& visited) {
    ++visited;
    if (b.hash != compute_hash(b) || b.pawn_hash != compute_pawn_hash(b)) {
        std::cerr << "FAIL: Zobrist mismatch at depth " << depth << '\n';
        return false;
    }
    MoveList pseudo, qlist;
    generate_pseudo_legal_moves(b, pseudo);
    generate_captures_and_promotions(b, qlist);

    std::vector<std::uint16_t> expected_q, got_q;
    for (int i = 0; i < pseudo.count; ++i) {
        if (!is_pseudo_legal(b, pseudo.moves[i])) {
            std::cerr << "FAIL: generated pseudo move failed is_pseudo_legal\n";
            return false;
        }
        if (pseudo.moves[i].is_capture() || pseudo.moves[i].is_promotion()) {
            expected_q.push_back(pseudo.moves[i].bits);
        }
    }
    for (int i = 0; i < qlist.count; ++i) got_q.push_back(qlist.moves[i].bits);
    std::sort(expected_q.begin(), expected_q.end());
    std::sort(got_q.begin(), got_q.end());
    if (expected_q != got_q) {
        std::cerr << "FAIL: generate_captures_and_promotions mismatch\n";
        return false;
    }

    if (depth == 0) return true;
    MoveList legal;
    generate_legal_moves(b, legal);
    for (int i = 0; i < legal.count; ++i) {
        const Move m = legal.moves[i];
        const std::uint64_t old_h = b.hash, old_ph = b.pawn_hash;
        const Undo undo = make_move(b, m);
        const bool ok = check_zobrist_and_qmovegen(b, depth - 1, visited);
        unmake_move(b, m, undo);
        if (b.hash != old_h || b.pawn_hash != old_ph) {
            std::cerr << "FAIL: unmake did not restore Zobrist\n";
            return false;
        }
        if (!ok) return false;
    }
    return true;
}

int run_phase1_tests() {
    bool ok = true;

    // 1. Zobrist + capture/promo movegen + is_pseudo_legal across perft 4.
    Board start = board_from_string(START_BOARD);
    std::uint64_t visited = 0;
    const bool z_ok = check_zobrist_and_qmovegen(start, 4, visited);
    std::cout << (z_ok ? "[PASS]" : "[FAIL]") << " Zobrist & qmovegen integrity (" << visited << " nodes)\n";
    ok = ok && z_ok;

    // 2. is_pseudo_legal negative checks.
    const bool neg1 = !is_pseudo_legal(start, Move{});
    const bool neg2 = !is_pseudo_legal(start, Move(square(5, 0), square(0, 0), false, false)); // blocked rook
    const bool neg3 = !is_pseudo_legal(start, Move(square(4, 0), square(3, 0), true, false));  // bad capture flag
    const bool neg4 = !is_pseudo_legal(start, Move(square(5, 4), square(4, 4), true, false));  // king takes own pawn
    const bool ip_ok = neg1 && neg2 && neg3 && neg4;
    std::cout << (ip_ok ? "[PASS]" : "[FAIL]") << " is_pseudo_legal negative checks\n";
    ok = ok && ip_ok;

    // 3. SEE unit tests.
    Board b_pxq = board_from_string("k..r." "...q." "..P.." "....." "....." "....K");
    const int see_pxq = see(b_pxq, Move(square(2, 2), square(1, 3), true, false));
    Board b_rxr_eq = board_from_string("k..rr" "....." "....." "....." "....R" "....K");
    const int see_rxr_eq = see(b_rxr_eq, Move(square(4, 4), square(0, 4), true, false));
    Board b_qxp = board_from_string("k...." "..p.." "...p." "...Q." "....." "....K");
    const int see_qxp = see(b_qxp, Move(square(3, 3), square(2, 3), true, false));
    Board b_xray = board_from_string("k...q" "....r" "....." "....Q" "....R" "K....");
    const int see_xray = see(b_xray, Move(square(3, 4), square(1, 4), true, false));
    Board b_promo = board_from_string("k..qr" "...P." "....." "....." "....." "....K");
    const int see_promo = see(b_promo, Move(square(1, 3), square(0, 4), true, true));

    const bool see_ok = (see_pxq == 800) && (see_rxr_eq == 0) && (see_qxp == -800) &&
                        (see_xray == 500) && (see_promo == 400) &&
                        see_ge(b_pxq, Move(square(2, 2), square(1, 3), true, false), 0) &&
                        see_ge(b_rxr_eq, Move(square(4, 4), square(0, 4), true, false), 0) &&
                        !see_ge(b_qxp, Move(square(3, 3), square(2, 3), true, false), 0) &&
                        see_ge(b_xray, Move(square(3, 4), square(1, 4), true, false), 0) &&
                        see_ge(b_promo, Move(square(1, 3), square(0, 4), true, true), 0);
    std::cout << (see_ok ? "[PASS]" : "[FAIL]")
              << " SEE tests (PxQ=" << see_pxq << " RxR=" << see_rxr_eq
              << " QxP=" << see_qxp << " xray=" << see_xray
              << " promo=" << see_promo << ")\n";
    ok = ok && see_ok;

    // 4. TT ply-80 GHI test: same board winning at ply 20 must NOT be poisoned by ply 78 draw.
    auto searcher = std::make_unique<Searcher>();
    const std::string pos_ghi = "k...." "....." "..Q.." "....." "....." "....K";
    Board b78 = board_from_string(pos_ghi, WHITE, 78);
    const auto r78 = searcher->find_best_move(b78, 200);
    Board b20 = board_from_string(pos_ghi, WHITE, 20);
    const auto r20 = searcher->find_best_move(b20, 200);
    const bool ghi_ok = (r78.score == 0) && (r20.score > 500);
    std::cout << (ghi_ok ? "[PASS]" : "[FAIL]")
              << " TT ply-80 GHI (ply78 score=" << r78.score << ", ply20 score=" << r20.score << ")\n";
    ok = ok && ghi_ok;

    // 5. TT mate-in-2 score accuracy on repeat probe.
    searcher->clear_tt();
    const std::string pos_m2 = "k...." "....." ".QK.." "....." "....." ".....";
    Board bm2_a = board_from_string(pos_m2, WHITE, 30);
    const auto rm2_a = searcher->find_best_move(bm2_a, 200);
    Board bm2_b = board_from_string(pos_m2, WHITE, 30);
    const auto rm2_b = searcher->find_best_move(bm2_b, 200);
    const bool mate_ok = (rm2_a.score == MATE_SCORE - 1 || rm2_a.score == MATE_SCORE - 3) &&
                         (rm2_a.score == rm2_b.score);
    std::cout << (mate_ok ? "[PASS]" : "[FAIL]")
              << " TT mate score stability (first=" << rm2_a.score << ", second=" << rm2_b.score << ")\n";
    ok = ok && mate_ok;

    return ok ? 0 : 1;
}
}

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc == 2 && std::string(argv[1]) == "--test-phase1") {
        return run_phase1_tests();
    }
    if (argc != 1) {
        int depth;
        std::istringstream argument(argc == 3 ? argv[2] : "");
        std::string extra;
        if (argc != 3 || std::string(argv[1]) != "--perft" ||
            !(argument >> depth) || (argument >> extra) || depth < 0 || depth > DRAW_PLY) {
            std::cerr << "Usage: engine [--perft <depth> | --test-phase1]\n";
            return 1;
        }
        Board b = board_from_string(START_BOARD);
        const auto start = std::chrono::steady_clock::now();
        const auto nodes = perft(b, depth);
        const std::chrono::duration<double, std::milli> elapsed =
            std::chrono::steady_clock::now() - start;
        std::cout << "perft " << depth << ": " << nodes << " nodes in "
                  << elapsed.count() << " ms\n";
        return 0;
    }

    auto searcher = std::make_unique<Searcher>();
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        std::istringstream input(line);
        std::string command, position, extra;
        int you, ply, budget;
        try {
            if (!(input >> command >> position >> you >> ply >> budget) ||
                command != "go" || (you != 1 && you != 2) || (input >> extra) ||
                ply < 0 || ply > DRAW_PLY || budget < 0)
                throw std::invalid_argument("Expected go <board> <1|2> <ply> <budget_ms>");
            Board b = board_from_string(position, you == 1 ? WHITE : BLACK, ply);
            const auto result = searcher->find_best_move(b, budget);
            std::cout << "bestmove " << move_to_uci(result.move) << " depth " << result.depth
                      << " nodes " << result.nodes << " score " << result.score << std::endl;
        } catch (const std::exception& error) {
            std::cout << "error " << error.what() << std::endl;
        }
    }
}
