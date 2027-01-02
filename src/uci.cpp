#include "uci.h"
#include "movegen.h"
#include "search.h"
#include "timeman.h"
#include "attacks.h"
#include "eval.h"
#include "opening_book.h"
#include "tablebase.h"
#include "perft.h"
#include "tests.h"

#include <sstream>
#include <iostream>
#include <thread>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <cctype>
#include <filesystem>
#include <new>
#include <exception>
#include <limits>
#include <cstddef>

namespace Saherator::UCI
{
    // =========================================
    // DEFAULT OPTIONS
    // =========================================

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

    // =========================================
    // UCI OUTPUT
    // =========================================

    void Engine::uci_print(const std::string &s)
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

    void Engine::print_search_info(const Search::SearchInfo &info)
    {
        std::ostringstream os;
        os << "info depth " << info.depth
           << " score " << score_string(info.score, info.rootPly);
        if (info.lowerBound) os << " lowerbound";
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

    // =========================================
    // MOVE PARSING
    // =========================================

    Move parse_move(const Board &board, const std::string &str)
    {
        if (str.size() != 4 && str.size() != 5) return 0;
        const auto square = [](char file, char rank)
        {
            if (file < 'a' || file > 'h' || rank < '1' || rank > '8') return -1;
            return (rank - '1') * 8 + (file - 'a');
        };
        const int from = square(str[0], str[1]);
        const int to = square(str[2], str[3]);
        if (from < 0 || to < 0) return 0;

        MoveGen::MoveList list;
        Attacks::generate_legal_fast(board, list);

        for (int i = 0; i < list.count; i++)
        {
            const Move move = list.moves[i];

            if (move_from(move) != from || move_to(move) != to) continue;
            if (move_flags(move) & MF_PROMO)
            {
                if (move_to_string(move) == str) return move;
            }
            else if (str.size() == 4) return move;
        }

        return 0;
    }

    // =========================================
    // SEARCH AND PERFT WORKERS
    // =========================================

    void Engine::search_worker(Board board, int depth)
    {
        const Search::SearchResult result = worker.find_best_move(board, depth, &pool);

        // delay bestmove during ponder or infinite search, even on a book hit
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

    void Engine::perft_worker(Board board, int depth)
    {
        auto print = [this](const std::string &line) { uci_print(line); };
        uci_print(Perft::perft_divide(board, depth, control.stopRequested, print));
    }

    // stop and join the active search thread
    void Engine::stop_search_thread()
    {
        control.stop();
        if (searchThread.joinable()) searchThread.join();
    }

    // =========================================
    // STRING HELPERS
    // =========================================

    static std::string trim(std::string value)
    {
        const std::size_t first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};

        const std::size_t last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    static std::string lowercase(std::string value)
    {
        for (char &ch : value)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return value;
    }

    // =========================================
    // OPTION HANDLERS
    // =========================================

    void Engine::set_check_option(const std::string &optionId, const std::string &value)
    {
        const std::string setting = lowercase(value);
        if (setting != "true" && setting != "false")
        {
            const std::string name = optionId == "ponder" ? "Ponder" : "OwnBook";
            uci_print("info string " + name + " expects true or false");
            return;
        }

        stop_search_thread();
        if (optionId == "ponder")
        {
            ponderEnabled = setting == "true";
            uci_print("info string Ponder set to " + setting);
        }
        else
        {
            ownBook = setting == "true";
            OpeningBook::set_enabled(ownBook);
        }
    }

    void Engine::set_threads(const std::string &value)
    {
        int count = 0;
        if (!parse_integer(value, count) || count < 1 || count > Search::MAX_THREADS)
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
    }

    void Engine::set_hash(const std::string &value, bool hasValueToken)
    {
        const std::string range = std::to_string(TT::MIN_HASH_SIZE) + " and " +
                                  std::to_string(TT::MAX_HASH_SIZE) + " MB";
        if (!hasValueToken)
        {
            uci_print("info string Hash expects a value between " + range);
            return;
        }

        int hashSize;
        if (!parse_integer(value, hashSize))
        {
            uci_print("info string Hash expects an integer value");
            return;
        }

        if (hashSize < TT::MIN_HASH_SIZE || hashSize > TT::MAX_HASH_SIZE)
        {
            uci_print("info string Hash must be between " + range);
            return;
        }

        stop_search_thread();

        try
        {
            const int allocated = table.resize(hashSize);
            uci_print("info string Hash set to " + std::to_string(allocated) + " MB");
        }
        catch (const std::bad_alloc &)
        {
            uci_print("info string failed to allocate Hash; previous size retained");
        }
    }

    void Engine::set_path_option(const std::string &optionId, std::string value, bool hasValueToken)
    {
        if (!hasValueToken)
        {
            const std::string name = optionId == "bookfile" ? "BookFile" : "SyzygyPath";
            uci_print("info string " + name + " expects a path or <empty>");
            return;
        }

        if (value == "<empty>") value.clear();
        else if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);

        stop_search_thread();

        if (optionId == "bookfile")
        {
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
        else
        {
            // cached scores can depend on the previous tablebases
            table.clear();
            syzygyPath = value;
            if (Tablebase::initialize(syzygyPath))
                uci_print("info string loaded Syzygy tablebases up to " + std::to_string(Tablebase::largest()) + " pieces");
            else
                uci_print(syzygyPath.empty()
                    ? "info string Syzygy tablebases disabled"
                    : "info string no Syzygy tablebases found at: " + syzygyPath);
        }
    }

    // =========================================
    // SETOPTION
    // =========================================

    void Engine::handle_setoption(std::istringstream &iss)
    {
        std::string token;
        if (!(iss >> token) || lowercase(token) != "name") return;

        // option names and file paths can both contain spaces
        std::string optionName;
        std::string value;
        bool hasValueToken = false;

        while (iss >> token)
        {
            if (lowercase(token) == "value")
            {
                std::getline(iss, value);
                value = trim(value);
                hasValueToken = true;
                break;
            }

            if (!optionName.empty()) optionName += ' ';
            optionName += token;
        }

        const std::string optionId = lowercase(trim(optionName));

        // validate each setting before interrupting the current search
        if (optionId == "threads") set_threads(value);
        else if (optionId == "hash") set_hash(value, hasValueToken);
        else if (optionId == "bookfile" || optionId == "syzygypath")
            set_path_option(optionId, value, hasValueToken);
        else if (optionId == "ponder" || optionId == "ownbook")
            set_check_option(optionId, value);
    }

    // =========================================
    // POSITION
    // =========================================

    void Engine::handle_position(std::istringstream &iss)
    {
        // keep the current position until the FEN and all moves are valid
        Board next;
        std::string token;
        iss >> token;

        if (token == "startpos")
        {
            next.init_from_fen(STARTFEN);
            if (iss >> token && token != "moves")
            {
                uci_print("info string expected moves after startpos");
                return;
            }
        }
        else if (token == "fen")
        {
            std::string fen;
            while (iss >> token && token != "moves")
            {
                if (!fen.empty()) fen += ' ';
                fen += token;
            }

            // the side that just moved cannot have left its king in check
            if (!next.init_from_fen(fen.c_str()) ||
                Attacks::attackers_to(next, MoveGen::find_king_sq(next, opposite(next.stm)),
                                      next.occ[BOTH], next.stm))
            {
                uci_print("info string invalid FEN");
                return;
            }
        }
        else
        {
            uci_print("info string expected startpos or fen");
            return;
        }

        while (iss >> token)
        {
            // leave room for the root move on the undo stack
            if (next.ply >= Board::MAX_PLY - 1)
            {
                uci_print("info string move list too long");
                return;
            }

            const Move move = parse_move(next, token);
            if (!move)
            {
                uci_print("info string illegal move " + token);
                return;
            }
            next.make_move(move);
        }

        position = next;
    }

    // =========================================
    // GO
    // =========================================

    void Engine::handle_go(std::istringstream &iss)
    {
        TimeMan::TimeControl tc;
        int depth = Search::MAX_SEARCH_DEPTH;
        int perftDepth = -1;
        bool ponder = false, hasDepthLimit = false, hasClockOptions = false;

        auto read_limit = [&iss](int &field, int minimum, int maximum = std::numeric_limits<int>::max())
        {
            std::string value;
            return (iss >> value) && parse_integer(value, field) && field >= minimum && field <= maximum;
        };

        std::string token;
        while (iss >> token)
        {
            bool valid = true;
            if (token == "wtime" || token == "btime" || token == "winc" ||
                token == "binc" || token == "movestogo") hasClockOptions = true;

            if (token == "depth")
            {
                hasDepthLimit = true;
                valid = read_limit(depth, 1, Search::MAX_SEARCH_DEPTH);
            }
            else if (token == "perft") valid = read_limit(perftDepth, 1, Board::MAX_PLY - position.ply);
            else if (token == "movetime") valid = read_limit(tc.movetime, 1);
            else if (token == "movestogo") valid = read_limit(tc.movestogo, 1);
            else if (token == "wtime") valid = read_limit(tc.wtime, 0);
            else if (token == "btime") valid = read_limit(tc.btime, 0);
            else if (token == "winc") valid = read_limit(tc.winc, 0);
            else if (token == "binc") valid = read_limit(tc.binc, 0);
            else if (token == "infinite") tc.infinite = true;
            else if (token == "ponder") ponder = ponderEnabled;

            if (!valid)
            {
                uci_print("info string invalid " + token);
                return;
            }
        }

        // reject incomplete clocks before stopping a running search
        if (!hasDepthLimit && tc.movetime < 0 && !tc.infinite && perftDepth < 0)
        {
            const bool white = position.stm == WHITE;
            if (hasClockOptions && (white ? tc.wtime : tc.btime) < 0)
            {
                uci_print(white ? "info string invalid clock: missing wtime"
                                : "info string invalid clock: missing btime");
                return;
            }
            // go without any limits is equivalent to go infinite
            if (!hasClockOptions) tc.infinite = true;
        }

        // stop the previous search
        stop_search_thread();

        // perft
        if (perftDepth >= 0)
        {
            control.prepare({}, false);
            searchThread = std::thread(&Engine::perft_worker, this, position, perftDepth);
            return;
        }

        control.prepare(tc, ponder);

        // pass a copy so the search has its own board and undo stack
        searchThread = std::thread(&Engine::search_worker, this, position, depth);
    }

    // =========================================
    // ENGINE STARTUP AND SHUTDOWN
    // =========================================

    Engine::Engine()
        : pool(table),
          worker(table, control, [this](const Search::SearchInfo &info) { print_search_info(info); }),
          bookFile(DEFAULT_BOOK_FILE), syzygyPath(DEFAULT_SYZYGY_PATH)
    {
        // initialize engine tables and opening book
        MoveGen::init_movegen();
        Attacks::init_between_tables();
        table.resize(TT::DEFAULT_HASH_SIZE);
        Eval::init_eval();
        OpeningBook::initialize(bookFile);
        OpeningBook::set_enabled(ownBook);
        Tablebase::initialize(syzygyPath);

        position.init_from_fen(STARTFEN);
    }

    Engine::~Engine()
    {
        stop_search_thread();
    }

    // =========================================
    // MAIN LOOP
    // =========================================

    void Engine::loop()
    {
        std::string line;

        while (std::getline(std::cin, line))
        {
            std::istringstream iss(line);

            std::string command;
            iss >> command;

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
            else if (command == "setoption")
            {
                handle_setoption(iss);
            }
            else if (command == "isready")
            {
                uci_print("readyok");
            }
            else if (command == "ucinewgame")
            {
                stop_search_thread();
                position.init_from_fen(STARTFEN);
                worker.new_game();
                pool.clear_history();
            }
            else if (command == "position")
            {
                handle_position(iss);
            }
            else if (command == "go")
            {
                handle_go(iss);
            }
            else if (command == "stop")
            {
                stop_search_thread();
            }
            else if (command == "ponderhit")
            {
                control.ponderhit();
            }
            else if (command == "quit")
            {
                break;
            }
            else if (command == "test")
            {
                stop_search_thread();
                Tests::run(ownBook);
            }
            else if (command == "d")
            {
                std::lock_guard<std::mutex> lock(coutMutex);
                position.print_board();
                std::cout << "\nFEN: " << position.to_fen() << std::endl;
            }
        }
        stop_search_thread();
    }

} // namespace Saherator::UCI
