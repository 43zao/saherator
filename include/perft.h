#pragma once
#include "board.h"
#include <atomic>
#include <functional>
#include <string>

// Standard perft tests for move generation correctness.

namespace Saherator::Perft
{
    using MoveHandler = std::function<void(const std::string &)>;

    struct PerftStats
    {
        U64 nodes = 0;
        U64 captures = 0;
        U64 ep = 0;
        U64 castles = 0;
        U64 promotions = 0;
        U64 checks = 0;

        void add(const PerftStats &other)
        {
            nodes += other.nodes;
            captures += other.captures;
            ep += other.ep;
            castles += other.castles;
            promotions += other.promotions;
            checks += other.checks;
        }
    };

    void perft_recursive(Board &board, int depth, PerftStats &stats);

    // emits each completed root move immediately and returns the summary or stop message
    std::string perft_divide(Board &board, int depth, const std::atomic<bool> &stop,
                             const MoveHandler &reportMove);

    // prints stats per root node
    void perft_divide(Board &board, int depth);

} // namespace Saherator::Perft
