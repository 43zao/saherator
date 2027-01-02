#include "attacks.h"
#include <cstdlib>
#include <initializer_list>

namespace Saherator::Attacks
{
    // =========================================
    // ATTACKS AND CHECK DETECTION
    // =========================================

    U64 betweenBB[64][64];
    U64 lineBB[64][64];

    static U64 slider_attackers(const Board &board, int king, Color side, U64 occ)
    {
        const int offset = side == WHITE ? W_P : B_P;
        const U64 queens = board.pieces[offset + W_Q];
        const U64 bishops = board.pieces[offset + W_B] | queens;
        const U64 rooks = board.pieces[offset + W_R] | queens;
        return (MoveGen::get_bishop_attacks(king, occ) & bishops) |
               (MoveGen::get_rook_attacks(king, occ) & rooks);
    }

    U64 attackers_to(const Board &board, int sq, U64 occ, Color side)
    {
        const int offset = side == WHITE ? W_P : B_P;
        return (MoveGen::get_pawn_attackers(side, sq) & board.pieces[offset + W_P]) |
               (MoveGen::get_knight_attacks(sq) & board.pieces[offset + W_N]) |
               (MoveGen::get_king_attacks(sq) & board.pieces[offset + W_K]) |
               slider_attackers(board, sq, side, occ);
    }

    bool gives_check(const Board &board, Move move)
    {
        const Color us = board.stm;
        const int king = MoveGen::find_king_sq(board, opposite(us));
        const int from = move_from(move);
        const int to = move_to(move);
        const int type = move_piece(move) % 6;
        const U64 target = 1ULL << to;

        if (type == W_P && (MoveGen::pawnAttacks[us][to] & (1ULL << king))) return true;
        if (type == W_N && (MoveGen::knightAttacks[to] & (1ULL << king))) return true;

        // a legal move can only uncover a bishop, rook or queen
        const int offset = us == WHITE ? W_P : B_P;
        const U64 queens = board.pieces[offset + W_Q];
        U64 bishops = board.pieces[offset + W_B] | queens;
        U64 rooks = board.pieces[offset + W_R] | queens;
        U64 vacated = 1ULL << from;
        U64 occupied = target;
        if (move_flags(move) & MF_EP) vacated |= 1ULL << (to ^ 8);
        if (move_flags(move) & MF_CASTLE)
        {
            vacated |= 1ULL << (to > from ? from + 3 : from - 4);
            const U64 rook = 1ULL << ((from + to) / 2);
            occupied |= rook;
            rooks |= rook;
        }

        // move_piece already holds the promoted piece
        if (type == W_B || type == W_Q) bishops |= target;
        if (type == W_R || type == W_Q) rooks |= target;
        const U64 occ = (board.occ[BOTH] & ~vacated) | occupied;
        return (MoveGen::get_bishop_attacks(king, occ) & bishops & ~vacated) ||
               (MoveGen::get_rook_attacks(king, occ) & rooks & ~vacated);
    }

    static inline U64 current_checkers(const Board &board)
    {
        if (board.checkers != Board::UNKNOWN_CHECKERS) return board.checkers;
        return attackers_to(board, MoveGen::find_king_sq(board, board.stm),
                            board.occ[BOTH], opposite(board.stm));
    }

    bool is_in_check(Board &board)
    {
        board.checkers = current_checkers(board);
        return board.checkers != 0;
    }

    bool is_in_check(const Board &board)
    {
        return current_checkers(board) != 0;
    }

    // =========================================
    // RAYS, PINS AND CHECK MASKS
    // =========================================

    void init_between_tables()
    {
        for (int a = 0; a < 64; ++a)
        {
            for (int b = 0; b < 64; ++b)
            {
                const int dr = b / 8 - a / 8;
                const int df = b % 8 - a % 8;
                if (a == b || (dr && df && std::abs(dr) != std::abs(df))) continue;

                // one step along the rank, file or diagonal from a to b
                const int step = 8 * ((dr > 0) - (dr < 0)) + (df > 0) - (df < 0);
                U64 between = 0;
                for (int sq = a + step; sq != b; sq += step)
                    set_bit(between, sq);

                betweenBB[a][b] = between;
                lineBB[a][b] = between | (1ULL << a) | (1ULL << b);
            }
        }
    }

    // exclude our king so it cannot hide a slider attack on its destination
    static U64 compute_danger(const Board &board, Color enemy, int ourKingSq)
    {
        const U64 occ = board.occ[BOTH] & ~(1ULL << ourKingSq);
        const int offset = enemy == WHITE ? W_P : B_P;
        U64 danger = MoveGen::pawn_attacks(board.pieces[offset + W_P], enemy);
        const U64 queens = board.pieces[offset + W_Q];
        U64 knights = board.pieces[offset + W_N];
        U64 bishops = board.pieces[offset + W_B] | queens;
        U64 rooks = board.pieces[offset + W_R] | queens;

        while (knights) danger |= MoveGen::knightAttacks[pop_lsb(knights)];
        while (bishops) danger |= MoveGen::get_bishop_attacks(pop_lsb(bishops), occ);
        while (rooks) danger |= MoveGen::get_rook_attacks(pop_lsb(rooks), occ);

        return danger | MoveGen::kingAttacks[MoveGen::find_king_sq(board, enemy)];
    }

    // computes pinned pieces and rays for GenState
    static void compute_pins(const Board &board, GenState &st)
    {
        st.pinned = 0ULL;

        // look through our own pieces up to the first enemy on each ray
        U64 pinners = slider_attackers(board, st.kingSq, st.them, st.themOcc);

        while (pinners)
        {
            const int sq = pop_lsb(pinners);
            const U64 blockers = betweenBB[st.kingSq][sq] & st.usOcc;
            if (bit_count(blockers) != 1) continue;

            // only pinned pieces read their pin ray
            st.pinned |= blockers;
            st.pinRay[bit_scan_forward(blockers)] = lineBB[st.kingSq][sq];
        }
    }

    // computes the mask for interrupting a check
    static void compute_check_mask(GenState &st)
    {
        const int count = bit_count(st.checkers);

        if (count == 0)
        {
            st.checkMask = ~0ULL;
            return;
        }

        if (count >= 2)
        {
            st.checkMask = 0ULL;
            return;
        }

        // betweenBB is empty for knight checks and adjacent checkers
        const int checker = bit_scan_forward(st.checkers);
        st.checkMask = betweenBB[st.kingSq][checker] | st.checkers;
    }

    // checks and pins are shared by both generation stages
    static void compute_state(const Board &board, GenState &st)
    {
        st.us = board.stm;
        st.them = opposite(st.us);

        st.occ = board.occ[BOTH];

        st.usOcc = board.occ[st.us];
        st.themOcc = board.occ[st.them];

        st.kingSq = MoveGen::find_king_sq(board, st.us);

        st.checkers = current_checkers(board);
        st.danger = 0;

        compute_pins(board, st);
        compute_check_mask(st);
    }

    // =========================================
    // MOVE LEGALITY AND KING MOVES
    // =========================================

    // used for non-king pieces - checks legality using check / pin masks
    static inline bool move_allowed(const GenState &st, int from, int to)
    {
        U64 toBB = (1ULL << to);

        if (!(toBB & st.checkMask))
            return false;

        if (st.pinned & (1ULL << from))
        {
            if (!(toBB & st.pinRay[from]))
                return false;
        }

        return true;
    }

    static void generate_king_moves(const Board &board, const GenState &st, U64 targets, MoveGen::MoveList &list)
    {
        int sq = st.kingSq;

        U64 moves = MoveGen::kingAttacks[sq] & targets & ~st.danger;

        while (moves)
        {
            int to = pop_lsb(moves);

            int captured = board.piece_at[to];

            list.add(encode_move(sq, to, st.us == WHITE ? W_K : B_K, captured,
                                 captured != EMPTY ? MF_CAPTURE : 0));
        }

        // castling
        if (st.checkers) return;

        if (st.us == WHITE)
        {
            // kingside
            if ((board.castling & CASTLE_WK) &&
                !(st.occ & ((1ULL << 5) | (1ULL << 6))) &&
                !(st.danger & ((1ULL << 5) | (1ULL << 6))))
            {
                list.add(encode_move(4, 6, W_K, EMPTY, MF_CASTLE));
            }

            // queenside
            if ((board.castling & CASTLE_WQ) &&
                !(st.occ & ((1ULL << 1) |
                            (1ULL << 2) |
                            (1ULL << 3))) &&
                !(st.danger & ((1ULL << 2) |
                               (1ULL << 3))))
            {
                list.add(encode_move(4, 2, W_K, EMPTY, MF_CASTLE));
            }
        }
        else
        {
            // kingside
            if ((board.castling & CASTLE_BK) &&
                !(st.occ & ((1ULL << 61) | (1ULL << 62))) &&
                !(st.danger & ((1ULL << 61) | (1ULL << 62))))
            {
                list.add(encode_move(60, 62, B_K, EMPTY, MF_CASTLE));
            }

            // queenside
            if ((board.castling & CASTLE_BQ) &&
                !(st.occ & ((1ULL << 57) |
                            (1ULL << 58) |
                            (1ULL << 59))) &&
                !(st.danger & ((1ULL << 58) |
                               (1ULL << 59))))
            {
                list.add(encode_move(60, 58, B_K, EMPTY, MF_CASTLE));
            }
        }
    }

    bool ep_legal(const Board &board, int from, int kingSq)
    {
        const int to = board.ep;
        if (to < 0 || to / 8 != (board.stm == WHITE ? 5 : 2)) return false;

        const int captured = to + (board.stm == WHITE ? -8 : 8);
        if (board.piece_at[to] != EMPTY ||
            board.piece_at[captured] != (board.stm == WHITE ? B_P : W_P))
            return false;

        const U64 victim = 1ULL << captured;
        const U64 occ = (board.occ[BOTH] & ~(1ULL << from) & ~victim) | (1ULL << to);

        // only occupancy is updated when simulating en passant,
        // so exclude the captured pawn from potential king attackers
        return (attackers_to(board, kingSq, occ, opposite(board.stm)) & ~victim) == 0;
    }

    static bool legal_castle(const Board &board, Move move)
    {
        GenState st;
        compute_state(board, st);
        st.danger = compute_danger(board, st.them, st.kingSq);
        MoveGen::MoveList kings;
        generate_king_moves(board, st, 0, kings);
        for (int i = 0; i < kings.count; ++i)
            if (kings.moves[i] == move) return true;
        return false;
    }

    bool is_legal(const Board &board, Move move)
    {
        const int from = move_from(move);
        const int to = move_to(move);
        const int piece = board.piece_at[from];
        const int captured = board.piece_at[to];
        const Color us = board.stm;
        const Color them = opposite(us);
        const U64 target = 1ULL << to;
        const U64 occ = board.occ[BOTH];

        if (!(board.occ[us] & (1ULL << from)) || (board.occ[us] & target)) return false;
        if (captured == (them == WHITE ? W_K : B_K)) return false;

        const int king = MoveGen::find_king_sq(board, us);
        int flags = captured == EMPTY ? 0 : MF_CAPTURE;
        int placed = piece;
        switch (piece)
        {
        case W_P:
        case B_P:
        {
            const int step = us == WHITE ? 8 : -8;
            if (MoveGen::pawnAttacks[us][from] & target)
            {
                if (to == board.ep)
                    return move == encode_move(from, to, piece, us == WHITE ? B_P : W_P, MF_EP | MF_CAPTURE) &&
                           ep_legal(board, from, king);
                if (captured == EMPTY) return false;
            }
            else
            {
                if (captured != EMPTY) return false;
                if (to == from + 2 * step && from / 8 == (us == WHITE ? 1 : 6) &&
                    board.piece_at[from + step] == EMPTY)
                    flags |= MF_PAWN2;
                else if (to != from + step) return false;
            }
            if (target & (RANK_1 | RANK_8))
            {
                placed = move_piece(move);
                if (placed < (us == WHITE ? W_N : B_N) || placed > (us == WHITE ? W_Q : B_Q))
                    return false;
                flags |= MF_PROMO;
            }
            break;
        }
        case W_N:
        case B_N:
            if (!(MoveGen::knightAttacks[from] & target)) return false;
            break;
        case W_B:
        case B_B:
            if (!(MoveGen::get_bishop_attacks(from, occ) & target)) return false;
            break;
        case W_R:
        case B_R:
            if (!(MoveGen::get_rook_attacks(from, occ) & target)) return false;
            break;
        case W_Q:
        case B_Q:
            if (!((MoveGen::get_bishop_attacks(from, occ) | MoveGen::get_rook_attacks(from, occ)) & target))
                return false;
            break;
        case W_K:
        case B_K:
            if (move_flags(move) & MF_CASTLE) return legal_castle(board, move);
            if (!(MoveGen::kingAttacks[from] & target)) return false;
            break;
        default:
            return false;
        }

        // the squares may be legal even if the stored flags or captured piece are wrong
        if (move != encode_move(from, to, placed, captured, flags)) return false;

        // the captured piece still appears in the original piece bitboards
        const U64 after = (occ & ~(1ULL << from)) | target;
        return !(attackers_to(board, from == king ? to : king, after, them) & ~target);
    }

    // =========================================
    // DIRECT AND DISCOVERED CHECKS
    // =========================================

    // squares from which each piece gives direct check
    // for discovered checks, keep track of the slider and its only blocker
    struct CheckInfo
    {
        int king;
        U64 direct[6];
        U64 blockers = 0;
        U64 sliders = 0;

        explicit CheckInfo(const Board &board)
        {
            const Color us = board.stm;
            const Color them = opposite(us);
            king = MoveGen::find_king_sq(board, them);
            const U64 occ = board.occ[BOTH];
            direct[W_P] = MoveGen::pawnAttacks[them][king];
            direct[W_N] = MoveGen::knightAttacks[king];
            direct[W_B] = MoveGen::get_bishop_attacks(king, occ);
            direct[W_R] = MoveGen::get_rook_attacks(king, occ);
            direct[W_Q] = direct[W_B] | direct[W_R];
            direct[W_K] = 0;

            U64 candidates = slider_attackers(board, king, us, board.occ[them]);
            while (candidates)
            {
                const int sq = pop_lsb(candidates);
                const U64 between = betweenBB[king][sq] & occ;
                if (bit_count(between) != 1) continue;

                blockers |= between;
                sliders |= 1ULL << sq;
            }
        }

        U64 targets(int piece, int from) const
        {
            U64 result = direct[piece % 6];
            if (blockers & (1ULL << from))
            {
                U64 remaining = sliders;
                while (remaining)
                {
                    const U64 ray = betweenBB[king][pop_lsb(remaining)];
                    // any move off this ray uncovers the slider
                    if (ray & (1ULL << from)) return result | ~ray;
                }
            }
            return result;
        }

        bool gives_check(const Board &board, Move move) const
        {
            const int from = move_from(move);
            const int to = move_to(move);
            if (!(move_flags(move) & (MF_CASTLE | MF_EP | MF_PROMO)))
                return targets(move_piece(move), from) & (1ULL << to);

            return Attacks::gives_check(board, move);
        }
    };

    int count_checks(const Board &board, const MoveGen::MoveList &moves)
    {
        const CheckInfo checks(board);
        int count = 0;
        for (int i = 0; i < moves.count; ++i)
            count += checks.gives_check(board, moves.moves[i]);
        return count;
    }

    // =========================================
    // PROMOTIONS AND EN PASSANT
    // =========================================

    static inline void add_promotions(MoveGen::MoveList &list, Color side, int from, int to, int captured)
    {
        const int offset = side == WHITE ? W_P : B_P;
        const U32 flags = captured == EMPTY ? MF_PROMO : MF_PROMO | MF_CAPTURE;
        for (int type : {W_Q, W_R, W_B, W_N})
            list.add(encode_move(from, to, offset + type, captured, flags));
    }

    static inline void add_en_passant(const Board &board, const GenState &st, MoveGen::MoveList &list,
                                      int from, int pawn)
    {
        if (board.ep == -1 || !(MoveGen::pawnAttacks[st.us][from] & (1ULL << board.ep))) return;
        if (!ep_legal(board, from, st.kingSq)) return;

        const int captured = st.us == WHITE ? B_P : W_P;
        list.add(encode_move(from, board.ep, pawn, captured, MF_EP | MF_CAPTURE));
    }

    // =========================================
    // FULL AND QUIET MOVE GENERATION
    // =========================================

    // full move list, remaining quiets or only quiet checks after the tactical stage
    template<bool QuietOnly, bool ChecksOnly = false>
    static void generate_moves(const Board &board, const GenState &st, MoveGen::MoveList &list,
                               const CheckInfo *checks = nullptr)
    {
        const U64 targets = QuietOnly ? ~st.occ : ~st.usOcc;

        // king moves are always generated separately
        if constexpr (ChecksOnly)
        {
            const int start = list.count;
            generate_king_moves(board, st, targets & checks->targets(W_K, st.kingSq), list);
            int kept = start;
            for (int i = start; i < list.count; ++i)
                if (checks->gives_check(board, list.moves[i])) list.moves[kept++] = list.moves[i];
            list.count = kept;
        }
        else generate_king_moves(board, st, targets, list);

        // double check => only king moves legal
        if (bit_count(st.checkers) >= 2) return;

        const int pawn = st.us == WHITE ? W_P : B_P;
        const int knight = st.us == WHITE ? W_N : B_N;
        const int bishop = st.us == WHITE ? W_B : B_B;
        const int rook = st.us == WHITE ? W_R : B_R;
        const int queen = st.us == WHITE ? W_Q : B_Q;

        // =========================================
        // PAWNS
        // =========================================

        U64 pawns = board.pieces[pawn];
        if constexpr (QuietOnly) pawns &= ~(st.us == WHITE ? RANK_7 : RANK_2);

        while (pawns)
        {
            int from = pop_lsb(pawns);

            U64 pushes = ~0ULL;
            if constexpr (ChecksOnly) pushes = checks->targets(pawn, from);

            int forward = st.us == WHITE ? 8 : -8;
            int startRank = st.us == WHITE ? 1 : 6;
            int promoRank = st.us == WHITE ? 7 : 0;

            // single push
            int to = from + forward;

            if (to >= 0 &&
                to < 64 &&
                board.piece_at[to] == EMPTY)
            {
                if ((pushes & (1ULL << to)) && move_allowed(st, from, to))
                {
                    if (to / 8 == promoRank)
                        add_promotions(list, st.us, from, to, EMPTY);
                    else
                        list.add(encode_move(from, to, pawn, EMPTY, 0));
                }
            }

            // a double push can block a check even if the single push cannot
            if ((from / 8) == startRank)
            {
                int doublePush = to + forward;

                if (doublePush >= 0 &&
                    doublePush < 64 &&
                    board.piece_at[to] == EMPTY &&
                    board.piece_at[doublePush] == EMPTY)
                {
                    if ((pushes & (1ULL << doublePush)) && move_allowed(st, from, doublePush))
                    {
                        list.add(encode_move(from, doublePush, pawn, EMPTY, MF_PAWN2));
                    }
                }
            }

            if constexpr (QuietOnly) continue;

            // captures
            U64 captures = MoveGen::pawnAttacks[st.us][from] & st.themOcc;

            while (captures)
            {
                to = pop_lsb(captures);

                if (!move_allowed(st, from, to)) continue;

                int captured = board.piece_at[to];

                if (to / 8 == promoRank)
                    add_promotions(list, st.us, from, to, captured);
                else
                    list.add(encode_move(from, to, pawn, captured, MF_CAPTURE));
            }

            add_en_passant(board, st, list, from, pawn);
        }

        // =========================================
        // KNIGHTS
        // =========================================

        U64 knights = board.pieces[knight];

        while (knights)
        {
            int from = pop_lsb(knights);
            U64 destinations = targets;
            if constexpr (ChecksOnly) destinations &= checks->targets(knight, from);

            // pinned knight cannot move
            if (st.pinned & (1ULL << from)) continue;

            U64 moves = MoveGen::knightAttacks[from] & destinations & st.checkMask;

            while (moves)
            {
                int to = pop_lsb(moves);

                int captured = board.piece_at[to];

                list.add(encode_move(from, to, knight, captured, captured != EMPTY ? MF_CAPTURE : 0));
            }
        }

        // =========================================
        // BISHOPS
        // =========================================

        U64 bishops = board.pieces[bishop];

        while (bishops)
        {
            int from = pop_lsb(bishops);
            U64 destinations = targets;
            if constexpr (ChecksOnly) destinations &= checks->targets(bishop, from);

            U64 moves = MoveGen::get_bishop_attacks(from, st.occ) & destinations & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                int captured = board.piece_at[to];

                list.add(encode_move(from, to, bishop, captured, captured != EMPTY ? MF_CAPTURE : 0));
            }
        }

        // =========================================
        // ROOKS
        // =========================================

        U64 rooks = board.pieces[rook];

        while (rooks)
        {
            int from = pop_lsb(rooks);
            U64 destinations = targets;
            if constexpr (ChecksOnly) destinations &= checks->targets(rook, from);

            U64 moves = MoveGen::get_rook_attacks(from, st.occ) & destinations & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                int captured = board.piece_at[to];

                list.add(encode_move(from, to, rook, captured, captured != EMPTY ? MF_CAPTURE : 0));
            }
        }

        // =========================================
        // QUEENS
        // =========================================

        U64 queens = board.pieces[queen];

        while (queens)
        {
            int from = pop_lsb(queens);
            U64 destinations = targets;
            if constexpr (ChecksOnly) destinations &= checks->targets(queen, from);

            U64 moves =
                (MoveGen::get_bishop_attacks(from, st.occ) |
                 MoveGen::get_rook_attacks(from, st.occ)) &
                destinations & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                int captured = board.piece_at[to];

                list.add(encode_move(from, to, queen, captured, captured != EMPTY ? MF_CAPTURE : 0));
            }
        }
    }

    // =========================================
    // LEGAL MOVE LISTS AND STALEMATE
    // =========================================

    void generate_legal_fast(const Board &board, MoveGen::MoveList &list)
    {
        GenState st;
        compute_state(board, st);
        st.danger = compute_danger(board, st.them, st.kingSq);
        list.clear();
        generate_moves<false>(board, st, list);
    }

    void append_quiets(const Board &board, GenState &st, MoveGen::MoveList &list)
    {
        st.danger = compute_danger(board, st.them, st.kingSq);
        generate_moves<true>(board, st, list);
    }

    void append_quiet_checks(const Board &board, GenState &st, MoveGen::MoveList &list)
    {
        const CheckInfo checks(board);
        const int rights = st.us == WHITE ? CASTLE_WK | CASTLE_WQ : CASTLE_BK | CASTLE_BQ;
        if ((board.castling & rights) || (checks.blockers & (1ULL << st.kingSq)))
            st.danger = compute_danger(board, st.them, st.kingSq);
        generate_moves<true, true>(board, st, list, &checks);
    }

    int retain_quiet_checks(const Board &board, Move *moves, int count)
    {
        const CheckInfo checks(board);
        int kept = 0;
        for (int i = 0; i < count; ++i)
            if (checks.gives_check(board, moves[i])) moves[kept++] = moves[i];
        return kept;
    }

    bool is_stalemate(const Board &board)
    {
        const Color us = board.stm;
        const int king = MoveGen::find_king_sq(board, us);
        const U64 occ = board.occ[BOTH];
        const U64 pawns = board.pieces[us == WHITE ? W_P : B_P];
        const U64 pushes = pawns & (us == WHITE ? ~(occ >> 8) : ~(occ << 8));

        // outside check, a pawn off every king ray cannot be pinned
        if (pushes & ~(MoveGen::get_rook_attacks(king, 0) |
                       MoveGen::get_bishop_attacks(king, 0)))
            return false;

        // test king escapes before paying for full generation in blocked positions

        U64 targets = MoveGen::kingAttacks[king] & ~board.occ[us];
        const U64 withoutKing = occ & ~(1ULL << king);
        while (targets)
            if (!attackers_to(board, pop_lsb(targets), withoutKing, opposite(us)))
                return false;

        MoveGen::MoveList legal;
        generate_legal_fast(board, legal);
        return legal.count == 0;
    }

    // =========================================
    // CAPTURES AND TACTICAL MOVE GENERATION
    // =========================================

    // keep the check and pin masks for the quiet stage
    static void generate_captures(const Board &board, GenState &st, MoveGen::MoveList &list,
                                  bool includeQuietPromotions)
    {
        list.clear();
        compute_state(board, st);

        // =========================================
        // KING CAPTURES
        // =========================================

        {
            int from = st.kingSq;

            // defer the full danger map until quiet king moves and castling are needed
            U64 moves = MoveGen::kingAttacks[from] & st.themOcc;
            const U64 withoutKing = st.occ & ~(1ULL << from);

            while (moves)
            {
                int to = pop_lsb(moves);
                if (attackers_to(board, to, withoutKing, st.them)) continue;

                list.add(encode_move(from, to, st.us == WHITE ? W_K : B_K, board.piece_at[to], MF_CAPTURE));
            }
        }

        // double check => only king moves legal
        if (bit_count(st.checkers) >= 2) return;

        const int pawn = st.us == WHITE ? W_P : B_P;
        const int knight = st.us == WHITE ? W_N : B_N;
        const int bishop = st.us == WHITE ? W_B : B_B;
        const int rook = st.us == WHITE ? W_R : B_R;
        const int queen = st.us == WHITE ? W_Q : B_Q;

        // =========================================
        // PAWNS
        // =========================================

        U64 pawns = board.pieces[pawn];

        if (includeQuietPromotions)
        {
            U64 candidates = pawns & (st.us == WHITE ? RANK_7 : RANK_2);
            while (candidates)
            {
                const int from = pop_lsb(candidates);
                const int to = from + (st.us == WHITE ? 8 : -8);
                if (board.piece_at[to] != EMPTY || !move_allowed(st, from, to))
                    continue;

                add_promotions(list, st.us, from, to, EMPTY);
            }
        }

        // en passant can remove a checker outside the destination square
        U64 targets = st.themOcc & st.checkMask;
        if (board.ep >= 0) set_bit(targets, board.ep);
        pawns &= MoveGen::pawn_attacks(targets, st.them);

        while (pawns)
        {
            int from = pop_lsb(pawns);

            int promoRank = st.us == WHITE ? 7 : 0;

            U64 captures = MoveGen::pawnAttacks[st.us][from] & st.themOcc & st.checkMask;

            if (st.pinned & (1ULL << from)) captures &= st.pinRay[from];

            while (captures)
            {
                int to = pop_lsb(captures);

                int captured = board.piece_at[to];

                if (to / 8 == promoRank)
                    add_promotions(list, st.us, from, to, captured);
                else
                    list.add(encode_move(from, to, pawn, captured, MF_CAPTURE));
            }

            add_en_passant(board, st, list, from, pawn);
        }

        // =========================================
        // KNIGHTS
        // =========================================

        U64 knights = board.pieces[knight];

        while (knights)
        {
            int from = pop_lsb(knights);

            if (st.pinned & (1ULL << from)) continue;

            U64 moves = MoveGen::knightAttacks[from] & st.themOcc & st.checkMask;

            while (moves)
            {
                int to = pop_lsb(moves);

                list.add(encode_move(from, to, knight, board.piece_at[to], MF_CAPTURE));
            }
        }

        // =========================================
        // BISHOPS
        // =========================================

        U64 bishops = board.pieces[bishop];

        while (bishops)
        {
            int from = pop_lsb(bishops);

            U64 moves = MoveGen::get_bishop_attacks(from, st.occ) & st.themOcc & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                list.add(encode_move(from, to, bishop, board.piece_at[to], MF_CAPTURE));
            }
        }

        // =========================================
        // ROOKS
        // =========================================

        U64 rooks = board.pieces[rook];

        while (rooks)
        {
            int from = pop_lsb(rooks);

            U64 moves = MoveGen::get_rook_attacks(from, st.occ) & st.themOcc & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                list.add(encode_move(from, to, rook, board.piece_at[to], MF_CAPTURE));
            }
        }

        // =========================================
        // QUEENS
        // =========================================

        U64 queens = board.pieces[queen];

        while (queens)
        {
            int from = pop_lsb(queens);

            U64 moves =
                (MoveGen::get_bishop_attacks(from, st.occ) |
                 MoveGen::get_rook_attacks(from, st.occ)) &
                st.themOcc & st.checkMask;

            if (st.pinned & (1ULL << from)) moves &= st.pinRay[from];

            while (moves)
            {
                int to = pop_lsb(moves);

                list.add(encode_move(from, to, queen, board.piece_at[to], MF_CAPTURE));
            }
        }
    }

    void generate_captures(const Board &board, MoveGen::MoveList &list, bool includeQuietPromotions)
    {
        GenState st;
        generate_captures(board, st, list, includeQuietPromotions);
    }

    void generate_tactical(const Board &board, GenState &st, MoveGen::MoveList &list)
    {
        generate_captures(board, st, list, true);
    }

} // namespace Saherator::Attacks
