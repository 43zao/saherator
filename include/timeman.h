#pragma once
#include "movegen.h"
#include <atomic>

// Allocates thinking time from the current position and UCI time control.

namespace Saherator::TimeMan
{
    // =========================================
    // TIME CONTROL AND ALLOCATION
    // =========================================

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

    // fraction of the increment that may be added to the normal allocation
    constexpr double INCREMENT_FACTOR = 0.75;

    // keep a small reserve for UCI overhead and clock safety

    constexpr int MIN_TIME_RESERVE = 100;
    constexpr int MAX_TIME_RESERVE = 2000;

    // avoid allocations below this when there is enough clock to afford it
    constexpr int MIN_THINK_TIME = 20;

    int allocate_time(const Board &board, const TimeControl &tc);

    // count captures and promotions once each in the root move list
    int adjust_time_for_complexity(
        const Board &board,
        const TimeControl &tc,
        int allocatedMs,
        int legalMoves,
        int forcingMoves);

    // =========================================
    // ITERATION TIMING AND DEADLINES
    // =========================================

    struct IterationInfo
    {
        int depth;
        int scoreSwing;
        bool bestMoveChanged;
        int aspirationResearches;
    };

    class TimeManager
    {
    public:
        void configure(const TimeControl &tc) { currentTC = tc; }
        void start(const Board &board, const MoveGen::MoveList &rootMoves);
        void ponderhit();
        void begin_iteration();
        void update_after_iteration(const IterationInfo &info);
        bool hard_limit_reached() const;
        bool should_stop_before_next_iteration() const;
        S64 elapsed_ms() const;

        bool timed() const { return allocatedTimeMs.load(std::memory_order_relaxed) > 0; }
        bool clock_mode() const { return timed() && currentTC.movetime <= 0; }
        bool infinite() const { return currentTC.infinite; }

    private:
        TimeControl currentTC;

        // UCI time and nodes include the entire ponder search
        S64 searchStartNs = 0;

        // the UCI thread can restart the budget while the worker is pondering

        std::atomic<S64> budgetStartNs{0};
        std::atomic<int> allocatedTimeMs{0};
        std::atomic<int> softTimeMs{0};
        std::atomic<int> optimumTimeMs{0};

        // iteration measurements belong exclusively to the worker

        S64 iterationStartNs = 0;
        S64 lastIterationNs = 0;
        double smoothedGrowthFactor = 2.50;
        int stableIterations = 0;

        int allocate_position_time(const Board &board, const MoveGen::MoveList &rootMoves) const;
        void install_budget(const Board &board, int ms);
        void update_soft_time(int instability);
    };

} // namespace Saherator::TimeMan
