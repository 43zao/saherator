<h1 align="center">♞ Šaherator</h1>

<p align="center">
  A UCI chess engine written from scratch in <strong>C++17</strong>.<br>
  I wanted to build a chess engine that could beat me. I may have overdone it a bit. :]
</p>

<p align="center">
  <strong><a href="#download">Download</a></strong> ·
  <strong><a href="https://lichess.org/@/saherator">Play Šaherator on Lichess</a></strong> ·
  <a href="#playing-strength">Playing strength</a> ·
  <a href="#building">Build from source</a> ·
  <a href="docs/documentation.md">Documentation</a>
</p>

<p align="center">
  <a href="#playing-strength">v1.9.0 gauntlet · <strong>Estimated 3224 Elo</strong> on the CCRL Blitz scale · 1 thread</a>
</p>

## Download

For 64-bit Intel and AMD computers, open the [latest release](https://github.com/43zao/saherator/releases/latest) and expand **Assets**. You only need one file. Match the end of the filename to your operating system.

| System | Recommended · v2 | Modern CPUs · v3 | If v2 won't start |
| :--- | :--- | :--- | :--- |
| **Windows** | `windows-x64-v2.exe` | `windows-x64-v3.exe` | `windows-x64.exe` |
| **Linux** | `linux-x64-v2` | `linux-x64-v3` | `linux-x64` |

Try **v3** for extra speed on most Intel Core processors from Haswell (2013) onward or AMD Ryzen processors based on Zen 3 (2020) or newer. **If you're unsure, choose v2.**

On Linux, open the file’s properties and allow it to run as a program.

> [!TIP]
> **How do I play?** Open your chess program, choose the option to add a UCI engine and select the file you downloaded. You can also [play on Lichess](https://lichess.org/@/saherator) without installing anything.

<details>
<summary><strong>Should I use v3?</strong> Processor support and Linux setup</summary>

The builds contain the same engine. The difference is which processor instructions they can use.

| Build | CPU target | When to use it |
| :--- | :--- | :--- |
| **v2** | `x86-64-v2` | Recommended starting point. Requires the v2 instruction set, including SSE4.2 and POPCNT. |
| **v3** | `x86-64-v3` | Requires the full v3 instruction set, including AVX2 and BMI2. |
| **Baseline** | `x86-64` | Widest compatibility. Choose the file without a `-v2` or `-v3` suffix. |

On **AMD Zen 1, Zen+ and Zen 2**, v2 may be faster even when v3 is supported. These processors execute PEXT slowly. The v3 build uses PEXT for sliding pieces, while v2 and baseline use magic bitboards.

On Linux with recent glibc, you can check which levels are marked `supported` by running this command where the engine will run, including inside a VM or container.

```sh
/lib64/ld-linux-x86-64.so.2 --help | grep x86-64-
```

Linux release binaries are statically linked. Windows builds link the GCC and C++ runtimes statically and use standard Windows system DLLs. No separate MinGW installation is required.

</details>

## Playing strength

Using handcrafted evaluation, **Šaherator v1.9.0** scored **53.25%** over 1,000 games against five opponents. That puts its estimated strength at **3224 Elo** on the [CCRL Blitz scale](https://computerchess.org.uk/404/rating_list_all.html).

Each match used fastchess at 60+0.6 with one thread and 256 MB of hash per engine. The engines played 100 openings from `8moves_v3.pgn` per match, switching colors for the second game of each pair.

| Opponent | CCRL Blitz | Games | Wins | Draws | Losses | Score | Implied Elo |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stash 31.0 | 3208 | 200 | 55 | 93 | 52 | 50.75% | 3213 |
| Avalanche 1.4.0 | 3206 | 200 | 70 | 85 | 45 | 56.25% | 3250 |
| GOOB 2.1 | 3202 | 200 | 72 | 82 | 46 | 56.50% | 3247 |
| Arasan 22.1 | 3197 | 200 | 54 | 93 | 53 | 50.25% | 3199 |
| Lambergar 1.0 | 3194 | 200 | 54 | 102 | 44 | 52.50% | 3211 |
| **Total** | **3201.4 avg.** | **1,000** | **305** | **455** | **240** | **53.25%** | **3224** |

Each opponent played 200 games, so the estimate uses their average rating and Šaherator’s overall score.

`3201.4 + 400 × log10(532.5 / 467.5) ≈ 3224 Elo`

The approximate 95% confidence interval is 3208–3240 Elo. It covers sampling uncertainty assuming fixed opponent ratings and independent opening pairs.

<details>
<summary>Previous gauntlet and CCRL Blitz estimate for v1.8.1</summary>

**Šaherator v1.8.1** scored **53.35%** over 1,000 games against five full-strength opponents in December 2026. That puts its estimated single-threaded strength at **about 3050 Elo** on the [CCRL Blitz scale](https://computerchess.org.uk/404/rating_list_all.html).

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

</details>

## Inside Šaherator

| Component | How it works |
| :--- | :--- |
| [Move generation](docs/documentation.md#move-generation-movegenh) | Bitboards, packed sliding attack tables and staged legal move generation. |
| [Evaluation](docs/documentation.md#evaluation-evalh) | Handcrafted middlegame and endgame scores blended by game phase. Texel-tuned piece-square tables and positional weights refined through depth-10 self-play. |
| [Search](docs/documentation.md#search-searchh) | Iterative deepening, aspiration windows and principal variation search with alpha-beta pruning. |
| [Parallel search](docs/documentation.md#lazy-smp) | Lazy SMP with up to 64 workers sharing a transposition table. |
| [Time management](docs/documentation.md#time-management-timemanh) | A soft deadline that adapts to search stability, a hard time limit and support for pondering. |
| [Opening book](docs/documentation.md#opening-book-support) · [Endgames](docs/documentation.md#syzygy-endgame-tablebases) | Weighted Polyglot book included in the executable. Optional Syzygy tablebases via Fathom. |

<details>
<summary>More on evaluation, move ordering and pruning</summary>

- **Evaluation** scores safe checks, pressure around the king, threats and piece mobility. It also accounts for pawn structure, passed pawns, outposts, rook activity, the bishop pair and pawns on each bishop’s color. Each worker caches pawn structure separately.
- **Move ordering** tries the hash move first, then uses SEE with MVV-LVA, killers and quiet, continuation and capture histories.
- **Search** uses logarithmic late move reductions, internal iterative reduction and correction history for pawns and pieces. It can extend singular moves, safe checks by the hash move and safe pawn pushes to the seventh rank.
- **Pruning** includes razoring, late move, history, futility, reverse futility, null move and mate distance pruning, plus ProbCut and multi-cut.
- **Quiescence** handles promotions, check evasions, stalemate and delta pruning. It uses threshold SEE for captures. Main search uses lazy SEE for captures and threshold SEE for quiet moves.
- **Transposition table** entries share two-way buckets with generation aging and clock-aware keys near the 50-move limit.
- **Material draws** cover bare kings and a lone bishop or knight against a bare king.

</details>

## Running the engine

You can talk to Šaherator directly from a terminal. Try **Fool's Mate** to see the engine find checkmate in one.

Start the executable and enter these commands one at a time. Wait for `uciok` after `uci` and `readyok` after `isready`. Turning off the book makes the engine search the position itself.

```text
uci
setoption name OwnBook value false
ucinewgame
isready
position startpos moves f2f3 e7e5 g2g4
go depth 3
```

Look for `score mate 1` followed by `bestmove d8h4`. That's **2... Qh4#**. Enter `quit` to exit.

## UCI options

| Option | Default | Purpose |
| --- | --- | --- |
| `Threads` | `1` | Total search workers, including the main worker (1–64). |
| `Hash` | `16` MB | Set the transposition table budget from 4 to 512 MB. The engine rounds down to a power of two and reports the allocated size. |
| `Ponder` | `true` | Honor `go ponder` while the opponent thinks. |
| `OwnBook` | `true` | Enable opening book moves. |
| `BookFile` | `<embedded>` | Select a Polyglot `.bin` file or unload the book with `<empty>`. |
| `SyzygyPath` | `<empty>` | Select tablebase directories or disable probing with `<empty>`. |

<details>
<summary>Example commands, search limits and clock handling</summary>

```text
setoption name Threads value 4
setoption name Hash value 64
setoption name BookFile value /path/to/my-book.bin
setoption name SyzygyPath value /path/to/syzygy
```

All workers share the configured hash budget. With multiple threads, different search timings can produce different moves. See [Lazy SMP](docs/documentation.md#lazy-smp) for worker coordination and node reporting.

The engine accepts `go depth` values from 1 to 64. Invalid [positions](docs/documentation.md#position-parsing) and out-of-range [search limits](docs/documentation.md#time-control-commands) produce an `info string` message. The previous position or active search stays intact.

For clock-based play, supply the clock for the side to move. `go infinite` ignores clock and `movetime` deadlines. The engine ignores `ponderhit` outside a ponder search.

</details>

## Building

Build with CMake 3.14 or newer, a C++17 compiler and a C compiler with C11 atomics for Fathom.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Run `./build/Saherator` on Linux or `.\build\Release\Saherator.exe` in PowerShell with the Visual Studio generator.

<details>
<summary>CPU targets, optimization and versioning</summary>

Local GCC and Clang Release builds use `-march=native` and link-time optimization (LTO) by default. To build for another x86-64 machine, add e.g. `-DSAHERATOR_X86_TARGET=x86-64-v2` to the first command. An explicit target overrides native CPU detection and keeps LTO enabled. With no explicit target, `-DSAHERATOR_NATIVE_OPTIMIZATION=OFF` disables both native tuning and LTO.

The release workflow verifies each binary's UCI version and embedded opening book and runs the engine and UCI tests before publication. Local builds keep the executable name `Saherator` and use the Git description at CMake configure time, falling back to `dev` without Git metadata. To set the version explicitly, pass `-DSAHERATOR_VERSION=vX.Y.Z` to CMake, replacing `X.Y.Z` with your version number.

</details>

<details>
<summary>Custom opening books and Syzygy tablebases</summary>

The default build embeds `opening-book/komodo.bin`. The engine reads the book directly from the executable. You only need the file at build time. Syzygy tablebases stay external.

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

</details>

## Testing

Send `test` in the UCI console to run the [correctness checks and NPS benchmarks](docs/documentation.md#self-tests-and-benchmarks). For the full suite, including UCI integration checks, run this from the project root.

```sh
python3 tests/test_uci.py ./build/Saherator
```

Adjust the executable path for your build. On Windows with the Visual Studio generator, use `python tests/test_uci.py .\build\Release\Saherator.exe`. The suite skips optional tablebase checks when the required files are missing.

To reproduce the release checks, append `--release-version` followed by the expected Git tag. This also checks that the embedded book supplies a legal opening move.

Use [`go perft 5`](docs/documentation.md#perft) to see the node count and move statistics for each legal root move. The engine still answers `isready` while counting. Send `stop` to cancel.

---

[Engine documentation](docs/documentation.md) · [Development roadmap](docs/documentation.md#development-roadmap) · [Back to downloads ↑](#download)
