#include "board.h"
#include "attacks.h"
#include <algorithm>
#include <iostream>
#include <iterator>
#include <limits>
#include <cstring>
#include <sstream>

namespace Saherator
{
    // Zobrist keys

    U64 zobPiece[12][64];
    U64 zobEp[64];
    U64 zobCastling[16];
    U64 zobSide;

    static inline void init_zobrist()
    {
        static bool initialized = false;
        if (initialized) return;
        initialized = true;

        for (int p = 0; p < 12; ++p)
        {
            for (int sq = 0; sq < 64; ++sq)
                zobPiece[p][sq] = rand64();
        }

        for (int sq = 0; sq < 64; ++sq)
            zobEp[sq] = rand64();

        for (int i = 0; i < 16; ++i)
            zobCastling[i] = rand64();

        zobSide = rand64();
    }

    // keep the FEN/Polyglot target intact; only legal captures affect repetition
    static U64 ep_hash(const Board &board)
    {
        if (board.ep < 0) return 0;
        const Color us = board.stm;
        U64 candidates = MoveGen::get_pawn_attackers(us, board.ep) & board.pieces[us == WHITE ? W_P : B_P];
        if (!board.pieces[us == WHITE ? W_K : B_K]) return 0;
        const int kingSq = MoveGen::find_king_sq(board, us);
        while (candidates)
            if (Attacks::ep_legal(board, pop_lsb(candidates), kingSq)) return zobEp[board.ep];
        return 0;
    }

    static inline U64 compute_zobrist(const Board &board)
    {
        U64 hash = 0ULL;

        // pieces on squares
        for (int p = 0; p < 12; ++p)
        {
            U64 bb = board.pieces[p];
            while (bb)
            {
                int sq = pop_lsb(bb);
                hash ^= zobPiece[p][sq];
            }
        }

        // castling rights
        hash ^= zobCastling[board.castling];

        // en-passant square
        hash ^= ep_hash(board);

        // side to move
        if (board.stm == BLACK)
        {
            hash ^= zobSide;
        }

        return hash;
    }

    // helpers

    static inline int file_char_to_idx(char f)
    {
        if (f < 'a' || f > 'h') return -1;
        return f - 'a';
    }

    static inline int rank_char_to_idx(char r)
    {
        if (r < '1' || r > '8') return -1;
        return r - '1';
    }

    // map piece char to Piece enum
    static inline int piece_from_char(char c)
    {
        switch (c)
        {
        case 'P':
            return W_P;
        case 'N':
            return W_N;
        case 'B':
            return W_B;
        case 'R':
            return W_R;
        case 'Q':
            return W_Q;
        case 'K':
            return W_K;
        case 'p':
            return B_P;
        case 'n':
            return B_N;
        case 'b':
            return B_B;
        case 'r':
            return B_R;
        case 'q':
            return B_Q;
        case 'k':
            return B_K;
        default:
            return -1;
        }
    }

    // board methods

    Board::Board()
    {
        reset();
    }

    void Board::reset()
    {
        std::memset(pieces, 0, sizeof(pieces));
        std::memset(occ, 0, sizeof(occ));
        std::fill(std::begin(piece_at), std::end(piece_at), EMPTY);

        zobrist = 0ULL;
        fullmove = 1;
        stm = WHITE;
        castling = 0;
        ep = -1;
        halfmove = 0;
        ply = 0;
    }

    void Board::update_occupancies()
    {
        occ[WHITE] = pieces[W_P] | pieces[W_N] | pieces[W_B] |
                     pieces[W_R] | pieces[W_Q] | pieces[W_K];

        occ[BLACK] = pieces[B_P] | pieces[B_N] | pieces[B_B] |
                     pieces[B_R] | pieces[B_Q] | pieces[B_K];

        occ[BOTH] = occ[WHITE] | occ[BLACK];
    }

    bool Board::init_from_fen(const char *fen)
    {
        if (!fen) return false;

        Board next;
        if (!next.load_fen(fen)) return false;
        *this = next;
        return true;
    }

    bool Board::load_fen(const char *fen)
    {
        init_zobrist();

        std::istringstream ss(fen);
        std::string placement, side, rights, target, half, full, extra;
        if (!(ss >> placement >> side >> rights >> target)) return false;

        // the move counters are optional
        if (ss >> half && !parse_integer(half, halfmove)) return false;
        if (ss >> full && (!parse_integer(full, fullmove) || fullmove == 0)) return false;
        if (ss >> extra) return false;

        // each rank must describe exactly eight squares
        int rank = 7;
        int file = 0;
        bool digit = false;
        for (char c : placement)
        {
            if (c == '/')
            {
                if (file != 8 || rank == 0) return false;
                --rank;
                file = 0;
                digit = false;
                continue;
            }
            if (c >= '1' && c <= '8')
            {
                file += c - '0';
                if (digit || file > 8) return false;
                digit = true;
                continue;
            }

            const int piece = piece_from_char(c);
            if (piece < 0 || file >= 8) return false;
            const int sq = rank * 8 + file;
            set_bit(pieces[piece], sq);
            piece_at[sq] = static_cast<U8>(piece);
            ++file;
            digit = false;
        }
        if (rank != 0 || file != 8) return false;

        update_occupancies();
        if (bit_count(pieces[W_K]) != 1 || bit_count(pieces[B_K]) != 1) return false;
        if (bit_count(occ[WHITE]) > 16 || bit_count(occ[BLACK]) > 16) return false;
        if (bit_count(pieces[W_P]) > 8 || bit_count(pieces[B_P]) > 8) return false;
        if ((pieces[W_P] | pieces[B_P]) & (RANK_1 | RANK_8)) return false;

        if (side == "w") stm = WHITE;
        else if (side == "b") stm = BLACK;
        else return false;

        // castling requires both pieces on their starting squares
        if (rights != "-")
        {
            for (char c : rights)
            {
                U8 flag;
                switch (c)
                {
                case 'K': flag = CASTLE_WK; break;
                case 'Q': flag = CASTLE_WQ; break;
                case 'k': flag = CASTLE_BK; break;
                case 'q': flag = CASTLE_BQ; break;
                default: return false;
                }
                if (castling & flag) return false;
                castling |= flag;
            }

            if ((castling & (CASTLE_WK | CASTLE_WQ)) && piece_at[4] != W_K) return false;
            if ((castling & (CASTLE_BK | CASTLE_BQ)) && piece_at[60] != B_K) return false;
            if ((castling & CASTLE_WK) && piece_at[7] != W_R) return false;
            if ((castling & CASTLE_WQ) && piece_at[0] != W_R) return false;
            if ((castling & CASTLE_BK) && piece_at[63] != B_R) return false;
            if ((castling & CASTLE_BQ) && piece_at[56] != B_R) return false;
        }

        if (target != "-")
        {
            if (target.size() != 2) return false;
            const int epFile = file_char_to_idx(target[0]);
            const int epRank = rank_char_to_idx(target[1]);
            const bool whitePushed = stm == BLACK;
            if (epFile < 0 || epRank != (whitePushed ? 2 : 5)) return false;

            const int sq = epRank * 8 + epFile;
            const int step = whitePushed ? 8 : -8;
            if (piece_at[sq] != EMPTY || piece_at[sq - step] != EMPTY ||
                piece_at[sq + step] != (whitePushed ? W_P : B_P)) return false;

            // only keep the target if an adjacent pawn could capture
            const int pawnSq = sq + step;
            U64 adjacent = 0;
            if (epFile > 0) set_bit(adjacent, pawnSq - 1);
            if (epFile < 7) set_bit(adjacent, pawnSq + 1);
            if (adjacent & pieces[whitePushed ? B_P : W_P]) ep = static_cast<S8>(sq);
        }

        zobrist = compute_zobrist(*this);
        return true;
    }

    std::string Board::to_fen() const
    {
        std::string out;

        // piece placement
        for (int rank = 7; rank >= 0; --rank)
        {
            int empties = 0;
            for (int file = 0; file < 8; ++file)
            {
                int sq = rank * 8 + file;
                U8 p = piece_at[sq];
                if (p == EMPTY) ++empties;
                else
                {
                    if (empties)
                    {
                        out += char('0' + empties);
                        empties = 0;
                    }
                    static const char pieceChars[12] = {
                        'P', 'N', 'B', 'R', 'Q', 'K',
                        'p', 'n', 'b', 'r', 'q', 'k'};
                    out.push_back(pieceChars[p]);
                }
            }
            if (empties) out += char('0' + empties);
            if (rank) out.push_back('/');
        }

        // side to move
        out += ' ';
        out += (stm == WHITE) ? 'w' : 'b';

        // castling
        out += ' ';
        bool any = false;
        if (castling & CASTLE_WK)
        {
            out.push_back('K');
            any = true;
        }
        if (castling & CASTLE_WQ)
        {
            out.push_back('Q');
            any = true;
        }
        if (castling & CASTLE_BK)
        {
            out.push_back('k');
            any = true;
        }
        if (castling & CASTLE_BQ)
        {
            out.push_back('q');
            any = true;
        }
        if (!any) out.push_back('-');

        // en-passant
        out += ' ';
        if (ep == -1) out += '-';
        else
        {
            int f = ep % 8;
            int r = ep / 8;
            out.push_back(char('a' + f));
            out.push_back(char('1' + r));
        }

        // halfmove & fullmove
        out += ' ';
        out += std::to_string(halfmove);
        out += ' ';
        out += std::to_string(fullmove);

        return out;
    }

    void Board::print_board() const
    {
        for (int r = 7; r >= 0; --r)
        {
            std::cout << r + 1 << " ";
            for (int f = 0; f < 8; ++f)
            {
                int sq = r * 8 + f;
                U8 p = piece_at[sq];
                char c = '.';
                if (p != EMPTY)
                {
                    static const char *pieceChars = "PNBRQKpnbrqk";
                    c = pieceChars[p];
                }
                std::cout << c << " ";
            }
            std::cout << "\n";
        }
        std::cout << "  a b c d e f g h\n";
    }

    void Board::make_move(Move mv)
    {
        const int from = move_from(mv);
        const int to = move_to(mv);
        const int piece = move_piece(mv);
        const int captured = move_captured(mv);
        const U32 flags = move_flags(mv);

        const Color us = stm;

        // save undo
        Undo u{};
        u.move = mv;
        u.movedPiece = (flags & MF_PROMO) ? (us == WHITE ? W_P : B_P) : piece;
        u.captured = captured;
        u.castling = castling;
        u.ep = ep;
        u.halfmove = halfmove;
        u.fullmove = fullmove;
        u.zobrist = zobrist;
        undoStack[ply++] = u;

        // halfmove clock
        if (piece == W_P || piece == B_P || captured != EMPTY || (flags & MF_PROMO)) halfmove = 0;
        else if (halfmove < std::numeric_limits<U8>::max()) ++halfmove;

        // fullmove increment
        if (us == BLACK && fullmove < std::numeric_limits<U16>::max()) ++fullmove;

        zobrist ^= ep_hash(*this);

        // remove captured piece
        if (captured != EMPTY && !(flags & MF_EP) && to >= 0 && to < 64)
        {
            clear_bit(pieces[captured], to);
            piece_at[to] = EMPTY;
            zobrist ^= zobPiece[captured][to];
        }

        // move piece
        if (flags & MF_PROMO)
        {
            int pawn = (us == WHITE ? W_P : B_P);
            int promoPiece = move_piece(mv);

            // remove pawn from source square
            clear_bit(pieces[pawn], from);
            piece_at[from] = EMPTY;
            zobrist ^= zobPiece[pawn][from];

            // place promoted piece on target square
            set_bit(pieces[promoPiece], to);
            piece_at[to] = promoPiece;
            zobrist ^= zobPiece[promoPiece][to];
        }
        else
        {
            // normal move
            clear_bit(pieces[piece], from);
            set_bit(pieces[piece], to);

            piece_at[from] = EMPTY;
            piece_at[to] = piece;

            zobrist ^= zobPiece[piece][from];
            zobrist ^= zobPiece[piece][to];
        }

        // en passant
        if (flags & MF_EP)
        {
            int epSq = (us == WHITE) ? to - 8 : to + 8;
            if (epSq >= 0 && epSq < 64)
            {
                int epCaptured = (us == WHITE) ? B_P : W_P;
                clear_bit(pieces[epCaptured], epSq);
                piece_at[epSq] = EMPTY;
                zobrist ^= zobPiece[epCaptured][epSq];
            }
        }

        // castling
        if (flags & MF_CASTLE)
        {
            if (to == 6)
            {   // white kingside
                clear_bit(pieces[W_R], 7);
                set_bit(pieces[W_R], 5);
                piece_at[7] = EMPTY;
                piece_at[5] = W_R;
                zobrist ^= zobPiece[W_R][7] ^ zobPiece[W_R][5];
            }
            else if (to == 2)
            {   // white queenside
                clear_bit(pieces[W_R], 0);
                set_bit(pieces[W_R], 3);
                piece_at[0] = EMPTY;
                piece_at[3] = W_R;
                zobrist ^= zobPiece[W_R][0] ^ zobPiece[W_R][3];
            }
            else if (to == 62)
            {   // black kingside
                clear_bit(pieces[B_R], 63);
                set_bit(pieces[B_R], 61);
                piece_at[63] = EMPTY;
                piece_at[61] = B_R;
                zobrist ^= zobPiece[B_R][63] ^ zobPiece[B_R][61];
            }
            else if (to == 58)
            {   // black queenside
                clear_bit(pieces[B_R], 56);
                set_bit(pieces[B_R], 59);
                piece_at[56] = EMPTY;
                piece_at[59] = B_R;
                zobrist ^= zobPiece[B_R][56] ^ zobPiece[B_R][59];
            }
        }

        // update castling
        zobrist ^= zobCastling[castling];
        switch (from)
        {
        case 4:
            castling &= ~(CASTLE_WK | CASTLE_WQ);
            break;
        case 60:
            castling &= ~(CASTLE_BK | CASTLE_BQ);
            break;
        case 0:
            castling &= ~CASTLE_WQ;
            break;
        case 7:
            castling &= ~CASTLE_WK;
            break;
        case 56:
            castling &= ~CASTLE_BQ;
            break;
        case 63:
            castling &= ~CASTLE_BK;
            break;
        }
        switch (to)
        {
        case 0:
            castling &= ~CASTLE_WQ;
            break;
        case 7:
            castling &= ~CASTLE_WK;
            break;
        case 56:
            castling &= ~CASTLE_BQ;
            break;
        case 63:
            castling &= ~CASTLE_BK;
            break;
        }
        zobrist ^= zobCastling[castling];

        // keep the target for adjacent pawns; ep_hash checks king safety
        ep = -1;
        if (flags & MF_PAWN2)
        {
            const int file = to & 7;
            U64 adjacent = 0ULL;
            if (file > 0) adjacent |= 1ULL << (to - 1);
            if (file < 7) adjacent |= 1ULL << (to + 1);

            if (adjacent & pieces[us == WHITE ? B_P : W_P])
                ep = (us == WHITE) ? from + 8 : from - 8;
        }

        // change side
        stm = opposite(stm);
        zobrist ^= zobSide;

        update_occupancies();
        zobrist ^= ep_hash(*this);
    }

    void Board::unmake_move()
    {
        if (ply == 0) return;

        Undo &u = undoStack[--ply];
        const Move mv = u.move;

        // stm still points to the opponent
        const Color opponent = stm;

        // restore meta
        castling = u.castling;
        ep = u.ep;
        halfmove = u.halfmove;
        fullmove = u.fullmove;
        zobrist = u.zobrist;
        stm = opposite(stm);    // restore the side that made the move

        const int from = move_from(mv);
        const int to = move_to(mv);
        const int piece = move_piece(mv);
        const int captured = move_captured(mv);
        const U32 flags = move_flags(mv);

        // undo promotion
        if (flags & MF_PROMO)
        {
            int promoPiece = piece;    // promoted piece
            int pawn = u.movedPiece;   // original pawn

            clear_bit(pieces[promoPiece], to);
            piece_at[to] = EMPTY;

            set_bit(pieces[pawn], from);
            piece_at[from] = pawn;
        }
        else
        {
            // normal move back
            clear_bit(pieces[u.movedPiece], to);
            set_bit(pieces[u.movedPiece], from);

            piece_at[from] = u.movedPiece;
            piece_at[to] = EMPTY;
        }

        // restore captured piece
        if (captured != EMPTY)
        {
            // for en passant the captured pawn sits behind the target square
            int capSq = (flags & MF_EP)
                             ? ((opponent == WHITE) ? to + 8 : to - 8)
                             : to;

            set_bit(pieces[captured], capSq);
            piece_at[capSq] = captured;
        }

        // undo rook movement in castling
        if (flags & MF_CASTLE)
        {
            switch (to)
            {
            case 6:
                clear_bit(pieces[W_R], 5);
                set_bit(pieces[W_R], 7);
                piece_at[5] = EMPTY;
                piece_at[7] = W_R;
                break;

            case 2:
                clear_bit(pieces[W_R], 3);
                set_bit(pieces[W_R], 0);
                piece_at[3] = EMPTY;
                piece_at[0] = W_R;
                break;

            case 62:
                clear_bit(pieces[B_R], 61);
                set_bit(pieces[B_R], 63);
                piece_at[61] = EMPTY;
                piece_at[63] = B_R;
                break;

            case 58:
                clear_bit(pieces[B_R], 59);
                set_bit(pieces[B_R], 56);
                piece_at[59] = EMPTY;
                piece_at[56] = B_R;
                break;
            }
        }

        update_occupancies();
    }

    void Board::make_null_move()
    {
        Undo &u = undoStack[ply++];

        u.move = 0;
        u.movedPiece = EMPTY;
        u.captured = EMPTY;
        u.castling = castling;
        u.ep = ep;
        u.halfmove = halfmove;
        u.fullmove = fullmove;
        u.zobrist = zobrist;

        // remove EP hash
        zobrist ^= ep_hash(*this);

        ep = -1;

        // flip side
        stm = opposite(stm);
        zobrist ^= zobSide;

        if (halfmove < std::numeric_limits<U8>::max()) ++halfmove;
        if (stm == WHITE && fullmove < std::numeric_limits<U16>::max()) ++fullmove;
    }

    void Board::unmake_null_move()
    {
        Undo &u = undoStack[--ply];

        zobrist = u.zobrist;
        castling = u.castling;
        ep = u.ep;
        halfmove = u.halfmove;
        fullmove = u.fullmove;

        stm = opposite(stm);
    }

} // namespace Saherator
