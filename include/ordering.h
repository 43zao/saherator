#pragma once
#include "movegen.h"
#include "see.h"
#include <algorithm>
#include <cstdlib>

namespace Saherator::Ordering
{
    struct History
    {
        Move killers[Board::MAX_PLY][2]{};
        int quiet[2][64][64]{};

        void clear();
        void begin_search();
        void record_cutoff(Color side, int ply, Move move, int depth,
                           const Move *tried, int count);

        int score(Color side, Move move) const
        {
            return quiet[side][move_from(move)][move_to(move)];
        }
    };

    inline void History::record_cutoff(Color side, int ply, Move move, int depth,
                                       const Move *tried, int count)
    {
        if (killers[ply][0] != move)
        {
            killers[ply][1] = killers[ply][0];
            killers[ply][0] = move;
        }

        constexpr int MAX_HISTORY = 16384;
        auto update = [&](Move m, int bonus) {
            int &h = quiet[side][move_from(m)][move_to(m)];
            h += bonus - h * std::abs(bonus) / MAX_HISTORY;
        };
        const int bonus = std::min(depth * depth, 1600);
        update(move, bonus);
        for (int i = 0; i < count; ++i) update(tried[i], -bonus);
    }

    // Below every quiet history score and above underpromotions.
    constexpr int LOSING_CAPTURE = -50000;

    inline int capture_score(Move move, int gain)
    {
        // Each centipawn outweighs the entire MVV-LVA tie-break range.
        const int tieBreak = (move_captured(move) % 6) * 10 - (move_piece(move) % 6);
        return (gain >= 0 ? 900000 : LOSING_CAPTURE) + gain * 50 + tieBreak;
    }

    // Compare in ordering units so the identical MVV-LVA tie-break cancels.
    // Only for ordinary non-hash captures scored by the full search.
    inline bool below_see(Move move, int score, int threshold)
    {
        return score < capture_score(move, threshold);
    }

    // In quiescence, ordinary captures only encode the sign of the exchange.
    inline bool losing_capture(int score) { return score < 0; }

    inline int piece_type(int piece)
    {
        return piece >= B_P ? piece - B_P : piece;
    }

    template<bool Quiescent>
    inline int score_move(const Board &board, Move move, Move ttMove,
                          const History &history)
    {
        if (move == ttMove) return 2000000;

        const int flags = move_flags(move);
        const int captured = move_captured(move);

        if (flags & MF_PROMO)
        {
            // For promotions move_piece() is the promoted piece.
            const int promoType = piece_type(move_piece(move));
            if (promoType == 4)     // queen
            {
                return 1500000 + (captured != EMPTY ? piece_type(captured) : 0);
            }

            return -100000 + promoType;     // underpromotions go last
        }

        if (captured != EMPTY)
        {
            // Quiescence needs only the sign of the exchange.
            const int gain = Quiescent ? (SEE::see_ge(board, move, 0) ? 0 : -1)
                                       : SEE::see(board, move);
            return capture_score(move, gain);
        }

        if (!Quiescent && move == history.killers[board.ply][0]) return 800000;
        if (!Quiescent && move == history.killers[board.ply][1]) return 799000;

        return history.score(board.stm, move);
    }

    template<bool Quiescent = false>
    inline void score_moves(const Board &board, const MoveGen::MoveList &moves, int *scores,
                            const History &history, Move ttMove)
    {
        for (int i = 0; i < moves.count; ++i)
            scores[i] = score_move<Quiescent>(board, moves.moves[i], ttMove, history);
    }

    // Selection step: move the best remaining move to index start.
    inline void pick_move(MoveGen::MoveList &moves, int *scores, int start)
    {
        int best = start;
        for (int j = start + 1; j < moves.count; ++j)
            if (scores[j] > scores[best]) best = j;

        if (best != start)
        {
            std::swap(moves.moves[start], moves.moves[best]);
            std::swap(scores[start], scores[best]);
        }
    }
} // namespace Saherator::Ordering
