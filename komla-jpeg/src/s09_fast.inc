// ===== fast =====
// Fast coefficient model for lossless JPEG recompression.
//
// Each coefficient is one symbol (zero, or a magnitude class that includes the top mantissa
// bit) from an adaptive distribution chosen by its context, so a coefficient costs one decoding
// step instead of a chain of binary decisions. Each block is coded as: the number of nonzero AC
// coefficients (two symbols, conditioned on the neighbours' counts), the AC coefficients in
// zigzag order until all nonzero ones are coded (context: position, number of nonzero
// coefficients left, magnitude of the same coefficient in the blocks above and to the left),
// then DC as the difference from a prediction from the neighbouring DC values. Signs and lower
// mantissa bits, which are close to random, go to a separate stream of raw bits.
//
// Symbols are coded with two interleaved rANS states (the decoder finds a symbol by comparing
// the state's slot with the cumulative frequencies, without division). The encoder runs the
// model forward, records each symbol's frequency interval, and encodes them in reverse.

namespace kj {

// (C++ order: the vector kernels `FSimdOps` / `FAvx2Ops` and the `FLanes` implementors are
// defined before their first non-template use, see below `FCountedBits`.)

/// Adaptive distribution over up to 15 symbols: `c[j]` is the cumulative frequency of the
/// symbols before symbol j (out of 2^15), so symbol s covers `c[s]..c[s + 1]`; `c[0] = 0` and
/// `c[j] = 2^15` from the end of the last symbol on. Every symbol keeps a frequency of at least
/// 1. The number of updates is kept separately (see `FTable`).
struct alignas(32) FCdf {
    Arr<u16, 16> _0;

    /// A distribution over `n` symbols with initial weights `w` (any scale).
    static FCdf new_(usize n, Slice<u32> w);
    /// The symbol whose interval contains `slot` (< 2^15): one less than the number of
    /// cumulative frequencies at or below it, which form a prefix because they increase.
    template <class L> KJ_INLINE usize find(u32 slot) const { return L::find(_0, (u16)slot) - 1; }
    KJ_INLINE std::pair<u32, u32> interval(usize s) const {
        u32 start = (u32)_0[s & 15];
        return {start, (u32)_0[(s + 1) & 15] - start};
    }
    /// Moves every cumulative frequency towards its target by 2^-shift of the distance; `cnt`
    /// counts the updates.
    template <class L> KJ_INLINE void update(u8& cnt, usize s, usize n);
};

constexpr u8 F_LIMIT = 126;

/// Update shift after n updates: log2(n + 2) + 1, between 3 and 8.
constexpr Arr<u32, 128> F_SHIFT = [] {
    Arr<u32, 128> r{};
    usize i = 0;
    while (i < 128) {
        u32 s = 0;
        while (((usize)1 << (s + 1)) <= i + 2) {
            s += 1;
        }
        s += 1;
        r[i] = s < 3 ? 3 : s > 8 ? 8 : s;
        i += 1;
    }
    return r;
}();

inline FCdf FCdf::new_(usize n, Slice<u32> w) {
    KJ_ASSERT((2 <= n && n <= 15) && w.size() == n);
    u64 total = 0;
    for (u32 x : w) total += (u64)x + 1;
    Arr<u16, 16> c;
    c.fill((u16)PROB_ONE);
    c[0] = 0;
    u64 room = (u64)(PROB_ONE - (u32)n);
    u64 acc = 0;
    for (usize j = 1; j < n; j++) {
        acc += (u64)w[j - 1] + 1;
        c[j] = (u16)((u16)(acc * room / total) + (u16)j);
    }
    return FCdf{c};
}

template <class L> KJ_INLINE void FCdf::update(u8& cnt, usize s, usize n) {
    L::update(_0, s + 1, TARGETS.lo[n & 15], TARGETS.hi[n & 15], F_SHIFT[(usize)(cnt & 127)]);
    cnt = (u8)(cnt + (u8)(cnt < F_LIMIT));
}

/// Distributions with their update counts.
struct FTable {
    Vec<FCdf> cdf;
    Vec<u8> cnt;
    usize n = 0;

    static FTable new_(usize len, usize n, const FCdf& init) { return FTable{Vec<FCdf>(len, init), Vec<u8>(len, 0), n}; }
    /// Codes symbol `s` of `n` with distribution `i` (an index bounded by construction).
    template <class I> KJ_INLINE usize sym(I& io, usize i, usize n, usize s) {
        // every index is computed from components that are each masked or clamped to the
        // table's dimensions; `cnt` has the same length
        FCdf& c = cdf[i];
        u8& k = cnt[i];
        return io.sym(c, k, n, s);
    }
    /// (Rust: `Option<()>`; false = None)
    bool load(Slice<u8>& p) {
        for (usize z = 0; z < cdf.size() && z < cnt.size(); z++) {
            FCdf& c = cdf[z];
            u8& k = cnt[z];
            usize len = 2 * (this->n - 1) + 1;
            if (p.size() < len) return false;
            Slice<u8> b = p.subspan(0, len);
            Slice<u8> rest = p.subspan(len);
            for (usize j = 1; j < this->n; j++) {
                c._0[j] = (u16)((u16)b[2 * j - 2] | (u16)((u16)b[2 * j - 1] << 8));
            }
            k = std::min<u8>(b[2 * (this->n - 1)], F_LIMIT);
            p = rest;
        }
        return true;
    }
};

constexpr u32 F_BIT_SHIFT = 6;

/// Moves P(0) towards the coded bit by 2^-F_BIT_SHIFT of the distance (never past the bounds).
KJ_INLINE Bit f_adapt_bit(Bit p, u32 b) {
    i32 q = (i32)p;
    i32 t = b != 0 ? 1 : (i32)PROB_ONE - 1;
    return (Bit)(q + ((t - q) >> F_BIT_SHIFT));
}

/// Binary probabilities.
struct FBits {
    Vec<Bit> p;

    static FBits new_(usize len) { return FBits{Vec<Bit>(len, BIT_INIT)}; }
    /// Codes bit `b` with probability `i` (an index bounded by construction).
    template <class I> KJ_INLINE u32 bit(I& io, usize i, u32 b) { return io.bit(this->p[i], b); }
    /// Loads the probabilities (each followed by an update count, unused here).
    bool load(Slice<u8>& p) {
        for (Bit& x : this->p) {
            if (p.size() < 3) return false;
            Slice<u8> b = p.subspan(0, 3);
            Slice<u8> rest = p.subspan(3);
            x = std::clamp<u16>((u16)((u16)b[0] | (u16)((u16)b[1] << 8)), 1, (u16)((u16)PROB_ONE - 1));
            p = rest;
        }
        return true;
    }
};

/// Binary probabilities that adapt more slowly the more often they have been updated.
struct FCountedBits {
    Vec<Bit> p;
    Vec<u8> cnt;

    static FCountedBits new_(usize len) { return FCountedBits{Vec<Bit>(len, BIT_INIT), Vec<u8>(len, 0)}; }
    /// Codes bit `b` with probability `i` (an index bounded by construction).
    template <class I> KJ_INLINE u32 bit(I& io, usize i, u32 b) {
        // every index is computed from components that are each masked or clamped to the
        // table's dimensions; `cnt` has the same length
        Bit& p = this->p[i];
        u8& k = cnt[i];
        // the coder's own update (at the fixed rate) goes to a copy
        Bit copy = p;
        u32 r = io.bit(copy, b);
        i32 t = r != 0 ? 1 : (i32)PROB_ONE - 1;
        p = (Bit)((i32)p + ((t - (i32)p) >> BIT_SHIFTS[(usize)(k & 127)]));
        k = (u8)(k + (u8)(k < BIT_LIMIT));
        return r;
    }
    bool load(Slice<u8>& p) {
        for (usize z = 0; z < this->p.size() && z < cnt.size(); z++) {
            Bit& x = this->p[z];
            u8& k = cnt[z];
            if (p.size() < 3) return false;
            Slice<u8> b = p.subspan(0, 3);
            Slice<u8> rest = p.subspan(3);
            x = std::clamp<u16>((u16)((u16)b[0] | (u16)((u16)b[1] << 8)), 1, (u16)((u16)PROB_ONE - 1));
            k = std::min<u8>(b[2], BIT_LIMIT);
            p = rest;
        }
        return true;
    }
};

/// Namespaces of the vector kernels (one `impl` per CPU family below).
#if KJ_X86
struct FAvx2Ops {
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
        __m256i d = _mm256_sra_epi16(_mm256_sub_epi16(t, v), _mm_cvtsi32_si128((int)(i32)shift));
        _mm256_storeu_si256(p, _mm256_add_epi16(v, d));
    }
};

struct FSimdOps {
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
        for (usize j = 0; j < 2; j++) {
            __m128i v = _mm_loadu_si128(p + j);
            __m128i mk = _mm_loadu_si128(m + j);
            __m128i t = _mm_or_si128(_mm_and_si128(mk, _mm_loadu_si128(h + j)), _mm_andnot_si128(mk, _mm_loadu_si128(l + j)));
            __m128i d = _mm_sra_epi16(_mm_sub_epi16(t, v), sh);
            _mm_storeu_si128(p + j, _mm_add_epi16(v, d));
        }
    }
};
#else
struct FSimdOps {
    static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
        usize n = 0;
        for (u16 x : c) {
            if (!(x <= slot)) break;
            n += 1;
        }
        return n;
    }

    static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        for (usize i = 0; i < 16; i++) {
            u16 t = i >= j ? hi[i] : lo[i];
            i16 d = (i16)((i16)(u16)(t - c[i]) >> shift);
            c[i] = (u16)(c[i] + (u16)d);
        }
    }
};
#endif

/// The vector operations on a distribution: `find` counts the cumulative frequencies at or
/// below a slot, `update` moves lanes from `j` on towards `hi` and the others towards `lo`.
/// Every implementation computes the same integers.
/// (trait FLanes: implemented by FBase and FAvx2 below as static member functions)

/// SSE2 on x86-64, SIMD128 on WebAssembly, scalar elsewhere.
struct FBase {
    static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) { return FSimdOps::find(c, slot); }
    static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        FSimdOps::update(c, j, lo, hi, shift);
    }
};

#if KJ_X86
/// AVX2 (only used where the CPU has it, see `f_encode_stripe` and `f_decode_stripe`).
struct FAvx2 {
    // only instantiated in code that runs after detecting AVX2.
    // (Rust: #[inline(always)]. Here plain `inline`: GCC and Clang refuse to force-inline an
    // AVX2 function into the generic (baseline-target) FCdf::find/update; KJ_FLATTEN on
    // f_encode_avx2 / f_decode_avx2 inlines the whole chain there.)
    KJ_AVX2 static inline usize find(const Arr<u16, 16>& c, u16 slot) { return FAvx2Ops::find(c, slot); }
    KJ_AVX2 static inline void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
        FAvx2Ops::update(c, j, lo, hi, shift);
    }
};
#endif

/// Source and sink of coded symbols: the encoder codes the symbols it is given, the decoder
/// ignores them and returns what it decodes.
/// (trait FIo, implemented by FEnc and FDec:)
///   static constexpr bool DEC;
///   usize sym(FCdf& c, u8& cnt, usize n, usize s): symbol `s` of an alphabet of `n` symbols;
///     `cnt` counts the distribution's updates.
///   u32 bit(Bit& p, u32 b): bit `b` with adaptive probability `p`.
///   u32 raw(u32 v, u32 n): `n` raw bits (1 to 24), most significant first.
///   void block(): called before the symbols of each block (or byte): chunks of the rANS stream
///     end only between blocks.

template <class L = FBase> struct FEnc {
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

    static FEnc new_() {
        FEnc e;
        e.ops.reserve(CHUNK + 4096);
        return e;
    }
    /// Codes the buffered symbols in reverse as one chunk: its number of blocks and two final
    /// states, then the renormalization words in the order the decoder reads them.
    void flush_chunk() {
        Arr<u32, 2> x = {RANS_L, RANS_L};
        Vec<u16> words;
        words.reserve(ops.size() / 2 + 8);
        for (usize i = ops.size(); i-- > 0;) {
            u32 op = ops[i];
            u32& st = x[i & 1];
            u32 start = op & 0xFFFF;
            u32 freq = (op >> 16) + 1;
            if (st >= (freq << (32 - PROB_BITS))) {
                words.push_back((u16)st);
                st >>= 16;
            }
            st = ((st / freq) << PROB_BITS) + (st % freq) + start;
        }
        for (u32 s : {x[1], x[0], blocks}) {
            words.push_back((u16)s);
            words.push_back((u16)(s >> 16));
        }
        // (Rust: reserve(additional), amortized)
        if (out.capacity() - out.size() < words.size() * 2) out.reserve(std::max(out.capacity() * 2, out.size() + words.size() * 2));
        for (usize i = words.size(); i-- > 0;) {
            u16 w = words[i];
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
        if (!ops.empty() || this->out.empty()) {
            flush_chunk();
        }
        Vec<u8> out = std::move(this->out);
        this->out = Vec<u8>{};
        while (rbits >= 8) {
            rbits -= 8;
            raw_.push_back((u8)(racc >> rbits));
        }
        if (rbits > 0) {
            raw_.push_back((u8)(racc << (8 - rbits)));
        }
        return {std::move(out), std::move(raw_)};
    }

    // ---- FIo ----
    KJ_INLINE usize sym(FCdf& c, u8& cnt, usize n, usize s) {
        // (a symbol out of range, such as the exponent of a DC residual of 16 or more bits from
        // damaged coefficients, cannot be decoded: the stripe is marked and coded with the last
        // symbol instead, and the caller stores the file as it is)
        bad |= s >= n;
        s = std::min<usize>(s, n - 1);
        auto [start, freq] = c.interval(s);
        push(start | ((freq - 1) << 16));
        c.template update<L>(cnt, s, n);
        return s;
    }
    KJ_INLINE u32 bit(Bit& p, u32 b) {
        u32 q = (u32)p;
        push(b != 0 ? (q | ((PROB_ONE - q - 1) << 16)) : ((q - 1) << 16));
        p = f_adapt_bit(p, b);
        return b;
    }
    KJ_INLINE u32 raw(u32 v, u32 n) {
        bad |= !(1 <= n && n <= 24) || (v >> n) != 0;
        n = std::clamp<u32>(n, 1, 24);
        racc = (racc << n) | (u64)v;
        rbits += n;
        if (rbits >= 32) {
            rbits -= 32;
            u32 w = (u32)(racc >> rbits);
            raw_.push_back((u8)(w >> 24));
            raw_.push_back((u8)(w >> 16));
            raw_.push_back((u8)(w >> 8));
            raw_.push_back((u8)w);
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

template <class L = FBase> struct FDec {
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

    static FDec new_(Slice<u8> data, Slice<u8> raw) {
        FDec d;
        d.data = data;
        d.rdata = raw;
        d.next_chunk();
        return d;
    }
    __attribute__((cold)) void next_chunk() {
        // (Rust evaluates `(self.word() << 16) | self.word()` left to right: high word first)
        u32 h = word();
        left = (h << 16) | word();
        h = word();
        x0 = (h << 16) | word();
        h = word();
        x1 = (h << 16) | word();
    }
    KJ_INLINE u32 peek() const {
        if (pos <= pos + 2 && pos + 2 <= data.size()) {
            return (u32)(u16)((u16)((u16)data[pos] << 8) | (u16)data[pos + 1]);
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
        u32 w = peek() & ((u32)0 - r);
        pos += 2 * (usize)r;
        return (x << (r << 4)) | w;
    }
    /// True if the decoder read well past the end of either stream, which valid data never does.
    bool overrun() const { return pos > data.size() + 8 || rpos > rdata.size() + 8; }

    // ---- FIo ----
    KJ_INLINE usize sym(FCdf& c, u8& cnt, usize n, usize /*_s*/) {
        u32 x = x0;
        u32 slot = x & (PROB_ONE - 1);
        usize s = c.template find<L>(slot);
        auto [start, freq] = c.interval(s);
        x = renorm(freq * (x >> PROB_BITS) + slot - start);
        x0 = x1;
        x1 = x;
        c.template update<L>(cnt, s, n);
        return s;
    }
    KJ_INLINE u32 bit(Bit& p, u32 /*_b*/) {
        u32 x = x0;
        u32 slot = x & (PROB_ONE - 1);
        u32 q = (u32)p;
        u32 b = (u32)(slot >= q);
        u32 start, freq;
        if (b != 0) {
            start = q;
            freq = PROB_ONE - q;
        } else {
            start = 0;
            freq = q;
        }
        x = renorm(freq * (x >> PROB_BITS) + slot - start);
        x0 = x1;
        x1 = x;
        p = f_adapt_bit(p, b);
        return b;
    }
    KJ_INLINE u32 raw(u32 /*_v*/, u32 n) {
        // (debug_assert!((1..=24).contains(&n)))
        if (rbits < n) {
            u32 w;
            if (rpos <= rpos + 4 && rpos + 4 <= rdata.size()) {
                w = ((u32)rdata[rpos] << 24) | ((u32)rdata[rpos + 1] << 16) | ((u32)rdata[rpos + 2] << 8) | (u32)rdata[rpos + 3];
            } else {
                Arr<u8, 4> b = {0, 0, 0, 0};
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
        left = left - 1;  // wrapping_sub
    }
};

// ---------------------------------------------------------------------------------------------
// tokens and contexts

constexpr usize F_NLUMA = 4;

/// Edge prediction weights: each side's profile extrapolated to the boundary, (1 - g) times
/// the last sample plus g times the linear extrapolation from the last two (g = EDGE_G / 4).
constexpr i64 EDGE_G = 4;
/// The same for DC (g = DC_G / 4).
constexpr i64 DC_G = 3;
constexpr Arr<i64, 8> DC_FAR = [] {
    Arr<i64, 8> t{};
    usize j = 0;
    while (j < 8) {
        t[j] = COS7[j] + DC_G * (COS7[j] - COS6[j]) / 8;
        j += 1;
    }
    return t;
}();
constexpr Arr<i64, 8> DC_NEAR = [] {
    Arr<i64, 8> t{};
    usize j = 0;
    while (j < 8) {
        t[j] = COS0[j] + DC_G * (COS0[j] - COS1[j]) / 8;
        j += 1;
    }
    return t;
}();
constexpr Arr<i64, 8> EDGE_FAR = [] {
    Arr<i64, 8> t{};
    usize j = 0;
    while (j < 8) {
        t[j] = COS7[j] + EDGE_G * (COS7[j] - COS6[j]) / 8;
        j += 1;
    }
    return t;
}();
constexpr Arr<i64, 8> EDGE_NEAR = [] {
    Arr<i64, 8> t{};
    usize j = 0;
    while (j < 8) {
        t[j] = COS0[j] + EDGE_G * (COS0[j] - COS1[j]) / 8;
        j += 1;
    }
    return t;
}();

/// What a block's right and lower neighbours use: its nonzero counts.
struct FInfo {
    u8 nz77 = 0;
    u8 nzr = 0;
    u8 nzc = 0;
    /// token of the DC prediction error
    u8 dct = 0;
};

KJ_INLINE i32 div_round(i64 n, i64 r) {
    return (i32)std::clamp<i64>(((std::clamp<i64>(n >> 8, -((i64)1 << 40), (i64)1 << 40) * r) + ((i64)1 << 23)) >> 24, -32767, 32767);
}

/// Initial distributions learned from the training set (see `komla jtrain`); empty: flat.
/// (F_PRIORS: defined in the prelude)

/// Adaptive distributions of one stripe.
struct FModel {
    FTable nz_hi;
    FTable nz_lo;
    FCountedBits zero;
    FTable mag;
    FTable nze;
    FCountedBits ezero;
    FTable emag;
    FBits esign;
    FTable esc;
    FTable dc;
    FBits emant;

    /// A model with the learned initial distributions (flat ones while training).
    static FModel new_() { return FModel::build(); }

    static FModel build() {
        Vec<u32> geo;
        for (u32 t = 0; t < (u32)NTOK; t++) geo.push_back((u32)1 << (14 - t));
        Slice<u32> geo1 = Slice<u32>(geo).subspan(1);
        const Arr<u32, 8> w8 = {8, 8, 8, 8, 8, 8, 8, 8};
        const Arr<u32, 7> w7 = {8, 8, 8, 8, 8, 8, 8};
        const Arr<u32, 8> wnze = {64, 32, 16, 8, 4, 2, 1, 1};
        FCdf flat8 = FCdf::new_(8, w8);
        FModel m{
            FTable::new_(2 * NNZB * F_NLUMA, 7, FCdf::new_(7, w7)),
            FTable::new_(2 * NNZB * F_NLUMA * 7, 8, flat8),
            FCountedBits::new_(2 * NREM * 49 * NEQ),
            FTable::new_(2 * NREM8 * NKZ * NEQ, NTOK - 1, FCdf::new_(NTOK - 1, geo1)),
            FTable::new_(2 * 2 * 8 * 8, 8, FCdf::new_(8, wnze)),
            FCountedBits::new_(2 * 2 * 7 * 4 * NPB * NAQ * NBE),
            FTable::new_(2 * 2 * 4 * NTOK * NAQ * NBE, NTOK - 1, FCdf::new_(NTOK - 1, geo1)),
            FBits::new_(2 * 2 * NTOK * 7 * 2),
            FTable::new_(4, 8, flat8),
            FTable::new_(2 * 8 * 4 * 4, NTOK, FCdf::new_(NTOK, geo)),
            FBits::new_(2 * 2 * 5 * 5),
        };
        if (!F_PRIORS.empty()) {
            Slice<u8> p = F_PRIORS;
            bool ok = m.nz_hi.load(p) && m.nz_lo.load(p) && m.zero.load(p) && m.mag.load(p) && m.nze.load(p) && m.ezero.load(p) && m.emag.load(p) && m.esign.load(p) && m.esc.load(p) && m.dc.load(p) && m.emant.load(p);
            if (!(ok && p.empty())) panic("priors do not match the model");
        }
        return m;
    }

    /// Codes a magnitude class and the raw bits of a value (`t` = its token, `v` the value);
    /// `sign`: raw, or predicted (`Some((sign context, predicted negative, predicted magnitude,
    /// mantissa context))`), in which case the top mantissa bit is also coded with a probability.
    template <class I>
    KJ_INLINE i32 rest(I& io, usize t, i32 v, usize esc_ctx, Option<std::tuple<usize, bool, u32, usize>> sign) {
        u32 a = uabs32(v);
        u32 neg = (u32)(v < 0);
        u32 base, low;
        if (t == ESC) {
            usize e = I::DEC ? (usize)0 : (usize)bitlen(a);
            e = 8 + esc.sym(io, esc_ctx, 8, sat_sub<usize>(e, 8));
            base = (u32)1 << (e - 1);
            low = (u32)e - 1;
        } else {
            base = BASE[t];
            low = LOW[t];
        }
        u32 m;
        if (sign) {
            auto [ctx, pneg, pm, mctx] = *sign;
            u32 flip = esign.bit(io, ctx, neg ^ (u32)pneg);
            u32 m_in;
            if (low > 0) {
                // where the prediction falls in the class, if the sign agreed with it
                u32 half = (u32)1 << (low - 1);
                usize rel;
                if (flip != 0) {
                    rel = 0;
                } else if (pm < base) {
                    rel = 1;
                } else if (pm < base + half) {
                    rel = 2;
                } else if (pm < base + 2 * half) {
                    rel = 3;
                } else {
                    rel = 4;
                }
                u32 d = a - base;  // wrapping_sub
                u32 top = emant.bit(io, (mctx * 5 + std::min<usize>((usize)low, 5) - 1) * 5 + rel, (d >> (low - 1)) & 1);
                u32 r = low > 1 ? io.raw(d & (half - 1), low - 1) : 0;
                m_in = (top << (low - 1)) | r;
            } else {
                m_in = 0;
            }
            neg = flip ^ (u32)pneg;
            m = base + m_in;
        } else {
            u32 r = io.raw((neg << low) | ((a - base) & (((u32)1 << low) - 1)), low + 1);
            neg = r >> low;
            m = base + (r & (((u32)1 << low) - 1));
        }
        if (neg != 0) {
            return -(i32)m;
        } else {
            return (i32)m;
        }
    }

    /// Codes the first row (`dir` 0, continuing the block above `nbr`) or first column (`dir` 1,
    /// continuing the block to the left) of a block.
    template <class I>
    KJ_INLINE u8 edge(I& io, usize cls, usize dir, i16* blk, const i16* nbr, std::pair<const i16*, const i16*> near, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, usize nzq, usize pnz) {
        usize step = dir == 0 ? 1 : 8;
        usize across = dir == 0 ? 8 : 1;
        usize actual = 0;
        if (!I::DEC) {
            for (usize i = 1; i < 8; i++) {
                if (blk[i * step] != 0) actual += 1;
            }
        }
        usize n = nze.sym(io, ((cls * 2 + dir) * 8 + nzq) * 8 + pnz, 8, actual);
        usize rem = n;
        usize i = 1;
        // magnitude of the previous edge coefficient, by token (DC is coded later)
        u32 prev = 0;
        while (rem > 0 && i < 8) {
            usize pos = i * step;
            // the inverse DCT of this frequency along the edge must continue the neighbour's
            // profile at its far side
            i32 p;
            if (nbr != nullptr) {
                const i16* nb = nbr;
                i64 acc = (i64)nb[pos] * q[pos] * EDGE_FAR[0];
                for (usize j = 1; j < 8; j++) {
                    usize o = pos + j * across;
                    acc += ((i64)nb[o] * EDGE_FAR[j] - (i64)blk[o] * EDGE_NEAR[j]) * q[o];
                }
                p = div_round(acc, rq[pos]);
            } else {
                p = 0;
            }
            usize pb = pbucket(p);
            i32 v = (i32)blk[pos];
            // the interior coefficient next to it (same frequency along the edge)
            // and the next one inwards, and the previous edge coefficient
            u32 av = 2 * uabs32((i32)blk[pos + across]) + uabs32((i32)blk[pos + 2 * across]) + prev;
            usize adj = (usize)AQ[(usize)std::min<u32>(av, 31)];
            // the same coefficient in the blocks above and to the left
            usize nm = (usize)BEQ[(usize)std::min<u32>(uabs32((i32)near.first[pos]) + uabs32((i32)near.second[pos]), 15)];
            usize zctx = (((((cls * 2 + dir) * 7 + i - 1) * 4 + std::min<usize>(rem, 4) - 1) * NPB + pb) * NAQ + adj) * NBE + nm;
            if (ezero.bit(io, zctx, (u32)(v != 0)) != 0) {
                usize tp = token(uabs32(p));
                usize t = 1 + emag.sym(io, ((((cls * 2 + dir) * 4 + (usize)EZ[i]) * NTOK + tp) * NAQ + adj) * NBE + nm, NTOK - 1, I::DEC ? (usize)0 : token(uabs32(v)) - 1);
                // the sign follows the prediction more reliably when the magnitudes agree
                usize dt = (usize)std::clamp<i32>((i32)t - (i32)tp, -3, 3) + 3;
                Option<std::tuple<usize, bool, u32, usize>> sign;
                if (p != 0) {
                    sign = std::tuple<usize, bool, u32, usize>((((cls * 2 + dir) * NTOK + tp) * 7 + dt) * 2 + (usize)(p < 0), p < 0, uabs32(p), cls * 2 + dir);
                }
                i32 x = rest(io, t, v, cls * 2, sign);
                if (I::DEC) {
                    blk[pos] = (i16)x;
                }
                prev = (u32)TMAG[t & 15];
                rem -= 1;
            } else {
                prev = 0;
            }
            i += 1;
        }
        return (u8)n;
    }

    /// Codes one block. `a`, `l`: the blocks above and to the left with their `FInfo` (`None` if
    /// outside the stripe); `q`: the component's quantization table. Returns the block's `FInfo`.
    template <class I>
    KJ_INLINE FInfo block(I& io, usize cls, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, i16* blk, Option<std::pair<const i16*, const FInfo*>> a, Option<std::pair<const i16*, const FInfo*>> l, std::pair<const i16*, const i16*> diag, usize luma, bool code_dc, bool code_ac) {
        const i16* na;
        const i16* nl;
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
            na = ZERO_BLOCK.data();
            nl = ZERO_BLOCK.data();
        }
        const i16* nal = diag.first != nullptr ? diag.first : na;
        const i16* nar = diag.second != nullptr ? diag.second : na;
        auto avg = [&](u8 FInfo::*f) -> usize {
            if (a && l) return ((usize)(a->second->*f) + (usize)(l->second->*f) + 1) >> 1;
            if (a) return (usize)(a->second->*f);
            if (l) return (usize)(l->second->*f);
            return 0;
        };
        FInfo info{};
        if (code_ac) {
            usize actual = 0;
            if (!I::DEC) {
                for (usize k = 0; k < 49; k++) {
                    if (blk[(usize)INTERIOR[k]] != 0) actual += 1;
                }
            }
            usize ctx = (cls * NNZB + (usize)NZB[avg(&FInfo::nz77) & 63]) * F_NLUMA + luma;
            usize hi = nz_hi.sym(io, ctx, 7, actual >> 3);
            usize lo = nz_lo.sym(io, ctx * 7 + hi, 8, actual & 7);
            usize nz77 = hi * 8 + lo;
            info.nz77 = (u8)nz77;
            usize rem = nz77;
            auto zbase = [cls](usize rem) -> usize { return (cls * NREM + (usize)REMB[rem & 63]) * 49 * NEQ; };
            usize mbase = cls * NREM8 * NKZ * NEQ;
            usize zrow = zbase(rem);
            // magnitude estimate of each coefficient: a weighted sum of the same coefficient in the
            // neighbouring blocks (capped so that the sum fits; any capped one saturates the
            // bucket) and of the interior coefficients of this block coded before it, by token,
            // added as they are coded (first-row and first-column coefficients come later)
            Arr<u16, 64> est{};
            if (rem > 0) {
                auto m = [](const i16* b, usize k) -> u16 { return std::min<u16>(uabs16(b[k]), 4095); };
                for (usize k = 0; k < 64; k++) {
                    est[k] = (u16)(2 * (u16)(m(na, k) + m(nl, k)) + m(nal, k) + m(nar, k));
                }
            }
            usize i = 0;
            // the estimate of the next position is carried over in a register (read before this
            // position's update of it), so that it does not wait for the update to be stored
            u16 e = est[(usize)INTERIOR[0]];
            while (rem > 0 && i < 49) {
                usize pos = (usize)INTERIOR[i] & 63;
                auto [np, ns] = NEXT[i];
                u16 en = est[(usize)np & 63];
                usize nb = (usize)EQ[(usize)std::min<u16>(e, 340)];
                i32 v = (i32)blk[pos];
                if (zero.bit(io, zrow + i * NEQ + nb, (u32)(v != 0)) != 0) {
                    usize t = 1 + mag.sym(io, mbase + (usize)REM8[rem & 63] + (usize)IZE[i] + nb, NTOK - 1, I::DEC ? (usize)0 : token(uabs32(v)) - 1);
                    i32 x = rest(io, t, v, cls * 2, std::nullopt);
                    if (I::DEC) {
                        blk[pos] = (i16)x;
                    }
                    u16 a = TMAG[t & 15];
                    const Arr<u8, 6>& f = FWD[i];
                    for (usize j = 0; j < 6; j++) {
                        u8 k = f[j];
                        u16& e = est[(usize)k & 63];
                        e = (u16)(e + (u16)(a << (u32)(j < 2)));  // wrapping_add
                    }
                    en = (u16)(en + (u16)(a << ns));  // wrapping_add
                    rem -= 1;
                    zrow = zbase(rem);
                }
                e = en;
                i += 1;
            }
            usize nzq = (usize)NZQ8[nz77 & 63];
            info.nzr = edge(io, cls, 0, blk, a ? a->first : nullptr, {na, nl}, q, rq, nzq, avg(&FInfo::nzr));
            info.nzc = edge(io, cls, 1, blk, l ? l->first : nullptr, {na, nl}, q, rq, nzq, avg(&FInfo::nzc));
        }
        if (code_dc) {
            // the mean of the edge column (row) continues the neighbour's last column (row)
            Option<i32> from_left;
            if (l) {
                const i16* lb = l->first;
                i64 sum = 0;
                for (usize u = 1; u < 8; u++) sum += ((i64)lb[u] * DC_FAR[u] - (i64)blk[u] * DC_NEAR[u]) * q[u];
                i64 acc = (i64)lb[0] * q[0] * DC_FAR[0] + sum;
                from_left = div_round(acc, rq[0]);
            }
            Option<i32> from_above;
            if (a) {
                const i16* ab = a->first;
                i64 sum = 0;
                for (usize v = 1; v < 8; v++) sum += ((i64)ab[v * 8] * DC_FAR[v] - (i64)blk[v * 8] * DC_NEAR[v]) * q[v * 8];
                i64 acc = (i64)ab[0] * q[0] * DC_FAR[0] + sum;
                from_above = div_round(acc, rq[0]);
            }
            i32 pred;
            usize ub;
            if (from_left && from_above) {
                i32 x = *from_left, y = *from_above;
                pred = (x + y) >> 1;
                ub = 1 + (usize)std::min<u32>(bitlen(uabs32(x - y)), 6);
            } else if (from_left) {
                pred = *from_left;
                ub = 7;
            } else if (from_above) {
                pred = *from_above;
                ub = 7;
            } else {
                pred = 0;
                ub = 0;
            }
            u32 nz = (u32)(u8)(info.nz77 + info.nzr + info.nzc);
            usize nzq;
            if (nz == 0) {
                nzq = 0;
            } else if (nz <= 3) {
                nzq = 1;
            } else if (nz <= 10) {
                nzq = 2;
            } else {
                nzq = 3;
            }
            i32 d = (i32)blk[0] - pred;
            // how well the neighbours' DC was predicted
            usize dq = (usize)DCQ[avg(&FInfo::dct) & 15];
            usize t = dc.sym(io, ((cls * 8 + ub) * 4 + nzq) * 4 + dq, NTOK, I::DEC ? (usize)0 : token(uabs32(d)));
            info.dct = (u8)t;
            i32 x = t != 0 ? rest(io, t, d, cls * 2 + 1, std::nullopt) : 0;
            if (I::DEC) {
                blk[0] = (i16)(pred + x);
            }
        }
        return info;
    }
};

/// Which blocks of a component a stripe codes.
struct Extent {
    /// DC and AC coded at all
    bool dc = false, ac = false;
    /// coded blocks: columns, and rows relative to the stripe's first row
    usize dc_w = 0, dc_h = 0, ac_w = 0, ac_h = 0;
};

/// Codes the blocks of one stripe in MCU-row order. `planes[c]` holds `rows[c]` block rows of
/// component c (`width[c]` blocks of 64 coefficients each): block row `by` of the stripe lives
/// in row `by % rows[c]`, so a ring of two MCU rows is enough (the decoder clears a row before
/// reusing it). `v[c]`: block rows per MCU row; `q[c]`: quantization table (natural order).
/// `emit(my, planes)` is called after every MCU row (it may throw).
template <class I, class F>
KJ_INLINE FModel f_code_stripe(I& io, SliceMut<SliceMut<i16>> planes, Slice<usize> rows, Slice<usize> width, Slice<usize> v, Slice<Extent> ext, Slice<Arr<u16, 64>> q, usize mcu_rows, F&& emit) {
    FModel m = FModel::new_();
    Vec<Arr<i64, 64>> qs;
    for (const Arr<u16, 64>& t : q) {
        Arr<i64, 64> r;
        for (usize k = 0; k < 64; k++) r[k] = (i64)t[k];
        qs.push_back(r);
    }
    Vec<Arr<i64, 64>> rqs;
    for (const Arr<u16, 64>& t : q) {
        Arr<i64, 64> r;
        for (usize k = 0; k < 64; k++) r[k] = ((i64)1 << 32) / (COS0[0] * (i64)std::max<u16>(t[k], 1));
        rqs.push_back(r);
    }
    Vec<Vec<FInfo>> infos;
    for (usize w : width) infos.push_back(Vec<FInfo>(2 * w, FInfo{}));
    for (usize my = 0; my < mcu_rows; my++) {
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
                // a row no scan codes is cleared as well, so that the decoder's planes hold zeros
                // there as the encoder's do
                if (I::DEC && by >= rows[c]) {
                    SliceMut<i16> z = planes[c].subspan(slot * len, len);
                    std::fill(z.begin(), z.end(), (i16)0);
                }
                if (!row_dc && !row_ac) {
                    continue;
                }
                // (Rust splits the plane with split_at_mut for the borrow checker: `cur` is row
                // `slot`, `above` row `(by - 1) % rows[c]`, which differs from `slot` whenever
                // `by > 0` with the geometries the callers build)
                SliceMut<i16> cur;
                const i16* above = nullptr;
                if (by == 0) {
                    cur = planes[c].subspan(slot * len, len);
                } else {
                    usize up = (by - 1) % rows[c];
                    cur = planes[c].subspan(slot * len, len);
                    above = planes[c].subspan(up * len, len).data();
                }
                // chroma: mean 7x7 count of the luma blocks at the same place (coded before)
                Vec<u8> hints;
                if (c > 0 && v[0] % v[c] == 0 && width[0] % w == 0) {
                    usize fx = width[0] / w, fy = v[0] / v[c];
                    const Vec<FInfo>& luma = infos[0];
                    usize w0 = width[0];
                    hints.reserve(w);
                    for (usize bx = 0; bx < w; bx++) {
                        usize sum = 0;
                        for (usize dy = 0; dy < fy; dy++) {
                            usize ly = by * fy + dy;
                            for (usize dx = 0; dx < fx; dx++) {
                                sum += (usize)luma[(ly & 1) * w0 + bx * fx + dx].nz77;
                            }
                        }
                        hints.push_back(LUMAQ[std::min<usize>(sum / (fx * fy), 63)]);
                    }
                }
                FInfo* i0 = infos[c].data();
                FInfo* i1 = infos[c].data() + w;
                const FInfo* prev;
                FInfo* now;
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
                        now[bx] = FInfo{};
                        continue;
                    }
                    i16* blk = cur.data() + bx * 64;
                    Option<std::pair<const i16*, const FInfo*>> l;
                    if (bx > 0) l = std::pair<const i16*, const FInfo*>(cur.data() + (bx - 1) * 64, &now[bx - 1]);
                    Option<std::pair<const i16*, const FInfo*>> a;
                    if (above != nullptr) a = std::pair<const i16*, const FInfo*>(above + bx * 64, &prev[bx]);
                    const i16* al = bx > 0 && above != nullptr ? above + (bx - 1) * 64 : nullptr;
                    const i16* ar = bx + 1 < std::min<usize>(w, std::max<usize>(e.ac_w, e.dc_w)) && above != nullptr ? above + (bx + 1) * 64 : nullptr;
                    usize luma = bx < hints.size() ? (usize)hints[bx] : 0;
                    io.block();
                    FInfo info = m.block(io, cls, qs[c], rqs[c], blk, a, l, std::pair<const i16*, const i16*>(al, ar), luma, cd, ca);
                    now[bx] = info;
                }
            }
        }
        emit(my, Slice<SliceMut<i16>>(planes.data(), planes.size()));
    }
    return m;
}

/// Geometry of a stripe for `f_encode_stripe` and `f_decode_stripe`; `rows[c]`: block rows held
/// per component (see `f_code_stripe`).
struct Geometry {
    Slice<usize> rows, width, v;
    Slice<Extent> ext;
    Slice<Arr<u16, 64>> q;
    usize mcu_rows = 0;
};

template <class L>
Option<std::pair<Vec<u8>, Vec<u8>>> f_encode_with(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
    FEnc<L> e = FEnc<L>::new_();
    (void)f_code_stripe(e, planes, g.rows, g.width, g.v, g.ext, g.q, g.mcu_rows, [](usize, Slice<SliceMut<i16>>) {});
    if (!e.ok()) {
        return std::nullopt;
    }
    return e.finish();
}

template <class L, class F>
void f_decode_with(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
    FDec<L> d = FDec<L>::new_(rans, raw);
    (void)f_code_stripe(d, planes, g.rows, g.width, g.v, g.ext, g.q, g.mcu_rows, emit);
    if (d.overrun()) {
        fail("corrupt .komla file");
    }
}

#if KJ_X86
KJ_AVX2 KJ_FLATTEN KJ_NOINLINE inline Option<std::pair<Vec<u8>, Vec<u8>>> f_encode_avx2(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
    return f_encode_with<FAvx2>(planes, g);
}

template <class F>
KJ_AVX2 KJ_FLATTEN KJ_NOINLINE void f_decode_avx2(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
    f_decode_with<FAvx2>(rans, raw, planes, g, emit);
}
#endif

/// Codes the coefficients of one stripe; returns (rANS bytes, raw bits), or `None` if they
/// hold values the format cannot represent.
inline Option<std::pair<Vec<u8>, Vec<u8>>> f_encode_stripe(SliceMut<SliceMut<i16>> planes, const Geometry& g) {
#if KJ_X86
    if (has_avx2()) {
        // the CPU has every feature the function is compiled for.
        return f_encode_avx2(planes, g);
    }
#endif
    return f_encode_with<FBase>(planes, g);
}

/// Decodes the coefficients of one stripe into zeroed planes, calling `emit` after every MCU
/// row (see `f_code_stripe`). Errors (from the data or from `emit`) throw.
template <class F>
void f_decode_stripe(Slice<u8> rans, Slice<u8> raw, SliceMut<SliceMut<i16>> planes, const Geometry& g, F&& emit) {
#if KJ_X86
    if (has_avx2()) {
        // the CPU has every feature the function is compiled for.
        f_decode_avx2(rans, raw, planes, g, emit);
        return;
    }
#endif
    f_decode_with<FBase>(rans, raw, planes, g, emit);
}

}  // namespace kj
