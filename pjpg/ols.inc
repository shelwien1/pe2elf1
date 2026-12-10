// ols.inc -- online least squares in fixed point (PLAN.md 7.10): the fits
// of komla-jpeg -3 (interior coefficients, edge coefficients, DC), with
// 64-bit integer sums and a Gauss-Seidel solve.
//
//   A[i][j], b[i]   sums of x[i] x[j] and x[i] y, i64; forgetting applied
//                   once per solve, A -= A >> 7 ((1 - 1/4096)^32)
//   w[i]            weights, Q16, |w| <= 2^20; start w[0] = w[1] = 1/2
//
// Inputs and targets are saturated to +-32767, so |A|, |b| < 2^42. An
// update adds the products of the nonzero inputs only (most inputs, being
// coefficients, are zero). Every 32 updates: s = max(0, bits(max A[i][i])
// - 30), a = A >> s, the ridge max(64 >> s, 1) on a's diagonal, beta =
// b >> s, and NS sweeps of r = (beta[i] << 16) - sum a[i][j] w[j],
// w[i] += r / a[i][i], from the weights the last solve left.
//
// With -DPJ_REF_FLOAT the fits are komla-jpeg's (doubles, Cholesky): a
// test build, to measure what the fixed point costs. (Included by
// pjpg.inc, inside namespace pj.)

enum { JOLS_INTERVAL = 32, JOLS_RIDGE = 64, JOLS_NS = 2, JOLS_WMAX = 1 << 20 };

#ifndef PJ_REF_FLOAT
struct jols {
  int n, cnt;
  i32 w[JF_MAX];
  i32 x[JF_MAX];  // the inputs of the last prediction
  i64 b[JF_MAX];
  i64 A[JF_MAX * (JF_MAX + 1) / 2];  // the lower triangle, row by row
  void Init(int nn) {
    n = nn, cnt = 0;
    memset(w, 0, sizeof w), memset(x, 0, sizeof x), memset(b, 0, sizeof b), memset(A, 0, sizeof A);
    if (n > 0) w[0] = 1 << 15;
    if (n > 1) w[1] = 1 << 15;
  }
  // the prediction from the inputs in, Q16 (kept for update())
  INLINE i64 predict(const i32* in) {
    i64 s = 0;
    for (int i = 0; i < n; i++) x[i] = in[i], s += (i64)w[i] * in[i];
    return s;
  }
  // the target y of the inputs last predicted from
  void update(i32 y) {
    int nz[JF_MAX], k = 0;
    y = q_clamp<i32>(y, -32767, 32767);
    for (int i = 0; i < n; i++)
      if (x[i]) nz[k++] = i;
    for (int p = 0; p < k; p++) {
      int i = nz[p];
      i64 xi = x[i];
      i64* row = A + i * (i + 1) / 2;
      for (int q = 0; q <= p; q++) row[nz[q]] += xi * x[nz[q]];
      b[i] += xi * y;
    }
    if (++cnt >= JOLS_INTERVAL) cnt = 0, solve();
  }
  void solve() {
    int tri = n * (n + 1) / 2;
    for (int i = 0; i < tri; i++) A[i] -= A[i] >> 7;
    for (int i = 0; i < n; i++) b[i] -= b[i] >> 7;
    i64 md = 1;
    for (int i = 0; i < n; i++) md = A[i * (i + 1) / 2 + i] > md ? A[i * (i + 1) / 2 + i] : md;
    int s = 63 - __builtin_clzll((u64)md) + 1 - 30;
    if (s < 0) s = 0;
    static thread_local i32 a[JF_MAX * JF_MAX];
    i64 beta[JF_MAX];
    i32 ridge = (JOLS_RIDGE >> s) > 1 ? JOLS_RIDGE >> s : 1;
    for (int i = 0; i < n; i++) {
      const i64* row = A + i * (i + 1) / 2;
      for (int j = 0; j <= i; j++) a[i * n + j] = a[j * n + i] = (i32)(row[j] >> s);
      a[i * n + i] += ridge;
      beta[i] = q_clamp<i64>(b[i] >> s, -((i64)1 << 46), (i64)1 << 46);
    }
    for (int sw = 0; sw < JOLS_NS; sw++)
      for (int i = 0; i < n; i++) {
        const i32* ai = a + i * n;
        i64 r = beta[i] << 16;
        for (int j = 0; j < n; j++) r -= (i64)ai[j] * w[j];
        w[i] = (i32)q_clamp<i64>(w[i] + r / ai[i], -JOLS_WMAX, JOLS_WMAX);
      }
  }
};
#else
#include <math.h>
struct jols {
  int n;
  u32 cnt;
  double a[JF_MAX * JF_MAX], b[JF_MAX], w[JF_MAX], l[JF_MAX * JF_MAX], x[JF_MAX], z[JF_MAX];
  void Init(int nn) {
    n = nn, cnt = 0;
    for (int i = 0; i < JF_MAX * JF_MAX; i++) a[i] = l[i] = 0;
    for (int i = 0; i < JF_MAX; i++) b[i] = w[i] = x[i] = z[i] = 0;
    if (n > 0) w[0] = 0.5;
    if (n > 1) w[1] = 0.5;
  }
  INLINE i64 predict(const i32* in) {
    double s = 0;
    for (int i = 0; i < n; i++) x[i] = in[i], s += w[i] * x[i];
    if (!(s == s) || s > 1e15 || s < -1e15) return 0;
    return (i64)llround(s * 65536.0);
  }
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
        if (i == j) s += JOLS_RIDGE;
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

// a prediction in 1/8 steps of q from a Q16 one in dequantized units
// (rounded half away from zero), clamped to +-10^6
static INLINE i32 j_ls8(i64 s, i32 q) {
  i64 num = s * 8, den = (i64)q << 16;
  i64 r = num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
  return (i32)q_clamp<i64>(r, -1000000, 1000000);
}
