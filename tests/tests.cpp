#include "tests.h"
#include "attacks.h"
#include "board.h"
#include "eval.h"
#include "movegen.h"
#include "opening_book.h"
#include "ordering.h"
#include "perft.h"
#include "search.h"
#include "search_pool.h"
#include "see.h"
#include "tablebase.h"
#include "timeman.h"
#include "tt.h"
#include "uci.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace Saherator::Tests
{
    constexpr auto KIWIPETE = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
    constexpr auto CASTLES = "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 7 15";
    constexpr auto EP = "k7/8/8/3pP3/8/8/8/4K3 w - d6 0 2";
    constexpr auto PINNED_EP = "k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 2";
    constexpr auto PROMOTION = "1r5k/P7/8/8/8/8/8/4K3 w - - 0 1";
    constexpr auto MATE = "7k/6Q1/5K2/8/8/8/8/8 b - - 100 51";
    constexpr auto STALEMATE = "7k/5Q2/6K1/8/8/8/8/8 b - - 1 1";
    constexpr auto MIDDLEGAME = "r1bq1rk1/pp2bppp/2n1pn2/2pp4/3P4/2PBPN2/PP1N1PPP/R1BQ1RK1 w - - 2 9";

    // keep checks active in release builds
    #define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
        std::string(#expr) + " (tests.cpp line " + std::to_string(__LINE__) + ")"); } while (false)

    struct Suite
    {
        int passed = 0, failed = 0, skipped = 0;

        template<typename Function>
        void test(const std::string &name, Function body)
        {
            try
            {
                body();
                ++passed;
                std::cout << "info string PASS " << name << std::endl;
            }
            catch (const std::exception &e)
            {
                ++failed;
                std::cout << "info string FAIL " << name << " - " << e.what() << std::endl;
            }
        }

        void summary() const
        {
            std::cout << "info string test " << (failed ? "FAIL" : "PASS")
                      << " passed " << passed << " failed " << failed
                      << " skipped " << skipped << std::endl;
        }

        void skip(const char *reason)
        {
            ++skipped;
            std::cout << "info string SKIP " << reason << std::endl;
        }
    };

    static Board position(const char *fen = STARTFEN)
    {
        Board b;
        if (!b.init_from_fen(fen)) throw std::runtime_error(std::string("invalid FEN ") + fen);
        return b;
    }

    static Move legal(const Board &b, const std::string &uci)
    {
        const Move m = UCI::parse_move(b, uci);
        if (!m) throw std::runtime_error("missing move " + uci + " in " + b.to_fen());
        return m;
    }

    // reload the FEN to check the board and recompute its Zobrist key
    static void verify(const Board &b, const std::string &fen, int ply)
    {
        const Board ref = position(fen.c_str());
        if (b.to_fen() != fen || b.ply != ply)
            throw std::runtime_error("expected " + fen + " ply " + std::to_string(ply) +
                                     ", got " + b.to_fen() + " ply " + std::to_string(b.ply));
        if (b.zobrist != ref.zobrist) throw std::runtime_error("hash mismatch in " + fen);
        CHECK(std::equal(b.pieces, b.pieces + 12, ref.pieces));
        CHECK(std::equal(b.occ, b.occ + 3, ref.occ));
        CHECK(std::equal(b.piece_at, b.piece_at + 64, ref.piece_at));
    }

    static void utilities()
    {
        U64 bits = 0;
        set_bit(bits, 0);
        set_bit(bits, 63);
        set_bit(bits, 32);
        clear_bit(bits, 32);
        CHECK(bit_count(bits) == 2 && bit_scan_reverse(bits) == 63);
        CHECK(pop_lsb(bits) == 0 && pop_lsb(bits) == 63 && !bits);
        CHECK(move_to_string(0) == "0000");
        const Move m = encode_move(49, 56, W_N, B_R, MF_PROMO | MF_CAPTURE);
        CHECK(move_from(m) == 49 && move_to(m) == 56);
        CHECK(move_piece(m) == W_N && move_captured(m) == B_R);
        CHECK(move_flags(m) == (MF_PROMO | MF_CAPTURE) && move_to_string(m) == "b7a8n");

        const Board b = position();
        CHECK(legal(b, "e2e4") == encode_move(12, 28, W_P, EMPTY, MF_PAWN2));
        CHECK(!UCI::parse_move(b, "e2e5") && !UCI::parse_move(b, "e7e5"));
    }

    // trace rays by rank and file to check the magic tables independently
    static U64 rays(int sq, U64 blockers, bool diagonal, bool omitEdges)
    {
        U64 mask = 0;
        constexpr auto inside = [](int x) { return x >= 0 && x < 8; };

        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
            {
                if ((!dx && !dy) || (dx != 0 && dy != 0) != diagonal) continue;

                for (int x = sq % 8 + dx, y = sq / 8 + dy; inside(x) && inside(y); x += dx, y += dy)
                {
                    if (omitEdges && (!inside(x + dx) || !inside(y + dy))) break;
                    const U64 bit = 1ULL << (8 * y + x);
                    mask |= bit;
                    if (blockers & bit) break;
                }
            }

        return mask;
    }

    static void attack_tables()
    {
        for (int a = 0; a < 64; ++a)
        {
            for (bool bishop : {false, true})
            {
                const U64 mask = rays(a, 0, bishop, true);
                CHECK(mask == (bishop ? MoveGen::bishopMasks[a] : MoveGen::rookMasks[a]));
                U64 occ = 0;
                do
                {
                    const U64 actual = bishop ? MoveGen::get_bishop_attacks(a, occ)
                                              : MoveGen::get_rook_attacks(a, occ);
                    CHECK(actual == rays(a, occ, bishop, false));
                    occ = (occ - mask) & mask; // enumerate every blocker subset
                } while (occ);
            }

            for (int b = 0; b < 64; ++b)
            {
                const int dx = std::abs(b % 8 - a % 8), dy = b / 8 - a / 8;
                const U64 bit = 1ULL << b;
                CHECK(((MoveGen::get_knight_attacks(a) & bit) != 0) == (dx * std::abs(dy) == 2));
                CHECK(((MoveGen::get_king_attacks(a) & bit) != 0) == (std::max(dx, std::abs(dy)) == 1));

                for (Color side : {WHITE, BLACK})
                {
                    const int step = side == WHITE ? 1 : -1;
                    const bool home = a / 8 == (side == WHITE ? 1 : 6);
                    CHECK(((MoveGen::get_pawn_moves(side, a) & bit) != 0) ==
                          (dx == 0 && (dy == step || (home && dy == 2 * step))));
                    const bool attacks = dx == 1 && dy == step;
                    CHECK(((MoveGen::get_pawn_attacks(side, a) & bit) != 0) == attacks);
                    CHECK(((MoveGen::get_pawn_attackers(side, b) & (1ULL << a)) != 0) == attacks);
                }

                U64 between = 0, line = 0;
                if (a != b && (!dx || !dy || dx == std::abs(dy)))
                {
                    const int step = (b - a) / std::max(dx, std::abs(dy));

                    for (int i = a + step; i != b; i += step) between |= 1ULL << i;
                    line = between | (1ULL << a) | bit;
                }

                CHECK(Attacks::betweenBB[a][b] == between && Attacks::lineBB[a][b] == line);
            }
        }
    }

    static void zobrist_keys()
    {
        // check the startup keys before loading any test positions
        std::vector<U64> keys{zobSide};

        for (const auto &piece : zobPiece) keys.insert(keys.end(), piece, piece + 64);
        keys.insert(keys.end(), zobEp, zobEp + 64);
        keys.insert(keys.end(), zobCastling, zobCastling + 16);
        std::sort(keys.begin(), keys.end());
        CHECK(keys.front() != 0 && std::adjacent_find(keys.begin(), keys.end()) == keys.end());
    }

    static void board_state()
    {
        Board b = position();
        CHECK(b.to_fen() == STARTFEN && b.occ[WHITE] == 0xffff && b.occ[BLACK] == 0xffff000000000000ULL);
        CHECK(b.zobrist && b.castling == 15 && b.ep == -1 && b.fullmove == 1);

        b.make_move(legal(b, "e2e4"));
        const auto saved = b.to_fen();

        constexpr const char *invalidFens[] = {
            "", "8/8/8/8/8/8/8/8 w - - 0 1", "X7 w - - 0 1",
            "k7/8/8/8/8/8/K7 w - -", "k7/8/8/8/8/8/8/K6 w - -",
            "k7/8/8/8/8/8/8/K71 w - -", "k7/8/8/8/8/8/8/K34 w - -",
            "k7/8/8/8/8/8/8/K5K1 w - -", "k7/8/8/8/8/8/8/K5P1 w - -",
            "k7/8/8/8/8/8/8/K7 x - -", "k7/8/8/8/8/8/8/K7 b -",
            "k7/8/8/8/8/8/8/K7 w K -", "k7/8/8/8/8/8/8/4K2R w KK -",
            "k7/8/8/8/8/8/8/K7 w - a1", "k7/8/8/8/8/8/8/K7 w - a6",
            "k7/8/8/3pP3/8/8/8/K7 b - d6", "k7/8/8/8/8/8/8/K7 w - - 256 1",
            "k7/8/8/8/8/8/8/K7 w - - 0 0", "k7/8/8/8/8/8/8/K7 w - - 0 65536",
            "k7/8/8/8/8/8/8/K7 w - - 1x 2", "k7/8/8/8/8/8/8/K7 w - - 1 2x",
            "k7/8/8/8/8/8/8/K7 w - - 1 2 extra"
        };

        for (const char *invalid : invalidFens)
        {
            CHECK(!b.init_from_fen(invalid));
            verify(b, saved, 1);
        }

        b.unmake_move();
        verify(b, STARTFEN, 0);
        verify(position("k7/8/8/8/8/8/8/K7 w - -"), "k7/8/8/8/8/8/8/K7 w - - 0 1", 0);
        verify(position("k7/8/8/8/8/8/8/K7 w - - 7"), "k7/8/8/8/8/8/8/K7 w - - 7 1", 0);

        // saturated counters must survive normal and null move undo
        const char *maximum = "k7/8/8/8/8/8/8/K7 b - - 255 65535";
        b = position(maximum);
        b.make_move(legal(b, "a8a7"));
        verify(b, "8/k7/8/8/8/8/8/K7 w - - 255 65535", 1);
        b.unmake_move();
        verify(b, maximum, 0);
        b.make_null_move();
        verify(b, "k7/8/8/8/8/8/8/K7 w - - 255 65535", 1);
        b.unmake_null_move();
        verify(b, maximum, 0);

        b = position(EP);
        CHECK(b.zobrist != position("k7/8/8/3pP3/8/8/8/4K3 w - - 0 2").zobrist);
        b.make_null_move();
        verify(b, "k7/8/8/3pP3/8/8/8/4K3 b - - 1 2", 1);
        b.make_null_move();
        verify(b, "k7/8/8/3pP3/8/8/8/4K3 w - - 2 3", 2);
        b.unmake_null_move();
        b.unmake_null_move();
        verify(b, EP, 0);

        const Board pinned = position(PINNED_EP);
        const Board noEp = position("k3r3/8/8/3pP3/8/8/8/4K3 w - - 0 2");
        CHECK(pinned.zobrist == noEp.zobrist && !UCI::parse_move(pinned, "e5d6"));
        CHECK(OpeningBook::polyglot_hash(pinned) != OpeningBook::polyglot_hash(noEp));
        CHECK(position(CASTLES).zobrist != position("r3k2r/8/8/8/8/8/8/R3K2R w - - 7 15").zobrist);
    }

    static void special_moves()
    {
        struct Case
        {
            const char *fen, *move, *after;
        };

        constexpr Case cases[] = {
            {CASTLES, "e1g1", "r3k2r/8/8/8/8/8/8/R4RK1 b kq - 8 15"},
            {CASTLES, "a1a8", "R3k2r/8/8/8/8/8/8/4K2R b Kk - 0 15"},
            {"r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 7 15", "e8c8", "2kr3r/8/8/8/8/8/8/R3K2R w KQ - 8 16"},
            {"k7/3p4/8/4P3/8/8/8/4K3 b - - 0 1", "d7d5", EP},
            {EP, "e5d6", "k7/8/3P4/8/8/8/8/4K3 b - - 0 2"},
            {PROMOTION, "a7b8n", "1N5k/8/8/8/8/8/8/4K3 b - - 0 1"},
            {"4k3/8/8/8/8/8/p7/7K b - - 0 5", "a2a1q", "4k3/8/8/8/8/8/8/q6K w - - 0 6"}
        };

        for (const auto &c : cases)
        {
            Board b = position(c.fen);
            b.make_move(legal(b, c.move));
            verify(b, c.after, 1);
            b.unmake_move();
            verify(b, c.fen, 0);
        }

        Board b = position("k4r2/8/8/8/8/8/8/4K2R w K - 0 1");
        CHECK(!UCI::parse_move(b, "e1g1")); // crossing an attacked square
        b = position("k3r3/8/8/8/1b6/8/8/R3K3 w - - 0 1");
        CHECK(bit_count(Attacks::attackers_to(b, 4, b.occ[BOTH], BLACK)) == 2);

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(b, moves);
        CHECK(moves.count > 0);

        for (int i = 0; i < moves.count; ++i) CHECK(move_piece(moves.moves[i]) == W_K);
    }

    static std::vector<Move> sorted(const MoveGen::MoveList &list)
    {
        std::vector<Move> result(list.moves, list.moves + list.count);
        std::sort(result.begin(), result.end());
        CHECK(std::adjacent_find(result.begin(), result.end()) == result.end());
        return result;
    }

    static void verify_stages(const Board &board, const std::vector<Move> &legalMoves,
                              Ordering::History &history, Move hash)
    {
        Ordering::StagedMoves moves;
        Ordering::MovePicker<> picker(board, moves, history, hash, history.context(board));
        std::vector<Move> picked;

        const bool validHash = std::binary_search(legalMoves.begin(), legalMoves.end(), hash);
        while (const Move move = picker.next())
        {
            CHECK(picked.size() < legalMoves.size());
            if (picked.empty() && validHash)
            {
                CHECK(move == hash && picker.score() == Ordering::HASH_MOVE_SCORE);
                CHECK(moves.list.count == 0);
            }
            else if (move_flags(move) & (MF_CAPTURE | MF_PROMO))
                CHECK(picker.score() == Ordering::tactical_score<false>(board, move));

            picked.push_back(move);
        }

        CHECK(!picker.next());
        std::sort(picked.begin(), picked.end());
        CHECK(picked == legalMoves);
    }

    // compare both quiet pruning paths with making each move on the board
    static void verify_quiet_checks(Board &board, const std::vector<Move> &moves, Ordering::History &history)
    {
        if (Attacks::is_in_check(board)) return;
        std::vector<Move> expected;
        for (Move move : moves)
        {
            board.make_move(move);
            if ((move_flags(move) & (MF_CAPTURE | MF_PROMO)) || Attacks::is_in_check(board))
                expected.push_back(move);
            board.unmake_move();
        }

        for (int limit : {0, 1, 4})
        {
            Ordering::StagedMoves staged;
            Ordering::MovePicker<> picker(board, staged, history, 0);
            auto remaining = expected;
            int quiet = 0;
            while (true)
            {
                if (quiet >= limit) picker.skip_nonchecking_quiets();
                const Move move = picker.next();
                if (!move) break;

                const auto it = std::find(remaining.begin(), remaining.end(), move);
                if (it != remaining.end()) remaining.erase(it);
                else CHECK(quiet < limit && !(move_flags(move) & (MF_CAPTURE | MF_PROMO)));

                if (!(move_flags(move) & (MF_CAPTURE | MF_PROMO))) ++quiet;
            }
            CHECK(remaining.empty());
        }
    }

    static void move_generation()
    {
        // use a fixed seed to reproduce the same move sequences
        std::mt19937 rng(43);
        Ordering::History history;

        for (const char *fen : {STARTFEN, KIWIPETE, EP, PINNED_EP, PROMOTION, CASTLES, STALEMATE, MATE})
        {
            Board b = position(fen);
            std::vector<std::string> path;

            for (int ply = 0; ply < 64; ++ply)
            {
                MoveGen::MoveList fast, slow, captures;
                Attacks::generate_legal_fast(b, fast);
                MoveGen::generate_legal(b, slow);
                const auto moves = sorted(fast);
                if (moves != sorted(slow)) throw std::runtime_error("legal move mismatch in " + b.to_fen());
                if (!Attacks::is_in_check(b)) CHECK(Attacks::is_stalemate(b) == moves.empty());

                for (bool promotions : {false, true})
                {
                    Attacks::generate_captures(b, captures, promotions);
                    std::vector<Move> expected;

                    for (Move m : moves)
                        if (move_flags(m) & (MF_CAPTURE | (promotions ? MF_PROMO : 0))) expected.push_back(m);

                    if (expected != sorted(captures)) throw std::runtime_error("capture mismatch in " + b.to_fen());
                }

                // compare single-move validation with the reference generator
                MoveGen::MoveList candidates;
                MoveGen::generate_pseudo_legal(b, candidates);
                for (int i = 0; i < candidates.count; ++i)
                {
                    const Move move = candidates.moves[i];
                    CHECK(Attacks::is_legal(b, move) == std::binary_search(moves.begin(), moves.end(), move));
                }

                verify_stages(b, moves, history, 0);
                verify_quiet_checks(b, moves, history);
                if (moves.empty()) break;
                path.push_back(b.to_fen());
                const Move m = moves[rng() % moves.size()];
                verify_stages(b, moves, history, m);
                CHECK(legal(b, move_to_string(m)) == m);
                b.make_move(m);
                verify(b, b.to_fen(), ply + 1);
                CHECK(!MoveGen::square_attacked(b, MoveGen::find_king_sq(b, opposite(b.stm)), b.stm));
            }

            while (!path.empty())
            {
                b.unmake_move();
                verify(b, path.back(), static_cast<int>(path.size()) - 1);
                path.pop_back();
            }

            verify(b, fen, 0);
        }
    }

    static void evaluation()
    {
        for (int type = 0; type < 6; ++type)
        {
            const int index = 2 * type;
            bool variedMg = false, variedEg = false;

            for (int sq = 0; sq < 64; ++sq)
            {
                CHECK(Eval::mgTable[index][sq] == Eval::mgTable[index + 1][sq ^ 56]);
                CHECK(Eval::egTable[index][sq] == Eval::egTable[index + 1][sq ^ 56]);
                if (Eval::mgTable[index][sq] != Eval::mgTable[index][0]) variedMg = true;
                if (Eval::egTable[index][sq] != Eval::egTable[index][0]) variedEg = true;
            }

            CHECK(variedMg && variedEg);
        }

        const int tempo = Eval::evaluate(position());
        CHECK(tempo >= 0 && tempo < 50);
        const int score = Eval::evaluate(position("7k/8/8/8/8/8/2Q5/K7 w - - 0 1"));
        CHECK(score > 700 && score < Eval::TB_BOUND);
        CHECK(score == Eval::evaluate(position("k7/2q5/8/8/8/8/8/7K b - - 0 1")));
        CHECK(score + Eval::evaluate(position("7k/8/8/8/8/8/2Q5/K7 b - - 0 1")) == 2 * tempo);
        CHECK(Eval::evaluate(position("7k/3P4/8/8/8/8/8/K7 w - - 0 1")) >
              Eval::evaluate(position("7k/8/8/8/8/8/3P4/K7 w - - 0 1")));
    }

    static void exchanges()
    {
        struct Case
        {
            const char *fen, *move;
            int gain;
        };

        constexpr Case cases[] = {
            {EP, "e5d6", 100}, {CASTLES, "e1c1", 0},
            {PROMOTION, "a7b8q", 1300}, {PROMOTION, "a7b8n", 720},
            {"7k/8/2p5/3p4/4Q3/8/8/K7 w - - 0 1", "e4d5", -800},
            {"7k/8/2p5/3p4/4P3/8/8/K7 w - - 0 1", "e4d5", 0},
            {"2k5/8/2p5/3p4/4Q3/8/8/K1R5 w - - 0 1", "e4d5", 100}, // pinned defender
            {"7k/8/2p5/3p4/4P3/5B2/8/K7 w - - 0 1", "e4d5", 100} // x-ray
        };

        for (const auto &c : cases)
        {
            const Board b = position(c.fen);
            const Move m = legal(b, c.move);
            CHECK(SEE::see(b, m) == c.gain);

            for (int t : {c.gain - 1, c.gain, c.gain + 1, 0})
                CHECK(SEE::see_ge(b, m, t) == (c.gain >= t));
        }
    }

    static void staged_generation()
    {
        Ordering::History history;
        const Board start = position();
        const Move first = legal(start, "e2e4");
        const Move second = legal(start, "g1f3");
        history.killers[0][0] = first;
        history.killers[0][1] = second;

        // both killers can cut off before generating the quiet list
        Ordering::StagedMoves moves;
        Ordering::MovePicker<> picker(start, moves, history, 0);
        CHECK(picker.next() == first && picker.score() == Ordering::FIRST_KILLER_SCORE);
        CHECK(picker.next() == second && picker.score() == Ordering::SECOND_KILLER_SCORE);
        CHECK(moves.list.count == 0);

        MoveGen::MoveList all;
        Attacks::generate_legal_fast(start, all);
        verify_stages(start, sorted(all), history, first);
        history.killers[0][1] = first;
        verify_stages(start, sorted(all), history, second);

        // blocked slider, missing double-push flag and castling through check
        CHECK(!Attacks::is_legal(start, encode_move(0, 16, W_R, EMPTY, 0)));
        CHECK(!Attacks::is_legal(start, encode_move(12, 28, W_P, EMPTY, 0)));
        CHECK(!Attacks::is_legal(position("k4r2/8/8/8/8/8/8/4K2R w K - 0 1"), legal(position(CASTLES), "e1g1")));

        // cover every hash candidate, including promotions, pins and check evasions
        for (const char *fen : {KIWIPETE, EP, PINNED_EP, CASTLES, PROMOTION, MATE, STALEMATE,
                                "5k2/8/8/8/8/8/8/4K2R w K - 0 1",
                                "r3k3/8/8/8/8/8/8/3K4 b q - 0 1",
                                "4k3/8/8/8/8/8/4B3/K3R3 w - - 0 1",
                                "4k3/8/8/8/8/8/4K3/4R3 w - - 0 1",
                                "k3r3/8/8/8/1b6/8/8/R3K3 w - - 0 1",
                                "k7/8/8/3pP3/4K3/8/8/8 w - d6 0 2",
                                "4k3/8/8/8/8/8/p7/7K b - - 0 5"})
        {
            Board b = position(fen);
            Attacks::generate_legal_fast(b, all);
            const auto expected = sorted(all);
            verify_quiet_checks(b, expected, history);
            verify_stages(b, expected, history, first);
            for (Move hash : expected) verify_stages(b, expected, history, hash);
        }
    }

    static void ordering()
    {
        Board b = position();
        const Move a = legal(b, "e2e4"), d = legal(b, "d2d4"), n = legal(b, "g1f3");
        Ordering::History h;
        h.record_cutoff(WHITE, 0, a, 4, &n, 1);
        h.record_cutoff(WHITE, 0, d, 3, nullptr, 0);
        CHECK(h.killers[0][0] == d && h.killers[0][1] == a);
        CHECK(h.score(WHITE, a) > 0 && h.score(WHITE, n) < 0 && !h.score(BLACK, a));

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(b, moves);
        Ordering::MovePicker<> picker(b, moves, h, n);
        int previous = Eval::INF;

        for (int i = 0; i < moves.count; ++i)
        {
            const Move move = picker.next();
            CHECK(move == moves.moves[i]);
            CHECK(!i || picker.score() <= previous);
            if (i >= 3) CHECK(picker.score() == h.score(WHITE, move));
            previous = picker.score();
        }

        CHECK(!picker.next());
        CHECK(moves.moves[0] == n && moves.moves[1] == d && moves.moves[2] == a);

        const int before = h.score(WHITE, a);
        h.begin_search();
        CHECK(h.score(WHITE, a) == before / 2 && !h.killers[0][0]);
        h.clear();
        CHECK(!h.score(WHITE, a));

        b = position("7k/8/2p5/3p4/4Q3/8/8/K7 w - - 0 1");
        const Move losing = legal(b, "e4d5");
        CHECK(Ordering::losing_capture(Ordering::tactical_score<true>(b, losing)));
        const int score = Ordering::tactical_score<false>(b, losing);
        CHECK(Ordering::below_see(losing, score, 0) && !Ordering::below_see(losing, score, -800));
    }

    static void underpromotion_order()
    {
        // Qxd1 allows ...exd1=Q. Even this losing capture precedes underpromotions.
        Board b = position("7k/P7/8/8/8/K7/3Qp3/3n4 w - - 0 1");
        const Move loss = legal(b, "d2d1");
        CHECK(SEE::see(b, loss) == -1380);
        Ordering::History h;
        Ordering::StagedMoves staged;
        MoveGen::MoveList all;
        Attacks::generate_legal_fast(b, all);
        Ordering::MovePicker<> root(b, all, h, 0), regular(b, staged, h, 0);
        for (auto picker : {&root, &regular})
        {
            bool seen = false;
            int count = 0;
            while (Move move = picker->next())
            {
                if (move == loss) seen = true;
                if ((move_flags(move) & MF_PROMO) && move_piece(move) != W_Q)
                {
                    CHECK(seen);
                    ++count;
                }
            }
            CHECK(count == 3);
        }
    }

    static void history_tables()
    {
        Ordering::History h;
        Board b = position("7k/8/8/3p1p2/4P3/8/8/K7 w - - 0 1");
        const Move win = legal(b, "e4d5"), tried = legal(b, "e4f5");
        h.record_capture_cutoff(win, 8, &tried, 1);
        CHECK(h.capture_score(win) == 64 && h.capture_score(tried) == -64);
        h.begin_search();
        CHECK(h.capture_score(win) == 32 && h.capture_score(tried) == -32);

        b = position();
        for (const char *move : {"e2e4", "e7e5", "g1f3", "b8c6"})
            b.make_move(legal(b, move));
        const Move next = legal(b, "f1c4");
        const auto rows = h.context(b);
        CHECK(rows.one && rows.two && rows.four);
        h.record_cutoff(b.stm, b.ply, next, 4, nullptr, 0, rows);
        CHECK(rows.score(next) == 40 && h.score(b.stm, next, rows) == 56);
        h.begin_search();
        CHECK(rows.score(next) == 40);
        b.make_null_move();
        CHECK(!h.context(b).one && !h.context(b).two && !h.context(b).four);
        b.make_move(legal(b, "g8f6"));
        CHECK(h.context(b).one && !h.context(b).two && !h.context(b).four);
        b.make_move(legal(b, "f1c4"));
        CHECK(h.context(b).two && !h.context(b).four);
        h.clear();
        CHECK(!rows.score(next) && !h.capture_score(win) && !h.capture_score(tried));

        Search::PawnCorrection correction;
        b = position();
        correction.update(b, 7, 48);
        CHECK(correction.get(b) == 3);
        b.make_move(legal(b, "g1f3"));
        CHECK(correction.get(b) == 0);
        b.make_move(legal(b, "g8f6"));
        CHECK(correction.get(b) == 3);
        b.make_move(legal(b, "e2e4"));
        b.make_move(legal(b, "e7e5"));
        CHECK(correction.get(b) == 0);
        correction.update(b, 64, -1000);
        CHECK(correction.get(b) == -16);
        correction.clear();
        CHECK(!correction.get(b) && !correction.get(position()));
    }

    static void transpositions()
    {
        TT::Table table;
        TT::TTEntry hit;
        table.resize(TT::MIN_HASH_SIZE);

        for (bool shared : {false, true})
        {
            table.set_shared(shared);

            // vary only the high bits so all three keys map to the same bucket
            constexpr U64 a = 43, b = a + (1ULL << 40), c = b + (1ULL << 40);
            CHECK(!table.probe(a, hit));
            table.store(a, 6, 30, TT::TT_EXACT, 123);
            table.store(a, 2, 20, TT::TT_ALPHA, 456);
            CHECK(table.probe(a, hit) && hit.score == 30 && hit.flag == TT::TT_EXACT);
            table.store(a, 7, 40, TT::TT_BETA, 0);
            CHECK(table.probe(a, hit) && hit.bestMove == 123 && hit.flag == TT::TT_BETA && hit.depth == 7);
            table.store(b, 3, 20, TT::TT_ALPHA, 456);
            CHECK(table.probe(b, hit) && hit.key == b && hit.flag == TT::TT_ALPHA);
            table.store(c, 1, 0, TT::TT_EXACT, 789);
            CHECK(table.probe(a, hit) && table.probe(c, hit) && !table.probe(b, hit));
            table.clear();
            CHECK(!table.probe(a, hit) && !table.probe(c, hit));

            // Age across generation wrap. Refreshing b makes it outrank the deeper a.
            for (int i = 0; i < 63; ++i) table.new_search();
            table.store(a, 6, 0, TT::TT_EXACT, 0);
            table.store(b, 3, 0, TT::TT_EXACT, 0);
            table.new_search();
            CHECK(table.probe(b, hit));
            table.store(c, 1, 0, TT::TT_EXACT, 0);
            CHECK(!table.probe(a, hit) && table.probe(b, hit) && table.probe(c, hit));
            table.clear();
        }

        // the final undo slot still belongs to the decisive score bands
        for (int sign : {-1, 1})
        {
            for (int base : {Eval::TB_WIN_SCORE, Eval::MATE_SCORE})
            {
                const int score = sign * (base - Board::MAX_PLY);
                CHECK(TT::score_to_tt(score, Board::MAX_PLY) == sign * base);
                CHECK(TT::score_from_tt(sign * base, Board::MAX_PLY) == score);
                CHECK((std::abs(score) >= Eval::MATE_BOUND) == (base == Eval::MATE_SCORE));
            }
            const int ordinary = sign * (Eval::TB_BOUND - 1);
            CHECK(TT::score_to_tt(ordinary, Board::MAX_PLY) == ordinary);
        }

        for (int sign : {-1, 1})
            for (int score : {100, Eval::TB_WIN_SCORE - 20, Eval::MATE_SCORE - 10})
            {
                const int stored = TT::score_to_tt(sign * score, 7);
                CHECK(TT::score_from_tt(stored, 7) == sign * score);
                CHECK(TT::score_from_tt(stored, 4) == sign * (score + (score >= Eval::TB_BOUND ? 3 : 0)));
            }
    }

    static void time_control()
    {
        Board b = position();

        TimeMan::TimeControl tc;
        CHECK(TimeMan::allocate_time(b, tc) == -1);

        tc.btime = 30000;
        CHECK(TimeMan::allocate_time(b, tc) == -1);
        tc.wtime = 0;
        CHECK(TimeMan::allocate_time(b, tc) == 1);

        tc.wtime = 60000;
        tc.btime = 1;
        const int base = TimeMan::allocate_time(b, tc);
        CHECK(base > 0 && base < tc.wtime);

        b.make_move(legal(b, "e2e4"));
        CHECK(TimeMan::allocate_time(b, tc) == 1);
        b.unmake_move();

        tc.winc = 1000;
        CHECK(TimeMan::allocate_time(b, tc) > base);

        tc.movestogo = 5;
        CHECK(TimeMan::allocate_time(b, tc) > 2 * base);
        CHECK(TimeMan::adjust_time_for_complexity(b, tc, base, 48, 10) > base);

        tc.movetime = 1;
        CHECK(TimeMan::allocate_time(b, tc) == 1);
        CHECK(TimeMan::adjust_time_for_complexity(b, tc, 1, 48, 10) == 1);

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(b, moves);

        Search::SearchControl control;
        // Exhaust the original budget while pondering, then check both
        // deadlines before the restarted budget expires.
        tc.movetime = 60;
        control.prepare(tc, true);
        control.timer.start(b, moves);
        std::this_thread::sleep_for(std::chrono::milliseconds(tc.movetime));
        control.check_time();
        CHECK(control.timer.hard_limit_reached() && control.is_pondering() && !control.stopped());
        const auto ponderTime = control.timer.elapsed_ms();
        control.ponderhit();
        CHECK(control.timer.elapsed_ms() >= ponderTime);
        CHECK(!control.is_pondering() && !control.timer.clock_mode());
        control.check_time();
        CHECK(!control.stopped() && !control.timer.should_stop_before_next_iteration());
        std::this_thread::sleep_for(std::chrono::milliseconds(tc.movetime));
        control.check_time();
        CHECK(control.stopped() && control.timer.should_stop_before_next_iteration());

        tc = {};
        tc.movetime = 1;
        control.prepare(tc, false);
        control.timer.start(b, moves);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        const auto elapsed = control.timer.elapsed_ms();
        control.ponderhit();
        CHECK(control.timer.elapsed_ms() >= elapsed && control.timer.hard_limit_reached());

        tc.infinite = true;
        tc.wtime = 100;
        CHECK(TimeMan::allocate_time(b, tc) == -1);
        control.prepare(tc, false);
        control.timer.start(b, moves);
        CHECK(!control.stopped() && control.timer.infinite() && !control.timer.timed());
        CHECK(!control.timer.should_stop_before_next_iteration());
    }

    static void polyglot()
    {
        Board start = position();
        CHECK(OpeningBook::polyglot_hash(start) == 0x463b96181691fc9cULL);
        Move m = 0;
        CHECK(!OpeningBook::decode_polyglot_move(start, 0, m));

        start.make_move(legal(start, "e2e4"));
        CHECK(OpeningBook::polyglot_hash(start) == 0x823c9b50fd114196ULL);

        for (const char *fen : {KIWIPETE, CASTLES, EP, PROMOTION})
        {
            const Board b = position(fen);
            MoveGen::MoveList list;
            Attacks::generate_legal_fast(b, list);

            for (Move expected : sorted(list))
            {
                const U16 raw = OpeningBook::encode_polyglot_move(b, expected);
                CHECK(OpeningBook::decode_polyglot_move(b, raw, m) && m == expected);
            }
        }

        const Board castles = position(CASTLES);
        CHECK(OpeningBook::encode_polyglot_move(castles, legal(castles, "e1g1")) == (4 << 6 | 7));
    }

    static void tablebases(Suite &suite)
    {
        using Status = Tablebase::RootStatus;
        constexpr auto queenEnding = "7k/8/8/8/8/8/2Q5/K7 w - - 0 1";

        suite.test("Syzygy probe restrictions", [queenEnding]
        {
            int wdl = 0;
            Move move = 0;

            const Board b = position(queenEnding);
            CHECK(!Tablebase::probe_wdl(position(CASTLES), wdl));
            CHECK(Tablebase::probe_root(position(), move, wdl) == Status::Unavailable && !move);
            CHECK(!Tablebase::probe_wdl(position(STALEMATE), wdl));

            if (!Tablebase::largest())
            {
                CHECK(!Tablebase::probe_wdl(b, wdl));
                CHECK(Tablebase::probe_root(b, move, wdl) == Status::Unavailable);
            }
        });

        if (!Tablebase::has_file("KQvK.rtbw"))
        {
            suite.skip("KQvK probes (missing WDL)");
            return;
        }

        suite.test("Syzygy KQvK WDL", [queenEnding]
        {
            int wdl = 0;
            CHECK(Tablebase::probe_wdl(position(queenEnding), wdl) && wdl == 2);
        });

        if (!Tablebase::has_file("KQvK.rtbz"))
        {
            suite.skip("KQvK root move (missing DTZ)");
            return;
        }

        suite.test("Syzygy KQvK root move", [queenEnding]
        {
            int wdl = 0;
            Move move = 0;

            Board b = position(queenEnding);
            CHECK(Tablebase::probe_root(b, move, wdl) == Status::MoveFound && wdl == 2);
            CHECK(move && legal(b, move_to_string(move)) == move);
            b.make_move(move);
            CHECK(Tablebase::probe_root(b, move, wdl) == Status::MoveFound && wdl == -2);
        });
    }

    struct SearchFixture
    {
        TT::Table table;
        Search::SearchControl control;
        Search::SearchInfo lastInfo{};
        Search::SearchWorker worker{table, control, [this](const Search::SearchInfo &info) { lastInfo = info; }};

        SearchFixture()
        {
            table.resize(TT::MIN_HASH_SIZE);
            control.prepare({}, false);
        }

        void verify_search(Board b, const Search::SearchResult &result, int depth) const
        {
            CHECK(result.depth == depth && lastInfo.depth == depth && lastInfo.nodes > 0);
            CHECK(lastInfo.score == result.score && lastInfo.elapsedMs > 0);
            CHECK(lastInfo.pvLength > 0 && lastInfo.pvLength <= std::min(depth, Search::MAX_PV));
            CHECK(lastInfo.pv[0] == result.bestMove);

            b.make_move(legal(b, move_to_string(result.bestMove)));
            if (result.ponderMove) CHECK(legal(b, move_to_string(result.ponderMove)) == result.ponderMove);
            b.unmake_move();

            for (int i = 0; i < lastInfo.pvLength; ++i)
            {
                const Move m = lastInfo.pv[i];
                CHECK(legal(b, move_to_string(m)) == m);
                b.make_move(m);
            }
        }
    };

    static void terminal_positions()
    {
        SearchFixture f;

        for (bool mate : {true, false})
        {
            const char *fen = mate ? MATE : STALEMATE;

            Board b = position(fen);
            const int expected = mate ? -Eval::MATE_SCORE : 0;
            CHECK(Attacks::is_in_check(b) == mate);
            CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == expected);
            CHECK(f.worker.negamax(b, 2, -Eval::INF, Eval::INF) == expected);
            const auto result = f.worker.find_best_move(b, 3);
            CHECK(!result.bestMove && !result.ponderMove && result.score == expected);
            verify(b, fen, 0);
        }

        Board b = position("7k/8/8/8/8/8/2Q5/K7 w - - 100 51");
        CHECK(f.worker.negamax(b, 2, -Eval::INF, Eval::INF) == 0);
        CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == 0);

        // repetition inside the search tree is a draw even when ahead in material
        b = position("6nk/8/8/8/8/8/2Q5/K5N1 w - - 1 1");
        CHECK(Eval::evaluate(b) > 500);

        for (const char *uci : {"g1f3", "g8f6", "f3g1", "f6g8"}) b.make_move(legal(b, uci));
        CHECK(b.zobrist == b.undoStack[0].zobrist);
        CHECK(f.worker.negamax(b, 2, -Eval::INF, Eval::INF) == 0);
        CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == 0);
    }

    static void root_draws()
    {
        SearchFixture f;
        auto checkDraw = [&](Board &b)
        {
            const auto result = f.worker.find_best_move(b, 3);
            CHECK(result.depth == 0 && result.score == 0 && !result.ponderMove);
            CHECK(result.bestMove && Attacks::is_legal(b, result.bestMove));
            CHECK(f.lastInfo.depth == 0 && f.lastInfo.score == 0);
        };

        // The root is already drawn even if the next move could reset the clock or mate.
        Board b = position("7k/8/8/8/8/8/2Q1P3/K7 w - - 100 51");
        checkDraw(b);
        b = position("7k/8/5KQ1/8/8/8/8/8 w - - 100 51");
        checkDraw(b);
        b.halfmove = 101;
        checkDraw(b);

        b = position();
        for (int cycle = 1; cycle <= 2; ++cycle)
        {
            for (const char *move : {"g1f3", "g8f6", "f3g1", "f6g8"})
                b.make_move(legal(b, move));
            if (cycle == 1) CHECK(f.worker.find_best_move(b, 2).depth == 2);
            else checkDraw(b);
        }
    }

    static void stalemate_pruning()
    {
        SearchFixture f;
        const char *fen = "Bn6/1P6/1P6/8/8/6k1/7b/7K w - - 0 1";
        Board b = position(fen);
        CHECK(!Attacks::is_in_check(b) && Attacks::is_stalemate(b));

        // the narrow window permits reverse futility at depth 1 and a null move at depth 3
        for (int depth : {1, 3})
        {
            f.worker.new_game();
            CHECK(f.worker.negamax(b, depth, 0, 1) == 0);
            verify(b, fen, 0);
        }
    }

    static void material_draws()
    {
        SearchFixture f;
        for (const char *fen : {"7k/8/8/8/8/8/8/K7 w - - 0 1",
                                "7k/8/8/8/8/8/2B5/K7 w - - 0 1",
                                "7k/8/8/8/8/8/2N5/K7 b - - 0 1",
                                "7k/2b5/8/8/8/8/8/K7 b - - 0 1",
                                "7k/2n5/8/8/8/8/8/K7 w - - 0 1",
                                "7k/8/8/8/8/8/1b6/K7 w - - 0 1"})
        {
            Board b = position(fen);
            CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == 0);
            CHECK(f.worker.negamax(b, 2, 0, 1) == 0);
            const auto result = f.worker.find_best_move(b, 2);
            CHECK(result.score == 0 && result.depth == 0 && result.bestMove);
            CHECK(legal(b, move_to_string(result.bestMove)) == result.bestMove);
            verify(b, fen, 0);
        }

        // extra material must still be searched even if a tablebase is available
        for (const char *fen : {"7k/8/8/8/8/8/2B1N3/K7 w - - 1 1",
                                "7k/8/8/8/8/8/2N1N3/K7 w - - 1 1",
                                "7k/8/8/8/8/8/2R5/K7 w - - 1 1",
                                "7k/8/8/8/8/8/2P5/K7 w - - 1 1"})
        {
            Board b = position(fen);
            CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) > 0);
        }
    }

    static void tablebase_scores()
    {
        SearchFixture f;
        Board fresh = position("7k/8/8/8/8/8/2Q5/K7 w - - 0 51");
        Board quiet = fresh;
        quiet.halfmove = 2;
        CHECK(TT::key(quiet) == TT::key(fresh));

        // a cached WDL score only applies to the fresh clock
        f.table.store(TT::key(fresh), 101, Eval::TB_WIN_SCORE, TT::TT_EXACT, 0);
        CHECK(f.worker.quiescence(fresh, -Eval::INF, Eval::INF) == Eval::TB_WIN_SCORE);
        CHECK(f.worker.quiescence(quiet, -Eval::INF, Eval::INF) < Eval::TB_BOUND);
        CHECK(f.worker.negamax(quiet, 1, 0, 1) < Eval::TB_BOUND);

        // an ordinary hit must not hide a WDL probe after the clock resets
        for (int depth : {0, 1})
        {
            f.worker.new_game();
            const int score = f.worker.negamax(quiet, depth, -Eval::INF, Eval::INF);
            CHECK(score > 0 && score < Eval::TB_BOUND);

            TT::TTEntry hit;
            CHECK(f.table.probe(TT::key(fresh), hit) && hit.flag == TT::TT_EXACT && hit.depth == depth);
            const int expected = Tablebase::has_file("KQvK.rtbw") ? Eval::TB_WIN_SCORE : score;
            CHECK(f.worker.negamax(fresh, depth, 0, 1) == expected);
            CHECK(f.table.probe(TT::key(fresh), hit) && hit.score == expected);
        }
    }

    static void clock_sensitive_pv()
    {
        // The child reaches the undo limit, so search cannot overwrite the
        // two seeded replies. Only the final iteration needs the clock key.
        for (int depth : {21, Search::MAX_PV + 1})
        {
            SearchFixture f;
            Board b = position("7k/ppp5/6K1/8/8/8/PPP5/7R b - - 0 51");
            b.halfmove = FIFTY_MOVE_PLIES - 1 - depth;
            b.ply = Board::MAX_PLY - 3;
            const auto fen = b.to_fen();
            const Move only = legal(b, "h8g8");
            b.make_move(only);
            const Move reply = legal(b, "a2a3");
            CHECK(TT::key(b, depth - 1) != TT::key(b, depth - 2));
            f.table.store(TT::key(b), 1, 0, TT::TT_EXACT, legal(b, "b2b3"));
            f.table.store(TT::key(b, depth - 1), depth - 1, 0, TT::TT_EXACT, reply);
            b.unmake_move();

            const auto result = f.worker.find_best_move(b, depth);
            CHECK(result.depth == depth && result.bestMove == only);
            CHECK(f.lastInfo.pvLength == 2 && f.lastInfo.pv[1] == reply);
            CHECK(result.ponderMove == reply);
            verify(b, fen, Board::MAX_PLY - 3);
        }
    }

    static void fifty_move_boundary()
    {
        SearchFixture f;
        Board fresh = position("7k/8/8/8/8/8/2Q5/K7 w - - 0 51");
        Board late = position("7k/8/8/8/8/8/2Q5/K7 w - - 99 51");
        CHECK(fresh.zobrist == late.zobrist && TT::key(fresh) != TT::key(late));

        Board b = fresh;
        for (int clock = 0; clock < TT::CLOCK_KEY_START; ++clock)
        {
            b.halfmove = clock;
            CHECK(TT::key(b, 10) == fresh.zobrist);
        }
        CHECK(TT::key(b, 19) == fresh.zobrist);
        CHECK(TT::key(b, 20) != fresh.zobrist);
        for (int clock = TT::CLOCK_KEY_START; clock < FIFTY_MOVE_PLIES; ++clock)
        {
            b.halfmove = clock;
            CHECK(TT::key(b) != fresh.zobrist);
            CHECK(TT::key(b) == TT::key(b, 20));
            for (int other = TT::CLOCK_KEY_START; other < clock; ++other)
            {
                Board previous = b;
                previous.halfmove = other;
                CHECK(TT::key(b) != TT::key(previous));
            }
        }

        // a winning score from a fresh clock must not cause a cutoff at halfmove 99
        CHECK(f.worker.negamax(fresh, 1, -Eval::INF, Eval::INF) > 0);
        TT::TTEntry hit;
        CHECK(f.table.probe(TT::key(fresh), hit) && !f.table.probe(TT::key(late), hit));
        CHECK(f.worker.negamax(late, 1, 1099, 1100) == 0);
        CHECK(f.worker.quiescence(late, -Eval::INF, Eval::INF) == 0);
        CHECK(f.worker.quiescence(fresh, -Eval::INF, Eval::INF) > 0);

        // exercise stand-pat, reverse futility and null move pruning with an empty TT
        for (int depth : {0, 1, 3, 5})
        {
            f.worker.new_game();
            CHECK(f.worker.negamax(late, depth, 0, 1) == 0);
            verify(late, "7k/8/8/8/8/8/2Q5/K7 w - - 99 51", 0);
        }

        // sacrificing the queen to reset the clock still leaves a draw
        Board earlier = position("7k/8/8/8/8/8/2Q5/K7 w - - 98 51");
        f.worker.new_game();
        CHECK(f.worker.negamax(earlier, 3, 0, 1) == 0);
        CHECK(f.worker.negamax(earlier, 2, 0, 1) == 0);

        // a quiet pawn push resets the clock and a mating move takes precedence
        Board pawn = position("7k/8/8/8/8/8/2Q1P3/K7 w - - 99 51");
        CHECK(f.worker.quiescence(pawn, -Eval::INF, Eval::INF) > 0);
        Board mate = position("7k/8/5KQ1/8/8/8/8/8 w - - 99 51");
        CHECK(f.worker.quiescence(mate, -Eval::INF, Eval::INF) == Eval::MATE_SCORE - 1);
    }

    static void search_bounds()
    {
        SearchFixture f;
        Board b = position();
        TT::TTEntry hit;

        const int score = f.worker.negamax(b, 3, -Eval::INF, Eval::INF);
        CHECK(f.table.probe(TT::key(b), hit) && hit.score == score && hit.flag == TT::TT_EXACT);
        CHECK(hit.bestMove && legal(b, move_to_string(hit.bestMove)) == hit.bestMove);

        f.worker.new_game();
        CHECK(!f.table.probe(TT::key(b), hit));

        // a two-centipawn window keeps non-PV pruning from bypassing the TT store
        CHECK(f.worker.negamax(b, 3, -502, -500) >= -500);
        CHECK(f.table.probe(TT::key(b), hit) && hit.flag == TT::TT_BETA);

        f.worker.new_game();
        CHECK(f.worker.negamax(b, 3, 500, 502) <= 500);
        CHECK(f.table.probe(TT::key(b), hit) && hit.flag == TT::TT_ALPHA);
        verify(b, STARTFEN, 0);
    }

    static void probcut()
    {
        SearchFixture f;
        TT::TTEntry hit;
        const char *fen = "6k1/5ppp/8/q7/8/8/5PPP/R5K1 w - - 0 1";
        Board b = position(fen);

        // winning the queen clears the raised beta and stores a reduced-depth bound
        CHECK(f.worker.negamax(b, 5, -1, 0) >= 0);
        verify(b, fen, 0);
        CHECK(f.table.probe(TT::key(b), hit));
        CHECK(hit.flag == TT::TT_BETA && hit.depth == 2 && hit.bestMove == legal(b, "a1a5"));

        // a failed tactical probe must fall through to regular search
        f.worker.new_game();
        const Move capture = legal(b, "a1a5");
        b.make_move(capture);
        f.table.store(TT::key(b), 5, 50, TT::TT_EXACT, 0);
        b.unmake_move();
        CHECK(f.worker.negamax(b, 5, -1, 0) < 0);
        verify(b, fen, 0);
        CHECK(f.table.probe(TT::key(b), hit) && hit.flag == TT::TT_ALPHA && hit.depth == 5);
    }

    static void tactics()
    {
        SearchFixture f;
        Board b = position();

        for (const char *uci : {"f2f3", "e7e5", "g2g4"}) b.make_move(legal(b, uci));

        const auto fen = b.to_fen();
        auto result = f.worker.find_best_move(b, 4);
        verify(b, fen, 3);
        CHECK(result.bestMove == legal(b, "d8h4") && result.score == Eval::MATE_SCORE - 4);
        CHECK(!result.ponderMove && f.lastInfo.rootPly == 3 && f.lastInfo.pvLength == 1);
        b.make_move(result.bestMove);
        CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == -Eval::MATE_SCORE + 4);

        for (const char *testFen : {"7k/8/8/8/8/8/3q4/K2R4 w - - 1 1",
                                    "7k/P7/8/8/8/8/8/4K3 w - - 1 1"})
        {
            b = position(testFen);
            const int standPat = Eval::evaluate(b);
            CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) > standPat + 400);
            verify(b, testFen, 0);
        }

        b = position("7k/ppp5/6K1/8/8/8/PPP5/7R b - - 1 1");

        // quiescence must search the only legal move, a quiet king evasion
        const Move escape = legal(b, "h8g8");
        b.make_move(escape);
        const int reply = f.worker.quiescence(b, -Eval::INF, Eval::INF);
        b.unmake_move();
        CHECK(f.worker.quiescence(b, -Eval::INF, Eval::INF) == -reply);

        TimeMan::TimeControl clock;
        clock.btime = 60000;

        f.control.prepare(clock, false);
        result = f.worker.find_best_move(b, 3);
        CHECK(result.depth == 0 && result.bestMove == escape);
        b.make_move(escape);
        CHECK(result.score == -Eval::evaluate(b) && result.score != 0);
        CHECK(f.lastInfo.score == result.score);
        b.unmake_move();

        // The only legal move captures the rook and leaves bare kings.
        b = position("7k/6R1/8/8/8/8/8/K7 b - - 0 1");
        result = f.worker.find_best_move(b, 3);
        CHECK(result.depth == 0 && result.bestMove == legal(b, "h8g7"));
        CHECK(result.score == 0 && f.lastInfo.score == 0);
        verify(b, "7k/6R1/8/8/8/8/8/K7 b - - 0 1", 0);

        f.control.prepare({}, false);
        f.control.stop();

        b = position();
        result = f.worker.find_best_move(b, 5);
        CHECK(result.depth == 0 && result.bestMove == legal(b, move_to_string(result.bestMove)));
        verify(b, STARTFEN, 0);
    }

    static void parallel_search()
    {
        SearchFixture f;
        Search::HelperPool pool(f.table);
        pool.set_threads(2);
        CHECK(!pool.empty());

        for (const char *fen : {MIDDLEGAME, STARTFEN})
        {
            Board b = position(fen);
            const auto result = f.worker.find_best_move(b, 5, &pool);
            verify(b, fen, 0);
            f.verify_search(b, result, 5);

            f.worker.new_game();
            pool.clear_history();
        }

        pool.set_threads(1);
        CHECK(pool.empty());
    }

    using Clock = std::chrono::steady_clock;

    static void benchmark(const std::string &name, U64 nodes, Clock::duration elapsed)
    {
        const double seconds = std::chrono::duration<double>(elapsed).count();
        const U64 nps = seconds > 0 ? static_cast<U64>(nodes / seconds) : 0;
        std::cout << "info string bench " << name << " nodes " << nodes
                  << " time " << seconds * 1000 << " ms nps " << nps << std::endl;
    }

    static void search_benchmark()
    {
        constexpr int depth = 10;
        constexpr const char *positions[] = {STARTFEN, KIWIPETE, MIDDLEGAME};
        U64 nodes = 0;
        Clock::duration elapsed{};

        for (const char *fen : positions)
        {
            SearchFixture f;
            Board b = position(fen);
            const auto start = Clock::now();
            const auto result = f.worker.find_best_move(b, depth);
            elapsed += Clock::now() - start;
            nodes += f.lastInfo.nodes;
            verify(b, fen, 0);
            f.verify_search(b, result, depth);
            CHECK(f.lastInfo.pvLength >= 2 && f.lastInfo.pv[1] == result.ponderMove);
        }

        const std::string name = "search (" + std::to_string(std::size(positions)) +
                                 " positions, depth " + std::to_string(depth) +
                                 ", 1 thread, " + std::to_string(TT::MIN_HASH_SIZE) + " MB)";
        benchmark(name, nodes, elapsed);
    }

    static void check_perft_stat(const char *field, U64 actual, U64 expected)
    {
        if (actual != expected)
            throw std::runtime_error(std::string(field) + " expected " + std::to_string(expected) +
                                     ", got " + std::to_string(actual));
    }

    static void perft_cancellation()
    {
        Board b = position();
        std::atomic<bool> stop{true};
        int reported = 0;
        auto stop_after_move = [&](const std::string &)
        {
            ++reported;
            stop.store(true, std::memory_order_relaxed);
        };

        // stop before the first move, then after one completed root move
        CHECK(Perft::perft_divide(b, 5, stop, stop_after_move) == "info string perft interrupted");
        CHECK(reported == 0);
        verify(b, STARTFEN, 0);

        stop.store(false, std::memory_order_relaxed);
        CHECK(Perft::perft_divide(b, 3, stop, stop_after_move) == "info string perft interrupted");
        CHECK(reported == 1);
        verify(b, STARTFEN, 0);
    }

    static void perft_tests(Suite &suite)
    {
        struct Case
        {
            const char *name, *fen;
            int depth;
            Perft::PerftStats expected;
        };

        constexpr Case cases[] = {
            {"root", STARTFEN, 0, {1}},
            {"startpos", STARTFEN, 5, {4865609, 82719, 258, 0, 0, 27351}},
            {"Kiwipete", KIWIPETE, 4, {4085603, 757163, 1929, 128013, 15172, 25523}},
            {"rook ending", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, {43238, 3348, 123, 0, 0, 1680}},
            {"promotions", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
             3, {9467, 1021, 4, 0, 120, 38}},
            {"checkmate", MATE, 1, {}}
        };

        for (const auto &c : cases)
        {
            suite.test(std::string("perft ") + c.name + " depth " + std::to_string(c.depth), [&c]
            {
                Board b = position(c.fen);
                Perft::PerftStats actual;
                const auto start = Clock::now();
                Perft::perft_recursive(b, c.depth, actual);
                const auto elapsed = Clock::now() - start;
                verify(b, c.fen, 0);

                check_perft_stat("nodes", actual.nodes, c.expected.nodes);
                check_perft_stat("captures", actual.captures, c.expected.captures);
                check_perft_stat("ep", actual.ep, c.expected.ep);
                check_perft_stat("castles", actual.castles, c.expected.castles);
                check_perft_stat("promotions", actual.promotions, c.expected.promotions);
                check_perft_stat("checks", actual.checks, c.expected.checks);
                if (actual.nodes > 1000000) benchmark(c.name, actual.nodes, elapsed);
            });
        }

        suite.test("perft cancellation restores board", perft_cancellation);
    }

    void run(bool ownBook)
    {
        Suite suite;
        suite.test("Zobrist initialization", zobrist_keys);
        suite.test("attack tables and magic blockers", attack_tables);

        if (suite.failed)
        {
            suite.skip("remaining checks require initialized tables");
            return suite.summary();
        }

        suite.test("bitboards, move encoding and UCI parsing", utilities);
        suite.test("FEN, null moves and Zobrist keys", board_state);
        suite.test("castling, en passant, promotion and double check", special_moves);
        suite.test("legal moves, captures and undo walks", move_generation);
        suite.test("evaluation and piece-square tables", evaluation);
        suite.test("static exchange and thresholds", exchanges);
        suite.test("staged move generation", staged_generation);
        suite.test("move ordering and history", ordering);
        suite.test("underpromotion ordering", underpromotion_order);
        suite.test("capture, continuation and pawn correction history", history_tables);
        suite.test("transposition table and score conversion", transpositions);
        suite.test("time allocation, pondering and stop", time_control);
        suite.test("Polyglot keys and move conversion", polyglot);

        Board start;
        Move bookMove = 0;
        if (start.init_from_fen(STARTFEN) && OpeningBook::probe(start, bookMove))
        {
            suite.test("opening book probe", [&]
            {
                CHECK(ownBook && bookMove == legal(start, move_to_string(bookMove)));
            });
        }
        else suite.skip("opening book probe (disabled or no startpos entry)");

        tablebases(suite);
        perft_tests(suite);

        // disable book moves for the search tests and keep the loaded book
        OpeningBook::set_enabled(false);
        suite.test("mate, stalemate, repetition and 50-move draws", terminal_positions);
        suite.test("root threefold and 50-move draws", root_draws);
        suite.test("stalemate before pruning cutoffs", stalemate_pruning);
        suite.test("bare kings and lone minor pieces", material_draws);
        suite.test("tablebase scores and shared TT keys", tablebase_scores);
        suite.test("clock-sensitive PV and ponder replies", clock_sensitive_pv);
        suite.test("50-move boundary, TT isolation and pruning", fifty_move_boundary);
        suite.test("alpha-beta bounds and new game reset", search_bounds);
        suite.test("ProbCut bounds and board restoration", probcut);
        suite.test("tactics, quiescence, forced move and early stop", tactics);
        suite.test("Lazy SMP and pool reuse", parallel_search);
        suite.test("iterative deepening, PV and ponder move", search_benchmark);
        OpeningBook::set_enabled(ownBook);
        suite.summary();
    }

    #undef CHECK

} // namespace Saherator::Tests
