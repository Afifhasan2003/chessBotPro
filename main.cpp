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

bool check_incremental_eval(Board& b, int depth, std::uint64_t& visited) {
    ++visited;
    int mg = 0, eg = 0, phase = 0;
    compute_eval_state(b, mg, eg, phase);
    if (b.mg_score != mg || b.eg_score != eg || b.phase != phase) {
        std::cerr << "FAIL: incremental eval mismatch at depth " << depth
                  << " got=(" << b.mg_score << "," << b.eg_score << "," << b.phase
                  << ") expected=(" << mg << "," << eg << "," << phase << ")\n";
        return false;
    }
    if (depth == 0) return true;
    MoveList legal;
    generate_legal_moves(b, legal);
    for (int i = 0; i < legal.count; ++i) {
        const Move m = legal.moves[i];
        const Undo undo = make_move(b, m);
        const bool ok = check_incremental_eval(b, depth - 1, visited);
        unmake_move(b, m, undo);
        if (!ok) return false;
    }
    return true;
}

std::string flip_board_180(const std::string& pos) {
    std::string out(NUM_SQUARES, '.');
    for (int i = 0; i < NUM_SQUARES; ++i) {
        const char ch = pos[NUM_SQUARES - 1 - i];
        if (ch >= 'A' && ch <= 'Z') out[i] = static_cast<char>(ch - 'A' + 'a');
        else if (ch >= 'a' && ch <= 'z') out[i] = static_cast<char>(ch - 'a' + 'A');
    }
    return out;
}

int run_phase3_tests() {
    bool ok = true;

    // 1. Incremental Eval Exactness across perft 4.
    Board start = board_from_string(START_BOARD);
    std::uint64_t visited = 0;
    const bool inc_ok = check_incremental_eval(start, 4, visited);
    std::cout << (inc_ok ? "[PASS]" : "[FAIL]") << " Incremental eval exactness (" << visited << " nodes)\n";
    ok = ok && inc_ok;

    // 2. Eval Symmetry + START_BOARD == 0.
    const int start_eval = evaluate(start);
    bool sym_ok = (start_eval == 0);
    const char* samples[] = {
        "k.bnr" "pp.pp" "..p.." "..P.." "PP.PP" "RNBQK",
        "k..r." ".pp.." "..N.." "..b.." "P.P.." "..Q.K",
        ".k..." "p.p.." "..R.." ".B..." "..P.." "...K.",
        "k.q.." "....." ".P..." "..n.." "....P" "....K",
        "k...r" "pp..p" "..Q.." "....." "PP.PP" "R..K.",
    };
    int sym_tested = 1;
    for (const char* s : samples) {
        Board ba = board_from_string(s, WHITE, 20);
        Board bb = board_from_string(flip_board_180(s), BLACK, 20);
        if (evaluate(ba) != evaluate(bb)) {
            std::cerr << "FAIL: eval symmetry mismatch on " << s << ": " << evaluate(ba) << " vs " << evaluate(bb) << "\n";
            sym_ok = false;
        }
        ++sym_tested;
    }
    // Also test 45 pseudo-random reachable positions from startpos.
    Board cur = start;
    std::uint64_t rng = 0x123456789ABCDEFULL;
    for (int step = 0; step < 45; ++step) {
        MoveList legal;
        generate_legal_moves(cur, legal);
        if (legal.count == 0) {
            cur = start;
            generate_legal_moves(cur, legal);
        }
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;
        make_move(cur, legal.moves[rng % legal.count]);
        std::string str(NUM_SQUARES, '.');
        const std::string syms = ".PNBRQKpnbrqk";
        for (int sq = 0; sq < NUM_SQUARES; ++sq) {
            const int p = cur.sq[sq];
            if (p > 0) str[sq] = syms[p];
            else if (p < 0) str[sq] = syms[KING - p];
        }
        Board flipped = board_from_string(flip_board_180(str), opposite(cur.side_to_move), cur.ply);
        if (evaluate(cur) != evaluate(flipped)) {
            std::cerr << "FAIL: random eval symmetry mismatch at step " << step << "\n";
            sym_ok = false;
        }
        ++sym_tested;
    }
    std::cout << (sym_ok ? "[PASS]" : "[FAIL]") << " Eval symmetry (" << sym_tested << " positions, startpos=" << start_eval << ")\n";
    ok = ok && sym_ok;

    // 3. Repetition loop-breaking test: winning position with repeated hash in history.
    auto searcher = std::make_unique<Searcher>();
    Board b_win = board_from_string("k...." "....." "..Q.." "....." "....." "....K", WHITE, 30);
    // Suppose White just played c4d4 and d4c4; put c4->d4->c4 position hash in history.
    Move m_rep(square(2, 2), square(2, 3), false, false);
    Board b_next = b_win;
    make_move(b_next, m_rep);
    std::vector<std::uint64_t> hist = {b_next.hash, b_win.hash};
    const auto res_rep = searcher->find_best_move(b_win, 200, hist);
    const bool rep_ok = !(res_rep.move == m_rep) && res_rep.score > 500;
    std::cout << (rep_ok ? "[PASS]" : "[FAIL]") << " Repetition loop break (move=" << move_to_uci(res_rep.move)
              << " score=" << res_rep.score << " avoided=" << move_to_uci(m_rep) << ")\n";
    ok = ok && rep_ok;

    return ok ? 0 : 1;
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
    if (argc == 2 && std::string(argv[1]) == "--test-phase3") {
        return run_phase3_tests();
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
                command != "go" || (you != 1 && you != 2) ||
                ply < 0 || ply > DRAW_PLY || budget < 0)
                throw std::invalid_argument("Expected go <board> <1|2> <ply> <budget_ms>");

            std::vector<std::uint64_t> hist_hashes;
            if (input >> extra) {
                if (extra != "hist") {
                    throw std::invalid_argument("Unexpected trailing token in go command");
                }
                Board hb = board_from_string(START_BOARD);
                int hply = 0;
                std::string tok;
                while (input >> tok) {
                    if (tok.size() == NUM_SQUARES) {
                        Board tb = board_from_string(tok, (hply % 2 == 0) ? WHITE : BLACK, hply);
                        hist_hashes.push_back(tb.hash);
                        ++hply;
                    } else if (tok.size() == 4) {
                        MoveList legal;
                        generate_legal_moves(hb, legal);
                        bool matched = false;
                        for (int i = 0; i < legal.count; ++i) {
                            if (move_to_uci(legal.moves[i]) == tok) {
                                hist_hashes.push_back(hb.hash);
                                make_move(hb, legal.moves[i]);
                                ++hply;
                                matched = true;
                                break;
                            }
                        }
                        if (!matched) {
                            throw std::invalid_argument("Invalid history move token");
                        }
                    } else {
                        throw std::invalid_argument("Invalid history token");
                    }
                }
            }

            Board b = board_from_string(position, you == 1 ? WHITE : BLACK, ply);
            const auto result = searcher->find_best_move(b, budget, hist_hashes);
            std::cout << "bestmove " << move_to_uci(result.move) << " depth " << result.depth
                      << " nodes " << result.nodes << " score " << result.score << std::endl;
        } catch (const std::exception& error) {
            std::cout << "error " << error.what() << std::endl;
        }
    }
}
