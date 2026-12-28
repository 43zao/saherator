#include "attacks.h"
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace Saherator::Attacks
{
    U64 betweenBB[64][64];
    U64 lineBB[64][64];

    // returns a bitboard of pieces of the given color attacking a square
    U64 attackers_to(const Board &board, int sq, U64 occ, Color side)
    {
        U64 attackers = 0ULL;

        if (side == WHITE)
        {
            attackers |= MoveGen::get_pawn_attackers(WHITE, sq) & board.pieces[W_P];

            attackers |= MoveGen::get_knight_attacks(sq) & board.pieces[W_N];

            attackers |= MoveGen::get_king_attacks(sq) & board.pieces[W_K];

            attackers |= MoveGen::get_bishop_attacks(sq, occ) & (board.pieces[W_B] | board.pieces[W_Q]);

            attackers |= MoveGen::get_rook_attacks(sq, occ) & (board.pieces[W_R] | board.pieces[W_Q]);
        }
        else
        {
            attackers |= MoveGen::get_pawn_attackers(BLACK, sq) & board.pieces[B_P];

            attackers |= MoveGen::get_knight_attacks(sq) & board.pieces[B_N];

            attackers |= MoveGen::get_king_attacks(sq) & board.pieces[B_K];

            attackers |= MoveGen::get_bishop_attacks(sq, occ) & (board.pieces[B_B] | board.pieces[B_Q]);

            attackers |= MoveGen::get_rook_attacks(sq, occ) & (board.pieces[B_R] | board.pieces[B_Q]);
        }

        return attackers;
    }

    // uses attackers to check if side to move is in check at the moment
    bool is_in_check(const Board &board)
    {
        return attackers_to(
                   board,
                   MoveGen::find_king_sq(board, board.stm),
                   board.occ[BOTH],
                   opposite(board.stm)) != 0ULL;
    }

    static inline bool aligned(int a, int b)
    {
        int ra = a / 8;
        int fa = a % 8;

        int rb = b / 8;
        int fb = b % 8;

        return ra == rb ||
               fa == fb ||
               std::abs(ra - rb) == std::abs(fa - fb);
    }

    void init_between_tables()
    {
        std::memset(betweenBB, 0, sizeof(betweenBB));
        std::memset(lineBB, 0, sizeof(lineBB));

        for (int a = 0; a < 64; ++a)
        {
            for (int b = 0; b < 64; ++b)
            {
                if (a == b) continue;

                if (!aligned(a, b)) continue;

                int ra = a / 8;
                int fa = a % 8;

                int rb = b / 8;
                int fb = b % 8;

                int dr = (rb > ra) - (rb < ra);
                int df = (fb > fa) - (fb < fa);

                int r = ra + dr;
                int f = fa + df;

                U64 between = 0ULL;
                U64 line = (1ULL << a) | (1ULL << b);

                while (r != rb || f != fb)
                {
                    int sq = r * 8 + f;

                    between |= (1ULL << sq);
                    line |= (1ULL << sq);

                    r += dr;
                    f += df;
                }

                between &= ~(1ULL << a);
                between &= ~(1ULL << b);

                lineBB[a][b] = line;
                betweenBB[a][b] = between;
            }
        }
    }

    // computes the bitboard of squares attacked by the enemy pieces
    static U64 compute_danger(const Board &board, Color enemy, int ourKingSq)
    {
        U64 danger = 0ULL;

        U64 occ = board.occ[BOTH];
        occ &= ~(1ULL << ourKingSq);

        U64 pawns = board.pieces[enemy == WHITE ? W_P : B_P];

        while (pawns)
        {
            int sq = pop_lsb(pawns);
            danger |= MoveGen::pawnAttacks[enemy][sq];
        }

        U64 knights = board.pieces[enemy == WHITE ? W_N : B_N];

        while (knights)
        {
            int sq = pop_lsb(knights);
            danger |= MoveGen::knightAttacks[sq];
        }

        U64 bishops =
            board.pieces[enemy == WHITE ? W_B : B_B] |
            board.pieces[enemy == WHITE ? W_Q : B_Q];

        while (bishops)
        {
            int sq = pop_lsb(bishops);
            danger |= MoveGen::get_bishop_attacks(sq, occ);
        }

        U64 rooks =
            board.pieces[enemy == WHITE ? W_R : B_R] |
            board.pieces[enemy == WHITE ? W_Q : B_Q];

        while (rooks)
        {
            int sq = pop_lsb(rooks);
            danger |= MoveGen::get_rook_attacks(sq, occ);
        }

        int enemyKingSq = MoveGen::find_king_sq(board, enemy);

        danger |= MoveGen::kingAttacks[enemyKingSq];

        return danger;
    }

    static U64 slider_attackers(const Board &board, int king, Color side, U64 occ)
    {
        const int offset = side == WHITE ? W_P : B_P;
        const U64 queens = board.pieces[offset + W_Q];
        const U64 bishops = board.pieces[offset + W_B] | queens;
        const U64 rooks = board.pieces[offset + W_R] | queens;
        return (MoveGen::get_bishop_attacks(king, occ) & bishops) |
               (MoveGen::get_rook_attacks(king, occ) & rooks);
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
    static void compute_check_mask(const Board &board, GenState &st)
    {
        int count = bit_count(st.checkers);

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

        int checkerSq = bit_scan_forward(st.checkers);

        int piece = board.piece_at[checkerSq];

        bool slider =
            piece == W_B || piece == B_B ||
            piece == W_R || piece == B_R ||
            piece == W_Q || piece == B_Q;

        if (!slider)
        {
            st.checkMask = (1ULL << checkerSq);
        }
        else
        {
            st.checkMask =
                betweenBB[st.kingSq][checkerSq] | (1ULL << checkerSq);
        }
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

        st.checkers = attackers_to(
            board,
            st.kingSq,
            st.occ,
            st.them);

        st.danger = 0;

        compute_pins(board, st);

        compute_check_mask(board, st);
    }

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

            int cap = board.piece_at[to];

            list.add(
                encode_move(
                    sq,
                    to,
                    st.us == WHITE ? W_K : B_K,
                    cap,
                    cap != EMPTY ? MF_CAPTURE : 0));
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
                list.add(
                    encode_move(
                        4,
                        6,
                        W_K,
                        EMPTY,
                        MF_CASTLE));
            }

            // queenside
            if ((board.castling & CASTLE_WQ) &&
                !(st.occ & ((1ULL << 1) |
                            (1ULL << 2) |
                            (1ULL << 3))) &&
                !(st.danger & ((1ULL << 2) |
                               (1ULL << 3))))
            {
                list.add(
                    encode_move(
                        4,
                        2,
                        W_K,
                        EMPTY,
                        MF_CASTLE));
            }
        }
        else
        {
            // kingside
            if ((board.castling & CASTLE_BK) &&
                !(st.occ & ((1ULL << 61) | (1ULL << 62))) &&
                !(st.danger & ((1ULL << 61) | (1ULL << 62))))
            {
                list.add(
                    encode_move(
                        60,
                        62,
                        B_K,
                        EMPTY,
                        MF_CASTLE));
            }

            // queenside
            if ((board.castling & CASTLE_BQ) &&
                !(st.occ & ((1ULL << 57) |
                            (1ULL << 58) |
                            (1ULL << 59))) &&
                !(st.danger & ((1ULL << 58) |
                               (1ULL << 59))))
            {
                list.add(
                    encode_move(
                        60,
                        58,
                        B_K,
                        EMPTY,
                        MF_CASTLE));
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

        if (move != encode_move(from, to, placed, captured, flags)) return false;

        // the captured piece still appears in the original piece bitboards
        const U64 after = (occ & ~(1ULL << from)) | target;
        return !(attackers_to(board, from == king ? to : king, after, them) & ~target);
    }

    // direct checks land on an attack ray of the enemy king
    // a discovered check also needs the blocker to leave the ray
    struct QuietChecks
    {
        int king;
        U64 direct[6];
        U64 blockers = 0;
        U64 sliders = 0;

        explicit QuietChecks(const Board &board)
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
                    if (ray & (1ULL << from)) return result | ~ray;
                }
            }
            return result;
        }

        bool gives_check(const Board &board, Move move) const
        {
            const int from = move_from(move);
            const int to = move_to(move);
            if (!(move_flags(move) & MF_CASTLE))
                return targets(move_piece(move), from) & (1ULL << to);

            // castling moves two pieces, including the rook that may give check
            const int rook = to > from ? from + 3 : from - 4;
            const int destination = (from + to) / 2;
            const U64 vacated = (1ULL << from) | (1ULL << rook);
            const U64 occ = (board.occ[BOTH] & ~vacated) | (1ULL << to) | (1ULL << destination);
            return (MoveGen::get_rook_attacks(king, occ) & (1ULL << destination)) ||
                   (attackers_to(board, king, occ, board.stm) & ~vacated);
        }
    };

    template<bool QuietOnly, bool ChecksOnly = false>
    static void generate_moves(const Board &board, const GenState &st, MoveGen::MoveList &list,
                               const QuietChecks *checks = nullptr)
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

        const int pawn =
            st.us == WHITE ? W_P : B_P;

        const int knight =
            st.us == WHITE ? W_N : B_N;

        const int bishop =
            st.us == WHITE ? W_B : B_B;

        const int rook =
            st.us == WHITE ? W_R : B_R;

        const int queen =
            st.us == WHITE ? W_Q : B_Q;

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
                    if ((to / 8) == promoRank)
                    {
                        int promos[4] = {queen, rook, bishop, knight};

                        for (int p = 0; p < 4; ++p)
                        {
                            list.add(
                                encode_move(
                                    from,
                                    to,
                                    promos[p],
                                    EMPTY,
                                    MF_PROMO));
                        }
                    }
                    else
                    {
                        list.add(
                            encode_move(
                                from,
                                to,
                                pawn,
                                EMPTY,
                                0));
                    }
                }
            }

            // double push
            if ((from / 8) == startRank)
            {
                int to2 = to + forward;

                if (to2 >= 0 &&
                    to2 < 64 &&
                    board.piece_at[to] == EMPTY &&
                    board.piece_at[to2] == EMPTY)
                {
                    if ((pushes & (1ULL << to2)) && move_allowed(st, from, to2))
                    {
                        list.add(
                            encode_move(
                                from,
                                to2,
                                pawn,
                                EMPTY,
                                MF_PAWN2));
                    }
                }
            }

            if constexpr (QuietOnly) continue;

            // captures
            U64 caps = MoveGen::pawnAttacks[st.us][from] & st.themOcc;

            while (caps)
            {
                to = pop_lsb(caps);

                if (!move_allowed(st, from, to)) continue;

                int cap = board.piece_at[to];

                if ((to / 8) == promoRank)
                {
                    int promos[4] = {queen, rook, bishop, knight};

                    for (int p = 0; p < 4; ++p)
                    {
                        list.add(
                            encode_move(
                                from,
                                to,
                                promos[p],
                                cap,
                                MF_PROMO | MF_CAPTURE));
                    }
                }
                else
                {
                    list.add(
                        encode_move(
                            from,
                            to,
                            pawn,
                            cap,
                            MF_CAPTURE));
                }
            }

            // en passant
            if (board.ep != -1)
            {
                U64 epTargets = MoveGen::pawnAttacks[st.us][from] & (1ULL << board.ep);

                if (epTargets)
                {
                    int epTo = board.ep;

                    if (ep_legal(board, from, st.kingSq))
                    {
                        int capPawn = st.us == WHITE ? B_P : W_P;

                        list.add(
                            encode_move(
                                from,
                                epTo,
                                pawn,
                                capPawn,
                                MF_EP | MF_CAPTURE));
                    }
                }
            }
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

                int cap = board.piece_at[to];

                list.add(
                    encode_move(
                        from,
                        to,
                        knight,
                        cap,
                        cap != EMPTY
                            ? MF_CAPTURE
                            : 0));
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

                int cap = board.piece_at[to];

                list.add(
                    encode_move(
                        from,
                        to,
                        bishop,
                        cap,
                        cap != EMPTY
                            ? MF_CAPTURE
                            : 0));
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

                int cap = board.piece_at[to];

                list.add(
                    encode_move(
                        from,
                        to,
                        rook,
                        cap,
                        cap != EMPTY
                            ? MF_CAPTURE
                            : 0));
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

                int cap = board.piece_at[to];

                list.add(
                    encode_move(
                        from,
                        to,
                        queen,
                        cap,
                        cap != EMPTY
                            ? MF_CAPTURE
                            : 0));
            }
        }
    }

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
        const QuietChecks checks(board);
        const int rights = st.us == WHITE ? CASTLE_WK | CASTLE_WQ : CASTLE_BK | CASTLE_BQ;
        if ((board.castling & rights) || (checks.blockers & (1ULL << st.kingSq)))
            st.danger = compute_danger(board, st.them, st.kingSq);
        generate_moves<true, true>(board, st, list, &checks);
    }

    int retain_quiet_checks(const Board &board, Move *moves, int count)
    {
        const QuietChecks checks(board);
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

                list.add(
                    encode_move(
                        from,
                        to,
                        st.us == WHITE ? W_K : B_K,
                        board.piece_at[to],
                        MF_CAPTURE));
            }
        }

        // double check => only king moves legal
        if (bit_count(st.checkers) >= 2) return;

        const int pawn =
            st.us == WHITE ? W_P : B_P;

        const int knight =
            st.us == WHITE ? W_N : B_N;

        const int bishop =
            st.us == WHITE ? W_B : B_B;

        const int rook =
            st.us == WHITE ? W_R : B_R;

        const int queen =
            st.us == WHITE ? W_Q : B_Q;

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

                for (int piece : {queen, rook, bishop, knight})
                    list.add(encode_move(from, to, piece, EMPTY, MF_PROMO));
            }
        }

        while (pawns)
        {
            int from = pop_lsb(pawns);

            int promoRank = st.us == WHITE ? 7 : 0;

            U64 caps = MoveGen::pawnAttacks[st.us][from] & st.themOcc & st.checkMask;

            if (st.pinned & (1ULL << from)) caps &= st.pinRay[from];

            while (caps)
            {
                int to = pop_lsb(caps);

                int cap = board.piece_at[to];

                if ((to / 8) == promoRank)
                {
                    int promos[4] = {queen, rook, bishop, knight};

                    for (int p = 0; p < 4; ++p)
                    {
                        list.add(
                            encode_move(
                                from,
                                to,
                                promos[p],
                                cap,
                                MF_PROMO | MF_CAPTURE));
                    }
                }
                else
                {
                    list.add(
                        encode_move(
                            from,
                            to,
                            pawn,
                            cap,
                            MF_CAPTURE));
                }
            }

            // en passant
            if (board.ep != -1)
            {
                U64 epTargets = MoveGen::pawnAttacks[st.us][from] & (1ULL << board.ep);

                if (epTargets)
                {
                    int epTo = board.ep;

                    if (ep_legal(board, from, st.kingSq))
                    {
                        int capPawn = st.us == WHITE ? B_P : W_P;

                        list.add(
                            encode_move(
                                from,
                                epTo,
                                pawn,
                                capPawn,
                                MF_EP | MF_CAPTURE));
                    }
                }
            }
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

                list.add(
                    encode_move(
                        from,
                        to,
                        knight,
                        board.piece_at[to],
                        MF_CAPTURE));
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

                list.add(
                    encode_move(
                        from,
                        to,
                        bishop,
                        board.piece_at[to],
                        MF_CAPTURE));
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

                list.add(
                    encode_move(
                        from,
                        to,
                        rook,
                        board.piece_at[to],
                        MF_CAPTURE));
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

                list.add(
                    encode_move(
                        from,
                        to,
                        queen,
                        board.piece_at[to],
                        MF_CAPTURE));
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
