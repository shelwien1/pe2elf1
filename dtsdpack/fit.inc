// fit.inc -- the sums and the solutions of the model's least squares fits (model_smp.inc's NwFitT),
// in floats, the sums' products in 16-bit integers (since format 259; in doubles before)
//
// R, a symmetric matrix of n regressors, n a whole 4 and at most FT_N, is its lower triangle by rows: row i's first i +
// 1 entries from ft_ro(i) on, each row as wide as a whole 8 (since format 263; a whole 4 before), so that rows 8q to 8q
// + 7 are of one width; its factor L the same. What a row holds past its diagonal is nobody's. The operations are those
// of loops.inc's 8 lanes in every build, in one order, so that an AVX2 build and a plain one make the same values.

static constexpr int FT_N = 128, FT_T = 64;  // (the most regressors; the most samples to the sums at once)
static constexpr int ft_ro(int i) {
  return (int)(8u * ((unsigned)i / 8u + 1u) * (4u * ((unsigned)i / 8u) + (unsigned)i % 8u));
}
static constexpr int ft_tri(int n) { return ft_ro(n); }  // (n rows' entries)
static constexpr int ft_n8(int n) { return (n + 7) & ~7; }  // (n to a whole 8: how long the vectors are)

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
// regressor k, 0 in the samples just taken, whose own sum has decayed to nothing: its sums 0, before
// they are denormal
static void ft_mute(float* R, float* c, int n, int k) {
  if (R[ft_ro(k) + k] == 0.0f || R[ft_ro(k) + k] >= 1e-20f) return;
  for (int i = 0; i <= (k | 7); i++) R[ft_ro(k) + i] = 0.0f;
  for (int i = k & ~7; i < n; i++) R[ft_ro(i) + k] = 0.0f;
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
  float* const R0 = R;
  for (int t = 0; t < 2 * P; t++) yq[t] = ft_s16(y[t] * gy);
#ifdef DTSD_AVX2
  auto two = [](const S16* p) { return _mm256_castps_si256(_mm256_broadcast_ss((const float*)(const void*)p)); };
  auto mac = [](__m256i s, __m256i a, __m256i b) { return _mm256_add_epi32(s, _mm256_madd_epi16(a, b)); };
  const __m256 none = _mm256_set1_ps(NONE), top = _mm256_set1_ps(TOP), itop = _mm256_set1_ps(1.0f / TOP);
  const __m256 lv = _mm256_set1_ps(lk), uyv = _mm256_set1_ps(uy);
  U8 mu[FT_N / 8];  // (which regressors are 0 in all the samples)
  for (int k = 0; k < m; k += 8) {
    __m256 e = none;
    for (int t = 0; t < T; t++) {
      const __m256 h = _mm256_load_ps(H + t * m + k);
      e = _mm256_add_ps(e, _mm256_mul_ps(h, h));
    }
    mu[k / 8] = (U8)(_mm256_movemask_ps(_mm256_cmp_ps(e, none, _CMP_EQ_OQ)) & (n - k < 8 ? 15 : 255));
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
  // (8 entries of a row: v by the units, its columns' from un's k-th on and the row's, u)
  auto put = [&](float* r, __m256i v, int k, __m256 u) {
    const __m256 a = _mm256_mul_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(v), _mm256_loadu_ps(un + k)), u);
    _mm256_storeu_ps(r, _mm256_mul_ps(_mm256_add_ps(_mm256_loadu_ps(r), a), lv));
  };
  for (int q = 0; q < n; q += 4) {
    const int W = (q | 7) + 1;
    if (q + 4 < n)  // (the next 4 rows on their way meanwhile)
      for (int o = 0; o < 16 * (W + 4); o += 64) _mm_prefetch((const char*)(R + 4 * W) + o, _MM_HINT_T0);
    float *const R1 = R + W, *const R2 = R1 + W, *const R3 = R2 + W;
    const __m256 u0 = _mm256_broadcast_ss(un + q), u1 = _mm256_broadcast_ss(un + q + 1);
    const __m256 u2 = _mm256_broadcast_ss(un + q + 2), u3 = _mm256_broadcast_ss(un + q + 3);
    int k = 0;
    for (; k + 16 <= W; k += 16) {
      __m256i a0 = _mm256_setzero_si256(), a1 = a0, a2 = a0, a3 = a0, b0 = a0, b1 = a0, b2 = a0, b3 = a0;
      __asm__(""
              : "+x"(a0), "+x"(a1), "+x"(a2), "+x"(a3), "+x"(b0), "+x"(b1), "+x"(b2),
                "+x"(b3));  // (no two of them one 0, or GCC copies each at every pair)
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
      put(R + k, a0, k, u0), put(R1 + k, a1, k, u1), put(R2 + k, a2, k, u2), put(R3 + k, a3, k, u3);
    }
    R += 4 * W;
  }
  for (int k = 0; k < m; k += 8)
    for (int z = mu[k / 8]; z; z &= z - 1) ft_mute(R0, c, n, k + __builtin_ctz(z));
#else
  bool mu[FT_N];
  for (int k = 0; k < n; k++) {
    float e = NONE;
    for (int t = 0; t < T; t++) e += H[t * m + k] * H[t * m + k];
    mu[k] = e == NONE;
    e = sqrtf(e), un[k] = e * (1.0f / TOP);
    const float g = TOP / e;
    S32 s = 0;
    for (int t = 0; t < 2 * P; t++) s += (x[2 * (t / 2 * m + k) + (t & 1)] = ft_s16(H[t * m + k] * g)) * yq[t];
    c[k] = (c[k] + (float)s * un[k] * uy) * lk;
  }
  for (int i = 0; i < n; R += (i | 7) + 1, i++) {
    S32 a[FT_N] = {};
    const S16 *h = x + 2 * i, *g = x;
    for (int p = 0; p < P; p++, h += 2 * m, g += 2 * m)
      for (int k = 0; k <= i; k++) a[k] += h[0] * g[2 * k] + h[1] * g[2 * k + 1];
    for (int k = 0; k <= i; k++) R[k] = (R[k] + (float)a[k] * un[k] * un[i]) * lk;
  }
  for (int k = 0; k < n; k++)
    if (mu[k]) ft_mute(R0, c, n, k);
#endif
}

// R and c, of n regressors, times g
static void ft_scale(float* R, float* c, int n, float g) {
  for (int i = 0; i < ft_tri(n); i += 8) lp_st(R + i, lp_ld(R + i) * g);
  for (int i = 0; i < n; i += 4) ft_st4(c + i, ft_ld4(c + i) * g);
}

// 8 right sides' first 8 (u[c]: the c-th of each): u = L^-1 u, l[c][k] L's entry of row c and column k, l[c][c] its
// inverse, the same in all lanes; the first 4 alone where M is 4
template <int M> static INLINE void ft_solve(LpV* u, const LpV (*l)[8]) {
  u[0] = u[0] * l[0][0];
  u[1] = (u[1] - u[0] * l[1][0]) * l[1][1];
  u[2] = ((u[2] - u[0] * l[2][0]) - u[1] * l[2][1]) * l[2][2];
  u[3] = (((u[3] - u[0] * l[3][0]) - u[1] * l[3][1]) - u[2] * l[3][2]) * l[3][3];
  if (M == 4) return;
  u[4] = ((((u[4] - u[0] * l[4][0]) - u[1] * l[4][1]) - u[2] * l[4][2]) - u[3] * l[4][3]) * l[4][4];
  u[5] = ((((u[5] - u[0] * l[5][0]) - u[1] * l[5][1]) - u[2] * l[5][2]) - u[3] * l[5][3]) - u[4] * l[5][4];
  u[5] = u[5] * l[5][5];
  u[6] = ((((u[6] - u[0] * l[6][0]) - u[1] * l[6][1]) - u[2] * l[6][2]) - u[3] * l[6][3]) - u[4] * l[6][4];
  u[6] = (u[6] - u[5] * l[6][5]) * l[6][6];
  u[7] = ((((u[7] - u[0] * l[7][0]) - u[1] * l[7][1]) - u[2] * l[7][2]) - u[3] * l[7][3]) - u[4] * l[7][4];
  u[7] = ((u[7] - u[5] * l[7][5]) - u[6] * l[7][6]) * l[7][7];
}
// the factor of a block of M by M, u its columns (their lanes from the diagonal on): to l, as ft_solve() has it, and
// its columns to u, 0 above the diagonal; false where a pivot isn't positive
template <int M> static INLINE bool ft_block(LpV* u, LpV (*l)[8]) {
  static const LpI K = {0, 1, 2, 3, 4, 5, 6, 7};
  auto col = [&](int c, LpV v) {
    float t[8];
    const float p = v[c];
    if (!(p > 0.0f)) return false;
    l[c][c] = lp_all(1.0f / sqrtf(p));
    u[c] = (LpV)((LpI)(v * l[c][c]) & (LpI)(K >= c));
    lp_st(t, u[c]);
    for (int i = c + 1; i < M; i++) l[i][c] = lp_all(t[i]);
    return true;
  };
  if (!col(0, u[0]) || !col(1, u[1] - u[0] * l[1][0]) || !col(2, (u[2] - u[0] * l[2][0]) - u[1] * l[2][1]) ||
      !col(3, ((u[3] - u[0] * l[3][0]) - u[1] * l[3][1]) - u[2] * l[3][2]))
    return false;
  if (M == 4) return true;
  LpV v = (((u[4] - u[0] * l[4][0]) - u[1] * l[4][1]) - u[2] * l[4][2]) - u[3] * l[4][3];
  if (!col(4, v)) return false;
  v = (((u[5] - u[0] * l[5][0]) - u[1] * l[5][1]) - u[2] * l[5][2]) - u[3] * l[5][3];
  if (!col(5, v - u[4] * l[5][4])) return false;
  v = (((u[6] - u[0] * l[6][0]) - u[1] * l[6][1]) - u[2] * l[6][2]) - u[3] * l[6][3];
  if (!col(6, (v - u[4] * l[6][4]) - u[5] * l[6][5])) return false;
  v = (((u[7] - u[0] * l[7][0]) - u[1] * l[7][1]) - u[2] * l[7][2]) - u[3] * l[7][3];
  return col(7, ((v - u[4] * l[7][4]) - u[5] * l[7][5]) - u[6] * l[7][6]);
}
// a block of M by M at D, its rows J apart: its factor in its place, the factor's inverse to I, by rows of 8 (0 above
// the diagonals of both, and in the rows past M)
template <int M> static INLINE bool ft_diag(float* D, int J, float* I, LpV (*l)[8]) {
  LpV u[8];
  for (int r = 0; r < 8; r++) u[r] = r < M ? lp_ld(D + r * J) : lp_all(0.0f);
  lp_turn(u);
  if (!ft_block<M>(u, l)) return false;
  for (int r = M; r < 8; r++) u[r] = lp_all(0.0f);
  lp_turn(u);
  for (int r = 0; r < M; r++) lp_st(D + r * J, u[r]);
  static const LpI K = {0, 1, 2, 3, 4, 5, 6, 7};
  for (int r = 0; r < 8; r++) u[r] = (LpV)((LpI)lp_all(r < M ? 1.0f : 0.0f) & (LpI)(K == r));
  ft_solve<M>(u, l);
  for (int r = 0; r < 8; r++) lp_st(I + 8 * r, u[r]);
  return true;
}
// L L' = R + D, D's diagonal d and e of R's own; false where a pivot isn't positive. By blocks of 8 columns: the
// block's own 8 rows (ft_diag(), the factor's inverse to iL's next 8 by 8); the rows below it their 8 entries in it, 8
// rows at a time (U: the 8 columns); then what those take from the entries past the block, a row at a time. The last
// block and the last rows may be 4.
static bool ft_chol(const float* R, float d, float e, int n, float* L, float* iL) {
  alignas(32) float U[8][FT_N];
  for (int i = 0; i < ft_tri(n); i += 8) lp_st(L + i, lp_ld(R + i));
  float* D = L;  // (the block's own)
  for (int i = 0; i < n; D += 8 * (i + 8) + 8, i += 8)
    for (int r = 0; r < (n - i < 8 ? 4 : 8); r++) D[r * (i + 8) + r] += D[r * (i + 8) + r] * e + d;
  D = L;
  for (int j = 0; j < n; j += 8) {
    const int J = j + 8;
    LpV l[8][8];
    if (n - j < 8) return ft_diag<4>(D, J, iL + 8 * j, l);
    if (!ft_diag<8>(D, J, iL + 8 * j, l)) return false;
    float* A = D + 8 * J;  // (the rows below, from the block's columns on)
    for (int i = J; i < n; i += 8) {
      const int W = i + 8;
      LpV u[8];
      if (n - i >= 8)
        for (int r = 0; r < 8; r++) u[r] = lp_ld(A + r * W);
      else
        for (int r = 0; r < 8; r++) u[r] = r < 4 ? lp_ld(A + r * W) : lp_all(0.0f);
      lp_turn(u);
      ft_solve<8>(u, l);
      for (int c = 0; c < 8; c++) lp_st(U[c] + i, u[c]);
      lp_turn(u);
      for (int r = 0; r < 4; r++) lp_st(A + r * W, u[r]);
      if (n - i >= 8)
        for (int r = 4; r < 8; r++) lp_st(A + r * W, u[r]);
      A += 8 * W;
    }
    A = D + 8 * J + 8;  // (and from the next block's on)
    for (int i = J; i < n; i++) {
      const float* const u = &U[0][i];
      const LpV a0 = lp_all(u[0]), a1 = lp_all(u[FT_N]), a2 = lp_all(u[2 * FT_N]), a3 = lp_all(u[3 * FT_N]);
      const LpV a4 = lp_all(u[4 * FT_N]), a5 = lp_all(u[5 * FT_N]), a6 = lp_all(u[6 * FT_N]), a7 = lp_all(u[7 * FT_N]);
      const long m = (i | 7) + 1 - J;
      const float* const V = U[0] + J;
      long k = 0;
      do {
        LpV v = lp_ld(A + k);
        v -= a0 * lp_ld(V + k), v -= a1 * lp_ld(V + FT_N + k), v -= a2 * lp_ld(V + 2 * FT_N + k);
        v -= a3 * lp_ld(V + 3 * FT_N + k), v -= a4 * lp_ld(V + 4 * FT_N + k), v -= a5 * lp_ld(V + 5 * FT_N + k);
        v -= a6 * lp_ld(V + 6 * FT_N + k), v -= a7 * lp_ld(V + 7 * FT_N + k);
        lp_st(A + k, v);
      } while ((k += 8) < m);
      A += J + m;
    }
    D += 8 * J + 8;
  }
  return true;
}

// L y = z, y in z's place (z to a whole 8, 0 from n on), by L's rows, 8 at a time
static void ft_down(const float* L, const float* iL, int n, float* z) {
  for (int q = 0; q < n; L += 8 * (q + 8), iL += 64, q += 8) {
    const int W = q + 8;
    LpV s[8] = {};
    if (n - q >= 8) {
      LpV s0 = {}, s1 = {}, s2 = {}, s3 = {}, s4 = {}, s5 = {}, s6 = {}, s7 = {};
      for (int k = 0; k < q; k += 8) {
        const LpV v = lp_ld(z + k);
        s0 += lp_ld(L + k) * v, s1 += lp_ld(L + W + k) * v, s2 += lp_ld(L + 2 * W + k) * v;
        s3 += lp_ld(L + 3 * W + k) * v, s4 += lp_ld(L + 4 * W + k) * v, s5 += lp_ld(L + 5 * W + k) * v;
        s6 += lp_ld(L + 6 * W + k) * v, s7 += lp_ld(L + 7 * W + k) * v;
      }
      s[0] = s0, s[1] = s1, s[2] = s2, s[3] = s3, s[4] = s4, s[5] = s5, s[6] = s6, s[7] = s7;
    } else {
      for (int k = 0; k < q; k += 8) {
        const LpV v = lp_ld(z + k);
        for (int r = 0; r < 4; r++) s[r] += lp_ld(L + r * W + k) * v;
      }
    }
    const LpV t = lp_ld(z + q) - lp_sums(s);
    for (int r = 0; r < 8; r++) s[r] = lp_ld(iL + 8 * r) * t;
    lp_st(z + q, lp_sums(s));
  }
}
// L' x = z, x in z's place: x's last 8, what they take from the others, and so on
static void ft_up(const float* L, const float* iL, int n, float* z) {
  for (int q = (n - 1) & ~7; q >= 0; q -= 8) {
    const int W = q + 8;
    const float *const A = L + ft_ro(q), *const I = iL + 8 * q;
    LpV x = lp_ld(I) * lp_all(z[q]);
    x += lp_ld(I + 8) * lp_all(z[q + 1]), x += lp_ld(I + 16) * lp_all(z[q + 2]), x += lp_ld(I + 24) * lp_all(z[q + 3]);
    if (n - q >= 8) {
      x += lp_ld(I + 32) * lp_all(z[q + 4]), x += lp_ld(I + 40) * lp_all(z[q + 5]);
      x += lp_ld(I + 48) * lp_all(z[q + 6]), x += lp_ld(I + 56) * lp_all(z[q + 7]);
      lp_st(z + q, x);
      const LpV x0 = lp_all(z[q]), x1 = lp_all(z[q + 1]), x2 = lp_all(z[q + 2]), x3 = lp_all(z[q + 3]);
      const LpV x4 = lp_all(z[q + 4]), x5 = lp_all(z[q + 5]), x6 = lp_all(z[q + 6]), x7 = lp_all(z[q + 7]);
      for (int k = 0; k < q; k += 8) {
        LpV v = lp_ld(z + k);
        v -= lp_ld(A + 7 * W + k) * x7, v -= lp_ld(A + 6 * W + k) * x6, v -= lp_ld(A + 5 * W + k) * x5;
        v -= lp_ld(A + 4 * W + k) * x4, v -= lp_ld(A + 3 * W + k) * x3, v -= lp_ld(A + 2 * W + k) * x2;
        v -= lp_ld(A + W + k) * x1, v -= lp_ld(A + k) * x0;
        lp_st(z + k, v);
      }
    } else {
      lp_st(z + q, x);
      const LpV x0 = lp_all(z[q]), x1 = lp_all(z[q + 1]), x2 = lp_all(z[q + 2]), x3 = lp_all(z[q + 3]);
      for (int k = 0; k < q; k += 8) {
        LpV v = lp_ld(z + k);
        v -= lp_ld(A + 3 * W + k) * x3, v -= lp_ld(A + 2 * W + k) * x2, v -= lp_ld(A + W + k) * x1,
            v -= lp_ld(A + k) * x0;
        lp_st(z + k, v);
      }
    }
  }
}

// y = (R + D) x, D as ft_chol()'s
static void ft_mul(const float* R, float d, float e, int n, const float* x, float* y) {
  for (int i = 0; i < n; i++) y[i] = x[i] * d;
  e += 1.0f;
  for (int q = 0, W = 8; q < n; R += 4 * W, q += 4, W = (q | 7) + 1) {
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
// y = L x, 8 rows at a time (x and y to a whole 8, x 0 from n on)
static void ft_low(const float* L, int n, const float* x, float* y) {
  for (int q = 0; q < n; q += 8) {
    LpV s[8] = {};
    for (int r = 0; r < (n - q < 8 ? 4 : 8); r++, L += q + 8)
      for (int k = 0; k <= q; k += 8) s[r] += lp_ld(L + k) * lp_ld(x + k);
    lp_st(y + q, lp_sums(s));
  }
}
// y = L' x (as those)
static void ft_lowt(const float* L, int n, const float* x, float* y) {
  for (int k = 0; k < n; k += 8) lp_st(y + k, lp_all(0.0f));
  for (int q = 0; q < n; q += 4) {
    const int W = (q | 7) + 1;
    const LpV x0 = lp_all(x[q]), x1 = lp_all(x[q + 1]), x2 = lp_all(x[q + 2]), x3 = lp_all(x[q + 3]);
    for (int k = 0; k < W; k += 8)
      lp_st(y + k, (((lp_ld(y + k) + lp_ld(L + k) * x0) + lp_ld(L + W + k) * x1) + lp_ld(L + 2 * W + k) * x2) +
                       lp_ld(L + 3 * W + k) * x3);
    L += 4 * W;
  }
}
// u, 24 of them, less R's rows' past them, their first 24 entries, by w
static void ft_less24(const float* R, int n, const float* w, float* u) {
  LpV a = lp_ld(u), b = lp_ld(u + 8), c = lp_ld(u + 16);
  R += ft_ro(24);
  for (int i = 24; i < n; R += (i | 7) + 1, i++) {
    const LpV v = lp_all(w[i]);
    a -= lp_ld(R) * v, b -= lp_ld(R + 8) * v, c -= lp_ld(R + 16) * v;
  }
  lp_st(u, a), lp_st(u + 8, b), lp_st(u + 16, c);
}
