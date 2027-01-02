#pragma once
#include "eval.h"
#include <vector>
#include <atomic>
#include <cstddef>
#include <memory>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <xmmintrin.h>
#endif

// Caches search scores, bounds and best moves by position and halfmove clock.
// Uses search depth and entry age to decide which of two entries to replace.

namespace Saherator::TT
{
    // =========================================
    // TABLE SIZE AND ENTRIES
    // =========================================

    // default transposition table size in MB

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
        U64 key = 0;            // position and halfmove clock
        Move bestMove = 0;
        S16 score = 0;          // score relative to this node
        U8 flag : 2;            // holds a TTFlag
        U8 generation : 6;      // modulo 64
        S8 depth = -1;          // search depth, 0 = quiescence, 101 = tablebase

        TTEntry() : flag(TT_EXACT), generation(0) {}
    };

    static_assert(sizeof(TTEntry) == 16, "Unexpected TTEntry size");

    // =========================================
    // POSITION KEYS AND SCORE CONVERSION
    // =========================================

    // include the clock from halfmove 80 or sooner if the search can reach halfmove 99
    constexpr int CLOCK_KEY_START = FIFTY_MOVE_PLIES - 20;

    inline U64 key(const Board &board, int depth = 0)
    {
        if (board.halfmove < CLOCK_KEY_START && board.halfmove + depth < FIFTY_MOVE_PLIES - 1)
            return board.zobrist;

        return board.zobrist ^ (0x9e3779b97f4a7c15ULL * board.halfmove);
    }

    // the same position can be reached at a different ply
    // remove the distance already searched and add it back on probe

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

    // =========================================
    // TRANSPOSITION TABLE
    // =========================================

    class Table
    {
#if defined(__linux__) || defined(_WIN32)
        // request large pages before initializing the TT entries
        template<class T>
        struct TableAllocator
        {
            using value_type = T;
            TableAllocator() = default;
            template<class U> TableAllocator(const TableAllocator<U> &) noexcept {}

            T *allocate(std::size_t count);
            void deallocate(T *ptr, std::size_t) noexcept;
            bool operator==(const TableAllocator &) const noexcept { return true; }
            bool operator!=(const TableAllocator &) const noexcept { return false; }
        };

        std::vector<TTEntry, TableAllocator<TTEntry>> entries;
#else
        std::vector<TTEntry> entries;
#endif
        U8 generation = 0;

        int priority(const TTEntry &entry) const
        {
            // generation wraps every 64 searches, each generation ages the entry by 4 plies
            const int age = (generation + 64 - entry.generation) % 64;
            return entry.depth - 4 * age;
        }

        // a busy stripe => skip the probe or store instead of waiting
        // single-thread searches can skip locking altogether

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
            // clear the low bit so both entries share the same bucket index
            return static_cast<std::size_t>(key & (entries.size() - 1)) & ~std::size_t{1};
        }

    public:
        // advance once on the main worker before any helpers start
        void new_search() { generation = (generation + 1) % 64; }

        // call these only when all search threads are idle

        // returns the allocated size after rounding down to a power of two
        int resize(int hashSizeMB);
        void clear();
        void set_shared(bool shared);

        // prefetch without reading the entry or locking the stripe
        void prefetch(U64 key) const
        {
#if defined(__GNUC__) || defined(__clang__)
            __builtin_prefetch(&entries[bucket(key)], 0, 1);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
            _mm_prefetch(reinterpret_cast<const char *>(&entries[bucket(key)]), _MM_HINT_T2);
#else
            (void)key;
#endif
        }

        // predict the child bucket before make_move, special moves can miss
        void prefetch_child(const Board &board, Move move) const
        {
            const int piece = move_piece(move);
            const int to = move_to(move);
            const int captured = move_captured(move);
            U64 hint = board.zobrist ^ zobSide ^ zobPiece[piece][move_from(move)] ^ zobPiece[piece][to];
            if (captured != EMPTY) hint ^= zobPiece[captured][to];
            prefetch(hint);
        }

        // copy the hit so callers never hold a pointer into a replaceable bucket
        bool probe(U64 key, TTEntry &hit)
        {
            const auto index = bucket(key);
            Access access(stripes.get(), index);
            if (!access.acquired) return false;
            TTEntry *b = &entries[index];
            TTEntry *entry = b[0].key == key ? b : b + 1;
            if (entry->depth < 0 || entry->key != key) return false;
            if (entry->generation != generation) entry->generation = generation;
            hit = *entry;
            return true;
        }

        // score must already be converted with score_to_tt()
        void store(U64 key, int depth, int score, TTFlag flag, Move best)
        {
            const auto index = bucket(key);
            Access access(stripes.get(), index);
            if (!access.acquired) return;
            TTEntry *b = &entries[index];

            TTEntry *same = nullptr;
            if (b[0].depth >= 0 && b[0].key == key) same = &b[0];
            else if (b[1].depth >= 0 && b[1].key == key) same = &b[1];

            if (same)
            {
                same->generation = generation;

                // do not let a shallow result overwrite a deeper one
                if (depth < same->depth) return;

                // a new bound without a move can still use the old move for ordering
                const Move keep = same->bestMove;
                same->depth = depth;
                same->score = score;
                same->flag = flag;
                same->bestMove = best ? best : keep;
                return;
            }

            // fill empty slots first, then evict the less valuable entry
            const bool replaceFirst = b[0].depth < 0 ||
                                      (b[1].depth >= 0 && priority(b[0]) < priority(b[1]));
            TTEntry &slot = b[replaceFirst ? 0 : 1];
            slot.key = key;
            slot.depth = depth;
            slot.score = score;
            slot.flag = flag;
            slot.generation = generation;
            slot.bestMove = best;
        }
    };

} // namespace Saherator::TT
