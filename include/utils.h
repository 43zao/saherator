#pragma once
#include <cstdint>
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>
#ifdef _MSC_VER
#include <intrin.h>
#endif

// Shared types, board masks, move encoding and bitboard operations.

namespace Saherator
{
    // =========================================
    // TYPES AND INTEGER PARSING
    // =========================================

    using U64 = std::uint64_t;
    using U32 = std::uint32_t;
    using U16 = std::uint16_t;
    using U8 = std::uint8_t;
    using S64 = std::int64_t;
    using S32 = std::int32_t;
    using S16 = std::int16_t;
    using S8 = std::int8_t;
    using Move = U32;

    template<typename T>
    inline bool parse_integer(std::string_view token, T &value)
    {
        if (token.empty()) return false;

        const char *end = token.data() + token.size();
        const auto result = std::from_chars(token.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end;
    }

    // =========================================
    // PIECES AND BOARD CONSTANTS
    // =========================================

    enum Color : int
    {
        WHITE = 0,
        BLACK = 1,
        BOTH = 2
    };
    enum Piece : int
    {
        EMPTY = 0xFF,
        W_P = 0, W_N = 1, W_B = 2, W_R = 3, W_Q = 4, W_K = 5,
        B_P = 6, B_N = 7, B_B = 8, B_R = 9, B_Q = 10, B_K = 11
    };

    constexpr auto STARTFEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

    constexpr U64 FILE_A = 0x0101010101010101ULL;
    constexpr U64 FILE_B = FILE_A << 1;
    constexpr U64 FILE_C = FILE_A << 2;
    constexpr U64 FILE_D = FILE_A << 3;
    constexpr U64 FILE_E = FILE_A << 4;
    constexpr U64 FILE_F = FILE_A << 5;
    constexpr U64 FILE_G = FILE_A << 6;
    constexpr U64 FILE_H = FILE_A << 7;

    constexpr U64 RANK_1 = 0x00000000000000FFULL;
    constexpr U64 RANK_2 = RANK_1 << (8 * 1);
    constexpr U64 RANK_3 = RANK_1 << (8 * 2);
    constexpr U64 RANK_4 = RANK_1 << (8 * 3);
    constexpr U64 RANK_5 = RANK_1 << (8 * 4);
    constexpr U64 RANK_6 = RANK_1 << (8 * 5);
    constexpr U64 RANK_7 = RANK_1 << (8 * 6);
    constexpr U64 RANK_8 = RANK_1 << (8 * 7);

    // castling bits

    constexpr U8 CASTLE_WK = 1;
    constexpr U8 CASTLE_WQ = 2;
    constexpr U8 CASTLE_BK = 4;
    constexpr U8 CASTLE_BQ = 8;

    // =========================================
    // MOVE ENCODING
    // =========================================

    constexpr unsigned FLAGS_MASK = 0x1F;   // 5 bits
    constexpr unsigned PIECE_MASK = 0xF;    // 4 bits for piece index (0..11)
    constexpr unsigned SQ_MASK = 0x3F;      // 6 bits for squares (0..63)
    constexpr unsigned CAP_NONE = 0xF;      // encoded "no capture" value (4 bits)

    // move flags bitmask (in 20..24)

    constexpr U32 MF_CAPTURE = 1 << 0;
    constexpr U32 MF_EP = 1 << 1;
    constexpr U32 MF_CASTLE = 1 << 2;
    constexpr U32 MF_PAWN2 = 1 << 3;
    constexpr U32 MF_PROMO = 1 << 4;

    // pack move:
    // from(0..5) | to(6..11) | piece(12..15) | captured(16..19) | flags(20..24)
    // in case of pawn promotion, the piece bits represent the promotion target,
    // while the pawn move is implicit
    constexpr Move encode_move(int from, int to, int piece, int captured, U32 flags)
    {
        const U32 f = from & SQ_MASK;
        const U32 t = (to & SQ_MASK) << 6;
        const U32 p = (piece & PIECE_MASK) << 12;
        const U32 cap = (captured == EMPTY ? CAP_NONE : captured & PIECE_MASK) << 16;
        const U32 fl = (flags & FLAGS_MASK) << 20;
        return f | t | p | cap | fl;
    }

    constexpr int move_from(Move m) { return m & SQ_MASK; }
    constexpr int move_to(Move m) { return (m >> 6) & SQ_MASK; }
    constexpr int move_piece(Move m) { return (m >> 12) & PIECE_MASK; }
    constexpr int move_captured(Move m)
    {
        const int captured = (m >> 16) & PIECE_MASK;
        return captured == CAP_NONE ? EMPTY : captured;
    }
    constexpr int move_flags(Move m) { return (m >> 20) & FLAGS_MASK; }

    // UCI coordinate notation, including the promotion suffix and null move
    inline std::string move_to_string(Move move)
    {
        if (!move) return "0000";
        const int from = move_from(move);
        const int to = move_to(move);
        std::string result;
        result += static_cast<char>('a' + (from & 7));
        result += static_cast<char>('1' + (from >> 3));
        result += static_cast<char>('a' + (to & 7));
        result += static_cast<char>('1' + (to >> 3));
        if (move_flags(move) & MF_PROMO)
        {
            result += "pnbrqk"[move_piece(move) % 6];
        }
        return result;
    }

    // =========================================
    // RANDOM NUMBERS AND BITBOARD OPERATIONS
    // =========================================

    inline U64 rand64()
    {
        static U64 state = 0xDEADBEEFCAFEBABEULL;
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return state * 2685821657736338717ULL;
    }

    inline void set_bit(U64 &bb, int square) { bb |= (1ULL << square); }
    inline void clear_bit(U64 &bb, int square) { bb &= ~(1ULL << square); }

    [[nodiscard]] inline int bit_scan_forward(U64 bb)
    {
#ifdef _MSC_VER
        unsigned long idx;
        _BitScanForward64(&idx, bb);
        return static_cast<int>(idx);
#else
        return __builtin_ctzll(bb);
#endif
    }

    [[nodiscard]] inline int pop_lsb(U64 &bb)
    {
        int idx = bit_scan_forward(bb);
        bb &= bb - 1;
        return idx;
    }

    [[nodiscard]] inline int bit_count(U64 bb)
    {
#ifdef _MSC_VER
        return static_cast<int>(__popcnt64(bb));
#else
        return __builtin_popcountll(bb);
#endif
    }

    [[nodiscard]] inline int bit_scan_reverse(U64 bb)
    {
#ifdef _MSC_VER
        unsigned long idx;
        _BitScanReverse64(&idx, bb);
        return static_cast<int>(idx);
#else
        return 63 ^ __builtin_clzll(bb);
#endif
    }

} // namespace Saherator
