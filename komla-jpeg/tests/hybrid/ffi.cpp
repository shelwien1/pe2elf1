// C ABI shims over the C++ port, linked into the hybrid Rust build (test harness only).
// -DKJ_FFI_BYTECM: bytecm (full and lite); -DKJ_FFI_FAST: + fast stripes; -DKJ_FFI_STRONG: + strong
// stripes and encode_bytes; -DKJ_FFI_MAX: the whole codec (maximum stripes need the parser and
// the container helpers).
#if defined(KJ_FFI_MAX)
#define KJ_FFI_STRONG 1
#endif
#if defined(KJ_FFI_STRONG)
#define KJ_FFI_FAST 1
#endif
#if defined(KJ_FFI_FAST)
#define KJ_FFI_BYTECM 1
#endif

#include "s00_prelude.inc"
#include "s01_root.inc"
#include "s02_coder.inc"
#include "s03_detmath.inc"
#include "s04_primitives.inc"
#include "s05_ols.inc"
#if defined(KJ_FFI_MAX)
#include "s06_format.inc"
#include "s07_huff.inc"
#endif
#include "s08_bytecm.inc"
#if defined(KJ_FFI_FAST)
#include "s09_fast.inc"
#endif
#if defined(KJ_FFI_STRONG)
#include "s10_strong.inc"
#endif
#if defined(KJ_FFI_MAX)
#include "s11_model.inc"
#include "s12_container.inc"
#endif

using namespace kj;

extern "C" {

struct KjBuf {
    void* p;
    size_t n;
};
struct KjExt {
    uint8_t dc, ac;
    size_t dc_w, dc_h, ac_w, ac_h;
};
struct KjGeom {
    const size_t* rows;
    const size_t* width;
    const size_t* v;
    const KjExt* ext;
    const uint16_t (*q)[64];
    size_t ncomp;
    size_t mcu_rows;
};
typedef int (*KjEmit)(void* ctx, size_t my);

static void put(KjBuf* b, const void* d, size_t n) {
    b->p = std::malloc(n ? n : 1);
    if (n) std::memcpy(b->p, d, n);
    b->n = n;
}
static void put_str(KjBuf* b, const std::string& s) { put(b, s.data(), s.size()); }

void kj_free(void* p) { std::free(p); }

void kj_bytes_enc(int which, const uint8_t* d, size_t n, KjBuf* out) {
    Slice<u8> s(d, n);
    Vec<u8> r;
    switch (which) {
    case 0: r = kj::encode(s); break;
    case 1: r = kj::encode_lite(s); break;
#if defined(KJ_FFI_STRONG)
    case 2: r = kj::encode_bytes(s); break;
#endif
    default: kj::panic("kj_bytes_enc: section not compiled in");
    }
    put(out, r.data(), r.size());
}

int kj_bytes_dec(int which, const uint8_t* d, size_t n, size_t len, KjBuf* out, KjBuf* err) {
    try {
        Slice<u8> s(d, n);
        Vec<u8> r;
        switch (which) {
        case 0: r = kj::decode(s, len); break;
        case 1: r = kj::decode_lite(s, len); break;
#if defined(KJ_FFI_STRONG)
        case 2: r = kj::decode_bytes(s, len); break;
#endif
        default: kj::panic("kj_bytes_dec: section not compiled in");
        }
        put(out, r.data(), r.size());
        return 0;
    } catch (const Error& e) {
        put_str(err, e.msg);
        return 1;
    }
}

#if defined(KJ_FFI_FAST)
struct GeomHolder {
    Vec<Extent> ext;
    Geometry g;
};
static void geom(const KjGeom* k, GeomHolder& h) {
    for (size_t i = 0; i < k->ncomp; i++) {
        Extent e;
        e.dc = k->ext[i].dc != 0;
        e.ac = k->ext[i].ac != 0;
        e.dc_w = k->ext[i].dc_w;
        e.dc_h = k->ext[i].dc_h;
        e.ac_w = k->ext[i].ac_w;
        e.ac_h = k->ext[i].ac_h;
        h.ext.push_back(e);
    }
    h.g.rows = Slice<usize>(k->rows, k->ncomp);
    h.g.width = Slice<usize>(k->width, k->ncomp);
    h.g.v = Slice<usize>(k->v, k->ncomp);
    h.g.ext = Slice<Extent>(h.ext.data(), h.ext.size());
    h.g.q = Slice<Arr<u16, 64>>(reinterpret_cast<const Arr<u16, 64>*>(k->q), k->ncomp);
    h.g.mcu_rows = k->mcu_rows;
}

int kj_stripe_enc(int model, int16_t* const* planes, const size_t* lens, size_t np, const KjGeom* kg, KjBuf* rans, KjBuf* raw) {
    Vec<SliceMut<i16>> pl;
    for (size_t i = 0; i < np; i++) pl.emplace_back(planes[i], lens[i]);
    GeomHolder h;
    geom(kg, h);
    Option<std::pair<Vec<u8>, Vec<u8>>> r;
    if (model == 0) r = f_encode_stripe(SliceMut<SliceMut<i16>>(pl.data(), pl.size()), h.g);
#if defined(KJ_FFI_STRONG)
    else r = s_encode_stripe(SliceMut<SliceMut<i16>>(pl.data(), pl.size()), h.g);
#else
    else kj::panic("strong not compiled in");
#endif
    if (!r) return 0;
    put(rans, r->first.data(), r->first.size());
    put(raw, r->second.data(), r->second.size());
    return 1;
}

int kj_stripe_dec(int model, const uint8_t* rans, size_t nr, const uint8_t* raw, size_t nw, int16_t* const* planes, const size_t* lens, size_t np, const KjGeom* kg, KjEmit emit, void* ctx, KjBuf* err) {
    try {
        Vec<SliceMut<i16>> pl;
        for (size_t i = 0; i < np; i++) pl.emplace_back(planes[i], lens[i]);
        GeomHolder h;
        geom(kg, h);
        auto cb = [&](usize my, Slice<SliceMut<i16>>) {
            if (emit(ctx, my) != 0) fail("emit failed");
        };
        if (model == 0)
            f_decode_stripe(Slice<u8>(rans, nr), Slice<u8>(raw, nw), SliceMut<SliceMut<i16>>(pl.data(), pl.size()), h.g, cb);
#if defined(KJ_FFI_STRONG)
        else
            s_decode_stripe(Slice<u8>(rans, nr), Slice<u8>(raw, nw), SliceMut<SliceMut<i16>>(pl.data(), pl.size()), h.g, cb);
#else
        else kj::panic("strong not compiled in");
#endif
        return 0;
    } catch (const Error& e) {
        put_str(err, e.msg);
        return 1;
    }
}
#else
int kj_stripe_enc(int, int16_t* const*, const size_t*, size_t, const KjGeom*, KjBuf*, KjBuf*) { kj::panic("fast/strong not compiled in"); }
int kj_stripe_dec(int, const uint8_t*, size_t, const uint8_t*, size_t, int16_t* const*, const size_t*, size_t, const KjGeom*, KjEmit, void*, KjBuf*) { kj::panic("fast/strong not compiled in"); }
#endif

#if defined(KJ_FFI_MAX)
int kj_m_enc(const uint8_t* blob, size_t nb, size_t k, const int16_t* coefs, size_t nc, KjBuf* out, KjBuf* err) {
    try {
        std::function<void(f32)> progress = [](f32) {};
        Vec<u8> r = m_encode_stripe(Slice<u8>(blob, nb), k, Slice<i16>(coefs, nc), progress);
        put(out, r.data(), r.size());
        return 0;
    } catch (const Error& e) {
        put_str(err, e.msg);
        return 1;
    }
}
int kj_m_dec(const uint8_t* blob, size_t nb, size_t k, const uint8_t* data, size_t nd, KjBuf* out, KjBuf* err) {
    try {
        std::function<void(f32)> progress = [](f32) {};
        Vec<i16> r = m_decode_stripe(Slice<u8>(blob, nb), k, Slice<u8>(data, nd), progress);
        Vec<u8> b(r.size() * 2);
        for (size_t i = 0; i < r.size(); i++) {
            b[2 * i] = (u8)(u16)r[i];
            b[2 * i + 1] = (u8)((u16)r[i] >> 8);
        }
        put(out, b.data(), b.size());
        return 0;
    } catch (const Error& e) {
        put_str(err, e.msg);
        return 1;
    }
}
#else
int kj_m_enc(const uint8_t*, size_t, size_t, const int16_t*, size_t, KjBuf*, KjBuf*) { kj::panic("maximum not compiled in"); }
int kj_m_dec(const uint8_t*, size_t, size_t, const uint8_t*, size_t, KjBuf*, KjBuf*) { kj::panic("maximum not compiled in"); }
#endif
}
