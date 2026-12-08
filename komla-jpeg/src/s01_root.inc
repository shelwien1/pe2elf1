// ===== root =====
// komla-jpeg: lossless JPEG recompression, console tool. One module, no threads.
//
// Derived from Komla, https://github.com/paatai/Compress, commit 40ca78094e2fefde9dd2067aac08b829f7bcd840
// (MIT licence, Copyright (c) 2026 Komla contributors; see LICENSE): the JPEG path of its codec, with the
// PNG/BMP codec, threads, WebAssembly, training and the info/bench/pixhash commands removed.
// The .komla files it writes and reads are upstream's JPEG containers (format version 1).

#if KJ_X86
#include <cpuid.h>
#endif

namespace kj {

constexpr Arr<u8, 4> MAGIC = {'K', 'M', 'L', 'A'};
// CRC-32 tables for slicing by 8: `T[k][b]` is the CRC of byte b followed by k zero bytes.
constexpr Arr<Arr<u32, 256>, 8> CRC_TABLES = [] {
    Arr<Arr<u32, 256>, 8> t{};
    usize i = 0;
    while (i < 256) {
        u32 c = (u32)i;
        usize j = 0;
        while (j < 8) {
            c = (c & 1) != 0 ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            j += 1;
        }
        t[0][i] = c;
        i += 1;
    }
    usize k = 1;
    while (k < 8) {
        usize i = 0;
        while (i < 256) {
            u32 c = t[k - 1][i];
            t[k][i] = (c >> 8) ^ t[0][(usize)(c & 0xFF)];
            i += 1;
        }
        k += 1;
    }
    return t;
}();

u32 crc32_continue(u32 prev, Slice<u8> data);

u32 crc32(Slice<u8> data) { return crc32_continue(0, data); }

// CRC-32 of the data before (whose CRC is `prev`) followed by `data`.
u32 crc32_continue(u32 prev, Slice<u8> data) {
    const auto& t = CRC_TABLES;
    u32 crc = ~prev;
    usize nchunks = data.size() / 8;
    for (usize ci = 0; ci < nchunks; ci++) {
        const u8* c = data.data() + ci * 8;
        u32 lo = ((u32)c[0] | ((u32)c[1] << 8) | ((u32)c[2] << 16) | ((u32)c[3] << 24)) ^ crc;
        u32 hi = (u32)c[4] | ((u32)c[5] << 8) | ((u32)c[6] << 16) | ((u32)c[7] << 24);
        crc = t[7][(usize)(lo & 0xFF)] ^ t[6][(usize)((lo >> 8) & 0xFF)] ^ t[5][(usize)((lo >> 16) & 0xFF)] ^
              t[4][(usize)(lo >> 24)] ^ t[3][(usize)(hi & 0xFF)] ^ t[2][(usize)((hi >> 8) & 0xFF)] ^
              t[1][(usize)((hi >> 16) & 0xFF)] ^ t[0][(usize)(hi >> 24)];
    }
    for (usize ri = nchunks * 8; ri < data.size(); ri++) {
        u8 b = data[ri];
        crc = t[0][(usize)((crc ^ (u32)b) & 0xFF)] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

// CRC-32 of two pieces joined, from their CRCs and the length of the second (zeros appended to
// the first by squaring the one-zero-bit operator over GF(2), as zlib does).
u32 crc32_combine(u32 crc1, u32 crc2, u64 len2) {
    auto times = [](const Arr<u32, 32>& m, u32 v) -> u32 {
        u32 s = 0;
        usize i = 0;
        while (v != 0) {
            if ((v & 1) != 0) {
                s ^= m[i];
            }
            v >>= 1;
            i += 1;
        }
        return s;
    };
    auto square = [&](const Arr<u32, 32>& m) -> Arr<u32, 32> {
        Arr<u32, 32> r{};
        for (usize i = 0; i < 32; i++) {
            r[i] = times(m, m[i]);
        }
        return r;
    };
    if (len2 == 0) {
        return crc1;
    }
    Arr<u32, 32> odd{};
    odd[0] = 0xEDB88320u;
    for (usize i = 1; i < 32; i++) {
        odd[i] = (u32)1 << (i - 1);
    }
    Arr<u32, 32> even = square(odd);
    odd = square(even);
    u32 c1 = crc1;
    u64 len = len2;
    for (;;) {
        even = square(odd);
        if ((len & 1) != 0) {
            c1 = times(even, c1);
        }
        len >>= 1;
        if (len == 0) {
            break;
        }
        odd = square(even);
        if ((len & 1) != 0) {
            c1 = times(odd, c1);
        }
        len >>= 1;
        if (len == 0) {
            break;
        }
    }
    return c1 ^ crc2;
}

// AVX2/BMI2 code paths are used when the CPU has them (KOMLA_JPEG_NOAVX2 forces the SSE2 paths: a test aid).
#if KJ_X86
bool has_avx2() {
    static const bool ON = [] {
        // LZCNT (AMD: ABM): CPUID 0x80000001, ECX bit 5 (what std_detect tests for "lzcnt").
        auto has_lzcnt = []() -> bool {
            unsigned a = 0, b = 0, c = 0, d = 0;
            if (!__get_cpuid(0x80000001u, &a, &b, &c, &d)) return false;
            return ((c >> 5) & 1) != 0;
        };
        __builtin_cpu_init();
        return std::getenv("KOMLA_JPEG_NOAVX2") == nullptr && __builtin_cpu_supports("avx2") &&
               __builtin_cpu_supports("bmi") && __builtin_cpu_supports("bmi2") && has_lzcnt() &&
               __builtin_cpu_supports("popcnt");
    }();
    return ON;
}
#endif

// ----- shared by the fast and the strong model -----
constexpr u32 PROB_BITS = 15;

constexpr u32 PROB_ONE = (u32)1 << PROB_BITS;

constexpr u32 RANS_L = (u32)1 << 16;

// Symbols after which the encoder ends a rANS chunk at the next block: it holds at most one
// chunk of symbols, and the decoder starts from new states (stored at the head of each chunk,
// after the chunk's number of blocks).
constexpr usize CHUNK = (usize)1 << 18;

// Adaptive binary probability: P(0) out of 2^15, within [1, 2^15 - 1] (see `adapt_bit`).
using Bit = u16;

constexpr Bit BIT_INIT = 16384;

constexpr u8 BIT_LIMIT = 126;

// Update shift of a counted binary probability after n updates: log2(n + 2) + 1, between 4
// and 8.
constexpr Arr<u32, 128> BIT_SHIFTS = [] {
    Arr<u32, 128> r{};
    usize i = 0;
    while (i < 128) {
        u32 s = 0;
        while (((usize)1 << (s + 1)) <= i + 2) {
            s += 1;
        }
        s += 1;
        r[i] = s < 4 ? 4 : (s > 8 ? 8 : s);
        i += 1;
    }
    return r;
}();

// Targets of the update for an alphabet of n symbols: the starts of symbols up to the coded one
// move towards LO, the others towards HI, which keeps one unit of frequency for every symbol.
struct Targets {
    Arr<Arr<u16, 16>, 16> lo;
    Arr<Arr<u16, 16>, 16> hi;
};

constexpr Targets TARGETS = [] {
    Arr<Arr<u16, 16>, 16> lo{};
    Arr<Arr<u16, 16>, 16> hi{};
    usize n = 1;
    while (n < 16) {
        usize j = 1;
        while (j < 16) {
            if (j < n) {
                lo[n][j] = (u16)j;
                hi[n][j] = (u16)(PROB_ONE - (u32)(n - j));
            } else {
                lo[n][j] = (u16)PROB_ONE;
                hi[n][j] = (u16)PROB_ONE;
            }
            j += 1;
        }
        n += 1;
    }
    return Targets{lo, hi};
}();

// Lanes at or after `j` take `hi`, the others `lo`.
constexpr Arr<Arr<u16, 16>, 16> GE_MASK = [] {
    Arr<Arr<u16, 16>, 16> t{};
    usize s = 0;
    while (s < 16) {
        usize i = s;
        while (i < 16) {
            t[s][i] = 0xFFFF;
            i += 1;
        }
        s += 1;
    }
    return t;
}();

// Magnitude classes: token t >= 1 covers [BASE[t], BASE[t] + 2^LOW[t]); token 14 escapes to an
// explicit bit length.
constexpr usize NTOK = 15;

constexpr usize ESC = 14;

constexpr Arr<u32, 14> BASE = {0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96};

constexpr Arr<u32, 14> LOW = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5};

// A typical magnitude of each token (in the lower half of its range), known before the raw bits.
constexpr Arr<u16, 16> TMAG = {0, 1, 2, 3, 4, 6, 9, 13, 19, 27, 39, 55, 79, 111, 255, 255};

constexpr Arr<u8, 128> TOKEN = [] {
    Arr<u8, 128> t{};
    usize a = 1;
    while (a < 128) {
        if (a < 4) {
            t[a] = (u8)a;
        } else {
            u32 e = 32 - (u32)std::countl_zero((u32)a);
            t[a] = (u8)(4 + 2 * (e - 3) + (((u32)a >> (e - 2)) & 1));
        }
        a += 1;
    }
    return t;
}();

// Token of a magnitude (0 for zero).
KJ_INLINE usize token(u32 a) {
    if (a < 128) {
        return (usize)TOKEN[(usize)a];
    } else {
        return ESC;
    }
}

KJ_INLINE u32 bitlen(u32 v) { return 32 - lz32(v); }

// Bucket of the number of nonzero coefficients still to code.
constexpr Arr<u8, 64> REMB = [] {
    Arr<u8, 64> t{};
    usize i = 0;
    while (i < 64) {
        u8 v;
        if (i <= 1) v = 0;
        else if (i == 2) v = 1;
        else if (i == 3) v = 2;
        else if (i == 4) v = 3;
        else if (i <= 6) v = 4;
        else if (i <= 8) v = 5;
        else if (i <= 11) v = 6;
        else if (i <= 15) v = 7;
        else if (i <= 20) v = 8;
        else if (i <= 27) v = 9;
        else if (i <= 36) v = 10;
        else v = 11;
        t[i] = v;
        i += 1;
    }
    return t;
}();

constexpr usize NREM = 12;

// Bucket of the neighbours' average nonzero count.
constexpr Arr<u8, 64> NZB = [] {
    Arr<u8, 64> t{};
    usize i = 0;
    while (i < 64) {
        u8 v;
        if (i <= 4) v = (u8)i;
        else if (i <= 6) v = 5;
        else if (i <= 8) v = 6;
        else if (i <= 10) v = 7;
        else if (i <= 13) v = 8;
        else if (i <= 16) v = 9;
        else if (i <= 20) v = 10;
        else if (i <= 25) v = 11;
        else if (i <= 31) v = 12;
        else if (i <= 39) v = 13;
        else if (i <= 49) v = 14;
        else v = 15;
        t[i] = v;
        i += 1;
    }
    return t;
}();

constexpr usize NNZB = 16;

// Bucket of the magnitude estimate of an interior coefficient (about 1.45 times wider each, in
// units of 3/4 of the estimate).
constexpr Arr<u8, 341> EQ = [] {
    Arr<u8, 341> t{};
    usize i = 0;
    while (i < 341) {
        usize q = i * 3 / 4;
        u8 v;
        if (q == 0) v = 0;
        else if (q <= 2) v = 1;
        else if (q <= 5) v = 2;
        else if (q <= 8) v = 3;
        else if (q <= 12) v = 4;
        else if (q <= 18) v = 5;
        else if (q <= 26) v = 6;
        else if (q <= 38) v = 7;
        else if (q <= 55) v = 8;
        else if (q <= 80) v = 9;
        else if (q <= 115) v = 10;
        else if (q <= 170) v = 11;
        else if (q <= 250) v = 12;
        else v = 13;
        t[i] = v;
        i += 1;
    }
    return t;
}();

constexpr usize NEQ = 14;

// (format section) Zigzag position -> natural (row-major) index within an 8x8 block.
constexpr Arr<usize, 64> NATURAL = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// Positions with both frequencies nonzero, in zigzag order.
// (Rust: defined after REM8; moved up because IZE uses it.)
constexpr Arr<u8, 49> INTERIOR = [] {
    Arr<u8, 49> t{};
    usize k = 1, n = 0;
    while (k < 64) {
        usize p = NATURAL[k];
        if (p % 8 != 0 && p / 8 != 0) {
            t[n] = (u8)p;
            n += 1;
        }
        k += 1;
    }
    return t;
}();

// Zone of an interior position (index into INTERIOR) for magnitudes: its anti-diagonal (the
// last six merged), times NEQ.
constexpr Arr<u8, 49> IZE = [] {
    Arr<u8, 49> t{};
    usize i = 0;
    while (i < 49) {
        usize p = (usize)INTERIOR[i];
        usize d = p / 8 + p % 8 - 2;
        usize z = d < 7 ? d : 7;
        t[i] = (u8)(z * NEQ);
        i += 1;
    }
    return t;
}();

constexpr usize NKZ = 8;

// Bucket of the number of nonzero coefficients still to code, for magnitudes, times NKZ * NEQ.
constexpr Arr<u16, 64> REM8 = [] {
    Arr<u16, 64> t{};
    usize i = 0;
    while (i < 64) {
        usize b;
        if (i <= 1) b = 0;
        else if (i == 2) b = 1;
        else if (i == 3) b = 2;
        else if (i <= 5) b = 3;
        else if (i <= 8) b = 4;
        else if (i <= 13) b = 5;
        else if (i <= 21) b = 6;
        else b = 7;
        t[i] = (u16)(b * NKZ * NEQ);
        i += 1;
    }
    return t;
}();

constexpr usize NREM8 = 8;

// For each interior position (index into INTERIOR), the positions whose magnitude estimate it
// adds to once coded: the next ones to the right and below (weight 2), diagonally, two to the
// right and two below, and the next one on its anti-diagonal (weight 1). 0 where there is none
// (the DC slot of the estimate, which is never read).
constexpr Arr<Arr<u8, 6>, 49> FWD = [] {
    Arr<Arr<u8, 6>, 49> t{};
    usize i = 0;
    while (i < 49) {
        usize p = (usize)INTERIOR[i];
        usize r = p / 8, c = p % 8;
        if (c < 7) {
            t[i][0] = (u8)(p + 1);
        }
        if (r < 7) {
            t[i][1] = (u8)(p + 8);
        }
        if (r < 7 && c < 7) {
            t[i][2] = (u8)(p + 9);
        }
        if (c < 6) {
            t[i][3] = (u8)(p + 2);
        }
        if (r < 6) {
            t[i][4] = (u8)(p + 16);
        }
        if (i < 48) {
            usize q = (usize)INTERIOR[i + 1];
            if (q / 8 + q % 8 == r + c) {
                t[i][5] = (u8)q;
            }
        }
        i += 1;
    }
    return t;
}();

// For each interior position (index into INTERIOR) but the last, the next one in zigzag order,
// which it always adds to in FWD (to the right, below, or next on its anti-diagonal), and the
// shift of its weight there.
// (Rust tuple (u8, u8): .0 -> .first, .1 -> .second.)
constexpr Arr<std::pair<u8, u8>, 49> NEXT = [] {
    Arr<std::pair<u8, u8>, 49> t{};
    usize i = 0;
    while (i < 48) {
        u8 q = INTERIOR[i + 1];
        // assert! in the Rust const block: fails the constant evaluation if violated
        if (!(FWD[i][0] == q || FWD[i][1] == q || FWD[i][5] == q)) throw "NEXT: assertion failed";
        t[i] = std::pair<u8, u8>(q, (u8)(FWD[i][5] != q));
        i += 1;
    }
    return t;
}();

// Bucket of the weighted magnitudes next to an edge coefficient (see `edge`), in half units.
constexpr Arr<u8, 32> AQ = {0, 0, 1, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4,
                            5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5};

constexpr usize NAQ = 6;

// Bucket of the co-located luma blocks' mean 7x7 count, for chroma blocks.
constexpr Arr<u8, 64> LUMAQ = [] {
    Arr<u8, 64> t{};
    usize i = 0;
    while (i < 64) {
        u8 v;
        if (i == 0) v = 0;
        else if (i <= 3) v = 1;
        else if (i <= 10) v = 2;
        else v = 3;
        t[i] = v;
        i += 1;
    }
    return t;
}();

// Bucket of the summed magnitudes of an edge coefficient in the neighbouring blocks.
constexpr Arr<u8, 16> BEQ = {0, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3};

constexpr usize NBE = 4;

// Zone of an edge position 1..7.
constexpr Arr<u8, 8> EZ = {0, 0, 1, 2, 2, 3, 3, 3};

// Bucket of the neighbours' mean DC error token.
constexpr Arr<u8, 16> DCQ = {0, 1, 1, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3};

// Bucket of a 7x7 nonzero count for the edge contexts.
constexpr Arr<u8, 64> NZQ8 = [] {
    Arr<u8, 64> t{};
    usize i = 0;
    while (i < 64) {
        u8 v;
        if (i == 0) v = 0;
        else if (i == 1) v = 1;
        else if (i <= 3) v = 2;
        else if (i <= 6) v = 3;
        else if (i <= 11) v = 4;
        else if (i <= 19) v = 5;
        else if (i <= 29) v = 6;
        else v = 7;
        t[i] = v;
        i += 1;
    }
    return t;
}();

// round(4096 C(u) cos((2x+1) u pi / 16)) with C(0) = 1/sqrt(2), C(u) = 1, for x = 0 and x = 7:
// the contribution of frequency u to the first and last sample of an 8-point inverse DCT.
constexpr Arr<i64, 8> COS0 = {2896, 4017, 3784, 3406, 2896, 2276, 1567, 799};

constexpr Arr<i64, 8> COS1 = {2896, 3406, 1567, -799, -2896, -4017, -3784, -2276};

constexpr Arr<i64, 8> COS6 = {2896, -3406, 1567, 799, -2896, 4017, -3784, 2276};

constexpr Arr<i64, 8> COS7 = {2896, -4017, 3784, -3406, 2896, -2276, 1567, -799};

constexpr usize NPB = 8;

// Bucket of a predicted magnitude.
KJ_INLINE usize pbucket(i32 p) { return (usize)std::min<u32>(bitlen(uabs32(p)), (u32)NPB - 1); }

constexpr Arr<i16, 64> ZERO_BLOCK{};

}  // namespace kj
