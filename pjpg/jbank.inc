// jbank.inc -- the bank (archive version 156, PLAN.md section 16): a linear
// model of a block's 64 coefficients learnt offline (tools/jbank.py), one
// for each of 96 classes of the edge around the block and each kind of
// plane, luma and chroma. A model is a joint one: the pixels of the row
// above and of the column to the left predict the coefficients, in the
// order they are coded (a place: the 7x7 interior's 49 in zigzag order, the
// top row's 7, the left column's 7, the DC), and each one known corrects the
// predictions of those after it by its error times a gain (a Kalman
// filter's measurement updates with the gains fixed). It also gives each
// place's expected error, which the surprise so far scales. From these, and
// what the blocks around hold, more learnt linear models say the scale of
// each value's error (jb_w), the distribution of the 7x7 count (jb_cw) and
// the logits of a value's first decisions and sign (jb_z, jb_zs). All
// integer; the tables are jbankt.inc's. Included by pjpg.inc after
// jpred.inc.

// 256 log2(v) for v >= 1, and 2^(s / 256)
struct jb_logs {
  u8 l[256];   // of 1 + i / 256
  u16 e[256];  // of i / 256, in units of 2^-15
  constexpr jb_logs() : l(), e() {
    for (u32 i = 0; i < 256; i++) {
      u64 m = (u64)(256 + i) << 22;
      u32 b = 0;
      for (int k = 0; k < 12; k++) {  // (its bits by squaring)
        m = (m * m) >> 30, b *= 2;
        if (m >> 31) m >>= 1, b++;
      }
      b = (b + 8) >> 4, l[i] = (u8)(b < 255 ? b : 255);
      // (2^(1/2), 2^(1/4), ..: in units of 2^-30)
      constexpr u32 r[8] = {1518500250, 1276901417, 1170923762, 1121280436, 1097253708, 1085434106, 1079572136, 1076653033};
      u64 x = (u64)1 << 30;
      for (int k = 0; k < 8; k++)
        if (i >> (7 - k) & 1) x = (x * r[k]) >> 30;
      e[i] = (u16)((x + (1 << 14)) >> 15);
    }
  }
};
static constexpr jb_logs jbl{};
static INLINE i32 jb_lg(u64 v) {
  const int n = 63 - __builtin_clzll(v);
  return n * 256 + jbl.l[(n >= 8 ? v >> (n - 8) : v << (8 - n)) & 255];
}
// 2^(s / 256) in units of 2^-f, below 2^31
static INLINE i32 jb_ex(i32 s, int f) {
  s = q_min<i32>(s + f * 256, 31 * 256 - 1);
  if (s < -256) return 0;
  const int n = s >> 8;
  const u32 m = jbl.e[s & 255];
  return (i32)(n >= 15 ? m << (n - 15) : (m + ((u32)1 << (14 - n))) >> (15 - n));
}
// 256 log2 of a count n of k's odds, (n + 1/2) to (k - n + 1/2)
static INLINE i32 jb_odds(i32 n, i32 k) { return jb_lg((u64)(2 * n + 1)) - jb_lg((u64)(2 * (k - n) + 1)); }

#include "jbankt.inc"

#ifdef PJPG_JBD
// The dumps that tools/jbank.py learns the tables from (./mk.sh jbank):
// JBD=PREFIX, JBD_K the kinds wanted of b (PREFIX.b: the blocks, JBank's
// inputs and the coefficients), v (.v: the values' scales' inputs), n (.n:
// the counts'), z (.z: the values' logits', of a quarter of the blocks) and
// f (.f: the fits' sums, ols.inc). Records of i16
static FILE* jbd_f(char k) {
  static FILE* f[26];
  static bool tried[26];
  if (!tried[k - 'a']) {
    tried[k - 'a'] = true;
    const char *d = getenv("JBD"), *w = getenv("JBD_K");
    while (w && *w && *w != k) w++;
    char b[512];
    if (d && w && *w) snprintf(b, sizeof b, "%s.%c", d, k), f[k - 'a'] = fopen(b, "wb");
  }
  return f[k - 'a'];
}
// (kind of plane, place, the centre the error is about in 1/8 steps, value)
static void jbd_val(int ch, int t, const i16* x, i32 mu, int v) {
  const i16 r[4] = {(i16)ch, (i16)t, (i16)q_clamp<i32>(mu, -32767, 32767), (i16)v};
  if (FILE* f = jbd_f('v')) fwrite(r, 2, 4, f), fwrite(x, 2, 48, f);
}
// (kind of plane, place, decision, the value; what the logit's model sees)
static u32 jbd_r;
static void jbd_lg(int ch, int t, int k, const i16* x, int v) {
  const i16 r[4] = {(i16)ch, (i16)t, (i16)k, (i16)v};
  if (FILE* f = jbd_f('z')) fwrite(r, 2, 4, f), fwrite(x, 2, 64, f);
}
// (the sign's, decision 4, held until the value is known)
static i16 jbd_sx[64], jbd_sc = -1;
static void jbd_sgn(int v) {
  if (jbd_sc >= 0 && !(jbd_r & 3)) jbd_lg(jbd_sc / 64, jbd_sc % 64, 4, jbd_sx, v);
  jbd_sc = -1;
}
static void jbd_cnt(int ch, const i16* x, const short* cur) {
  i16 r[2] = {(i16)ch};
  for (int j = 0; j < 49; j++) r[1] += cur[jz.inter[j]] != 0;
  if (FILE* f = jbd_f('n')) fwrite(r, 2, 2, f), fwrite(x, 2, 64, f);
}
#define JB_DUMP(x) x
#else
#define JB_DUMP(x)
#endif

// the sum of n products of 16-bit values (n a multiple of 16)
template <int n>
static INLINE i32 jb_dot(const i16* a, const i16* b) {
#ifdef PJPG_AVX2
  __m256i s = _mm256_setzero_si256();
  for (int i = 0; i < n; i += 16) s = _mm256_add_epi32(s, _mm256_madd_epi16(_mm256_load_si256((const __m256i*)(a + i)), _mm256_load_si256((const __m256i*)(b + i))));
  __m128i h = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
  return _mm_cvtsi128_si32(_mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1)));
#else
  i32 s = 0;
  for (int i = 0; i < n; i++) s += a[i] * b[i];
  return s;
#endif
}

// the place of each coefficient (natural index), and back
struct jb_places {
  u8 at[64], of[64];
  jb_places() {
    int t = 0;
    for (int j = 0; j < 49; j++) at[t++] = jz.inter[j];
    for (int i = 1; i < 8; i++) at[t++] = (u8)i;
    for (int i = 1; i < 8; i++) at[t++] = (u8)(8 * i);
    at[t] = 0;
    for (t = 0; t < 64; t++) of[at[t]] = (u8)t;
  }
};
static const jb_places jbp;

// what the 7x7 count is expected to be: a logistic distribution's centre
// (1/256) and 256 / its scale (1/256)
struct JbCount {
  i32 mu, is;
  // P(the count < i), 16 bits
  INLINE i32 below(i32 i) const {
    if (i <= 0) return 0;
    if (i >= 50) return 65536;
    const i32 d = (i32)q_clamp<i64>(((i64)(i * 256 - 128 - mu) * is) >> 16, -2047, 2047);
    return (i32)(((u32)pj_sq16[d + 2048] * 65408u) >> 16) + 2 * i;
  }
  // P(0) of the decision whether the count, in [lo, hi), is mid or more, 12 bits
  INLINE int p0(i32 lo, i32 mid, i32 hi) const {
    const i32 a = below(lo), n = below(mid) - a, d = below(hi) - a;
    return d > 0 ? q_clamp<i32>((i32)(((i64)n * 4096 + d / 2) / d), 1, 4095) : 2048;
  }
};

// The blocks around, their magnitudes and the sums that the learnt scales
// and the count's distribution see: above, to the left, above left, above
// right, and a chroma block's luma at this resolution and the first chroma
struct JbAround {
  u16 a[6][64];    // the magnitudes, by natural index
  i16 band[6][5];  // 256 log2(1 + their sums) by u + v: 1 to 3, 4 and 5, .. 10 and more
  i16 all[6], sum4;
  bool has[6];
  static INLINE i16 lg1(u32 s) { return (i16)jb_lg((u64)s + 1); }
  void set(const short* const* nb, const i64* lc, const i32* q, const u64* qm, const short* cb);
};

struct JBank {
  // the predictions of the coefficients (dequantized) by place, in 1/1024
  alignas(32) i32 f[64];
  const i16 *V, *S, *M;  // the class's gains, and 256 log2 of its places' expected errors, of each given those before it and alone
  const i16* Lq;         // 256 log2 of the quantization steps, by natural index
  i32 le;                // 256 log2 of the gradients' root mean square
  i32 ss, sn;            // the surprise: the errors so far over those expected (1/256), how many
  i32 s0, n0;            // that of the blocks around (twice, with 8 as expected)
  bool on;
#ifdef PJPG_JBD
  i16 r[36], ch;  // (the dump's: class, le's argument's halves, m, x)
  void dump(const short* cur, const i32* q);
#endif
  NOINLINE void run(const i32 (*R)[24], int cl, i64 E, int ch);
  // a place's prediction, a dequantized coefficient
  INLINE i32 at(int t) const { return q_clamp<i32>((f[t] + 512) >> 10, -32767, 32767); }
  // the coefficient of place t is v (dequantized)
  INLINE void known(int t, i32 v);
  // 256 log2 of the surprise
  INLINE i32 lsur() const { return jb_lg((u64)((i64)s0 + 4 * (i64)ss)) - 2048 - jb_lg((u64)(n0 + 4 * sn)); }
  // 256 log2 of the expected error of place t, in steps
  INLINE i32 ls(int t) const { return S[t] + le - Lq[jbp.at[t]]; }
  i32 lscale(const JbAround& A, int ch, int t, const short* cur, i32 lse, i32 p8, i32 b8, i32 left, i16* x) const;
  i32 escale(const JbAround& A, int ch, int t, const short* cur, i32 econf, i32 mu, i32 pb, i32 pbl, i32 p6, i32 nz, u32 act, i16* x) const;
  i32 dscale(const JbAround& A, int ch, i32 econf, const i32* d, const i32* dp, i32 mu, i32 pdc, i32 nz, u32 spread, const short* cur, i16* x) const;
  JbCount count(const JbAround& A, int ch, const i32* nz4, i32 lnz, u32 lact, i16* x) const;
};

static_assert(JB_T == 32 * 64 + JB_V + 128, "jbankt.inc is another bank's");
// R: j_dir_pred()'s region (1/8 pixels); cl the class, E the gradients'
// energy (jxx + jyy), ch 0 luma, 1 chroma
void JBank::run(const i32 (*R)[24], int cl, i64 E, int ch) {
  const i16* const W = jb_t[ch][cl];
  V = W + 32 * 64, S = V + JB_V, M = S + 64;
  // (72 gradients of weights 1 2 1 and 1/8 pixels: E / 4608 a pixel's
  // square; and a quarter pixel's noise)
  le = (jb_lg((u64)E / 288 + 256) - 1024) >> 1;
  ss = sn = 0, on = true;
  i32 m = 8;
  for (int i = 0; i < 8; i++) m += R[4][8 + i] + R[5 + i][7];
  m >>= 4;
  alignas(32) i16 x[32];
  for (int i = 0; i < 24; i++) x[i] = (i16)q_clamp<i32>(R[4][i] - m, -32767, 32767);
  for (int i = 0; i < 8; i++) x[24 + i] = (i16)q_clamp<i32>(R[5 + i][7] - m, -32767, 32767);
#ifdef PJPG_AVX2
  __m256i a[8];
  for (int j = 0; j < 8; j++) a[j] = _mm256_setzero_si256();
  for (int p = 0; p < 16; p++) {
    i32 w;
    memcpy(&w, x + 2 * p, 4);
    const __m256i xp = _mm256_set1_epi32(w);
    for (int j = 0; j < 8; j++) a[j] = _mm256_add_epi32(a[j], _mm256_madd_epi16(xp, _mm256_loadu_si256((const __m256i*)(W + p * 128 + j * 16))));
  }
  for (int j = 0; j < 8; j++) _mm256_store_si256((__m256i*)(f + 8 * j), a[j]);
#else
  memset(f, 0, sizeof f);
  for (int p = 0; p < 16; p++)
    for (int j = 0; j < 64; j++) f[j] += x[2 * p] * W[p * 128 + 2 * j] + x[2 * p + 1] * W[p * 128 + 2 * j + 1];
#endif
  f[63] += m * 1024;
#ifdef PJPG_JBD
  const i32 e4 = (i32)((u64)E / 288 + 256);
  this->ch = (i16)ch, r[0] = (i16)cl, r[1] = (i16)e4, r[2] = (i16)(e4 >> 16), r[3] = (i16)m, memcpy(r + 4, x, 64);
#endif
}
#ifdef PJPG_JBD
// a block as it ends: its coefficients by place, dequantized, the DC less
// the mean m of the pixels around
void JBank::dump(const short* cur, const i32* q) {
  i16 o[104] = {ch};
  memcpy(o + 4, r, 72);
  for (int t = 0; t < 64; t++) o[40 + t] = (i16)q_clamp<i32>(cur[jbp.at[t]] * q[jbp.at[t]] - (t == 63 ? r[3] : 0), -32767, 32767);
  if (FILE* f = jbd_f('b')) fwrite(o, 2, 104, f);
}
#endif
INLINE void JBank::known(int t, i32 v) {
  const i32 e = (i32)q_clamp<i64>((((i64)v << 10) - f[t] + 64) >> 7, -32767, 32767);  // (1/8)
  if (t == 63) return;
  if (e) ss += q_min<i32>(jb_ex(jb_lg((u64)q_abs(e)) - 768 - S[t] - le, 8), 1 << 16);
  sn++;
  const int k = (t + 1) & ~7;
  const i16* const g = V + jb_row[t] - k;
#ifdef PJPG_AVX2
  const __m256i ve = _mm256_set1_epi32(e & 0xffff), r = _mm256_set1_epi32(4);
  for (int j = k; j < 64; j += 8) {
    const __m256i p = _mm256_madd_epi16(_mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(g + j))), ve);
    _mm256_store_si256((__m256i*)(f + j), _mm256_add_epi32(_mm256_load_si256((const __m256i*)(f + j)), _mm256_srai_epi32(_mm256_add_epi32(p, r), 3)));
  }
#else
  for (int j = k; j < 64; j++) f[j] += (g[j] * e + 4) >> 3;
#endif
}

void JbAround::set(const short* const* nb, const i64* lc, const i32* q, const u64* qm, const short* cb) {
  memset(a, 0, sizeof a);
  for (int b = 0; b < 6; b++) has[b] = b < 4 ? nb[b] != nullptr : b == 4 ? lc != nullptr : cb != nullptr;
  u32 s4 = 0;
  for (int b = 0; b < 6; b++) {
    if (!has[b]) {
      memset(band[b], 0, sizeof band[b]), all[b] = 0;
      continue;
    }
    const short* const c = b < 4 ? nb[b] : cb;
    if (b == 4)
      for (int k = 1; k < 64; k++) a[4][k] = (u16)q_min<u64>(j_div(q_abs64(lc[k]), (u32)q[k], qm[k]), 32767);
    else
      for (int k = 1; k < 64; k++) a[b][k] = (u16)q_abs((i32)c[k]);
    u32 s[5] = {}, t = 0;
    for (int k = 1; k < 64; k++) s[jb_band[k]] += a[b][k];
    for (int k = 0; k < 5; k++) band[b][k] = lg1(s[k]), t += s[k];
    all[b] = lg1(t);
    if (b < 4) s4 += t;
  }
  sum4 = lg1(s4);
}

// The scales: 256 log2 of the mean error, in steps, of the value of place t in the
// interior, about the fit's prediction p8 (1/8 steps): a linear model of
// these logarithms (jb_w, in 1/4096), learnt by the code length. lse the
// fit's own expected error (1/32 step), b8 the bank's prediction, left the
// nonzeros left; x[48] what it sees
i32 JBank::lscale(const JbAround& A, int ch, int t, const short* cur, i32 lse, i32 p8, i32 b8, i32 left, i16* x) const {
  const int n = jbp.at[t], u = n & 7, v = n >> 3;
  const i32 ll = jb_lg((u64)q_max<i32>(left, 1));
  memset(x, 0, 48 * sizeof *x);
  x[0] = 256, x[1] = (i16)jb_lg((u64)q_clamp<i32>(lse, 1, 32767)), x[2] = (i16)q_clamp<i32>(ls(t) + lsur(), -4096, 8191);
  x[3] = JbAround::lg1((u32)q_min<i32>(q_abs(p8), 1 << 24)), x[4] = JbAround::lg1((u32)q_min<i32>(q_abs(b8), 1 << 24)), x[5] = Lq[n];
  x[6] = (i16)ll, x[7] = (i16)(ll * ll >> 10), x[8] = left == 49 - t ? 256 : 0;
  auto by = [&](const u16* c) { return (u32)c[n - 1] * (u > 1 || v) + c[n - 8] + (u < 7 ? c[n + 1] : 0) + (v < 7 ? c[n + 8] : 0); };
  for (int b = 0; b < 4; b++)
    if (A.has[b]) x[9 + b] = JbAround::lg1(A.a[b][n]), x[13 + b] = JbAround::lg1(by(A.a[b]));
  memcpy(x + 17, A.band[0], 10), memcpy(x + 22, A.band[1], 10), x[27] = A.sum4;
  // this block's values before it: beside it, and the last ones
  static const signed char dn[7] = {-1, -8, -9, -2, -16, -7, 7};
  for (int k = 0; k < 7; k++) {
    const int m = n + dn[k];
    if (m > 8 && m < 64 && jbp.of[m] < t) x[28 + k] = JbAround::lg1((u32)q_abs((i32)cur[m]));
  }
  u32 s = 0;
  static const u8 w[4] = {3, 6, 12, 49};
  for (int k = 0, i = t - 1; k < 4; k++) {
    for (; i >= 0 && i >= t - w[k]; i--) s += (u32)q_abs((i32)cur[jbp.at[i]]);
    x[35 + k] = JbAround::lg1(s);
  }
  for (int b = 4; b < 6; b++)
    if (A.has[b]) x[39 + 3 * (b - 4)] = JbAround::lg1(A.a[b][n]), x[40 + 3 * (b - 4)] = JbAround::lg1(by(A.a[b])), x[41 + 3 * (b - 4)] = A.all[b];
  return jb_dot<48>(x, jb_w[ch][t]) >> 12;
}

// the same of an edge's value, of place t (jb_w's rows 49 to 62), about mu:
// econf the blend's expected error, pb, pbl and p6 the bank's prediction, the
// blend's and the fit's, nz the 7x7 count, act the magnitudes' sum so far
i32 JBank::escale(const JbAround& A, int ch, int t, const short* cur, i32 econf, i32 mu, i32 pb, i32 pbl, i32 p6, i32 nz, u32 act, i16* x) const {
  const int n = jbp.at[t], al = t < 56 ? 1 : 8, in = 9 - al, i = n / al;  // (the steps along the edge and into the block)
  auto l8 = [](i32 v) { return JbAround::lg1((u32)q_min<i32>(q_abs(v), 1 << 24)); };
  memset(x, 0, 48 * sizeof *x);
  x[0] = 256, x[1] = (i16)jb_lg((u64)q_clamp<i32>(econf, 1, 32767)), x[2] = (i16)q_clamp<i32>(ls(t) + lsur(), -4096, 8191);
  x[3] = l8(mu), x[4] = l8(pb), x[5] = Lq[n], x[6] = l8(p6 - pbl), x[7] = l8(pb - pbl), x[8] = JbAround::lg1((u32)nz);
  auto by = [&](const u16* c) { return (u32)(i > 1 ? c[n - al] : 0) + (i < 7 ? c[n + al] : 0) + c[n + in]; };
  for (int b = 0; b < 4; b++)
    if (A.has[b]) x[9 + b] = JbAround::lg1(A.a[b][n]), x[13 + b] = JbAround::lg1(by(A.a[b]));
  memcpy(x + 17, A.band[0], 10), memcpy(x + 22, A.band[1], 10), x[27] = A.sum4;
  u32 s = 0;
  for (int k = 1; k < i; k++) s += (u32)q_abs((i32)cur[n - k * al]);
  x[28] = JbAround::lg1((u32)q_abs((i32)cur[n + in])), x[29] = JbAround::lg1((u32)q_abs((i32)cur[n + 2 * in]));
  x[30] = i > 1 ? JbAround::lg1((u32)q_abs((i32)cur[n - al])) : 0, x[31] = i > 2 ? JbAround::lg1((u32)q_abs((i32)cur[n - 2 * al])) : 0;
  x[32] = JbAround::lg1(s), x[33] = JbAround::lg1(act);
  x[34] = i < 7 ? JbAround::lg1((u32)q_abs((i32)cur[n + al + in])) : 0, x[35] = i > 1 ? JbAround::lg1((u32)q_abs((i32)cur[n - al + in])) : 0;
  s = 0;
  for (int k = 1; k < 8; k++) s += (u32)q_abs((i32)cur[k * al + in]);
  x[36] = JbAround::lg1(s);
  for (int b = 4; b < 6; b++)
    if (A.has[b]) x[39 + 3 * (b - 4)] = JbAround::lg1(A.a[b][n]), x[40 + 3 * (b - 4)] = JbAround::lg1(by(A.a[b])), x[41 + 3 * (b - 4)] = A.all[b];
  return jb_dot<48>(x, jb_w[ch][t]) >> 12;
}

// the same of a DC's difference from its prediction (jb_w's row 63), about
// mu: econf the blend's expected error, dp the eight predictions and pdc the
// blend, all less the prediction (1/8 steps), d the DCs around less it
// (above, left, above left, above right) and the two before's differences,
// spread of the boundary's estimates
i32 JBank::dscale(const JbAround& A, int ch, i32 econf, const i32* d, const i32* dp, i32 mu, i32 pdc, i32 nz, u32 spread, const short* cur, i16* x) const {
  auto l8 = [](i32 v) { return JbAround::lg1((u32)q_min<i32>(q_abs(v), 1 << 24)); };
  memset(x, 0, 48 * sizeof *x);
  x[0] = 256, x[1] = (i16)jb_lg((u64)q_clamp<i32>(econf, 1, 32767)), x[2] = (i16)q_clamp<i32>(ls(63) + lsur(), -4096, 8191);
  x[3] = l8(mu), x[4] = l8(dp[4]), x[5] = Lq[0], x[6] = l8(mu - dp[4]), x[7] = l8(pdc - dp[4]), x[8] = JbAround::lg1((u32)nz);
  for (int k = 0; k < 6; k++) x[9 + k] = l8(d[k]);
  x[15] = JbAround::lg1(spread), x[16] = (i16)(x[8] * x[8] >> 10);
  memcpy(x + 17, A.band[0], 10), memcpy(x + 22, A.band[1], 10), x[27] = A.sum4;
  u32 s[3] = {};
  for (int k = 1; k < 8; k++) s[0] += (u32)q_abs((i32)cur[k]), s[1] += (u32)q_abs((i32)cur[8 * k]);
  for (int k = 0; k < 49; k++) s[2] += (u32)q_abs((i32)cur[jz.inter[k]]);
  x[28] = JbAround::lg1(s[0]), x[29] = JbAround::lg1(s[1]), x[30] = JbAround::lg1(s[2]);
  x[31] = JbAround::lg1((u32)q_abs((i32)cur[1])), x[32] = JbAround::lg1((u32)q_abs((i32)cur[8]));
  x[33] = l8(dp[6] - mu), x[34] = l8(dp[7] - mu), x[35] = l8(dp[0] - dp[1]), x[36] = l8(dp[2] - dp[3]);
  x[37] = A.all[2], x[38] = A.all[3];
  for (int b = 4; b < 6; b++)
    if (A.has[b]) x[39 + 3 * (b - 4)] = A.band[b][0], x[40 + 3 * (b - 4)] = A.band[b][1], x[41 + 3 * (b - 4)] = A.all[b];
  return jb_dot<48>(x, jb_w[ch][63]) >> 12;
}

// the 7x7 count's distribution, before any of the block's coefficients is
// known: how many the bank expects not to be 0, with the surprise around
// half trusted, and how sure it is of each; the counts around (nz4: above,
// left, above left, above right) and the luma's (lnz, lact); the blocks
// around by bands. x[64] what it sees
JbCount JBank::count(const JbAround& A, int ch, const i32* nz4, i32 lnz, u32 lact, i16* x) const {
  const i32 sur = lsur(), h = -le - (sur >> 1);
  u32 E = 0, V2 = 0;  // (16 bits)
  for (int t = 0; t < 49; t++) {
    const int n = jbp.at[t];
    // half a step, and the prediction, over the expected error (1/256)
    const i32 r = h - M[t];
    const i32 hs = q_min<i32>(jb_ex(r + Lq[n], 7), 4095), d = q_min<i32>(jb_ex(r + jb_lg((u64)q_abs(f[t]) + 1) - 2560, 8), 8191);
    const u32 z = d < hs ? 65536 - ((pj_lap[hs - d] + pj_lap[q_min<i32>(hs + d, 4095)]) >> 1) : (pj_lap[q_min<i32>(d - hs, 4095)] - pj_lap[q_min<i32>(d + hs, 4095)]) >> 1;  // (P(0))
    E += 65536 - z, V2 += (z * ((65536 - z) >> 2)) >> 14;
  }
  memset(x, 0, 64 * sizeof *x);
  x[0] = 256, x[1] = (i16)(jb_lg((u64)E + 19661) - jb_lg((u64)(3230925 - q_min<u32>(E, 3211264)))), x[2] = (i16)(jb_lg((u64)V2 + 6554) - 4096);
  for (int b = 0; b < 4; b++) x[3 + b] = (i16)jb_odds(nz4[b], 49);
  x[7] = (i16)jb_odds(q_min<i32>(lnz, 49), 49), x[8] = (i16)sur, x[9] = JbAround::lg1(lact);
  memcpy(x + 10, A.band, 60);
  for (int b = 4; b < 6; b++) {
    int k = 0;
    for (int j = 0; j < 49; j++) k += A.a[b][jz.inter[j]] != 0;
    if (A.has[b]) x[36 + b] = (i16)jb_odds(k, 49);
  }
  static const u8 qs[5] = {1, 9, 18, 27, 36};
  for (int k = 0; k < 5; k++) x[42 + k] = Lq[qs[k]];
  for (int k = 0; k < 7; k++) x[47 + k] = (i16)((i32)x[1 + k] * x[1 + k] >> 8);
  const i32 a = jb_dot<64>(x, jb_cw[ch][0]) >> 12, b = jb_dot<64>(x, jb_cw[ch][1]) >> 12;
  return {(i32)(((u64)pj_sq16[q_clamp<i32>(a, -2047, 2047) + 2048] * 49) >> 8), jb_ex(q_clamp<i32>(-b, -2048, 2048), 16)};
}

// (version 156) The learnt logits of a value's decisions (256 a unit, as the
// mixers' inputs), linear as the scales: of what those see, x[0] to x[44];
// the decision's closed form, of a two-sided exponential distribution, about
// the value's centre and at its learnt scale, its square and magnitude, x[45]
// on; those about four further predictions and their squares, x[48] on; and
// eight products found one by one by what they told of the places' zeros
// (x[56] on)
struct jlgt {
  alignas(32) i16 x[64];
  const i16(*w)[64];  // the place's weights (jb_z), and its quarters'
  const i16* q;       // bounds (jb_zq)
  int nz;             // how many are decision 0's
  i32 am[5];          // the predictions' magnitudes
  u32 st[5];          // and their scales' jlt.t
  const u8 (*pa)[2];  // the products' inputs
};
// (an interior value's, an edge's, a DC's)
static const u8 jl_pa[3][8][2] = {{{6, 52}, {5, 5}, {5, 36}, {19, 29}, {3, 5}, {25, 36}, {48, 52}, {3, 6}},
                                  {{8, 32}, {32, 46}, {27, 27}, {5, 8}, {5, 5}, {48, 53}, {8, 8}, {3, 5}},
                                  {{1, 1}, {5, 5}, {3, 3}, {1, 8}, {3, 5}, {48, 53}, {1, 3}, {27, 27}}};
// decision k: 0 whether the value is not 0, 1 .. 3 whether its magnitude is
// 2^k or more, given half that or more
static INLINE i32 jlgt_up(jlgt& g, int k) {
  i16* const x = g.x;
  for (int i = 0; i < 5; i++) {
    const i32 f = q_clamp<i32>(k ? jl_up(g.am[i], (4 << k) - 4, 4 << k, jl_ln8[k - 1], g.st[i]) : jl_up(g.am[i], 0, 4, kJlLn4, g.st[i]), -2047, 2047);
    if (i)
      x[47 + i] = (i16)f, x[51 + i] = (i16)(f * f >> 10);
    else
      x[45] = (i16)f, x[46] = (i16)(f * f >> 10), x[47] = (i16)q_abs(f);
  }
  const u8(*const p)[2] = g.pa;
  for (int i = 0; i < 8; i++) x[56 + i] = (i16)q_min<i32>((i32)x[p[i][0]] * x[p[i][1]] >> 10, 32767);
  int r = g.nz + k + 2;
  if (k < 2) {
    auto qr = [](i32 v, const i16* q) { return (v > q[0]) + (v > q[1]) + (v > q[2]); };
    r = qr(x[2], g.q);
    r = k ? g.nz + r : g.nz == 4 ? r : 4 * r + qr(x[8], g.q + 3);
  }
  return q_clamp<i32>(jb_dot<64>(x, g.w[r]) >> 12, -2047, 2047);
}
// the sign's, of a magnitude of lm + 1 bits: the eight predictions' forms f,
// and each times the tracked error's logarithm, the bank's and lm (jb_zs)
static INLINE i32 jlgt_sign(const i16* f, int lm, const jzx& z) {
  alignas(32) i16 x[32];
  const i32 l = q_min<i32>(lm, 4) * 256;
  for (int j = 0; j < 8; j++) x[j] = f[j], x[8 + j] = (i16)(f[j] * z.sx[0] >> 8), x[16 + j] = (i16)(f[j] * z.sx[1] >> 8), x[24 + j] = (i16)(f[j] * l >> 8);
  JB_DUMP((jbd_sc = (i16)((z.ws - jb_zs[0][0]) / 32), memcpy(jbd_sx, x, 64)));
  return q_clamp<i32>(jb_dot<32>(x, z.ws) >> 12, -2047, 2047);
}
