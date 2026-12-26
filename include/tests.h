#pragma once

// Runs the engine's built-in correctness checks and benchmarks
// move generation and search speed through the UCI test command.

namespace Saherator::Tests
{
    // Run between searches, using the tables initialized at UCI startup.
    void run(bool ownBook);
} // namespace Saherator::Tests
