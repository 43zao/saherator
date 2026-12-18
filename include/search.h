#pragma once

#include "search_state.h"
#include "tt.h"

// Searches through all possible moves in a given position to find the best one.
// Returns results for a set time / depth.

// IMPLEMENTS:
// Alpha-beta pruning negamax search with principal variation search
// Iterative deepening with aspiration windows
// Transposition table (2-way buckets, depth-preferred + always-replace)
// Move ordering: TT move, SEE with MVV-LVA, killers, history (with malus)
// Quiescence search with promotions, check evasions, stalemate detection, SEE and delta pruning
// Shallow SEE pruning of losing captures outside the principal variation
// Late move reductions, late move pruning, futility pruning
// Reverse futility pruning, null move pruning
// Internal iterative reduction, mate distance pruning
// Check extensions (bounded by distance from the root)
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

    class SearchWorker
    {
    public:
        SearchWorker(TT::Table &table, SearchControl &control, InfoHandler report)
            : table(table), control(control), report(report) {}

        void new_game();
        SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH);
        int negamax(Board &board, int depth, int alpha, int beta);
        int quiescence(Board &board, int alpha, int beta);

    private:
        SearchState state;
        TT::Table &table;
        SearchControl &control;
        InfoHandler report;

        bool is_repetition(const Board &board) const;
        int mate_plies(int score) const;
        int extract_pv(Board &board, Move first, Move *pv, int maxLen) const;
        int search_node(Board &board, int depth, int alpha, int beta, bool canNull);
        SearchResult search_root(Board &board, const MoveGen::MoveList &rootMoves,
                                 int depth, int alpha, int beta);
    };
} // namespace Saherator::Search
