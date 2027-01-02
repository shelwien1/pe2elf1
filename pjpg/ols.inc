// ols.inc -- online least squares in fixed point (PLAN.md 7.10): the fits
// of komla-jpeg -3 (interior coefficients, edge coefficients, DC), with
// 64-bit integer sums and a Gauss-Seidel solve.
//
//   A[i][j], b[i]   sums of x[i] x[j] and x[i] y, i64; forgetting applied
//                   once per solve, A -= A >> 6 ((1 - 1/1024)^16); version
//                   43 on, >> 7 for the interior's fits and >> 5 for the
//                   edges' (JModel::fits_dec())
//   w[i]            weights, Q16, |w| <= 2^20; start w[0] = w[1] = 1/2, or
//                   primed (version 29 on) the trained weights, with A's
//                   diagonal R and b R w (as if seen: R 2^11 or 2^10 by set)
//
// Inputs and targets are saturated to +-32767, so |A|, |b| < 2^42. An
// update keeps its inputs and target (16-bit); their products are summed at
// the solve, 16 samples' at once (jols_merge(): the same sums as adding
// each sample's, the rows of inputs zero in all 16 skipped; measured: 7 %
// fewer instructions over a JPEG than adding each sample's products of its
// nonzero inputs). Every 16 updates: s = max(0, bits(max A[i][i])
// - 30), a = A >> s, the ridge max(64 >> s, 1) on a's diagonal, beta =
// b >> s, and NS sweeps (one) of r = (beta[i] << 16) - sum a[i][j] w[j],
// w[i] += r / a[i][i], from the weights the last solve left (with one
// sweep, in one pass: each row decayed, shifted and used as it is read, a
// not kept: 0.6 to 0.8 % fewer instructions over an image). (Measured:
// solving twice as often, with one sweep and half the window, codes 0.04%
// smaller than two sweeps every 32 for about the same time; more often
// still gains a little more for much more time.) -DJOLS_IV, _SW, _DECAY
// and _RG set the four for experiments.
//
// With -DPJ_REF_FLOAT the fits are komla-jpeg's (doubles, Cholesky): a
// test build, to measure what the fixed point costs. (Included by
// pjpg.inc, inside namespace pj.)

#ifndef JOLS_DECAY
#define JOLS_DECAY 6  // A -= A >> JOLS_DECAY at each solve
#endif
#ifndef JOLS_IV
#define JOLS_IV 16  // updates between solves
#endif
#ifndef JOLS_RG
#define JOLS_RG 64  // the ridge
#endif
#ifndef JOLS_SW
#define JOLS_SW 1  // Gauss-Seidel sweeps per solve
#endif
enum { JOLS_INTERVAL = JOLS_IV, JOLS_RIDGE = JOLS_RG, JOLS_NS = JOLS_SW, JOLS_WMAX = 1 << 20 };

#ifndef PJ_REF_FLOAT
// the sums of JOLS_INTERVAL samples' products (input i's samples at xs[i *
// JOLS_INTERVAL], i < n4, zeros past n; the targets' at ys) added to A (n
// rows of n4, row i from its group of four on: solve() reads the upper
// triangle) and b, and the same sums to a second A and b if TWO: each
// cell's over the samples at once (in the AVX2 path 16 of them by
// _mm256_madd_epi16, a pair of products being under 2^31); the rows of
// inputs zero in all of them, which add nothing, skipped
template <bool TWO>
static void jols_merge(const i16* xs, const i16* ys, int n, int n4, i64* a0, i64* b0, i64* a1, i64* b1, bool red32 = false) {
#ifdef PJPG_AVX2
  if (JOLS_INTERVAL == 16 && red32) {
    // (every input and target below 2^13 in magnitude: a cell's 16
    // products sum to under 2^30, so its sum is reduced in 32 bits)
    auto sum4 = [](__m256i m0, __m256i m1, __m256i m2, __m256i m3) -> __m256i {
      const __m256i h = _mm256_hadd_epi32(_mm256_hadd_epi32(m0, m1), _mm256_hadd_epi32(m2, m3));
      return _mm256_cvtepi32_epi64(_mm_add_epi32(_mm256_castsi256_si128(h), _mm256_extracti128_si256(h, 1)));
    };
    auto ld = [xs](int i) { return _mm256_loadu_si256((const __m256i*)(xs + i * 16)); };
    auto add = [](i64* p, __m256i s) { _mm256_storeu_si256((__m256i*)p, _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)p), s)); };
    for (int i = 0; i < n; i++) {
      const __m256i xi = ld(i);
      if (_mm256_testz_si256(xi, xi)) continue;
      i64 *r0 = a0 + (sz)i * n4, *r1 = TWO ? a1 + (sz)i * n4 : nullptr;
      for (int j = i & ~3; j < n4; j += 4) {
        const __m256i s = sum4(_mm256_madd_epi16(xi, ld(j)), _mm256_madd_epi16(xi, ld(j + 1)),
                               _mm256_madd_epi16(xi, ld(j + 2)), _mm256_madd_epi16(xi, ld(j + 3)));
        add(r0 + j, s);
        if (TWO) add(r1 + j, s);
      }
    }
    const __m256i vy = _mm256_loadu_si256((const __m256i*)ys);
    for (int i = 0; i < n4; i += 4) {
      const __m256i s = sum4(_mm256_madd_epi16(ld(i), vy), _mm256_madd_epi16(ld(i + 1), vy),
                             _mm256_madd_epi16(ld(i + 2), vy), _mm256_madd_epi16(ld(i + 3), vy));
      add(b0 + i, s);
      if (TWO) add(b1 + i, s);
    }
    return;
  }
  if (JOLS_INTERVAL == 16) {
    // four cells' sums of 16 products: the pairs' (madd), widened and added
    // in pairs, the four reduced into one register
    auto sum4 = [](__m256i m0, __m256i m1, __m256i m2, __m256i m3) -> __m256i {
      auto wide = [](__m256i m) {
        return _mm256_add_epi64(_mm256_cvtepi32_epi64(_mm256_castsi256_si128(m)),
                                _mm256_cvtepi32_epi64(_mm256_extracti128_si256(m, 1)));
      };
      const __m256i s0 = wide(m0), s1 = wide(m1), s2 = wide(m2), s3 = wide(m3);
      const __m256i t0 = _mm256_add_epi64(_mm256_unpacklo_epi64(s0, s1), _mm256_unpackhi_epi64(s0, s1));
      const __m256i t1 = _mm256_add_epi64(_mm256_unpacklo_epi64(s2, s3), _mm256_unpackhi_epi64(s2, s3));
      return _mm256_add_epi64(_mm256_permute2x128_si256(t0, t1, 0x20), _mm256_permute2x128_si256(t0, t1, 0x31));
    };
    auto ld = [xs](int i) { return _mm256_loadu_si256((const __m256i*)(xs + i * 16)); };
    auto add = [](i64* p, __m256i s) { _mm256_storeu_si256((__m256i*)p, _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)p), s)); };
    for (int i = 0; i < n; i++) {
      const __m256i xi = ld(i);
      if (_mm256_testz_si256(xi, xi)) continue;
      i64 *r0 = a0 + (sz)i * n4, *r1 = TWO ? a1 + (sz)i * n4 : nullptr;
      for (int j = i & ~3; j < n4; j += 4) {
        const __m256i s = sum4(_mm256_madd_epi16(xi, ld(j)), _mm256_madd_epi16(xi, ld(j + 1)),
                               _mm256_madd_epi16(xi, ld(j + 2)), _mm256_madd_epi16(xi, ld(j + 3)));
        add(r0 + j, s);
        if (TWO) add(r1 + j, s);
      }
    }
    const __m256i vy = _mm256_loadu_si256((const __m256i*)ys);
    for (int i = 0; i < n4; i += 4) {
      const __m256i s = sum4(_mm256_madd_epi16(ld(i), vy), _mm256_madd_epi16(ld(i + 1), vy),
                             _mm256_madd_epi16(ld(i + 2), vy), _mm256_madd_epi16(ld(i + 3), vy));
      add(b0 + i, s);
      if (TWO) add(b1 + i, s);
    }
    return;
  }
#endif
  // (a pair of products in 32 bits, as _mm256_madd_epi16 has it: four
  // factors of -32768 make 2^31, which wraps)
  static_assert(JOLS_INTERVAL % 2 == 0, "jols: the samples' products are added in pairs");
  auto sum = [](const i16* p, const i16* q) {
    i64 s = 0;
    for (int k = 0; k < JOLS_INTERVAL; k += 2) s += (i32)((u32)((i32)p[k] * q[k]) + (u32)((i32)p[k + 1] * q[k + 1]));
    return s;
  };
  for (int i = 0; i < n; i++) {
    const i16* xi = xs + i * JOLS_INTERVAL;
    for (int j = i; j < n; j++) {
      const i16* xj = xs + j * JOLS_INTERVAL;
      const i64 s = sum(xi, xj);
      a0[(sz)i * n4 + j] += s;
      if (TWO) a1[(sz)i * n4 + j] += s;
    }
    const i64 s = sum(xi, ys);
    b0[i] += s;
    if (TWO) b1[i] += s;
  }
}

struct jols {
  int n, n4, cnt;  // n4: a row's length, n rounded up to a multiple of 4
  int dec;         // the forgetting: A -= A >> dec at each solve
  // (version 132) solved at every sdv-th batch of JOLS_INTERVAL samples
  // (1 but where JModel sets it: once a state has coded kFs132 blocks, its
  // edge fits 4, from version 133 8, and its interior fits from version 133
  // 2), each batch merged; nb the batches since the last solve
  int sdv, nb;
  i32 w[JF_MAX];
  i32 x[JF_MAX + 4];  // the inputs of the last prediction (zeros past n)
  i64 b[JF_MAX];
  i64* A;  // n rows of n4: the symmetric matrix's upper triangle (zeros past n)
  // the samples since the last solve (keep()): input i's at xs[i *
  // JOLS_INTERVAL] (n4 rows, zeros past n), then the targets' row (none
  // without own: the second of a jols2). In the AVX2 path sample k's
  // inputs at xs[k * n4] instead (JOLS_INTERVAL rows of n4), transposed
  // as merge() reads them (the targets' row the same)
  i16* xs;
  void Init(int nn, int d = JOLS_DECAY, bool own = true) {
    n = nn, n4 = (nn + 3) & ~3, cnt = 0, dec = d, sdv = 1, nb = 0;
#ifdef PJPG_JBD
    D = nullptr;
#endif
    memset(w, 0, sizeof w), memset(x, 0, sizeof x), memset(b, 0, sizeof b);
    const sz na = (sz)(n ? n : 1) * n4 * sizeof(i64) + 32, nx = own ? (sz)(n4 + 1) * JOLS_INTERVAL * sizeof(i16) : 0;
    A = (i64*)mem_alloc(na + nx);
    memset(A, 0, (sz)n * n4 * sizeof(i64));
    xs = own ? (i16*)((u8*)A + na) : nullptr;
    if (own) memset(xs, 0, nx);
    if (n > 0) w[0] = 1 << 15;
    if (n > 1) w[1] = 1 << 15;
  }
  // the start: the sums as of K targets that the weights as they are fit
  // and whose inputs vary together as C says (their mean products, 1/16,
  // the lower half by rows; null none: version 156, before R alone), and R
  // more on A's diagonal. The solves after start from them, not from the
  // few targets they have
  void start(const i32* C, i32 K, i64 R) {
    memset(A, 0, (sz)n * n4 * sizeof(i64)), memset(b, 0, sizeof b);
    for (int i = 0; i < n; i++) A[(sz)i * n4 + i] = R, b[i] = R * w[i];
    for (int i = 0; C && i < n; i++)
      for (int j = 0; j <= i; j++) {
        const i64 v = ((i64)*C++ * K) >> 4;
        A[(sz)j * n4 + i] += v, b[j] += v * w[i];  // (the upper half)
        if (j < i) b[i] += v * w[j];
      }
    for (int i = 0; i < n; i++) b[i] >>= 16;
  }
#ifdef PJPG_JBD
  // (the dump, jbank.inc's: the sums of a fit's targets and inputs, as it quits)
  double* D;
  int tag;
  i64 ns;
  void fitd(int t) {
    if (jbd_f('f')) tag = t, ns = 0, D = (double*)calloc((size_t)(n + 1) * (n + 1), 8);
  }
  void fita(const i32* xi, i32 y) {
    ns++;
    for (int i = 0; i <= n; i++) {
      const double a = i < n ? xi[i] : y;
      for (int j = 0; j < n; j++) D[i * (n + 1) + j] += a * xi[j];
      D[i * (n + 1) + n] += a * y;
    }
  }
  void fitq() {
    if (D && ns) {
      FILE* const f = jbd_f('f');
      const i32 h[4] = {tag, n, (i32)ns, 0};
      fwrite(h, 1, 16, f), fwrite(D, 8, (size_t)(n + 1) * (n + 1), f);
    }
    free(D), D = nullptr;
  }
  void Quit() { fitq(), mem_free(A), A = nullptr; }
#else
  void Quit() { mem_free(A), A = nullptr; }
#endif
  // the prediction from the inputs in, Q16 (kept for update()); in holds
  // n4 inputs, zeros past n
  INLINE i64 predict(const i32* in) {
#ifdef PJPG_AVX2
    __m256i acc = _mm256_setzero_si256();
    for (int i = 0; i < n4; i += 4) {
      __m128i v = _mm_loadu_si128((const __m128i*)(in + i));
      _mm_storeu_si128((__m128i*)(x + i), v);
      __m256i vw = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(w + i)));
      acc = _mm256_add_epi64(acc, _mm256_mul_epi32(_mm256_cvtepi32_epi64(v), vw));
    }
    __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    return h_lo64(h) + h_hi64(h);
#else
    i64 s = 0;
    for (int i = 0; i < n; i++) x[i] = in[i], s += (i64)w[i] * in[i];
    return s;
#endif
  }
  // the prediction from the inputs in, as predict(), but not kept
  INLINE i64 dot(const i32* in) const {
#ifdef PJPG_AVX2
    __m256i acc = _mm256_setzero_si256();
    for (int i = 0; i < n4; i += 4) {
      const __m256i v = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(in + i)));
      acc = _mm256_add_epi64(acc, _mm256_mul_epi32(v, _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(w + i)))));
    }
    __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    return h_lo64(h) + h_hi64(h);
#else
    i64 s = 0;
    for (int i = 0; i < n; i++) s += (i64)w[i] * in[i];
    return s;
#endif
  }
  // the prediction from the inputs in x (kept for update(), zeros past
  // n) but the o0th to the o0 + on - 1th, T[g[i]], put in x here: s0, the
  // sum of the others' products, plus theirs
  INLINE i64 predict_part(i64 s0, const i32* T, const u16* g, int o0, int on) {
    i64 s = s0;
    for (int i = o0; i < o0 + on; i++) {
      const i32 v = T[g[i]];
      x[i] = v, s += (i64)w[i] * v;
    }
    return s;
  }
  // the target y of the inputs last predicted from
  void update(i32 y) {
    keep(y, cnt);
    if (++cnt >= JOLS_INTERVAL) {
      cnt = 0, merge(nullptr);
      if (++nb >= sdv) nb = 0, solve();
    }
  }
  // the inputs last predicted from and their target y as sample k (the
  // target saturated as the inputs are)
  INLINE void keep(i32 y, int k) {
    const int m = n4;
#ifdef PJPG_JBD
    if (D) fita(x, y);
#endif
#ifdef PJPG_AVX2
    // (a row, packed eight at a time, the inputs saturated: a damaged
    // image's may be past 16 bits; n4 a multiple of 4)
    i16* c = xs + k * m;
    int i = 0;
    for (; i + 8 <= m; i += 8)
      _mm_storeu_si128((__m128i*)(c + i), _mm_packs_epi32(_mm_loadu_si128((const __m128i*)(x + i)), _mm_loadu_si128((const __m128i*)(x + i + 4))));
    if (i < m) _mm_storel_epi64((__m128i*)(c + i), _mm_packs_epi32(_mm_loadu_si128((const __m128i*)(x + i)), _mm_setzero_si128()));
    xs[JOLS_INTERVAL * m + k] = (i16)q_clamp<i32>(y, -32767, 32767);
#else
    i16* c = xs + k;
    for (int i = 0; i < m; i++, c += JOLS_INTERVAL) *c = (i16)q_clamp<i32>(x[i], -32768, 32767);
    *c = (i16)q_clamp<i32>(y, -32767, 32767);
#endif
  }
  // the samples' sums into A and b, and into g's (if g: of the same inputs)
  void merge(jols* g) {
#ifdef PJPG_AVX2
    // (the rows transposed: input i's JOLS_INTERVAL samples at t[i * 16],
    // eight inputs at a time, samples k and k + 8 in a register's halves;
    // the last group of four reads four cells past its rows, the next
    // row's or the targets', and keeps none of them)
    static_assert(JOLS_INTERVAL == 16, "jols: the AVX2 path keeps 16 samples");
    alignas(32) i16 t[(JF_MAX + 4 + 1) * 16];
    const int m = n4;
    __m256i big = _mm256_setzero_si256();  // (the magnitudes' bits, ORed)
    for (int i = 0; i < m; i += 8) {
      __m256i r[8];
      for (int k = 0; k < 8; k++)
        r[k] = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(xs + k * m + i))),
                                       _mm_loadu_si128((const __m128i*)(xs + (k + 8) * m + i)), 1),
        big = _mm256_or_si256(big, _mm256_abs_epi16(r[k]));
      __m256i a[8], b[8];
      for (int k = 0; k < 4; k++) a[2 * k] = _mm256_unpacklo_epi16(r[2 * k], r[2 * k + 1]), a[2 * k + 1] = _mm256_unpackhi_epi16(r[2 * k], r[2 * k + 1]);
      for (int k = 0; k < 2; k++)
        for (int h = 0; h < 2; h++)
          b[4 * k + h] = _mm256_unpacklo_epi32(a[4 * k + h], a[4 * k + 2 + h]), b[4 * k + 2 + h] = _mm256_unpackhi_epi32(a[4 * k + h], a[4 * k + 2 + h]);
      // (b[0]: inputs i, i + 1 of samples 0-3; b[2]: i + 2, i + 3; b[1]:
      // i + 4, i + 5; b[3]: i + 6, i + 7; b[4..7] the same of samples 4-7)
      static const int o[4] = {0, 4, 2, 6};
      for (int h = 0; h < 4; h++) {
        const int c = i + o[h];
        if (c >= m) continue;  // (n4 a multiple of 4: c + 1 too)
        _mm256_store_si256((__m256i*)(t + c * 16), _mm256_unpacklo_epi64(b[h], b[4 + h]));
        _mm256_store_si256((__m256i*)(t + (c + 1) * 16), _mm256_unpackhi_epi64(b[h], b[4 + h]));
      }
    }
    const __m256i ty = _mm256_loadu_si256((const __m256i*)(xs + JOLS_INTERVAL * m));
    _mm256_store_si256((__m256i*)(t + m * 16), ty);
    big = _mm256_or_si256(big, _mm256_abs_epi16(ty));
    const bool red32 = _mm256_testz_si256(big, _mm256_set1_epi16(-8192));
    if (g)
      jols_merge<true>(t, t + m * 16, n, m, A, b, g->A, g->b, red32);
    else
      jols_merge<false>(t, t + m * 16, n, m, A, b, nullptr, nullptr, red32);
#else
    if (g)
      jols_merge<true>(xs, xs + n4 * JOLS_INTERVAL, n, n4, A, b, g->A, g->b);
    else
      jols_merge<false>(xs, xs + n4 * JOLS_INTERVAL, n, n4, A, b, nullptr, nullptr);
#endif
  }
  void solve() {
    // A -= A >> JOLS_DECAY (in the AVX2 path as the cells are copied to a
    // below: the largest diagonal, which sets the shift, is found first)
    i64 md = 1;
#ifdef PJPG_AVX2
    for (int i = 0; i < n; i++) {
      i64 d = A[(sz)i * n4 + i];
      d -= d >> dec;
      md = d > md ? d : md;
    }
#else
    const sz na = (sz)n * n4;
    for (sz i = 0; i < na; i++) A[i] -= A[i] >> dec;
    for (int i = 0; i < n; i++) md = A[(sz)i * n4 + i] > md ? A[(sz)i * n4 + i] : md;
#endif
    for (int i = 0; i < n; i++) b[i] -= b[i] >> dec;
    int s = 63 - __builtin_clzll((u64)md) + 1 - 30;
    if (s < 0) s = 0;
    // a: A >> s in rows of n4 (zeros past n, as w is)
    alignas(32) static thread_local i32 a[JF_MAX * JF_MAX];  // (scratch: each cell read is written first)
    i64 beta[JF_MAX];
    i32 ridge = (JOLS_RIDGE >> s) > 1 ? JOLS_RIDGE >> s : 1;
#ifdef PJPG_AVX2
    // (an arithmetic shift of 64-bit lanes: a logical one, the sign
    // filled in from the left)
    // (only the cells from i & ~3 on are ever nonzero)
    const __m128i sc = _mm_cvtsi32_si128(s), fc = _mm_cvtsi32_si128(64 - s);
    const __m128i dc = _mm_cvtsi32_si128(dec), dfc = _mm_cvtsi32_si128(64 - dec);
    const __m256i z = _mm256_setzero_si256(), pk = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
    if (JOLS_NS == 1) {
      const __m256i sb = _mm256_set1_epi64x((i64)((u64)1 << 63)), db = _mm256_set1_epi64x((i64)(((u64)1 << 63) >> dec)),
                    sbs = _mm256_set1_epi64x((i64)(((u64)1 << 63) >> s));
      // one sweep: each row's cells decayed, shifted and used as they are
      // read, not kept (a's cells are their low 32 bits, as _mm256_mul_epi32
      // takes them; the diagonal's ridge added to the row's sum apart: a's
      // diagonal is under 2^30); t: the row shifted, for lo[]
      // (lc: lo[i], carried from the row before in a register: the rows
      // are a chain through it, w[i] the division of r, which lo[i + 1]
      // needs at once, so it is not the vector store's and its load's)
      alignas(32) i64 lo[JF_MAX + 4], t[JF_MAX + 4];
      for (int j = 0; j < n4; j++) lo[j] = 0;
      // (w0: the weights as the solve starts, which a row's sum reads past
      // its diagonal: a vector load of w would take the store of the row
      // before's weight, a load that waits for a store it is wider than,
      // and so each row's sum for the row before's division)
      alignas(32) i32 w0[JF_MAX + 4];
      memcpy(w0, w, sizeof(i32) * n4);
      i64 lc = 0;
      for (int i = 0; i < n; i++) {
        i64* row = A + (sz)i * n4;
        const int j0 = i & ~3;
        __m256i acc = z;
        for (int j = j0; j < n4; j += 4) {
          __m256i v = _mm256_loadu_si256((const __m256i*)(row + j));
          // (v >> k, arithmetic, as (v + 2^63) >> k, logical, less
          // 2^(63 - k): v + 2^63 by flipping the sign bit)
          v = _mm256_add_epi64(_mm256_sub_epi64(v, _mm256_srl_epi64(_mm256_xor_si256(v, sb), dc)), db);
          _mm256_storeu_si256((__m256i*)(row + j), v);
          v = _mm256_sub_epi64(_mm256_srl_epi64(_mm256_xor_si256(v, sb), sc), sbs);
          _mm256_store_si256((__m256i*)(t + j), v);
          if (j == j0)  // (the cells left of the diagonal: lo[] below)
            v = _mm256_and_si256(v, _mm256_cmpgt_epi64(_mm256_setr_epi64x(j0, j0 + 1, j0 + 2, j0 + 3), _mm256_set1_epi64x(i - 1)));
          acc = _mm256_add_epi64(acc, _mm256_mul_epi32(v, _mm256_cvtepi32_epi64(_mm_load_si128((const __m128i*)(w0 + j)))));
        }
        const i32 d = (i32)t[i] + ridge;
        // (d's reciprocal, made before the chain reaches the row: the
        // quotient below by a product, j_div(), exact for a magnitude under
        // 2^32, as nearly all are)
        const u64 dm = j_divm((u32)d);
        const i64 bi = q_clamp<i64>(b[i] >> s, -((i64)1 << 46), (i64)1 << 46);
        __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
        const i64 r0 = (bi << 16) - (h_lo64(h) + h_hi64(h) + (i64)ridge * w0[i]);
        // ((r0 - lc) / d by its magnitude, the sign put back)
        const i64 x = r0 - lc, aq = (i64)j_div(q_abs64(x), (u32)d, dm);
        const i32 wn = (i32)q_clamp<i64>(w0[i] + (x < 0 ? -aq : aq), -JOLS_WMAX, JOLS_WMAX);
        w[i] = wn;
        if (i + 1 < n) lc = lo[i + 1] + (i64)(i32)t[i + 1] * wn;
        // (lo[] at and left of i + 1 is read no more; wn in both halves of
        // each lane: as a lane's sign extension clang made the product a
        // 64-bit one's six instructions)
        const __m256i wi = _mm256_set1_epi32(wn);
        for (int j = j0; j < n4; j += 4) {
          __m256i* l = (__m256i*)(lo + j);
          _mm256_store_si256(l, _mm256_add_epi64(_mm256_load_si256(l), _mm256_mul_epi32(_mm256_load_si256((const __m256i*)(t + j)), wi)));
        }
      }
      return;
    }
    for (int i = 0; i < n; i++) {
      i64* row = A + (sz)i * n4;
      int j0 = i & ~3;
      for (int j = j0; j < n4; j += 4) {
        __m256i v = _mm256_loadu_si256((const __m256i*)(row + j));
        v = _mm256_sub_epi64(v, _mm256_or_si256(_mm256_srl_epi64(v, dc), _mm256_sll_epi64(_mm256_cmpgt_epi64(z, v), dfc)));
        _mm256_storeu_si256((__m256i*)(row + j), v);
        v = _mm256_or_si256(_mm256_srl_epi64(v, sc), _mm256_sll_epi64(_mm256_cmpgt_epi64(z, v), fc));
        _mm_storeu_si128((__m128i*)(a + i * n4 + j), _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(v, pk)));
      }
      for (int j = j0; j < i; j++) a[i * n4 + j] = 0;  // (the lower triangle: lo[] below)
      a[i * n4 + i] += ridge;
      beta[i] = q_clamp<i64>(b[i] >> s, -((i64)1 << 46), (i64)1 << 46);
    }
    // a row's sum over the upper triangle, from the diagonal; lo[i] the rest,
    // sum over j < i of a[j][i] w[j], added as each w[j] is set
    alignas(32) i64 lo[JF_MAX + 4];
    for (int sw = 0; sw < JOLS_NS; sw++) {
      for (int j = 0; j < n4; j++) lo[j] = 0;
      for (int i = 0; i < n; i++) {
        const i32* ai = a + i * n4;
        int j0 = i & ~3;
        __m256i acc = z;
        for (int j = j0; j < n4; j += 4) {
          __m256i va = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(ai + j)));
          __m256i vw = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(w + j)));
          acc = _mm256_add_epi64(acc, _mm256_mul_epi32(va, vw));
        }
        __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
        i64 r = (beta[i] << 16) - (lo[i] + h_lo64(h) + h_hi64(h));
        w[i] = (i32)q_clamp<i64>(w[i] + r / ai[i], -JOLS_WMAX, JOLS_WMAX);
        // (lo[] at and left of i is read no more in this sweep)
        const __m256i wi = _mm256_set1_epi64x(w[i]);
        for (int j = j0; j < n4; j += 4) {
          __m256i va = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(ai + j)));
          __m256i* l = (__m256i*)(lo + j);
          _mm256_store_si256(l, _mm256_add_epi64(_mm256_load_si256(l), _mm256_mul_epi32(va, wi)));
        }
      }
    }
#else
    for (int i = 0; i < n; i++) {
      const i64* row = A + (sz)i * n4;
      for (int j = 0; j < i; j++) a[i * n4 + j] = a[j * n4 + i];
      for (int j = i; j < n4; j++) a[i * n4 + j] = (i32)(row[j] >> s);
      a[i * n4 + i] += ridge;
      beta[i] = q_clamp<i64>(b[i] >> s, -((i64)1 << 46), (i64)1 << 46);
    }
    for (int sw = 0; sw < JOLS_NS; sw++)
      for (int i = 0; i < n; i++) {
        const i32* ai = a + i * n4;
        i64 r = beta[i] << 16;
        for (int j = 0; j < n; j++) r -= (i64)ai[j] * w[j];
        w[i] = (i32)q_clamp<i64>(w[i] + r / ai[i], -JOLS_WMAX, JOLS_WMAX);
      }
#endif
  }
};
#else
#include <math.h>
struct jols {
  int n;
  u32 cnt;
  double a[JF_MAX * JF_MAX], b[JF_MAX], w[JF_MAX], l[JF_MAX * JF_MAX], x[JF_MAX], z[JF_MAX];
  void Init(int nn, int = 0, bool = true) {
    n = nn, cnt = 0;
    for (int i = 0; i < JF_MAX * JF_MAX; i++) a[i] = l[i] = 0;
    for (int i = 0; i < JF_MAX; i++) b[i] = w[i] = x[i] = z[i] = 0;
    if (n > 0) w[0] = 0.5;
    if (n > 1) w[1] = 0.5;
  }
  void start(const i32* C, i32 K, i64 R) {
    for (int i = 0; i < n; i++)
      for (int j = 0; j < n; j++) a[i * n + j] = i == j ? (double)R : 0;
    for (int i = 0; C && i < n; i++)
      for (int j = 0; j <= i; j++) {
        const double v = (double)*C++ * K / 16;
        a[j * n + i] += v;
        if (j < i) a[i * n + j] += v;
      }
    for (int i = 0; i < n; i++) {
      b[i] = 0;
      for (int j = 0; j < n; j++) b[i] += a[i * n + j] * w[j];
    }
  }
  INLINE i64 predict(const i32* in) {
    double s = 0;
    for (int i = 0; i < n; i++) x[i] = in[i], s += w[i] * x[i];
    if (!(s == s) || s > 1e15 || s < -1e15) return 0;
    return (i64)llround(s * 65536.0);
  }
  void Quit() {}
  void update(i32 y) {
    const double lam = 1.0 - 1.0 / 4096.0;
    for (int i = 0; i < n; i++) {
      double xi = x[i];
      double* row = a + i * n;
      for (int j = 0; j <= i; j++) row[j] = lam * row[j] + xi * x[j];
      b[i] = lam * b[i] + (double)y * xi;
    }
    if (++cnt >= JOLS_INTERVAL) cnt = 0, solve();
  }
  void solve() {
    double inv[JF_MAX];
    for (int i = 0; i < n; i++)
      for (int j = 0; j <= i; j++) {
        double s = a[i * n + j];
        if (i == j) s += (double)JOLS_RIDGE;
        for (int k = 0; k < j; k++) s -= l[i * n + k] * l[j * n + k];
        if (i == j) {
          if (!(s > 1e-9)) return;
          double d = sqrt(s);
          l[i * n + i] = d;
          inv[i] = 1.0 / d;
        } else
          l[i * n + j] = s * inv[j];
      }
    for (int i = 0; i < n; i++) {
      double s = b[i];
      for (int k = 0; k < i; k++) s -= l[i * n + k] * z[k];
      z[i] = s * inv[i];
    }
    for (int i = n - 1; i >= 0; i--) {
      double s = z[i];
      for (int k = i + 1; k < n; k++) s -= l[k * n + i] * w[k];
      w[i] = s * inv[i];
    }
  }
};
#endif

// two fits of the same inputs and targets that forget at different rates
// (the lossless model's): the samples since the last solve kept in the
// first's, and their sums added to both: the same sums as updating each
struct jols2 {
  jols f[2];
  // sd: both solved at every sd-th batch of JOLS_INTERVAL samples, not each
  // (the reference fits' solve at each)
  void Init(int n, int d0, int d1, int sd = 1) {
    f[0].Init(n, d0), f[1].Init(n, d1, false);
#ifndef PJ_REF_FLOAT
    sdiv = sd, nb = 0;
#endif
  }
  void Quit() { f[0].Quit(), f[1].Quit(); }
  // the target of the inputs both last predicted from (f[0]'s)
  void update(i32 y) {
#ifndef PJ_REF_FLOAT
    jols& g = f[0];
    g.keep(y, g.cnt);
    if (++g.cnt >= JOLS_INTERVAL) {
      g.cnt = 0, g.merge(&f[1]);
      if (++nb >= sdiv) nb = 0, f[0].solve(), f[1].solve();
    }
#else
    f[0].update(y), f[1].update(y);
#endif
  }
#ifndef PJ_REF_FLOAT
 private:
  int sdiv, nb;  // (nb: the batches since the last solve)
#endif
};

// a prediction in 1/8 steps of q from a Q16 one in dequantized units
// (rounded half away from zero), clamped to +-10^6
static INLINE i32 j_ls8(i64 s, i32 q) {
  i64 num = s * 8, den = (i64)q << 16;
  i64 r = num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
  return (i32)q_clamp<i64>(r, -1000000, 1000000);
}
// j_ls8() by j_div(): (|8 s| + 2^15 q) / (2^16 q) as that >> 16, then / q
static INLINE i32 j_ls8m(i64 s, i32 q, u64 m) {
  const u64 a = q_abs64(s) * 8 + ((u64)(u32)q << 15);
  const i64 r = (i64)j_div(a >> 16, (u32)q, m);
  return (i32)q_clamp<i64>(s >= 0 ? r : -r, -1000000, 1000000);
}
