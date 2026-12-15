# saherator-1.2

## Utils (`utils.h`)

The utils file contains the low-level foundational components used across the entire engine.

This includes:

* Fixed-width integer aliases (`U64`, `U32`, etc.) for cleaner and more explicit bit manipulation.
* Core enums for `Color` and `Piece` representation.
* The default starting FEN string (`STARTFEN`).
* Precomputed bitboard masks for:

  * individual files (`FILE_A` → `FILE_H`)
  * individual ranks (`RANK_1` → `RANK_8`)
* Castling bit masks.
* Move flag bit masks for:

  * captures
  * en passant
  * castling
  * double pawn pushes
  * promotions

### Move Encoding

Moves are packed into a compact 32-bit integer format for faster storage and manipulation during move generation/search.

Layout:

`from | to | piece | captured | flags`

Specifically:

* bits `0-5` → source square
* bits `6-11` → target square
* bits `12-15` → moving piece (or promotion piece)
* bits `16-19` → captured piece
* bits `20-24` → special move flags

For promotions, the stored piece value represents the promoted piece type, while the pawn move itself is implied.

### Bitboard Utilities

Contains helper functions for common bitboard operations:

* `set_bit()` → sets a bit on a square
* `clear_bit()` → clears a bit on a square
* `bit_scan_forward()` → finds least significant bit
* `bit_scan_reverse()` → finds most significant bit
* `pop_lsb()` → removes and returns least significant bit
* `bit_count()` → returns number of set bits

These rely on compiler intrinsics (`__builtin_ctzll`, `__builtin_popcountll`, etc.) for speed.

### Random Number Generation

Includes a lightweight `rand64()` function used for generating 64-bit pseudo-random numbers.

This is primarily intended for things like Zobrist hashing and other hashing-related systems inside the engine.

---

## Board Representation (`board.h`)

The board uses a **hybrid representation**:

* **Bitboards (`pieces[12]`)** → fast move generation and attack calculations
* **Mailbox array (`piece_at[64]`)** → fast direct square lookup
* **Occupancy bitboards (`occ[3]`)** → white occupancy, black occupancy, combined occupancy

This hybrid approach avoids expensive bit scanning when simple square lookups are needed while still keeping bitboard move generation fast.

### Additional board state tracked:

* side to move (`stm`)
* fullmove counter
* halfmove counter
* castling rights
* en passant square
* Zobrist hash
* undo stack
* current ply depth

### Undo System

Moves are fully reversible through an `Undo` stack.

Before each move, the engine stores:

* previous Zobrist hash
* move made
* moved piece
* captured piece
* castling rights
* en passant state
* halfmove clock

The halfmove clock is reset by pawn moves, captures and promotions (including quiet promotions).

This allows fast `make_move()` / `unmake_move()` operations during:

* move generation validation
* search
* perft testing

### FEN Support

Implemented:

* `init_from_fen()` → load arbitrary positions
* `to_fen()` → export current board state
* `reset()` → reset to starting position

### Zobrist Hashing

The board tracks a full Zobrist hash for each position using:

* piece-square hashes
* castling rights hashes
* en passant hashes
* side-to-move hash

The en passant square is only recorded and hashed when an enemy pawn can actually capture onto it, both after a double pawn push and when loading a FEN. Positions that are identical for all practical purposes therefore always hash identically, which keeps repetition detection and the transposition table correct.

This is used for transposition tables and repetition detection in search.

### Null move support

`make_null_move()` and `unmake_null_move()` have been implemented for use in null move pruning within search.

---

## Move Generation (`movegen.h`)

Uses bitboards and magic bitboards for fast pseudolegal move generation.

Function `generate_legal(...)` is deprecated due to its expensive use of `make_move(...)` and `unmake_move()` for legality checking. Use `generate_legal_fast(...)` from attacks.h instead.

### Precomputed attack tables

For faster move generation, the engine precomputes:

* pawn pushes
* pawn attacks
* reverse pawn attacks
* knight attacks
* king attacks

This avoids recalculating common attack patterns every move.

The tables need to be initialized by calling `init_movegen()`.

### Magic Bitboards

Sliding pieces use **magic bitboards** for fast attack generation:

* bishops
* rooks
* queens

Attack lookup flow:

1. Mask relevant occupancy bits
2. Multiply by magic number
3. Shift result
4. Lookup attack table entry

This is significantly faster than brute-force ray tracing.

### Incremental Updates

Board occupancies and piece bitboards are updated incrementally during move execution.

This avoids rebuilding board state from scratch after every move.

### Attack Detection

`square_attacked()` checks whether a square is attacked by a given side.

This is heavily used for:

* king safety validation
* castling legality
* legal move generation
* check detection during search

### Legal Move Generation (DEPRECATED)

Perft results match 100%.

Current flow:

`generate_pseudo_legal()`
→ generates all candidate moves

`generate_legal()`
→ validates moves by:

* making the move
* checking king legality
* unmaking the move

---

## Attacks - Move Generation Extension (`attacks.h`)

This module extends the move generation system with **precomputed attack analysis and legality helpers**.

It is used to efficiently detect:

* checks
* pins
* attacked squares
* legal move filtering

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

Fields:

* `us / them` → side information
* `kingSq` → king position
* `occ` → full occupancy bitboard
* `usOcc / themOcc` → side occupancies
* `checkers` → pieces currently giving check
* `pinned` → pinned pieces for the side
* `danger` → squares attacked by enemy pieces
* `checkMask` → squares that can block or capture a checker
* `pinRay[64]` → ray from pinned piece through king

### Precomputed Ray Tables

```cpp
extern U64 betweenBB[64][64];
extern U64 lineBB[64][64];
```

Used for fast geometry calculations:

* `betweenBB[from][to]` - squares between two squares
* `lineBB[from][to]` - full ray line through two squares

### Initialization

```cpp
void init_between_tables();
```

Precomputes ray tables at startup.

### Legal Move Generation

#### Full legal move generation

```cpp
void generate_legal_fast(const Board &board, MoveList &list);
```

Generates all legal moves using:

* pinned piece detection
* check masks
* precomputed attack data

Avoids full make/unmake validation by filtering moves upfront.

---

#### Capture-only generation

```cpp
void generate_captures(const Board& board, MoveList& list);
```

Generates only legal captures.

Used mainly in quiescence search.

---

## UCI Support (`uci.h`)

The Šaherator engine supports the Universal Chess Interface protocol, which allows it to communicate with GUI clients such as Arena Chess GUI, Cute Chess, or Lichess bot integrations.

Currently implemented commands:

- `uci`
- `setoption`
- `isready`
- `ucinewgame`
- `position (startpos / fen ...) (moves ...)`
- `go (perft / depth / movetime / time control / movestogo / infinite / ponder)`
- `ponderhit`
- `stop`
- `quit`

The engine also supports the following UCI options:

- `Ponder` (`check`, default `true`) advertises pondering support.
- `Hash` (`spin`, default `16`, range `4–512`) sets the transposition table size in megabytes.
- `OwnBook` (`check`, default `true`) enables or disables opening-book moves.
- `BookFile` (`string`) selects a Polyglot `.bin` file. The default is `<embedded>` in the default build and `opening-book/komodo.bin` when embedding is disabled.
- `SyzygyPath` (`string`) selects one or more directories containing Syzygy `.rtbw` and `.rtbz` files. Its default is empty; configure with `-DSAHERATOR_ENABLE_SYZYGY=ON` to default to `<project-root>/tablebases/syzygy-3-5`, independent of the engine's working directory.

Examples sent by a UCI GUI:

```
setoption name Hash value 256
setoption name OwnBook value false
setoption name OwnBook value true
setoption name BookFile value /path/to/my-book.bin
setoption name SyzygyPath value /path/to/syzygy
```

The transposition table is allocated dynamically at startup using the default hash size. Changing `Hash` stops an active search, resizes the table and clears its previous contents. If the requested allocation fails, the previous table is retained.

Use `setoption name BookFile value <empty>` to unload the current book. In an embedded build, `setoption name BookFile value <embedded>` selects the compiled-in book again. A relative file path is tried from the current working directory, its parent directory, and the project source directory. If the book cannot be loaded, the engine continues with normal search and reports a load error when `BookFile` is changed through UCI.

The book is loaded at engine startup. `OwnBook` only controls whether the loaded book is probed; it does not discard the loaded entries. Changing `BookFile` reloads the selected book.

`SyzygyPath` can be set to `<empty>` to disable tablebases. Fathom loads the tablebase files from the selected path at startup and reports the largest supported piece count. Updating the path stops an active search before replacing the loaded tables.

There is also a small debug command:

\* `d` → prints the current board state and its FEN representation.

### Position Parsing

The engine supports both:

`position startpos`

and

`position fen ...`

After loading the position, it can also parse move sequences:

`position startpos moves e2e4 e7e5 g1f3`

Moves are validated by generating all legal moves and matching them against UCI notation.

This ensures that illegal moves are rejected rather than corrupting board state. Invalid moves are reported to the error output.

### **Move Conversion**

`move_to_string()` converts internal move encoding into standard UCI notation.

`parse_move()` converts UCI move notation into the engine's internal move representation by generating legal moves and matching the supplied string.

Examples:

- `e2e4`
- `e7e8q` (promotion)

If a move cannot be matched against the legal move list, `parse_move()` returns `0`.

### Perft

`go perft <depth>`

Runs the perft search against the current position.

Uses the UCI thread, so it freezes inputs until the search is finished.

Prints divided stats for each root move:
- Total nodes
- Captures
- En passants
- Castles
- Promotions
- Checks

Also measures time and calculates Nodes per Second.

### Search Integration

Search runs in a separate worker thread while UCI communication remains responsive on the main thread.

When the GUI sends:

`go`

the engine calls:

`Search::find_best_move_uci()`

The worker thread returns:

`bestmove <move>`

If a ponder move is available, it is also included:

`bestmove <move> ponder <move>`

If no best move is available, the engine returns:

`bestmove 0000`

While searching, the engine prints a UCI `info` line after every completed iteration:

`info depth <d> score cp <n> time <ms> nodes <n> nps <n> pv <moves...>`

Forced mates are reported as `score mate <n>` (negative when the engine is being mated). The principal variation is rebuilt from the transposition table and validated move by move.

Responses written by the UCI thread are protected by a mutex to prevent concurrent writes to standard output. Search `info` lines are written directly by the search thread and are flushed after every line.

While pondering or during `go infinite`, `bestmove` is withheld until `stop` or `ponderhit` arrives, as the UCI protocol requires, even if the search finishes earlier (for example at the maximum depth or on a tablebase hit).

### Time Control Commands

The `go` command supports several search parameters:

| Parameter         | Purpose                                               |
| ----------------- | ----------------------------------------------------- |
| `depth`           | Maximum search depth (default `MAX_SEARCH_DEPTH`, 64) |
| `movetime`        | Fixed time allocation in milliseconds                 |
| `wtime` / `btime` | Remaining clock time for each side                    |
| `winc` / `binc`   | Clock increment for each side                         |
| `movestogo`       | Number of moves remaining until the next time control |
| `infinite`        | Search without a time limit until `stop` is received  |
| `ponder`          | Start searching while waiting for the opponent's move |

A `go` command with no depth, time or `infinite` parameters is treated as `go infinite`.

The parsed time control is passed to the search module and used by the time manager to calculate the initial search budget.

The complete time control is also stored by search so that the budget can be recalculated when pondering ends.

### Pondering

The engine supports the UCI pondering workflow.

When `go ponder` is received, search starts in a separate thread with normal time cutoffs disabled.

When the GUI sends:

`ponderhit`

the engine recalculates its available time using the stored time control and current position, then disables pondering so normal search deadlines apply.

### Thread Management

Search is executed independently from the main UCI command loop.

The engine uses:

- a dedicated search worker thread
- a mutex for synchronized UCI output
- an atomic search-stop mechanism provided by the search module

When a new search starts, any previous search is stopped and joined first.

The `stop` command also stops and joins the active search thread, ensuring that the engine finishes the current search operation before continuing.

The search stop flag is re-armed by `Search::set_time_control()`, which `go` calls on the UCI thread after the previous search has been joined and before the new worker is started. This means a `stop` that arrives immediately after `go` cannot be lost.

On `ucinewgame` the active search is stopped, the board is reset and `Search::new_game()` clears the transposition table, killer moves and history.

### Initialization

At startup, the UCI loop initializes the engine's required subsystems:

- move generation tables
- attack and between-square tables
- transposition table allocation (default 16 MB)
- evaluation data
- opening book
- Syzygy tablebases

The board is then initialized to the standard starting position.

### Opening Book Support

The `opening_book.h` / `opening_book.cpp` module reads Polyglot opening books (`.bin` files) and handles book loading, Polyglot position hashing, move conversion, and weighted move selection independently of the engine's normal Zobrist hash and packed move format.

### Syzygy Endgame Tablebases

The `tablebase.h` / `tablebase.cpp` module integrates Fathom to access external Syzygy endgame tablebases.

Tablebase configuration is managed through the `SyzygyPath` UCI option.

For more details, see the dedicated **Syzygy Endgame Tablebases** section.

---

## Opening Book Support

The `opening_book.h` / `opening_book.cpp` module reads Polyglot opening books (`.bin` files) and handles book loading, Polyglot position hashing, move conversion, and weighted move selection independently of the engine's normal Zobrist hash and packed move format.

### Polyglot file format

Each record is 16 bytes, with multi-byte fields stored in big-endian order:

| Field        | Size    |
| ------------ | ------- |
| Position key | 8 bytes |
| Encoded move | 2 bytes |
| Move weight  | 2 bytes |
| Learn value  | 4 bytes |

The file must contain complete records and be sorted by position key. Invalid, unsorted, or empty files are rejected. The `learn` value is read as part of each record; move choice is weighted by the record's `weight` field.

### Position and move handling

Polyglot uses its own Zobrist key layout, so the module computes a Polyglot key from the board instead of using the engine's transposition-table key. It decodes Polyglot's compact move into the engine's packed `Move` representation and checks it against the legal moves for the position. This includes handling Polyglot castling moves, which encode the king moving to the rook's square, and promotions. The reverse encoder is also available for converting engine moves to Polyglot move values.

For a matching position, the module ignores zero-weight or illegal book moves and makes a random weighted choice among the remaining legal moves. If there is no matching position or no usable move, search proceeds normally.

### Search behavior

At the beginning of `Search::find_best_move_uci()`, after the root tablebase probe and before iterative deepening, the engine probes the book. If the book returns a move that is also among the position's legal moves, it returns that move immediately. If book use is disabled, the position has no usable entry, or the move is not legal, the normal search runs.

### Runtime book selection through UCI

The UCI options are:

| Option     | Type   | Default                                   | Purpose                                                                                                                                 |
| ---------- | ------ | ----------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------- |
| `OwnBook`  | check  | `true`                                    | Enable or disable book probing while retaining loaded book data.                                                                        |
| `BookFile` | string | `<embedded>` or `opening-book/komodo.bin` | Load a Polyglot book from the given path, unload it with `<empty>`, or select the embedded book with `<embedded>` in an embedded build. |

Example:

```
setoption name BookFile value /home/user/chess/my-book.bin
setoption name OwnBook value false
```

Paths containing spaces may be surrounded with double quotes. To load another book, set `BookFile` to its path. The engine stops an active search before applying either option.

### Build-time embedding

Embedding is enabled by default. Configure a separate build directory to select a different book:

```
cmake -S . -B build-embedded \
  -DCMAKE_BUILD_TYPE=Release \
  -DSAHERATOR_EMBED_OPENING_BOOK=ON \
  -DSAHERATOR_OPENING_BOOK_FILE=/path/to/another-book.bin
cmake --build build-embedded --config Release
```

`SAHERATOR_OPENING_BOOK_FILE` defaults to `${PROJECT_SOURCE_DIR}/opening-book/komodo.bin`. When embedding is enabled, CMake checks that the file exists and contains complete 16-byte records, then generates a header in the build directory containing the book bytes. The executable loads that data when `BookFile` is `<embedded>`, so the `.bin` file is only needed at build time. `BookFile` can still be changed through UCI to use an external book instead. Configure again after changing the input book so the generated embedded data is refreshed.

---

## Syzygy Endgame Tablebases

Saherator uses the Fathom probe library to read external Syzygy tablebase files. Tablebase data is not embedded in the executable. Syzygy is off by default: configure with `-DSAHERATOR_ENABLE_SYZYGY=ON` to default to `<project-root>/tablebases/syzygy-3-5`, based on the project source location recorded at build time, so Cute Chess can launch the engine from its build directory or another working directory. If the executable is moved away from the source checkout, set `SyzygyPath` explicitly. The tablebase folder is ignored by Git because the complete 3–5-piece set is approximately 1 GB.

Set the UCI option to the directory containing the `.rtbw` (WDL) and `.rtbz` (DTZ) files:

```
setoption name SyzygyPath value tablebases/syzygy-3-5
```

Use `setoption name SyzygyPath value <empty>` to disable tablebases. A colon-separated path list is supported on Unix-like systems; use semicolons on Windows when combining directories.

At the root, Fathom's root probe returns a tablebase-approved move and WDL result, using DTZ data when available to account for the 50-move rule. Inside search, WDL probes are used when the position has no castling rights, contains no more pieces than the loaded set supports, and the halfmove clock is zero. Positions with castling rights or unavailable table files continue through normal search. Tablebase wins and losses use decisive search scores, adjusted by ply so that faster wins are preferred; cursed wins and blessed losses are treated as draws. Probes are skipped when the side to move is in check, and WDL results are cached in the transposition table so repeated visits do not probe the files again.

Fathom is included under its MIT license in `third_party/fathom`. The Syzygy files themselves remain a separate user-managed download.

---

## Evaluation (`eval.h`)

The evaluation function uses a **tapered middlegame/endgame system** combined with **piece-square tables and positional heuristics**.

The goal is to produce a fast static evaluation that works well with alpha-beta search.

### Material + Piece-Square Tables (PSQT)

Each piece has:

* a base material value (`mgValue`, `egValue`)
* a positional bonus table (PeSTO-style)

The engine uses **separate middlegame and endgame tables**, then blends them based on game phase.

PSQT tables are:

* pawn
* knight
* bishop
* rook
* queen
* king

### Game Phase System

The engine tracks game phase dynamically based on piece composition:

Each piece contributes:

```cpp
pawn   = 0
knight = 1
bishop = 1
rook   = 2
queen  = 4
king   = 0
```

Phase is clamped to:

```cpp
MAX_PHASE = 24
```

This is used for tapered evaluation between middlegame and endgame.

### Tapered Evaluation

Final score is computed as:

```
score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE
```

This allows the engine to smoothly transition between:

* middlegame evaluation (king safety, mobility, activity)
* endgame evaluation (passed pawns, pawn advancement, king activity)

### Pawn Structure

Pawn evaluation includes:

#### Doubled pawns

Penalizes multiple pawns on the same file.
Stronger penalty in endgame, weaker in middlegame.

#### Isolated pawns

A pawn is considered isolated if no friendly pawns exist on adjacent files.
Penalty is applied per pawn.

#### Connected pawns

Rewards pawns that are defended by another friendly pawn, and pawns standing side by side (phalanx).

#### Passed pawns

A pawn is considered passed if no enemy pawns exist in its forward passed-pawn mask.
Bonus increases as the pawn advances:

* small early bonus
* very large bonus near promotion
* additional bonus for pawn support and for a clear path to promotion
* reduced by a quarter when the square in front of the pawn is occupied by an enemy piece (a blockade)

### Pawn Masks

The engine precomputes **passed pawn masks** for each square:

* squares in front of a pawn
* adjacent files included
* used for fast passed pawn detection

This avoids recomputing pawn structure dynamically during evaluation.

### Piece Mobility

Knights, bishops, rooks and queens receive bonuses based on the number of available squares they attack.

* friendly occupied squares are excluded
* squares attacked by enemy pawns are excluded (safe mobility)
* greater mobility generally receives a higher bonus

This rewards active piece placement and control of the board.

### Piece Outposts

Knights and bishops are rewarded for occupying advanced outpost squares (4th to 6th rank from their side).
An outpost must:

* be supported by a friendly pawn
* be impossible to challenge by an enemy pawn, now or later: no enemy pawn may stand on an adjacent file ahead of the piece

This rewards stable, advanced minor-piece positions.

### Rook Activity

Rooks are rewarded for file and rank activity:

#### Open file

No pawns on the file - highest bonus

#### Semi-open file

Only enemy pawns present - smaller bonus

#### Seventh rank

Rooks occupying the seventh rank receive an additional bonus.
This encourages rooks to occupy active lines and penetrate the opponent's position.

### Bishop Pair

If a side has two bishops:

* bonus in middlegame
* slightly larger bonus in endgame

This reflects long-term diagonal dominance.

### Endgame Scaling

Two adjustments reduce the value of advantages that are unlikely to convert:

#### Opposite-colored bishop endings

When each side has exactly one bishop, the bishops stand on opposite-colored squares, and there are no knights, rooks or queens, the endgame score is halved.
These positions are notoriously drawish even with extra pawns.

#### Fifty-move rule

The final score is scaled by `(200 - halfmove) / 200`, with the halfmove clock capped at 100. The closer the game is to a fifty-move draw, the less any advantage is worth.
This pushes the search toward progress (pawn moves, captures) instead of shuffling.

This scaling is not part of the position hash, so a transposition table entry reached with a different clock value can be slightly off. This is a deliberate trade-off.

### King Safety (middlegame score only)

King safety is evaluated using two components:

#### Pawn shield

Evaluates friendly pawns directly in front of the king (and its two neighboring files):

* a pawn one rank ahead gives a bonus, a missing one gives a small penalty
* a pawn two ranks ahead gives a smaller extra bonus
* only counted while the opponent still has a queen

#### Enemy attack pressure

Enemy pieces attacking the king zone contribute to king danger.

* actual piece attack maps are used
* stronger attacking pieces contribute more pressure
* multiple attacking pieces increase the danger

This provides a more positionally accurate approximation of attacking pressure than simple piece-to-king distance.

### Evaluation Flow

The evaluation runs in the following order:

1. Piece loop (material + PSQT + phase)
2. Attack-map construction
3. Pawn structure evaluation (including passed pawns)
4. Piece mobility and outpost evaluation
5. Rook file and rank bonuses
6. Bishop pair bonus
7. Opposite-colored bishop scaling (endgame score)
8. King safety
9. Final tapered blend
10. Fifty-move clock scaling
11. Side-to-move adjustment and tempo bonus

### Side to Move Adjustment

The evaluation is accumulated from White's perspective and converted to the side-to-move perspective at the end.

A tempo bonus is also awarded to the side to move.

```cpp
return (board.stm == WHITE ? score : -score) + TEMPO;
```

This ensures evaluation is always from the perspective of the side to move, where a positive score is favorable.

### Future Improvements

Potential upgrades include:

* backward pawn evaluation
* hanging-piece detection
* more advanced pawn structure evaluation
* further king safety improvements
* evaluation parameter tuning (Texel tuning)

* note: a static insufficient-material draw rule (bare kings or a lone minor piece) was tried and measured about -10 Elo in SPRT, so it was removed.

---

## Search (`search.h`)

The search module is responsible for exploring the game tree and finding the best move within a given time or depth constraint.

It is built around a **Negamax alpha-beta framework with principal variation search (PVS)**, extended with modern pruning, reduction and ordering techniques:

- transposition table acceleration (2-way buckets)
- move ordering (TT move, captures, killers, history)
- pruning (null move, reverse futility, futility, late move pruning)
- late move reductions and internal iterative reduction
- quiescence stabilization with check evasions
- iterative deepening with aspiration windows
- Syzygy tablebase and opening book probing

This allows for **fast cutoff-heavy search behavior while maintaining tactical stability**.

### Core Search Architecture

Main entry point used by the UCI layer:

```
find_best_move_uci(Board &board, int maxDepth = MAX_SEARCH_DEPTH)
```

`MAX_SEARCH_DEPTH` (64) is the default and maximum iteration depth.

A search proceeds in this order:

1. If the root has no legal moves, a null move is returned with a mate or stalemate score.
2. Root tablebase probe (Fathom). A hit returns the tablebase move immediately.
3. Opening book probe. The book move must be among the legal moves, otherwise it is ignored.
4. If there is exactly one legal move and a clock is running, it is played immediately.
5. Iterative deepening (see below).
6. If no iteration produced a move (search stopped almost instantly), the first legal move is returned instead of a null move.
7. The ponder move is taken from the principal variation and validated against the legal moves.
8. While pondering or in `go infinite`, the function waits for `stop` or `ponderhit` before returning, as UCI requires.

The search returns the best result found, which is normally the last completed iteration (see **Root Search** for when a partial iteration is used).

### Negamax Search

```
negamax(Board &board, int depth, int alpha, int beta)
```

Core recursive function of the engine. It is a thin wrapper around an internal search node function that also tracks whether a null move is allowed.

Features:

- alpha-beta pruning with PVS
- transposition table cuts (non-PV nodes only)
- tablebase probing
- mate distance pruning
- reverse futility pruning
- null move pruning
- internal iterative reduction
- late move pruning and futility pruning
- check extensions
- late move reductions (LMR)
- repetition + 50-move rule detection

Order of work inside a node:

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

The search is fail-soft: nodes return the best score found even when it lies outside the window.

The "improving" flag is true when the static evaluation is higher than it was two plies earlier. It makes pruning and reductions slightly more or less aggressive.

### Quiescence Search

```
quiescence(Board &board, int alpha, int beta)
```

Used when depth reaches zero. Prevents the horizon effect by resolving captures.

Includes:

- repetition and 50-move draw detection
- TT and tablebase probing
- stand-pat evaluation
- per-move delta pruning (captured piece value + 200 margin; promotions and in-check nodes exempt)
- capture ordering (MVV-LVA)

When the side to move is **in check**, there is no stand-pat: every legal evasion is searched, and a checkmate is detected if none exist.

Known limitation: quiet promotions are not searched because `generate_captures()` does not produce them.

### Transposition Table

Dynamically allocated hash table indexed by the position's Zobrist key.

The table is allocated at startup and its size can be configured through the `Hash` UCI option.

Supported sizes range from **4 MB to 512 MB**, with a default of **16 MB**.

Each entry stores:

- position key
- best move
- score (16-bit)
- node flag (exact / upper bound / lower bound)
- search depth (8-bit)

Entries are grouped into **buckets of two adjacent slots** inside the same array.

The total number of entries depends on the allocated memory and the size of `TTEntry`. The number of buckets is rounded down to a power of two, allowing fast indexing through a bitmask.

Replacement strategy:

- slot 0 is depth-preferred
- slot 1 is always-replace
- when a new position displaces slot 0, the old entry is demoted to slot 1
- a shallower result never overwrites a deeper result for the same position

The table is resized through `Search::resize_tt()`. Resizing allocates a new table and replaces the previous allocation. Existing entries are discarded when the table is resized.

`Search::clear_tt()` clears all entries without changing the allocated size.

`Search::new_game()` clears the transposition table, killer moves and history. It is called on `ucinewgame`.

Used for:

- pruning repeated positions (non-PV nodes)
- move ordering
- extracting the principal variation and ponder move

Mate and tablebase scores are stored relative to the node (adjusted by ply) and converted back when read. Tablebase hits are stored at a very high depth so they are reused instead of being probed again.

### Move Ordering

Moves are scored once per node and selected one at a time (selection step), which is cheaper than sorting because most nodes cut off within the first few moves.

Priority:

1. transposition table move
2. queen promotions (captures first)
3. captures (MVV-LVA by piece type)
4. killer moves
5. quiet moves by history score
6. underpromotions

Killer moves are stored per ply.

### History Heuristic

History is stored per side and from-to square pair.

- Quiet moves that cause a beta cutoff receive a bonus (depth², capped).
- Quiet moves searched before the cutoff receive the same amount as a malus.
- Updates use gravity normalization so values stay bounded.
- Between searches the table is halved (aged) rather than cleared.

### Killer Moves

Two killer moves are stored per ply:

- non-capture moves that cause beta cutoffs
- prioritized in future searches at the same ply

They are cleared at the start of each search.

### Reverse Futility Pruning

Applied in non-PV, non-check nodes at depth 6 or less, when beta is not a mate/tablebase score.

If the static evaluation exceeds beta by `100 * depth`, the node returns `eval - margin` without searching.

Used to avoid spending time on positions that are already evaluated as significantly better than the opponent can tolerate.

### Null Move Pruning

Applied in non-PV, non-check nodes with depth 3 or more, when the static evaluation is at least beta and the side to move has non-pawn material.

The reduction is `3 + depth / 4 + min((eval - beta) / 200, 3)`.

If the null move search still fails high, the node is cut off. A mate or tablebase score is never returned from a null move search (beta is returned instead). Two null moves in a row are not allowed.

### Internal Iterative Reduction

At depth 4 or more, when no transposition table move exists, the node is searched one ply shallower.

### Late Move Pruning and Futility Pruning

Both apply only to quiet, non-checking moves, after the first move, in non-PV nodes that are not in check.

- **Late move pruning** (depth 6 or less): skips quiet moves beyond `3 + depth²` (half that when not improving).
- **Futility pruning** (depth 3 or less): skips quiet moves when `eval + 120 + 90 * depth <= alpha`.

### Late Move Reductions (LMR)

Moves searched later in move ordering are searched at reduced depth.

Conditions:

- not a capture or promotion
- does not give check
- depth 3 or more
- move index 3 or later (4 or later in PV nodes)

The base reduction comes from a logarithmic table of depth and move number. It is reduced in PV nodes, for killer moves and for moves with a good history score, and increased when the position is not improving. It never reduces the search below depth 1.

If the reduced search improves alpha, a full-depth null-window re-search follows. In PV nodes a full-window re-search is done if the move is still between alpha and beta. Moves searched without a reduction are not searched twice.

### Check Extensions

If a move gives check, its search depth is increased by 1.

The extension is bounded: it only applies while the distance from the root is less than twice the current iteration depth, which prevents runaway check sequences.

### Aspiration Windows

At the root, each iteration after the first starts with a narrow window (±20) around the previous score:

- if the score falls below the window, alpha is lowered and the root is re-searched
- if the score rises above it, beta is raised and the root is re-searched (the proven move is searched first)
- the window grows on every failure, up to a full window
- otherwise the result is accepted

This improves efficiency in stable positions.

### Repetition & Draw Detection

Search terminates branches early if:

- a position repeats **inside the search tree** (a single repetition is treated as a draw)
- a position from before the root occurs for the third time (three-fold repetition)
- the 50-move rule is reached (a checkmate delivered on that move still counts)

The repetition scan only looks back as far as the halfmove clock allows, stays inside the stored history, and does not cross null moves.

Because of this, the en passant square is only recorded when a capture is actually possible (see Board), otherwise identical positions would hash differently and repetitions would be missed.

### Mate and Tablebase Scores

Mate scores are stored as large bounded values and adjusted by `board.ply` so that faster mates are preferred. Tablebase wins and losses use a slightly lower base value, also adjusted by ply.

Scores are converted to root-relative form for output: `score mate N` for forced mates, `score cp N` otherwise.

On timed searches the engine stops deepening once a mate has been proven and the search depth has passed its length.

### Time Management Integration

Search is time-controlled via:

- `allocatedTimeMs` (hard limit) and a separate soft limit
- `stopSearch` flag
- periodic time checks (every ~2048 nodes)
- adaptive soft deadline based on search instability

The time manager supplies a nominal time for the move. Search derives two deadlines from it:

- **hard deadline**: the search stops immediately when reached. In clock-based play it is up to 3x the nominal time, capped at a quarter of the remaining clock. For `go movetime` it is the requested time minus a small safety margin.
- **soft deadline**: no new iteration is started once it is reached. It starts at the nominal time and is scaled between about 75% (stable) and 170% (unstable) after each iteration. For `go movetime` it equals the hard deadline.

Search instability is measured using:

- changes in the best root move
- significant evaluation swings between iterations
- aspiration window re-searches

Unstable positions are allowed more time, while stable positions can stop earlier.

Before starting an iteration, search predicts its duration from a smoothed growth factor (iterations shorter than 2 ms are ignored) and skips it if a fraction of the predicted cost would no longer fit before the soft deadline. Because partial iterations are usable, fixed `movetime` searches keep going until the deadline.

Pondering mode disables time cutoff checks. The stop flag is re-armed by `Search::set_time_control()`, which the UCI thread calls after the previous search was joined, so a `stop` arriving right after `go` is never lost.

### Iterative Deepening

Search runs depth by depth:

```
depth 1 → quick best guess
depth 2 → refinement
depth 3 → refinement
...
```

Each iteration improves move ordering for the next one.

After every completed iteration the engine prints a UCI `info` line with depth, score, time, nodes, nodes per second and the principal variation (built from the transposition table and validated move by move).

### Root Search

```
search_root()
```

Handles:

- full move list generation
- ordering with the previous iteration's best move first (the root is never stored in the TT)
- PVS: first move with a full window, others with a null window and re-search
- evaluating each root move via negamax

A **partially completed iteration** is used when search is stopped mid-iteration, but only if it found a move that genuinely beat the window, or if an earlier aspiration pass already proved a move. Otherwise the previous iteration's result is kept.

Root move information is also used by time management to estimate position complexity.

### Future Improvements

- static exchange evaluation (SEE) for capture ordering and pruning
- quiet promotions in quiescence search
- transposition table entry aging and prefetching
- staged move generation
- tuning of pruning and reduction margins
- singular extensions
- razoring
- SMP parallel search
- neural evaluation integration

---

## Time Management (`timeman.h`)

This module handles how much time the engine should spend per move based on UCI time controls and the characteristics of the current position.

UCI gives time --> timeman allocates budget --> iterative deepening search runs --> search monitors time and instability --> stops safely --> returns best completed depth result.

### TimeControl

```
struct TimeControl {...};
```

Represents time data from UCI `go` command.

Stores:

- remaining time for both sides (`wtime / btime`)
- increment for both sides (`winc / binc`)
- fixed move time (`movetime`)
- moves remaining until the next time control (`movestogo`)
- whether the search is infinite (`infinite`), set by `go infinite` or a bare `go`

### Time Allocation

```
int allocate_time(const Board& board, const TimeControl& tc);
```

Returns how many milliseconds the engine should think for the current move.

This function:

- Uses remaining clock time (`wtime / btime`)
- Adds a portion of increment (`winc / binc`)
- Adjusts allocation based on game phase
- Uses an estimated number of remaining moves when `movestogo` is not provided
- Respects `movestogo` when supplied
- Keeps a safety reserve to reduce the risk of flagging
- Uses a minimum thinking time when sufficient clock time is available

Game phase is estimated from remaining material:

- opening → more conservative allocation
- middlegame → larger allocation
- endgame → adjusted allocation based on the estimated remaining game length

Increment usage is adjusted according to the remaining clock:

- lower clocks use a more conservative increment factor
- larger clocks allow more increment to be used

If `movetime` is set, it overrides normal clock-based allocation.

### Position Complexity Adjustment

```
int adjust_time_for_complexity(
    const Board& board,
    const TimeControl& tc,
    int allocatedMs,
    int legalMoves,
    int forcingMoves
);
```

Adjusts the initial time allocation according to the complexity of the root position.

Considers:

- number of legal moves
- number of forcing moves, including captures and promotions

More complex positions receive additional time, subject to the available clock and safety reserve.

Fixed `movetime` searches are not adjusted by this function.

### Search Time Management

The time allocated by this module is the **nominal** time for the move. Search dynamically manages it using two deadlines:

- **soft deadline** – no new iteration is started after it. It starts at the nominal time and is scaled between about 75% and 170% of it
- **hard deadline** – the search stops immediately. In clock-based play it is up to 3x the nominal time, capped at a quarter of the remaining clock

The soft deadline is adjusted according to search instability:

- best move changes between iterations
- significant evaluation swings
- aspiration window re-searches

Unstable searches can use a larger portion of their allocated time. Stable searches can stop earlier.

Fixed `movetime` searches use the requested time minus a small safety margin for both deadlines, since a partially completed iteration can still be used.

### Iteration Time Prediction

Search monitors the duration of completed iterations and estimates the time required for the next one.

The prediction uses a smoothed growth factor based on previous iteration durations. Iterations shorter than 2 ms are ignored because their ratios are too noisy.

Before starting another iteration, search checks whether a fraction of the predicted duration still fits before the soft deadline. Fixed `movetime` searches always start the next iteration until the deadline.

This avoids spending time on an iteration that is unlikely to produce a useful result.

### Pondering Integration

When pondering, normal time cutoffs are disabled.

When a `ponderhit` command is received, time management recalculates the available budget using the current clock information and position complexity, and the budget clock restarts from that moment.

### Future Improvements

- persistent clock-usage tracking across moves
- more advanced tactical complexity estimation
- evaluation-aware time allocation
- improved root-move instability detection

---
