#pragma once
#include "movegen.h"

// An extension to the standard naive movegen.
// Tracks checks, pins and attacked squares to efficiently generate legal moves.

namespace Saherator::Attacks
{
    // returns a bitboard of pieces of the given color attacking a square
    U64 attackers_to(const Board &board, int sq, U64 occ, Color side);

    // uses attackers to check if side to move is in check at the moment
    bool is_in_check(const Board &board);

    // the pawn on from must attack board.ep;
    // checks the capture and resulting king safety
    bool ep_legal(const Board &board, int from, int kingSq);

    struct GenState
    {
        Color us;
        Color them;
        int kingSq;
        U64 occ;
        U64 usOcc;
        U64 themOcc;
        U64 checkers;       // bitboard of pieces currently giving check
        U64 pinned;         // bb of pinned pieces
        U64 danger;         // bb of squares attacked by enemy pieces
        U64 checkMask;      // mask of squares where a check can be interrupted
        U64 pinRay[64];     // allowed movement rays for pinned pieces
    };

    // tables used for quick pin scans

    extern U64 betweenBB[64][64];
    extern U64 lineBB[64][64];

    void init_between_tables();

    // generates all legal moves in the current position
    void generate_legal_fast(const Board &board, MoveGen::MoveList &list);

    // validate a single candidate before generating the rest of the moves
    bool is_legal(const Board &board, Move move);

    // share check and pin information across both stages on the same position

    void generate_tactical(const Board &board, GenState &st, MoveGen::MoveList &list);
    void append_quiets(const Board &board, GenState &st, MoveGen::MoveList &list);

    // only legal quiet moves outside check
    void append_quiet_checks(const Board &board, GenState &st, MoveGen::MoveList &list);
    int retain_quiet_checks(const Board &board, Move *moves, int count);

    // requires the side to move to be outside check
    bool is_stalemate(const Board &board);

    // quiescence includes quiet promotions alongside legal captures
    void generate_captures(const Board &board, MoveGen::MoveList &list,
                           bool includeQuietPromotions = false);

} // namespace Saherator::Attacks
