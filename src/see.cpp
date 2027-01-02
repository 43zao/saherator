#include "see.h"
#include "attacks.h"
#include <algorithm>

namespace Saherator::SEE
{
    // =========================================
    // LEAST VALUABLE LEGAL ATTACKER
    // =========================================

    // remaining tracks pieces still on their original squares
    // track the target occupant separately so captured pieces cannot attack again
    static int least_attacker(const Board &board, int target, Color side, U64 remaining)
    {
        const int offset = side == WHITE ? W_P : B_P;
        const int enemy = side == WHITE ? B_P : W_P;
        const int king = MoveGen::find_king_sq(board, side);
        const U64 queens = board.pieces[enemy + W_Q];
        const U64 diagonals = (board.pieces[enemy + W_B] | queens) & remaining;
        const U64 orthogonals = (board.pieces[enemy + W_R] | queens) & remaining;

        // the captured piece leaves the target, so only a slider can
        // uncover a check on a stationary king
        const auto legal_from = [&](U64 candidates)
        {
            candidates &= remaining;
            while (candidates)
            {
                const int from = pop_lsb(candidates);
                const U64 after = (remaining ^ (1ULL << from)) | (1ULL << target);
                if (!(MoveGen::get_bishop_attacks(king, after) & diagonals) &&
                    !(MoveGen::get_rook_attacks(king, after) & orthogonals))
                    return from;
            }
            return -1;
        };

        // defer the slider lookups until the cheaper attackers are ruled out
        const int pawn = legal_from(MoveGen::get_pawn_attackers(side, target) & board.pieces[offset + W_P]);
        if (pawn >= 0) return pawn;
        const int knight = legal_from(MoveGen::knightAttacks[target] & board.pieces[offset + W_N]);
        if (knight >= 0) return knight;

        const U64 bishopRay = MoveGen::get_bishop_attacks(target, remaining);
        const U64 rookRay = MoveGen::get_rook_attacks(target, remaining);
        const int bishop = legal_from(bishopRay & board.pieces[offset + W_B]);
        if (bishop >= 0) return bishop;
        const int rook = legal_from(rookRay & board.pieces[offset + W_R]);
        if (rook >= 0) return rook;
        const int queen = legal_from((bishopRay | rookRay) & board.pieces[offset + W_Q]);
        if (queen >= 0) return queen;

        if ((MoveGen::kingAttacks[target] & board.pieces[offset + W_K]) &&
            !(Attacks::attackers_to(board, target, remaining ^ (1ULL << king), opposite(side)) & remaining))
            return king;
        return -1;
    }

    // =========================================
    // EXCHANGE SEQUENCE
    // =========================================

    // each side can recapture or stop the exchange
    // the threshold test only needs a bound
    template<bool thresholdOnly>
    static int exchange(const Board &board, int target, Color next, U64 remaining,
                        int occupant, int gain, int threshold)
    {
        if (occupant == W_K) return gain;

        const bool promotionRank = target / 8 == (next == WHITE ? 7 : 0);
        if constexpr (thresholdOnly)
        {
            if (gain < threshold) return gain;

            // even a promoting recapture cannot take more than this
            const int maxReply = value[occupant] + (promotionRank ? value[W_Q] - value[W_P] : 0);
            if (gain - maxReply >= threshold) return gain - maxReply;
        }

        // removing the last attacker can uncover a cheaper one behind it
        const int from = least_attacker(board, target, next, remaining);
        if (from < 0) return gain;

        int attacker = board.piece_at[from] % 6;
        int replyGain = value[occupant];
        if (attacker == W_P && promotionRank)
        {
            attacker = W_Q;
            replyGain += value[W_Q] - value[W_P];
        }

        // gain - reply >= threshold iff reply < gain - threshold + 1
        const int reply = exchange<thresholdOnly>(board, target, opposite(next),
            remaining ^ (1ULL << from), attacker, replyGain,
            thresholdOnly ? gain - threshold + 1 : 0);
        return gain - std::max(0, reply);
    }

    // =========================================
    // MOVE EVALUATION
    // =========================================

    template<bool thresholdOnly>
    static int evaluate(const Board &board, Move move, int threshold)
    {
        const int flags = move_flags(move);
        if (flags & MF_CASTLE) return 0;

        const int target = move_to(move);
        const int occupant = move_piece(move) % 6;
        const int captured = move_captured(move);
        int gain = captured == EMPTY ? 0 : value[captured % 6];
        if (flags & MF_PROMO) gain += value[occupant] - value[W_P];

        U64 remaining = board.occ[BOTH] & ~(1ULL << move_from(move)) & ~(1ULL << target);
        // en passant can open a second line by removing a pawn off the target square
        if (flags & MF_EP) remaining &= ~(1ULL << (target ^ 8));

        return exchange<thresholdOnly>(board, target, opposite(board.stm), remaining,
                                       occupant, gain, threshold);
    }

    int see(const Board &board, Move move)
    {
        return evaluate<false>(board, move, 0);
    }

    bool see_ge(const Board &board, Move move, int threshold)
    {
        return evaluate<true>(board, move, threshold) >= threshold;
    }

} // namespace Saherator::SEE
