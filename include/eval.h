#pragma once
#include "board.h"

// Handcrafted and Texel-tuned chess position evaluation.

// Evaluation terms:
// PeSTO-inspired middlegame/endgame material values and piece-square tables
// Tapered middlegame/endgame evaluation
// Thread-local pawn hash table for pawn material, PSQT and structure
// Doubled and isolated pawn penalties
// Connected pawns, advanced pawns and rank-dependent phalanx bonuses
// Passed pawn bonuses, including support, clear promotion paths and king distances
// Undefended targets, attacks by cheaper pieces and pressure on pieces without pawn support
// Piece mobility and restricted knights, bishops and rooks
// Knight and bishop outposts that no enemy pawn can challenge
// Rooks on open and semi-open files
// Rooks on the seventh rank
// Bishop pair bonus and pawns on the bishop's colour
// Opposite-coloured bishop endings (75% of the endgame score)
// King safety: pawn shelter, king zone pressure, weak squares and safe checks
// Side-to-move tempo bonus

// Evaluation is returned from the side-to-move perspective:
// positive = favorable for the side to move.

// MoveGen::init_movegen() and init_eval() must both be called before evaluate().

namespace Saherator::Eval
{
    // =========================================
    // SCORE BOUNDS
    // =========================================

    constexpr int MATE_SCORE = 30000;

    // score bands (all use the game ply):
    //   |score| >= MATE_BOUND : forced mate
    //   |score| >= TB_BOUND   : tablebase win/loss (or mate)

    constexpr int MATE_BOUND = MATE_SCORE - Board::MAX_PLY;
    constexpr int TB_WIN_SCORE = MATE_SCORE - 2000;
    constexpr int TB_BOUND = TB_WIN_SCORE - Board::MAX_PLY;
    constexpr int INF = 32000;

    static_assert(TB_WIN_SCORE < MATE_BOUND);

    // =========================================
    // MATERIAL AND PIECE-SQUARE TABLES
    // =========================================

    // piece order: pawn, knight, bishop, rook, queen, king

    static constexpr int mgValue[6] = {
        86, 351, 417, 503, 1083, 0
    };

    static constexpr int egValue[6] = {
        102, 314, 335, 545, 987, 0
    };

    // generated during init_eval()

    extern int mgTable[12][64];
    extern int egTable[12][64];

    // =========================================
    // EVALUATION
    // =========================================

    // initialize passed-pawn masks, king zones and piece-square tables
    void init_eval();

    // evaluates a position from the side-to-move perspective
    int evaluate(const Board &board);

} // namespace Saherator::Eval
