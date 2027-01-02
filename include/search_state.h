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
    // =========================================
    // CORRECTION HISTORY
    // =========================================

    // learn from positions with similar pawn structures and piece placements
    class CorrectionHistory
    {
        // group 0 stores pawns, groups 1 and 2 store each side's non-pawn occupancy
        static constexpr int GROUPS = 3;
        static constexpr int INDEX_BITS = 14;
        static constexpr int TABLE_SIZE = 1 << INDEX_BITS;
        static constexpr int SCALE = 128;          // keep fractions of a centipawn
        static constexpr int LIMIT = 128 * SCALE;
        static constexpr int MAX_WEIGHT = 16;
        static constexpr int WEIGHT_DIVISOR = 128;

        std::vector<S16> entries = std::vector<S16>(2 * GROUPS * TABLE_SIZE);

        static int index(const Board &board, int group)
        {
            U64 key;
            if (group == 0) key = pawn_key(board);
            else
            {
                const int side = group - 1;
                const int offset = side == WHITE ? W_P : B_P;
                const U64 pieces = board.occ[side] & ~board.pieces[offset + W_P];
                key = pieces * 0x9e3779b97f4a7c15ULL;
            }
            return (2 * group + board.stm) * TABLE_SIZE + static_cast<int>(key >> (64 - INDEX_BITS));
        }

    public:
        void clear() { std::fill(entries.begin(), entries.end(), 0); }

        int get(const Board &board) const
        {
            // half the correction comes from pawns, a quarter from each side's pieces
            const int pawns = entries[index(board, 0)];
            const int pieces = entries[index(board, 1)] + entries[index(board, 2)];
            return (2 * pawns + pieces) / (4 * SCALE);
        }

        void update(const Board &board, int depth, int error)
        {
            // give deeper searches more weight
            const int weight = std::min(depth + 1, MAX_WEIGHT);
            const int target = std::clamp(error * SCALE, -LIMIT, LIMIT);

            for (int group = 0; group < GROUPS; ++group)
            {
                S16 &entry = entries[index(board, group)];
                entry += (target - entry) * weight / WEIGHT_DIVISOR;
            }
        }
    };

    // =========================================
    // WORKER STATE
    // =========================================

    // each worker keeps its ordering and correction histories between searches
    struct SearchState
    {
        U64 nodes = 0;
        int rootPly = 0;
        int rootDepth = 0;
        Move rootBestMove = 0;
        int evalStack[Board::MAX_PLY + 2]{};
        Ordering::History history;
        CorrectionHistory correction;

        void clear_history()
        {
            history.clear();
            correction.clear();
        }
    };

    // =========================================
    // SHARED SEARCH CONTROL
    // =========================================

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

        bool is_pondering() const { return pondering.load(std::memory_order_acquire); }
        bool stopped() const { return stopRequested.load(std::memory_order_relaxed); }
        void stop() { stopRequested.store(true, std::memory_order_relaxed); }

        void ponderhit()
        {
            if (!is_pondering()) return;
            timer.ponderhit();
            pondering.store(false, std::memory_order_release);
        }

        void check_time()
        {
            if (!stopped() && !is_pondering() && timer.hard_limit_reached()) stop();
        }
    };

} // namespace Saherator::Search
