#pragma once
#include "eval.h"
#include <vector>
#include <atomic>
#include <memory>

namespace Saherator::TT
{
    // Default transposition table size in MB.
    constexpr int DEFAULT_HASH_SIZE = 16;
    constexpr int MIN_HASH_SIZE = 4;
    constexpr int MAX_HASH_SIZE = 512;

    enum TTFlag : U8
    {
        TT_EXACT,               // score is exact
        TT_ALPHA,               // score is an upper bound (fail low)
        TT_BETA                 // score is a lower bound (fail high)
    };

    struct TTEntry              // 16 bytes
    {
        U64 key = 0;            // Zobrist key of the position
        Move bestMove = 0;
        S16 score = 0;          // Score relative to this node
        U8 flag = TT_EXACT;     // holds a TTFlag
        S8 depth = -1;          // search depth, 0 = quiescence, 100 = tablebase
    };

    static_assert(sizeof(TTEntry) == 16, "Unexpected TTEntry size");

    // Mate and tablebase scores are stored relative to the node, not the root.
    inline int score_to_tt(int score, int ply)
    {
        if (score >= Eval::TB_BOUND) return score + ply;
        if (score <= -Eval::TB_BOUND) return score - ply;
        return score;
    }

    inline int score_from_tt(int score, int ply)
    {
        if (score >= Eval::TB_BOUND) return score - ply;
        if (score <= -Eval::TB_BOUND) return score + ply;
        return score;
    }

    // Resize, clear and change sharing mode only between searches.
    class Table
    {
        std::vector<TTEntry> entries;

        // Protect both entries during replacement. Contention costs a miss
        // or a skipped store, never a wait. Single-thread searches bypass this.
        static constexpr std::size_t STRIPES = 1 << 16;
        struct Stripe { std::atomic_flag busy = ATOMIC_FLAG_INIT; };
        std::unique_ptr<Stripe[]> stripes;

        struct Access
        {
            Stripe *const stripe;
            const bool acquired;

            Access(Stripe *stripes, std::size_t index)
                : stripe(stripes ? &stripes[(index >> 1) & (STRIPES - 1)] : nullptr),
                  acquired(!stripe || !stripe->busy.test_and_set(std::memory_order_acquire)) {}
            Access(const Access &) = delete;
            ~Access()
            {
                if (stripe && acquired) stripe->busy.clear(std::memory_order_release);
            }
        };

        std::size_t bucket(U64 key) const
        {
            return static_cast<std::size_t>(key & (entries.size() - 1)) & ~std::size_t{1};
        }

    public:
        void resize(int hashSizeMB);
        void clear();
        void set_shared(bool shared);

        // Copy the hit so callers never hold a pointer into a replaceable bucket.
        bool probe(U64 key, TTEntry &hit) const
        {
            const auto index = bucket(key);
            Access access(stripes.get(), index);
            if (!access.acquired) return false;
            const TTEntry *b = &entries[index];
            if (b[0].key == key) hit = b[0];
            else if (b[1].key == key) hit = b[1];
            else return false;
            return true;
        }

        // Score must already be converted with score_to_tt().
        void store(U64 key, int depth, int score, TTFlag flag, Move best)
        {
            const auto index = bucket(key);
            Access access(stripes.get(), index);
            if (!access.acquired) return;
            TTEntry *b = &entries[index];

            TTEntry *same = nullptr;
            if (b[0].key == key) same = &b[0];
            else if (b[1].key == key) same = &b[1];

            if (same)
            {
                // Do not let a shallow result overwrite a deeper one.
                if (depth < same->depth) return;

                const Move keep = same->bestMove;
                same->depth = depth;
                same->score = score;
                same->flag = flag;
                same->bestMove = best ? best : keep;
                return;
            }

            TTEntry fresh;
            fresh.key = key;
            fresh.depth = depth;
            fresh.score = score;
            fresh.flag = flag;
            fresh.bestMove = best;

            if (depth >= b[0].depth)
            {
                b[1] = b[0];
                b[0] = fresh;
            }
            else
            {
                b[1] = fresh;
            }
        }
    };
} // namespace Saherator::TT
