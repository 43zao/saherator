#pragma once
#include "board.h"
#if defined(__BMI2__) && defined(__x86_64__)
#include <immintrin.h>
#define SAHERATOR_USE_PEXT
#endif

// Builds attack tables and provides the reference move generator.
// Enables fast lookup using bitboards and PEXT or magic bitboards for sliders.

// Tests compare the reference generator with Attacks::generate_legal_fast().

namespace Saherator::MoveGen
{
    // =========================================
    // MOVE LIST
    // =========================================

    struct MoveList
    {
        static constexpr U8 MAX_MOVES = 255;
        Move moves[MAX_MOVES];
        U8 count = 0;

        inline void add(Move m)
        {
            moves[count++] = m;
        }

        inline void clear()
        {
            count = 0;
        }
    };

    // =========================================
    // ATTACK TABLES
    // =========================================

    extern U64 pawnMoves[2][64];
    extern U64 pawnAttacks[2][64];
    extern U64 pawnAttackers[2][64];
    extern U64 knightAttacks[64];
    extern U64 kingAttacks[64];

    extern U64 bishopMasks[64], rookMasks[64];
    extern U64 *bishopAttacks[64], *rookAttacks[64];
#ifndef SAHERATOR_USE_PEXT
    extern U64 bishopMagics[64], rookMagics[64];
    extern int bishopShifts[64], rookShifts[64];
#endif

    void init_movegen();

    // =========================================
    // ATTACK LOOKUPS
    // =========================================

    inline U64 get_pawn_moves(Color side, int sq)
    {
        return pawnMoves[side][sq];
    }

    inline U64 get_pawn_attacks(Color side, int sq)
    {
        return pawnAttacks[side][sq];
    }

    inline U64 get_pawn_attackers(Color side, int sq)
    {
        return pawnAttackers[side][sq];
    }

    // mask out the a and h files to prevent wraparound
    inline U64 pawn_attacks(U64 pawns, Color color)
    {
        const U64 left = pawns & ~FILE_A;
        const U64 right = pawns & ~FILE_H;
        return color == WHITE ? (left << 7) | (right << 9)
                              : (left >> 9) | (right >> 7);
    }

    inline U64 get_knight_attacks(int sq)
    {
        return knightAttacks[sq];
    }

    inline U64 get_king_attacks(int sq)
    {
        return kingAttacks[sq];
    }

    // PEXT packs the blocker bits in the same order as set_occupancy()
    // otherwise use the magic number for the given square
    inline U64 rook_index(int sq, U64 occ)
    {
#ifdef SAHERATOR_USE_PEXT
        return _pext_u64(occ, rookMasks[sq]);
#else
        return ((occ & rookMasks[sq]) * rookMagics[sq]) >> rookShifts[sq];
#endif
    }

    inline U64 get_rook_attacks(int sq, U64 occ)
    {
        return rookAttacks[sq][rook_index(sq, occ)];
    }

    inline U64 bishop_index(int sq, U64 occ)
    {
#ifdef SAHERATOR_USE_PEXT
        return _pext_u64(occ, bishopMasks[sq]);
#else
        return ((occ & bishopMasks[sq]) * bishopMagics[sq]) >> bishopShifts[sq];
#endif
    }

    inline U64 get_bishop_attacks(int sq, U64 occ)
    {
        return bishopAttacks[sq][bishop_index(sq, occ)];
    }

    bool square_attacked(const Board &board, int sq, Color bySide);

    inline int find_king_sq(const Board &board, Color side)
    {
        return bit_scan_forward(board.pieces[side == WHITE ? W_K : B_K]);
    }

    // =========================================
    // REFERENCE MOVE GENERATION
    // =========================================

    // generates the pseudo-legal moves for the current position
    void generate_pseudo_legal(const Board &board, MoveList &list);

    // reference implementation, makes and unmakes moves to check legality
    void generate_legal(Board &board, MoveList &list);

} // namespace Saherator::MoveGen
