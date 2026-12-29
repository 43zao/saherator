# Šaherator

A bitboard-based chess engine written from scratch in C++17.

Built with passion as a learning project that connects my career with my favorite pastime. :]

[v1.8.1 - Estimated single-threaded strength of ~3050 Elo on the CCRL Blitz scale!](#playing-strength)

[Challenge Šaherator on Lichess!](https://lichess.org/@/saherator)

## Features

### Move generation and evaluation

- Legal, pseudo-legal and capture-only move generation with magic bitboards
- Perft with a breakdown by root move and detailed move statistics
- Tapered evaluation with Texel-tuned piece-square tables and positional weights refined after depth-10 self-play
  - Material and piece-square tables for the middlegame and endgame
  - King shelter and attack pressure
  - Pawn structure and passed pawns
  - Safe mobility, minor-piece outposts, rook activity and the bishop pair

### Search

- Iterative deepening with aspiration windows
- Negamax with alpha-beta pruning and principal variation search (PVS)
- Staged move generation and ordering (TT move, SEE with MVV-LVA, killers, quiet, continuation and capture history)
- Late move reductions (log-based table), history pruning, stage-aware late move and futility pruning
- Reverse futility, null move pruning and ProbCut
- Internal iterative reduction and mate distance pruning
- Singular extensions, bounded by distance from the root
- Lazy static exchange evaluation (SEE) in main search and threshold SEE in quiescence
- Quiescence search with promotions, check evasions, stalemate detection and delta pruning
- Dynamically allocated transposition table with 2-way buckets, generation aging and clock-aware keys near the 50-move limit
- Pawn correction history in main search and quiescence
- Draw detection for bare kings and a single bishop or knight against a bare king
- Lazy SMP with up to 64 search threads and a shared transposition table

### UCI, time controls and external resources

- UCI support with mate scores and principal variation output
- Time management with a hard deadline and a soft deadline that adapts to search stability
- Pondering
- Weighted Polyglot opening book
- Syzygy endgame tablebase probing

## Playing strength

### v1.8.1 · December 2026

Šaherator v1.8.1 has an estimated strength of **~3050 Elo** on the [CCRL Blitz scale](https://computerchess.org.uk/404/rating_list_all.html). Šaherator scored **53.35%** across 1,000 games against five full-strength opponents.

| Opponent | CCRL Blitz | Games | Wins | Draws | Losses | Score | Implied Elo |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stash 25.0 | 2932 | 200 | 80 | 87 | 33 | 61.75% | 3015 |
| Stash 27.0 | 3049 | 200 | 68 | 82 | 50 | 54.50% | 3080 |
| Stash 28.0 | 3082 | 200 | 45 | 89 | 66 | 44.75% | 3045 |
| Patricia 1.0 | 3046 | 200 | 63 | 78 | 59 | 51.00% | 3053 |
| Gyatso 1.3.0 | 3053 | 200 | 73 | 73 | 54 | 54.75% | 3086 |
| **Total** | | **1,000** | **329** | **409** | **262** | **53.35%** | **3055** |

Each match used fastchess at 60+0.6 with one thread and 256 MB of hash per engine. Each engine played both colors from 100 openings drawn from `8moves_v3.pgn`.

The weighted estimate is 3055 Elo (approximate 95% confidence interval of 3039–3072). Each match is weighted by the inverse variance of its Elo difference, calculated from opening pairs. The interval covers sampling uncertainty assuming fixed opponent ratings and independent pairs. Three opponents belong to the same engine family.

## Building

Build with CMake 3.14 or newer, a C++17 compiler and a C compiler with C11 atomics for Fathom.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Local GCC and Clang Release builds use `-march=native` and link-time optimization by default. To disable both for a portable build, add `-DSAHERATOR_NATIVE_OPTIMIZATION=OFF` to the first command. This is also how the release workflow builds the downloadable binaries. Before publication, the release workflow checks each Linux and Windows binary’s UCI version and embedded opening book, then runs the engine and UCI tests.

For example, tag `v1.8.1` produces `Saherator-v1.8.1-linux-x64` and `Saherator-v1.8.1-windows-x64.exe`. Both report `id name Saherator v1.8.1` over UCI. Local builds keep the executable name `Saherator` and use the Git description at CMake configure time, falling back to `dev` without Git metadata. Set `-DSAHERATOR_VERSION=v1.8.1` to supply a version explicitly.

The default build embeds `opening-book/komodo.bin`. You only need the file at build time. Syzygy tablebases stay external.

## Running the engine

Select the executable in a UCI-compatible GUI or start it from a terminal. With the build commands above, run `./build/Saherator` on Linux or `.\build\Release\Saherator.exe` in PowerShell with the Visual Studio generator.

For a short search, enter these commands one at a time in the engine console.

```text
uci
setoption name OwnBook value false
isready
ucinewgame
position startpos moves e2e4 e7e5
go depth 10
```

Wait for `uciok` after `uci` and `readyok` after `isready`. Disabling the book forces a search even if the opening is in the book. Wait for `bestmove` before sending `quit`.

## UCI options

| Option | Default | Purpose |
| --- | --- | --- |
| `Threads` | `1` | Total search workers, including the main worker (1–64). |
| `Hash` | `16` MB | Set the transposition table budget from 4 to 512 MB. Allocation rounds down to a power of two. |
| `Ponder` | `true` | Honor `go ponder` while the opponent thinks. |
| `OwnBook` | `true` | Enable opening book moves. |
| `BookFile` | `<embedded>` | Select a Polyglot `.bin` file or unload the book with `<empty>`. |
| `SyzygyPath` | `<empty>` | Select tablebase directories or disable probing with `<empty>`. |

```text
setoption name Threads value 4
setoption name Hash value 64
setoption name BookFile value /path/to/my-book.bin
setoption name SyzygyPath value /path/to/syzygy
```

All workers share the configured hash budget. With multiple threads, different search timings can produce different moves. See [Lazy SMP](docs/documentation.md#lazy-smp) for worker coordination and node reporting.

The engine accepts `go depth` values from 1 to 64. It reports invalid [positions](docs/documentation.md#position-parsing) and [search limits](docs/documentation.md#time-control-commands) through `info string` and keeps the previous position or active search intact.

For clock-based play, supply the clock for the side to move. `go infinite` ignores clock and `movetime` deadlines. The engine ignores `ponderhit` outside a ponder search.

### Syzygy setup

Every build includes Fathom. Set `SyzygyPath` in your GUI to enable [tablebase probing](docs/documentation.md#syzygy-endgame-tablebases) without rebuilding. To use the source checkout’s `tablebases/syzygy-3-5` directory by default, configure with `-DSAHERATOR_ENABLE_SYZYGY=ON`.

### Opening book setup

To embed another Polyglot book, set its path at configure time.

```sh
cmake -S . -B build-embedded \
  -DCMAKE_BUILD_TYPE=Release \
  -DSAHERATOR_EMBED_OPENING_BOOK=ON \
  -DSAHERATOR_OPENING_BOOK_FILE=/path/to/another-book.bin
cmake --build build-embedded --config Release
```

To build without an embedded book, configure with `-DSAHERATOR_EMBED_OPENING_BOOK=OFF`. In that build, `BookFile` defaults to `opening-book/komodo.bin`. Set `OwnBook` to `false` to disable book moves in either build.

For the file format, runtime configuration, and supported UCI options, see [Opening book support](docs/documentation.md#opening-book-support).

## Testing

Send `test` in the UCI console to run the [correctness checks and NPS benchmarks](docs/documentation.md#self-tests-and-benchmarks). Run `python3 tests/test_uci.py /path/to/Saherator` for the full suite with UCI integration checks. To reproduce the release checks, append `--release-version` followed by the expected Git tag.

Use `go perft 5` for a move-by-move divide of the current position. The engine still answers `isready` while counting. Send `stop` to cancel.

## Roadmap

See the [development roadmap](docs/documentation.md#development-roadmap) for proposed search, evaluation and time management changes.

## Documentation

See the [engine documentation](docs/documentation.md).
