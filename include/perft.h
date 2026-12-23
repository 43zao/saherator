#pragma once
#include "board.h"
#include <atomic>

namespace Saherator::Perft
{
    // Standard perft tests for move generation correctness.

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

    // Emit each completed root move immediately and return the summary or stop message.
    std::string perft_divide(Board &board, int depth, const std::atomic<bool> &stop,
                             void (*reportMove)(const std::string &));

    // prints stats per root node
    void perft_divide(Board &board, int depth);

    // prints only the node count
    // used for perft_diff.py testing against stockfish perft
    void perft_divide_plain(Board &board, int depth);
} // namespace Saherator::Perft
