#include "movegen.hpp"
#include "search.hpp"
#include <chrono>
#include <iostream>
#include <sstream>

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc != 1) {
        int depth;
        std::istringstream argument(argc == 3 ? argv[2] : "");
        std::string extra;
        if (argc != 3 || std::string(argv[1]) != "--perft" ||
            !(argument >> depth) || (argument >> extra) || depth < 0 || depth > DRAW_PLY) {
            std::cerr << "Usage: engine [--perft <depth>]\n";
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

    Searcher searcher;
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
            const auto result = searcher.find_best_move(b, budget);
            std::cout << "bestmove " << move_to_uci(result.move) << " depth " << result.depth
                      << " nodes " << result.nodes << " score " << result.score << std::endl;
        } catch (const std::exception& error) {
            std::cout << "error " << error.what() << std::endl;
        }
    }
}
