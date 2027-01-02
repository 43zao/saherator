#pragma once
#include "board.h"
#include "search.h"
#include "search_pool.h"
#include "tt.h"
#include <iosfwd>
#include <mutex>
#include <string>
#include <thread>

// Implements the Universal Chess Interface protocol.
// The engine handles commands on the main thread and runs searches
// on a separate thread with an optional pool of helpers.

// Supported UCI commands and engine-specific commands
// uci
// isready
// setoption (ponder / threads / hash / ownbook / bookfile / syzygypath)
// ucinewgame
// position (startpos / fen ...) (moves ...)
// go (perft / depth / movetime / time control / movestogo / infinite / ponder)
// ponderhit
// stop
// quit
// test (correctness checks and benchmarks)
// d (print the board and FEN)

namespace Saherator::UCI
{
    class Engine
    {
    public:
        Engine();
        ~Engine();
        void loop();

    private:
        Board position;
        TT::Table table;
        Search::SearchControl control;
        Search::HelperPool pool;
        Search::SearchWorker worker;
        std::thread searchThread;
        std::mutex coutMutex;

        bool ponderEnabled = true;
        bool ownBook = true;
        std::string bookFile;
        std::string syzygyPath;

        void uci_print(const std::string &s);
        void print_search_info(const Search::SearchInfo &info);

        void search_worker(Board board, int depth);
        void perft_worker(Board board, int depth);
        void stop_search_thread();

        void handle_setoption(std::istringstream &iss);
        void handle_position(std::istringstream &iss);
        void handle_go(std::istringstream &iss);

        void set_check_option(const std::string &optionId, const std::string &value);
        void set_threads(const std::string &value);
        void set_hash(const std::string &value, bool hasValueToken);
        void set_path_option(const std::string &optionId, std::string value, bool hasValueToken);
    };

    // match the coordinates and promotion suffix against the legal moves
    Move parse_move(const Board &board, const std::string &str);

} // namespace Saherator::UCI
