#pragma once
#include "movegen.h"
#include "see.h"
#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

// Selects moves in stages so an early cutoff can skip scoring the rest.
// Uses the hash move, SEE, killer moves, quiet, continuation and capture history.

namespace Saherator::Ordering
{
    // move ordering scores

    constexpr int HASH_MOVE_SCORE = 2000000;
    constexpr int PROMOTION_SCORE = 1500000;
    constexpr int GOOD_CAPTURE_SCORE = 900000;
    constexpr int FIRST_KILLER_SCORE = 800000;
    constexpr int SECOND_KILLER_SCORE = 799000;
    constexpr int LOSING_CAPTURE_SCORE = -50000;
    constexpr int UNDERPROMOTION_SCORE = -100000;

    // capture and history weights

    constexpr int SEE_WEIGHT = 50;
    constexpr int VICTIM_WEIGHT = 10;
    constexpr int CAPTURE_HISTORY_DIVISOR = 8;
    constexpr int HISTORY_LIMIT = 16384;
    constexpr int HISTORY_MAX_BONUS = 1600;

    // continuation history indexed by previous and current piece/destination
    // odd and even offsets reference moves by opposite colors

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
        S16 capture[12][64][6]{};   // moving piece, destination, captured piece type

        // heap storage keeps the per-worker table off the search thread's stack
        std::vector<S16> continuation = std::vector<S16>(PIECE_SQUARES * PIECE_SQUARES);

        Continuations context(const Board &board)
        {
            Continuations rows;
            const auto &stack = board.undoStack;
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

        void record_capture_cutoff(Move move, int depth, const Move *tried, int count);

        // only for captures without promotion
        int capture_score(Move move) const
        {
            return capture[move_piece(move)][move_to(move)][move_captured(move) % 6];
        }

        int score(Color side, Move move, Continuations rows = {}) const
        {
            return quiet[side][move_from(move)][move_to(move)] + rows.score(move);
        }

    private:
        S16 *row(Move move) { return continuation.data() + piece_square(move) * PIECE_SQUARES; }
    };

    template<typename T>
    inline void update_history(T &entry, int bonus)
    {
        entry += bonus - entry * std::abs(bonus) / HISTORY_LIMIT;
    }

    inline void History::record_cutoff(Color side, int ply, Move move, int depth,
                                       const Move *tried, int count, Continuations rows)
    {
        if (killers[ply][0] != move)
        {
            killers[ply][1] = killers[ply][0];
            killers[ply][0] = move;
        }

        auto update = [&](Move m, int bonus)
        {
            update_history(quiet[side][move_from(m)][move_to(m)], bonus);
            const int i = piece_square(m);
            if (rows.one) update_history(rows.one[i], bonus);
            if (rows.two) update_history(rows.two[i], bonus);
            if (rows.four) update_history(rows.four[i], bonus);
        };
        const int bonus = std::min(depth * depth, HISTORY_MAX_BONUS);
        update(move, bonus);
        for (int i = 0; i < count; ++i) update(tried[i], -bonus);
    }

    inline void History::record_capture_cutoff(Move move, int depth, const Move *tried, int count)
    {
        auto update = [&](Move m, int bonus)
        {
            update_history(capture[move_piece(m)][move_to(m)][move_captured(m) % 6], bonus);
        };

        const int bonus = std::min(depth * depth, HISTORY_MAX_BONUS);
        update(move, bonus);
        for (int i = 0; i < count; ++i) update(tried[i], -bonus);
    }

    inline int capture_score(Move move, int gain)
    {
        // each centipawn outweighs the entire MVV-LVA tie-break range
        const int tieBreak = (move_captured(move) % 6) * VICTIM_WEIGHT - (move_piece(move) % 6);
        const int base = gain >= 0 ? GOOD_CAPTURE_SCORE : LOSING_CAPTURE_SCORE;
        return base + gain * SEE_WEIGHT + tieBreak;
    }

    // compare in ordering units so the identical MVV-LVA tie-break cancels;
    // only for ordinary non-hash captures scored by the full search
    inline bool below_see(Move move, int score, int threshold)
    {
        return score < capture_score(move, threshold);
    }

    // in quiescence, ordinary captures only encode the sign of the exchange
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
            // for promotions, move_piece() is the promoted piece
            const int promoType = piece_type(move_piece(move));
            if (promoType == W_Q)
            {
                return PROMOTION_SCORE + (captured != EMPTY ? piece_type(captured) : 0);
            }

            return UNDERPROMOTION_SCORE + promoType;     // underpromotions go last
        }

        // quiescence needs only the sign of the exchange
        const int gain = Quiescent ? (SEE::see_ge(board, move, 0) ? 0 : -1)
                                   : SEE::see(board, move);
        return capture_score(move, gain);
    }

    // each stage consumes a prefix of the remaining legal moves;
    // a hash cutoff needs no scoring, a good capture cutoff needs no quiet scores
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
        // keep the original score for SEE pruning
        // history can change while searching earlier moves
        struct MoveScore
        {
            int order;
            int raw;
        };

        MoveScore scores[MoveGen::MoveList::MAX_MOVES];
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
                scores[index++] = {score, score};
                return true;
            }
            return false;
        }

        void partition_captures()
        {
            // good tactical moves go left, quiets stay in the middle;
            // losing captures and underpromotions go right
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
                const int bonus = (move_flags(move) & MF_PROMO) ? 0 :
                                  history.capture_score(move) / CAPTURE_HISTORY_DIVISOR;
                const MoveScore score{value + bonus, value};

                if (value >= 0)
                {
                    std::swap(list.moves[i], list.moves[end]);
                    ++i;
                    scores[end++] = score;
                }
                else
                {
                    std::swap(list.moves[i], list.moves[--quietEnd]);
                    scores[quietEnd] = score;
                }
            }
        }

    public:
        MovePicker(const Board &position, MoveGen::MoveList &moves, const History &moveHistory,
                   Move hashMove, Continuations context = {})
            : board(position), list(moves), history(moveHistory), rows(context), hash(hashMove),
              quietEnd(moves.count) {}

        int score() const { return scores[index - 1].raw; }

        Move next()
        {
            while (index < list.count)
            {
                if (index < end)
                {
                    int best = index;
                    for (int i = index + 1; i < end; ++i)
                        if (scores[i].order > scores[best].order) best = i;
                    std::swap(list.moves[index], list.moves[best]);
                    std::swap(scores[index], scores[best]);
                    return list.moves[index++];
                }

                switch (stage)
                {
                case Stage::Hash:
                    stage = Stage::Captures;
                    if (take(hash, HASH_MOVE_SCORE)) return hash;
                    break;
                case Stage::Captures:
                    partition_captures();
                    stage = Quiescent ? Stage::Quiets : Stage::Killer1;
                    break;
                case Stage::Killer1:
                    stage = Stage::Killer2;
                    if (take(history.killers[board.ply][0], FIRST_KILLER_SCORE)) return list.moves[index - 1];
                    break;
                case Stage::Killer2:
                    stage = Stage::Quiets;
                    if (take(history.killers[board.ply][1], SECOND_KILLER_SCORE)) return list.moves[index - 1];
                    break;
                case Stage::Quiets:
                    for (int i = index; i < quietEnd; ++i)
                    {
                        const int value = history.score(board.stm, list.moves[i], rows);
                        scores[i] = {value, value};
                    }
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
