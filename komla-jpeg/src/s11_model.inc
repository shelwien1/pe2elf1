// ===== model =====
// Context-mixing model for the quantized DCT coefficients of a JPEG.
//
// Components are coded one after another (all luma blocks of a stripe, then the chroma blocks,
// which can therefore look at the luma blocks around them), blocks in raster order. Inside a
// block the order is chosen for prediction, not as in the JPEG stream:
//
// 1. the number of nonzero coefficients in the 7x7 block of AC coefficients with u, v >= 1,
// 2. those 49 coefficients in zigzag order until the count is exhausted, each predicted (with
//    sign) by an online least-squares fit per position from the same column of the block
//    above, the same row of the block to the left, the corner blocks and the coefficients of
//    this block already coded in that row, column and diagonals,
// 3. the first row (u, 0) and first column (0, v): each edge's nonzero count, then its values.
//    Each edge coefficient is predicted from the neighbouring blocks: by a least-squares fit
//    from the neighbour's column/row and this block's coefficients in it, by asking that the
//    two blocks join smoothly at the shared boundary (with and without extrapolating the
//    gradient), and from the same coefficient in the blocks above and to the left; the
//    predictions are blended with weights from their recent errors.
// 4. DC, predicted in the same way from the boundary pixels of the neighbouring blocks, given
//    this block's AC, from the neighbours' DC values, and by a least-squares combination.
//
// Chroma coefficients are also predicted from the co-located luma (downsampled and
// transformed) and, for the second chroma component, from the first.
//
// Every value is binarised (zero?, exponent in unary, mantissa bits, sign) and every binary
// decision is predicted by 16 adaptive context models, by one that compares the prediction
// with the threshold the decision tests, and by the probabilities that a logistic and a Laplace
// distribution around the prediction give the decision; gated logistic mixers, a second mixing
// layer and adaptive probability maps combine them. All arithmetic is integer except the
// least-squares fits, which use IEEE-754 basic operations in a fixed order (identical results
// on every platform and in WebAssembly).

namespace kj {

// Rust's i128 (only used here, for the chroma-from-luma scale)
__extension__ typedef __int128 i128;

constexpr u32 SLOT_BITS = 4;
constexpr usize SLOTS = (usize)1 << SLOT_BITS;
constexpr usize S_ZERO = 0;
constexpr usize S_SIGN = 1;
constexpr usize S_EXP = 2;
constexpr usize S_M1 = 10;
constexpr usize S_M2 = 11;
constexpr usize S_M3 = 14;

constexpr usize NCTX = 16;
constexpr usize M_NIN = NCTX + 4;

constexpr usize PART_INTERIOR = 0;
constexpr usize PART_EDGE = 1;
constexpr usize PART_DC = 2;
constexpr usize DYN_B = 24;
constexpr usize DYN_C = 8;

/// Hit-count limit of the context counters (adaptation rate 1/(n + 1.5) until then).
constexpr u32 CTR_LIMIT = 255;
/// Learning rates of the first-layer mixers, the final mixer and the count mixer.
constexpr i32 LR = 300;
constexpr i32 LR_FINAL = 200;
constexpr i32 LR_COUNT = 400;
/// Extra mixer learning rate at the start of a stripe, decaying to 0 over this many blocks.
constexpr i32 LR_BOOST = 800;
constexpr usize LR_BOOST_BLOCKS = 4000;
constexpr u32 APM_RATE = 7;
/// Least-squares fits: forgetting window (samples), ridge, updates between solves.
constexpr f64 LS_WINDOW = 4096.0;
constexpr f64 LS_RIDGE = 64.0;
constexpr u32 LS_INTERVAL = 32;
/// A 7x7 coefficient counts as expected nonzero (for the count contexts) if its least-squares
/// prediction is at least this many eighths of a quantization step.
constexpr u32 LS_NONZERO8 = 8;

/// cos(m * pi / 16), m = 0..8
constexpr Arr<f64, 9> COS16 = {
    1.0,
    0.9807852804032304,
    0.9238795325112867,
    0.8314696123025452,
    0.7071067811865476,
    0.5555702330196022,
    0.3826834323650898,
    0.19509032201612825,
    0.0,
};

inline f64 cos_m(usize m) {
    m = m % 32;
    if (m <= 8) {
        return COS16[m];
    } else if (m <= 16) {
        return -COS16[16 - m];
    } else if (m <= 24) {
        return -COS16[m - 16];
    } else {
        return COS16[32 - m];
    }
}

/// B[x][u] = C(u)/2 * cos((2x+1) u pi / 16) * 2^13
inline Arr<Arr<i32, 8>, 8> basis() {
    Arr<Arr<i32, 8>, 8> b{};
    for (usize x = 0; x < 8; x++) {
        Arr<i32, 8>& row = b[x];
        for (usize u = 0; u < 8; u++) {
            // std::f64::consts::FRAC_1_SQRT_2
            f64 cu = u == 0 ? 0.707106781186547524400844362104849039 : 1.0;
            row[u] = (i32)std::round(cu / 2.0 * cos_m((2 * x + 1) * u) * 8192.0);
        }
    }
    return b;
}

/// Pseudo-logarithmic magnitude bucket: 0,1,2,3,4-5,6-7,8-11,12-15,16-23,... (cap 15).
KJ_INLINE u32 mb(u32 v) {
    if (v < 4) {
        return v;
    } else {
        u32 l = 31 - lz32(v);
        return std::min<u32>(2 * l + ((v >> (l - 1)) & 1), 15);
    }
}

KJ_INLINE i32 clip(i32 v, i32 m) { return std::clamp<i32>(v, -m, m); }

/// Bucket for the number of nonzero coefficients still to come.
KJ_INLINE u32 nzb(u32 n) {
    if (n <= 5) return n;
    if (n <= 7) return 6;
    if (n <= 10) return 7;
    if (n <= 14) return 8;
    if (n <= 19) return 9;
    if (n <= 26) return 10;
    return 11;
}

/// Signed bucket of a prediction in 1/8 units of the quantization step, 0..=30.
KJ_INLINE u32 pb(i32 p8) {
    u32 a = uabs32(p8);
    u32 m = a < 4 ? 0u : std::min<u32>(mb(a >> 2), 14) + 1;
    if (p8 < 0) {
        return 15 - m;
    } else {
        return 15 + m;
    }
}

/// Signed distance bucket (1/8 units) for the decision context, 0..DYN_B.
KJ_INLINE usize dbucket(i64 d) {
    u32 a = (u32)std::min<u64>(uabs64(d), (u64)1 << 30);
    usize m = (usize)(a < 2 ? 0u : std::min<u32>(mb(a >> 1), 11));
    if (d < 0) {
        return 11 - m;
    } else {
        return 12 + m;
    }
}

/// Rounded division by 8.
KJ_INLINE i32 r8(i32 p) {
    if (p >= 0) {
        return (p + 4) >> 3;
    } else {
        return -((-p + 4) >> 3);
    }
}

/// Weighted blend of the available predictions with weights 1/err^2. Returns the blend and its
/// expected error (same units as `errs`).
inline std::pair<i32, i32> blend(Slice<i32> preds, Slice<bool> avail, Slice<i32> errs) {
    i64 ws = 0, wp = 0, we = 0;
    for (usize j = 0; j < preds.size(); j++) {
        if (!avail[j]) {
            continue;
        }
        i64 e = (i64)std::max<i32>(errs[j], 1);
        i64 w = ((i64)1 << 40) / (e * e + 16);
        ws += w;
        wp += w * (i64)preds[j];
        we += w * e;
    }
    if (ws == 0) {
        return {0, 1 << 12};
    }
    return {(i32)(wp / ws), (i32)(we / ws)};
}

KJ_INLINE void track(i32& err, i32 e8) {
    i32 target = 4 * (i32)std::min<u32>(uabs32(e8), (u32)1 << 20);
    err += (target - err) >> 4;
}

// (M_ZZ, M_INTERIOR, ls_input, ls_round, ls_feats and edge_ls_feats follow MModel in the Rust
// source; they are defined here so that the file compiles top to bottom.)

/// Zigzag position of each natural index.
constexpr Arr<u8, 64> M_ZZ = [] {
    Arr<u8, 64> z{};
    usize k = 0;
    while (k < 64) {
        z[NATURAL[k]] = (u8)k;
        k += 1;
    }
    return z;
}();

/// Natural indices with u >= 1 and v >= 1, in zigzag order.
constexpr Arr<usize, 49> M_INTERIOR = [] {
    Arr<usize, 49> r{};
    usize j = 0;
    usize k = 0;
    while (k < 64) {
        usize n = NATURAL[k];
        if (n % 8 != 0 && n / 8 != 0) {
            r[j] = n;
            j += 1;
        }
        k += 1;
    }
    return r;
}();

/// Least-squares input vector: the features named by (source, natural index), dequantized.
/// `blocks`: above, left, above-left, above-right, this block.
inline Arr<f64, 44> ls_input(Slice<std::pair<u8, u8>> feats, Arr<const Arr<i16, 64>*, 5> blocks, const Arr<i32, 64>& q,
                             const Arr<i64, 64>& lc, const Arr<i64, 64>& cc) {
    Arr<f64, 44> x{};
    for (usize i = 0; i < feats.size(); i++) {
        u8 src = feats[i].first;
        usize idx = (usize)feats[i].second;
        f64 xi;
        if (src <= 4) {
            xi = (f64)((i32)(*blocks[(usize)src])[idx] * q[idx]);
        } else if (src == 5) {
            xi = (f64)lc[idx];
        } else if (src == 6) {
            xi = (f64)cc[idx];
        } else {
            xi = 64.0;
        }
        x[i] = xi;
    }
    return x;
}

/// A least-squares prediction in 1/8 quantization steps.
inline i32 ls_round(f64 pr) {
    if (std::isfinite(pr)) {
        return (i32)std::clamp<f64>(std::round(pr), -1e6, 1e6);
    } else {
        return 0;
    }
}

/// Sources of the least-squares features of interior position `j` (class 0 luma, 1 chroma):
/// 0 block above, 1 block to the left, 2 above-left, 3 above-right, 4 this block, 5 luma
/// prediction, 6 first-chroma prediction, 7 constant.
inline Vec<std::pair<u8, u8>> ls_feats(usize class_, usize j) {
    usize n = M_INTERIOR[j];
    usize u = n % 8, v = n / 8;
    Vec<std::pair<u8, u8>> f;
    for (usize g = 0; g < 8; g++) {
        f.push_back({(u8)0, (u8)(g * 8 + u)});
        f.push_back({(u8)1, (u8)(v * 8 + g)});
    }
    for (usize g = 1; g < 8; g++) {
        if (M_ZZ[g * 8 + u] < M_ZZ[n]) {
            f.push_back({(u8)4, (u8)(g * 8 + u)});
        }
        if (M_ZZ[v * 8 + g] < M_ZZ[n]) {
            f.push_back({(u8)4, (u8)(v * 8 + g)});
        }
    }
    // diagonal neighbours in frequency already coded in this block
    const Arr<std::pair<i32, i32>, 3> dirs = {{{-1, -1}, {1, -1}, {-1, 1}}};
    for (const std::pair<i32, i32>& d : dirs) {
        i32 du = d.first, dv = d.second;
        i32 uu = (i32)u + du, vv = (i32)v + dv;
        if (uu >= 1 && uu < 8 && vv >= 1 && vv < 8 && M_ZZ[(usize)(vv * 8 + uu)] < M_ZZ[n]) {
            f.push_back({(u8)4, (u8)(vv * 8 + uu)});
        }
    }
    f.push_back({(u8)2, (u8)n});
    f.push_back({(u8)3, (u8)n});
    if (class_ == 1) {
        f.push_back({(u8)5, (u8)n});
        f.push_back({(u8)6, (u8)n});
    }
    f.push_back({(u8)7, (u8)0});
    return f;
}

/// Least-squares features of edge coefficient `i` (edge 0: first row, predicted across the
/// top boundary; edge 1: first column): the neighbour's coefficients in the same column/row,
/// the other neighbour's edge, this block's 7x7 coefficients in that column/row, the corner
/// blocks, chroma predictions and a constant (sources as in `ls_feats`).
inline Vec<std::pair<u8, u8>> edge_ls_feats(usize class_, usize edge, usize i) {
    auto at = [&](usize f, usize g) -> u8 { return (u8)(edge == 0 ? g * 8 + f : f * 8 + g); };
    u8 across = edge == 0 ? 0 : 1;
    u8 along = edge == 0 ? 1 : 0;
    Vec<std::pair<u8, u8>> v;
    for (usize g = 0; g < 8; g++) {
        v.push_back({across, at(i, g)});
        v.push_back({along, at(g, 0)});
    }
    for (usize g = 1; g < 8; g++) {
        v.push_back({(u8)4, at(i, g)});
    }
    v.push_back({(u8)2, at(i, 0)});
    v.push_back({(u8)3, at(i, 0)});
    if (class_ == 1) {
        v.push_back({(u8)5, at(i, 0)});
        v.push_back({(u8)6, at(i, 0)});
    }
    v.push_back({(u8)7, (u8)0});
    return v;
}

struct Plane {
    /// blocks per row (padded) and rows in this stripe
    usize w = 0;
    usize h = 0;
    Arr<i32, 64> q{};
    bool luma = false;
    /// subsampling relative to the first component (luma): luma blocks per block, x and y
    usize sx = 0;
    usize sy = 0;
    Vec<u8> nz77;
    Vec<u8> nze;
    /// border pixels (x8, level shifted): row 7, row 6, column 7, column 6
    Vec<Arr<i16, 32>> border;
    Vec<i16> dcres;
    /// error of the blended prediction of each edge coefficient, in quantization steps
    Vec<Arr<u8, 14>> eerr;
    /// nonzero coefficients by zigzag position
    Vec<u64> mask;
    /// sum of absolute AC values
    Vec<u16> act;
    /// reconstructed pixels (x8, level shifted), kept for the first component only
    Vec<Arr<i16, 64>> pix;
    /// chroma: per block sums for the scale from luma (and from the first chroma component)
    Vec<Arr<i64, 4>> cfl;
    bool dc_coded = false;
    bool ac_coded = false;
    usize dc_w = 0;
    usize dc_h = 0;
    usize ac_w = 0;
    usize ac_h = 0;
};

struct MModel {
    const Tables* t = nullptr;
    Arr<Arr<i32, 8>, 8> b{};
    Vec<CtxTable> tabs;
    Vec<CtxTable> nzt;
    Arr<Mixer, 4> m;
    Mixer mf;
    Apm apm1;
    Apm apm2;
    Apm apm3;
    Arr<i32, M_NIN> x{};
    Arr<usize, 3> sel{};
    Arr<usize, 2> actx{};
    Mixer nzm;
    Apm nzapm;
    Vec<u32> dyn_t;
    usize dyn_base = 0;
    usize dyn_idx = 0;
    i32 pred8 = 0;
    /// parametric model of the current value: logistic with centre `pmu8` and scale `ps8`
    /// (1/8 quantization steps); `ps8 == 0` disables it
    i32 pmu8 = 0;
    i32 ps8 = 0;
    /// stretched probability of the current decision under the parametric model (logistic)
    i32 pin = 0;
    /// the same under a Laplace distribution with the same centre
    i32 pin2 = 0;
    /// exp(-i/256) * 65536 for the Laplace distribution
    Vec<u32> lap;
    /// 7x7 coefficients predicted by online least squares (per class and position) from the
    /// blocks above and to the left, the corner blocks, the coefficients of this block already
    /// coded in the same row and column, and for chroma the predictions from luma / Cb
    Vec<Ols> ls;
    Vec<Vec<std::pair<u8, u8>>> ls_feats;
    Vec<i32> ls_err;
    /// prediction for the sign decision (defaults to `pred8`)
    i32 spred8 = 0;
    Vec<Arr<i32, 7>> edge_err;
    /// edge coefficients predicted by online least squares (per class, edge and position)
    Vec<Ols> els;
    Vec<Vec<std::pair<u8, u8>>> els_feats;
    Arr<Arr<i32, 6>, 2> dc_err{};
    /// DC predicted by online least squares from the DC predictors and the neighbours' DC
    Vec<Ols> dls;
    Arr<Arr<i64, 4>, 4> gcfl{};
    Vec<Plane> planes;
    /// a value of 2^15 or more (beyond the 14 exponent steps of `value`) was coded: the output
    /// cannot be decoded
    bool overflow = false;

    static MModel new_(const Frame& f, Slice<std::pair<usize, usize>> rows, Slice<std::pair<bool, bool>> coded) {
        const Tables& t = tables();
        usize total = 0;
        for (usize i = 0; i < std::min<usize>(rows.size(), f.comps.size()); i++) {
            total += (rows[i].second - rows[i].first) * f.comps[i].pw;
        }
        u32 cap = std::clamp<u32>(64u - lz64((u64)std::max<usize>(total, 1)), 12, 16);
        const Arr<u32, 16> lb = {14u, 16, 16, 16, 16, 16, 16, 16, 20, 20, 10, 16, 16, 18, 16, 16};
        Vec<CtxTable> tabs;
        for (u32 b : lb) {
            tabs.push_back(CtxTable::with_init(std::min<u32>(b, cap), SLOT_BITS, CTR_LIMIT, CTR_INIT | 1));
        }
        Vec<CtxTable> nzt;
        for (usize i = 0; i < 5; i++) {
            nzt.push_back(CtxTable::with_init(std::min<u32>(12, cap), 6, CTR_LIMIT, CTR_INIT | 1));
        }
        const Comp& l0 = f.comps[0];
        Vec<Plane> planes;
        for (usize i = 0; i < f.comps.size(); i++) {
            const Comp& c = f.comps[i];
            usize h = rows[i].second - rows[i].first;
            usize n = c.pw * h;
            Arr<i32, 64> q{};
            for (usize k = 0; k < 64; k++) {
                q[k] = (i32)std::max<u16>(c.q[k], 1);
            }
            bool dc_c = coded[i].first;
            bool ac_c = coded[i].second;
            planes.push_back(Plane{
                .w = c.pw,
                .h = h,
                .q = q,
                .luma = i == 0,
                .sx = std::max<usize>(l0.h / c.h, 1),
                .sy = std::max<usize>(l0.v / c.v, 1),
                .nz77 = Vec<u8>(n, 0),
                .nze = Vec<u8>(n, 0),
                .border = Vec<Arr<i16, 32>>(n, Arr<i16, 32>{}),
                .dcres = Vec<i16>(n, 0),
                .eerr = Vec<Arr<u8, 14>>(n, Arr<u8, 14>{}),
                .mask = Vec<u64>(n, 0),
                .act = Vec<u16>(n, 0),
                .pix = i == 0 && f.comps.size() > 1 ? Vec<Arr<i16, 64>>(n, Arr<i16, 64>{}) : Vec<Arr<i16, 64>>{},
                .cfl = i > 0 ? Vec<Arr<i64, 4>>(n, Arr<i64, 4>{}) : Vec<Arr<i64, 4>>{},
                .dc_coded = dc_c,
                .ac_coded = ac_c,
                .dc_w = c.pw,
                .dc_h = h,
                .ac_w = c.pw,
                .ac_h = h,
            });
        }
        Vec<u32> lap;
        for (usize i = 0; i < 4096; i++) {
            lap.push_back((u32)std::round(kj::exp(-(f64)i / 256.0) * 65536.0));
        }
        Vec<Ols> ls_v;
        for (usize i = 0; i < 2 * 49; i++) {
            ls_v.push_back(Ols::new_(kj::ls_feats(i / 49, i % 49).size(), 1.0 - 1.0 / LS_WINDOW, LS_RIDGE, LS_INTERVAL));
        }
        Vec<Vec<std::pair<u8, u8>>> ls_feats_v;
        for (usize i = 0; i < 2 * 49; i++) {
            ls_feats_v.push_back(kj::ls_feats(i / 49, i % 49));
        }
        Vec<Ols> els_v;
        for (usize i = 0; i < 2 * 2 * 8; i++) {
            els_v.push_back(Ols::new_(edge_ls_feats(i / 16, (i / 8) % 2, std::max<usize>(i % 8, 1)).size(),
                                      1.0 - 1.0 / LS_WINDOW, LS_RIDGE, LS_INTERVAL));
        }
        Vec<Vec<std::pair<u8, u8>>> els_feats_v;
        for (usize i = 0; i < 2 * 2 * 8; i++) {
            els_feats_v.push_back(edge_ls_feats(i / 16, (i / 8) % 2, std::max<usize>(i % 8, 1)));
        }
        Vec<Ols> dls_v;
        for (usize i = 0; i < 2; i++) {
            dls_v.push_back(Ols::new_(10, 1.0 - 1.0 / LS_WINDOW, LS_RIDGE, LS_INTERVAL));
        }
        Arr<Arr<i32, 6>, 2> dc_err_v{};
        for (Arr<i32, 6>& r : dc_err_v) {
            r.fill(256);
        }
        Arr<i32, 7> ee{};
        ee.fill(256);
        return MModel{
            .t = &t,
            .b = basis(),
            .tabs = std::move(tabs),
            .nzt = std::move(nzt),
            .m =
                {
                    Mixer::new_(M_NIN, SLOTS * 8, LR, 1 << 13),
                    Mixer::new_(M_NIN, SLOTS * 130, LR, 1 << 13),
                    Mixer::new_(M_NIN, SLOTS * 80, LR, 1 << 13),
                    Mixer::new_(M_NIN, SLOTS * 3 * 16, LR, 1 << 13),
                },
            .mf = Mixer::new_(5, SLOTS * 8, LR_FINAL, 18000),
            .apm1 = Apm::new_(SLOTS * 256, APM_RATE, t),
            .apm2 = Apm::new_(SLOTS * 512, APM_RATE, t),
            .apm3 = Apm::new_(SLOTS * 3 * 32, APM_RATE, t),
            .x = Arr<i32, M_NIN>{},
            .sel = Arr<usize, 3>{},
            .actx = Arr<usize, 2>{},
            .nzm = Mixer::new_(6, 64 * 8, LR_COUNT, 1 << 14),
            .nzapm = Apm::new_(64 * 32, APM_RATE, t),
            .dyn_t = Vec<u32>(3 * SLOTS * DYN_B * DYN_C, CTR_INIT),
            .dyn_base = 0,
            .dyn_idx = 0,
            .pred8 = 0,
            .pmu8 = 0,
            .ps8 = 0,
            .pin = 0,
            .pin2 = 0,
            .lap = std::move(lap),
            .ls = std::move(ls_v),
            .ls_feats = std::move(ls_feats_v),
            .ls_err = Vec<i32>(2 * 49, 256),
            .spred8 = 0,
            .edge_err = Vec<Arr<i32, 7>>(3 * 2 * 8, ee),
            .els = std::move(els_v),
            .els_feats = std::move(els_feats_v),
            .dc_err = dc_err_v,
            .dls = std::move(dls_v),
            .gcfl = Arr<Arr<i64, 4>, 4>{},
            .planes = std::move(planes),
            .overflow = false,
        };
    }

    /// Whether every value coded so far was representable (see `overflow`).
    bool ok() const { return !this->overflow; }

    /// Restricts coding of component `ci` to the blocks that the scans actually cover.
    void set_extent(usize ci, std::pair<usize, usize> dc, std::pair<usize, usize> ac) {
        Plane& p = this->planes[ci];
        p.dc_w = std::min<usize>(dc.first, p.w);
        p.dc_h = std::min<usize>(dc.second, p.h);
        p.ac_w = std::min<usize>(ac.first, p.w);
        p.ac_h = std::min<usize>(ac.second, p.h);
    }

    /// Selects the decision context for `slot` from the signed distance `d` (1/8 units) between
    /// the prediction and the decision's threshold.
    KJ_INLINE void set_dyn(usize slot, i64 d) { this->dyn_idx = this->dyn_base + (slot * DYN_B + dbucket(d)) * DYN_C; }

    template <class C>
    KJ_INLINE u32 bit(C& coder, usize slot, u32 bit) {
        const Tables& t = *this->t;
        for (usize i = 0; i < NCTX; i++) {
            this->x[i] = t.stretch(this->tabs[i].p(slot));
        }
        this->x[NCTX] = t.stretch(ctr_p16(this->dyn_t[this->dyn_idx]));
        this->x[NCTX + 1] = 256;
        this->x[NCTX + 2] = this->pin;
        this->x[NCTX + 3] = this->pin2;
        i32 d0 = this->m[0].mix(this->x, this->sel[0] * SLOTS + slot, t);
        i32 d1 = this->m[1].mix(this->x, this->sel[1] * SLOTS + slot, t);
        i32 d2 = this->m[2].mix(this->x, this->sel[2] * SLOTS + slot, t);
        usize s3 = (this->dyn_base / (SLOTS * DYN_B * DYN_C)) * 16 + (usize)std::clamp<i32>((this->pin + 2048) >> 8, 0, 15);
        i32 d3 = this->m[3].mix(this->x, s3 * SLOTS + slot, t);
        const Arr<i32, 5> y = {d0, d1, d2, d3, 256};
        i32 df = this->mf.mix(y, slot * 8 + this->sel[0], t);
        u32 p0 = t.squash(df);
        u32 pa = this->apm1.pp(df, this->actx[0] * SLOTS + slot);
        u32 pc = this->apm2.pp(df, this->actx[1] * SLOTS + slot);
        usize part = this->dyn_base / (SLOTS * DYN_B * DYN_C);
        u32 pd = this->apm3.pp(df, (part * 32 + (usize)std::clamp<i32>((this->pin + 2048) >> 7, 0, 31)) * SLOTS + slot);
        u32 p = clamp_p((p0 + pa + pc + pd) >> 2);
        u32 b = coder.code(bit, p);
        const Arr<u32, 1024>& r = t.recip;
        for (usize i = 0; i < NCTX; i++) {
            this->tabs[i].update(slot, b, r);
        }
        ctr_update(this->dyn_t[this->dyn_idx], b, 255, r);
        this->m[0].update(this->x, b);
        this->m[1].update(this->x, b);
        this->m[2].update(this->x, b);
        this->m[3].update(this->x, b);
        this->mf.update(y, b);
        this->apm1.update(b);
        this->apm2.update(b);
        this->apm3.update(b);
        return b;
    }

    /// Logistic CDF of the parametric model at x8 (1/8 units), 16-bit.
    KJ_INLINE i64 cdf(i64 x8, usize kind) const {
        if (kind == 0) {
            i32 d = (i32)std::clamp<i64>((x8 - (i64)this->pmu8) * 256 / (i64)this->ps8, -2047, 2047);
            return (i64)this->t->squash(d);
        } else {
            i64 d = std::clamp<i64>((x8 - (i64)this->pmu8) * 256 / (i64)this->ps8, -4095, 4095);
            if (d < 0) {
                return (i64)(this->lap[(usize)(-d)] >> 1);
            } else {
                return 65536 - (i64)(this->lap[(usize)d] >> 1);
            }
        }
    }

    /// Parametric probability mass of |value| in [a, b) (b = None: unbounded), a >= 1.
    KJ_INLINE i64 mass(i64 a, Option<i64> b, usize kind) const {
        i64 hp, ln;
        if (b.has_value()) {
            hp = this->cdf(8 * *b - 4, kind);
            ln = this->cdf(-8 * *b + 4, kind);
        } else {
            hp = 65536;
            ln = 0;
        }
        return (hp - this->cdf(8 * a - 4, kind)) + (this->cdf(-8 * a + 4, kind) - ln);
    }

    KJ_INLINE i32 stretch_ratio(i64 num, i64 den) const {
        if (den <= 0) {
            return 0;
        } else {
            return this->t->stretch((u32)std::clamp<i64>((num << 16) / den, 32, 65504));
        }
    }

    /// Sets the parametric inputs for the decision "|value| in [a, b)" given "|value| in [lo, b)".
    KJ_INLINE void set_param(i64 a, i64 lo, Option<i64> b) {
        this->pin = this->stretch_ratio(this->mass(a, b, 0), lo == 0 ? (i64)65536 : this->mass(lo, b, 0));
        this->pin2 = this->stretch_ratio(this->mass(a, b, 1), lo == 0 ? (i64)65536 : this->mass(lo, b, 1));
    }

    /// Codes a value given contexts already selected in all tables. `self.pred8` is the
    /// prediction (1/8 units; for magnitudes only its absolute value matters); `pmu8`/`ps8`
    /// describe the parametric model.
    template <class C>
    i32 value(C& coder, i32 v, bool may_be_zero) {
        u32 a = uabs32(v);
        i64 pa = (i64)uabs32(this->pred8);
        bool on = this->ps8 != 0;
        if (may_be_zero) {
            this->set_dyn(S_ZERO, pa - 4);
            if (on) {
                this->set_param(1, 0, std::nullopt);
            }
            if (this->bit(coder, S_ZERO, (u32)(a != 0)) == 0) {
                this->pin = 0;
                this->pin2 = 0;
                return 0;
            }
        }
        u32 e_true = a == 0 ? 0u : 31 - lz32(a);
        // (a DC residual from damaged coefficients can exceed the exponent cap below)
        this->overflow = this->overflow || (e_true > 14);
        u32 e = 0;
        while (e < 14) {
            usize slot = S_EXP + std::min<usize>((usize)e, 7);
            this->set_dyn(slot, pa - (((i64)16 << e) - 4));
            if (on) {
                this->set_param((i64)2 << e, (i64)1 << e, std::nullopt);
            }
            if (this->bit(coder, slot, (u32)(e_true > e)) == 0) {
                break;
            }
            e += 1;
        }
        i64 lo = (i64)1 << e;
        for (u32 i = e; i-- > 0;) {
            u32 bit = (a >> i) & 1;
            usize slot;
            if (e == 1) {
                slot = S_M1;
            } else if (e == 2) {
                if (i == 1) {
                    slot = S_M2;
                } else {
                    slot = S_M2 + 1 + (usize)((lo >> 1) & 1);
                }
            } else {
                if (i == e - 1) {
                    slot = S_M3;
                } else {
                    slot = S_M3 + 1;
                }
            }
            i64 mid = lo + ((i64)1 << i);
            this->set_dyn(slot, pa - (8 * mid - 4));
            if (on) {
                this->set_param(mid, lo, Option<i64>(lo + ((i64)2 << i)));
            }
            if (this->bit(coder, slot, bit) != 0) {
                lo = mid;
            }
        }
        i32 m = (i32)lo;
        u32 close = (u32)std::min<u64>(uabs64((i64)uabs32(this->pred8) - 8 * (i64)m) >> 3, 255);
        this->dyn_idx = this->dyn_base / (SLOTS * DYN_B * DYN_C) * (SLOTS * DYN_B * DYN_C) +
                        (S_SIGN * DYN_B + dbucket((i64)this->spred8)) * DYN_C + (usize)std::min<u32>(mb(close), 7);
        if (on) {
            i64 m8 = 8 * (i64)m;
            i64 fp = this->cdf(m8 + 4, 0) - this->cdf(m8 - 4, 0);
            i64 fneg = this->cdf(-m8 + 4, 0) - this->cdf(-m8 - 4, 0);
            this->pin = this->stretch_ratio(fneg, fp + fneg);
            fp = this->cdf(m8 + 4, 1) - this->cdf(m8 - 4, 1);
            fneg = this->cdf(-m8 + 4, 1) - this->cdf(-m8 - 4, 1);
            this->pin2 = this->stretch_ratio(fneg, fp + fneg);
        }
        u32 neg = this->bit(coder, S_SIGN, (u32)(v < 0));
        this->pin = 0;
        this->pin2 = 0;
        if (neg != 0) {
            return -m;
        } else {
            return m;
        }
    }

    /// Codes a count 0..=63 (6 bits, binary tree) with the count tables.
    template <class C>
    u32 count(C& coder, u32 n, const Arr<u32, 5>& hs, u32 max, usize sel, usize actx) {
        const Tables& t = *this->t;
        for (usize i = 0; i < 5; i++) {
            this->nzt[i].set(hs[i]);
        }
        u32 bits = 32 - lz32(max);
        usize node = 1;
        for (u32 b = bits; b-- > 0;) {
            u32 bit = (n >> b) & 1;
            Arr<i32, 6> x{};
            for (usize i = 0; i < 5; i++) {
                x[i] = t.stretch(this->nzt[i].p(node));
            }
            x[5] = 256;
            i32 d = this->nzm.mix(x, sel * 64 + node, t);
            u32 pa = this->nzapm.pp(d, (actx & 31) * 64 + node);
            u32 p = clamp_p((t.squash(d) + pa) >> 1);
            u32 got = coder.code(bit, p);
            for (usize i = 0; i < 5; i++) {
                this->nzt[i].update(node, got, t.recip);
            }
            this->nzm.update(x, got);
            this->nzapm.update(got);
            node = (node << 1) | (usize)got;
        }
        return (u32)node & (((u32)1 << bits) - 1);
    }

    /// Codes one stripe of all components. `planes[ci]` holds the coefficients of rows
    /// `rows[ci]` of component `ci` (`pw * rows * 64`, natural order); when decoding they are
    /// written.
    template <class C>
    void code(C& coder, SliceMut<SliceMut<i16>> planes, const std::function<void(f32)>& progress) {
        usize total = 0;
        for (const Plane& p : this->planes) {
            total += p.w * p.h;
        }
        total = std::max<usize>(total, 1);
        usize done = 0;
        i32 lr0 = LR;
        i32 boost = LR_BOOST;
        usize span = LR_BOOST_BLOCKS;
        for (usize ci = 0; ci < this->planes.size(); ci++) {
            usize w = this->planes[ci].w, h = this->planes[ci].h;
            for (usize by = 0; by < h; by++) {
                // mixers learn faster at the start of a stripe
                i32 lr = lr0 + (boost * (i32)sat_sub<usize>(span, done)) / (i32)span;
                for (Mixer& m : this->m) {
                    m.set_lr(lr);
                }
                for (usize bx = 0; bx < w; bx++) {
                    this->code_block(coder, planes, ci, bx, by);
                }
                done += w;
                if (by % 8 == 7) {
                    progress((f32)done / (f32)total);
                }
            }
        }
        progress(1.0f);
    }

    template <class C>
    void code_block(C& coder, SliceMut<SliceMut<i16>> planes, usize ci, usize bx, usize by) {
        usize w = this->planes[ci].w, sx = this->planes[ci].sx, sy = this->planes[ci].sy;
        bool luma = this->planes[ci].luma;
        usize bi = by * w + bx;
        SliceMut<SliceMut<i16>> prev = planes.subspan(0, ci);
        SliceMut<SliceMut<i16>> rest = planes.subspan(ci);
        SliceMut<i16> plane = rest[0];
        Arr<i16, 64> cur{};
        std::memcpy(cur.data(), plane.data() + bi * 64, 64 * sizeof(i16));
        auto get = [&](usize x, usize y) -> Arr<i16, 64> {
            Arr<i16, 64> b{};
            std::memcpy(b.data(), plane.data() + (y * w + x) * 64, 64 * sizeof(i16));
            return b;
        };
        bool has_a = by > 0, has_l = bx > 0;
        const Arr<i16, 64> a = has_a ? get(bx, by - 1) : ZERO_BLOCK;
        const Arr<i16, 64> l = has_l ? get(bx - 1, by) : ZERO_BLOCK;
        const Arr<i16, 64> al = has_l && has_a ? get(bx - 1, by - 1) : ZERO_BLOCK;
        const Arr<i16, 64> ar = bx + 1 < w && has_a ? get(bx + 1, by - 1) : ZERO_BLOCK;

        // chroma: statistics of the co-located luma blocks, the luma DCT at this component's
        // resolution, and predictions of every coefficient from it (and, for the second
        // chroma component, from the first) with locally fitted scales
        u32 lnz = 0, lact = 0;
        Arr<i64, 64> lc{};
        Arr<i64, 64> cc{};
        Arr<i32, 64> pc8{};
        Arr<i32, 64> pr8{};
        bool has_cc = ci == 2 && this->planes[1].w == w && this->planes[1].h == this->planes[ci].h;
        if (!luma) {
            const Plane& lp = this->planes[0];
            usize lw = lp.w;
            u32 cnt = 0;
            Arr<i32, 64> px{};
            for (usize dy = 0; dy < sy; dy++) {
                for (usize dx = 0; dx < sx; dx++) {
                    usize x = bx * sx + dx, y = by * sy + dy;
                    if (x < lw && y < lp.h) {
                        usize li = y * lw + x;
                        lnz += (u32)lp.nz77[li];
                        SliceMut<i16> lb = prev[0].subspan(li * 64, 64);
                        for (usize k = 1; k < 64; k++) {
                            lact += uabs32((i32)lb[k]);
                        }
                        const Arr<i16, 64>& lpix = lp.pix[li];
                        for (usize yy = 0; yy < 8; yy++) {
                            for (usize xx = 0; xx < 8; xx++) {
                                px[((dy * 8 + yy) / sy) * 8 + (dx * 8 + xx) / sx] += (i32)lpix[yy * 8 + xx];
                            }
                        }
                        cnt += 1;
                    }
                }
            }
            if (cnt > 0) {
                lnz /= cnt;
                lact /= cnt;
                i32 div = (i32)(sx * sy);
                for (i32& v : px) {
                    v /= div;
                }
                lc = this->fdct(px);
            }
            const Arr<i32, 64>& q = this->planes[ci].q;
            auto scale = [](Arr<i64, 2> own, Arr<i64, 2> g) -> i64 {
                i64 num = own[0] + g[0] / 8;
                i64 den = own[1] + g[1] / 8 + 1;
                i128 s = ((i128)num * 65536) / (i128)den;
                const i128 lo = -((i128)1 << 20), hi = (i128)1 << 20;
                return (i64)(s < lo ? lo : (s > hi ? hi : s));
            };
            const Plane& pl = this->planes[ci];
            Arr<i64, 4> own{};
            const Arr<Option<usize>, 2> nbs = {has_l ? Option<usize>(bi - 1) : std::nullopt,
                                               has_a ? Option<usize>(bi - w) : std::nullopt};
            for (const Option<usize>& nbo : nbs) {
                if (!nbo.has_value()) {
                    continue;
                }
                usize nb = *nbo;
                for (usize j = 0; j < 4; j++) {
                    own[j] += pl.cfl[nb][j];
                }
            }
            const Arr<i64, 4> g = this->gcfl[ci];
            i64 a1 = scale({own[0], own[1]}, {g[0], g[1]});
            for (usize n = 1; n < 64; n++) {
                pc8[n] = (i32)std::clamp<i64>((8 * lc[n] * a1) / (65536 * (i64)q[n]), -((i64)1 << 20), (i64)1 << 20);
            }
            if (has_cc) {
                SliceMut<i16> cb = prev[1].subspan(bi * 64, 64);
                const Arr<i32, 64>& q1 = this->planes[1].q;
                for (usize n = 1; n < 64; n++) {
                    cc[n] = (i64)cb[n] * (i64)q1[n];
                }
                i64 a2 = scale({own[2], own[3]}, {g[2], g[3]});
                for (usize n = 1; n < 64; n++) {
                    pr8[n] = (i32)std::clamp<i64>((8 * cc[n] * a2) / (65536 * (i64)q[n]), -((i64)1 << 20), (i64)1 << 20);
                }
            }
        }
        const Plane& p = this->planes[ci];
        const Arr<i32, 64> q = p.q;
        bool ac_on = p.ac_coded && bx < p.ac_w && by < p.ac_h;
        bool dc_on = p.dc_coded && bx < p.dc_w && by < p.dc_h;
        u32 nz_a = has_a ? (u32)p.nz77[bi - w] : 0u;
        u32 nz_l = has_l ? (u32)p.nz77[bi - 1] : 0u;
        u32 cls = (u32)(!luma);
        usize ucls = (usize)cls;

        // ---- 1. nonzero count of the 7x7 block
        u32 nz_true = 0;
        for (usize n : M_INTERIOR) {
            nz_true += (u32)(cur[n] != 0);
        }
        u32 nz77;
        if (ac_on) {
            u32 pred;
            if (has_a && has_l) {
                pred = (nz_a + nz_l + 1) / 2;
            } else if (has_a) {
                pred = nz_a;
            } else if (has_l) {
                pred = nz_l;
            } else {
                pred = lnz;
            }
            u32 nz_al = has_a && has_l ? (u32)p.nz77[bi - w - 1] : 0u;
            u32 nz_ar = has_a && bx + 1 < w ? (u32)p.nz77[bi - w + 1] : 0u;
            // how many 7x7 coefficients the least-squares models expect to be nonzero, from the
            // neighbours alone (this block's own features still zero)
            u32 npr = 0, spr = 0;
            const Arr<i16, 64> zero{};
            for (usize j = 0; j < 49; j++) {
                usize lsi = ucls * 49 + j;
                const Arr<f64, 44> x = ls_input(this->ls_feats[lsi], {&a, &l, &al, &ar, &zero}, q, lc, cc);
                usize n = M_INTERIOR[j];
                f64 prf = std::fabs(this->ls[lsi].predict(x) * 8.0 / (f64)q[n]);
                u32 pr = std::isfinite(prf) ? (u32)std::min<f64>(prf, 1e6) : 0u;
                npr += (u32)(pr >= LS_NONZERO8);
                spr += pr >> 3;
            }
            const Arr<u32, 5> hs = {
                pred * 2 + cls,
                hash2(1, (std::min<u32>(nz_a, 31) << 6) | (std::min<u32>(nz_l, 31) << 1) | cls),
                hash2(2, (std::min<u32>(lnz, 49) << 8) | (mb(lact) << 4) | (cls << 3) | ((u32)has_a << 1) | (u32)has_l),
                hash2(3, (nz_al << 8) | (nz_ar << 1) | cls),
                hash2(5, (npr << 10) | (mb(spr) << 6) | (nzb(pred) << 2) | cls),
            };
            nz77 = this->count(coder, nz_true, hs, 49, ucls * 2 + (usize)(has_a && has_l), (usize)nzb(pred) * 2 + ucls);
        } else {
            nz77 = 0;
        }

        // ---- 2. interior coefficients
        u32 act_a = has_a ? (u32)this->planes[ci].act[bi - w] : 0u;
        u32 act_l = has_l ? (u32)this->planes[ci].act[bi - 1] : 0u;
        u64 mask_a = has_a ? this->planes[ci].mask[bi - w] : (u64)0;
        u64 mask_l = has_l ? this->planes[ci].mask[bi - 1] : (u64)0;
        u32 left = nz77;
        u32 rem = 49;
        u32 act = 0;
        u32 run = 0;
        u32 last_nz = 0;
        for (usize j = 0; j < 49; j++) {
            usize n = M_INTERIOR[j];
            if (left == 0) {
                for (usize j2 = j; j2 < 49; j2++) {
                    cur[M_INTERIOR[j2]] = 0;
                }
                break;
            }
            usize u = n & 7, v = n >> 3;
            u32 k = (u32)M_ZZ[n];
            // (Rust: `val`; renamed because the coded value below is also called `val`)
            i32 va = (i32)a[n], vl = (i32)l[n], val_al = (i32)al[n], var = (i32)ar[n];
            u32 wavg = ((2u * (uabs32(va) + uabs32(vl)) + uabs32(val_al) + uabs32(var)) * 4 + 3) / 6;
            // only interior neighbours are known here: the first row and column come later
            i32 c1 = u > 1 ? (i32)cur[n - 1] : 0;
            i32 c8 = v > 1 ? (i32)cur[n - 8] : 0;
            i32 c9 = u > 1 && v > 1 ? (i32)cur[n - 9] : 0;
            i32 px = has_cc ? pr8[n] : pc8[n];
            usize lsi = ucls * 49 + j;
            const Arr<f64, 44> x = ls_input(this->ls_feats[lsi], {&a, &l, &al, &ar, &cur}, q, lc, cc);
            i32 pls = ls_round(this->ls[lsi].predict(x) * 8.0 / (f64)q[n]);
            u32 lsconf = std::min<u32>(mb((u32)(this->ls_err[lsi] >> 5)), 7);
            i32 prev_c = j > 0 ? (i32)cur[M_INTERIOR[j - 1]] : 0;
            u32 tail_a = std::min<u32>(pop64(mask_a >> k), 7), tail_l = std::min<u32>(pop64(mask_l >> k), 7);
            const Arr<u32, NCTX> hs = {
                (k << 9) | (nzb(left) << 5) | (mb(wavg) << 1) | cls,
                hash2(10 + k, (mb(uabs32(c1)) << 12) | (mb(uabs32(c8)) << 8) | (std::min<u32>(left, 7) << 1) | cls),
                hash2(20 + k, (pb(pls) << 8) | (mb(wavg) << 3) | (std::min<u32>(lsconf, 3) << 1) | cls),
                hash2(30 + k, (std::min<u32>(nz77, 49) << 8) | (std::min<u32>(nz77 - left, 31) << 2) | cls),
                hash2(40 + k, ((u32)(clip(r8(pls), 15) + 16) << 10) | (nzb(left) << 5) | (lsconf << 1) | cls),
                hash2(50 + k, (mb(act) << 8) | (nzb(left) << 2) | cls),
                hash2(60 + k, luma ? ((mb(rem) << 8) | (std::min<u32>(run, 15) << 2)) : ((pb(px) << 8) | (nzb(left) << 3) | 1u)),
                hash2(70 + k, (std::min<u32>(run, 15) << 8) | (nzb(left) << 3) | cls),
                hash2(80 + k, ((u32)(clip(va, 8) + 8) << 15) | ((u32)(clip(vl, 8) + 8) << 10) | ((u32)(clip(val_al, 8) + 8) << 5) | cls),
                hash2(90 + k, ((u32)(clip(c1, 8) + 8) << 15) | ((u32)(clip(c8, 8) + 8) << 10) | ((u32)(clip(c9, 8) + 8) << 5) | cls),
                (k << 1) | cls,
                hash2(110 + k, luma ? ((tail_a << 9) | (tail_l << 6) | (nzb(left) << 2)) : ((pb(pc8[n]) << 8) | (pb(pr8[n]) << 2) | 1u)),
                hash2(120 + k, (mb(act_a) << 10) | (mb(act_l) << 6) | (nzb(left) << 2) | cls),
                hash2(130 + k, ((u32)(clip(prev_c, 8) + 8) << 12) | (mb(last_nz) << 8) | (std::min<u32>(run, 15) << 2) | cls),
                hash2(140 + k, (mb(uabs32(va) + uabs32(vl)) << 10) | (mb(uabs32(c1) + uabs32(c8)) << 6) | (nzb(left) << 2) | cls),
                hash2(150 + k, (pb(pls) << 10) | (nzb(left) << 5) | (lsconf << 1) | cls),
            };
            for (usize i = 0; i < NCTX; i++) {
                this->tabs[i].set(hs[i]);
            }
            this->sel = {ucls, (usize)k * 2 + ucls, (usize)nzb(left) * 4 + std::min<usize>((usize)mb(wavg), 3)};
            this->actx = {(usize)k * 2 + ucls, (usize)mb(wavg) * 16 + (usize)nzb(left)};
            this->pred8 = luma ? 2 * (i32)wavg : px;
            this->pmu8 = pls;
            this->spred8 = pls;
            this->ps8 = std::max<i32>(this->ls_err[lsi] / 4, 2);
            this->dyn_base = PART_INTERIOR * SLOTS * DYN_B * DYN_C + std::min<usize>((usize)k >> 3, 7);
            bool forced = left == rem;
            i32 val = this->value(coder, (i32)cur[n], !forced);
            cur[n] = (i16)val;
            this->ls[lsi].update((f64)(val * q[n]));
            track(this->ls_err[lsi], 8 * val - pls);
            if (val != 0) {
                left -= 1;
                act += uabs32(val);
                run = 0;
                last_nz = uabs32(val);
            } else {
                run += 1;
            }
            rem -= 1;
        }

        // ---- 3. edges: first row from the block above, first column from the block to the left
        u32 nze_total = 0;
        Arr<u8, 14> eerr{};
        for (usize edge = 0; edge < 2; edge++) {
            bool has_n = edge == 0 ? has_a : has_l;
            bool has_s = edge == 0 ? has_l : has_a;
            const Arr<i16, 64>& nb = edge == 0 ? a : l;
            const Arr<i16, 64>& side = edge == 0 ? l : a;
            auto idx = [edge](usize i) -> usize { return edge == 0 ? i : i * 8; };
            // predictions of all seven coefficients of this edge (1/8 quantization steps)
            Arr<Arr<i32, 7>, 8> pr{};
            usize pcls = std::min<usize>(ci, 2);
            const Arr<bool, 7> avail = {has_n, has_n, has_n, has_s, !luma, has_cc, has_n || has_s};
            Arr<std::pair<i32, i32>, 8> bl{};
            u32 npred = 0;
            u32 spred = 0;
            for (usize i = 1; i < 8; i++) {
                usize n = idx(i);
                std::pair<i32, i32> p12 = has_n ? this->edge_pred(cur, nb, edge, i, q) : std::pair<i32, i32>(0, 0);
                i32 p1 = p12.first, p2 = p12.second;
                usize ei = (ucls * 2 + edge) * 8 + i;
                const Arr<f64, 44> x = ls_input(this->els_feats[ei], {&a, &l, &al, &ar, &cur}, q, lc, cc);
                i32 pls = ls_round(this->els[ei].predict(x) * 8.0 / (f64)q[n]);
                pr[i] = {p1, p2, 8 * (i32)nb[n], 8 * (i32)side[n], pc8[n], pr8[n], pls};
                bl[i] = blend(pr[i], avail, this->edge_err[(pcls * 2 + edge) * 8 + i]);
                npred += (u32)(uabs32(bl[i].first) >= 4);
                spred += uabs32(bl[i].first) >> 3;
            }
            u32 cnt_true = 0;
            for (usize i = 1; i < 8; i++) {
                cnt_true += (u32)(cur[idx(i)] != 0);
            }
            u32 nb_cnt;
            if (has_n) {
                u32 c = 0;
                for (usize i = 1; i < 8; i++) {
                    c += (u32)(nb[idx(i)] != 0);
                }
                nb_cnt = c;
            } else {
                nb_cnt = 0;
            }
            u32 cnt;
            if (ac_on) {
                const Arr<u32, 5> hs = {
                    hash2(100 + (u32)edge, (nzb(nz77) << 8) | (nb_cnt << 4) | ((u32)has_n << 1) | cls),
                    hash2(110 + (u32)edge, (npred << 8) | (mb(spred) << 2) | cls),
                    hash2(120 + (u32)edge, (nb_cnt << 8) | (npred << 4) | cls),
                    hash2(130 + (u32)edge, (nze_total << 8) | (nzb(nz77) << 2) | cls),
                    hash2(140 + (u32)edge, (mb(act) << 8) | (npred << 3) | cls),
                };
                cnt = this->count(coder, cnt_true, hs, 7, 4 + edge * 2 + ucls, 24 + edge * 4 + (usize)std::min<u32>(npred, 3));
            } else {
                cnt = 0;
            }
            nze_total += cnt;
            u32 left = cnt;
            const Arr<u8, 14> ea_blk = has_a ? this->planes[ci].eerr[bi - w] : Arr<u8, 14>{};
            const Arr<u8, 14> el_blk = has_l ? this->planes[ci].eerr[bi - 1] : Arr<u8, 14>{};
            for (usize i = 1; i < 8; i++) {
                usize n = idx(i);
                if (left == 0) {
                    cur[n] = 0;
                    continue;
                }
                i32 p1 = pr[i][0], p2 = pr[i][1], pn = pr[i][2], ps = pr[i][3], pc = pr[i][4], pcc = pr[i][5];
                i32 px = has_cc ? pcc : pc;
                i32 pbl = bl[i].first, econf = bl[i].second;
                i32 vn = (i32)nb[n];
                u32 k = (u32)M_ZZ[n];
                i32 inner = edge == 0 ? (i32)cur[n + 8] : (i32)cur[n + 1];
                u32 conf = std::min<u32>(mb((u32)(econf >> 5)), 7);
                u32 lconf = std::min<u32>(mb((u32)ea_blk[edge * 7 + i - 1] + (u32)el_blk[edge * 7 + i - 1]), 15);
                const Arr<u32, NCTX> hs = {
                    hash2(200 + k, (pb(pbl) << 8) | (conf << 4) | (std::min<u32>(left, 7) << 1) | cls),
                    hash2(210 + k, (pb(p2) << 8) | (pb(p1) << 2) | cls),
                    hash2(220 + k, (pb(pbl) << 8) | (mb(uabs32(inner)) << 2) | cls),
                    hash2(230 + k, (pb(pn) << 8) | (pb(ps) << 2) | cls),
                    hash2(240 + k, (nzb(nz77) << 8) | (cnt << 4) | (left << 1) | cls),
                    hash2(250 + k, (pb(pbl) << 8) | (lconf << 2) | cls),
                    hash2(260 + k, luma ? ((pb(pbl) << 6) | (mb(act) << 1)) : ((pb(px) << 8) | (pb(pbl) << 2) | 1u)),
                    hash2(270 + k, ((u32)(clip(r8(pbl), 15) + 16) << 8) | (conf << 4) | (std::min<u32>(left, 7) << 1) | cls),
                    hash2(280 + k, ((u32)(clip(vn, 8) + 8) << 12) | ((u32)(clip(inner, 8) + 8) << 6) | cls),
                    hash2(290 + k, ((u32)(clip(pbl >> 2, 63) + 64) << 2) | cls),
                    hash2(300 + k, (lconf << 4) | (conf << 1) | cls),
                    hash2(310 + k, ((u32)(clip(r8(p1), 15) + 16) << 8) | ((u32)(clip(r8(p2), 15) + 16) << 2) | cls),
                    hash2(320 + k, (pb(pbl) << 10) | (mb(edge == 0 ? act_a : act_l) << 4) | (std::min<u32>(left, 7) << 1) | cls),
                    hash2(330 + k, (pb(pn) << 10) | (pb(pbl) << 4) | (std::min<u32>(left, 7) << 1) | cls),
                    hash2(340 + k, ((u32)(clip(vn, 8) + 8) << 10) | (pb(pbl) << 4) | cls),
                    hash2(350 + k, (mb(act) << 10) | (conf << 6) | (nzb(nz77) << 2) | cls),
                };
                for (usize j = 0; j < NCTX; j++) {
                    this->tabs[j].set(hs[j]);
                }
                this->sel = {(1 + edge) * 2 + ucls, (usize)k * 2 + ucls, 48 + (usize)pb(pbl) / 2};
                this->actx = {128 + (usize)pb(pbl) * 2 + ucls, 256 + (usize)pb(pbl) * 4 + std::min<usize>((usize)conf, 3)};
                i32 pc_ = pr[i][6];
                this->pred8 = pc_;
                this->spred8 = pc_;
                this->pmu8 = pc_;
                this->ps8 = std::max<i32>(econf * 12 / 64, 2);
                this->dyn_base = PART_EDGE * SLOTS * DYN_B * DYN_C + (usize)conf;
                i32 val = this->value(coder, (i32)cur[n], left != 8 - (u32)i);
                cur[n] = (i16)val;
                if (val != 0) {
                    left -= 1;
                    act += uabs32(val);
                }
            }
            for (usize i = 1; i < 8; i++) {
                usize n = idx(i);
                this->els[(ucls * 2 + edge) * 8 + i].update((f64)((i32)cur[n] * q[n]));
            }
            // learn the predictors' errors and record this block's prediction errors
            SliceMut<Arr<i32, 7>> errs = SliceMut<Arr<i32, 7>>(this->edge_err).subspan((pcls * 2 + edge) * 8, 8);
            for (usize i = 1; i < 8; i++) {
                i32 v8 = 8 * (i32)cur[idx(i)];
                for (usize j = 0; j < 7; j++) {
                    if (avail[j]) {
                        track(errs[i][j], v8 - pr[i][j]);
                    }
                }
                eerr[edge * 7 + i - 1] = (u8)std::min<u32>(uabs32(v8 - bl[i].first) >> 3, 255);
            }
        }

        // ---- 4. DC from the neighbours' boundary pixels and this block's AC
        const Arr<i32, 64> pix0 = this->idct(cur, q, false);
        i32 q0 = q[0];
        Arr<i32, 6> dp{};
        Arr<bool, 6> dav{};
        if (has_a) {
            const Arr<i16, 32> ba = this->planes[ci].border[bi - w];
            i64 sg = 0, s0 = 0;
            for (usize x = 0; x < 8; x++) {
                i64 a7 = (i64)ba[x], a6 = (i64)ba[8 + x];
                i64 c0 = (i64)pix0[x], c1 = (i64)pix0[8 + x];
                sg += (3 * a7 - a6) - (3 * c0 - c1);
                s0 += a7 - c0;
            }
            dp[0] = (i32)(sg / (2 * (i64)q0));
            dp[2] = (i32)(s0 / (i64)q0);
            dav[0] = true;
            dav[2] = true;
        }
        if (has_l) {
            const Arr<i16, 32> bl = this->planes[ci].border[bi - 1];
            i64 sg = 0, s0 = 0;
            for (usize y = 0; y < 8; y++) {
                i64 l7 = (i64)bl[16 + y], l6 = (i64)bl[24 + y];
                i64 c0 = (i64)pix0[y * 8], c1 = (i64)pix0[y * 8 + 1];
                sg += (3 * l7 - l6) - (3 * c0 - c1);
                s0 += l7 - c0;
            }
            dp[1] = (i32)(sg / (2 * (i64)q0));
            dp[3] = (i32)(s0 / (i64)q0);
            dav[1] = true;
            dav[3] = true;
        }
        if (has_a || has_l) {
            i32 da = (i32)a[0], dl = (i32)l[0], dal = (i32)al[0];
            i32 d;
            if (has_a && has_l) {
                i32 mx = std::max<i32>(da, dl), mn = std::min<i32>(da, dl);
                i32 g = da + dl - dal;
                d = std::clamp<i32>(g, mn, mx);
            } else if (has_a) {
                d = da;
            } else {
                d = dl;
            }
            dp[4] = 8 * d;
            dav[4] = true;
        }
        if (has_a || has_l) {
            i32 b0 = blend(Slice<i32>(dp).subspan(0, 5), Slice<bool>(dav).subspan(0, 5), Slice<i32>(this->dc_err[ucls]).subspan(0, 5)).first;
            auto f = [b0](bool avail, i32 v) -> f64 { return avail ? (f64)v : (f64)b0; };
            const Arr<f64, 10> x = {
                f(dav[0], dp[0]),
                f(dav[1], dp[1]),
                f(dav[2], dp[2]),
                f(dav[3], dp[3]),
                f(dav[4], dp[4]),
                f(has_a, 8 * (i32)a[0]),
                f(has_l, 8 * (i32)l[0]),
                f(has_a && has_l, 8 * (i32)al[0]),
                f(has_a && bx + 1 < w, 8 * (i32)ar[0]),
                64.0,
            };
            f64 pr = this->dls[ucls].predict(x);
            dp[5] = std::isfinite(pr) ? (i32)std::clamp<f64>(std::round(pr), -1e7, 1e7) : b0;
            dav[5] = true;
        }
        const std::pair<i32, i32> pe = blend(dp, dav, this->dc_err[ucls]);
        i32 pdc = pe.first, econf = pe.second;
        i32 pred_dc = r8(pdc);
        i32 mx = std::numeric_limits<i32>::min(), mn = std::numeric_limits<i32>::max();
        for (usize j = 0; j < 4; j++) {
            if (dav[j]) {
                mx = std::max<i32>(mx, dp[j]);
                mn = std::min<i32>(mn, dp[j]);
            }
        }
        u32 spread = mx >= mn ? (u32)((mx - mn) >> 3) : 0u;
        i32 dcv;
        if (dc_on) {
            i32 ra = has_a ? (i32)this->planes[ci].dcres[bi - w] : 0;
            i32 rl = has_l ? (i32)this->planes[ci].dcres[bi - 1] : 0;
            u32 ctxr = mb(uabs32(ra) + uabs32(rl));
            u32 conf = std::min<u32>(mb((u32)(econf >> 5)), 15);
            u32 navail = 0;
            for (bool av : dav) {
                navail += (u32)av;
            }
            const Arr<u32, NCTX> hs = {
                hash2(400, (mb(spread) << 8) | (conf << 3) | (std::min<u32>(navail, 3) << 1) | cls),
                hash2(401, (ctxr << 8) | (conf << 2) | cls),
                hash2(402, (mb(spread) << 8) | (ctxr << 2) | cls),
                hash2(403, ((u32)(clip(ra, 8) + 8) << 8) | ((u32)(clip(rl, 8) + 8) << 2) | cls),
                hash2(404, (nzb(nz77) << 8) | (nze_total << 2) | cls),
                hash2(405, (mb(act) << 6) | (mb(spread) << 2) | cls),
                hash2(406, luma ? (conf << 1) : ((mb(lact) << 6) | (conf << 1) | 1u)),
                hash2(407, ((u32)(pdc - 8 * pred_dc + 4) << 6) | (conf << 2) | cls),
                hash2(408, ((u32)(clip(r8(dp[4]) - pred_dc, 15) + 16) << 6) | (conf << 2) | cls),
                hash2(409, ((u32)(clip(r8(dp[2]) - pred_dc, 15) + 16) << 8) | ((u32)(clip(r8(dp[3]) - pred_dc, 15) + 16) << 2) | cls),
                hash2(410, ((u32)(clip(r8(dp[0]) - pred_dc, 15) + 16) << 8) | ((u32)(clip(r8(dp[1]) - pred_dc, 15) + 16) << 2) | cls),
                hash2(411, (mb(spread) << 2) | cls),
                hash2(412, (mb(act_a + act_l) << 8) | (conf << 2) | cls),
                hash2(413, (mb(spread) << 8) | (nzb(nz77) << 4) | cls),
                hash2(414, ((u32)(pdc - 8 * pred_dc + 4) << 8) | (mb(spread) << 2) | cls),
                hash2(415, (ctxr << 8) | (mb(act) << 2) | cls),
            };
            for (usize j = 0; j < NCTX; j++) {
                this->tabs[j].set(hs[j]);
            }
            this->sel = {6 + ucls, 128 + ucls, 64 + (usize)mb(spread)};
            this->actx = {192 + ucls * 16 + (usize)conf, 384 + (usize)ctxr * 2 + ucls};
            this->pred8 = pdc - 8 * pred_dc;
            this->spred8 = this->pred8;
            this->pmu8 = pdc - 8 * pred_dc;
            this->ps8 = std::max<i32>(econf * 12 / 64, 2);
            this->dyn_base = PART_DC * SLOTS * DYN_B * DYN_C + std::min<usize>((usize)conf, 7);
            i32 r = this->value(coder, (i32)cur[0] - pred_dc, true);
            i32 v = pred_dc + r;
            this->planes[ci].dcres[bi] = (i16)std::clamp<i32>(r, -32767, 32767);
            i32 v8 = 8 * v;
            for (usize j = 0; j < 6; j++) {
                if (dav[j]) {
                    track(this->dc_err[ucls][j], v8 - dp[j]);
                }
            }
            if (dav[5]) {
                this->dls[ucls].update((f64)v8);
            }
            dcv = v;
        } else {
            dcv = (i32)cur[0];
        }
        cur[0] = (i16)dcv;

        // ---- store
        Plane& pl = this->planes[ci];
        pl.nz77[bi] = (u8)nz77;
        pl.nze[bi] = (u8)nze_total;
        pl.eerr[bi] = eerr;
        i32 dc8 = dcv * q0;
        Arr<i16, 32> bd{};
        for (usize i = 0; i < 8; i++) {
            bd[i] = (i16)std::clamp<i32>(pix0[56 + i] + dc8, -32768, 32767);
            bd[8 + i] = (i16)std::clamp<i32>(pix0[48 + i] + dc8, -32768, 32767);
            bd[16 + i] = (i16)std::clamp<i32>(pix0[i * 8 + 7] + dc8, -32768, 32767);
            bd[24 + i] = (i16)std::clamp<i32>(pix0[i * 8 + 6] + dc8, -32768, 32767);
        }
        pl.border[bi] = bd;
        u64 mask = 0;
        for (usize k = 0; k < 64; k++) {
            usize n = NATURAL[k];
            mask |= (u64)(cur[n] != 0) << k;
        }
        pl.mask[bi] = mask;
        pl.act[bi] = (u16)std::min<u32>(act, 65535);
        if (!pl.pix.empty()) {
            Arr<i16, 64>& px = pl.pix[bi];
            for (usize i = 0; i < 64; i++) {
                px[i] = (i16)std::clamp<i32>(pix0[i] + dc8, -32768, 32767);
            }
        }
        if (!luma) {
            // this block's contribution to the scales of later blocks
            Arr<i64, 4> sums{};
            for (usize n = 1; n < 64; n++) {
                i64 c = (i64)cur[n] * (i64)q[n];
                sums[0] += (c * lc[n]) >> 4;
                sums[1] += (lc[n] * lc[n]) >> 4;
                sums[2] += (c * cc[n]) >> 4;
                sums[3] += (cc[n] * cc[n]) >> 4;
            }
            pl.cfl[bi] = sums;
            Arr<i64, 4>& g = this->gcfl[ci];
            for (usize j = 0; j < 4; j++) {
                g[j] += sums[j] - (g[j] >> 4);
            }
        }
        std::memcpy(plane.data() + bi * 64, cur.data(), 64 * sizeof(i16));
    }

    /// Forward DCT of 8x8 pixels (x8 units) into dequantized coefficient units.
    Arr<i64, 64> fdct(const Arr<i32, 64>& px) const {
        const Arr<Arr<i32, 8>, 8>& b = this->b;
        Arr<i64, 64> tmp{};
        for (usize y = 0; y < 8; y++) {
            for (usize u = 0; u < 8; u++) {
                i64 s = 0;
                for (usize x = 0; x < 8; x++) {
                    s += (i64)b[x][u] * (i64)px[y * 8 + x];
                }
                tmp[y * 8 + u] = s;
            }
        }
        Arr<i64, 64> out{};
        for (usize v = 0; v < 8; v++) {
            for (usize u = 0; u < 8; u++) {
                i64 s = 0;
                for (usize y = 0; y < 8; y++) {
                    s += (i64)b[y][v] * tmp[y * 8 + u];
                }
                out[v * 8 + u] = (s + ((i64)1 << 28)) >> 29;
            }
        }
        return out;
    }

    /// Predictions of edge coefficient `i` (row 0 if `edge == 0`, else column 0) of `cur` from
    /// neighbour `nb`, in 1/8 of the quantization step: plain continuity at the boundary, and
    /// continuity of linearly extrapolated values.
    std::pair<i32, i32> edge_pred(const Arr<i16, 64>& cur, const Arr<i16, 64>& nb, usize edge, usize i, const Arr<i32, 64>& q) const {
        const Arr<Arr<i32, 8>, 8>& b = this->b;
        auto at = [edge, &q](const Arr<i16, 64>& blk, usize f, usize g) -> i64 {
            // coefficient with frequency f along the edge and g across it
            usize n = edge == 0 ? g * 8 + f : f * 8 + g;
            return (i64)blk[n] * (i64)q[n];
        };
        i64 nb7 = 0;
        i64 nb6 = 0;
        i64 c0 = 0;
        i64 c1 = 0;
        for (usize g = 0; g < 8; g++) {
            i64 nv = at(nb, i, g);
            nb7 += (i64)b[7][g] * nv;
            nb6 += (i64)b[6][g] * nv;
            if (g > 0) {
                i64 cv = at(cur, i, g);
                c0 += (i64)b[0][g] * cv;
                c1 += (i64)b[1][g] * cv;
            }
        }
        usize n0 = edge == 0 ? i : i * 8;
        i64 den = (i64)b[0][0] * (i64)q[n0];
        i64 p1 = (nb7 - c0) * 8 / den;
        i64 ext_nb = nb7 + (nb7 - nb6) / 2;
        i64 ext_c = c0 + (c0 - c1) / 2;
        i64 p2 = (ext_nb - ext_c) * 8 / den;
        return {(i32)std::clamp<i64>(p1, (i64)-1 << 20, (i64)1 << 20), (i32)std::clamp<i64>(p2, (i64)-1 << 20, (i64)1 << 20)};
    }

    /// Dequantized inverse DCT, in 1/8 pixel units, with or without DC.
    Arr<i32, 64> idct(const Arr<i16, 64>& blk, const Arr<i32, 64>& q, bool with_dc) const {
        const Arr<Arr<i32, 8>, 8>& b = this->b;
        Arr<i64, 64> tmp{};
        for (usize v = 0; v < 8; v++) {
            for (usize x = 0; x < 8; x++) {
                i64 s = 0;
                for (usize u = 0; u < 8; u++) {
                    usize n = v * 8 + u;
                    if (n == 0 && !with_dc) {
                        continue;
                    }
                    s += (i64)b[x][u] * ((i64)blk[n] * (i64)q[n]);
                }
                tmp[v * 8 + x] = s;
            }
        }
        Arr<i32, 64> out{};
        for (usize y = 0; y < 8; y++) {
            for (usize x = 0; x < 8; x++) {
                i64 s = 0;
                for (usize v = 0; v < 8; v++) {
                    s += (i64)b[y][v] * tmp[v * 8 + x];
                }
                out[y * 8 + x] = (i32)std::clamp<i64>((s + ((i64)1 << 22)) >> 23, -((i64)1 << 24), (i64)1 << 24);
            }
        }
        return out;
    }
};

}  // namespace kj
