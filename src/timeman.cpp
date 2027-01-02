#include "timeman.h"
#include <chrono>
#include <limits>
#include <algorithm>

namespace Saherator::TimeMan
{
    // =========================================
    // TIME ALLOCATION
    // =========================================

    constexpr int MOVE_OVERHEAD_MS = 5;         // only applied to "go movetime"
    constexpr int HARD_TIME_MULTIPLIER = 3;     // hard limit = optimum * 3 (clock mode)

    constexpr int STARTING_PHASE = 24;

    // material phase weights (N/B = 1, R = 2, Q = 4)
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

    // estimate 40 moves at full material down to 18 in the endgame
    static int estimate_moves_remaining(const Board &board)
    {
        const int phase = get_material_phase(board);
        return 18 + (phase * 22 + STARTING_PHASE / 2) / STARTING_PHASE;
    }

    static int calculate_reserve(int remaining)
    {
        // reserve an additional 2.5% of the clock for UCI overhead and timing variance
        const int proportionalReserve = remaining / 40;

        return std::min(MAX_TIME_RESERVE, MIN_TIME_RESERVE + proportionalReserve);
    }

    static int get_remaining_time(const Board &board, const TimeControl &tc)
    {
        return board.stm == WHITE ? tc.wtime : tc.btime;
    }

    int allocate_time(const Board &board, const TimeControl &tc)
    {
        // infinite mode takes precedence over all clock limits
        if (tc.infinite) return -1;

        // use the requested movetime before accounting for overhead
        if (tc.movetime > 0) return tc.movetime;

        const int remaining = get_remaining_time(board, tc);
        if (remaining < 0) return -1;

        const int increment = std::max(0, board.stm == WHITE ? tc.winc : tc.binc);

        if (remaining <= 1) return 1;

        // estimate moves remaining from material if movestogo is missing
        const int movesRemaining = tc.movestogo > 0
            ? tc.movestogo
            : estimate_moves_remaining(board);

        const int reserve = std::min(calculate_reserve(remaining), remaining - 1);
        const int spendable = remaining - reserve;

        // divide the spendable time over the remaining moves
        const int baseTime = std::max(1, spendable / movesRemaining);

        // use more of the increment in time trouble
        double incrementFactor = INCREMENT_FACTOR;
        if (remaining <= 10000) incrementFactor = 0.95;
        else if (remaining <= 30000) incrementFactor = 0.90;
        else if (remaining >= 300000) incrementFactor = 0.80;

        // cap the increment bonus at twice the base time
        const S64 incrementTime = std::min(
            static_cast<S64>(
                static_cast<double>(increment) * incrementFactor),
            static_cast<S64>(baseTime) * 2);

        const S64 desiredTime = static_cast<S64>(baseTime) + incrementTime;

        int thinkTime = static_cast<int>(
            std::min<S64>(desiredTime, spendable));

        // apply the minimum think time without dipping into the reserve
        thinkTime = std::max(thinkTime, std::min(MIN_THINK_TIME, spendable));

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

        // allow extra time for a large root move list
        int bonusPercent = 0;
        if (legalMoves > 24) bonusPercent += std::min(12, (legalMoves - 24) / 2);

        // give more weight to captures and promotions, up to 25% extra time
        bonusPercent += std::min(15, std::max(0, forcingMoves) * 3);
        bonusPercent = std::min(bonusPercent, 25);

        const S64 adjusted = static_cast<S64>(allocatedMs) * (100 + bonusPercent) / 100;

        return static_cast<int>(std::min<S64>(adjusted, maximumSpend));
    }

    // =========================================
    // SOFT AND HARD DEADLINES
    // =========================================

    static inline S64 current_time_ns()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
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

        // fixed movetime - use the same deadline for both limits after overhead
        if (currentTC.movetime > 0)
        {
            const int hard = ms > 2 * MOVE_OVERHEAD_MS ? ms - MOVE_OVERHEAD_MS : ms;
            allocatedTimeMs.store(hard, std::memory_order_relaxed);
            softTimeMs.store(hard, std::memory_order_relaxed);
            return;
        }

        // allow extra time for unstable searches in clock mode
        S64 hard = static_cast<S64>(ms) * HARD_TIME_MULTIPLIER;
        const int clockLimit = get_remaining_time(board, currentTC) / 4;
        hard = std::min<S64>(hard, std::max(ms, clockLimit));
        hard = std::min<S64>(hard, std::numeric_limits<int>::max());

        allocatedTimeMs.store(static_cast<int>(hard), std::memory_order_relaxed);
        softTimeMs.store(ms, std::memory_order_relaxed);
    }

    // adjust only the soft limit based on search stability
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

        const S64 soft = std::min<S64>(
            static_cast<S64>(optimum) * scalePercent / 100,
            hardLimit);

        softTimeMs.store(static_cast<int>(std::max<S64>(1, soft)),
                         std::memory_order_relaxed);
    }

    // =========================================
    // ROOT BUDGET AND PONDERING
    // =========================================

    // count captures and promotions in the existing root move list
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

    void TimeManager::start(const Board &board, const MoveGen::MoveList &rootMoves)
    {
        stableIterations = 0;
        lastIterationNs = 0;
        smoothedGrowthFactor = 2.50;
        install_budget(board, allocate_position_time(board, rootMoves));
        searchStartNs = current_time_ns();
        budgetStartNs.store(searchStartNs, std::memory_order_relaxed);
    }

    void TimeManager::ponderhit()
    {
        // restart the clock on ponderhit but keep the ponder time for UCI output
        if (clock_mode())
            softTimeMs.store(optimumTimeMs.load(std::memory_order_relaxed), std::memory_order_relaxed);
        budgetStartNs.store(current_time_ns(), std::memory_order_relaxed);
    }

    S64 TimeManager::elapsed_ms() const
    {
        return std::max<S64>(1, (current_time_ns() - searchStartNs) / 1000000);
    }

    // =========================================
    // STOP CONDITIONS
    // =========================================

    bool TimeManager::hard_limit_reached() const
    {
        const int timeLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        if (timeLimit <= 0) return false;

        const S64 start = budgetStartNs.load(std::memory_order_relaxed);
        const S64 elapsed = current_time_ns() - start;

        return elapsed >= static_cast<S64>(timeLimit) * 1000000;
    }

    bool TimeManager::should_stop_before_next_iteration() const
    {
        const int hardLimitMs = allocatedTimeMs.load(std::memory_order_relaxed);
        const int softLimitMs = softTimeMs.load(std::memory_order_relaxed);

        // no time limit
        if (hardLimitMs <= 0) return false;

        const S64 elapsedNs =
            current_time_ns() - budgetStartNs.load(std::memory_order_relaxed);
        const S64 softLimitNs = static_cast<S64>(softLimitMs) * 1000000;

        if (elapsedNs >= softLimitNs) return true;

        // allow partial iterations up to the movetime deadline
        if (currentTC.movetime > 0) return false;

        if (lastIterationNs <= 0) return false;

        // the previous best move is searched first
        // start another iteration if 40% of its estimated cost fits before the soft limit

        const double growth = std::clamp(smoothedGrowthFactor, 1.20, 3.50);
        const double predictedNextNs = static_cast<double>(lastIterationNs) * growth;

        return static_cast<double>(elapsedNs) + predictedNextNs * 0.4 >=
               static_cast<double>(softLimitNs);
    }

    // =========================================
    // ITERATION TIMING
    // =========================================

    void TimeManager::begin_iteration()
    {
        iterationStartNs = current_time_ns();
    }

    void TimeManager::update_after_iteration(const IterationInfo &info)
    {
        const S64 iterationEndNs = current_time_ns();
        const S64 currentIterationNs = std::max<S64>(
            1, iterationEndNs - iterationStartNs);

        // ignore growth estimates from iterations shorter than 2 ms
        if (lastIterationNs >= 2000000)
        {
            const double observedGrowth =
                static_cast<double>(currentIterationNs) /
                static_cast<double>(lastIterationNs);
            // limit the effect of a single unusually fast or slow iteration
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
