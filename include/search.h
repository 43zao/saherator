#pragma once

#include "board.h"
#include "movegen.h"
#include "attacks.h"
#include "eval.h"
#include "timeman.h"

// Searches through all possible moves in a given position to find the best one.
// Returns results for a set time / depth.

// IMPLEMENTS:
// Alpha-beta pruning negamax search with principal variation search
// Iterative deepening with aspiration windows
// Transposition table (2-way buckets, depth-preferred + always-replace)
// Move ordering: TT move, MVV-LVA, killers, history (with malus)
// Quiescence search with check evasions and delta pruning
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

    // Default transposition table size in MB.
    constexpr int DEFAULT_HASH_SIZE = 16;
    constexpr int MIN_HASH_SIZE = 4;
    constexpr int MAX_HASH_SIZE = 512;

    enum TTFlag : U8
    {
        TT_EXACT,               // score is exact
        TT_ALPHA,               // score is an upper bound (fail low)
        TT_BETA                 // score is a lower bound (fail high)
    };

    struct TTEntry              // 16 bytes
    {
        U64 key = 0;            // Zobrist key of the position
        Move bestMove = 0;
        S16 score = 0;          // Score relative to this node
        U8 flag = TT_EXACT;     // holds a TTFlag
        S8 depth = -1;          // search depth, 0 = quiescence, 100 = tablebase
    };

    struct SearchResult
    {
        Move bestMove;
        Move ponderMove;        // Expected reply, taken from the PV (0 if none)
        int score;              // From the side to move's perspective
        int depth;              // Last depth that produced this result
    };

    // Clears all transposition table entries.
    void clear_tt();

    // Resizes the transposition table to the requested size in MB.
    void resize_tt(int hashSizeMB);

    // quiescence search (used when depth reaches 0).
    // Searches captures only, or all evasions when in check.
    int quiescence(
        Board &board,
        int alpha,
        int beta);

    // negamax algorithm for looking through the move tree.
    // Returns a score from the side to move's perspective.
    int negamax(
        Board &board,
        int depth,
        int alpha,
        int beta);

    // Runs a full search and returns the best move. Meant for the UCI loop:
    // while pondering or in "go infinite", it will not return until
    // stop / ponderhit arrives, as UCI requires.
    SearchResult find_best_move_uci(
        Board &board,
        int maxDepth = MAX_SEARCH_DEPTH);

    // sets the nominal thinking time in milliseconds (<= 0 means unlimited).
    // The hard stop is derived from it: exactly this (minus a small margin)
    // for "go movetime", or up to 3x for clock-based searches.
    void set_search_time(int ms);

    // lets the engine search during opponent's move
    void set_pondering(bool enabled);

    // returns pondering state
    bool is_pondering();

    // sets the time control used for determining search time.
    // Also re-arms the stop flag, so call it from the UCI thread after the
    // previous search was joined and before the new search thread starts.
    void set_time_control(const TimeMan::TimeControl &tc);

    // returns set time control
    const TimeMan::TimeControl &get_time_control();

    // used when the ponder move hits: installs a real time budget that starts
    // counting now, and lets the running search continue seamlessly
    void recompute_time(const Board &board);

    // asks the search to stop; it exits at its next periodic check
    void stop();

    // clears TT, killers and history. Must not be called while searching.
    void new_game();
} // namespace Saherator::Search
