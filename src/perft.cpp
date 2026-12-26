#include "perft.h"
#include "movegen.h"
#include "attacks.h"
#include <chrono>
#include <iostream>
#include <sstream>

namespace Saherator::Perft
{
    // classify the move after making it
    static void classify_perft_move(const Board &board, Move mv, PerftStats &stats)
    {
        int flags = move_flags(mv);

        if (flags & (MF_CAPTURE | MF_EP)) stats.captures++;

        if (flags & MF_EP) stats.ep++;

        if (flags & MF_CASTLE) stats.castles++;

        if (flags & MF_PROMO) stats.promotions++;

        // the opponent is now to move

        Color movedSide = opposite(board.stm);
        int oppKing = MoveGen::find_king_sq(board, board.stm);

        if (MoveGen::square_attacked(board, oppKing, movedSide)) stats.checks++;
    }

    // check for stop once per internal node; undo moves before returning
    static bool count_nodes(Board &board, int depth, PerftStats &stats,
                            const std::atomic<bool> *stop)
    {
        if (depth == 0)
        {
            stats.nodes++;
            return true;
        }
        if (stop && stop->load(std::memory_order_relaxed)) return false;

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(board, moves);

        for (int i = 0; i < moves.count; i++)
        {
            const Move mv = moves.moves[i];

            board.make_move(mv);

            // only count move stats on the last ply
            bool complete = true;
            if (depth == 1)
            {
                classify_perft_move(board, mv, stats);
                ++stats.nodes;
            }
            else complete = count_nodes(board, depth - 1, stats, stop);
            board.unmake_move();
            if (!complete) return false;
        }
        return true;
    }

    void perft_recursive(Board &board, int depth, PerftStats &stats)
    {
        count_nodes(board, depth, stats, nullptr);
    }

    std::string perft_divide(Board &board, int depth, const std::atomic<bool> &stop,
                             const MoveHandler &reportMove)
    {
        if (depth < 1 || depth > Board::MAX_PLY - board.ply)
            return "info string invalid perft depth";

        constexpr auto interrupted = "info string perft interrupted";
        if (stop.load(std::memory_order_relaxed)) return interrupted;

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(board, moves);

        PerftStats totalStats;

        auto start = std::chrono::steady_clock::now();

        for (int i = 0; i < moves.count; i++)
        {
            const Move mv = moves.moves[i];

            board.make_move(mv);

            PerftStats stats;

            // at depth 1 the root moves are the last ply
            if (depth == 1) classify_perft_move(board, mv, stats);

            const bool complete = count_nodes(board, depth - 1, stats, &stop);

            board.unmake_move();

            if (!complete || stop.load(std::memory_order_relaxed)) return interrupted;
            totalStats.add(stats);

            std::ostringstream out;
            out << move_to_string(mv) << ": " << stats.nodes
                << "  (Captures: " << stats.captures
                << ", E.p.: " << stats.ep
                << ", Castles: " << stats.castles
                << ", Promotions: " << stats.promotions
                << ", Checks: " << stats.checks << ")";
            reportMove(out.str());
        }

        auto end = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(end - start).count();

        std::ostringstream out;
        out << "\nTotal nodes: " << totalStats.nodes << "\n";
        out << "Captures: " << totalStats.captures
            << ", E.p.: " << totalStats.ep
            << ", Castles: " << totalStats.castles
            << ", Promotions: " << totalStats.promotions
            << ", Checks: " << totalStats.checks << "\n";

        out << "Time: " << elapsed << "s, Nodes/sec: "
            << (elapsed > 0.0 ? totalStats.nodes / elapsed : 0.0);
        return out.str();
    }

    void perft_divide(Board &board, int depth)
    {
        const std::atomic<bool> stop{false};
        auto print = [](const std::string &line) { std::cout << line << std::endl; };
        print(perft_divide(board, depth, stop, print));
    }

} // namespace Saherator::Perft
