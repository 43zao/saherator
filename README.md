# Šaherator

A bitboard-based chess engine written from scratch in C++.

Built with passion as a learning project that connects my career with my favorite passtime. :]

2200+ Lichess BOT elo.

Challenge it at: https://lichess.org/@/saherator

## Features

- Fast legal / pseudo-legal move generation
- Captures only generation
- Magic bitboards
- Flawless perft
- UCI support (including mate scores and PV output)
- Alpha-beta pruning negamax search with principal variation search
- Move ordering (TT move, MVV-LVA, killers, history with malus and aging)
- Late move reductions (log-based table) and late move pruning
- Reverse futility, futility and null move pruning
- Internal iterative reduction and mate distance pruning
- Check extensions, bounded by distance from the root
- Quiescence search with check evasions and delta pruning
- Dynamically allocated transposition table with 2-way buckets
- Aspiration windows
- Positional evaluation:
  - material
  - piece square tables
  - king safety
  - pawn structure
  - piece mobility and outposts
  - tapered evaluation (mid / endgame)
- Iterative deepening
- Time management (separate soft and hard limits, scaled by search stability)
- Pondering
- Weighted Polyglot opening book
- Syzygy endgame tablebase probing

## Building

The engine uses CMake and requires a C++17 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

By default, CMake embeds `opening-book/komodo.bin` into the executable. The `.bin` file is needed when building, but does not need to accompany the finished executable. Syzygy probing is off by default. Build with `-DSAHERATOR_ENABLE_SYZYGY=ON` to enable it; its default `SyzygyPath` then resolves to `<project-root>/tablebases/syzygy-3-5`. Syzygy files remain external. Use the UCI `SyzygyPath` option to choose another directory. You can select a different opening book from your UCI GUI with `BookFile`, or disable book moves with `OwnBook`:

```text
setoption name BookFile value /path/to/my-book.bin
setoption name OwnBook value false
```

### Opening book setup

The default CMake configuration embeds the Komodo book. To choose another Polyglot `.bin` book to embed, set its path when configuring:

```sh
cmake -S . -B build-embedded \
  -DCMAKE_BUILD_TYPE=Release \
  -DSAHERATOR_EMBED_OPENING_BOOK=ON \
  -DSAHERATOR_OPENING_BOOK_FILE=/path/to/another-book.bin
cmake --build build-embedded --config Release
```

`SAHERATOR_OPENING_BOOK_FILE` defaults to `opening-book/komodo.bin`. To build without an embedded book and load one at runtime, configure with `-DSAHERATOR_EMBED_OPENING_BOOK=OFF`; the runtime default path is `opening-book/komodo.bin`. UCI options can still disable book moves or select another external book at runtime.

For the file format, runtime configuration, and supported UCI options, see [Opening book support](docs/documentation.md#opening-book-support).

## Roadmap

- Standardized namespaces (board, movegen, attacks...)
- Multithreading options for search
- Static exchange evaluation (SEE)
- Quiet promotions in quiescence
- Transposition table entry aging
- Tuning of pruning and reduction margins (SPRT)
- Recapture, passed pawn extensions
- Aspiration window tuning
- Incremental cached evaluations
- Staged move generation

## Documentation

See `docs/`
