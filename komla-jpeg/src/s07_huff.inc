// ===== huff =====
// Fast regeneration of JPEG scan data from coefficients.
//
// Produces exactly the bytes of `encode_scan` (libjpeg's encoder rules), but walks the
// nonzero coefficients of each block through a bit mask in zigzag order instead of testing all
// 64, writes each code together with its value bits, and moves whole 32-bit words to the
// output when they contain no 0xFF byte. The choices the coefficients do not determine come
// from a `Side`, which can be decoded before any scan (unlike the adaptive side coder of the
// default mode), so scans and stripes can be regenerated independently.

namespace kj {

/// What a scan's coefficients do not determine, as the fast container stores it.
struct Side {
    /// padding bits of every flush; empty if they were all ones (what libjpeg writes)
    Vec<u8> pads;
    /// bytes after the final flush, before the next marker
    Vec<u8> garbage;
    /// end-of-band events of a progressive AC scan (numbered over the scan) at which the
    /// encoder had a choice and decided against libjpeg's rule
    Vec<u32> eob_flips;

    bool operator==(const Side&) const = default;
};

/// Zigzag index of each natural (row-major) position.
constexpr Arr<u8, 64> ZIGZAG = [] {
    Arr<u8, 64> t{};
    usize k = 0;
    while (k < 64) {
        t[NATURAL[k]] = (u8)k;
        k += 1;
    }
    return t;
}();

/// `ZZ[b][m]`: the zigzag-order bits of natural positions 8b..8b+8 whose bits are set in m.
constexpr Arr<Arr<u64, 256>, 8> ZZ = [] {
    Arr<Arr<u64, 256>, 8> t{};
    usize b = 0;
    while (b < 8) {
        usize m = 0;
        while (m < 256) {
            u64 v = 0;
            usize j = 0;
            while (j < 8) {
                if ((m & ((usize)1 << j)) != 0) {
                    v |= (u64)1 << ZIGZAG[b * 8 + j];
                }
                j += 1;
            }
            t[b][m] = v;
            m += 1;
        }
        b += 1;
    }
    return t;
}();

#if KJ_X86
KJ_INLINE u64 nat_mask(const Arr<i16, 64>& blk, i16 thr) {
    // SAFETY: SSE2 is part of x86-64; `blk` is 64 i16 (eight unaligned 128-bit loads).
    const __m128i* p = (const __m128i*)blk.data();
    __m128i hi = _mm_set1_epi16((i16)(thr - 1));
    __m128i lo = _mm_set1_epi16((i16)(1 - thr));
    u64 m = 0;
    for (usize j = 0; j < 4; j++) {
        __m128i a = _mm_loadu_si128(p + 2 * j);
        __m128i b = _mm_loadu_si128(p + 2 * j + 1);
        __m128i ma = _mm_or_si128(_mm_cmpgt_epi16(a, hi), _mm_cmplt_epi16(a, lo));
        __m128i mb = _mm_or_si128(_mm_cmpgt_epi16(b, hi), _mm_cmplt_epi16(b, lo));
        m |= (u64)(u32)_mm_movemask_epi8(_mm_packs_epi16(ma, mb)) << (16 * j);
    }
    return m;
}
#else
KJ_INLINE u64 nat_mask(const Arr<i16, 64>& blk, i16 thr) {
    u64 m = 0;
    for (usize i = 0; i < 64; i++) {
        i16 v = blk[i];
        m |= (u64)(uabs32((i32)v) >= (u32)thr) << i;
    }
    return m;
}
#endif

/// Bit k (zigzag order) set where |coefficient| >= `thr` (1 <= thr <= 2^14).
KJ_INLINE u64 zz_mask(const Arr<i16, 64>& blk, i16 thr) {
    u64 m = nat_mask(blk, thr);
    u64 z = 0;
    for (usize b = 0; b < 8; b++) {
        z |= ZZ[b][(usize)((m >> (8 * b)) & 0xFF)];
    }
    return z;
}

/// Huffman codes for encoding: code << 8 | length (0 if the symbol has no code).
struct Codes {
    Arr<u32, 256> _0;

    static Codes new_(const Huff& h) {
        Arr<u32, 256> t{};
        for (usize s = 0; s < 256; s++) {
            t[s] = ((u32)h.code[s] << 8) | (u32)h.len[s];
        }
        return Codes{t};
    }
};

/// The value bits of a coefficient of bit length n (JPEG: negative values as v - 1).
KJ_INLINE u32 vbits(i32 v, u32 n) {
    return (u32)(v + (v >> 31)) & (((u32)1 << n) - 1);
}

/// Bytes `put` may write past the end of the output (8 stored, up to 4 kept, and stuffing).
constexpr usize SLACK = 16;
/// The top n bytes of a u64.
constexpr Arr<u64, 9> BW_TOP = {(u64)0,
                                (u64)0xFF << 56,
                                (u64)0xFFFF << 48,
                                (u64)0xFF'FFFF << 40,
                                (u64)0xFFFF'FFFF << 32,
                                (u64)0xFF'FFFF'FFFF << 24,
                                (u64)0xFFFF'FFFF'FFFF << 16,
                                (u64)0xFF'FFFF'FFFF'FFFF << 8,
                                ~(u64)0};

/// Bit writer with JPEG byte stuffing. Pending bits sit at the top of `c` (fewer than 8 between
/// calls); every `put` stores all 8 bytes of `c` at the end of the output and keeps the
/// complete ones, so no branch depends on how many bits have accumulated.
struct Bw {
    Vec<u8>* out = nullptr;
    u64 c = 0;
    u32 n = 0;

    // Rust's `out.reserve(4096)` reserves room for 4096 more elements (C++: total capacity).
    static Bw new_(Vec<u8>& out) {
        out.reserve(out.size() + 4096);
        return Bw{&out, 0, 0};
    }
    /// Makes room for at least `bytes` more output.
    KJ_INLINE void room(usize bytes) {
        if (out->capacity() - out->size() < bytes + SLACK) {
            // Rust: self.out.reserve(bytes + SLACK + self.out.len() / 2) (additional elements)
            out->reserve(out->size() + (bytes + SLACK + out->size() / 2));
        }
    }
    /// Appends `len` (1 to 32) bits `v` (< 2^len); needs `room` for 8 bytes.
    KJ_INLINE void put(u32 v, u32 len) {
        // debug_assert!((1..=32).contains(&len) && self.n < 8 && (v as u64) >> len == 0);
        n += len;
        c |= (u64)v << (64 - n);
        usize nb = (usize)(n >> 3);
        usize len0 = out->size();
        // debug_assert!(self.out.capacity() - len0 >= 8);
        // Rust writes the 8 bytes into the spare capacity and then sets the length to len0 + nb;
        // std::vector cannot grow without initializing, so the 8 bytes are appended (within the
        // capacity `room` keeps) and the vector is cut back to the `nb` kept bytes.
        Arr<u8, 8> be;
        for (usize i = 0; i < 8; i++) {
            be[i] = (u8)(c >> (56 - 8 * i));
        }
        out->resize(len0 + 8);
        std::memcpy(out->data() + len0, be.data(), 8);
        // flags bytes that are 0xFF (and possibly bytes above one), only in the kept bytes
        u64 x = ~c;
        u64 ff = (x - (u64)0x0101'0101'0101'0101) & ~x & (u64)0x8080'8080'8080'8080 & BW_TOP[nb];
        if (ff == 0) {
            out->resize(len0 + nb);
        } else {
            out->resize(len0);
            for (usize i = 0; i < nb; i++) {
                u8 b = be[i];
                out->push_back(b);
                if (b == 0xFF) {
                    out->push_back(0);
                }
            }
        }
        c <<= 8 * nb;
        n &= 7;
    }
    KJ_INLINE void sym(const Codes& t, usize s) {
        u32 e = t._0[s & 255];
        if ((e & 0xFF) == 0) {
            fail("symbol missing from Huffman table");
        }
        put(e >> 8, e & 0xFF);
    }
    /// A symbol followed by `n` value bits (`v` < 2^n).
    KJ_INLINE void sym_bits(const Codes& t, usize s, u32 v, u32 n) {
        u32 e = t._0[s & 255];
        if ((e & 0xFF) == 0) {
            fail("symbol missing from Huffman table");
        }
        put(((e >> 8) << n) | v, (e & 0xFF) + n);
    }
    u32 pad_len() const {
        return ((u32)8 - n) % 8;
    }
    /// Pads to a byte boundary with `pad` (`pad_len` bits).
    void flush(u32 pad) {
        u32 n = pad_len();
        if (n > 0) {
            room(8);
            put(pad, n);
        }
    }
};

/// The choices of the original scan fed so far (end-of-band entries before `eob_base` are used).
struct Rec {
    Vec<u8> pads;
    bool not_ones = false;
    Vec<bool> eob_end;
    u32 eob_base = 0;
};

/// Source of the encoder's free choices: while compressing it replays the choices found in the
/// original scan (fed stretch by stretch as the scan is decoded) and writes down the `Side` that
/// reproduces them; while decompressing it reads the `Side`.
struct Choices {
    Option<Rec> rec;
    Side side;
    usize pad_i = 0;
    u32 eob_i = 0;
    usize flip_i = 0;

    static Choices record() {
        Choices ch;
        ch.rec = Rec{};
        ch.side = Side{};
        ch.pad_i = 0;
        ch.eob_i = 0;
        ch.flip_i = 0;
        return ch;
    }
    static Choices replay(Side side) {
        Choices ch;
        ch.rec = std::nullopt;
        ch.side = std::move(side);
        ch.pad_i = 0;
        ch.eob_i = 0;
        ch.flip_i = 0;
        return ch;
    }
    /// Recording: adds the choices of the next stretch of the original scan, taken from `s`.
    void feed(ScanSide& s) {
        if (rec) {
            Rec& r = *rec;
            // r.pads.append(&mut s.pads)
            r.pads.insert(r.pads.end(), s.pads.begin(), s.pads.end());
            s.pads.clear();
            r.not_ones = r.not_ones | s.pads_not_ones;
            usize used = std::min<usize>((usize)sat_sub<u32>(eob_i, r.eob_base), r.eob_end.size());
            r.eob_end.erase(r.eob_end.begin(), r.eob_end.begin() + (isize)used);
            r.eob_base += (u32)used;
            // r.eob_end.append(&mut s.eob_end)
            r.eob_end.insert(r.eob_end.end(), s.eob_end.begin(), s.eob_end.end());
            s.eob_end.clear();
            if (!s.garbage.empty()) {
                side.garbage = std::exchange(s.garbage, Vec<u8>{});
            }
        }
    }
    /// Recording: the side info that reproduces the scan.
    Side into_side() {
        if (rec) {
            Rec r = std::move(*rec);
            rec.reset();
            if (r.not_ones) {
                side.pads = std::move(r.pads);
            }
        }
        return std::move(side);
    }
    u32 pad(u32 n) {
        u32 ones = ((u32)1 << n) - 1;
        u32 v;
        if (rec) {
            const Rec& r = *rec;
            v = (u32)(pad_i < r.pads.size() ? r.pads[pad_i] : (u8)0xFF) & ones;
        } else if (side.pads.empty()) {
            v = ones;
        } else {
            v = (u32)(pad_i < side.pads.size() ? side.pads[pad_i] : (u8)0xFF) & ones;
        }
        pad_i += 1;
        return v;
    }
    /// At an end-of-band event where the run may continue: does it end here?
    bool eob_end(bool libjpeg) {
        u32 i = eob_i;
        if (rec) {
            const Rec& r = *rec;
            // i.checked_sub(r.eob_base).and_then(|k| r.eob_end.get(k as usize)).copied().unwrap_or(true)
            bool v = true;
            if (i >= r.eob_base) {
                u32 k = i - r.eob_base;
                if ((usize)k < r.eob_end.size()) {
                    v = r.eob_end[(usize)k];
                }
            }
            if (v != libjpeg) {
                side.eob_flips.push_back(i);
            }
            return v;
        } else {
            bool flip = flip_i < side.eob_flips.size() && side.eob_flips[flip_i] == i;
            flip_i += (usize)flip;
            return (bool)(libjpeg ^ flip);
        }
    }
};

struct Prog {
    u32 eobrun = 0;
    Vec<u8> be;
};

void emit_eobrun(Bw& w, const Codes& ac, Prog& st) {
    if (st.eobrun > 0) {
        u32 n = bitlen(st.eobrun) - 1;
        if (n > 14) {
            fail("end-of-band run too long");
        }
        w.sym_bits(ac, (usize)(n << 4), st.eobrun & (((u32)1 << n) - 1), n);
        st.eobrun = 0;
        for (u8 b : st.be) {
            w.put((u32)b, 1);
        }
        st.be.clear();
    }
}

void end_of_band(Bw& w, const Codes& ac, Prog& st, bool free, bool libjpeg, Choices& ch) {
    bool forced = st.eobrun == 0x7FFF;
    bool flush = (forced || !free) ? forced : ch.eob_end(libjpeg);
    ch.eob_i += 1;
    if (flush) {
        emit_eobrun(w, ac, st);
    }
}

KJ_INLINE void encode_dc(Bw& w, const Codes& h, i32 v, i32& pred) {
    i32 d = v - pred;
    pred = v;
    u32 n = bitlen(uabs32(d));
    if (n > 15) {
        fail("DC difference out of range");
    }
    w.sym_bits(h, (usize)n, vbits(d, n), n);
}

KJ_INLINE void encode_seq(Bw& w, const Codes& dc, const Codes& ac, const Arr<i16, 64>& blk, i32& pred) {
    w.room(512);
    encode_dc(w, dc, (i32)blk[0], pred);
    u64 mask = zz_mask(blk, 1) & ~(u64)1;
    u32 k = 0;
    while (mask != 0) {
        u32 z = tz64(mask);
        u32 r = z - k - 1;
        while (r > 15) {
            w.sym(ac, 0xF0);
            r -= 16;
        }
        i32 v = (i32)blk[NATURAL[(usize)z]];
        u32 n = bitlen(uabs32(v));
        w.sym_bits(ac, (usize)((r << 4) + n), vbits(v, n), n);
        k = z;
        mask &= mask - 1;
    }
    if (k < 63) {
        w.sym(ac, 0);
    }
}

/// Bits ss..=se.
KJ_INLINE u64 band(usize ss, usize se) {
    return (~(u64)0 >> (63 - se)) & (~(u64)0 << ss);
}

/// Does a block emit no symbol in a progressive AC scan (so it can only extend a run)?
KJ_INLINE bool pure(const Arr<i16, 64>& blk, const Scan& s) {
    u64 b = band(s.ss, s.se);
    if (s.ah == 0) {
        return (zz_mask(blk, (i16)(1 << s.al)) & b) == 0;
    } else {
        return (zz_mask(blk, (i16)(1 << s.al)) & ~zz_mask(blk, (i16)(2 << s.al)) & b) == 0;
    }
}

void encode_ac_first(Bw& w, const Scan& s, const Codes& ac, const Arr<i16, 64>& blk, Prog& st, bool free, Choices& ch) {
    w.room(512 + st.be.size() / 2);
    u64 mask = zz_mask(blk, (i16)(1 << s.al)) & band(s.ss, s.se);
    u32 k = (u32)s.ss;
    while (mask != 0) {
        u32 z = tz64(mask);
        emit_eobrun(w, ac, st);
        u32 r = z - k;
        while (r > 15) {
            w.sym(ac, 0xF0);
            r -= 16;
        }
        i32 v = (i32)blk[NATURAL[(usize)z]];
        u32 a = uabs32(v) >> s.al;
        u32 n = bitlen(a);
        w.sym_bits(ac, (usize)((r << 4) + n), (v < 0 ? ~a : a) & (((u32)1 << n) - 1), n);
        k = z + 1;
        mask &= mask - 1;
    }
    if (k <= (u32)s.se) {
        st.eobrun += 1;
        end_of_band(w, ac, st, free, false, ch);
    }
}

void encode_ac_refine(Bw& w, const Scan& s, const Codes& ac, const Arr<i16, 64>& blk, Prog& st, bool free, Choices& ch, Vec<u8>& br) {
    w.room(512 + st.be.size() / 2);
    u64 b = band(s.ss, s.se);
    u64 m1 = zz_mask(blk, (i16)(1 << s.al)) & b;
    u64 m2 = zz_mask(blk, (i16)(2 << s.al)) & b;
    u64 newly = m1 & ~m2;
    u32 eob = newly != 0 ? 63 - lz64(newly) : 0;
    u64 mask = m1;
    u32 r = 0;
    u32 next = (u32)s.ss;
    br.clear();
    while (mask != 0) {
        u32 z = tz64(mask);
        r += z - next;
        next = z + 1;
        while (r > 15 && z <= eob) {
            emit_eobrun(w, ac, st);
            w.sym(ac, 0xF0);
            r -= 16;
            for (u8 x : br) {
                w.put((u32)x, 1);
            }
            br.clear();
        }
        i32 v = (i32)blk[NATURAL[(usize)z]];
        if (((m2 >> z) & 1) != 0) {
            br.push_back((u8)((uabs32(v) >> s.al) & 1));
        } else {
            emit_eobrun(w, ac, st);
            w.sym_bits(ac, (usize)((r << 4) + 1), (u32)(v >= 0), 1);
            for (u8 x : br) {
                w.put((u32)x, 1);
            }
            br.clear();
            r = 0;
        }
        mask &= mask - 1;
    }
    r += (u32)s.se + 1 - next;
    if (r > 0 || !br.empty()) {
        st.eobrun += 1;
        st.be.insert(st.be.end(), br.begin(), br.end());
        bool libjpeg = st.be.size() > 937;
        end_of_band(w, ac, st, free, libjpeg, ch);
    }
}

/// Where the encoder of a sequential scan stands between two MCU rows: the complete bytes
/// written so far, the bits of the incomplete byte and the DC predictions. With it, the rows
/// that follow can be encoded without the ones before.
struct SeqState {
    u64 bytes = 0;
    u32 nbits = 0;
    u32 bits = 0;
    Arr<i32, 4> pred{};

    bool operator==(const SeqState&) const = default;
};

/// Incremental encoder of a sequential (baseline or extended) scan, fed MCU rows in order.
struct SeqScan {
    Bw w;
    Vec<Codes> dcs;
    Vec<Codes> acs;
    /// interleaved scan: (scan component, component, h, v) of every block of an MCU
    Vec<std::tuple<usize, usize, usize, usize>> units;
    Arr<i32, 4> pred{};
    usize rst = 0;
    /// MCUs encoded so far
    usize m = 0;
    Choices* ch = nullptr;

    static SeqScan new_(const Scan& s, const Frame& f, Choices& ch, Vec<u8>& out) {
        auto codes = [](const Vec<Option<Huff>>& v) -> Vec<Codes> {
            Vec<Codes> r;
            for (const Option<Huff>& h : v) {
                if (!h) {
                    fail("missing Huffman table");
                }
                r.push_back(Codes::new_(*h));
            }
            return r;
        };
        Vec<std::tuple<usize, usize, usize, usize>> units;
        if (s.comps.size() > 1) {
            for (usize j = 0; j < s.comps.size(); j++) {
                usize ci = s.comps[j];
                const Comp& c = f.comps[ci];
                for (usize v = 0; v < c.v; v++) {
                    for (usize h = 0; h < c.h; h++) {
                        units.push_back({j, ci, h, v});
                    }
                }
            }
        }
        SeqScan r;
        r.w = Bw::new_(out);
        r.dcs = codes(s.dc);
        r.acs = codes(s.ac);
        r.units = std::move(units);
        r.pred = {0, 0, 0, 0};
        r.rst = 0;
        r.m = 0;
        r.ch = &ch;
        return r;
    }

    KJ_INLINE void restart(usize ri) {
        if (ri > 0 && m > 0 && m % ri == 0) {
            u32 n = w.pad_len();
            u32 p = ch->pad(n);
            w.flush(p);
            w.out->push_back(0xFF);
            w.out->push_back((u8)(0xD0 + (u8)(rst % 8)));
            rst += 1;
            pred = {0, 0, 0, 0};
        }
    }

    /// Encodes the MCUs of frame MCU rows `my0..my1`; `blk(c, bx, by)` returns a block of
    /// component c (absolute block coordinates).
    template <class F>
    void rows(const Frame& f, const Scan& s, usize my0, usize my1, F&& blk) {
#if KJ_X86
        if (has_avx2()) {
            // SAFETY: the CPU has every feature the function is compiled for.
            rows_bmi(f, s, my0, my1, blk);
            return;
        }
#endif
        rows_impl(f, s, my0, my1, blk);
    }

#if KJ_X86
    template <class F>
    KJ_AVX2 KJ_FLATTEN KJ_NOINLINE void rows_bmi(const Frame& f, const Scan& s, usize my0, usize my1, F&& blk) {
        rows_impl(f, s, my0, my1, blk);
    }
#endif

    template <class F>
    KJ_INLINE void rows_impl(const Frame& f, const Scan& s, usize my0, usize my1, F&& blk) {
        if (!units.empty()) {
            for (usize my = my0; my < my1; my++) {
                for (usize mx = 0; mx < f.mcux; mx++) {
                    restart(s.ri);
                    for (const auto& [j, ci, h, v] : units) {
                        const Comp& c = f.comps[ci];
                        encode_seq(w, dcs[j], acs[j], blk(ci, mx * c.h + h, my * c.v + v), pred[j]);
                    }
                    m += 1;
                }
            }
        } else {
            usize ci = s.comps[0];
            const Comp& c = f.comps[ci];
            usize by0 = std::min<usize>(my0 * c.v, c.bh);
            usize by1 = std::min<usize>(my1 * c.v, c.bh);
            for (usize by = by0; by < by1; by++) {
                for (usize bx = 0; bx < c.bw; bx++) {
                    restart(s.ri);
                    encode_seq(w, dcs[0], acs[0], blk(ci, bx, by), pred[0]);
                    m += 1;
                }
            }
        }
    }

    /// The complete bytes written so far (pending bits stay in the encoder); the caller may
    /// move them out and clear the vector.
    Vec<u8>& bytes() {
        return *w.out;
    }

    Choices& choices() {
        return *ch;
    }

    /// The state after the rows fed so far; `moved` bytes were taken out of the output.
    SeqState state(u64 moved) const {
        return SeqState{moved + (u64)w.out->size(), w.n, w.n == 0 ? (u32)0 : (u32)(w.c >> (64 - w.n)), pred};
    }

    /// Final padding and the bytes after it.
    void finish() {
        u32 n = w.pad_len();
        u32 p = ch->pad(n);
        w.flush(p);
        w.out->insert(w.out->end(), ch->side.garbage.begin(), ch->side.garbage.end());
    }
};

/// Incremental encoder of a progressive scan, fed the coefficients of consecutive MCU rows.
/// It writes into its own buffer (`finish` returns it), so all scans of a file can be fed
/// stripe by stripe.
struct ProgScan {
    Vec<u8> out;
    u64 c = 0;
    u32 n = 0;
    Vec<Option<Codes>> dcs;
    Vec<Option<Codes>> acs;
    /// interleaved DC scan: (scan component, component, h, v) of every block of an MCU
    Vec<std::tuple<usize, usize, usize, usize>> units;
    Arr<i32, 4> pred{};
    usize rst = 0;
    /// MCUs (interleaved) or blocks encoded so far
    usize m = 0;
    Prog st;
    Vec<u8> br;
    /// AC scan: the last block fed so far, waiting for the next one (its successor decides
    /// whether an end-of-band run may continue)
    std::unique_ptr<Arr<i16, 64>> pending;  // Option<Box<[i16; 64]>>: nullptr = None
    Choices* ch = nullptr;

    static ProgScan new_(const Scan& s, const Frame& f, Choices& ch, Vec<u8> out) {
        Vec<std::tuple<usize, usize, usize, usize>> units;
        if (s.comps.size() > 1) {
            for (usize j = 0; j < s.comps.size(); j++) {
                usize ci = s.comps[j];
                const Comp& c = f.comps[ci];
                for (usize v = 0; v < c.v; v++) {
                    for (usize h = 0; h < c.h; h++) {
                        units.push_back({j, ci, h, v});
                    }
                }
            }
        }
        ProgScan r;
        r.out = std::move(out);
        r.c = 0;
        r.n = 0;
        for (const Option<Huff>& h : s.dc) {
            r.dcs.push_back(h ? Option<Codes>(Codes::new_(*h)) : Option<Codes>(std::nullopt));
        }
        for (const Option<Huff>& h : s.ac) {
            r.acs.push_back(h ? Option<Codes>(Codes::new_(*h)) : Option<Codes>(std::nullopt));
        }
        r.units = std::move(units);
        r.pred = {0, 0, 0, 0};
        r.rst = 0;
        r.m = 0;
        r.st = Prog{0, Vec<u8>{}};
        r.br = Vec<u8>{};
        r.pending = nullptr;
        r.ch = &ch;
        return r;
    }

    void restart(Bw& w, const Scan& s, usize m) {
        if (s.ri > 0 && m > 0 && m % s.ri == 0) {
            if (s.ss > 0) {
                w.room(512 + st.be.size() / 2);
                if (!acs[0]) {
                    fail("missing Huffman table");
                }
                emit_eobrun(w, *acs[0], st);
            }
            u32 n = w.pad_len();
            u32 p = ch->pad(n);
            w.flush(p);
            w.out->push_back(0xFF);
            w.out->push_back((u8)(0xD0 + (u8)(rst % 8)));
            rst += 1;
            pred = {0, 0, 0, 0};
        }
    }

    /// AC scan: block `m` with its successor `next` (None at the end of the scan).
    void ac_block(Bw& w, const Scan& s, usize count, usize m, const Arr<i16, 64>& blk, const Arr<i16, 64>* next) {
        restart(w, s, m);
        usize interval_end = std::min<usize>(s.ri > 0 ? (m / s.ri + 1) * s.ri : count, count);
        bool free = m + 1 < interval_end && (next != nullptr && pure(*next, s));
        if (!acs[0]) {
            fail("missing Huffman table");
        }
        const Codes& ac = *acs[0];
        if (s.ah == 0) {
            encode_ac_first(w, s, ac, blk, st, free, *ch);
        } else {
            encode_ac_refine(w, s, ac, blk, st, free, *ch, br);
        }
        this->m = m + 1;
    }

    /// Encodes what the scan codes in frame MCU rows `my0..my1` (`last`: these are the last
    /// rows); `blk(c, bx, by)` returns a block of component c (absolute block coordinates).
    template <class F>
    void rows(const Frame& f, const Scan& s, usize my0, usize my1, bool last, F&& blk) {
        Vec<u8> out = std::exchange(this->out, Vec<u8>{});
        Bw w{&out, this->c, this->n};
        // Rust computes `res` and stores c, n and out back before returning it, Ok or Err.
        try {
#if KJ_X86
            if (has_avx2()) {
                // SAFETY: the CPU has every feature the function is compiled for.
                rows_bmi(w, f, s, my0, my1, last, blk);
            } else {
                rows_into(w, f, s, my0, my1, last, blk);
            }
#else
            rows_into(w, f, s, my0, my1, last, blk);
#endif
        } catch (const Error&) {
            this->c = w.c;
            this->n = w.n;
            this->out = std::move(out);
            throw;
        }
        this->c = w.c;
        this->n = w.n;
        this->out = std::move(out);
    }

#if KJ_X86
    template <class F>
    KJ_AVX2 KJ_FLATTEN KJ_NOINLINE void rows_bmi(Bw& w, const Frame& f, const Scan& s, usize my0, usize my1, bool last, F&& blk) {
        rows_into(w, f, s, my0, my1, last, blk);
    }
#endif

    template <class F>
    KJ_INLINE void rows_into(Bw& w, const Frame& f, const Scan& s, usize my0, usize my1, bool last, F&& blk) {
        if (!units.empty()) {
            for (usize my = my0; my < my1; my++) {
                for (usize mx = 0; mx < f.mcux; mx++) {
                    restart(w, s, this->m);
                    for (usize k = 0; k < units.size(); k++) {
                        auto [j, ci, h, v] = units[k];
                        const Comp& c = f.comps[ci];
                        const Arr<i16, 64>& b = blk(ci, mx * c.h + h, my * c.v + v);
                        w.room(64);
                        if (s.ah == 0) {
                            if (!dcs[j]) {
                                fail("missing Huffman table");
                            }
                            encode_dc(w, *dcs[j], (i32)b[0] >> s.al, pred[j]);
                        } else {
                            w.put((u32)((i32)b[0] >> s.al) & 1, 1);
                        }
                    }
                    this->m += 1;
                }
            }
            return;
        }
        usize ci = s.comps[0];
        const Comp& c = f.comps[ci];
        usize r0 = std::min<usize>(my0 * c.v, c.bh);
        usize r1 = std::min<usize>(my1 * c.v, c.bh);
        if (s.ss == 0) {
            for (usize by = r0; by < r1; by++) {
                for (usize bx = 0; bx < c.bw; bx++) {
                    restart(w, s, this->m);
                    const Arr<i16, 64>& b = blk(ci, bx, by);
                    w.room(64);
                    if (s.ah == 0) {
                        if (!dcs[0]) {
                            fail("missing Huffman table");
                        }
                        encode_dc(w, *dcs[0], (i32)b[0] >> s.al, pred[0]);
                    } else {
                        w.put((u32)((i32)b[0] >> s.al) & 1, 1);
                    }
                    this->m += 1;
                }
            }
            return;
        }
        usize bw = c.bw;
        usize count = c.bw * c.bh;
        usize m0 = r0 * bw;
        usize m1 = r1 * bw;
        auto at = [&](usize m) -> const Arr<i16, 64>& { return blk(ci, m % bw, m / bw); };
        if (std::unique_ptr<Arr<i16, 64>> p = std::move(pending)) {
            if (m0 < m1) {
                ac_block(w, s, count, this->m, *p, &at(m0));
            } else if (last) {
                ac_block(w, s, count, this->m, *p, nullptr);
            } else {
                pending = std::move(p);
                return;
            }
        }
        for (usize m = m0; m < m1; m++) {
            if (m + 1 < m1) {
                ac_block(w, s, count, m, at(m), &at(m + 1));
            } else if (last) {
                ac_block(w, s, count, m, at(m), nullptr);
            } else {
                pending = std::make_unique<Arr<i16, 64>>(at(m));
            }
        }
    }

    /// The complete bytes written so far (pending bits stay in the encoder); the caller may
    /// move them out and clear the vector.
    Vec<u8>& bytes() {
        return out;
    }

    Choices& choices() {
        return *ch;
    }

    /// Ends the scan and returns its bytes.
    Vec<u8> finish(const Scan& s) {
        Vec<u8> out = std::exchange(this->out, Vec<u8>{});
        Bw w{&out, this->c, this->n};
        if (s.ss > 0) {
            if (std::unique_ptr<Arr<i16, 64>> p = std::move(pending)) {
                usize count = std::numeric_limits<usize>::max();
                ac_block(w, s, count, this->m, *p, nullptr);
            }
            w.room(512 + st.be.size() / 2);
            if (!acs[0]) {
                fail("missing Huffman table");
            }
            emit_eobrun(w, *acs[0], st);
        }
        u32 n = w.pad_len();
        u32 p = ch->pad(n);
        w.flush(p);
        w.out->insert(w.out->end(), ch->side.garbage.begin(), ch->side.garbage.end());
        return out;
    }
};

}  // namespace kj
