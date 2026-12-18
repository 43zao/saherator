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
// table.resize(Saherator::TT::DEFAULT_HASH_SIZE);
// Saherator::Eval::init_eval();
// Saherator::OpeningBook::initialize(bookFile);
// Saherator::OpeningBook::set_enabled(ownBook);
// Saherator::Tablebase::initialize(syzygyPath);


int main([[maybe_unused]] int argc, [[maybe_unused]] char *argv[])
{
    // Universal Chess Interface loop
    Saherator::UCI::loop();

    return 0;
}
