// loops.inc -- the samples' loop predictor (since format 258): music made of repeated samples
// repeats its samples' prediction errors too, seconds apart. The model (model_smp.inc) tells each
// unbound sample's error, in the scale of its logistic; here a channel's errors, 32 subbands by 8
// slots, are made audio (the filter bank's transpose), its past kept for LN samples, and searched
// for the places what it does now has been before: the lags. The audio at each of a channel's lags,
// into itself or another channel, is taken into subbands again, and there two least squares fits of
// the errors on those, one of the last few groups and one of the last few dozen, say what of the
// next errors the lags know: a correction of the model's value, and a factor of its scale.

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wpsabi"  // (vectors by value, between functions of this file alone)
#endif

// 8 floats or integers, in AVX2's registers or two of SSE2's: the same operations in either build
typedef float LpV __attribute__((vector_size(32)));
typedef S32 LpI __attribute__((vector_size(32)));
// (8 floats in memory, wherever they lie: a memcpy() of each may be a call, by its size's check)
typedef float LpVu __attribute__((vector_size(32), aligned(4), may_alias));
typedef S32 LpIu __attribute__((vector_size(32), aligned(4), may_alias));
constexpr int LP_W = 8;
#ifdef __clang__
#define LP_MIX(a, b, ...) __builtin_shufflevector(a, b, __VA_ARGS__)
#else
#define LP_MIX(a, b, ...) __builtin_shuffle(a, b, LpI{__VA_ARGS__})
#endif
static INLINE LpV lp_ld(const float* p) { return *(const LpVu*)p; }
static INLINE void lp_st(float* p, LpV v) { *(LpVu*)p = v; }
static INLINE LpV lp_all(float a) { return LpV{a, a, a, a, a, a, a, a}; }
static INLINE LpV lp_min(LpV a, LpV b) { return a < b ? a : b; }
static INLINE LpV lp_max(LpV a, LpV b) { return a > b ? a : b; }
static INLINE LpV lp_abs(LpV a) { return (LpV)((LpI)a & 0x7fffffff); }
static INLINE LpV lp_rev(LpV a) { return LP_MIX(a, a, 7, 6, 5, 4, 3, 2, 1, 0); }
// a's lanes' sum
static INLINE float lp_sum(LpV a) {
  const LpV b = a + LP_MIX(a, a, 4, 5, 6, 7, 4, 5, 6, 7), c = b + LP_MIX(b, b, 2, 3, 2, 3, 2, 3, 2, 3);
  return c[0] + c[1];
}
static INLINE float lp_top(LpV a) {  // (their greatest)
  const LpV b = lp_max(a, LP_MIX(a, a, 4, 5, 6, 7, 4, 5, 6, 7)), c = lp_max(b, LP_MIX(b, b, 2, 3, 2, 3, 2, 3, 2, 3));
  return c[0] > c[1] ? c[0] : c[1];
}
static INLINE LpV lp_hadd(LpV a, LpV b) {
  return LP_MIX(a, b, 0, 2, 8, 10, 4, 6, 12, 14) + LP_MIX(a, b, 1, 3, 9, 11, 5, 7, 13, 15);
}
// the sums of the lanes of each of r's 8
static INLINE LpV lp_sums(const LpV* r) {
  const LpV a = lp_hadd(lp_hadd(r[0], r[1]), lp_hadd(r[2], r[3])),
            b = lp_hadd(lp_hadd(r[4], r[5]), lp_hadd(r[6], r[7]));
  return LP_MIX(a, b, 0, 1, 2, 3, 8, 9, 10, 11) + LP_MIX(a, b, 4, 5, 6, 7, 12, 13, 14, 15);
}
// their logs (within 2e-5)
static INLINE LpV lp_ln(LpV x) {
  const LpI i = (LpI)x;
  const LpV f = (LpV)((i & 0x7fffff) | 0x3f800000) - 1.0f, e = __builtin_convertvector((i >> 23) - 127, LpV);
  const LpV q = 0.30625729f + f * (-0.18474887f + f * (0.10190565f - 0.03066742f * f));
  return (e + f) * 0.693147181f + f * (1.0f - f) * q;
}
static INLINE LpV lp_sqrt(LpV x) {
#ifdef DTSD_AVX2
  return (LpV)_mm256_sqrt_ps((__m256)x);
#else
  for (int k = 0; k < 8; k++) x[k] = sqrtf(x[k]);
  return x;
#endif
}
// r's 8 rows made its columns
static INLINE void lp_turn(LpV* r) {
  const LpV a0 = LP_MIX(r[0], r[1], 0, 8, 1, 9, 4, 12, 5, 13), a1 = LP_MIX(r[0], r[1], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV a2 = LP_MIX(r[2], r[3], 0, 8, 1, 9, 4, 12, 5, 13), a3 = LP_MIX(r[2], r[3], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV a4 = LP_MIX(r[4], r[5], 0, 8, 1, 9, 4, 12, 5, 13), a5 = LP_MIX(r[4], r[5], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV a6 = LP_MIX(r[6], r[7], 0, 8, 1, 9, 4, 12, 5, 13), a7 = LP_MIX(r[6], r[7], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV b0 = LP_MIX(a0, a2, 0, 1, 8, 9, 4, 5, 12, 13), b1 = LP_MIX(a0, a2, 2, 3, 10, 11, 6, 7, 14, 15);
  const LpV b2 = LP_MIX(a1, a3, 0, 1, 8, 9, 4, 5, 12, 13), b3 = LP_MIX(a1, a3, 2, 3, 10, 11, 6, 7, 14, 15);
  const LpV b4 = LP_MIX(a4, a6, 0, 1, 8, 9, 4, 5, 12, 13), b5 = LP_MIX(a4, a6, 2, 3, 10, 11, 6, 7, 14, 15);
  const LpV b6 = LP_MIX(a5, a7, 0, 1, 8, 9, 4, 5, 12, 13), b7 = LP_MIX(a5, a7, 2, 3, 10, 11, 6, 7, 14, 15);
  r[0] = LP_MIX(b0, b4, 0, 1, 2, 3, 8, 9, 10, 11), r[4] = LP_MIX(b0, b4, 4, 5, 6, 7, 12, 13, 14, 15);
  r[1] = LP_MIX(b1, b5, 0, 1, 2, 3, 8, 9, 10, 11), r[5] = LP_MIX(b1, b5, 4, 5, 6, 7, 12, 13, 14, 15);
  r[2] = LP_MIX(b2, b6, 0, 1, 2, 3, 8, 9, 10, 11), r[6] = LP_MIX(b2, b6, 4, 5, 6, 7, 12, 13, 14, 15);
  r[3] = LP_MIX(b3, b7, 0, 1, 2, 3, 8, 9, 10, 11), r[7] = LP_MIX(b3, b7, 4, 5, 6, 7, 12, 13, 14, 15);
}
// a, b, c, d's 4-point transform (complex, r + i i's), e^-, in place
static INLINE void lp_f4(LpV& ar, LpV& ai, LpV& br, LpV& bi, LpV& cr, LpV& ci, LpV& dr, LpV& di) {
  const LpV t0 = ar + cr, u0 = ai + ci, t1 = ar - cr, u1 = ai - ci, t2 = br + dr, u2 = bi + di, t3 = br - dr,
            u3 = bi - di;
  ar = t0 + t2, ai = u0 + u2, cr = t0 - t2, ci = u0 - u2, br = t1 + u3, bi = u1 - t3, dr = t1 - u3, di = u1 + t3;
}
static INLINE void lp_i4(LpV& ar, LpV& ai, LpV& br, LpV& bi, LpV& cr, LpV& ci, LpV& dr, LpV& di) {  // (e^+)
  lp_f4(ai, ar, bi, br, ci, cr, di, dr);
}
// (r + i i) (c - i s), and by its conjugate
static INLINE void lp_mul(LpV& r, LpV& i, LpV c, LpV s) {
  const LpV t = r * c + i * s;
  i = i * c - r * s, r = t;
}
static INLINE void lp_mulc(LpV& r, LpV& i, LpV c, LpV s) {
  const LpV t = r * c - i * s;
  i = i * c + r * s, r = t;
}
// 16-point transforms, 8 at once: e^-, the frequency k + 4 l out at 4 k + l; and e^+ from there back
static constexpr float LP_C1 = 0.9238795325f, LP_S1 = 0.3826834324f, LP_C2 = 0.7071067812f;
static INLINE void lp_f16(LpV* r, LpV* i) {
  for (int k = 0; k < 4; k++) lp_f4(r[k], i[k], r[k + 4], i[k + 4], r[k + 8], i[k + 8], r[k + 12], i[k + 12]);
  const LpV c1 = lp_all(LP_C1), s1 = lp_all(LP_S1), c2 = lp_all(LP_C2);
  lp_mul(r[5], i[5], c1, s1), lp_mul(r[6], i[6], c2, c2), lp_mul(r[7], i[7], s1, c1);
  lp_mul(r[9], i[9], c2, c2), lp_mul(r[11], i[11], -c2, c2);
  {  // (w^4 = -i)
    const LpV t = r[10];
    r[10] = i[10], i[10] = -t;
  }
  lp_mul(r[13], i[13], s1, c1), lp_mul(r[14], i[14], -c2, c2), lp_mul(r[15], i[15], -c1, -s1);
  for (int k = 0; k < 16; k += 4) lp_f4(r[k], i[k], r[k + 1], i[k + 1], r[k + 2], i[k + 2], r[k + 3], i[k + 3]);
}
static INLINE void lp_i16(LpV* r, LpV* i) {
  for (int k = 0; k < 16; k += 4) lp_i4(r[k], i[k], r[k + 1], i[k + 1], r[k + 2], i[k + 2], r[k + 3], i[k + 3]);
  const LpV c1 = lp_all(LP_C1), s1 = lp_all(LP_S1), c2 = lp_all(LP_C2);
  lp_mulc(r[5], i[5], c1, s1), lp_mulc(r[6], i[6], c2, c2), lp_mulc(r[7], i[7], s1, c1);
  lp_mulc(r[9], i[9], c2, c2), lp_mulc(r[11], i[11], -c2, c2);
  {
    const LpV t = r[10];
    r[10] = -i[10], i[10] = t;
  }
  lp_mulc(r[13], i[13], s1, c1), lp_mulc(r[14], i[14], -c2, c2), lp_mulc(r[15], i[15], -c1, -s1);
  for (int k = 0; k < 4; k++) lp_i4(r[k], i[k], r[k + 4], i[k + 4], r[k + 8], i[k + 8], r[k + 12], i[k + 12]);
}
// y[k] the sum of x[n] cos(pi / 32 (n + 1/2) (k + 1/2)), n and k < 32, 8 at once (DCT-IV, its own
// transpose), by a complex transform of 16; negated where k & 3 is 1 or 2 (SYN the transpose: x there)
template <bool SYN>
static void lp_dct(const LpV* x, LpV* y) {
  // (cos and sin of pi (8 n + 1) / 256, and those negated where n is odd)
  static const float T[4][16] = {{0.999924702f, 0.993906970f, 0.978317371f, 0.953306040f, 0.919113852f, 0.876070094f,
                                  0.824589303f, 0.765167266f, 0.698376249f, 0.624859488f, 0.545324988f, 0.460538711f,
                                  0.371317194f, 0.278519689f, 0.183039888f, 0.085797312f},
                                 {0.012271538f, 0.110222207f, 0.207111376f, 0.302005949f, 0.393992040f, 0.482183772f,
                                  0.565731811f, 0.643831543f, 0.715730825f, 0.780737229f, 0.838224706f, 0.887639620f,
                                  0.928506080f, 0.960430519f, 0.983105487f, 0.996312612f},
                                 {0.999924702f, -0.993906970f, 0.978317371f, -0.953306040f, 0.919113852f, -0.876070094f,
                                  0.824589303f, -0.765167266f, 0.698376249f, -0.624859488f, 0.545324988f, -0.460538711f,
                                  0.371317194f, -0.278519689f, 0.183039888f, -0.085797312f},
                                 {0.012271538f, -0.110222207f, 0.207111376f, -0.302005949f, 0.393992040f, -0.482183772f,
                                  0.565731811f, -0.643831543f, 0.715730825f, -0.780737229f, 0.838224706f, -0.887639620f,
                                  0.928506080f, -0.960430519f, 0.983105487f, -0.996312612f}};
  const float *const C = T[SYN ? 2 : 0], *const S = T[SYN ? 3 : 1], *const D = T[SYN ? 0 : 2],
                     *const E = T[SYN ? 1 : 3];
  LpV r[16], i[16];
  for (int n = 0; n < 16; n++) {
    const LpV a = x[2 * n], b = x[31 - 2 * n];
    r[n] = a * C[n] + b * S[n], i[n] = b * C[n] - a * S[n];
  }
  lp_f16(r, i);
  for (int k = 0; k < 16; k++) {
    const LpV a = r[4 * (k & 3) + (k >> 2)], b = i[4 * (k & 3) + (k >> 2)];
    y[2 * k] = a * D[k] + b * E[k], y[31 - 2 * k] = a * E[k] - b * D[k];
  }
}
// (a byte's 8 as floats)
static INLINE LpV lp_ld(const S8* p) {
#ifdef DTSD_AVX2
  return (LpV)_mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_loadl_epi64((const __m128i*)p)));
#else
  LpV v;
  for (int k = 0; k < LP_W; k++) v[k] = (float)p[k];
  return v;
#endif
}
// 8 a's nearest integers (halves to the even), each of a's 4, as bytes, at most 127 and at least -128
static INLINE void lp_stb(S8* p, const LpV* a) {
#ifdef DTSD_AVX2
  const __m256i x = _mm256_packs_epi32(_mm256_cvtps_epi32((__m256)a[0]), _mm256_cvtps_epi32((__m256)a[1]));
  const __m256i y = _mm256_packs_epi32(_mm256_cvtps_epi32((__m256)a[2]), _mm256_cvtps_epi32((__m256)a[3]));
  _mm256_storeu_si256((__m256i*)p,
                      _mm256_permutevar8x32_epi32(_mm256_packs_epi16(x, y), _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7)));
#else
  for (int k = 0; k < 4 * LP_W; k++) {
    float r = a[k / LP_W][k % LP_W] + 12582912.0f;  // (1.5 2^23: the sum's low bits the integer)
    S32 v;
    memcpy(&v, &r, sizeof v), v -= 0x4b400000;
    p[k] = (S8)(v < -128 ? -128 : v > 127 ? 127 : v);
  }
#endif
}
// (and 2's 16 as 16 bits)
static INLINE void lp_sth(S16* p, LpV a, LpV b) {
#ifdef DTSD_AVX2
  const __m256i x = _mm256_packs_epi32(_mm256_cvtps_epi32((__m256)a), _mm256_cvtps_epi32((__m256)b));
  _mm256_storeu_si256((__m256i*)p, _mm256_permute4x64_epi64(x, 0xd8));
#else
  for (int k = 0; k < 2 * LP_W; k++) {
    float r = (k < LP_W ? a[k] : b[k - LP_W]) + 12582912.0f;
    S32 v;
    memcpy(&v, &r, sizeof v), v -= 0x4b400000;
    p[k] = (S16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
  }
#endif
}
// r's 4 rows made 8 of 4 floats, to o and every n floats after
static INLINE void lp_turn4_to(const LpV* r, float* o, int n) {
  typedef float H __attribute__((vector_size(16)));
  const LpV a = LP_MIX(r[0], r[1], 0, 8, 1, 9, 4, 12, 5, 13), b = LP_MIX(r[0], r[1], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV c = LP_MIX(r[2], r[3], 0, 8, 1, 9, 4, 12, 5, 13), d = LP_MIX(r[2], r[3], 2, 10, 3, 11, 6, 14, 7, 15);
  const LpV q[4] = {LP_MIX(a, c, 0, 1, 8, 9, 4, 5, 12, 13), LP_MIX(a, c, 2, 3, 10, 11, 6, 7, 14, 15),
                    LP_MIX(b, d, 0, 1, 8, 9, 4, 5, 12, 13), LP_MIX(b, d, 2, 3, 10, 11, 6, 7, 14, 15)};
  for (int k = 0; k < 4; k++) {
    H h[2];
    memcpy(h, &q[k], sizeof h);
    memcpy(o + k * n, &h[0], sizeof(H)), memcpy(o + (k + 4) * n, &h[1], sizeof(H));
  }
}
// r's 8 rows made its columns, to o and every n floats after
static INLINE void lp_turn_to(LpV* r, float* o, int n) {
  lp_turn(r);
  for (int k = 0; k < 8; k++) lp_st(o + k * n, r[k]);
}

struct Loops {
  // a channel's lags: at most PN, taken into its pool for its least evident one where they are worth NB
  // of its evidence or more; the evidence GE a group of what was, and a lag gone at under DROP of what
  // there was to explain, looked at every DHOP groups
  static constexpr int PN = 12, DHOP = 16;
  static constexpr float NB = 0.5f, GE = 0.98f, DROP = 0.0003f;
  // a subband's two fits, the fast and the slow: their ridges, what of the group's sums of the 6
  // subbands under it they take, and what they keep of theirs a group
  static constexpr float RIDGE = 75.0f, RIDGE2 = 75.0f, LOC = 1.25f, LOC2 = 0.3f, GAMB = 0.68f, GAM2 = 0.96f;
  // their shares' sums' memory a group, and prior; the memory of the prediction's shrinkage's; the
  // step of the scale's factors
  static constexpr float SHM = 0.99203f, GPR = 16.0f, SHL8 = 0.99203f, ETB = 0.001f;
  static constexpr float DEN = 0.58f;  // (what of its lags' prediction is kept out of the past's audio)
  // the searches: a channel's lags as those others have too every SHOP and FHOP groups (the near one,
  // the far one; by the channels, begin(); SLOW times that while the lags save under GBO of the
  // errors' energy, in sums that keep GD a group); NCAND and FCAND candidates, their correlations over
  // NV and FV windows, the RK and FK greatest past RV and FRV into the pools and the memory
  static constexpr int SHOP = 16, NCAND = 16, NV = 3, RK = 3, FHOP = 32, FCAND = 8, FV = 4, FK = 5, SLOW = 4;
  static constexpr float RV = 0.06f, FRV = 0.05f, GBO = 0.001f, GD = 0.996f;
  // the memory's MEMN lags tried every MHOP groups: over CV windows, the first past RC1, MK of them past MV
  static constexpr int MHOP = 8, MEMN = 64, CV = 2, MK = 2;
  static constexpr float RC1 = 0.06f, MV = 0.06f;
  // every XLH groups a channel's XL most evident lags tried into the other channels' audio: past XLV, at XLB
  // times their correlation
  static constexpr int XL = 2, XLH = 16;
  static constexpr float XLV = 0.05f, XLB = 0.8f;
  // the short lags between channels: the cross spectra's memory a pair of blocks, the least peak, the lags
  // taken a time, and what they enter by
  static constexpr int XK = 3;
  static constexpr float XLAM = 0.7f, XRV = 0.03f, XB = 1.5f;
  enum {
    P = 12, PW = 16,                          // a channel's lags at most, and a row's floats
    TAPS = 256,                               // the filter bank's taps, its prototype's middle
    LN = 1 << 23, LG = 1 << 12,               // the past's ring, and its first once more past its end
    RN = 1 << 14, DN = 1 << 15,               // the last audio's, at the full rate and at half
    FN = 1 << 12, WN = FN / 4, HN = FN - WN,  // the near search's transforms' size, its window, its blocks' step
    FF = 1 << 14, WF = FF / 4, HF = FF - WF,  // the far one's
    FOLD = 4,                                 // (its pairs of blocks summed)
    LMIN = 2048, LNEAR = 240000, LFAR = LN - (1 << 17),  // the lags: the least, the near search's greatest, the far's
    NPR = LNEAR / (4 * HN) + 5, NFG = LN / (4 * HF * FOLD) + 2,  // the pairs kept, and the sums
    XLO0 = -8, XLO1 = 176, XHI = 2000,        // another channel's, at the half rate: a channel's before, one's after
    XWIN = 8192, XM = 16,                     // (the samples a peak is placed by; the peaks at most)
    GF = 8 * NSUB, GH = GF / 2,               // a group's samples, at the full rate and at half
    EN = LN / 128, EH = 1 << 12, ES = 1 << 7,  // the energies' rings: a window's at each 128 samples
    NMEM = 64,                                // the lags found last
    KC = 8, KL = 12,                          // the classes, the levels
    BZ = 8, BN = NSUB + 2 * BZ,               // (a group's sums by subband, zeros around them)
    TRI = P * (P + 1) / 2
  };
  // the subband's and class's: the shrinkage's sums, the errors' mean squares without and with, their factors
  struct St {
    float n, d, m0, m1, g, r;
    float ff, fs, ss, fe, se, gf, gs;  // (the two fits': the products' sums, their shares)
    float pad[3];
  };
  struct Ch {
    S8 x[LN + LG];             // the past's audio in eighths: the errors' less 1 - DEN of what the lags left's
    float xs[RN + LG];         // the errors' as they are, the last, and past its end as far as it is made
    S16 er[RN + LG];           // what the lags left's, in 64ths
    float xd[DN], ed[DN];      // the first's and the last's at the half rate
    // the errors' being made, at both rates, and the predictions'
    float ox[GF + TAPS], od[GH + TAPS / 2], oy[GF + TAPS], oz[GH + TAPS / 2];
    S32 sp[NPR][FN], sr1[FN];  // the first's pairs of blocks' spectra, 16 bits a part; the last's last
    S32 fsp[NFG][FF];          // (the far search's, sums of FOLD pairs')
    float fe[NFG][2 * HF / 64];
    float ef[EN], eh[EH];      // the energies of the first's last 2048 samples at each 128, and of the half rate's
    float rf[ES], rh[ES];      // (the last's)
    float b0[16], b1[16], b2[16], b3[16];  // (the last 16 blocks')
    S64 g, npr, nfp, lt;       // its groups so far, its pairs, the far search's, its last group with errors
    int used, live, ini, np;   // np: its lags
    int ny;                    // (the groups the predictions' audio still reaches)
    S32 L[P], sr[P];           // (their channels)
    float NL[P], EL;           // the lags' evidence
    // the sums by subband, of the lags' products, theirs with the errors, the errors': over the
    // subband and the 2 either side; the slower's of its own
    float A1[TRI][NSUB], A2[TRI][NSUB], B1[NSUB][PW], B2[NSUB][PW], E1[NSUB], E2[NSUB];
    St st[NSUB][KC];
    float fb[KC][KL];
  };
  // the group being coded: the channel, 1 more (0 none), the subband (-1 none yet), its lags, its class
  int cur, cb, np, cl;
  S64 now, ts;                 // (its place in the stream, its first slot)
  // the 8 samples at hand: what the coder reads there, a cache line (the corrections, the scales'
  // factors, 0 without lags), and what it writes, the next (the errors, the gradients)
  alignas(64) float hy[LP_W];
  float hs[LP_W], he[LP_W], hg[LP_W];
  LpV p[P][NSUB], u[NSUB], uy[NSUB], y0, y1, y2;
  float mi[NSUB * P * PW], m2[NSUB * P * PW], pp[NSUB][PW];  // the equations' inverses, the lags' energies
  float cn[BZ + NSUB + BZ][PW], ce[BZ + NSUB + BZ], ge[PW], wc[PW];
  float AC[TRI][BN];
  float lgb;
  S32 lv[NSUB][LP_W];
  int tab, nm, ay;             // (ay: whether a subband of the group has a prediction)
  S64 gm, tsr, tfar, xq;       // the last group, the last searches', the last pair in the cross spectra
  float gn, gs;                // the gain's sums
  S32 ml[NMEM];                // the memory: the lags, and when last found
  S64 mt[NMEM];
  float xeu[NCH], xer[NCH];
  LpV xr[NCH][NCH][FN / LP_W], xi[NCH][NCH][FN / LP_W];
  LpV tw[6 * (512 + 128 + 32 + 8 + 2)];
  LpV fir[TAPS / 8], firh[TAPS / 16];
  LpI wa[NCH][FF / LP_W], wb[NCH][FF / LP_W], tn[FN / LP_W];
  S32 tp[NCH][FN];
  LpV vr[FF / LP_W], vi[FF / LP_W];
  Ch c[NCH];

  // --- the transforms
  void tables() {
    float f[TAPS];
    for (int m = 0; m < TAPS; m++) f[m] = (float)((double)FIR_NONPERFECT[256 - TAPS / 2 + m] * 6.430875315516005e-13);
    for (int m = 0; m < TAPS / 8; m++) fir[m] = lp_ld(f + 8 * m);
    for (int m = 0; m < TAPS / 16; m++) firh[m] = LP_MIX(fir[2 * m], fir[2 * m + 1], 0, 2, 4, 6, 8, 10, 12, 14);
    tab = 1;
  }
  void twiddles() {  // (e^-(2 pi i k / 16384)'s: a power of 2's by half angles, the others by their bits)
    double hc[14], hs[14];
    hc[13] = -1.0, hs[13] = 0.0, hc[12] = 0.0, hs[12] = 1.0;
    for (int b = 11; b >= 0; b--) hc[b] = sqrt((1.0 + hc[b + 1]) * 0.5), hs[b] = hs[b + 1] / (2.0 * hc[b]);
    LpV* t = tw;
    for (int h = 512; h >= 2; h /= 4)
      for (int k = 0; k < h; k++)
        for (int m = 1; m < 4; m++, t += 2)
          for (int l = 0; l < LP_W; l++) {
            double c = 1.0, s = 0.0;
            const int n = (k * LP_W + l) * (512 / h) * m;
            for (int b = 0; n >> b; b++)
              if (n >> b & 1) {
                const double q = c * hc[b] - s * hs[b];
                s = s * hc[b] + c * hs[b], c = q;
              }
            t[0][l] = (float)c, t[1][l] = (float)s;
          }
    tab = 2;
  }
  // vr + i vi's transform (N points, FN or FF), e^-, its frequencies in an order of their own; and back, e^+
  template <int N>
  void fwd() {
    LpV *const r = vr, *const i = vi;
    const LpV* t = N == FF ? tw : tw + 6 * 512;
    for (int h = N / 32; h >= 2; h /= 4) {
      for (int s = 0; s < N / LP_W; s += 4 * h)
        for (int k = 0; k < h; k++) {
          const LpV* const w = t + 6 * k;
          const int a = s + k, b = a + h, c = b + h, d = c + h;
          LpV ar = r[a], ai = i[a], br = r[b], bi = i[b], cr = r[c], ci = i[c], dr = r[d], di = i[d];
          lp_f4(ar, ai, br, bi, cr, ci, dr, di);
          r[a] = ar, i[a] = ai;
          lp_mul(br, bi, w[0], w[1]), lp_mul(cr, ci, w[2], w[3]), lp_mul(dr, di, w[4], w[5]);
          r[b] = br, i[b] = bi, r[c] = cr, i[c] = ci, r[d] = dr, i[d] = di;
        }
      t += 6 * h;
    }
    for (int s = 0; s < N / LP_W; s += 16) {
      LpV a[16], b[16];
      for (int k = 0; k < 8; k++)
        a[k] = r[s + 2 * k], a[8 + k] = r[s + 2 * k + 1], b[k] = i[s + 2 * k], b[8 + k] = i[s + 2 * k + 1];
      lp_turn(a), lp_turn(a + 8), lp_turn(b), lp_turn(b + 8);
      lp_f16(a, b);
      for (int k = 0; k < 16; k++) r[s + k] = a[k], i[s + k] = b[k];
    }
  }
  template <int N>
  void inv() {
    LpV *const r = vr, *const i = vi;
    for (int s = 0; s < N / LP_W; s += 16) {
      LpV a[16], b[16];
      for (int k = 0; k < 16; k++) a[k] = r[s + k], b[k] = i[s + k];
      lp_i16(a, b);
      lp_turn(a), lp_turn(a + 8), lp_turn(b), lp_turn(b + 8);
      for (int k = 0; k < 8; k++)
        r[s + 2 * k] = a[k], r[s + 2 * k + 1] = a[8 + k], i[s + 2 * k] = b[k], i[s + 2 * k + 1] = b[8 + k];
    }
    const LpV* t = tw + 6 * (512 + 128 + 32 + 8 + 2);
    for (int h = 2; h <= N / 32; h *= 4) {
      t -= 6 * h;
      for (int s = 0; s < N / LP_W; s += 4 * h)
        for (int k = 0; k < h; k++) {
          const LpV* const w = t + 6 * k;
          const int a = s + k, b = a + h, c = b + h, d = c + h;
          LpV ar = r[a], ai = i[a], br = r[b], bi = i[b], cr = r[c], ci = i[c], dr = r[d], di = i[d];
          lp_mulc(br, bi, w[0], w[1]), lp_mulc(cr, ci, w[2], w[3]), lp_mulc(dr, di, w[4], w[5]);
          lp_i4(ar, ai, br, bi, cr, ci, dr, di);
          r[a] = ar, i[a] = ai, r[b] = br, i[b] = bi, r[c] = cr, i[c] = ci, r[d] = dr, i[d] = di;
        }
    }
  }
  // vr + i vi's parts times k in 16 bits (the nearest, within m), the imaginary above the real, added to o's
  template <int N>
  void pack(float k, float m, S32* o) const {
    const LpV M = lp_all(m), R = lp_all(12582912.0f);  // (1.5 2^23: the sum's low bits the integer)
    for (int q = 0; q < N / LP_W; q++) {
      const LpI a = (LpI)(lp_max(lp_min(vr[q] * k, M), -M) + R) - (LpI)R,
                b = (LpI)(lp_max(lp_min(vi[q] * k, M), -M) + R) - (LpI)R;
      LpI v;
      memcpy(&v, o + q * LP_W, sizeof v);
      v = ((v + a) & 0xffff) | (((v >> 16) + b) << 16);
      memcpy(o + q * LP_W, &v, sizeof v);
    }
  }
  static INLINE LpI ldi(const S32* p) {
    LpI v;
    memcpy(&v, p, sizeof v);
    return v;
  }
  // (a spectrum's -i times its conjugate, for the products' imaginary parts by madd())
  static INLINE LpI turned(LpI x) { return ((-(x >> 16)) & 0xffff) | (x << 16); }
  // the sums of the products of a's halves with b's
  static INLINE LpI madd(LpI a, LpI b) {
#ifdef DTSD_AVX2
    return (LpI)_mm256_madd_epi16((__m256i)a, (__m256i)b);
#else
    LpI v;
    for (int k = 0; k < LP_W; k++) v[k] = (S32)(S16)a[k] * (S32)(S16)b[k] + (a[k] >> 16) * (b[k] >> 16);
    return v;
#endif
  }
  static INLINE LpV flt(LpI a) { return __builtin_convertvector(a, LpV); }

  // --- the audio
  // the 8 slots' subbands from x on, the first's TAPS samples, each the next 32 later
  template <class T>
  void ana(const T* x, LpV* y) const {
    LpV a[8][8], z[32];
    for (int v = 0; v < 8; v++) {
      const LpV f0 = fir[v], f1 = fir[8 + v], f2 = fir[16 + v], f3 = fir[24 + v];
      for (int q = 0; q < 8; q++) {
        const T* const s = x + 32 * q + 8 * v;
        a[v][q] = f0 * lp_ld(s) + f1 * lp_ld(s + 64) + f2 * lp_ld(s + 128) + f3 * lp_ld(s + 192);
      }
    }
    for (int q = 0; q < 8; q++) {
      z[q] = lp_rev(a[5][q]) + a[6][q], z[8 + q] = lp_rev(a[4][q]) + a[7][q];
      z[16 + q] = lp_rev(a[3][q]) - a[0][q], z[24 + q] = lp_rev(a[2][q]) - a[1][q];
    }
    for (int k = 0; k < 32; k += 8) lp_turn(z + k);
    lp_dct<false>(z, y);
  }
  // the transpose: v's 8 slots of 32 subbands added to the audio from o on; at the half rate the
  // lower 16's to od
  void syn(const LpV* v, float* o, float* od) const {
    LpV z[32], t[32];
    lp_dct<true>(v, z);
    for (int k = 0; k < 32; k += 8) lp_turn(z + k);
    for (int q = 0; q < 8; q++) {
      const LpV g[8] = {-z[16 + q],   -z[24 + q], lp_rev(z[24 + q]), lp_rev(z[16 + q]), lp_rev(z[8 + q]),
                        lp_rev(z[q]), z[q],       z[8 + q]};
      for (int j = 0; j < TAPS / 64; j++) {
        float* const s = o + 32 * q + 64 * j;
        for (int k = 0; k < 8; k++) lp_st(s + 8 * k, lp_ld(s + 8 * k) + fir[8 * j + k] * g[k]);
      }
    }
    for (int k = 0; k < 16; k++) t[k] = v[k], t[16 + k] = lp_all(0.0f);
    lp_dct<true>(t, z);
    for (int k = 0; k < 32; k += 8) lp_turn(z + k);
    for (int q = 0; q < 8; q++) {
      const LpV g[8] = {-z[16 + q],   -z[24 + q], lp_rev(z[24 + q]), lp_rev(z[16 + q]), lp_rev(z[8 + q]),
                        lp_rev(z[q]), z[q],       z[8 + q]};
      LpV e[4];
      for (int k = 0; k < 4; k++) e[k] = LP_MIX(g[2 * k], g[2 * k + 1], 0, 2, 4, 6, 8, 10, 12, 14);
      for (int j = 0; j < TAPS / 64; j++) {
        float* const s = od + 16 * q + 32 * j;
        for (int k = 0; k < 4; k++) lp_st(s + 8 * k, lp_ld(s + 8 * k) + firh[4 * j + k] * e[k]);
      }
    }
  }
  static float energy(const float* x, int n) {
    LpV a = lp_all(0.0f), b = a;
    for (int k = 0; k < n; k += 16) {
      const LpV s = lp_ld(x + k), t = lp_ld(x + k + 8);
      a += s * s, b += t * t;
    }
    return lp_sum(a + b);
  }
  // the sum of the products of 2048 of a's (64ths) and b's (8ths)
  static float dot(const S16* a, const S8* b) {
#ifdef DTSD_AVX2
    __m256i s0 = _mm256_setzero_si256(), s1 = s0;
    for (int k = 0; k < 2048; k += 32) {
      const __m256i x = _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i*)(b + k)));
      const __m256i y = _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i*)(b + k + 16)));
      s0 = _mm256_add_epi32(s0, _mm256_madd_epi16(x, _mm256_loadu_si256((const __m256i*)(a + k))));
      s1 = _mm256_add_epi32(s1, _mm256_madd_epi16(y, _mm256_loadu_si256((const __m256i*)(a + k + 16))));
    }
    const LpI t = (LpI)_mm256_add_epi32(s0, s1);
    S64 s = 0;
    for (int k = 0; k < LP_W; k++) s += t[k];
#else
    S64 s = 0;
    for (int k = 0; k < 2048; k++) s += (S32)a[k] * b[k];
#endif
    return (float)s * (1.0f / 512.0f);
  }
  // what the lags left of Z's before f, its windows of 2048 samples w0 to w1 (0 the last), with its past's l before
  static float dots(const Ch& Z, S64 f, S64 l, int w0, int w1) {
    float t = 0.0f;
    for (S64 a = f - 2048 * (w0 + 1); a >= f - 2048 * w1; a -= 2048)
      t += dot(Z.er + (a & (RN - 1)), Z.x + ((a - l) & (LN - 1)));
    return t;
  }
  static float en(const float* e, int n, S64 f, int w) {  // (the energy of the w windows before f, by its ring)
    float t = 0.0f;
    for (int a = 0; a < w; a++) t += e[((f - 2048 * a) / 128 - 1) & (n - 1)];
    return t;
  }
  template <class T>
  static void put(T* x, S64 at, const T* q) {  // (256 samples into a ring of RN and its margin)
    const int o = (int)(at & (RN - 1));
    memcpy(x + o, q, GF * sizeof(T));
    if (o < LG) memcpy(x + RN + o, q, GF * sizeof(T));
  }
  // the channel's group's audio done: into its rings, with the energies there, and the blocks' spectra
  // where a pair of them is whole
  void push(Ch& Z) {
    alignas(32) float t[GF], e[GF], td[GH], ed[GH];
    const int o = (int)(Z.g * GF & (LN - 1)), oh = (int)(Z.g * GH & (DN - 1));
    const float A = DEN, B = 1.0f - DEN;
    if (Z.ny > 0) {
      for (int k = 0; k < GF; k++) t[k] = A * Z.ox[k] + B * Z.oy[k], e[k] = Z.ox[k] - Z.oy[k];
      for (int k = 0; k < GH; k++) td[k] = A * Z.od[k] + B * Z.oz[k], ed[k] = Z.od[k] - Z.oz[k];
    } else {
      for (int k = 0; k < GF; k++) t[k] = A * Z.ox[k], e[k] = Z.ox[k];
      for (int k = 0; k < GH; k++) td[k] = A * Z.od[k], ed[k] = Z.od[k];
    }
    for (int k = 0; k < GF; k += 32) {
      const LpV v[4] = {lp_ld(t + k) * 8.0f, lp_ld(t + k + 8) * 8.0f, lp_ld(t + k + 16) * 8.0f,
                        lp_ld(t + k + 24) * 8.0f};
      lp_stb(Z.x + o + k, v);
    }
    if (o < LG) memcpy(Z.x + LN + o, Z.x + o, GF);
    S16 eh[GF];
    for (int k = 0; k < GF; k += 16) lp_sth(eh + k, lp_ld(e + k) * 64.0f, lp_ld(e + k + 8) * 64.0f);
    put(Z.xs, Z.g * GF, (const float*)Z.ox), put(Z.er, Z.g * GF, (const S16*)eh);
    memcpy(Z.xd + oh, td, sizeof td), memcpy(Z.ed + oh, ed, sizeof ed);
    for (int k = 0; k < 2; k++) {
      const S64 h = Z.g * 2 + k;
      const int j = (int)(h & 15);
      const bool v = Z.live;
      Z.b0[j] = v ? energy(t + 128 * k, 128) : 0.0f, Z.b1[j] = v ? energy(td + 64 * k, 64) : 0.0f;
      Z.b2[j] = v ? energy(e + 128 * k, 128) : 0.0f, Z.b3[j] = v ? energy(ed + 64 * k, 64) : 0.0f;
      Z.ef[h & (EN - 1)] = lp_sum(lp_ld(Z.b0) + lp_ld(Z.b0 + 8));
      Z.eh[h & (EH - 1)] = lp_sum(lp_ld(Z.b1) + lp_ld(Z.b1 + 8));
      Z.rf[h & (ES - 1)] = lp_sum(lp_ld(Z.b2) + lp_ld(Z.b2 + 8));
      Z.rh[h & (ES - 1)] = lp_sum(lp_ld(Z.b3) + lp_ld(Z.b3 + 8));
    }
    if (Z.live) shift_out(Z.ox, GF), shift_out(Z.od, GH);
    if (Z.ny > 0) shift_out(Z.oy, GF), shift_out(Z.oz, GH), Z.ny--;
    ++Z.g;
    // (the audio past its end as far as it is made, for the channels after it in the group)
    put(Z.xs, Z.g * GF, (const float*)Z.ox);
    if (Z.g >= Z.lt + 2) Z.live = 0;  // (480 samples of audio from a group's start on: 2 groups)
    if (Z.npr * 2 * HN + HN + FN <= Z.g * GH) {
      S32* const s = Z.sp[Z.npr % NPR];
      memset(s, 0, sizeof Z.sp[0]), spectrum(Z.xd, Z.npr * 2 * HN, Z.g * GH, s);
      memset(Z.sr1, 0, sizeof Z.sr1), spectrum(Z.ed, Z.npr * 2 * HN, Z.g * GH, Z.sr1);
      Z.npr++;
    }
    if (Z.nfp * 2 * HF + HF + FF <= Z.g * GH) far_pair(Z);
  }
  // (a group's n samples out of the audio being made, 2 n of it)
  static void shift_out(float* o, int n) { memcpy(o, o + n, n * sizeof(float)), memset(o + n, 0, n * sizeof(float)); }
  // n samples from s on of a ring of the half rate's, those from e on 0, to o
  static void take(const float* xd, S64 s, int n, S64 e, float* o) {
    const int m = e - s < n ? e > s ? (int)(e - s) : 0 : n, a = (int)(s & (DN - 1)), h = m < DN - a ? m : DN - a;
    memcpy(o, xd + a, h * sizeof(float)), memcpy(o + h, xd, (m - h) * sizeof(float));
    memset(o + m, 0, (n - m) * sizeof(float));
  }
  // the spectrum of the pair of blocks from the half rate's s on (the samples before e), the second as
  // the imaginary part
  void spectrum(const float* xd, S64 s, S64 e, S32* o) {
    float *const r = (float*)vr, *const i = (float*)vi;
    if (tab < 2) twiddles();
    take(xd, s, FN, e, r), take(xd, s + HN, FN, e, i);
    fwd<FN>();
    pack<FN>(4.0f, 8191.0f, o);
  }
  // the far search's next pair whole: its spectrum added to its sum's, its windows' energies to theirs
  void far_pair(Ch& Z) {
    const S64 s = Z.nfp * 2 * HF;
    const int G = (int)(Z.nfp / FOLD % NFG);
    float *const r = (float*)vr, *const i = (float*)vi;
    if (tab < 2) twiddles();
    if (Z.nfp % FOLD == 0) memset(Z.fsp[G], 0, sizeof Z.fsp[0]), memset(Z.fe[G], 0, sizeof Z.fe[0]);
    take(Z.xd, s, FF, s + FF, r), take(Z.xd, s + HF, FF, s + HF + FF, i);
    fwd<FF>();
    pack<FF>(2.0f, 2047.0f, Z.fsp[G]);
    for (int j = 0; j < 2 * HF / 64; j++)
      for (int a = 0; a < WF / 1024; a++) Z.fe[G][j] += Z.eh[(s / 64 + j + 16 * a + 15) & (EH - 1)];
    Z.nfp++;
  }

  // --- the lags
  void start(Ch& Z) {  // (the channel's first lag: its sums)
    if (Z.np) return;
    memset(Z.A1, 0, sizeof Z.A1), memset(Z.B1, 0, sizeof Z.B1), memset(Z.E1, 0, sizeof Z.E1);
    memset(Z.A2, 0, sizeof Z.A2), memset(Z.B2, 0, sizeof Z.B2), memset(Z.E2, 0, sizeof Z.E2);
    memset(Z.NL, 0, sizeof Z.NL);
    if (Z.ini) return;
    for (int b = 0; b < NSUB; b++)
      for (int k = 0; k < KC; k++) {
        St& s = Z.st[b][k];
        s.m0 = s.m1 = s.g = s.r = 1.0f, s.gf = s.gs = 0.5f;
      }
    for (int k = 0; k < KC; k++)
      for (int v = 0; v < KL; v++) Z.fb[k][v] = 1.0f;
    Z.ini = 1;
  }
  static bool has(const Ch& Z, int src, S32 l) {
    for (int j = 0; j < Z.np; j++)
      if (Z.L[j] == l && Z.sr[j] == src) return true;
    return false;
  }
  static INLINE int at2(int a, int b) { return a > b ? a * (a + 1) / 2 + b : b * (b + 1) / 2 + a; }
  static void clear(Ch& Z, int j) {  // (the lag's sums)
    for (int k = 0; k < P; k++) memset(Z.A1[at2(j, k)], 0, sizeof Z.A1[0]), memset(Z.A2[at2(j, k)], 0, sizeof Z.A2[0]);
    for (int b = 0; b < NSUB; b++) Z.B1[b][j] = 0.0f, Z.B2[b][j] = 0.0f;
  }
  // the lag l into channel src's audio into channel Z's pool, of correlation r with what the pool leaves;
  // where it is full for its least evident one, where that is less so
  bool enter(Ch& Z, int src, S32 l, float r) {
    const float v2 = r * r;
    start(Z);
    int j = Z.np;
    if (j < PN) Z.np++;
    else {
      j = 0;
      for (int k = 1; k < Z.np; k++) j = Z.NL[k] < Z.NL[j] ? k : j;
      if (Z.NL[j] >= v2 * NB * (Z.EL + 20.0f)) return false;
    }
    Z.L[j] = l, Z.sr[j] = src, Z.NL[j] = v2 * Z.EL;
    clear(Z, j);
    return true;
  }
  // Of the n lags l of channel Z's, z their products over the last w windows, the kk most correlated
  // past thr into the memory, and into its lags for its least evident one
  void offer(Ch& Z, const S32* l, const float* z, int n, int w, int kk, float thr) {
    const S64 f = now * GF;
    const int me = (int)(&Z - c);
    const float ex = en(Z.rf, ES, f, w);
    float r[NMEM + 64];
    for (int k = 0; k < n; k++) r[k] = z[k] / sqrtf((ex + 1e-3f) * (en(Z.ef, EN, f - l[k], w) + 0.02f * ex + 1e-3f));
    for (; kk > 0; kk--) {
      int m = 0;
      for (int k = 1; k < n; k++) m = r[k] > r[m] ? k : m;
      const float rm = r[m];
      const S32 lm = l[m];
      if (!(rm > thr)) break;
      for (int k = 0; k < n; k++)
        if (l[k] == lm) r[k] = 0.0f;
      int f1 = -1, o = 0;
      for (int k = 0; k < nm; k++) f1 = ml[k] == lm ? k : f1, o = mt[k] < mt[o] ? k : o;
      if (f1 < 0) f1 = nm < MEMN ? nm++ : o, ml[f1] = lm;
      mt[f1] = now;
      if (!has(Z, me, lm)) enter(Z, me, lm, rm);
    }
  }
  // the lags found last, and the sums and differences of the channel's 4 most evident, where they fit
  // its last samples (since format 262 the lags 1 more or less than those and than the 4 too: a loop
  // of n + 1/2 samples has 2 n + 1 of n and n + 1)
  void recall(Ch& Z) {
    const S64 f = now * GF;
    const int me = (int)(&Z - c);
    if (f < LMIN + 2048 || !(Z.ef[(f / 128 - 1) & (EN - 1)] > 10.0f)) return;
    S32 l[NMEM + 64];
    int n = 0;
    for (int k = 0; k < nm; k++) l[n++] = ml[k];
    int o[4], m = 0;
    for (; m < 4; m++) {
      int j = -1;
      for (int k = 0; k < Z.np; k++) {
        bool t = Z.sr[k] == me;
        for (int i = 0; i < m; i++) t = t && o[i] != k;
        if (t && (j < 0 || Z.NL[k] > Z.NL[j])) j = k;
      }
      if (j < 0) break;
      o[m] = j;
    }
    for (int i = 0; i < m; i++) {
      const S32 a = Z.L[o[i]];
      l[n++] = a - 1, l[n++] = a + 1;
      for (int j = i; j < m; j++)
        for (int k = -1; k <= 1; k++) {
          l[n++] = a + Z.L[o[j]] + k;
          if (i != j) l[n++] = abs(a - Z.L[o[j]]) + k;
        }
    }
    float z[NMEM + 64];
    const float e1 = en(Z.rf, ES, f, 1);
    int w = 0;
    for (int k = 0; k < n; k++) {
      const S32 q = l[k];
      if (q < LMIN || q > LFAR || q + 2048 * CV > f || has(Z, me, q)) continue;
      const float z1 = dots(Z, f, q, 0, 1);  // (the last window's first)
      if (z1 > 0.0f && z1 * z1 > RC1 * RC1 * (e1 + 1e-3f) * (en(Z.ef, EN, f - q, 1) + 0.02f * e1 + 1e-3f))
        l[w] = q, z[w++] = z1 + dots(Z, f, q, 1, CV);
    }
    if (w) offer(Z, l, z, w, CV, MK, MV);
    if (now % XLH) return;
    S32 L0[4];
    for (int i = 0; i < m; i++) L0[i] = Z.L[o[i]];
    const float ex = en(Z.rf, ES, f, CV);
    for (int i = 0; i < m && i < XL; i++) {
      if (L0[i] + 2048 * CV > f) continue;
      float rb = 0.0f;
      int db = -1;
      for (int d = 0; d < NCH; d++) {
        if (d == me || !c[d].used || c[d].g < now || has(Z, d, L0[i])) continue;
        float t = 0.0f;
        for (int a = 1; a <= CV; a++)
          t += dot(Z.er + ((f - 2048 * a) & (RN - 1)), c[d].x + ((f - 2048 * a - L0[i]) & (LN - 1)));
        const float r = t / sqrtf((ex + 1e-3f) * (en(c[d].ef, EN, f - L0[i], CV) + 0.02f * ex + 1e-3f));
        if (fabsf(r) > fabsf(rb)) rb = r, db = d;
      }
      if (db >= 0 && fabsf(rb) > XLV) enter(Z, db, L0[i], rb * XLB);
    }
  }
  // the lags without evidence go
  void sift(Ch& Z) {
    for (int j = 0; j < Z.np;) {
      if (!(Z.NL[j] < DROP * (Z.EL + 20.0f))) {
        j++;
        continue;
      }
      const int l = --Z.np;  // (the last in its place)
      if (j < l) {
        Z.L[j] = Z.L[l], Z.sr[j] = Z.sr[l], Z.NL[j] = Z.NL[l];
        for (int k = 0; k <= l; k++) {
          if (k == j) continue;
          const int a = at2(j, k == l ? j : k), b = at2(l, k);
          memcpy(Z.A1[a], Z.A1[b], sizeof Z.A1[0]), memcpy(Z.A2[a], Z.A2[b], sizeof Z.A2[0]);
        }
        for (int b = 0; b < NSUB; b++) Z.B1[b][j] = Z.B1[b][l], Z.B2[b][j] = Z.B2[b][l];
      }
      Z.NL[l] = 0.0f, clear(Z, l);
    }
  }
  // Of the nq lags q, the one the n channels' last 2048 samples fit the best (0 none), z its products
  // over their last w windows
  S32 best(const int* id, int n, const S64* q, int nq, int w, float* z) const {
    const S64 f = now * GF;
    float zb = 0.0f;
    S32 lb = 0;
    for (int k = 0; k < nq; k++) {
      if (q[k] < LMIN || q[k] > LFAR || q[k] + 2048 * w > f) continue;
      float zz[NCH], t = 0.0f, ey = 1e-3f;
      for (int j = 0; j < n; j++)
        zz[j] = dots(c[id[j]], f, q[k], 0, 1), t += zz[j], ey += en(c[id[j]].ef, EN, f - q[k], 1);
      if (!(t > 0.0f && t * t > zb * ey)) continue;
      zb = t * t / ey, lb = (S32)q[k];
      for (int j = 0; j < n; j++) z[j] = zz[j];
    }
    if (lb && w > 1)
      for (int j = 0; j < n; j++) z[j] += dots(c[id[j]], f, lb, 1, w);
    return lb;
  }
  struct Cd {  // a candidate: the correlation, its place, and whether the next sample's is above the one's before
    float r;
    S32 g, s, up;
  };
  // the greatest of y's 64 from o on times g, where past thr, into the cd's (nc of them, at most m), none within
  // 200 of a better one
  static INLINE void peak(const float* y, int o, int n, float g, S32 grp, S32 s0, Cd* cd, int& nc, int m, float& thr) {
    LpV t = lp_ld(y + o);
    for (int k = 8; k < 64; k += 8) t = lp_max(t, lp_ld(y + o + k));
    const float h = lp_top(t), v = h * g;
    if (!(v > thr)) return;
    int k = 0;
    while (k < 63 && y[o + k] != h) k++;
    const S32 s = s0 + o + k;
    int j = 0;
    while (j < nc && (cd[j].g != grp || abs(cd[j].s - s) >= 200)) j++;
    if (j < nc && cd[j].r >= v) return;
    if (j == nc) {
      if (nc < m) nc++;
      else {
        j = 0;
        for (int a = 1; a < m; a++) j = cd[a].r < cd[j].r ? a : j;
      }
    }
    cd[j] = Cd{v, grp, s, y[o + k + 1 < n ? o + k + 1 : o + k] > y[o + k > 0 ? o + k - 1 : 0]};
    if (nc == m) {
      thr = cd[0].r;
      for (int a = 1; a < m; a++) thr = cd[a].r < thr ? cd[a].r : thr;
    }
  }
  // the channels at the group at hand with something left in their last windows, w of them; E its energy
  int those(int* id, int w, float& E) const {
    int n = 0;
    E = 0.0f;
    for (int k = 0; k < NCH; k++)
      if (c[k].used && c[k].g == now) {
        const float t = en(c[k].rh, ES, now * GF, w);
        if (t > 1e-3f * (float)w) id[n++] = k, E += t;
      }
    return n;
  }
  // the channels' windows' (N - H samples of what the lags left at the half rate) spectra
  template <int N, int W>
  void windows(const int* id, int n) {
    float* const r = (float*)vr;
    if (tab < 2) twiddles();
    for (int k = 0; k < n; k++) {
      take(c[id[k]].ed, now * GH - W, N, now * GH, r), memset(vi, 0, N * sizeof(float));
      fwd<N>();
      memset(wa[k], 0, N * sizeof(S32)), pack<N>(8.0f, 8191.0f, (S32*)wa[k]);
      for (int q = 0; q < N / LP_W; q++) wb[k][q] = turned(wa[k][q]);
    }
  }
  // the channels' correlations with the past of their spectra s, summed: vr the first block's, vi the second's
  template <int N>
  void correlate(const S32* const* s, int n) {
    for (int f = 0; f < N / LP_W; f++) {
      LpI a = {0}, b = {0};
      for (int k = 0; k < n; k++) {
        const LpI x = ldi(s[k] + f * LP_W);
        a += madd(x, wa[k][f]), b += madd(x, wb[k][f]);
      }
      vr[f] = flt(a), vi[f] = flt(b);
    }
    inv<N>();
  }
  // What the lags left of the channels' last WN samples at the half rate against their past, the
  // correlations summed: the NCAND greatest, more than 200 samples apart, to the nearest sample at the
  // full rate, to each channel
  void search() {
    const S64 e = now * GH, w = e - WN, hi = w - LMIN / 2;  // (the window's start; the past ones' starts under hi)
    const S64 lo = w - LNEAR / 2 > 0 ? (w - LNEAR / 2 + 63) & ~(S64)63 : 0;
    int id[NCH];
    float E;
    const int n = those(id, 1, E);
    if (hi - lo < 64 || !n) return;
    const S64 pe = c[id[0]].npr, p1 = (hi - 1) / (2 * HN);
    windows<FN, WN>(id, n);
    if (p1 >= pe)
      for (int k = 0; k < n; k++) memset(tp[k], 0, sizeof tp[k]), spectrum(c[id[k]].xd, pe * 2 * HN, e, tp[k]);
    Cd cd[32];
    int nc = 0;
    float thr = 0.0f;
    const float K = 1.0f / (FN * 32.0f);
    for (S64 q = lo / (2 * HN); q <= p1; q++) {
      const S32* s[NCH];
      for (int k = 0; k < n; k++) s[k] = q < pe ? c[id[k]].sp[q % NPR] : tp[k];
      correlate<FN>(s, n);
      for (int h = 0; h < 2; h++) {
        const S64 s0 = (2 * q + h) * HN;
        for (int o = 0; o < HN; o += 64) {
          const S64 a = s0 + o;
          if (a < lo || a + 64 > hi) continue;
          float ey = 0.0f;
          for (int k = 0; k < n; k++) ey += c[id[k]].eh[(a / 64 + 15) & (EH - 1)];
          peak((const float*)(h ? vi : vr), o, HN + 1, K / sqrtf((ey + 0.02f * E + 1e-3f) * E), 0, (S32)(s0 - lo), cd,
               nc, NCAND, thr);
        }
      }
    }
    S32 l[32];
    float z[NCH][32];
    int m = 0;
    for (int j = 0; j < nc; j++) {
      const S64 l0 = 2 * (w - lo - cd[j].s), q[2] = {l0, cd[j].up ? l0 - 1 : l0 + 1};
      float zz[NCH];
      if (!(l[m] = best(id, n, q, 2, NV, zz))) continue;
      for (int k = 0; k < n; k++) z[k][m] = zz[k];
      m++;
    }
    if (m)
      for (int k = 0; k < n; k++) offer(c[id[k]], l, z[k], m, NV, RK, RV);
  }
  // and of their last WF against the past before that, FOLD pairs of blocks at a time: the FCAND
  // greatest, each where it fits the best of its FOLD places
  void far() {
    const S64 w = now * GH - WF, nl = w - LNEAR / 2, lo = w - LFAR / 2;
    const S64 U = 2 * HF * FOLD;
    int id[NCH];
    float E;
    const int n = those(id, WF / 1024, E);
    if (nl <= 0 || !n) return;
    const S64 g1 = (c[id[0]].nfp + FOLD - 1) / FOLD;  // (the sums so far)
    S64 g0 = lo > 0 ? lo / U + 1 : 0;
    if (g1 - g0 > NFG) g0 = g1 - NFG;
    windows<FF, WF>(id, n);
    Cd cd[32];
    int nc = 0;
    float thr = 0.0f;
    const float K = 1.0f / (FF * 16.0f);
    for (S64 g = g0; g < g1 && g * U < nl; g++) {
      const int G = (int)(g % NFG);
      const S32* s[NCH];
      for (int k = 0; k < n; k++) s[k] = c[id[k]].fsp[G];
      correlate<FF>(s, n);
      for (int h = 0; h < 2; h++)
        for (int o = 0; o < HF; o += 64) {
          float ey = 0.0f;
          for (int k = 0; k < n; k++) ey += c[id[k]].fe[G][(h * HF + o) / 64];
          peak((const float*)(h ? vi : vr), o, HF + 1, K / sqrtf((ey + 0.02f * FOLD * E + 1e-3f) * E), (S32)(g - g0),
               h * HF, cd, nc, FCAND, thr);
        }
    }
    S32 l[32];
    float z[NCH][32];
    int m = 0;
    for (int j = 0; j < nc; j++) {
      S64 q[2 * FOLD];
      for (int a = 0; a < FOLD; a++)
        q[2 * a] = 2 * (w - (g0 + cd[j].g) * U - a * 2 * HF - cd[j].s), q[2 * a + 1] = q[2 * a] + (cd[j].up ? -1 : 1);
      float zz[NCH];
      if (!(l[m] = best(id, n, q, 2 * FOLD, FV, zz))) continue;
      for (int k = 0; k < n; k++) z[k][m] = zz[k];
      m++;
    }
    if (m)
      for (int k = 0; k < n; k++) offer(c[id[k]], l, z[k], m, FV, FK, FRV);
  }

  // The channels' last pair of blocks into the sums of their cross spectra, what the lags leave of one
  // against another's audio: the greatest correlations' lags into its pool
  void cross() {
    int id[NCH], n = 0;
    for (int k = 0; k < NCH; k++)
      if (c[k].used && c[k].g == now) id[n++] = k;
    if (n < 2) return;
    const S64 q = c[id[0]].npr - 1;
    if (q < 0 || q <= xq) return;
    xq = q;
    for (int k = 0; k < n; k++) {
      const Ch& Z = c[id[k]];
      LpV a = lp_all(0.0f), b = a;
      for (int f = 0; f < FN / LP_W; f++) {
        const LpI x = ldi(Z.sp[q % NPR] + f * LP_W), y = ldi(Z.sr1 + f * LP_W);
        a += flt(madd(x, x)), b += flt(madd(y, y));
      }
      xeu[id[k]] = xeu[id[k]] * XLAM + lp_sum(a), xer[id[k]] = xer[id[k]] * XLAM + lp_sum(b);
    }
    for (int kd = 0; kd < n; kd++) {  // (d the source)
      const int d = id[kd];
      const S32* const s = c[d].sp[q % NPR];
      for (int f = 0; f < FN / LP_W; f++) tn[f] = turned(ldi(s + f * LP_W));
      for (int kc = 0; kc < n; kc++) {
        const int e = id[kc];
        if (e == d) continue;
        LpV *const R = xr[e][d], *const I = xi[e][d];
        for (int f = 0; f < FN / LP_W; f++) {
          const LpI y = ldi(c[e].sr1 + f * LP_W);
          R[f] = R[f] * XLAM + flt(madd(y, ldi(s + f * LP_W))), I[f] = I[f] * XLAM + flt(madd(y, tn[f]));
        }
      }
    }
    const S64 w = now * GF - XWIN - 64;
    if (w < 2 * XHI) return;
    for (int kc = 0; kc < n; kc++) {
      const int e = id[kc];
      Ch& Z = c[e];
      float br[XM];
      int bd[XM], bl[XM], nb = 0, nw = 0;
      if (!(xer[e] > 0.0f)) continue;
      for (int kd = 0; kd < n; kd++) {
        const int d = id[kd];
        if (e == d || !(xeu[d] > 0.0f)) continue;
        memcpy(vr, xr[e][d], FN * sizeof(float)), memcpy(vi, xi[e][d], FN * sizeof(float));
        inv<FN>();
        const float* const y = (const float*)vr;
        const float g = 1.0f / sqrtf(xer[e] * xeu[d]);
        for (int l = d < e ? XLO0 : XLO1; l < XHI; l++) {
          const float v = fabsf(y[l & (FN - 1)]) * g;
          if (!(v > XRV) || (nb == XM && v <= br[XM - 1])) continue;
          if (v < fabsf(y[(l - 1) & (FN - 1)]) * g || v < fabsf(y[(l + 1) & (FN - 1)]) * g) continue;  // (a peak)
          int j = nb < XM ? nb++ : XM - 1;
          while (j > 0 && br[j - 1] < v) br[j] = br[j - 1], bd[j] = bd[j - 1], bl[j] = bl[j - 1], j--;
          br[j] = v, bd[j] = d, bl[j] = l;
        }
      }
      for (int j = 0; j < nb && nw < XK; j++) {  // (to the nearest sample)
        float zb = 0.0f;
        S32 lb = 0;
        for (S32 l = 2 * bl[j] - 1; l <= 2 * bl[j] + 1; l++) {
          float z = 0.0f;
          for (int k = 0; k < XWIN; k += 2048)
            z += dot(Z.er + ((w + k) & (RN - 1)), c[bd[j]].x + ((w + k - l) & (LN - 1)));
          if (fabsf(z) > fabsf(zb)) zb = z, lb = l;
        }
        if (!has(Z, bd[j], lb) && enter(Z, bd[j], lb, br[j] * XB)) nw++;
      }
    }
  }

  // --- a group
  // The group of 8 slots from slot t on of channel ch begins, its subbands with samples those of m:
  // the channel's audio up to it (none where it had no samples), a search where it's time (a group
  // later than any before it, of the channels at it: an extension pass's are behind the core's, and
  // have their lags from the memory), and what its lags' audio is there
  void begin(int ch, S64 t, U32 m) {
    close();
    const S64 g = t >> 3;
    Ch& Z = c[ch];
    if (!tab) tables(), gm = g - 1, tsr = g - (SLOW - 2) * SHOP, tfar = g, xq = -1;
    if (!Z.used) Z.used = 1, Z.g = g, whole(Z, false);
    if (g - Z.g > LN / GF) {
      Z.g = g - LN / GF, Z.live = 0, whole(Z, true);
      memset(Z.ox, 0, sizeof Z.ox), memset(Z.od, 0, sizeof Z.od), memset(Z.oy, 0, sizeof Z.oy),
          memset(Z.oz, 0, sizeof Z.oz), Z.ny = 0;
    }
    while (Z.g < g) push(Z);
    now = Z.g, ts = t, cur = ch + 1, cb = -1;
    if (now > gm) {
      gm = now;
      int n = 0;
      for (int k = 0; k < NCH; k++) n += c[k].used && c[k].g == now;
      // (the searches' interval, in halves)
      const int iv = (n >= 4 ? 2 : n == 3 ? 3 : n == 2 ? 4 : 6) * (gn > GBO * gs ? 1 : SLOW);
      if (2 * (now - tsr) >= SHOP * iv) tsr = now, search();
      if (2 * (now - tfar) >= FHOP * iv) tfar = now, far();
      cross();
    }
    if (now % MHOP == 0) recall(Z);
    if (now % DHOP == 0) sift(Z);
    memset(u, 0, sizeof u);
    np = Z.np, ay = 0;
    rest();
    if (np > 8) prepare<12>(Z, m);
    else if (np > 4) prepare<8>(Z, m);
    else if (np) prepare<4>(Z, m);
  }
  // (the pairs of blocks before the channel's group, as if it had had them)
  static void whole(Ch& Z, bool more) {
    const S64 h = Z.g * GH, a = h < HN + FN ? 0 : (h - HN - FN) / (2 * HN) + 1,
              b = h < HF + FF ? 0 : (h - HF - FF) / (2 * HF) + 1;
    Z.npr = more && Z.npr > a ? Z.npr : a, Z.nfp = more && Z.nfp > b ? Z.nfp : b;
  }
  // M's inverse, negated (8 subbands' at once), its rows by subband: swept, two pivots at a time
  template <int N>
  static void solve(LpV (*M)[N], float* o) {
    for (int k = 0; k < N; k += 2) {
      const LpV a = M[k][k], b = M[k + 1][k], d = M[k + 1][k + 1], g = 1.0f / (a * d - b * b);
      const LpV ia = d * g, ib = -b * g, id = a * g;
      LpV s[N], t[N], S[N], T[N];
      for (int i = 0; i < k; i++) s[i] = M[k][i], t[i] = M[k + 1][i];
      for (int i = k + 2; i < N; i++) s[i] = M[i][k], t[i] = M[i][k + 1];
      for (int i = 0; i < N; i++)
        if (i < k || i > k + 1) S[i] = s[i] * ia + t[i] * ib, T[i] = s[i] * ib + t[i] * id;
      for (int i = 0; i < k; i++) {
        const LpV g0 = S[i], g1 = T[i];
        for (int j = 0; j <= i; j++) M[i][j] = M[i][j] - g0 * s[j] - g1 * t[j];
      }
      for (int i = k + 2; i < N; i++) {
        const LpV g0 = S[i], g1 = T[i];
        for (int j = 0; j < k; j++) M[i][j] = M[i][j] - g0 * s[j] - g1 * t[j];
        for (int j = k + 2; j <= i; j++) M[i][j] = M[i][j] - g0 * s[j] - g1 * t[j];
      }
      for (int i = 0; i < k; i++) M[k][i] = S[i], M[k + 1][i] = T[i];
      for (int i = k + 2; i < N; i++) M[i][k] = S[i], M[i][k + 1] = T[i];
      M[k][k] = -ia, M[k + 1][k] = -ib, M[k + 1][k + 1] = -id;
    }
    enum { W = N > 8 ? 16 : 8 };
    for (int i = 0; i < N; i++)
      for (int h = 0; h < N; h += 8) {
        const int n = N - h < 8 ? N - h : 8;
        LpV r[8];
        for (int j = 0; j < n; j++) r[j] = h + j <= i ? M[i][h + j] : M[h + j][i];
        if (n > 4) lp_turn_to(r, o + W * i + h, N * W);
        else lp_turn4_to(r, o + W * i + h, N * W);
      }
  }
  template <int N>
  void prepare(Ch& Z, U32 m) {
    enum { W = N > 8 ? 16 : 8 };
    const S64 f = now * GF;
    LpV pt[N][4][8];
    for (int k = 0; k < np; k++) {
      const Ch& s = c[Z.sr[k]];
      if (s.g < now) memset(p[k], 0, sizeof p[k]);
      else if (Z.L[k] < 1024) ana(s.xs + ((f - Z.L[k]) & (RN - 1)), p[k]);
      else ana(s.x + ((f - Z.L[k]) & (LN - 1)), p[k]);
      const LpV g = lp_all(Z.L[k] < 1024 ? 1.0f : 0.125f);
      for (int b = 0; b < NSUB; b++) p[k][b] *= m >> b & 1 ? g : lp_all(0.0f);
      for (int v = 0; v < 4; v++) {
        for (int q = 0; q < 8; q++) pt[k][v][q] = p[k][8 * v + q];
        lp_turn(pt[k][v]);
      }
    }
    for (int k = np; k < N; k++) memset(p[k], 0, sizeof p[k]), memset(pt[k], 0, sizeof pt[k]);
    // (the lags' products over the group, and the subbands' normal equations: the past's of the two
    // either side, decayed, and LOC times this group's of the 6 under it; the slower's of its own
    // and LOC2 times; their inverses; and the past's sums with the group's)
    for (int i = 0, ij = 0; i < N; ij += ++i)
      for (int v = 0; v < 4; v++) {
        const LpV *const r = pt[i][v], r0 = r[0], r1 = r[1], r2 = r[2], r3 = r[3], r4 = r[4], r5 = r[5], r6 = r[6],
                         r7 = r[7];
        for (int j = 0; j <= i; j++) {
          const LpV* const t = pt[j][v];
          lp_st(AC[ij + j] + BZ + 8 * v,
                r0 * t[0] + r1 * t[1] + r2 * t[2] + r3 * t[3] + r4 * t[4] + r5 * t[5] + r6 * t[6] + r7 * t[7]);
        }
      }
    const LpV tiny = lp_all(1e-9f);  // (no denormals)
    for (int v = 0; v < 4; v++) {
      LpV M[N][N], M2[N][N];
      for (int i = 0, ij = 0; i < N; i++) {
        for (int j = 0; j <= i; j++, ij++) {
          const float* const A = AC[ij] + BZ + 8 * v;
          float *const a1 = Z.A1[ij] + 8 * v, *const a2 = Z.A2[ij] + 8 * v;
          const LpV t = lp_ld(A - 1) + lp_ld(A - 2), l = t + lp_ld(A - 3) + lp_ld(A - 4) + lp_ld(A - 5) + lp_ld(A - 6);
          const LpV s = lp_ld(A), w = t + s + lp_ld(A + 1) + lp_ld(A + 2), x = lp_ld(a1), y = lp_ld(a2);
          M[i][j] = x + LOC * l, M2[i][j] = y + LOC2 * l;
          lp_st(a1, x * GAMB + w + tiny), lp_st(a2, y * GAM2 + s + tiny);
        }
        M[i][i] += RIDGE, M2[i][i] += RIDGE2;
      }
      solve<N>(M, mi + 8 * v * N * W), solve<N>(M2, m2 + 8 * v * N * W);
      LpV r[8];
      for (int h = 0; h < N; h += 8) {
        for (int i = 0; i < 8; i++) r[i] = h + i < N ? lp_ld(AC[at2(h + i, h + i)] + BZ + 8 * v) : lp_all(0.0f);
        lp_turn_to(r, pp[8 * v] + h, PW);
      }
    }
    // (the lagged audio's level at each sample: the lags' mean square, smoothed over the subbands and
    // slots either side by 1/4, 1/2, 1/4; its class by half an octave)
    LpV e[NSUB + 2];
    const float in = 1.0f / (16 * np);
    for (int b = 0; b < NSUB; b++) {
      LpV s = p[0][b] * p[0][b];
      for (int k = 1; k < np; k++) s += p[k][b] * p[k][b];
      e[1 + b] = s * in;
    }
    e[0] = e[1], e[NSUB + 1] = e[NSUB];
    for (int b = 0; b < NSUB; b++) {
      const LpV h = e[b] + 2.0f * e[b + 1] + e[b + 2];
      const LpV s = LP_MIX(h, h, 0, 0, 1, 2, 3, 4, 5, 6) + 2.0f * h + LP_MIX(h, h, 1, 2, 3, 4, 5, 6, 7, 7);
      LpI k = ((LpI)s >> 22) - 250;
      k = k < 0 ? k & 0 : k, k = k > KL - 1 ? (k & 0) + (KL - 1) : k;
      memcpy(lv[b], &k, sizeof k);
    }
    memset(cn, 0, sizeof cn), memset(ce, 0, sizeof ce), memset(ge, 0, sizeof ge), memset(uy, 0, sizeof uy);
  }
  // (the samples' errors and gradients none yet)
  INLINE void rest() {
    lp_st(he, lp_all(0.0f)), lp_st(hg, lp_all(0.0f));
    if (!np) lp_st(hs, lp_all(0.0f));
  }
  // subband b's samples are next: the lags' weights there, the prediction, its class
  void band(int b) {
    if (np > 8) bend<12>(), cb = b, bnd<12>();
    else if (np > 4) bend<8>(), cb = b, bnd<8>();
    else if (np) bend<4>(), cb = b, bnd<4>();
    else took(), cb = b;
    rest();
  }
  INLINE void took() {  // (the subband's errors, within 6)
    if (cb >= 0) u[cb] = lp_max(lp_min(lp_ld(he), lp_all(6.0f)), lp_all(-6.0f));
  }
  // a fit's: its weights w and prediction (the inverse m, the sums s and C times l), and w times the sums
  template <int N, int H>
  INLINE LpV fit(const float* m, const float* s, const LpV* C, float l, LpV* w, float& q) const {
    LpV B[H];
    float t[PW];
    for (int h = 0; h < H; h++)
      B[h] = -(lp_ld(s + 8 * h) + l * C[h]), lp_st(t + 8 * h, B[h]), w[h] = lp_ld(m + 8 * h) * t[0];
    for (int k = 1; k < N; k++)
      for (int h = 0; h < H; h++) w[h] += lp_ld(m + 8 * H * k + 8 * h) * t[k];
    LpV z = w[0] * B[0];
    for (int h = 1; h < H; h++) z += w[h] * B[h];
    q = -lp_sum(z);
    for (int h = 0; h < H; h++) lp_st(t + 8 * h, w[h]);
    LpV y = p[0][cb] * t[0];
    for (int k = 1; k < N; k++) y += p[k][cb] * t[k];
    return y;
  }
  template <int N>
  void bnd() {
    enum { H = N > 8 ? 2 : 1 };
    const int b = cb;
    const Ch& Z = c[cur - 1];
    LpV C[H], w[H], v[H];
    float q1, q2;
    for (int h = 0; h < H; h++) {
      const float* const s = cn[BZ + b] + 8 * h;
      C[h] = lp_ld(s - PW) + lp_ld(s - 2 * PW) + lp_ld(s - 3 * PW) + lp_ld(s - 4 * PW) + lp_ld(s - 5 * PW) +
             lp_ld(s - 6 * PW);
    }
    const float* const D = ce + BZ + b;
    const float d = D[-1] + D[-2] + D[-3] + D[-4] + D[-5] + D[-6], E = Z.E1[b] + 4.0f + LOC * d,
                E2 = Z.E2[b] + 4.0f + LOC2 * d;
    y1 = fit<N, H>(mi + N * 8 * H * b, Z.B1[b], C, LOC, w, q1),
    y2 = fit<N, H>(m2 + N * 8 * H * b, Z.B2[b], C, LOC2, v, q2);
    q1 /= E, q2 /= E2, q1 = q1 > q2 ? q1 : q2;
    // (the class by the squared correlation the better fit has: past 0.05, 0.1, 0.2, 0.3, 0.45, 0.6, 0.75)
    cl = (q1 >= 0.0025f) + (q1 >= 0.01f) + (q1 >= 0.04f) + (q1 >= 0.09f) + (q1 >= 0.2025f) + (q1 >= 0.36f) +
         (q1 >= 0.5625f);
    const St& s = Z.st[b][cl];
    for (int h = 0; h < H; h++) lp_st(wc + 8 * h, w[h] * s.gf + v[h] * s.gs);
    y0 = y1 * s.gf + y2 * s.gs, lgb = s.g;
    lp_st(hy, y0 * (cl ? s.g : 0.0f));
    const float* const F = Z.fb[cl];
    const S32* const l = lv[b];
    lp_st(hs, LpV{F[l[0]], F[l[1]], F[l[2]], F[l[3]], F[l[4]], F[l[5]], F[l[6]], F[l[7]]} * (cl ? s.r : 1.0f));
  }
  template <int N>
  void bend() {  // (the subband's sums)
    enum { H = N > 8 ? 2 : 1 };
    if (cb < 0) return;
    took();
    const int b = cb;
    const LpV v = u[b], q = lp_max(lp_min(v, lp_all(4.0f)), lp_all(-4.0f)), y = y0 * lgb;
    LpV r[8];
    for (int h = 0; h < 8 * H; h += 8) {
      for (int k = 0; k < 8; k++) r[k] = h + k < N ? p[h + k][b] * q : lp_all(0.0f);
      lp_st(cn[BZ + b] + h, lp_sums(r));
    }
    const LpV a = lp_abs(v) + 0.05f, d = lp_abs(v - y) + 0.05f;
    const LpV t = lp_hadd(lp_hadd(a * a, d * d), lp_hadd(q * y0, y0 * y0));
    const float q0 = t[0] + t[4], q1 = t[1] + t[5], qn = t[2] + t[6], qd = t[3] + t[7];
    ce[BZ + b] = lp_sum(q * q);
    if (cl) uy[b] = y, ay = 1;
    if (cl) {  // (what each lag's term is worth: the squared error without it less that with it)
      const LpV e = q - y;
      for (int h = 0; h < 8 * H; h += 8) {
        const LpV w = lp_ld(wc + h) * lgb;
        for (int k = 0; k < 8; k++) r[k] = h + k < N ? p[h + k][b] * e : lp_all(0.0f);
        lp_st(ge + h, lp_ld(ge + h) + w * (2.0f * lp_sums(r) + w * lp_ld(pp[b] + h)));
      }
      gn += q0 - q1;
    }
    Ch& Z = c[cur - 1];
    {
      St& x = Z.st[b][cl];
      const LpV h = lp_hadd(lp_hadd(y1 * y1, y1 * y2), lp_hadd(y2 * y2, y1 * q));
      x.ff = x.ff * SHM + h[0] + h[4] + 1e-20f, x.fs = x.fs * SHM + h[1] + h[5] + 1e-20f,
      x.ss = x.ss * SHM + h[2] + h[6] + 1e-20f;
      x.fe = x.fe * SHM + h[3] + h[7] + 1e-20f, x.se = x.se * SHM + lp_sum(y2 * q) + 1e-20f;
      const float A = x.ff + GPR, B = x.ss + GPR, C = x.fs, U = x.fe + 0.5f * GPR, V = x.se + 0.5f * GPR,
                  D = 1.0f / (A * B - C * C);
      const float gf = (U * B - V * C) * D, gs = (V * A - U * C) * D;
      x.gf = gf < -0.5f ? -0.5f : gf > 1.5f ? 1.5f : gf, x.gs = gs < -0.5f ? -0.5f : gs > 1.5f ? 1.5f : gs;
    }
    St& s = Z.st[b][cl];
    s.n = s.n * SHL8 + qn + 1e-20f, s.d = s.d * SHL8 + qd + 1e-20f;
    s.m0 = s.m0 * 0.88163f + 0.014796f * q0, s.m1 = s.m1 * 0.88163f + 0.014796f * q1;
    const float g = (s.n + 16.0f) / (s.d + 16.0f), o = sqrtf(s.m1 / s.m0);
    s.g = g < 0.0f ? 0.0f : g > 1.2f ? 1.2f : g, s.r = o < 0.25f ? 0.25f : o > 1.5f ? 1.5f : o;
    // (the scale's factors, by the gradient of the price in its log)
    alignas(32) float f1[LP_W];
    lp_st(f1, 1.0f - ETB * lp_max(lp_min(lp_ld(hg), lp_all(1.0f)), lp_all(-4.0f)));
    float* const F = Z.fb[cl];
    for (int k = 0; k < 8; k++) {
      float& f = F[lv[b][k]];
      f *= f1[k], f = f < 0.125f ? 0.125f : f > 8.0f ? 8.0f : f;
    }
  }
  // the group's end: its sums into the past's, its errors into the audio
  void close() {
    if (!cur) return;
    Ch& Z = c[cur - 1];
    if (np > 8) bend<12>();
    else if (np > 4) bend<8>();
    else if (np) bend<4>();
    else took();
    LpV s = lp_all(0.0f);
    for (int b = 0; b < NSUB; b++) {
      const LpV q = lp_max(lp_min(u[b], lp_all(4.0f)), lp_all(-4.0f));
      s += q * q;
    }
    const float e = lp_sum(s);
    Z.EL = Z.EL * GE + e;
    gn *= GD, gs = gs * GD + e;
    if (np) {
      const LpV tiny = lp_all(1e-9f);
      for (int b = 0; b < NSUB; b++)
        for (int h = 0; h < np; h += 8) {
          const float* const s = cn[BZ + b] + h;
          float *const b1 = Z.B1[b] + h, *const b2 = Z.B2[b] + h;
          const LpV t = lp_ld(s);
          lp_st(b1,
                lp_ld(b1) * GAMB + (lp_ld(s - 2 * PW) + lp_ld(s - PW) + t + lp_ld(s + PW) + lp_ld(s + 2 * PW)) + tiny);
          lp_st(b2, lp_ld(b2) * GAM2 + t + tiny);
        }
      for (int b = 0; b < NSUB; b += 8) {
        const float* const s = ce + BZ + b;
        lp_st(Z.E1 + b,
              lp_ld(Z.E1 + b) * GAMB + (lp_ld(s - 2) + lp_ld(s - 1) + lp_ld(s) + lp_ld(s + 1) + lp_ld(s + 2)) + tiny);
        lp_st(Z.E2 + b, lp_ld(Z.E2 + b) * GAM2 + lp_ld(s) + tiny);
      }
      for (int k = 0; k < np; k++) Z.NL[k] = Z.NL[k] * GE + ge[k];
    }
    if (e > 0.0f) syn(u, Z.ox, Z.od), Z.live = 1, Z.lt = Z.g;
    if (ay) syn(uy, Z.oy, Z.oz), Z.ny = 2;
    push(Z);
    cur = 0;
  }

  // --- a sample, the q-th of the subband's 8 at hand: its correction, in the scales of the model
  // without it, and the scale's factor, 0 where there are no lags
  INLINE bool at(int ch, S64 t) const { return cur == ch + 1 && ts == t; }
  INLINE float shift(int q) const { return hy[q]; }
  INLINE float scale(int q) const { return hs[q]; }
  // its error e in the scales of the model without it; and g the gradient of its price in the scale's log
  INLINE void learn(int q, double e) { he[q] = (float)e; }
  INLINE void learn_scale(int q, double g) { hg[q] = (float)g; }
};
