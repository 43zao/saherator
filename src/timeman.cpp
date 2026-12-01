#include "timeman.h"
#include <algorithm>
#include <cstdint>

namespace TimeMan
{
    namespace
    {
        constexpr int STARTING_PHASE = 24;

        // Standard material phase: N/B = 1, R = 2, Q = 4.
        static int get_material_phase(const Board &board)
        {
            int phase = 0;

            phase += bit_count(board.pieces[W_N]);
            phase += bit_count(board.pieces[W_B]);
            phase += bit_count(board.pieces[B_N]);
            phase += bit_count(board.pieces[B_B]);

            phase += 2 * bit_count(board.pieces[W_R]);
            phase += 2 * bit_count(board.pieces[B_R]);

            phase += 4 * bit_count(board.pieces[W_Q]);
            phase += 4 * bit_count(board.pieces[B_Q]);

            return std::min(phase, STARTING_PHASE);
        }

        // A broad estimate, moves smoothly from roughly 40 moves
        // in the initial position to 18 moves in a simplified endgame.
        static int estimate_moves_remaining(const Board &board)
        {
            const int phase = get_material_phase(board);
            return 18 + (phase * 22 + STARTING_PHASE / 2) / STARTING_PHASE;
        }

        static int calculate_reserve(int remaining)
        {
            // approximately 2.5% of the clock - protects against GUI/UCI overhead and timing variance
            const int proportionalReserve = remaining / 40;

            return std::min(
                MAX_TIME_RESERVE,
                std::max(MIN_TIME_RESERVE,
                         MIN_TIME_RESERVE + proportionalReserve));
        }

        static int get_remaining_time(const Board &board, const TimeControl &tc)
        {
            return board.stm == WHITE ? tc.wtime : tc.btime;
        }
    }

    int allocate_time(const Board &board, const TimeControl &tc)
    {
        // No clock information: depth/infinite search is controlled elsewhere.
        if (tc.movetime <= 0 && tc.wtime <= 0 && tc.btime <= 0) return -1;

        // An explicit movetime is a hard user request. Do not modify it.
        if (tc.movetime > 0) return tc.movetime;

        const int remaining = get_remaining_time(board, tc);
        const int increment = std::max(0, board.stm == WHITE ? tc.winc : tc.binc);

        if (remaining <= 1) return 1;

        // Respect an explicit moves-to-go value,
        // otherwise estimate from remaining material.
        const int movesRemaining = tc.movestogo > 0
            ? tc.movestogo
            : estimate_moves_remaining(board);

        const int reserve = std::min(calculate_reserve(remaining), remaining - 1);
        const int spendable = remaining - reserve;

        // Allocate the clock over the estimated horizon, then add a fraction
        // of the increment. Cap the increment bonus relative to the base so
        // a large increment cannot cause reckless spending of accumulated time.
        const int baseTime = std::max(1, spendable / movesRemaining);

        // Lean more heavily on increment when the clock is low, since it is
        // the main source of recovery in bullet/blitz time trouble. On long
        // controls, retain a little more of it for later moves.
        double incrementFactor = INCREMENT_FACTOR;
        if (remaining <= 10000)
            incrementFactor = 0.95;
        else if (remaining <= 30000)
            incrementFactor = 0.90;
        else if (remaining >= 300000)
            incrementFactor = 0.80;

        const std::int64_t incrementTime = std::min(
            static_cast<std::int64_t>(
                static_cast<double>(increment) * incrementFactor),
            static_cast<std::int64_t>(baseTime) * 2);

        const std::int64_t desiredTime =
            static_cast<std::int64_t>(baseTime) + incrementTime;

        int thinkTime = static_cast<int>(
            std::min<std::int64_t>(desiredTime, spendable));

        // Avoid tiny searches when there is enough spendable time, without
        // allowing the minimum to consume the protected reserve.
        thinkTime = std::max(
            thinkTime, std::min(MIN_THINK_TIME, spendable));

        return std::max(1, thinkTime);
    }

    int adjust_time_for_complexity(
        const Board &board,
        const TimeControl &tc,
        int allocatedMs,
        int legalMoves,
        int forcingMoves)
    {
        if (allocatedMs <= 0 || tc.movetime > 0) return allocatedMs;

        const int remaining = get_remaining_time(board, tc);
        if (remaining <= 1) return std::max(1, remaining);

        const int reserve = std::min(calculate_reserve(remaining), remaining - 1);
        const int maximumSpend = remaining - reserve;

        // Branching factor is only a weak signal. Keep its influence modest.
        int bonusPercent = 0;
        if (legalMoves > 24) bonusPercent += std::min(12, (legalMoves - 24) / 2);

        // Captures/promotions at the root are a cheap proxy for tactical
        // activity. Give them a slightly stronger, but bounded, contribution.
        bonusPercent += std::min(15, std::max(0, forcingMoves) * 3);
        bonusPercent = std::min(bonusPercent, 25);

        const std::int64_t adjusted = static_cast<std::int64_t>(allocatedMs) * (100 + bonusPercent) / 100;

        return static_cast<int>(std::min<std::int64_t>(adjusted, maximumSpend));
    }
}
