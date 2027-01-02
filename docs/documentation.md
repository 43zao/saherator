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
| `checkers` | Pieces checking the side to move, or `UNKNOWN_CHECKERS` until computed |

### Board State

- side to move (`stm`)
- fullmove counter
- halfmove counter
- castling rights
- en passant square
- Zobrist hash
- undo stack
- number of plies on the undo stack (`ply`)

### Incremental Updates

Making and unmaking a move updates the affected piece bitboards, mailbox squares and color occupancies directly. Combining the two color occupancies gives `occ[BOTH]`. Castling also moves the rook, and en passant removes the captured pawn one rank behind the target. Masks for the source and destination squares clear lost castling rights. Undo restores the saved rights and Zobrist key.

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

### Sliding Piece Tables

Each square gets one entry per subset of its relevant blockers. The bishop and rook tables hold 5,248 and 102,400 bitboards respectively, totaling 841 KiB. Queens combine both attack patterns.

On x86-64 builds with BMI2, including the v3 release, PEXT extracts the relevant occupancy bits into a dense index. The baseline and v2 releases mask the occupancy, multiply by the square's magic number and shift the product to index the same-sized tables.

### Reference Attack Detection

The reference generator uses `square_attacked()` for castling and king safety. Tests also use it after making a move to verify the prediction from [`gives_check()`](#check-detection).

### Reference Legal Move Generation

The reference generator `generate_legal()` calls `generate_pseudo_legal()`, makes each candidate move, checks king safety and unmakes the move. Tests compare this move list with the one from `Attacks::generate_legal_fast()`, which root search and [perft](#perft) use. Tests also compare the staged picker against the full list and check single moves against the reference generator.

---

## Attacks and Legal Move Generation (`attacks.h`)

The fast generator computes checks and pins once per position. The tactical stage checks king captures individually, deferring the full enemy attack map until quiet generation. It can then generate legal moves without making and unmaking each candidate.

### Attack Detection

```cpp
U64 attackers_to(const Board &board, int sq, U64 occ, Color side);
```

Returns the pieces of `side` attacking `sq`. The supplied occupancy controls which squares block sliding attacks. Piece identities still come from the board, so callers simulating a capture must exclude the captured piece from the result.

### Check Detection

```cpp
bool is_in_check(Board &board);
bool is_in_check(const Board &board);
bool gives_check(const Board &board, Move move);
int count_checks(const Board &board, const MoveGen::MoveList &moves);
```

On a search worker's board, `is_in_check()` caches the result of `attackers_to()` for the moving side's king. Move generation reuses this bitboard when computing `GenState`. The const overload can read the cache without writing to it. Making or unmaking any move, including a null move, invalidates the cache.

`gives_check()` takes a legal move and leaves the board untouched. It checks pawn and knight attacks from the destination and traces sliding attacks from the opposing king using the occupancy after the move. This catches discovered checks, including a rook check along a rank opened by en passant. Castling moves the rook as well, and promotions use the promoted piece.

`count_checks()` shares the same `CheckInfo` calculation as quiet check generation. It computes direct check squares and blockers once for the entire list. Castling, en passant and promotions use `gives_check()` individually.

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

By default this generates only legal captures. Quiescence enables quiet promotions as well, including all three underpromotions. After generating quiet promotions, the pawn capture loop uses reverse pawn attacks from enemy targets on the check mask to skip pawns with no candidates. The en passant target is included separately because the captured pawn can be the checker.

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

The engine allocates the transposition table (TT) at startup using the default hash size. A valid `Hash` request stops the search and clears the table. The engine reports the allocated size after rounding down to a power of two. If allocation fails, it keeps the previous table and its contents.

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

`Saherator::move_to_string()` in `utils.h` converts a packed move to UCI coordinates. Promotion parsing, PV output, best moves and perft divide share this formatter.

`parse_move()` matches the source and destination squares against the legal move list. Only promotions need a fifth character, which selects the promoted piece.

- `e2e4`
- `e7e8q` (promotion)

If a move cannot be matched against the legal move list, `parse_move()` returns `0`.

### Self-Tests and Benchmarks

Send `test` in the UCI console for a quick check. It stops any running search or perft and runs synchronously on private boards, workers and hash tables. It temporarily disables book moves for the search tests and restores `OwnBook` afterward.

Each group prints `PASS`, `FAIL` or `SKIP`. The final `info string test` line gives the overall result and counts. The live book check needs an enabled book with a move for the starting position. The KQvK checks need `KQvK.rtbw` for WDL and `KQvK.rtbz` as well for the root move.

The three `info string bench` lines report nodes, elapsed milliseconds and NPS. Speed varies with hardware and system load and does not affect the test result.

| Benchmark | Depth | Setup |
| --- | ---: | --- |
| Starting position | 5 | Perft with move statistics |
| Kiwipete | 4 | Perft with move statistics |
| Search | 10 | Three positions, one thread, fresh 4 MiB hash table per position |

For the full suite, run the following from the project root with Python 3. The script uses only the standard library and exits with a nonzero status on failure.

```sh
python3 tests/test_uci.py /path/to/Saherator
```

The script runs the internal tests with a temporary book. It also checks 35 KQvK mates in two, mate scores near the undo limit, pondering, cancellation, hash sizing and recovery from invalid commands and book files.

Optional Syzygy tests use files in `tablebases/syzygy-3-5`. With partial sets, the script runs only the checks supported by the available files.

| Files | Additional checks |
| --- | --- |
| KQvK WDL and DTZ | Avoid a repetition when winning and take an immediate draw when losing |
| KRvK WDL | Probe after a capture and clear cached wins when the path changes |
| KRvK and KRvKB WDL | Distinguish a tablebase draw from a win after a capture |

The release workflow adds `--release-version <tag>`. Before changing any options, the script checks the UCI name and tag, the embedded book default and a legal book move from the starting position. A book hit reports depth 0 even though the script requested depth 1.

### Perft

Run `go perft <depth>` with a positive depth no greater than the number of free undo slots. The worker counts nodes on a copy of the board while the UCI loop continues answering commands such as `isready`.

On the last ply, perft counts legal moves directly. It reads captures, en passant, castling and promotions from the move flags and uses [`count_checks()`](#check-detection) for each list of legal moves. A double check counts once. This avoids making and undoing every leaf move.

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

The parser ignores unknown tokens. For example, `go nodes 100000` behaves like a bare `go` and requires `stop`. Use `go depth` or `go movetime` for a bounded search.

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

The engine rejects empty files, incomplete records and keys out of order. It reads the embedded book directly from the executable and keeps an external book in a single buffer. A binary search finds the first record for the position. The probe then reads moves and weights until the key changes. It ignores the `learn` field.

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

`SAHERATOR_OPENING_BOOK_FILE` defaults to `${PROJECT_SOURCE_DIR}/opening-book/komodo.bin`. CMake checks for complete 16-byte records and writes the book bytes to `embedded_book_data.h` in the build directory. On subsequent configurations it reuses the header if the book's SHA-256 digest matches the cached value. CMake regenerates the header if it is missing or the book contents have changed.

The executable reads the embedded data directly, so the `.bin` file is only needed at build time. You can still select an external book through `BookFile`. A normal build automatically reconfigures when the book changes or you add or remove a source file in `src/`.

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

A later fit kept the piece-square tables fixed and adjusted material and positional terms using two depth-10 datasets with 2,112,556 training rows and 240,836 validation rows in total. The target combined 65% game result with 35% calibrated search probability.

On the same validation positions, mean squared error against game results fell from 0.091037 (`2afc726`) to 0.090452 after retuning. Each evaluation was converted to White’s perspective and mapped to an expected score with `1 / (1 + exp(-0.0061420863 * cp))`.

The tables below describe the weights compiled into the engine. [Correction history](#correction-history) adjusts scores during search and leaves these weights unchanged.

### Material and Piece-Square Tables (PSQT)

[`eval.h`](../include/eval.h) defines the base material values (`mgValue` and `egValue`). [`eval.cpp`](../src/eval.cpp) defines the positional weights and the two piece-square tables for each piece type. At startup, `init_eval()` adds the material values to the square bonuses. White uses the square index directly (`a1 = 0`), and Black uses `sq ^ 56` to mirror the ranks.

| Phase | Pawn | Knight | Bishop | Rook | Queen |
| --- | ---: | ---: | ---: | ---: | ---: |
| MG | 86 | 351 | 417 | 503 | 1083 |
| EG | 102 | 314 | 335 | 545 | 987 |

The search uses MG values for delta pruning. [SEE](#static-exchange-evaluation-seeh) keeps its own fixed exchange values.

### Game Phase System

Each knight or bishop contributes 1 phase point, each rook 2 and each queen 4. Pawns and kings contribute none. The engine sums both sides' contributions and caps the result at 24.

### Tapered Evaluation

```cpp
int score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;
```

At phase 24 only the MG score contributes. At phase 12 the scores have equal weight. At phase 0 only the EG score contributes. The tables below give each term's contribution in cp before blending.

### Pawn Structure

Each evaluation thread has a direct-mapped pawn hash table with 2,048 entries (64 KiB). This size delivered the highest single-threaded NPS among the six sizes tested on a Ryzen 5 7535HS while using half the memory of the 4,096-entry table. Each entry stores both pawn bitboards, the combined passed-pawn mask and the MG and EG scores for pawn material, piece-square values and structure. A lookup must match both bitboards exactly. A collision replaces the slot without changing the evaluation.

The evaluator checks clear paths, enemy blockers and king distances on every call because these can change without a pawn move. The cache is private to the evaluator and independent of the UCI hash budget and [correction history](#correction-history).

| Term | Applied to | MG | EG |
| --- | --- | ---: | ---: |
| Doubled | Each extra pawn on a file | −12 | −18 |
| Isolated | Each pawn with no friendly pawn on either adjacent file | −13 | −9 |
| Connected | Each pawn defended by a friendly pawn | +18 | +4 |
| Phalanx | Each pawn with a friendly pawn beside it on the same rank | +5 | +1 |
| Phalanx advancement | Per rank beyond the third, per phalanx pawn | +5 | +8 |
| Advanced pawn | Each pawn on its relative sixth or seventh rank | +11 | −4 |

For example, each pawn in a fifth-rank phalanx receives 15 MG / 17 EG. The advanced-pawn adjustment applies independently of the piece-square and passed-pawn bonuses.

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

From the fourth rank onward, the endgame score also accounts for how quickly each king can reach the square immediately ahead of the passer. Distance is the larger of the file and rank differences, ignoring obstacles. For a pawn on relative rank `r` (4–7), the adjustment in cp is `(r - 3) * (4 * enemyDistance - 3 * friendlyDistance - 2)`. For example, moving the defending king one step closer to the next push costs a fifth-rank passer 8 cp.

### Piece Mobility

Safe mobility counts attacked squares after excluding friendly pieces and squares controlled by enemy pawns. Below the target, each missing square costs an additional penalty. The evaluator looks up both phase scores in a table computed at compile time.

| Piece | MG per square | EG per square | Target | MG penalty per missing square | EG penalty per missing square |
| --- | ---: | ---: | ---: | ---: | ---: |
| Knight | 4 | 2 | 4 | 2 | 8 |
| Bishop | 2 | 3 | 5 | 3 | 6 |
| Rook | 3 | 3 | 5 | 0 | 5 |
| Queen | 1 | 5 | 0 | 0 | 0 |

For example, a knight with two safe squares scores 4 MG / −12 EG. With four safe squares it scores 16 MG / 8 EG.

### Threats

Each target scores once per applicable row. Here a piece means a knight, bishop, rook or queen. The two attack maps for each side track squares attacked at least once and at least twice. Each non-pawn contributes separately, including the king. All pawn attacks together count as one source.

| Target | MG | EG |
| --- | ---: | ---: |
| Attacked, undefended pawn | +8 | +34 |
| Attacked, undefended piece | +10 | +17 |
| Piece attacked by a pawn | +41 | +30 |
| Rook or queen attacked by a minor, or queen attacked by a rook | +30 | +12 |
| Piece without pawn support attacked by a minor | +9 | +13 |
| Piece without pawn support attacked by a rook | +12 | +20 |
| Piece without pawn support attacked at least twice and defended at most once | +23 | +18 |

A pawn attacking an undefended rook earns 51 MG / 47 EG. Two pawns attacking that rook earn the same amount. The masks include pinned pieces. Search uses [SEE](#static-exchange-evaluation-seeh) to check actual recaptures.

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

A side with at least two bishops receives a single bonus of 27 MG / 55 EG.

Each bishop also scores the pawns on squares of its own color. Each friendly pawn costs 6 cp in both phases. Each enemy pawn costs 3 MG and adds 1 EG.

### Opposite-Colored Bishops

When each side has one bishop, the bishops occupy opposite-colored squares and neither side has a knight, rook or queen, the engine multiplies the endgame score by 3/4 before blending. The middlegame score and tempo bonus are unchanged.

### King Safety

#### Pawn Shield (MG)

While the opponent has a queen, the engine checks the king's file and each adjacent file. A friendly pawn one rank ahead contributes +8 cp. If that square exists but lacks a friendly pawn, the penalty is 17 cp. A friendly pawn two ranks ahead independently adds 6 cp. A file with only the farther pawn therefore scores −11 cp.

#### Enemy Attack Pressure (MG)

The king zone includes the king's neighboring squares and up to three squares two ranks ahead. Danger starts when at least two enemy pieces attack the zone. A pawn contributes 1 attack unit, a knight or bishop 2, a rook 3 and a queen 5. Each attacker contributes one more unit for every zone square it attacks beyond the first.

The penalty in cp is `units * units / 4 + 3 * attackers` using integer division. The engine halves the penalty if the attacking side has no queen, then caps it at 120 cp.

#### Safe Checks and Weak Squares

The evaluator traces knight moves and sliding rays from the enemy king and intersects them with the attacking side’s piece attacks. A checking square must be free of friendly pieces. It qualifies if undefended, or if attacked at least twice and defended only by the enemy king or queen. These are potential checks based on the current occupancy. Move generation handles legality.

| Checking piece | MG | EG |
| --- | ---: | ---: |
| Knight | 35 | 0 |
| Bishop | 9 | 14 |
| Rook | 48 | 0 |
| Queen | 20 | 32 |

Each piece type earns its bonus at most once. Each square immediately adjacent to the enemy king adds 19 MG if attacked at least twice, plus 5 MG if attacked and defended only by the king.

### Evaluation Flow

1. Compute each side’s pawn attacks with two file-masked shifts.
2. Probe the pawn cache, then adjust passed-pawn scores for clear paths, blockers and king distances.
3. Visit each side’s pieces by type. Accumulate non-pawn material, PSQT and phase, and use each attack mask immediately for mobility and king danger. Score minor-piece outposts and pawns on each bishop’s color in the same pass.
4. Score potential checks, king pressure and threats using the combined attack masks. Apply rook file and rank bonuses, the bishop pair bonus and opposite-colored bishop scaling.
5. Add middlegame pawn shelter, blend the phase scores, then apply the side-to-move sign and tempo bonus.

For each color and king square, the evaluator precomputes the king zone and two pawn shield masks. Counting friendly pawns in each mask gives the shelter bonuses. Empty or enemy-occupied squares in the nearer mask incur the missing-pawn penalty.

To count attacks, the evaluator reverses the pawn attack direction from the enemy king zone to identify candidate attackers. Counting their hits individually preserves multiple attackers on the same square without storing per-square attack maps.

Search handles fifty-move draws. The halfmove clock does not affect static evaluation.

### Side-to-Move Adjustment

The engine accumulates scores from White's perspective. It flips the sign if Black is to move and adds a **4 cp tempo bonus**. The starting position is symmetric, so its static evaluation is +4 cp.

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

These fixed values are independent of the tapered evaluation. After the initial move, each side may stop or recapture on the destination square with its least valuable legal attacker. Ties use the lowest square index. The engine tries pawns and knights before looking up sliding attackers. If the king stays put, only a sliding attack can be uncovered by vacating the recapturing piece’s square. King captures require a full attack test on the destination. A legal king capture ends the exchange.

En passant removes the pawn from its actual square. The initial promotion uses the chosen piece, and recapturing pawns promote to queens. Castling scores zero. SEE cannot account for intermediate moves on other squares or positional compensation.

For example, a queen taking a pawn and immediately falling to an unanswered recapture scores `100 - 900 = -800` cp. If the only defender is pinned and cannot legally recapture, the same capture scores `+100` cp.

---

## Search (`search.h`)

Šaherator combines iterative deepening, negamax alpha-beta and principal variation search (PVS). Move ordering and selective pruning reduce the tree. Quiescence handles tactical continuations at the depth limit.

### Core Search Architecture

`UCI::Engine` owns the main `SearchWorker`, its `SearchControl`, a `HelperPool` and one `TT::Table`. Each worker searches its own copy of the root board.

| Component | Lifetime and ownership |
| --- | --- |
| `SearchState` in `search_state.h` | Per-worker node counter, root ply, depth, previous best move, evaluation stack, move ordering history and correction history |
| `SearchControl` in `search_state.h` | Atomic stop and ponder flags shared with UCI, plus the time manager |
| `TT::Table` in `tt.h` | Persists between searches. All workers share the table. Resizing and clearing wait for every search to finish. |
| LMR table in `search.cpp` | Initialized once and read-only during search |

The UCI worker calls `find_best_move()` to prepare the root position and select a move. If the position needs a search, `iterative_deepening()` increases the depth and calls `search_root()` once per aspiration window. Each root move leads to `search_node()`, which recurses until it reaches [quiescence](#quiescence-search).

```cpp
SearchResult find_best_move(Board &board, int maxDepth = MAX_SEARCH_DEPTH,
                            HelperPool *pool = nullptr);
```

`MAX_SEARCH_DEPTH` (64) is the default iteration limit and the largest accepted `go depth` value. At 200 plies from the root or with two or fewer undo slots left, recursive search checks for terminal positions before falling back to static evaluation.

At the root, the worker checks for early exits before starting iterative deepening.

1. If the root has no legal moves, return `bestmove 0000` and score checkmate or stalemate.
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

### Recursive Alpha-Beta

```cpp
int search_node(Board &board, int depth, int alpha, int beta, bool allowNullMove = true);
```

`search_node()` uses negamax with principal variation search. Null move pruning is allowed by default. The immediate child of a null move and the verification search in [ProbCut](#probcut) disable it for one node.

Each regular search node follows this sequence.

1. `depth <= 0` goes straight to quiescence.
2. Insufficient material, repetition and 50-move draw checks.
3. At the board history or search ply limit, resolve mate and stalemate before using static evaluation.
4. Mate distance pruning.
5. Compute the raw static evaluation outside check while the prefetched TT bucket loads. Look up the TT entry and reuse a valid cached WDL score.
6. Probe Syzygy when eligible, then consider ordinary TT cutoffs if no WDL result is available.
7. Apply [correction history](#correction-history) and determine the improving flag outside check.
8. Razoring, reverse futility pruning, null move pruning, ProbCut, internal iterative reduction.
9. Move generation, ordering and the move loop.
10. Update correction history when applicable and store the result in the transposition table.

A **PV node** has a window wider than one point. Regular search still uses the TT move for ordering at a PV node, but skips ordinary TT score cutoffs. The search is fail-soft, so the returned score can fall outside the window.

When the search can reach halfmove 99 (`halfmove + depth >= 99`), the [50-move safeguards](#repetition-and-draw-detection) take precedence over the usual pruning and reduction rules below.

The **improving** flag compares the corrected evaluation with the same side's evaluation two plies earlier. If that score is unavailable, search looks back four plies instead. The flag stays false in check or without a previous score. An improving position gets a smaller reverse futility margin, a higher late move pruning threshold and one less ply of late move reduction below the root.

### Correction History

Each worker keeps three correction tables. One uses both sides’ pawn placement. The other two track the squares occupied by White’s and Black’s non-pawn pieces separately, including kings. These two tables ignore piece type. All three distinguish the side to move and use 16,384 signed 16-bit entries per side, for a total of 192 KiB per worker. Different positions can share an entry through a hash collision.

The pawn correction has half the weight. Each side’s piece correction has a quarter. The evaluator keeps fractions of a centipawn until the three terms are combined.

For example, a depth-7 search that scores a quiet move 64 cp above the raw evaluation adds `64 * 8 / 128 = 4` cp to each initially empty entry. With the same side to move, the same pawns and both sides’ knights on different squares, only the pawn entry matches. The correction is then 2 cp, assuming no intervening updates or collisions.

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

Outside check and below halfmove 99, the engine computes stand-pat while the TT bucket loads. It discards the score on a TT or tablebase cutoff and checks for stalemate before using it. If a pawn push or king move proves the position has a legal move, it skips full move generation. Otherwise it checks the full legal move list.

### Transposition Table

`TT::key(board, depth)` normally reuses the repetition key. At halfmove 80 or later it mixes in the exact halfmove clock. Regular search also uses the clock earlier if `halfmove + depth >= 99`, since quiescence searches all moves on the last ply before a draw. A node keeps the same key for its probe and store even if its depth is later reduced.

For example, clocks 2 and 4 share an entry at depth 10. Clocks 80 and 81 have separate keys. At clock 79 a depth-20 search uses the clock, while a depth-19 search uses the shared key. The threshold is a trade-off between reuse and clock sensitivity. Extensions can still reach beyond the nominal depth.

Before making a regular move, search predicts the child's TT bucket from the parent Zobrist key, side to move, moving piece and any capture on the destination. This lets the CPU start fetching the bucket while the board is updated. Quiescence tests captures subject to SEE or delta pruning with [`gives_check()`](#check-detection) first. Only moves that survive pruning trigger a prefetch and a board update.

For a null move, search makes the move first, then prefetches the bucket using the updated `board.zobrist`.

Castling rights, en passant, promotions, rook displacement during castling and the halfmove clock can make the prediction miss. The hint never supplies a search key. Probes and stores still use the full `TT::key` calculation.

Each entry remains 16 bytes. A 512 MiB table holds 33,554,432 entries.

On Linux, the engine requests transparent huge pages with `MADV_HUGEPAGE` on a 2 MiB-aligned allocation before initializing the entries. This can reduce address translation overhead for random probes. The kernel may use ordinary pages, and the engine falls back to ordinary allocation if alignment fails.

On Windows, the engine checks the system large-page size and tries `VirtualAlloc` with `MEM_LARGE_PAGES` when the table size is an exact multiple. If the account has the **Lock pages in memory** right, the engine temporarily enables it for the allocation and restores the previous token state. If large pages are unavailable, the engine retries with ordinary pages. No system settings are changed.

Other platforms use the default vector allocator. Page size does not affect bucket indexing, replacement or locking.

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

If the rounded size stays the same, `TT::Table::resize()` clears the existing allocation in place. Otherwise it allocates the replacement before discarding the old table. `TT::Table::clear()` keeps the allocation and resets its entries. On `ucinewgame`, the main worker clears the shared table once.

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

Below the root, search also compares consecutive corrected evaluations after a quiet move. Both positions must have an evaluation and neither side can be in check. The previous mover’s gain is `-currentEval - previousEval`. Four times that gain, clamped to ±200, updates only the quiet history entry. Null moves are excluded.

On a quiet beta cutoff, `record_cutoff()` updates both histories. The cutoff move receives a bonus of `min(24 * depth², 1600)`. Up to 64 earlier quiet moves receive the corresponding penalty. A quiet TT move that causes a beta cutoff also earns the bonus and enters the killer list. In that case there are no earlier moves to penalize. The update subtracts `entry * abs(bonus) / 16384` from the signed bonus to keep each entry bounded.

| Worker data | At the start of a search | On `ucinewgame` |
| --- | --- | --- |
| Killer moves | Clear | Clear |
| Quiet history | Halve each entry | Clear |
| Capture history | Halve each entry | Clear |
| Continuation history | Keep | Clear |
| [Correction history](#correction-history) | Keep | Clear |

### Capture History

Each worker keeps a 9 KiB table of signed 16-bit scores indexed by the moving piece (including color), destination square and captured piece type. Two white knights capturing a pawn on e5 share an entry regardless of where they started.

When a capture causes a beta cutoff in the main move loop, it receives a bonus of `min(depth², 1600)`. Up to 32 earlier captures searched at that node receive the corresponding penalty. En passant counts as a pawn capture. Promotions and pruned moves are excluded.

The picker adds `history / 8` to the ordering score. The root and quiescence use the table without updating it. Capture history never moves a losing capture into the nonnegative SEE group.

### Killer Moves

Each ply stores up to two quiet moves that caused beta cutoffs. Captures and promotions are excluded. Search prioritizes these moves at other nodes on the same ply and clears the slots at the start of the next search.

### Razoring

At non-PV nodes outside check through depth 3, search tries quiescence if `staticEval + 250 * depth <= alpha` and alpha is outside the mate and tablebase ranges. If quiescence still scores at or below alpha but above the tablebase loss range, search returns that score. Otherwise it continues at the original depth.

### Reverse Futility Pruning

At non-PV nodes outside check, search can return early through depth 8 when `abs(beta) < Eval::TB_BOUND`. The margin is 80 cp per ply, reduced by 80 cp if the position is improving. If `staticEval - margin >= beta`, search checks for stalemate. It returns zero for stalemate and the midpoint between the static evaluation and beta otherwise.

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

Through depth 6, a non-PV node can also skip a quiet move if its SEE falls below `-65 * depth` cp. Search tests this before making the move and keeps both killers.

The root, first move, hash move, promotions, check evasions and moves that give check are exempt. Alpha must lie outside the mate and tablebase score ranges, and a previous move must have scored above the tablebase loss range. Quiescence uses its own zero threshold.

### Late Move Pruning, History Pruning and Futility Pruning

All three apply only to quiet, non-checking moves after the first move, at non-PV nodes outside check. They require a best score above the tablebase loss range. History and futility pruning also require alpha outside the decisive score ranges.

- **Late move pruning** at depth 6 or less skips quiet moves beyond `3 + depth²` (half that when not improving).
- **History pruning** at depth 3 or less skips non-killer quiet moves with a combined history score below `-4096 * depth`. At depth 2 or less, negative continuation scores for both the previous move and the move two plies back also suffice.
- **Futility pruning** at depth 3 or less skips quiet moves when `eval + 120 + 90 * depth <= alpha`.

Once late move or futility pruning rules out all remaining non-checking quiet moves, the picker generates only quiet checks or filters the unsearched part of the quiet list. It accounts for direct and discovered checks, including checks from castling. Deferred losing captures and underpromotions remain available.

For individual non-killer quiet moves, search uses `depth - reduction` for the history and futility tests. For example, a depth-6 move reduced by three plies is tested against the depth-3 margins. Failing either test skips only that move.

### Late Move Reductions (LMR)

Below the root at depth 3 or higher, search can reduce quiet moves that do not give check. Reductions begin with the third move at non-PV nodes and the fourth at PV nodes.

The base reduction comes from a logarithmic table of depth and move number. PV nodes and killer moves each reduce it by one ply. Outside check, a non-improving position adds one ply. Each 6144 points of combined history removes one ply for good history or adds one for bad history, up to two plies either way. A non-killer with history below −2048 gets one additional ply of reduction at non-PV nodes outside check. At least one ply remains for the child.

At the root, reductions start with the fifth move at depth 4 or higher. Only quiet moves that do not give check qualify. The root uses the table value minus one ply, without the history, killer or improving adjustments. At least one ply remains for the child.

At non-PV nodes outside check, a losing capture that survives SEE pruning can get up to two plies of reduction from the third move onward at depth 3 or higher. Checks and promotions are exempt. The picker already has the sign of the exchange.

If a reduced search beats alpha, the engine repeats the null-window search at full depth. Below the root, this verification gets one extra ply if the reduced score beats alpha by more than 60 cp and the parent is closer to the root than the current iteration depth. If the verified score falls strictly between alpha and beta, PVS searches again with a full window at the original unreduced depth.

### Pawn Push Extensions

At PV nodes below the root with at most four plies left, a quiet pawn push to the seventh rank gets an extra ply if its SEE is nonnegative. This gives the opponent a chance to stop promotion before quiescence. The extension stops at twice the current iteration depth from the root and is disabled near the 50-move limit.

### Singular Extensions

Below the root, at depth 6 or higher, the first legal hash move can earn an extension. Its TT entry must supply an exact score or lower bound from at least `depth - 3`. The test excludes tablebase entries and scores near the decisive range. Extensions stop once the parent reaches twice the current iteration depth from the root.

Search tests alternatives at `(depth - 1) / 2` with a null window around `ttScore - 2 * depth`. The restricted position bypasses TT cutoffs and stores, while its children use normal search. Late quiet alternatives can be reduced. Any that reach the threshold are verified at the original verification depth.

If all alternatives fall short, the hash move gets an extra ply. Outside the PV and away from the 50-move limit, search also uses the size of the gap.

- If all alternatives miss by more than 32 cp, extend by two plies while the parent is inside the current iteration depth and the remaining depth is below the maximum.
- If another move reaches the threshold and the threshold reaches beta, return the threshold (multi-cut). This requires beta outside the decisive score ranges.
- Otherwise, if another move reaches the threshold and the hash score reaches beta, reduce the hash move by one ply.

At depths 2 through 5, a checking hash move with nonnegative SEE can earn one ply instead. This extension respects the same distance limit, skips positions near the 50-move draw and does not stack with a pawn push extension.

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

When `halfmove + depth >= 99`, regular search skips razoring, reverse futility, null move pruning, ProbCut, internal iterative reduction, quiet and SEE pruning, and late move reductions. Quiescence can reach the draw threshold from halfmove 99. Search also skips correction updates in this range because the result can depend on the clock. Normal rules resume after a clock reset.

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

The first move gets the full search window. Later moves get a null window first. A [reduced root move](#late-move-reductions-lmr) that beats alpha gets another null-window search at full depth. If the full-depth score falls strictly between alpha and beta, the worker searches that move again with the full window.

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

For `go movetime`, both deadlines equal the requested time minus 5 ms when the request exceeds 10 ms. Requests of 10 ms or less use the full amount. Search skips complexity and stability adjustments in this mode.

### Iteration Time Prediction

Search monitors the duration of completed iterations and estimates the time required for the next one.

The growth estimate starts at 2.5. When the previous iteration lasted at least 2 ms, the engine combines 65% of the old estimate with 35% of the latest duration ratio and clamps the result to 1.2–3.5.

Search skips the next iteration if elapsed time plus 40% of its predicted cost reaches the soft deadline. Fixed `movetime` searches bypass this prediction. Depth limits, mate detection and explicit stops still apply.

### Pondering Integration

Pondering suspends both clock deadlines.

The engine ignores `ponderhit` unless it is pondering. On a valid `ponderhit`, search restores the nominal soft deadline in clock mode, restarts the budget clock and then clears the pondering flag. The hard limit stays unchanged. The timing regression test lets the original budget expire during pondering and verifies that the restarted budget is available before it expires again. UCI `time`, `nodes` and `nps` cover the entire search, including time spent pondering.

---

## Development Roadmap

NNUE is the next step. [Šaherator v1.9.0](../README.md#playing-strength) is the fixed baseline for handcrafted evaluation (HCE). HCE will remain available in every build.

### Train the first network

1. Prepare training data with the self-play extraction pipeline. Record the engine version, position, score perspective and game result. Split training and validation data by game and check for duplicate positions across sets.
2. Train a small piece-square network. Compare a scalar C++ implementation against the training code on fixed positions before optimizing inference.

### Integrate NNUE into the engine

1. Add per-worker incremental accumulators. Compare them with a full refresh after moves and undos, including castling, promotions, en passant and null moves. Then test SIMD inference, king buckets and material-dependent output buckets.
2. Add a UCI `Use NNUE` switch. With it off, HCE must work without a network file or accumulator updates. If the network cannot load, report the failure through `info string` and fall back to HCE.
3. Switch evaluators only when workers are idle. Clear the transposition table and learned histories on a switch. Use the selected evaluator throughout main search, quiescence and depth-limit handling.

### Test NNUE against v1.9.0

1. Run the regression suite in both modes and test switching in both directions.
2. Benchmark NNUE evaluation before and after the transposition table probe in main search and quiescence.
3. Compare NNUE against v1.9.0 at equal time, then retest pruning margins against the new score distribution.
