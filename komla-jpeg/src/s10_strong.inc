// ===== strong =====
// Strong coefficient model for lossless JPEG recompression (the strong mode).
//
// The fast model's design (see `fast`): each coefficient is one symbol (zero, or a magnitude
// class that includes the top mantissa bit) from an adaptive distribution chosen by its
// context, so a coefficient costs one decoding step instead of a chain of binary decisions;
// a block is coded as its number of nonzero coefficients, the interior coefficients, the edge
// row and column, then DC. On top of that, more prediction and more context: interior signs
// and top mantissa bits from least-squares predictions over the neighbouring blocks and the
// other components (weights learned with the priors), edge and DC extrapolations whose weights
// follow their recent errors, chroma predicted from luma and Cr from Cb, and the magnitudes,
// counts and zero flags from the mean of the distributions of two or three contexts. The
// remaining lower mantissa bits, which are close to random, go to a separate stream of raw
// bits.
//
// Symbols are coded with two interleaved rANS states (the decoder finds a symbol by comparing
// the state's slot with the cumulative frequencies, without division). The encoder runs the
// model forward, records each symbol's frequency interval, and encodes them in reverse.
//
// (C++ port notes: `Extent` and `Geometry` come from the fast section. Items are reordered
// where C++ needs a declaration before its use: Walk before STable, the luma downsampling
// tables and their scalar passes before the vector kernels, XCONF/NXA/NXR before Cross.)

namespace kj {

/// Namespaces of the vector kernels (one `impl` per CPU family below).
struct SSimdOps;
#if KJ_X86
struct SAvx2Ops;
#endif

// small helpers for Rust integer methods used below
// i32::signum
KJ_INLINE i32 s_signum32(i32 x) { return (i32)(x > 0) - (i32)(x < 0); }
// i64::abs_diff
KJ_INLINE u64 s_abs_diff64(i64 a, i64 b) { return a < b ? (u64)b - (u64)a : (u64)a - (u64)b; }
// i64::div_euclid
KJ_INLINE i64 s_div_euclid64(i64 a, i64 b) {
    i64 q = a / b;
    if (a % b < 0) {
        return b > 0 ? q - 1 : q + 1;
    }
    return q;
}
// a block of 64 coefficients inside a plane (`<&[i16; 64]>::try_from(&plane[k..k + 64])`)
KJ_INLINE const Arr<i16, 64>* s_blk(const i16* p) { return reinterpret_cast<const Arr<i16, 64>*>(p); }
KJ_INLINE Arr<i16, 64>* s_blk_mut(i16* p) { return reinterpret_cast<Arr<i16, 64>*>(p); }

/// Update count at which the distributions settle (the counts stop there).
constexpr u8 S_LIMIT = 180;

/// Update shifts by count: `first`, then one more from each count in `at` on.
template <usize N>
constexpr Arr<u32, 256> steps(u32 first, const Arr<usize, N>& at) {
    Arr<u32, 256> r{};
    r.fill(first);
    usize i = 0;
    while (i < 256) {
        usize k = 0;
        while (k < N) {
            r[i] += (u32)(i >= at[k]);
            k += 1;
        }
        i += 1;
    }
    return r;
}

/// Update shift after n updates: 3, then one more from 6, 14, 50, 120 and `S_LIMIT` updates on.
constexpr Arr<u32, 256> S_SHIFT = steps<5>(3, Arr<usize, 5>{6, 14, 50, 120, (usize)S_LIMIT});

/// Adaptive distribution over up to 15 symbols: `c[j]` is the cumulative frequency of the
/// symbols before symbol j (out of 2^15), so symbol s covers `c[s]..c[s + 1]`; `c[0] = 0` and
/// `c[j] = 2^15` from the end of the last symbol on. Every symbol keeps a frequency of at least
/// 1. The number of updates is kept separately (see `STable`).
struct alignas(32) SCdf {
    Arr<u16, 16> _0{};

    /// A distribution over `n` symbols with initial weights `w` (any scale).
    static SCdf new_(usize n, Slice<u32> w) {
        KJ_ASSERT((2 <= n && n <= 15) && w.size() == n);
        u64 total = 0;
        for (u32 x : w) {
            total += (u64)x + 1;
        }
        Arr<u16, 16> c;
        c.fill((u16)PROB_ONE);
        c[0] = 0;
        u64 room = (u64)(PROB_ONE - (u32)n);
        u64 acc = 0;
        for (usize j = 1; j < n; j++) {
            acc += (u64)w[j - 1] + 1;
            c[j] = (u16)((u16)(acc * room / total) + (u16)j);
        }
        return SCdf{c};
    }
    /// The symbol whose interval contains `slot` (< 2^15): one less than the number of
    /// cumulative frequencies at or below it, which form a prefix because they increase.
    template <class L>
    KJ_INLINE usize find(u32 slot) const {
        return L::find(_0, (u16)slot) - 1;
    }
    KJ_INLINE std::pair<u32, u32> interval(usize s) const {
        u32 start = (u32)_0[s & 15];
        return {start, (u32)_0[(s + 1) & 15] - start};
    }
    /// Moves every cumulative frequency towards its target by 2^-shift of the distance, rounded
    /// up; `cnt` counts the updates.
    template <class L>
    KJ_INLINE void update(u8& cnt, usize s, usize n) {
        L::update(_0, s + 1, TARGETS.lo[n & 15], TARGETS.hi[n & 15], S_SHIFT[cnt]);
        cnt = (u8)(cnt + (u8)(cnt < S_LIMIT));
    }
};

/// The weight (out of 2^15) of the second of two distributions in their mean (`SLanes::mix`) per
/// group of contexts, adapted from the coded symbols: a symbol coded with frequency p in the mean
/// and f, t in the two costs about (t - f) / p bits less per unit of weight, so each weight
/// follows that gradient (2^-shift of it, dividing by p rounded up to a power of two).
struct Walk {
    Vec<i32> w;

    static Walk new_(usize groups) { return Walk{Vec<i32>(groups, 1 << 14)}; }
    /// The weight of group `g` (an index bounded by construction).
    KJ_INLINE u16 get(usize g) const { return (u16)w[g]; }
    /// Adapts group `g` to symbol `s` coded with mean `m` from a `SLanes::mix` of distributions
    /// that differ by `d`.
    KJ_INLINE void learn(usize g, const SCdf& m, const Arr<u16, 16>& d, usize s, u32 shift) {
        // (from 1 to 2^15: every symbol has a frequency of at least 1)
        u32 p = m.interval(s).second;
        i32 dt = (i32)(i16)d[(s + 1) & 15] - (i32)(i16)d[s & 15];
        i32& wg = w[g];
        // (`& 31`: Rust's shift-amount masking in release builds; the amount is 0..15 here)
        wg = std::clamp<i32>(wg + ((dt << ((lz32(p) - 16) & 31)) >> shift), 0, (1 << 15) - 1);
    }
};
constexpr u32 PAIR_SHIFT = 8;
constexpr u32 EMAG_SHIFT = 7;

/// Distributions with their update counts.
struct STable {
    Vec<SCdf> cdf;
    Vec<u8> cnt;
    usize n = 0;

    static STable new_(usize len, usize n, const SCdf& init) { return STable{Vec<SCdf>(len, init), Vec<u8>(len, 0), n}; }
    /// Codes symbol `s` of `n` with distribution `i` (an index bounded by construction).
    template <class I>
    KJ_INLINE usize sym(I& io, usize i, usize n, usize s) {
        // every index is computed from components that are each masked or clamped to the
        // table's dimensions; `cnt` has the same length.
        SCdf& c = cdf[i];
        u8& k = cnt[i];
        return io.sym(c, k, n, s);
    }
    /// Codes symbol `s` of `n` with the mean of distribution `i` and distribution `j` of `t2`
    /// (indices bounded by construction); both adapt to it.
    template <class I>
    KJ_INLINE usize sym2(STable& t2, I& io, usize i, usize j, usize n, usize s) {
        SCdf& c1 = cdf[i];
        u8& k1 = cnt[i];
        SCdf& c2 = t2.cdf[j];
        u8& k2 = t2.cnt[j];
        s = io.code(SCdf{I::L::mean2(c1._0, c2._0)}, s);
        c1.template update<typename I::L>(k1, s, n);
        c2.template update<typename I::L>(k2, s, n);
        return s;
    }
    /// As `sym2` with the mean of the two by the weight of group `g` of `w`, which adapts too.
    template <class I>
    KJ_INLINE usize sym2w(STable& t2, Walk& w, usize g, I& io, usize i, usize j, usize n, usize s) {
        SCdf& c1 = cdf[i];
        u8& k1 = cnt[i];
        SCdf& c2 = t2.cdf[j];
        u8& k2 = t2.cnt[j];
        Arr<Arr<u16, 16>, 2> md = I::L::mix(c1._0, c2._0, w.get(g));
        SCdf m{md[0]};
        const Arr<u16, 16>& d = md[1];
        s = io.code(m, s);
        w.learn(g, m, d, s, PAIR_SHIFT);
        c1.template update<typename I::L>(k1, s, n);
        c2.template update<typename I::L>(k2, s, n);
        return s;
    }
    /// The mean of distribution `i` and of the mean of distribution `j` of `t2` and `k` of `t3`
    /// by weight `w`, and the difference of the latter two (see `SLanes::mix`).
    template <class L>
    KJ_INLINE std::pair<SCdf, Arr<u16, 16>> mean_mix(const STable& t2, const STable& t3, usize i, usize j, usize k, u16 w) const {
        const Arr<u16, 16>& a = cdf[i]._0;
        Arr<Arr<u16, 16>, 2> md = L::mix(t2.cdf[j]._0, t3.cdf[k]._0, w);
        return {SCdf{L::mean2(a, md[0])}, md[1]};
    }
    /// The mean of the three with most of the weight on distribution `j` of `t2` (see
    /// `SLanes::mean3b`).
    template <class L>
    KJ_INLINE SCdf mean3b(const STable& t2, const STable& t3, usize i, usize j, usize k) const {
        return SCdf{L::mean3b(cdf[i]._0, t2.cdf[j]._0, t3.cdf[k]._0)};
    }
    /// As `sym2` with three distributions, coding with their mean `m` (`mean_mix` or `mean3b`,
    /// which may be computed before it is known whether the symbol is coded, so that it is ready).
    template <class I>
    KJ_INLINE usize sym3(STable& t2, STable& t3, I& io, const SCdf& m, usize i, usize j, usize k, usize n, usize s) {
        SCdf& c1 = cdf[i];
        u8& k1 = cnt[i];
        SCdf& c2 = t2.cdf[j];
        u8& k2 = t2.cnt[j];
        SCdf& c3 = t3.cdf[k];
        u8& k3 = t3.cnt[k];
        s = io.code(m, s);
        c1.template update<typename I::L>(k1, s, n);
        c2.template update<typename I::L>(k2, s, n);
        c3.template update<typename I::L>(k3, s, n);
        return s;
    }
    /// Reads the table's part of the priors file (see `build_priors`). (Option<()>: true = Some)
    bool load(Slice<u8>& p) {
        if (p.empty()) {
            return false;
        }
        u8 k0 = p[0];
        Slice<u8> rest = p.subspan(1);
        usize nu = (cdf.size() + 7) / 8;
        if (rest.size() < nu) {
            return false;
        }
        Slice<u8> used = rest.subspan(0, nu);
        rest = rest.subspan(nu);
        p = rest;
        for (usize i = 0; i < cdf.size(); i++) {
            SCdf& c = cdf[i];
            u8& k = cnt[i];
            if (((used[i / 8] >> (i % 8)) & 1) == 0) {
                continue;
            }
            usize nb = 2 * (n - 1);
            if (p.size() < nb) {
                return false;
            }
            Slice<u8> b = p.subspan(0, nb);
            for (usize j = 1; j < n; j++) {
                c._0[j] = (u16)((u16)b[2 * j - 2] | (u16)((u16)b[2 * j - 1] << 8));
            }
            k = std::min<u8>(k0, S_LIMIT);
            p = p.subspan(nb);
        }
        return true;
    }
};

// fast: fixed-rate probabilities only code the header and trailer bytes, which are few
constexpr u32 S_BIT_SHIFT = 4;

/// Moves P(0) towards the coded bit by 2^-S_BIT_SHIFT of the distance (never past the bounds).
KJ_INLINE Bit s_adapt_bit(Bit p, u32 b) {
    i32 q = (i32)p;
    i32 t = select_unpredictable<i32>(b != 0, 1, (i32)PROB_ONE - 1);
    return (Bit)(q + ((t - q) >> S_BIT_SHIFT));
}

/// Binary probabilities.
struct SBits {
    Vec<Bit> p;

    static SBits new_(usize len) { return SBits{Vec<Bit>(len, BIT_INIT)}; }
    /// Codes bit `b` with the mean of probability `i` and probability `j` of `t2`.
    template <class I>
    KJ_INLINE u32 bit2(SBits& t2, I& io, usize i, usize j, u32 b) {
        Bit& p_ = p[i];
        Bit& q = t2.p[j];
        Bit m = (Bit)(((u32)p_ + (u32)q + 1) >> 1);
        u32 r = io.bit(m, b);
        p_ = s_adapt_bit(p_, r);
        q = s_adapt_bit(q, r);
        return r;
    }
};

/// Binary probabilities that adapt more slowly the more often they have been updated.
struct SCountedBits {
    Vec<Bit> p;
    Vec<u8> cnt;

    static SCountedBits new_(usize len) { return SCountedBits{Vec<Bit>(len, BIT_INIT), Vec<u8>(len, 0)}; }
    /// Codes bit `b` with probability `i` (an index bounded by construction).
    template <class I>
    KJ_INLINE u32 bit(I& io, usize i, u32 b) {
        // every index is computed from components that are each masked or clamped to the
        // table's dimensions; `cnt` has the same length.
        Bit& p_ = p[i];
        u8& k = cnt[i];
        // the coder's own update (at the fixed rate) goes to a copy
        Bit copy = p_;
        u32 r = io.bit(copy, b);
        i32 t = select_unpredictable<i32>(r != 0, 1, (i32)PROB_ONE - 1);
        p_ = (Bit)((i32)p_ + ((t - (i32)p_) >> BIT_SHIFTS[(usize)(k & 127)]));
        k = (u8)(k + (u8)(k < BIT_LIMIT));
        return r;
    }
    /// Codes bit `b` with the mean of probability `i` and probability `j` of `t2` (indices
    /// bounded by construction), `w2` quarters of it from the second (2 or 3); both adapt to it.
    template <class I>
    KJ_INLINE u32 bit2(SCountedBits& t2, I& io, usize i, usize j, u32 w2, u32 b) {
        Bit& p_ = p[i];
        u8& k = cnt[i];
        Bit& q = t2.p[j];
        u8& l = t2.cnt[j];
        u32 m = ((u32)p_ + (u32)q + 1) >> 1;
        m = w2 == 3 ? (m + (u32)q + 1) >> 1 : m;
        Bit mb = (Bit)m;
        u32 r = io.bit(mb, b);
        i32 t = select_unpredictable<i32>(r != 0, 1, (i32)PROB_ONE - 1);
        p_ = (Bit)((i32)p_ + ((t - (i32)p_) >> BIT_SHIFTS[(usize)(k & 127)]));
        k = (u8)(k + (u8)(k < BIT_LIMIT));
        q = (Bit)((i32)q + ((t - (i32)q) >> BIT_SHIFTS[(usize)(l & 127)]));
        l = (u8)(l + (u8)(l < BIT_LIMIT));
        return r;
    }
    /// Reads the table's part of the priors file (see `build_priors`). (Option<()>: true = Some)
    bool load(Slice<u8>& pr) {
        if (pr.empty()) {
            return false;
        }
        u8 k0 = pr[0];
        Slice<u8> rest = pr.subspan(1);
        usize nu = (p.size() + 7) / 8;
        if (rest.size() < nu) {
            return false;
        }
        Slice<u8> used = rest.subspan(0, nu);
        rest = rest.subspan(nu);
        pr = rest;
        for (usize i = 0; i < p.size(); i++) {
            Bit& x = p[i];
            u8& k = cnt[i];
            if (((used[i / 8] >> (i % 8)) & 1) == 0) {
                continue;
            }
            if (pr.size() < 2) {
                return false;
            }
            Slice<u8> b = pr.subspan(0, 2);
            x = std::clamp<u16>((u16)((u16)b[0] | (u16)((u16)b[1] << 8)), 1, (u16)(PROB_ONE - 1));
            k = std::min<u8>(k0, BIT_LIMIT);
            pr = pr.subspan(2);
        }
        return true;
    }
};

/// The vector operations on a distribution: `find` counts the cumulative frequencies at or
/// below a slot, `update` moves lanes from `j` on towards `hi` and the others towards `lo` by
/// 2^-shift of the distance rounded up (so they get there), `mean2` averages two distributions
/// over the same alphabet, rounding up (so every symbol keeps a frequency of at least 1). Every
/// implementation computes the same integers.
/// (trait SLanes: implemented by SBase and SAvx2 below as static member functions:
///   find(c, slot) -> usize; update(c, j, lo, hi, shift); mean2(a, b) -> [u16; 16];
///   mean3b(a, b, c): 1/4 of `a`, 5/8 of `b` and 1/8 of `c`: `mean2(b, mean2(a, mean2(b, c)))`;
///   mix(a, b, w): `a` + (`b` - `a`) w / 2^15 for w below 2^15, rounded (half up: every symbol
///     keeps a frequency of at least 1), and `b` - `a` (wrapping);
///   sums(x, y, w, rows): the default body is in this struct, which SBase derives from.)
struct SLanes {
    /// For each column u (`rows` false) the sums over the rows g of x[g][u] w[0][g][u] -
    /// y[g][u] w[2][g][u] and of x[g][u] w[1][g][u] - y[g][u] w[3][g][u], or the same for each
    /// row over the columns (`rows` true), wrapping (natural order).
    static KJ_INLINE Arr<Arr<i32, 8>, 2> sums(const Arr<i16, 64>& x, const Arr<i16, 64>& y, Arr<const Arr<i32, 64>*, 4> w, bool rows) {
        Arr<Arr<i32, 8>, 2> s{};
        for (usize k = 0; k < 64; k++) {
            i32 a = (i32)x[k];
            i32 b = (i32)y[k];
            usize i = rows ? k / 8 : k % 8;
            s[0][i] = (i32)((u32)s[0][i] + (u32)a * (u32)(*w[0])[k] - (u32)b * (u32)(*w[2])[k]);
            s[1][i] = (i32)((u32)s[1][i] + (u32)a * (u32)(*w[1])[k] - (u32)b * (u32)(*w[3])[k]);
        }
        return s;
    }
};

// ---------------------------------------------------------------------------------------------
// luma downsampling tables and their scalar passes (in Rust after `Cross`; here before the
// vector kernels that use them)

/// 2:1 downsampling in the DCT domain, times 2^12: row s gives frequency s of the 8-point DCT of
/// the pairwise means of two adjacent 8-sample blocks, from their coefficients (0..8 the first
/// block's, 8..16 the second's).
constexpr Arr<Arr<i32, 16>, 8> DOWN = {{
    {2048, 0, 0, 0, 0, 0, 0, 0, 2048, 0, 0, 0, 0, 0, 0, 0},
    {1856, 835, -141, 39, 0, -26, 59, -166, -1856, 835, 141, 39, 0, -26, -59, -166},
    {0, 2009, 0, 0, 0, 0, 0, -400, 0, -2009, 0, 0, 0, 0, 0, 400},
    {-652, 1589, 971, -166, 0, 111, -402, -316, 652, 1589, -971, -166, 0, 111, 402, -316},
    {0, 0, 1892, 0, 0, 0, -784, 0, 0, 0, 1892, 0, 0, 0, -784, 0},
    {435, -708, 1453, 835, 0, -558, -602, 141, -435, -708, -1453, 835, 0, -558, 602, 141},
    {0, 0, 0, 1703, 0, -1138, 0, 0, 0, 0, 0, -1703, 0, 1138, 0, 0},
    {-369, 558, -710, 1474, 0, -985, 294, -111, 369, 558, 710, 1474, 0, -985, -294, -111},
}};
constexpr Arr<Arr<i16, 16>, 8> DOWN16 = [] {
    Arr<Arr<i16, 16>, 8> t{};
    usize s = 0;
    while (s < 8) {
        usize i = 0;
        while (i < 16) {
            t[s][i] = (i16)DOWN[s][i];
            i += 1;
        }
        s += 1;
    }
    return t;
}();
constexpr Arr<Arr<i16, 8>, 16> DOWN16_T = [] {
    Arr<Arr<i16, 8>, 16> t{};
    usize i = 0;
    while (i < 16) {
        usize s = 0;
        while (s < 8) {
            t[i][s] = (i16)DOWN[s][i];
            s += 1;
        }
        i += 1;
    }
    return t;
}();
/// `DOWN[s][v]` and `DOWN[s][8 + v]` as the low and high halves of a 32-bit lane (the operand of
/// a 16-bit multiply-add of interleaved rows).
constexpr Arr<Arr<i32, 8>, 8> DOWN_V = [] {
    Arr<Arr<i32, 8>, 8> t{};
    usize s = 0;
    while (s < 8) {
        usize v = 0;
        while (v < 8) {
            t[s][v] = (DOWN[s][v] & 0xFFFF) | (i32)((u32)DOWN[s][8 + v] << 16);
            v += 1;
        }
        s += 1;
    }
    return t;
}();

/// The horizontal pass of `luma_down_scalar` (which the compiler vectorizes well, with AVX2 where
/// the caller has it).
KJ_INLINE Arr<i16, 64> down_h(const Arr<i16, 64>& t0, const Arr<i16, 64>& t1) {
    auto half = [](i32 y) -> i16 { return std::max<i16>((i16)((i16)std::clamp<i32>(y, -32768, 32767) >> 1), (i16)-16383); };
    Arr<i16, 64> r{};
    for (usize s = 0; s < 8; s++) {
        Arr<i32, 8> acc{};
        for (usize u = 0; u < 8; u++) {
            i32 a0 = (i32)t0[s * 8 + u];
            i32 a1 = (i32)t1[s * 8 + u];
            for (usize k = 0; k < 8; k++) {
                acc[k] += (i32)DOWN16_T[u][k] * a0 + (i32)DOWN16_T[8 + u][k] * a1;
            }
        }
        for (usize k = 0; k < 8; k++) {
            r[s * 8 + k] = half((acc[k] + 2048) >> 11);
        }
    }
    return r;
}

/// `luma_down` without SIMD instructions (every implementation computes the same integers).
inline Arr<i16, 64> luma_down_scalar(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
    // 16-bit operands with 32-bit products and sums keep the passes cheap without wider SIMD;
    // y / 2 (rounded down) within +-16383 as a 16-bit saturation of y, so that it stays one
    // pack instruction when vectorized
    auto half = [](i32 y) -> i16 { return std::max<i16>((i16)((i16)std::clamp<i32>(y, -32768, 32767) >> 1), (i16)-16383); };
    auto deq = [&](const Arr<i16, 64>& bb) -> Arr<i16, 64> {
        Arr<i16, 64> o{};
        for (usize k = 0; k < 64; k++) {
            o[k] = half(2 * (i32)bb[k] * (i32)ql[k]);
        }
        return o;
    };
    // vertical pass: t[s * 8 + u] of the blocks at dx
    auto col = [&](usize dx) -> Arr<i16, 64> {
        Arr<i16, 64> x0 = deq(*b[dx]);
        if (fy == 1) {
            return x0;
        }
        Arr<i16, 64> x1 = deq(*b[fx + dx]);
        Arr<i16, 64> t{};
        for (usize s = 0; s < 8; s++) {
            Arr<i32, 8> acc{};
            for (usize v = 0; v < 8; v++) {
                i32 c0 = (i32)DOWN16[s][v];
                i32 c1 = (i32)DOWN16[s][8 + v];
                for (usize u = 0; u < 8; u++) {
                    acc[u] += c0 * (i32)x0[v * 8 + u] + c1 * (i32)x1[v * 8 + u];
                }
            }
            for (usize u = 0; u < 8; u++) {
                t[s * 8 + u] = half((acc[u] + 2048) >> 11);
            }
        }
        return t;
    };
    Arr<i16, 64> t0 = col(0);
    if (fx == 1) {
        return t0;
    }
    return down_h(t0, col(1));
}

// ---------------------------------------------------------------------------------------------
// vector kernels

#if KJ_X86
struct SAvx2Ops {
    KJ_AVX2 static inline usize find(const Arr<u16, 16>& c, u16 slot) {
        __m256i v = _mm256_loadu_si256((const __m256i*)c.data());
        __m256i le = _mm256_cmpeq_epi16(_mm256_subs_epu16(v, _mm256_set1_epi16((short)(i16)slot)), _mm256_setzero_si256());
        u32 bits = (u32)_mm256_movemask_epi8(le);
        return (usize)(tz32(~bits) / 2);
    }

    KJ_AVX2 static inline void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        __m256i* p = (__m256i*)c.data();
        __m256i v = _mm256_loadu_si256(p);
        __m256i m = _mm256_loadu_si256((const __m256i*)GE_MASK[j & 15].data());
        __m256i t = _mm256_blendv_epi8(_mm256_loadu_si256((const __m256i*)lo.data()), _mm256_loadu_si256((const __m256i*)hi.data()), m);
        // (the mask is -1 on the upward lanes: one less before the shift and one more after it)
        __m256i d = _mm256_sub_epi16(_mm256_sra_epi16(_mm256_add_epi16(_mm256_sub_epi16(t, v), m), _mm_cvtsi32_si128((int)(i32)shift)), m);
        _mm256_storeu_si256(p, _mm256_add_epi16(v, d));
    }

    KJ_AVX2 static inline Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
        Arr<u16, 16> r{};
        __m256i m = _mm256_avg_epu16(_mm256_loadu_si256((const __m256i*)a.data()), _mm256_loadu_si256((const __m256i*)b.data()));
        _mm256_storeu_si256((__m256i*)r.data(), m);
        return r;
    }

    KJ_AVX2 static inline Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
        Arr<u16, 16> r{};
        __m256i vb = _mm256_loadu_si256((const __m256i*)b.data());
        __m256i bc = _mm256_avg_epu16(vb, _mm256_loadu_si256((const __m256i*)c.data()));
        // (the outer two as (x | y) - ((x ^ y) >> 1), the same: nested in the average
        // instruction's generic form they are widened to 32-bit lanes)
        __m256i va = _mm256_loadu_si256((const __m256i*)a.data());
        __m256i abc = _mm256_sub_epi16(_mm256_or_si256(va, bc), _mm256_srli_epi16(_mm256_xor_si256(va, bc), 1));
        __m256i m = _mm256_sub_epi16(_mm256_or_si256(vb, abc), _mm256_srli_epi16(_mm256_xor_si256(vb, abc), 1));
        _mm256_storeu_si256((__m256i*)r.data(), m);
        return r;
    }

    KJ_AVX2 static inline Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
        Arr<Arr<u16, 16>, 2> r{};
        __m256i va = _mm256_loadu_si256((const __m256i*)a.data());
        __m256i d = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)b.data()), va);
        _mm256_storeu_si256((__m256i*)r[0].data(), _mm256_add_epi16(va, _mm256_mulhrs_epi16(d, _mm256_set1_epi16((short)(i16)w))));
        _mm256_storeu_si256((__m256i*)r[1].data(), d);
        return r;
    }

    KJ_AVX2 static inline Arr<Arr<i32, 8>, 2> sums(const Arr<i16, 64>& x, const Arr<i16, 64>& y, Arr<const Arr<i32, 64>*, 4> w, bool rows) {
        __m256i p[2][8];
        for (usize r = 0; r < 8; r++) {
            __m256i a = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(x.data() + r * 8)));
            __m256i b = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(y.data() + r * 8)));
            for (usize s = 0; s < 2; s++) {
                __m256i wa = _mm256_loadu_si256((const __m256i*)(w[s]->data() + r * 8));
                __m256i wb = _mm256_loadu_si256((const __m256i*)(w[s + 2]->data() + r * 8));
                p[s][r] = _mm256_sub_epi32(_mm256_mullo_epi32(a, wa), _mm256_mullo_epi32(b, wb));
            }
        }
        Arr<Arr<i32, 8>, 2> out{};
        for (usize s = 0; s < 2; s++) {
            const __m256i* q = p[s];
            __m256i v;
            if (rows) {
                // pairwise: rows 0-3 and 4-7 by halves of the columns, then the halves
                __m256i lo = _mm256_hadd_epi32(_mm256_hadd_epi32(q[0], q[1]), _mm256_hadd_epi32(q[2], q[3]));
                __m256i hi = _mm256_hadd_epi32(_mm256_hadd_epi32(q[4], q[5]), _mm256_hadd_epi32(q[6], q[7]));
                v = _mm256_add_epi32(_mm256_permute2x128_si256(lo, hi, 0x20), _mm256_permute2x128_si256(lo, hi, 0x31));
            } else {
                v = q[0];
                for (usize r = 1; r < 8; r++) {
                    v = _mm256_add_epi32(v, q[r]);
                }
            }
            _mm256_storeu_si256((__m256i*)out[s].data(), v);
        }
        return out;
    }
};

struct SSimdOps {
    static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
        // SSE2 is part of x86-64; `c` is 16 u16 (two unaligned 128-bit loads).
        const __m128i* p = (const __m128i*)c.data();
        __m128i sv = _mm_set1_epi16((short)(i16)slot);
        __m128i z = _mm_setzero_si128();
        __m128i a = _mm_cmpeq_epi16(_mm_subs_epu16(_mm_loadu_si128(p), sv), z);
        __m128i b = _mm_cmpeq_epi16(_mm_subs_epu16(_mm_loadu_si128(p + 1), sv), z);
        u32 bits = (u32)_mm_movemask_epi8(_mm_packs_epi16(a, b));
        return (usize)tz32(~bits);
    }

    static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        // SSE2 is part of x86-64; all pointers address 16 u16.
        __m128i* p = (__m128i*)c.data();
        const __m128i* m = (const __m128i*)GE_MASK[j & 15].data();
        const __m128i* l = (const __m128i*)lo.data();
        const __m128i* h = (const __m128i*)hi.data();
        __m128i sh = _mm_cvtsi32_si128((int)(i32)shift);
        for (usize jj = 0; jj < 2; jj++) {
            __m128i v = _mm_loadu_si128(p + jj);
            __m128i mk = _mm_loadu_si128(m + jj);
            __m128i t = _mm_or_si128(_mm_and_si128(mk, _mm_loadu_si128(h + jj)), _mm_andnot_si128(mk, _mm_loadu_si128(l + jj)));
            __m128i d = _mm_sub_epi16(_mm_sra_epi16(_mm_add_epi16(_mm_sub_epi16(t, v), mk), sh), mk);
            _mm_storeu_si128(p + jj, _mm_add_epi16(v, d));
        }
    }

    static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
        Arr<u16, 16> r{};
        // SSE2 is part of x86-64; all pointers address 16 u16.
        const __m128i* pa = (const __m128i*)a.data();
        const __m128i* pb = (const __m128i*)b.data();
        __m128i* pr = (__m128i*)r.data();
        for (usize j = 0; j < 2; j++) {
            _mm_storeu_si128(pr + j, _mm_avg_epu16(_mm_loadu_si128(pa + j), _mm_loadu_si128(pb + j)));
        }
        return r;
    }

    /// `v` as it is, but opaque to the compiler, which would otherwise widen nested averages to
    /// 32-bit lanes (several times the work).
    static KJ_INLINE __m128i opaque(__m128i v) {
        // the instruction is empty.
        __asm__("" : "+x"(v));
        return v;
    }

    static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
        Arr<u16, 16> r{};
        // SSE2 is part of x86-64; all pointers address 16 u16.
        const __m128i* pa = (const __m128i*)a.data();
        const __m128i* pb = (const __m128i*)b.data();
        const __m128i* pc = (const __m128i*)c.data();
        __m128i* pr = (__m128i*)r.data();
        for (usize j = 0; j < 2; j++) {
            __m128i vb = _mm_loadu_si128(pb + j);
            __m128i bc = opaque(_mm_avg_epu16(vb, _mm_loadu_si128(pc + j)));
            _mm_storeu_si128(pr + j, _mm_avg_epu16(vb, opaque(_mm_avg_epu16(_mm_loadu_si128(pa + j), bc))));
        }
        return r;
    }

    static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
        Arr<Arr<u16, 16>, 2> r{};
        // SSE2 is part of x86-64; all pointers address 16 u16.
        const __m128i* pa = (const __m128i*)a.data();
        const __m128i* pb = (const __m128i*)b.data();
        __m128i* pr = (__m128i*)r[0].data();
        __m128i* pd = (__m128i*)r[1].data();
        __m128i vw = _mm_set1_epi16((short)(i16)w);
        for (usize j = 0; j < 2; j++) {
            __m128i va = _mm_loadu_si128(pa + j);
            __m128i d = _mm_sub_epi16(_mm_loadu_si128(pb + j), va);
            // ((b - a) w + 2^14) >> 15 from the high and the low halves of the products
            __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_srli_epi16(_mm_mullo_epi16(d, vw), 14), _mm_set1_epi16(1)), 1);
            _mm_storeu_si128(pr + j, _mm_add_epi16(va, _mm_add_epi16(_mm_slli_epi16(_mm_mulhi_epi16(d, vw), 1), lo)));
            _mm_storeu_si128(pd + j, d);
        }
        return r;
    }

    // ([__m128i; 8] of the Rust closures)
    struct M8 {
        __m128i v[8];
    };

    static KJ_INLINE Arr<i16, 64> luma_down(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
        // SSE2 is part of x86-64; the blocks are eight 128-bit rows.
        auto row = [](const Arr<i16, 64>& p, usize i) -> __m128i { return _mm_loadu_si128((const __m128i*)p.data() + i); };
        __m128i lo = _mm_set1_epi16(-16383);
        __m128i hi = _mm_set1_epi16(16383);
        auto deq = [&](const Arr<i16, 64>& bb) -> M8 {
            M8 x;
            for (usize i = 0; i < 8; i++) {
                __m128i c = row(bb, i);
                __m128i q = row(ql, i);
                __m128i pl = _mm_mullo_epi16(c, q);
                __m128i ph = _mm_mulhi_epi16(c, q);
                __m128i p = _mm_packs_epi32(_mm_unpacklo_epi16(pl, ph), _mm_unpackhi_epi16(pl, ph));
                x.v[i] = _mm_min_epi16(_mm_max_epi16(p, lo), hi);
            }
            return x;
        };
        // (a + 2048) >> 12 within +-16383, as in `luma_down_scalar`
        auto fin = [&](__m128i a, __m128i c) -> __m128i {
            __m128i r = _mm_set1_epi32(2048);
            __m128i p = _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(a, r), 11), _mm_srai_epi32(_mm_add_epi32(c, r), 11));
            return _mm_max_epi16(_mm_srai_epi16(p, 1), lo);
        };
        auto col = [&](usize dx) -> M8 {
            M8 x0 = deq(*b[dx]);
            if (fy == 1) {
                return x0;
            }
            M8 x1 = deq(*b[fx + dx]);
            M8 il, ih;
            for (usize v = 0; v < 8; v++) {
                il.v[v] = _mm_unpacklo_epi16(x0.v[v], x1.v[v]);
            }
            for (usize v = 0; v < 8; v++) {
                ih.v[v] = _mm_unpackhi_epi16(x0.v[v], x1.v[v]);
            }
            M8 t;
            for (usize s = 0; s < 8; s++) {
                __m128i a = _mm_setzero_si128();
                __m128i c = _mm_setzero_si128();
                for (usize v = 0; v < 8; v++) {
                    if (DOWN_V[s][v] != 0) {
                        __m128i k = _mm_set1_epi32(DOWN_V[s][v]);
                        a = _mm_add_epi32(a, _mm_madd_epi16(il.v[v], k));
                        c = _mm_add_epi32(c, _mm_madd_epi16(ih.v[v], k));
                    }
                }
                t.v[s] = fin(a, c);
            }
            return t;
        };
        auto rows = [](const M8& t) -> Arr<i16, 64> {
            Arr<i16, 64> out{};
            for (usize i = 0; i < 8; i++) {
                _mm_storeu_si128((__m128i*)out.data() + i, t.v[i]);
            }
            return out;
        };
        Arr<i16, 64> t0 = rows(col(0));
        if (fx == 1) {
            return t0;
        }
        return down_h(t0, rows(col(1)));
    }
};
#else
struct SSimdOps {
    static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
        usize n = 0;
        for (u16 x : c) {
            if (!(x <= slot)) {
                break;
            }
            n += 1;
        }
        return n;
    }

    static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        for (usize i = 0; i < 16; i++) {
            u16 t = i >= j ? hi[i] : lo[i];
            i16 k = i >= j ? (i16)1 : (i16)0;
            i16 d = (i16)((i16)((i16)((i16)(u16)(t - c[i]) - k) >> shift) + k);
            c[i] = (u16)(c[i] + (u16)d);
        }
    }

    static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
        Arr<u16, 16> r{};
        for (usize i = 0; i < 16; i++) {
            r[i] = (u16)(((u32)a[i] + (u32)b[i] + 1) >> 1);
        }
        return r;
    }

    static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
        Arr<u16, 16> r{};
        for (usize i = 0; i < 16; i++) {
            u32 bc = ((u32)b[i] + (u32)c[i] + 1) >> 1;
            r[i] = (u16)(((u32)b[i] + (((u32)a[i] + bc + 1) >> 1) + 1) >> 1);
        }
        return r;
    }

    static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
        Arr<Arr<u16, 16>, 2> r{};
        for (usize i = 0; i < 16; i++) {
            r[1][i] = (u16)(b[i] - a[i]);
            r[0][i] = (u16)(a[i] + (u16)(((i32)(i16)r[1][i] * (i32)w + (1 << 14)) >> 15));
        }
        return r;
    }

    static KJ_INLINE Arr<i16, 64> luma_down(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
        return luma_down_scalar(b, fx, fy, ql);
    }
};
#endif

/// SSE2 on x86-64, SIMD128 on WebAssembly, scalar elsewhere.
struct SBase : SLanes {
    static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) { return SSimdOps::find(c, slot); }
    static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        SSimdOps::update(c, j, lo, hi, shift);
    }
    static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) { return SSimdOps::mean2(a, b); }
    static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
        return SSimdOps::mean3b(a, b, c);
    }
    static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) { return SSimdOps::mix(a, b, w); }
    // sums: the default of SLanes
};

#if KJ_X86
/// AVX2 (only used where the CPU has it, see `s_encode_stripe` and `s_decode_stripe`).
struct SAvx2 {
    // only instantiated in code that runs after detecting AVX2.
    // (Rust: #[inline(always)]. Here plain `inline`: GCC and Clang refuse to force-inline an
    // AVX2 function into the generic (baseline-target) callers; KJ_FLATTEN on
    // s_encode_avx2 / s_decode_avx2 inlines the whole chain there.)
    KJ_AVX2 static inline usize find(const Arr<u16, 16>& c, u16 slot) { return SAvx2Ops::find(c, slot); }
    KJ_AVX2 static inline void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        SAvx2Ops::update(c, j, lo, hi, shift);
    }
    KJ_AVX2 static inline Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) { return SAvx2Ops::mean2(a, b); }
    KJ_AVX2 static inline Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
        return SAvx2Ops::mean3b(a, b, c);
    }
    KJ_AVX2 static inline Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) { return SAvx2Ops::mix(a, b, w); }
    KJ_AVX2 static inline Arr<Arr<i32, 8>, 2> sums(const Arr<i16, 64>& x, const Arr<i16, 64>& y, Arr<const Arr<i32, 64>*, 4> w, bool rows) {
        return SAvx2Ops::sums(x, y, w, rows);
    }
};
#endif

/// The luma blocks covering a chroma block (`fx` by `fy` of them, 1 or 2 each way, `b[dy * fx +
/// dx]`) at the chroma block's resolution: the DCT of the means of the luma samples it covers,
/// from the dequantized coefficients (`ql`: the luma quantization table capped at 16383), within
/// +-16383.
// inlined so that it is compiled with AVX2 on the AVX2 paths
KJ_INLINE Arr<i16, 64> luma_down(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
    return SSimdOps::luma_down(b, fx, fy, ql);
}

// ---------------------------------------------------------------------------------------------
// the coder

/// Source and sink of coded symbols: the encoder codes the symbols it is given, the decoder
/// ignores them and returns what it decodes.
/// (trait SIo, implemented by SEnc and SDec:)
///   static constexpr bool DEC; using L (the lanes);
///   usize sym(SCdf& c, u8& cnt, usize n, usize s): symbol `s` of an alphabet of `n` symbols;
///     `cnt` counts the distribution's updates.
///   usize code(const SCdf& c, usize s): symbol `s` with a distribution that does not adapt (a
///     mean of others, see `STable::sym2`).
///   u32 bit(Bit& p, u32 b): bit `b` with adaptive probability `p`.
///   u32 raw(u32 v, u32 n): `n` raw bits (1 to 24), most significant first.
///   void block(): called before the symbols of each block (or byte): chunks of the rANS stream
///     end only between blocks.

/// ceil(2^64 / f) for the frequencies f = 1 to PROB_ONE, indexed by f - 1 (2^64 - 1 for f = 1):
/// the quotient of a state (below 2^32) by f is the top half of its product with that, exactly
/// (one less for f = 1), which is quicker than a division.
inline const Arr<u64, PROB_ONE>& reciprocals() {
    static const std::unique_ptr<Arr<u64, PROB_ONE>> R = [] {
        auto r = std::make_unique<Arr<u64, PROB_ONE>>();
        r->fill(std::numeric_limits<u64>::max());
        for (usize f = 1; f < (usize)PROB_ONE; f++) {
            (*r)[f] = std::numeric_limits<u64>::max() / ((u64)f + 1) + 1;
        }
        return r;
    }();
    return *R;
}

template <class L_ = SBase>
struct SEnc {
    using L = L_;
    static constexpr bool DEC = false;
    Vec<u32> ops;
    /// blocks in the current chunk
    u32 blocks = 0;
    Vec<u8> out;
    /// (Rust field `raw`, renamed: it clashes with the method `raw`)
    Vec<u8> raw_;
    u64 racc = 0;
    u32 rbits = 0;
    /// set when a value outside what the format can represent was coded (the output is unusable)
    bool bad = false;

    static SEnc new_() {
        SEnc e;
        e.ops.reserve(CHUNK + 4096);
        return e;
    }
    /// Codes the buffered symbols in reverse as one chunk: its number of blocks and two final
    /// states, then the renormalization words in the order the decoder reads them.
    void flush_chunk() {
        // at most one renormalization word per symbol, then the two states and the count
        Vec<u16> words(ops.size() + 6, 0);
        usize n = 0;
        const Arr<u64, PROB_ONE>& rcp = reciprocals();
        // (the renormalization without a branch: it is unpredictable)
        auto put = [&](u32 st, u32 op) -> u32 {
            usize f = (usize)(op >> 16) & ((usize)PROB_ONE - 1);
            u32 freq = (u32)f + 1;
            bool big = st >= (freq << (32 - PROB_BITS));
            words[n] = (u16)st;
            n += (usize)big;
            st = select_unpredictable<u32>(big, st >> 16, st);
            // (the quotient is one short for frequency 1: made up for in the start)
            u32 q = (u32)(((u128)st * (u128)rcp[f]) >> 64);
            u32 start = (op & 0xFFFF) + (u32)(f == 0) * (PROB_ONE - 1);
            // (q << PROB_BITS) + st % freq + start
            return st + start + q * (PROB_ONE - freq);
        };
        // (symbol i goes with state i & 1; two at a time so that both states stay in registers)
        u32 x0 = RANS_L;
        u32 x1 = RANS_L;
        usize i = ops.size();
        if ((i & 1) == 1) {
            i -= 1;
            x0 = put(x0, ops[i]);
        }
        while (i > 0) {
            x1 = put(x1, ops[i - 1]);
            x0 = put(x0, ops[i - 2]);
            i -= 2;
        }
        for (u32 s : {x1, x0, blocks}) {
            words[n] = (u16)s;
            words[n + 1] = (u16)(s >> 16);
            n += 2;
        }
        out.reserve(out.size() + n * 2);
        for (usize k = n; k-- > 0;) {
            u16 w = words[k];
            out.push_back((u8)(w >> 8));
            out.push_back((u8)w);
        }
        ops.clear();
        blocks = 0;
    }
    KJ_INLINE void push(u32 op) { ops.push_back(op); }
    /// Whether every coded value was representable (see `bad`).
    bool ok() const { return !bad; }
    /// Returns (rANS-coded bytes, raw bits).
    std::pair<Vec<u8>, Vec<u8>> finish() {
        if (!ops.empty() || out.empty()) {
            flush_chunk();
        }
        Vec<u8> o = std::move(out);
        out = Vec<u8>{};
        while (rbits >= 8) {
            rbits -= 8;
            raw_.push_back((u8)(racc >> rbits));
        }
        if (rbits > 0) {
            raw_.push_back((u8)(racc << (8 - rbits)));
        }
        return {std::move(o), std::move(raw_)};
    }

    // SIo
    KJ_INLINE usize sym(SCdf& c, u8& cnt, usize n, usize s) {
        // (a symbol out of range, such as the exponent of a DC residual of 16 or more bits from
        // damaged coefficients, cannot be decoded: the stripe is marked and coded with the last
        // symbol instead, and the caller stores the file as it is)
        bad |= s >= n;
        s = std::min<usize>(s, n - 1);
        code(c, s);
        c.template update<L>(cnt, s, n);
        return s;
    }
    KJ_INLINE usize code(const SCdf& c, usize s) {
        std::pair<u32, u32> iv = c.interval(s);
        u32 start = iv.first, freq = iv.second;
        push(start | ((freq - 1) << 16));
        return s;
    }
    KJ_INLINE u32 bit(Bit& p, u32 b) {
        u32 q = (u32)p;
        push(select_unpredictable<u32>(b != 0, q | ((PROB_ONE - q - 1) << 16), (q - 1) << 16));
        p = s_adapt_bit(p, b);
        return b;
    }
    KJ_INLINE u32 raw(u32 v, u32 n) {
        bad |= !(1 <= n && n <= 24) || (v >> n) != 0;
        n = std::clamp<u32>(n, 1, 24);
        racc = (racc << n) | (u64)v;
        rbits += n;
        if (rbits >= 32) {
            rbits -= 32;
            u32 x = (u32)(racc >> rbits);
            raw_.push_back((u8)(x >> 24));
            raw_.push_back((u8)(x >> 16));
            raw_.push_back((u8)(x >> 8));
            raw_.push_back((u8)x);
        }
        return v;
    }
    KJ_INLINE void block() {
        if (ops.size() >= CHUNK) {
            flush_chunk();
        }
        blocks += 1;
    }
};

template <class L_ = SBase>
struct SDec {
    using L = L_;
    static constexpr bool DEC = true;
    u32 x0 = 0;
    u32 x1 = 0;
    /// blocks left in the current chunk
    u32 left = 0;
    Slice<u8> data;
    usize pos = 0;
    Slice<u8> rdata;
    usize rpos = 0;
    u64 racc = 0;
    u32 rbits = 0;

    static SDec new_(Slice<u8> data, Slice<u8> raw) {
        SDec d;
        d.data = data;
        d.rdata = raw;
        d.next_chunk();
        return d;
    }
    // (#[cold])
    void next_chunk() {
        // (Rust evaluates `(self.word() << 16) | self.word()` left to right)
        u32 h = word();
        u32 l = word();
        left = (h << 16) | l;
        h = word();
        l = word();
        x0 = (h << 16) | l;
        h = word();
        l = word();
        x1 = (h << 16) | l;
    }
    KJ_INLINE u32 peek() const {
        if (pos + 2 <= data.size()) {
            return ((u32)data[pos] << 8) | (u32)data[pos + 1];
        }
        return 0;
    }
    KJ_INLINE u32 word() {
        u32 w = peek();
        pos += 2;
        return w;
    }
    /// Renormalizes a state without a branch: below RANS_L it takes the next word.
    KJ_INLINE u32 renorm(u32 x) {
        u32 r = (u32)(x < RANS_L);
        u32 w = select_unpredictable<u32>(r != 0, peek(), 0);
        pos += 2 * (usize)r;
        return (x << (r << 4)) | w;
    }
    /// True if the decoder read well past the end of either stream, which valid data never does.
    bool overrun() const { return pos > data.size() + 8 || rpos > rdata.size() + 8; }

    // SIo
    KJ_INLINE usize sym(SCdf& c, u8& cnt, usize n, usize s) {
        s = code(c, s);
        c.template update<L>(cnt, s, n);
        return s;
    }
    KJ_INLINE usize code(const SCdf& c, usize) {
        u32 x = x0;
        u32 slot = x & (PROB_ONE - 1);
        usize s = c.template find<L>(slot);
        std::pair<u32, u32> iv = c.interval(s);
        u32 start = iv.first, freq = iv.second;
        u32 xn = renorm(freq * (x >> PROB_BITS) + slot - start);
        x0 = x1;
        x1 = xn;
        return s;
    }
    KJ_INLINE u32 bit(Bit& p, u32) {
        u32 x = x0;
        u32 slot = x & (PROB_ONE - 1);
        u32 q = (u32)p;
        u32 b = (u32)(slot >= q);
        std::pair<u32, u32> sf = select_unpredictable<std::pair<u32, u32>>(b != 0, {q, PROB_ONE - q}, {0, q});
        u32 start = sf.first, freq = sf.second;
        u32 xn = renorm(freq * (x >> PROB_BITS) + slot - start);
        x0 = x1;
        x1 = xn;
        p = s_adapt_bit(p, b);
        return b;
    }
    KJ_INLINE u32 raw(u32, u32 n) {
        if (rbits < n) {
            u32 w;
            if (rpos + 4 <= rdata.size()) {
                w = ((u32)rdata[rpos] << 24) | ((u32)rdata[rpos + 1] << 16) | ((u32)rdata[rpos + 2] << 8) | (u32)rdata[rpos + 3];
            } else {
                Arr<u8, 4> b{};
                for (usize i = 0; i < 4; i++) {
                    b[i] = rpos + i < rdata.size() ? rdata[rpos + i] : (u8)0;
                }
                w = ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | (u32)b[3];
            }
            rpos += 4;
            racc |= (u64)w << (32 - rbits);
            rbits += 32;
        }
        u32 v = (u32)(racc >> (64 - n));
        racc <<= n;
        rbits -= n;
        return v;
    }
    KJ_INLINE void block() {
        if (left == 0) {
            next_chunk();
        }
        left = left - 1;
    }
};

// ---------------------------------------------------------------------------------------------
// tokens and contexts

constexpr usize S_NLUMA = 24;
/// Bucket of the earlier chroma component's edge count, for the later one.
constexpr Arr<u8, 8> XEQ = {0, 1, 1, 2, 2, 2, 2, 2};
/// Contexts of a chroma edge count from the other components (see `SModel::block`): none, the
/// earlier chroma component's count, the luma reference's magnitudes, or both.
constexpr usize NXE = 20;
/// Bucket of the earlier chroma component's 7x7 count, for the later one.
constexpr Arr<u8, 64> XNZQ = [] {
    Arr<u8, 64> t{};
    usize i = 0;
    while (i < 64) {
        if (i <= 2) {
            t[i] = (u8)i;
        } else if (i <= 4) {
            t[i] = 3;
        } else if (i <= 7) {
            t[i] = 4;
        } else if (i <= 11) {
            t[i] = 5;
        } else if (i <= 17) {
            t[i] = 6;
        } else {
            t[i] = 7;
        }
        i += 1;
    }
    return t;
}();
/// Bucket of the bit length of an edge's summed predicted magnitudes.
constexpr Arr<u8, 16> PSQ = {0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 5, 5, 5, 5};

/// What a block's right and lower neighbours use: its nonzero counts.
struct SInfo {
    u8 nz77 = 0;
    u8 nzr = 0;
    u8 nzc = 0;
    /// token of the DC prediction error
    u8 dct = 0;
    /// signs that agreed minus signs that disagreed with the other components (see `Cross`)
    i8 agree = 0;
    i8 agree2 = 0;
    /// sum of the AC magnitudes (each capped at 4095) if there was a `Cross`
    u32 asum = 0;
    /// decaying memory of how far the left (above) DC extrapolation was off here, in 1/16 steps
    u16 dcl = 0;
    u16 dca = 0;
    /// octave of the summed interior magnitudes (0 if AC was not coded), and of all AC magnitudes
    /// (if DC was coded)
    u8 ea = 0;
    u8 eac = 0;
};

/// Confidence bucket of an agreement score by its magnitude (8 and more alike; 0: from the
/// previous blocks, see `Cross::g`).
constexpr Arr<u8, 9> XCONF = {0, 0, 0, 1, 1, 1, 2, 2, 2};
/// Contexts of a predicted sign from another component's (see `xagree`), and from both
/// references (see `Cross::agree`).
constexpr usize NXA = 7;
constexpr usize NXR = 3 * NXA;

/// The agreement bucket and reference magnitude bucket (< 36) and the predicted sign (true:
/// negative) from reference `r` (in half quantization steps if `half`) with agreement `cum`,
/// `nb`, else `g` (see `Cross`).
KJ_INLINE Option<std::pair<usize, bool>> xpred(const Arr<i16, 64>& r, i32 cum, i32 nb, i32 g, usize pos, bool half) {
    i32 rv = (i32)r[pos & 63];
    i32 sc = 2 * cum + nb;
    if (rv == 0 || (sc == 0 && g == 0)) {
        return std::nullopt;
    }
    usize a = (usize)uabs32(rv);
    constexpr Arr<usize, 6> HB = {0, 0, 1, 2, 2, 3};
    usize rb = half ? HB[std::min<usize>(a, 5)] : std::min<usize>(a, 3);
    if (sc == 0) {
        return std::pair<usize, bool>{32 + rb, (rv < 0) != (g < 0)};
    }
    return std::pair<usize, bool>{((usize)std::min<u32>(uabs32(sc), 8) - 1) * 4 + rb, (rv < 0) != (sc < 0)};
}

/// The context (< NXA) of a sign predicted as `pneg` by how the sign predicted from `r` (see
/// `xpred`) relates to it: none, else agreeing or not by the confidence of the agreement score.
/// Without branches: the operands are unpredictable.
KJ_INLINE usize xagree(const Arr<i16, 64>& r, i32 cum, i32 nb, i32 g, usize pos, bool pneg) {
    i32 rv = (i32)r[pos & 63];
    i32 sc = 2 * cum + nb;
    i32 s = select_unpredictable<i32>(sc != 0, sc, g);
    usize x = 1 + 3 * (usize)(((rv < 0) != (s < 0)) != pneg) + (usize)XCONF[(usize)std::min<u32>(uabs32(sc), 8)];
    return x * (usize)((rv != 0) & (s != 0));
}

/// Signs predicted from the block of an earlier component at the same place (`r`): its sign at
/// the same position, times the sign of the agreement so far (this block's coded coefficients
/// counted twice, plus the neighbours' totals `nb`). `xc`: 0 if `r` is the luma reference (in
/// half quantization steps), 1 if chroma; then `r2` may hold the luma reference as well, with
/// its own agreement.
struct Cross {
    const Arr<i16, 64>* r = nullptr;
    usize xc = 0;
    /// magnitude of this component per unit of `r` and of `r2`, times 256 (see `s_code_stripe`)
    Arr<u32, 2> rho{};
    i32 cum = 0;
    i32 nb = 0;
    /// (Option<&[i16; 64]>: nullptr = None)
    const Arr<i16, 64>* r2 = nullptr;
    i32 cum2 = 0;
    i32 nb2 = 0;
    /// decaying sums of the agreement of the component's previous blocks with `r` and `r2`
    Arr<i32, 2> g{};
    /// sum of the magnitudes coded so far (see `SInfo::asum`)
    u32 own = 0;

    /// The inputs of the interior value prediction from the references at `pos` (see NLSW), in
    /// this component's steps by `rho`, dequantized by `q`; without a sign of their own (the
    /// image's sign of the relation is left to the adapted weights).
    KJ_INLINE std::pair<i32, i32> inputs(usize pos, i32 q) const {
        auto one = [&](const Arr<i16, 64>& rr, u32 rh) -> i32 {
            return (i32)std::clamp<i64>(((i64)rr[pos & 63] * (i64)rh * (i64)q) >> 8, -((i64)1 << 26), (i64)1 << 26);
        };
        i32 x = one(*r, rho[0]);
        if (r2 != nullptr) {
            return {x, one(*r2, rho[1])};
        } else if (xc == 0) {
            return {0, x};
        } else {
            return {x, 0};
        }
    }
    /// The sign context (< NXS) and the predicted sign (true: negative), if there is a
    /// prediction: from `r`, with whether `r2` agrees; else from `r2`.
    KJ_INLINE Option<std::pair<usize, bool>> pred(usize pos) const {
        Option<std::pair<usize, bool>> p1 = xpred(*r, cum, nb, g[0], pos, xc == 0);
        Option<std::pair<usize, bool>> p2 = r2 != nullptr ? xpred(*r2, cum2, nb2, g[1], pos, true) : std::nullopt;
        if (p1 && xc == 0) {
            return std::pair<usize, bool>{p1->first, p1->second};
        }
        if (p1 && !p2) {
            return std::pair<usize, bool>{36 + p1->first * 3, p1->second};
        }
        if (p1 && p2) {
            return std::pair<usize, bool>{36 + p1->first * 3 + 1 + (usize)(p1->second != p2->second), p1->second};
        }
        if (!p1 && p2) {
            return std::pair<usize, bool>{144 + p2->first, p2->second};
        }
        return std::nullopt;
    }
    /// The context (< NXR) of a sign predicted as `pneg` otherwise (see `xagree`): by `r`, else
    /// by `r2`; with whether `r2` agrees as well (if both predict).
    KJ_INLINE usize agree(usize pos, bool pneg) const {
        usize x = xagree(*r, cum, nb, g[0], pos, pneg);
        if (r2 != nullptr) {
            usize x2 = xagree(*r2, cum2, nb2, g[1], pos, pneg);
            usize both = (usize)((x != 0) & (x2 != 0)) * (1 + (usize)(x2 > 3));
            return select_unpredictable<usize>(x != 0, x, x2) + NXA * both;
        }
        return x;
    }
    KJ_INLINE void update(usize pos, i32 x) {
        own += std::min<u32>(uabs32(x), 4095);
        i32 sx = s_signum32(x);
        cum += s_signum32((i32)(*r)[pos & 63]) * sx;
        if (r2 != nullptr) {
            cum2 += s_signum32((i32)(*r2)[pos & 63]) * sx;
        }
    }
};

/// Contexts of `Cross::pred` per zone (interior, edge).
constexpr usize NXS = 180;

/// Weight of the other component's magnitude in the estimate of an interior coefficient.
constexpr u16 XW = 8;
/// The same for the luma reference of the second chroma component.
constexpr u16 XW2 = 4;
/// Decay of the magnitude sums behind `Cross::rho` (a window of about 2^RHO_DECAY blocks).
constexpr u32 RHO_DECAY = 3;

/// Candidate weights g of the gradient in the edge extrapolation, in eighths: each side's profile
/// at the boundary is (1 - g) times its last sample plus g times the linear extrapolation from the
/// last two. Each edge position uses the one with the smallest recent error (decaying sum, by
/// EG_SHIFT).
constexpr Arr<i64, 9> EGS = {0, 1, 2, 3, 4, 5, 6, 7, 8};
constexpr usize NEG = 9;
constexpr u32 EG_SHIFT = 5;

/// The edge extrapolation of one position from its sums `s0`, `sd` (see `SLanes::sums`) and
/// reciprocal `r`, with the gradient weight of the smallest recent error `e`: (the prediction in
/// 1/16 steps, the parts (b0, bd) of it, the weight's index).
KJ_INLINE std::tuple<i32, std::pair<i64, i64>, usize> edge_pred(const Arr<u32, NEG>& e, i32 s0, i32 sd, i64 r) {
    // with gradient weight g (eighths): (b0 + g bd) / 2^20 in 1/16 steps
    i64 b0 = (i64)(s0 >> 8) * r;
    i64 bd = ((i64)(sd >> 8) * r) >> 3;
    // (the first smallest: the minimum of error * 16 + index, without branches)
    u32 m = e[0] << 4;
    for (usize c = 1; c < NEG; c++) {
        m = std::min<u32>(m, (e[c] << 4) | (u32)c);
    }
    usize k = (usize)m & 15;
    return {(i32)std::clamp<i64>((b0 + EGS[k] * bd + ((i64)1 << 19)) >> 20, -((i64)1 << 20), (i64)1 << 20), {b0, bd}, k};
}

/// Sign contexts of the edges without another component's sign, then with each context of it
/// (see NXR; chroma only, fewer), then of DC.
constexpr usize ESIGN_X = 2 * 2 * NTOK * 7 * 4 * 2 * 9 * 2;
constexpr usize ESIGN_XC = 2 * NTOK * 7 * 2;
constexpr usize ESIGN_DC = ESIGN_X + (NXR - 1) * ESIGN_XC;
/// Mantissa contexts of the edges and DC: top bit, then second bit from EMANT2 on.
constexpr usize EMANT2 = 6 * 5 * 4 * 7;
/// The lower bits of the edges from EMANT3 on.
constexpr usize EMANT3 = 2 * EMANT2;
/// Mantissa contexts of `emant2` (by position and neighbourhood): top bit, then second bit from
/// EMANT2_2 on.
constexpr usize EMANT2_2 = 2 * 2 * 7 * NAQ * 7 * 5 * 7;
/// The same for the interior's `imant2` (by token and estimate).
constexpr usize IMANT2_2 = 2 * 11 * NEQ * 5;
/// The same for the DC extrapolation of each side.
constexpr Arr<i64, 9> DGS = {0, 1, 2, 3, 4, 5, 6, 7, 8};
constexpr usize NDGS = 9;
/// Candidate weights of the two sides and of the median predictor (quarters).
constexpr usize NDG = 5;
/// Decay of the recent errors of the DC candidates (`SModel::edc`, `edw`, `edm`; see EG_SHIFT).
constexpr u32 DC_SHIFT = 7;
/// Buckets of the ratio of a block's own boundary errors left and above: below 1/4, 1/2, about
/// even, above 2, 4.
constexpr usize NOB = 5;
/// Weight of the neighbours' DC error memory against a block's own boundary errors.
constexpr u64 DC_MEM = 2;

/// Inputs of the interior value prediction of each position (index into INTERIOR, row v and
/// column u >= 1), in dequantized units: the above block's column u at its last pixel row (the
/// frequency-u profile there), the gradient of its last rows at frequency u, and the sums of
/// this block's coefficients (g, u), g < v, with g even and odd (all coded before it); then the
/// same for row v from the block to the left; then (chroma, else 0) the same coefficient in the
/// earlier chroma component and in the luma reference (see `Cross::inputs`). Weights in units of
/// 2^-12, learned by `komla jtrain`.
constexpr usize NLSW = 10;
constexpr usize NLS = 2 * 49 * NLSW;

/// Bucket of the magnitude of a predicted interior value (1/16 quantization steps): below
/// 1/8, then by octaves up to 16 steps and more.
constexpr usize NPS = 9;
/// Bucket of a coded interior magnitude by token: 1, 2, 3, 4-7, 8-15, 16 and more.
constexpr Arr<u8, 16> SAB = {0, 0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5};
constexpr usize NSAB = 6;
/// Interior sign contexts without another component's sign, then with each context of it (see
/// NXR; chroma only).
constexpr usize ISIGN_X = 2 * 8 * NPS * NSAB;
constexpr usize ISIGN_XC = 8 * NPS * NSAB;
constexpr u32 MU_SHIFT = 6;

/// The interior value prediction of one component with its quantization table folded in.
struct Pred {
    /// q[v][u] times basis v (u) at the last sample, in 2^-12 (natural order)
    Arr<i32, 64> qc{};
    /// q[v][u] times the gradient of basis v (u) at the last sample, in 2^-12
    Arr<i32, 64> gc{};
    Arr<i32, 64> gr{};
    Arr<i32, 64> qr{};
    /// dequantization factors
    Arr<i32, 64> q{};
    /// q[v][u] times basis v (u) at the first sample, and its gradient there, in 2^-12, none for
    /// v = 0 (u = 0): the weights of a block's own coefficients in the edge extrapolation
    Arr<i32, 64> qc0{};
    Arr<i32, 64> gc0{};
    Arr<i32, 64> qr0{};
    Arr<i32, 64> gr0{};
    /// per interior position, the weights of its inputs (in the order of NLSW) in units of
    /// 2^-16 of 1/16 quantization step of the predicted coefficient per dequantized unit
    Arr<Arr<i32, NLSW>, 49> w{};
    /// steps of the sign-sign adaptation of `w` to the image (a fraction of the learned weights)
    Arr<i32, 49> mu{};

    static Pred new_(Slice<i16> lsw, usize cls, const Arr<u16, 64>& q) {
        Pred p{};
        for (usize k = 0; k < 64; k++) {
            i64 x = (i64)q[k];
            p.qc[k] = (i32)(x * COS7[k / 8]);
            p.qr[k] = (i32)(x * COS7[k % 8]);
            p.gc[k] = (i32)(x * (COS7[k / 8] - COS6[k / 8]));
            p.gr[k] = (i32)(x * (COS7[k % 8] - COS6[k % 8]));
            p.q[k] = (i32)x;
            usize v = k / 8, u = k % 8;
            if (v > 0) {
                p.qc0[k] = (i32)(x * COS0[v]);
                p.gc0[k] = (i32)(x * (COS0[v] - COS1[v]));
            }
            if (u > 0) {
                p.qr0[k] = (i32)(x * COS0[u]);
                p.gr0[k] = (i32)(x * (COS0[u] - COS1[u]));
            }
        }
        for (usize j = 0; j < 49; j++) {
            i64 qt = (i64)std::max<u16>(q[(usize)INTERIOR[j]], 1);
            for (usize k = 0; k < NLSW; k++) {
                i64 n = (i64)lsw[(cls * 49 + j) * NLSW + k] << 8;
                p.w[j][k] = (i32)s_div_euclid64(n + qt / 2, qt);
            }
            u32 m = 0;
            for (i32 w : p.w[j]) {
                m += uabs32(w);
            }
            m /= (u32)NLSW;
            p.mu[j] = (i32)std::max<u32>(m >> MU_SHIFT, 1);
        }
        return p;
    }
};

// (S_PRIORS: initial distributions learned from the training set (see `komla jtrain`); empty:
// flat. Defined in the prelude.)

// (the arguments of `SModel::rest` and `SModel::block`)
/// (sign context, predicted negative, predicted magnitude in 1/16 steps, mantissa context,
/// recent error level of the prediction, second mantissa context)
using SRestSign = std::tuple<usize, bool, u32, usize, usize, Option<std::pair<usize, i32>>>;
/// a neighbour block with its `SInfo`
using SNbr = Option<std::pair<const Arr<i16, 64>*, const SInfo*>>;
/// (r, xc, r2 (nullptr = None), rho, g): see `Cross`
using SXRef = Option<std::tuple<const Arr<i16, 64>*, usize, const Arr<i16, 64>*, Arr<u32, 2>, Arr<i32, 2>>>;

/// Adaptive distributions of one stripe.
struct SModel {
    STable nz_hi;
    STable nz_lo;
    SCountedBits zero;
    STable mag;
    STable nze;
    SCountedBits ezero;
    STable emag;
    SCountedBits esign;
    STable esc;
    STable dc;
    SCountedBits emant;
    SCountedBits isign;
    SCountedBits imant;
    SCountedBits csign;
    /// interior prediction weights (see NLSW)
    Vec<i16> lsw;
    /// recent errors of the candidate edge extrapolations (see EGS) per class, edge, position and
    /// activity
    Vec<Arr<u32, NEG>> eg;
    /// the same for DC (see DGS) per class, activity and side, and for the weights of the two
    /// sides (also by NOB) and of the median predictor (both also by the sides' relative activity)
    Arr<Arr<u32, NDGS>, 144> edc{};
    Arr<Arr<u32, NDG>, 24 * NOB * 9> edw{};
    Arr<Arr<u32, NDG>, 24 * 9> edm{};
    // second (and third) distributions or probabilities of the same decisions in other
    // contexts, averaged with the first
    SCountedBits ezero2;
    STable emag2;
    STable emag3;
    STable mag2;
    STable mag3;
    STable dc2;
    STable nz_hi2;
    STable nz_lo2;
    STable nze2;
    SCountedBits emant2;
    SCountedBits imant2;
    /// the weights of the means of the edge magnitudes (by class, direction, position and the
    /// extrapolation's recent error) and of the counts (by class)
    Walk emag_w;
    Walk nz_lo_w;
    Walk nze_w;

    /// A model with the learned initial distributions (flat ones while training).
    static SModel new_() { return SModel::build(); }

    static SModel build() {
        Vec<u32> geo;
        for (u32 t = 0; t < (u32)NTOK; t++) {
            geo.push_back((u32)1 << (14 - t));
        }
        Slice<u32> geo1 = Slice<u32>(geo).subspan(1);
        const Arr<u32, 8> w8 = {8, 8, 8, 8, 8, 8, 8, 8};
        const Arr<u32, 7> w7 = {8, 8, 8, 8, 8, 8, 8};
        const Arr<u32, 8> wn = {64, 32, 16, 8, 4, 2, 1, 1};
        SCdf flat8 = SCdf::new_(8, w8);
        SModel m;
        m.nz_hi = STable::new_(NNZB * (1 + S_NLUMA), 7, SCdf::new_(7, w7));
        m.nz_lo = STable::new_(NNZB * (1 + S_NLUMA) * 7, 8, flat8);
        m.zero = SCountedBits::new_(2 * NREM * 49 * NEQ);
        m.mag = STable::new_(2 * NREM8 * NKZ * NEQ, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.nze = STable::new_(2 * 6 * (12 * 8 + 8 * NXE), 8, SCdf::new_(8, wn));
        m.ezero = SCountedBits::new_(2 * 2 * 7 * 4 * NPB * NAQ * NBE);
        m.emag = STable::new_(2 * 2 * 4 * NTOK * NAQ * NBE * 4, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.esign = SCountedBits::new_(ESIGN_DC + 2 * 4 * 5 * 5 * 2);
        m.esc = STable::new_(4 * 4, 8, flat8);
        m.dc = STable::new_(2 * 11 * 4 * 4 * 10, NTOK, SCdf::new_(NTOK, geo));
        m.emant = SCountedBits::new_(EMANT3 + 4 * 4 * 4 * 7);
        m.isign = SCountedBits::new_(ISIGN_X + (NXR - 1) * ISIGN_XC);
        m.imant = SCountedBits::new_(2 * 11 * 5 * 2);
        m.csign = SCountedBits::new_(2 * NXS * 3);
        m.lsw = Vec<i16>(NLS, 0);
        m.eg = Vec<Arr<u32, NEG>>(1152, Arr<u32, NEG>{1, 1, 1, 1, 0, 1, 1, 1, 1});
        for (auto& x : m.edc) {
            x = Arr<u32, NDGS>{1, 1, 1, 0, 1, 1, 1, 1, 1};
        }
        for (auto& x : m.edw) {
            x = Arr<u32, NDG>{1, 1, 0, 1, 1};
        }
        for (auto& x : m.edm) {
            x = Arr<u32, NDG>{0, 1, 1, 1, 1};
        }
        m.ezero2 = SCountedBits::new_(2 * 2 * 7 * 8 * 8 * 4);
        m.emag2 = STable::new_(2 * 2 * 7 * NTOK * NAQ * 4, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.emag3 = STable::new_(2 * 2 * 7 * NTOK * 12 * 4, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.mag2 = STable::new_(2 * 49 * NEQ * 8, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.mag3 = STable::new_(5 * 2 * 49 * NREM, NTOK - 1, SCdf::new_(NTOK - 1, geo1));
        m.dc2 = STable::new_(24 * 16 * 10, NTOK, SCdf::new_(NTOK, geo));
        m.nz_hi2 = STable::new_(2 * NNZB * NNZB, 7, SCdf::new_(7, w7));
        m.nz_lo2 = STable::new_(2 * NNZB * NNZB * 7, 8, flat8);
        m.nze2 = STable::new_(2 * 2 * 8 * 8 * 8, 8, SCdf::new_(8, wn));
        m.emant2 = SCountedBits::new_(2 * EMANT2_2);
        m.imant2 = SCountedBits::new_(2 * IMANT2_2);
        m.emag_w = Walk::new_(2 * 2 * 7 * 4);
        m.nz_lo_w = Walk::new_(2);
        m.nze_w = Walk::new_(2);
        if (!S_PRIORS.empty()) {
            Slice<u8> p = S_PRIORS;
            bool ok = m.nz_hi.load(p) && m.nz_lo.load(p) && m.zero.load(p) && m.mag.load(p) && m.nze.load(p) && m.ezero.load(p) &&
                      m.emag.load(p) && m.esign.load(p) && m.esc.load(p) && m.dc.load(p) && m.emant.load(p) && m.isign.load(p) &&
                      m.imant.load(p) && m.csign.load(p);
            ok = ok && m.ezero2.load(p) && m.emag2.load(p) && m.emag3.load(p) && m.mag2.load(p) && m.mag3.load(p) && m.dc2.load(p) &&
                 m.nz_hi2.load(p) && m.nz_lo2.load(p) && m.nze2.load(p) && m.emant2.load(p) && m.imant2.load(p);
            if (!(ok && p.size() == 2 * NLS)) {
                panic("priors do not match the model");
            }
            for (usize i = 0; i < m.lsw.size(); i++) {  // (p.size() == 2 * NLS: asserted above)
                m.lsw[i] = (i16)(u16)((u16)p[2 * i] | (u16)((u16)p[2 * i + 1] << 8));
            }
        }
        return m;
    }

    /// Codes the sign of an interior value (`t` = its token, `v` the value), as agreement with
    /// the sign of the prediction `pneg` in context `ctx`, the top mantissa bit by where the
    /// predicted magnitude `pa` (1/16 steps) falls in the token's range (and by the token and the
    /// estimate bucket `nb`), and the other mantissa bits raw.
    template <class I>
    KJ_INLINE i32 irest(I& io, usize t, i32 v, usize esc_ctx, usize cls, usize ctx, bool pneg, u32 pa, usize nb) {
        u32 a = uabs32(v);
        u32 base, low;
        if (t == ESC) {
            usize e = I::DEC ? 0 : (usize)bitlen(a);
            e = 8 + esc.sym(io, esc_ctx, 8, sat_sub<usize>(e, 8));
            base = (u32)1 << (e - 1);
            low = (u32)e - 1;
        } else {
            base = BASE[t];
            low = LOW[t];
        }
        u32 flip = isign.bit(io, ctx, (u32)(v < 0) ^ (u32)pneg);
        u32 m;
        if (low > 0) {
            // where the prediction (1/16 steps) falls in the class and then in the chosen half
            // (2^sh steps each), if the sign agreed with it
            auto rel = [&](u32 lo, u32 sh) -> usize {
                return (usize)std::max<i32>(2 + std::min<i32>(((i32)pa - (i32)(lo << 4)) >> (sh + 4), 2), 1) * (usize)(flip ^ 1);
            };
            u32 half = (u32)1 << (low - 1);
            u32 d = a - base;
            usize mb = (cls * 11 + std::min<usize>(t, 14) - 4) * 5;
            usize mc = ((cls * 11 + std::min<usize>(t, 14) - 4) * NEQ + nb) * 5;
            usize r1 = rel(base, low - 1);
            u32 top = imant.bit2(imant2, io, mb + r1, mc + r1, 2, (d >> (low - 1)) & 1);
            if (low > 1) {
                usize r2 = rel(base + (top << (low - 1)), low - 2);
                u32 sec = imant.bit2(imant2, io, 110 + mb + r2, IMANT2_2 + mc + r2, 2, (d >> (low - 2)) & 1);
                u32 r = low > 2 ? io.raw(d & ((half >> 1) - 1), low - 2) : 0;
                m = base + ((top << (low - 1)) | (sec << (low - 2)) | r);
            } else {
                m = base + (top << (low - 1));
            }
        } else {
            m = base;
        }
        i32 s = -(i32)(flip ^ (u32)pneg);
        return ((i32)m ^ s) - s;
    }

    /// Codes a magnitude class and the raw bits of a value (`t` = its token, `v` the value);
    /// `sign`: raw, or predicted (`Some((sign context, predicted negative, predicted magnitude in
    /// 1/16 steps, mantissa context, recent error level of the prediction, second mantissa
    /// context))`), in which case the top two mantissa bits are also coded with a probability
    /// (with the mean of two if there is a second context); without that, `xs`: the sign
    /// predicted from another component (`Some((context, predicted negative))`).
    template <class I>
    KJ_INLINE i32 rest(I& io, usize t, i32 v, usize esc_ctx, Option<SRestSign> sign, Option<std::pair<usize, bool>> xs) {
        u32 a = uabs32(v);
        u32 neg = (u32)(v < 0);
        u32 base, low;
        if (t == ESC) {
            usize e = I::DEC ? 0 : (usize)bitlen(a);
            e = 8 + esc.sym(io, esc_ctx, 8, sat_sub<usize>(e, 8));
            base = (u32)1 << (e - 1);
            low = (u32)e - 1;
        } else {
            base = BASE[t];
            low = LOW[t];
        }
        u32 m;
        if (sign) {
            usize ctx = std::get<0>(*sign);
            bool pneg = std::get<1>(*sign);
            u32 pm = std::get<2>(*sign);
            usize mctx = std::get<3>(*sign);
            usize eb = std::get<4>(*sign);
            Option<std::pair<usize, i32>> second = std::get<5>(*sign);
            u32 flip = esign.bit(io, ctx, neg ^ (u32)pneg);
            u32 mm;
            if (low > 0) {
                // where the prediction (1/16 steps) falls in the class and then in the
                // chosen half, by halves of the halves (2^sh steps each), if the sign agreed
                // with it
                auto at = [](u32 m_, u32 lo, u32 sh) -> usize {
                    return (usize)std::max<i32>(2 + std::min<i32>(((i32)m_ - (i32)(lo << 4)) >> (sh + 3), 4), 1);
                };
                auto rel = [&](u32 lo, u32 sh) -> usize { return at(pm, lo, sh) * (usize)(flip ^ 1); };
                // (and so the continued block's coefficient, if it has the value's sign)
                auto nrel = [&](i32 nn, u32 lo, u32 sh) -> usize {
                    if (nn != 0 && (nn < 0) == ((flip ^ (u32)pneg) != 0)) {
                        return at(uabs32(nn) << 4, lo, sh);
                    }
                    return 0;
                };
                u32 half = (u32)1 << (low - 1);
                u32 d = a - base;
                usize lc = std::min<usize>((usize)low, 5) - 1;
                usize lb = ((mctx * 5 + lc) * 4 + eb) * 7;
                auto l2 = [&](std::pair<usize, i32> x, u32 lo, u32 sh) -> usize {
                    usize mctx2 = x.first;
                    i32 nn = x.second;
                    return ((mctx2 * 7 + nrel(nn, lo, sh)) * 5 + lc) * 7;
                };
                usize r1 = rel(base, low - 1);
                u32 top;
                if (second) {
                    top = emant.bit2(emant2, io, lb + r1, l2(*second, base, low - 1) + r1, 2, (d >> (low - 1)) & 1);
                } else {
                    top = emant.bit(io, lb + r1, (d >> (low - 1)) & 1);
                }
                if (low > 1) {
                    usize r2 = rel(base + (top << (low - 1)), low - 2);
                    u32 sec;
                    if (second) {
                        sec = emant.bit2(emant2, io, EMANT2 + lb + r2, EMANT2_2 + l2(*second, base + (top << (low - 1)), low - 2) + r2, 2,
                                         (d >> (low - 2)) & 1);
                    } else {
                        sec = emant.bit(io, EMANT2 + lb + r2, (d >> (low - 2)) & 1);
                    }
                    // (the lower bits of edge coefficients the same way, each by its position
                    // below the top)
                    u32 r = 0;
                    if (low > 2 && mctx < 4) {
                        u32 lo = base + (top << (low - 1)) + (sec << (low - 2));
                        for (u32 k = low - 2; k-- > 0;) {
                            u32 b = emant.bit(io, EMANT3 + ((mctx * 4 + (usize)std::min<u32>(low - 3 - k, 3)) * 4 + eb) * 7 + rel(lo, k), (d >> k) & 1);
                            r |= b << k;
                            lo += b << k;
                        }
                    } else if (low > 2) {
                        r = io.raw(d & ((half >> 1) - 1), low - 2);
                    }
                    mm = (top << (low - 1)) | (sec << (low - 2)) | r;
                } else {
                    mm = top << (low - 1);
                }
            } else {
                mm = 0;
            }
            neg = flip ^ (u32)pneg;
            m = base + mm;
        } else if (xs) {
            usize ctx = xs->first;
            bool pneg = xs->second;
            u32 flip = csign.bit(io, ctx * 3 + std::min<usize>(t, 3) - 1, neg ^ (u32)pneg);
            u32 r = low > 0 ? io.raw((a - base) & (((u32)1 << low) - 1), low) : 0;
            neg = flip ^ (u32)pneg;
            m = base + r;
        } else {
            u32 r = io.raw((neg << low) | ((a - base) & (((u32)1 << low) - 1)), low + 1);
            neg = r >> low;
            m = base + (r & (((u32)1 << low) - 1));
        }
        i32 s = -(i32)neg;
        return ((i32)m ^ s) - s;
    }

    /// Codes the first row (`dir` 0, continuing the block above `nbr`) or first column (`dir` 1,
    /// continuing the block to the left) of a block; `pnz`: the neighbours' mean count of nonzero
    /// coefficients in that edge, `nnz`: the count of `nbr` (if there is one), `lv`: the octave of
    /// the summed interior magnitudes (at most 11), `ln`: that of `nbr` relative to it (2 or more
    /// below, within 1, 2 or more above: 0, 1, 2). Returns its nonzero
    /// count and how far its coefficients were from their extrapolations (summed, dequantized, in
    /// sixteenths).
    template <class I>
    KJ_INLINE std::pair<u8, u64> edge(I& io, usize cls, usize dir, Arr<i16, 64>& blk, const Arr<i16, 64>* nbr,
                                      std::pair<const Arr<i16, 64>*, const Arr<i16, 64>*> near, const Pred& pr, const Arr<i64, 64>& rq,
                                      std::pair<usize, usize> nzq_xe, std::pair<usize, usize> lv_ln, usize pnz, usize nnz, Option<Cross>& cross) {
        usize nzq = nzq_xe.first, xe = nzq_xe.second;
        usize lv = lv_ln.first, ln = lv_ln.second;
        const Arr<i16, 64>& near0 = *near.first;
        const Arr<i16, 64>& near1 = *near.second;
        usize step = dir == 0 ? 1 : 8;
        usize across = dir == 0 ? 8 : 1;
        usize actual = 0;
        if (!I::DEC) {
            for (usize i = 1; i < 8; i++) {
                actual += (usize)(blk[i * step] != 0);
            }
        }
        // the sums of the extrapolation below for all positions at once (position 0, DC, is not
        // coded here), in 32 bits, wrapping: exact for the coefficients of 8- and 12-bit images
        Arr<Arr<i32, 8>, 2> sm{};
        if (nbr != nullptr && dir == 0) {
            sm = I::L::sums(*nbr, blk, {&pr.qc, &pr.gc, &pr.qc0, &pr.gc0}, false);
        } else if (nbr != nullptr) {
            sm = I::L::sums(*nbr, blk, {&pr.qr, &pr.gr, &pr.qr0, &pr.gr0}, true);
        }
        const Arr<i32, 8>& e0 = sm[0];
        const Arr<i32, 8>& ed = sm[1];
        // (the weights by position and by the activity of this block and of the one continued)
        auto ge = [&](usize i) -> usize { return (((cls * 2 + dir) * 8 + i) * 12 + lv) * 3 + ln; };
        // the predictions of all positions (the errors of a position's weights move only after
        // it), and the count by their summed magnitudes
        Arr<std::tuple<i32, std::pair<i64, i64>, usize>, 8> pp{};
        u32 psum = 0;
        usize pc = 0;
        if (nbr != nullptr) {
            for (usize j = 1; j < 8; j++) {
                pp[j] = edge_pred(eg[ge(j)], e0[j], ed[j], rq[j * step]);
                i32 x0 = std::get<0>(pp[j]);
                psum += uabs32((x0 + 8) >> 4);
                pc += (usize)(((x0 + 8) >> 4) != 0);
            }
        }
        // (luma blocks have no other component's counts; chroma has them in place of the
        // neighbours'; luma by the interior's activity in place of its count)
        usize ps = (usize)PSQ[(usize)std::min<u32>(bitlen(psum), 15)];
        usize ctx = cls == 0 ? ((dir * 12 + lv) * 8 + pnz) * 6 + ps : 2 * 12 * 8 * 6 + ((dir * 8 + nzq) * 6 + ps) * NXE + xe;
        // and by the count of the block that the edge continues, the number of nonzero
        // coefficients in the interior row (column) next to the edge and the number of positions
        // predicted nonzero
        usize adjc = 0;
        for (usize i = 1; i < 8; i++) {
            adjc += (usize)(blk[i * step + across] != 0);
        }
        usize n = nze.sym2w(nze2, nze_w, cls, io, ctx, (((cls * 2 + dir) * 8 + nnz) * 8 + adjc) * 8 + pc, 8, actual);
        usize rem = n;
        usize i = 1;
        // magnitude of the previous edge coefficient, by token (DC is coded later)
        u32 prev = 0;
        while (rem > 0 && i < 8) {
            usize pos = i * step;
            // the inverse DCT of this frequency along the edge must continue the neighbour's
            // profile at its far side
            // (the last samples, and the gradient), extrapolated by the weight that predicted
            // this position best recently
            i32 p16 = 0;
            Option<std::pair<i64, i64>> accs;
            usize eb = 0;
            if (nbr != nullptr) {
                p16 = std::get<0>(pp[i]);
                accs = std::get<1>(pp[i]);
                usize k = std::get<2>(pp[i]);
                // and its recent mean error: below 2 steps, 4, 8, more
                eb = (usize)std::min<u32>(bitlen(eg[ge(i)][k] >> 10), 3);
            }
            i32 p = std::clamp<i32>((p16 + 8) >> 4, -32767, 32767);
            usize pb = pbucket(p);
            i32 v = (i32)blk[pos];
            // the interior coefficient next to it (same frequency along the edge)
            // and the next one inwards, and the previous edge coefficient
            u32 av = 2 * uabs32((i32)blk[pos + across]) + uabs32((i32)blk[pos + 2 * across]) + prev;
            usize adj = (usize)AQ[(usize)std::min<u32>(av, 31)];
            // the same coefficient in the blocks above and to the left
            // (and in the other component)
            u32 xm = cross ? (std::min<u32>(uabs32((i32)(*cross->r)[pos]), 4095) * cross->rho[0] * 2 + 128) >> 8 : 0;
            usize nm = (usize)BEQ[(usize)std::min<u32>(uabs32((i32)near0[pos]) + uabs32((i32)near1[pos]) + xm, 15)];
            usize cd = (cls * 2 + dir) * 7 + i - 1;
            usize zctx = (((cd * 4 + std::min<usize>(rem, 4) - 1) * NPB + pb) * NAQ + adj) * NBE + nm;
            usize tp = token(uabs32(p));
            usize r4 = std::min<usize>(rem, 4) - 1;
            // the same coefficient of the block that the prediction continues
            i16 nn = dir == 0 ? near0[pos] : near1[pos];
            usize tn = std::min<usize>(token((u32)uabs16(nn)), 11);
            usize m1 = (((((cls * 2 + dir) * 4 + (usize)EZ[i]) * NTOK + tp) * NAQ + adj) * NBE + nm) * 4 + eb;
            // (for chroma, the third by the other component's magnitude in place of the
            // remaining count)
            usize xt = std::min<usize>(token(xm), 3);
            usize r3 = cross ? xt : r4;
            usize e2 = cross ? xt : eb;
            usize m2 = ((cd * NTOK + tp) * NAQ + adj) * 4 + r4;
            usize m3 = ((cd * NTOK + tp) * 12 + tn) * 4 + r3;
            // (the decoder before the zero flag, so that the loads overlap it)
            usize wg = cd * 4 + eb;
            u16 wk = emag_w.get(wg);
            Option<std::pair<SCdf, Arr<u16, 16>>> early;
            if (I::DEC) {
                early = emag.mean_mix<typename I::L>(emag2, emag3, m1, m2, m3, wk);
            }
            // also by position, the remaining count, the block's count and the recent error of
            // the extrapolation (for chroma the other component's magnitude in its place; 3/4 of
            // the mean)
            usize z2 = ((cd * 8 + std::min<usize>(rem, 8) - 1) * 8 + nzq) * 4 + e2;
            // (as many nonzero ones left as positions: all nonzero)
            if (rem == 8 - i || ezero.bit2(ezero2, io, zctx, z2, 3, (u32)(v != 0)) != 0) {
                std::pair<SCdf, Arr<u16, 16>> md = early ? *early : emag.mean_mix<typename I::L>(emag2, emag3, m1, m2, m3, wk);
                const SCdf& mean = md.first;
                const Arr<u16, 16>& d = md.second;
                usize t = emag.sym3(emag2, emag3, io, mean, m1, m2, m3, NTOK - 1, I::DEC ? 0 : token(uabs32(v)) - 1);
                emag_w.learn(wg, mean, d, t, EMAG_SHIFT);
                t = 1 + t;
                // the sign follows the prediction more reliably when the magnitudes agree
                usize dt = (usize)std::clamp<i32>((i32)t - (i32)tp, -3, 3) + 3;
                // whether the extrapolations without and with the full gradient agree in sign
                usize ag = accs ? (usize)((accs->first < 0) == (accs->first + 8 * accs->second < 0)) : 0;
                // and whether the other component's sign agrees with it (and that of the same
                // coefficient in the block that the prediction continues)
                auto ectx = [&](bool pn, usize tp_, usize dt_) -> usize {
                    usize x = cross ? cross->agree(pos, pn) : 0;
                    auto ns = [&](i16 c) -> usize { return c == 0 ? 0 : 1 + (usize)((c < 0) != pn); };
                    usize full = ((((((cls * 2 + dir) * NTOK + tp_) * 7 + dt_) * 4 + eb) * 2 + ag) * 9 + ns(nn) * 3 + ns(blk[pos + across])) * 2 + (usize)pn;
                    return select_unpredictable<usize>(x == 0, full, ESIGN_X + (x - 1) * ESIGN_XC + ((dir * NTOK + tp_) * 7 + dt_) * 2 + (usize)pn);
                };
                // (the mantissa also by position and neighbourhood)
                Option<SRestSign> sign;
                Option<std::pair<usize, bool>> xs;
                if (p != 0) {
                    sign = SRestSign{ectx(p < 0, tp, dt), p < 0, uabs32(p16), cls * 2 + dir, eb, std::pair<usize, i32>{cd * NAQ + adj, (i32)nn}};
                } else if (p16 != 0) {
                    // a prediction below half a step, by sixteenths (in place of dt)
                    sign = SRestSign{ectx(p16 < 0, 0, std::min<usize>((usize)uabs32(p16) - 1, 6)), p16 < 0, uabs32(p16), cls * 2 + dir, eb,
                                     std::pair<usize, i32>{cd * NAQ + adj, (i32)nn}};
                } else {
                    if (cross) {
                        Option<std::pair<usize, bool>> cp = cross->pred(pos);
                        if (cp) {
                            xs = std::pair<usize, bool>{NXS + cp->first, cp->second};
                        }
                    }
                }
                // (an escape's exponent by the octave of the prediction from 128 steps on)
                i32 x = rest(io, t, v, cls * 8 + (usize)std::min<u32>(sat_sub<u32>(bitlen(uabs32(p)), 7), 3), sign, xs);
                if (I::DEC) {
                    blk[pos] = (i16)x;
                }
                if (cross) {
                    cross->update(pos, x);
                }
                prev = (u32)TMAG[t & 15];
                rem -= 1;
            } else {
                prev = 0;
            }
            if (accs) {
                i64 b0 = accs->first, bd = accs->second;
                i64 vv = ((i64)blk[pos] << 24) - b0;
                Arr<u32, NEG>& e = eg[ge(i)];
                for (usize c = 0; c < NEG; c++) {
                    u32 d = (u32)std::min<u64>(uabs64(vv - EGS[c] * bd) >> 20, 1024);
                    e[c] = e[c] - (e[c] >> EG_SHIFT) + d;
                }
            }
            i += 1;
        }
        u64 off = 0;
        if (nbr != nullptr) {
            for (usize j = 1; j < 8; j++) {
                off += s_abs_diff64((i64)blk[j * step] << 4, (i64)std::get<0>(pp[j])) * (u64)pr.q[j * step];
            }
        }
        return {(u8)n, off};
    }

    /// Codes one block. `a`, `l`: the blocks above and to the left with their `SInfo` (`None` if
    /// outside the stripe); `q`: the component's quantization table; `xref`: the block of an
    /// earlier component at the same place, the kind of relation and the luma reference (see
    /// `Cross`); `xinfo`: the `SInfo` of the earlier chroma component's block at the same place.
    /// Returns the block's `SInfo`.
    template <class I>
    KJ_INLINE SInfo block(I& io, usize cls, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, Pred& pr, Arr<i16, 64>& blk, SNbr a, SNbr l,
                          std::pair<const Arr<i16, 64>*, const Arr<i16, 64>*> diag, usize luma, SXRef xref, Option<SInfo> xinfo, bool code_dc,
                          bool code_ac) {
        const Arr<i16, 64>* na;
        const Arr<i16, 64>* nl;
        if (a && l) {
            na = a->first;
            nl = l->first;
        } else if (a) {
            na = a->first;
            nl = a->first;
        } else if (l) {
            na = l->first;
            nl = l->first;
        } else {
            na = &ZERO_BLOCK;
            nl = &ZERO_BLOCK;
        }
        const Arr<i16, 64>* nal = diag.first != nullptr ? diag.first : na;
        const Arr<i16, 64>* nar = diag.second != nullptr ? diag.second : na;
        auto avg = [&](auto f) -> usize {
            if (a && l) {
                return ((usize)f(*a->second) + (usize)f(*l->second) + 1) >> 1;
            } else if (a) {
                return (usize)f(*a->second);
            } else if (l) {
                return (usize)f(*l->second);
            }
            return 0;
        };
        SInfo info{};
        // how far the first row and the first column were from their extrapolations
        std::pair<u64, u64> off = {0, 0};
        u32 isum = 0;
        if (code_ac) {
            i32 nb = (a ? (i32)a->second->agree : 0) + (l ? (i32)l->second->agree : 0);
            i32 nb2 = (a ? (i32)a->second->agree2 : 0) + (l ? (i32)l->second->agree2 : 0);
            Option<Cross> cross;
            if (xref) {
                Cross cr;
                cr.r = std::get<0>(*xref);
                cr.xc = std::get<1>(*xref);
                cr.rho = std::get<3>(*xref);
                cr.cum = 0;
                cr.nb = nb;
                cr.r2 = std::get<2>(*xref);
                cr.cum2 = 0;
                cr.nb2 = nb2;
                cr.g = std::get<4>(*xref);
                cr.own = 0;
                cross = cr;
            }
            usize actual = 0;
            if (!I::DEC) {
                for (u8 p : INTERIOR) {
                    actual += (usize)(blk[(usize)p] != 0);
                }
            }
            // (luma blocks have no hint)
            usize nzb = (usize)NZB[avg([](const SInfo& i) { return i.nz77; }) & 63];
            usize ctx = cls == 0 ? nzb : NNZB + nzb * S_NLUMA + luma;
            // and by the larger and the smaller of the neighbours' counts
            usize za = 0, zl = 0;
            if (a && l) {
                za = (usize)a->second->nz77;
                zl = (usize)l->second->nz77;
            } else if (a || l) {
                const SInfo& x = a ? *a->second : *l->second;
                za = (usize)x.nz77;
                zl = (usize)x.nz77;
            }
            usize c2 = (cls * NNZB + (usize)NZB[std::max(za, zl) & 63]) * NNZB + (usize)NZB[std::min(za, zl) & 63];
            usize hi = nz_hi.sym2(nz_hi2, io, ctx, c2, 7, actual >> 3);
            usize lo = nz_lo.sym2w(nz_lo2, nz_lo_w, cls, io, ctx * 7 + hi, c2 * 7 + hi, 8, actual & 7);
            usize nz77 = hi * 8 + lo;
            info.nz77 = (u8)nz77;
            usize rem = nz77;
            auto zbase = [&](usize rem_) -> usize { return (cls * NREM + (usize)REMB[rem_ & 63]) * 49 * NEQ; };
            usize mbase = cls * NREM8 * NKZ * NEQ;
            usize zrow = zbase(rem);
            // magnitude estimate of each coefficient: a weighted sum of the same coefficient in the
            // neighbouring blocks (capped so that the sum fits; any capped one saturates the
            // bucket) and of the interior coefficients of this block coded before it, by token,
            // added as they are coded (first-row and first-column coefficients come later)
            Arr<u16, 64> est{};
            // the inputs of the interior value prediction (see NLSW) of each column, then of each
            // row, dequantized (in 32 bits, wrapping: exact for the coefficients of 8- and 12-bit
            // images, and they vectorize)
            Arr<Arr<i32, 4>, 8> colv{};
            Arr<Arr<i32, 4>, 8> rowv{};
            if (rem > 0) {
                auto m = [](const Arr<i16, 64>& b, usize k) -> u16 { return std::min<u16>(uabs16(b[k]), 4095); };
                for (usize k = 0; k < 64; k++) {
                    est[k] = (u16)(2 * (m(*na, k) + m(*nl, k)) + m(*nal, k) + m(*nar, k));
                }
                if (cross) {
                    const Cross& c = *cross;
                    // min(1023, m * w >> 8) from the halves of the 16-bit products (m, w <= 4096)
                    auto term = [](u16 m_, u16 w) -> u16 {
                        return std::min<u16>(
                            (u16)((u16)(std::min<u16>((u16)(((u32)m_ * (u32)w) >> 16), 4) << 8) | (u16)((u16)((u32)m_ * (u32)w) >> 8)), 1023);
                    };
                    u16 w = (u16)(XW * (u16)c.rho[0]);
                    for (usize k = 0; k < 64; k++) {
                        est[k] = (u16)(est[k] + term(m(*c.r, k), w));
                    }
                    if (c.r2 != nullptr) {
                        u16 w2 = (u16)(XW2 * (u16)c.rho[1]);
                        for (usize k = 0; k < 64; k++) {
                            est[k] = (u16)(est[k] + term(m(*c.r2, k), w2));
                        }
                    }
                }
                if (a) {
                    Arr<Arr<i32, 8>, 2> sg = I::L::sums(*a->first, ZERO_BLOCK, {&pr.qc, &pr.gc, &pr.qc0, &pr.gc0}, false);
                    for (usize u = 0; u < 8; u++) {
                        colv[u] = {sg[0][u] >> 12, sg[1][u] >> 12, 0, 0};
                    }
                }
                if (l) {
                    Arr<Arr<i32, 8>, 2> st = I::L::sums(*l->first, ZERO_BLOCK, {&pr.qr, &pr.gr, &pr.qr0, &pr.gr0}, true);
                    for (usize v = 0; v < 8; v++) {
                        rowv[v] = {st[0][v] >> 12, st[1][v] >> 12, 0, 0};
                    }
                }
            }
            usize nzq = (usize)NZQ8[nz77 & 63];
            usize i = 0;
            // the estimate of the next position is carried over in a register (read before this
            // position's update of it), so that it does not wait for the update to be stored
            u16 e = est[(usize)INTERIOR[0]];
            while (rem > 0 && i < 49) {
                usize pos = (usize)INTERIOR[i] & 63;
                u8 np = NEXT[i].first;
                u8 ns = NEXT[i].second;
                u16 en = est[(usize)np & 63];
                usize nb_ = (usize)EQ[(usize)std::min<u16>(e, 340)];
                i32 v = (i32)blk[pos];
                if (rem == 49 - i || zero.bit(io, zrow + i * NEQ + nb_, (u32)(v != 0)) != 0) {
                    usize pv = pos / 8, pu = pos % 8;
                    Arr<i32, 4> c = colv[pu];
                    Arr<i32, 4> r = rowv[pv];
                    Arr<i32, 8> f = {c[0], c[1], c[2], c[3], r[0], r[1], r[2], r[3]};
                    // (the references' inputs, chroma only: luma's are 0)
                    Option<std::pair<i32, i32>> xf;
                    if (cross) {
                        xf = cross->inputs(pos, pr.q[pos]);
                    }
                    Arr<i32, NLSW>& w = pr.w[i];
                    i64 pw = 0;
                    for (usize k = 0; k < 8; k++) {
                        pw = pw + (i64)w[k] * (i64)f[k];
                    }
                    if (xf) {
                        pw = pw + (i64)w[8] * (i64)xf->first;
                        pw = pw + (i64)w[9] * (i64)xf->second;
                    }
                    i64 p = pw >> 16;
                    u32 pa = (u32)std::min<u64>(uabs64(p), (u64)1 << 20);
                    // the magnitude by the estimate with the predicted magnitude added
                    usize nm = (usize)EQ[(usize)std::min<u32>((u32)e + (pa >> 1), 340)];
                    usize m1 = mbase + (usize)REM8[rem & 63] + (usize)IZE[i] + nm;
                    // also by position, that bucket and the block's count (5/8 of the mean), and
                    // by position, the remaining count and (chroma) the other component's scaled
                    // coefficient (1/8)
                    usize xt = cross ? 1 + (usize)std::min<u32>((std::min<u32>(uabs32((i32)(*cross->r)[pos]), 4095) * cross->rho[0] * 2 + 128) >> 8, 3) : 0;
                    usize m2 = ((cls * 49 + i) * NEQ + nm) * 8 + nzq;
                    usize m3 = ((xt * 2 + cls) * 49 + i) * NREM + (usize)REMB[rem & 63];
                    SCdf mean = mag.mean3b<typename I::L>(mag2, mag3, m1, m2, m3);
                    usize t = 1 + mag.sym3(mag2, mag3, io, mean, m1, m2, m3, NTOK - 1, I::DEC ? 0 : token(uabs32(v)) - 1);
                    usize pb = std::min<usize>((usize)bitlen(pa >> 1), NPS - 1);
                    // and whether the other component's sign agrees with the prediction's
                    usize xr = cross ? cross->agree(pos, p < 0) : 0;
                    usize sc = ((usize)IZE[i] / NEQ * NPS + pb) * NSAB + (usize)SAB[t & 15];
                    usize sctx = select_unpredictable<usize>(xr == 0, cls * ISIGN_XC + sc, ISIGN_X + (xr - 1) * ISIGN_XC + sc);
                    i32 x = irest(io, t, v, cls * 8 + (usize)std::min<u32>(sat_sub<u32>(bitlen(pa >> 4), 7), 3), cls, sctx, p < 0, pa, nb_);
                    if (I::DEC) {
                        blk[pos] = (i16)x;
                    }
                    if (cross) {
                        cross->update(pos, x);
                    }
                    i32 dq = x * pr.q[pos];
                    i64 e_ = ((i64)x << 20) - pw;
                    // the step with the sign of the error, 0 below half a step
                    i32 mu = select_unpredictable<i32>(e_ < 0, -pr.mu[i], pr.mu[i]);
                    i32 d = select_unpredictable<i32>(uabs64(e_) >= ((u64)1 << 19), mu, 0);
                    // d with the sign of the input, 0 for a zero input
                    auto step = [&](i32& w_, i32 f_) {
                        i32 m_ = f_ >> 31;
                        w_ = w_ + (((d ^ m_) - m_) & -(i32)(f_ != 0));
                    };
                    for (usize k = 0; k < 8; k++) {
                        step(w[k], f[k]);
                    }
                    if (xf) {
                        step(w[8], xf->first);
                        step(w[9], xf->second);
                    }
                    usize k = 2 + (pv & 1), j = 2 + (pu & 1);
                    colv[pu][k] = colv[pu][k] + dq;
                    rowv[pv][j] = rowv[pv][j] + dq;
                    u16 at = TMAG[t & 15];
                    const Arr<u8, 6>& fw = FWD[i];
                    for (usize jj = 0; jj < 6; jj++) {
                        u16& ee = est[(usize)fw[jj] & 63];
                        ee = (u16)(ee + (u16)(at << (u32)(jj < 2)));
                    }
                    en = (u16)(en + (u16)(at << ns));
                    rem -= 1;
                    zrow = zbase(rem);
                }
                e = en;
                i += 1;
            }
            // the edge's count in the earlier chroma component's block and the bucket of the edge's
            // magnitude sum in the luma reference
            auto lb = [](const Arr<i16, 64>& r, usize step) -> usize {
                u32 s = 0;
                for (usize i_ = 1; i_ < 8; i_++) {
                    s += std::min<u32>(uabs32((i32)r[i_ * step]), 64);
                }
                return (usize)(s >= 6) + (usize)(s >= 16) + (usize)(s >= 40);
            };
            auto xe = [&](u8 n, usize step) -> usize {
                if (cross && !xinfo && cross->xc == 0) {
                    return 4 + lb(*cross->r, step);
                }
                if (cross && cross->r2 != nullptr && xinfo) {
                    return 8 + (usize)XEQ[(usize)n & 7] * 4 + lb(*cross->r2, step);
                }
                if (xinfo) {
                    return 1 + (usize)XEQ[(usize)n & 7];
                }
                return 0;
            };
            usize xr = xe(xinfo ? xinfo->nzr : (u8)0, 1);
            usize xc = xe(xinfo ? xinfo->nzc : (u8)0, 8);
            usize zr = avg([](const SInfo& i_) { return i_.nzr; });
            usize zc = avg([](const SInfo& i_) { return i_.nzc; });
            // the octave of the summed interior magnitudes, and the neighbours' relative to it
            isum = 0;
            for (u8 k : INTERIOR) {
                isum += uabs32((i32)blk[(usize)k]);
            }
            info.ea = (u8)bitlen(isum);
            i32 ea = (i32)info.ea;
            usize lv = std::min<usize>((usize)info.ea, 11);
            auto rel = [&](const SNbr& n) -> usize {
                if (!n) {
                    return 1;
                }
                return 1 + (usize)((i32)n->second->ea >= ea + 2) - (usize)((i32)n->second->ea <= ea - 2);
            };
            std::pair<u8, u64> rr = edge(io, cls, 0, blk, a ? a->first : nullptr, {na, nl}, pr, rq, {nzq, xr}, {lv, rel(a)}, zr,
                                         a ? (usize)a->second->nzr & 7 : zr, cross);
            u8 nzr = rr.first;
            u64 or_ = rr.second;
            std::pair<u8, u64> rc = edge(io, cls, 1, blk, l ? l->first : nullptr, {na, nl}, pr, rq, {nzq, xc}, {lv, rel(l)}, zc,
                                         l ? (usize)l->second->nzc & 7 : zc, cross);
            u8 nzc = rc.first;
            u64 oc = rc.second;
            info.nzr = nzr;
            info.nzc = nzc;
            off = {or_, oc};
            if (cross) {
                const Cross& c = *cross;
                info.agree = (i8)std::clamp<i32>(c.cum, -64, 64);
                info.agree2 = (i8)std::clamp<i32>(c.cum2, -64, 64);
                info.asum = c.own;
            }
        }
        if (code_dc) {
            // the mean of the edge column (row) continues the neighbour's last column (row),
            // extrapolated by the gradient weight that predicted that side best recently
            auto side = [&](const Arr<i16, 64>& nb, usize st) -> std::pair<i64, i64> {
                i64 a0 = (i64)nb[0] * q[0] * COS7[0];
                i64 ad = 0;
                for (usize j = 1; j < 8; j++) {
                    usize o = j * st;
                    i64 x = (i64)nb[o] * q[o];
                    i64 y = (i64)blk[o] * q[o];
                    a0 += x * COS7[j] - y * COS0[j];
                    ad += x * (COS7[j] - COS6[j]) - y * (COS0[j] - COS1[j]);
                }
                return {(a0 >> 8) * rq[0], ((ad >> 8) * rq[0]) >> 3};
            };
            Arr<Option<std::pair<i64, i64>>, 2> sides{};
            if (l) {
                sides[0] = side(*l->first, 1);
            }
            if (a) {
                sides[1] = side(*a->first, 8);
            }
            u32 nz = (u32)(u8)(info.nz77 + info.nzr + info.nzc);
            usize nzq = nz == 0 ? 0 : nz <= 3 ? 1 : nz <= 10 ? 2 : 3;
            // the recent errors by class and activity (the octave of the summed AC magnitudes)
            u32 ac = 0;
            for (usize i = 1; i < 8; i++) {
                ac += uabs32((i32)blk[i]) + uabs32((i32)blk[i * 8]);
            }
            info.eac = (u8)bitlen(isum + ac);
            usize ec = cls * 12 + std::min<usize>((usize)info.eac, 11);
            // (each side's gradient weight also by its block's octave relative to this one's)
            i32 eac = (i32)info.eac;
            auto rel = [&](const SNbr& n) -> usize {
                if (!n) {
                    return 1;
                }
                return 1 + (usize)((i32)n->second->eac >= eac + 2) - (usize)((i32)n->second->eac <= eac - 2);
            };
            Arr<usize, 2> es = {ec * 6 + rel(l), ec * 6 + 3 + rel(a)};
            // both sides weighted by quarters (`w` for the left one)
            auto comb = [](std::pair<Option<i32>, Option<i32>> xy, i32 w) -> Option<i32> {
                if (xy.first && xy.second) {
                    return (*xy.first * w + *xy.second * (4 - w) + 2) >> 2;
                }
                if (xy.first) {
                    return *xy.first;
                }
                if (xy.second) {
                    return *xy.second;
                }
                return std::nullopt;
            };
            auto best = [](const Arr<u32, NDG>& e) -> usize {
                u32 m = e[0] << 3;
                for (usize c = 1; c < NDG; c++) {
                    m = std::min<u32>(m, (e[c] << 3) | (u32)c);
                }
                return (usize)m & 7;
            };
            auto bestg = [](const Arr<u32, NDGS>& e) -> usize {
                u32 m = e[0] << 4;
                for (usize c = 1; c < NDGS; c++) {
                    m = std::min<u32>(m, (e[c] << 4) | (u32)c);
                }
                return (usize)m & 15;
            };
            Arr<Option<i32>, 2> ps{};
            for (usize s = 0; s < 2; s++) {
                if (sides[s]) {
                    i64 a0 = sides[s]->first, ad = sides[s]->second;
                    ps[s] = (i32)std::clamp<i64>((a0 + DGS[bestg(edc[es[s]])] * ad + ((i64)1 << 19)) >> 20, -((i64)1 << 20), (i64)1 << 20);
                }
            }
            std::pair<Option<i32>, Option<i32>> xy = {ps[0], ps[1]};
            // the weights of the sides by how this block's first column (left) and first row
            // (above) continued them
            // and as remembered by the blocks above and to the left
            u64 ml = 0, ma = 0;
            if (a && l) {
                ml = (u64)a->second->dcl + (u64)l->second->dcl;
                ma = (u64)a->second->dca + (u64)l->second->dca;
            }
            u64 ol = off.second + DC_MEM * ml * (u64)q[0];
            u64 oa = off.first + DC_MEM * ma * (u64)q[0];
            usize ob = 2 + (usize)(4 * oa < ol) + (usize)(2 * oa < ol) - (usize)(4 * ol < oa) - (usize)(2 * ol < oa);
            usize ew = (ec * NOB + ob) * 9 + rel(l) * 3 + rel(a);
            usize kw = best(edw[ew]);
            // the median predictor from the neighbours' DC, mixed in by quarters
            Option<i32> pm;
            if (a && l) {
                i32 da = (i32)(*a->first)[0];
                i32 dl = (i32)(*l->first)[0];
                i32 g = da + dl - (diag.first != nullptr ? (i32)(*diag.first)[0] : (da + dl) >> 1);
                pm = std::clamp<i32>(g, std::min(da, dl), std::max(da, dl)) << 4;
            } else if (a || l) {
                const Arr<i16, 64>& b = a ? *a->first : *l->first;
                pm = (i32)b[0] << 4;
            }
            auto mix = [&](i32 p, i32 w) -> i32 {
                if (pm) {
                    return (p * (4 - w) + *pm * w + 2) >> 2;
                }
                return p;
            };
            i32 pb = comb(xy, (i32)kw).value_or(0);
            usize em = ec * 9 + rel(l) * 3 + rel(a);
            // (clamped to what the rounded prediction below can represent, so that the
            // rounding `f` stays within half a step: wild extrapolations from damaged coefficients
            // must not push the sign context out of its table)
            i32 p16 = std::clamp<i32>(mix(pb, (i32)best(edm[em])), -(32767 << 4), 32767 << 4);
            usize ub;
            if (xy.first && xy.second) {
                ub = 1 + (usize)std::min<u32>(bitlen(uabs32((*xy.first - *xy.second + 8) >> 4)), 8);
            } else if (xy.first || xy.second) {
                ub = 10;
            } else {
                ub = 0;
            }
            i32 pred = std::clamp<i32>((p16 + 8) >> 4, -32767, 32767);
            i32 d = (i32)blk[0] - pred;
            // how well the neighbours' DC was predicted
            usize dq = (usize)DCQ[avg([](const SInfo& i) { return i.dct; }) & 15];
            // and how far the better side was off here and nearby, in DC steps: below 1, then
            // octaves up to 256 and more
            u64 m = std::min(ol, oa);
            u64 step = 16 * (u64)std::max<i64>(q[0], 1);
            usize dl = 0;
            for (usize k = 1; k < 10; k++) {
                dl += (usize)(m >= (step << (k - 1)));
            }
            // and by the difference of the two extrapolations (and that level; this one by the
            // AC octave in place of the count)
            usize dif = xy.first && xy.second ? token(uabs32((*xy.first - *xy.second + 8) >> 4)) : 15;
            usize t = dc.sym2(dc2, io, (((cls * 11 + ub) * 4 + nzq) * 4 + dq) * 10 + dl, (ec * 16 + dif) * 10 + dl, NTOK,
                              I::DEC ? 0 : token(uabs32(d)));
            info.dct = (u8)t;
            // the sign by the rounding of the prediction
            i32 f = p16 - (pred << 4);
            // and by the sides of the rounded prediction the two extrapolations fall on
            auto side_of = [&](Option<i32> x) -> i32 {
                if (!x) {
                    return 0;
                }
                return (i32)(*x > (pred << 4)) - (i32)(*x < (pred << 4));
            };
            usize vote = (usize)(side_of(xy.first) + side_of(xy.second) + 2);
            usize sctx = ESIGN_DC + (((cls * 4 + std::min<usize>(t, 4) - 1) * 5 + ((usize)uabs32(f) + 1) / 2) * 5 + vote) * 2 + (usize)(f < 0);
            i32 x = t != 0 ? rest(io, t, d, cls * 8 + 4, SRestSign{sctx, f < 0, uabs32(f), 4 + cls, 0, std::nullopt}, std::nullopt) : 0;
            if (I::DEC) {
                blk[0] = (i16)(pred + x);
            }
            i64 v16 = (i64)blk[0] << 4;
            auto mem = [&](auto fm) -> u64 {
                if (a && l) {
                    return ((u64)fm(*a->second) + (u64)fm(*l->second) + 1) >> 1;
                } else if (a) {
                    return (u64)fm(*a->second);
                } else if (l) {
                    return (u64)fm(*l->second);
                }
                return 0;
            };
            Option<i32> o0 = ps[0] ? ps[0] : ps[1];
            Option<i32> o1 = ps[1] ? ps[1] : ps[0];
            u64 el = o0 ? s_abs_diff64(v16, (i64)*o0) : 0;
            u64 ea = o1 ? s_abs_diff64(v16, (i64)*o1) : 0;
            info.dcl = (u16)std::min<u64>((el + mem([](const SInfo& i) { return i.dcl; })) / 2, 65535);
            info.dca = (u16)std::min<u64>((ea + mem([](const SInfo& i) { return i.dca; })) / 2, 65535);
            for (usize s = 0; s < 2; s++) {
                if (sides[s]) {
                    i64 b0 = sides[s]->first, bd = sides[s]->second;
                    i64 vv = (v16 << 20) - b0;
                    for (usize c = 0; c < NDGS; c++) {
                        u32& xx = edc[es[s]][c];
                        u32 dd = (u32)std::min<u64>(uabs64(vv - DGS[c] * bd) >> 20, 1024);
                        xx = xx - (xx >> DC_SHIFT) + dd;
                    }
                }
            }
            if (pm) {
                for (usize c = 0; c < NDG; c++) {
                    u32& xx = edm[em][c];
                    u32 dd = (u32)std::min<u64>(uabs64(v16 - (i64)mix(pb, (i32)c)), 1024);
                    xx = xx - (xx >> DC_SHIFT) + dd;
                }
            }
            if (xy.first && xy.second) {
                for (usize c = 0; c < NDG; c++) {
                    u32& xx = edw[ew][c];
                    u32 dd = (u32)std::min<u64>(uabs64(v16 - (i64)*comb(xy, (i32)c)), 1024);
                    xx = xx - (xx >> DC_SHIFT) + dd;
                }
            }
        }
        return info;
    }
};

/// Codes the blocks of one stripe in MCU-row order. `planes[c]` holds `rows[c]` block rows of
/// component c (`width[c]` blocks of 64 coefficients each): block row `by` of the stripe lives
/// in row `by % rows[c]`, so a ring of two MCU rows is enough (the decoder clears a row before
/// reusing it). `v[c]`: block rows per MCU row; `q[c]`: quantization table (natural order).
/// `emit(my, planes)` is called after every MCU row (it may throw). Returns the model at the end.
template <class I, class F>
KJ_INLINE SModel s_code_stripe(I& io, SliceMut<SliceMut<i16>> planes, Slice<usize> rows, Slice<usize> width, Slice<usize> v, Slice<Extent> ext,
                               Slice<Arr<u16, 64>> q, usize mcu_rows, F&& emit) {
    SModel m = SModel::new_();
    Vec<Arr<i64, 64>> qs;
    for (const Arr<u16, 64>& t : q) {
        Arr<i64, 64> r{};
        for (usize k = 0; k < 64; k++) {
            r[k] = (i64)t[k];
        }
        qs.push_back(r);
    }
    Vec<Arr<i64, 64>> rqs;
    for (const Arr<u16, 64>& t : q) {
        Arr<i64, 64> r{};
        for (usize k = 0; k < 64; k++) {
            r[k] = ((i64)1 << 32) / (COS0[0] * (i64)std::max<u16>(t[k], 1));
        }
        rqs.push_back(r);
    }
    Vec<Pred> preds;
    for (usize c = 0; c < q.size(); c++) {
        preds.push_back(Pred::new_(m.lsw, (usize)(c > 0), q[c]));
    }
    // a step above 16383 saturates the dequantized luma of any nonzero coefficient anyway
    Arr<i16, 64> ql{};
    if (!q.empty()) {
        for (usize k = 0; k < 64; k++) {
            ql[k] = (i16)std::min<u16>(q[0][k], 16383);
        }
    }
    // the reciprocals of half the chroma steps, 65536 / q, as 32768 k + l (both 16-bit)
    Vec<std::pair<Arr<i16, 64>, Arr<i16, 64>>> rcs;
    for (const Arr<u16, 64>& t : q) {
        std::pair<Arr<i16, 64>, Arr<i16, 64>> rc{};
        for (usize k = 0; k < 64; k++) {
            rc.first[k] = (i16)((65536 / (i32)std::max<u16>(t[k], 1)) >> 15);
        }
        for (usize k = 0; k < 64; k++) {
            rc.second[k] = (i16)((65536 / (i32)std::max<u16>(t[k], 1)) & 32767);
        }
        rcs.push_back(rc);
    }
    Vec<Vec<SInfo>> infos;
    for (usize w : width) {
        infos.push_back(Vec<SInfo>(2 * w, SInfo{}));
    }
    using SKey = std::tuple<usize, usize, usize>;
    // the downsampled luma of this MCU row's chroma block rows, by (block row, width, rows per MCU)
    Vec<std::pair<SKey, Vec<Arr<i16, 64>>>> down;
    // and the same requantized for a chroma quantization table, with the AC magnitude sum of
    // every block (as `SInfo::asum`)
    Vec<std::tuple<SKey, Arr<u16, 64>, Vec<Arr<i16, 64>>, Vec<u32>>> lrefs;
    // per component, decaying sums of the AC magnitudes of its blocks and of their references
    // (`Cross::rho`), starting at a ratio of 1 for a chroma reference, 1/2 for the luma one
    Vec<Arr<u32, 4>> mags;
    for (usize c = 0; c < planes.size(); c++) {
        bool chroma_ref = false;
        for (usize k = 1; k < c; k++) {
            if (width[k] == width[c] && v[k] == v[c]) {
                chroma_ref = true;
                break;
            }
        }
        mags.push_back(Arr<u32, 4>{chroma_ref ? (u32)1 << 12 : (u32)1 << 11, (u32)1 << 12, (u32)1 << 11, (u32)1 << 12});
    }
    Vec<Arr<i32, 2>> gs(planes.size(), Arr<i32, 2>{0, 0});
    for (usize my = 0; my < mcu_rows; my++) {
        down.clear();
        lrefs.clear();
        for (usize c = 0; c < planes.size(); c++) {
            usize cls = (usize)(c > 0);
            usize w = width[c];
            Extent e = ext[c];
            usize len = w * 64;
            for (usize r = 0; r < v[c]; r++) {
                usize by = my * v[c] + r;
                bool row_dc = e.dc && by < e.dc_h;
                bool row_ac = e.ac && by < e.ac_h;
                usize slot = by % rows[c];
                SliceMut<SliceMut<i16>> earlier = planes.subspan(0, c);
                SliceMut<i16> plane = planes[c];
                // a row no scan codes (padding below the image in scans of one component) is
                // cleared as well: chroma reads the luma rows at its place, which must be zero here
                // as they are for the encoder, not the rows that last used the slot
                if (I::DEC && by >= rows[c]) {
                    std::fill_n(plane.begin() + (isize)(slot * len), len, (i16)0);
                }
                if (!row_dc && !row_ac) {
                    continue;
                }
                SliceMut<i16> cur;
                Option<Slice<i16>> above;
                if (by == 0) {
                    cur = plane.subspan(slot * len, len);
                } else {
                    usize up = (by - 1) % rows[c];
                    if (up < slot) {
                        cur = plane.subspan(slot * len, len);
                        above = Slice<i16>(plane.subspan(up * len, len));
                    } else {
                        // (Rust: `&mut a[slot * len..(slot + 1) * len]` of the first `up * len`
                        // coefficients, out of bounds (a panic) if up == slot)
                        KJ_ASSERT(!(up == slot && len > 0));
                        cur = plane.subspan(slot * len, len);
                        above = Slice<i16>(plane.subspan(up * len, len));
                    }
                }
                // chroma: the luma blocks at the same place (coded before this row) at the
                // component's resolution and in half its quantization steps
                Option<usize> li;
                if (c > 0 && width[0] % w == 0 && v[0] % v[c] == 0 && (width[0] / w == 1 || width[0] / w == 2) &&
                    (v[0] / v[c] == 1 || v[0] / v[c] == 2)) {
                    for (usize d = 0; d < lrefs.size(); d++) {
                        if (std::get<0>(lrefs[d]) == SKey{by, w, v[c]} && std::get<1>(lrefs[d]) == q[c]) {
                            li = d;
                            break;
                        }
                    }
                }
                if (!li && c > 0 && width[0] % w == 0 && v[0] % v[c] == 0 && (width[0] / w == 1 || width[0] / w == 2) &&
                    (v[0] / v[c] == 1 || v[0] / v[c] == 2)) {
                    usize fx = width[0] / w, fy = v[0] / v[c];
                    Option<usize> found;
                    for (usize d = 0; d < down.size(); d++) {
                        if (down[d].first == SKey{by, w, v[c]}) {
                            found = d;
                            break;
                        }
                    }
                    usize at;
                    if (found) {
                        at = *found;
                    } else {
                        usize w0 = width[0];
                        Slice<i16> luma = earlier[0];
                        auto blk = [&](usize bx, usize i) -> const Arr<i16, 64>* {
                            usize dx = i % fx, dy = std::min<usize>(i / fx, fy - 1);
                            usize s = (by * fy + dy) % rows[0];
                            return s_blk(luma.data() + (s * w0 + bx * fx + dx) * 64);
                        };
                        Vec<Arr<i16, 64>> dv;
                        for (usize bx = 0; bx < w; bx++) {
                            dv.push_back(luma_down({blk(bx, 0), blk(bx, 1), blk(bx, 2), blk(bx, 3)}, fx, fy, ql));
                        }
                        down.push_back({SKey{by, w, v[c]}, std::move(dv)});
                        at = down.size() - 1;
                    }
                    const Arr<i16, 64>& rk = rcs[c].first;
                    const Arr<i16, 64>& rl = rcs[c].second;
                    Vec<Arr<i16, 64>> lr;
                    for (const Arr<i16, 64>& d : down[at].second) {
                        Arr<i16, 64> o{};
                        for (usize k = 0; k < 64; k++) {
                            o[k] = (i16)((i16)(d[k] * rk[k]) + (i16)(((i32)d[k] * (i32)rl[k] + 16384) >> 15));
                        }
                        lr.push_back(o);
                    }
                    Vec<u32> sums;
                    for (const Arr<i16, 64>& b : lr) {
                        u32 s = 0;
                        for (usize k = 1; k < 64; k++) {
                            s += std::min<u32>(uabs32((i32)b[k]), 4095);
                        }
                        sums.push_back(s);
                    }
                    lrefs.push_back({SKey{by, w, v[c]}, q[c], std::move(lr), std::move(sums)});
                    li = lrefs.size() - 1;
                }
                Slice<Arr<i16, 64>> lref;
                Slice<u32> lsum;
                if (li) {
                    lref = std::get<2>(lrefs[*li]);
                    lsum = std::get<3>(lrefs[*li]);
                }
                // and the nearest earlier chroma component with the same block grid
                Option<Slice<i16>> xrow;
                for (usize k = c; k-- > 1;) {
                    if (width[k] == w && v[k] == v[c]) {
                        usize s = by % rows[k];
                        xrow = Slice<i16>(earlier[k].subspan(s * len, len));
                        break;
                    }
                }
                // chroma: the 7x7 count of the earlier chroma component's block at the same place,
                // else the mean 7x7 count of the luma blocks there (coded before) with the bucket of
                // the luma reference's magnitude sum
                auto lsb = [&](usize bx) -> u8 {
                    if (bx < lsum.size()) {
                        u32 s = lsum[bx];
                        return (u8)((u8)(s >= 16) + (u8)(s >= 64) + (u8)(s >= 256));
                    }
                    return 0;
                };
                Vec<u8> hints;
                Vec<SInfo> xinfos;
                Option<usize> kx;
                for (usize k = c; k-- > 1;) {
                    if (width[k] == w && v[k] == v[c]) {
                        kx = k;
                        break;
                    }
                }
                if (kx) {
                    usize k = *kx;
                    xinfos.assign(infos[k].begin() + (isize)((by & 1) * w), infos[k].begin() + (isize)((by & 1) * w + w));
                    for (const SInfo& i : xinfos) {
                        hints.push_back((u8)(16 + XNZQ[(usize)i.nz77 & 63]));
                    }
                } else if (c > 0 && v[0] % v[c] == 0 && width[0] % w == 0) {
                    usize fx = width[0] / w, fy = v[0] / v[c];
                    const Vec<SInfo>& luma = infos[0];
                    usize w0 = width[0];
                    for (usize bx = 0; bx < w; bx++) {
                        usize sum = 0;
                        for (usize dy = 0; dy < fy; dy++) {
                            usize ly = by * fy + dy;
                            for (usize dx = 0; dx < fx; dx++) {
                                sum += (usize)luma[(ly & 1) * w0 + bx * fx + dx].nz77;
                            }
                        }
                        hints.push_back((u8)(LUMAQ[std::min<usize>(sum / (fx * fy), 63)] * 4 + lsb(bx)));
                    }
                }
                SliceMut<SInfo> i0(infos[c].data(), w);
                SliceMut<SInfo> i1(infos[c].data() + w, infos[c].size() - w);
                Slice<SInfo> prev;
                SliceMut<SInfo> now;
                if ((by & 1) == 0) {
                    prev = i1;
                    now = i0;
                } else {
                    prev = i0;
                    now = i1;
                }
                for (usize bx = 0; bx < w; bx++) {
                    bool cd = row_dc && bx < e.dc_w;
                    bool ca = row_ac && bx < e.ac_w;
                    if (!cd && !ca) {
                        now[bx] = SInfo{};
                        continue;
                    }
                    Arr<i16, 64>& blk = *s_blk_mut(cur.data() + bx * 64);
                    SNbr l;
                    if (bx > 0) {
                        l = std::pair<const Arr<i16, 64>*, const SInfo*>{s_blk(cur.data() + (bx - 1) * 64), &now[bx - 1]};
                    }
                    SNbr a;
                    if (above) {
                        a = std::pair<const Arr<i16, 64>*, const SInfo*>{s_blk(above->data() + bx * 64), &prev[bx]};
                    }
                    const Arr<i16, 64>* al = bx > 0 && above ? s_blk(above->data() + (bx - 1) * 64) : nullptr;
                    const Arr<i16, 64>* ar = bx + 1 < std::min(w, std::max(e.ac_w, e.dc_w)) && above ? s_blk(above->data() + (bx + 1) * 64) : nullptr;
                    usize luma = bx < hints.size() ? (usize)hints[bx] : 0;
                    const Arr<u32, 4>& mg = mags[c];
                    auto rho = [](u32 sc, u32 sr) -> u32 { return std::min<u32>((sc << 8) / (sr + 1), 512); };
                    Arr<u32, 2> rhos = {rho(mg[0], mg[1]), rho(mg[2], mg[3])};
                    const Arr<i16, 64>* lrb = bx < lref.size() ? &lref[bx] : nullptr;
                    SXRef xref;
                    if (xrow) {
                        xref = std::tuple<const Arr<i16, 64>*, usize, const Arr<i16, 64>*, Arr<u32, 2>, Arr<i32, 2>>{s_blk(xrow->data() + bx * 64), 1, lrb,
                                                                                                                    rhos, gs[c]};
                    } else if (lrb != nullptr) {
                        xref = std::tuple<const Arr<i16, 64>*, usize, const Arr<i16, 64>*, Arr<u32, 2>, Arr<i32, 2>>{lrb, 0, nullptr, rhos, gs[c]};
                    }
                    io.block();
                    SInfo info = m.block(io, cls, qs[c], rqs[c], preds[c], blk, a, l, {al, ar}, luma, xref,
                                         bx < xinfos.size() ? Option<SInfo>(xinfos[bx]) : std::nullopt, cd, ca);
                    if (xref) {
                        const Arr<i16, 64>* rr = std::get<0>(*xref);
                        usize xc = std::get<1>(*xref);
                        const Arr<i16, 64>* r2 = std::get<2>(*xref);
                        Arr<i32, 2>& g = gs[c];
                        g[0] = g[0] - g[0] / 16 + (i32)info.agree;
                        g[1] = g[1] - g[1] / 16 + (i32)info.agree2;
                        u32 own = info.asum;
                        // the earlier chroma block's sum is in its SInfo if it had a reference
                        u32 rs;
                        if (xc == 0) {
                            rs = lsum[bx];
                        } else if (bx < xinfos.size() && !lref.empty()) {
                            rs = xinfos[bx].asum;
                        } else {
                            rs = 0;
                            for (usize k = 1; k < 64; k++) {
                                rs += std::min<u32>(uabs32((i32)(*rr)[k]), 4095);
                            }
                        }
                        Arr<u32, 4>& mgm = mags[c];
                        mgm[0] = mgm[0] - (mgm[0] >> RHO_DECAY) + own;
                        mgm[1] = mgm[1] - (mgm[1] >> RHO_DECAY) + rs;
                        if (r2 != nullptr) {
                            mgm[2] = mgm[2] - (mgm[2] >> RHO_DECAY) + own;
                            mgm[3] = mgm[3] - (mgm[3] >> RHO_DECAY) + lsum[bx];
                        }
                    }
                    now[bx] = info;
                }
            }
        }
        emit(my, Slice<SliceMut<i16>>(planes.data(), planes.size()));
    }
    return m;
}

template <class L>
KJ_INLINE Option<std::pair<Vec<u8>, Vec<u8>>> s_encode_with(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
    SEnc<L> e = SEnc<L>::new_();
    (void)s_code_stripe(e, planes, g.rows, g.width, g.v, g.ext, g.q, g.mcu_rows, [](usize, Slice<SliceMut<i16>>) {});
    if (!e.ok()) {
        return std::nullopt;
    }
    return e.finish();
}

template <class L, class F>
KJ_INLINE void s_decode_with(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
    SDec<L> d = SDec<L>::new_(rans, raw);
    (void)s_code_stripe(d, planes, g.rows, g.width, g.v, g.ext, g.q, g.mcu_rows, emit);
    if (d.overrun()) {
        fail("corrupt .komla file");
    }
}

#if KJ_X86
KJ_AVX2 KJ_FLATTEN KJ_NOINLINE inline Option<std::pair<Vec<u8>, Vec<u8>>> s_encode_avx2(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
    return s_encode_with<SAvx2>(planes, g);
}

template <class F>
KJ_AVX2 KJ_FLATTEN KJ_NOINLINE void s_decode_avx2(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
    s_decode_with<SAvx2>(rans, raw, planes, g, emit);
}
#endif

/// Codes the coefficients of one stripe; returns (rANS bytes, raw bits), or `None` if they
/// hold values the format cannot represent.
inline Option<std::pair<Vec<u8>, Vec<u8>>> s_encode_stripe(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
#if KJ_X86
    if (has_avx2()) {
        // the CPU has every feature the function is compiled for.
        return s_encode_avx2(planes, g);
    }
#endif
    return s_encode_with<SBase>(planes, g);
}

/// Decodes the coefficients of one stripe into zeroed planes, calling `emit` after every MCU
/// row (see `s_code_stripe`).
template <class F>
void s_decode_stripe(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
#if KJ_X86
    if (has_avx2()) {
        // the CPU has every feature the function is compiled for.
        s_decode_avx2(rans, raw, planes, g, emit);
        return;
    }
#endif
    s_decode_with<SBase>(rans, raw, planes, g, emit);
}

/// Codes bytes with the mean of an order-1 and an order-0 binary model (each byte as 8
/// decisions in the context of the previous byte, and without it); a leading 0 marks bytes
/// stored as they are when that is not larger.
inline Vec<u8> encode_bytes(Slice<u8> data) {
    if (data.empty()) {
        return Vec<u8>(1, 0);
    }
    SEnc<SBase> e = SEnc<SBase>::new_();
    SBits t = SBits::new_(256 * 256);
    SBits t0 = SBits::new_(256);
    usize prev = 0;
    for (u8 b : data) {
        e.block();
        usize node = 1;
        for (i32 i = 7; i >= 0; i--) {
            u32 bit = (u32)((b >> i) & 1);
            t.bit2(t0, e, prev * 256 + node, node, bit);
            node = node * 2 + (usize)bit;
        }
        prev = (usize)b;
    }
    std::pair<Vec<u8>, Vec<u8>> fr = e.finish();
    const Vec<u8>& r = fr.first;
    Vec<u8> out;
    out.reserve(std::min(r.size(), data.size()) + 1);
    if (r.size() < data.size()) {
        out.push_back(1);
        out.insert(out.end(), r.begin(), r.end());
    } else {
        out.push_back(0);
        out.insert(out.end(), data.begin(), data.end());
    }
    return out;
}

/// Inverse of `encode_bytes` for `n` bytes.
inline Vec<u8> decode_bytes(Slice<u8> c, usize n) {
    if (!c.empty() && c[0] == 0 && c.size() == n + 1) {
        return Vec<u8>(c.begin() + 1, c.end());
    }
    if (!c.empty() && c[0] == 1) {
        SDec<SBase> d = SDec<SBase>::new_(c.subspan(1), Slice<u8>{});
        SBits t = SBits::new_(256 * 256);
        SBits t0 = SBits::new_(256);
        Vec<u8> out;
        out.reserve(n);
        usize prev = 0;
        for (usize i = 0; i < n; i++) {
            d.block();
            usize node = 1;
            for (usize k = 0; k < 8; k++) {
                node = node * 2 + (usize)t.bit2(t0, d, prev * 256 + node, node, 0);
            }
            u8 b = (u8)(node - 256);
            out.push_back(b);
            prev = (usize)b;
            if (i % 4096 == 0 && d.overrun()) {
                fail("corrupt .komla file");
            }
        }
        if (d.overrun()) {
            fail("corrupt .komla file");
        }
        return out;
    }
    fail("corrupt .komla file");
}

}  // namespace kj
