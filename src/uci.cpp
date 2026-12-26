#include "uci.h"
#include "movegen.h"
#include "search.h"
#include "search_pool.h"
#include "timeman.h"
#include "attacks.h"
#include "eval.h"
#include "opening_book.h"
#include "tablebase.h"
#include "perft.h"
#include "tests.h"

#include <charconv>
#include <sstream>
#include <iostream>
#include <thread>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <cctype>
#include <filesystem>
#include <new>

namespace Saherator::UCI
{
#ifdef SAHERATOR_EMBED_OPENING_BOOK
    static const std::string DEFAULT_BOOK_FILE = "<embedded>";
#else
    static const std::string DEFAULT_BOOK_FILE = "opening-book/komodo.bin";
#endif
#ifdef SAHERATOR_ENABLE_SYZYGY
    static const std::string DEFAULT_SYZYGY_PATH = []
    {
        // resolve the default from the project source location
        const std::filesystem::path sourcePath(__FILE__);
        if (sourcePath.is_absolute())
        {
            return (sourcePath.parent_path().parent_path() /
                    "tablebases/syzygy-3-5").lexically_normal().string();
        }
        return std::string("tablebases/syzygy-3-5");
    }();
#else
    static const std::string DEFAULT_SYZYGY_PATH = "";
#endif
    static const std::string DEFAULT_SYZYGY_OPTION_VALUE =
        DEFAULT_SYZYGY_PATH.empty() ? "<empty>" : DEFAULT_SYZYGY_PATH;

    static std::thread searchThread;
    static std::mutex coutMutex;
    static bool ponderEnabled = true;
    static std::string bookFile = DEFAULT_BOOK_FILE;
    static bool ownBook = true;
    static std::string syzygyPath = DEFAULT_SYZYGY_PATH;

    // UCI output (thread-safe)
    static void uci_print(const std::string &s)
    {
        std::lock_guard<std::mutex> lock(coutMutex);
        std::cout << s << std::endl;
    }

    static std::string score_string(int score, int rootPly)
    {
        if (score >= Eval::MATE_BOUND)
        {
            const int plies = std::max(1, Eval::MATE_SCORE - score - rootPly);
            return "mate " + std::to_string((plies + 1) / 2);
        }

        if (score <= -Eval::MATE_BOUND)
        {
            const int plies = std::max(0, score + Eval::MATE_SCORE - rootPly);
            return "mate " + std::to_string(-(plies / 2));
        }

        return "cp " + std::to_string(score);
    }

    static void print_search_info(const Search::SearchInfo &info)
    {
        std::ostringstream os;
        os << "info depth " << info.depth
           << " score " << score_string(info.score, info.rootPly);
        if (info.depth > 0)
        {
            os << " time " << info.elapsedMs
               << " nodes " << info.nodes
               << " nps " << info.nodes * 1000 / static_cast<U64>(info.elapsedMs);
            if (info.pvLength) os << " pv";
            for (int i = 0; i < info.pvLength; ++i)
                os << ' ' << move_to_string(info.pv[i]);
        }
        uci_print(os.str());
    }

    static TT::Table table;
    static Search::SearchControl control;
    static Search::HelperPool pool(table);
    static Search::SearchWorker worker(table, control, print_search_info);

    U32 parse_move(Board &board, const std::string &str)
    {
        // uses movegen trick to parse
        MoveGen::MoveList list;
        Attacks::generate_legal_fast(board, list);

        for (int i = 0; i < list.count; i++)
        {
            U32 move = list.moves[i];

            if (move_to_string(move) == str)
                return move;
        }

        return 0;
    }

    // meant to be called in a separate thread
    // searches for the best move
    static void search_worker(Board board, int depth)
    {
        Search::SearchResult result = worker.find_best_move(board, depth, &pool);

        // Even a book hit or a completed depth limit must wait for permission.
        while (!control.stopped() && (control.is_pondering() || control.timer.infinite()))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

        std::string output;

        if (result.bestMove)
        {
            output = "bestmove " + move_to_string(result.bestMove);

            if (result.ponderMove)
            {
                output += " ponder " + move_to_string(result.ponderMove);
            }
        }
        else
        {
            output = "bestmove 0000";
        }

        uci_print(output);
    }

    // stops search safely
    static void stop_search_thread()
    {
        control.stop();
        if (searchThread.joinable()) searchThread.join();
    }

    static std::string trim(std::string value)
    {
        const std::size_t first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};

        const std::size_t last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    static std::string lowercase(std::string value)
    {
        for (char &ch : value) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return value;
    }

    static void handle_setoption(std::istringstream &iss)
    {
        std::string token;
        if (!(iss >> token) || lowercase(token) != "name") return;

        std::string optionName;
        std::string value;
        bool hasValue = false;

        while (iss >> token)
        {
            if (lowercase(token) == "value")
            {
                std::getline(iss, value);
                value = trim(value);
                hasValue = true;
                break;
            }

            if (!optionName.empty()) optionName += ' ';
            optionName += token;
        }

        const std::string optionId = lowercase(trim(optionName));

        if (optionId == "ponder")
        {
            const std::string setting = lowercase(value);
            if (!hasValue || (setting != "true" && setting != "false"))
            {
                uci_print("info string Ponder expects true or false");
                return;
            }

            stop_search_thread();
            ponderEnabled = setting == "true";
            uci_print("info string Ponder set to " + setting);
            return;
        }

        if (optionId == "threads")
        {
            int count = 0;
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, count);
            if (parsed.ec != std::errc{} || parsed.ptr != end || count < 1 || count > Search::MAX_THREADS)
            {
                uci_print("info string Threads expects an integer between 1 and " +
                          std::to_string(Search::MAX_THREADS));
                return;
            }

            stop_search_thread();
            try
            {
                pool.set_threads(count);
                uci_print("info string Threads set to " + std::to_string(count));
            }
            catch (const std::exception &)
            {
                uci_print("info string failed to create helpers, using 1 thread");
            }
            return;
        }

        if (optionId == "hash")
        {
            if (!hasValue)
            {
                uci_print("info string Hash expects a value between 4 and 512 MB");
                return;
            }

            int hashSize;
            try
            {
                size_t parsedChars = 0;
                hashSize = std::stoi(value, &parsedChars);

                if (parsedChars != value.size())
                {
                    uci_print("info string Hash expects an integer value");
                    return;
                }
            }
            catch (...)
            {
                uci_print("info string Hash expects an integer value");
                return;
            }

            if (hashSize < TT::MIN_HASH_SIZE || hashSize > TT::MAX_HASH_SIZE)
            {
                uci_print("info string Hash must be between 4 and 512 MB");
                return;
            }

            stop_search_thread();

            try
            {
                table.resize(hashSize);
                uci_print("info string Hash set to " + std::to_string(hashSize) + " MB");
            }
            catch (const std::bad_alloc &)
            {
                uci_print("info string failed to allocate Hash; previous size retained");
            }

            return;
        }

        if (optionId == "ownbook")
        {
            const std::string setting = lowercase(value);
            if (!hasValue || (setting != "true" && setting != "false"))
            {
                uci_print("info string OwnBook expects true or false");
                return;
            }

            stop_search_thread();
            ownBook = setting == "true";
            OpeningBook::set_enabled(ownBook);
            return;
        }

        if (optionId == "bookfile")
        {
            if (!hasValue)
            {
                uci_print("info string BookFile expects a path or <empty>");
                return;
            }

            if (value == "<empty>") value.clear();
            else if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            {
                value = value.substr(1, value.size() - 2);
            }

            stop_search_thread();
            bookFile = value;
            if (OpeningBook::initialize(bookFile))
            {
                uci_print("info string loaded opening book: " + bookFile);
            }
            else
            {
                uci_print(bookFile.empty()
                    ? "info string BookFile is empty; opening book is unavailable"
                    : "info string could not load opening book: " + bookFile);
            }
        }

        if (optionId == "syzygypath")
        {
            if (!hasValue)
            {
                uci_print("info string SyzygyPath expects a path or <empty>");
                return;
            }

            if (value == "<empty>") value.clear();
            else if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
                value = value.substr(1, value.size() - 2);

            stop_search_thread();
            syzygyPath = value;
            if (Tablebase::initialize(syzygyPath))
                uci_print("info string loaded Syzygy tablebases up to " + std::to_string(Tablebase::largest()) + " pieces");
            else
                uci_print(syzygyPath.empty()
                    ? "info string Syzygy tablebases disabled"
                    : "info string no Syzygy tablebases found at: " + syzygyPath);
            return;
        }
    }

    //--------------------------------------------------
    // POSITION
    //--------------------------------------------------

    static void handle_position(Board &board, std::istringstream &iss)
    {
        std::string token;
        iss >> token;

        if (token == "startpos")
        {
            board.init_from_fen(STARTFEN);
        }
        else if (token == "fen")
        {
            std::string fen;
            std::string part;

            for (int i = 0; i < 6 && iss >> part; i++)
            {
                if (part == "moves") break;

                if (!fen.empty()) fen += " ";

                fen += part;
            }

            board.init_from_fen(fen.c_str());
        }

        while (iss >> token)
        {
            if (token == "moves") continue;

            U32 move = parse_move(board, token);

            if (move)
                board.make_move(move);
            else
                std::cerr << "Illegal move: " << token << "\n";
        }
    }

    //--------------------------------------------------
    // GO
    //--------------------------------------------------

    static void handle_go(Board &board, std::istringstream &iss)
    {
        TimeMan::TimeControl tc;

        int depth = Search::MAX_SEARCH_DEPTH;
        int perftDepth = -1;
        bool ponder = false, depthGiven = false;

        std::string token;

        while (iss >> token)
        {
            if (token == "perft")
            {
                if (!(iss >> perftDepth) || perftDepth < 1)
                {
                    uci_print("info string invalid perft depth");
                    return;
                }
            }
            else if (token == "depth")
            {
                iss >> depth;
                depthGiven = true;
            }
            else if (token == "movetime")
            {
                iss >> tc.movetime;
            }
            else if (token == "wtime")
            {
                iss >> tc.wtime;
            }
            else if (token == "btime")
            {
                iss >> tc.btime;
            }
            else if (token == "winc")
            {
                iss >> tc.winc;
            }
            else if (token == "binc")
            {
                iss >> tc.binc;
            }
            else if (token == "movestogo")
            {
                iss >> tc.movestogo;
            }
            else if (token == "infinite")
            {
                tc.infinite = true;
            }
            else if (token == "ponder")
            {
                ponder = ponderEnabled;
            }
        }

        if (!depthGiven && tc.movetime <= 0 && tc.wtime <= 0 && tc.btime <= 0) {
            tc.infinite = true;
        }

        // Stop old search cleanly
        stop_search_thread();

        // Perft execution
        if (perftDepth >= 0)
        {
            control.prepare({}, false);
            searchThread = std::thread([board, perftDepth]() mutable {
                uci_print(Perft::perft_divide(board, perftDepth, control.stopRequested, uci_print));
            });
            return;
        }

        control.prepare(tc, ponder);

        // Launch search thread
        searchThread = std::thread(search_worker, board, depth);
    }


    //--------------------------------------------------
    // MAIN LOOP
    //--------------------------------------------------

    void loop()
    {
        // IMPORTANT: initializes all data structures
        MoveGen::init_movegen();
        Attacks::init_between_tables();
        table.resize(TT::DEFAULT_HASH_SIZE);
        Eval::init_eval();
        OpeningBook::initialize(bookFile);
        OpeningBook::set_enabled(ownBook);
        Tablebase::initialize(syzygyPath);

        Board board;
        board.init_from_fen(STARTFEN);

        std::string line;

        while (std::getline(std::cin, line))
        {
            std::istringstream iss(line);

            std::string command;
            iss >> command;

            //--------------------------------------------------
            // UCI INIT
            //--------------------------------------------------

            if (command == "uci")
            {
                uci_print("id name Saherator " SAHERATOR_VERSION);
                uci_print("id author 43zao");
                uci_print("option name Ponder type check default true");
                uci_print("option name Hash type spin default " + std::to_string(TT::DEFAULT_HASH_SIZE) +
                    " min " + std::to_string(TT::MIN_HASH_SIZE) + " max " + std::to_string(TT::MAX_HASH_SIZE));
                uci_print("option name Threads type spin default 1 min 1 max " +
                          std::to_string(Search::MAX_THREADS));
                uci_print("option name OwnBook type check default true");
                uci_print("option name BookFile type string default " + DEFAULT_BOOK_FILE);
                uci_print("option name SyzygyPath type string default " + DEFAULT_SYZYGY_OPTION_VALUE);
                uci_print("uciok");
            }

            //--------------------------------------------------
            // OPTIONS
            //--------------------------------------------------

            else if (command == "setoption")
            {
                handle_setoption(iss);
            }

            //--------------------------------------------------
            // READY
            //--------------------------------------------------

            else if (command == "isready")
            {
                uci_print("readyok");
            }

            //--------------------------------------------------
            // NEW GAME
            //--------------------------------------------------

            else if (command == "ucinewgame")
            {
                stop_search_thread();
                board.init_from_fen(STARTFEN);
                worker.new_game();
                pool.clear_history();
            }

            //--------------------------------------------------
            // POSITION
            //--------------------------------------------------

            else if (command == "position")
            {
                handle_position(board, iss);
            }

            //--------------------------------------------------
            // GO
            //--------------------------------------------------

            else if (command == "go")
            {
                handle_go(board, iss);
            }

            //--------------------------------------------------
            // STOP
            //--------------------------------------------------

            else if (command == "stop")
            {
                stop_search_thread();
            }

            //--------------------------------------------------
            // PONDERHIT
            //--------------------------------------------------

            else if (command == "ponderhit")
            {
                control.ponderhit();
            }

            //--------------------------------------------------
            // QUIT
            //--------------------------------------------------

            else if (command == "quit")
            {
                break;
            }

            //--------------------------------------------------
            // DEBUG
            //--------------------------------------------------

            else if (command == "test")
            {
                stop_search_thread();
                Tests::run(ownBook);
            }
            else if (command == "d")
            {
                std::lock_guard<std::mutex> lock(coutMutex);
                board.print_board();
                std::cout << "\nFEN: " << board.to_fen() << std::endl;
            }
        }
        stop_search_thread(); // Both quit and end of input.
    }

} // namespace Saherator::UCI
