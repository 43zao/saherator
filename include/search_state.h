#pragma once
#include "ordering.h"
#include "timeman.h"
#include <algorithm>
#include <atomic>
#include <vector>

// Defines the search data each worker keeps between nodes and the
// controls for timing, pondering and stopping a search.

namespace Saherator::Search
{
    // pawn correction history, indexed by side to move and pawn structure
    class PawnCorrection
    {
        static constexpr int PAWN_BITS = 14;
        static constexpr int TABLE_SIZE = 1 << PAWN_BITS;
        static constexpr int SCALE = 128;          // keep fractions of a centipawn
        static constexpr int LIMIT = 128 * SCALE;
        static constexpr int MAX_WEIGHT = 16;
        static constexpr int WEIGHT_DIVISOR = 128;

        std::vector<S16> entries = std::vector<S16>(2 * TABLE_SIZE);

        static int index(const Board &board)
        {
            // mix the pawn bitboards separately so the colors matter
            const U64 key = board.pieces[W_P] * 0x9e3779b97f4a7c15ULL ^
                            board.pieces[B_P] * 0xbf58476d1ce4e5b9ULL;

            return board.stm * TABLE_SIZE + static_cast<int>(key >> (64 - PAWN_BITS));
        }

    public:
        void clear() { std::fill(entries.begin(), entries.end(), 0); }

        int get(const Board &board) const
        {
            return entries[index(board)] / SCALE;
        }

        void update(const Board &board, int depth, int error)
        {
            S16 &entry = entries[index(board)];

            // give deeper searches more weight
            const int weight = std::min(depth + 1, MAX_WEIGHT);
            const int target = std::clamp(error * SCALE, -LIMIT, LIMIT);

            entry += (target - entry) * weight / WEIGHT_DIVISOR;
        }
    };

    // one instance per worker, both histories survive between searches
    struct SearchState
    {
        U64 nodes = 0;
        int rootPly = 0;
        int rootDepth = 0;
        Move rootBestMove = 0;
        int evalStack[Board::MAX_PLY + 2]{};
        Ordering::History history;
        PawnCorrection correction;

        void clear_history()
        {
            history.clear();
            correction.clear();
        }
    };

    // the UCI thread prepares the search before launch, and can interrupt it
    struct SearchControl
    {
        TimeMan::TimeManager timer;
        std::atomic<bool> stopRequested{false};
        std::atomic<bool> pondering{false};

        void prepare(const TimeMan::TimeControl &tc, bool ponder)
        {
            // never clear stop in the worker - an immediate UCI stop could be lost
            stopRequested.store(false, std::memory_order_relaxed);
            pondering.store(ponder, std::memory_order_relaxed);
            timer.configure(tc);
        }

        void ponderhit()
        {
            if (!is_pondering()) return;
            timer.ponderhit();
            pondering.store(false, std::memory_order_release);
        }

        bool is_pondering() const { return pondering.load(std::memory_order_acquire); }
        bool stopped() const { return stopRequested.load(std::memory_order_relaxed); }
        void stop() { stopRequested.store(true, std::memory_order_relaxed); }

        void check_time()
        {
            if (!stopped() && !is_pondering() && timer.hard_limit_reached()) stop();
        }
    };

} // namespace Saherator::Search
