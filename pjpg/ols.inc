// ols.inc -- online least squares in fixed point (PLAN.md 7.10): the fits
// of komla-jpeg -3 (interior coefficients, edge coefficients, DC), with
// 64-bit integer sums and a Gauss-Seidel solve.
//
//   A[i][j], b[i]   sums of x[i] x[j] and x[i] y, i64; forgetting applied
//                   once per solve, A -= A >> 6 ((1 - 1/1024)^16)
//   w[i]            weights, Q16, |w| <= 2^20; start w[0] = w[1] = 1/2, or
//                   primed (version 29 on) the trained weights, with A's
//                   diagonal R and b R w (as if seen: R 2^11 or 2^10 by set)
//
// Inputs and targets are saturated to +-32767, so |A|, |b| < 2^42. An
// update adds the products of the nonzero inputs only (most inputs, being
// coefficients, are zero). Every 16 updates: s = max(0, bits(max A[i][i])
// - 30), a = A >> s, the ridge max(64 >> s, 1) on a's diagonal, beta =
// b >> s, and NS sweeps (one) of r = (beta[i] << 16) - sum a[i][j] w[j],
// w[i] += r / a[i][i], from the weights the last solve left. (Measured:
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
struct jols {
  int n, n4, cnt;  // n4: a row's length, n rounded up to a multiple of 4
  int dec;         // the forgetting: A -= A >> dec at each solve
  i32 w[JF_MAX];
  i32 x[JF_MAX + 4];  // the inputs of the last prediction (zeros past n)
  i64 b[JF_MAX];
  i64* A;  // n rows of n4: the symmetric matrix's upper triangle (zeros past n)
  void Init(int nn, int d = JOLS_DECAY) {
    n = nn, n4 = (nn + 3) & ~3, cnt = 0, dec = d;
    memset(w, 0, sizeof w), memset(x, 0, sizeof x), memset(b, 0, sizeof b);
    A = (i64*)mem_alloc((sz)(n ? n : 1) * n4 * sizeof(i64) + 32);
    memset(A, 0, (sz)n * n4 * sizeof(i64));
    if (n > 0) w[0] = 1 << 15;
    if (n > 1) w[1] = 1 << 15;
  }
  // the trained start: its weights (n of them, Q16: prior.inc), and as
  // much in the sums as R on A's diagonal says (the solves after start
  // from them, not from the few targets they have)
  void prime(const i32* p, i64 R) {
    memcpy(w, p, sizeof(i32) * n);
    for (int i = 0; i < n; i++) A[(sz)i * n4 + i] = R, b[i] = (R * w[i]) >> 16;
  }
  void Quit() { mem_free(A), A = nullptr; }
  // the prediction from the inputs in, Q16 (kept for update()); in holds
  // n4 inputs, zeros past n
  INLINE i64 predict(const i32* in) {
#ifdef H264P_AVX2
    __m256i acc = _mm256_setzero_si256();
    for (int i = 0; i < n4; i += 4) {
      __m128i v = _mm_loadu_si128((const __m128i*)(in + i));
      _mm_storeu_si128((__m128i*)(x + i), v);
      __m256i vw = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(w + i)));
      acc = _mm256_add_epi64(acc, _mm256_mul_epi32(_mm256_cvtepi32_epi64(v), vw));
    }
    __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    return _mm_cvtsi128_si64(h) + _mm_extract_epi64(h, 1);
#else
    i64 s = 0;
    for (int i = 0; i < n; i++) x[i] = in[i], s += (i64)w[i] * in[i];
    return s;
#endif
  }
  // the target y of the inputs last predicted from
  void update(i32 y) {
    accum(x, y);
    if (++cnt >= JOLS_INTERVAL) cnt = 0, solve();
  }
  // the sums of an update of inputs x (as predict() keeps them), without
  // the solve
  INLINE void accum(const i32* x, i32 y) {
    y = q_clamp<i32>(y, -32767, 32767);
    // the rows of the nonzero inputs (a zero adds nothing), from the
    // diagonal on (solve() mirrors the upper triangle; the cells left of the
    // diagonal in its group of four are summed too, and never read): the
    // same work for each, so that no branch depends on the data but the end
    u64 m = 0;
#ifdef H264P_AVX2
    // (x is zero past n4, and its JF_MAX + 4 cells hold the last load)
    for (int i = 0; i < n4; i += 8) {
      __m256i z8 = _mm256_cmpeq_epi32(_mm256_loadu_si256((const __m256i*)(x + i)), _mm256_setzero_si256());
      m |= (u64)(~(u32)_mm256_movemask_ps(_mm256_castsi256_ps(z8)) & 255u) << i;
    }
    m &= ((u64)1 << n) - 1;
#else
    for (int i = 0; i < n; i++) m |= (u64)(x[i] != 0) << i;
#endif
    while (m) {
      int i = __builtin_ctzll(m);
      m &= m - 1;
      i64 xi = x[i];
      i64* row = A + (sz)i * n4;
#ifdef H264P_AVX2
      const __m256i vx = _mm256_set1_epi64x(xi);
      for (int j = i & ~3; j < n4; j += 4) {
        __m256i xj = _mm256_cvtepi32_epi64(_mm_loadu_si128((const __m128i*)(x + j)));
        __m256i r = _mm256_loadu_si256((const __m256i*)(row + j));
        _mm256_storeu_si256((__m256i*)(row + j), _mm256_add_epi64(r, _mm256_mul_epi32(vx, xj)));
      }
#else
      for (int j = i; j < n; j++) row[j] += xi * x[j];
#endif
      b[i] += xi * y;
    }
  }
  void solve() {
    // A -= A >> JOLS_DECAY (in the AVX2 path as the cells are copied to a
    // below: the largest diagonal, which sets the shift, is found first)
    i64 md = 1;
#ifdef H264P_AVX2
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
#ifdef H264P_AVX2
    // (an arithmetic shift of 64-bit lanes: a logical one, the sign
    // filled in from the left)
    // (only the cells from i & ~3 on are ever nonzero)
    const __m128i sc = _mm_cvtsi32_si128(s), fc = _mm_cvtsi32_si128(64 - s);
    const __m128i dc = _mm_cvtsi32_si128(dec), dfc = _mm_cvtsi32_si128(64 - dec);
    const __m256i z = _mm256_setzero_si256(), pk = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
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
        i64 r = (beta[i] << 16) - (lo[i] + _mm_cvtsi128_si64(h) + _mm_extract_epi64(h, 1));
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
  void Init(int nn, int = 0) {
    n = nn, cnt = 0;
    for (int i = 0; i < JF_MAX * JF_MAX; i++) a[i] = l[i] = 0;
    for (int i = 0; i < JF_MAX; i++) b[i] = w[i] = x[i] = z[i] = 0;
    if (n > 0) w[0] = 0.5;
    if (n > 1) w[1] = 0.5;
  }
  void prime(const i32* p, i64 R) {
    for (int i = 0; i < n; i++) w[i] = p[i] / 65536.0, a[i * n + i] = (double)R, b[i] = R * w[i];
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
// (the lossless model's): the inputs and targets since the last solve kept
// (16-bit: the inputs are within +-32767, j_sat16(), and so is the target),
// their products summed at the solve, each cell's over the samples at once
// (in the AVX2 path 16 of them by _mm256_madd_epi16: a pair of products is
// under 2^31), and added to both: the same sums as updating each
struct jols2 {
  jols f[2];
  // sd: both solved at every sd-th batch of JOLS_INTERVAL samples, not each
  // (the reference fits' solve at each)
  void Init(int n, int d0, int d1, int sd = 1) {
    f[0].Init(n, d0), f[1].Init(n, d1);
#ifndef PJ_REF_FLOAT
    cnt = 0, sdiv = sd, nb = 0, memset(xs, 0, sizeof xs), memset(ys, 0, sizeof ys);
#endif
  }
  void Quit() { f[0].Quit(), f[1].Quit(); }
  // the target of the inputs both last predicted from
  void update(i32 y) {
#ifndef PJ_REF_FLOAT
    const i32* x = f[0].x;
    for (int i = 0; i < f[0].n4; i++) xs[i][cnt] = (i16)x[i];
    ys[cnt] = (i16)q_clamp<i32>(y, -32767, 32767);
    if (++cnt >= JOLS_INTERVAL) {
      cnt = 0;
      merge();
      if (++nb >= sdiv) nb = 0, f[0].solve(), f[1].solve();
    }
#else
    f[0].update(y), f[1].update(y);
#endif
  }
#ifndef PJ_REF_FLOAT
 private:
  // the samples since the last solve: input i's in xs[i] (zeros past n), the
  // targets in ys
  i16 xs[JF_MAX + 4][JOLS_INTERVAL];
  i16 ys[JOLS_INTERVAL];
  int cnt, sdiv, nb;  // (nb: the batches since the last solve)
  static_assert(JOLS_INTERVAL <= 64, "the fits' samples between solves");
  // the sums of the samples' products into both fits' A (row i from its
  // group of four on, as jols::accum()) and b
  void merge() {
    const int n = f[0].n, n4 = f[0].n4;
    i64 *a0 = f[0].A, *a1 = f[1].A;
#ifdef H264P_AVX2
    if (JOLS_INTERVAL == 16) {
      // four cells' sums of 16 products: the pairs' (madd), widened and
      // added in pairs, the four reduced into one register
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
      auto ld = [](const i16* p) { return _mm256_loadu_si256((const __m256i*)p); };
      for (int i = 0; i < n; i++) {
        const __m256i xi = ld(xs[i]);
        i64 *r0 = a0 + (sz)i * n4, *r1 = a1 + (sz)i * n4;
        for (int j = i & ~3; j < n4; j += 4) {
          const __m256i s = sum4(_mm256_madd_epi16(xi, ld(xs[j])), _mm256_madd_epi16(xi, ld(xs[j + 1])),
                                 _mm256_madd_epi16(xi, ld(xs[j + 2])), _mm256_madd_epi16(xi, ld(xs[j + 3])));
          _mm256_storeu_si256((__m256i*)(r0 + j), _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)(r0 + j)), s));
          _mm256_storeu_si256((__m256i*)(r1 + j), _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)(r1 + j)), s));
        }
      }
      const __m256i vy = ld(ys);
      for (int i = 0; i < n4; i += 4) {
        const __m256i s = sum4(_mm256_madd_epi16(ld(xs[i]), vy), _mm256_madd_epi16(ld(xs[i + 1]), vy),
                               _mm256_madd_epi16(ld(xs[i + 2]), vy), _mm256_madd_epi16(ld(xs[i + 3]), vy));
        i64 *b0 = f[0].b + i, *b1 = f[1].b + i;
        _mm256_storeu_si256((__m256i*)b0, _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)b0), s));
        _mm256_storeu_si256((__m256i*)b1, _mm256_add_epi64(_mm256_loadu_si256((const __m256i*)b1), s));
      }
      return;
    }
#endif
    for (int i = 0; i < n; i++) {
      for (int j = i & ~3; j < n4; j++) {
        i64 s = 0;
        for (int k = 0; k < JOLS_INTERVAL; k++) s += (i64)xs[i][k] * xs[j][k];
        a0[(sz)i * n4 + j] += s, a1[(sz)i * n4 + j] += s;
      }
      i64 s = 0;
      for (int k = 0; k < JOLS_INTERVAL; k++) s += (i64)xs[i][k] * ys[k];
      f[0].b[i] += s, f[1].b[i] += s;
    }
  }
#endif
};

// a prediction in 1/8 steps of q from a Q16 one in dequantized units
// (rounded half away from zero), clamped to +-10^6
static INLINE i32 j_ls8(i64 s, i32 q) {
  i64 num = s * 8, den = (i64)q << 16;
  i64 r = num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
  return (i32)q_clamp<i64>(r, -1000000, 1000000);
}
