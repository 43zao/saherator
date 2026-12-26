#pragma once
#include "movegen.h"
#include "see.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

// Selects moves in stages so an early cutoff can skip scoring the rest.
// Uses the hash move, SEE, killer moves, quiet history and continuation history.

namespace Saherator::Ordering
{
    // A continuation is indexed by the previous and current piece/destination.
    // Odd and even offsets use different piece colors for the preceding move.
    constexpr int PIECE_SQUARES = 12 * 64;
    inline int piece_square(Move move) { return move_piece(move) * 64 + move_to(move); }

    struct Continuations
    {
        S16 *one = nullptr;
        S16 *two = nullptr;
        S16 *four = nullptr;

        int score(Move move) const
        {
            const int i = piece_square(move);
            return (one ? one[i] : 0) + (two ? two[i] : 0) + (four ? four[i] / 2 : 0);
        }
    };

    struct History
    {
        Move killers[Board::MAX_PLY][2]{};
        int quiet[2][64][64]{};
        // Heap storage keeps the per-worker table off the search thread's stack.
        std::vector<S16> continuation = std::vector<S16>(PIECE_SQUARES * PIECE_SQUARES);

        Continuations context(const Board &board)
        {
            Continuations rows;
            const auto &stack = board.undo_stack;
            const int ply = board.ply;
            if (ply < 1 || !stack[ply - 1].move) return rows;
            rows.one = row(stack[ply - 1].move);
            if (ply < 2 || !stack[ply - 2].move) return rows;
            rows.two = row(stack[ply - 2].move);
            if (ply >= 4 && stack[ply - 3].move && stack[ply - 4].move)
                rows.four = row(stack[ply - 4].move);
            return rows;
        }

        void clear();
        void begin_search();
        void record_cutoff(Color side, int ply, Move move, int depth,
                           const Move *tried, int count, Continuations rows = {});

        int score(Color side, Move move, Continuations rows = {}) const
        {
            return quiet[side][move_from(move)][move_to(move)] + rows.score(move);
        }

    private:
        S16 *row(Move move) { return continuation.data() + piece_square(move) * PIECE_SQUARES; }
    };

    inline void History::record_cutoff(Color side, int ply, Move move, int depth,
                                       const Move *tried, int count, Continuations rows)
    {
        if (killers[ply][0] != move)
        {
            killers[ply][1] = killers[ply][0];
            killers[ply][0] = move;
        }

        auto update = [&](Move m, int bonus) {
            auto adjust = [bonus](auto &entry) {
                entry += bonus - entry * std::abs(bonus) / 16384;
            };
            adjust(quiet[side][move_from(m)][move_to(m)]);
            const int i = piece_square(m);
            if (rows.one) adjust(rows.one[i]);
            if (rows.two) adjust(rows.two[i]);
            if (rows.four) adjust(rows.four[i]);
        };
        const int bonus = std::min(depth * depth, 1600);
        update(move, bonus);
        for (int i = 0; i < count; ++i) update(tried[i], -bonus);
    }

    // Losing captures are kept in a separate stage from quiet moves.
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
    inline int tactical_score(const Board &board, Move move)
    {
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

        // Quiescence needs only the sign of the exchange.
        const int gain = Quiescent ? (SEE::see_ge(board, move, 0) ? 0 : -1)
                                   : SEE::see(board, move);
        return capture_score(move, gain);
    }

    // Each stage consumes a prefix of the remaining legal moves. A hash
    // cutoff needs no scoring, and a good capture cutoff needs no quiet scores.
    template<bool Quiescent = false>
    class MovePicker
    {
        enum class Stage { Hash, Captures, Killer1, Killer2, Quiets, Bad };
        Stage stage = Stage::Hash;
        const Board &board;
        MoveGen::MoveList &list;
        const History &history;
        Continuations rows;
        Move hash;
        int scores[MoveGen::MoveList::MAX_MOVES];
        int index = 0;
        int end = 0;
        int quietEnd;

        bool take(Move move, int score)
        {
            if (!move) return false;
            for (int i = index; i < quietEnd; ++i)
            {
                if (list.moves[i] != move) continue;
                std::swap(list.moves[index], list.moves[i]);
                scores[index++] = score;
                return true;
            }
            return false;
        }

        void partition_captures()
        {
            // Good tactical moves go left, quiets stay in the middle,
            // losing captures and underpromotions go right.
            end = index;
            int i = index;
            while (i < quietEnd)
            {
                const Move move = list.moves[i];
                if (move_captured(move) == EMPTY && !(move_flags(move) & MF_PROMO))
                {
                    ++i;
                    continue;
                }
                const int value = tactical_score<Quiescent>(board, move);
                if (value >= 0)
                {
                    std::swap(list.moves[i], list.moves[end]);
                    ++i;
                    scores[end++] = value;
                }
                else
                {
                    std::swap(list.moves[i], list.moves[--quietEnd]);
                    scores[quietEnd] = value;
                }
            }
        }

    public:
        MovePicker(const Board &board, MoveGen::MoveList &list, const History &history,
                   Move hash, Continuations rows = {})
            : board(board), list(list), history(history), rows(rows), hash(hash),
              quietEnd(list.count) {}

        int score() const { return scores[index - 1]; }

        Move next()
        {
            while (index < list.count)
            {
                if (index < end)
                {
                    int best = index;
                    for (int i = index + 1; i < end; ++i)
                        if (scores[i] > scores[best]) best = i;
                    std::swap(list.moves[index], list.moves[best]);
                    std::swap(scores[index], scores[best]);
                    return list.moves[index++];
                }

                switch (stage)
                {
                case Stage::Hash:
                    stage = Stage::Captures;
                    if (take(hash, 2000000)) return hash;
                    break;
                case Stage::Captures:
                    partition_captures();
                    stage = Quiescent ? Stage::Quiets : Stage::Killer1;
                    break;
                case Stage::Killer1:
                    stage = Stage::Killer2;
                    if (take(history.killers[board.ply][0], 800000)) return list.moves[index - 1];
                    break;
                case Stage::Killer2:
                    stage = Stage::Quiets;
                    if (take(history.killers[board.ply][1], 799000)) return list.moves[index - 1];
                    break;
                case Stage::Quiets:
                    for (int i = index; i < quietEnd; ++i)
                        scores[i] = history.score(board.stm, list.moves[i], rows);
                    end = quietEnd;
                    stage = Stage::Bad;
                    break;
                case Stage::Bad:
                    end = list.count;
                    break;
                }
            }
            return 0;
        }
    };
} // namespace Saherator::Ordering
