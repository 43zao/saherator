#include "search.h"
#include "opening_book.h"
#include "tablebase.h"
#include <chrono>
#include <atomic>
#include <iostream>
#include <sstream>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <array>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <thread>

namespace Saherator::Search
{
    //--------------------------------------------------
    // CONSTANTS
    //--------------------------------------------------

    // Score bands (all use the game ply):
    //   |score| >= MATE_BOUND : forced mate
    //   |score| >= TB_BOUND   : tablebase win/loss (or mate)
    constexpr int MATE_BOUND = Eval::MATE_SCORE - 1000;
    constexpr int TB_WIN_SCORE = Eval::MATE_SCORE - 2000;
    constexpr int TB_BOUND = TB_WIN_SCORE - 1000;
    constexpr int TB_TT_DEPTH = 100;

    constexpr int NO_EVAL = std::numeric_limits<int>::max();
    constexpr int MAX_SEARCH_PLY = 200;
    constexpr int MAX_MOVES = 256;
    constexpr int MAX_HISTORY = 16384;
    constexpr int MAX_PV = 32;

    // Pruning / reduction constants
    constexpr int RFP_MARGIN = 100;
    constexpr int FUTILITY_BASE = 120;
    constexpr int FUTILITY_PER_DEPTH = 90;
    constexpr int QS_DELTA_MARGIN = 200;

    // Time management constants
    constexpr int MOVE_OVERHEAD_MS = 5;         // only applied to "go movetime"
    constexpr int HARD_TIME_MULTIPLIER = 3;     // hard limit = optimum * 3 (clock mode)

    //--------------------------------------------------
    // SCORE HELPERS
    //--------------------------------------------------

    static int tablebase_score(int wdl, int ply)
    {
        if (wdl > 0) return TB_WIN_SCORE - ply;
        if (wdl < 0) return -TB_WIN_SCORE + ply;
        return 0;
    }

    // Mate and tablebase scores are stored relative to the node, not the root.
    static inline int score_to_tt(int score, int ply)
    {
        if (score >= TB_BOUND) return score + ply;
        if (score <= -TB_BOUND) return score - ply;
        return score;
    }

    static inline int score_from_tt(int score, int ply)
    {
        if (score >= TB_BOUND) return score - ply;
        if (score <= -TB_BOUND) return score + ply;
        return score;
    }

    //--------------------------------------------------
    // STATE
    //--------------------------------------------------

    static U64 nodes = 0;
    static int rootPly = 0;         // board.ply at the start of the search
    static int rootDepth = 0;       // depth of the current iteration
    static Move rootBestMove = 0;   // best move of the previous iteration

    static std::atomic<std::int64_t> searchStartNs = 0;
    static std::atomic<std::int64_t> iterationStartNs = 0;
    static std::atomic<int> allocatedTimeMs = 0;    // hard limit
    static std::atomic<int> softTimeMs = 0;         // soft limit
    static std::atomic<int> optimumTimeMs = 0;      // nominal allocation
    static std::atomic<int> clockLimitMs = 0;       // ceiling derived from the clock
    static std::atomic<bool> stopSearch = false;
    static std::atomic<bool> pondering = false;
    static TimeMan::TimeControl currentTC;

    // Transposition table.
    static_assert(sizeof(TTEntry) == 16, "Unexpected TTEntry size");
    static std::vector<TTEntry> transpositionTable;
    static size_t TT_SIZE = 0;  // total number of entries (always a power of two)

    static Move killerMoves[Board::MAX_PLY][2];
    static int historyTable[2][64][64];
    static int evalStack[Board::MAX_PLY + 2];
    static int lmrTable[64][64];
    static bool searchTablesReady = false;

    static inline bool stopped()
    {
        return stopSearch.load(std::memory_order_relaxed);
    }

    static void init_search_tables()
    {
        if (searchTablesReady) return;

        for (int d = 0; d < 64; ++d)
        {
            for (int m = 0; m < 64; ++m)
            {
                if (d == 0 || m == 0)
                {
                    lmrTable[d][m] = 0;
                    continue;
                }
                lmrTable[d][m] = static_cast<int>(
                    0.75 + std::log(static_cast<double>(d)) *
                           std::log(static_cast<double>(m)) / 2.25);
            }
        }

        searchTablesReady = true;
    }

    //--------------------------------------------------
    // TRANSPOSITION TABLE (2-way buckets)
    //--------------------------------------------------
    // Slot 0 is depth-preferred, slot 1 is always-replace. A displaced slot-0
    // entry is demoted to slot 1 instead of being thrown away.

    void clear_tt()
    {
        std::fill(transpositionTable.begin(),
                transpositionTable.end(),
                TTEntry{});
    }

    void resize_tt(int hashSizeMB)
    {
        hashSizeMB = std::clamp(hashSizeMB, MIN_HASH_SIZE, MAX_HASH_SIZE);

        const std::size_t bytes = static_cast<std::size_t>(hashSizeMB) * 1024 * 1024;
        const std::size_t maxEntries = bytes / sizeof(TTEntry);

        // Calculate the largest power-of-two bucket count that fits.
        // Each bucket contains exactly two adjacent entries.
        std::size_t bucketCount = 1;

        while (bucketCount <= (maxEntries / 4)) bucketCount <<= 1;

        const std::size_t newSize = bucketCount * 2;

        // Replace the old table with the new one.
        std::vector<TTEntry> newTable(newSize);
        transpositionTable.swap(newTable);

        TT_SIZE = newSize;
    }

    static inline std::size_t tt_bucket(U64 key)
    {
        return static_cast<std::size_t>(key & (TT_SIZE - 1)) &
               ~static_cast<std::size_t>(1);
    }

    static inline TTEntry *tt_probe(U64 key)
    {
        TTEntry *b = &transpositionTable[tt_bucket(key)];
        if (b[0].key == key) return &b[0];
        if (b[1].key == key) return &b[1];
        return nullptr;
    }

    // Score must already be converted with score_to_tt().
    static inline void tt_store(U64 key, int depth, int score, TTFlag flag, Move best)
    {
        TTEntry *b = &transpositionTable[tt_bucket(key)];

        TTEntry *same = nullptr;
        if (b[0].key == key) same = &b[0];
        else if (b[1].key == key) same = &b[1];

        if (same)
        {
            // Do not let a shallow result overwrite a deeper one.
            if (depth < same->depth) return;

            const Move keep = same->bestMove;
            same->depth = depth;
            same->score = score;
            same->flag = flag;
            same->bestMove = best ? best : keep;
            return;
        }

        TTEntry fresh = b[0];
        fresh.key = key;
        fresh.depth = depth;
        fresh.score = score;
        fresh.flag = flag;
        fresh.bestMove = best;

        if (depth >= b[0].depth)
        {
            b[1] = b[0];
            b[0] = fresh;
        }
        else
        {
            b[1] = fresh;
        }
    }

    // Clears everything that carries over between games.
    // Called on "ucinewgame".
    void new_game()
    {
        clear_tt();
        std::memset(killerMoves, 0, sizeof(killerMoves));
        std::memset(historyTable, 0, sizeof(historyTable));
    }

    //--------------------------------------------------
    // TIME + MODE CONTROL
    //--------------------------------------------------

    static inline std::int64_t current_time_ns()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    // MS is the nominal (optimum) allocation. The hard limit is derived from
    // it here; the soft limit is adjusted per iteration by update_soft_time().
    void set_search_time(int ms)
    {
        optimumTimeMs.store(ms, std::memory_order_relaxed);

        if (ms <= 0)
        {
            allocatedTimeMs.store(ms, std::memory_order_relaxed);
            softTimeMs.store(ms, std::memory_order_relaxed);
            return;
        }

        // A fixed movetime is an explicit budget: use it, minus a small
        // safety margin. Partial iterations are usable, so soft == hard.
        if (currentTC.movetime > 0)
        {
            const int hard = ms > 2 * MOVE_OVERHEAD_MS ? ms - MOVE_OVERHEAD_MS : ms;
            allocatedTimeMs.store(hard, std::memory_order_relaxed);
            softTimeMs.store(hard, std::memory_order_relaxed);
            return;
        }

        // Clock mode: the hard limit may stretch well past the nominal time
        // (unstable positions), but never past a fraction of the clock.
        std::int64_t hard = static_cast<std::int64_t>(ms) * HARD_TIME_MULTIPLIER;
        const int clockLimit = clockLimitMs.load(std::memory_order_relaxed);
        if (clockLimit > 0)
            hard = std::min<std::int64_t>(hard, std::max(ms, clockLimit));
        hard = std::min<std::int64_t>(hard, std::numeric_limits<int>::max());

        allocatedTimeMs.store(static_cast<int>(hard), std::memory_order_relaxed);
        softTimeMs.store(ms, std::memory_order_relaxed);
    }

    // Scale the soft deadline from observed search instability. The hard
    // deadline is never changed here.
    static void update_soft_time(int instability, int stableIterations)
    {
        const int hardLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        const int optimum = optimumTimeMs.load(std::memory_order_relaxed);

        if (hardLimit <= 0 || optimum <= 0) return;
        if (currentTC.movetime > 0) return;     // soft == hard already

        int scalePercent = 100;
        if (instability >= 5) scalePercent = 170;
        else if (instability >= 3) scalePercent = 140;
        else if (instability >= 1) scalePercent = 115;
        else if (stableIterations >= 3) scalePercent = 75;

        const std::int64_t soft = std::min<std::int64_t>(
            static_cast<std::int64_t>(optimum) * scalePercent / 100,
            hardLimit);

        softTimeMs.store(static_cast<int>(std::max<std::int64_t>(1, soft)),
                         std::memory_order_relaxed);
    }

    static void refresh_clock_limit(const Board &board)
    {
        int limit = 0;

        if (currentTC.movetime <= 0)
        {
            const int remaining = board.stm == WHITE ? currentTC.wtime : currentTC.btime;
            if (remaining > 0) limit = remaining / 4;
        }

        clockLimitMs.store(limit, std::memory_order_relaxed);
    }

    // Root-only complexity adjustment. This runs once per search (and on
    // ponderhit), never inside the recursive search.
    static int allocate_position_time(const Board &board)
    {
        const int baseTime = TimeMan::allocate_time(board, currentTC);

        if (baseTime <= 0 || currentTC.movetime > 0) return baseTime;

        MoveGen::MoveList rootMoves;
        Attacks::generate_legal_fast(board, rootMoves);

        int forcingMoves = 0;
        for (int i = 0; i < rootMoves.count; ++i)
        {
            const int flags = move_flags(rootMoves.moves[i]);
            if (flags & (MF_CAPTURE | MF_PROMO)) ++forcingMoves;
        }

        return TimeMan::adjust_time_for_complexity(
            board,
            currentTC,
            baseTime,
            rootMoves.count,
            forcingMoves);
    }

    void set_pondering(bool enabled)
    {
        pondering.store(enabled, std::memory_order_release);
    }

    bool is_pondering()
    {
        return pondering.load(std::memory_order_acquire);
    }

    // Called by the UCI thread from "go", after the previous search thread
    // was joined and before the new one is launched. That is the only
    // race-free moment to re-arm the stop flag, clearing it inside the search
    // thread could erase a "stop" that arrived right after "go".
    void set_time_control(const TimeMan::TimeControl &tc)
    {
        currentTC = tc;
        stopSearch.store(false, std::memory_order_relaxed);
    }

    const TimeMan::TimeControl &get_time_control()
    {
        return currentTC;
    }

    void stop()
    {
        stopSearch.store(true, std::memory_order_relaxed);
    }

    void reset_search_clock()
    {
        nodes = 0;

        const std::int64_t now = current_time_ns();
        searchStartNs.store(now, std::memory_order_relaxed);
        iterationStartNs.store(now, std::memory_order_relaxed);
    }

    // Ponderhit: install a fresh budget and restart the budget clock. The
    // iteration clock is left alone so the running iteration is timed correctly.
    void recompute_time(const Board &board)
    {
        refresh_clock_limit(board);
        set_search_time(allocate_position_time(board));
        searchStartNs.store(current_time_ns(), std::memory_order_relaxed);
    }

    static bool is_infinite_search()
    {
        return currentTC.infinite;
    }

    //--------------------------------------------------
    // TIME CHECK
    //--------------------------------------------------

    static inline void check_time()
    {
        if (stopped()) return;
        if (pondering.load(std::memory_order_acquire)) return;

        const int timeLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        if (timeLimit <= 0) return;

        const std::int64_t start = searchStartNs.load(std::memory_order_relaxed);
        const std::int64_t elapsed = current_time_ns() - start;

        if (elapsed >= static_cast<std::int64_t>(timeLimit) * 1000000)
            stopSearch.store(true, std::memory_order_relaxed);
    }

    //--------------------------------------------------
    // ITERATIVE DEEPENING TIME PREDICTION
    //--------------------------------------------------

    static bool should_stop_before_next_iteration(
        std::int64_t lastIterationNs,
        double predictedGrowthFactor)
    {
        check_time();

        if (stopped()) return true;
        if (pondering.load(std::memory_order_acquire)) return false;

        const int hardLimitMs = allocatedTimeMs.load(std::memory_order_relaxed);
        const int softLimitMs = softTimeMs.load(std::memory_order_relaxed);

        // Unlimited search (infinite or depth-limited).
        if (hardLimitMs <= 0) return false;

        const std::int64_t elapsedNs =
            current_time_ns() - searchStartNs.load(std::memory_order_relaxed);
        const std::int64_t softLimitNs = static_cast<std::int64_t>(softLimitMs) * 1000000;

        if (elapsedNs >= softLimitNs) return true;

        // Fixed movetime: keep going until the deadline. A partially searched
        // iteration is still usable, so nothing is lost by starting one.
        if (currentTC.movetime > 0) return false;

        if (lastIterationNs <= 0) return false;

        // The first root move (previous best) is searched first, so the new
        // iteration pays off once a fraction of its predicted cost fits
        // before the soft limit.
        const double growth = std::clamp(predictedGrowthFactor, 1.20, 3.50);
        const double predictedNextNs = static_cast<double>(lastIterationNs) * growth;

        return static_cast<double>(elapsedNs) + predictedNextNs * 0.4 >=
               static_cast<double>(softLimitNs);
    }

    //--------------------------------------------------
    // POSITION UTILITIES
    //--------------------------------------------------

    static bool is_50_move_draw(const Board &board)
    {
        return board.halfmove >= 100;
    }

    // A checkmate delivered on the move that reaches 100 plies still wins.
    static int fifty_move_score(const Board &board, bool inCheck)
    {
        if (!inCheck) return 0;

        MoveGen::MoveList legal;
        Attacks::generate_legal_fast(board, legal);
        return legal.count == 0 ? -Eval::MATE_SCORE + board.ply : 0;
    }

    // Inside the search tree a single repetition is already a draw. Positions
    // from before the root need a real three-fold repetition.
    static bool is_repetition(const Board &board)
    {
        const int ply = board.ply;
        const int limit = std::max(0, ply - static_cast<int>(board.halfmove));
        int count = 1;

        for (int i = ply - 2; i >= limit; i -= 2)
        {
            // Never look across a null move.
            if (board.undo_stack[i].move == 0 || board.undo_stack[i + 1].move == 0)
                break;

            if (board.undo_stack[i].zobrist == board.zobrist)
            {
                if (i >= rootPly) return true;
                if (++count >= 3) return true;
            }
        }

        return false;
    }

    static inline bool has_non_pawn_material(const Board &board, Color side)
    {
        if (side == WHITE)
        {
            return (board.pieces[W_N] |
                    board.pieces[W_B] |
                    board.pieces[W_R] |
                    board.pieces[W_Q]) != 0;
        }

        return (board.pieces[B_N] |
                board.pieces[B_B] |
                board.pieces[B_R] |
                board.pieces[B_Q]) != 0;
    }

    static inline bool tablebase_possible(const Board &board)
    {
        return board.halfmove == 0 && board.castling == 0 &&
               bit_count(board.occ[BOTH]) <= static_cast<int>(Tablebase::largest());
    }

    static inline int piece_type(int piece)
    {
        return piece >= B_P ? piece - B_P : piece;
    }

    //--------------------------------------------------
    // MOVE ORDERING
    //--------------------------------------------------

    static inline int score_move(const Board &board, Move move, Move ttMove,
                                 Move killer1, Move killer2)
    {
        if (move == ttMove) return 2000000;

        const int flags = move_flags(move);
        const int captured = move_captured(move);

        if (flags & MF_PROMO)
        {
            // For promotions move_piece() is the promoted piece.
            const int promoType = piece_type(move_piece(move));
            if (promoType == 4)     // queen
                return 1500000 + (captured != EMPTY ? piece_type(captured) : 0);

            return -100000 + promoType;   // underpromotions go last
        }

        if (captured != EMPTY)
        {
            // MVV-LVA
            return 900000 + piece_type(captured) * 10 - piece_type(move_piece(move));
        }

        if (move == killer1) return 800000;
        if (move == killer2) return 799000;

        return historyTable[board.stm][move_from(move)][move_to(move)];
    }

    static inline void score_moves(const Board &board, const MoveGen::MoveList &moves,
                                   int *scores, Move ttMove,
                                   Move killer1, Move killer2)
    {
        for (int i = 0; i < moves.count; ++i)
            scores[i] = score_move(board, moves.moves[i], ttMove, killer1, killer2);
    }

    // Selection step: move the best remaining move to index start. Most
    // nodes cut off within the first few moves, so this beats a full sort.
    static inline void pick_move(MoveGen::MoveList &moves, int *scores, int start)
    {
        int best = start;
        for (int j = start + 1; j < moves.count; ++j)
            if (scores[j] > scores[best]) best = j;

        if (best != start)
        {
            std::swap(moves.moves[start], moves.moves[best]);
            std::swap(scores[start], scores[best]);
        }
    }

    static inline void update_history(Color side, Move move, int bonus)
    {
        int &h = historyTable[side][move_from(move)][move_to(move)];
        h += bonus - h * std::abs(bonus) / MAX_HISTORY;
    }

    //--------------------------------------------------
    // OUTPUT HELPERS
    //--------------------------------------------------

    static std::string move_to_uci(Move move)
    {
        if (!move) return "0000";

        const int from = move_from(move);
        const int to = move_to(move);

        std::string s;
        s += static_cast<char>('a' + (from & 7));
        s += static_cast<char>('1' + (from >> 3));
        s += static_cast<char>('a' + (to & 7));
        s += static_cast<char>('1' + (to >> 3));

        if (move_flags(move) & MF_PROMO)
        {
            switch (piece_type(move_piece(move)))
            {
            case 4: s += 'q'; break;
            case 3: s += 'r'; break;
            case 2: s += 'b'; break;
            case 1: s += 'n'; break;
            default: break;
            }
        }

        return s;
    }

    static std::string score_string(int score)
    {
        if (score >= MATE_BOUND)
        {
            const int plies = std::max(1, Eval::MATE_SCORE - score - rootPly);
            return "mate " + std::to_string((plies + 1) / 2);
        }

        if (score <= -MATE_BOUND)
        {
            const int plies = std::max(0, score + Eval::MATE_SCORE - rootPly);
            return "mate " + std::to_string(-(plies / 2));
        }

        return "cp " + std::to_string(score);
    }

    // Distance to a forced mate in plies from the root, or 0 if not a mate.
    static int mate_plies(int score)
    {
        if (score >= MATE_BOUND)
            return std::max(1, Eval::MATE_SCORE - score - rootPly);
        if (score <= -MATE_BOUND)
            return std::max(1, score + Eval::MATE_SCORE - rootPly);
        return 0;
    }

    // Walks the transposition table from `first`, validating every move
    // against the legal move list. The board is restored before returning.
    static int extract_pv(Board &board, Move first, Move *pv, int maxLen)
    {
        int count = 0;
        int made = 0;
        Move move = first;

        while (move != 0 && count < maxLen && board.ply < Board::MAX_PLY - 4)
        {
            MoveGen::MoveList legal;
            Attacks::generate_legal_fast(board, legal);

            bool isLegal = false;
            for (int k = 0; k < legal.count; ++k)
            {
                if (legal.moves[k] == move)
                {
                    isLegal = true;
                    break;
                }
            }
            if (!isLegal) break;

            pv[count++] = move;

            if (!board.make_move(move)) break;
            ++made;

            if (is_repetition(board) || is_50_move_draw(board)) break;

            const TTEntry *tte = tt_probe(board.zobrist);
            move = tte ? tte->bestMove : 0;
        }

        while (made-- > 0) board.unmake_move();

        return count;
    }

    static void print_search_info(int depth, int score, const std::string &pv)
    {
        const std::int64_t elapsedMs = std::max<std::int64_t>(
            1,
            (current_time_ns() - searchStartNs.load(std::memory_order_relaxed)) / 1000000);
        const U64 nps = nodes * 1000 / static_cast<U64>(elapsedMs);

        std::ostringstream os;
        os << "info depth " << depth
           << " score " << score_string(score)
           << " time " << elapsedMs
           << " nodes " << nodes
           << " nps " << nps;
        if (!pv.empty()) os << " pv " << pv;

        std::cout << os.str() << std::endl;
    }

    //--------------------------------------------------
    // QUIESCENCE
    //--------------------------------------------------

    int quiescence(Board &board, int alpha, int beta)
    {
        nodes++;
        if ((nodes & 2047) == 0) check_time();

        if (stopped()) return 0;

        const int ply = board.ply;

        if (ply >= Board::MAX_PLY - 2 || ply - rootPly >= MAX_SEARCH_PLY)
            return Eval::evaluate(board);

        if (is_repetition(board)) return 0;

        const bool inCheck = Attacks::is_in_check(board);

        if (is_50_move_draw(board)) return fifty_move_score(board, inCheck);

        // transposition table probe
        Move ttMove = 0;
        if (const TTEntry *tte = tt_probe(board.zobrist))
        {
            ttMove = tte->bestMove;

            const int ttScore = score_from_tt(tte->score, ply);

            if (tte->flag == TT_EXACT) return ttScore;
            if (tte->flag == TT_ALPHA && ttScore <= alpha) return ttScore;
            if (tte->flag == TT_BETA && ttScore >= beta) return ttScore;
        }

        // tablebase probe (result is cached in the TT)
        if (!inCheck && tablebase_possible(board))
        {
            int wdl = 0;
            if (Tablebase::probe_wdl(board, wdl))
            {
                const int tbScore = tablebase_score(wdl, ply);
                tt_store(board.zobrist, TB_TT_DEPTH, score_to_tt(tbScore, ply), TT_EXACT, 0);
                return tbScore;
            }
        }

        const int originalAlpha = alpha;

        MoveGen::MoveList moves;
        int bestScore;
        int standPat = NO_EVAL;

        if (inCheck)
        {
            // No stand-pat in check: every legal evasion must be searched.
            bestScore = -Eval::MATE_SCORE + ply;
            Attacks::generate_legal_fast(board, moves);

            if (moves.count == 0) return bestScore;
        }
        else
        {
            standPat = Eval::evaluate(board);
            bestScore = standPat;

            if (standPat >= beta) return standPat;
            if (standPat > alpha) alpha = standPat;

            Attacks::generate_captures(board, moves);
        }

        int scores[MAX_MOVES];
        score_moves(board, moves, scores, ttMove, 0, 0);

        Move bestMove = 0;

        for (int i = 0; i < moves.count; i++)
        {
            pick_move(moves, scores, i);
            const Move move = moves.moves[i];

            if (!inCheck)
            {
                const int captured = move_captured(move);
                if (captured == EMPTY) continue;

                // per-move delta pruning (not for promotions)
                if (!(move_flags(move) & MF_PROMO))
                {
                    const int gain = Eval::mgValue[piece_type(captured)];
                    if (standPat + gain + QS_DELTA_MARGIN <= alpha) continue;
                }
            }

            if (!board.make_move(move)) continue;

            const int score = -quiescence(board, -beta, -alpha);

            board.unmake_move();

            if (stopped()) return 0;

            if (score > bestScore)
            {
                bestScore = score;
                bestMove = move;

                if (score > alpha)
                {
                    alpha = score;
                    if (alpha >= beta) break;
                }
            }
        }

        TTFlag flag = TT_EXACT;
        if (bestScore >= beta) flag = TT_BETA;
        else if (bestScore <= originalAlpha) flag = TT_ALPHA;

        tt_store(board.zobrist, 0, score_to_tt(bestScore, ply), flag,
                 flag == TT_ALPHA ? 0 : bestMove);

        return bestScore;
    }

    //--------------------------------------------------
    // MAIN SEARCH NODE
    //--------------------------------------------------

    static int search_node(Board &board, int depth, int alpha, int beta, bool canNull)
    {
        // Leaf: hand over before doing any per-node work.
        if (depth <= 0) return quiescence(board, alpha, beta);

        nodes++;
        if ((nodes & 2047) == 0) check_time();

        if (stopped()) return 0;

        const int ply = board.ply;
        const int searchPly = ply - rootPly;
        const bool pvNode = (beta - alpha) > 1;

        if (ply >= Board::MAX_PLY - 2 || searchPly >= MAX_SEARCH_PLY)
        {
            return Eval::evaluate(board);
        }

        if (is_repetition(board)) return 0;

        const bool inCheck = Attacks::is_in_check(board);

        if (is_50_move_draw(board)) return fifty_move_score(board, inCheck);

        // mate distance pruning
        alpha = std::max(alpha, -Eval::MATE_SCORE + ply);
        beta = std::min(beta, Eval::MATE_SCORE - ply - 1);

        if (alpha >= beta) return alpha;

        // transposition table probe
        Move ttMove = 0;
        if (const TTEntry *tte = tt_probe(board.zobrist))
        {
            ttMove = tte->bestMove;

            if (!pvNode && tte->depth >= depth)
            {
                const int ttScore = score_from_tt(tte->score, ply);

                if (tte->flag == TT_EXACT) return ttScore;
                if (tte->flag == TT_ALPHA && ttScore <= alpha) return ttScore;
                if (tte->flag == TT_BETA && ttScore >= beta) return ttScore;
            }
        }

        // tablebase probe (result is cached in the TT)
        if (!inCheck && tablebase_possible(board))
        {
            int wdl = 0;
            if (Tablebase::probe_wdl(board, wdl))
            {
                const int tbScore = tablebase_score(wdl, ply);
                tt_store(board.zobrist, TB_TT_DEPTH, score_to_tt(tbScore, ply), TT_EXACT, 0);
                return tbScore;
            }
        }

        // static evaluation (never computed in check)
        int staticEval = NO_EVAL;
        bool improving = false;

        if (!inCheck)
        {
            staticEval = Eval::evaluate(board);
            evalStack[ply] = staticEval;
            improving = searchPly >= 2 &&
                        evalStack[ply - 2] != NO_EVAL &&
                        staticEval > evalStack[ply - 2];
        }
        else
        {
            evalStack[ply] = NO_EVAL;
        }

        // reverse futility pruning
        if (!pvNode && !inCheck && depth <= 6 &&
            std::abs(beta) < TB_BOUND &&
            staticEval - RFP_MARGIN * depth >= beta)
        {
            return staticEval - RFP_MARGIN * depth;
        }

        // null move pruning
        if (canNull && !pvNode && !inCheck && depth >= 3 &&
            staticEval >= beta &&
            std::abs(beta) < TB_BOUND &&
            has_non_pawn_material(board, board.stm))
        {
            const int R = 3 + depth / 4 + std::min((staticEval - beta) / 200, 3);

            board.make_null_move();

            const int score = -search_node(board, depth - 1 - R, -beta, -beta + 1, false);

            board.unmake_null_move();

            if (stopped()) return 0;

            if (score >= beta)
                return score >= TB_BOUND ? beta : score;
        }

        // internal iterative reduction: no hash move, so search shallower
        if (depth >= 4 && ttMove == 0) depth--;

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(board, moves);

        // checkmate / stalemate detection
        if (moves.count == 0) return inCheck ? -Eval::MATE_SCORE + ply : 0;

        const Move killer1 = killerMoves[ply][0];
        const Move killer2 = killerMoves[ply][1];

        int scores[MAX_MOVES];
        score_moves(board, moves, scores, ttMove, killer1, killer2);

        const Color us = board.stm;
        const int originalAlpha = alpha;

        int bestScore = -Eval::INF;
        Move bestMove = 0;

        Move quietsSearched[64];
        int quietCount = 0;
        int quietSeen = 0;

        for (int i = 0; i < moves.count; i++)
        {
            pick_move(moves, scores, i);
            const Move move = moves.moves[i];

            const bool isCapture = move_captured(move) != EMPTY;
            const bool isPromo = (move_flags(move) & MF_PROMO) != 0;
            const bool tactical = isCapture || isPromo;

            if (!tactical) ++quietSeen;

            if (!board.make_move(move)) continue;

            const bool givesCheck = Attacks::is_in_check(board);

            // late move pruning and futility pruning (quiet, non-checking
            // moves in non-PV nodes, never before the first move is searched)
            if (!tactical && !givesCheck && i > 0 && !pvNode && !inCheck && bestScore > -TB_BOUND)
            {
                bool prune = false;

                if (depth <= 6)
                {
                    const int base = 3 + depth * depth;
                    const int lmpLimit = improving ? base : base / 2;
                    if (quietSeen > lmpLimit) prune = true;
                }

                if (!prune && depth <= 3 && std::abs(alpha) < TB_BOUND &&
                    staticEval + FUTILITY_BASE + FUTILITY_PER_DEPTH * depth <= alpha)
                {
                    prune = true;
                }

                if (prune)
                {
                    board.unmake_move();
                    continue;
                }
            }

            // check extension, bounded by the distance from the root
            int extension = 0;
            if (givesCheck && searchPly < 2 * rootDepth) extension = 1;

            const int newDepth = depth - 1 + extension;

            int score;

            if (i == 0)
            {
                score = -search_node(board, newDepth, -beta, -alpha, true);
            }
            else
            {
                // late move reductions
                int reduction = 0;
                if (depth >= 3 && !tactical && !givesCheck && i >= (pvNode ? 4 : 3))
                {
                    reduction = lmrTable[std::min(depth, 63)][std::min(i, 63)];

                    if (pvNode) --reduction;
                    if (!improving) ++reduction;
                    if (move == killer1 || move == killer2) --reduction;

                    reduction -= historyTable[us][move_from(move)][move_to(move)] / 8192;

                    reduction = std::max(0, std::min(reduction, newDepth - 1));
                }

                // (possibly reduced) null-window search
                score = -search_node(board, newDepth - reduction, -alpha - 1, -alpha, true);

                // only a reduced search needs a full-depth null-window verify
                if (score > alpha && reduction > 0)
                    score = -search_node(board, newDepth, -alpha - 1, -alpha, true);

                // full window only matters in PV nodes
                if (score > alpha && score < beta)
                    score = -search_node(board, newDepth, -beta, -alpha, true);
            }

            board.unmake_move();

            if (stopped()) return 0;

            if (score > bestScore)
            {
                bestScore = score;
                bestMove = move;
            }

            if (score > alpha) alpha = score;

            // beta cutoff
            if (alpha >= beta)
            {
                if (!tactical)
                {
                    if (killerMoves[ply][0] != move)
                    {
                        killerMoves[ply][1] = killerMoves[ply][0];
                        killerMoves[ply][0] = move;
                    }

                    const int bonus = std::min(depth * depth, 1600);

                    update_history(us, move, bonus);

                    // quiet moves tried before the cutoff get a malus
                    for (int q = 0; q < quietCount; ++q)
                        update_history(us, quietsSearched[q], -bonus);
                }

                break;
            }

            if (!tactical && quietCount < 64)
                quietsSearched[quietCount++] = move;
        }

        TTFlag flag = TT_EXACT;
        if (bestScore <= originalAlpha) flag = TT_ALPHA;
        else if (bestScore >= beta) flag = TT_BETA;

        tt_store(board.zobrist, depth, score_to_tt(bestScore, ply), flag,
                 flag == TT_ALPHA ? 0 : bestMove);

        return bestScore;
    }

    int negamax(Board &board, int depth, int alpha, int beta)
    {
        return search_node(board, depth, alpha, beta, true);
    }

    //--------------------------------------------------
    // ROOT SEARCH
    //--------------------------------------------------

    static SearchResult search_root(Board &board, int depth, int alpha, int beta)
    {
        SearchResult result{};
        result.bestMove = 0;
        result.score = -Eval::INF;

        MoveGen::MoveList moves;
        Attacks::generate_legal_fast(board, moves);

        if (moves.count == 0) return result;

        // Previous iteration's best move first. The root is never stored in
        // the TT (negamax never searches it), so it has to be carried here.
        Move ttMove = rootBestMove;
        if (!ttMove)
        {
            if (const TTEntry *tte = tt_probe(board.zobrist)) ttMove = tte->bestMove;
        }

        int scores[MAX_MOVES];
        score_moves(board, moves, scores, ttMove,
                    killerMoves[board.ply][0], killerMoves[board.ply][1]);

        for (int i = 0; i < moves.count; i++)
        {
            pick_move(moves, scores, i);
            const Move move = moves.moves[i];

            if (!board.make_move(move)) continue;

            int score;

            if (i == 0)
            {
                score = -search_node(board, depth - 1, -beta, -alpha, true);
            }
            else
            {
                score = -search_node(board, depth - 1, -alpha - 1, -alpha, true);

                if (score > alpha && score < beta)
                {
                    score = -search_node(board, depth - 1, -beta, -alpha, true);
                }    
            }

            board.unmake_move();

            if (stopped()) return result;

            if (score > result.score)
            {
                result.score = score;
                result.bestMove = move;
            }

            if (score > alpha) alpha = score;

            if (alpha >= beta) break;
        }

        return result;
    }

    //--------------------------------------------------
    // MAIN SEARCH
    //--------------------------------------------------

    static bool contains_move(const MoveGen::MoveList &list, Move move)
    {
        for (int i = 0; i < list.count; ++i)
            if (list.moves[i] == move) return true;
        return false;
    }

    static SearchResult find_best_move(Board &board, int maxDepth)
    {
        SearchResult best{};
        best.bestMove = 0;
        best.score = -Eval::INF;
        best.depth = 0;

        init_search_tables();

        rootPly = board.ply;
        rootDepth = 0;
        rootBestMove = 0;
        if (rootPly < Board::MAX_PLY + 2) evalStack[rootPly] = NO_EVAL;

        refresh_clock_limit(board);
        set_search_time(allocate_position_time(board));
        reset_search_clock();

        std::memset(killerMoves, 0, sizeof(killerMoves));

        // age history instead of wiping it
        for (int c = 0; c < 2; ++c)
            for (int f = 0; f < 64; ++f)
                for (int t = 0; t < 64; ++t)
                    historyTable[c][f][t] /= 2;

        MoveGen::MoveList rootMoves;
        Attacks::generate_legal_fast(board, rootMoves);

        // no legal move: checkmate or stalemate
        if (rootMoves.count == 0)
        {
            best.score = Attacks::is_in_check(board) ? -Eval::MATE_SCORE + board.ply : 0;
            std::cout << "info depth 0 score " << score_string(best.score) << std::endl;
            return best;
        }

        Move tablebaseMove = 0;
        int tablebaseWdl = 0;
        const Tablebase::RootStatus tablebaseStatus =
            Tablebase::probe_root(board, tablebaseMove, tablebaseWdl);
        if (tablebaseStatus != Tablebase::RootStatus::Unavailable)
        {
            best.bestMove = tablebaseMove;
            best.score = tablebaseStatus == Tablebase::RootStatus::Checkmate
                ? -Eval::MATE_SCORE + board.ply
                : tablebase_score(tablebaseWdl, board.ply);
            std::cout << "info depth 0 score " << score_string(best.score) << std::endl;
            return best;
        }

        Move bookMove = 0;
        if (OpeningBook::probe(board, bookMove) && contains_move(rootMoves, bookMove))
        {
            best.bestMove = bookMove;
            best.score = Eval::evaluate(board);
            std::cout << "info depth 0 score cp " << best.score << std::endl;
            return best;
        }

        // Only one legal move on a running clock: play it immediately.
        if (rootMoves.count == 1 &&
            allocatedTimeMs.load(std::memory_order_relaxed) > 0 &&
            currentTC.movetime <= 0)
        {
            best.bestMove = rootMoves.moves[0];
            best.score = Attacks::is_in_check(board) ? 0 : Eval::evaluate(board);
            std::cout << "info depth 0 score cp " << best.score << std::endl;
            return best;
        }

        // iterative deepening
        std::int64_t lastIterationNs = 0;
        double smoothedGrowthFactor = 2.50;
        int stableIterations = 0;

        for (int depth = 1; depth <= maxDepth; depth++)
        {
            // Do not start an iteration that is unlikely to pay off in time.
            if (depth > 1 && should_stop_before_next_iteration(
                    lastIterationNs,
                    smoothedGrowthFactor))
            {
                break;
            }

            rootDepth = depth;

            iterationStartNs.store(current_time_ns(), std::memory_order_relaxed);

            // aspiration window setup
            int delta = 20;
            int alpha = -Eval::INF;
            int beta = Eval::INF;

            if (depth > 1)
            {
                alpha = std::max(best.score - delta, -Eval::INF);
                beta = std::min(best.score + delta, Eval::INF);
            }

            SearchResult current{};
            SearchResult fallback{};
            bool haveFallback = false;
            bool completed = false;
            bool usable = false;
            int aspirationResearches = 0;

            // aspiration window re-search
            while (true)
            {
                const int callAlpha = alpha;

                current = search_root(board, depth, alpha, beta);

                if (stopped())
                {
                    // A partial iteration is usable when it found a move that
                    // really beat the window, or when an earlier pass already
                    // failed high with a proven move.
                    if (current.bestMove != 0 && current.score > callAlpha)
                    {
                        usable = true;
                    }
                    else if (haveFallback)
                    {
                        current = fallback;
                        usable = true;
                    }
                    break;
                }

                if (current.score <= alpha)
                {
                    ++aspirationResearches;
                    alpha = std::max(alpha - delta, -Eval::INF);
                }
                else if (current.score >= beta)
                {
                    ++aspirationResearches;
                    beta = std::min(beta + delta, Eval::INF);

                    // search the proven move first in the re-search
                    fallback = current;
                    haveFallback = true;
                    rootBestMove = current.bestMove;
                }
                else
                {
                    completed = true;
                    usable = true;
                    break;
                }

                delta += delta / 2;

                if (delta > 600)
                {
                    alpha = -Eval::INF;
                    beta = Eval::INF;
                }
            }

            // Nothing trustworthy from this iteration: keep the previous one.
            if (!usable) break;

            if (!completed)
            {
                best = current;
                best.depth = depth;
                rootBestMove = best.bestMove;
                break;
            }

            const std::int64_t iterationEndNs = current_time_ns();
            const std::int64_t currentIterationNs = std::max<std::int64_t>(
                1, iterationEndNs - iterationStartNs.load(std::memory_order_relaxed));

            // Only trust ratios between iterations long enough to measure.
            if (lastIterationNs >= 2000000)
            {
                const double observedGrowth =
                    static_cast<double>(currentIterationNs) /
                    static_cast<double>(lastIterationNs);

                smoothedGrowthFactor = std::clamp(
                    smoothedGrowthFactor * 0.65 + observedGrowth * 0.35,
                    1.20,
                    3.50);
            }

            const int scoreSwing = depth > 1
                ? std::abs(current.score - best.score)
                : 0;
            const bool bestMoveChanged =
                depth > 1 && current.bestMove != best.bestMove;

            int instability = 0;
            if (scoreSwing >= 150) instability += 3;
            else if (scoreSwing >= 75) instability += 2;
            else if (scoreSwing >= 35) instability += 1;

            if (bestMoveChanged) instability += 2;

            if (aspirationResearches >= 2) instability += 2;
            else if (aspirationResearches == 1) instability += 1;

            if (instability == 0 && depth > 1) ++stableIterations;
            else stableIterations = 0;

            if (depth > 1) update_soft_time(instability, stableIterations);

            lastIterationNs = currentIterationNs;

            best = current;
            best.depth = depth;
            rootBestMove = best.bestMove;

            // UCI telemetry with a table-derived PV
            Move pv[MAX_PV];
            const int pvLen = extract_pv(board, best.bestMove, pv, std::min(depth, MAX_PV));
            std::string pvString;
            for (int k = 0; k < pvLen; ++k)
            {
                if (k) pvString += ' ';
                pvString += move_to_uci(pv[k]);
            }
            print_search_info(depth, best.score, pvString);

            // A proven mate on a timed search: no point in searching deeper.
            if (allocatedTimeMs.load(std::memory_order_relaxed) > 0 &&
                !pondering.load(std::memory_order_acquire))
            {
                const int mp = mate_plies(best.score);
                if (mp > 0 && depth >= mp + 2) break;
            }
        }

        // Stopped before depth 1 produced anything: never return a null move.
        if (best.bestMove == 0)
        {
            best.bestMove = rootMoves.moves[0];
            best.score = 0;
            best.depth = 0;
        }

        // Ponder move: second PV move, validated against the legal moves.
        Move pv[2];
        const int pvLen = extract_pv(board, best.bestMove, pv, 2);
        best.ponderMove = pvLen >= 2 ? pv[1] : 0;

        return best;
    }

    SearchResult find_best_move_uci(Board &board, int maxDepth)
    {
        SearchResult result = find_best_move(board, maxDepth);

        // UCI: while pondering or in "go infinite", "bestmove" must not be
        // printed until "stop" or "ponderhit" arrives.
        while (!stopped() && (pondering.load(std::memory_order_acquire) ||
                              is_infinite_search()))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return result;
    }

} // namespace Saherator::Search
