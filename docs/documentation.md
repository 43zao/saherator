# saherator-1.0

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

This is currently used for transposition tables in search.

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
- `OwnBook` (`check`, default `true`) enables or disables opening-book moves.
- `BookFile` (`string`) selects a Polyglot `.bin` file. The default is `<embedded>` in the default build and `opening-book/komodo.bin` when embedding is disabled.
- `SyzygyPath` (`string`) selects one or more directories containing Syzygy `.rtbw` and `.rtbz` files. Its default resolves to `<project-root>/tablebases/syzygy-3-5`, independent of the engine's working directory.

Examples sent by a UCI GUI:

```
setoption name OwnBook value false
setoption name OwnBook value true
setoption name BookFile value /path/to/my-book.bin
setoption name SyzygyPath value /path/to/syzygy
```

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

`Search::find_best_move()`

The worker thread returns:

`bestmove <move>`

If a ponder move is available, it is also included:

`bestmove <move> ponder <move>`

If no best move is available, the engine returns:

`bestmove 0000`

UCI output is protected by a mutex to prevent concurrent threads from writing to standard output simultaneously.

### Time Control Commands

The `go` command supports several search parameters:

| Parameter         | Purpose                                               |
| ----------------- | ----------------------------------------------------- |
| `depth`           | Maximum search depth                                  |
| `movetime`        | Fixed time allocation in milliseconds                 |
| `wtime` / `btime` | Remaining clock time for each side                    |
| `winc` / `binc`   | Clock increment for each side                         |
| `movestogo`       | Number of moves remaining until the next time control |
| `infinite`        | Search without a normal time limit                    |
| `ponder`          | Start searching while waiting for the opponent's move |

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

### Initialization

At startup, the UCI loop initializes the engine's required subsystems:

- move generation tables
- attack and between-square tables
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

At the beginning of `Search::find_best_move()`, the engine probes the book before iterative deepening. If a legal book move is found, it returns that move immediately. If book use is disabled or the position has no usable entry, the normal search runs.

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

Saherator uses the Fathom probe library to read external Syzygy tablebase files. Tablebase data is not embedded in the executable. The default path resolves to `<project-root>/tablebases/syzygy-3-5`, based on the project source location recorded at build time, so Cute Chess can launch the engine from its build directory or another working directory. If the executable is moved away from the source checkout, set `SyzygyPath` explicitly. The tablebase folder is ignored by Git because the complete 3–5-piece set is approximately 1 GB.

Set the UCI option to the directory containing the `.rtbw` (WDL) and `.rtbz` (DTZ) files:

```
setoption name SyzygyPath value tablebases/syzygy-3-5
```

Use `setoption name SyzygyPath value <empty>` to disable tablebases. A colon-separated path list is supported on Unix-like systems; use semicolons on Windows when combining directories.

At the root, Fathom's root probe returns a tablebase-approved move and WDL result, using DTZ data when available to account for the 50-move rule. Inside search, WDL probes are used when the position has no castling rights, contains no more pieces than the loaded set supports, and the halfmove clock is zero. Positions with castling rights or unavailable table files continue through normal search. Tablebase wins and losses use decisive search scores; cursed wins and blessed losses are treated as draws.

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
Stronger penalty in middlegame, weaker in endgame.

#### Isolated pawns

A pawn is considered isolated if no friendly pawns exist on adjacent files.
Penalty is applied per pawn.

#### Connected pawns

Rewards pawns that support or are supported by other friendly pawns.
Includes bonuses for connected pawn formations and phalanxes.

#### Passed pawns

A pawn is considered passed if no enemy pawns exist in its forward passed-pawn mask.
Bonus increases as the pawn advances:

* small early bonus
* very large bonus near promotion
* additional consideration for pawn support and a clear promotion path

### Pawn Masks

The engine precomputes **passed pawn masks** for each square:

* squares in front of a pawn
* adjacent files included
* used for fast passed pawn detection

This avoids recomputing pawn structure dynamically during evaluation.

### Piece Mobility

Knights, bishops, rooks and queens receive bonuses based on the number of available squares they attack.

* friendly occupied squares are excluded
* greater mobility generally receives a higher bonus

This rewards active piece placement and control of the board.

### Piece Outposts

Knights and bishops are rewarded for occupying advanced outpost squares.
An outpost must:

* be supported by a friendly pawn
* be protected against enemy pawn challenges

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

### King Safety

King safety is evaluated using two components:

#### Pawn shield

Evaluates friendly pawn protection in front of the king.
Result:

* no pawns - heavier penalty
* partial pawn shield - moderate penalty
* sufficient pawn protection - reduced penalty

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
3. Pawn structure evaluation
4. Passed pawn evaluation
5. Piece mobility and outpost evaluation
6. Rook file and rank bonuses
7. Bishop pair bonus
8. King safety
9. Final tapered blend
10. Side-to-move adjustment and tempo bonus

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

---

## Search (`search.h`)

The search module is responsible for exploring the game tree and finding the best move within a given time or depth constraint.

It is built around a **Negamax alpha-beta framework**, extended with multiple modern pruning and ordering techniques:

- transposition table acceleration
- aggressive move ordering
- pruning (null move, LMR...)
- quiescence stabilization
- iterative deepening with aspiration windows

This allows for **fast cutoff-heavy search behavior while maintaining tactical stability**.

### Core Search Architecture

Main entry point:

```
find_best_move()
```

Search progressively increases depth until time runs out, always returning the best completed iteration.

### Negamax Search

```
negamax(Board &board, int depth, int alpha, int beta)
```

Core recursive function of the engine.

Features:

- alpha-beta pruning
- transposition table cuts
- mate distance pruning
- null move pruning
- reverse futility pruning
- check extensions
- late move reductions (LMR)
- principal variation search (PVS-style re-search)
- repetition + 50-move rule detection

Mate scores are adjusted by ply to prefer faster mates.

### Quiescence Search

```
quiescence(Board &board, int alpha, int beta)
```

Used when depth reaches zero.

Only evaluates **capture moves**, preventing horizon effect.

Includes:

- stand-pat evaluation
- delta pruning
- TT cutoffs
- capture ordering (MVV-LVA)

### Transposition Table

Fixed-size hash table indexed by Zobrist key:

Stores:

- position key
- best move
- score
- search depth
- node flag (exact / alpha / beta)

Used for:

- pruning repeated positions
- move ordering
- improving cutoff rates

### Move Ordering

Moves are ordered before search to maximize pruning efficiency.

Priority:

1. transposition table move
2. captures (MVV-LVA)
3. killer moves
4. history heuristic

Killer moves are stored per ply.

History heuristic rewards quiet moves that cause beta cutoffs.

### Reverse Futility Pruning

Applied in quiet, non-check positions at shallow search depths.

If the evaluation already exceeds beta by a depth-dependent margin, the search immediately returns a beta cutoff.

Used to avoid spending time on positions that are already evaluated as significantly better than the opponent can tolerate.

### Null Move Pruning

Applied in non-check positions with sufficient material:

If a reduced-depth search after a null move still fails high, the position is cut off.

Used to detect overwhelmingly strong positions early.

### Late Move Reductions (LMR)

Moves searched later in move ordering are searched at reduced depth.

Conditions:

- not a capture or promotion
- not in check
- late in move list
- sufficient depth

If reduced search improves alpha, full re-search is performed.

### Check Extensions

If the side to move is in check, depth is increased by 1.

This ensures forced lines are searched more accurately.

### Aspiration Windows

At root, search starts with a narrow window around previous score:

- if score is outside window - re-search with wider bounds
- otherwise accept result

This improves efficiency in stable positions.

### Repetition & Draw Detection

Search terminates branches early if:

- 3-fold repetition is detected (via Zobrist history)
- 50-move rule is reached

### Mate Handling

Mate scores are stored as large bounded values.

They are adjusted by `board.ply` so that faster mates are preferred.

### Time Management Integration

Search is time-controlled via:

- `allocatedTimeMs`
- `stopSearch` flag
- periodic time checks (every \~2048 nodes)
- adaptive soft deadline based on search instability
- hard deadline to prevent excessive time usage

Search predicts the duration of the next iteration using observed iteration growth and avoids starting an iteration that is unlikely to finish within the remaining budget.

Search instability is measured using:

- changes in the best root move
- significant evaluation swings between iterations
- aspiration window re-searches

Unstable positions are allowed more time, while stable positions can stop earlier.

Pondering mode disables time cutoff checks.

### Iterative Deepening

Search runs depth by depth:

```
depth 1 → quick best guess
depth 2 → refinement
depth 3 → refinement
...
```

Each iteration improves move ordering for the next one.

Iteration durations are monitored to estimate the cost of the next iteration. This helps the engine avoid starting a search iteration that is unlikely to complete before its deadline.

The best move from the last completed iteration is preserved if search stops during a deeper iteration.

### Root Search

```
search_root()
```

Handles:

- full move list generation
- ordering using TT move
- evaluating each root move via negamax
- extracting ponder move from TT

Root move information is also used by time management to estimate position complexity.

### History Heuristic

Quiet moves that cause beta cutoffs are rewarded:

- scaled by depth²
- normalized to prevent overflow
- stored per from-to square pair

This improves long-term move ordering quality.

### Killer Moves

Two killer moves are stored per ply:

- non-capture moves that cause beta cutoffs
- prioritized in future searches at same depth

### Future Improvements

- singular extensions
- razoring
- improved SEE-based pruning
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

Search dynamically manages its allocated time using two deadlines:

- **soft deadline** – determines when the engine should normally stop searching
- **hard deadline** – prevents search from exceeding its allocated time

The soft deadline is adjusted according to search instability:

- best move changes between iterations
- significant evaluation swings
- aspiration window re-searches

Unstable searches can use a larger portion of their allocated time. Stable searches can stop earlier.

Fixed `movetime` searches use a soft deadline close to the hard deadline.

### Iteration Time Prediction

Search monitors the duration of completed iterations and estimates the time required for the next one.

The prediction uses a smoothed growth factor based on previous iteration durations.

Before starting another iteration, search checks whether the predicted duration, including a safety margin, fits within the remaining time budget.

This reduces the risk of spending time on an iteration that cannot finish before the deadline.

### Pondering Integration

When pondering, normal time cutoffs are disabled.

When a `ponderhit` command is received, time management recalculates the available budget using the current clock information and position complexity.

### Future Improvements

- persistent clock-usage tracking across moves
- more advanced tactical complexity estimation
- evaluation-aware time allocation
- improved root-move instability detection

---
