#pragma once

#include "board.h"

// Allocates thinking time from the current position and UCI time control.

namespace Saherator::TimeMan
{
    struct TimeControl
    {
        int wtime = -1;
        int btime = -1;

        int winc = 0;
        int binc = 0;

        int movetime = -1;
        int movestogo = 0;
        bool infinite = false;
    };

    // Fraction of the increment that may be added to the normal allocation.
    constexpr double INCREMENT_FACTOR = 0.75;

    // Keep a small reserve for UCI overhead and clock safety.
    constexpr int MIN_TIME_RESERVE = 100;
    constexpr int MAX_TIME_RESERVE = 2000;

    // Avoid allocations below this when there is enough clock to afford it.
    constexpr int MIN_THINK_TIME = 20;

    int allocate_time(const Board &board, const TimeControl &tc);

    // Apply a small, clock-safe bonus when the root position has unusually
    // many candidate or forcing moves. legalMoves and forcingMoves are
    // collected once at the root, outside the search hot path.
    int adjust_time_for_complexity(
        const Board &board,
        const TimeControl &tc,
        int allocatedMs,
        int legalMoves,
        int forcingMoves);
} // namespace Saherator::TimeMan
