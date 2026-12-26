#pragma once

#include "search.h"
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// Manages the helper threads used by Lazy SMP.
// Each helper searches its own copy of the root position and shares
// the transposition table with the other workers.

namespace Saherator::Search
{
    constexpr int MAX_THREADS = 64;

    // The UCI search thread runs the main worker. Only helpers live here.
    class HelperPool
    {
    public:
        explicit HelperPool(TT::Table &table) : table(table) {}
        ~HelperPool();

        // UCI calls these only after joining the main search thread.
        void set_threads(int count);
        void clear_history();
        bool empty() const { return helpers.empty(); }

        // Only the main worker dispatches work and waits for completion.
        void start(const Board &board, const MoveGen::MoveList &moves, int depth);
        void finish();
        U64 nodes() const;

    private:
        struct Helper
        {
            Helper(TT::Table &table, SearchControl &control, int id)
                : worker(table, control, nullptr, id) {}
            SearchWorker worker;
            std::thread thread;
        };

        TT::Table &table;
        SearchControl control;
        std::vector<std::unique_ptr<Helper>> helpers;
        std::mutex mutex;
        std::condition_variable work, idle;
        bool exiting = false;
        U64 generation = 0;
        int pending = 0;

        // Immutable from dispatch until every helper has returned.
        Board position;
        MoveGen::MoveList rootMoves;
        int maxDepth = 0;

        void run(Helper &helper);
        void shutdown();
    };
} // namespace Saherator::Search
