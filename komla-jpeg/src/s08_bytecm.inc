// ===== bytecm =====
// General-purpose context-mixing coder for bytes: JPEG marker segments (EXIF, ICC profiles,
// XMP, ...), data after the end of the image, and files that are stored verbatim. Orders 0-6
// and a word context are hashed into nibble-oriented counter tables, a match model predicts
// from the longest earlier repetition, and a gated mixer plus an APM combine them.
// `encode_lite` is a faster variant for the fast mode's header bytes.

namespace kj {

constexpr usize NORD = 8;
constexpr usize B_NIN = NORD + 2;
constexpr usize MATCH_MIN = 6;

// Match model: the most recent earlier occurrence of the last MATCH_MIN bytes, followed for as
// long as the bytes keep repeating.
struct Match {
    Vec<u32> mt;
    usize ptr = 0;
    usize len = 0;

    static Match new_(u32 log) { return Match{Vec<u32>((usize)1 << log, 0), 0, 0}; }

    // Moves on to the next byte of `h` (one byte longer than at the last call).
    void next(Slice<u8> h) {
        usize n = h.size();
        if (this->len > 0 && this->ptr < n) {
            this->ptr += 1;
            this->len += 1;
        } else {
            this->len = 0;
        }
        if (n >= MATCH_MIN) {
            u32 hv = 0;
            for (usize j = 1; j <= MATCH_MIN; j++) {
                hv = hv * 0x2F0F3D27u + ((u32)h[n - j] + 1);
            }
            usize slot = (usize)(hv >> 8) & (this->mt.size() - 1);
            if (this->len == 0) {
                usize cand = (usize)this->mt[slot];
                if (cand > 0 && cand < n) {
                    usize l = 0;
                    while (l < 32 && l < cand && h[cand - 1 - l] == h[n - 1 - l]) {
                        l += 1;
                    }
                    if (l >= MATCH_MIN) {
                        this->ptr = cand;
                        this->len = l;
                    }
                }
            }
            this->mt[slot] = (u32)n;
        }
    }

    // The predicted next byte of `h`.
    Option<u32> expected(Slice<u8> h) const {
        if (this->len > 0 && this->ptr < h.size()) {
            return (u32)h[this->ptr];
        }
        return std::nullopt;
    }

    // Mixer input for bit `i` of a byte whose bits so far are `node` (with a leading 1), and
    // the match length bucket (0 without a prediction).
    KJ_INLINE std::pair<i32, usize> input(Option<u32> expected, usize i, u32 node) const {
        if (expected.has_value() && ((*expected + 256) >> (8 - i)) == node) {
            u32 e = *expected;
            i32 conf = (i32)std::min<usize>(this->len, 31) * 32 + 64;
            return {((e >> (7 - i)) & 1) != 0 ? conf : -conf, 1 + std::min<usize>(this->len, 15)};
        }
        return {0, 0};
    }
};

// u8::is_ascii_alphanumeric / u8::to_ascii_lowercase
KJ_INLINE bool bytecm_is_ascii_alphanumeric(u8 c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}
KJ_INLINE u8 bytecm_to_ascii_lowercase(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }

struct BModel {
    const Tables* t = nullptr;
    Vec<CtxTable> tabs;
    Arr<u32, NORD> hashes{};
    Mixer mix;
    Mixer mix2;
    Mixer mf;
    Apm apm;
    Apm apm2;
    Arr<i32, B_NIN> x{};
    Vec<u8> hist;
    Match m;
    u32 word = 0;

    static BModel new_(usize n) {
        const Tables& t = tables();
        u32 cap = std::clamp<u32>((u32)64 - lz64((u64)std::max<usize>(n, 1)) + 1, 10, 17);
        Vec<CtxTable> tabs;
        for (usize i = 0; i < NORD; i++) {
            tabs.push_back(CtxTable::new_(i == 0 ? 8 : cap, 4, 255));
        }
        Vec<u8> hist;
        hist.reserve(n);
        return BModel{
            &t,
            std::move(tabs),
            Arr<u32, NORD>{},
            Mixer::new_(B_NIN, 256, 500, 1 << 14),
            Mixer::new_(B_NIN, 17 * 8, 500, 1 << 14),
            Mixer::new_(3, 1, 300, 1 << 15),
            Apm::new_(256 * 256, 6, t),
            Apm::new_(1 << 16, 6, t),
            Arr<i32, B_NIN>{},
            std::move(hist),
            Match::new_(std::min<u32>(cap - 2, 20)),
            0,
        };
    }

    void start_byte() {
        const Vec<u8>& h = this->hist;
        usize n = h.size();
        auto b = [&](usize i) -> u32 { return n >= i ? (u32)h[n - i] : 0; };
        this->hashes[0] = 0;
        u32 v = 0;
        for (usize ord = 1; ord <= 6; ord++) {
            v = hash2(v + (u32)ord, b(ord));
            this->hashes[ord] = hash2(v, (u32)ord * 0x9E37);
        }
        this->hashes[7] = hash2(this->word, 0x77);
        this->m.next(h);
    }

    void set_nibble(u32 nib) {
        for (usize i = 0; i < NORD; i++) {
            u32 h = i == 0 ? nib : hash2(this->hashes[i], nib);
            this->tabs[i].set(h);
        }
    }

    template <class C> u8 code_byte(C& coder, u32 byte) {
        this->start_byte();
        const Tables& t = *this->t;
        usize c1 = this->hist.empty() ? 0 : (usize)this->hist.back();
        Option<u32> expected = this->m.expected(this->hist);
        u32 node = 1;
        for (usize i = 0; i < 8; i++) {
            if (i == 0 || i == 4) {
                u32 nib = i == 0 ? 0 : (16 | (node & 15));
                this->set_nibble(nib);
            }
            usize slot = i < 4 ? (usize)node
                               : (((usize)1 << (i - 4)) | ((usize)node & (((usize)1 << (i - 4)) - 1)));
            for (usize k = 0; k < NORD; k++) {
                this->x[k] = t.stretch(this->tabs[k].p(slot));
            }
            auto [xm, mctx] = this->m.input(expected, i, node);
            this->x[NORD] = xm;
            this->x[NORD + 1] = 256;
            i32 d1 = this->mix.mix(this->x, (usize)node, t);
            i32 d2 = this->mix2.mix(this->x, mctx * 8 + i, t);
            Arr<i32, 3> y = {d1, d2, 256};
            i32 d = this->mf.mix(y, 0, t);
            u32 pa = this->apm.pp(d, c1 * 256 + (usize)node);
            u32 pb = this->apm2.pp(d, ((usize)this->hashes[2] & 0xFF) * 256 + (usize)node);
            u32 p = clamp_p((2 * t.squash(d) + pa + pb) >> 2);
            u32 bit = coder.code((byte >> (7 - i)) & 1, p);
            for (usize k = 0; k < NORD; k++) {
                this->tabs[k].update(slot, bit, t.recip);
            }
            this->mix.update(this->x, bit);
            this->mix2.update(this->x, bit);
            this->mf.update(y, bit);
            this->apm.update(bit);
            this->apm2.update(bit);
            node = (node << 1) | bit;
        }
        u8 b = (u8)(node & 255);
        if (expected.has_value()) {
            if (*expected != (u32)b) {
                this->m.len = 0;
            }
        }
        if (bytecm_is_ascii_alphanumeric(b)) {
            this->word = hash2(this->word, (u32)bytecm_to_ascii_lowercase(b));
        } else {
            this->word = 0;
        }
        this->hist.push_back(b);
        return b;
    }
};

// Orders of the light model's hashed contexts.
constexpr Arr<usize, 5> LITE_ORDERS = {0, 1, 2, 3, 4};
constexpr usize NLITE = LITE_ORDERS.size();

// The light model: fewer orders in smaller tables (they stay in cache), one mixer selected by
// the match length and the bit position, one APM on the bits of the byte so far.
struct Lite {
    const Tables* t = nullptr;
    Vec<CtxTable> tabs;
    Arr<u32, NLITE> hashes{};
    Mixer mix;
    Apm apm;
    Arr<i32, NLITE + 2> x{};
    Vec<u8> hist;
    Match m;

    static Lite new_(usize n) {
        const Tables& t = tables();
        u32 cap = std::clamp<u32>((u32)64 - lz64((u64)std::max<usize>(n, 1)) + 1, 10, 13);
        Vec<CtxTable> tabs;
        for (usize o : LITE_ORDERS) {
            tabs.push_back(CtxTable::new_(o == 0 ? 5 : cap, 4, 255));
        }
        Vec<u8> hist;
        hist.reserve(n);
        return Lite{
            &t,
            std::move(tabs),
            Arr<u32, NLITE>{},
            Mixer::new_(NLITE + 2, 17 * 8, 500, 1 << 14),
            Apm::new_(256, 6, t),
            Arr<i32, NLITE + 2>{},
            std::move(hist),
            Match::new_(cap - 2),
        };
    }

    template <class C> u8 code_byte(C& coder, u32 byte) {
        const Tables& t = *this->t;
        const Vec<u8>& h = this->hist;
        usize n = h.size();
        u32 v = 0;
        usize o = 0;
        for (usize k = 0; k < LITE_ORDERS.size(); k++) {
            usize ord = LITE_ORDERS[k];
            while (o < ord) {
                o += 1;
                v = hash2(v + (u32)o, n >= o ? (u32)h[n - o] : 0);
            }
            this->hashes[k] = ord == 0 ? 0 : hash2(v, (u32)ord * 0x9E37);
        }
        this->m.next(h);
        Option<u32> expected = this->m.expected(h);
        u32 node = 1;
        for (usize i = 0; i < 8; i++) {
            if (i == 0 || i == 4) {
                u32 nib = i == 0 ? 0 : (16 | (node & 15));
                for (usize k = 0; k < NLITE; k++) {
                    this->tabs[k].set(k == 0 ? nib : hash2(this->hashes[k], nib));
                }
            }
            usize slot = i < 4 ? (usize)node
                               : (((usize)1 << (i - 4)) | ((usize)node & (((usize)1 << (i - 4)) - 1)));
            for (usize k = 0; k < NLITE; k++) {
                this->x[k] = t.stretch(this->tabs[k].p(slot));
            }
            auto [xm, mctx] = this->m.input(expected, i, node);
            this->x[NLITE] = xm;
            this->x[NLITE + 1] = 256;
            i32 d = this->mix.mix(this->x, mctx * 8 + i, t);
            u32 p = clamp_p((t.squash(d) + this->apm.pp(d, (usize)node)) >> 1);
            u32 bit = coder.code((byte >> (7 - i)) & 1, p);
            for (usize k = 0; k < NLITE; k++) {
                this->tabs[k].update(slot, bit, t.recip);
            }
            this->mix.update(this->x, bit);
            this->apm.update(bit);
            node = (node << 1) | bit;
        }
        u8 b = (u8)(node & 255);
        if (expected.has_value() && *expected != (u32)b) {
            this->m.len = 0;
        }
        this->hist.push_back(b);
        return b;
    }
};

Vec<u8> encode(Slice<u8> data) {
    Encoder e = Encoder::new_();
    BModel m = BModel::new_(data.size());
    for (u8 b : data) {
        m.code_byte(e, (u32)b);
    }
    return e.finish();
}

// Decodes `n` bytes; fails if the input runs out long before that (a damaged length).
Vec<u8> decode(Slice<u8> data, usize n) {
    Decoder d = Decoder::new_(data);
    BModel m = BModel::new_(n);
    Vec<u8> out;
    out.reserve(std::min<usize>(n, (usize)1 << 24));
    for (usize i = 0; i < n; i++) {
        out.push_back(m.code_byte(d, 0));
        if (i % 4096 == 4095 && d.overrun()) {
            fail("the .komla file is damaged or incomplete");
        }
    }
    return out;
}

// `encode` with the light model.
Vec<u8> encode_lite(Slice<u8> data) {
    Encoder e = Encoder::new_();
    Lite m = Lite::new_(data.size());
    for (u8 b : data) {
        m.code_byte(e, (u32)b);
    }
    return e.finish();
}

// `decode` with the light model.
Vec<u8> decode_lite(Slice<u8> data, usize n) {
    Decoder d = Decoder::new_(data);
    Lite m = Lite::new_(n);
    Vec<u8> out;
    out.reserve(std::min<usize>(n, (usize)1 << 24));
    for (usize i = 0; i < n; i++) {
        out.push_back(m.code_byte(d, 0));
        if (i % 4096 == 4095 && d.overrun()) {
            fail("the .komla file is damaged or incomplete");
        }
    }
    return out;
}

}  // namespace kj
