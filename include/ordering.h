#pragma once
#include "attacks.h"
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
    // =========================================
    // MOVE ORDERING SCORES
    // =========================================

    constexpr int HASH_MOVE_SCORE = 2000000;
    constexpr int PROMOTION_SCORE = 1500000;
    constexpr int GOOD_CAPTURE_SCORE = 900000;
    constexpr int FIRST_KILLER_SCORE = 800000;
    constexpr int SECOND_KILLER_SCORE = 799000;
    constexpr int LOSING_CAPTURE_SCORE = -50000;
    // even losing a queen to a promoting pawn should score above an underpromotion
    constexpr int UNDERPROMOTION_SCORE = -150000;

    // capture and history weights

    constexpr int SEE_WEIGHT = 50;
    constexpr int VICTIM_WEIGHT = 10;
    constexpr int CAPTURE_HISTORY_DIVISOR = 8;
    constexpr int HISTORY_LIMIT = 16384;
    constexpr int QUIET_HISTORY_SCALE = 24;
    constexpr int HISTORY_MAX_BONUS = 1600;

    // =========================================
    // HISTORY TABLES
    // =========================================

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

    private:
        S16 *row(Move move) { return continuation.data() + piece_square(move) * PIECE_SQUARES; }

    public:
        Continuations context(const Board &board)
        {
            Continuations rows;
            const auto &stack = board.undoStack;
            const int ply = board.ply;
            if (ply < 1 || !stack[ply - 1].move) return rows;
            rows.one = row(stack[ply - 1].move);
            if (ply < 2 || !stack[ply - 2].move) return rows;
            rows.two = row(stack[ply - 2].move);

            // don't cross a null move on the way back to the fourth ply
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
    };

    // =========================================
    // HISTORY UPDATES
    // =========================================

    template<typename T>
    inline void update_history(T &entry, int bonus)
    {
        // repeated bonuses taper off as the entry approaches the limit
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
        const int bonus = std::min(QUIET_HISTORY_SCALE * depth * depth, HISTORY_MAX_BONUS);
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

    // =========================================
    // TACTICAL MOVE SCORING
    // =========================================

    inline int capture_score(Move move, int gain)
    {
        // each centipawn outweighs the entire MVV-LVA tie-break range
        const int tieBreak = (move_captured(move) % 6) * VICTIM_WEIGHT - (move_piece(move) % 6);
        const int base = gain >= 0 ? GOOD_CAPTURE_SCORE : LOSING_CAPTURE_SCORE;
        return base + gain * SEE_WEIGHT + tieBreak;
    }

    // an ordinary capture gains at most the value of the victim
    inline int capture_upper_bound(Move move)
    {
        return capture_score(move, SEE::value[move_captured(move) % 6]);
    }

    // compare in ordering units so the MVV-LVA tie-break cancels out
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

    // =========================================
    // STAGED MOVE GENERATION
    // =========================================

    // regular search generates moves on demand, root and quiescence supply a list
    // restore the same position before requesting the next move
    struct StagedMoves
    {
        Attacks::GenState state;
        MoveGen::MoveList list;
        Move killers[2];
        int badStart;
        int badEnd;
        bool generated = false;

        // a failed ProbCut leaves the tactical list intact for regular search
        const MoveGen::MoveList &tactical(const Board &board)
        {
            if (!generated)
            {
                Attacks::generate_tactical(board, state, list);
                generated = true;
            }
            return list;
        }
    };

    // =========================================
    // MOVE PICKER
    // =========================================

    template<bool Quiescent = false>
    class MovePicker
    {
        enum class Stage { Hash, Captures, Killer1, Killer2, Quiets, Bad, Done };
        // next stage to initialize once the current range is exhausted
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
        StagedMoves *pending = nullptr;
        int lastScore = 0;
        bool checksOnly = false;

        bool take(Move move)
        {
            if (!move) return false;
            for (int i = index; i < quietEnd; ++i)
            {
                if (list.moves[i] != move) continue;
                std::swap(list.moves[index], list.moves[i]);
                ++index;
                return true;
            }
            return false;
        }

        Move killer(int slot, int value)
        {
            const Move move = history.killers[board.ply][slot];
            if (!move || move == hash) return 0;
            if (pending)
            {
                if (slot == 1 && move == pending->killers[0]) return 0;
                if (move_flags(move) & (MF_CAPTURE | MF_PROMO)) return 0;
                if (!Attacks::is_legal(board, move)) return 0;
                pending->killers[slot] = move;
            }
            else if (!take(move)) return 0;

            lastScore = value;
            return move;
        }

        void generate_quiets()
        {
            // keep losing captures in place and append quiets after them
            pending->badStart = quietEnd;
            pending->badEnd = list.count;
            index = list.count;
            if (checksOnly) Attacks::append_quiet_checks(board, pending->state, list);
            else Attacks::append_quiets(board, pending->state, list);
            quietEnd = list.count;

            // skip quiet moves already searched as hash or killer moves
            if (hash && !(move_flags(hash) & (MF_CAPTURE | MF_PROMO)))
                take(hash);
            take(pending->killers[0]);
            take(pending->killers[1]);
        }

        void score_quiets()
        {
            for (int i = index; i < end; ++i)
            {
                const int value = history.score(board.stm, list.moves[i], rows);
                scores[i] = {value, value};
            }
        }

        void partition_captures()
        {
            // good tactical moves go left, quiets stay in the middle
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
                const int bonus = (move_flags(move) & MF_PROMO) ? 0 :
                                  history.capture_score(move) / CAPTURE_HISTORY_DIVISOR;

                // a zero raw score marks an ordinary capture awaiting SEE
                if (pending && !(move_flags(move) & MF_PROMO))
                {
                    const int upper = capture_upper_bound(move);
                    scores[end++] = {upper + bonus, 0};
                    ++i;
                    continue;
                }

                const int value = tactical_score<Quiescent>(board, move);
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

        MovePicker(const Board &position, StagedMoves &moves, const History &moveHistory,
                   Move hashMove, Continuations context = {})
            : MovePicker(position, moves.list, moveHistory, hashMove, context)
        {
            static_assert(!Quiescent);
            pending = &moves;
            pending->generated = false;
            pending->killers[0] = pending->killers[1] = 0;
            list.clear();
        }

        int score() const { return lastScore; }

        // once every remaining non-checking quiet would be pruned
        void skip_nonchecking_quiets()
        {
            if (checksOnly || !pending || stage == Stage::Done) return;
            checksOnly = true;

            // LMP can trigger halfway through the quiet stage
            if (stage == Stage::Bad && index < end)
            {
                end = index + Attacks::retain_quiet_checks(board, list.moves + index, end - index);
                score_quiets();
            }
        }

        Move next()
        {
            while (true)
            {
                if (index < end)
                {
                    int best = index;
                    for (int i = index + 1; i < end; ++i)
                        if (scores[i].order > scores[best].order) best = i;

                    // resolve only the highest remaining bound and defer losing captures
                    if (pending && stage == Stage::Killer1 && !scores[best].raw)
                    {
                        const Move move = list.moves[best];
                        const int value = tactical_score<false>(board, move);
                        const int upper = capture_upper_bound(move);
                        scores[best].order += value - upper;
                        scores[best].raw = value;
                        if (value < 0)
                        {
                            --end;
                            quietEnd = end;
                            std::swap(list.moves[best], list.moves[end]);
                            std::swap(scores[best], scores[end]);
                            continue;
                        }
                        // after SEE another capture may score higher
                        if (value < upper && index + 1 < end) continue;
                    }

                    std::swap(list.moves[index], list.moves[best]);
                    std::swap(scores[index], scores[best]);
                    lastScore = scores[index].raw;
                    return list.moves[index++];
                }

                switch (stage)
                {
                case Stage::Hash:
                    stage = Stage::Captures;
                    if (hash && (pending ? Attacks::is_legal(board, hash) : take(hash)))
                    {
                        lastScore = HASH_MOVE_SCORE;
                        return hash;
                    }
                    break;
                case Stage::Captures:
                    if (pending)
                    {
                        pending->tactical(board);
                        quietEnd = list.count;
                        if (hash && (move_flags(hash) & (MF_CAPTURE | MF_PROMO)))
                            take(hash);
                    }
                    partition_captures();
                    stage = Quiescent ? Stage::Quiets : Stage::Killer1;
                    break;
                case Stage::Killer1:
                    stage = Stage::Killer2;
                    if (checksOnly) break;
                    if (const Move move = killer(0, FIRST_KILLER_SCORE)) return move;
                    break;
                case Stage::Killer2:
                    stage = Stage::Quiets;
                    if (checksOnly) break;
                    if (const Move move = killer(1, SECOND_KILLER_SCORE)) return move;
                    break;
                case Stage::Quiets:
                    if (pending) generate_quiets();
                    end = quietEnd;
                    score_quiets();
                    stage = Stage::Bad;
                    break;
                case Stage::Bad:
                    if (pending)
                    {
                        index = pending->badStart;
                        end = pending->badEnd;
                    }
                    else end = list.count;
                    stage = Stage::Done;
                    break;
                case Stage::Done:
                    return 0;
                }
            }
        }
    };

} // namespace Saherator::Ordering
