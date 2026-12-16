#include <iostream>
#include "utils.h"
#include "board.h"
#include "movegen.h"
#include "attacks.h"
#include "uci.h"
#include "search.h"
#include "eval.h"
#include "timeman.h"
#include "opening_book.h"
#include "tablebase.h"
#include "perft.h"
#include "tests.h"

// Main only runs the UCI loop.
// All logic is handled using the UCI protocol.

// All structures must be initialized for the engine to work properly.
// UCI currently takes care of this, but it should still be noted.

// Current list of init functions to run:

// Saherator::MoveGen::init_movegen();
// Saherator::Attacks::init_between_tables();
// Saherator::Search::resize_tt(Saherator::Search::DEFAULT_HASH_SIZE);
// Saherator::Eval::init_eval();
// Saherator::OpeningBook::initialize(bookFile);
// Saherator::OpeningBook::set_enabled(ownBook);
// Saherator::Tablebase::initialize(syzygyPath);


int main([[maybe_unused]] int argc, [[maybe_unused]] char *argv[])
{

    /*  PERFT TESTS

    // Saherator::Tests::run_movegen_init_tests();
    // Saherator::Tests::run_movegen_diagnostics();
    // Saherator::Tests::test_random_bishops();
    // Saherator::Tests::test_attacked_sq();

    Saherator::MoveGen::init_movegen();
    Saherator::Attacks::init_between_tables();
    Saherator::Board b;

    // ----------------------------
    // CLI mode:
    // ./Saherator "<fen>" depth
    // ----------------------------
    if (argc > 1) {
        std::cout << "TEST BLOCK ENTERED" << std::endl;
        std::string fen = argv[1];
        int depth = std::stoi(argv[2]);

        if (!b.init_from_fen(fen.c_str())) {
            std::cerr << "Invalid FEN\n";
            return 1;
        }

        Saherator::Perft::perft_divide_plain(b, depth);
        return 0;
    }

    b.init_from_fen(Saherator::STARTFEN);
    Saherator::Perft::perft_divide(b, 6);

    */

    
    // Universal Chess Interface loop

    Saherator::UCI::loop();

    return 0;
}
