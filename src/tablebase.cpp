#include "tablebase.h"
#include "attacks.h"
#include "tbprobe.h"
#include <filesystem>
#include <sstream>
#include <vector>

namespace Saherator::Tablebase
{
    // =========================================
    // FATHOM POSITION AND MOVE CONVERSION
    // =========================================

    static bool loaded = false;
    static std::vector<std::string> directories;

    struct Position
    {
        U64 white;
        U64 black;
        U64 kings;
        U64 queens;
        U64 rooks;
        U64 bishops;
        U64 knights;
        U64 pawns;
        unsigned ep;
        bool whiteToMove;
    };

    static Position to_position(const Board &board)
    {
        return {
            board.occ[WHITE],
            board.occ[BLACK],
            board.pieces[W_K] | board.pieces[B_K],
            board.pieces[W_Q] | board.pieces[B_Q],
            board.pieces[W_R] | board.pieces[B_R],
            board.pieces[W_B] | board.pieces[B_B],
            board.pieces[W_N] | board.pieces[B_N],
            board.pieces[W_P] | board.pieces[B_P],
            board.ep < 0 ? 0U : static_cast<unsigned>(board.ep),
            board.stm == WHITE
        };
    }

    static bool can_probe(const Board &board)
    {
        return loaded && board.castling == 0 &&
               bit_count(board.occ[BOTH]) <= static_cast<int>(TB_LARGEST);
    }

    static int convert_wdl(unsigned result)
    {
        switch (result)
        {
        case TB_WIN: return 2;
        case TB_LOSS: return -2;

        // count cursed wins and blessed losses as draws
        case TB_CURSED_WIN:
        case TB_BLESSED_LOSS:
        case TB_DRAW: return 0;
        default: return 0;
        }
    }

    static bool decode_root_move(unsigned result, const Board &board, const MoveGen::MoveList &legalMoves, Move &move)
    {
        const int from = static_cast<int>(TB_GET_FROM(result));
        const int to = static_cast<int>(TB_GET_TO(result));
        const unsigned promotion = TB_GET_PROMOTES(result);

        int promotionPiece = -1;
        switch (promotion)
        {
        case TB_PROMOTES_NONE: break;
        case TB_PROMOTES_QUEEN: promotionPiece = W_Q; break;
        case TB_PROMOTES_ROOK: promotionPiece = W_R; break;
        case TB_PROMOTES_BISHOP: promotionPiece = W_B; break;
        case TB_PROMOTES_KNIGHT: promotionPiece = W_N; break;
        default: return false;
        }

        if (board.stm == BLACK && promotionPiece >= 0) promotionPiece += 6;

        for (int i = 0; i < legalMoves.count; ++i)
        {
            const Move candidate = legalMoves.moves[i];
            const bool isPromotion = (move_flags(candidate) & MF_PROMO) != 0;

            if (move_from(candidate) != from || move_to(candidate) != to) continue;
            if (isPromotion != (promotion != TB_PROMOTES_NONE)) continue;
            if (isPromotion && move_piece(candidate) != promotionPiece) continue;

            move = candidate;
            return true;
        }

        return false;
    }

    // =========================================
    // TABLEBASE LOADING
    // =========================================

    bool initialize(const std::string &path)
    {
#ifdef _WIN32
        constexpr char separator = ';';
#else
        constexpr char separator = ':';
#endif
        // skip empty directories so the path passed to Fathom has no trailing separator
        directories.clear();
        std::istringstream input(path);
        std::string directory, normalized;
        while (std::getline(input, directory, separator))
        {
            if (directory.empty()) continue;
            if (!normalized.empty()) normalized += separator;
            normalized += directory;
            directories.push_back(directory);
        }
        loaded = tb_init(normalized.c_str()) && TB_LARGEST > 0;
        return loaded;
    }

    bool has_file(const char *name)
    {
        for (const auto &directory : directories)
        {
            std::error_code error;
            if (std::filesystem::is_regular_file(std::filesystem::path(directory) / name, error))
                return true;
        }
        return false;
    }

    unsigned largest()
    {
        return loaded ? TB_LARGEST : 0;
    }

    // =========================================
    // WDL PROBING
    // =========================================

    bool probe_wdl(const Board &board, int &wdl)
    {
        if (!can_probe(board) || board.halfmove != 0) return false;

        const Position position = to_position(board);
        const unsigned result = tb_probe_wdl(
            position.white,
            position.black,
            position.kings,
            position.queens,
            position.rooks,
            position.bishops,
            position.knights,
            position.pawns,
            board.halfmove,
            board.castling,
            position.ep,
            position.whiteToMove);

        if (result == TB_RESULT_FAILED) return false;

        wdl = convert_wdl(result);
        return true;
    }

    // =========================================
    // ROOT PROBING
    // =========================================

    RootStatus probe_root(const Board &board, Move &move, int &wdl,
                          const std::function<RootDraw(Move)> &draws)
    {
        move = 0;
        if (!can_probe(board)) return RootStatus::Unavailable;

        const Position position = to_position(board);
        unsigned alternatives[TB_MAX_MOVES];
        const unsigned result = tb_probe_root(
            position.white,
            position.black,
            position.kings,
            position.queens,
            position.rooks,
            position.bishops,
            position.knights,
            position.pawns,
            board.halfmove,
            board.castling,
            position.ep,
            position.whiteToMove,
            draws ? alternatives : nullptr);

        if (result == TB_RESULT_FAILED) return RootStatus::Unavailable;
        if (result == TB_RESULT_CHECKMATE)
        {
            wdl = -2;
            return RootStatus::Checkmate;
        }
        if (result == TB_RESULT_STALEMATE)
        {
            wdl = 0;
            return RootStatus::Stalemate;
        }

        wdl = convert_wdl(TB_GET_WDL(result));
        MoveGen::MoveList legalMoves;
        Attacks::generate_legal_fast(board, legalMoves);
        if (!decode_root_move(result, board, legalMoves, move)) return RootStatus::Unavailable;

        // a draw stays a draw even if the move repeats
        if (!draws || wdl == 0 || (wdl > 0 && draws(move) == RootDraw::None)) return RootStatus::MoveFound;

        // we can only save a loss if our move draws immediately
        if (wdl < 0)
        {
            for (int i = 0; i < legalMoves.count; ++i)
            {
                if (draws(legalMoves.moves[i]) != RootDraw::Immediate) continue;
                move = legalMoves.moves[i];
                wdl = 0;
                break;
            }
        }
        else
        {
            // keep the original move as a draw unless another move wins
            // prefer the shortest DTZ among the remaining wins
            wdl = 0;
            unsigned shortest = FIFTY_MOVE_PLIES + 1;
            for (unsigned entry : alternatives)
            {
                if (entry == TB_RESULT_FAILED) break;
                if (TB_GET_WDL(entry) != TB_WIN || TB_GET_DTZ(entry) >= shortest) continue;
                Move candidate;
                if (!decode_root_move(entry, board, legalMoves, candidate) ||
                    draws(candidate) != RootDraw::None) continue;
                shortest = TB_GET_DTZ(entry);
                move = candidate;
                wdl = 2;
            }
        }

        return RootStatus::MoveFound;
    }

} // namespace Saherator::Tablebase
