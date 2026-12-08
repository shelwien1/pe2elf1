// ===== primitives =====
// Modelling primitives: logistic tables, adaptive counters, mixers and APMs.
// All arithmetic that influences coding is integer or deterministic floating point.

namespace kj {

struct Tables {
    Vec<u16> squash_;   // Rust field `squash` (renamed: clashes with the method `squash`)
    Vec<i16> stretch_;  // Rust field `stretch` (renamed: clashes with the method `stretch`)
    Arr<u32, 1024> recip{};

    // Logistic function: stretch domain (logit * 256, clamped to +-2047) -> 16-bit probability.
    KJ_INLINE u32 squash(i32 d) const {
        usize i = (usize)(std::clamp<i32>(d, -2047, 2047) + 2048);
        return (u32)this->squash_[i];
    }
    // Inverse of squash for a 16-bit probability.
    KJ_INLINE i32 stretch(u32 p16) const { return (i32)this->stretch_[(usize)(p16 >> 4) & 4095]; }
};

const Tables& tables() {
    static const Tables TABLES = [] {
        Vec<u16> squash(4096, 0);
        for (usize i = 0; i < squash.size(); i++) {
            f64 d = ((f64)i - 2048.0) / 256.0;
            f64 p = 65536.0 / (1.0 + exp(-d));
            squash[i] = (u16)std::clamp<i64>(f2i<i64>(std::round(p)), 1, 65535);
        }
        Vec<i16> stretch(4096, 0);
        for (usize i = 0; i < stretch.size(); i++) {
            f64 p = ((f64)i + 0.5) / 4096.0;
            f64 d = 256.0 * ln(p / (1.0 - p));
            stretch[i] = (i16)std::clamp<i64>(f2i<i64>(std::round(d)), -2047, 2047);
        }
        Arr<u32, 1024> recip{};
        for (usize i = 0; i < recip.size(); i++) {
            recip[i] = f2i<u32>(65536.0 * 2.0 / (2.0 * (f64)i + 3.0));
        }
        return Tables{std::move(squash), std::move(stretch), recip};
    }();
    return TABLES;
}

// Hint the CPU to fetch the cache line containing `p` (no-op where unsupported).
template <class T> KJ_INLINE void prefetch(const T* p) {
#if KJ_X86
    _mm_prefetch((const char*)p, _MM_HINT_T0);
#elif defined(__aarch64__)
    __builtin_prefetch((const void*)p, 0, 3);  // prfm pldl1keep
#else
    (void)p;
#endif
}

KJ_INLINE u32 hash2(u32 a, u32 b) {
    u64 h = ((u64)a * 0x9E3779B97F4A7C15ull) ^ ((u64)b * 0xD6E8FEB86659FD93ull);
    h = h ^ (h >> 29);
    return (u32)((h * 0xBF58476D1CE4E5B9ull) >> 32);
}

// Probability counter packed in a u32: 22-bit probability, 10-bit hit count.
KJ_INLINE u32 ctr_p16(u32 e) { return e >> 16; }

constexpr u32 CTR_INIT = ((u32)1 << 31) | 0;

KJ_INLINE void ctr_update(u32& e, u32 bit, u32 limit, const Arr<u32, 1024>& recip) {
    u32 n = e & 1023;
    i64 p = (i64)(e >> 10);
    i64 target = (i64)bit << 22;
    i64 r = (i64)recip[(usize)n];
    i64 np = p + (((target - p) * r) >> 16);
    u32 nn = n < limit ? n + 1 : n;
    e = ((u32)np << 10) | nn;
}

// Table of counter blocks. A context selects a block of `1 << block_bits` counters;
// the binarisation node selects the counter inside the block, so all decisions of one
// sample touch the same one or two cache lines.
struct CtxTable {
    Vec<u32> t;
    usize mask = 0;
    u32 block_bits = 0;
    usize base = 0;
    u32 limit = 0;

    static CtxTable new_(u32 log_blocks, u32 block_bits, u32 limit) {
        return CtxTable::with_init(log_blocks, block_bits, limit, CTR_INIT);
    }
    // Like `new`, with every counter starting at `init` (probability and hit count).
    static CtxTable with_init(u32 log_blocks, u32 block_bits, u32 limit, u32 init) {
        usize n = (usize)1 << (log_blocks + block_bits);
        return CtxTable{Vec<u32>(n, init), ((usize)1 << log_blocks) - 1, block_bits, 0, limit};
    }
    KJ_INLINE void set(u32 h) {
        this->base = ((usize)h & this->mask) << this->block_bits;
        prefetch(this->t.data() + this->base);
    }
    KJ_INLINE u32 p(usize slot) const { return ctr_p16(this->t[this->base + slot]); }
    KJ_INLINE void update(usize slot, u32 bit, const Arr<u32, 1024>& recip) {
        u32 lim = this->limit;
        ctr_update(this->t[this->base + slot], bit, lim, recip);
    }
};

// Weights are clamped to +-4.0 so that `(w * x) >> 4` (|x| <= 2047) summed over up to 64
// inputs fits in an i32; this keeps the dot product in 32-bit SIMD lanes everywhere.
// (Rust: defined after struct Mixer; moved up because Mixer's inline methods use it.)
constexpr i32 W_MAX = (1 << 18) - 1;

// Gated logistic mixer: one weight vector per selector value. Integer arithmetic only
// (wrapping i32 products are exact and identical on every target).
struct Mixer {
    usize n = 0;
    Vec<i32> w;
    usize base = 0;
    u32 pr = 32768;
    i32 dot = 0;
    i32 lr = 0;

    static Mixer new_(usize n, usize nsets, i32 lr, i32 init_w) {
        return Mixer{n, Vec<i32>(n * nsets, init_w), 0, 32768, 0, lr};
    }
    KJ_INLINE i32 mix(Slice<i32> x, usize set, const Tables& t) {
        this->base = set * this->n;
        usize n = this->n;
        const i32* w = this->w.data() + this->base;
        i32 s = 0;
        for (usize i = 0; i < n; i++) {
            s += (w[i] * x[i]) >> 4;
        }
        i32 d = std::clamp<i32>(s >> 12, -2047, 2047);
        this->dot = d;
        this->pr = t.squash(d);
        return d;
    }
    KJ_INLINE void update(Slice<i32> x, u32 bit) {
        i32 err = ((i32)bit << 16) - (i32)this->pr;
        i32 e = (err * this->lr) >> 14;
        usize n = this->n;
        i32* w = this->w.data() + this->base;
        for (usize i = 0; i < n; i++) {
            w[i] = std::clamp<i32>(w[i] + ((x[i] * e) >> 10), -W_MAX, W_MAX);
        }
    }
    void set_lr(i32 lr) { this->lr = lr; }
};

// Adaptive probability map (secondary estimation): refines a probability given a context,
// interpolating between 33 buckets in the stretch domain.
struct Apm {
    Vec<u16> t;
    usize idx = 0;
    u32 wt = 0;
    u32 rate = 0;

    static Apm new_(usize n, u32 rate, const Tables& tb) {
        Vec<u16> t(n * 33, 0);
        for (usize i = 0; i < n; i++) {
            for (usize j = 0; j < 33; j++) {
                t[i * 33 + j] = (u16)std::min<u32>(tb.squash(((i32)j - 16) * 128), 65535);
            }
        }
        return Apm{std::move(t), 0, 0, rate};
    }
    KJ_INLINE u32 pp(i32 d, usize ctx) {
        u32 dd = (u32)(std::clamp<i32>(d, -2047, 2047) + 2048);
        usize lo = (usize)(dd >> 7);
        u32 w = dd & 127;
        usize i = ctx * 33 + lo;
        this->idx = i;
        this->wt = w;
        return ((u32)this->t[i] * (128 - w) + (u32)this->t[i + 1] * w) >> 7;
    }
    KJ_INLINE void update(u32 bit) {
        i32 target = bit != 0 ? 65535 : 0;
        usize i = this->idx;
        i32 w = (i32)this->wt;
        u16& a = this->t[i];
        a = (u16)((i32)a + ((((target - (i32)a) * (128 - w)) >> 7) >> this->rate));
        u16& b = this->t[i + 1];
        b = (u16)((i32)b + ((((target - (i32)b) * w) >> 7) >> this->rate));
    }
};

KJ_INLINE u32 clamp_p(u32 p) { return std::clamp<u32>(p, 16, 65520); }

}  // namespace kj
