#include "timeman.h"
#include <chrono>
#include <limits>
#include <algorithm>
#include <cstdint>

namespace Saherator::TimeMan
{
    // Time management constants
    constexpr int MOVE_OVERHEAD_MS = 5;         // only applied to "go movetime"
    constexpr int HARD_TIME_MULTIPLIER = 3;     // hard limit = optimum * 3 (clock mode)
    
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

    static inline std::int64_t current_time_ns()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    void TimeManager::start(const Board &board, const MoveGen::MoveList &rootMoves)
    {
        stableIterations = 0;
        lastIterationNs = 0;
        smoothedGrowthFactor = 2.50;
        install_budget(board, allocate_position_time(board, rootMoves));
        searchStartNs.store(current_time_ns(), std::memory_order_relaxed);
    }

    void TimeManager::ponderhit()
    {
        // The position and clocks are unchanged. Restore the nominal soft
        // deadline without regenerating moves or changing the hard limit.
        if (clock_mode())
            softTimeMs.store(optimumTimeMs.load(std::memory_order_relaxed), std::memory_order_relaxed);
        searchStartNs.store(current_time_ns(), std::memory_order_relaxed);
    }

    std::int64_t TimeManager::elapsed_ms() const
    {
        const auto start = searchStartNs.load(std::memory_order_relaxed);
        return std::max<std::int64_t>(1, (current_time_ns() - start) / 1000000);
    }

    void TimeManager::install_budget(const Board &board, int ms)
    {
        optimumTimeMs.store(ms, std::memory_order_relaxed);

        if (ms <= 0)
        {
            allocatedTimeMs.store(ms, std::memory_order_relaxed);
            softTimeMs.store(ms, std::memory_order_relaxed);
            return;
        }

        // A fixed movetime is an explicit budget: use it, minus a small
        // safety margin. Partial iterations are usable, so soft == hard.
        if (currentTC.movetime > 0)
        {
            const int hard = ms > 2 * MOVE_OVERHEAD_MS ? ms - MOVE_OVERHEAD_MS : ms;
            allocatedTimeMs.store(hard, std::memory_order_relaxed);
            softTimeMs.store(hard, std::memory_order_relaxed);
            return;
        }

        // Clock mode: the hard limit may stretch well past the nominal time
        // (unstable positions), but never past a fraction of the clock.
        std::int64_t hard = static_cast<std::int64_t>(ms) * HARD_TIME_MULTIPLIER;
        const int clockLimit = get_remaining_time(board, currentTC) / 4;
        if (clockLimit > 0)
            hard = std::min<std::int64_t>(hard, std::max(ms, clockLimit));
        hard = std::min<std::int64_t>(hard, std::numeric_limits<int>::max());

        allocatedTimeMs.store(static_cast<int>(hard), std::memory_order_relaxed);
        softTimeMs.store(ms, std::memory_order_relaxed);
    }

    // Scale the soft deadline from observed search instability. The hard
    // deadline is never changed here.
    void TimeManager::update_soft_time(int instability)
    {
        const int hardLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        const int optimum = optimumTimeMs.load(std::memory_order_relaxed);

        if (hardLimit <= 0 || optimum <= 0) return;
        if (currentTC.movetime > 0) return;     // soft == hard already

        int scalePercent = 100;
        if (instability >= 5) scalePercent = 170;
        else if (instability >= 3) scalePercent = 140;
        else if (instability >= 1) scalePercent = 115;
        else if (stableIterations >= 3) scalePercent = 75;

        const std::int64_t soft = std::min<std::int64_t>(
            static_cast<std::int64_t>(optimum) * scalePercent / 100,
            hardLimit);

        softTimeMs.store(static_cast<int>(std::max<std::int64_t>(1, soft)),
                         std::memory_order_relaxed);
    }

    // Count forcing moves once in the legal list already generated by search.
    int TimeManager::allocate_position_time(const Board &board, const MoveGen::MoveList &rootMoves) const
    {
        const int baseTime = TimeMan::allocate_time(board, currentTC);

        if (baseTime <= 0 || currentTC.movetime > 0) return baseTime;

        int forcingMoves = 0;
        for (int i = 0; i < rootMoves.count; ++i)
        {
            const int flags = move_flags(rootMoves.moves[i]);
            if (flags & (MF_CAPTURE | MF_PROMO)) ++forcingMoves;
        }

        return TimeMan::adjust_time_for_complexity(
            board,
            currentTC,
            baseTime,
            rootMoves.count,
            forcingMoves);
    }

    bool TimeManager::hard_limit_reached() const
    {
        const int timeLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        if (timeLimit <= 0) return false;

        const std::int64_t start = searchStartNs.load(std::memory_order_relaxed);
        const std::int64_t elapsed = current_time_ns() - start;

        return elapsed >= static_cast<std::int64_t>(timeLimit) * 1000000;
    }

    bool TimeManager::should_stop_before_next_iteration() const
    {
        const int hardLimitMs = allocatedTimeMs.load(std::memory_order_relaxed);
        const int softLimitMs = softTimeMs.load(std::memory_order_relaxed);

        // Unlimited search (infinite or depth-limited).
        if (hardLimitMs <= 0) return false;

        const std::int64_t elapsedNs =
            current_time_ns() - searchStartNs.load(std::memory_order_relaxed);
        const std::int64_t softLimitNs = static_cast<std::int64_t>(softLimitMs) * 1000000;

        if (elapsedNs >= softLimitNs) return true;

        // Fixed movetime: keep going until the deadline. A partially searched
        // iteration is still usable, so nothing is lost by starting one.
        if (currentTC.movetime > 0) return false;

        if (lastIterationNs <= 0) return false;

        // The first root move (previous best) is searched first, so the new
        // iteration pays off once a fraction of its predicted cost fits
        // before the soft limit.
        const double growth = std::clamp(smoothedGrowthFactor, 1.20, 3.50);
        const double predictedNextNs = static_cast<double>(lastIterationNs) * growth;

        return static_cast<double>(elapsedNs) + predictedNextNs * 0.4 >=
               static_cast<double>(softLimitNs);
    }

    void TimeManager::begin_iteration()
    {
        iterationStartNs = current_time_ns();
    }

    void TimeManager::update_after_iteration(const IterationInfo &info)
    {
        const std::int64_t iterationEndNs = current_time_ns();
        const std::int64_t currentIterationNs = std::max<std::int64_t>(
            1, iterationEndNs - iterationStartNs);

        // Only trust ratios between iterations long enough to measure.
        if (lastIterationNs >= 2000000)
        {
            const double observedGrowth =
                static_cast<double>(currentIterationNs) /
                static_cast<double>(lastIterationNs);
            smoothedGrowthFactor = std::clamp(
                smoothedGrowthFactor * 0.65 + observedGrowth * 0.35,
                1.20,
                3.50);
        }

        int instability = 0;
        if (info.scoreSwing >= 150) instability += 3;
        else if (info.scoreSwing >= 75) instability += 2;
        else if (info.scoreSwing >= 35) instability += 1;
        if (info.bestMoveChanged) instability += 2;
        if (info.aspirationResearches >= 2) instability += 2;
        else if (info.aspirationResearches == 1) instability += 1;

        if (instability == 0 && info.depth > 1) ++stableIterations;
        else stableIterations = 0;
        if (info.depth > 1) update_soft_time(instability);
        lastIterationNs = currentIterationNs;
    }
} // namespace Saherator::TimeMan
