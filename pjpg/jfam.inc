// jfam.inc -- the value families (PLAN.md 7.3, 7.4): jv_fam<f_DEC, C> codes
// one coefficient value (an interior one, an edge one, a DC residual) as
// komla-jpeg -3's MModel::value does, with its numerics: probabilities of
// a 1 in 16 bits, counters of a 22-bit probability and a 10-bit count,
// i32 mixers in the stretch domain of +-2047, APMs of 33 points. The
// contexts are the family's IDX indices (IDX/l3v, the class C).
//
// Per decision of slot n (0 zero, 1 sign, 2-9 exponent, 10-15 mantissa,
// jv_fam::value) the inputs are the sixteen counters' cell n of the rows
// the indices select, the distance counter (or the sign counter), a bias
// and the two parametric inputs; four mixers (rows m0, m1, m2, and the
// logistic input's bucket) and a final one; three APMs (rows a0, a1, and
// the logistic input's bucket). (Included by pjpg.inc, inside namespace pj.)

// a value family's contexts (make() of the family's IDX file)
struct jvx {
  int c[16];  // the counter tables' rows
  int m[3];   // the first three mixers'
  int s[2];   // the first two APMs'
  int z;      // the distance counters'
};

// --- komla-jpeg's quantizers
// magnitude bucket: 0,1,2,3,4-5,6-7,8-11,12-15,16-23,... (to 15)
// (without a branch: its inputs, neighbours' magnitudes, are no pattern a
// predictor learns; l the top bit, of 2v the bit below it)
static INLINE u32 q_mb(u32 v) {
  const u32 l = 31 - (u32)__builtin_clz(v | 1);
  u32 r = 2 * l + (u32)(((u64)v << 1 >> l) & 1);
  r = v < 2 ? v : r;
  return r < 15 ? r : 15;
}
static INLINE u32 q_abs(i32 v) { return v < 0 ? 0u - (u32)v : (u32)v; }
static INLINE u64 q_abs64(i64 v) { return v < 0 ? 0ull - (u64)v : (u64)v; }
static INLINE i32 q_clip(i32 v, i32 m) { return v < -m ? -m : v > m ? m : v; }
template <class T>
static INLINE T q_min(T a, T b) {
  return a < b ? a : b;
}
template <class T>
static INLINE T q_max(T a, T b) {
  return a > b ? a : b;
}
template <class T>
static INLINE T q_clamp(T v, T lo, T hi) {
  return v < lo ? lo : v > hi ? hi : v;
}
// the nonzeros still to come: 0-5, 6-7, 8-10, 11-14, 15-19, 20-26, 27+ (0-11)
static INLINE u32 q_nzb(u32 n) {
  if (n <= 5) return n;
  if (n <= 7) return 6;
  if (n <= 10) return 7;
  if (n <= 14) return 8;
  if (n <= 19) return 9;
  if (n <= 26) return 10;
  return 11;
}
// a signed prediction in 1/8 steps: 0-30, 15 for about zero
static INLINE u32 q_pb(i32 p8) {
  const u32 a = q_abs(p8), s = (u32)(p8 >> 31);
  u32 m = q_mb(a >> 2);
  m = a < 4 ? 0u : (m < 14 ? m : 14) + 1;
  return 15 + ((m ^ s) - s);
}
// a signed distance in 1/8 steps: 0-23
static INLINE int q_db(i64 d) {
  u64 a64 = q_abs64(d);
  u32 a = a64 > (1u << 30) ? (1u << 30) : (u32)a64;
  u32 m = q_mb(a >> 1);
  m = a < 2 ? 0u : m < 11 ? m : 11;
  return 12 + (int)(m ^ (u32)(d >> 63));
}
// rounded division by 8
// (halves away from zero: for p < 0, -((-p + 4) >> 3) = (p + 3) >> 3)
static INLINE i32 q_r8(i32 p) { return (p + 4 - (p < 0)) >> 3; }

// --- the numerics
// a 16-bit probability from the stretch domain (clamped to +-2047)
static INLINE u32 jv_squash(i32 d) { return pj_sq16[q_clamp<i32>(d, -2047, 2047) + 2048]; }
static INLINE i32 jv_stretch(u32 p16) { return pj_st16[(p16 >> 4) & 4095]; }
// a counter's rate by its count: 2 / (2n + 3), Q16
struct jv_recip_t {
  u32 r[1024];
  jv_recip_t() {
    for (u32 i = 0; i < 1024; i++) r[i] = 131072u / (2 * i + 3);
  }
};
static const jv_recip_t jv_recip;
// A counter (komla-jpeg's): a 22-bit probability of a 1 and a 10-bit count.
// Kept xor'ed with its starting state X, so that a table starts as zeros:
// X = 2^31 | 1 a probability of 1/2 seen once, 2^31 of 1/2 seen never.
// The update is komla-jpeg's (the distance to the target times 2/(2n+3))
// in 32-bit arithmetic -- the distance less its low 7 bits -- so that the
// AVX2 path, which updates 16 counters at once, gives the same.
enum : u32 { JV_X1 = 0x80000001u, JV_X0 = 0x80000000u };
static INLINE u32 jv_p16(u32 s, u32 X) { return (s ^ X) >> 16; }
static INLINE void jv_upd(u32& s, u32 X, u32 bit, u32 limit) {
  u32 e = s ^ X;
  u32 n = e & 1023, p = e >> 10;
  u32 d = bit ? (1u << 22) - p : p;
  u32 inc = ((d >> 7) * jv_recip.r[n]) >> 9;
  u32 np = bit ? p + inc : p - inc;
  u32 nn = n < limit ? n + 1 : n;
  s = ((np << 10) | nn) ^ X;
}
// the stretch table widened, for the gathers
struct jv_st32_t {
  i32 t[4096];
  jv_st32_t() {
    for (int i = 0; i < 4096; i++) t[i] = pj_st16[i];
  }
};
static const jv_st32_t jv_st32;
// the probability given the coder, P(1) in 16 bits
static INLINE u32 jv_clamp_p(u32 p) { return p < 16 ? 16 : p > 65520 ? 65520 : p; }

enum { JV_NIN = 24, JV_NX = 20, JV_WMAX = (1 << 18) - 1, JV_WINIT = 1 << 13, JV_WFINIT = 18000 };
// (version 83) an exact values' histogram (JModel::vh_): the magnitudes 0
// to 255 (255 and up as 255) coded at a component's place, a Fenwick tree
// of 256 cells (f[1..256], value v's at v + 1; f[256] the total), then
// the counts as they are (f[257..512]); halved where the total reaches
// kJhLim. Its input to the value mixers: JV_NH
enum { JH_N = 257 + 256, JV_NH = 20 };
// (version 86) the match model's input to the value mixers: JV_NM (the
// value at this place of a block before, JModel's mt_); its weights' start
// in the four first mixers JV_WM, its counters' rate 2^-JV_MR, and its
// states JV_MS (JModel::mt_state())
enum { JV_NM = 21, JV_WM = 1 << 14, JV_MR = 5, JV_MS = 80 };
// (version 148) the candidate's state at a decision, its rows of the fourth
// mixer and the final one (jv_fam's WH): the candidate's bit and the
// counter's confidence in it (its stretch against that bit below 0, under
// 256, under 768, more), or where the candidate's value is outside the
// decision's range how (mdv), 12 states, each by how the candidate was found
// and its misses (mt_state() / 5), 15
enum { JV_MHS = 12, JV_MH = JV_MHS * 15 };
// (version 142) the prefix counters' input to the value mixers: JV_NP
// (JModel's px_line(), jv_fam's pxl); its weights' start in the four first
// mixers JV_WM, as the match model's; (version 146) the same counter's
// again where its count is under 4 (jv_fam::pxw), JV_NQ, its weights' start
// 0
enum { JV_NP = 22, JV_NQ = 23 };
static INLINE u32 jv_mix(u32 h) {
  h ^= h >> 16, h *= 0x85ebca6bu, h ^= h >> 13, h *= 0xc2b2ae35u, h ^= h >> 16;
  return h;
}
// a DC's histogram: of the values -2048 to 2047 (those past as the ends)
enum { JD_B = 4096, JD_N = JD_B + 1 + JD_B };
static const u32 kJhLim = (u32)1 << 20;
// (B bins, a power of two: f[1..B] the tree, f[B] the total, the counts
// after it)
template <u32 B>
static INLINE void jh_addb(u32* f, u32 v) {
  u32* c = f + B + 1;
  c[v]++;
  for (u32 x = v + 1; x <= B; x += x & (0u - x)) f[x]++;
  if (f[B] >= kJhLim) {
    // (halved, the tree built again from the counts)
    for (u32 i = 0; i < B; i++) c[i] = (c[i] + 1) >> 1, f[i + 1] = c[i];
    for (u32 i = 1; i <= B; i++) {
      const u32 j = i + (i & (0u - i));
      if (j <= B) f[j] += f[i];
    }
  }
}
static INLINE void jh_add(u32* f, u32 v) { jh_addb<256>(f, v); }
static INLINE u32 jd_bin(i32 v) { return (u32)q_clamp<i32>(v + JD_B / 2, 0, JD_B - 1); }
// decision slots
enum { JS_ZERO = 0, JS_SIGN = 1, JS_EXP = 2, JS_M1 = 10, JS_M2 = 11, JS_M3 = 14 };

// a mixer's dot product and its update (komla-jpeg's Mixer)
// (N a multiple of 8; the AVX2 path gives the same sums lane by lane)
template <int N>
static INLINE i32 jv_dot(const i32* w, const i32* x) {
#ifdef PJPG_AVX2
  __m256i s = _mm256_setzero_si256();
  for (int i = 0; i < N; i += 8) {
    __m256i p = _mm256_mullo_epi32(_mm256_loadu_si256((const __m256i*)(w + i)), _mm256_loadu_si256((const __m256i*)(x + i)));
    s = _mm256_add_epi32(s, _mm256_srai_epi32(p, 4));
  }
  __m128i h = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  i32 t = _mm_cvtsi128_si32(h);
#else
  i32 t = 0;
  for (int i = 0; i < N; i++) t += (w[i] * x[i]) >> 4;
#endif
  return q_clamp<i32>(t >> 12, -2047, 2047);
}
template <int N>
static INLINE void jv_train(i32* w, const i32* x, i32 d, u32 bit, i32 lr) {
  i32 err = ((i32)bit << 16) - (i32)jv_squash(d);
  // (rounded: a floor's half step down, at every update, drove the weights
  // down where the steps are small; version 71)
  i32 e = (err * lr + 8192) >> 14;
#ifdef PJPG_AVX2
  // (x e + 512 by one vpmaddwd: each lane of x its low half and 1, of e
  // its low half and 512, the same where both are within 16 bits: x a
  // stretch's, or the final mixer's y[], e within 4 lr: bit()'s bound)
  const __m256i ve = _mm256_set1_epi32((i32)((u32)e & 0xffff) | (512 << 16)), hi = _mm256_set1_epi32(JV_WMAX),
                lo = _mm256_set1_epi32(-JV_WMAX), one = _mm256_set1_epi32(1 << 16);
  for (int i = 0; i < N; i += 8) {
    __m256i u = _mm256_srai_epi32(_mm256_madd_epi16(_mm256_blend_epi16(_mm256_loadu_si256((const __m256i*)(x + i)), one, 0xAA), ve), 10);
    __m256i v = _mm256_add_epi32(_mm256_loadu_si256((const __m256i*)(w + i)), u);
    _mm256_storeu_si256((__m256i*)(w + i), _mm256_max_epi32(_mm256_min_epi32(v, hi), lo));
  }
#else
  for (int i = 0; i < N; i++) w[i] = q_clamp<i32>(w[i] + ((x[i] * e + 512) >> 10), -JV_WMAX, JV_WMAX);
#endif
}

// the four first mixers' dot products (the same inputs) into y[0..3], and
// their updates: jv_dot() and jv_train() of each, the inputs loaded once
// and the four sums reduced together (the same sums: wrapping additions
// in another order)
static INLINE void jv_dot4(i32* const* w, const i32* x, i32* y) {
#ifdef PJPG_AVX2
  __m256i s[4];
  for (int k = 0; k < 4; k++) s[k] = _mm256_setzero_si256();
  for (int i = 0; i < JV_NIN; i += 8) {
    const __m256i xv = _mm256_loadu_si256((const __m256i*)(x + i));
    for (int k = 0; k < 4; k++)
      s[k] = _mm256_add_epi32(s[k], _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_loadu_si256((const __m256i*)(w[k] + i)), xv), 4));
  }
  const __m256i c = _mm256_hadd_epi32(_mm256_hadd_epi32(s[0], s[1]), _mm256_hadd_epi32(s[2], s[3]));
  __m128i t = _mm_add_epi32(_mm256_castsi256_si128(c), _mm256_extracti128_si256(c, 1));
  t = _mm_max_epi32(_mm_min_epi32(_mm_srai_epi32(t, 12), _mm_set1_epi32(2047)), _mm_set1_epi32(-2047));
  _mm_storeu_si128((__m128i*)y, t);
#else
  for (int k = 0; k < 4; k++) y[k] = jv_dot<JV_NIN>(w[k], x);
#endif
}
#ifdef PJPG_AVX2
template <bool G>
#endif
static INLINE void jv_train4(i32* const* w, const i32* x, const i32* y, u32 bit, i32 lr) {
#ifdef PJPG_AVX2
  // (the four errors together: y[] is jv_dot4()'s, within -2047 .. 2047,
  // so jv_squash() needs no clamp; each lane's u16 by a 32-bit gather of
  // the cell before it and itself, the high half; G false, by loads)
  __m128i sq;
  if (G) {
    const __m128i y4 = _mm_add_epi32(_mm_loadu_si128((const __m128i*)y), _mm_set1_epi32(2047));
    sq = _mm_srli_epi32(_mm_i32gather_epi32((const int*)pj_sq16, y4, 2), 16);
  } else
    sq = _mm_setr_epi32(pj_sq16[y[0] + 2048], pj_sq16[y[1] + 2048], pj_sq16[y[2] + 2048], pj_sq16[y[3] + 2048]);
  const __m128i e4 = _mm_srai_epi32(
      _mm_add_epi32(_mm_mullo_epi32(_mm_sub_epi32(_mm_set1_epi32((i32)bit << 16), sq), _mm_set1_epi32(lr)), _mm_set1_epi32(8192)),
      14);
  // (x e + 512 by one vpmaddwd, as jv_train()'s: x's lanes' high halves
  // made 1 once for the four, e's 512)
  const __m128i e4p = _mm_or_si128(_mm_and_si128(e4, _mm_set1_epi32(0xffff)), _mm_set1_epi32(512 << 16));
  __m256i ve[4];
  for (int k = 0; k < 4; k++) ve[k] = _mm256_permutevar8x32_epi32(_mm256_castsi128_si256(e4p), _mm256_set1_epi32(k));
  const __m256i hi = _mm256_set1_epi32(JV_WMAX), lo = _mm256_set1_epi32(-JV_WMAX), one = _mm256_set1_epi32(1 << 16);
  for (int i = 0; i < JV_NIN; i += 8) {
    const __m256i xv = _mm256_blend_epi16(_mm256_loadu_si256((const __m256i*)(x + i)), one, 0xAA);
    for (int k = 0; k < 4; k++) {
      __m256i u = _mm256_srai_epi32(_mm256_madd_epi16(xv, ve[k]), 10);
      __m256i v = _mm256_add_epi32(_mm256_loadu_si256((const __m256i*)(w[k] + i)), u);
      _mm256_storeu_si256((__m256i*)(w[k] + i), _mm256_max_epi32(_mm256_min_epi32(v, hi), lo));
    }
  }
#else
  for (int k = 0; k < 4; k++) jv_train<JV_NIN>(w[k], x, y[k], bit, lr);
#endif
}

#ifdef PJPG_AVX2
// A decision's 16 counters, as jv_fam::bit() reads and updates them: by
// AVX2 gathers (G: from gbase, at roff[i] + n) or by loads (from row[i] +
// n, the cells as read kept in c). Their states unxor'ed in e0 and e1, and
// their probabilities stretched in x[0..15]
template <bool G>
static INLINE void jv_rd16(const u32* gbase, const i32* roff, u32* const* row, int n, __m256i& e0, __m256i& e1, u32* c, i32* x) {
  if (G) {
    const __m256i vn = _mm256_set1_epi32(n), X = _mm256_set1_epi32((int)JV_X1);
    e0 = _mm256_xor_si256(_mm256_i32gather_epi32((const int*)gbase, _mm256_add_epi32(_mm256_load_si256((const __m256i*)roff), vn), 4), X);
    e1 = _mm256_xor_si256(_mm256_i32gather_epi32((const int*)gbase, _mm256_add_epi32(_mm256_load_si256((const __m256i*)(roff + 8)), vn), 4), X);
    _mm256_storeu_si256((__m256i*)x, _mm256_i32gather_epi32(jv_st32.t, _mm256_srli_epi32(e0, 20), 4));
    _mm256_storeu_si256((__m256i*)(x + 8), _mm256_i32gather_epi32(jv_st32.t, _mm256_srli_epi32(e1, 20), 4));
  } else {
    for (int i = 0; i < 16; i++) c[i] = row[i][n] ^ JV_X1;
    e0 = _mm256_setr_epi32((int)c[0], (int)c[1], (int)c[2], (int)c[3], (int)c[4], (int)c[5], (int)c[6], (int)c[7]);
    e1 = _mm256_setr_epi32((int)c[8], (int)c[9], (int)c[10], (int)c[11], (int)c[12], (int)c[13], (int)c[14], (int)c[15]);
    const i32* st = jv_st32.t;
    _mm256_storeu_si256((__m256i*)x, _mm256_setr_epi32(st[c[0] >> 20], st[c[1] >> 20], st[c[2] >> 20], st[c[3] >> 20], st[c[4] >> 20],
                                                       st[c[5] >> 20], st[c[6] >> 20], st[c[7] >> 20]));
    _mm256_storeu_si256((__m256i*)(x + 8), _mm256_setr_epi32(st[c[8] >> 20], st[c[9] >> 20], st[c[10] >> 20], st[c[11] >> 20],
                                                             st[c[12] >> 20], st[c[13] >> 20], st[c[14] >> 20], st[c[15] >> 20]));
  }
}
// jv_upd() of 8 counters (e: their states, unxor'ed; c as jv_rd16() kept
// them, its loads' way), into o
template <bool G>
static INLINE void jv_vupd(__m256i e, const u32* c, u32 bit, u32 lim, u32* o) {
  const __m256i m10 = _mm256_set1_epi32(1023);
  __m256i n = _mm256_and_si256(e, m10), p = _mm256_srli_epi32(e, 10), r;
  if (G)
    r = _mm256_i32gather_epi32((const int*)jv_recip.r, n, 4);
  else {
    const u32* rr = jv_recip.r;
    r = _mm256_setr_epi32((int)rr[c[0] & 1023], (int)rr[c[1] & 1023], (int)rr[c[2] & 1023], (int)rr[c[3] & 1023],
                          (int)rr[c[4] & 1023], (int)rr[c[5] & 1023], (int)rr[c[6] & 1023], (int)rr[c[7] & 1023]);
  }
  // (by the bit's mask, not a branch: a sign's or a mantissa bit's, which
  // nothing after branches on, the predictor misses half the time)
  const __m256i M = _mm256_set1_epi32(-(i32)bit);
  __m256i d = _mm256_blendv_epi8(p, _mm256_sub_epi32(_mm256_set1_epi32(1 << 22), p), M);
  __m256i inc = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_srli_epi32(d, 7), r), 9);
  __m256i np = _mm256_blendv_epi8(_mm256_sub_epi32(p, inc), _mm256_add_epi32(p, inc), M);
  __m256i nn = _mm256_sub_epi32(n, _mm256_cmpgt_epi32(_mm256_set1_epi32((int)lim), n));
  __m256i s = _mm256_xor_si256(_mm256_or_si256(_mm256_slli_epi32(np, 10), nn), _mm256_set1_epi32((int)JV_X1));
  _mm256_store_si256((__m256i*)o, s);
}
// the 16 updated, by the bit, written back
template <bool G>
static INLINE void jv_wr16(u32* gbase, const i32* roff, u32* const* row, int n, __m256i e0, __m256i e1, const u32* c, u32 bit, u32 lim) {
  alignas(32) u32 o[16];
  jv_vupd<G>(e0, c, bit, lim, o), jv_vupd<G>(e1, c + 8, bit, lim, o + 8);
  if (G)
    for (int i = 0; i < 16; i++) gbase[roff[i] + n] = o[i];
  else
    for (int i = 0; i < 16; i++) row[i][n] = o[i];
}
#endif

// an APM (komla-jpeg's): 33 points a row, the probability interpolated
// between the two about the stretch domain's d; a row's plain start the
// identity (plain()), a primed one's (version 92) prior.inc's
struct jv_apm {
  u16* t;
  u32 idx, wt;
  static u16 plain(int j) {
    u32 v = jv_squash((j - 16) * 128);
    return (u16)(v < 65535 ? v : 65535);
  }
  // every row the plain one (made once, then copied: a small image's
  // start is mostly such fills)
  void Init(sz rows) {
    t = (u16*)mem_alloc(rows * 33 * sizeof(u16));
    if (!rows) return;
    for (int j = 0; j < 33; j++) t[j] = plain(j);
    for (sz i = 1; i < rows; i++) memcpy(t + i * 33, t, 33 * sizeof(u16));
  }
  void Quit() { mem_free(t), t = nullptr; }
  INLINE u32 pp(i32 d, sz row) {
    u32 dd = (u32)(q_clamp<i32>(d, -2047, 2047) + 2048);
    u32 w = dd & 127;
    idx = (u32)(row * 33 + (dd >> 7));
    wt = w;
    return ((u32)t[idx] * (128 - w) + (u32)t[idx + 1] * w) >> 7;
  }
  INLINE void upd(u32 bit, int rate) {
    i32 target = bit ? 65535 : 0;
    i32 w = (i32)wt;
    u16& a = t[idx];
    // (rounded, version 71)
    const i32 h = 64 << rate;
    a = (u16)((i32)a + ((((target - (i32)a) * (128 - w)) + h) >> (7 + rate)));
    u16& b = t[idx + 1];
    b = (u16)((i32)b + ((((target - (i32)b) * w) + h) >> (7 + rate)));
  }
};

// (version 151) The value coders' closed forms: a decision's stretched
// probability under a two-sided exponential distribution of centre mu and
// scale s (1/8 steps), from no table of its tails' masses and with no
// division (before: set_param()). With m = |mu|, the magnitude lo or more
// is a or more by
//   ln p/(1-p) = max(0, m - lo) / s - ln(e^((a - lo) / s) - 1),
// a mantissa bit (a the middle of its range, 2d wide) is 1 by
//   clamp(m - a, -d, d) / s,
// and the value of magnitude v is negative by
//   -2 clamp(mu, -v, v) / s
// (the mass on the centre's far side left out). In 1/256 of a natural
// unit, as jv_stretch(). A logistic distribution's differ from them by
// ln(1 + e^(-|d| / s)) at each bend d (jl_bend()).
//
// jlt.t[s], s from 2 to 4095: 65536 / s, at most 32767, in the low half,
// 256 ln(s) in the high one ([0], [1]: no prediction, every form 0)
struct jl_tab {
  u32 t[4096];
  constexpr jl_tab() : t() {
    for (u32 s = 2; s < 4096; s++) {
      u32 n = 11;
      while (s >> n == 0) n--;
      // (its log2: the whole part n, then 12 bits by squaring)
      u64 m = (u64)s << (30 - n);
      u32 l = n;
      for (int i = 0; i < 12; i++) {
        m = (m * m) >> 30, l *= 2;
        if (m >> 31) m >>= 1, l++;
      }
      const u32 rc = (65536 + s / 2) / s, ln = (u32)(((u64)l * 45426 + (1u << 19)) >> 20);  // (45426: 2^16 ln 2)
      t[s] = (rc < 32767 ? rc : 32767) | ln << 16;
    }
  }
};
static constexpr jl_tab jlt{};
// 256 ln(1 + e^(-v / 256)), v under 2048 (x: e^(-v / 256), 30 bits)
struct jl_btab {
  u8 t[2048];
  constexpr jl_btab() : t() {
    u64 x = (u64)1 << 30;
    for (int v = 0; v < 2048; v++) {
      u64 m = ((u64)1 << 30) + x;
      u32 l = 0;
      if (m >> 31) m >>= 1, l = 1;
      for (int i = 0; i < 12; i++) {
        m = (m * m) >> 30, l *= 2;
        if (m >> 31) m >>= 1, l++;
      }
      t[v] = (u8)(((u64)l * 45426 + (1u << 19)) >> 20);
      x = (x * 1069555701u) >> 30;
    }
  }
};
static constexpr jl_btab jlb{};
// a logistic distribution's bend, d (1/8 steps) from its centre
static INLINE i32 jl_bend(i32 d, u32 t) {
  const i32 a = (i32)q_abs(d), v = ((a < 32767 ? a : 32767) * (i32)(t & 0xffff)) >> 8;
  return jlb.t[v < 2047 ? v : 2047];
}
// 256 ln(8 2^e), an exponent bit's a - lo; the zero decision's, 4
static const i32 jl_ln8[15] = {532, 710, 887, 1065, 1242, 1420, 1597, 1774, 1952, 2129, 2307, 2484, 2662, 2839, 3017};
static const i32 kJlLn4 = 355;
// -ln(e^(D / s) - 1), D in 1/8 steps, k its 256 ln: with t = D / s,
// -ln(t) - t / 2 - t^2 / 24, at least -t
static INLINE i32 jl_g(i32 D, i32 k, u32 t) {
  const i32 v = (D * (i32)(t & 0xffff)) >> 8, T = v < 2047 ? v : 2047;
  const i32 h = (i32)(t >> 16) - k - ((T * (2048 + ((T * 171) >> 8))) >> 12);
  return h > -T ? h : -T;
}
// that a magnitude (am the prediction's) of lo or more is lo + D or more
// (k: 256 ln D); that one within d of a is above it; that the value of
// magnitude m is negative (mu the prediction)
static INLINE i32 jl_up(i32 am, i32 lo, i32 D, i32 k, u32 t) {
  return ((q_clamp<i32>(am - lo, 0, 32767) * (i32)(t & 0xffff)) >> 8) + jl_g(D, k, t);
}
static INLINE i32 jl_half(i32 am, i32 a, i32 d, u32 t) { return (q_clamp<i32>(am - a, -d, d) * (i32)(t & 0xffff)) >> 8; }
static INLINE i32 jl_sign(i32 mu, i32 m, u32 t) { return -((q_clamp<i32>(mu, -m, m) * (i32)(t & 0xffff)) >> 7); }
// (version 151) a value's eight predictions, one by one (1/8 steps), and
// their scales' jlt.t (0: none): their closed forms, the mean of each two,
// are the mixers' last four inputs where nothing else takes those
struct jzx {
  alignas(32) i32 mu[8];
  u32 t[8];
};

template <int f_DEC, class C>
struct jv_fam {
  static constexpr int ENC = f_DEC == 0;
  typedef typename C::T T;
  tc_rc<f_DEC>* rc;
  T* t;
  u32* tab[16];      // the counter tables
  u32* row[16];      // the rows selected
  u32 *zrow, *gt;    // the distance counters (z's rows), the sign counters
  i32 *W[4], *WF;    // the mixers' weights
  // (version 148) where mvh, the fourth mixer's rows and the final one's by
  // the candidate's state (JV_MH x 16 rows of JV_NIN, then as many of 8:
  // hopen(), on the first decision that takes them), their start each the
  // fourth mixer's row of pin 0 (its eighth) and the final one's first row
  // (wh3, whf: wire()'s, prime_w()'s)
  i32* WH;
  bool mvh;
  i32 wh3[16 * JV_NIN], whf[16 * 8];
  jv_apm A[3];
  i32 wm[3];         // the mixers' rows selected (m0, m1, m2), times 16
  sz ar0, ar1;       // the APMs'
  i32* wb[3];        // (select()) the first three mixers' rows of slot 0, and the final one's
  i32* wfb;
  u16* ab[2];        // and the first two APMs'
  i32 lr;            // the first mixers' rate now
  i32 lr1, lrf1;     // it after the boost, and the final mixer's (rates(), boost())
  bool rpr;          // a primed start's (rising halfway to the plain one's: tc_rise())
  i32 lrb;           // its boost at the start (C::lrb; half that primed)
  u8 hb[16];         // a table's row: its context hashed to hb bits, or (0) the context
  // a large table's rows (kPackMin or more) placed from its start as the
  // coder first reaches them: row r of table i (bit i of pkm) at tab[i] +
  // (dir[i][r] - 1) * 16 (dir[i][r] 0: not yet reached), nsl[i] of them
  // placed (dirm: the directories' mapping, dirn its bytes; pkm 0 after
  // unpack(): row r at tab[i] + r * 16, as a smaller table's always). A
  // directory's entries are 16 bits (a table has at most 2^16 rows: its
  // context hashed to 16 bits at most, cap()), a table reaching 65,535 rows
  // placed unpacked alone (place()): half the bytes for the cache, the
  // lookup the time it took (A10 decompressed 2 % faster, a q75 Kodak photo
  // 1.3 to 3 %). The
  // rows reached are few and far apart (contexts hashed, or combinations of
  // variables of which few occur), and each made a page of 4 KB: packed,
  // A10's tables take about 23 MB of pages with the directories' instead
  // of 93 (every table packed, 21 MB, but each value's rows looked up in 16
  // directories, not 0 to 15). Where a row lies changes nothing coded
  // (version 156: the DC's from 1,025, its tables larger than they were and
  // each image's DCs few)
  static constexpr sz kPackMin = jv_full<typename C::V>::dc ? 1025 : 5121;
  // (version 155) the trained start of such a table's rows, each written as
  // it is placed: csi[i][r] where row r's 16 codes lie in csc (0: a plain
  // start), cst their cells; of the larger tables a photograph reaches
  // a part (ac's four of 6,688 to 12,792 contexts of version 155 all
  // written as a state starts: 7 MB more)
  u32* csi[16];
  u32* csim;  // (the indices' memory; null: none)
  const u8* csc;
  u32 cst[256];
  u16* dir[16];
  u32 nsl[16];
  u16* dirm;
  sz dirn;
  u32 pkm;
#ifdef PJPG_AVX2
  // the counters by gathers (vg) or by loads (jv_rd16()): by gathers only
  // where the tables lie within reach of gbase, and there by whichever of
  // the two takes less time. On a CPU whose gathers are slow (Intel's of
  // 2015 to 2021 with the microcode against Gather Data Sampling, AMD's Zen
  // 2) loads do; on others gathers. So the first kGtN values are timed
  // (rdtsc), by gathers and by loads in turn (gtn of them left), their
  // decisions counted (gtc), and the way of the least time a decision taken
  // from then on (gt_end()). Either way the same is coded.
  static constexpr u32 kGtN = 4096;
  static constexpr u64 kGtMax = 50000;  // (a value's time past this: an interrupt's, not counted)
  bool vg;
  u32* gbase;
  alignas(32) i32 roff[16];   // the rows selected, from gbase
  __m256i ve0, ve1;           // the cells of this decision, as read
  alignas(32) u32 vc[16];     // (and as the loads read them)
  u32 gtn, gtc, gtb[2];       // (the timed values' decisions by gathers, by loads)
  u64 gts[2];                 // (and their times)
  struct gt_val {
    jv_fam* f;
    u64 t0;
    u32 c0;
    INLINE ~gt_val() {
      if (f) f->gt_end(t0, c0);
    }
  };
  NOINLINE void gt_end(u64 t0, u32 c0) {
    const u64 t = __builtin_ia32_rdtsc() - t0;
    if (t < kGtMax) gts[vg] += t, gtb[vg] += gtc - c0;
    vg = !vg;
    if (!--gtn) {
      vg = gts[1] * gtb[0] <= gts[0] * gtb[1];
      if (!vg) __atomic_store_n(&jv_gslow, 1, __ATOMIC_RELAXED);
    }
  }
#endif
  // the decision's
  i32 x[JV_NIN];
  u32* dc;           // the distance (or sign) counter
  u32 dcx;           // its starting state
  // the parametric model of the value: centre and scale in 1/8 steps
  // (ps8 0: none), and the inputs it gives the decision
  i32 pmu8, ps8, pin, pin2;
  // (version 83) the exact values' histogram of this value's place (jh_add();
  // null: none), whose input to the decision is x[JV_NH] (0 but while a
  // value takes it)
  const u32* hf;
  // (version 86) the match model (JModel's mt_), on where mon: mcv the
  // value at this place of the block taken as the candidate, mb the
  // match's state (0 to JV_MS - 1); mp, by state and decision class (bit()'s
  // K; a zero decision's 4 where the candidate's value is not 0),
  // P(the decision as the candidate's) in 16 bits; mexp the bit that is the
  // candidate's at the decision (-1: none) and mi its counter. Its input,
  // x[JV_NM], is that probability stretched, as a vote for mexp (0 where
  // the candidate's value is outside the decision's range: already wrong)
  bool mon;
  i32 mcv;
  int mb, mexp, mi;
  u16 mp[JV_MS * 8];
  // (version 148) where the candidate's value is outside the decision's
  // range (mset()): 1 it is 0 under the range, 2 not 0 under it, 3 at or
  // over its end under twice it, 4 more; 0 inside or no candidate
  int mdv;
  // (a decision whether the magnitude is a or more, given lo or more and,
  // where b, under b)
  INLINE void mset(int K, i64 a, i64 lo, i64 b) {
    if (!mon) {
      mdv = 0;
      return;
    }
    const i64 c = q_abs(mcv);
    if (c < lo || (b && c >= b)) {
      x[JV_NM] = 0, mexp = -1, mdv = c < lo ? (c ? 2 : 1) : c < 2 * b ? 3 : 4;
      return;
    }
    mdv = 0;
    if (K == 0 && mcv) K = 4;
    mexp = c >= a, mi = mb * 8 + K;
    const i32 s = jv_stretch(mp[mi]);
    x[JV_NM] = mexp ? s : -s;
  }
  INLINE void mset_sign(i64 m) {
    if (!mon) {
      mdv = 0;
      return;
    }
    if (!mcv || q_abs(mcv) != m) {
      const i64 c = q_abs(mcv);
      x[JV_NM] = 0, mexp = -1, mdv = c < m ? (c ? 2 : 1) : c < 2 * m ? 3 : 4;
      return;
    }
    mdv = 0;
    mexp = mcv < 0, mi = mb * 8 + 1;
    const i32 s = jv_stretch(mp[mi]);
    x[JV_NM] = mexp ? s : -s;
  }
  INLINE void mupd(u32 b) {
    if (mexp < 0) return;
    u16& p = mp[mi];
    if ((int)b == mexp)
      p = (u16)(p + ((65535 - p) >> JV_MR));
    else
      p = (u16)(p - (p >> JV_MR));
    mexp = -1, x[JV_NM] = 0;
  }
  // (version 142) the prefix counters (JModel::px_line()): pxl, where not
  // null, the value's line of the table (64 bytes: two slots of 16 cells,
  // a slot's first its check, the others 15 counters of a 12-bit P(1) and
  // a 4-bit count, 0 where not seen), the block's symbols so far and the
  // family picking it and pxc the check. value() takes the line's slot
  // whose check is pxc, or clears the one of the fewer visits (its first
  // counter's count) for it; each decision then the counter of its node
  // in the value's tree of decisions, pxd (1 the first, 2 pxd + b the one
  // after b; nodes 1 to 8 a counter each, the deeper ones the slot's last
  // 7 by a hash). Its input, x[JV_NP], is the counter's probability
  // stretched (0 where not seen); the counter learns at the rate 2 / (2n +
  // 3) of its count n, up to 15 (there, from version 145, 2 / 99: kPxR145)
  u16* pxl;
  u16 pxc;
  u32 pxd, pxi;
  // (version 144) x[JV_NP] the stretch doubled: mma.jpg 0.04 %
  // smaller, web pages 0.2 %, screenshots 0.1 %, text and code 0.03 %
  // larger (x 2.5: code 0.3 % larger; x 1.5, x 3: mma.jpg larger)
  // (version 145) a counter's rate at its count's top 2 / 99 (fam.inc's
  // kPxR145); and a prefix not in its line takes the slot of the fewer
  // visits only where that slot's first counter has 1 or none, else that
  // count drops by one and the value has no prefix input (its owner
  // decays): mma.jpg 0.043 % smaller, with the edges' counts' slots so too
  // (JModel::px_take()) 0.046 % (at 2 or 4 visits 0.028 % and 0.017 %
  // smaller, at 0 0.015 % larger), drawn images the same within a byte
  // (version 146) a counter of a count 1 to PXW an input of its own
  // too, x[JV_NQ] (its stretch, not doubled; its weights' start 0): the
  // mixers learn how far to trust a counter seen a few times. mma.jpg
  // 0.067 % smaller, its crops 0.055 % to 0.063 %, web pages 0.022 %, the
  // other drawn images within 6 bytes (a count of 1 alone: mma.jpg 0.059 %;
  // to 2 0.064 %, web pages 0.035 %; to 5 0.068 %, web pages 0.019 %; the
  // stretch doubled, any of these counts: code90.jpg 0.34 % larger; the
  // weights' start 8192 0.002 % larger, 16384 0.008 %; the counter in
  // x[JV_NQ] alone, not in x[JV_NP] too, 0.004 % larger; counts of 15 there,
  // not of few, 0.012 % larger)
  static constexpr u32 PXW = 3;
  INLINE void pxslot() {
    u16* s = pxl[0] == pxc ? pxl : pxl[16] == pxc ? pxl + 16 : nullptr;
    if (!s) {
      s = (pxl[17] & 15) < (pxl[1] & 15) ? pxl + 16 : pxl;
      if ((s[1] & 15) > 1) {
        s[1] = (u16)(s[1] - 1);
        pxl = nullptr;
        return;
      }
      s[0] = pxc;
      memset(s + 1, 0, 15 * sizeof(u16));
    }
    pxl = s, pxd = 1;
  }
  INLINE void pxset() {
    pxi = pxd <= 8 ? pxd : 9 + (u32)(((u64)jv_mix(pxd) * 7) >> 32);
    const u32 c = pxl[pxi], n = c & 15;
    const i32 s = (i32)pj_st16[c >> 4];
    x[JV_NP] = n ? s * 2 : 0;
    x[JV_NQ] = n - 1 < PXW ? s : 0;
  }
  INLINE void pxupd(u32 b) {
    const u32 c = pxl[pxi], n = c & 15;
    i32 p = n ? (i32)(c >> 4) : 2048;
    p += (i32)(((i64)((b ? 4095 : 0) - p) * (i32)(n < 15 ? jv_recip.r[n] : kPxR145)) >> 16);
    p = p < 1 ? 1 : p > 4094 ? 4094 : p;
    pxl[pxi] = (u16)((u32)p << 4 | (n + (n < 15)));
    pxd = pxd < 0x10000u ? 2 * pxd + b : (jv_mix(2 * pxd + b) | 0x10000u);
    x[JV_NP] = x[JV_NQ] = 0;
  }
  // (a DC's family, HDC: version 84) hf a histogram of the values
  // (jd_bin()), not of the magnitudes, and hpc the prediction the value
  // coded is from
  i32 hpc;
  // a shadow (version 15, Model::vpair()): dry, the values given are learnt
  // but not coded (decompressing too: the other set decoded them); meter,
  // the bits each decision would take added to cost (in 1/65536 bits)
  bool dry, meter;
  u64 cost;
  // (version 151) zon: the forms of a value's predictions (zx: the value to
  // code's) are x[20..23], in a plane that has none of these inputs' own
  // (x[JV_NH], x[JV_NM], x[JV_NP], x[JV_NQ]). The two uses have weights of
  // their own: those of the plane's in the mixers, the other's meanwhile in
  // zw (four a row, W[0]'s rows first), changed over by zmode()
  bool zon;
  const jzx* zx;
  i32* zw;
  static INLINE int psn() { return C::psn; }  // (value()'s scale)
  static constexpr bool HZX = jv_full<typename C::V>::zx;  // (the family's values have predictions: ed's, dc's)
  static INLINE sz zrows() { return ((sz)C::kM0 + C::kM1 + C::kM2 + 16) * 16; }
  // a plane's forms, as it starts
  void forms(bool on) {
    TC_DUMP(rec('F', (int)on));
    zmode(on);
  }
  void zmode(bool on) {
    if (!HZX || on == zon || !W[0]) return;
    zon = on;
    const sz n[4] = {(sz)C::kM0 * 16, (sz)C::kM1 * 16, (sz)C::kM2 * 16, 16 * 16};
    i32* z = zw;
    for (int i = 0; i < 4; i++)
      for (sz k = 0; k < n[i]; k++, z += 4)
        for (int j = 0; j < 4; j++) {
          i32& w = W[i][k * JV_NIN + JV_NX + j];
          const i32 v = w;
          w = z[j], z[j] = v;
        }
    for (int j = JV_NX; j < JV_NIN; j++) x[j] = 0;
  }
  i64 pinv;  // 2^32 / ps8, rounded up
  // the tail masses of the value's last few bounds (tail(): one decision's
  // bounds are mostly the last one's), cleared at each value
  i64 tk[4], tm[4][2];
  int tn;
  static constexpr int FULL = jv_full<typename C::V>::m, START = jv_full<typename C::V>::s,
                       PARAM = jv_full<typename C::V>::par, HDC = jv_full<typename C::V>::dc;
  u16 lp[16 * 16];  // P(0) of a mantissa bit below the FULL, by exponent and place
#ifdef PJPG_DUMP
  // (the dump, IDX/famtune.cpp: R as the model starts, C a cap(), L a
  // boost(), M the variables of a value at make_select(), V a value() and
  // what it is given)
  tc_dump dump_;
#endif

  void Init() {
    csim = nullptr;
    for (int i = 0; i < 16; i++) csi[i] = nullptr;
    rc = nullptr, t = nullptr;
    dirm = nullptr, dirn = 0, pkm = 0;
    for (int i = 0; i < 4; i++) W[i] = nullptr;
    WF = nullptr, WH = nullptr, mvh = false;
    for (int i = 0; i < 3; i++) A[i].t = nullptr;
    pmu8 = ps8 = pin = pin2 = 0;
    hf = nullptr, hpc = 0;
    mon = false, mcv = 0, mb = 0, mexp = -1, mi = 0, mdv = 0;
    for (int i = 0; i < JV_MS * 8; i++) mp[i] = 49152;
    pxl = nullptr, pxc = 0, pxd = pxi = 0;
    dry = meter = false, cost = 0;
    zon = false, zx = nullptr, zw = nullptr;
    rates(false), lrb = C::lrb;
    ptab = patab = nullptr, csn = nullptr;
    for (int i = 0; i < JV_NIN; i++) x[i] = 0;
    for (int i = 0; i < 16; i++) hb[i] = (u8)C::hc[i];
    for (int i = 0; i < 16 * 16; i++) lp[i] = 32768;
#ifdef PJPG_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  // at most 2^bits rows of each table of more than kCsRows (a small image
  // touches fewer cache lines; those of up to kCsRows have a start by context)
  void cap(int bits) {
    TC_DUMP(rec('C', bits));
    for (int i = 0; i < 16; i++) hb[i] = (u8)(C::kc[i] > Max((sz)1 << bits, kCsRows) ? bits : C::hc[i]);
  }
  void Quit() {
#ifdef PJPG_DUMP
    dump_.Quit();
#endif
    if (ENC && ptab) told(true), ptab = patab = nullptr;
    if (ENC && csn) {
      prior_train->g.lock();
      pctab->add(csn, cs_rows_n());
      prior_train->g.unlock();
      mem_free(csn), csn = nullptr;
    }
    for (int i = 0; i < 4; i++) mem_free(W[i]), W[i] = nullptr;
    mem_free(WF), WF = nullptr, mem_free(WH), WH = nullptr, mem_free(zw), zw = nullptr;
    for (int i = 0; i < 3; i++)
      if (A[i].t) A[i].Quit();
    if (dirm) tc_unmap(dirm, dirn), dirm = nullptr, dirn = 0, pkm = 0;
    cs_drop();
  }
  void cs_drop() {
    mem_free(csim), csim = nullptr;
    for (int i = 0; i < 16; i++) csi[i] = nullptr;
  }
  // (version 154) the family as wire() left it, its mixers and APMs aside,
  // which prime_w() and prime_apm() write whole: each table's rows zeros
  // again in place (of a packed one the rows handed out, and its
  // directory), for a new mapping's pages take longer to make than these
  // to clear. False, nothing done, where a packed table's rows lie where
  // their contexts put them (unpack(), spill())
  bool again() {
    u32 pk = 0;
    for (int i = 0; i < 16; i++) pk |= (u32)packed(i) << i;
    if (pkm != pk) return false;
    for (int i = 0; i < 16; i++) {
      const bool p = pk >> i & 1;
      memset(tab[i], 0, (p ? (sz)nsl[i] : C::kc[i]) * 16 * sizeof(u32));
      if (p) memset(dir[i], 0, C::kc[i] * sizeof(u16)), nsl[i] = 0;
      hb[i] = (u8)C::hc[i];
    }
    memset(C::Z(t), 0, (sz)C::kZ * 24 * 16 * sizeof(u32));
    mem_free(WH), WH = nullptr, mvh = false;
    zon = false;
    for (int i = 0; i < JV_NIN; i++) x[i] = 0;
    for (int i = 0; i < JV_MS * 8; i++) mp[i] = 49152;
    for (int i = 0; i < 16 * 16; i++) lp[i] = 32768;
#ifdef PJPG_DUMP
    dump_.Quit(), dump_.Init(ENC ? C::name() : nullptr);
#endif
    return true;
  }
  static i32* mixer(sz rows, int n, i32 init) {
    i32* w = (i32*)mem_alloc(rows * n * sizeof(i32));
    for (sz i = 0; i < rows * n; i++) w[i] = init;
    return w;
  }
  // (pjpg p counts a start's rows by their places: saw())
  static bool packed(int i) { return C::kc[i] >= kPackMin && !(ENC && prior_train && cs_tab(i)); }
  void wire(T* tt, tc_rc<f_DEC>* r) {
    t = tt, rc = r;
    for (int i = 0; i < 16; i++) tab[i] = C::tab(t, i);
    dirn = 0, pkm = 0;
    for (int i = 0; i < 16; i++)
      if (packed(i)) dirn += C::kc[i] * sizeof(u16), pkm |= 1u << i;
    dirm = pkm ? (u16*)tc_map(dirn, "a value family's rows") : nullptr;
    for (sz i = 0, o = 0; i < 16; i++) {
      dir[i] = pkm >> i & 1 ? dirm + o : nullptr, nsl[i] = 0;
      if (pkm >> i & 1) o += C::kc[i];
    }
#ifdef PJPG_AVX2
    gbase = tab[0];
    vg = true;
    for (int i = 0; i < 16; i++) {
      i64 lo = (i64)(tab[i] - gbase), hi = lo + (i64)C::kc[i] * 16;
      if (lo < -((i64)1 << 30) || hi > ((i64)1 << 30)) vg = false;
    }
    gtn = vg ? kGtN : 0, gtc = 0, gtb[0] = gtb[1] = 0, gts[0] = gts[1] = 0;
#endif
    W[0] = mixer((sz)C::kM0 * 16, JV_NIN, JV_WINIT);
    W[1] = mixer((sz)C::kM1 * 16, JV_NIN, JV_WINIT);
    W[2] = mixer((sz)C::kM2 * 16, JV_NIN, JV_WINIT);
    W[3] = mixer(16 * 16, JV_NIN, JV_WINIT);
    WF = mixer((sz)C::kM0 * 16, 8, JV_WFINIT);
    if (HZX) zw = mixer(zrows(), 4, 0);
    zon = false;
    // (the final mixer's unused inputs are zeros: their weights never move)
    for (int k = 0; k < 3; k++) A[k].Init(apm_rows(k));
    hzero();
    whsnap();
  }
  // (version 148) the start of the rows by the candidate's state (wh3, whf)
  void whsnap() {
    memcpy(wh3, W[3] + (sz)8 * 16 * JV_NIN, sizeof wh3);
    memcpy(whf, WF, sizeof whf);
  }
  // (version 148) the rows by the candidate's state, made as the first
  // decision takes them: an archive without a plane whose blocks repeat
  // never takes their 0.35 MB a family
  NOINLINE void hopen() {
    WH = (i32*)mem_alloc((sz)JV_MH * 16 * (JV_NIN + 8) * sizeof(i32));
    for (int j = 0; j < JV_MH; j++) {
      memcpy(WH + (sz)j * 16 * JV_NIN, wh3, sizeof wh3);
      memcpy(WH + (sz)JV_MH * 16 * JV_NIN + (sz)j * 16 * 8, whf, sizeof whf);
    }
  }
  // the APMs' rows: a0's and a1's contexts' 16 each, the third's 32 x 16
  static sz apm_rows(int k) { return (sz)(k == 0 ? C::kS0 : k == 1 ? C::kS1 : 32) * 16; }
  // (version 83) the histogram's input's weights at the start, in the four
  // first mixers: 0 (its input at the start is noise: 8192, the other
  // inputs' start, took 0.003 % more of 52 files; 2048 as much as 0);
  // (version 86) the match model's, JV_WM (twice the other inputs' start:
  // 4096 took 0.1 % more of eight images whose blocks repeat, 8192 as
  // much); (version 142) the prefix counters' too (8192 took 0.02 % more
  // of mma.jpg); (version 146) the few-count prefix counters' 0 (before,
  // x[JV_NQ] 0: its weights never count)
  void hzero() {
    const sz r[4] = {(sz)C::kM0 * 16, (sz)C::kM1 * 16, (sz)C::kM2 * 16, 16 * 16};
    for (int i = 0; i < 4; i++)
      for (sz k = 0; k < r[i]; k++) W[i][k * JV_NIN + JV_NH] = 0, W[i][k * JV_NIN + JV_NM] = JV_WM, W[i][k * JV_NIN + JV_NP] = JV_WM, W[i][k * JV_NIN + JV_NQ] = 0;
  }
  // the trained start (prior.inc), in the four mixers and the final one:
  // each row its own weights (the main set's);
  // its rates, and half the boost. (A family without them, the other set's
  // too: the rates.)
  void prime(PriorRef<i32> p) {
    TC_DUMP(rec('P'));
    if (p.p) prime_w(p);
    rates(true);
  }
  // (version 92) the APMs' trained start (prior.inc's ja_FAM: every row of
  // the three in order, 33 points each), the main set's; a family without
  // it keeps the plain start
  static constexpr sz prior_an() { return (apm_rows(0) + apm_rows(1) + apm_rows(2)) * 33; }
  template <class T>
  void prime_apm(PriorRef<T> p) {
    if (!p.p) return;
    if (p.n != prior_an()) err_raise("internal: %s's APM start in prior.inc is not its APMs'", C::name());
    const T* q = p.p;
    for (int k = 0; k < 3; q += apm_rows(k++) * 33)
      for (sz i = 0; i < apm_rows(k) * 33; i++) A[k].t[i] = (u16)q[i];
  }
  // (version 153) the counters' trained start (prior.inc's jc_FAM), the
  // main set's: cstart.inc's rows are those of the tables of up to kCsRows
  // contexts, then the distance counters'
  static bool cs_tab(int i) { return !C::hc[i] && C::kc[i] <= kCsRows; }
  static sz cs_rows_n() {
    sz n = (sz)C::kZ * 24;
    for (int i = 0; i < 16; i++) n += cs_tab(i) ? C::kc[i] : 0;
    return n;
  }
  template <class T>
  void prime_cnt(PriorRef<T> p) {
    if (!p.p) return;
    int i = -1;
    sz a = 0, e = 0;  // (table i's rows: a to e)
    u32* to = nullptr;
    const bool fresh = !csim;  // (else again()'s: the indices stand)
    if (fresh) {
      sz n = 0;
      for (int j = 0; j < 16; j++) n += cs_tab(j) && pkm >> j & 1 ? C::kc[j] : 0;
      if (n) csim = (u32*)mem_alloc(n * sizeof(u32)), memset(csim, 0, n * sizeof(u32));
      for (sz j = 0, o = 0; j < 16; j++)
        if (cs_tab((int)j) && pkm >> j & 1) csi[j] = csim + o, o += C::kc[j];
      csc = (const u8*)p.p;
    }
    // (the cells of the 256 codes; 0's as they are mapped)
    u32 st[256];
    auto cells = [&st](u32 X) {
      st[0] = 0;
      for (u32 k = 1; k < 256; k++) st[k] = (cs_p16(k) << 16 | cs_seen(k)) ^ X;
    };
    cells(JV_X1);
    if (csim) memcpy(cst, st, sizeof cst);
    const bool ok = cs_each(p, cs_rows_n(), [&](sz r, const T* c) {
      while (r >= e) {
        do i++;
        while (i < 16 && !cs_tab(i));
        a = e;
        if (i < 16) to = tab[i], e += C::kc[i];
        else to = C::Z(t), e += (sz)C::kZ * 24, cells(JV_X0);
      }
      if (i < 16 && csi[i]) {
        if (fresh) csi[i][r - a] = (u32)(c - p.p);
        return;
      }
      u32* const q = to + (r - a) * 16;
      for (int k = 0; k < 16; k++) q[k] = st[(u8)c[k]];
    });
    if (!ok) err_raise("internal: %s's counters in prior.inc are not its tables'", C::name());
  }
  static constexpr sz prior_n() {
    return ((sz)C::kM0 + C::kM1 + C::kM2 + 16) * 16 * JV_NIN + (sz)C::kM0 * 16 * 8;
  }
  void prime_w(PriorRef<i32> p) {
    const sz r[5] = {(sz)C::kM0, (sz)C::kM1, (sz)C::kM2, 16, (sz)C::kM0};
    if (p.n != prior_n())
      err_raise("internal: %s's start weights in prior.inc are not its mixers'", C::name());
    const i32* q = p.p;
    for (int i = 0; i < 5; i++) {
      i32* w = i < 4 ? W[i] : WF;
      const sz n = r[i] * 16 * (sz)(i < 4 ? JV_NIN : 8);  // (each context's 16 rows)
      memcpy(w, q, sizeof(i32) * n), q += n;
    }
    // (version 151) x[20..23]'s weights learnt are the predictions'
    // (zmode())
    i32* z = zw;
    for (int i = 0; i < 4 && HZX; i++)
      for (sz k = 0; k < r[i] * 16; k++, z += 4) memcpy(z, W[i] + k * JV_NIN + JV_NX, 4 * sizeof(i32));
    hzero();
    whsnap();
    lrb = C::lrb / 2;
  }
  // the rates: a primed start's (C::lrp, lrfp), or the plain one's (C::lr,
  // lrf: rise()'s aim)
  void rates(bool primed) {
    lr = lr1 = primed ? C::lrp : C::lr;
    lrf1 = primed ? C::lrfp : C::lrf;
    rpr = primed;
  }
  // (pjpg p, ptab.inc) the start's values, of the mixers told to table m, of
  // the APMs to table a, as the model starts and, by Quit(), as it ends (the
  // predictions' weights in their places: zmode())
  PriorTab *ptab, *patab;
  // (and the bits its counters see, those of the distance counters too)
  PriorCnt* pctab;
  u32* csn;     // [2 (16 row + slot) + bit]
  i64 cso[17];  // table i's first counter there (-1: none)
  void learn(PriorTab* m, PriorTab* a, PriorCnt* c) {
    if (prior_train->learn) ptab = m, patab = a, told(false);
    if (!prior_train->count || c->fix) return;
    pctab = c, csn = (u32*)mem_alloc(cs_rows_n() * 32 * sizeof(u32));
    memset(csn, 0, cs_rows_n() * 32 * sizeof(u32));
    i64 o = 0;
    for (int i = 0; i < 17; i++) {
      const bool in = i == 16 || cs_tab(i);
      cso[i] = in ? o : -1, o += in && i < 16 ? (i64)C::kc[i] * 16 : 0;
    }
  }
  NOINLINE void saw(int n, u32 b) {
    if (dry) return;  // (a plane that the other set codes)
    for (int i = 0; i < 16; i++)
      if (cso[i] >= 0) csn[(cso[i] + (row[i] - tab[i]) + n) * 2 + b]++;
    const i64 d = dc - C::Z(t);
    if (dcx == JV_X0 && d >= 0 && d < (i64)C::kZ * 24 * 16) csn[(cso[16] + d) * 2 + b]++;
  }
  NOINLINE void told(bool end) {
    constexpr bool TM = jv_full<typename C::V>::tm;
    const PriorSec s[5] = {{(sz)C::kM0 * 16, JV_NIN, 16, TM}, {(sz)C::kM1 * 16, JV_NIN, 16, TM}, {(sz)C::kM2 * 16, JV_NIN, 16, TM}, {16 * 16, JV_NIN, 16, false}, {(sz)C::kM0 * 16, 8, 16, TM}};
    const PriorSec as[3] = {{apm_rows(0), 33, 0, false}, {apm_rows(1), 33, 0, false}, {apm_rows(2), 33, 0, false}};
    const i32* const w[5] = {W[0], W[1], W[2], W[3], WF};
    const u16* const aw[3] = {A[0].t, A[1].t, A[2].t};
    zmode(true);
    prior_train->g.lock();
    if (end) ptab->add(w, prior_train->kept), patab->add(aw, prior_train->kept);
    else ptab->begin(s, w, 5), patab->begin(as, aw, 3);
    prior_train->g.unlock();
    zmode(false);
  }
  // the first mixers' rate: lr, and lrb more at the start, falling to none
  // over the first 4000 blocks; a primed start's rates rising halfway to
  // the plain one's, or all the way in a part that takes the one before as
  // context (full: tc_rise())
  void boost(u64 blocks, bool full) {
    TC_DUMP(rec('L', (i64)blocks, (i64)full));
    if (rpr && blocks > TC_RISE0) lr1 = tc_rise(C::lrp, C::lr, blocks, full), lrf1 = tc_rise(C::lrfp, C::lrf, blocks, full);
    lr = lr1 + (blocks < 4000 ? (i32)((u64)lrb * (4000 - blocks) / 4000) : 0);
  }

  // the contexts of a value from its variables
  INLINE void make_select(const typename C::V& D) {
    static_assert(sizeof D % sizeof(int) == 0, "jv_fam: variables are ints");
    TC_DUMP(vars((const int*)&D, (int)(sizeof D / sizeof(int))));
    jvx X;
    C::make(D, X);
    select(X);
  }
  // the contexts of a value from its variables, made ahead (select_x()
  // selects them; the dump records the variables there)
  INLINE void make_x(const typename C::V& D, jvx& X) const { C::make(D, X); }
  INLINE void select_x(const typename C::V& D, const jvx& X) {
    TC_DUMP(vars((const int*)&D, (int)(sizeof D / sizeof(int))));
    (void)D;
    select(X);
  }
  // the counters' rows of a value to come, on their way into the cache
  INLINE void pre(const jvx& X) const {
    for (int i = 0; i < 16; i++) {
      u32 r = hb[i] ? tc_hrow((u32)X.c[i], hb[i]) : (u32)X.c[i];
      if (pkm >> i & 1) {
        const u32 d = dir[i][r];
        if (!d) continue;
        r = d - 1;
      }
      __builtin_prefetch(tab[i] + (sz)r * 16);
    }
  }
  // each table's rows where their contexts put them, the directories
  // dropped: as a large image starts, which reaches most rows of the
  // tables it codes with (the lookup's time saved)
  void unpack() {
    if (!dirm) return;
    for (int i = 0; i < 16; i++) unpack1(i);
    cs_drop();
    tc_unmap(dirm, dirn), dirm = nullptr, dirn = 0, pkm = 0;
  }
  // table i's (its directory left as it is, unread)
  void unpack1(int i) {
    const sz n = nsl[i];
    const bool p = pkm >> i & 1;
    if (p && n) {
      u32* k = (u32*)mem_alloc(n * 16 * sizeof(u32));
      memcpy(k, tab[i], n * 16 * sizeof(u32));
      memset(tab[i], 0, n * 16 * sizeof(u32));
      for (sz r = 0; r < C::kc[i]; r++)
        if (const u32 d = dir[i][r]) memcpy(tab[i] + r * 16, k + (sz)(d - 1) * 16, 16 * sizeof(u32));
      mem_free(k);
    }
    for (sz r = 0; p && csi[i] && r < C::kc[i]; r++)
      if (!dir[i][r] && csi[i][r]) cs_row(tab[i] + r * 16, csi[i][r]);
    pkm &= ~(1u << i);
  }
  // row r of table i placed (dir[i][r] + 1), first reached: the next one,
  // or where its context puts it, the table unpacked, once 65,535 are
  INLINE u32 place(int i, u32 r) {
    if (UNLIKELY(nsl[i] == 65535)) return spill(i, r);
    const u32 d = ++nsl[i];
    if (csi[i] && csi[i][r]) cs_row(tab[i] + (sz)(d - 1) * 16, csi[i][r]);
    return dir[i][r] = (u16)d;
  }
  // (a row's start: the codes at o of the trained one's)
  void cs_row(u32* q, u32 o) const {
    for (int k = 0; k < 16; k++) q[k] = cst[csc[o + (u32)k]];
  }
  NOINLINE u32 spill(int i, u32 r) {
    unpack1(i);
    return r + 1;
  }
  // the rows of the value's contexts
  INLINE void select(const jvx& X) {
    for (int i = 0; i < 16; i++) {
      u32 r = hb[i] ? tc_hrow((u32)X.c[i], hb[i]) : (u32)X.c[i];
      if (pkm >> i & 1) {
        u32 d = dir[i][r];
        if (!d) d = place(i, r);
        r = d - 1;
      }
      row[i] = tab[i] + (sz)r * 16;
      __builtin_prefetch(row[i]);
#ifdef PJPG_AVX2
      roff[i] = (i32)(row[i] - gbase);
#endif
    }
    zrow = C::Z(t) + (sz)X.z * 24 * 16;
    gt = C::G(t);
    wm[0] = X.m[0] * 16, wm[1] = X.m[1] * 16, wm[2] = X.m[2] * 16;
    ar0 = (sz)X.s[0] * 16, ar1 = (sz)X.s[1] * 16;
    for (int k = 0; k < 3; k++) wb[k] = W[k] + (sz)wm[k] * JV_NIN;
    wfb = WF + (sz)wm[0] * 8;
    ab[0] = A[0].t + ar0 * 33, ab[1] = A[1].t + ar1 * 33;
  }


  // --- one decision of slot n, of class K (0 a zero, 1 the sign, 2 an
  // exponent bit, 3 a mantissa bit): P(1) from the inputs, coded, learnt.
  // By the class (version 71; C::lkz ...): the first mixers' rate and the
  // final one's, 16ths of lr and lrf1; the APMs' rate; the output's
  // weights, 16ths, of the final mixer and the first two APMs, the third
  // APM's 16 less theirs (none below 0)
  // (version 151) Z: value_t()'s
  template <int K, int Z = 0>
  INLINE u32 bit(int n, u32 b) {
    const int LK = K == 0 ? C::lkz : K == 1 ? C::lks : K == 2 ? C::lke : C::lkm;
    const int FK = K == 0 ? C::fkz : K == 1 ? C::fks : K == 2 ? C::fke : C::fkm;
    const int AR = K == 0 ? C::arz : K == 1 ? C::ars : K == 2 ? C::are : C::arm;
    const int B0 = K == 0 ? C::bz0 : K == 1 ? C::bs0 : K == 2 ? C::be0 : C::bm0;
    const int B1 = K == 0 ? C::bz1 : K == 1 ? C::bs1 : K == 2 ? C::be1 : C::bm1;
    const int B2 = K == 0 ? C::bz2 : K == 1 ? C::bs2 : K == 2 ? C::be2 : C::bm2;
    const int B3 = 16 - B0 - B1 - B2 > 0 ? 16 - B0 - B1 - B2 : 0;
    // (the mixers' updates multiply by vpmaddwd, exact where the inputs and
    // the steps are within 16 bits: the inputs are stretches (i16), y[] of
    // jv_dot4() within 2047; a step e = (err lr + 2^13) >> 14 with |err| at
    // most 2^16 is within 4 lr, the rate at most the larger of the plain
    // and primed ones plus the boost: rates(), boost(); the tuning builds'
    // are read as they run: a trial of rates beyond that would code nonsense)
#ifndef PJ_TUNING
    static_assert(4 * ((((C::lr > C::lrp ? C::lr : C::lrp) + C::lrb) * LK) >> 4) < 32768 &&
                      4 * (((C::lrf > C::lrfp ? C::lrf : C::lrfp) * (FK > 16 ? FK : 16)) >> 4) < 32768,
                  "jv_fam: a mixer's step beyond 16 bits");
#endif
    // the three APMs' cells of slot n (33 of 2 bytes, two or three lines),
    // fetched as the decision starts: the cell its d picks is read at the
    // end of the chain from the counters through the mixers (A10
    // decompressed 1.2 % faster, a 4:4:4 photograph at quality 90 2 %)
    {
      const char* const a0 = (const char*)(ab[0] + (sz)n * 33);
      const char* const a1 = (const char*)(ab[1] + (sz)n * 33);
      const char* const a2 = (const char*)(A[2].t + ((sz)q_clamp<i32>((pin + 2048) >> 7, 0, 31) * 16 + (sz)n) * 33);
      __builtin_prefetch(a0), __builtin_prefetch(a0 + 65);
      __builtin_prefetch(a1), __builtin_prefetch(a1 + 65);
      __builtin_prefetch(a2), __builtin_prefetch(a2 + 65);
    }
#ifdef PJPG_AVX2
    gtc++;
    if (vg)
      jv_rd16<true>(gbase, roff, row, n, ve0, ve1, vc, x);
    else
      jv_rd16<false>(gbase, roff, row, n, ve0, ve1, vc, x);
#else
    for (int i = 0; i < 16; i++) x[i] = jv_stretch(jv_p16(row[i][n], JV_X1));
#endif
#ifdef PJPG_AVX2
    // (x[16..19] by one store, which the mixers' loads of them read; version
    // 151: the predictions' four with them)
    const __m128i x16 = _mm_setr_epi32(jv_stretch(jv_p16(*dc, dcx)), 256, pin, pin2);
    if constexpr (Z == 2)
      _mm256_storeu_si256((__m256i*)(x + 16), _mm256_inserti128_si256(_mm256_castsi128_si256(x16), zv, 1));
    else
      _mm_storeu_si128((__m128i*)(x + 16), x16);
#else
    x[16] = jv_stretch(jv_p16(*dc, dcx));
    x[17] = 256;
    x[18] = pin;
    x[19] = pin2;
    if constexpr (Z == 2)
      for (int j = 0; j < 4; j++) x[JV_NX + j] = zv[j];
#endif
    if (pxl) pxset();
    const int s3 = q_clamp<i32>((pin + 2048) >> 8, 0, 15);
    const sz nx = (sz)n * JV_NIN;
    i32* w3 = W[3] + (sz)(s3 * 16) * JV_NIN + nx;
    i32* wf = wfb + (sz)n * 8;
    // (version 148) the candidate's state picks the fourth mixer's row and
    // the final one's (the drawn set 1.1 % smaller, mma.jpg 0.5 %)
    if (mvh && (mexp >= 0 || mdv)) {
      int h;
      if (mexp >= 0) {
        const i32 sm = mexp ? x[JV_NM] : -x[JV_NM];
        h = mexp * 4 + (sm < 0 ? 0 : sm < 256 ? 1 : sm < 768 ? 2 : 3);
      } else
        h = 7 + mdv;
      h = h * 15 + mb / 5;
      if (!WH) hopen();
      w3 = WH + (sz)h * 16 * JV_NIN + nx, wf = WH + (sz)JV_MH * 16 * JV_NIN + ((sz)h * 16 + (sz)n) * 8;
    }
    i32* const wk[4] = {wb[0] + nx, wb[1] + nx, wb[2] + nx, w3};
    alignas(32) i32 y[8];
    jv_dot4(wk, x, y);
    y[4] = 256, y[5] = y[6] = y[7] = 0;
#ifdef PJPG_AVX2
    // (jv_dot<8>() a product at a time: on the way to the coder, sooner
    // than in lanes; the inputs past y[4] are 0)
    i32 df = q_clamp<i32>((((wf[0] * y[0]) >> 4) + ((wf[1] * y[1]) >> 4) + ((wf[2] * y[2]) >> 4) + ((wf[3] * y[3]) >> 4) +
                           ((wf[4] * 256) >> 4)) >> 12, -2047, 2047);
#else
    i32 df = jv_dot<8>(wf, y);
#endif
    u32 p0 = jv_squash(df);
#ifdef PJPG_AVX2
    // the three APMs (jv_apm::pp() and upd()): one d, so one point and
    // weight; each APM's two cells by one 32-bit load, the low half the
    // point's (here, on the way to the coder, one at a time: lanes would
    // take longer; their updates below in lanes)
    const u32 add = (u32)(q_clamp<i32>(df, -2047, 2047) + 2048), aw = add & 127;
    u16* const ac0 = ab[0] + (sz)n * 33 + (add >> 7);
    u16* const ac1 = ab[1] + (sz)n * 33 + (add >> 7);
    u16* const ac2 = A[2].t + ((sz)q_clamp<i32>((pin + 2048) >> 7, 0, 31) * 16 + (sz)n) * 33 + (add >> 7);
    alignas(16) u32 av[4];
    memcpy(av, ac0, 4), memcpy(av + 1, ac1, 4), memcpy(av + 2, ac2, 4), av[3] = 0;
    auto ip = [aw](u32 v) { return ((v & 0xffff) * (128 - aw) + (v >> 16) * aw) >> 7; };
    u32 pa = ip(av[0]), pc = ip(av[1]), pd = ip(av[2]);
#else
    u32 pa = A[0].pp(df, ar0 + (sz)n);
    u32 pc = A[1].pp(df, ar1 + (sz)n);
    u32 pd = A[2].pp(df, (sz)q_clamp<i32>((pin + 2048) >> 7, 0, 31) * 16 + (sz)n);
#endif
    u32 p = jv_clamp_p(((u32)B0 * p0 + (u32)B1 * pa + (u32)B2 * pc + (u32)B3 * pd + 8) >> 4);
    // the coder takes P(0) in 15 bits
    u32 f = (65536 - p) >> 1;
    if (!dry) {
      if (!f_DEC && rc->tc_verbose) {
        u32 p12 = (65536 - p) >> 4;
        rc->tc_bits[rc->tc_stage] += pj_cost12[b ? 4096 - p12 : p12];
      }
      uint bb = b;
      rc->rc_Process(f, bb);
      b = bb;
    }
    if (meter) {
      u32 p12 = (65536 - p) >> 4;
      cost += pj_cost12[b ? 4096 - p12 : p12];
    }
#ifdef PJPG_AVX2
    if (vg)
      jv_wr16<true>(gbase, roff, row, n, ve0, ve1, vc, b, (u32)C::lim);
    else
      jv_wr16<false>(gbase, roff, row, n, ve0, ve1, vc, b, (u32)C::lim);
#else
    for (int i = 0; i < 16; i++) jv_upd(row[i][n], JV_X1, b, (u32)C::lim);
#endif
    if (ENC && csn) saw(n, b);
    jv_upd(*dc, dcx, b, (u32)C::limz);
#ifdef PJPG_AVX2
    if (vg)
      jv_train4<true>(wk, x, y, b, (lr * LK) >> 4);
    else
      jv_train4<false>(wk, x, y, b, (lr * LK) >> 4);
#else
    jv_train4(wk, x, y, b, (lr * LK) >> 4);
#endif
    // (a class's 0 leaves the final mixer as it is: its weights within
    // the bounds, an update of step 0 changes none)
    // (pjpg p: learnt at its rate, where a class's 0 leaves it as it starts)
    const int fk = ENC && prior_train && prior_train->learn ? 16 : FK;
    if (fk) jv_train<8>(wf, y, df, b, (lrf1 * fk) >> 4);
#ifdef PJPG_AVX2
    {
      // (the two cells' values in lanes 0 to 2 and 4 to 6, their weights)
      const __m128i a4 = _mm_load_si128((const __m128i*)av);
      const __m256i a8 = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_and_si128(a4, _mm_set1_epi32(0xffff))),
                                                 _mm_srli_epi32(a4, 16), 1);
      const __m256i w8 = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_set1_epi32(128 - (i32)aw)),
                                                 _mm_set1_epi32((i32)aw), 1);
      const __m256i d = _mm256_mullo_epi32(_mm256_sub_epi32(_mm256_set1_epi32(b ? 65535 : 0), a8), w8);
      const __m256i na = _mm256_add_epi32(a8, _mm256_srai_epi32(_mm256_add_epi32(d, _mm256_set1_epi32(64 << AR)), 7 + AR));
      const __m128i nv = _mm_or_si128(_mm_and_si128(_mm256_castsi256_si128(na), _mm_set1_epi32(0xffff)),
                                      _mm_slli_epi32(_mm256_extracti128_si256(na, 1), 16));
      _mm_store_si128((__m128i*)av, nv);
      memcpy(ac0, av, 4), memcpy(ac1, av + 1, 4), memcpy(ac2, av + 2, 4);
    }
#else
    A[0].upd(b, AR);
    A[1].upd(b, AR);
    A[2].upd(b, AR);
#endif
    mupd(b);
    if (pxl) pxupd(b);
    return b;
  }

  // a mantissa bit below the FULL: P(0) p, coded, learnt
  INLINE u32 lbit(u16& p, u32 b) {
    u32 f = q_clamp<u32>(p >> 1, 64, 32704);
    uint bb = b;
    if (!dry) {
      if (!f_DEC && rc->tc_verbose) {
        u32 p12 = f >> 3;
        rc->tc_bits[rc->tc_stage] += pj_cost12[b ? 4096 - p12 : p12];
      }
      rc->rc_Process(f, bb);
    }
    if (meter) {
      u32 p12 = f >> 3;
      cost += pj_cost12[bb ? 4096 - p12 : p12];
    }
    if (bb)
      p = (u16)(p - (p >> 6));
    else
      p = (u16)(p + ((65536 - p) >> 6));
    return bb;
  }

  // --- the parametric model
  // its CDF at x8 (1/8 steps), 16 bits: logistic (kind 0) or Laplace (1)
  INLINE i64 cdf(i64 x8, int kind) const {
    // (x8 - pmu8) * 256 / ps8, by the reciprocal (floor); |x8 - pmu8|
    // <= 2^22, pinv <= 2^31: the product fits
    i64 d = (q_clamp<i64>(x8 - (i64)pmu8, -((i64)1 << 22), (i64)1 << 22) * 256 * pinv) >> 32;
    if (kind == 0) return (i64)jv_squash((i32)q_clamp<i64>(d, -2047, 2047));
    d = q_clamp<i64>(d, -4095, 4095);
    const i64 l = (i64)(pj_lap[d < 0 ? -d : d] >> 1);  // (one load, the side by a select)
    return d < 0 ? l : 65536 - l;
  }
  // its mass of |value| >= a (a >= 1; 0: none), of both kinds, in t; the
  // mass in [a, b) is tail(a) - tail(b)
  INLINE void tail(i64 a, i64* t) {
    if (!a) {
      t[0] = t[1] = 0;
      return;
    }
    int h = -1;  // (the first of the four that is a, by selects: one branch, not four)
    for (int i = 3; i >= 0; i--) h = tk[i] == a ? i : h;
    if (h >= 0) {
      t[0] = tm[h][0], t[1] = tm[h][1];
      return;
    }
    const int i = tn++ & 3;
    for (int k = 0; k < 2; k++) {
      const i64 l = cdf(-8 * a + 4, k);
      t[k] = (65536 - cdf(8 * a - 4, k)) + l;
    }
    tk[i] = a, tm[i][0] = t[0], tm[i][1] = t[1];
  }
  static INLINE i32 stretch_ratio(i64 num, i64 den) {
    if (den <= 0) return 0;
    // (jv_stretch() reads 12 bits, floor(num 2^12 / den) clamped to 2 ..
    // 4094: in 32 bits where num is under 2^19, as nearly all are)
    if ((u64)num < ((u64)1 << 19) && den < ((i64)1 << 31))
      return jv_stretch(q_clamp<u32>(((u32)num << 12) / (u32)den, 2, 4094) << 4);
    return jv_stretch((u32)q_clamp<i64>((num << 16) / den, 32, 65504));
  }
  // (version 151) the closed forms (jl_up(), jl_half(), jl_sign()) of a
  // decision: pin2, the two-sided exponential distribution's at the centre
  // and scale of the value (zam its magnitude, zt the scale's jlt.t), pin
  // the logistic one's; with Z 2 the predictions' (zx) too, each two's mean
  // in zv (eight inputs of their own took 0.02 % less, and mixers a third
  // wider)
  u32 zt;
  i32 zam;
#ifdef PJPG_AVX2
  __m128i zv;
  INLINE __m128i zfold(__m256i f) {
    __m128i p = _mm_packs_epi32(_mm256_castsi256_si128(f), _mm256_extracti128_si256(f, 1));
    p = _mm_max_epi16(_mm_min_epi16(p, _mm_set1_epi16(2047)), _mm_set1_epi16(-2047));
    return _mm_srai_epi32(_mm_madd_epi16(p, _mm_set1_epi16(1)), 1);
  }
  static INLINE __m256i zld(const void* p) { return _mm256_load_si256((const __m256i*)p); }
#else
  i32 zv[4];
  INLINE void zfold(const i32* f) {
    for (int j = 0; j < 4; j++) zv[j] = (q_clamp<i32>(f[2 * j], -2047, 2047) + q_clamp<i32>(f[2 * j + 1], -2047, 2047)) >> 1;
  }
#endif
  INLINE void zpin(i32 v2, i32 v1) { pin2 = q_clamp<i32>(v2, -2047, 2047), pin = q_clamp<i32>(v2 + v1, -2047, 2047); }
  // the magnitude is lo8 + D or more, given lo8 or more (k: 256 ln D)
  template <int Z>
  INLINE void zup(i32 lo8, i32 D, i32 k) {
    zpin(jl_up(zam, lo8, D, k, zt), jl_bend(zam - lo8, zt));
    if constexpr (Z == 2) {
#ifdef PJPG_AVX2
      const __m256i t = zld(zx->t), m = _mm256_abs_epi32(zld(zx->mu)), lo16 = _mm256_set1_epi32(0xffff), rc = _mm256_and_si256(t, lo16);
      const __m256i up = _mm256_min_epi32(_mm256_max_epi32(_mm256_sub_epi32(m, _mm256_set1_epi32(lo8)), _mm256_setzero_si256()), _mm256_set1_epi32(32767));
      const __m256i T = _mm256_min_epi32(_mm256_srli_epi32(_mm256_madd_epi16(_mm256_set1_epi32(D), rc), 8), _mm256_set1_epi32(2047));
      const __m256i q = _mm256_srli_epi32(_mm256_madd_epi16(T, _mm256_add_epi32(_mm256_srli_epi32(_mm256_madd_epi16(T, _mm256_set1_epi32(171)), 8), _mm256_set1_epi32(2048))), 12);
      const __m256i h = _mm256_max_epi32(_mm256_sub_epi32(_mm256_sub_epi32(_mm256_srli_epi32(t, 16), _mm256_set1_epi32(k)), q), _mm256_sub_epi32(_mm256_setzero_si256(), T));
      zv = zfold(_mm256_add_epi32(_mm256_srli_epi32(_mm256_madd_epi16(up, rc), 8), h));
#else
      i32 f[8];
      for (int j = 0; j < 8; j++) f[j] = jl_up((i32)q_abs(zx->mu[j]), lo8, D, k, zx->t[j]);
      zfold(f);
#endif
    }
  }
  // a mantissa bit: the middle of its range a8, half the range d
  template <int Z>
  INLINE void zhalf(i32 a8, i32 d) {
    zpin(jl_half(zam, a8, d, zt), jl_bend(zam - a8 + d, zt) - jl_bend(zam - a8 - d, zt));
    if constexpr (Z == 2) {
#ifdef PJPG_AVX2
      const __m256i rc = _mm256_and_si256(zld(zx->t), _mm256_set1_epi32(0xffff)), m = _mm256_abs_epi32(zld(zx->mu));
      const __m256i v = _mm256_max_epi32(_mm256_min_epi32(_mm256_sub_epi32(m, _mm256_set1_epi32(a8)), _mm256_set1_epi32(d)), _mm256_set1_epi32(-d));
      zv = zfold(_mm256_srai_epi32(_mm256_madd_epi16(v, rc), 8));
#else
      i32 f[8];
      for (int j = 0; j < 8; j++) f[j] = jl_half((i32)q_abs(zx->mu[j]), a8, d, zx->t[j]);
      zfold(f);
#endif
    }
  }
  // the value of magnitude m8 is negative
  template <int Z>
  INLINE void zneg(i32 m8) {
    zpin(jl_sign(pmu8, m8, zt), 2 * (jl_bend(m8 - pmu8, zt) - jl_bend(m8 + pmu8, zt)));
    if constexpr (Z == 2) {
#ifdef PJPG_AVX2
      const __m256i rc = _mm256_and_si256(zld(zx->t), _mm256_set1_epi32(0xffff));
      const __m256i v = _mm256_max_epi32(_mm256_min_epi32(zld(zx->mu), _mm256_set1_epi32(m8)), _mm256_set1_epi32(-m8));
      zv = zfold(_mm256_sub_epi32(_mm256_setzero_si256(), _mm256_srai_epi32(_mm256_madd_epi16(v, rc), 7)));
#else
      i32 f[8];
      for (int j = 0; j < 8; j++) f[j] = jl_sign(zx->mu[j], m8, zx->t[j]);
      zfold(f);
#endif
    }
  }
  // (the lossless family's: value_t<0>()) pin and pin2 for the decision "|value| in
  // [a, b)" given "in [lo, b)" (b 0: unbounded), from the tails' masses
  INLINE void set_param(i64 a, i64 lo, i64 b) {
    i64 ta[2], tb[2], tl[2] = {65536, 65536};
    tail(a, ta), tail(b, tb);
    if (lo) tail(lo, tl), tl[0] -= tb[0], tl[1] -= tb[1];
    pin = stretch_ratio(ta[0] - tb[0], tl[0]);
    pin2 = stretch_ratio(ta[1] - tb[1], tl[1]);
  }
  INLINE void set_dist(int n, i64 d) { dc = zrow + q_db(d) * 16 + n, dcx = JV_X0; }
  // (version 83) the histogram's input for the decision "|value| in [a, b)"
  // given "in [lo, b)" (b 0: unbounded): the stretched share of the values
  // so far in [lo, b) that were in [a, b) (0 past 255, where it counts
  // none apart). (A second input, how much that share differs from the
  // same of the counts smoothed, each the mean of it and the two beside it:
  // 0.013 % less of 52 files, 1.6 % more instructions.)
  static INLINE u32 hpre(const u32* f, u32 x) {
    u32 s = 0;
    for (; x; x &= x - 1) s += f[x];
    return s;
  }
  // (version 84, a DC's: of the values hpc + r of the residuals so far,
  // the share of those with abs(r) in [a, b) among those in [lo, b),
  // either side, 0 once; P(x) those below hpc + x, c0 those at hpc. Each
  // prefix taken once, and out of line: decompressing, 0.2 % fewer
  // instructions where a plane takes them; HDC known as the family is
  // compiled rather than a member, 0.3 % fewer where none does)
  NOINLINE void hset_dc(i64 a, i64 lo, i64 b) {
    const i64 c = hpc + (i64)JD_B / 2;
    auto P = [&](i64 x) { return hpre(hf, (u32)q_clamp<i64>(c + x, 0, JD_B)); };
    const u32 c0 = c >= 0 && c < JD_B ? hf[JD_B + 1 + c] : 0;
    const u32 pb = b ? P(b) : hf[JD_B], nb = b ? P(1 - b) : 0;
    const u32 num = pb - P(a) + P(1 - a) - nb - (a ? 0 : c0), den = pb - P(lo) + P(1 - lo) - nb - (lo ? 0 : c0);
    x[JV_NH] = stretch_ratio((i64)num * 2 + 1, (i64)den * 2 + 2);
  }
  // (and the sign's: the share at hpc - m of those at hpc - m and hpc + m;
  // without it, the 6 test images saved twice 0.14 to 1.45 % larger)
  NOINLINE i32 hsign(i64 m) const {
    const u32* n = hf + JD_B + 1;
    const u32 np = n[jd_bin((i32)(hpc + m))], nn = n[jd_bin((i32)(hpc - m))];
    return stretch_ratio((i64)nn * 2 + 1, ((i64)np + nn) * 2 + 2);
  }
  INLINE void hset(i64 a, i64 lo, i64 b) {
    if constexpr (HDC) {
      hset_dc(a, lo, b);
      return;
    }
    if (a > 255) {
      x[JV_NH] = 0;
      return;
    }
    const u32 tb = b && b <= 256 ? hpre(hf, (u32)b) : hf[256];
    const u32 num = tb - hpre(hf, (u32)a), den = tb - (lo ? hpre(hf, (u32)lo) : 0);
    x[JV_NH] = stretch_ratio((i64)num * 2 + 1, (i64)den * 2 + 2);
  }

  // --- a value: v coded (ENC), or decoded, given the contexts select()ed.
  // pred8 the prediction (1/8 steps; its magnitude), spred8 the sign's,
  // mu8 the parametric model's centre, err the predictor's mean error
  // (j_track()), its scale err * psn / 64, at least 2; may_be_zero 0 where
  // the value is known not to be zero
  i32 value(i32 v, bool may_be_zero, i32 pred8, i32 spred8, i32 mu8, i32 err) {
    if constexpr (START != 0)
      return value_t<0>(v, may_be_zero, pred8, spred8, mu8, err);
    else {
      if constexpr (HZX)
        if (zon) return value_t<2>(v, may_be_zero, pred8, spred8, mu8, err);
      return value_t<1>(v, may_be_zero, pred8, spred8, mu8, err);
    }
  }
  // Z (version 151): 0 pin and pin2 from the tails' masses (the lossless
  // family's, whose exponent starts at START's), 1 by the closed forms, 2
  // and the predictions' forms as the mixers' last four inputs
  template <int Z>
  NOINLINE i32 value_t(i32 v, bool may_be_zero, i32 pred8, i32 spred8, i32 mu8, i32 err) {
    if constexpr (Z == 2)
      for (int j = 0; j < 8; j++) TC_DUMP(rec('X', j, zx->mu[j], zx->t[j]));
    TC_DUMP(rec('V', v, (int)may_be_zero, pred8, spred8, mu8, err));
#ifdef PJPG_AVX2
    const gt_val gv{gtn ? this : nullptr, gtn ? __builtin_ia32_rdtsc() : 0, gtc};
#endif
    i32 s8 = (i32)((i64)err * C::psn / 64);
    if (s8 < 2) s8 = 2;
    pmu8 = mu8, ps8 = s8;
    if (pxl) pxslot();
    if constexpr (Z)
      zt = jlt.t[s8 < 4095 ? s8 : 4095], zam = (i32)q_abs(mu8);
    else {
      pinv = (i64)(0xFFFFFFFFu / (u32)s8) + 1;  // (ceil(2^32 / s8), in 32 bits)
      tk[0] = tk[1] = tk[2] = tk[3] = 0, tn = 0;
    }
    u32 a = ENC || dry ? q_abs(v) : 0;
    i64 pa = (i64)q_abs(pred8);
    bool on = PARAM && ps8 != 0;
    // (version 83; a value() for each, with the histogram's input and
    // without, took 0.14 % fewer instructions where there is none, and 13 %
    // more code)
    const bool hh = hf != nullptr;
    pin = pin2 = 0;
    u32 et = a ? 31 - (u32)__builtin_clz(a) : 0;
    u32 e = 0;
    bool up = true;  // the exponent from e by unary (not known below e0)
    if (may_be_zero) {
      int e0 = 0;
      if (START) {
        e0 = 31 - __builtin_clz((u32)(err > 1 ? err : 1)) - START;
        e0 = e0 < 0 ? 0 : e0 > 14 ? 14 : e0;
      }
      set_dist(JS_ZERO, pa - ((8 << e0) - 4));
      if constexpr (Z)
        zup<Z>(0, 4, kJlLn4);
      else if (on)
        set_param((i64)1 << e0, 0, 0);
      if (hh) hset((i64)1 << e0, 0, 0);
      mset(0, (i64)1 << e0, 0, 0);
      if (!bit<0, Z>(JS_ZERO, a >= (1u << e0))) {
        if (!e0) {
          pin = pin2 = 0, x[JV_NH] = 0;
          return 0;
        }
        // below 2^e0: zero, then the exponent by unary up to e0 - 1
        set_dist(JS_ZERO, pa - 4);
        if (on) set_param(1, 0, (i64)1 << e0);
        if (hh) hset(1, 0, (i64)1 << e0);
        mset(0, 1, 0, (i64)1 << e0);
        if (!bit<0, Z>(JS_ZERO, a != 0)) {
          pin = pin2 = 0, x[JV_NH] = 0;
          return 0;
        }
        up = false;
        while ((int)e < e0 - 1) {
          int slot = JS_EXP + (int)(e < 7 ? e : 7);
          set_dist(slot, pa - (((i64)16 << e) - 4));
          if (on) set_param((i64)2 << e, (i64)1 << e, (i64)1 << e0);
          if (hh) hset((i64)2 << e, (i64)1 << e, (i64)1 << e0);
          mset(2, (i64)2 << e, (i64)1 << e, (i64)1 << e0);
          if (!bit<2, Z>(slot, et > e)) break;
          e++;
        }
      } else
        e = (u32)e0;
    }
    while (up && e < 15) {
      int slot = JS_EXP + (int)(e < 7 ? e : 7);
      set_dist(slot, pa - (((i64)16 << e) - 4));
      if constexpr (Z)
        zup<Z>((8 << e) - 4, 8 << e < 32767 ? 8 << e : 32767, jl_ln8[e]);
      else if (on)
        set_param((i64)2 << e, (i64)1 << e, 0);
      if (hh) hset((i64)2 << e, (i64)1 << e, 0);
      mset(2, (i64)2 << e, (i64)1 << e, 0);
      if (!bit<2, Z>(slot, et > e)) break;
      e++;
    }
    i64 lo = (i64)1 << e;
    for (int i = (int)e - 1; i >= 0; i--) {
      if (FULL < 16 && (int)e - 1 - i >= FULL) {
        // (the bits below: lbit())
        for (; i >= 0; i--) lo |= (i64)lbit(lp[e * 16 + i], a >> i & 1) << i;
        break;
      }
      int slot;
      if (e == 1)
        slot = JS_M1;
      else if (e == 2)
        slot = i == 1 ? JS_M2 : JS_M2 + 1 + (int)((lo >> 1) & 1);
      else
        slot = i == (int)e - 1 ? JS_M3 : JS_M3 + 1;
      i64 mid = lo + ((i64)1 << i);
      set_dist(slot, pa - (8 * mid - 4));
      if constexpr (Z)
        zhalf<Z>((i32)(8 * mid) - 4, 8 << i < 32767 ? 8 << i : 32767);
      else if (on)
        set_param(mid, lo, lo + ((i64)2 << i));
      if (hh) hset(mid, lo, lo + ((i64)2 << i));
      mset(3, mid, lo, lo + ((i64)2 << i));
      if (bit<3, Z>(slot, a >> i & 1)) lo = mid;
    }
    i32 m = (i32)lo;
    u64 cl = q_abs64((i64)q_abs(pred8) - 8 * (i64)m) >> 3;
    u32 close = cl > 255 ? 255 : (u32)cl;
    u32 mc = q_mb(close);
    dc = gt + q_db(spred8) * 8 + (mc < 7 ? mc : 7), dcx = JV_X0;
    if constexpr (Z)
      zneg<Z>(m < 4095 ? 8 * m : 32767);
    else if (on) {
      i64 m8 = 8 * (i64)m;
      i64 fp = cdf(m8 + 4, 0) - cdf(m8 - 4, 0);
      i64 fn = cdf(-m8 + 4, 0) - cdf(-m8 - 4, 0);
      pin = stretch_ratio(fn, fp + fn);
      fp = cdf(m8 + 4, 1) - cdf(m8 - 4, 1);
      fn = cdf(-m8 + 4, 1) - cdf(-m8 - 4, 1);
      pin2 = stretch_ratio(fn, fp + fn);
    }
    if constexpr (HDC)
      x[JV_NH] = hh ? hsign(m) : 0;
    else
      x[JV_NH] = 0;
    mset_sign(m);
    u32 neg = bit<1, Z>(JS_SIGN, v < 0);
    pin = pin2 = 0;
    return neg ? -m : m;
  }
};
