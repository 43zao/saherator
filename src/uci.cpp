#include "uci.h"
#include "movegen.h"
#include "search.h"
#include "timeman.h"
#include "attacks.h"
#include "eval.h"
#include "opening_book.h"
#include "tablebase.h"
#include "perft.h"

#include <sstream>
#include <iostream>
#include <thread>
#include <atomic>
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

    static char file_char(int sq)
    {
        return 'a' + (sq % 8);
    }

    static char rank_char(int sq)
    {
        return '1' + (sq / 8);
    }

    std::string move_to_string(U32 move)
    {
        if (!move) return "0000";

        int from = move_from(move);
        int to = move_to(move);

        std::string s;
        s += file_char(from);
        s += rank_char(from);
        s += file_char(to);
        s += rank_char(to);

        if (move_flags(move) & MF_PROMO)
        {
            int piece = move_piece(move);

            switch (piece)
            {
            case W_Q:
            case B_Q:
                s += 'q';
                break;

            case W_R:
            case B_R:
                s += 'r';
                break;

            case W_B:
            case B_B:
                s += 'b';
                break;

            case W_N:
            case B_N:
                s += 'n';
                break;
            }
        }

        return s;
    }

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
        Search::SearchResult result = Search::find_best_move_uci(board, depth);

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
        Search::stop();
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

            if (hashSize < Search::MIN_HASH_SIZE || hashSize > Search::MAX_HASH_SIZE)
            {
                uci_print("info string Hash must be between 4 and 512 MB");
                return;
            }

            stop_search_thread();

            try
            {
                Search::resize_tt(hashSize);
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
                iss >> perftDepth;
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
            Perft::perft_divide(board, perftDepth);
            return;
        }

        // Store full time control in search (needed for ponderhit recompute)
        Search::set_time_control(tc);

        // Compute initial search time
        Search::set_search_time(TimeMan::allocate_time(board, tc));

        // Set pondering state
        Search::set_pondering(ponder);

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
        Search::resize_tt(Search::DEFAULT_HASH_SIZE);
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
                uci_print("id name saherator");
                uci_print("id author 43zao");
                uci_print("option name Ponder type check default true");
                uci_print("option name Hash type spin default " + 
                    std::to_string(Search::DEFAULT_HASH_SIZE) + " min 4 max 512");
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
                Search::new_game();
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
                // Install the time budget before allowing the search thread
                // to leave pondering mode.
                Search::recompute_time(board);
                Search::set_pondering(false);
            }

            //--------------------------------------------------
            // QUIT
            //--------------------------------------------------

            else if (command == "quit")
            {
                stop_search_thread();
                break;
            }

            //--------------------------------------------------
            // DEBUG
            //--------------------------------------------------

            else if (command == "d")
            {
                board.print_board();
                uci_print("\nFEN: " + board.to_fen());
            }
        }
    }

} // namespace Saherator::UCI
