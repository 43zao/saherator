#include "search_pool.h"
#include <algorithm>
#include <functional>

namespace Saherator::Search
{
    // =========================================
    // POOL SHUTDOWN
    // =========================================

    void HelperPool::shutdown()
    {
        control.stop();
        {
            std::lock_guard<std::mutex> lock(mutex);
            exiting = true;
        }
        work.notify_all();
        for (auto &helper : helpers)
        {
            if (helper->thread.joinable()) helper->thread.join();
        }
        helpers.clear();
        generation = 0;
        exiting = false;
    }

    HelperPool::~HelperPool()
    {
        shutdown();
    }

    // =========================================
    // HELPER THREADS
    // =========================================

    void HelperPool::run(Helper &helper)
    {
        U64 seen = 0;
        std::unique_lock<std::mutex> lock(mutex);
        for (;;)
        {
            // a helper can miss the wakeup if the search starts before it waits
            work.wait(lock, [&] { return exiting || generation != seen; });
            if (exiting) return;
            seen = generation;
            lock.unlock();

            auto &worker = helper.worker;
            Board board = position;
            worker.reset_root(board);
            worker.state.history.begin_search();
            worker.iterative_deepening(board, rootMoves, maxDepth, nullptr);
            worker.publishedNodes.store(worker.state.nodes, std::memory_order_relaxed);

            lock.lock();
            // the last helper wakes the main thread
            if (--pending == 0) idle.notify_one();
        }
    }

    void HelperPool::set_threads(int count)
    {
        if (count == static_cast<int>(helpers.size()) + 1) return;
        shutdown();
        try
        {
            table.set_shared(count > 1);
            for (int id = 1; id < count; ++id)
            {
                helpers.push_back(std::make_unique<Helper>(table, control, id));
                Helper &helper = *helpers.back();
                helper.thread = std::thread(&HelperPool::run, this, std::ref(helper));
            }
        }
        catch (...)
        {
            // stop any helpers already started if thread creation fails
            shutdown();
            table.set_shared(false);
            throw;
        }
    }

    void HelperPool::clear_history()
    {
        for (auto &helper : helpers) helper->worker.state.clear_history();
    }

    // =========================================
    // SEARCH DISPATCH AND COMPLETION
    // =========================================

    void HelperPool::start(const Board &board, const MoveGen::MoveList &moves, int depth)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            position = board;
            rootMoves.count = moves.count;
            std::copy_n(moves.moves, moves.count, rootMoves.moves);
            maxDepth = depth;
            control.prepare({}, false);
            for (auto &helper : helpers)
            {
                helper->worker.publishedNodes.store(0, std::memory_order_relaxed);
            }
            pending = static_cast<int>(helpers.size());
            ++generation;
        }
        work.notify_all();
    }

    void HelperPool::finish()
    {
        // wait for all helpers before reusing the root position and move list
        control.stop();
        std::unique_lock<std::mutex> lock(mutex);
        idle.wait(lock, [this] { return pending == 0; });
    }

    U64 HelperPool::nodes() const
    {
        U64 total = 0;
        for (const auto &helper : helpers)
        {
            total += helper->worker.publishedNodes.load(std::memory_order_relaxed);
        }
        return total;
    }

} // namespace Saherator::Search
