#include "eval.h"
#include "movegen.h"
#include "utils.h"

namespace Eval
{
    //-----------------------------------------
    // PeSTO TABLES (VERTICALLY FLIPPED)
    //-----------------------------------------

    const int mg_pawn_table[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        -35, -1, -20, -23, -15, 24, 38, -22,
        -26, -4, -4, -10, 3, 3, 33, -12,
        -27, -2, -5, 12, 17, 6, 10, -25,
        -14, 13, 6, 21, 23, 12, 17, -23,
        -6, 7, 26, 31, 65, 56, 25, -20,
        98, 134, 61, 95, 68, 126, 34, -11,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    const int eg_pawn_table[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        13, 8, 8, 10, 13, 0, 2, -7,
        4, 7, -6, 1, 0, -5, -1, -8,
        13, 9, -3, -7, -7, -8, 3, -1,
        32, 24, 13, 5, -2, 4, 17, 17,
        94, 100, 85, 67, 56, 53, 82, 84,
        178, 173, 158, 134, 147, 132, 165, 187,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    const int mg_knight_table[64] = {
        -105, -21, -58, -33, -17, -28, -19, -23,
        -29, -53, -12, -3, -1, 18, -14, -19,
        -23, -9, 12, 10, 19, 17, 25, -16,
        -13, 4, 16, 13, 28, 19, 21, -8,
        -9, 17, 19, 53, 37, 69, 18, 22,
        -47, 60, 37, 65, 84, 129, 73, 44,
        -73, -41, 72, 36, 23, 62, 7, -17,
        -167, -89, -34, -49, 61, -97, -15, -107
    };

    const int eg_knight_table[64] = {
        -29, -51, -23, -15, -22, -18, -50, -64,
        -42, -20, -10, -5, -2, -20, -23, -44,
        -23, -3, -1, 15, 10, -3, -20, -22,
        -18, -6, 16, 25, 16, 17, 4, -18,
        -17, 3, 22, 22, 22, 11, 8, -18,
        -24, -20, 10, 9, -1, -9, -19, -41,
        -25, -8, -25, -2, -9, -25, -24, -52,
        -58, -38, -13, -28, -31, -27, -63, -99
    };

    const int mg_bishop_table[64] = {
        -33, -3, -14, -21, -13, -12, -39, -21,
        4, 15, 16, 0, 7, 21, 33, 1,
        0, 15, 15, 15, 14, 27, 18, 10,
        -6, 13, 13, 26, 34, 12, 10, 4,
        -4, 5, 19, 50, 37, 37, 7, -2,
        -16, 37, 43, 40, 35, 50, 37, -2,
        -26, 16, -18, -13, 30, 59, 18, -47,
        -29, 4, -82, -37, -25, -42, 7, -8
    };

    const int eg_bishop_table[64] = {
        -23, -9, -23, -5, -9, -16, -5, -17,
        -14, -18, -7, -1, 4, -9, -15, -27,
        -12, -3, 8, 10, 13, 3, -7, -15,
        -6, 3, 13, 19, 7, 10, -3, -9,
        -3, 9, 12, 9, 14, 10, 3, 2,
        2, -8, 0, -1, -2, 6, 0, 4,
        -8, -4, 7, -12, -3, -13, -4, -14,
        -14, -21, -11, -8, -7, -9, -17, -24
    };

    const int mg_rook_table[64] = {
        -19, -13, 1, 17, 16, 7, -37, -26,
        -44, -16, -20, -9, -1, 11, -6, -71,
        -45, -25, -16, -17, 3, 0, -5, -33,
        -36, -26, -12, -1, 9, -7, 6, -23,
        -24, -11, 7, 26, 24, 35, -8, -20,
        -5, 19, 26, 36, 17, 45, 61, 16,
        27, 32, 58, 62, 80, 67, 26, 44,
        32, 42, 32, 51, 63, 9, 31, 43
    };

    const int eg_rook_table[64] = {
        -9, 2, 3, -1, -5, -13, 4, -20,
        -6, -6, 0, 2, -9, -9, -11, -3,
        -4, 0, -5, -1, -7, -12, -8, -16,
        3, 5, 8, 4, -5, -6, -8, -11,
        4, 3, 13, 1, 2, 1, -1, 2,
        7, 7, 7, 5, 4, -3, -5, -3,
        11, 13, 13, 11, -3, 3, 8, 3,
        13, 10, 18, 15, 12, 12, 8, 5
    };

    const int mg_queen_table[64] = {
        -1, -18, -9, 10, -15, -25, -31, -50,
        -35, -8, 11, 2, 8, 15, -3, 1,
        -14, 2, -11, -2, -5, 2, 14, 5,
        -9, -26, -9, -10, -2, -4, 3, -3,
        -27, -27, -16, -16, -1, 17, -2, 1,
        -13, -17, 7, 8, 29, 56, 47, 57,
        -24, -39, -5, 1, -16, 57, 28, 54,
        -28, 0, 29, 12, 59, 44, 43, 45
    };

    const int eg_queen_table[64] = {
        -33, -28, -22, -43, -5, -32, -20, -41,
        -22, -23, -30, -16, -16, -23, -36, -32,
        -16, -27, 15, 6, 9, 17, 10, 5,
        -18, 28, 19, 47, 31, 34, 39, 23,
        3, 22, 24, 45, 57, 40, 57, 36,
        -20, 6, 9, 49, 47, 35, 19, 9,
        -17, 20, 32, 41, 58, 25, 30, 0,
        -9, 22, 22, 27, 27, 19, 10, 20
    };

    const int mg_king_table[64] = {
        -15, 36, 12, -54, 8, -28, 24, 14,
        1, 7, -8, -64, -43, -16, 9, 8,
        -14, -14, -22, -46, -44, -30, -15, -27,
        -49, -1, -27, -39, -46, -44, -33, -51,
        -17, -20, -12, -27, -30, -25, -14, -36,
        -9, 24, 2, -16, -20, 6, 22, -22,
        29, -1, -20, -7, -8, -4, -38, -29,
        -65, 23, 16, -15, -56, -34, 2, 13
    };

    // NOT PeSTO, manually edited
    const int eg_king_table[64] = {
        -53, -34, -21, -11, -28, -14, -24, -43,
        -27, -11, 4, 13, 14, 4, -5, -17,
        -19, 3, 21, 22, 23, 24, 17, -9,
        -18, 14, 21, 41, 39, 28, 16, -11,
        -8, 24, 34, 40, 41, 33, 26, 3,
        10, 26, 34, 36, 38, 35, 34, 12,
        -12, 17, 14, 17, 17, 28, 23, 11,
        -44, -25, -8, 0, 0, 8, -12, -37
    };

    static const int *mgPestoTable[6] = {
        mg_pawn_table,
        mg_knight_table,
        mg_bishop_table,
        mg_rook_table,
        mg_queen_table,
        mg_king_table};

    static const int *egPestoTable[6] = {
        eg_pawn_table,
        eg_knight_table,
        eg_bishop_table,
        eg_rook_table,
        eg_queen_table,
        eg_king_table};

    int mgTable[12][64];
    int egTable[12][64];

    //-----------------------------------------
    // POSITIONAL DATA / ATTACK TABLES
    //-----------------------------------------

    // Phase increment by piece type: pawn, knight, bishop, rook, queen, king.
    // Use the type index, not the full piece ID.
    static constexpr int gamePhaseInc[6] = {0, 1, 1, 2, 4, 0};

    static constexpr int MAX_PHASE = 24;

    static U64 passedMask[2][64];

    inline U64 file_mask(int file)
    {
        return FILE_A << file;
    }

    static constexpr int passedPawnBonusMg[8] = {
        0, 5, 10, 20, 35, 60, 90, 0
    };

    static constexpr int passedPawnBonusEg[8] = {
        0, 10, 20, 40, 60, 90, 140, 0
    };

    static constexpr int mgMobility[6] = {0, 4, 4, 2, 1, 0};
    static constexpr int egMobility[6] = {0, 3, 4, 3, 2, 0};

    static constexpr int kingAttackWeight[6] = {1, 2, 2, 3, 5, 0};

    inline int mirror_sq(int sq)
    {
        return sq ^ 56;
    }

    inline U64 square_bb(int sq)
    {
        return 1ULL << sq;
    }

    // reuses the engine's initialized attack tables
    inline U64 attacks_from(int type, int sq, U64 occupied, Color color)
    {
        switch (type)
        {
        case 0:
            return get_pawn_attacks(color, sq);
        case 1:
            return get_knight_attacks(sq);
        case 2:
            return get_bishop_attacks(sq, occupied);
        case 3:
            return get_rook_attacks(sq, occupied);
        case 4:
            return get_bishop_attacks(sq, occupied) |
                   get_rook_attacks(sq, occupied);
        default:
            return get_king_attacks(sq);
        }
    }

    struct SideInfo
    {
        U64 pawnAttacks = 0;
        U64 attacks[64] = {};
    };

    inline SideInfo build_side_info(const Board &board, Color color, U64 occupied)
    {
        SideInfo info;
        const int offset = color == WHITE ? 0 : 6;

        // The king's individual attack map is not consumed by any evaluation
        // term here, so skip it and avoid an unnecessary table lookup.
        for (int type = 0; type < 5; ++type)
        {
            U64 pieces = board.pieces[offset + type];
            while (pieces)
            {
                const int sq = pop_lsb(pieces);
                const U64 attacks = attacks_from(type, sq, occupied, color);
                info.attacks[sq] = attacks;

                if (type == 0) info.pawnAttacks |= attacks;
            }
        }

        return info;
    }

    //-----------------------------------------
    // PAWN STRUCTURE
    //-----------------------------------------

    inline bool has_neighbor_pawns(U64 pawns, int file)
    {
        U64 neighbors = 0;
        if (file > 0) neighbors |= file_mask(file - 1);
        if (file < 7) neighbors |= file_mask(file + 1);
        return (pawns & neighbors) != 0;
    }

    inline bool is_phalanx_pawn(U64 pawns, int sq)
    {
        const int file = sq & 7;
        const int rank = sq >> 3;
        U64 neighbors = 0;

        if (file > 0) neighbors |= square_bb(rank * 8 + file - 1);
        if (file < 7) neighbors |= square_bb(rank * 8 + file + 1);

        return (pawns & neighbors) != 0;
    }

    inline void evaluate_pawns(const Board &board,
                               const SideInfo info[2],
                               U64 occupied,
                               int &mg,
                               int &eg)
    {
        static constexpr int doubledMg = 14;
        static constexpr int doubledEg = 17;
        static constexpr int isolatedMg = 13;
        static constexpr int isolatedEg = 15;
        for (int color = WHITE; color <= BLACK; ++color)
        {
            const int sign = color == WHITE ? 1 : -1;
            const int offset = color == WHITE ? 0 : 6;
            const int enemy = color ^ 1;
            const U64 pawns = board.pieces[offset];
            const U64 enemyPawns = board.pieces[enemy == WHITE ? W_P : B_P];

            for (int file = 0; file < 8; ++file)
            {
                const int count = bit_count(pawns & file_mask(file));
                if (count > 1)
                {
                    mg -= sign * (count - 1) * doubledMg;
                    eg -= sign * (count - 1) * doubledEg;
                }

                if (count && !has_neighbor_pawns(pawns, file))
                {
                    mg -= sign * count * isolatedMg;
                    eg -= sign * count * isolatedEg;
                }
            }

            U64 remaining = pawns;
            while (remaining)
            {
                const int sq = pop_lsb(remaining);
                const int file = sq & 7;
                const int rank = sq >> 3;
                const int relativeRank = color == WHITE ? rank : 7 - rank;
                const U64 bit = square_bb(sq);

                // Connected pawns: a pawn defended by another friendly pawn.
                if (info[color].pawnAttacks & bit)
                {
                    mg += sign * 6;
                    eg += sign * 8;
                }

                // Phalanx: adjacent friendly pawn on the same rank.
                if (is_phalanx_pawn(pawns, sq))
                {
                    mg += sign * 4;
                    eg += sign * 5;
                }

                // Passed pawn: no enemy pawn on its file
                // or either adjacent file in front of it.
                if (!(enemyPawns & passedMask[color][sq]))
                {
                    mg += sign * passedPawnBonusMg[relativeRank];
                    eg += sign * passedPawnBonusEg[relativeRank];

                    // A supported passer is more difficult to stop.
                    if (info[color].pawnAttacks & bit)
                    {
                        mg += sign * 8;
                        eg += sign * 12;
                    }

                    // Reward a clear route to promotion. passedMask already
                    // contains every forward square on this file, so reuse it
                    // instead of rebuilding the same ray for every passer.
                    const U64 frontFile = passedMask[color][sq] & file_mask(file);
                    if (!(frontFile & occupied))
                    {
                        mg += sign * 4;
                        eg += sign * 8;
                    }

                    // A passer blockaded by an enemy piece is much less dangerous.
                    const int stopSq = color == WHITE ? sq + 8 : sq - 8;
                    if (stopSq >= 0 && stopSq < 64 &&
                        (board.occ[enemy] & square_bb(stopSq)))
                    {
                        mg -= sign * (passedPawnBonusMg[relativeRank] / 4);
                        eg -= sign * (passedPawnBonusEg[relativeRank] / 4);
                    }
                }
            }
        }
    }

    //-----------------------------------------
    // PIECE ACTIVITY / OUTPOSTS
    //-----------------------------------------

    inline void evaluate_piece_activity(const Board &board,
                                        const SideInfo info[2],
                                        int &mg,
                                        int &eg)
    {
        for (int color = WHITE; color <= BLACK; ++color)
        {
            const int sign = color == WHITE ? 1 : -1;
            const int offset = color == WHITE ? 0 : 6;
            const int enemy = color ^ 1;
            const U64 enemyPawns = board.pieces[enemy == WHITE ? W_P : B_P];

            for (int type = 1; type <= 4; ++type)
            {
                U64 pieces = board.pieces[offset + type];
                while (pieces)
                {
                    const int sq = pop_lsb(pieces);
                    // Safe mobility: squares attacked by enemy pawns do not count.
                    const int mobility = bit_count(info[color].attacks[sq] &
                                                   ~board.occ[color] &
                                                   ~info[enemy].pawnAttacks);

                    mg += sign * mobility * mgMobility[type];
                    eg += sign * mobility * egMobility[type];

                    // Knight and bishop outposts: advanced, pawn-protected, and
                    // impossible to challenge by an enemy pawn now or later.
                    if (type == 1 || type == 2)
                    {
                        const int rank = sq >> 3;
                        const int relativeRank = color == WHITE ? rank : 7 - rank;
                        const bool supported = (info[color].pawnAttacks & square_bb(sq)) != 0;
                        // passedMask holds every square ahead of the piece on its own
                        // and both adjacent files. Enemy pawns on the adjacent files in
                        // there can still advance and attack this square.
                        const bool pawnSafe =
                            !(enemyPawns & passedMask[color][sq] & ~file_mask(sq & 7));
                        if (relativeRank >= 3 && relativeRank <= 5 && supported && pawnSafe)
                        {
                            mg += sign * (type == 1 ? 20 : 15);
                            eg += sign * (type == 1 ? 14 : 11);
                        }
                    }
                }
            }
        }
    }

    //-----------------------------------------
    // ROOKS / BISHOP PAIR
    //-----------------------------------------

    inline void evaluate_rooks_and_bishops(const Board &board, int &mg, int &eg)
    {
        static constexpr int rookOpenMg = 22;
        static constexpr int rookSemiOpenMg = 12;
        static constexpr int rookOpenEg = 16;
        static constexpr int rookSemiOpenEg = 9;

        const U64 whitePawns = board.pieces[W_P];
        const U64 blackPawns = board.pieces[B_P];

        for (int color = WHITE; color <= BLACK; ++color)
        {
            const int sign = color == WHITE ? 1 : -1;
            const U64 ownPawns = color == WHITE ? whitePawns : blackPawns;
            const U64 enemyPawns = color == WHITE ? blackPawns : whitePawns;
            const U64 rooks = board.pieces[color == WHITE ? W_R : B_R];

            U64 remaining = rooks;
            while (remaining)
            {
                const int sq = pop_lsb(remaining);
                const int file = sq & 7;
                const bool ownPawn = (ownPawns & file_mask(file)) != 0;
                const bool enemyPawn = (enemyPawns & file_mask(file)) != 0;

                if (!ownPawn && !enemyPawn)
                {
                    mg += sign * rookOpenMg;
                    eg += sign * rookOpenEg;
                }
                else if (!ownPawn)
                {
                    mg += sign * rookSemiOpenMg;
                    eg += sign * rookSemiOpenEg;
                }

                const int rank = sq >> 3;
                const bool onSeventh = color == WHITE ? rank == 6 : rank == 1;
                if (onSeventh)
                {
                    mg += sign * 18;
                    eg += sign * 28;
                }
            }

            const U64 bishops = board.pieces[color == WHITE ? W_B : B_B];
            if (bit_count(bishops) >= 2)
            {
                mg += sign * 26;
                eg += sign * 38;
            }
        }
    }

    // Each side has exactly one bishop, on opposite-coloured squares, and there
    // are no knights, rooks or queens. Such endings are notoriously drawish.
    inline bool is_opposite_bishop_ending(const Board &board)
    {
        static constexpr U64 DARK_SQUARES = 0xAA55AA55AA55AA55ULL;

        const U64 others =
            board.pieces[W_N] | board.pieces[B_N] |
            board.pieces[W_R] | board.pieces[B_R] |
            board.pieces[W_Q] | board.pieces[B_Q];

        if (others) return false;

        const U64 whiteBishops = board.pieces[W_B];
        const U64 blackBishops = board.pieces[B_B];

        if (bit_count(whiteBishops) != 1 || bit_count(blackBishops) != 1)
            return false;

        const bool whiteOnDark = (whiteBishops & DARK_SQUARES) != 0;
        const bool blackOnDark = (blackBishops & DARK_SQUARES) != 0;

        return whiteOnDark != blackOnDark;
    }

    //-----------------------------------------
    // KING SHELTER AND KING DANGER
    //-----------------------------------------

    inline U64 king_zone(int kingSq, Color color)
    {
        U64 zone = get_king_attacks(kingSq);
        const int file = kingSq & 7;
        const int rank = kingSq >> 3;
        const int dir = color == WHITE ? 1 : -1;

        // Extend the zone two ranks forward from the king, around its file.
        const int forwardRank = rank + 2 * dir;
        if (forwardRank >= 0 && forwardRank < 8)
        {
            for (int df = -1; df <= 1; ++df)
            {
                const int f = file + df;
                if (f >= 0 && f < 8) zone |= square_bb(forwardRank * 8 + f);
            }
        }

        return zone;
    }

    inline int king_safety_score(const Board &board,
                                 const SideInfo info[2],
                                 Color color)
    {
        const Color enemy = opposite(color);
        const int kingSq = find_king_sq(board, color);
        const int file = kingSq & 7;
        const int rank = kingSq >> 3;
        const int dir = color == WHITE ? 1 : -1;
        const U64 ownPawns = board.pieces[color == WHITE ? W_P : B_P];

        int shelter = 0;
        const bool enemyHasQueen = board.pieces[enemy == WHITE ? W_Q : B_Q] != 0;

        // Shelter matters most while queens remain on the board.
        if (enemyHasQueen)
        {
            for (int df = -1; df <= 1; ++df)
            {
                const int f = file + df;
                if (f < 0 || f > 7) continue;

                const int r1 = rank + dir;
                const int r2 = rank + 2 * dir;

                if (r1 >= 0 && r1 < 8 && (ownPawns & square_bb(r1 * 8 + f))) shelter += 8;
                else if (r1 >= 0 && r1 < 8) shelter -= 3;

                if (r2 >= 0 && r2 < 8 && (ownPawns & square_bb(r2 * 8 + f))) shelter += 4;
            }
        }

        const U64 zone = king_zone(kingSq, color);
        const int enemyOffset = enemy == WHITE ? 0 : 6;
        int attackers = 0;
        int attackUnits = 0;

        for (int type = 0; type <= 4; ++type)
        {
            U64 pieces = board.pieces[enemyOffset + type];
            while (pieces)
            {
                const int sq = pop_lsb(pieces);
                const int hits = bit_count(info[enemy].attacks[sq] & zone);

                if (hits)
                {
                    ++attackers;
                    attackUnits += kingAttackWeight[type] + (hits > 1 ? hits - 1 : 0);
                }
            }
        }

        int danger = 0;
        if (attackers >= 2)
        {
            danger = (attackUnits * attackUnits) / 4 + attackers * 3;
            if (!enemyHasQueen) danger /= 2;
            if (danger > 120) danger = 120;
        }

        return shelter - danger;
    }

    //-----------------------------------------
    // INIT
    //-----------------------------------------

    // init_movegen() must have run before evaluate(), because attack generation
    // below deliberately reuses the engine's precomputed movegen tables.
    void init_eval()
    {
        for (int sq = 0; sq < 64; ++sq)
        {
            const int file = sq & 7;
            const int rank = sq >> 3;

            passedMask[WHITE][sq] = 0;
            passedMask[BLACK][sq] = 0;

            for (int df = -1; df <= 1; ++df)
            {
                const int f = file + df;
                if (f < 0 || f > 7) continue;

                for (int r = rank + 1; r < 8; ++r) passedMask[WHITE][sq] |= square_bb(r * 8 + f);
                for (int r = rank - 1; r >= 0; --r) passedMask[BLACK][sq] |= square_bb(r * 8 + f);
            }
        }

        // PeSTO arrays are vertically flipped for a1=0 indexing.
        // White uses sq; Black uses sq^56.
        for (int type = 0; type < 6; ++type)
        {
            for (int sq = 0; sq < 64; ++sq)
            {
                mgTable[2 * type][sq] = mgValue[type] + mgPestoTable[type][sq];
                egTable[2 * type][sq] = egValue[type] + egPestoTable[type][sq];
                mgTable[2 * type + 1][sq] = mgValue[type] + mgPestoTable[type][mirror_sq(sq)];
                egTable[2 * type + 1][sq] = egValue[type] + egPestoTable[type][mirror_sq(sq)];
            }
        }
    }

    //-----------------------------------------
    // MAIN EVAL
    //-----------------------------------------

    int evaluate(const Board &board)
    {
        int mg = 0;
        int eg = 0;
        int phase = 0;

        const U64 occupied = board.occ[BOTH];

        // Material + piece-square tables + tapered game phase
        for (int piece = W_P; piece <= B_K; ++piece)
        {
            U64 pieces = board.pieces[piece];
            const int type = piece < 6 ? piece : piece - 6;
            const bool white = piece < 6;
            const int tableIndex = 2 * type + (white ? 0 : 1);

            while (pieces)
            {
                const int sq = pop_lsb(pieces);
                const int sign = white ? 1 : -1;
                mg += sign * mgTable[tableIndex][sq];
                eg += sign * egTable[tableIndex][sq];
                phase += gamePhaseInc[type];
            }
        }

        if (phase > MAX_PHASE) phase = MAX_PHASE;

        const SideInfo info[2] = {
            build_side_info(board, WHITE, occupied),
            build_side_info(board, BLACK, occupied)
        };

        evaluate_pawns(board, info, occupied, mg, eg);
        evaluate_piece_activity(board, info, mg, eg);
        evaluate_rooks_and_bishops(board, mg, eg);

        // Opposite-coloured bishop endings: halve the endgame score.
        if (is_opposite_bishop_ending(board)) eg /= 2;

        // King safety is a middlegame feature. The score combines pawn shelter
        // with actual enemy attacks into the king zone, rather than Manhattan
        // distance to arbitrary enemy pieces.
        mg += king_safety_score(board, info, WHITE);
        mg -= king_safety_score(board, info, BLACK);

        // A small tempo bonus is useful in a side-to-move negamax evaluator.
        int score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;

        // Fifty-move rule: the closer the clock is to 100, the less any
        // advantage is worth, which pushes the search toward progress
        // (pawn moves, captures) instead of shuffling into a draw.
        const int clock = board.halfmove < 100 ? board.halfmove : 100;
        score = score * (200 - clock) / 200;

        constexpr int TEMPO = 8;
        return (board.stm == WHITE ? score : -score) + TEMPO;
    }
}
