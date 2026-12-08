#pragma once
#include "board.h"

// Handcrafted chess position evaluation.

// IMPLEMENTS:
// PeSTO-inspired middlegame/endgame material values and PSTs
// Tapered middlegame/endgame evaluation
// Doubled and isolated pawn penalties
// Connected pawn and pawn phalanx bonuses
// Passed pawn bonuses, including support and clear promotion paths
// Piece mobility (knights, bishops, rooks and queens)
// Knight and bishop outposts that no enemy pawn can challenge
// Rooks on open and semi-open files
// Rooks on the seventh rank
// Bishop pair bonus
// King safety: pawn shelter and attacks against the king zone
// Insufficient-material draws (bare kings, or a lone minor piece)
// Opposite-coloured bishop endings (endgame score halved)
// Fifty-move clock scaling of the score
// Side-to-move tempo bonus

// Evaluation is returned from the side-to-move perspective:
// positive = favorable for the side to move.

// init_movegen() and init_eval() must both be called before evaluate().

namespace Eval
{
    constexpr int MATE_SCORE = 30000;
    constexpr int INF = 32000;

    //-----------------------------------------
    // MATERIAL VALUES
    //-----------------------------------------

    // Piece order: pawn, knight, bishop, rook, queen, king.

    static constexpr int mgValue[6] = {
        82, 337, 365, 477, 1025, 0
    };

    static constexpr int egValue[6] = {
        94, 281, 297, 512, 936, 0
    };

    //-----------------------------------------
    // PIECE-SQUARE TABLES
    //-----------------------------------------

    // Generated during init_eval().

    extern int mgTable[12][64];
    extern int egTable[12][64];

    //-----------------------------------------
    // PUBLIC FUNCTIONS
    //-----------------------------------------

    // Initializes passed-pawn masks and piece-square tables.
    void init_eval();

    // Evaluates a position from the side-to-move perspective.
    int evaluate(const Board& board);
}
