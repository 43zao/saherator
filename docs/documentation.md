# Šaherator engine documentation

[Utilities](#utilities-utilsh) · [Board](#board-representation-boardh) · [Move generation](#move-generation-movegenh) · [Attacks](#attacks-and-legal-move-generation-attacksh) · [UCI](#uci-support-ucih) · [Opening book](#opening-book-support) · [Syzygy](#syzygy-endgame-tablebases) · [Evaluation](#evaluation-evalh) · [SEE](#static-exchange-evaluation-seeh) · [Search](#search-searchh) · [Transposition table](#transposition-table) · [Move ordering](#move-ordering) · [Time management](#time-management-timemanh) · [Roadmap](#development-roadmap)

## Namespaces

Shared types and board operations live in `Saherator`. Each module uses a single C++17 namespace declaration in its header and implementation. For example, `namespace Saherator::Search` can refer to `Board` directly and call `Attacks::generate_legal_fast()` across modules. `main()` creates a `Saherator::UCI::Engine` and calls its `loop()` method.

| Namespace | Responsibilities |
| --- | --- |
| `Saherator` | `Board`, `Undo`, `Move`, piece and color definitions, bitboard utilities |
| `Saherator::MoveGen` | `MoveList`, attack tables, pseudo-legal and reference move generation |
| `Saherator::Attacks` | Check detection, pins, legal moves and captures |
| `Saherator::Eval` | Position evaluation |
| `Saherator::SEE` | Material exchanges on a single square |
| `Saherator::TT` | Hash storage, replacement and score conversion |
| `Saherator::Ordering` | Move scoring, selection, killer moves, quiet, continuation and capture history |
| `Saherator::Search` | Search algorithms, worker state and search control |
| `Saherator::TimeMan` | Time allocation, deadlines, iteration timing and ponder timing |
| `Saherator::OpeningBook` | Polyglot books |
| `Saherator::Tablebase` | Syzygy probing through Fathom |
| `Saherator::UCI` | `Engine`, command handling and move parsing |
| `Saherator::Perft` | Move tree counts and divide output |
| `Saherator::Tests` | Self-tests and NPS benchmarks |

The sections below use names relative to each module.

## Utilities (`utils.h`)

The shared header defines fixed-width integer aliases, `Color`, `Piece`, the starting position (`STARTFEN`), file and rank masks, castling rights and move flags.

### Move Encoding

A `Move` packs five fields into a 32-bit integer.

| Bits | Field | Meaning |
| --- | --- | --- |
| 0–5 | `from` | Source square |
| 6–11 | `to` | Destination square |
| 12–15 | `piece` | Moving piece, or the promoted piece for a promotion |
| 16–19 | `captured` | Captured piece, or `CAP_NONE` (15) for no capture |
| 20–24 | `flags` | Capture, en passant, castling, double pawn push and promotion |

For promotions, the moving pawn is implicit. `move_captured()` translates `CAP_NONE` to `EMPTY`.

### Bitboard Utilities

| Function | Result |
| --- | --- |
| `set_bit()` / `clear_bit()` | Set or clear the bit for a square |
| `bit_scan_forward()` / `bit_scan_reverse()` | Return the index of the least or most significant set bit |
| `pop_lsb()` | Clear the least significant set bit and return its index |
| `bit_count()` | Return the number of set bits |

Both scans and `pop_lsb()` require a nonzero bitboard. The scans and population count use compiler intrinsics.

### Random Number Generation

`rand64()` uses a fixed seed so the board generates the same [Zobrist keys](#zobrist-hashing) on each run.

---

## Board Representation (`board.h`)

| Structure | Purpose |
| --- | --- |
| `pieces[12]` | One bitboard per piece and color for move generation and attacks |
| `piece_at[64]` | Piece ID at each square, or `EMPTY` |
| `occ[3]` | White, black and combined occupancy |

### Board State

- side to move (`stm`)
- fullmove counter
- halfmove counter
- castling rights
- en passant square
- Zobrist hash
- undo stack
- number of plies on the undo stack (`ply`)

### Undo System

Moves are fully reversible through `Board::undoStack`, which holds 1,024 `Undo` entries.

Each entry saves the previous Zobrist key, move, moving piece, captured piece, castling rights, en passant target, halfmove clock and fullmove number.

The halfmove clock resets on pawn moves, captures and promotions. The fullmove number advances after Black moves. The halfmove clock stops at 255 and the fullmove number at 65,535. Undo restores both counters, including after a null move.

Search, perft and the reference move generator use `make_move()` and `unmake_move()` to traverse the tree.

### FEN Support

- `init_from_fen()` checks the position on a temporary board. If parsing fails, it returns `false` and preserves the board, Zobrist key and undo history.
- `to_fen()` exports the current board state.
- `reset()` clears the board and resets counters and rights. Use `init_from_fen(STARTFEN)` for the initial chess position.

### Zobrist Hashing

The key combines the piece-square keys, castling rights, en passant availability and side to move using XOR.

Repetition detection uses `Board::zobrist`, which excludes both move counters. The [transposition table](#transposition-table) mixes in the halfmove clock near the 50-move limit. The fullmove number affects neither key.

After a double pawn push or FEN import, the board retains an en passant target if an opposing pawn is adjacent to the pushed pawn. The engine hashes the target only if at least one capture leaves the moving side’s king safe. For instance, a pinned pawn can leave a target in the FEN without changing the repetition key. Polyglot uses its own [hashing rules](#position-and-move-handling).

Call `MoveGen::init_movegen()` before loading positions so the attack tables are available for this check.

### Null Move Support

For [null move pruning](#null-move-pruning), `make_null_move()` saves a zero move on the undo stack, clears the en passant target, switches sides and updates the counters and hash. All pieces stay on their squares. `unmake_null_move()` restores the previous state.

---

## Move Generation (`movegen.h`)

The `movegen` module provides pseudo-legal generation and attack tables. Use `Attacks::generate_legal_fast()` from [attacks.h](../include/attacks.h) for legal moves.

### Precomputed Attack Tables

Call `MoveGen::init_movegen()` once to precompute pawn pushes, pawn attacks, reverse pawn attacks, knight moves, king moves and sliding attack tables.

### Magic Bitboards

Bishops and rooks use magic bitboards. Queens combine both attack patterns.

For each sliding piece, mask the relevant occupancy bits, multiply by the square's magic number and shift the product to get the attack table index.

### Incremental Updates

Making and unmaking a move updates the affected piece bitboards and mailbox squares directly. `update_occupancies()` then recomputes both colors’ occupancy masks from the twelve piece bitboards and combines them.

### Legacy Attack Detection

The reference generator uses `square_attacked()` for castling and king safety. Perft also uses it to count checks. Search calls `Attacks::is_in_check()`, which uses `Attacks::attackers_to()`.

### Legacy Legal Move Generation

The reference generator `generate_legal()` calls `generate_pseudo_legal()`, makes each candidate move, checks king safety and unmakes the move. Tests compare this move list with the one from `Attacks::generate_legal_fast()`, which root search and [perft](#perft) use. Tests also compare the staged picker against the full list and check single moves against the reference generator.

---

## Attacks and Legal Move Generation (`attacks.h`)

The fast generator computes checks and pins once per position. The tactical stage checks king captures individually, deferring the full enemy attack map until quiet generation. It can then generate legal moves without making and unmaking each candidate.

### Attack Detection

```cpp
U64 attackers_to(const Board &board, int sq, U64 occ, Color side);
```

Returns a bitboard of all pieces of a given side attacking a square.

### Check Detection

```cpp
bool is_in_check(const Board &board);
```

`is_in_check()` calls `attackers_to()` on the moving side's king square and checks for enemy attackers.

### Generation State (`GenState`)

| Field | Meaning |
| --- | --- |
| `us`, `them` | Side to move and opponent |
| `kingSq` | Square of the moving side's king |
| `occ`, `usOcc`, `themOcc` | Combined, friendly and enemy occupancy |
| `checkers` | Enemy pieces giving check |
| `pinned` | Friendly pieces pinned to the king |
| `danger` | Enemy attacks with the moving king removed from occupancy |
| `checkMask` | Squares available to block or capture the checker. All bits are set outside check and none in double check. |
| `pinRay[64]` | Segment from the king to the pinning slider for each pinned piece |

### Precomputed Ray Tables

```cpp
extern U64 betweenBB[64][64];
extern U64 lineBB[64][64];
```

For distinct, aligned squares, `betweenBB[from][to]` excludes both endpoints and `lineBB[from][to]` includes them. Neither mask extends beyond the endpoints. Both are zero for identical or unaligned squares.

### Initialization

```cpp
void init_between_tables();
```

Precomputes ray tables at startup.

### Legal Move Generation

#### Full Legal Move Generation

```cpp
void generate_legal_fast(const Board &board, MoveGen::MoveList &list);
```

The fast generator applies pin rays, check masks and precomputed attack data before emitting legal moves.

En passant needs a separate king safety check. `ep_legal()` removes both pawns from their original squares, places the capturing pawn on the target and tests attacks against the king using the resulting occupancy. This also handles captures that remove a checking pawn.

#### Staged Move Generation

```cpp
bool is_legal(const Board &board, Move move);
void generate_tactical(const Board &board, GenState &st, MoveGen::MoveList &list);
void append_quiets(const Board &board, GenState &st, MoveGen::MoveList &list);
void append_quiet_checks(const Board &board, GenState &st, MoveGen::MoveList &list);
int retain_quiet_checks(const Board &board, Move *moves, int count);
```

`is_legal()` validates a single packed move, including its piece, capture and flag fields. Castling uses the king generator with ordinary king destinations masked out.

`generate_tactical()` clears the list, generates captures and all promotions, and saves the checks and pins in `st`. For the same position, `append_quiets()` adds the remaining legal moves, including castling. Outside check, the picker can instead use `append_quiet_checks()` to add only checking quiet moves. If the quiet list already exists, `retain_quiet_checks()` filters the supplied range in place and returns the number kept.

#### Captures and Promotions

```cpp
void generate_captures(const Board &board, MoveGen::MoveList &list,
                       bool includeQuietPromotions = false);
```

By default this generates only legal captures. Quiescence enables quiet promotions as well, including all three underpromotions.

---

## UCI Support (`uci.h`)

Šaherator uses the Universal Chess Interface (UCI) to communicate with chess GUIs and bot clients. See the [README](../README.md#running-the-engine) for a sample session.

`UCI::Engine` owns the current position, UCI options, transposition table, main search worker, helper pool, search control, search thread and output mutex. Each search or perft run takes a copy of the position. The destructor stops and joins any active search before releasing those resources. The opening book and tablebase modules keep their process-wide state.

### Commands

| Command | Effect |
| --- | --- |
| `uci` | Print the engine ID, options and `uciok` |
| `setoption name … value …` | Change a [UCI option](#uci-options) |
| `isready` | Reply with `readyok`, even during search or perft |
| `ucinewgame` | Stop the worker, restore the starting position and clear the TT and worker histories |
| `position` | Load a [position and optional move list](#position-parsing) |
| `go` | Start a [search](#time-control-commands) or [perft](#perft) |
| `ponderhit` | Switch from pondering to normal timing |
| `stop` | Stop the active search or perft and wait for the worker |
| `quit` | Stop the worker and exit |
| `d` | Print the board and FEN |
| `test` | Run the [self-tests and benchmarks](#self-tests-and-benchmarks) |

### UCI Options

| Option | Type | Default | Behavior |
| --- | --- | --- | --- |
| `Ponder` | check | `true` | Honors the `ponder` flag in `go`. A predicted reply can still appear in `bestmove` when disabled. |
| `Threads` | spin | `1` | Total [Lazy SMP](#lazy-smp) search workers, from 1 to 64. |
| `Hash` | spin | `16` | Sets the [transposition table](#transposition-table) budget in MB, from 4 to 512. |
| `OwnBook` | check | `true` | Enables probing of the loaded book. |
| `BookFile` | string | `<embedded>` | Selects a [Polyglot book](#opening-book-support). Without embedding, the default is `opening-book/komodo.bin`. |
| `SyzygyPath` | string | `<empty>` | Selects [tablebase directories](#syzygy-endgame-tablebases). The build can supply a default path. |

```text
setoption name Threads value 4
setoption name Hash value 256
setoption name OwnBook value false
setoption name BookFile value /path/to/my-book.bin
setoption name SyzygyPath value /path/to/syzygy
```

The engine allocates the transposition table (TT) at startup using the default hash size. Changing `Hash` stops an active search, resizes the table and clears its previous contents. If the requested allocation fails, the previous table is retained.

The engine loads the selected opening book at startup. Use `setoption name BookFile value <empty>` to unload the current book. In an embedded build, `setoption name BookFile value <embedded>` selects the compiled-in book again. For a relative path, the engine checks the working directory and its parent. If the compiler recorded an absolute source path, the engine also checks the project source directory. If the book cannot be loaded, the engine continues with normal search and reports a load error when `BookFile` is changed through UCI.

Startup initializes Fathom silently. Changing `SyzygyPath` stops any active search and clears the transposition table, even if the new path is empty or fails to load. A successful load reports the largest supported piece count. Use `<empty>` to disable probing.

### Position Parsing

Use `position startpos` or `position fen` followed by a FEN. Both forms accept an optional `moves` list. The engine also accepts FENs that omit the fullmove number or both counters. The halfmove clock defaults to 0 and the fullmove number to 1.

```text
position startpos moves e2e4 e7e5 g1f3
position fen k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 2
```

The parser checks rank widths, piece counts, pawn placement, side to move, castling rights, en passant and counters. UCI also rejects positions where the side that just moved left its king in check. These checks do not establish that every position is reachable from the starting position.

The engine applies the entire move list to a temporary position. A malformed FEN, an illegal move or a list longer than 1,023 plies produces an `info string` message and leaves the previous position intact. The last undo slot is reserved for the root move.

### Move Conversion

`Saherator::move_to_string()` in `utils.h` converts a packed move to UCI coordinates. Parsing, PV output, best moves and perft divide share this formatter.

`parse_move()` converts UCI move notation into the engine's internal move representation by generating legal moves and matching the supplied string.

- `e2e4`
- `e7e8q` (promotion)

If a move cannot be matched against the legal move list, `parse_move()` returns `0`.

### Self-Tests and Benchmarks

Send `test` to stop any current search or perft and run the suite synchronously. It checks startup tables, board state and undo, move generation, perft statistics, evaluation, SEE, ordering, transposition tables, time controls, search, Lazy SMP, Polyglot and Syzygy. Regression tests cover staged generation, underpromotion ordering, capture history aging, continuation history across null moves, pawn correction, quiet checks, ProbCut bounds and board restoration. They also check root draws, stalemate before pruning cutoffs, insufficient material, TT aging and replacement, clock isolation near the 50-move limit and score conversion at the undo stack limit. The tests use private boards, workers and hash tables. They temporarily disable book moves during search and restore the original `OwnBook` setting.

Each group reports `PASS`, `FAIL` or `SKIP`. The last line starts with `info string test PASS` or `info string test FAIL` and gives the counts. A live book probe needs an enabled book with a starting position entry. The live KQvK tests need `KQvK.rtbw` for WDL and additionally `KQvK.rtbz` for the root move. Missing files skip only the probes that depend on them.

The `info string bench` lines report nodes, elapsed milliseconds and NPS. Perft uses startpos at depth 5 and Kiwipete at depth 4. The search benchmark uses three positions at depth 10 with one thread and a fresh 4 MB hash table for each position. Speed is informational and varies with hardware and system load.

Run `python3 tests/test_uci.py /path/to/Saherator` for the full suite. The script uses only the Python standard library and exits with a nonzero status on failure. It runs the internal tests with a temporary Polyglot book and checks protocol responses, 35 KQvK mates in two at depth 3, mate reporting in long games, cumulative ponder statistics, rejected commands, position preservation and cancellation.

The script looks for local tables in `tablebases/syzygy-3-5`. It checks terminal scores and immediate and next-turn repetitions using a temporary Polyglot book. When both KQvK files are available, it also tests avoiding repetition in a win and securing an immediate draw in a loss. It checks empty path entries and uses temporary WDL-only directories for KRvK and KQvK when those files are available. It also enables the local tables for the main self-test run when KQvK WDL is present. With `KRvK.rtbw` it checks that a previously cached ordinary score cannot hide a win after a capture, and that disabling Syzygy or selecting a missing path clears the cached win. With `KRvKB.rtbw` as well, it checks the corresponding draw.

The release workflow adds `--release-version <tag>`. Before changing any UCI options, the script verifies the engine name and tag, checks that `BookFile` defaults to `<embedded>` and requires a legal starting move at depth 0 from a `go depth 1` request. A missing book entry would trigger normal search at depth 1 and fail the check.

### Perft

Run `go perft <depth>` with a positive depth no greater than the number of free undo slots. The worker counts nodes on a copy of the board while the UCI loop continues answering commands such as `isready`.

Each root move prints as soon as its count finishes. The final summary includes nodes, captures, en passant captures, castles, promotions, checks, elapsed time and NPS. Wait for the `Time:` line before starting another run.

Sending `stop`, another valid `go`, `ucinewgame` or `quit` during the count cancels it and prints `info string perft interrupted` without a final summary. Completed move lines remain visible.

The following two positions matched Stockfish at every root move.

| Position | Depth | Nodes |
| --- | ---: | ---: |
| Starting position | 5 | 4,865,609 |
| Kiwipete | 4 | 4,085,603 |

```text
position startpos
go perft 5
```

After the first divide completes, try Kiwipete.

```text
position fen r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1
go perft 4
```

### Search Integration

The UCI thread starts a worker that calls `Search::SearchWorker::find_best_move()`. The worker prints `bestmove <move>`, optionally followed by `ponder <reply>`. It prints `bestmove 0000` when the root has no legal move.

After each completed iteration the worker passes a `SearchInfo` record to the UCI callback. A typical output line has this format.

```text
info depth <d> score cp <n> time <ms> nodes <n> nps <n> pv <moves...>
```

The principal variation (PV) starts with the selected root move and follows legal moves from the transposition table. Both PV and ponder lookups use the iteration depth minus the plies already played for [clock-sensitive keys](#transposition-table), regardless of the output length. Forced mates use `score mate <n>`. A negative value means the engine faces mate. Early root results, such as a book hit, report only depth 0 and the score.

If an interrupted iteration changes the selected move, the main worker reports a final one-move PV with `lowerbound` after the score. The depth on that line is the interrupted depth.

During a ponder search, `ponderhit` resumes normal timing and `stop` ends the search. In infinite mode the worker waits for `stop` before returning a move, even after a book hit, a tablebase hit or the final iteration. A `ponderhit` leaves infinite mode active.

### Time Control Commands

| Parameter         | Purpose                                               |
| ----------------- | ----------------------------------------------------- |
| `depth`           | Maximum search depth from 1 to 64 (default 64)       |
| `movetime`        | Fixed time allocation in milliseconds                 |
| `wtime` / `btime` | Remaining clock time for each side                    |
| `winc` / `binc`   | Clock increment for each side                         |
| `movestogo`       | Number of moves remaining until the next time control |
| `infinite`        | Search without a time limit until `stop` is received  |
| `ponder`          | Start searching while waiting for the opponent's move |

All numeric parameters must be whole decimal integers. `movetime` and `movestogo` must be positive. Clocks and increments can be zero. In clock mode, a remaining time of 0 or 1 ms gives the side to move a nominal budget of 1 ms. Missing values, overflow and out-of-range values produce an `info string` message and leave any running search in progress.

A clock-based search requires `wtime` when White moves and `btime` when Black moves. Supplying only the other clock, increments or `movestogo` is an error unless `depth`, `movetime`, `infinite` or `perft` provides an independent limit. With only the opponent’s clock and a depth limit, the engine searches by depth.

A bare `go` starts infinite mode. Explicit `infinite` overrides clock and `movetime` deadlines. If a depth limit is also present, the engine waits for `stop` after completing that depth. [`go perft`](#perft) runs independently and returns its counts as soon as it finishes.

Clock values, increments and `movetime` are in milliseconds. See [time allocation](#time-allocation) for how the engine calculates its budget.

### Pondering

With `Ponder` enabled, `go ponder` suspends clock cutoffs. Supply clock values for timed play after [ponderhit](#pondering-integration). A bare `go ponder` also sets infinite mode.

### Thread Management

Search runs independently of the UCI command loop. The main search worker runs on a separate thread for each `go`. With `Threads = N`, the [helper pool](#lazy-smp) keeps N − 1 additional threads asleep between searches. The UCI command loop is outside this count.

Changing `Threads` stops and joins the current search before rebuilding the helper pool. Invalid counts leave the setting unchanged. If helper creation fails, the engine releases the partial pool and falls back to one search thread.

Before starting a new worker, the UCI thread stops and joins the previous one. It then calls `SearchControl::prepare()` to reset the stop flag before launching a search. This prevents the worker from clearing a `stop` sent immediately after `go`. The UCI loop and worker share an output mutex.

Send `ucinewgame` between games to clear the shared table and [per-worker history](#history-heuristic). Sending `position` alone replaces the board and its move list but preserves search history. Both `quit` and end of input stop the worker before shutdown.

### Initialization

The `UCI::Engine` constructor initializes these subsystems before the command loop starts.

- move generation tables
- attack and between-square tables
- transposition table allocation (default 16 MB)
- evaluation data
- opening book
- Syzygy tablebases

The board is then initialized to the standard starting position.

---

## Opening Book Support

`OpeningBook` reads Polyglot `.bin` files, computes book keys, converts moves and selects a legal move by weight.

### Polyglot File Format

Each 16-byte record stores multi-byte fields in big-endian order.

| Field        | Size    |
| ------------ | ------- |
| Position key | 8 bytes |
| Encoded move | 2 bytes |
| Move weight  | 2 bytes |
| Learn value  | 4 bytes |

The file must contain complete records and be sorted by position key. Invalid, unsorted, or empty files are rejected. The `learn` value is read as part of each record. Move choice is weighted by the record's `weight` field.

### Position and Move Handling

Polyglot uses its own Zobrist key layout, so the module computes a Polyglot key from the board instead of using the engine's transposition-table key. For en passant, the book key includes the file when a pawn attacks the target, even if the pawn is pinned.

It decodes Polyglot's compact move into the engine's packed `Move` representation and checks it against the legal moves for the position. This includes handling Polyglot castling moves, which encode the king moving to the rook's square, and promotions. The reverse encoder is also available for converting engine moves to Polyglot move values.

The engine ignores zero-weight and illegal book moves. At the root it also excludes moves that would cause threefold repetition, let the opponent complete a threefold repetition on the next move, or trigger a 50-move draw. Checkmate on the 100th halfmove still takes precedence. It samples the remaining moves by weight. If none remain, normal search can still choose a draw.

### Search Behavior

The main worker probes the book after the root tablebase probe and before the single-move shortcut. A legal book hit skips iterative deepening. As with the forced-move shortcut, the engine scores the resulting position from the original side’s perspective. Checkmate and draws take precedence over static evaluation. The usual [ponder and infinite search rules](#search-integration) still apply.

### Runtime Book Selection through UCI

Changing `BookFile` unloads the current book before attempting to load the new one. If loading fails, search continues without a book. To temporarily disable book moves while keeping the book in memory, set `OwnBook` to `false`.

```text
setoption name BookFile value "/home/user/chess/my book.bin"
setoption name OwnBook value true
```

Paths containing spaces may be surrounded with double quotes. To load another book, set `BookFile` to its path. The engine stops an active search before applying either option.

### Build-Time Embedding

Embedding is enabled by default. Configure a separate build directory to select a different book.

```sh
cmake -S . -B build-embedded \
  -DCMAKE_BUILD_TYPE=Release \
  -DSAHERATOR_EMBED_OPENING_BOOK=ON \
  -DSAHERATOR_OPENING_BOOK_FILE=/path/to/another-book.bin
cmake --build build-embedded --config Release
```

`SAHERATOR_OPENING_BOOK_FILE` defaults to `${PROJECT_SOURCE_DIR}/opening-book/komodo.bin`. When embedding is enabled, CMake checks that the file exists and contains complete 16-byte records, then generates a header in the build directory containing the book bytes. The executable loads that data when `BookFile` is `<embedded>`, so the `.bin` file is only needed at build time. `BookFile` can still be changed through UCI to use an external book instead. CMake tracks the input book and the list of source files in `src/`. A normal build automatically reconfigures after the book changes or a source file is added or removed.

---

## Syzygy Endgame Tablebases

Šaherator always links Fathom. The default `SyzygyPath` is empty. Set it at runtime in any build, or configure with `-DSAHERATOR_ENABLE_SYZYGY=ON` to start with `<project-root>/tablebases/syzygy-3-5` from the build-time source checkout. Tablebase files stay external and are ignored by Git. Use an absolute path when moving the executable or launching from a different working directory.

Set the UCI option to the directory containing the `.rtbw` (WDL) and `.rtbz` (DTZ) files.

```text
setoption name SyzygyPath value tablebases/syzygy-3-5
```

Use `setoption name SyzygyPath value <empty>` to disable tablebases. A colon-separated path list is supported on Unix-like systems. Use semicolons on Windows when combining directories. Empty entries, including those after trailing separators, are ignored.

At the root, Fathom can probe even in check. A successful probe supplies a legal move and a win, draw or loss result, using DTZ data to account for the fifty-move rule. Castling rights, too many pieces or missing required files prevent a hit.

Fathom does not receive game history. The engine checks whether a winning move completes a threefold repetition or lets the opponent complete one on the next turn. If either is possible, it looks for a win that avoids both and has the shortest distance to a pawn move, capture or mate (DTZ). If none remains, it keeps the original move and scores a draw.

In a tablebase loss, the engine takes a repetition it can complete immediately. It cannot rely on the opponent choosing to repeat. This history check covers the root move and one reply.

Inside regular search and quiescence, WDL probes additionally require a zero halfmove clock and a side to move that is out of check. Wins and losses receive decisive scores adjusted by ply. Cursed wins and blessed losses count as draws.

Search stores successful WDL probes as exact [transposition table](#transposition-table) entries at depth 101. A zero halfmove clock allows direct reuse of a cached WDL result, including at PV nodes. A nonzero clock makes search ignore that entry.

Early clocks can share a key. For example, a quiet king move and a king capture can reach the same piece placement with different clocks. After the capture resets the clock, search checks for a WDL result before accepting any ordinary TT cutoff. If probing is unavailable or fails, the usual TT rules still apply.

Fathom is included under its MIT license in `third_party/fathom`. The Syzygy files themselves remain a separate user-managed download.

---

## Evaluation (`eval.h`)

`Eval::evaluate()` scores a position in centipawns (cp) from the perspective of the side to move. It computes separate middlegame (MG) and endgame (EG) scores and blends them according to the remaining pieces.

### Texel Tuning

The piece-square tables and positional weights are based on a Texel fit using 1,009,936 training positions and 113,755 validation positions from depth-10 self-play. Games were split before fitting so that positions from the same game stayed together. The training target combined 60% game result with 40% calibrated search score, both from White's perspective. Validation measured prediction error against game results alone.

Material values and the king attack weights stayed fixed during fitting. Several positional weights were adjusted afterward. The tables below describe the weights compiled into the engine. [Pawn correction history](#pawn-correction-history) adjusts scores during search and leaves these weights unchanged.

### Material and Piece-Square Tables (PSQT)

[`eval.h`](../include/eval.h) defines the base material values (`mgValue` and `egValue`). [`eval.cpp`](../src/eval.cpp) defines the positional weights and the two piece-square tables for each piece type. At startup, `init_eval()` adds the material values to the square bonuses. White uses the square index directly (`a1 = 0`), and Black uses `sq ^ 56` to mirror the ranks.

### Game Phase System

Each knight or bishop contributes 1 phase point, each rook 2 and each queen 4. Pawns and kings contribute none. The engine sums both sides' contributions and caps the result at 24.

### Tapered Evaluation

```cpp
int score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;
```

At phase 24 only the MG score contributes. At phase 12 the scores have equal weight. At phase 0 only the EG score contributes. The tables below give each term's contribution in cp before blending.

### Pawn Structure

| Term | Applied to | MG | EG |
| --- | --- | ---: | ---: |
| Doubled | Each extra pawn on a file | −12 | −18 |
| Isolated | Each pawn with no friendly pawn on either adjacent file | −13 | −9 |
| Connected | Each pawn defended by a friendly pawn | +13 | +9 |
| Phalanx | Each pawn with a friendly pawn beside it on the same rank | +5 | +5 |

#### Passed Pawns

A pawn is passed if its precomputed mask contains no enemy pawn. The mask covers the squares ahead on its own file and both adjacent files. Relative rank counts from the pawn's own side, so a black pawn on e2 is on its relative seventh rank.

| Relative rank | 2nd | 3rd | 4th | 5th | 6th | 7th |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MG bonus | 4 | 4 | 8 | 25 | 56 | 80 |
| EG bonus | 0 | 6 | 34 | 58 | 97 | 85 |

The EG rank bonus peaks on the sixth rank. The pawn's piece-square value also changes when it advances, so the rank bonus alone cannot tell you how the engine scores the push.

- A friendly pawn defending the passer adds 20 MG / 2 EG on top of the connected-pawn bonus.
- An unobstructed file ahead of the passer adds 2 MG / 21 EG.
- An enemy piece immediately ahead subtracts one quarter of the rank bonus, rounded down separately for MG and EG.

### Piece Mobility

Safe mobility counts attacked squares after excluding friendly pieces and squares controlled by enemy pawns. Each qualifying square contributes the following bonus.

| Piece | MG | EG |
| --- | ---: | ---: |
| Knight | 5 | 6 |
| Bishop | 4 | 6 |
| Rook | 2 | 5 |
| Queen | 1 | 7 |

For example, ten safe squares for a queen contribute 10 cp to the MG score and 70 cp to the EG score.

### Piece Outposts

A knight or bishop qualifies on its relative fourth through sixth ranks if a friendly pawn defends it and no enemy pawn stands ahead of it on either adjacent file. The bonus is 23 MG / 16 EG for a knight and 23 MG / 12 EG for a bishop.

### Rook Activity

| Term | Condition | MG | EG |
| --- | --- | ---: | ---: |
| Open file | No pawns on the file | 28 | 4 |
| Semi-open file | Only enemy pawns on the file | 11 | 15 |
| Seventh rank | White rook on rank 7 or black rook on rank 2 | 4 | 37 |

The file bonuses are mutually exclusive. The seventh-rank bonus stacks with either one. For example, a rook on a semi-open file on its seventh rank receives 15 MG / 52 EG before mobility and piece-square terms.

### Bishop Pair

A side with at least two bishops receives a single bonus of 20 MG / 55 EG.

### Opposite-Colored Bishops

When each side has one bishop, the bishops occupy opposite-colored squares and neither side has a knight, rook or queen, the engine multiplies the endgame score by 3/4 before blending. The middlegame score and tempo bonus are unchanged.

### King Safety (Middlegame Only)

#### Pawn Shield

While the opponent has a queen, the engine checks the king's file and each adjacent file. A friendly pawn one rank ahead contributes +8 cp. If that square exists but lacks a friendly pawn, the penalty is 17 cp. A friendly pawn two ranks ahead independently adds 6 cp. A file with only the farther pawn therefore scores −11 cp.

#### Enemy Attack Pressure

The king zone includes the king's neighboring squares and up to three squares two ranks ahead. Danger starts when at least two enemy pieces attack the zone. A pawn contributes 1 attack unit, a knight or bishop 2, a rook 3 and a queen 5. Each attacker contributes one more unit for every zone square it attacks beyond the first.

The penalty in cp is `units * units / 4 + 3 * attackers` using integer division. The engine halves the penalty if the attacking side has no queen, then caps it at 120 cp.

### Evaluation Flow

The evaluator applies these steps in order.

1. Piece loop (material + PSQT + phase)
2. Attack-map construction
3. Pawn structure evaluation (including passed pawns)
4. Piece mobility and outpost evaluation
5. Rook file and rank bonuses
6. Bishop pair bonus
7. Opposite-colored bishop scaling
8. King safety
9. Final tapered blend
10. Side-to-move adjustment and tempo bonus

Search handles fifty-move draws. The halfmove clock does not affect static evaluation.

### Side-to-Move Adjustment

The engine accumulates scores from White's perspective. It flips the sign if Black is to move and adds a **2 cp tempo bonus**.

```cpp
return (board.stm == WHITE ? score : -score) + tempo;
```

Before evaluation, search scores K vs K, K+B vs K and K+N vs K as draws for either side. The shortcut requires at most one non-king piece on the entire board and excludes pawns, rooks and queens.

---

## Static Exchange Evaluation (`see.h`)

```cpp
int see(const Board &board, Move move);
bool see_ge(const Board &board, Move move, int threshold);
```

Both functions take a legal move. `SEE::see()` estimates the material gain in centipawns for the mover. `SEE::see_ge()` answers whether that gain reaches the threshold and can stop as soon as the comparison is decided. Both leave the board unchanged.

| Piece | Pawn | Knight | Bishop | Rook | Queen |
| --- | ---: | ---: | ---: | ---: | ---: |
| Exchange value (cp) | 100 | 320 | 330 | 500 | 900 |

These fixed values are independent of the tapered evaluation. After the initial move, each side may stop or recapture on the destination square with its least valuable legal attacker. Ties use the lowest square index. Each vacated square can reveal a sliding attacker. The engine checks king safety after each candidate recapture, including moves along a pin ray and king captures. A legal king capture ends the exchange.

En passant removes the pawn from its actual square. The initial promotion uses the chosen piece, and recapturing pawns promote to queens. Castling scores zero. SEE cannot account for intermediate moves on other squares or positional compensation.

For example, a queen taking a pawn and immediately falling to an unanswered recapture scores `100 - 900 = -800` cp. If the only defender is pinned and cannot legally recapture, the same capture scores `+100` cp.

---

## Search (`search.h`)

Šaherator combines iterative deepening, negamax alpha-beta and principal variation search (PVS). Move ordering and selective pruning reduce the tree. Quiescence handles tactical continuations at the depth limit.

### Core Search Architecture

`UCI::Engine` owns the main `SearchWorker`, its `SearchControl`, a `HelperPool` and one `TT::Table`. Each worker searches its own copy of the root board.

| Component | Lifetime and ownership |
| --- | --- |
| `SearchState` in `search_state.h` | Per-worker node counter, root ply, depth, previous best move, evaluation stack, move ordering history and pawn correction history |
| `SearchControl` in `search_state.h` | Atomic stop and ponder flags shared with UCI, plus the time manager |
| `TT::Table` in `tt.h` | Persists between searches. All workers share the table. Resizing and clearing wait for every search to finish. |
| LMR table in `search.cpp` | Initialized once and read-only during search |

The recursive search, quiescence, PV extraction, root PVS and iterative deepening are methods of `SearchWorker`. The UCI worker calls `find_best_move()` to start the search.

```cpp
SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH,
                            HelperPool *pool = nullptr);
```

`MAX_SEARCH_DEPTH` (64) is the default iteration limit and the largest accepted `go depth` value. At 200 plies from the root or with two or fewer undo slots left, recursive search checks for terminal positions before falling back to static evaluation.

The worker follows this sequence.

1. If the root has no legal moves, the worker returns no move (`bestmove 0000`) and scores checkmate or stalemate.
2. On threefold repetition, a halfmove clock of at least 100, or [insufficient material](#repetition-and-draw-detection), return the first legal move and a draw score.
3. Probe the root tablebase through Fathom and return the move on a hit.
4. Probe the opening book and return the book move if it appears in the legal move list.
5. With one legal move, ordinary clock-based play returns it immediately. The worker scores terminal results after the move and otherwise reports the resulting static evaluation from the original side’s perspective. Fixed `movetime` and depth-only searches skip this shortcut.
6. Start iterative deepening.
7. Fall back to the first legal move if the search stopped before producing a result.
8. Use the second legal move in the PV as the ponder reply, if available.
9. The UCI wrapper observes the [ponder and infinite search rules](#search-integration) before returning, including on early exits.

The last completed iteration normally determines the move. See [root search](#root-search) for how the engine handles interruptions.

### Lazy SMP

With `Threads = 1`, the main worker runs alone and table accesses bypass synchronization. With more threads, the main worker handles terminal positions, root tablebase and book probes and the forced-move shortcut before starting helpers. Only the main worker manages the clock, reports iterations and chooses the final move.

`HelperPool` in `search_pool.h` and `search_pool.cpp` publishes the root position, legal moves and depth limit together. Each helper has a private board, evaluation stack, node counter, history and killers. All workers search the same position and exchange results through the transposition table. Helpers rotate the root list to vary tie-breaking and periodically skip intermediate depths on staggered schedules. They keep the first and final requested depths. Worker timing can change the search tree and the selected move.

The main worker requests helper cancellation when its search ends and waits for every helper before extracting the ponder reply. Helpers use a separate stop flag so ending an iteration sequence cannot release a pending UCI ponder or infinite search. Pool coordination uses a mutex and condition variables outside recursive search.

UCI depth, score and PV describe the main worker. Node counts and NPS include helper work. Helpers publish counts every 2,048 nodes and on completion, so live totals can lag by up to 2,047 nodes per active helper.

### Negamax Search

```cpp
int negamax(Board &board, int depth, int alpha, int beta);
```

`negamax()` calls `search_node()` with null moves enabled. Each regular search node follows this sequence.

1. `depth <= 0` goes straight to quiescence.
2. Insufficient material, repetition and 50-move draw checks.
3. At the board history or search ply limit, resolve mate and stalemate before using static evaluation.
4. Mate distance pruning.
5. Look up the TT entry and reuse a valid cached WDL score.
6. Probe Syzygy when eligible, then consider ordinary TT cutoffs if no WDL result is available.
7. Static evaluation, [pawn correction](#pawn-correction-history) and the improving flag, all skipped in check.
8. Reverse futility pruning, null move pruning, ProbCut, internal iterative reduction.
9. Move generation, ordering and the move loop.
10. Update pawn correction history when applicable and store the result in the transposition table.

A **PV node** has a window wider than one point. Regular search still uses the TT move for ordering at a PV node, but skips ordinary TT score cutoffs. The search is fail-soft, so the returned score can fall outside the window.

When the search can reach halfmove 99 (`halfmove + depth >= 99`), the [50-move safeguards](#repetition-and-draw-detection) take precedence over the usual pruning and reduction rules below.

The **improving** flag compares the corrected evaluation with the same side's evaluation two plies earlier. It stays false if either evaluation is unavailable. An improving position gets a higher late move pruning threshold and avoids one extra ply of late move reduction.

### Pawn Correction History

Suppose a position evaluates to +30 cp and a depth-7 search returns an exact score of +78 cp with a quiet best move. The difference is +48 cp. Starting from zero, the correction becomes `48 * 8 / 128 = 3` cp. If the same side later reaches a position with the same pawns and a raw evaluation of +40 cp, search uses +43 cp, assuming no intervening updates.

Each worker keeps 16,384 signed 16-bit entries per side (64 KiB total). The index uses the side to move and a hash of the white and black pawn bitboards. After a quiet knight move, the pawn hash stays the same and the lookup switches to the other side’s table. Capturing a pawn changes the pawn structure. Different pawn structures can also share an entry through a hash collision.

Main search uses the corrected score for pruning and the improving flag. Quiescence uses it for stand pat. Only main search updates the table.

- Skip positions in check, captures, promotions, mate scores and tablebase scores.
- For an exact score, use the difference between the search result and the **raw** evaluation.
- For an upper bound, update only if the bound is below the **corrected** evaluation. For a lower bound, update only if it is above. Both use the same raw evaluation to calculate the difference.

The target is the difference clamped to ±128 cp. Each update moves the entry toward the target by a fraction of `min(depth + 1, 16) / 128`. Entries retain fractions of a centipawn internally. Search reads whole centipawns.

Corrections persist between moves. `ucinewgame` clears them for every worker. They stay in memory and never change the compiled evaluation weights.

### Quiescence Search

```cpp
int quiescence(Board &board, int alpha, int beta);
```

At depth zero, quiescence reduces the horizon effect by exploring captures, promotions and legal check evasions.

- repetition and 50-move draw detection
- TT and tablebase probing
- stand-pat evaluation
- [capture ordering](#move-ordering) by the zero SEE threshold, then MVV-LVA and [capture history](#capture-history)
- SEE pruning for negative exchanges
- delta pruning when stand-pat plus the captured piece’s middlegame value and a 200 cp margin cannot exceed alpha

Both pruning rules spare check evasions, checking captures, promotions and the transposition table move. Quiescence uses `see_ge(board, move, 0)` once per ordinary non-hash capture and reuses the result from move ordering. Equal exchanges pass the SEE test.

When the side to move is **in check**, the engine skips stand-pat and generates all legal evasions. An empty move list means checkmate.

At halfmove 99, quiescence searches all legal moves without stand-pat, SEE pruning or delta pruning. A reversible move can draw or deliver mate. A pawn move or capture resets the clock and allows normal search to continue.

Outside check and below halfmove 99, the engine checks for stalemate before using stand-pat. If a pawn push or king move proves the position has a legal move, it skips full move generation. Otherwise it checks the full legal move list.

### Transposition Table

`TT::key(board, depth)` normally reuses the repetition key. At halfmove 80 or later it mixes in the exact halfmove clock. Regular search also uses the clock earlier if `halfmove + depth >= 99`, since quiescence searches all moves on the last ply before a draw. A node keeps the same key for its probe and store even if its depth is later reduced.

For example, clocks 2 and 4 share an entry at depth 10. Clocks 80 and 81 have separate keys. At clock 79 a depth-20 search uses the clock, while a depth-19 search uses the shared key. The threshold is a trade-off between reuse and clock sensitivity. Extensions can still reach beyond the nominal depth.

Each entry remains 16 bytes. A 512 MiB table holds 33,554,432 entries.

`TT::Table` indexes two-entry buckets by this key. `probe()` copies a hit into a caller-owned `TTEntry`. The copy stays valid if a subsequent store replaces the bucket.

In parallel mode 65,536 atomic flags protect groups of buckets, with both slots of a bucket covered by the same flag. A probe or store tries once to acquire the flag. If busy, a probe reports a miss and a store skips the update. This prevents partial reads during replacement without waiting in the recursive search. The flags are allocated separately from the shared hash budget only when helpers are enabled.

Bucket lookup, probing, storage and score conversions are defined inline in `tt.h`. Allocation and clearing live in `tt.cpp`.

The [Hash option](#uci-options) controls the shared table budget. It defaults to 16 MB and accepts 4–512 MB.

Each 16-byte entry contains six fields.

- position key
- best move
- score (16-bit)
- node flag (2 bits for exact / upper bound / lower bound)
- generation (6 bits, shared byte with the flag)
- search depth (8-bit)

Each bucket holds two adjacent entries (32 bytes). The engine rounds the bucket count down to a power of two so it can index the table with a bitmask. For example, `setoption name Hash value 100` allocates 64 MiB for 2,097,152 buckets.

#### Replacement Strategy

The main worker advances the generation once per iterative search before launching helpers. Probes and stores refresh matching entries. A shallower result for the same position preserves the deeper result.

For a new key, the table fills an empty slot first. When both slots are occupied it evicts the entry with the lower `depth - 4 * age` score, choosing slot 1 on a tie. Age counts generations since the last access modulo 64.

`TT::Table::resize()` allocates a replacement before discarding the old table. `TT::Table::clear()` keeps the allocation and resets its entries. On `ucinewgame`, the main worker clears the shared table once.

#### Uses

- score cutoffs on transposition hits
- move ordering
- extracting the principal variation and ponder move

Mate and tablebase scores are stored relative to the node and converted back when read. Regular search permits ordinary TT score cutoffs only at non-PV nodes with sufficient stored depth. Quiescence can use matching bounds even with a full window. See [Syzygy](#syzygy-endgame-tablebases) for WDL caching.

### Move Ordering

In regular search below the root, `Ordering::MovePicker` validates the hash move with `Attacks::is_legal()`. A hash cutoff usually saves tactical and quiet generation. Castling validation checks the available castles, and [ProbCut](#probcut) can prepare the tactical list before the picker runs.

If search continues, the picker generates captures and promotions or reuses the list from ProbCut. It defers losing captures and underpromotions. Normally it checks each killer individually before generating the remaining quiet moves. When pruning limits quiets to checks, the picker bypasses any remaining killer slots. Checking killers remain eligible through the quiet check generator.

The [quiet generators](#staged-move-generation) reuse the tactical stage’s checks and pins. The picker skips previously returned moves before scoring quiets. Equal scores can produce a different order from picking out of a full list.

Root search reuses its full legal list. Quiescence supplies captures and promotions except in check or at halfmove 99, when it supplies all legal moves.

Before pruning, the root and regular search use this order.

1. transposition table move
2. queen promotions (capturing a pawn ties with a quiet queen promotion)
3. captures with nonnegative SEE
4. killer moves
5. quiet moves by history score
6. losing captures
7. underpromotions

At the root, the previous iteration’s best move takes priority over the TT move. For ordinary captures, the base score combines SEE gain with a preference for the most valuable victim and least valuable attacker (MVV-LVA). [Capture history](#capture-history) adjusts the order within each group. The picker keeps the original score for [SEE pruning](#main-search-see-pruning).

In regular search below the root, the picker initially scores each ordinary non-hash capture using the victim’s value as an upper bound on SEE gain. The opponent can always decline a recapture. When a capture reaches the front of the list, the picker computes its exact SEE once. Losing captures move to the deferred group. If the score falls but the exchange remains nonnegative, the picker compares the updated score against the remaining bounds. A cutoff can therefore save SEE work on lower-ranked captures. The root scores all remaining captures when it reaches the tactical stage.

Quiescence skips killers and uses `see_ge(board, move, 0)` for ordinary non-hash captures. Winning and equal captures form one group, losing captures another. MVV-LVA and capture history order each group.

### History Heuristic

Each worker owns an `Ordering::History`. Quiet history uses the side to move, origin and destination. Continuation history pairs an earlier move with the current move, indexing each by colored piece and destination. Its 768 × 768 signed 16-bit entries use 1.125 MiB per worker.

The quiet move score adds the quiet history value, the continuation values from one and two plies back and half the value from four plies back. Lookups stop at null moves.

On a quiet beta cutoff, `record_cutoff()` updates both histories. The cutoff move receives a bonus of `min(depth * depth, 1600)`. Up to 64 earlier quiet moves receive the corresponding penalty. The update subtracts `entry * abs(bonus) / 16384` from the signed bonus to keep each entry bounded.

| Worker data | At the start of a search | On `ucinewgame` |
| --- | --- | --- |
| Killer moves | Clear | Clear |
| Quiet history | Halve each entry | Clear |
| Capture history | Halve each entry | Clear |
| Continuation history | Keep | Clear |
| [Pawn correction history](#pawn-correction-history) | Keep | Clear |

### Capture History

Each worker keeps a 9 KiB table of signed 16-bit scores indexed by the moving piece (including color), destination square and captured piece type. Two white knights capturing a pawn on e5 share an entry regardless of where they started.

When a capture causes a beta cutoff in the main move loop, it receives the same depth-based bonus as a quiet cutoff. Up to 32 earlier captures searched at that node receive the corresponding penalty. En passant counts as a pawn capture. Promotions and pruned moves are excluded.

The picker adds `history / 8` to the ordering score. The root and quiescence use the table without updating it. Capture history never moves a losing capture into the nonnegative SEE group.

### Killer Moves

Each ply stores up to two quiet moves that caused beta cutoffs. Captures and promotions are excluded. Search prioritizes these moves at other nodes on the same ply and clears the slots at the start of the next search.

### Reverse Futility Pruning

At non-PV nodes outside check, search can return early at depth 6 or less when `abs(beta) < Eval::TB_BOUND`. If `staticEval - 100 * depth >= beta`, search checks for stalemate. It returns zero for stalemate and `staticEval - 100 * depth` otherwise.

### Null Move Pruning

Applied in non-PV, non-check nodes with depth 3 or more, when beta is outside the mate and tablebase ranges, the static evaluation is at least beta and the side to move has non-pawn material.

The reduction is `3 + depth / 4 + min((eval - beta) / 200, 3)`.

After a null move fails high, search checks the original position for stalemate and returns zero if there are no legal moves. Otherwise it accepts the cutoff. A mate or tablebase score is never returned from a null move search (beta is returned instead). Two null moves in a row are not allowed.

### ProbCut

At non-PV nodes outside check with at least five plies left, search tries a raised threshold of `beta + 180` cp. The absolute value of beta must be more than 180 cp below the tablebase bound. A TT exact score or upper bound below the threshold at depth `depth - 3` or greater suppresses the probe.

Captures and promotions must pass `see_ge` with a minimum gain of `threshold - staticEval`. A candidate must reach the threshold in quiescence and again in a null-window search at child depth `depth - 4`. Success returns beta and attempts to store the raised threshold as a lower bound at parent depth `depth - 3`. A deeper entry for the same position takes precedence. Otherwise regular search reuses the tactical list and its check and pin information.

### Internal Iterative Reduction

At depth 6 or higher, search reduces depth by one ply if the side to move is outside check and the transposition table supplies no move.

### Main Search SEE Pruning

At depths 1 through 3, a non-PV node can skip a capture when its SEE gain is strictly below `-100 * depth` cp. The thresholds are −100, −200 and −300 cp respectively. A capture exactly at the threshold is searched. The search compares the original score, before capture history, against the threshold with the same MVV-LVA tie-break.

The root, first move, hash move, promotions, check evasions and moves that give check are exempt. Alpha must lie outside the mate and tablebase score ranges, and a previous move must have scored above the tablebase loss range. Quiescence uses its own zero threshold.

### Late Move Pruning, History Pruning and Futility Pruning

All three apply only to quiet, non-checking moves after the first move, at non-PV nodes outside check. They require a best score above the tablebase loss range. History and futility pruning also require alpha outside the decisive score ranges.

- **Late move pruning** at depth 6 or less skips quiet moves beyond `3 + depth²` (half that when not improving).
- **History pruning** at depth 3 or less skips non-killer quiet moves with a combined history score below `-4096 * depth`.
- **Futility pruning** at depth 3 or less skips quiet moves when `eval + 120 + 90 * depth <= alpha`.

Once late move or futility pruning rules out all remaining non-checking quiet moves, the picker generates only quiet checks or filters the unsearched part of the quiet list. It accounts for direct and discovered checks, including checks from castling. Deferred losing captures and underpromotions remain available. History pruning still considers individual moves.

### Late Move Reductions (LMR)

At depth 3 or higher, search can reduce quiet moves that do not give check. Reductions begin with the fourth move at non-PV nodes and the fifth at PV nodes. These are zero-based indices 3 and 4 in the move loop.

The base reduction comes from a logarithmic table of depth and move number. PV nodes and killer moves each reduce it by one ply. A non-improving position adds one ply. The combined history score can adjust the reduction by up to two plies in either direction. It never reduces the search below depth 1.

If a reduced search beats alpha, the engine repeats the null-window search at full depth. Independently, PVS uses a full-window re-search when the full-depth score falls strictly between alpha and beta. This can happen even without a reduction.

### Singular Extensions

Below the root, at depth 8 or higher, the first legal hash move can earn one extra ply. Its TT entry must supply an exact score or lower bound from at least `depth - 3`. The test excludes tablebase entries and scores near the decisive range. Extensions stop once the parent reaches twice the current iteration depth from the root.

Search tests the alternatives at half depth with a null window around `ttScore - 2 * depth`. Any alternative reaching that threshold rules out the extension. The restricted position bypasses TT cutoffs and stores, while its children use normal search. Giving check alone earns no extension.

### Aspiration Windows

Depth 1 uses a full window. Later iterations start 20 cp on either side of the previous score. If the score is at or below alpha, the engine lowers alpha and retries. If it reaches or exceeds beta, the engine raises beta and searches the move that failed high first.

The first retry widens the failed side by 20 cp. The widening step grows by half after each failure. Once the step exceeds 600 cp, the next pass uses a full window.

### Repetition and Draw Detection

At the root, search checks for checkmate and stalemate first. If a legal move exists, a third occurrence of the position, a halfmove clock of 100 or more, or insufficient material produces a depth-0 draw before tablebase and book probes. The engine still returns a legal move.

During search, a branch scores as drawn under any of these conditions.

- only the kings remain, optionally with a single bishop or knight in total
- a position repeats **inside the search tree** (a single repetition is treated as a draw)
- a position from before the root occurs for the third time (threefold repetition)
- the 50-move rule is reached (a checkmate delivered on that move still counts)

When `halfmove + depth >= 99`, regular search skips reverse futility, null move pruning, ProbCut, internal iterative reduction, quiet and SEE pruning, and late move reductions. Quiescence can reach the draw threshold from halfmove 99. Search also skips pawn correction updates in this range because the result can depend on the clock. Normal rules resume after a clock reset.

The repetition scan only looks back as far as the halfmove clock allows, stays inside the stored history, and does not cross null moves.

The [Zobrist key](#zobrist-hashing) distinguishes an en passant target only when it changes the legal moves.

### Mate and Tablebase Scores

Mate scores are stored as large bounded values and adjusted by `board.ply` so that faster mates are preferred. Tablebase wins and losses use a slightly lower base value, also adjusted by ply. The mate and tablebase thresholds each reserve `Board::MAX_PLY` plies below their respective base scores so both remain recognizable through the last undo slot.

UCI reports forced mates in moves relative to the root as `score mate N`. Other scores use `score cp N`.

In timed play outside pondering, a completed iteration can end the search early when `depth >= matePlies + 2` for a forced mate in either direction.

### Time Management Integration

Search checks the hard deadline during recursion and the soft deadline between iterations. See [time management](#search-time-management) for the limits and [root search](#root-search) for interrupted iterations.

### Iterative Deepening

Search starts at depth 1 and uses each completed iteration’s best move to order the next. The [UCI worker](#search-integration) reports the score and a validated principal variation of up to 32 plies.

### Root Search

```cpp
SearchResult search_root(Board &board, const MoveGen::MoveList &rootMoves,
                         int depth, int alpha, int beta);
```

The engine generates legal root moves once and uses them to [adjust the time budget](#position-complexity-adjustment). Each pass copies the list because move ordering changes it in place. The previous best move goes first when available. Otherwise the worker tries the TT move. The root loop does not store its result in the TT.

The first move gets the full search window. Later moves get a null window first. If a score falls strictly between alpha and beta, the worker searches that move again with the full window.

When a pass is interrupted, the worker chooses the first available result in this order.

1. A completed move from the interrupted pass that raised its starting alpha.
2. A move that failed high in an earlier aspiration pass at the same depth.
3. The last completed iteration.
4. The first legal root move if the search stopped before producing any result.

---

## Time Management (`timeman.h`)

UCI configures `TimeMan::TimeManager` before launching a search. The worker starts the budget clock at the root and calls `begin_iteration()` before each depth. After a completed iteration, it passes the depth, score swing, best move change and aspiration retry count in `IterationInfo`. The manager updates the soft deadline and predicts the next iteration duration. Search may retain a [partial result](#root-search) if interrupted.

### TimeControl

`TimeControl` holds the clocks (`wtime`, `btime`), increments (`winc`, `binc`), fixed move time (`movetime`), moves to the next time control (`movestogo`) and the `infinite` flag. UCI passes the depth limit and ponder flag separately. See [time control commands](#time-control-commands) for units and valid ranges.

### Time Allocation

```cpp
int allocate_time(const Board &board, const TimeControl &tc);
```

Infinite mode and depth-only searches have no time budget. For clock play, the function reserves 100 ms plus 2.5% of the remaining clock, capped at 2 seconds and limited to leave at least 1 ms available. The minimum allocation is 20 ms when the spendable time permits.

With no explicit `movestogo`, the material phase gives an estimated 40 moves remaining in the starting position and 18 in a simplified endgame. The base allocation divides the spendable clock by that estimate or by the supplied move count.

| Remaining clock | Fraction of increment |
| --- | ---: |
| Up to 10 seconds | 95% |
| Over 10 and up to 30 seconds | 90% |
| Over 30 and under 300 seconds | 75% |
| 300 seconds or more | 80% |

The increment contribution is capped at twice the base allocation. The total stays within the spendable clock.

Outside infinite mode, `movetime` overrides normal clock-based allocation.

### Position Complexity Adjustment

```cpp
int adjust_time_for_complexity(
    const Board &board,
    const TimeControl &tc,
    int allocatedMs,
    int legalMoves,
    int forcingMoves);
```

Each pair of legal moves above 24 adds 1% to the budget, up to 12%. Each capture or promotion adds 3%, up to 15%. A capture that promotes counts once. The combined bonus is capped at 25% and cannot consume the reserve.

Fixed `movetime` searches are not adjusted by this function.

### Search Time Management

In clock-based play, the complexity-adjusted allocation is the nominal budget.

- **Soft deadline.** Search starts with the nominal budget. From depth 2 onward, changes in the best move, score swings and aspiration re-searches can raise it to 115%, 140% or 170%. Three stable iterations reduce it to 75%. It never exceeds the hard deadline.
- **Hard deadline.** Search allows up to three times the nominal budget. The usual ceiling is a quarter of the remaining clock, but the ceiling never reduces the nominal budget. Search polls the clock every 2,048 nodes and between iterations, so a small overrun is possible.

For `go movetime`, both deadlines equal the requested time minus 5 ms when the request exceeds 10 ms. Shorter requests use the full amount. Search skips complexity and stability adjustments in this mode.

### Iteration Time Prediction

Search monitors the duration of completed iterations and estimates the time required for the next one.

The growth estimate starts at 2.5. When the previous iteration lasted at least 2 ms, the engine combines 65% of the old estimate with 35% of the latest duration ratio and clamps the result to 1.2–3.5.

Search skips the next iteration if elapsed time plus 40% of its predicted cost reaches the soft deadline. Fixed `movetime` searches bypass this prediction. Depth limits, mate detection and explicit stops still apply.

### Pondering Integration

Pondering suspends both clock deadlines.

The engine ignores `ponderhit` unless it is pondering. On a valid `ponderhit`, search restores the nominal soft deadline in clock mode, restarts the budget clock and then clears the pondering flag. The hard limit stays unchanged. The timing regression test lets the original budget expire during pondering and verifies that the restarted budget is available before it expires again. UCI `time`, `nodes` and `nps` cover the entire search, including time spent pondering.

---

## Development Roadmap

These are proposed experiments. Search and evaluation changes will need separate strength tests.

### Search efficiency

- Prefetch transposition table buckets.
- Try staged move generation in quiescence.
- Update material and piece-square scores incrementally.
- Cache pawn evaluation by pawn structure.
- Extend quiet check detection to a general `gives_check()` helper.

### Search strength

- Test razoring at shallow depths.
- Split quiet moves into groups by history score.
- Tune aspiration windows and re-search margins.
- Test extensions for recaptures and passed pawn pushes.
- Tune pruning margins and late move reductions with SPRT.

### Evaluation

- Evaluate backward pawns and refine other pawn structure terms.
- Detect hanging pieces.
- Improve king safety evaluation.
- Build an NNUE training pipeline and integrate incremental inference.
- Explore SIMD inference, king buckets and material-dependent output buckets.

### Time management

- Track clock usage across moves.
- Improve tactical complexity estimates.
- Account for the evaluation when allocating time.
- Refine detection of root move instability.
