"""Run with python3 tests/test_uci.py /path/to/Saherator (standard library only)."""

import argparse
import asyncio
import os
import shutil
import struct
import tempfile
from pathlib import Path


async def check_engine(engine, release_version):
    def send(command):
        engine.stdin.write((command + "\n").encode())

    async def until(prefix, timeout=5):
        lines = []
        while True:
            data = await asyncio.wait_for(engine.stdout.readline(), timeout)
            if not data:
                raise RuntimeError(f"Engine exited while waiting for {prefix!r}: {lines}")
            line = data.decode().strip()
            lines.append(line)
            if line.startswith(prefix):
                return lines

    def require(condition, output):
        if not condition:
            raise AssertionError("\n".join(output))

    send("uci")
    output = await until("uciok")
    for option in ("Hash", "Threads", "Ponder", "OwnBook", "BookFile", "SyzygyPath"):
        require(any(line.startswith(f"option name {option} ") for line in output), output)

    hash_option = next(line.split() for line in output if line.startswith("option name Hash "))
    min_hash = int(hash_option[hash_option.index("min") + 1])
    max_hash = int(hash_option[hash_option.index("max") + 1])

    # Check the shipped book before changing any options or loading the test book.
    if release_version is not None:
        require(f"id name Saherator {release_version}" in output, output)
        require("option name BookFile type string default <embedded>" in output, output)
        send("position startpos")
        send("go depth 1")
        output = await until("bestmove ")
        legal = {f"{file}2{file}{rank}" for file in "abcdefgh" for rank in "34"}
        legal.update(("b1a3", "b1c3", "g1f3", "g1h3"))
        require(len(output) == 2 and output[0].startswith("info depth 0 ") and
                output[1].split()[1] in legal, ["Expected a legal embedded book move"] + output)
        print(f"Verified Saherator {release_version} and embedded opening book")

    # Exercise the actual startup hash table before resizing it.
    send("setoption name OwnBook value false")
    send("position startpos moves f2f3 e7e5 g2g4")
    send("go depth 3")
    output = await until("bestmove ")
    require(output[-1] == "bestmove d8h4" and "score mate 1" in output[-2], output)

    tables = Path(__file__).resolve().parents[1] / "tablebases" / "syzygy-3-5"
    # Empty entries must be ignored even when no tables are installed.
    send(f"setoption name SyzygyPath value {os.pathsep * 2}")
    await until("info string no Syzygy tablebases found")
    send("position fen 7k/8/5KQ1/8/8/8/8/8 w - - 150 76")
    send("go depth 3")
    output = await until("bestmove ")
    require(output[-2] == "info depth 0 score cp 0" and output[-1] != "bestmove 0000", output)

    # White wins unless Qg1 repeats. Black can save a loss by repeating with Kg8.
    winning = "position fen 7k/8/8/8/8/8/8/K5Q1 b - - 1 1 moves h8h7 g1b1 h7h8"
    repeated = winning + " b1g1 h8h7 g1b1 h7h8"
    # Qg1 itself is only the second occurrence, but ...Kh7 would be the third.
    cycle = "g1b1 h7h8 b1g1 h8h7 g1b1 h7h8"
    reply_draw = "position fen 8/7k/8/8/8/8/8/K5Q1 w - - 0 1 moves " + cycle
    if all((tables / name).is_file() for name in ("KQvK.rtbw", "KQvK.rtbz")):
        send(f"setoption name SyzygyPath value {tables}")
        await until("info string loaded Syzygy")
        send(repeated)
        send("go depth 3")
        output = await until("bestmove ")
        # Qb7 and Qg1 are the two shortest wins by DTZ. Only Qb7 avoids repetition.
        require(output[-2:] == ["info depth 0 score cp 27993", "bestmove b1b7"], output)
        send(reply_draw)
        send("go depth 3")
        output = await until("bestmove ")
        require(output[-2:] == ["info depth 0 score cp 27994", "bestmove b1b7"], output)
        # Black cannot count on White voluntarily repeating after ...Kg8.
        send("position fen 6k1/1Q6/8/8/8/8/8/K7 b - - 0 1 moves g8h8 b7b1 h8g8 b1b7 g8h8 b7b1")
        send("go depth 3")
        output = await until("bestmove ")
        require(output[-2] == "info depth 0 score cp -27994", output)
        send("position fen 6k1/8/8/8/8/8/8/KQ6 w - - 1 2 moves b1b7 g8h8 b7b1 h8g8 b1b7 g8h8 b7b1")
        send("go depth 3")
        output = await until("bestmove ")
        require(output[-2:] == ["info depth 0 score cp 0", "bestmove h8g8"], output)
        send("setoption name SyzygyPath value <empty>")

    # The same book move is usable on the second occurrence but draws on the third.
    with tempfile.TemporaryDirectory() as directory:
        book = Path(directory) / "repetition.bin"
        key = 0x8FCE3778A1CA9957  # White Ka1, Qb1 vs Kh8, White to move
        qg1 = struct.pack(">QHHI", key, (1 << 6) | 6, 65535, 0)
        qf5 = struct.pack(">QHHI", key, (1 << 6) | 37, 1, 0)
        book.write_bytes(qg1)
        send(f'setoption name BookFile value "{book}"')
        send("setoption name OwnBook value true")
        send(winning)
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2].startswith("info depth 0 ") and output[-1] == "bestmove b1g1", output)
        send(repeated)
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2].startswith("info depth 1 ") and output[-1].split()[1] != "b1g1", output)
        send(reply_draw)
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2].startswith("info depth 1 "), output)
        mate = struct.pack(">QHHI", 0x4AAE7A5AB466F5C6, (46 << 6) | 54, 1, 0)
        bare_kings = struct.pack(">QHHI", 0x7DAAF819DE24CF53, (63 << 6) | 54, 1, 0)
        book.write_bytes(mate + bare_kings + qg1 + qf5)
        send(f'setoption name BookFile value "{book}"')
        for history in (repeated, reply_draw):
            send(history)
            send("go depth 1")
            output = await until("bestmove ")
            require(output[-2].startswith("info depth 0 ") and output[-1] == "bestmove b1f5", output)
        # One free undo slot at the root. The capture resets the reversible history.
        send("position fen 8/7N/7k/8/8/8/8/K5Q1 b - - 0 1 moves " +
             "h6h5 a1a2 h5h6 a2a1 " * 254 + "h6h7 " + cycle)
        send("go depth 1")
        output = await until("bestmove ")
        require(output[0].startswith("info depth 0 ") and output[-1] == "bestmove b1f5", output)
        send("position fen 7k/8/8/8/8/8/8/KQ6 w - - 99 51")
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2].startswith("info depth 1 score cp 0 "), output)
        # Checkmate on the 100th halfmove must remain eligible for the book.
        send("position fen 7k/8/5KQ1/8/8/8/8/8 w - - 99 51")
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2:] == ["info depth 0 score mate 1", "bestmove g6g7"], output)
        send("position fen 7k/6R1/8/8/8/8/8/K7 b - - 0 1")
        send("go depth 1")
        output = await until("bestmove ")
        require(output[-2:] == ["info depth 0 score cp 0", "bestmove h8g7"], output)
        send("setoption name OwnBook value false")

    # Castling rights prevent a root probe. Kxd1 resets the clock in the child.
    if (tables / "KRvK.rtbw").is_file():
        async def ending_score(last_rank, first_rank):
            send(f"position fen {last_rank}/8/8/8/8/8/8/{first_rank} w K - 0 1")
            send("go depth 1")
            lines = await until("bestmove ")
            require(lines[-2].startswith("info depth 1 score cp "), lines)
            return int(lines[-2].split()[5])

        for path in ("<empty>", tables / "missing"):
            send("ucinewgame")
            send(f"setoption name SyzygyPath value {tables}")
            await ending_score("k7", "4K2R")
            win = await ending_score("k7", "3qK2R")
            require(win == 27999, [f"Expected a KRvK tablebase win, got {win}"])
            send(f"setoption name SyzygyPath value {path}")
            score = await ending_score("k7", "3qK2R")
            require(abs(score) < 2000, [f"Expected a normal rook evaluation after {path}, got {score}"])

        if (tables / "KRvKB.rtbw").is_file():
            send("ucinewgame")
            send(f"setoption name SyzygyPath value {tables}")
            await ending_score("k1b5", "4K2R")
            draw = await ending_score("k1b5", "3qK2R")
            require(draw == 0, [f"Expected a KRvKB tablebase draw, got {draw}"])
    else:
        print("SKIP Syzygy path changes (KRvK.rtbw unavailable)")

    # With Kf6 against Kh8, every queen placement in a1-f6 except f6 mates in two.
    send("setoption name SyzygyPath value <empty>")
    for rank in range(6):
        placements = ("Q4K2", "1Q3K2", "2Q2K2", "3Q1K2", "4QK2") if rank == 5 else (
            "Q7", "1Q6", "2Q5", "3Q4", "4Q3", "5Q2")
        for placement in placements:
            rows = ["8"] * 5 + ["5K2", "8", "7k"]
            rows[rank] = placement
            fen = "/".join(reversed(rows)) + " w - - 0 1"
            send("ucinewgame")
            send("position fen " + fen)
            send("go depth 3")
            output = await until("bestmove ")
            require(output[-2].startswith("info depth 3 score mate 2 "), [fen] + output)

    # Ponderhit restarts the budget, but UCI time and nodes stay cumulative.
    send("ucinewgame")
    send("position startpos")
    send("go ponder depth 13")
    before = (await until("info depth 10 ", timeout=15))[-1].split()
    send("ponderhit")
    output = await until("bestmove ", timeout=15)
    require(output[-2].startswith("info depth 13 "), output)
    for line in output[:-1]:
        fields = line.split()
        elapsed = int(fields[fields.index("time") + 1])
        nodes = int(fields[fields.index("nodes") + 1])
        nps = int(fields[fields.index("nps") + 1])
        require(elapsed >= int(before[before.index("time") + 1]) and
                nodes >= int(before[before.index("nodes") + 1]) and
                nps == nodes * 1000 // elapsed, [" ".join(before)] + output)
        before = fields

    # Check mate scores beyond ply 1000 and with just one undo slot left.
    for cycles in (250, 255):
        moves = "g1f3 g8f6 f3g1 f6g8 " * cycles + "f2f3 e7e5 g2g4"
        send("position startpos moves " + moves)
        send("d")
        output = await until("FEN: ")
        require(output[-1].endswith(f" 0 {2 * cycles + 2}"), output)
        send("go depth 2")
        output = await until("bestmove ")
        require(output[-1] == "bestmove d8h4", output)
        for depth in (1, 2):
            require(any(line.startswith(f"info depth {depth} score mate 1 ") and " pv d8h4" in line
                        for line in output), output)

    send("position startpos moves " + "g1f3 g8f6 f3g1 f6g8 " * 250 + "f2f3 e7e5 g2g4 d8h4")
    send("go depth 1")
    output = await until("bestmove ")
    require(output[-1] == "bestmove 0000" and "score mate 0" in output[-2], output)
    send("position startpos moves f2f3 e7e5 g2g4")

    # Invalid commands must leave the last complete position intact.
    send("d")
    previous = (await until("FEN: "))[-1]
    for command in ("position", "position other", "position startpos e2e4",
                    "position startpos moves e2e4 e7e6 e4e6",
                    "position fen 8/8/8/8/8/8/8/8 w - - 0 1",
                    "position fen k7/8/8/8/8/8/8/R6K w - - 0 1",
                    "position fen k7/8/8/8/8/8/8/K7 w - - 0 1 moves a1a2 a8a6"):
        send(command)
        send("d")
        output = await until("FEN: ")
        require(output[0].startswith("info string ") and output[-1] == previous, output)

    send("position fen k7/8/8/8/8/8/8/K7 w - - 0 1 moves a1a2")
    send("d")
    output = await until("FEN: ")
    require(output[-1] == "FEN: k7/8/8/8/8/8/K7/8 b - - 1 1", output)

    send("position startpos")
    send("go wtime 0 btime 0 winc 0 binc 0")
    output = await until("bestmove ")
    require(output[-1] != "bestmove 0000", output)

    # A rejected command must not cancel the active search.
    send("go ponder depth 1")
    await until("info depth 1 ")
    for params in ("depth", "depth 0", "depth 65", "depth 2x", "perft -1", "perft 1025",
                   "movetime 0", "movestogo -1", "wtime abc", "btime -5", "winc 2.5",
                   "binc 2147483648", "depth 3 movetime", "btime 30000", "winc 100", "movestogo 10"):
        send("go " + params)
        send("isready")
        output = await until("readyok")
        require(len(output) == 2 and output[0].startswith("info string invalid "), output)
    for option in ("Hash value 64MB", "Threads value 2x"):
        send("setoption name " + option)
        send("isready")
        output = await until("readyok")
        require(len(output) == 2 and "expects an integer" in output[0], output)
    for suffix in ("", f" value {min_hash - 1}", f" value {max_hash + 1}"):
        send("setoption name Hash" + suffix)
        send("isready")
        output = await until("readyok")
        require(len(output) == 2 and output[0].endswith(f"between {min_hash} and {max_hash} MB"), output)
    send("ponderhit")
    await until("bestmove ")

    # A depth limit or fixed movetime is sufficient without the moving side's clock.
    send("position startpos moves e2e4")
    send("go wtime 60000")
    output = await until("info string invalid clock")
    require("missing btime" in output[-1], output)
    for params in ("wtime 60000 depth 2", "wtime 60000 movetime 10"):
        send("go " + params)
        output = await until("bestmove ")
        require(output[-1] != "bestmove 0000", output)

    # Infinite mode ignores the supplied deadline and still waits for stop.
    send("position startpos")
    send("go infinite movetime 1")
    search_lines = await until("info depth 1 ")
    await asyncio.sleep(0.1)
    send("isready")
    output = await until("readyok")
    require(not any(line.startswith("bestmove ") for line in output), output)
    send("stop")
    search_lines.extend(output)
    search_lines.extend(await until("bestmove "))
    # A stopped iteration may replace the last completed iteration's move.
    last_pv = next(line for line in reversed(search_lines) if " pv " in line)
    require(last_pv.split(" pv ")[1].split()[0] == search_lines[-1].split()[1], search_lines)

    send(f"setoption name Hash value {min_hash}")
    send("setoption name Threads value 2")
    send("isready")
    output = await until("readyok")
    require(f"info string Hash set to {min_hash} MB" in output and
            "info string Threads set to 2" in output, output)

    # The test command must preserve the game position and the selected book.
    with tempfile.TemporaryDirectory() as directory:
        book = Path(directory) / "test book.bin"
        book.write_bytes(struct.pack(">QHHI", 0x463B96181691FC9C, (12 << 6) | 28, 1, 0))
        send(f'setoption name BookFile value "{book}"')
        send("setoption name OwnBook value true")
        send("position fen 7k/5Q2/6K1/8/8/8/8/8 b - - 1 1")
        for name, expected in (("KRvK.rtbw", "SKIP KQvK probes (missing WDL)"),
                               ("KQvK.rtbw", "SKIP KQvK root move (missing DTZ)")):
            if not (tables / name).is_file():
                continue
            partial = Path(directory) / name.split(".")[0]
            partial.mkdir()
            shutil.copyfile(tables / name, partial / name)
            paths = os.pathsep.join(("", directory, "", str(partial), ""))
            send(f"setoption name SyzygyPath value {paths}")
            await until("info string loaded Syzygy")
            send("test")
            output = await until("info string test ", timeout=60)
            require(output[-1].startswith("info string test PASS ") and
                    f"info string {expected}" in output, output)
            if name == "KQvK.rtbw":
                require("info string PASS Syzygy KQvK WDL" in output, output)
            send("setoption name SyzygyPath value <empty>")
            await until("info string Syzygy tablebases disabled")

        if (tables / "KQvK.rtbw").is_file():
            send(f"setoption name SyzygyPath value {tables}")
            await until("info string loaded Syzygy")
        send("test")
        output = await until("info string test ", timeout=60)
        require(output[-1].startswith("info string test PASS ") and
                "info string PASS opening book probe" in output, output)
        require(sum("info string bench " in line for line in output) == 3, output)
        if all((tables / name).is_file() for name in ("KQvK.rtbw", "KQvK.rtbz")):
            require("info string PASS Syzygy KQvK root move" in output, output)
        print(output[-1])
        send("setoption name SyzygyPath value <empty>")
        send("go depth 2")
        output = await until("bestmove ")
        require(output[-1] == "bestmove 0000", output)
        send("ucinewgame")
        send("go depth 2")
        output = await until("bestmove ")
        require(output[-1] == "bestmove e2e4" and "info depth 0 " in output[-2], output)

    send("setoption name OwnBook value false")
    for delay in (0, 0.05):
        send("go perft 9")
        if delay:
            await asyncio.sleep(delay)
            send("isready")
            output = await until("readyok")
            require(output == ["readyok"], output)
        send("stop")
        output = await until("info string perft interrupted")
        require(output == ["info string perft interrupted"], output)

    # Stop as soon as the first completed root move reaches the pipe.
    # A buffered divide would also deliver the totals before acknowledging stop.
    send("go perft 6")
    first = await until("", timeout=15)
    require("(Captures:" in first[0], first)
    send("stop")
    output = await until("info string perft interrupted")
    require(all("(Captures:" in line for line in output[:-1]), output)

    send("go perft 9")
    send("go perft 3")
    output = await until("Time: ")
    require(output[0] == "info string perft interrupted" and "Total nodes: 8902" in output, output)
    require(any(line.startswith("e2e4: 600 ") for line in output), output)
    require(sum(line.count("(Captures:") for line in output) == 20, output)

    send("go ponder depth 3")
    await until("info depth 3 ")
    send("isready")
    output = await until("readyok")
    require(output == ["readyok"], output)
    send("ponderhit")
    await until("bestmove ")
    send("go infinite")
    await until("info depth 2 ")
    send("stop")
    output = await until("bestmove ")
    require(output[-1] != "bestmove 0000", output)
    send("go perft 9")
    send("quit")
    await until("info string perft interrupted")
    if await asyncio.wait_for(engine.wait(), 5) != 0:
        raise RuntimeError(f"Engine exited with code {engine.returncode}")


async def main(path, release_version):
    engine = await asyncio.create_subprocess_exec(
        str(Path(path).resolve()), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
    try:
        await asyncio.wait_for(check_engine(engine, release_version), 120)
    finally:
        if engine.returncode is None:
            engine.kill()
            await engine.wait()
    print("UCI integration tests passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Run Saherator self-tests and UCI integration tests.")
    parser.add_argument("engine", help="path to the engine executable")
    parser.add_argument("--release-version", help="verify the release tag and embedded opening book")
    args = parser.parse_args()
    asyncio.run(main(args.engine, args.release_version))
