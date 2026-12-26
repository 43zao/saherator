# Šaherator engine documentation

[Board](#board-representation-boardh) · [Move generation](#move-generation-movegenh) · [Attacks](#attacks-and-legal-move-generation-attacksh) · [UCI](#uci-support-ucih) · [Opening book](#opening-book-support) · [Syzygy](#syzygy-endgame-tablebases) · [Evaluation](#evaluation-evalh) · [SEE](#static-exchange-evaluation-seeh) · [Search](#search-searchh) · [Transposition table](#transposition-table) · [Move ordering](#move-ordering) · [Time management](#time-management-timemanh)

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
| `Saherator::Ordering` | Move scoring, selection, killer moves, quiet history and continuation history |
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

- `set_bit()` → sets a bit on a square
- `clear_bit()` → clears a bit on a square
- `bit_scan_forward()` → finds least significant bit
- `bit_scan_reverse()` → finds most significant bit
- `pop_lsb()` clears the least significant set bit and returns its square index. The input must be nonzero.
- `bit_count()` → returns number of set bits

These rely on compiler intrinsics (`__builtin_ctzll`, `__builtin_popcountll`, etc.) for speed.

### Random Number Generation

Includes a lightweight `rand64()` function used for generating 64-bit pseudo-random numbers.

This is primarily intended for things like Zobrist hashing and other hashing-related systems inside the engine.

---

## Board Representation (`board.h`)

| Structure | Purpose |
| --- | --- |
| `pieces[12]` | One bitboard per piece and color for move generation and attacks |
| `piece_at[64]` | Direct square lookup by piece ID or `EMPTY` |
| `occ[3]` | White, black and combined occupancy |

### Board State

- side to move (`stm`)
- fullmove counter
- halfmove counter
- castling rights
- en passant square
- Zobrist hash
- undo stack
- current ply depth

### Undo System

Moves are fully reversible through `Board::undoStack`, which holds 1,024 `Undo` entries.

Each entry saves the previous Zobrist key, move, moving piece, captured piece, castling rights, en passant target and halfmove clock.

The halfmove clock is reset by pawn moves, captures and promotions (including quiet promotions).

Search, perft and the reference move generator use `make_move()` and `unmake_move()` to traverse the tree.

### FEN Support

- `init_from_fen()` checks the position on a temporary board. If parsing fails, it returns `false` and preserves the board, Zobrist key and undo history.
- `to_fen()` exports the current board state.
- `reset()` clears the board and resets counters and rights. Use `init_from_fen(STARTFEN)` for the initial chess position.

### Zobrist Hashing

The key combines the piece-square keys, castling rights, en passant availability and side to move using XOR.

Search uses the Zobrist key for repetition detection and transposition table lookups. The halfmove and fullmove counters are excluded.

After a double pawn push or FEN import, the board retains an en passant target if an opposing pawn is adjacent to the pushed pawn. The engine hashes the target only if at least one capture leaves the moving side’s king safe. For instance, a pinned pawn can leave a target in the FEN without changing the repetition key. Polyglot uses its own [hashing rules](#position-and-move-handling).

Call `MoveGen::init_movegen()` before loading positions so the attack tables are available for this check.

### Null Move Support

`make_null_move()` and `unmake_null_move()` have been implemented for use in null move pruning within search.

---

## Move Generation (`movegen.h`)

The `movegen` module provides pseudo-legal generation and attack tables. Use `Attacks::generate_legal_fast()` from [attacks.h](../include/attacks.h) for legal moves.

### Precomputed Attack Tables

Call `MoveGen::init_movegen()` once to precompute pawn pushes, pawn attacks, reverse pawn attacks, knight moves, king moves and sliding attack tables.

### Magic Bitboards

Bishops and rooks use magic bitboards. Queens combine both attack patterns.

1. Mask relevant occupancy bits
2. Multiply by magic number
3. Shift result
4. Lookup attack table entry

This is significantly faster than brute-force ray tracing.

### Incremental Updates

Making and unmaking a move updates the affected piece bitboards and mailbox squares directly. `update_occupancies()` then recomputes both colors’ occupancy masks from the twelve piece bitboards and combines them.

### Legacy Attack Detection

The reference generator uses `square_attacked()` for castling and king safety. Perft also uses it to count checks. Search calls `Attacks::is_in_check()`, which uses `Attacks::attackers_to()`.

### Legacy Legal Move Generation

The reference generator `generate_legal()` calls `generate_pseudo_legal()`, makes each candidate move, checks king safety and unmakes the move. Tests compare this move list with the one from `Attacks::generate_legal_fast()`, which search and [perft](#perft) use.

---

## Attacks and Legal Move Generation (`attacks.h`)

This module extends the move generation system with **precomputed attack analysis and legality helpers**.

The fast generator computes checks, pins and attacked squares before filtering candidate moves.

### Attack Detection

```cpp
U64 attackers_to(const Board &board, int sq, U64 occ, Color side);
```

Returns a bitboard of all pieces of a given side attacking a square.

### Check Detection

```cpp
bool is_in_check(const Board &board);
```

Returns whether the current side to move is in check.

Internally uses `attackers_to()` on the king square.

### Generation State (`GenState`)

This structure stores **precomputed board state information** used during move generation.

It avoids recomputing expensive bitboard queries repeatedly.

- `us / them` → side information
- `kingSq` → king position
- `occ` → full occupancy bitboard
- `usOcc / themOcc` → side occupancies
- `checkers` → pieces currently giving check
- `pinned` → pinned pieces for the side
- `danger` covers enemy attacks with the moving king removed from occupancy.
- `checkMask` → squares that can block or capture a checker
- `pinRay[64]` restricts each pinned piece to the segment from its king to the pinning slider.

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

---

#### Captures and Promotions

```cpp
void generate_captures(const Board &board, MoveGen::MoveList &list,
                       bool includeQuietPromotions = false);
```

By default this generates only legal captures. Quiescence enables quiet promotions as well, including all three underpromotions.

---

## UCI Support (`uci.h`)

The Šaherator engine supports the Universal Chess Interface protocol, which allows it to communicate with GUI clients such as Arena Chess GUI, Cute Chess, or Lichess bot integrations.

`UCI::Engine` owns the current position, UCI options, transposition table, main search worker, helper pool, search control, search thread and output mutex. Each search or perft run takes a copy of the position. The destructor stops and joins any active search before releasing those resources. The opening book and tablebase modules keep their process-wide state.

### Commands

- `uci`
- `setoption`
- `isready`
- `ucinewgame`
- `position (startpos / fen ...) (moves ...)`
- `go (perft / depth / movetime / time control / movestogo / infinite / ponder)`
- `ponderhit`
- `test`
- `d`
- `stop`
- `quit`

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

The transposition table is allocated dynamically at startup using the default hash size. Changing `Hash` stops an active search, resizes the table and clears its previous contents. If the requested allocation fails, the previous table is retained.

The engine loads the selected opening book at startup. Use `setoption name BookFile value <empty>` to unload the current book. In an embedded build, `setoption name BookFile value <embedded>` selects the compiled-in book again. A relative file path is tried from the current working directory, its parent directory, and the project source directory. If the book cannot be loaded, the engine continues with normal search and reports a load error when `BookFile` is changed through UCI.

Startup initializes Fathom silently. Changing `SyzygyPath` stops any active search and reports the largest supported piece count on success. Use `<empty>` to disable probing.

The debug command `d` prints the board and its FEN.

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

### Self-tests and benchmarks

Send `test` to stop any current search or perft and run the suite synchronously. It checks startup tables, board state and undo, move generation, perft statistics, evaluation, SEE, ordering, transposition tables, time controls, search, Lazy SMP, Polyglot and Syzygy. The tests use private boards, workers and hash tables. They temporarily disable book moves during search and restore the original `OwnBook` setting.

Each group reports `PASS`, `FAIL` or `SKIP`. The last line starts with `info string test PASS` or `info string test FAIL` and gives the counts. A live book probe needs an enabled book with a starting position entry. The live Syzygy test needs KQvK WDL and DTZ files and is skipped when Syzygy is unavailable.

The `info string bench` lines report nodes, elapsed milliseconds and NPS. Perft uses startpos at depth 5 and Kiwipete at depth 4. The search benchmark uses three positions at depth 10 with one thread and a fresh 4 MB hash table for each position. Speed is informational and varies with hardware and system load.

To also check the UCI process, run `python3 tests/test_uci.py /path/to/Saherator`. This standard-library script runs the built-in suite, checks protocol responses, rejected commands, position preservation and cancellation, and exits with a nonzero status on failure.

### Perft

Run `go perft <depth>` with a positive depth no greater than the number of free undo slots. The worker counts a copy of the position while the UCI loop continues answering commands such as `isready`. Each root move prints as soon as its count finishes. The final summary includes nodes, captures, en passant captures, castles, promotions, checks, elapsed time and NPS. Wait for the `Time:` line before starting another run. Sending `stop`, another `go`, `ucinewgame` or `quit` during the count cancels it and prints `info string perft interrupted` without a final summary. Completed move lines remain visible.

These checks matched Stockfish for every root move.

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

Each completed iteration produces a UCI `info` line.

`info depth <d> score cp <n> time <ms> nodes <n> nps <n> pv <moves...>`

Forced mates are reported as `score mate <n>` (negative when the engine is being mated). The principal variation is rebuilt from the transposition table and validated move by move.

The worker passes a `SearchInfo` record to the UCI callback after each completed iteration or early root result. UCI formats scores, PVs and timing information. The callback uses the same output mutex as command replies and flushes each line.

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

All numeric parameters must be whole decimal integers. `movetime` and `movestogo` must be positive. Clocks and increments can be zero. A zero clock for the side to move gets the minimum time budget. Missing values, overflow and out-of-range values produce an `info string` message and leave any running search in progress.

A `go` command without a depth, `movetime` or remaining clock is treated as `go infinite`.

The parsed time control is passed to the search module and used by the time manager to calculate the initial search budget.

The time manager retains the initial budget for use when pondering ends.

### Pondering

With `Ponder` enabled, `go ponder` suspends clock cutoffs. Supply clock values for timed play after [ponderhit](#pondering-integration). A bare `go ponder` also sets infinite mode.

### Thread Management

Search runs independently of the UCI command loop. The main search worker runs on a separate thread for each `go`. With `Threads = N`, the [helper pool](#lazy-smp) keeps N − 1 additional threads asleep between searches. The UCI command loop is outside this count.

Changing `Threads` stops and joins the current search before rebuilding the helper pool. Invalid counts leave the setting unchanged. If helper creation fails, the engine releases the partial pool and falls back to one search thread.

The main thread signals the worker through an atomic stop flag. UCI replies use the output mutex described in [search integration](#search-integration).

When a new search starts, any previous search is stopped and joined first.

The `stop` command also stops and joins the active search thread, ensuring that the engine finishes the current search operation before continuing.

The search stop flag is re-armed by `Search::SearchControl::prepare()`, which `go` calls on the UCI thread after the previous search has been joined and before the new worker is started. This means a `stop` that arrives immediately after `go` cannot be lost.

On `ucinewgame` the active search stops, the board resets, the shared table clears once and every worker clears its killer moves and history. Both `quit` and end of input stop the active search before shutdown.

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

The `opening_book.h` / `opening_book.cpp` module reads Polyglot opening books (`.bin` files) and handles book loading, Polyglot position hashing, move conversion, and weighted move selection independently of the engine's normal Zobrist hash and packed move format.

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

For a matching position, the module ignores zero-weight or illegal book moves and makes a random weighted choice among the remaining legal moves. If there is no matching position or no usable move, search proceeds normally.

### Search Behavior

At the beginning of `Search::SearchWorker::find_best_move()`, after the root tablebase probe and before iterative deepening, the engine probes the book. If the book returns a move that is also among the position's legal moves, it returns that move immediately. If book use is disabled, the position has no usable entry, or the move is not legal, the normal search runs.

### Runtime Book Selection through UCI

Changing `BookFile` replaces the selected book. Setting `OwnBook` to `false` leaves its entries in memory.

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

`SAHERATOR_OPENING_BOOK_FILE` defaults to `${PROJECT_SOURCE_DIR}/opening-book/komodo.bin`. When embedding is enabled, CMake checks that the file exists and contains complete 16-byte records, then generates a header in the build directory containing the book bytes. The executable loads that data when `BookFile` is `<embedded>`, so the `.bin` file is only needed at build time. `BookFile` can still be changed through UCI to use an external book instead. Configure again after changing the input book so the generated embedded data is refreshed.

---

## Syzygy Endgame Tablebases

Šaherator always links Fathom. The default `SyzygyPath` is empty. Set it at runtime in any build, or configure with `-DSAHERATOR_ENABLE_SYZYGY=ON` to start with `<project-root>/tablebases/syzygy-3-5` from the build-time source checkout. Tablebase files stay external and are ignored by Git. Use an absolute path when moving the executable or launching from a different working directory.

Set the UCI option to the directory containing the `.rtbw` (WDL) and `.rtbz` (DTZ) files.

```text
setoption name SyzygyPath value tablebases/syzygy-3-5
```

Use `setoption name SyzygyPath value <empty>` to disable tablebases. A colon-separated path list is supported on Unix-like systems. Use semicolons on Windows when combining directories.

At the root, Fathom can probe even in check. A successful probe supplies a legal move and a win, draw or loss result, using DTZ data to account for the fifty-move rule. Castling rights, too many pieces or missing required files prevent a hit.

Inside regular search and quiescence, WDL probes additionally require a zero halfmove clock and a side to move that is out of check. Wins and losses receive decisive scores adjusted by ply. Cursed wins and blessed losses count as draws.

Search stores successful WDL probes as exact entries at depth 101. A matching entry can avoid another probe when [transposition table](#transposition-table) cutoffs are allowed.

Fathom is included under its MIT license in `third_party/fathom`. The Syzygy files themselves remain a separate user-managed download.

---

## Evaluation (`eval.h`)

`Eval::evaluate()` scores a position in centipawns (cp) from the perspective of the side to move. It computes separate middlegame (MG) and endgame (EG) scores and blends them according to the remaining pieces.

### Texel Tuning

The piece-square tables and positional weights are based on a Texel fit using 1,009,936 training positions and 113,755 validation positions from depth-10 self-play. Games were split before fitting so that positions from the same game stayed together. The training target combined 60% game result with 40% calibrated search score, both from White's perspective. Validation measured prediction error against game results alone.

Material values and the king attack weights stayed fixed during fitting. Several positional weights were adjusted afterward. The tables below describe the current engine.

### Material + Piece-Square Tables (PSQT)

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

The king zone includes the king's neighboring squares and up to three squares two ranks ahead. Danger starts when at least two enemy pieces attack the zone. Their attack units depend on piece type and the number of squares hit. The penalty grows quadratically with total attack units, is halved if the attacker has no queen and is capped at 120 cp.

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

### Side to Move Adjustment

The engine accumulates scores from White's perspective. It flips the sign if Black is to move and adds a **2 cp tempo bonus**.

```cpp
return (board.stm == WHITE ? score : -score) + tempo;
```

### Evaluation Roadmap

- backward pawn evaluation
- hanging-piece detection
- more advanced pawn structure evaluation
- further king safety improvements

A static insufficient-material draw rule (bare kings or a lone minor piece) was tried and measured about -10 Elo in SPRT, so it was removed.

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
| `SearchState` in `search_state.h` | Per-worker node counter, root ply, depth, previous best move, evaluation stack and ordering history |
| `SearchControl` in `search_state.h` | Atomic stop and ponder flags shared with UCI, plus the time manager |
| `TT::Table` in `tt.h` | Persists between searches. All workers share the table. Resizing and clearing wait for every search to finish. |
| LMR table in `search.cpp` | Initialized once and read-only during search |

The recursive search, quiescence, PV extraction, root PVS and iterative deepening are methods of `SearchWorker`. Its entry point is

```cpp
SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH,
                            HelperPool *pool = nullptr);
```

`MAX_SEARCH_DEPTH` (64) is the default iteration limit and the largest accepted `go depth` value. Recursive search separately guards against reaching 200 plies from the root or exhausting the board history.

The worker follows this sequence.

1. If the root has no legal moves, a null move is returned with a mate or stalemate score.
2. Root tablebase probe (Fathom). A hit returns the tablebase move immediately.
3. Opening book probe. The book move must be among the legal moves, otherwise it is ignored.
4. With one legal move, ordinary clock-based play returns it immediately. Fixed `movetime` and depth-only searches skip this shortcut.
5. Iterative deepening (see below).
6. If no iteration produced a move (search stopped almost instantly), the first legal move is returned instead of a null move.
7. The ponder move is taken from the principal variation and validated against the legal moves.
8. The UCI wrapper observes the [ponder and infinite search rules](#search-integration) before returning, including on early exits.

The search returns the best result found, which is normally the last completed iteration (see **Root Search** for when a partial iteration is used).

### Lazy SMP

With `Threads = 1`, the main worker runs alone and table accesses bypass synchronization. With more threads, the main worker handles terminal positions, root tablebase and book probes and the forced-move shortcut before starting helpers. Only the main worker manages the clock, reports iterations and chooses the final move.

`HelperPool` in `search_pool.h` and `search_pool.cpp` publishes the root position, legal moves and depth limit together. Each helper has a private board, evaluation stack, node counter, history and killers. All workers search the same position and exchange results through the transposition table. Helpers rotate the root list to vary tie-breaking and periodically skip intermediate depths on staggered schedules. They keep the first and final requested depths. Worker timing can change the search tree and the selected move.

The main worker requests helper cancellation when its search ends and waits for every helper before extracting the ponder reply. Helpers use a separate stop flag so ending an iteration sequence cannot release a pending UCI ponder or infinite search. Pool coordination uses a mutex and condition variables outside recursive search.

UCI depth, score and PV describe the main worker. Node counts and NPS include helper work. Helpers publish counts every 2,048 nodes and on completion, so live totals can lag by up to 2,047 nodes per active helper.

### Negamax Search

```cpp
int negamax(Board &board, int depth, int alpha, int beta);
```

`negamax()` calls the recursive `search_node()` with null moves enabled. The recursive function tracks whether the previous move was a null move.

- alpha-beta pruning with PVS
- transposition table cuts (non-PV nodes only)
- tablebase probing
- mate distance pruning
- reverse futility pruning
- null move pruning
- internal iterative reduction
- SEE pruning for shallow losing captures
- late move pruning and futility pruning
- singular extensions
- late move reductions (LMR)
- repetition + 50-move rule detection

Each regular search node follows this sequence.

1. `depth <= 0` goes straight to quiescence.
2. Guards against exceeding the board history or search ply limits.
3. Repetition and 50-move draw checks.
4. Mate distance pruning.
5. Transposition table probe.
6. Tablebase probe.
7. Static evaluation (skipped when in check) and the "improving" flag.
8. Reverse futility pruning, null move pruning, internal iterative reduction.
9. Move generation, ordering and the move loop.
10. Transposition table store.

A node is a **PV node** when its window is wider than one point. Pruning and TT cutoffs are generally disabled in PV nodes to keep exact scores and principal variations intact.

In fail-soft search, nodes can return the best score found even when it lies outside the window.

The "improving" flag is true when the static evaluation is higher than it was two plies earlier. It makes pruning and reductions slightly more or less aggressive.

### Quiescence Search

```cpp
int quiescence(Board &board, int alpha, int beta);
```

At depth zero, quiescence reduces the horizon effect by exploring captures, promotions and legal check evasions.

- repetition and 50-move draw detection
- TT and tablebase probing
- stand-pat evaluation
- capture ordering by SEE sign, then MVV-LVA
- SEE pruning for negative exchanges
- delta pruning when stand-pat plus the captured piece’s middlegame value and a 200 cp margin cannot exceed alpha

Both pruning rules spare check evasions, checking captures, promotions and the transposition table move. Quiescence uses `see_ge(board, move, 0)` once per ordinary non-hash capture and reuses the result from move ordering. Equal exchanges pass the SEE test.

When the side to move is **in check**, the engine skips stand-pat and generates all legal evasions. An empty move list means checkmate.

Outside check, the engine checks for stalemate before using stand-pat. If a pawn push or king move proves the position has a legal move, it skips full move generation. Otherwise it checks the full legal move list.

### Transposition Table

`TT::Table` indexes two-entry buckets by Zobrist key. `probe()` copies a hit into a caller-owned `TTEntry`. The copy stays valid if a subsequent store replaces the bucket. In parallel mode 65,536 atomic flags protect groups of buckets, with both slots of a bucket covered by the same flag. A probe or store tries once to acquire the flag. If busy, a probe reports a miss and a store skips the update. This prevents partial reads during replacement without waiting in the recursive search. The flags are allocated separately from the shared hash budget only when helpers are enabled.

Bucket lookup, probing, storage and score conversions are defined inline in `tt.h`. Allocation and clearing live in `tt.cpp`.

The table is allocated at startup and its size can be configured through the `Hash` UCI option.

Supported sizes range from **4 MB to 512 MB**, with a default of **16 MB**.

Each 16-byte entry contains six fields.

- position key
- best move
- score (16-bit)
- node flag (2 bits for exact / upper bound / lower bound)
- generation (6 bits, shared byte with the flag)
- search depth (8-bit)

Entries are grouped into **buckets of two adjacent slots** inside the same array.

The total number of entries depends on the allocated memory and the size of `TTEntry`. The number of buckets is rounded down to a power of two, allowing fast indexing through a bitmask. For example, requesting 100 MB yields 64 MiB of entries.

#### Replacement Strategy

The main worker advances the generation once per iterative search before launching helpers. Probes and stores refresh matching entries. A shallower result for the same position preserves the deeper result.

For a new key, the table fills an empty slot first. When both slots are occupied it evicts the entry with the lower `depth - 4 * age` score, choosing slot 1 on a tie. Age counts generations since the last access modulo 64.

The table is resized through `TT::Table::resize()`. Resizing allocates a new table and replaces the previous allocation. Existing entries are discarded when the table is resized.

`TT::Table::clear()` clears all entries without changing the allocated size.

`Search::SearchWorker::new_game()` clears the transposition table, killer moves and history. It is called on `ucinewgame`.

#### Uses

- pruning repeated positions (non-PV nodes)
- move ordering
- extracting the principal variation and ponder move

Mate and tablebase scores are stored relative to the node and converted back when read. Regular search permits score cutoffs only at non-PV nodes with sufficient stored depth. Quiescence can use matching bounds even with a full window. See [Syzygy](#syzygy-endgame-tablebases) for WDL caching.

### Move Ordering

`Ordering::MovePicker` selects from a generated legal list. It first checks whether the hash move is present. If that move cuts off, the picker skips all remaining scoring. Otherwise it partitions captures and promotions by score, keeping quiet moves between the two tactical groups. Quiet history scoring waits until the good tactical moves and killers have been tried.

Regular search uses full SEE. Quiescence uses a zero-threshold exchange test and skips the killer stage. Both reuse tactical scores for pruning.

The engine tries moves in descending priority.

1. transposition table move
2. queen promotions (capturing a pawn ties with a quiet queen promotion)
3. winning captures, then equal captures
4. killer moves
5. quiet moves by history score
6. losing captures
7. underpromotions

At the root and in regular search, ordinary captures within each group are sorted by descending SEE gain. MVV-LVA breaks ties. Shallow non-PV nodes may also [prune losing captures](#main-search-see-pruning). At the root, the previous iteration’s best move takes the hash move’s priority when available.

Killer moves are stored per ply.

### History Heuristic

Each worker owns an `Ordering::History`. The quiet table is indexed by side, origin and destination. A separate 768 × 768 table of signed 16-bit values (1.125 MiB per worker) pairs earlier and current moves by colored piece and destination. The quiet score adds continuation scores from one and two plies back, plus half the score from four plies back. Lookups stop at null moves. `record_cutoff()` updates the killers and both history tables together. The hot path is inline in `ordering.h`, while `ordering.cpp` handles clearing and aging.

- Quiet moves that cause a beta cutoff receive a bonus (depth², capped).
- On a quiet cutoff, up to 64 earlier quiet moves receive the same amount as a malus.
- Updates use gravity normalization so values stay bounded.
- Between searches the quiet table is halved. Continuation scores persist until the next game.

### Killer Moves

Each ply stores up to two quiet moves that caused beta cutoffs. Captures and promotions are excluded. Search prioritizes these moves at other nodes on the same ply and clears the slots at the start of the next search.

### Reverse Futility Pruning

Applied in non-PV, non-check nodes at depth 6 or less, when beta is not a mate/tablebase score.

If the static evaluation exceeds beta by `100 * depth`, the node returns `eval - margin` without searching.

Used to avoid spending time on positions that are already evaluated as significantly better than the opponent can tolerate.

### Null Move Pruning

Applied in non-PV, non-check nodes with depth 3 or more, when beta is outside the mate and tablebase ranges, the static evaluation is at least beta and the side to move has non-pawn material.

The reduction is `3 + depth / 4 + min((eval - beta) / 200, 3)`.

If the null move search still fails high, the node is cut off. A mate or tablebase score is never returned from a null move search (beta is returned instead). Two null moves in a row are not allowed.

### Internal Iterative Reduction

At depth 6 or higher, search reduces depth by one ply if the side to move is outside check and the transposition table supplies no move.

### Main Search SEE Pruning

At depths 1 through 3, a non-PV node can skip a capture when its SEE gain is strictly below `-100 * depth` cp. The thresholds are −100, −200 and −300 cp respectively. A capture exactly at the threshold is searched. The search reuses the ordering score, comparing it against the threshold with the same MVV-LVA tie-break.

The root, first move, hash move, promotions, check evasions and moves that give check are exempt. Alpha must lie outside the mate and tablebase score ranges, and a previous move must have scored above the tablebase loss range. Quiescence uses its own zero threshold.

### Late Move Pruning, History Pruning and Futility Pruning

All three apply only to quiet, non-checking moves after the first move, at non-PV nodes outside check. They require a best score above the tablebase loss range. History and futility pruning also require alpha outside the decisive score ranges.

- **Late move pruning** at depth 6 or less skips quiet moves beyond `3 + depth²` (half that when not improving).
- **History pruning** at depth 3 or less skips non-killer quiet moves with a combined history score below `-4096 * depth`.
- **Futility pruning** at depth 3 or less skips quiet moves when `eval + 120 + 90 * depth <= alpha`.

### Late Move Reductions (LMR)

Moves searched later in move ordering are searched at reduced depth.

A move qualifies for a reduction under the following conditions.

- not a capture or promotion
- does not give check
- depth 3 or more
- move index 3 or later (4 or later in PV nodes)

The base reduction comes from a logarithmic table of depth and move number. It is reduced in PV nodes, for killer moves and for moves with a good history score, and increased when the position is not improving. It never reduces the search below depth 1.

If a reduced search beats alpha, the engine repeats the null-window search at full depth. Independently, PVS uses a full-window re-search when the full-depth score falls strictly between alpha and beta. This can happen even without a reduction.

### Singular Extensions

Below the root, at depth 8 or higher, the first legal hash move can earn one extra ply. Its TT entry must supply an exact score or lower bound from at least `depth - 3`. The test excludes tablebase entries and scores near the decisive range. Extensions stop once the parent reaches twice the current iteration depth from the root.

Search tests the alternatives at half depth with a null window around `ttScore - 2 * depth`. Any alternative reaching that threshold rules out the extension. The restricted position bypasses TT cutoffs and stores, while its children use normal search. Giving check alone earns no extension.

### Aspiration Windows

At the root, each iteration after the first starts with a narrow window (±20) around the previous score.

- if the score is at or below alpha, alpha is lowered and the root is re-searched
- if the score is at or above beta, beta is raised and the root is re-searched (the proven move is searched first)
- the window grows on every failure, up to a full window
- otherwise the result is accepted

This improves efficiency in stable positions.

### Repetition & Draw Detection

Search scores a branch as drawn under any of these conditions.

- a position repeats **inside the search tree** (a single repetition is treated as a draw)
- a position from before the root occurs for the third time (three-fold repetition)
- the 50-move rule is reached (a checkmate delivered on that move still counts)

The repetition scan only looks back as far as the halfmove clock allows, stays inside the stored history, and does not cross null moves.

The [Zobrist key](#zobrist-hashing) distinguishes an en passant target only when it changes the legal moves.

### Mate and Tablebase Scores

Mate scores are stored as large bounded values and adjusted by `board.ply` so that faster mates are preferred. Tablebase wins and losses use a slightly lower base value, also adjusted by ply.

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

The root loop performs four tasks.

- copying the legal root moves generated once at the start of the search
- ordering with the previous iteration's best move first (the root is never stored in the TT)
- PVS with a full window for the first move and a null window for later moves, followed by a full-window re-search when needed
- evaluating each root move via negamax

A **partially completed iteration** is used when search is stopped mid-iteration, but only if it found a move that genuinely beat the window, or if an earlier aspiration pass already proved a move. Otherwise the previous iteration's result is kept.

Search generates the legal root list once and shares it with time management for the complexity adjustment. Each depth and aspiration retry copies the legal moves before ordering them so the main worker starts every pass in the original order.

### Search Roadmap

- transposition table prefetching
- staged move generation
- tuning of pruning and reduction margins
- razoring
- neural evaluation integration

---

## Time Management (`timeman.h`)

This module handles how much time the engine should spend per move based on UCI time controls and the characteristics of the current position.

UCI configures `TimeMan::TimeManager` before launching a search. The worker starts the budget clock at the root and calls `begin_iteration()` before each depth. After a completed iteration, it passes the depth, score swing, best move change and aspiration retry count in `IterationInfo`. The manager updates the soft deadline and predicts the next iteration duration. Search may retain a [partial result](#root-search) if interrupted.

### TimeControl

```cpp
struct TimeControl {...};
```

Represents time data from UCI `go` command.

- remaining time for both sides (`wtime / btime`)
- increment for both sides (`winc / binc`)
- fixed move time (`movetime`)
- moves remaining until the next time control (`movestogo`)
- whether the search is infinite (`infinite`), set by `go infinite` or a bare `go`

### Time Allocation

```cpp
int allocate_time(const Board& board, const TimeControl& tc);
```

The function reserves 100 ms plus 2.5% of the remaining clock, capped at 2 seconds and limited to leave at least 1 ms available. The minimum allocation is 20 ms when the spendable time permits.

With no explicit `movestogo`, the material phase gives an estimated 40 moves remaining in the starting position and 18 in a simplified endgame. The base allocation divides the spendable clock by that estimate or by the supplied move count.

| Remaining clock | Fraction of increment |
| --- | ---: |
| Up to 10 seconds | 95% |
| Over 10 through 30 seconds | 90% |
| Over 30 and under 300 seconds | 75% |
| 300 seconds or more | 80% |

The increment contribution is capped at twice the base allocation. The total stays within the spendable clock.

If `movetime` is set, it overrides normal clock-based allocation.

### Position Complexity Adjustment

```cpp
int adjust_time_for_complexity(
    const Board& board,
    const TimeControl& tc,
    int allocatedMs,
    int legalMoves,
    int forcingMoves
);
```

Each pair of legal moves above 24 adds 1% to the budget, up to 12%. Each capture or promotion adds 3%, up to 15%. A capture that promotes counts once. The combined bonus is capped at 25% and cannot consume the reserve.

Fixed `movetime` searches are not adjusted by this function.

### Search Time Management

In clock-based play, the complexity-adjusted allocation is the nominal budget.

- **Soft deadline.** Search starts with the nominal budget. Starting at depth 2, changes in the best move, score swings and aspiration re-searches can raise it to 115%, 140% or 170%. Three stable iterations reduce it to 75%. It never exceeds the hard deadline.
- **Hard deadline.** Search allows up to three times the nominal budget. The usual ceiling is a quarter of the remaining clock, but the ceiling never reduces the nominal budget. Search polls the clock every 2,048 nodes and between iterations, so a small overrun is possible.

For `go movetime`, both deadlines equal the requested time minus 5 ms when the request exceeds 10 ms. Shorter requests use the full amount. Search skips complexity and stability adjustments in this mode.

### Iteration Time Prediction

Search monitors the duration of completed iterations and estimates the time required for the next one.

The growth estimate starts at 2.5. When the previous iteration lasted at least 2 ms, the engine combines 65% of the old estimate with 35% of the latest duration ratio and clamps the result to 1.2–3.5.

Search skips the next iteration if elapsed time plus 40% of its predicted cost reaches the soft deadline. Fixed `movetime` searches bypass this prediction. Depth limits, mate detection and explicit stops still apply.

### Pondering Integration

Pondering suspends both clock deadlines.

On `ponderhit`, search restores the nominal soft deadline in clock mode, restarts the budget clock and then clears the pondering flag. The hard limit stays unchanged.

### Time Management Roadmap

- persistent clock-usage tracking across moves
- more advanced tactical complexity estimation
- evaluation-aware time allocation
- improved root-move instability detection

---
