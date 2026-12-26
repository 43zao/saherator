#pragma once

#include "search_state.h"
#include "tt.h"

// Searches through all possible moves in a given position to find the best one.
// Returns results for a set time / depth.

// IMPLEMENTS:
// Alpha-beta pruning negamax search with principal variation search
// Iterative deepening with aspiration windows and optional Lazy SMP
// Transposition table (2-way buckets, depth and generation aging)
// Staged move ordering: TT move, SEE with MVV-LVA, killers, quiet and continuation history
// Quiescence search with promotions, check evasions, stalemate detection, SEE and delta pruning
// Shallow SEE pruning of losing captures outside the principal variation
// Late move reductions, late move pruning, futility pruning
// Reverse futility pruning, null move pruning
// Internal iterative reduction, mate distance pruning
// Singular extensions (bounded by distance from the root)
// Syzygy tablebase probing and opening book
// Repetition, 50 move draw / stalemate / checkmate detection
// Time management with separate soft and hard limits
// Pondering, UCI info output with PV and mate scores

namespace Saherator::Search
{
    constexpr int MAX_SEARCH_DEPTH = 64;

    struct SearchResult
    {
        Move bestMove;
        Move ponderMove;        // Expected reply, taken from the PV (0 if none)
        int score;              // From the side to move's perspective
        int depth;              // Last depth that produced this result
    };

    constexpr int MAX_PV = 32;

    struct SearchInfo
    {
        int depth;
        int score;
        int rootPly;
        U64 nodes = 0;
        std::int64_t elapsedMs = 0;
        Move pv[MAX_PV]{};
        int pvLength = 0;
    };

    using InfoHandler = void (*)(const SearchInfo &);

    class HelperPool;

    class SearchWorker
    {
    public:
        SearchWorker(TT::Table &table, SearchControl &control, InfoHandler report, int id = 0)
            : table(table), control(control), report(report), id(id) {}

        void new_game();
        SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH,
                                    HelperPool *pool = nullptr);
        int negamax(Board &board, int depth, int alpha, int beta);
        int quiescence(Board &board, int alpha, int beta);

    private:
        friend class HelperPool;
        SearchState state;
        TT::Table &table;
        SearchControl &control;
        InfoHandler report;
        const int id;   // Zero is the main worker.
        std::atomic<U64> publishedNodes{0};

        void visit_node()
        {
            if ((++state.nodes & 2047) != 0) return;
            if (id == 0) control.check_time();
            else publishedNodes.store(state.nodes, std::memory_order_relaxed);
        }

        void reset_root(const Board &board);
        SearchResult search_iterations(Board &board, const MoveGen::MoveList &rootMoves,
                                       int maxDepth, HelperPool *pool);

        bool is_repetition(const Board &board) const;
        int mate_plies(int score) const;
        int extract_pv(Board &board, Move first, Move *pv, int maxLen) const;
        bool is_singular(Board &board, const MoveGen::MoveList &moves, int depth, int threshold);
        int search_node(Board &board, int depth, int alpha, int beta, bool canNull);
        SearchResult search_root(Board &board, const MoveGen::MoveList &rootMoves,
                                 int depth, int alpha, int beta);
    };
} // namespace Saherator::Search
