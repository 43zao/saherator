#pragma once
#include "board.h"

namespace Saherator::SEE
{
    // The initial move must be legal. Scores are in centipawns for the mover.
    int see(const Board &board, Move move);

    // Equivalent to see(board, move) >= threshold, with early exits.
    bool see_ge(const Board &board, Move move, int threshold);
} // namespace Saherator::SEE
