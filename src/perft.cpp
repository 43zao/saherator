#include "perft.h"
#include "movegen.h"
#include "attacks.h"
#include <chrono>
#include <sstream>

namespace Saherator::Perft
{
    // =========================================
    // NODE COUNTS AND MOVE STATISTICS
    // =========================================

    // the last ply needs move statistics, but no child position
    static void count_leaf(Move move, PerftStats &stats)
    {
        const int flags = move_flags(move);
        ++stats.nodes;
        stats.captures += (flags & MF_CAPTURE) != 0;
        stats.ep += (flags & MF_EP) != 0;
        stats.castles += (flags & MF_CASTLE) != 0;
        stats.promotions += (flags & MF_PROMO) != 0;
    }

    // undo the current move even if a child was interrupted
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

        if (depth == 1)
        {
            for (int i = 0; i < moves.count; ++i)
                count_leaf(moves.moves[i], stats);
            // count checks for the whole list using the same king rays
            stats.checks += Attacks::count_checks(board, moves);
            return true;
        }

        for (int i = 0; i < moves.count; ++i)
        {
            board.make_move(moves.moves[i]);
            const bool complete = count_nodes(board, depth - 1, stats, stop);
            board.unmake_move();
            if (!complete) return false;
        }
        return true;
    }

    void perft_recursive(Board &board, int depth, PerftStats &stats)
    {
        count_nodes(board, depth, stats, nullptr);
    }

    // =========================================
    // PERFT DIVIDE
    // =========================================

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

            PerftStats stats;
            if (depth == 1)
            {
                count_leaf(mv, stats);
                stats.checks = Attacks::gives_check(board, mv);
            }
            else
            {
                board.make_move(mv);
                const bool complete = count_nodes(board, depth - 1, stats, &stop);
                board.unmake_move();
                if (!complete) return interrupted;
            }

            if (stop.load(std::memory_order_relaxed)) return interrupted;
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

} // namespace Saherator::Perft
