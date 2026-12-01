#include "search.h"
#include "opening_book.h"
#include "tablebase.h"
#include <chrono>
#include <atomic>
#include <iostream>
#include <cstring>
#include <array>
#include <algorithm>
#include <cstdint>

namespace Search
{
    constexpr int TB_WIN_SCORE = Eval::MATE_SCORE - 2000;

    static int tablebase_score(int wdl)
    {
        if (wdl > 0) return TB_WIN_SCORE;
        if (wdl < 0) return -TB_WIN_SCORE;
        return 0;
    }

    static U64 nodes = 0;

    static std::atomic<std::int64_t> searchStartNs = 0;
    static std::atomic<std::int64_t> iterationStartNs = 0;
    static std::atomic<int> allocatedTimeMs = 0;
    static std::atomic<int> softTimeMs = 0;
    static std::atomic<bool> stopSearch = false;
    static std::atomic<bool> pondering = false;
    static TimeMan::TimeControl currentTC;

    static std::array<TTEntry, TT_SIZE> transpositionTable;

    static Move killerMoves[Board::MAX_PLY][2];
    static int historyTable[64][64];

    static inline int tt_index(U64 key)
    {
        return key & (TT_SIZE - 1);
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

    void set_search_time(int ms)
    {
        allocatedTimeMs.store(ms, std::memory_order_relaxed);

        const int softPercentage = currentTC.movetime > 0 ? 95 : 82;
        const int softLimit = ms > 0
            ? std::max(1, static_cast<int>(
                static_cast<std::int64_t>(ms) * softPercentage / 100))
            : ms;

        softTimeMs.store(softLimit, std::memory_order_relaxed);
    }

    // Adjust the soft deadline from actual search instability. The hard
    // deadline is never extended by this function.
    static void update_soft_time(int instability, int stableIterations)
    {
        const int hardLimit = allocatedTimeMs.load(std::memory_order_relaxed);

        if (hardLimit <= 0) return;

        // A fixed movetime is an explicit budget, so use nearly all of it.
        // Adaptive instability cutoffs apply to clock-based controls only.
        if (currentTC.movetime > 0)
        {
            const int fixedSoftLimit = std::max(
                1,
                static_cast<int>(
                    static_cast<std::int64_t>(hardLimit) * 95 / 100));
            softTimeMs.store(fixedSoftLimit, std::memory_order_relaxed);
            return;
        }

        int softPercentage = 84;

        if (instability >= 5) softPercentage = 96;
        else if (instability >= 3) softPercentage = 93;
        else if (instability >= 1) softPercentage = 89;
        else if (stableIterations >= 3) softPercentage = 82;

        const int softLimit = std::max(
            1,
            static_cast<int>(
                static_cast<std::int64_t>(hardLimit) *
                softPercentage / 100));

        softTimeMs.store(softLimit, std::memory_order_relaxed);
    }

    // Root-only complexity adjustment. This runs once per search (and on
    // ponderhit), never inside the recursive search hot path.
    static int allocate_position_time(const Board &board)
    {
        const int baseTime = TimeMan::allocate_time(board, currentTC);

        if (baseTime <= 0 || currentTC.movetime > 0) return baseTime;

        MoveList rootMoves;
        generate_legal_fast(board, rootMoves);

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

    void set_time_control(const TimeMan::TimeControl &tc)
    {
        currentTC = tc;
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

    void recompute_time(const Board &board)
    {
        const int thinkTime = allocate_position_time(board);
        set_search_time(thinkTime);

        const std::int64_t now = current_time_ns();
        searchStartNs.store(now, std::memory_order_relaxed);
        iterationStartNs.store(now, std::memory_order_relaxed);
    }

    //--------------------------------------------------
    // TIME CHECK
    //--------------------------------------------------

    static inline void check_time()
    {
        if (stopSearch.load(std::memory_order_relaxed)) return;
        if (pondering.load(std::memory_order_acquire)) return;

        const int timeLimit = allocatedTimeMs.load(std::memory_order_relaxed);
        if (timeLimit <= 0) return;

        const std::int64_t start =
            searchStartNs.load(std::memory_order_relaxed);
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

        if (stopSearch.load(std::memory_order_relaxed)) return true;

        if (pondering.load(std::memory_order_acquire)) return false;

        const int hardLimitMs =
            allocatedTimeMs.load(std::memory_order_relaxed);
        const int softLimitMs =
            softTimeMs.load(std::memory_order_relaxed);

        // Unlimited search (infinite or depth-limited).
        if (hardLimitMs <= 0) return false;

        const std::int64_t elapsedNs = current_time_ns() - searchStartNs.load(std::memory_order_relaxed);

        const std::int64_t hardLimitNs = static_cast<std::int64_t>(hardLimitMs) * 1000000;
        const std::int64_t softLimitNs = static_cast<std::int64_t>(softLimitMs) * 1000000;

        // Soft cutoff: do not start another iteration.
        if (elapsedNs >= softLimitNs) return true;

        if (lastIterationNs <= 0) return false;

        // Growth is an EMA of observed iteration ratios, maintained by the
        // caller. Use a conservative margin because an incomplete iteration
        // cannot provide a valid move to the GUI.
        const double growthFactor = std::clamp(predictedGrowthFactor, 1.20, 3.50);

        const std::int64_t predictedNextNs = static_cast<std::int64_t>(lastIterationNs * growthFactor);

        const std::int64_t safetyMarginNs = std::max<std::int64_t>(15000000LL, predictedNextNs / 8);

        const std::int64_t remainingNs = hardLimitNs - elapsedNs;

        return predictedNextNs + safetyMarginNs >= remainingNs;
    }

    //--------------------------------------------------
    // POSITION UTILITIES
    //--------------------------------------------------

    static bool is_50_move_draw(const Board &board)
    {
        return board.halfmove >= 100;
    }

    static bool is_repetition(const Board &board)
    {
        int count = 1;
        int limit = board.ply - board.halfmove;

        for (int i = board.ply - 2; i >= limit; i -= 2)
        {
            if (board.undo_stack[i].zobrist == board.zobrist)
            {
                if (++count >= 3) return true;
            }
        }

        return false;
    }

    static inline bool has_non_pawn_material(const Board& board, Color side)
    {
        if (side == WHITE)
        {
            return
                board.pieces[W_N] |
                board.pieces[W_B] |
                board.pieces[W_R] |
                board.pieces[W_Q];
        }

        return
            board.pieces[B_N] |
            board.pieces[B_B] |
            board.pieces[B_R] |
            board.pieces[B_Q];
    }

    //--------------------------------------------------
    // MOVE ORDERING
    //--------------------------------------------------

    static inline int score_move(Move move, Move ttMove, Move killer1, Move killer2)
    {
        if (move == ttMove) return 1000000;

        int from = move_from(move);
        int to   = move_to(move);

        int captured = move_captured(move);

        if (captured != EMPTY)
        {
            // MVV-LVA
            return 900000 + captured * 10 - move_piece(move);
        }

        // killer moves

        if (move == killer1) return 800000;

        if (move == killer2) return 799000;

        // history heuristics
        
        return historyTable[from][to];
    }

    static void order_moves(Board &board, MoveList &moves, Move ttMove)
    {
        Move killer1 = killerMoves[board.ply][0];
        Move killer2 = killerMoves[board.ply][1];

        std::sort(moves.moves,
            moves.moves + moves.count,
            [&](Move a, Move b)
            {
                return score_move(a, ttMove, killer1, killer2) >
                        score_move(b, ttMove, killer1, killer2);
            });
    }

    //--------------------------------------------------
    // QUIESCENCE
    //--------------------------------------------------

    int quiescence(Board &board, int alpha, int beta)
    {
        nodes++;
        if ((nodes & 2047) == 0) check_time();

        if (stopSearch) return 0;

        if (is_repetition(board) || is_50_move_draw(board)) return 0;

        bool inCheck = false;
        const bool hasWdlTablebase =
            board.castling == 0 && board.halfmove == 0 &&
            bit_count(board.occ[BOTH]) <= static_cast<int>(Tablebase::largest());
        if (hasWdlTablebase)
        {
            inCheck = is_in_check(board);
            if (!inCheck)
            {
                int tablebaseWdl = 0;
                if (Tablebase::probe_wdl(board, tablebaseWdl)) return tablebase_score(tablebaseWdl);
            }
        }

        // transposition table probe
        TTEntry &entry = transpositionTable[tt_index(board.zobrist)];

        if (entry.key == board.zobrist && entry.depth >= 0)
        {
            int score = entry.score;

            // mate score normalization
            if (score > Eval::MATE_SCORE - 1000)
                score -= board.ply;

            if (score < -Eval::MATE_SCORE + 1000)
                score += board.ply;

            if (entry.flag == TT_EXACT)
                return score;

            if (entry.flag == TT_ALPHA && score <= alpha)
                return score;

            if (entry.flag == TT_BETA && score >= beta)
                return score;
        }

        int originalAlpha = alpha;

        int standPat = Eval::evaluate(board);

        // delta pruning - if adding a queen is not enough, stop searching
        constexpr int DELTA = Eval::mgValue[W_Q];

        if (standPat < alpha - DELTA) return alpha;

        if (standPat >= beta) return beta;

        if (standPat > alpha) alpha = standPat;

        // captures-only generation
        MoveList moves;
        generate_captures(board, moves);

        Move ttMove = (entry.key == board.zobrist) ? entry.bestMove : 0;

        order_moves(board, moves, ttMove);

        Move bestMove = 0;

        for (int i = 0; i < moves.count; i++)
        {
            Move move = moves.moves[i];

            if (move_captured(move) == EMPTY) continue;

            if (!board.make_move(move)) continue;

            int score = -quiescence(board, -beta, -alpha);

            board.unmake_move();

            if (stopSearch.load(std::memory_order_relaxed)) return 0;

            if (score > alpha)
            {
                alpha = score;
                bestMove = move;
            }

            if (alpha >= beta) break;
        }

        TTFlag flag = TT_EXACT;

        if (alpha <= originalAlpha) flag = TT_ALPHA;
        else if (alpha >= beta) flag = TT_BETA;

        // transposition table store
        if (0 >= entry.depth || entry.key != board.zobrist)
        {
            entry.key = board.zobrist;
            entry.depth = 0;

            int storeScore = alpha;
            if (storeScore > Eval::MATE_SCORE - 1000)
                storeScore += board.ply;
            if (storeScore < -Eval::MATE_SCORE + 1000)
                storeScore -= board.ply;
            entry.score = storeScore;

            entry.flag = flag;
            entry.bestMove = bestMove;
        }

        return alpha;
    }

    //--------------------------------------------------
    // NEGAMAX
    //--------------------------------------------------

    int negamax(Board &board, int depth, int alpha, int beta)
    {
        nodes++;
        if ((nodes & 2047) == 0) check_time();

        if (stopSearch) return 0;

        if (is_repetition(board) || is_50_move_draw(board)) return 0;

        bool inCheck = false;
        const bool hasWdlTablebase =
            board.castling == 0 && board.halfmove == 0 &&
            bit_count(board.occ[BOTH]) <= static_cast<int>(Tablebase::largest());
        if (hasWdlTablebase)
        {
            inCheck = is_in_check(board);
            if (!inCheck)
            {
                int tablebaseWdl = 0;
                if (Tablebase::probe_wdl(board, tablebaseWdl)) return tablebase_score(tablebaseWdl);
            }
        }

        // transposition table probe
        TTEntry &entry = transpositionTable[tt_index(board.zobrist)];

        if (entry.key == board.zobrist && entry.depth >= depth)
        {
            int score = entry.score;

            // mate score normalization

            if (score > Eval::MATE_SCORE - 1000)
                score -= board.ply;

            if (score < -Eval::MATE_SCORE + 1000)
                score += board.ply;

            if (entry.flag == TT_EXACT)
                return score;

            if (entry.flag == TT_ALPHA && score <= alpha)
                return score;

            if (entry.flag == TT_BETA && score >= beta)
                return score;
        }

        alpha = std::max(alpha, -Eval::MATE_SCORE + board.ply);
        beta  = std::min(beta, Eval::MATE_SCORE - board.ply - 1);

        if (alpha >= beta) return alpha;

        if (!hasWdlTablebase) inCheck = is_in_check(board);

        int staticEval = Eval::evaluate(board);

        // reverse futility pruning
        if (
            depth > 0 &&
            depth <= 6 &&
            !inCheck &&
            board.ply > 0 &&
            beta < Eval::MATE_SCORE - 1000
        )
        {
            int margin = 100 * depth;
            if (staticEval >= beta + margin) return beta;
        }

        // null move pruning
        if (
            depth >= 4 &&
            !inCheck &&
            staticEval >= beta &&
            board.ply > 0 &&
            has_non_pawn_material(board, board.stm)
        )
        {
            int R = 2 + depth / 6;

            board.make_null_move();

            int score = -negamax(
                board,
                depth - 1 - R,
                -beta,
                -beta + 1);

            board.unmake_null_move();

            if (stopSearch) return 0;

            if (score >= beta) return beta;
        }

        // quiescence

        if (depth == 0) return quiescence(board, alpha, beta);

        int originalAlpha = alpha;
        MoveList moves;
        generate_legal_fast(board, moves);

        // checkmate / stalemate detection

        if (moves.count == 0)
        {
            int kingSq = find_king_sq(board, board.stm);

            if (square_attacked(board, kingSq, opposite(board.stm)))
                return -Eval::MATE_SCORE + board.ply;

            return 0;
        }

        Move ttMove = (entry.key == board.zobrist) ? entry.bestMove : 0;

        // move ordering

        order_moves(board, moves, ttMove);

        int bestScore = -Eval::INF;
        Move bestMove = 0;

        for (int i = 0; i < moves.count; i++)
        {
            Move move = moves.moves[i];

            if (!board.make_move(move)) continue;

            bool tactical =
                move_captured(move) != EMPTY ||
                (move_flags(move) & MF_PROMO);
            inCheck = is_in_check(board);

            int extension = 0;
            // check extension
            if (inCheck) extension = 1;

            int reduction = 0;
            // late move reductions
            if (!inCheck &&
                !tactical &&
                depth >= 3 &&
                i >= 4)
            {
                reduction = 1;

                // slightly stronger reductions deeper
                if (depth >= 5 && i >= 8)
                    reduction = 2;
            }

            int score;
            // principal variation search - full search for first move
            if (i == 0)
            {
                score = -negamax(
                    board,
                    depth - 1 + extension,
                    -beta,
                    -alpha);

                if (stopSearch.load(std::memory_order_relaxed))
                {
                    board.unmake_move();
                    return 0;
                }
            }
            else
            {
                // reduced null-window search
                score = -negamax(
                    board,
                    depth - 1 + extension - reduction,
                    -alpha - 1,
                    -alpha);

                if (stopSearch.load(std::memory_order_relaxed))
                {
                    board.unmake_move();
                    return 0;
                }

                // if reduced search improves alpha,
                // re-search at normal depth
                if (score > alpha)
                {
                    score = -negamax(
                        board,
                        depth - 1 + extension,
                        -alpha - 1,
                        -alpha);

                    if (stopSearch.load(std::memory_order_relaxed))
                    {
                        board.unmake_move();
                        return 0;
                    }

                    // if still improving alpha,
                    // do full-window search
                    if (score > alpha && score < beta)
                    {
                        score = -negamax(
                            board,
                            depth - 1 + extension,
                            -beta,
                            -alpha);

                        if (stopSearch.load(std::memory_order_relaxed))
                        {
                            board.unmake_move();
                            return 0;
                        }
                    }
                }
            }
            board.unmake_move();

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
                // killer move + history heuristic updates
                {
                    if (killerMoves[board.ply][0] != move)
                    {
                        killerMoves[board.ply][1] = killerMoves[board.ply][0];
                        killerMoves[board.ply][0] = move;
                    }

                    int &h = historyTable[move_from(move)][move_to(move)];

                    // maximum score for history table entry
                    static constexpr int MAX_HISTORY = 16384;

                    int bonus = depth * depth;

                    h += bonus - h * std::abs(bonus) / MAX_HISTORY;
                }

                break;
            }
        }

        TTFlag flag = TT_EXACT;

        if (bestScore <= originalAlpha) flag = TT_ALPHA;
        else if (bestScore >= beta) flag = TT_BETA;

        // transposition table store
        if (entry.key != board.zobrist || depth >= entry.depth)
        {
            entry.key = board.zobrist;
            entry.depth = depth;

            int storeScore = bestScore;
            if (storeScore > Eval::MATE_SCORE - 1000)
                storeScore += board.ply;
            if (storeScore < -Eval::MATE_SCORE + 1000)
                storeScore -= board.ply;
            entry.score = storeScore;

            entry.flag = flag;
            entry.bestMove = bestMove;
        }

        return bestScore;
    }

    //--------------------------------------------------
    // ROOT SEARCH
    //--------------------------------------------------

    SearchResult search_root(Board &board, int depth, int alpha, int beta)
    {

        SearchResult result{};
        result.bestMove = 0;
        result.score = -Eval::INF;

        MoveList moves;
        generate_legal_fast(board, moves);

        TTEntry &entry = transpositionTable[tt_index(board.zobrist)];

        Move ttMove = (entry.key == board.zobrist) ? entry.bestMove : 0;

        // move ordering

        order_moves(board, moves, ttMove);

        for (int i = 0; i < moves.count; i++)
        {
            Move move = moves.moves[i];

            if (!board.make_move(move)) continue;

            int score = -negamax(board, depth - 1, -beta, -alpha);

            board.unmake_move();

            if (stopSearch.load(std::memory_order_relaxed)) return result;

            if (score > result.score)
            {
                result.score = score;
                result.bestMove = move;

                Board temp = board;

                if (temp.make_move(move))
                {
                    TTEntry &child = transpositionTable[tt_index(temp.zobrist)];

                    // get ponder move from transposition table
                    result.ponderMove = child.bestMove;

                    temp.unmake_move();
                }
            }

            if (score > alpha) alpha = score;
        }

        return result;
    }

    //--------------------------------------------------
    // MAIN SEARCH
    //--------------------------------------------------

    SearchResult find_best_move(Board &board, int maxDepth)
    {
        SearchResult best{};
        best.bestMove = 0;
        best.score = -Eval::INF;
        best.depth = 0;

        stopSearch.store(false, std::memory_order_relaxed);
        set_search_time(allocate_position_time(board));
        reset_search_clock();

        std::memset(killerMoves, 0, sizeof(killerMoves));
        std::memset(historyTable, 0, sizeof(historyTable));

        Move tablebaseMove = 0;
        int tablebaseWdl = 0;
        const Tablebase::RootStatus tablebaseStatus =
            Tablebase::probe_root(board, tablebaseMove, tablebaseWdl);
        if (tablebaseStatus != Tablebase::RootStatus::Unavailable)
        {
            best.bestMove = tablebaseMove;
            best.score = tablebaseStatus == Tablebase::RootStatus::Checkmate
                ? -Eval::MATE_SCORE + board.ply
                : tablebase_score(tablebaseWdl);
            std::cout << "info depth 0 score cp " << best.score << "\n";
            return best;
        }

        Move bookMove = 0;
        if (OpeningBook::probe(board, bookMove))
        {
            best.bestMove = bookMove;
            best.score = Eval::evaluate(board);
            std::cout
                << "info depth 0"
                << " score cp " << best.score
                << "\n";
            return best;
        }

        // iterative deepening
        std::int64_t lastIterationNs = 0;
        double smoothedGrowthFactor = 2.50;
        int stableIterations = 0;

        for (int depth = 1; depth <= maxDepth; depth++)
        {
            // Do not start an iteration that is unlikely to finish in time.
            if (depth > 1 && should_stop_before_next_iteration(
                    lastIterationNs,
                    smoothedGrowthFactor))
            {
                break;
            }

            iterationStartNs.store(
                current_time_ns(),
                std::memory_order_relaxed
            );

            // aspiration window setup
            int delta = 20;
            int alpha, beta;

            if (depth == 1)
            {
                alpha = -Eval::INF;
                beta = Eval::INF;
            }
            else
            {
                alpha = best.score - delta;
                beta = best.score + delta;
            }

            SearchResult current;
            int aspirationResearches = 0;

            // aspiration window re-search
            while (true)
            {
                current = search_root(board, depth, alpha, beta);

                if (stopSearch.load(std::memory_order_relaxed)) break;

                if (current.score <= alpha)
                {
                    ++aspirationResearches;
                    alpha -= delta;
                    beta += delta;
                }
                else if (current.score >= beta)
                {
                    ++aspirationResearches;
                    beta += delta;
                    alpha -= delta;
                }
                else
                {
                    break;
                }

                delta *= 2;
            }

            // Never accept a partially completed iteration.
            if (stopSearch.load(std::memory_order_relaxed)) break;

            const std::int64_t iterationEndNs = current_time_ns();
            const std::int64_t iterationStart = iterationStartNs.load(std::memory_order_relaxed);

            const std::int64_t currentIterationNs =
                std::max<std::int64_t>(
                    1000000LL,
                    iterationEndNs - iterationStart
                );

            if (lastIterationNs > 0)
            {
                const double observedGrowth =
                    static_cast<double>(currentIterationNs) /
                    static_cast<double>(lastIterationNs);

                // Smooth noisy depth-to-depth growth instead of trusting one
                // unusually cheap or expensive iteration.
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

            const std::int64_t elapsedMs = std::max<std::int64_t>(
                1,
                (current_time_ns() -
                 searchStartNs.load(std::memory_order_relaxed)) / 1000000);
            const U64 nps = nodes * 1000 / static_cast<U64>(elapsedMs);

            // UCI timing telemetry
            std::cout
                << "info depth " << depth
                << " score cp " << current.score
                << " time " << elapsedMs
                << " nodes " << nodes
                << " nps " << nps
                << "\n";
        }

        return best;
    }

}
