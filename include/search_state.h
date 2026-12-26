#pragma once
#include "ordering.h"
#include "timeman.h"
#include <atomic>

// Defines the search data each worker keeps between nodes and the
// controls for timing, pondering and stopping a search.

namespace Saherator::Search
{
    // One instance per worker. Only history survives between searches.
    struct SearchState
    {
        U64 nodes = 0;
        int rootPly = 0;
        int rootDepth = 0;
        Move rootBestMove = 0;
        int evalStack[Board::MAX_PLY + 2]{};
        Ordering::History history;
    };

    // The UCI thread prepares the search before launch and can interrupt it.
    struct SearchControl
    {
        TimeMan::TimeManager timer;
        std::atomic<bool> stopRequested{false};
        std::atomic<bool> pondering{false};

        void prepare(const TimeMan::TimeControl &tc, bool ponder)
        {
            // Never clear stop in the worker: an immediate UCI stop could be lost.
            stopRequested.store(false, std::memory_order_relaxed);
            pondering.store(ponder, std::memory_order_relaxed);
            timer.configure(tc);
        }

        void ponderhit()
        {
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
