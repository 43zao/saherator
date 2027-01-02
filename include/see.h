#pragma once
#include "board.h"

// Static exchange evaluation (SEE).
// Estimates the material gain or loss from a move and subsequent
// recaptures on the same square without modifying the board.

namespace Saherator::SEE
{
    // fixed exchange values, independent of the game phase
    inline constexpr int value[] = {100, 320, 330, 500, 900, 0};

    // assumes a legal move, returns the gain in centipawns for the moving side
    int see(const Board &board, Move move);

    // equivalent to see(board, move) >= threshold, with early exits
    bool see_ge(const Board &board, Move move, int threshold);

} // namespace Saherator::SEE
