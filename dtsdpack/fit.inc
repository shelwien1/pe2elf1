// fit.inc -- the sums and the solutions of the model's least squares fits (model_smp.inc's NwFitT),
// in floats, the sums' products in 16-bit integers (since format 259; in doubles before)
//
// R, a symmetric matrix of n regressors, n a whole 4 and at most FT_N, is its lower triangle by rows:
// row i's first i + 1 entries from ft_ro(i) on, each row as wide as a whole 4, so that rows 4q to
// 4q + 3 are of one width; its factor L the same. The operations are those of loops.inc's 8 lanes in
// every build, in one order, so that an AVX2 build and a plain one make the same values.

static constexpr int FT_N = 96, FT_T = 64;  // (the most regressors; the most samples to the sums at once)
static constexpr int ft_ro(int i) {
  return (int)(4u * ((unsigned)i / 4u + 1u) * (2u * ((unsigned)i / 4u) + (unsigned)i % 4u));
}
static constexpr int ft_tri(int n) { return 8 * (n / 4) * (n / 4 + 1); }  // (n rows' entries)

// 4 floats in lanes 0 to 3, the others 0; and lanes 0 to 3 alone out
static INLINE LpV ft_ld4(const float* p) {
#ifdef DTSD_AVX2
  return (LpV)_mm256_zextps128_ps256(_mm_loadu_ps(p));
#else
  return LpV{p[0], p[1], p[2], p[3], 0.0f, 0.0f, 0.0f, 0.0f};
#endif
}
static INLINE void ft_st4(float* p, LpV v) {
#ifdef DTSD_AVX2
  _mm_storeu_ps(p, _mm256_castps256_ps128((__m256)v));
#else
  memcpy(p, &v, 4 * sizeof(float));
#endif
}
// the sums of the lanes of a, b, c and d, into t
static INLINE void ft_sum4(LpV a, LpV b, LpV c, LpV d, float* t) {
  const LpV s = lp_hadd(lp_hadd(a, b), lp_hadd(c, d));
  ft_st4(t, s + LP_MIX(s, s, 4, 5, 6, 7, 4, 5, 6, 7));
}

// v's nearest integer, a half to the even, |v| under 2^15
static INLINE S16 ft_s16(float v) {
  v += 12582912.0f;  // (1.5 2^23: the sum's low bits the integer)
  S32 i;
  memcpy(&i, &v, sizeof i);
  return (S16)(i - 0x4b400000);
}
// regressor k, 0 in the samples now taken, whose own sum has decayed to nothing: its sums 0, before
// they are denormal
static void ft_mute(float* R, float* c, int n, int k) {
  if (R[ft_ro(k) + k] == 0.0f || R[ft_ro(k) + k] >= 1e-20f) return;
  for (int i = 0; i < n; i++) (i < k ? R[ft_ro(k) + i] : R[ft_ro(i) + k]) = 0.0f;
  c[k] = 0.0f;
}
// The sums of h h' (R) and of h y (c) take T more samples, h the rows of H, m wide (n to a whole 8;
// the entries from n on 0), and all are then by lk. The products are of integers: each regressor's
// values in these samples, and y's, in units of their own that leave the sum of their squares under
// 2^30, so that no sum of their products, two samples at a time, leaves 32 bits; both R's and c's by
// the same integers, as the fit's error in a direction the regressors hardly take is R's and c's
// difference. (T odd: one more row of H, and of y, zeroed)
static void ft_sums(float* R, float* c, float* H, int n, int m, float* y, int T, float lk) {
  const int P = (T + 1) / 2;
  alignas(64) S16 x[FT_T / 2 * 2 * FT_N];  // (pair p's two samples' k-th regressors at 2 (p m + k))
  alignas(64) S16 yq[FT_T];
  alignas(32) float un[FT_N];
  constexpr float TOP = 32751.0f, NONE = 1e-30f;
  if (T & 1) memset(H + T * m, 0, m * sizeof(float)), y[T] = 0.0f;
  float uy = NONE;
  for (int t = 0; t < T; t++) uy += y[t] * y[t];
  uy = sqrtf(uy);
  const float gy = TOP / uy;
  uy *= 1.0f / TOP;
  for (int t = 0; t < 2 * P; t++) yq[t] = ft_s16(y[t] * gy);
#ifdef DTSD_AVX2
  auto two = [](const S16* p) { return _mm256_castps_si256(_mm256_broadcast_ss((const float*)(const void*)p)); };
  auto mac = [](__m256i s, __m256i a, __m256i b) { return _mm256_add_epi32(s, _mm256_madd_epi16(a, b)); };
  const __m256 none = _mm256_set1_ps(NONE), top = _mm256_set1_ps(TOP), itop = _mm256_set1_ps(1.0f / TOP);
  const __m256 lv = _mm256_set1_ps(lk), uyv = _mm256_set1_ps(uy);
  for (int k = 0; k < m; k += 8) {
    __m256 e = none;
    for (int t = 0; t < T; t++) {
      const __m256 h = _mm256_load_ps(H + t * m + k);
      e = _mm256_add_ps(e, _mm256_mul_ps(h, h));
    }
    for (int z = _mm256_movemask_ps(_mm256_cmp_ps(e, none, _CMP_EQ_OQ)) & (n - k < 8 ? 15 : 255); z; z &= z - 1)
      ft_mute(R, c, n, k + __builtin_ctz(z));
    e = _mm256_sqrt_ps(e);
    const __m256 g = _mm256_div_ps(top, e), u = _mm256_mul_ps(e, itop);
    __m256i s = _mm256_setzero_si256();
    for (int p = 0; p < P; p++) {
      const __m256i a = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_load_ps(H + 2 * p * m + k), g));
      const __m256i b = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_load_ps(H + (2 * p + 1) * m + k), g));
      const __m256i v = _mm256_blend_epi16(a, _mm256_slli_epi32(b, 16), 0xaa);
      _mm256_store_si256((__m256i*)(x + 2 * (p * m + k)), v);
      s = mac(s, v, two(yq + 2 * p));
    }
    _mm256_store_ps(un + k, u);
    const __m256 cv = _mm256_mul_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(s), u), uyv);
    _mm256_storeu_ps(c + k, _mm256_mul_ps(_mm256_add_ps(_mm256_loadu_ps(c + k), cv), lv));
  }
  // (8 entries of a row, or 4: v by the units, its columns' from un's k-th on and the row's, u)
  auto put = [&](float* r, __m256i v, int k, __m256 u) {
    const __m256 a = _mm256_mul_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(v), _mm256_loadu_ps(un + k)), u);
    _mm256_storeu_ps(r, _mm256_mul_ps(_mm256_add_ps(_mm256_loadu_ps(r), a), lv));
  };
  auto put4 = [&](float* r, __m256i v, int k, __m256 u) {
    const __m128 a = _mm_mul_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm256_castsi256_si128(v)), _mm_loadu_ps(un + k)),
                                _mm256_castps256_ps128(u));
    _mm_storeu_ps(r, _mm_mul_ps(_mm_add_ps(_mm_loadu_ps(r), a), _mm256_castps256_ps128(lv)));
  };
  for (int q = 0; q < n; q += 4) {
    const int W = q + 4;
    if (W < n)  // (the next 4 rows on their way meanwhile)
      for (int o = 0; o < 16 * (W + 4); o += 64) _mm_prefetch((const char*)(R + 4 * W) + o, _MM_HINT_T0);
    float *const R1 = R + W, *const R2 = R1 + W, *const R3 = R2 + W;
    const __m256 u0 = _mm256_broadcast_ss(un + q), u1 = _mm256_broadcast_ss(un + q + 1);
    const __m256 u2 = _mm256_broadcast_ss(un + q + 2), u3 = _mm256_broadcast_ss(un + q + 3);
    int k = 0;
    for (; k + 16 <= W; k += 16) {
      __m256i a0 = _mm256_setzero_si256(), a1 = a0, a2 = a0, a3 = a0, b0 = a0, b1 = a0, b2 = a0, b3 = a0;
      const S16 *h = x + 2 * q, *g = x + 2 * k;
      for (int p = 0; p < P; p++, h += 2 * m, g += 2 * m) {
        const __m256i v = _mm256_load_si256((const __m256i*)g), w = _mm256_load_si256((const __m256i*)(g + 16));
        const __m256i h0 = two(h), h1 = two(h + 2), h2 = two(h + 4), h3 = two(h + 6);
        a0 = mac(a0, h0, v), b0 = mac(b0, h0, w), a1 = mac(a1, h1, v), b1 = mac(b1, h1, w);
        a2 = mac(a2, h2, v), b2 = mac(b2, h2, w), a3 = mac(a3, h3, v), b3 = mac(b3, h3, w);
      }
      put(R + k, a0, k, u0), put(R + k + 8, b0, k + 8, u0), put(R1 + k, a1, k, u1), put(R1 + k + 8, b1, k + 8, u1);
      put(R2 + k, a2, k, u2), put(R2 + k + 8, b2, k + 8, u2), put(R3 + k, a3, k, u3), put(R3 + k + 8, b3, k + 8, u3);
    }
    for (; k < W; k += 8) {
      __m256i a0 = _mm256_setzero_si256(), a1 = a0, a2 = a0, a3 = a0;
      const S16 *h = x + 2 * q, *g = x + 2 * k;
      for (int p = 0; p < P; p++, h += 2 * m, g += 2 * m) {
        const __m256i v = _mm256_load_si256((const __m256i*)g);
        a0 = mac(a0, two(h), v), a1 = mac(a1, two(h + 2), v), a2 = mac(a2, two(h + 4), v), a3 = mac(a3, two(h + 6), v);
      }
      if (k + 8 <= W) put(R + k, a0, k, u0), put(R1 + k, a1, k, u1), put(R2 + k, a2, k, u2), put(R3 + k, a3, k, u3);
      else put4(R + k, a0, k, u0), put4(R1 + k, a1, k, u1), put4(R2 + k, a2, k, u2), put4(R3 + k, a3, k, u3);
    }
    R += 4 * W;
  }
#else
  for (int k = 0; k < n; k++) {
    float e = NONE;
    for (int t = 0; t < T; t++) e += H[t * m + k] * H[t * m + k];
    if (e == NONE) ft_mute(R, c, n, k);
    e = sqrtf(e), un[k] = e * (1.0f / TOP);
    const float g = TOP / e;
    S32 s = 0;
    for (int t = 0; t < 2 * P; t++) s += (x[2 * (t / 2 * m + k) + (t & 1)] = ft_s16(H[t * m + k] * g)) * yq[t];
    c[k] = (c[k] + (float)s * un[k] * uy) * lk;
  }
  for (int i = 0; i < n; R += (i | 3) + 1, i++) {
    S32 a[FT_N] = {};
    const S16 *h = x + 2 * i, *g = x;
    for (int p = 0; p < P; p++, h += 2 * m, g += 2 * m)
      for (int k = 0; k <= i; k++) a[k] += h[0] * g[2 * k] + h[1] * g[2 * k + 1];
    for (int k = 0; k <= i; k++) R[k] = (R[k] + (float)a[k] * un[k] * un[i]) * lk;
  }
#endif
}

// L L' = R + D, D's diagonal d and e of R's own, iL the inverses of L's; false where a pivot isn't
// positive. By blocks of 4 columns: the block's own 4 rows entry by entry, the rows below it their 4
// entries in it, 4 rows at a time (U: the 4 columns), then what those take from the entries past the
// block, 2 rows at a time. (e, of 1e-6 or so: more than the floats' rounding of a row, so that the
// pivots of regressors much louder than those d is of stay positive)
static bool ft_chol(const float* R, float d, float e, int n, float* L, float* iL) {
  alignas(32) float U[4][FT_N];
  memcpy(L, R, ft_tri(n) * sizeof(float));
  for (int i = 0; i < n; i++) L[ft_ro(i) + i] += R[ft_ro(i) + i] * e + d;
  for (int j = 0; j < n; j += 4) {
    const int J = j + 4;
    float* const D = L + ft_ro(j) + j;  // (the block's own 4 by 4, its rows J apart)
    for (int c = 0; c < 4; c++) {
      const float p = D[c * J + c];
      if (!(p > 0.0f)) return false;
      const float r = sqrtf(p), ir = 1.0f / r;
      D[c * J + c] = r, iL[j + c] = ir;
      for (int i = c + 1; i < 4; i++) D[i * J + c] *= ir;
      for (int i = c + 1; i < 4; i++)
        for (int k = c + 1; k <= i; k++) D[i * J + k] -= D[i * J + c] * D[k * J + c];
    }
    const LpV i0 = lp_all(iL[j]), i1 = lp_all(iL[j + 1]), i2 = lp_all(iL[j + 2]), i3 = lp_all(iL[j + 3]);
    const LpV l10 = lp_all(D[J]), l20 = lp_all(D[2 * J]), l21 = lp_all(D[2 * J + 1]);
    const LpV l30 = lp_all(D[3 * J]), l31 = lp_all(D[3 * J + 1]), l32 = lp_all(D[3 * J + 2]);
    for (int i = J; i < n; i += 4) {
      const int W = i + 4;
      float* const A = L + ft_ro(i) + j;
      // (its 4 rows of 4 made columns, and back)
      const LpV a = LP_MIX(ft_ld4(A), ft_ld4(A + 2 * W), 0, 1, 2, 3, 8, 9, 10, 11);
      const LpV b = LP_MIX(ft_ld4(A + W), ft_ld4(A + 3 * W), 0, 1, 2, 3, 8, 9, 10, 11);
      LpV u0 = LP_MIX(a, b, 0, 8, 4, 12, 0, 8, 4, 12), u1 = LP_MIX(a, b, 1, 9, 5, 13, 1, 9, 5, 13);
      LpV u2 = LP_MIX(a, b, 2, 10, 6, 14, 2, 10, 6, 14), u3 = LP_MIX(a, b, 3, 11, 7, 15, 3, 11, 7, 15);
      u0 = u0 * i0;
      u1 = (u1 - u0 * l10) * i1;
      u2 = ((u2 - u0 * l20) - u1 * l21) * i2;
      u3 = (((u3 - u0 * l30) - u1 * l31) - u2 * l32) * i3;
      ft_st4(U[0] + i, u0), ft_st4(U[1] + i, u1), ft_st4(U[2] + i, u2), ft_st4(U[3] + i, u3);
      const LpV e = LP_MIX(u0, u1, 0, 8, 1, 9, 2, 10, 3, 11), f = LP_MIX(u2, u3, 0, 8, 1, 9, 2, 10, 3, 11);
      const LpV g = LP_MIX(e, f, 0, 1, 8, 9, 2, 3, 10, 11), h = LP_MIX(e, f, 4, 5, 12, 13, 6, 7, 14, 15);
      ft_st4(A, g), ft_st4(A + W, LP_MIX(g, g, 4, 5, 6, 7, 4, 5, 6, 7));
      ft_st4(A + 2 * W, h), ft_st4(A + 3 * W, LP_MIX(h, h, 4, 5, 6, 7, 4, 5, 6, 7));
    }
    for (int i = J; i < n; i += 2) {
      const int W = (i | 3) + 1;
      float *const A = L + ft_ro(i), *const B = A + W;
      const LpV a0 = lp_all(U[0][i]), a1 = lp_all(U[1][i]), a2 = lp_all(U[2][i]), a3 = lp_all(U[3][i]);
      const LpV b0 = lp_all(U[0][i + 1]), b1 = lp_all(U[1][i + 1]), b2 = lp_all(U[2][i + 1]), b3 = lp_all(U[3][i + 1]);
      int k = J;
      for (; k + 8 <= W; k += 8) {
        const LpV u0 = lp_ld(U[0] + k), u1 = lp_ld(U[1] + k), u2 = lp_ld(U[2] + k), u3 = lp_ld(U[3] + k);
        lp_st(A + k, (((lp_ld(A + k) - a0 * u0) - a1 * u1) - a2 * u2) - a3 * u3);
        lp_st(B + k, (((lp_ld(B + k) - b0 * u0) - b1 * u1) - b2 * u2) - b3 * u3);
      }
      if (k < W) {
        const LpV u0 = ft_ld4(U[0] + k), u1 = ft_ld4(U[1] + k), u2 = ft_ld4(U[2] + k), u3 = ft_ld4(U[3] + k);
        ft_st4(A + k, (((ft_ld4(A + k) - a0 * u0) - a1 * u1) - a2 * u2) - a3 * u3);
        ft_st4(B + k, (((ft_ld4(B + k) - b0 * u0) - b1 * u1) - b2 * u2) - b3 * u3);
      }
    }
  }
  return true;
}

// L y = z, y in z's place, by L's rows, 4 at a time
static void ft_down(const float* L, const float* iL, int n, float* z) {
  for (int q = 0; q < n; L += 4 * (q + 4), q += 4) {
    const int W = q + 4;
    LpV s0 = {}, s1 = {}, s2 = {}, s3 = {};
    int k = 0;
    for (; k + 8 <= q; k += 8) {
      const LpV v = lp_ld(z + k);
      s0 += lp_ld(L + k) * v, s1 += lp_ld(L + W + k) * v, s2 += lp_ld(L + 2 * W + k) * v,
          s3 += lp_ld(L + 3 * W + k) * v;
    }
    if (k < q) {
      const LpV v = ft_ld4(z + k);
      s0 += ft_ld4(L + k) * v, s1 += ft_ld4(L + W + k) * v, s2 += ft_ld4(L + 2 * W + k) * v,
          s3 += ft_ld4(L + 3 * W + k) * v;
    }
    float t[4];
    ft_sum4(s0, s1, s2, s3, t);
    for (int m = 0; m < 4; m++) {
      float s = z[q + m] - t[m];
      for (int l = 0; l < m; l++) s -= L[m * W + q + l] * z[q + l];
      z[q + m] = s * iL[q + m];
    }
  }
}
// L' x = z, x in z's place: x's last 4, what they take from the others, and so on
static void ft_up(const float* L, const float* iL, int n, float* z) {
  for (int q = n - 4; q >= 0; q -= 4) {
    const int W = q + 4;
    const float *const A = L + ft_ro(q), *const B = A + W, *const C = B + W, *const D = C + W;
    float* const x = z + q;
    for (int m = 3; m >= 0; m--) {
      x[m] *= iL[q + m];
      for (int l = 0; l < m; l++) x[l] -= A[m * W + q + l] * x[m];
    }
    const LpV x0 = lp_all(x[0]), x1 = lp_all(x[1]), x2 = lp_all(x[2]), x3 = lp_all(x[3]);
    int k = 0;
    for (; k + 8 <= q; k += 8)
      lp_st(z + k, (((lp_ld(z + k) - lp_ld(D + k) * x3) - lp_ld(C + k) * x2) - lp_ld(B + k) * x1) - lp_ld(A + k) * x0);
    if (k < q)
      ft_st4(z + k,
             (((ft_ld4(z + k) - ft_ld4(D + k) * x3) - ft_ld4(C + k) * x2) - ft_ld4(B + k) * x1) - ft_ld4(A + k) * x0);
  }
}

// y = (R + D) x, D as ft_chol()'s
static void ft_mul(const float* R, float d, float e, int n, const float* x, float* y) {
  for (int i = 0; i < n; i++) y[i] = x[i] * d;
  e += 1.0f;
  for (int q = 0; q < n; R += 4 * (q + 4), q += 4) {
    const int W = q + 4;
    const LpV x0 = lp_all(x[q]), x1 = lp_all(x[q + 1]), x2 = lp_all(x[q + 2]), x3 = lp_all(x[q + 3]);
    LpV s0 = {}, s1 = {}, s2 = {}, s3 = {};
    int k = 0;
    for (; k + 8 <= q; k += 8) {
      const LpV v = lp_ld(x + k), r0 = lp_ld(R + k), r1 = lp_ld(R + W + k), r2 = lp_ld(R + 2 * W + k),
                r3 = lp_ld(R + 3 * W + k);
      s0 += r0 * v, s1 += r1 * v, s2 += r2 * v, s3 += r3 * v;
      lp_st(y + k, (((lp_ld(y + k) + r0 * x0) + r1 * x1) + r2 * x2) + r3 * x3);
    }
    if (k < q) {
      const LpV v = ft_ld4(x + k), r0 = ft_ld4(R + k), r1 = ft_ld4(R + W + k), r2 = ft_ld4(R + 2 * W + k),
                r3 = ft_ld4(R + 3 * W + k);
      s0 += r0 * v, s1 += r1 * v, s2 += r2 * v, s3 += r3 * v;
      ft_st4(y + k, (((ft_ld4(y + k) + r0 * x0) + r1 * x1) + r2 * x2) + r3 * x3);
    }
    float t[4];
    ft_sum4(s0, s1, s2, s3, t);
    for (int m = 0; m < 4; m++) {
      const float* const Rm = R + m * W + q;
      float s = t[m];
      for (int l = 0; l < m; l++) s += Rm[l] * x[q + l], y[q + l] += Rm[l] * x[q + m];
      y[q + m] += s + Rm[m] * e * x[q + m];
    }
  }
}
// the sum of a's and b's products
static float ft_dot(const float* a, const float* b, int n) {
  LpV s = {};
  int k = 0;
  for (; k + 8 <= n; k += 8) s += lp_ld(a + k) * lp_ld(b + k);
  if (k < n) s += ft_ld4(a + k) * ft_ld4(b + k);
  return lp_sum(s);
}
// y = L x
static void ft_low(const float* L, int n, const float* x, float* y) {
  for (int i = 0; i < n; L += (i | 3) + 1, i++) {
    const int q = i & ~3;
    float s = ft_dot(L, x, q);
    for (int k = q; k <= i; k++) s += L[k] * x[k];
    y[i] = s;
  }
}
// u, 24 of them, less R's rows' past them, their first 24 entries, by w
static void ft_less24(const float* R, int n, const float* w, float* u) {
  LpV a = lp_ld(u), b = lp_ld(u + 8), c = lp_ld(u + 16);
  R += ft_ro(24);
  for (int i = 24; i < n; R += (i | 3) + 1, i++) {
    const LpV v = lp_all(w[i]);
    a -= lp_ld(R) * v, b -= lp_ld(R + 8) * v, c -= lp_ld(R + 16) * v;
  }
  lp_st(u, a), lp_st(u + 8, b), lp_st(u + 16, c);
}
