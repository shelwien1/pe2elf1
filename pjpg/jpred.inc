// jpred.inc -- the coefficient model's predictors (PLAN.md 7.6), as
// komla-jpeg -3 has them: the zigzag tables, the blend of predictions by
// their errors, the DCT and the edge predictions across a block boundary,
// and the least-squares fits' features. All integer. (The quantizers are
// in jfam.inc. Included by pjpg.inc, inside namespace pj.)

// zigzag position of each natural index; the natural indices of the 7x7
// interior (u >= 1, v >= 1) in zigzag order
struct jz_tabs {
  u8 zz[64];
  u8 inter[49];
  u64 rest[50];  // the bits (natural index) of inter[j] to inter[48]
  jz_tabs() {
    int j = 0;
    for (int k = 0; k < 64; k++) {
      int n = (int)jpeg_natural_order[k];
      zz[n] = (u8)k;
    }
    for (int k = 0; k < 64; k++) {
      int n = (int)jpeg_natural_order[k];
      if (n % 8 && n / 8) inter[j++] = (u8)n;
    }
    rest[49] = 0;
    for (int i = 48; i >= 0; i--) rest[i] = rest[i + 1] | (u64)1 << inter[i];
  }
};
static const jz_tabs jz;
// a block's nonzero coefficients as bits by natural index
static INLINE u64 j_nzbits(const short* b) {
#ifdef PJPG_AVX2
  // (as jwrite.inc's w_nat(): the lanes' order mended after the packs)
  const __m256i z = _mm256_setzero_si256();
  __m256i e[4];
  for (int i = 0; i < 4; i++) e[i] = _mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i*)(b + 16 * i)), z);
  const u64 lo = (u32)_mm256_movemask_epi8(_mm256_permute4x64_epi64(_mm256_packs_epi16(e[0], e[1]), 0xD8));
  const u64 hi = (u32)_mm256_movemask_epi8(_mm256_permute4x64_epi64(_mm256_packs_epi16(e[2], e[3]), 0xD8));
  return ~(lo | hi << 32);
#else
  u64 m = 0;
  for (int n = 0; n < 64; n++) m |= (u64)(b[n] != 0) << n;
  return m;
#endif
}
// a block's nonzero coefficients as bits by zigzag index
static INLINE u64 j_nzbits_zz(const short* b) {
#ifdef PJPG_AVX2
  const u64 m = j_nzbits(b);
  u64 z = 0;
  for (int j = 0; j < 8; j++) z |= pj_zz.t[j][(u8)(m >> 8 * j)];
  return z;
#else
  u64 m = 0;
  for (int k = 0; k < 64; k++) m |= (u64)(b[jpeg_natural_order[k]] != 0) << k;
  return m;
#endif
}
// the sum of a block's coefficients' magnitudes but the first's
static INLINE u32 j_abssum63(const short* b) {
#ifdef PJPG_AVX2
  // (each magnitude unsigned 16-bit, its two bytes summed apart: 32768 too)
  const __m256i one = _mm256_set1_epi16(1), lo8 = _mm256_set1_epi16(0xFF);
  __m256i sl = _mm256_setzero_si256(), sh = sl;
  for (int i = 0; i < 4; i++) {
    const __m256i a = _mm256_abs_epi16(_mm256_loadu_si256((const __m256i*)(b + 16 * i)));
    sl = _mm256_add_epi32(sl, _mm256_madd_epi16(_mm256_and_si256(a, lo8), one));
    sh = _mm256_add_epi32(sh, _mm256_madd_epi16(_mm256_srli_epi16(a, 8), one));
  }
  const __m256i t = _mm256_add_epi32(sl, _mm256_slli_epi32(sh, 8));
  __m128i h = _mm_add_epi32(_mm256_castsi256_si128(t), _mm256_extracti128_si256(t, 1));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  return (u32)_mm_cvtsi128_si32(h) - q_abs(b[0]);
#else
  u32 s = 0;
  for (int k = 1; k < 64; k++) s += q_abs(b[k]);
  return s;
#endif
}
// a block's coefficients where m has a bit (natural index) made 0
static INLINE void j_zero_bits(short* b, u64 m) {
#ifdef PJPG_AVX2
  const __m256i bit = _mm256_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, -32768);
  for (int i = 0; i < 4; i++) {
    const __m256i g = _mm256_set1_epi16((short)(u16)(m >> 16 * i));
    __m256i* const p = (__m256i*)(b + 16 * i);
    _mm256_storeu_si256(p, _mm256_andnot_si256(_mm256_cmpeq_epi16(_mm256_and_si256(g, bit), bit), _mm256_loadu_si256(p)));
  }
#else
  for (int n = 0; n < 64; n++)
    if (m >> n & 1) b[n] = 0;
#endif
}

// the blend of the available predictions, by weights 1/err^2; its
// expected error (the errors' units)
struct jblend {
  i32 p, e;
};
// a prediction's weight, 2^40 / (err^2 + 16) (err >= 1): from a table where
// err is under 2^12, as nearly all are (a 64-bit division costs more)
struct jw_tab {
  u64 w[4096];
  constexpr jw_tab() : w() {
    for (u64 e = 1; e < 4096; e++) w[e] = ((u64)1 << 40) / (e * e + 16);
  }
};
static constexpr jw_tab jwt{};
static INLINE i64 j_weight(i64 e) { return e < 4096 ? (i64)jwt.w[e] : ((i64)1 << 40) / (e * e + 16); }
static INLINE jblend j_blend(const i32* preds, const bool* avail, const i32* errs, int n) {
  i64 ws = 0, wp = 0, we = 0;
  for (int j = 0; j < n; j++) {
    if (!avail[j]) continue;
    i64 e = errs[j] > 1 ? errs[j] : 1;
    i64 w = j_weight(e);
    ws += w, wp += w * (i64)preds[j], we += w * e;
  }
  if (!ws) return {0, 1 << 12};
  return {(i32)(wp / ws), (i32)(we / ws)};
}
// version 42: the prediction weighted by j_blend()'s weights squared (each
// w >> s squared, s leaving the largest about 16 bits, from the least
// error); the error j_blend()'s, plus twice its prediction's distance from
// this one
static INLINE jblend j_blend4(const i32* preds, const bool* avail, const i32* errs, int n) {
  i32 em = INT32_MAX;
  for (int j = 0; j < n; j++) {
    const i32 e = avail[j] ? errs[j] : INT32_MAX;
    em = e < em ? e : em;
  }
  em = em > 1 ? em : 1;
  const int L = 32 - __builtin_clz((u32)em), s = 26 - 2 * L > 0 ? 26 - 2 * L : 0;
  i64 ws = 0, wp = 0, we = 0, vs = 0, vp = 0;
  for (int j = 0; j < n; j++) {
    if (!avail[j]) continue;
    i64 e = errs[j] > 1 ? errs[j] : 1;
    i64 w = j_weight(e), v = w >> s;
    v *= v;
    ws += w, wp += w * (i64)preds[j], we += w * e;
    vs += v, vp += v * (i64)preds[j];
  }
  if (!ws) return {0, 1 << 12};  // (vs > 0 then: the least error's v at least 2^11)
  const i32 p = (i32)(vp / vs), d = p - (i32)(wp / ws);
  return {p, (i32)(we / ws) + 2 * (d < 0 ? -d : d)};
}
// a predictor's error, tracked (4x its absolute error in 1/8 steps)
static INLINE void j_track(i32& err, i32 e8) {
  u32 a = q_abs(e8);
  i32 target = 4 * (i32)(a < (1u << 20) ? a : (1u << 20));
  err += (target - err) >> 4;
}
// version 40 (JModel::code_block()): a prediction's error at the blocks
// around (JLocErr, + 1; 0 none) -- above and to the left weighing 2,
// above-left and above-right 1 -- their mean; g (the error tracked over
// the image) if none has one
// (the errors are at most 2^22 + 1, the sum s < 2^26: s / k as s times
// ceil(2^32 / k), shifted right 32, exactly)
static const u64 j_loc_rcp[8] = {0, (u64)1 << 32, (u64)1 << 31, 0x55555556, (u64)1 << 30, 0x33333334, 0x2AAAAAAB, 0};
static INLINE i32 j_loc_mean(i32 ea, i32 el, i32 eq, i32 er, i32 g) {
  u32 s = 0, k = 0;
  if (ea) s += 2 * (u32)(ea - 1), k += 2;
  if (el) s += 2 * (u32)(el - 1), k += 2;
  if (eq) s += (u32)(eq - 1), k++;
  if (er) s += (u32)(er - 1), k++;
  return k ? (i32)((s * j_loc_rcp[k]) >> 32) : g;
}
// eight at once (rows of 8 of JLocErr; null none), the means into m, and
// the means of those and g into e (the blend's errors)
static INLINE void j_loc_mean8(const i32* a, const i32* l, const i32* q, const i32* r, const i32* g, i32* m, i32* e) {
#ifdef PJPG_AVX2
  const __m256i z = _mm256_setzero_si256();
  __m256i s = z, k = z;
  auto add = [&](const i32* p, int sh) {
    if (!p) return;
    const __m256i v = _mm256_loadu_si256((const __m256i*)p), h = _mm256_cmpgt_epi32(v, z);
    s = _mm256_add_epi32(s, _mm256_and_si256(_mm256_slli_epi32(_mm256_sub_epi32(v, _mm256_set1_epi32(1)), sh), h));
    k = _mm256_add_epi32(k, _mm256_and_si256(_mm256_set1_epi32(1 << sh), h));
  };
  add(a, 1), add(l, 1), add(q, 0), add(r, 0);
  const __m256i rc = _mm256_setr_epi32(0, 0, 1 << 31, 0x55555556, 1 << 30, 0x33333334, 0x2AAAAAAB, 0);
  const __m256i R = _mm256_permutevar8x32_epi32(rc, k);
  const __m256i qe = _mm256_srli_epi64(_mm256_mul_epu32(s, R), 32);
  const __m256i qo = _mm256_mul_epu32(_mm256_srli_epi64(s, 32), _mm256_srli_epi64(R, 32));
  __m256i d = _mm256_blend_epi32(qe, qo, 0xAA);
  d = _mm256_blendv_epi8(d, s, _mm256_cmpeq_epi32(k, _mm256_set1_epi32(1)));
  const __m256i vg = _mm256_loadu_si256((const __m256i*)g);
  d = _mm256_blendv_epi8(d, vg, _mm256_cmpeq_epi32(k, z));
  _mm256_storeu_si256((__m256i*)m, d);
  _mm256_storeu_si256((__m256i*)e, _mm256_srli_epi32(_mm256_add_epi32(vg, d), 1));
#else
  for (int j = 0; j < 8; j++) m[j] = j_loc_mean(a ? a[j] : 0, l ? l[j] : 0, q ? q[j] : 0, r ? r[j] : 0, g[j]), e[j] = (g[j] + m[j]) >> 1;
#endif
}
// and this block's, kept for the blocks after: that mean m half way to its
// own error (as j_track()'s target), + 1
static INLINE i32 j_loc_keep(i32 m, i32 e8) {
  u32 a = q_abs(e8);
  i32 target = 4 * (i32)(a < (1u << 20) ? a : (1u << 20));
  return m + ((target - m) >> 1) + 1;
}
// version 41: an expected error e scaled by the block's errors so far over
// those expected of them (sums a, x), with e weighted w as the prior
static INLINE i32 j_loc_scale(i32 e, i64 a, i64 x, int w) {
  return e > 0 ? (i32)q_clamp<i64>((i64)e * (a + (i64)w * e) / (x + (i64)w * e), 0, (i64)1 << 24) : e;
}
// eight at once: of the value v8 and the predictions p, where av (-1; 0
// elsewhere)
static INLINE void j_loc_keep8(const i32* m, i32 v8, const i32* p, const i32* av, i32* out) {
#ifdef PJPG_AVX2
  const __m256i a = _mm256_min_epu32(_mm256_abs_epi32(_mm256_sub_epi32(_mm256_set1_epi32(v8), _mm256_loadu_si256((const __m256i*)p))), _mm256_set1_epi32(1 << 20));
  const __m256i vm = _mm256_loadu_si256((const __m256i*)m);
  const __m256i k = _mm256_add_epi32(_mm256_add_epi32(vm, _mm256_srai_epi32(_mm256_sub_epi32(_mm256_slli_epi32(a, 2), vm), 1)), _mm256_set1_epi32(1));
  _mm256_storeu_si256((__m256i*)out, _mm256_and_si256(k, _mm256_loadu_si256((const __m256i*)av)));
#else
  for (int j = 0; j < 8; j++) out[j] = av[j] ? j_loc_keep(m[j], v8 - p[j]) : 0;
#endif
}

// the DCT basis B[x][u] = C(u)/2 cos((2x + 1) u pi/16) 2^13
#define JB(x, u) pj_dctb[(x) * 8 + (u)]

#ifdef PJPG_AVX2
// the basis in pairs of 16-bit lanes, [p][u]: JB(2p, u) low, JB(2p + 1, u)
// high (j_fdct16())
struct j_fdct_k_t {
  alignas(32) i32 t[4][8];
  j_fdct_k_t() {
    for (int p = 0; p < 4; p++)
      for (int u = 0; u < 8; u++) t[p][u] = (i32)(((u32)(u16)JB(2 * p, u)) | ((u32)(u16)JB(2 * p + 1, u) << 16));
  }
};
static const j_fdct_k_t j_fdct_k;
// j_fdct() where every pixel is within 16 bits (else false), exactly, in
// 32-bit lanes by _mm256_madd_epi16: a row's sums over x tmp (|JB| <
// 2^12: 8 2^15 4017 < 2^30), split into th 2^16 + tl (tl in -2^15..2^15-1,
// |th| <= 2^14), the sums over y of JB times th and tl under 2^29 and 2^30;
// then (s + 2^28) >> 29 = (Sh + (Sl + 2^28) >> 16) >> 13
static INLINE bool j_fdct16(const i32* px, i64* out) {
  __m256i row[8], hi = _mm256_set1_epi32(-32768), lo = _mm256_set1_epi32(32767);
  for (int y = 0; y < 8; y++) {
    row[y] = _mm256_loadu_si256((const __m256i*)(px + y * 8));
    hi = _mm256_max_epi32(hi, row[y]), lo = _mm256_min_epi32(lo, row[y]);
  }
  const __m256i out16 = _mm256_or_si256(_mm256_cmpgt_epi32(hi, _mm256_set1_epi32(32767)), _mm256_cmpgt_epi32(_mm256_set1_epi32(-32768), lo));
  if (!_mm256_testz_si256(out16, out16)) return false;
  __m256i K[4];
  for (int p = 0; p < 4; p++) K[p] = _mm256_load_si256((const __m256i*)j_fdct_k.t[p]);
  __m256i t[8];
  for (int y = 0; y < 8; y++) {
    // (the row's 16-bit pairs, each broadcast)
    const __m256i r = _mm256_castsi128_si256(_mm_packs_epi32(_mm256_castsi256_si128(row[y]), _mm256_extracti128_si256(row[y], 1)));
    __m256i s = _mm256_madd_epi16(_mm256_permutevar8x32_epi32(r, _mm256_setzero_si256()), K[0]);
    for (int p = 1; p < 4; p++) s = _mm256_add_epi32(s, _mm256_madd_epi16(_mm256_permutevar8x32_epi32(r, _mm256_set1_epi32(p)), K[p]));
    t[y] = s;
  }
  // rows 2p and 2p + 1 in pairs of 16-bit lanes: tl, th
  __m256i pl[4], ph[4];
  const __m256i h15 = _mm256_set1_epi32(1 << 15);
  for (int p = 0; p < 4; p++) {
    const __m256i a = t[2 * p], b = t[2 * p + 1];
    pl[p] = _mm256_blend_epi16(a, _mm256_slli_epi32(b, 16), 0xAA);
    ph[p] = _mm256_blend_epi16(_mm256_srai_epi32(_mm256_add_epi32(a, h15), 16), _mm256_add_epi32(b, h15), 0xAA);
  }
  const __m256i rnd = _mm256_set1_epi32(1 << 28);
  for (int v = 0; v < 8; v++) {
    __m256i sl = _mm256_setzero_si256(), sh = sl;
    for (int p = 0; p < 4; p++) {
      const __m256i b = _mm256_set1_epi32(j_fdct_k.t[p][v]);
      sl = _mm256_add_epi32(sl, _mm256_madd_epi16(pl[p], b));
      sh = _mm256_add_epi32(sh, _mm256_madd_epi16(ph[p], b));
    }
    const __m256i o = _mm256_srai_epi32(_mm256_add_epi32(sh, _mm256_srai_epi32(_mm256_add_epi32(sl, rnd), 16)), 13);
    _mm256_storeu_si256((__m256i*)(out + v * 8), _mm256_cvtepi32_epi64(_mm256_castsi256_si128(o)));
    _mm256_storeu_si256((__m256i*)(out + v * 8 + 4), _mm256_cvtepi32_epi64(_mm256_extracti128_si256(o, 1)));
  }
  return true;
}
#endif
// forward DCT of 8x8 pixels (1/8 units) into dequantized coefficients
// (the basis even in x for even u, odd for odd u: B[7 - x][u] = (-1)^u
// B[x][u], exactly; so each sum over x is one over x < 4 of the sums or
// differences of x and 7 - x, the same sum; pixels within 16 bits by
// j_fdct16(), the same coefficients)
static void j_fdct(const i32* px, i64* out) {
#ifdef PJPG_AVX2
  if (j_fdct16(px, out)) return;
#endif
  i64 tmp[64];
  for (int y = 0; y < 8; y++) {
    const i32* r = px + y * 8;
    i64 e[4], o[4];
    for (int x = 0; x < 4; x++) e[x] = (i64)r[x] + r[7 - x], o[x] = (i64)r[x] - r[7 - x];
    for (int u = 0; u < 8; u++) {
      const i64* a = u & 1 ? o : e;
      tmp[y * 8 + u] = JB(0, u) * a[0] + JB(1, u) * a[1] + JB(2, u) * a[2] + JB(3, u) * a[3];
    }
  }
  for (int u = 0; u < 8; u++) {
    i64 e[4], o[4];
    for (int y = 0; y < 4; y++) e[y] = tmp[y * 8 + u] + tmp[(7 - y) * 8 + u], o[y] = tmp[y * 8 + u] - tmp[(7 - y) * 8 + u];
    for (int v = 0; v < 8; v++) {
      const i64* a = v & 1 ? o : e;
      const i64 s = JB(0, v) * a[0] + JB(1, v) * a[1] + JB(2, v) * a[2] + JB(3, v) * a[3];
      out[v * 8 + u] = (s + ((i64)1 << 28)) >> 29;
    }
  }
}
// dequantized inverse DCT in 1/8 pixel units, without the DC
// (only the nonzero coefficients and rows: the sums are exact, so their
// order does not matter, and the AVX2 path gives the same pixels)
#ifdef PJPG_AVX2
// the basis in pairs of 16-bit lanes, [p][x]: JB(x, 2p) low, JB(x, 2p + 1)
// high (j_idct16())
struct j_idct_k_t {
  alignas(32) i32 t[4][8];
  j_idct_k_t() {
    for (int p = 0; p < 4; p++)
      for (int x = 0; x < 8; x++) t[p][x] = (i32)(((u32)(u16)JB(x, 2 * p)) | ((u32)(u16)JB(x, 2 * p + 1) << 16));
  }
};
static const j_idct_k_t j_idct_k;
// j_idct() where every |blk * q| is under 2^15 (c: those, rows of 8, the
// DC 0), exactly, in 32-bit lanes by _mm256_madd_epi16: a row's sums tmp
// under 2^30, split into th 2^16 + tl (tl in -2^15..2^15-1, th under
// 2^14), the sums of JB times th and tl under 2^29 and 2^30; then (s +
// 2^22) >> 23 = (Sh + (Sl + 2^22) >> 16) >> 7, under 2^23: no clamp
static INLINE void j_idct16(const __m256i* c, i32* out) {
  __m256i K[4];
  for (int p = 0; p < 4; p++) K[p] = _mm256_load_si256((const __m256i*)j_idct_k.t[p]);
  __m256i t[8];
  for (int v = 0; v < 8; v++) {
    if (_mm256_testz_si256(c[v], c[v])) {
      t[v] = _mm256_setzero_si256();
      continue;
    }
    // (the row's 16-bit pairs, each broadcast)
    const __m256i r = _mm256_castsi128_si256(_mm_packs_epi32(_mm256_castsi256_si128(c[v]), _mm256_extracti128_si256(c[v], 1)));
    __m256i s = _mm256_madd_epi16(_mm256_permutevar8x32_epi32(r, _mm256_setzero_si256()), K[0]);
    for (int p = 1; p < 4; p++) s = _mm256_add_epi32(s, _mm256_madd_epi16(_mm256_permutevar8x32_epi32(r, _mm256_set1_epi32(p)), K[p]));
    t[v] = s;
  }
  // rows 2p and 2p + 1 in pairs of 16-bit lanes: tl, th
  __m256i pl[4], ph[4];
  int kp[4], np = 0;
  const __m256i h15 = _mm256_set1_epi32(1 << 15);
  for (int p = 0; p < 4; p++) {
    const __m256i a = t[2 * p], b = t[2 * p + 1];
    if (_mm256_testz_si256(_mm256_or_si256(a, b), _mm256_or_si256(a, b))) continue;
    kp[np] = p;
    pl[np] = _mm256_blend_epi16(a, _mm256_slli_epi32(b, 16), 0xAA);
    ph[np] = _mm256_blend_epi16(_mm256_srai_epi32(_mm256_add_epi32(a, h15), 16), _mm256_add_epi32(b, h15), 0xAA);
    np++;
  }
  const __m256i rnd = _mm256_set1_epi32(1 << 22);
  for (int y = 0; y < 8; y++) {
    __m256i sl = _mm256_setzero_si256(), sh = sl;
    for (int k = 0; k < np; k++) {
      const __m256i b = _mm256_set1_epi32(j_idct_k.t[kp[k]][y]);
      sl = _mm256_add_epi32(sl, _mm256_madd_epi16(pl[k], b));
      sh = _mm256_add_epi32(sh, _mm256_madd_epi16(ph[k], b));
    }
    const __m256i o = _mm256_srai_epi32(_mm256_add_epi32(sh, _mm256_srai_epi32(_mm256_add_epi32(sl, rnd), 16)), 7);
    _mm256_storeu_si256((__m256i*)(out + y * 8), o);
  }
}
static void j_idct(const short* blk, const i32* q, i32* out) {
  {
    // (j_idct16() where every |blk * q| is under 2^15)
    __m256i c[8], m = _mm256_setzero_si256();
    for (int v = 0; v < 8; v++) {
      c[v] = _mm256_mullo_epi32(_mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(blk + v * 8))), _mm256_loadu_si256((const __m256i*)(q + v * 8)));
      if (!v) c[0] = _mm256_and_si256(c[0], _mm256_setr_epi32(0, -1, -1, -1, -1, -1, -1, -1));  // (not the DC)
      m = _mm256_or_si256(m, _mm256_abs_epi32(c[v]));
    }
    if (_mm256_testz_si256(m, _mm256_set1_epi32(~0x7FFF))) return j_idct16(c, out);
  }
  // |blk * q| < 2^31, |JB| < 2^12: a row's sums tmp below 2^46 in size,
  // split into hi = tmp >> 16 (signed, 32 bits) and lo = tmp & 0xFFFF
  __m256i hi[8][2], lo[8][2], bc[8][2];
  for (int u = 0; u < 8; u++)
    for (int h = 0; h < 2; h++) bc[u][h] = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(pj_dctbt + u * 8 + 4 * h)));
  int rv[8], nr = 0;
  const __m256i m16 = _mm256_set1_epi64x(0xFFFF);
  for (int v = 0; v < 8; v++) {
    __m256i t0 = _mm256_setzero_si256(), t1 = t0;
    bool any = false;
    for (int u = v ? 0 : 1; u < 8; u++)
      if (blk[v * 8 + u]) {
        __m256i c = _mm256_set1_epi64x((i64)blk[v * 8 + u] * q[v * 8 + u]);
        t0 = _mm256_add_epi64(t0, _mm256_mul_epi32(bc[u][0], c));
        t1 = _mm256_add_epi64(t1, _mm256_mul_epi32(bc[u][1], c));
        any = true;
      }
    if (!any) continue;
    hi[nr][0] = _mm256_srli_epi64(t0, 16), hi[nr][1] = _mm256_srli_epi64(t1, 16);
    lo[nr][0] = _mm256_and_si256(t0, m16), lo[nr][1] = _mm256_and_si256(t1, m16);
    rv[nr++] = v;
  }
  // out = clamp((s + 2^22) >> 23, +-2^24): s + 2^22 clamped to +-2^47,
  // offset by 2^47 so that the shift may be a logical one
  const __m256i amin = _mm256_set1_epi64x(-((i64)1 << 47)), amax = _mm256_set1_epi64x((i64)1 << 47);
  const __m256i rnd = _mm256_set1_epi64x((i64)1 << 22), off = _mm256_set1_epi64x((i64)1 << 24);
  const __m256i pk = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
  for (int y = 0; y < 8; y++) {
    __m256i r[2];
    for (int h = 0; h < 2; h++) {
      __m256i sh = _mm256_setzero_si256(), sl = sh;
      for (int k = 0; k < nr; k++) {
        __m256i b = _mm256_set1_epi64x(JB(y, rv[k]));
        sh = _mm256_add_epi64(sh, _mm256_mul_epi32(b, hi[k][h]));
        sl = _mm256_add_epi64(sl, _mm256_mul_epi32(b, lo[k][h]));
      }
      __m256i a = _mm256_add_epi64(_mm256_add_epi64(_mm256_slli_epi64(sh, 16), sl), rnd);
      a = _mm256_blendv_epi8(a, amin, _mm256_cmpgt_epi64(amin, a));
      a = _mm256_blendv_epi8(a, amax, _mm256_cmpgt_epi64(a, amax));
      a = _mm256_sub_epi64(_mm256_srli_epi64(_mm256_sub_epi64(a, amin), 23), off);
      r[h] = _mm256_permutevar8x32_epi32(a, pk);
    }
    _mm256_storeu_si256((__m256i*)(out + y * 8), _mm256_permute2x128_si256(r[0], r[1], 0x20));
  }
}
#else
static void j_idct(const short* blk, const i32* q, i32* out) {
  i64 tmp[64];
  int rv[8], nr = 0;
  for (int v = 0; v < 8; v++) {
    i64 c[8];
    int us[8], nc = 0;
    for (int u = v ? 0 : 1; u < 8; u++)
      if (blk[v * 8 + u]) us[nc] = u, c[nc++] = (i64)blk[v * 8 + u] * q[v * 8 + u];
    if (!nc) continue;
    rv[nr++] = v;
    for (int x = 0; x < 8; x++) {
      i64 s = 0;
      for (int k = 0; k < nc; k++) s += (i64)JB(x, us[k]) * c[k];
      tmp[v * 8 + x] = s;
    }
  }
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) {
      i64 s = 0;
      for (int k = 0; k < nr; k++) s += (i64)JB(y, rv[k]) * tmp[rv[k] * 8 + x];
      out[y * 8 + x] = (i32)q_clamp<i64>((s + ((i64)1 << 22)) >> 23, -((i64)1 << 24), (i64)1 << 24);
    }
}
#endif
// a / d by m = 2^64 / d + 1 (j_divm(); exact for a, d under 2^32: Lemire,
// Kaser and Kurz), a itself where m is 0 (d 1: a step is 1 or more), or by
// dividing (a past 2^32). (m 0 is selected, not branched to, nor divided by
// 1: a plane's steps of 1 and more alternate place by place; A10's luma
// steps are 1 at 43 of 64 places, and its decompression took 5.0 M of its
// 12.2 M quotients by dividing, mma.jpg's 56.4 M of 88.7 M)
static INLINE u64 j_divm(u32 d) { return d > 1 ? ~(u64)0 / d + 1 : 0; }
static INLINE u64 j_div(u64 a, u32 d, u64 m) {
  if (a >> 32) return a / d;
#ifdef __SIZEOF_INT128__
  const u64 h = (u64)(((unsigned __int128)m * a) >> 64);
#else
  // (the product's high half from m's halves, a under 2^32: the sum under
  // 2^64)
  const u64 h = ((m >> 32) * a + (((m & 0xFFFFFFFFu) * a) >> 32)) >> 32;
#endif
  return m ? h : a;
}
// version 51: a luma coefficient at a chroma block's resolution (l, as
// j_fdct() gives it: dequantized) in 1/32 of the chroma's step q (qm:
// j_divm() of q), truncated toward zero
static INLINE i64 j_l32(i64 l, u32 q, u64 qm) {
  const i64 r = (i64)j_div(q_abs64(l) * 32, q, qm);
  return l < 0 ? -r : r;
}
// a prediction from luma (or the first chroma), s / (2^16 q) truncated
// toward zero and clamped to +-2^20: abs(s) / 2^16, then / q by j_div()
static INLINE i32 j_cfl8(i64 s, i32 q, u64 qm) {
  const i64 r = (i64)j_div(q_abs64(s) >> 16, (u32)q, qm);
  return (i32)q_clamp<i64>(s < 0 ? -r : r, -((i64)1 << 20), (i64)1 << 20);
}
// and as q_pb() (its magnitude at most 2^20)
// a fit's input (dequantized, within +-32767) in 1/8 steps of q, truncated
// toward zero (8 t / q)
static INLINE i32 j_t8(i32 t, u32 q, u64 qm) {
  const i32 r = (i32)j_div((u64)8 * (u32)q_abs(t), q, qm);
  return t < 0 ? -r : r;
}
static INLINE int j_l32b(i64 l, u32 q, u64 qm) { return (int)q_pb((i32)q_clamp<i64>(j_l32(l, q, qm), -((i64)1 << 20), (i64)1 << 20)); }
// version 123 (JModel::code_block()): a block's edges under a constraint
// across its corner. The mean of the block's first row less the mean of its
// first column, each extrapolated half a pixel outward (3/2 of the first
// less 1/2 of the second), is about the like difference of the block
// above's last two rows and the block to the left's last two columns. A
// row's mean holds the first column's coefficients alone, a column's the
// first row's, and the DCs cancel: with c_k = 3/2 cos(k pi / 16) - 1/2
// cos(3 k pi / 16), sum_k c_k (F(0, k) - F(k, 0)) ~ Z, Z of the neighbours'
// first column and first row by (-1)^k c_k and of their DCs' difference by
// 1/sqrt 2 (dequantized values). Each edge coefficient's blend is taken for
// the mean of a Gaussian (its error e, 4x the absolute error in 1/8 steps,
// as the variance 3 (e q / 4)^2, of 1/8 of a dequantized value), and is
// replaced by its mean given the constraint and the values known: the
// blend plus h V r / D, r the constraint's residual with the unknowns at
// their blends, D the unknowns' h^2 V plus the constraint's noise (a
// tracked multiple of all fourteen's h^2 V, jc_noise()), h the
// coefficient's +-c_k; its error e sqrt(1 - h^2 V / D). Unknown j: 0 to 6
// edge 0's F(j + 1, 0) (h -c), 7 to 13 edge 1's F(0, j - 6) (h c). The
// variances are scaled by 2^-2s, s putting the largest e q under 2^16
static constexpr i32 jc_c[8] = {0, 17292, 19570, 22032, 23170, 21688, 16973, 9346};  // c_k, 2^-14
struct jcorner {
  i64 z;   // the residual, 2^-14 (1/8 of a dequantized value)
  i64 dn;  // the unknowns' h^2 V plus the noise
  i64 sv;  // the sum of all fourteen's h^2 V
  i32 p[14], e[14];    // the blends
  i32 hv[14], h2v[14];  // h V and h^2 V
  int s;
};
static INLINE int jc_n(int j) { return j < 7 ? j + 1 : (j - 6) * 8; }
static INLINE i32 jc_h(int j) { return j < 7 ? -jc_c[j + 1] : jc_c[j - 6]; }
// (a, l: the neighbours; b0, b1: edge 0's and edge 1's blends, 1 to 7; rho
// the noise's multiple, 2^-16)
static void jc_init(jcorner& c, const short* a, const short* l, const i32* q, const jblend* b0, const jblend* b1, i32 rho) {
  i64 z = (i64)11585 * ((i64)a[0] - l[0]) * q[0];
  for (int k = 1; k < 8; k++) {
    const i64 t = (i64)jc_c[k] * ((i64)a[k * 8] * q[k * 8] - (i64)l[k] * q[k]);
    z += k & 1 ? -t : t;
  }
  z *= 8;
  i64 m4[14], mx = 1;
  for (int j = 0; j < 14; j++) {
    const jblend& b = j < 7 ? b0[j + 1] : b1[j - 6];
    c.p[j] = b.p, c.e[j] = b.e;
    m4[j] = (i64)b.e * q[jc_n(j)];
    mx = m4[j] > mx ? m4[j] : mx;
  }
  const int s = 48 - __builtin_clzll((u64)mx);
  i64 sv = 0;
  for (int j = 0; j < 14; j++) {
    const i64 m = s >= 0 ? m4[j] >> s : m4[j] << -s, v = 3 * m * m >> 4, h = jc_h(j), hv = h * v >> 14;
    c.hv[j] = (i32)hv, c.h2v[j] = (i32)(h * hv >> 14);
    z -= h * ((i64)c.p[j] * q[jc_n(j)]);
    sv += c.h2v[j];
  }
  c.z = z, c.sv = sv, c.dn = sv + ((i64)rho * sv >> 16), c.s = s;
}
// the residual at the variances' scale, clamped to +-2^40
static INLINE i64 jc_res(const jcorner& c) {
  const i64 r = c.z >> 14;
  if (c.s >= 0) return q_clamp<i64>(r >> c.s, -((i64)1 << 40), (i64)1 << 40);
  const i64 m = ((i64)1 << 40) >> -c.s;
  return q_clamp<i64>(r, -m, m) << -c.s;
}
// D, to divide by: 0 where the noise's multiple has fallen to 0 (hundreds
// of blocks alike) and the unknowns left are too small for a variance at
// the scale (steps of 65535 beside steps of 1)
static INLINE i64 jc_div(const jcorner& c) { return c.dn > 0 ? c.dn : 1; }
// 1024 sqrt(i / 1024), i 0 to 1024
struct jc_sqtab {
  u16 v[1025];
  constexpr jc_sqtab() : v() {
    for (u32 i = 0; i <= 1024; i++) {
      u32 r = 0;
      while ((r + 1) * (r + 1) <= i * 1024) r++;
      v[i] = (u16)r;
    }
  }
};
static constexpr jc_sqtab jc_sq{};
// unknown j's blend p given the constraint and the values known, g its
// gain h V / D (2^-20), r jc_res() (qm: j_divm() of q)
static INLINE i32 jc_p(const jcorner& c, int j, i64 g, i64 r, const i32* q, const u64* qm) {
  const int n = jc_n(j);
  i64 d = g * r >> 20;
  if (c.s > 0) {
    const i64 m = ((i64)1 << 62) >> c.s;
    d = q_clamp<i64>(d, -m, m) << c.s;
  } else
    d >>= -c.s;
  const i64 t = (i64)j_div(q_abs64(d) + (u64)q[n] / 2, (u32)q[n], qm[n]);
  return (i32)q_clamp<i64>(c.p[j] + (d < 0 ? -t : t), -((i64)1 << 22), (i64)1 << 22);
}
// a value's: unknown j's blend b (its error too)
static INLINE void jc_adj(const jcorner& c, int j, const i32* q, const u64* qm, jblend& b) {
  const i64 g = ((i64)c.hv[j] << 20) / jc_div(c);
  b.p = jc_p(c, j, g, jc_res(c), q, qm);
  const i64 f = ((i64)1 << 20) - (((i64)q_abs(jc_h(j)) * q_abs64(g)) >> 14);
  const i64 e = (i64)c.e[j] * jc_sq.v[q_clamp<i64>(f, 0, (i64)1 << 20) >> 10] >> 10;
  b.e = (i32)(e > 1 ? e : 1);
}
// a count's: edge's seven blends (bl[1] to bl[7]; their errors are not
// read), each gain by one reciprocal of D
static INLINE void jc_count(const jcorner& c, int edge, const i32* q, const u64* qm, jblend* bl) {
  const i64 inv = ((i64)1 << 56) / jc_div(c), r = jc_res(c);
  for (int i = 1; i < 8; i++) {
    const int j = edge * 7 + i - 1;
    bl[i].p = jc_p(c, j, (i64)c.hv[j] * inv >> 36, r, q, qm);
  }
}
// unknown j now known: v (quantized)
static INLINE void jc_known(jcorner& c, int j, i32 v, const i32* q) {
  const i64 qq = q[jc_n(j)];
  c.z += jc_h(j) * ((i64)c.p[j] * qq - (i64)v * qq * 8);
  c.dn -= c.h2v[j];
}
// the noise's multiple after a block, all fourteen known: rho += (r^2 / sv -
// rho) / 32, r^2 / sv at most 64
static INLINE void jc_noise(const jcorner& c, i32& rho) {
  const i64 r = q_clamp<i64>(jc_res(c), -((i64)1 << 31), (i64)1 << 31), d = c.sv >> 16 > 0 ? c.sv >> 16 : 1;
  const i64 t = r * r / d;
  rho += (i32)(((t < ((i64)1 << 22) ? t : (i64)1 << 22) - rho) >> 5);
}
// version 51: N values (8 or 16) sorted ascending by a bitonic network: for
// k = 2, 4, .. N and j = k / 2 .. 1, each i and i ^ j ordered, ascending
// where i & k is 0. In AVX2 eight at a time (the same network, the same
// result)
#ifdef PJPG_AVX2
// one step of it over 8 values v, elements b.. b + 7 (j < 8)
static INLINE __m256i j_bitonic8(__m256i v, int j, int k, int b) {
  const __m256i lane = _mm256_add_epi32(_mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), _mm256_set1_epi32(b));
  const __m256i z = _mm256_setzero_si256();
  const __m256i up = _mm256_cmpeq_epi32(_mm256_and_si256(lane, _mm256_set1_epi32(j)), z);
  const __m256i asc = _mm256_cmpeq_epi32(_mm256_and_si256(lane, _mm256_set1_epi32(k)), z);
  // (the lanes that take the larger: the upper of an ascending pair, the
  // lower of a descending one)
  const __m256i mx = _mm256_xor_si256(up, asc);
  const __m256i w = _mm256_permutevar8x32_epi32(v, _mm256_xor_si256(_mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), _mm256_set1_epi32(j)));
  return _mm256_blendv_epi8(_mm256_min_epi32(v, w), _mm256_max_epi32(v, w), mx);
}
#endif
template <int N>
static INLINE void j_sortn(i32* d) {
  static_assert(N == 8 || N == 16, "j_sortn");
#ifdef PJPG_AVX2
  __m256i a = _mm256_loadu_si256((const __m256i*)d), b = a;
  if (N == 16) b = _mm256_loadu_si256((const __m256i*)(d + 8));
  for (int k = 2; k <= 8; k <<= 1)
    for (int j = k >> 1; j >= 1; j >>= 1) {
      a = j_bitonic8(a, j, k, 0);
      if (N == 16) b = j_bitonic8(b, j, k, 8);
    }
  if (N == 16) {
    const __m256i lo = _mm256_min_epi32(a, b), hi = _mm256_max_epi32(a, b);
    a = lo, b = hi;
    for (int j = 4; j >= 1; j >>= 1) a = j_bitonic8(a, j, 16, 0), b = j_bitonic8(b, j, 16, 8);
    _mm256_storeu_si256((__m256i*)(d + 8), b);
  }
  _mm256_storeu_si256((__m256i*)d, a);
#else
  for (int k = 2; k <= N; k <<= 1)
    for (int j = k >> 1; j >= 1; j >>= 1)
      for (int i = 0; i < N; i++) {
        const int p = i ^ j;
        if (p < i) continue;
        const i32 x = d[i], y = d[p];
        const bool asc = !(i & k);
        d[i] = asc == (x < y) ? x : y, d[p] = asc == (x < y) ? y : x;
      }
#endif
}
// predictions of the edge coefficients 1..7 (row 0 if edge 0, else column
// 0) of cur from the neighbour nb, in 1/8 steps, o[k][i]: k 0 continuity at
// the boundary, 1 continuity of the linearly extrapolated values, 2
// (version 93) the latter with each nonzero value 3/4 of its step further
// from 0 and extrapolated 3/4 of a pixel (qm: j_divm() of q)
static void j_edge_pred(const short* cur, const short* nb, int edge, const i32* q, const u64* qm, i32 (*o)[8]) {
  // the sums along each coefficient's column (edge 0) or row (1): of nb's
  // values by the basis at its far side B(7) and the one before B(6), of
  // their signs times their steps by 7 B(7) - 3 B(6), and the same of
  // cur's (all but the edge's) by B(0), B(1) and 7 B(0) - 3 B(1)
  alignas(32) i64 s[6][8];
  bool done = false;
#ifdef PJPG_AVX2
  __m256i qor = _mm256_setzero_si256();
  for (int r = 0; r < 8; r++) qor = _mm256_or_si256(qor, _mm256_loadu_si256((const __m256i*)(q + r * 8)));
  if (_mm256_testz_si256(qor, _mm256_set1_epi32(~0xFFFF))) {  // (steps under 2^16: each value times its step in 32 bits)
    done = true;
    if (edge == 0)  // (the eight columns at once; nb's, then cur's)
      for (int c = 0; c < 2; c++) {
        __m256i acc[3][2];
        for (auto& t : acc) t[0] = t[1] = _mm256_setzero_si256();
        for (int g = c; g < 8; g++) {  // (cur's edge itself not)
          const __m256i qr = _mm256_loadu_si256((const __m256i*)(q + g * 8));
          const int x0 = c ? 0 : 7, x1 = c ? 1 : 6;
          const __m256i b0 = _mm256_set1_epi64x(JB(x0, g)), b1 = _mm256_set1_epi64x(JB(x1, g)), bx = _mm256_set1_epi64x(7 * JB(x0, g) - 3 * JB(x1, g));
          const __m256i v = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)((c ? cur : nb) + g * 8)));
          const __m256i nv = _mm256_mullo_epi32(v, qr), ns = _mm256_sign_epi32(qr, v);
          for (int h = 0; h < 2; h++) {
            const __m256i x = _mm256_cvtepi32_epi64(h ? _mm256_extracti128_si256(nv, 1) : _mm256_castsi256_si128(nv));
            const __m256i y = _mm256_cvtepi32_epi64(h ? _mm256_extracti128_si256(ns, 1) : _mm256_castsi256_si128(ns));
            acc[0][h] = _mm256_add_epi64(acc[0][h], _mm256_mul_epi32(x, b0));
            acc[1][h] = _mm256_add_epi64(acc[1][h], _mm256_mul_epi32(x, b1));
            acc[2][h] = _mm256_add_epi64(acc[2][h], _mm256_mul_epi32(y, bx));
          }
        }
        for (int k = 0; k < 3; k++)
          for (int h = 0; h < 2; h++) _mm256_store_si256((__m256i*)(s[3 * c + k] + 4 * h), acc[k][h]);
      }
    else {  // (each row's dot products)
      const __m256i b7 = _mm256_loadu_si256((const __m256i*)(pj_dctb + 56)), b6 = _mm256_loadu_si256((const __m256i*)(pj_dctb + 48));
      const __m256i m0 = _mm256_setr_epi32(0, -1, -1, -1, -1, -1, -1, -1);
      const __m256i b0 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)pj_dctb), m0);
      const __m256i b1 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)(pj_dctb + 8)), m0);
      const __m256i k7 = _mm256_set1_epi32(7), k3 = _mm256_set1_epi32(3);
      const __m256i bk[6] = {b7, b6, _mm256_sub_epi32(_mm256_mullo_epi32(b7, k7), _mm256_mullo_epi32(b6, k3)),
                             b0, b1, _mm256_sub_epi32(_mm256_mullo_epi32(b0, k7), _mm256_mullo_epi32(b1, k3))};
      __m256i bo[6];  // (the odd lanes)
      for (int k = 0; k < 6; k++) bo[k] = _mm256_srli_epi64(bk[k], 32);
      for (int i = 1; i < 8; i++) {
        const __m256i qr = _mm256_loadu_si256((const __m256i*)(q + i * 8));
        __m128i h[6];
        for (int c = 0; c < 2; c++) {
          const __m256i v = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)((c ? cur : nb) + i * 8)));
          const __m256i nv = _mm256_mullo_epi32(v, qr), x[3] = {nv, nv, _mm256_sign_epi32(qr, v)};
          for (int k = 3 * c; k < 3 * c + 3; k++) {
            const __m256i y = x[k - 3 * c];
            const __m256i d = _mm256_add_epi64(_mm256_mul_epi32(y, bk[k]), _mm256_mul_epi32(_mm256_srli_epi64(y, 32), bo[k]));
            h[k] = _mm_add_epi64(_mm256_castsi256_si128(d), _mm256_extracti128_si256(d, 1));
          }
        }
        for (int k = 0; k < 6; k += 2) {
          const __m128i t = _mm_add_epi64(_mm_unpacklo_epi64(h[k], h[k + 1]), _mm_unpackhi_epi64(h[k], h[k + 1]));
          s[k][i] = h_lo64(t), s[k + 1][i] = h_hi64(t);
        }
      }
    }
  }
#endif
  if (!done)
    for (int i = 1; i < 8; i++) {
      i64 t[6] = {};
      for (int g = 0; g < 8; g++) {
        const int n = edge == 0 ? g * 8 + i : i * 8 + g;
        const i64 v = nb[n], nv = v * q[n], ns = v > 0 ? q[n] : v < 0 ? -q[n] : 0;
        t[0] += JB(7, g) * nv, t[1] += JB(6, g) * nv, t[2] += (7 * JB(7, g) - 3 * JB(6, g)) * ns;
        if (g > 0) {
          const i64 w = cur[n], cv = w * q[n], cs = w > 0 ? q[n] : w < 0 ? -q[n] : 0;
          t[3] += JB(0, g) * cv, t[4] += JB(1, g) * cv, t[5] += (7 * JB(0, g) - 3 * JB(1, g)) * cs;
        }
      }
      for (int k = 0; k < 6; k++) s[k][i] = t[k];
    }
  for (int i = 1; i < 8; i++) {
    const int n0 = edge == 0 ? i : i * 8;
    // (each / (JB(0, 0) q[n0]) as / JB(0, 0), a constant, then j_div())
    auto div = [&](i64 v) -> i64 {
      const i64 r = (i64)j_div(q_abs64(v) / (u64)JB(0, 0), (u32)q[n0], qm[n0]);
      return v < 0 ? -r : r;
    };
    const i64 nb7 = s[0][i], nb6 = s[1][i], c0 = s[3][i], c1 = s[4][i];
    const i64 p1 = div((nb7 - c0) * 8);
    const i64 p2 = div(((nb7 + (nb7 - nb6) / 2) - (c0 + (c0 - c1) / 2)) * 8);
    // (p3's sums 16 times: of the values in quarter steps, 4 v + 3 sign(v),
    // by 7 B(7) - 3 B(6) and 7 B(0) - 3 B(1))
    const i64 p3 = div(((4 * (7 * nb7 - 3 * nb6) + 3 * s[2][i]) - (4 * (7 * c0 - 3 * c1) + 3 * s[5][i])) / 2);
    o[0][i] = (i32)q_clamp<i64>(p1, -((i64)1 << 20), (i64)1 << 20);
    o[1][i] = (i32)q_clamp<i64>(p2, -((i64)1 << 20), (i64)1 << 20);
    o[2][i] = (i32)q_clamp<i64>(p3, -((i64)1 << 20), (i64)1 << 20);
  }
}

// --- the least-squares fits' features: (source, natural index). Sources:
// 0 the block above, 1 the one to the left, 2 above-left, 3 above-right,
// 4 this block, 5 the luma prediction, 6 the first chroma's, 7 a constant,
// 8 the kept part's block in this place (version 8: Motion JPEG's frame
// before), 9 the directional prediction and 10 it by its coherence
// (version 120, j_dir_pred()), 11 the luma's coefficient by the scale of
// the blocks around (version 121), 12 the bank's prediction (version 156,
// jbank.inc)
enum { JF_MAX = 44 };
// (g: the inputs' cells in a block's table, j_ls_table(); past n, a cell
// that is always zero, so that the inputs are read 8 at a time)
enum { JF_PAD = JF_MAX + 4, JT_ZERO = 7 * 64 + 1 };
// (o0, on: the inputs of source 4, this block's, the n0th to the n0 + on
// - 1th: an interior fit's, contiguous; JModel::code_block() adds their
// products alone to the sum of the others it kept from the count, where
// they were zero)
struct jfeats {
  u8 n, o0, on;
  u8 src[JF_MAX], idx[JF_MAX];
  u16 g[JF_PAD];
  void add(int s, int i) { src[n] = (u8)s, idx[n] = (u8)i, g[n] = (u16)(s * 64 + (s == 7 ? 0 : i)), n++; }
  void pad() {
    for (int i = n; i < JF_PAD; i++) g[i] = JT_ZERO;
    o0 = on = 0;
    for (int i = 0; i < n; i++)
      if (src[i] == 4) {
        if (!on) o0 = (u8)i;
        on++;
      }
  }
};
// interior position j, class 0 luma 1 chroma (sources 9, 10: version 120's
// inputs, the directional prediction's coefficient and it by its coherence;
// 11: version 121's of a chroma fit, its last, the luma's coefficient by
// its scale)
static void j_ls_feats(jfeats& f, int cls, int j, bool tmp) {
  int n = jz.inter[j], u = n % 8, v = n / 8;
  f.n = 0;
  for (int g = 0; g < 8; g++) f.add(0, g * 8 + u), f.add(1, v * 8 + g);
  for (int g = 1; g < 8; g++) {
    if (jz.zz[g * 8 + u] < jz.zz[n]) f.add(4, g * 8 + u);
    if (jz.zz[v * 8 + g] < jz.zz[n]) f.add(4, v * 8 + g);
  }
  // diagonal neighbours in frequency, already coded
  static const int du[3] = {-1, 1, -1}, dv[3] = {-1, -1, 1};
  for (int d = 0; d < 3; d++) {
    int uu = u + du[d], vv = v + dv[d];
    if (uu >= 1 && uu < 8 && vv >= 1 && vv < 8 && jz.zz[vv * 8 + uu] < jz.zz[n]) f.add(4, vv * 8 + uu);
  }
  f.add(2, n), f.add(3, n);
  if (cls == 1) f.add(5, n), f.add(6, n);
  if (tmp) f.add(8, n);
  f.add(7, 0);
  f.add(9, n), f.add(10, n);
  if (cls == 1) f.add(11, n);
  f.add(12, n);
  f.pad();
}
// edge coefficient i (edge 0: first row, across the top boundary; 1: first
// column)
static void j_edge_feats(jfeats& f, int cls, int edge, int i, bool tmp) {
  auto at = [edge](int fq, int g) { return edge == 0 ? g * 8 + fq : fq * 8 + g; };
  int across = edge == 0 ? 0 : 1, along = edge == 0 ? 1 : 0;
  f.n = 0;
  for (int g = 0; g < 8; g++) f.add(across, at(i, g)), f.add(along, at(g, 0));
  for (int g = 1; g < 8; g++) f.add(4, at(i, g));
  f.add(2, at(i, 0)), f.add(3, at(i, 0));
  if (cls == 1) f.add(5, at(i, 0)), f.add(6, at(i, 0));
  if (tmp) f.add(8, at(i, 0));
  f.add(7, 0);
  f.add(9, at(i, 0)), f.add(10, at(i, 0));
  if (cls == 1) f.add(11, at(i, 0));
  f.add(12, at(i, 0));
  f.pad();
}
static INLINE i32 j_sat16(i64 v) { return (i32)q_clamp<i64>(v, -32767, 32767); }
// a fit's inputs: the features, dequantized; blk the five blocks (above,
// left, above-left, above-right, this one)
// a block's table of the fits' inputs: 64 cells for each source (0..4
// the blocks, dequantized; 5, 6 the cross-component predictions; 7 the
// bias, 64, and zeros; 8 the kept part's block, blk[5], dequantized; 9,
// version 120's, j_dir_pred()'s, and 11, version 121's, which the caller
// fills), saturated to
// +-32767. Source 4 (this block) starts zero and gains each
// coefficient as it is coded (j_ls_set()).
static void j_ls_table(i32* T, const short* const* blk, const i32* q, const i64* lc, const i64* cc) {
#ifdef PJPG_AVX2
  // (a 16-bit coefficient times a quantizer, 1 to 65535, fits in 32 bits)
  const __m256i hi = _mm256_set1_epi32(32767), lo = _mm256_set1_epi32(-32767), z = _mm256_setzero_si256();
  for (int s = 0; s < 4; s++)
    for (int k = 0; k < 64; k += 8) {
      __m256i c = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(blk[s] + k)));
      __m256i p = _mm256_mullo_epi32(c, _mm256_loadu_si256((const __m256i*)(q + k)));
      _mm256_storeu_si256((__m256i*)(T + s * 64 + k), _mm256_max_epi32(_mm256_min_epi32(p, hi), lo));
    }
  const __m256i hq = _mm256_set1_epi64x(32767), lq = _mm256_set1_epi64x(-32767);
  const __m256i pk = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
  for (int k = 0; k < 64; k += 4) {
    __m256i u = _mm256_loadu_si256((const __m256i*)(lc + k)), v = _mm256_loadu_si256((const __m256i*)(cc + k));
    u = _mm256_blendv_epi8(u, hq, _mm256_cmpgt_epi64(u, hq)), u = _mm256_blendv_epi8(u, lq, _mm256_cmpgt_epi64(lq, u));
    v = _mm256_blendv_epi8(v, hq, _mm256_cmpgt_epi64(v, hq)), v = _mm256_blendv_epi8(v, lq, _mm256_cmpgt_epi64(lq, v));
    _mm_storeu_si128((__m128i*)(T + 5 * 64 + k), _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(u, pk)));
    _mm_storeu_si128((__m128i*)(T + 6 * 64 + k), _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(v, pk)));
  }
  for (int k = 0; k < 64; k += 8)
    _mm256_storeu_si256((__m256i*)(T + 4 * 64 + k), z), _mm256_storeu_si256((__m256i*)(T + 7 * 64 + k), z);
  if (blk[5])
    for (int k = 0; k < 64; k += 8) {
      __m256i c = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(blk[5] + k)));
      __m256i p = _mm256_mullo_epi32(c, _mm256_loadu_si256((const __m256i*)(q + k)));
      _mm256_storeu_si256((__m256i*)(T + 8 * 64 + k), _mm256_max_epi32(_mm256_min_epi32(p, hi), lo));
    }
#else
  for (int s = 0; s < 4; s++)
    for (int k = 0; k < 64; k++) T[s * 64 + k] = j_sat16((i64)blk[s][k] * q[k]);
  for (int k = 0; k < 64; k++)
    T[4 * 64 + k] = 0, T[5 * 64 + k] = j_sat16(lc[k]), T[6 * 64 + k] = j_sat16(cc[k]), T[7 * 64 + k] = 0;
  if (blk[5])
    for (int k = 0; k < 64; k++) T[8 * 64 + k] = j_sat16((i64)blk[5][k] * q[k]);
#endif
  T[7 * 64] = 64;
}
static INLINE void j_ls_set(i32* T, int k, i32 v, i32 q) { T[4 * 64 + k] = j_sat16((i64)v * q); }
// (version 120) a block's directional prediction: the pixels of the blocks
// above-left, above, above-right and to the left (each 64, 1/8 units, the
// DC's included) extrapolated along their edges' orientation into this
// block, the coefficients of that (out, dequantized, +-32767). The
// orientation: the structure tensor of their Sobel gradients over the
// three rows above the row next to the block (x -4..11) and the three
// columns left of the column next to it (y -1..6); the edges' angle, of
// 64 in 180 degrees, as one of 49 of propagation (0 the row, 90 down the
// column, 135 from up right; 136 to 157.5 degrees 135, beyond 0); along
// it each pixel from the row above (x -8..15) or the column to the left
// (y -1..7), where its line crosses first, between two pixels by a weight
// in 256ths (tables.inc's pj_dirx); a flat area's 90 degrees. Then
// (out + 64) the same coefficients scaled by the orientation's coherence
// squared, ((jyy - jxx)^2 + 4 jxy^2) / (jxx + jyy)^2, in 256ths: the fit
// weighs the prediction by how clear an edge the neighbours show. A chroma
// block's sums take as well the gradients inside the block of the luma's
// pixels at its resolution (lp, rows and columns 1 to 6; null none):
// version 122's, for the luma's edges are the chroma's too. Integers
// alone: the gradients within 2^19, their products' sums within 2^43,
// the sector tests' products within 2^58
#ifdef PJPG_AVX2
// (j_dir_pred()) acc's four 64-bit lanes plus a's and b's 32-bit lanes'
// products; the sum of v's lanes
static INLINE __m256i j_dp_acc(__m256i acc, __m256i a, __m256i b) {
  const __m256i e = _mm256_mul_epi32(a, b), o = _mm256_mul_epi32(_mm256_srli_epi64(a, 32), _mm256_srli_epi64(b, 32));
  return _mm256_add_epi64(acc, _mm256_add_epi64(e, o));
}
static INLINE i64 j_dp_sum(__m256i v) {
  const __m128i s = _mm_add_epi64(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
  return _mm_cvtsi128_si64(s) + _mm_extract_epi64(s, 1);
}
#endif
// (version 156) what the bank sees of it: the region's pixels, the edge's
// class (its direction, 32 of them, and its coherence, 3) and the
// gradients' energy
struct jdir {
  // rows y -5..7, columns x -8..15 (R[y + 5][x + 8]); where y >= 0, x
  // -8..-1 alone
  alignas(32) i32 R[13][24];
  i64 E;
  int cl;
};
static void j_dir_pred(const i16* bal, const i16* ba, const i16* bar, const i16* bl, const i32* lp, i32* out, jdir& jd) {
  i32(&R)[13][24] = jd.R;
  // the gradients separably: vs (1 2 1) down a column, hs along a row; at
  // (r, c) gx = vs(r, c + 1) - vs(r, c - 1), gy = hs(r + 1, c) - hs(r - 1,
  // c): the three rows' rows 1 to 3, columns 4 to 19, then the three
  // columns' rows 4 to 11, columns 4 to 6
  i64 jxx = 0, jyy = 0, jxy = 0;
#ifdef PJPG_AVX2
  // (eight gradients a vector: the three rows two vectors a row, the three
  // columns one a column, by C, the columns 3 to 7 of rows 3 to 12
  // transposed; the same sums)
  auto ld = [](const i32* p) { return _mm256_loadu_si256((const __m256i*)p); };
  auto cv = [](const i16* p) { return _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)p)); };
  for (int y = 0; y < 5; y++) {
    const int s = (y + 3) * 8;
    _mm256_store_si256((__m256i*)&R[y][0], cv(bal + s));
    _mm256_store_si256((__m256i*)&R[y][8], cv(ba + s));
    _mm256_store_si256((__m256i*)&R[y][16], cv(bar + s));
  }
  for (int y = 0; y < 8; y++) _mm256_store_si256((__m256i*)&R[y + 5][0], cv(bl + y * 8));
  __m256i axx = _mm256_setzero_si256(), ayy = axx, axy = axx;
  auto acc = [&](__m256i gx, __m256i gy) { axx = j_dp_acc(axx, gx, gx), ayy = j_dp_acc(ayy, gy, gy), axy = j_dp_acc(axy, gx, gy); };
  auto s121 = [](__m256i a, __m256i b, __m256i c) { return _mm256_add_epi32(_mm256_add_epi32(a, c), _mm256_slli_epi32(b, 1)); };
  for (int r = 1; r <= 3; r++)
    for (int c = 4; c <= 12; c += 8) {
      auto vs = [&](int x) { return s121(ld(&R[r - 1][x]), ld(&R[r][x]), ld(&R[r + 1][x])); };
      auto hs = [&](int y) { return s121(ld(&R[y][c - 1]), ld(&R[y][c]), ld(&R[y][c + 1])); };
      acc(_mm256_sub_epi32(vs(c + 1), vs(c - 1)), _mm256_sub_epi32(hs(r + 1), hs(r - 1)));
    }
  alignas(32) i32 C[5][16];
  for (int c = 3; c <= 7; c++)
    for (int r = 3; r <= 12; r++) C[c - 3][r] = R[r][c];
  for (int c = 4; c <= 6; c++) {
    auto vl = [&](int x) { const i32* q = C[x - 3]; return s121(ld(q + 3), ld(q + 4), ld(q + 5)); };
    auto hl = [&](int y) { return s121(ld(&C[c - 4][y]), ld(&C[c - 3][y]), ld(&C[c - 2][y])); };
    acc(_mm256_sub_epi32(vl(c + 1), vl(c - 1)), _mm256_sub_epi32(hl(5), hl(3)));
  }
  if (lp) {
    // (a row's columns 1 to 6 in lanes 0 to 5, lanes 6 and 7 cleared: lp's
    // cells 64 to 65 read)
    const __m256i m6 = _mm256_setr_epi32(-1, -1, -1, -1, -1, -1, 0, 0);
    for (int r = 1; r <= 6; r++) {
      const i32 *u = lp + (r - 1) * 8, *m = lp + r * 8, *d = lp + (r + 1) * 8;
      const __m256i gx = _mm256_sub_epi32(s121(ld(u + 2), ld(m + 2), ld(d + 2)), s121(ld(u), ld(m), ld(d)));
      const __m256i gy = _mm256_sub_epi32(s121(ld(d), ld(d + 1), ld(d + 2)), s121(ld(u), ld(u + 1), ld(u + 2)));
      acc(_mm256_and_si256(gx, m6), _mm256_and_si256(gy, m6));
    }
  }
  jxx = j_dp_sum(axx), jyy = j_dp_sum(ayy), jxy = j_dp_sum(axy);
#else
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 8; x++) {
      const int s = (y + 3) * 8 + x;
      R[y][x] = bal[s], R[y][x + 8] = ba[s], R[y][x + 16] = bar[s];
    }
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) R[y + 5][x] = bl[y * 8 + x];
  // (vs[i] row i + 1, hs[i] row i; vl[i] row i + 4, hl[i] row i + 3)
  auto acc = [&](i32 gx, i32 gy) { jxx += (i64)gx * gx, jyy += (i64)gy * gy, jxy += (i64)gx * gy; };
  {
    i32 vs[3][24], hs[5][24];
    for (int r = 0; r < 3; r++)
      for (int c = 3; c <= 20; c++) vs[r][c] = R[r][c] + 2 * R[r + 1][c] + R[r + 2][c];
    for (int r = 0; r < 5; r++)
      for (int c = 4; c <= 19; c++) hs[r][c] = R[r][c - 1] + 2 * R[r][c] + R[r][c + 1];
    for (int r = 0; r < 3; r++)
      for (int c = 4; c <= 19; c++) acc(vs[r][c + 1] - vs[r][c - 1], hs[r + 2][c] - hs[r][c]);
  }
  {
    i32 vl[8][8], hl[10][8];
    for (int r = 0; r < 8; r++)
      for (int c = 3; c <= 7; c++) vl[r][c] = R[r + 3][c] + 2 * R[r + 4][c] + R[r + 5][c];
    for (int r = 0; r < 10; r++)
      for (int c = 4; c <= 6; c++) hl[r][c] = R[r + 3][c - 1] + 2 * R[r + 3][c] + R[r + 3][c + 1];
    for (int r = 0; r < 8; r++)
      for (int c = 4; c <= 6; c++) acc(vl[r][c + 1] - vl[r][c - 1], hl[r + 2][c] - hl[r][c]);
  }
  if (lp)
    for (int r = 1; r <= 6; r++)
      for (int c = 1; c <= 6; c++) {
        auto g = [&](int y, int x) { return lp[y * 8 + x]; };
        acc((g(r - 1, c + 1) + 2 * g(r, c + 1) + g(r + 1, c + 1)) - (g(r - 1, c - 1) + 2 * g(r, c - 1) + g(r + 1, c - 1)),
            (g(r + 1, c - 1) + 2 * g(r + 1, c) + g(r + 1, c + 1)) - (g(r - 1, c - 1) + 2 * g(r - 1, c) + g(r - 1, c + 1)));
      }
#endif
  const i64 A = jyy - jxx, B = -2 * jxy;
  int k = 32;
  if (A || B) {
    int qd;
    i64 a, b;
    if (A > 0 && B >= 0) qd = 0, a = A, b = B;
    else if (A <= 0 && B > 0) qd = 1, a = B, b = -A;
    else if (A < 0 && B <= 0) qd = 2, a = -A, b = -B;
    else qd = 3, a = -B, b = A;
    int s = 0;
    for (int j = 0; j < 16; j++) s += pj_dirb[2 * j] * b >= pj_dirb[2 * j + 1] * a;
    k = (16 * qd + s) & 63;
  }
  const int th = k <= 48 ? k : k <= 56 ? 48 : 0;
  alignas(32) i32 ref[33], px[64];
  for (int i = 0; i < 24; i++) ref[i] = R[4][i];
  for (int i = 0; i < 9; i++) ref[24 + i] = R[4 + i][7];
  const u32* tb = pj_dirx + th * 64;
#ifdef PJPG_AVX2
  const __m256i m8 = _mm256_set1_epi32(255), c256 = _mm256_set1_epi32(256), c128 = _mm256_set1_epi32(128);
  for (int i = 0; i < 64; i += 8) {
    const __m256i e = _mm256_loadu_si256((const __m256i*)(tb + i)), w = _mm256_srli_epi32(e, 16);
    const __m256i r0 = _mm256_i32gather_epi32((const int*)ref, _mm256_and_si256(e, m8), 4);
    const __m256i r1 = _mm256_i32gather_epi32((const int*)ref, _mm256_and_si256(_mm256_srli_epi32(e, 8), m8), 4);
    const __m256i v = _mm256_add_epi32(_mm256_mullo_epi32(r0, _mm256_sub_epi32(c256, w)), _mm256_mullo_epi32(r1, w));
    _mm256_store_si256((__m256i*)(px + i), _mm256_srai_epi32(_mm256_add_epi32(v, c128), 8));
  }
#else
  for (int i = 0; i < 64; i++) {
    const u32 e = tb[i];
    const i32 w = (i32)(e >> 16);
    px[i] = (ref[e & 255] * (256 - w) + ref[(e >> 8) & 255] * w + 128) >> 8;
  }
#endif
  i64 c[64];
  j_fdct(px, c);
  for (int i = 0; i < 64; i++) out[i] = j_sat16(c[i]);
  // (the sums scaled below 2^26: |A| and |B| are within jxx + jyy)
  i64 sm = jxx + jyy, a = A, b = B;
  while (sm >= ((i64)1 << 26)) sm >>= 1, a >>= 1, b >>= 1;
  const i64 c2 = sm ? q_min<i64>(((a * a + b * b) << 8) / (sm * sm), 256) : 0;
  for (int i = 0; i < 64; i++) out[64 + i] = (i32)((out[i] * c2) >> 8);
  jd.E = jxx + jyy, jd.cl = (k >> 1) * 3 + (c2 >= 23) + (c2 >= 92);
}
// source 0's 64 cells of T transposed into At (j_ls_x())
static INLINE void j_ls_tr0(const i32* T, i32* At) {
#ifdef PJPG_AVX2
  __m256i r[8], t[8], s[8];
  for (int i = 0; i < 8; i++) r[i] = _mm256_loadu_si256((const __m256i*)(T + i * 8));
  for (int i = 0; i < 8; i += 2) t[i] = _mm256_unpacklo_epi32(r[i], r[i + 1]), t[i + 1] = _mm256_unpackhi_epi32(r[i], r[i + 1]);
  for (int h = 0; h < 8; h += 4) {
    s[h + 0] = _mm256_unpacklo_epi64(t[h + 0], t[h + 2]), s[h + 1] = _mm256_unpackhi_epi64(t[h + 0], t[h + 2]);
    s[h + 2] = _mm256_unpacklo_epi64(t[h + 1], t[h + 3]), s[h + 3] = _mm256_unpackhi_epi64(t[h + 1], t[h + 3]);
  }
  for (int c = 0; c < 4; c++) {
    _mm256_storeu_si256((__m256i*)(At + c * 8), _mm256_permute2x128_si256(s[c], s[c + 4], 0x20));
    _mm256_storeu_si256((__m256i*)(At + (c + 4) * 8), _mm256_permute2x128_si256(s[c], s[c + 4], 0x31));
  }
#else
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) At[x * 8 + y] = T[y * 8 + x];
#endif
}
// the inputs of f, padded with zeros to a multiple of 8 (x: JF_PAD cells).
// The first 16 of every fit (j_ls_feats(), j_edge_feats()) are a column
// or row of source 0 and a row of source 1 or column of source 0,
// interleaved: p's and q's eight cells (a column of source 0 as a row of
// At, j_ls_tr0()), loaded, not gathered; the others gathered, or, where
// gathers are slow (jv_gslow), loaded eight at a time
static INLINE void j_ls_x(const jfeats& f, const i32* T, const i32* p, const i32* q, i32* x) {
#ifdef PJPG_AVX2
  const __m256i a = _mm256_loadu_si256((const __m256i*)p), b = _mm256_loadu_si256((const __m256i*)q);
  const __m256i lo = _mm256_unpacklo_epi32(a, b), hi = _mm256_unpackhi_epi32(a, b);
  _mm256_storeu_si256((__m256i*)x, _mm256_permute2x128_si256(lo, hi, 0x20));
  _mm256_storeu_si256((__m256i*)(x + 8), _mm256_permute2x128_si256(lo, hi, 0x31));
  if (__atomic_load_n(&jv_gslow, __ATOMIC_RELAXED))
    for (int i = 16; i < f.n; i += 8) {
      const u16* g = f.g + i;
      _mm256_storeu_si256((__m256i*)(x + i), _mm256_setr_epi32(T[g[0]], T[g[1]], T[g[2]], T[g[3]], T[g[4]], T[g[5]], T[g[6]], T[g[7]]));
    }
  else
    for (int i = 16; i < f.n; i += 8) {
      __m256i g = _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(f.g + i)));
      _mm256_storeu_si256((__m256i*)(x + i), _mm256_i32gather_epi32((const int*)T, g, 4));
    }
#else
  for (int i = 0; i < 8; i++) x[2 * i] = p[i], x[2 * i + 1] = q[i];
  for (int i = 16; i < f.n; i++) x[i] = T[f.g[i]];
  for (int i = f.n; i < JF_PAD; i++) x[i] = 0;
#endif
}
