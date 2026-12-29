#pragma once
#include "movegen.h"
#include <functional>
#include <string>

// Implements Syzygy tablebase support using Fathom.

namespace Saherator::Tablebase
{
    enum class RootStatus
    {
        Unavailable,
        MoveFound,
        Checkmate,
        Stalemate
    };

    // loads Syzygy files from a Fathom path list, an empty path unloads them
    bool initialize(const std::string &path);
    unsigned largest();

    // Check individual resources for diagnostics on partial installations.
    bool has_file(const char *name);

    // returns WDL from the side-to-move perspective (-2 loss, 0 draw, +2 win)
    bool probe_wdl(const Board &board, int &wdl);

    // Only an immediate draw can save a loss. Either kind can spoil a win.
    enum class RootDraw { None, Immediate, OpponentReply };

    // use DTZ at the root, accounting for draws from game history
    RootStatus probe_root(const Board &board, Move &move, int &wdl,
                          const std::function<RootDraw(Move)> &draws = {});

} // namespace Saherator::Tablebase
