#include "see.h"
#include "attacks.h"
#include <algorithm>

namespace Saherator::SEE
{
    // Fixed exchange values, independent of the tapered positional evaluation.
    static constexpr int value[] = {100, 320, 330, 500, 900, 0};

    // "remaining" contains the original pieces still on their original squares.
    // The target occupant is tracked separately, so captured pieces cannot
    // reappear as attackers when a line opens.
    static int least_attacker(const Board &board, int target, Color side, U64 remaining)
    {
        const U64 attackers = Attacks::attackers_to(board, target, remaining, side) & remaining;
        if (!attackers) return -1;

        const int offset = side == WHITE ? W_P : B_P;
        const int king = MoveGen::find_king_sq(board, side);
        for (int type = W_P; type <= W_K; ++type)
        {
            U64 candidates = attackers & board.pieces[offset + type];
            while (candidates)
            {
                const int from = pop_lsb(candidates);
                const U64 after = remaining ^ (1ULL << from);
                const int kingAfter = type == W_K ? target : king;
                // Recheck pins and king captures with the new blockers.
                if (!(Attacks::attackers_to(board, kingAfter, after | (1ULL << target),
                                            opposite(side)) & after))
                    return from;
            }
        }
        return -1;
    }

    // At each step the opponent may stop or take the piece on target.
    // In threshold mode the result is a bound sufficient for the caller.
    template<bool thresholdOnly>
    static int exchange(const Board &board, int target, Color next, U64 remaining,
                        int occupant, int gain, int threshold)
    {
        if (occupant == W_K) return gain;

        const bool promotionRank = target / 8 == (next == WHITE ? 7 : 0);
        if constexpr (thresholdOnly)
        {
            if (gain < threshold) return gain;
            // Even an unanswered recapture cannot bring us below threshold.
            if (!promotionRank && gain - value[occupant] >= threshold)
                return gain - value[occupant];
        }

        const int from = least_attacker(board, target, next, remaining);
        if (from < 0) return gain;

        int attacker = board.piece_at[from] % 6;
        int replyGain = value[occupant];
        if (attacker == W_P && promotionRank)
        {
            attacker = W_Q;
            replyGain += value[W_Q] - value[W_P];
        }

        // gain - reply >= threshold iff reply < gain - threshold + 1.
        const int reply = exchange<thresholdOnly>(board, target, opposite(next),
            remaining ^ (1ULL << from), attacker, replyGain,
            thresholdOnly ? gain - threshold + 1 : 0);
        return gain - std::max(0, reply);
    }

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
