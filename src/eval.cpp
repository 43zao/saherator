#include "eval.h"
#include "movegen.h"
#include "utils.h"
#include <algorithm>
#include <array>
#include <cstdlib>

namespace Saherator::Eval
{
    // =========================================
    // TUNED PIECE-SQUARE TABLES
    // =========================================

    // square indices start at a1 = 0
    static constexpr int mgPawnTable[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        -27, -24, -25, -21, -24, 5, 17, -27,
        -24, -25, -21, -21, -17, -15, 10, -22,
        -25, -19, -5, 0, 3, 4, 2, -27,
        -15, 3, -5, 14, 11, 4, 2, -20,
        -12, 1, 31, 20, 44, 66, 27, -31,
        99, 133, 72, 88, 76, 120, 0, -15,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    static constexpr int egPawnTable[64] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        30, 23, 10, 4, 14, 17, 6, 15,
        24, 15, 9, 14, 10, 11, 1, 4,
        29, 30, 5, 2, 1, 5, 13, 8,
        49, 38, 22, -2, 8, 12, 24, 20,
        86, 72, 53, 23, 9, 19, 54, 46,
        125, 124, 137, 95, 92, 100, 152, 128,
        0, 0, 0, 0, 0, 0, 0, 0
    };

    static constexpr int mgKnightTable[64] = {
        -86, -13, -35, -17, -3, 7, -17, -15,
        -18, -17, -2, 13, 13, 20, -19, 15,
        -14, 0, 6, 13, 33, 13, 25, -3,
        8, 6, 19, 14, 22, 23, 14, 3,
        -3, 15, 32, 35, 14, 55, 19, 39,
        -1, 40, 33, 59, 81, 102, 56, 4,
        -29, -20, 45, 48, 35, 58, 19, -3,
        -157, -86, -9, -26, 66, -90, -11, -105
    };

    static constexpr int egKnightTable[64] = {
        -35, -36, -15, -12, -16, -14, -40, -54,
        -31, -5, -6, -9, -12, -12, -2, -52,
        -5, -7, -6, 10, 8, -9, -18, -33,
        -4, 11, 13, 25, 25, 17, 16, -17,
        13, 16, 20, 36, 24, 17, 9, -3,
        -8, 5, 14, 10, -5, -10, 11, -28,
        4, 11, 4, 15, 11, -18, -5, -49,
        -44, -22, 17, 8, -1, -13, -48, -91
    };

    static constexpr int mgBishopTable[64] = {
        -42, 8, -11, -13, -12, -12, -23, -28,
        6, 3, 21, -5, 5, 22, 25, 12,
        -16, 8, 9, 6, 4, 13, 18, 15,
        -3, 6, 3, 20, 18, -8, 0, 15,
        -4, 0, 5, 42, 11, 13, -5, -17,
        9, 26, 37, 14, 34, 56, 33, 12,
        -28, 1, 3, -6, 9, 30, -11, -55,
        -22, 0, -69, -51, -21, -51, 3, 8
    };

    static constexpr int egBishopTable[64] = {
        -29, -24, -18, -9, -12, -11, -22, -2,
        -22, -24, -19, -4, -1, -13, -14, -44,
        0, -3, 9, 3, 20, 2, -14, -15,
        -9, 9, 11, 11, 3, 7, -8, -21,
        16, 8, 8, 9, 3, 1, 7, 3,
        -2, -1, 1, 3, -3, 12, -2, -2,
        5, 12, 8, 1, 4, -10, 9, -10,
        5, -6, 15, 20, 6, 19, -11, -4
    };

    static constexpr int mgRookTable[64] = {
        4, 11, 11, 15, 20, 12, -9, 8,
        -14, 7, -9, -4, 4, 9, 3, -54,
        -25, -15, -5, -10, 4, 3, 12, -7,
        -20, -9, -13, 9, 0, -14, 14, -7,
        2, 1, 18, 47, 19, 28, 3, 5,
        8, 51, 21, 39, 51, 50, 76, 43,
        17, 18, 39, 55, 60, 75, 52, 47,
        50, 44, 43, 45, 62, 18, 44, 65
    };

    static constexpr int egRookTable[64] = {
        6, 8, 13, 15, 3, 7, 6, -26,
        -4, 7, 20, 20, 7, 1, -2, -5,
        16, 20, 23, 21, 14, 8, 5, -5,
        38, 49, 41, 30, 28, 35, 23, 18,
        45, 49, 46, 31, 39, 37, 48, 32,
        51, 44, 51, 37, 36, 37, 28, 32,
        20, 19, 15, 11, 7, 10, 17, 12,
        15, 32, 29, 35, 26, 36, 41, 32
    };

    static constexpr int mgQueenTable[64] = {
        8, -1, 7, 12, 6, -22, -49, -55,
        -24, 6, 15, 14, 16, 20, 2, -9,
        3, 7, 4, 0, -1, 0, 4, -12,
        5, -13, 7, -4, -2, -6, -2, -9,
        -4, 3, 2, -2, -3, -6, -12, -3,
        2, 10, 3, 10, 29, 57, 48, 33,
        -2, -23, 15, -8, -23, 46, 30, 57,
        -5, 7, 20, 4, 46, 49, 44, 54
    };

    static constexpr int egQueenTable[64] = {
        -39, -17, -28, -29, -23, -22, -25, -43,
        -27, -22, -27, -22, -9, -27, -32, -37,
        -5, -10, 9, 2, 16, 20, 5, 6,
        8, 30, 22, 56, 26, 44, 41, 27,
        28, 38, 30, 49, 63, 66, 76, 36,
        0, 30, 36, 48, 48, 47, 21, 21,
        7, 44, 47, 54, 64, 39, 34, 11,
        6, 22, 24, 24, 18, 18, 15, 15
    };

    static constexpr int mgKingTable[64] = {
        -21, 21, 6, -64, 8, -42, 25, 0,
        0, 9, -26, -54, -17, -21, 12, -1,
        -21, 0, -17, -35, -39, -35, -19, -31,
        -50, -12, -21, -40, -34, -60, -29, -41,
        -17, -26, -15, -35, -30, -30, -18, -35,
        -5, 22, 1, -16, -16, 5, 14, -16,
        29, 3, -15, -3, 0, 3, -27, -32,
        -62, 26, 16, -8, -51, -27, 2, 10
    };

    static constexpr int egKingTable[64] = {
        -41, -47, -31, -22, -51, -23, -48, -65,
        -27, -18, -7, 2, -8, -7, -19, -38,
        -25, -11, 8, 13, 13, 8, -3, -20,
        -15, 9, 26, 34, 33, 30, 12, -10,
        7, 29, 39, 41, 49, 50, 47, 1,
        15, 39, 48, 50, 55, 62, 50, 11,
        -14, 20, 37, 39, 48, 53, 55, -1,
        -55, -18, -9, 13, 14, 26, 8, -42
    };

    // =========================================
    // EVALUATION WEIGHTS
    // =========================================

    static constexpr int passedMg[8] = {
        0, 4, 4, 8, 25, 56, 80, 0
    };

    static constexpr int passedEg[8] = {
        0, 0, 6, 34, 58, 97, 85, 0
    };

    static constexpr int mobilityMg[6] = {0, 4, 2, 3, 1, 0};
    static constexpr int mobilityEg[6] = {0, 2, 3, 3, 5, 0};

    // extra penalty for each missing square below the mobility target
    static constexpr int mobilityTarget[6] = {0, 4, 5, 5, 0, 0};
    static constexpr int restrictedMg[6] = {0, 2, 3, 0, 0, 0};
    static constexpr int restrictedEg[6] = {0, 8, 6, 5, 0, 0};

    struct MobilityScore
    {
        int mg, eg;
    };

    // a queen can reach at most 27 squares
    static constexpr auto mobilityScores = []
    {
        std::array<std::array<MobilityScore, 28>, 5> scores{};
        for (int type = W_N; type <= W_Q; ++type)
        {
            for (int n = 0; n <= 27; ++n)
            {
                const int missing = std::max(0, mobilityTarget[type] - n);
                scores[type][n] = {n * mobilityMg[type] - missing * restrictedMg[type],
                                   n * mobilityEg[type] - missing * restrictedEg[type]};
            }
        }
        return scores;
    }();

    static constexpr int kingAttackWeight[6] = {1, 2, 2, 3, 5, 0};

    // middlegame and endgame weights

    static constexpr int doubledMg = 12, doubledEg = 18;
    static constexpr int isolatedMg = 13, isolatedEg = 9;
    static constexpr int connectedMg = 18, connectedEg = 4;
    static constexpr int phalanxMg = 5, phalanxEg = 1;
    static constexpr int phalanxRankMg = 5, phalanxRankEg = 8;
    static constexpr int advancedPawnMg = 11, advancedPawnEg = -4;
    static constexpr int supportedPasserMg = 20, supportedPasserEg = 2;
    static constexpr int loosePieceMg = 10, loosePieceEg = 17;
    static constexpr int loosePawnMg = 8, loosePawnEg = 34;
    static constexpr int threatMg = 30, threatEg = 12;
    static constexpr int pawnThreatMg = 41, pawnThreatEg = 30;
    static constexpr int minorThreatMg = 9, minorThreatEg = 13;
    static constexpr int rookThreatMg = 12, rookThreatEg = 20;
    static constexpr int clearPathMg = 2, clearPathEg = 21;
    static constexpr int knightOutpostMg = 23, knightOutpostEg = 16;
    static constexpr int bishopOutpostMg = 23, bishopOutpostEg = 12;
    static constexpr int rookOpenMg = 28, rookOpenEg = 4;
    static constexpr int rookSemiOpenMg = 11, rookSemiOpenEg = 15;
    static constexpr int rookSeventhMg = 4, rookSeventhEg = 37;
    static constexpr int bishopOwnPawnMg = -6, bishopOwnPawnEg = -6;
    static constexpr int bishopEnemyPawnMg = -3, bishopEnemyPawnEg = 1;
    static constexpr int bishopPairMg = 27, bishopPairEg = 55;
    static constexpr int shelterPawnNear = 8, shelterMissing = -17, shelterPawnFar = 6;
    static constexpr int overloadedMg = 23, overloadedEg = 18;
    static constexpr int knightCheckMg = 35, rookCheckMg = 48;
    static constexpr int bishopCheckMg = 9, bishopCheckEg = 14;
    static constexpr int queenCheckMg = 20, queenCheckEg = 32;
    static constexpr int ringPressureMg = 19, weakSquareMg = 5;
    static constexpr int dangerPerAttacker = 3, dangerCap = 120;
    static constexpr int tempo = 4;

    static constexpr const int *mgPestoTable[6] = {
        mgPawnTable,
        mgKnightTable,
        mgBishopTable,
        mgRookTable,
        mgQueenTable,
        mgKingTable
    };

    static constexpr const int *egPestoTable[6] = {
        egPawnTable,
        egKnightTable,
        egBishopTable,
        egRookTable,
        egQueenTable,
        egKingTable
    };

    int mgTable[12][64];
    int egTable[12][64];

    // =========================================
    // POSITIONAL DATA AND ATTACK TABLES
    // =========================================

    // phase increments by piece type (pawn, knight, bishop, rook, queen, king)
    static constexpr int gamePhaseInc[6] = {0, 1, 1, 2, 4, 0};

    static constexpr int MAX_PHASE = 24;
    static constexpr U64 DARK_SQUARES = 0xAA55AA55AA55AA55ULL;

    static U64 passedMask[2][64];

    struct KingZone
    {
        U64 attacks;
        U64 firstRank;
        U64 secondRank;
    };

    static KingZone kingZones[2][64];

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
        case W_P:
            return MoveGen::get_pawn_attacks(color, sq);
        case W_N:
            return MoveGen::get_knight_attacks(sq);
        case W_B:
            return MoveGen::get_bishop_attacks(sq, occupied);
        case W_R:
            return MoveGen::get_rook_attacks(sq, occupied);
        case W_Q:
            return MoveGen::get_bishop_attacks(sq, occupied) |
                   MoveGen::get_rook_attacks(sq, occupied);
        default:
            return MoveGen::get_king_attacks(sq);
        }
    }

    // =========================================
    // PAWN STRUCTURE
    // =========================================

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

    struct PawnEntry
    {
        U64 white, black;
        U64 passers;
        int mg, eg;
    };

    static constexpr int PAWN_BITS = 11;

    static PawnEntry score_pawns(const Board &board, const U64 pawnAttacks[2])
    {
        PawnEntry entry{board.pieces[W_P], board.pieces[B_P], 0, 0, 0};
        int &mg = entry.mg;
        int &eg = entry.eg;

        for (int color = WHITE; color <= BLACK; ++color)
        {
            const int sign = color == WHITE ? 1 : -1;
            const U64 pawns = color == WHITE ? entry.white : entry.black;
            const U64 enemyPawns = color == WHITE ? entry.black : entry.white;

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
                const U64 bit = square_bb(sq);

                // pawns do not affect the game phase
                mg += sign * mgTable[color][sq];
                eg += sign * egTable[color][sq];

                // pawn defended by another friendly pawn
                if (pawnAttacks[color] & bit)
                {
                    mg += sign * connectedMg;
                    eg += sign * connectedEg;
                }

                const int relativeRank = color == WHITE ? sq >> 3 : 7 - (sq >> 3);
                if (relativeRank >= 5)
                {
                    mg += sign * 11;
                    eg -= sign * 4;
                }

                // phalanx - friendly pawn on an adjacent file and the same rank
                if (is_phalanx_pawn(pawns, sq))
                {
                    const int advance = std::max(0, relativeRank - 2);
                    mg += sign * (phalanxMg + advance * phalanxRankMg);
                    eg += sign * (phalanxEg + advance * phalanxRankEg);
                }

                // no enemy pawns ahead on this file or either adjacent file
                if (!(enemyPawns & passedMask[color][sq]))
                {
                    entry.passers |= bit;
                    mg += sign * passedMg[relativeRank];
                    eg += sign * passedEg[relativeRank];

                    // supported passer
                    if (pawnAttacks[color] & bit)
                    {
                        mg += sign * supportedPasserMg;
                        eg += sign * supportedPasserEg;
                    }
                }
            }
        }
        return entry;
    }

    inline void evaluate_pawns(const Board &board, const U64 pawnAttacks[2], int &mg, int &eg)
    {
        // an empty entry also works for positions without pawns
        static thread_local PawnEntry table[1 << PAWN_BITS] = {};
        const U64 white = board.pieces[W_P];
        const U64 black = board.pieces[B_P];
        const U64 hash = pawn_key(board);
        PawnEntry &entry = table[hash >> (64 - PAWN_BITS)];
        if (entry.white != white || entry.black != black)
            entry = score_pawns(board, pawnAttacks);

        mg += entry.mg;
        eg += entry.eg;

        // check the path and blocker even on a pawn hash hit
        U64 passers = entry.passers;
        while (passers)
        {
            const int sq = pop_lsb(passers);
            const Color color = (white & square_bb(sq)) ? WHITE : BLACK;
            const int sign = color == WHITE ? 1 : -1;
            const U64 frontFile = passedMask[color][sq] & file_mask(sq & 7);
            if (!(frontFile & board.occ[BOTH]))
            {
                mg += sign * clearPathMg;
                eg += sign * clearPathEg;
            }

            const int stopSq = sq + sign * 8;

            // king distances change even when the pawn structure stays the same
            const int rank = color == WHITE ? sq >> 3 : 7 - (sq >> 3);
            if (rank >= 3 && rank < 7)
            {
                const auto distance = [stopSq](int king)
                {
                    return std::max(std::abs((king & 7) - (stopSq & 7)), std::abs(king / 8 - stopSq / 8));
                };
                const int own = distance(MoveGen::find_king_sq(board, color));
                const int enemy = distance(MoveGen::find_king_sq(board, opposite(color)));
                eg += sign * (rank - 2) * (4 * enemy - 3 * own - 2);
            }

            if (stopSq >= 0 && stopSq < 64 && (board.occ[color ^ 1] & square_bb(stopSq)))
            {
                mg -= sign * (passedMg[rank] / 4);
                eg -= sign * (passedEg[rank] / 4);
            }
        }
    }

    // =========================================
    // ROOK AND BISHOP EVALUATION
    // =========================================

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

    // one bishop per side on opposite-coloured squares, no other pieces except kings and pawns
    inline bool is_opposite_bishop_ending(const Board &board)
    {
        const U64 others =
            board.pieces[W_N] | board.pieces[B_N] |
            board.pieces[W_R] | board.pieces[B_R] |
            board.pieces[W_Q] | board.pieces[B_Q];

        if (others) return false;

        const U64 whiteBishops = board.pieces[W_B];
        const U64 blackBishops = board.pieces[B_B];

        if (bit_count(whiteBishops) != 1 || bit_count(blackBishops) != 1) return false;

        const bool whiteOnDark = (whiteBishops & DARK_SQUARES) != 0;
        const bool blackOnDark = (blackBishops & DARK_SQUARES) != 0;

        return whiteOnDark != blackOnDark;
    }

    // =========================================
    // KING SHELTER AND KING DANGER
    // =========================================

    static KingZone king_zone(int sq, Color side)
    {
        // the king's file and adjacent files, clipped at the board edges
        const U64 king = square_bb(sq);
        const U64 first = MoveGen::get_pawn_attacks(side, sq) |
                          (side == WHITE ? king << 8 : king >> 8);
        const U64 second = side == WHITE ? first << 8 : first >> 8;
        return {MoveGen::get_king_attacks(sq) | second, first, second};
    }

    inline int shelter_score(const Board &board, Color side)
    {
        if (!board.pieces[side == WHITE ? B_Q : W_Q]) return 0;

        const KingZone &zone = kingZones[side][MoveGen::find_king_sq(board, side)];
        const U64 pawns = board.pieces[side == WHITE ? W_P : B_P];
        return bit_count(zone.firstRank & pawns) * shelterPawnNear +
               bit_count(zone.firstRank & ~pawns) * shelterMissing +
               bit_count(zone.secondRank & pawns) * shelterPawnFar;
    }

    // =========================================
    // PIECE ACTIVITY AND KING ATTACKS
    // =========================================

    struct KingAttack
    {
        int attackers = 0;
        int units = 0;

        void add(int type, int hits)
        {
            attackers += hits != 0;
            units += (hits != 0) * (kingAttackWeight[type] + hits - 1);
        }

        int danger(bool hasQueen) const
        {
            if (attackers < 2) return 0;
            int score = units * units / 4 + attackers * dangerPerAttacker;
            if (!hasQueen) score /= 2;
            return std::min(score, dangerCap);
        }
    };

    struct AttacksByPiece
    {
        U64 knights = 0, bishops = 0, rooks = 0, queens = 0;
        U64 all = 0, twice = 0;

        void add(U64 attacks)
        {
            // check for overlap before adding the current piece
            twice |= all & attacks;
            all |= attacks;
        }
    };

    // count each type of safe check once, regardless of how many squares allow it
    template<Color side>
    inline void score_king_pressure(const Board &board, const AttacksByPiece &us,
                                    const AttacksByPiece &them, int &mg, int &eg)
    {
        constexpr int sign = side == WHITE ? 1 : -1;
        const int king = MoveGen::find_king_sq(board, opposite(side));
        const U64 ring = MoveGen::get_king_attacks(king);

        // undefended, or defended only by the king or queen
        const U64 weak = ~them.all | (~them.twice & (ring | them.queens));
        // on a defended square we need another attacker to support the checking piece
        const U64 safe = ~board.occ[side] & (~them.all | (weak & us.twice));
        const U64 rook = MoveGen::get_rook_attacks(king, board.occ[BOTH]);
        const U64 bishop = MoveGen::get_bishop_attacks(king, board.occ[BOTH]);

        const bool knightCheck = (safe & us.knights & MoveGen::get_knight_attacks(king)) != 0;
        const bool bishopCheck = (safe & us.bishops & bishop) != 0;
        const bool rookCheck = (safe & us.rooks & rook) != 0;
        const bool queenCheck = (safe & us.queens & (bishop | rook)) != 0;
        const int pressure = bit_count(us.twice & ring);
        const int exposed = bit_count(us.all & weak & ring);

        mg += sign * (knightCheckMg * knightCheck + bishopCheckMg * bishopCheck +
                      rookCheckMg * rookCheck + queenCheckMg * queenCheck +
                      ringPressureMg * pressure + weakSquareMg * exposed);
        eg += sign * (bishopCheckEg * bishopCheck + queenCheckEg * queenCheck);
    }

    template<Color side>
    inline void score_threats(const Board &board, const U64 pawnAttacks[2], const AttacksByPiece &us,
                              const AttacksByPiece &them, int &mg, int &eg)
    {
        constexpr int sign = side == WHITE ? 1 : -1;
        constexpr int enemy = side == WHITE ? B_P : W_P;
        const U64 targets = board.occ[opposite(side)] & ~board.pieces[enemy + W_K];
        const U64 pieces = targets & ~board.pieces[enemy + W_P];
        const U64 queen = board.pieces[enemy + W_Q];
        const U64 major = board.pieces[enemy + W_R] | queen;

        // count each target once per bonus, even if several pieces attack it
        const U64 hanging = us.all & ~them.all & targets;
        const U64 cheaper = ((us.knights | us.bishops) & major) | (us.rooks & queen);
        const U64 weak = pieces & ~pawnAttacks[opposite(side)];

        const int overloaded = bit_count(us.twice & weak & ~them.twice);
        const int loose = bit_count(hanging & pieces);
        const int loosePawns = bit_count(hanging & ~pieces);
        const int threats = bit_count(cheaper);
        const int pawnThreats = bit_count(pawnAttacks[side] & pieces);
        const int minorThreats = bit_count((us.knights | us.bishops) & weak);
        const int rookThreats = bit_count(us.rooks & weak);

        mg += sign * overloadedMg * overloaded;
        eg += sign * overloadedEg * overloaded;
        mg += sign * (pawnThreatMg * pawnThreats + minorThreatMg * minorThreats + rookThreatMg * rookThreats);
        eg += sign * (pawnThreatEg * pawnThreats + minorThreatEg * minorThreats + rookThreatEg * rookThreats);
        mg += sign * (loosePieceMg * loose + loosePawnMg * loosePawns + threatMg * threats);
        eg += sign * (loosePieceEg * loose + loosePawnEg * loosePawns + threatEg * threats);
    }

    // =========================================
    // PIECE SCORING
    // =========================================

    // reuse piece attacks for mobility, threats and king danger
    template<Color side, int type>
    inline void score_pieces(const Board &board, U64 pawnSupport, U64 mobile, U64 zone,
                             KingAttack &attack, AttacksByPiece &map, int &mg, int &eg, int &phase)
    {
        constexpr int offset = side == WHITE ? W_P : B_P;
        constexpr int sign = side == WHITE ? 1 : -1;

        // the board groups pieces by color, the tables pair both colors by type
        constexpr int tableIndex = 2 * type + side;
        U64 pieces = board.pieces[offset + type];

        // only consider pawns attacking the enemy king zone
        if constexpr (type == W_P)
            pieces &= MoveGen::pawn_attacks(zone, side == WHITE ? BLACK : WHITE);

        while (pieces)
        {
            const int sq = pop_lsb(pieces);
            if constexpr (type != W_P)
            {
                mg += sign * mgTable[tableIndex][sq];
                eg += sign * egTable[tableIndex][sq];
                phase += gamePhaseInc[type];
            }

            if constexpr (type != W_K)
            {
                const U64 attacks = attacks_from(type, sq, board.occ[BOTH], side);
                attack.add(type, bit_count(attacks & zone));

                if constexpr (type != W_P)
                {
                    map.add(attacks);
                    if constexpr (type == W_N) map.knights |= attacks;
                    if constexpr (type == W_B) map.bishops |= attacks;
                    if constexpr (type == W_R) map.rooks |= attacks;
                    if constexpr (type == W_Q) map.queens |= attacks;
                    const auto &mobility = mobilityScores[type][bit_count(attacks & mobile)];
                    mg += sign * mobility.mg;
                    eg += sign * mobility.eg;
                }
            }

            if constexpr (type == W_B)
            {
                // pawns on the bishop's colour restrict its diagonals
                constexpr int enemy = side == WHITE ? B_P : W_P;
                const U64 squares = (square_bb(sq) & DARK_SQUARES) ? DARK_SQUARES : ~DARK_SQUARES;
                const int friendly = bit_count(squares & board.pieces[offset + W_P]);
                const int opposing = bit_count(squares & board.pieces[enemy]);
                mg += sign * (friendly * bishopOwnPawnMg + opposing * bishopEnemyPawnMg);
                eg += sign * (friendly * bishopOwnPawnEg + opposing * bishopEnemyPawnEg);
            }

            if constexpr (type == W_N || type == W_B)
            {
                const int rank = side == WHITE ? sq >> 3 : 7 - (sq >> 3);
                const U64 enemyPawns = board.pieces[side == WHITE ? B_P : W_P];
                // only enemy pawns ahead on adjacent files can challenge the outpost
                const U64 challengers = passedMask[side][sq] & ~file_mask(sq & 7);
                if (rank >= 3 && rank <= 5 && (pawnSupport & square_bb(sq)) &&
                    !(enemyPawns & challengers))
                {
                    mg += sign * (type == W_N ? knightOutpostMg : bishopOutpostMg);
                    eg += sign * (type == W_N ? knightOutpostEg : bishopOutpostEg);
                }
            }
        }
    }

    template<Color side>
    inline void evaluate_side(const Board &board, const U64 pawnAttacks[2], AttacksByPiece &map,
                              int &mg, int &eg, int &phase)
    {
        constexpr Color enemy = side == WHITE ? BLACK : WHITE;
        const U64 zone = kingZones[enemy][MoveGen::find_king_sq(board, enemy)].attacks;
        const U64 mobile = ~(board.occ[side] | pawnAttacks[enemy]);
        const U64 support = pawnAttacks[side];
        KingAttack attack;
        // the pawn attack mask counts as one source, even for two pawns
        map.all = support;

        score_pieces<side, W_P>(board, support, mobile, zone, attack, map, mg, eg, phase);
        score_pieces<side, W_N>(board, support, mobile, zone, attack, map, mg, eg, phase);
        score_pieces<side, W_B>(board, support, mobile, zone, attack, map, mg, eg, phase);
        score_pieces<side, W_R>(board, support, mobile, zone, attack, map, mg, eg, phase);
        score_pieces<side, W_Q>(board, support, mobile, zone, attack, map, mg, eg, phase);
        score_pieces<side, W_K>(board, support, mobile, zone, attack, map, mg, eg, phase);

        map.add(MoveGen::get_king_attacks(MoveGen::find_king_sq(board, side)));
        const bool hasQueen = board.pieces[side == WHITE ? W_Q : B_Q] != 0;
        mg += (side == WHITE ? 1 : -1) * attack.danger(hasQueen);
    }

    // =========================================
    // EVALUATION INITIALIZATION
    // =========================================

    // evaluate() requires the attack tables from MoveGen::init_movegen()
    void init_eval()
    {
        for (int sq = 0; sq < 64; ++sq)
        {
            const int file = sq & 7;
            const int rank = sq >> 3;

            kingZones[WHITE][sq] = king_zone(sq, WHITE);
            kingZones[BLACK][sq] = king_zone(sq, BLACK);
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

        // a1 = 0, mirror the ranks for black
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

    // =========================================
    // POSITION EVALUATION
    // =========================================

    int evaluate(const Board &board)
    {
        int mg = 0;
        int eg = 0;
        int phase = 0;

        const U64 pawnAttacks[2] = {
            MoveGen::pawn_attacks(board.pieces[W_P], WHITE),
            MoveGen::pawn_attacks(board.pieces[B_P], BLACK)
        };

        evaluate_pawns(board, pawnAttacks, mg, eg);
        AttacksByPiece white, black;
        evaluate_side<WHITE>(board, pawnAttacks, white, mg, eg, phase);
        evaluate_side<BLACK>(board, pawnAttacks, black, mg, eg, phase);
        score_king_pressure<WHITE>(board, white, black, mg, eg);
        score_king_pressure<BLACK>(board, black, white, mg, eg);
        score_threats<WHITE>(board, pawnAttacks, white, black, mg, eg);
        score_threats<BLACK>(board, pawnAttacks, black, white, mg, eg);
        // promotions can leave more material on the board than in startpos
        phase = std::min(phase, MAX_PHASE);

        evaluate_rooks_and_bishops(board, mg, eg);

        // reduce the endgame score by 25% for opposite-coloured bishops
        if (is_opposite_bishop_ending(board)) eg = eg * 3 / 4;

        // pawn shelter only affects the middlegame score
        mg += shelter_score(board, WHITE);
        mg -= shelter_score(board, BLACK);

        // return the score from the side to move's perspective and add tempo
        const int score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;

        return (board.stm == WHITE ? score : -score) + tempo;
    }

} // namespace Saherator::Eval
