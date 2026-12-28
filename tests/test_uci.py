"""Run with python3 tests/test_uci.py /path/to/Saherator (standard library only)."""

import asyncio
import struct
import sys
import tempfile
from pathlib import Path


async def check_engine(engine):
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

    # Exercise the actual startup hash table before resizing it.
    send("setoption name OwnBook value false")
    send("position startpos moves f2f3 e7e5 g2g4")
    send("go depth 3")
    output = await until("bestmove ")
    require(output[-1] == "bestmove d8h4" and "score mate 1" in output[-2], output)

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
    await until("info depth 1 ")
    await asyncio.sleep(0.1)
    send("isready")
    output = await until("readyok")
    require(not any(line.startswith("bestmove ") for line in output), output)
    send("stop")
    await until("bestmove ")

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
        send("test")
        output = await until("info string test ", timeout=60)
        require(output[-1].startswith("info string test PASS ") and
                "info string PASS opening book probe" in output, output)
        require(sum("info string bench " in line for line in output) == 3, output)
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


async def main(path):
    engine = await asyncio.create_subprocess_exec(
        str(Path(path).resolve()), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
    try:
        await asyncio.wait_for(check_engine(engine), 120)
    finally:
        if engine.returncode is None:
            engine.kill()
            await engine.wait()
    print("UCI integration tests passed")


if __name__ == "__main__":
    asyncio.run(main(sys.argv[1]))
