#pragma once
#include "search_state.h"
#include "tt.h"
#include <atomic>
#include <functional>
#include <utility>

// Searches a given position for the best move within a time or depth limit.

// Search features:
// Negamax alpha-beta with principal variation search
// Iterative deepening with aspiration windows and optional Lazy SMP
// Transposition table (2-way buckets, depth and generation aging)
// Staged move generation and ordering: TT move, SEE with MVV-LVA, killers, quiet, continuation and capture history
// Pawn and piece correction history in main search and quiescence
// Quiescence search with promotions, check evasions, stalemate detection, SEE and delta pruning
// Shallow SEE pruning of losing captures outside the principal variation
// Late move reductions, late move pruning, history pruning, futility pruning
// Razoring, reverse futility pruning, null move pruning, ProbCut
// Internal iterative reduction, mate distance pruning
// Bounded singular, checking and pawn push extensions, multi-cut pruning
// Syzygy tablebase probing and opening book
// Repetition, insufficient material, 50-move draw / stalemate / checkmate detection
// Time management with separate soft and hard limits
// Pondering, UCI info output with PV and mate scores

namespace Saherator::Search
{
    // =========================================
    // SEARCH RESULTS AND UCI REPORTING
    // =========================================

    constexpr int MAX_SEARCH_DEPTH = 64;

    struct SearchResult
    {
        Move bestMove;
        Move ponderMove;        // expected reply, taken from the PV (0 if none)
        int score;              // from the side to move's perspective
        int depth;              // last depth that produced this result
    };

    constexpr int MAX_PV = 32;

    struct SearchInfo
    {
        int depth;
        int score;
        int rootPly;
        U64 nodes = 0;
        S64 elapsedMs = 0;
        Move pv[MAX_PV]{};
        int pvLength = 0;
        bool lowerBound = false;
    };

    using InfoHandler = std::function<void(const SearchInfo &)>;

    // =========================================
    // SEARCH WORKER
    // =========================================

    class HelperPool;

    class SearchWorker
    {
    public:
        SearchWorker(TT::Table &tt, SearchControl &searchControl, InfoHandler handler, int workerId = 0)
            : table(tt), control(searchControl), report(std::move(handler)), id(workerId) {}

        void new_game();
        SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH,
                                    HelperPool *pool = nullptr);

        int search_node(Board &board, int depth, int alpha, int beta, bool allowNullMove = true);
        int quiescence(Board &board, int alpha, int beta);

    private:
        friend class HelperPool;
        SearchState state;
        TT::Table &table;
        SearchControl &control;
        InfoHandler report;
        const int id;   // 0 is the main worker
        std::atomic<U64> publishedNodes{0};

        void visit_node()
        {
            if ((++state.nodes & 2047) != 0) return;
            if (id == 0) control.check_time();
            else publishedNodes.store(state.nodes, std::memory_order_relaxed);
        }

        void reset_root(const Board &board);
        SearchResult iterative_deepening(Board &board, const MoveGen::MoveList &rootMoves,
                                         int maxDepth, HelperPool *pool);
        SearchResult search_root(Board &board, const MoveGen::MoveList &rootMoves,
                                 int depth, int alpha, int beta);

        bool is_repetition(const Board &board) const;
        bool allows_repetition(Board &board) const;
        int mate_plies(int score) const;
        int extract_pv(Board &board, Move first, Move *pv, int maxLen, int depth) const;
        bool probcut(Board &board, const MoveGen::MoveList &moves, int depth, int threshold, int staticEval);
        int search_alternatives(Board &board, Move excluded, int depth, int threshold);
    };

} // namespace Saherator::Search
