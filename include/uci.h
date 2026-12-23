#pragma once
#include <string>
#include "board.h"

// Implements the Universal Chess Interface protocol.
// The loop handles all internal engine logic, integrating it with UCI commands.
// Allows the engine to connect to GUIs or CLIs.
// Multithreaded and thread-safe.

// CURRENTLY SUPPORTED COMMANDS:
// uci
// isready
// setoption (ponder / threads / hash / ownbook / bookfile / syzygypath)
// ucinewgame
// position (startpos / fen ...) (moves ...)
// go (perft / depth / movetime / time control / movestogo / infinite / ponder)
// ponderhit
// stop
// quit
// test     --> correctness checks and benchmarks
// d        --> debug command, prints the board

namespace Saherator::UCI
{
    // main UCI loop, waits for commands
    void loop();

    // helpers to cross convert UCI moves with internal engine move representation

    using Saherator::move_to_string;
    U32 parse_move(Board &board, const std::string &str);
} // namespace Saherator::UCI
