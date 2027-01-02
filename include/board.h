#pragma once
#include <string>
#include "utils.h"

// Stores the position and undo history for regular and null moves.

namespace Saherator
{
    // =========================================
    // BOARD AND UNDO STATE
    // =========================================

    constexpr int FIFTY_MOVE_PLIES = 100;

    struct Undo
    {
        U64 zobrist;        // full Zobrist hash before move
        Move move;          // the move made
        U8 movedPiece;      // piece that was on "from" before the move
        U8 captured;        // captured piece
        U8 castling;        // castling rights before move
        S8 ep;              // en-passant square before move
        U8 halfmove;        // halfmove clock before move
        U16 fullmove;       // fullmove number before move
    };

    struct Board
    {
        U64 pieces[12];     // bitboards for each type of piece
        U64 occ[3];         // white, black, both
        U64 zobrist;
        static constexpr U64 UNKNOWN_CHECKERS = ~0ULL;
        U64 checkers = UNKNOWN_CHECKERS;    // 0 => king is safe
        Color stm;          // side to move
        U16 fullmove;
        U8 piece_at[64];    // mailbox: index 0..11 or Piece::EMPTY
        U8 castling;        // bits
        S8 ep;              // en-passant square or -1
        U8 halfmove;

        // undo stack capacity - 1024 plies (512 full moves)
        static constexpr U16 MAX_PLY = 1024;
        Undo undoStack[MAX_PLY]{};
        U16 ply = 0;

        Board();
        bool init_from_fen(const char *fen);
        std::string to_fen() const;
        void print_board() const;
        void reset();
        void make_move(Move mv);
        void unmake_move();
        void make_null_move();
        void unmake_null_move();

    private:
        bool load_fen(const char *fen);
        void update_occupancies();
    };

    // =========================================
    // POSITION KEYS AND SIDE TO MOVE
    // =========================================

    // shared by the pawn cache and pawn correction history
    inline U64 pawn_key(const Board &board)
    {
        return board.pieces[W_P] * 0x9e3779b97f4a7c15ULL ^
               board.pieces[B_P] * 0xbf58476d1ce4e5b9ULL;
    }

    // Zobrist keys

    extern U64 zobPiece[12][64];
    extern U64 zobEp[64];
    extern U64 zobCastling[16];
    extern U64 zobSide;

    inline Color opposite(Color c) { return c == WHITE ? BLACK : WHITE; }

} // namespace Saherator
