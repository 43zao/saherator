#include "eval.h"
#include "movegen.h"
#include "utils.h"

namespace Saherator::Eval
{
    //-----------------------------------------
    // TUNED PIECE-SQUARE TABLES (a1 = 0)
    //-----------------------------------------

    const int mg_pawn_table[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        -27, -24, -25, -21, -24, 5, 17, -27,
        -24, -25, -21, -21, -17, -15, 10, -22,
        -25, -19, -5, 0, 3, 4, 2, -27,
        -15, 3, -5, 14, 11, 4, 2, -20,
        -12, 1, 31, 20, 44, 66, 27, -31,
        99, 133, 72, 88, 76, 120, 0, -15,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    const int eg_pawn_table[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        30, 23, 10, 4, 14, 17, 6, 15,
        24, 15, 9, 14, 10, 11, 1, 4,
        29, 30, 5, 2, 1, 5, 13, 8,
        49, 38, 22, -2, 8, 12, 24, 20,
        86, 72, 53, 23, 9, 19, 54, 46,
        125, 124, 137, 95, 92, 100, 152, 128,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    const int mg_knight_table[64] = {
        -86, -13, -35, -17, -3, 7, -17, -15,
        -18, -17, -2, 13, 13, 20, -19, 15,
        -14, 0, 6, 13, 33, 13, 25, -3,
        8, 6, 19, 14, 22, 23, 14, 3,
        -3, 15, 32, 35, 14, 55, 19, 39,
        -1, 40, 33, 59, 81, 102, 56, 4,
        -29, -20, 45, 48, 35, 58, 19, -3,
        -157, -86, -9, -26, 66, -90, -11, -105
    };

    const int eg_knight_table[64] = {
        -35, -36, -15, -12, -16, -14, -40, -54,
        -31, -5, -6, -9, -12, -12, -2, -52,
        -5, -7, -6, 10, 8, -9, -18, -33,
        -4, 11, 13, 25, 25, 17, 16, -17,
        13, 16, 20, 36, 24, 17, 9, -3,
        -8, 5, 14, 10, -5, -10, 11, -28,
        4, 11, 4, 15, 11, -18, -5, -49,
        -44, -22, 17, 8, -1, -13, -48, -91
    };

    const int mg_bishop_table[64] = {
        -42, 8, -11, -13, -12, -12, -23, -28,
        6, 3, 21, -5, 5, 22, 25, 12,
        -16, 8, 9, 6, 4, 13, 18, 15,
        -3, 6, 3, 20, 18, -8, 0, 15,
        -4, 0, 5, 42, 11, 13, -5, -17,
        9, 26, 37, 14, 34, 56, 33, 12,
        -28, 1, 3, -6, 9, 30, -11, -55,
        -22, 0, -69, -51, -21, -51, 3, 8
    };

    const int eg_bishop_table[64] = {
        -29, -24, -18, -9, -12, -11, -22, -2,
        -22, -24, -19, -4, -1, -13, -14, -44,
        0, -3, 9, 3, 20, 2, -14, -15,
        -9, 9, 11, 11, 3, 7, -8, -21,
        16, 8, 8, 9, 3, 1, 7, 3,
        -2, -1, 1, 3, -3, 12, -2, -2,
        5, 12, 8, 1, 4, -10, 9, -10,
        5, -6, 15, 20, 6, 19, -11, -4
    };

    const int mg_rook_table[64] = {
        4, 11, 11, 15, 20, 12, -9, 8,
        -14, 7, -9, -4, 4, 9, 3, -54,
        -25, -15, -5, -10, 4, 3, 12, -7,
        -20, -9, -13, 9, 0, -14, 14, -7,
        2, 1, 18, 47, 19, 28, 3, 5,
        8, 51, 21, 39, 51, 50, 76, 43,
        17, 18, 39, 55, 60, 75, 52, 47,
        50, 44, 43, 45, 62, 18, 44, 65
    };

    const int eg_rook_table[64] = {
        6, 8, 13, 15, 3, 7, 6, -26,
        -4, 7, 20, 20, 7, 1, -2, -5,
        16, 20, 23, 21, 14, 8, 5, -5,
        38, 49, 41, 30, 28, 35, 23, 18,
        45, 49, 46, 31, 39, 37, 48, 32,
        51, 44, 51, 37, 36, 37, 28, 32,
        20, 19, 15, 11, 7, 10, 17, 12,
        15, 32, 29, 35, 26, 36, 41, 32
    };

    const int mg_queen_table[64] = {
        8, -1, 7, 12, 6, -22, -49, -55,
        -24, 6, 15, 14, 16, 20, 2, -9,
        3, 7, 4, 0, -1, 0, 4, -12,
        5, -13, 7, -4, -2, -6, -2, -9,
        -4, 3, 2, -2, -3, -6, -12, -3,
        2, 10, 3, 10, 29, 57, 48, 33,
        -2, -23, 15, -8, -23, 46, 30, 57,
        -5, 7, 20, 4, 46, 49, 44, 54
    };

    const int eg_queen_table[64] = {
        -39, -17, -28, -29, -23, -22, -25, -43,
        -27, -22, -27, -22, -9, -27, -32, -37,
        -5, -10, 9, 2, 16, 20, 5, 6,
        8, 30, 22, 56, 26, 44, 41, 27,
        28, 38, 30, 49, 63, 66, 76, 36,
        0, 30, 36, 48, 48, 47, 21, 21,
        7, 44, 47, 54, 64, 39, 34, 11,
        6, 22, 24, 24, 18, 18, 15, 15
    };

    const int mg_king_table[64] = {
        -21, 21, 6, -64, 8, -42, 25, 0,
        0, 9, -26, -54, -17, -21, 12, -1,
        -21, 0, -17, -35, -39, -35, -19, -31,
        -50, -12, -21, -40, -34, -60, -29, -41,
        -17, -26, -15, -35, -30, -30, -18, -35,
        -5, 22, 1, -16, -16, 5, 14, -16,
        29, 3, -15, -3, 0, 3, -27, -32,
        -62, 26, 16, -8, -51, -27, 2, 10
    };

    const int eg_king_table[64] = {
        -41, -47, -31, -22, -51, -23, -48, -65,
        -27, -18, -7, 2, -8, -7, -19, -38,
        -25, -11, 8, 13, 13, 8, -3, -20,
        -15, 9, 26, 34, 33, 30, 12, -10,
        7, 29, 39, 41, 49, 50, 47, 1,
        15, 39, 48, 50, 55, 62, 50, 11,
        -14, 20, 37, 39, 48, 53, 55, -1,
        -55, -18, -9, 13, 14, 26, 8, -42
    };

    static constexpr int passedMg[8] = {
        0, 4, 4, 8, 25, 56, 80, 0
    };

    static constexpr int passedEg[8] = {
        0, 0, 6, 34, 58, 97, 85, 0
    };

    static constexpr int mobilityMg[6] = {0, 5, 4, 2, 1, 0};
    static constexpr int mobilityEg[6] = {0, 6, 6, 5, 7, 0};

    static constexpr int kingAttackWeight[6] = {1, 2, 2, 3, 5, 0};

    // Positional weights for the middlegame and endgame.
    static constexpr int doubledMg = 12, doubledEg = 18;
    static constexpr int isolatedMg = 13, isolatedEg = 9;
    static constexpr int connectedMg = 13, connectedEg = 9;
    static constexpr int phalanxMg = 5, phalanxEg = 5;
    static constexpr int supportedPasserMg = 20, supportedPasserEg = 2;
    static constexpr int clearPathMg = 2, clearPathEg = 21;
    static constexpr int knightOutpostMg = 23, knightOutpostEg = 16;
    static constexpr int bishopOutpostMg = 23, bishopOutpostEg = 12;
    static constexpr int rookOpenMg = 28, rookOpenEg = 4;
    static constexpr int rookSemiOpenMg = 11, rookSemiOpenEg = 15;
    static constexpr int rookSeventhMg = 4, rookSeventhEg = 37;
    static constexpr int bishopPairMg = 20, bishopPairEg = 55;
    static constexpr int shelterPawnNear = 8, shelterMissing = -17, shelterPawnFar = 6;
    static constexpr int dangerPerAttacker = 3, dangerCap = 120;
    static constexpr int tempo = 2;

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
            return MoveGen::get_pawn_attacks(color, sq);
        case 1:
            return MoveGen::get_knight_attacks(sq);
        case 2:
            return MoveGen::get_bishop_attacks(sq, occupied);
        case 3:
            return MoveGen::get_rook_attacks(sq, occupied);
        case 4:
            return MoveGen::get_bishop_attacks(sq, occupied) |
                   MoveGen::get_rook_attacks(sq, occupied);
        default:
            return MoveGen::get_king_attacks(sq);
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
                    mg += sign * connectedMg;
                    eg += sign * connectedEg;
                }

                // Phalanx: adjacent friendly pawn on the same rank.
                if (is_phalanx_pawn(pawns, sq))
                {
                    mg += sign * phalanxMg;
                    eg += sign * phalanxEg;
                }

                // Passed pawn: no enemy pawn on its file
                // or either adjacent file in front of it.
                if (!(enemyPawns & passedMask[color][sq]))
                {
                    mg += sign * passedMg[relativeRank];
                    eg += sign * passedEg[relativeRank];

                    // A supported passer is more difficult to stop.
                    if (info[color].pawnAttacks & bit)
                    {
                        mg += sign * supportedPasserMg;
                        eg += sign * supportedPasserEg;
                    }

                    // Reward a clear route to promotion. passedMask already
                    // contains every forward square on this file, so reuse it
                    // instead of rebuilding the same ray for every passer.
                    const U64 frontFile = passedMask[color][sq] & file_mask(file);
                    if (!(frontFile & occupied))
                    {
                        mg += sign * clearPathMg;
                        eg += sign * clearPathEg;
                    }

                    // A passer blockaded by an enemy piece is much less dangerous.
                    const int stopSq = color == WHITE ? sq + 8 : sq - 8;
                    if (stopSq >= 0 && stopSq < 64 &&
                        (board.occ[enemy] & square_bb(stopSq)))
                    {
                        mg -= sign * (passedMg[relativeRank] / 4);
                        eg -= sign * (passedEg[relativeRank] / 4);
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

                    mg += sign * mobility * mobilityMg[type];
                    eg += sign * mobility * mobilityEg[type];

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
                            mg += sign * (type == 1 ? knightOutpostMg : bishopOutpostMg);
                            eg += sign * (type == 1 ? knightOutpostEg : bishopOutpostEg);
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
                    mg += sign * rookSeventhMg;
                    eg += sign * rookSeventhEg;
                }
            }

            const U64 bishops = board.pieces[color == WHITE ? W_B : B_B];
            if (bit_count(bishops) >= 2)
            {
                mg += sign * bishopPairMg;
                eg += sign * bishopPairEg;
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
        U64 zone = MoveGen::get_king_attacks(kingSq);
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
        const int kingSq = MoveGen::find_king_sq(board, color);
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

                if (r1 >= 0 && r1 < 8 && (ownPawns & square_bb(r1 * 8 + f))) shelter += shelterPawnNear;
                else if (r1 >= 0 && r1 < 8) shelter += shelterMissing;

                if (r2 >= 0 && r2 < 8 && (ownPawns & square_bb(r2 * 8 + f))) shelter += shelterPawnFar;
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
            danger = (attackUnits * attackUnits) / 4 + attackers * dangerPerAttacker;
            if (!enemyHasQueen) danger /= 2;
            if (danger > dangerCap) danger = dangerCap;
        }

        return shelter - danger;
    }

    //-----------------------------------------
    // INIT
    //-----------------------------------------

    // MoveGen::init_movegen() must have run before evaluate(), because attack generation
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

        // Piece-square tables use a1=0 indexing.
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

        return (board.stm == WHITE ? score : -score) + tempo;
    }
} // namespace Saherator::Eval
