#include "search.h"
#include "search_pool.h"
#include "attacks.h"
#include "opening_book.h"
#include "tablebase.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Saherator::Search
{
    // =========================================
    // CONSTANTS
    // =========================================

    constexpr int TB_TT_DEPTH = 101;
    constexpr int NO_EVAL = std::numeric_limits<int>::max();
    constexpr int MAX_SEARCH_PLY = 200;

    // pruning / reduction constants

    constexpr int PROBCUT_MARGIN = 180;
    constexpr int PROBCUT_MIN_DEPTH = 5;
    constexpr int RFP_MARGIN = 100;
    constexpr int FUTILITY_BASE = 120;
    constexpr int FUTILITY_PER_DEPTH = 90;
    constexpr int SEE_PRUNE_MAX_DEPTH = 3;
    constexpr int SEE_MARGIN_PER_DEPTH = 100;
    constexpr int HISTORY_PRUNE_MARGIN = 4096;
    constexpr int SINGULAR_MIN_DEPTH = 8;
    constexpr int SINGULAR_MARGIN_PER_DEPTH = 2;
    constexpr int QS_DELTA_MARGIN = 200;

    // cap depth and move index independently of the search limits

    constexpr int LMR_DEPTH_COUNT = 64;
    constexpr int LMR_MOVE_COUNT = 64;
    constexpr int LMR_HISTORY_DIVISOR = 8192;
    constexpr double LMR_BASE = 0.75;
    constexpr double LMR_DIVISOR = 2.25;

    // =========================================
    // SCORE HELPERS
    // =========================================

    static int tablebase_score(int wdl, int ply)
    {
        if (wdl > 0) return Eval::TB_WIN_SCORE - ply;
        if (wdl < 0) return -Eval::TB_WIN_SCORE + ply;
        return 0;
    }

    // shared LMR table
    static const auto lmrTable = []
    {
        std::array<std::array<int, LMR_MOVE_COUNT>, LMR_DEPTH_COUNT> reductions{};
        for (int d = 1; d < LMR_DEPTH_COUNT; ++d)
            for (int m = 1; m < LMR_MOVE_COUNT; ++m)
                reductions[d][m] = static_cast<int>(
                    LMR_BASE + std::log(static_cast<double>(d)) *
                               std::log(static_cast<double>(m)) / LMR_DIVISOR);
        return reductions;
    }();

    void SearchWorker::new_game()
    {
        table.clear();
        state.clear_history();
    }

    // =========================================
    // POSITION UTILITIES
    // =========================================

    static bool insufficient_material(const Board &board)
    {
        const U64 pieces = board.occ[BOTH] ^ (board.pieces[W_K] | board.pieces[B_K]);
        if (pieces & (pieces - 1)) return false;

        // bare kings or a single bishop or knight on either side
        return !pieces || (pieces & (board.pieces[W_B] | board.pieces[B_B] |
                                    board.pieces[W_N] | board.pieces[B_N]));
    }

    static bool is_50_move_draw(const Board &board)
    {
        return board.halfmove >= FIFTY_MOVE_PLIES;
    }

    // checkmate takes precedence over the 50-move rule
    static int fifty_move_score(const Board &board, bool inCheck)
    {
        if (!inCheck) return 0;

        MoveGen::MoveList legal;
        Attacks::generate_legal_fast(board, legal);
        return legal.count == 0 ? -Eval::MATE_SCORE + board.ply : 0;
    }

    // at the recursion limit, resolve terminal positions without making another move
    static int limit_score(const Board &board, bool inCheck)
    {
        MoveGen::MoveList legal;
        Attacks::generate_legal_fast(board, legal);
        if (legal.count == 0) return inCheck ? -Eval::MATE_SCORE + board.ply : 0;
        return Eval::evaluate(board);
    }

    // one repetition within the search tree counts as a draw
    // positions before the root require threefold repetition
    bool SearchWorker::is_repetition(const Board &board) const
    {
        const int ply = board.ply;
        const int limit = std::max(0, ply - static_cast<int>(board.halfmove));
        int count = 1;

        for (int i = ply - 2; i >= limit; i -= 2)
        {
            // stop at the last null move
            if (board.undoStack[i].move == 0 || board.undoStack[i + 1].move == 0) break;

            if (board.undoStack[i].zobrist == board.zobrist)
            {
                if (i >= state.rootPly) return true;
                if (++count >= 3) return true;
            }
        }

        return false;
    }

    // Called only after a root candidate. Check actual legal replies, since
    // a repeated position may require a move that is no longer legal.
    bool SearchWorker::allows_repetition(Board &board) const
    {
        if (board.ply == Board::MAX_PLY)
        {
            // UCI reserves one slot for the root move. At the limit, discard
            // history outside the reversible window on a private copy.
            Board copy = board;
            const int first = board.ply - board.halfmove;
            std::copy_n(board.undoStack + first, board.halfmove, copy.undoStack);
            copy.ply = board.halfmove;
            return allows_repetition(copy);
        }

        MoveGen::MoveList replies;
        Attacks::generate_legal_fast(board, replies);
        for (int i = 0; i < replies.count; ++i)
        {
            const Move reply = replies.moves[i];
            if ((move_flags(reply) & (MF_CAPTURE | MF_PROMO | MF_CASTLE)) || move_piece(reply) % 6 == W_P)
                continue;
            board.make_move(reply);
            const bool repeats = is_repetition(board);
            board.unmake_move();
            if (repeats) return true;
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

    // early clocks share TT keys, but only a fresh clock allows a WDL score
    // keep ordinary entries for move ordering and cutoffs if the probe fails
    static inline int probe_position(TT::Table &table, U64 key, const Board &board,
                                     bool inCheck, TT::TTEntry &hit)
    {
        if (table.probe(key, hit) && hit.depth == TB_TT_DEPTH)
        {
            if (board.halfmove == 0) return TT::score_from_tt(hit.score, board.ply);
            hit = {};
        }

        if (inCheck || board.halfmove != 0 || board.castling != 0 ||
            bit_count(board.occ[BOTH]) > static_cast<int>(Tablebase::largest()))
            return NO_EVAL;

        int wdl = 0;
        if (!Tablebase::probe_wdl(board, wdl)) return NO_EVAL;

        const int score = tablebase_score(wdl, board.ply);
        table.store(key, TB_TT_DEPTH, TT::score_to_tt(score, board.ply), TT::TT_EXACT, 0);
        return score;
    }

    static inline bool tt_cutoff(const TT::TTEntry &hit, int score, int alpha, int beta)
    {
        return hit.flag == TT::TT_EXACT ||
               (hit.flag == TT::TT_ALPHA && score <= alpha) ||
               (hit.flag == TT::TT_BETA && score >= beta);
    }

    // plies from the root to mate, 0 if no forced mate
    int SearchWorker::mate_plies(int score) const
    {
        if (score >= Eval::MATE_BOUND)
            return std::max(1, Eval::MATE_SCORE - score - state.rootPly);
        if (score <= -Eval::MATE_BOUND)
            return std::max(1, score + Eval::MATE_SCORE - state.rootPly);
        return 0;
    }

    // follow legal TT moves from the first move to reconstruct the PV
    // undo all moves before returning
    int SearchWorker::extract_pv(Board &board, Move first, Move *pv, int maxLen, int depth) const
    {
        int count = 0;
        int made = 0;
        Move move = first;

        while (move != 0 && count < maxLen && board.ply < Board::MAX_PLY)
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

            board.make_move(move);
            ++made;

            if (insufficient_material(board) || is_repetition(board) || is_50_move_draw(board)) break;

            TT::TTEntry hit;
            move = table.probe(TT::key(board, std::max(0, depth - count)), hit) ? hit.bestMove : 0;
        }

        while (made-- > 0) board.unmake_move();

        return count;
    }

    // =========================================
    // QUIESCENCE
    // =========================================

    int SearchWorker::quiescence(Board &board, int alpha, int beta)
    {
        visit_node();

        if (control.stopped()) return 0;

        const int ply = board.ply;

        if (insufficient_material(board) || is_repetition(board)) return 0;

        const bool inCheck = Attacks::is_in_check(board);

        if (is_50_move_draw(board)) return fifty_move_score(board, inCheck);

        if (ply >= Board::MAX_PLY - 2 || ply - state.rootPly >= MAX_SEARCH_PLY)
            return limit_score(board, inCheck);

        const U64 ttKey = TT::key(board);
        TT::TTEntry hit;
        const int tbScore = probe_position(table, ttKey, board, inCheck, hit);
        if (tbScore != NO_EVAL) return tbScore;

        const Move ttMove = hit.bestMove;
        if (hit.depth >= 0)
        {
            const int score = TT::score_from_tt(hit.score, ply);
            if (tt_cutoff(hit, score, alpha, beta)) return score;
        }

        const int originalAlpha = alpha;

        MoveGen::MoveList moves;
        int bestScore;
        int standPat = NO_EVAL;

        // on the last ply before a draw, quiet moves can draw, mate or reset the clock
        const bool searchAll = inCheck || board.halfmove == FIFTY_MOVE_PLIES - 1;
        if (searchAll)
        {
            bestScore = -Eval::INF;
            Attacks::generate_legal_fast(board, moves);

            if (moves.count == 0) return inCheck ? -Eval::MATE_SCORE + ply : 0;
        }
        else
        {
            // check for stalemate before the stand-pat cutoff
            if (Attacks::is_stalemate(board)) return 0;

            standPat = Eval::evaluate(board) + state.correction.get(board);
            bestScore = standPat;

            if (standPat >= beta) return standPat;
            if (standPat > alpha) alpha = standPat;

            Attacks::generate_captures(board, moves, true);
        }

        Ordering::MovePicker<true> picker(board, moves, state.history, ttMove);

        Move bestMove = 0;

        for (int i = 0; i < moves.count; i++)
        {
            const Move move = picker.next();

            bool pruneUnlessCheck = false;
            if (!searchAll && move != ttMove && !(move_flags(move) & MF_PROMO))
            {
                const int gain = Eval::mgValue[Ordering::piece_type(move_captured(move))];
                pruneUnlessCheck = Ordering::losing_capture(picker.score()) ||
                                    standPat + gain + QS_DELTA_MARGIN <= alpha;
            }

            board.make_move(move);
            if (pruneUnlessCheck && !Attacks::is_in_check(board))
            {
                board.unmake_move();
                continue;
            }

            const int score = -quiescence(board, -beta, -alpha);

            board.unmake_move();

            if (control.stopped()) return 0;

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

        TT::TTFlag flag = TT::TT_EXACT;
        if (bestScore >= beta) flag = TT::TT_BETA;
        else if (bestScore <= originalAlpha) flag = TT::TT_ALPHA;

        table.store(ttKey, 0, TT::score_to_tt(bestScore, ply), flag,
                    flag == TT::TT_ALPHA ? 0 : bestMove);

        return bestScore;
    }

    // =========================================
    // MAIN SEARCH NODE
    // =========================================

    // verify a tactical fail-high at a raised beta before cutting the full search
    bool SearchWorker::probcut(Board &board, const MoveGen::MoveList &moves, int depth,
                               int threshold, int staticEval)
    {
        for (int i = 0; i < moves.count; ++i)
        {
            const Move move = moves.moves[i];
            if (!SEE::see_ge(board, move, threshold - staticEval)) continue;

            board.make_move(move);
            int score = -quiescence(board, -threshold, 1 - threshold);
            if (score >= threshold && !control.stopped())
                score = -search_node(board, depth - 4, -threshold, 1 - threshold, false);
            board.unmake_move();

            if (control.stopped()) return false;
            if (score < threshold) continue;

            // only the reduced search proved this lower bound
            table.store(TT::key(board), depth - 3, TT::score_to_tt(threshold, board.ply), TT::TT_BETA, move);
            return true;
        }
        return false;
    }

    // skip the verified hash move and search the alternatives at reduced depth
    bool SearchWorker::is_singular(Board &board, Move excluded, int depth, int threshold)
    {
        Ordering::StagedMoves alternatives;
        Ordering::MovePicker<> picker(board, alternatives, state.history, excluded,
                                      state.history.context(board));
        if (picker.next() != excluded) return false;

        while (const Move move = picker.next())
        {
            board.make_move(move);
            const int score = -search_node(board, depth - 1, -threshold, 1 - threshold, true);
            board.unmake_move();
            if (control.stopped() || score >= threshold) return false;
        }
        return true;
    }

    int SearchWorker::search_node(Board &board, int depth, int alpha, int beta, bool canNull)
    {
        // go straight to quiescence at the depth limit
        if (depth <= 0) return quiescence(board, alpha, beta);

        visit_node();

        if (control.stopped()) return 0;

        const int ply = board.ply;
        const int searchPly = ply - state.rootPly;
        const bool pvNode = (beta - alpha) > 1;

        if (insufficient_material(board) || is_repetition(board)) return 0;

        const bool inCheck = Attacks::is_in_check(board);

        if (is_50_move_draw(board)) return fifty_move_score(board, inCheck);

        if (ply >= Board::MAX_PLY - 2 || searchPly >= MAX_SEARCH_PLY)
            return limit_score(board, inCheck);

        // mate distance pruning
        alpha = std::max(alpha, -Eval::MATE_SCORE + ply);
        beta = std::min(beta, Eval::MATE_SCORE - ply - 1);

        if (alpha >= beta) return alpha;

        // use the same TT key for probe and store even if depth is reduced later
        const U64 ttKey = TT::key(board, depth);
        TT::TTEntry hit;
        const int tbScore = probe_position(table, ttKey, board, inCheck, hit);
        if (tbScore != NO_EVAL) return tbScore;

        const Move ttMove = hit.bestMove;
        if (!pvNode && hit.depth >= depth)
        {
            const int score = TT::score_from_tt(hit.score, ply);
            if (tt_cutoff(hit, score, alpha, beta)) return score;
        }

        // static evaluation (never computed in check)

        int rawEval = NO_EVAL;
        int staticEval = NO_EVAL;
        bool improving = false;

        if (!inCheck)
        {
            rawEval = Eval::evaluate(board);
            staticEval = rawEval + state.correction.get(board);
            state.evalStack[ply] = staticEval;
            improving = searchPly >= 2 &&
                        state.evalStack[ply - 2] != NO_EVAL &&
                        staticEval > state.evalStack[ply - 2];
        }
        else
        {
            state.evalStack[ply] = NO_EVAL;
        }

        // quiescence searches the last reversible ply, so include it in the horizon
        const bool nearDraw = board.halfmove + depth >= FIFTY_MOVE_PLIES - 1;
        const bool canPrune = !pvNode && !inCheck && !nearDraw;

        // reverse futility pruning
        if (canPrune && depth <= 6 &&
            std::abs(beta) < Eval::TB_BOUND &&
            staticEval - RFP_MARGIN * depth >= beta)
        {
            // pruning precedes move generation, so rule out stalemate first
            if (Attacks::is_stalemate(board)) return 0;
            return staticEval - RFP_MARGIN * depth;
        }

        // null move pruning
        if (canNull && canPrune && depth >= 3 &&
            staticEval >= beta &&
            std::abs(beta) < Eval::TB_BOUND &&
            has_non_pawn_material(board, board.stm))
        {
            const int R = 3 + depth / 4 + std::min((staticEval - beta) / 200, 3);

            board.make_null_move();

            const int score = -search_node(board, depth - 1 - R, -beta, -beta + 1, false);

            board.unmake_null_move();

            if (control.stopped()) return 0;

            if (score >= beta)
            {
                if (Attacks::is_stalemate(board)) return 0;
                return score >= Eval::TB_BOUND ? beta : score;
            }
        }

        Ordering::StagedMoves moves;
        const Move killer1 = state.history.killers[ply][0];
        const Move killer2 = state.history.killers[ply][1];

        const auto rows = state.history.context(board);
        Ordering::MovePicker<> picker(board, moves, state.history, ttMove, rows);

        // skip ProbCut when a sufficiently deep TT upper bound already rules it out
        const int threshold = beta + PROBCUT_MARGIN;
        if (canPrune && depth >= PROBCUT_MIN_DEPTH &&
            std::abs(beta) < Eval::TB_BOUND - PROBCUT_MARGIN &&
            !(hit.depth >= depth - 3 && hit.flag != TT::TT_BETA &&
              TT::score_from_tt(hit.score, ply) < threshold))
        {
            if (probcut(board, moves.tactical(board), depth, threshold, staticEval)) return beta;
            if (control.stopped()) return 0;
        }

        // internal iterative reduction
        if (!nearDraw && depth >= 6 && !inCheck && ttMove == 0) depth--;

        const Color us = board.stm;
        const int originalAlpha = alpha;

        int bestScore = -Eval::INF;
        Move bestMove = 0;

        Move quietsSearched[64];
        int quietCount = 0;
        int quietSeen = 0;
        Move capturesSearched[32];
        int captureCount = 0;

        // the null window keeps alpha fixed until a cutoff
        const bool pruneQuiets = canPrune && depth <= 6;
        const bool shallow = pruneQuiets && depth <= 3 && std::abs(alpha) < Eval::TB_BOUND;
        const bool futile = shallow && staticEval + FUTILITY_BASE + FUTILITY_PER_DEPTH * depth <= alpha;
        const int lmpLimit = (3 + depth * depth) / (improving ? 1 : 2);

        for (int i = 0; ; ++i)
        {
            // preserve the first move, checks, evasions and deferred captures
            if (pruneQuiets && bestScore > -Eval::TB_BOUND && (futile || quietSeen >= lmpLimit))
                picker.skip_nonchecking_quiets();

            const Move move = picker.next();
            if (!move)
            {
                if (i == 0) return inCheck ? -Eval::MATE_SCORE + ply : 0;
                break;
            }

            const bool isCapture = move_captured(move) != EMPTY;
            const bool isPromo = (move_flags(move) & MF_PROMO) != 0;
            const bool tactical = isCapture || isPromo;

            if (!tactical) ++quietSeen;

            // use a deep enough exact score or lower bound for singular verification
            // exclude mate and tablebase scores
            int extension = 0;
            if (i == 0 && move == ttMove && depth >= SINGULAR_MIN_DEPTH &&
                searchPly < 2 * state.rootDepth && hit.depth >= depth - 3 && hit.depth != TB_TT_DEPTH &&
                (hit.flag == TT::TT_BETA || hit.flag == TT::TT_EXACT))
            {
                const int ttScore = TT::score_from_tt(hit.score, ply);
                const int margin = SINGULAR_MARGIN_PER_DEPTH * depth;
                if (std::abs(ttScore) < Eval::TB_BOUND - margin &&
                    is_singular(board, move, depth / 2, ttScore - margin))
                    extension = 1;
                if (control.stopped()) return 0;
            }

            // quiet move scores already include continuation history

            const bool killer = move == killer1 || move == killer2;
            const int historyScore = killer ? state.history.score(us, move, rows) : picker.score();
            board.make_move(move);

            const bool givesCheck = Attacks::is_in_check(board);

            // reuse the SEE score from move ordering
            if (isCapture && !isPromo && depth <= SEE_PRUNE_MAX_DEPTH &&
                i > 0 && move != ttMove && canPrune && !givesCheck &&
                bestScore > -Eval::TB_BOUND && std::abs(alpha) < Eval::TB_BOUND &&
                Ordering::below_see(move, picker.score(), -SEE_MARGIN_PER_DEPTH * depth))
            {
                board.unmake_move();
                continue;
            }

            // history pruning still depends on the individual quiet move
            if (shallow && !tactical && !givesCheck && !killer && bestScore > -Eval::TB_BOUND &&
                historyScore < -HISTORY_PRUNE_MARGIN * depth)
            {
                board.unmake_move();
                continue;
            }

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
                if (!nearDraw && depth >= 3 && !tactical && !givesCheck && i >= (pvNode ? 4 : 3))
                {
                    const int depthIndex = std::min(depth, LMR_DEPTH_COUNT - 1);
                    const int moveIndex = std::min(i, LMR_MOVE_COUNT - 1);
                    reduction = lmrTable[depthIndex][moveIndex];

                    if (pvNode) --reduction;
                    if (!improving) ++reduction;
                    if (killer) --reduction;

                    reduction -= std::clamp(historyScore / LMR_HISTORY_DIVISOR, -2, 2);

                    reduction = std::max(0, std::min(reduction, newDepth - 1));
                }

                // null-window search at the adjusted depth
                score = -search_node(board, newDepth - reduction, -alpha - 1, -alpha, true);

                // repeat at full depth if the reduced search beats alpha
                if (score > alpha && reduction > 0)
                    score = -search_node(board, newDepth, -alpha - 1, -alpha, true);

                // full window only matters in PV nodes
                if (score > alpha && score < beta)
                    score = -search_node(board, newDepth, -beta, -alpha, true);
            }

            board.unmake_move();

            if (control.stopped()) return 0;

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
                    state.history.record_cutoff(us, ply, move, depth, quietsSearched, quietCount, rows);
                }
                else if (!isPromo)
                {
                    state.history.record_capture_cutoff(move, depth, capturesSearched, captureCount);
                }

                break;
            }

            if (!tactical && quietCount < 64) quietsSearched[quietCount++] = move;
            if (isCapture && !isPromo && captureCount < 32) capturesSearched[captureCount++] = move;
        }

        TT::TTFlag flag = TT::TT_EXACT;
        if (bestScore <= originalAlpha) flag = TT::TT_ALPHA;
        else if (bestScore >= beta) flag = TT::TT_BETA;

        // update pawn correction history only for quiet best moves
        // an upper bound must be below the corrected eval, a lower bound above it
        if (!nearDraw && !inCheck && bestMove && move_captured(bestMove) == EMPTY &&
            !(move_flags(bestMove) & MF_PROMO) && std::abs(bestScore) < Eval::TB_BOUND &&
            (flag != TT::TT_ALPHA || bestScore < staticEval) &&
            (flag != TT::TT_BETA || bestScore > staticEval))
        {
            state.correction.update(board, depth, bestScore - rawEval);
        }

        table.store(ttKey, depth, TT::score_to_tt(bestScore, ply), flag,
                    flag == TT::TT_ALPHA ? 0 : bestMove);

        return bestScore;
    }

    int SearchWorker::negamax(Board &board, int depth, int alpha, int beta)
    {
        return search_node(board, depth, alpha, beta, true);
    }

    // =========================================
    // ROOT SEARCH
    // =========================================

    SearchResult SearchWorker::search_root(Board &board, const MoveGen::MoveList &rootMoves,
                                           int depth, int alpha, int beta)
    {
        SearchResult result{};
        result.bestMove = 0;
        result.score = -Eval::INF;

        // copy the root moves before each pass since ordering swaps them in place
        MoveGen::MoveList moves;
        moves.count = rootMoves.count;

        // rotate the move list to break ties differently on helper threads
        const int offset = id == 0 ? 0 : id % moves.count;
        std::rotate_copy(rootMoves.moves, rootMoves.moves + offset,
                         rootMoves.moves + moves.count, moves.moves);

        // try the previous best move first; the root loop does not store it in the TT
        Move ttMove = state.rootBestMove;
        if (!ttMove)
        {
            TT::TTEntry hit;
            if (table.probe(TT::key(board, depth), hit)) ttMove = hit.bestMove;
        }

        const auto rows = state.history.context(board);
        Ordering::MovePicker<> picker(board, moves, state.history, ttMove, rows);

        for (int i = 0; i < moves.count; i++)
        {
            const Move move = picker.next();

            board.make_move(move);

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

            if (control.stopped()) return result;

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

    // =========================================
    // MAIN SEARCH
    // =========================================

    static bool contains_move(const MoveGen::MoveList &list, Move move)
    {
        for (int i = 0; i < list.count; ++i)
        {
            if (list.moves[i] == move) return true;
        }
        return false;
    }

    void SearchWorker::reset_root(const Board &board)
    {
        state.nodes = 0;
        state.rootPly = board.ply;
        state.rootDepth = 0;
        state.rootBestMove = 0;
        if (state.rootPly < Board::MAX_PLY + 2) state.evalStack[state.rootPly] = NO_EVAL;
    }

    SearchResult SearchWorker::find_best_move(Board &board, int maxDepth, HelperPool *pool)
    {
        SearchResult best{};
        best.bestMove = 0;
        best.score = -Eval::INF;
        best.depth = 0;

        reset_root(board);
        MoveGen::MoveList rootMoves;
        Attacks::generate_legal_fast(board, rootMoves);

        auto &timer = control.timer;
        timer.start(board, rootMoves);
        state.history.begin_search();

        // no legal move: checkmate or stalemate
        if (rootMoves.count == 0)
        {
            best.score = Attacks::is_in_check(board) ? -Eval::MATE_SCORE + board.ply : 0;
            report({0, best.score, state.rootPly});
            return best;
        }

        // UCI still expects a legal move in drawn positions
        if (insufficient_material(board) || is_50_move_draw(board) || is_repetition(board))
        {
            best.bestMove = rootMoves.moves[0];
            best.score = 0;
            report({0, best.score, state.rootPly});
            return best;
        }

        // A third occurrence needs at least eight reversible plies, including
        // the candidate and the opponent's reply. Neither external source sees history.
        using Tablebase::RootDraw;
        std::function<RootDraw(Move)> draws;
        if ((board.ply >= 6 && board.halfmove >= 6) || board.halfmove == FIFTY_MOVE_PLIES - 1)
        {
            draws = [&](Move move)
            {
                board.make_move(move);
                RootDraw result = RootDraw::None;
                if (is_repetition(board) ||
                    (is_50_move_draw(board) && fifty_move_score(board, Attacks::is_in_check(board)) == 0))
                    result = RootDraw::Immediate;
                else if (board.ply >= 7 && board.halfmove >= 7 && allows_repetition(board))
                    result = RootDraw::OpponentReply;
                board.unmake_move();
                return result;
            };
        }

        Move tablebaseMove = 0;
        int tablebaseWdl = 0;
        const Tablebase::RootStatus tablebaseStatus =
            Tablebase::probe_root(board, tablebaseMove, tablebaseWdl, draws);
        if (tablebaseStatus != Tablebase::RootStatus::Unavailable)
        {
            best.bestMove = tablebaseMove;
            best.score = tablebaseStatus == Tablebase::RootStatus::Checkmate
                ? -Eval::MATE_SCORE + board.ply
                : tablebase_score(tablebaseWdl, board.ply);
            report({0, best.score, state.rootPly});
            return best;
        }

        // Book and forced moves both bypass search. Score the resulting
        // position from the root side's perspective, including terminal results.
        const auto skipBookMove = [&](Move move) { return draws && draws(move) != RootDraw::None; };
        Move bookMove = 0;
        if (OpeningBook::probe(board, bookMove, skipBookMove) && contains_move(rootMoves, bookMove))
            best.bestMove = bookMove;
        else if (rootMoves.count == 1 && timer.clock_mode())
            best.bestMove = rootMoves.moves[0];

        if (best.bestMove)
        {
            board.make_move(best.bestMove);
            const bool inCheck = Attacks::is_in_check(board);
            if (insufficient_material(board) || is_repetition(board)) best.score = 0;
            else if (is_50_move_draw(board)) best.score = -fifty_move_score(board, inCheck);
            else best.score = -limit_score(board, inCheck);
            board.unmake_move();
            report({0, best.score, state.rootPly});
            return best;
        }

        if (pool && (pool->empty() || control.stopped())) pool = nullptr;
        table.new_search();
        if (pool) pool->start(board, rootMoves, maxDepth);
        best = search_iterations(board, rootMoves, maxDepth, pool);
        if (pool) pool->finish();

        // fall back to a legal move if stopped before depth 1
        if (best.bestMove == 0)
        {
            best.bestMove = rootMoves.moves[0];
            best.score = 0;
            best.depth = 0;
        }

        // use the second legal move in the PV as the ponder move

        Move pv[2];
        const int pvLen = extract_pv(board, best.bestMove, pv, 2, best.depth);
        best.ponderMove = pvLen >= 2 ? pv[1] : 0;

        return best;
    }

    SearchResult SearchWorker::search_iterations(Board &board, const MoveGen::MoveList &rootMoves,
                                                 int maxDepth, HelperPool *pool)
    {
        SearchResult best{};
        best.score = -Eval::INF;
        auto &timer = control.timer;

        // iterative deepening
        for (int depth = 1; depth <= maxDepth; depth++)
        {
            // stagger helper depths to reduce duplicate work
            // always search depth 1 and the final depth
            if (id != 0)
            {
                if (control.stopped()) break;
                const int period = 3 + id % 4;
                const int phase = ((id - 1) / 4) % period;
                if (depth > 1 && depth < maxDepth && depth % period == phase) continue;
            }
            else if (depth > 1)
            {
                control.check_time();
                if (control.stopped() ||
                    (!control.is_pondering() && timer.should_stop_before_next_iteration()))
                    break;
            }

            state.rootDepth = depth;
            if (id == 0) timer.begin_iteration();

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

                current = search_root(board, rootMoves, depth, alpha, beta);

                if (control.stopped())
                {
                    // keep a partial result if it raised alpha
                    // otherwise fall back to a previous fail-high from this iteration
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
                    state.rootBestMove = current.bestMove;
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

            // keep the last completed iteration if interrupted without a usable move
            if (!usable) break;

            if (!completed)
            {
                // A partial root search establishes only a lower bound. If the
                // move changed, publish it without walking the TT after stop.
                if (id == 0 && current.bestMove != best.bestMove)
                {
                    const U64 nodes = state.nodes + (pool ? pool->nodes() : 0);
                    SearchInfo info{depth, current.score, state.rootPly, nodes, timer.elapsed_ms()};
                    info.lowerBound = true;
                    info.pv[0] = current.bestMove;
                    info.pvLength = 1;
                    report(info);
                }
                best = current;
                best.depth = depth;
                state.rootBestMove = best.bestMove;
                break;
            }

            if (id == 0)
            {
                timer.update_after_iteration({
                    depth,
                    depth > 1 ? std::abs(current.score - best.score) : 0,
                    depth > 1 && current.bestMove != best.bestMove,
                    aspirationResearches
                });
            }

            best = current;
            best.depth = depth;
            state.rootBestMove = best.bestMove;

            if (id != 0) continue;

            const U64 nodes = state.nodes + (pool ? pool->nodes() : 0);
            SearchInfo info{depth, best.score, state.rootPly, nodes, timer.elapsed_ms()};
            info.pvLength = extract_pv(board, best.bestMove, info.pv, std::min(depth, MAX_PV), depth);
            report(info);

            // stop timed searches once the mate is confirmed
            if (timer.timed() && !control.is_pondering())
            {
                const int mp = mate_plies(best.score);
                if (mp > 0 && depth >= mp + 2) break;
            }
        }

        return best;
    }

} // namespace Saherator::Search
