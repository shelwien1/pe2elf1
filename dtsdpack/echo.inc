// echo.inc -- the samples' long filter: what a subband's prediction errors, and the other channels'
// there, leave of themselves over the next third of a second (rooms' reverberation, held notes):
// normalized least mean squares, in 16-bit integers. The near lags' part at every group of 8 slots;
// the far lags' in blocks of B slots by transforms of 2 B (overlap-save), 8 subbands at once: their
// weights, most of the filter, are touched once a block, and an operation does a whole bin's work.

struct Echo {
  // the steps by the lag l, each MU / (1 + (l + 1/2) / TAU): the subband's own, NFO times as much in the
  // first 16 lags, the other channels' (C), those of the subbands beside (A); the far lags' times MUF
  static constexpr float MU = 2.6517e-4f, TAU = 104.0f, NFO = 2.0f, MUC = 0.000236f, TAUC = 58.0f;
  static constexpr float MUA = 1.7678e-4f, TAUA = 16.0f, MUF = 0.674f;
  // their normalization, PN and KP times the powers (KPB by the bin); their part by the weights' own
  // energies, IPA, at most IPC times the profile's, every IPS blocks
  static constexpr float PN = 2.83f, KP = 2.3f, KPB = 3.6f, IPA = 0.3f, IPC = 6.4f;
  static constexpr int IPS = 4;
  // the errors' limits, for the steps and kept; the gains' sums' memories (the near ones', the far ones',
  // the bins'), what they begin with, the bins' weight of 1 and greatest gain
  static constexpr float CE = 3.4f, CX = 9.8f, GD = 0.9974f, GDF = 0.9785f, GDB = 0.997f, G0 = 8.0f, G0F = 8.0f;
  static constexpr float GLK = 30.0f, GKM = 3.0f;
  // the first slot of a stream it is there from, and the first the far lags' part is: before those there
  // is next to nothing to learn, and a stream of a few frames would only touch their pages
  static constexpr int NS = 128, FS = 256;
  enum {
    B = 64,                    // the near lags, and the far lags' blocks' slots, and a transform's bins
    P = 7,                     // the far lags' parts, B lags each
    FR = P + 1,                // the transforms kept a row (a power of 2)
    KT = B * (P + 1),          // the lags in all
    KA = 32,                   // a subband beside's
    KB = 160,                  // the slots an extension pass's channel may be behind
    KO = 2 * B + B + KB + 16,  // the slots a row keeps before the group's as it is moved back
    RN = 1024, GN = RN / 8,    // the rows' slots; their groups of 8
    SE = NSUB / 8              // the sets of 8 subbands
  };
  // the errors in the square root of their scale's units times 2^ex, 16 bits, a row a channel and
  // subband (a row of 0s below the first, one above the last), and their squares' sums by 8
  alignas(64) S16 x[NCH][NSUB + 2][RN];
  float pw[NCH][NSUB + 2][GN + 8];
  S8 ex[NCH][NSUB + 2];
  S64 lg[NCH][NSUB + 2];                 // (the slot past its last group with any, 0 none yet)
  // the rows' transforms, of 2 B slots each B, by set: a bin's FR in a ring, 8 subbands' real and
  // imaginary parts in turn, 13 bits; the sums of the squares of the last P; the units' exponents;
  // the slot past the last one's; the mean squares over their slots
  struct Row {
    alignas(64) S16 X[B][FR][16];
    alignas(32) S32 ps[B][8];
    alignas(32) float e[FR][8], mx[FR][8];  // (mx their greatest value)
    S64 end;
    S8 xe[8];
  } rw[NCH][SE];
  bool rn[NCH][SE];  // (whether they are there)
  // a channel's set's far part: the weights in 2^-15, a bin's P parts in turn; the block's first slot,
  // its sources, the last transforms' ends it took; the steps; the sources' gains' sums and half the
  // energies of their predictions; the predictions' transform with the sources' gains, the bins'
  // gains' sums, in the order of their frequencies; the steps' powers by bin; the far part's of the
  // near steps' normalization, and the near lags' sums over the block
  struct Set {
    alignas(64) S16 W[NCH][B][P][16];
    alignas(32) float M[NCH][P][8], gn[NCH][8], gd[NCH][8], dy[NCH][8];
    alignas(32) float y[B][2][8], bn[B][8], bd[B][8], pk[B][8];
  } st[NCH][SE];
  // (what every group asks of it, apart: a set's pages, and its groups' below, are not touched before it
  // has sources, fs's)
  struct Head {
    alignas(32) float sf[8], sn[8], iv[8];
    S64 T, se[NCH];
    U32 fs;
    int blk, ini;
  } hd[NCH][SE];
  // a channel's subband's near part, the oldest lag first, the weights in 2^-16
  struct Near {
    alignas(64) S16 a[8];                // the last group's errors, for the steps yet to be made, by their
    float gm;                            // greatest, 0 none, and its first slot
    int ini;
    S64 t;
    alignas(32) float gn[16], gd[16];    // the sources' gains' sums (NCH the subbands beside)
    alignas(32) float m[NCH + 1][4];     // the steps by 16 lags
    alignas(64) S16 wa[2 * KA];          // (the subband below's, the one above's)
    alignas(64) S16 w[NCH][B];
  } nr[NCH][NSUB];
  // the block's groups: the far part's predictions with their gains and without, in the units; the
  // errors, over the units: what the raw predictions leave, what the near ones with their gains do
  struct Gr {
    float yg[8], yr[8], e[8], e1[8];
  };
  alignas(64) Gr gr[NCH][NSUB][B / 8];
  alignas(64) float po[4], pc[4], pa[8], fo[P], fc[P];  // the steps' profiles, near and far
  LpV w1[16][6], om[B][2];               // the transforms' factors
  U8 fq[B];                              // the bins' places by their frequencies
  // the slots: the stream's first; the rows' first, the last group's; each channel's last group, the slots
  // known of every channel as it was coded, and as the one before it was
  S64 tb, t0, tn, tc[NCH], kn[NCH][NCH], kp[NCH];
  bool up;  // (whether tb is known)
  // the group: its first slot, the channel's one before it, its place in the rows, its channel (1
  // more, 0 none), the subband (-1 none), its sources, whether it has a sample yet, its block's group
  S64 ts, tp;
  int pos, cur, cb, ns, src[NCH + 1], any, bi;
  // the 8 samples at hand: the prediction, in the units; the own first lags' weights; one over the
  // units (0 without a sample); the error; the error kept; the group's own part of the prediction
  alignas(64) float hy[LP_W];
  float wl[2 * LP_W], hi[LP_W], he[LP_W], hx[LP_W], wo[LP_W];
  // what is next, on its way from the memory meanwhile, a few lines a sample: the subband above's near
  // part; the next block's weights and rows: runs of lines, lines a sample
  const char* npf;
  struct Run {
    const char* p;
    int n;
  } run[NCH + 3];
  int nrun, irun, rate, ncnt, lcnt, chn;  // (the group's samples so far, the last one's; the channels)
  LpV ys[NCH + 1];                       // the near sources' parts, and their gains
  float g[NCH + 1], sx;                  // (the steps' sum by the squares)

  static INLINE float pow2(int e) {
    const S32 k = (e + 127) << 23;
    float f;
    memcpy(&f, &k, sizeof f);
    return f;
  }
  static INLINE LpI round(LpV v) { return __builtin_convertvector(v + (v < 0.0f ? lp_all(-0.5f) : lp_all(0.5f)), LpI); }
  static INLINE float fmin(float a, float b) { return a < b ? a : b; }
  static INLINE LpV cut(LpV v, float m) { return lp_max(lp_min(v, lp_all(m)), lp_all(-m)); }
  static INLINE LpV flt(LpI a) { return __builtin_convertvector(a, LpV); }
  typedef S32 LpIu __attribute__((vector_size(32), aligned(1), may_alias));
  static INLINE LpI ldi(const void* p) { return *(const LpIu*)p; }
  static INLINE void sti(void* p, LpI v) { *(LpIu*)p = v; }
  static INLINE LpV lds(const S16* p) {  // (8 of 16 bits)
#ifdef DTSD_AVX2
    return (LpV)_mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)p)));
#else
    LpV v;
    for (int k = 0; k < 8; k++) v[k] = (float)p[k];
    return v;
#endif
  }
  // --- pairs of 16 bits, a real part under an imaginary one
  static INLINE LpI pair(LpV r, LpV i) { return (round(r) & 0xffff) | (round(i) << 16); }
  static INLINE LpV re(LpI a) { return flt((a << 16) >> 16); }
  static INLINE LpV im(LpI a) { return flt(a >> 16); }
#ifdef DTSD_AVX2
  static INLINE LpI madd(LpI a, LpI b) { return (LpI)_mm256_madd_epi16((__m256i)a, (__m256i)b); }
  static INLINE LpI swap(LpI a) {
    const S64 h = 0x0d0c0f0e09080b0all, l = 0x0504070601000302ll;
    return (LpI)_mm256_shuffle_epi8((__m256i)a, _mm256_set_epi64x(h, l, h, l));
  }
  static INLINE LpI conj(LpI a) { return (LpI)_mm256_sign_epi16((__m256i)a, _mm256_set1_epi32((S32)0xffff0001)); }
  static INLINE LpI halves(LpI r, LpI i, LpI d, LpI u) {  // (the sums r >> d and i >> d, u 16 - d, as pairs)
    return (LpI)_mm256_blend_epi16(_mm256_srav_epi32((__m256i)r, (__m256i)d), _mm256_sllv_epi32((__m256i)i, (__m256i)u),
                                   0xaa);
  }
  // w and x's products by m's, in 2^-15, added
  static INLINE LpI step(LpI w, LpI x, LpI m) {
    return (LpI)_mm256_adds_epi16((__m256i)w, _mm256_mulhrs_epi16((__m256i)x, (__m256i)m));
  }
#else
  static INLINE LpI madd(LpI a, LpI b) {
    LpI v;
    for (int k = 0; k < 8; k++) v[k] = (S32)(S16)a[k] * (S32)(S16)b[k] + (a[k] >> 16) * (b[k] >> 16);
    return v;
  }
  static INLINE LpI swap(LpI a) { return ((a >> 16) & 0xffff) | (a << 16); }
  static INLINE LpI conj(LpI a) { return (a & 0xffff) | (-(a >> 16) << 16); }
  static INLINE LpI halves(LpI r, LpI i, LpI d, LpI u) { return ((r >> d) & 0xffff) | ((i << u) & (LpI{0} - 65536)); }
  static INLINE LpI step(LpI w, LpI x, LpI m) {
    S16 a[16], b[16], c[16];
    memcpy(a, &w, sizeof a), memcpy(b, &x, sizeof b), memcpy(c, &m, sizeof c);
    for (int k = 0; k < 16; k++) {
      const S32 s = a[k] + (((S32)b[k] * c[k] + 16384) >> 15);
      a[k] = (S16)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
    memcpy(&w, a, sizeof a);
    return w;
  }
#endif

  // --- the transforms: of 2 B real values, at the odd multiples of a half bin, by a complex one of B
  void tables() {
    double hc[7], hs[7];  // (the angles pi, pi / 2, ... pi / 64, by halves; the last a turn's 128th)
    double qc = 0.0, qs = 1.0;
    hc[0] = 0.0, hs[0] = 1.0;  // (pi / 2)
    for (int k = 1; k < 7; k++) hc[k] = qc = sqrt((1.0 + qc) * 0.5), hs[k] = qs = qs / (2.0 * qc);
    double c[256], s[256];  // (of 2 pi n / 256: hc[6]'s is pi / 128)
    for (int n = 0; n < 256; n++) {
      double a = 1.0, b = 0.0;
      for (int k = 0; k < 7; k++)
        if (n >> k & 1) {
          const double t = a * hc[6 - k] - b * hs[6 - k];
          b = b * hc[6 - k] + a * hs[6 - k], a = t;
        }
      c[n] = n & 128 ? -a : a, s[n] = n & 128 ? -b : b;
    }
    for (int n = 0; n < B; n++) om[n][0] = lp_all((float)c[n]), om[n][1] = lp_all((float)s[n]);
    for (int k = 0; k < 16; k++)
      for (int m = 1; m < 4; m++)
        w1[k][2 * m - 2] = lp_all((float)c[4 * m * k]), w1[k][2 * m - 1] = lp_all((float)s[4 * m * k]);
    // (the bin at m 16 + 4 k + l is j = m + 4 (k + 4 l)'s, the frequency 2 j, or its mirror 127 - 2 j)
    for (int m = 0; m < 4; m++)
      for (int k = 0; k < 4; k++)
        for (int l = 0; l < 4; l++) {
          const int j = m + 4 * (k + 4 * l), f = 2 * j;
          fq[f < B ? f : 2 * B - 1 - f] = (U8)(16 * m + 4 * k + l);
        }
  }
  void fwd(LpV* r, LpV* i) const {
    for (int k = 0; k < 16; k++) {
      lp_f4(r[k], i[k], r[k + 16], i[k + 16], r[k + 32], i[k + 32], r[k + 48], i[k + 48]);
      for (int m = 1; m < 4; m++) lp_mul(r[k + 16 * m], i[k + 16 * m], w1[k][2 * m - 2], w1[k][2 * m - 1]);
    }
    for (int m = 0; m < B; m += 16) lp_f16(r + m, i + m);
  }
  void inv(LpV* r, LpV* i) const {
    for (int m = 0; m < B; m += 16) lp_i16(r + m, i + m);
    for (int k = 0; k < 16; k++) {
      for (int m = 1; m < 4; m++) lp_mulc(r[k + 16 * m], i[k + 16 * m], w1[k][2 * m - 2], w1[k][2 * m - 1]);
      lp_i4(r[k], i[k], r[k + 16], i[k + 16], r[k + 32], i[k + 32], r[k + 48], i[k + 48]);
    }
  }
  // the transform of B zeros and v's B after them, to r and i
  void late(const LpV* v, LpV* r, LpV* i) const {
    for (int n = 0; n < B; n++) r[n] = -v[n] * om[n][1], i[n] = -v[n] * om[n][0];
    fwd(r, i);
  }
  // r and i's last B values, to o, times f
  void last(LpV* r, LpV* i, float f, LpV* o) const {
    inv(r, i);
    const LpV g = lp_all(f * (-1.0f / B));
    for (int n = 0; n < B; n++) o[n] = (i[n] * om[n][0] + r[n] * om[n][1]) * g;
  }

  // --- the near part
#ifdef DTSD_AVX2
  static INLINE LpI lanes(const __m256i* a) {  // (the sums of the lanes of each of a's 8)
    const __m256i b0 = _mm256_hadd_epi32(_mm256_hadd_epi32(a[0], a[1]), _mm256_hadd_epi32(a[2], a[3]));
    const __m256i b1 = _mm256_hadd_epi32(_mm256_hadd_epi32(a[4], a[5]), _mm256_hadd_epi32(a[6], a[7]));
    return (LpI)_mm256_add_epi32(_mm256_permute2x128_si256(b0, b1, 0x20), _mm256_permute2x128_si256(b0, b1, 0x31));
  }
#endif
  // the sums of w's n weights by x's from place 0, 1, ... 7 on
  static INLINE LpI dot8(const S16* w, const S16* x, int n) {
#ifdef DTSD_AVX2
    __m256i a[8];
    for (int q = 0; q < 8; q++) a[q] = _mm256_setzero_si256();
    for (int k = 0; k < n; k += 16) {
      const __m256i v = _mm256_load_si256((const __m256i*)(w + k));
      for (int q = 0; q < 8; q++)
        a[q] = _mm256_add_epi32(a[q], _mm256_madd_epi16(v, _mm256_loadu_si256((const __m256i*)(x + k + q))));
    }
    return lanes(a);
#else
    LpI y;
    for (int q = 0; q < 8; q++) {
      U32 s = 0;
      for (int k = 0; k < n; k++) s += (U32)((S32)w[k] * x[k + q]);
      y[q] = (S32)s;
    }
    return y;
#endif
  }
  // w's n steps along x's from place 0, 1, ... 7 on by a's, and by m's times f, 16 at a time
  static INLINE void step8(S16* w, const S16* x, int n, const S16* a, const float* m, float f) {
    S32 M[4];
    for (int j = 0; j < 4; j++) M[j] = (S32)(fmin(m[j] * f, 32767.0f) + 0.5f);
#ifdef DTSD_AVX2
    __m256i v[8];
    for (int q = 0; q < 8; q++) v[q] = _mm256_set1_epi16(a[q]);
    for (int k = 0; k < n; k += 16) {
      __m256i s = _mm256_mulhrs_epi16(v[0], _mm256_loadu_si256((const __m256i*)(x + k)));
      for (int q = 1; q < 8; q++)
        s = _mm256_add_epi16(s, _mm256_mulhrs_epi16(v[q], _mm256_loadu_si256((const __m256i*)(x + k + q))));
      s = _mm256_mulhrs_epi16(s, _mm256_set1_epi16((S16)M[k >> 4]));
      _mm256_store_si256((__m256i*)(w + k), _mm256_adds_epi16(_mm256_load_si256((const __m256i*)(w + k)), s));
    }
#else
    for (int k = 0; k < n; k++) {
      S32 s = 0;
      for (int q = 0; q < 8; q++) s += ((S32)a[q] * x[k + q] + 16384) >> 15;
      s = w[k] + ((s * (S16)M[k >> 4] + 16384) >> 15);
      w[k] = (S16)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
#endif
  }
  // (the same where x's last u weren't known yet)
  static void step8u(S16* w, const S16* x, int n, const S16* a, const float* m, float f, S64 u) {
    alignas(32) S16 z[B + 16];
    if (u >= n + 8) return;
    memcpy(z, x, (size_t)(n + 8 - u) * sizeof(S16)), memset(z + n + 8 - u, 0, (size_t)u * sizeof(S16));
    step8(w, z, n, a, m, f);
  }
  // the sum of the squares of w's 16
  static INLINE float sq16(const S16* w) {
    U32 s = 0;
    for (int k = 0; k < 16; k += 2) s += ((U32)((S32)w[k] * w[k]) + (U32)((S32)w[k + 1] * w[k + 1])) >> 4;
    return (float)s;
  }

  // the steps' profile at the 16 lags from l on
  static INLINE float at16(float mu, float tau, int l) { return mu / (1.0f + ((float)l + 8.5f) / tau); }
  // the rows from slot t on anew
  void anew(S64 t) {
    if (po[0] > 0.0f) {
      memset(x, 0, sizeof x), memset(pw, 0, sizeof pw), memset(lg, 0, sizeof lg);
      for (int c = 0; c < NCH; c++)
        for (int k = 0; k < SE; k++) rn[c][k] = false, hd[c][k].fs = 0, hd[c][k].T = -(S64)RN;
    } else {
      tables();
      for (int j = 0; j < 4; j++) po[j] = at16(MU, TAU, 48 - 16 * j), pc[j] = at16(MUC, TAUC, 48 - 16 * j);
      po[3] *= NFO;
      for (int j = 0; j < 4; j++) pa[j] = at16(MUA, TAUA, 16 - 16 * (j & 1));
      for (int p = 0; p < P; p++) {
        fo[p] = fc[p] = 0.0f;
        for (int j = 0; j < 4; j++)
          fo[p] += at16(MU, TAU, B * (p + 1) + 16 * j) * 0.25f, fc[p] += at16(MUC, TAUC, B * (p + 1) + 16 * j) * 0.25f;
      }
    }
    for (int c = 0; c < NCH; c++) tc[c] = -(S64)RN;
    t0 = t - KO, tn = t;
  }
  // channel ch's group of 8 slots from t on is next: 0s in every row in those no channel had yet
  void begin(int ch, S64 t) {
    close();
    if (!up) up = true, tb = t;
    if (t < tb + NS && t >= tb) return;
    if (!(po[0] > 0.0f) || t % 8 != tn % 8 || t >= tn + KT || t < tn - KB) anew(t);
    while (tn < t) {
      tn += 8;
      if (tn - t0 + 8 > RN) {
        const int d = (int)(tn - t0) - KO;
        for (int c = 0; c < NCH; c++)
          for (int b = 1; b <= NSUB; b++)
            if (lg[c][b]) {
              memmove(x[c][b], x[c][b] + d, KO * sizeof(S16));
              memmove(pw[c][b], pw[c][b] + d / 8, KO / 8 * sizeof(float));
            }
        t0 += d;
      }
      const int p = (int)(tn - t0);
      for (int c = 0; c < NCH; c++)
        for (int b = 1; b <= NSUB; b++)
          if (lg[c][b]) memset(x[c][b] + p, 0, 8 * sizeof(S16)), pw[c][b][p >> 3] = 0.0f;
    }
    if (ch + 1 > chn) chn = ch + 1;
    lcnt = ncnt, ncnt = 0, next(ch, t);
    ts = t, pos = (int)(t - t0), cur = ch + 1, cb = -1;
    tp = tc[ch], tc[ch] = t;
    for (int s = 0; s < NCH; s++) kp[s] = kn[ch][s], kn[ch][s] = tc[s] + 8;
  }
  void close() {
    if (cur) done();
    cur = 0;
  }

  // --- the far part
  // channel s's rows' transforms of set k up to slot T, as far as they are known: whether any is there
  bool rows(int s, int k, S64 T) {
    Row& R = rw[s][k];
    S64 l = 0;
    for (int j = 0; j < 8; j++) l = lg[s][8 * k + j + 1] > l ? lg[s][8 * k + j + 1] : l;
    if (!l || l <= T - KT) return rn[s][k] = false;
    const S64 u = tc[s] + 8;
    const S64 E = u < T && u >= T - KB ? T - ((T - u + B - 1) & ~(S64)(B - 1)) : T;
    if (!rn[s][k] || E - R.end > KT) {
      memset(R.X, 0, sizeof R.X), memset(R.ps, 0, sizeof R.ps);
      memset(R.e, 0, sizeof R.e), memset(R.mx, 0, sizeof R.mx);
      rn[s][k] = true, R.end = E - KT;
      for (int j = 0; j < 8; j++) R.xe[j] = ex[s][8 * k + j + 1];
    }
    while (R.end < E) {
      R.end += B;
      for (int j = 0; j < 8; j++)
        if (R.xe[j] != ex[s][8 * k + j + 1]) rescale(R, j, ex[s][8 * k + j + 1]);
      LpV r[B], i[B], q = lp_all(0.0f);
      const S64 a = R.end - 2 * B - t0;
      const int f = (int)(R.end >> 6) & (FR - 1), o = (f + 1) & (FR - 1);
      for (int n = 0; n < B; n += 8) {
        LpV h[8], v[8];
        for (int j = 0; j < 8; j++) {
          const S16* const X = x[s][8 * k + j + 1] + a + n;
          const bool z = lg[s][8 * k + j + 1] <= R.end - 2 * B;
          h[j] = z || a + n < 0 ? lp_all(0.0f) : lds(X), v[j] = z || a + n + B < 0 ? lp_all(0.0f) : lds(X + B);
        }
        lp_turn(h), lp_turn(v);
        for (int j = 0; j < 8; j++) {
          q += h[j] * h[j] + v[j] * v[j];
          r[n + j] = h[j], i[n + j] = -v[j], lp_mul(r[n + j], i[n + j], om[n + j][0], om[n + j][1]);
        }
      }
      fwd(r, i);
      const LpV c = lp_all(1.0f / 128.0f);
      LpV top = lp_all(0.0f);
      for (int n = 0; n < B; n++) {
        const LpV a = cut(r[n] * c, 4095.0f), b = cut(i[n] * c, 4095.0f);
        const LpI v = pair(a, b), w = ldi(R.X[n][o]);
        top = lp_max(top, lp_max(lp_abs(a), lp_abs(b)));
        sti(R.X[n][f], v), sti(R.ps[n], ldi(R.ps[n]) + madd(v, v) - madd(w, w));
      }
      lp_st(R.mx[f], top);
      LpV e;
      for (int j = 0; j < 8; j++) e[j] = pow2(-2 * R.xe[j]);
      lp_st(R.e[f], q * e);
    }
    return true;
  }
  // (lane j's units' exponent changed to e)
  static void rescale(Row& R, int j, int e) {
    const float f = pow2(e - R.xe[j]);
    for (int n = 0; n < B; n++) {
      S32 t = 0;
      for (int k = 0; k < FR; k++)
        for (int h = 0; h < 2; h++) {
          S16& v = R.X[n][k][2 * j + h];
          const float u = (float)v * f, w = u < -4095.0f ? -4095.0f : u > 4095.0f ? 4095.0f : u;
          v = (S16)(w + (w < 0.0f ? -0.5f : 0.5f));
        }
      const int o = (int)((R.end >> 6) & (FR - 1));  // (the slot of the one to come)
      for (int k = 0; k < FR; k++)
        if (k != o) t += (S32)R.X[n][k][2 * j] * R.X[n][k][2 * j] + (S32)R.X[n][k][2 * j + 1] * R.X[n][k][2 * j + 1];
      R.ps[n][j] = t;
    }
    for (int k = 0; k < FR; k++) R.mx[k][j] = fmin(R.mx[k][j] * f, 4095.0f);
    R.xe[j] = (S8)e;
  }
  // channel c's set k's block from slot T on: the steps by the last one's errors, and the predictions
  void block(int c, int k, S64 T) {
    Head& H = hd[c][k];
    U32 on = 0;
    for (int s = 0; s < NCH && T >= tb + FS; s++) on |= (U32)rows(s, k, T) << s;
    if (on && H.fs && H.T == T - B) learnt(c, k, H.fs & on);
    H.T = T, H.fs = on;
    for (int j = 0; j < 8; j++) H.sf[j] = H.sn[j] = H.iv[j] = 0.0f;
    if (!on) return;
    Set& S = st[c][k];
    if (!H.ini) {
      H.ini = 1;
      for (int s = 0; s < NCH; s++)
        for (int j = 0; j < 8; j++) {
          S.gn[s][j] = S.gd[s][j] = G0F;
          for (int p = 0; p < P; p++) S.M[s][p][j] = s == c ? fo[p] : fc[p];
        }
    }
    if (!((((T >> 6) + c) & (IPS - 1)))) steps(c, k, on);
    LpV yr[B], yi[B], zr[B], zi[B], P2[B], sf = lp_all(0.0f), o[B], v[B];
    const LpV z0 = lp_all(0.0f);
    for (int n = 0; n < B; n++) yr[n] = yi[n] = zr[n] = zi[n] = P2[n] = z0;
    for (int s = 0; s < NCH; s++) {
      if (!(on >> s & 1)) continue;
      const Row& R = rw[s][k];
      H.se[s] = R.end;
      const int f = (int)(R.end >> 6);
      int fp[P];
      for (int p = 0; p < P; p++) fp[p] = (f - p) & (FR - 1);
      LpV u, u2, m = z0, a = lp_ld(S.gn[s]) / lp_ld(S.gd[s]), d = z0;
      for (int j = 0; j < 8; j++) u[j] = pow2(-8 - R.xe[j]), u2[j] = pow2(14 - 2 * R.xe[j]);  // (2^-15 2^7)
      a = lp_max(lp_min(a, lp_all(1.0f)), z0);
      for (int p = 0; p < P; p++) m += lp_ld(S.M[s][p]), sf += lp_ld(S.M[s][p]) * lp_ld(R.e[fp[p]]);
      m *= u2 * (MUF / P);
      const LpV ag = a * u;
      for (int n = 0; n < B; n++) {
        LpI g = LpI{0}, h = LpI{0};
        for (int p = 0; p < P; p++) {
          const LpI X = ldi(R.X[n][fp[p]]), W = ldi(S.W[s][n][p]);
          g += madd(X, conj(W)), h += madd(X, swap(W));
        }
        const LpV gr = flt(g), gi = flt(h), br = gr * u, bi = gi * u;
        yr[n] += br, yi[n] += bi, zr[n] += gr * ag, zi[n] += gi * ag, d += br * br + bi * bi;
        P2[n] += flt(ldi(R.ps[n])) * m;
      }
      lp_st(S.dy[s], d * (0.5f / B));
    }
    lp_st(H.sf, sf * (0.5f * MUF));
    // the bins' gains, by their neighbours' sums
    LpV bn[B + 4], bd[B + 4];
    for (int n = 0; n < B; n++) bn[n + 2] = lp_ld(S.bn[n]), bd[n + 2] = lp_ld(S.bd[n]);
    bn[1] = bn[2], bn[0] = bn[3], bn[B + 2] = bn[B + 1], bn[B + 3] = bn[B];
    bd[1] = bd[2], bd[0] = bd[3], bd[B + 2] = bd[B + 1], bd[B + 3] = bd[B];
    for (int n = 0; n < B; n++) {
      const int q = fq[n];
      const LpV a = 3.0f * bn[n + 2] + 2.0f * (bn[n + 1] + bn[n + 3]) + (bn[n] + bn[n + 4]) + GLK;
      const LpV b = 3.0f * bd[n + 2] + 2.0f * (bd[n + 1] + bd[n + 3]) + (bd[n] + bd[n + 4]) + GLK;
      const LpV h = lp_max(lp_min(a / b, lp_all(GKM)), z0);
      lp_st(S.y[q][0], zr[q]), lp_st(S.y[q][1], zi[q]), lp_st(S.pk[q], P2[q] * 0.5f);
      zr[q] *= h, zi[q] *= h;
    }
    last(yr, yi, 1.0f, o), last(zr, zi, 1.0f, v);
    for (int n = 0; n < B; n += 8) {
      lp_turn(o + n), lp_turn(v + n);
      for (int j = 0; j < 8; j++) {
        Gr& G = gr[c][8 * k + j][n >> 3];
        lp_st(G.yg, v[n + j]), lp_st(G.yr, o[n + j]), lp_st(G.e, z0), lp_st(G.e1, z0);
      }
    }
  }
  // the last block's errors: the gains' sums, the weights' steps
  void learnt(int c, int k, U32 fs) {
    Set& S = st[c][k];
    Head& H = hd[c][k];
    LpV e[B], e1[B], r[B], i[B];
    for (int n = 0; n < B; n += 8) {
      for (int j = 0; j < 8; j++) {
        const Gr& G = gr[c][8 * k + j][n >> 3];
        e[n + j] = lp_ld(G.e), e1[n + j] = lp_ld(G.e1);
      }
      lp_turn(e + n), lp_turn(e1 + n);
    }
    const LpV iv = lp_ld(H.iv) * (1.0f / B);
    late(e1, r, i);
    for (int n = 0; n < B; n++) {
      const int q = fq[n];
      const LpV a = lp_ld(S.y[q][0]), b = lp_ld(S.y[q][1]);
      lp_st(S.bn[n], lp_ld(S.bn[n]) * GDB + (a * r[q] + b * i[q]) * (1.0f / B) + 1e-20f);
      lp_st(S.bd[n], lp_ld(S.bd[n]) * GDB + (a * a + b * b) * iv * (0.5f / B) + 1e-20f);
    }
    late(e, r, i);
    // (the normalization by bin: the near lags' power, and the far lags' at it)
    LpV top = lp_all(0.0f), dn[B];
    const LpV nn = PN + iv * lp_ld(H.sn) * (KP / 8.0f), kb = iv * KPB;
    for (int n = 0; n < B; n++) {
      dn[n] = nn + kb * lp_ld(S.pk[n]);
      const LpV q = 1.0f / dn[n];
      r[n] *= q, i[n] *= q, top = lp_max(top, lp_max(lp_abs(r[n]), lp_abs(i[n])));
    }
    const LpV es = top > 1e-20f ? 32000.0f / top : lp_all(0.0f), se = top * (1.0f / 32000.0f);
    LpI E[B], F[B];  // (the errors' transform, and -i times it: the products' imaginary parts by madd())
    for (int n = 0; n < B; n++) {
      const LpV a = r[n] * es, b = i[n] * es;
      E[n] = pair(a, b), F[n] = pair(b, -a);
    }
    for (int s = 0; s < NCH; s++) {
      const Row& R = rw[s][k];
      if (!(fs >> s & 1) || R.end - H.se[s] > B || R.end < H.se[s]) continue;
      const int f = (int)(H.se[s] >> 6);
      int fp[P];
      LpI M[P];
      // (the products as pairs of 16 bits: by the rows' greatest value, twice 32000 times it at most)
      LpV u, tx = lp_all(1.0f);
      LpI sd, su;
      for (int p = 0; p < P; p++) fp[p] = (f - p) & (FR - 1), tx = lp_max(tx, lp_ld(R.mx[fp[p]]) + 0.5f);
      for (int j = 0; j < 8; j++)
        sd[j] = 33 - __builtin_clz((U32)tx[j]), su[j] = 16 - sd[j], u[j] = pow2(sd[j] - R.xe[j]);
      for (int p = 0; p < P; p++) {
        // (the pairs are the products in 2^sd 2^7 of theirs, the weights in 2^-15, the steps in 2^-15)
        const LpI m = round(lp_min(lp_ld(S.M[s][p]) * se * u * (MUF * 137438953472.0f), lp_all(32767.0f)));  // (2^37)
        M[p] = m | (m << 16);
      }
      LpV h = lp_all(0.0f);
      for (int n = 0; n < B; n++) {
        LpI t = LpI{0};
        for (int p = 0; p < P; p++) {
          const LpI X = ldi(R.X[n][fp[p]]), G = halves(madd(X, E[n]), madd(X, F[n]), sd, su), W = ldi(S.W[s][n][p]);
          t += madd(G, W) >> 3;
          sti(S.W[s][n][p], step(W, G, M[p]));
        }
        h += flt(t) * dn[n];
      }
      const LpV d = lp_ld(S.dy[s]) * iv;
      lp_st(S.gn[s], lp_ld(S.gn[s]) * GDF + h * se * u * (0.03125f / B) + d);  // (2^3 2^7 2^-15)
      lp_st(S.gd[s], lp_ld(S.gd[s]) * GDF + d + 1e-9f);
    }
    if (H.blk++ & 1) return;
    // every second block one of the parts kept to its own B lags
    const int p = (H.blk >> 1) % P;
    for (int s = 0; s < NCH; s++) {
      if (!(fs >> s & 1)) continue;
      for (int n = 0; n < B; n++) {
        const LpI W = ldi(S.W[s][n][p]);
        r[n] = re(W), i[n] = im(W);
      }
      inv(r, i);
      const LpV q = lp_all(1.0f / B);
      for (int n = 0; n < B; n++) {
        const LpV a = (r[n] * om[n][0] - i[n] * om[n][1]) * q;
        r[n] = a * om[n][0], i[n] = -a * om[n][1];
      }
      fwd(r, i);
      for (int n = 0; n < B; n++) sti(S.W[s][n][p], pair(cut(r[n], 32767.0f), cut(i[n], 32767.0f)));
    }
  }
  // the steps of channel c's set k, near and far, by the profiles and the weights' energy there, for
  // the sources of mask fs
  void steps(int c, int k, U32 fs) {
    Set& S = st[c][k];
    LpV ef[NCH][P], tw = lp_all(0.0f);
    float en[8][NCH + 1][4], tn = 0.0f, tf = 0.0f;
    for (int s = 0; s < NCH; s++) {
      if (!(fs >> s & 1)) continue;
      for (int p = 0; p < P; p++) ef[s][p] = lp_all(0.0f);
      for (int n = 0; n < B; n++)
        for (int p = 0; p < P; p++) {
          const LpI W = ldi(S.W[s][n][p]);
          ef[s][p] += flt(madd(W, W));
        }
      // (16 lags' sum of squares, in the near weights' units, 2^-32 and by sq16()'s 16)
      for (int p = 0; p < P; p++)
        ef[s][p] *= 4.0f / 16.0f / 4.0f / B, tw += 4.0f * ef[s][p], tf += 4.0f * (s == c ? fo[p] : fc[p]);
      for (int j = 0; j < 4; j++) tn += s == c ? po[j] : pc[j];
    }
    for (int j = 0; j < 4; j++) tn += pa[j];
    for (int j = 0; j < 8; j++) {
      const Near& N = nr[c][8 * k + j];
      if (!N.ini) continue;
      for (int s = 0; s <= NCH; s++)
        for (int h = 0; h < 4; h++) {
          if (s < NCH && !(fs >> s & 1)) continue;
          en[j][s][h] = sq16(s < NCH ? N.w[s] + 16 * h : N.wa + 16 * h), tw[j] += en[j][s][h];
        }
    }
    const LpV r = tw > 0.0f ? (tn + tf) / tw : lp_all(0.0f);
    for (int s = 0; s < NCH; s++) {
      if (!(fs >> s & 1)) continue;
      for (int p = 0; p < P; p++) {
        const float q = s == c ? fo[p] : fc[p];
        const LpV v = q * (1.0f - IPA) + lp_min(ef[s][p] * r, lp_all(q * IPC)) * IPA;
        lp_st(S.M[s][p], tw > 0.0f ? v : lp_all(q));
      }
    }
    for (int j = 0; j < 8; j++) {
      Near& N = nr[c][8 * k + j];
      if (!N.ini || !(tw[j] > 0.0f)) continue;
      for (int s = 0; s <= NCH; s++) {
        if (s < NCH && !(fs >> s & 1)) continue;
        const float* const q = s == NCH ? pa : s == c ? po : pc;
        for (int h = 0; h < 4; h++) N.m[s][h] = q[h] * (1.0f - IPA) + fmin(en[j][s][h] * r[j], q[h] * IPC) * IPA;
      }
    }
  }

  static INLINE void ahead(const void* p) {
#ifdef DTSD_AVX2
    _mm_prefetch((const char*)p, _MM_HINT_T1);
#endif
  }
  INLINE void pump(int q) {
    for (int k = 0; k < 3; k++) ahead(npf + 64 * (3 * q + k));
    if (irun < nrun) {
      Run& r = run[irun];
      for (int k = 0; k < rate; k++) ahead(r.p + 64 * k);
      r.p += 64 * rate, r.n -= rate, irun += r.n <= 0;
    }
  }
  // the block after channel c's group at slot t: the next channel's then, or the first one's of the next group
  void next(int c, S64 t) {
    nrun = irun = 0;
    int k = -1;
    if (c + 1 < chn) c++;
    else c = 0, t += 8;
    for (int j = 0; j < SE; j++)
      if (!(((t >> 3) + 2 * j) & 7)) k = j;
    if (k < 0) return;
    if (!hd[c][k].fs) return;
    const Set& F = st[c][k];
    int n = 0, m = 0;
    for (int s = 0; s < NCH; s++)
      if (hd[c][k].fs >> s & 1) {
        run[nrun++] = {(const char*)F.W[s], (int)(sizeof F.W[s] / 64)}, n += (int)(sizeof F.W[s] / 64);
      }
    run[nrun++] = {(const char*)F.M, (int)((sizeof F - offsetof(Set, M)) / 64)}, n += run[nrun - 1].n;
    m = lcnt > 64 ? lcnt - lcnt / 8 : 56;
    rate = n / m + 1;
  }
  // subband b's samples are next: the last group's near steps there, the prediction
  void band(int b) {
    if (!cur) return;
    done();
    cb = b, any = 0;
    const int c = cur - 1, k = b >> 3, G = (int)(((ts >> 3) + 2 * k) & 7);
    Near& S = nr[c][b];
    Head& F = hd[c][k];
    if (!S.ini) {
      S.ini = 1;
      for (int s = 0; s < 16; s++) S.gn[s] = S.gd[s] = G0;
      for (int s = 0; s < NCH; s++) memcpy(S.m[s], s == c ? po : pc, sizeof S.m[s]);
      memcpy(S.m[NCH], pa, sizeof S.m[NCH]);
    }
    if (F.T != ts - 8 * G) block(c, k, ts - 8 * G);
    bi = G;
    ns = 0;
    for (int s = 0; s < NCH; s++)
      if (lg[s][b + 1] > ts - B) src[ns++] = s;
    if (lg[c][b] > ts - KA || lg[c][b + 2] > ts - KA) src[ns++] = NCH;
    // (the last group's place, where it was the channel's last and the rows still have all its lags)
    const int p0 = S.gm > 0.0f && S.t == tp && tp - t0 >= B ? (int)(tp - t0) : 0;
    const float f = S.gm * 17184062000.0f;  // (2^46 / 4095)
    LpV t = lp_all(0.0f), h = F.fs ? lp_ld(gr[c][b][G].yg) : t;
    lp_st(hi, t), lp_st(he, t), lp_st(hx, t), lp_st(wo, t);
    float ta = 0.0f;
    g[c] = 0.0f;
    for (int i = 0; i < ns; i++) {
      const int s = src[i];
      LpV y;
      if (s < NCH) {
        const int e = ex[s][b + 1], z = tc[s] >= ts && s != c;
        const S16* const r = x[s][b + 1] - B + z;
        if (p0) {
          const S64 u = s == c ? 0 : tp + 8 - kp[s];
          if (u <= 0) step8(S.w[s], r + p0, B, S.a, S.m[s], f * pow2(-e));
          else step8u(S.w[s], r + p0, B, S.a, S.m[s], f * pow2(-e), u);
        }
        y = flt(dot8(S.w[s], r + pos, B)) * pow2(-16 - e);
        const float* const p = pw[s][b + 1] + (pos - B) / 8;
        for (int j = 0; j < 4; j++) ta += (p[2 * j] + p[2 * j + 1]) * S.m[s][j];
      } else {
        const S16 *const r0 = x[c][b] - KA + 1, *const r1 = x[c][b + 2] - KA;
        const float* const m = S.m[NCH];
        const int e0 = ex[c][b], e1 = ex[c][b + 2];
        if (p0)
          step8(S.wa, r0 + p0, KA, S.a, m, f * pow2(-e0)), step8u(S.wa + KA, r1 + p0, KA, S.a, m + 2, f * pow2(-e1), 8);
        y = flt(dot8(S.wa, r0 + pos, KA)) * pow2(-16 - e0) + flt(dot8(S.wa + KA, r1 + pos, KA)) * pow2(-16 - e1);
        const float *const p = pw[c][b] + pos / 8 - KA / 8 + 1, *const q = pw[c][b + 2] + pos / 8 - KA / 8;
        for (int j = 0; j < 2; j++) ta += (p[2 * j] + p[2 * j + 1]) * m[j] + (q[2 * j] + q[2 * j + 1]) * m[j + 2];
      }
      const float a = S.gn[s] / S.gd[s];
      g[s] = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
      ys[s] = y, h += y * g[s];
    }
    F.sn[b & 7] += ta;
    S.gm = 0.0f, sx = ta + F.sf[b & 7];
    lp_st(hy, h);
    // (the own first lags' weights, lag l's at wl[8 + l], 0s before them)
    lp_st(wl, t), lp_st(wl + 8, LP_MIX(lds(S.w[c] + B - 8) * (1.0f / 65536.0f), t, 8, 7, 6, 5, 4, 3, 2, 1));
    const int b1 = b + 1 < NSUB ? b + 1 : b;
    npf = (const char*)&nr[c][b1], ncnt += 8;
    if (!hd[c][b1 >> 3].fs) return;
    const char* const q = (const char*)&gr[c][b1][(int)(((ts >> 3) + 2 * (b1 >> 3)) & 7)];
    ahead(q), ahead(q + 64);
  }
  // the q-th sample's prediction, in its scale's units, is one over their square root
  INLINE float at(int q, float is) {
    if (!cur) return 0.0f;
    pump(q);
    return (hy[q] + g[cur - 1] * wo[q]) * is;
  }
  // (the 8's, as the first of them has them)
  INLINE LpV see(LpV is) const { return cur ? (lp_ld(hy) + lp_ld(wo) * g[cur - 1]) * is : lp_all(0.0f); }
  // its error without the filter, e0, and with what else is taken off it, e1; r the units' square root, is 1 / r
  INLINE void learn(int q, float e0, float e1, float r, float is) {
    if (!cur) return;
    const float x = (e0 < -CX ? -CX : e0 > CX ? CX : e0) * r;
    hx[q] = x;
    lp_st(wo, lp_ld(wo) + x * lp_ld(wl + 8 - q));  // (its part in the group's next ones)
    he[q] = e1 < -CE ? -CE : e1 > CE ? CE : e1, hi[q] = is, any = 1;
  }
  void done() {
    const int c = cur - 1, b = cb;
    cb = -1;
    if (b < 0 || !any) return;
    Near& S = nr[c][b];
    // the errors into the row, by a lower power of 2 where they'd not fit, a higher where all are small
    {
      S16* const X = x[c][b + 1];
      const LpV e = lp_ld(hx);
      const float top = lp_top(lp_abs(e));
      int E = lg[c][b + 1] ? ex[c][b + 1] : 20, m = 0;
      while (top * pow2(E) > 32000.0f) {
        E--;
        for (int k = 0; k < RN; k++) X[k] = (S16)((X[k] + 1) >> 1);
      }
      const LpI k = round(e * pow2(E));
      for (int q = 0; q < 8; q++) X[pos + q] = (S16)k[q];
      pw[c][b + 1][pos >> 3] = lp_sum(e * e);
      if (!(((ts >> 3) + b) & 63)) {
        for (int j = 0; j < RN; j++) m |= X[j] < 0 ? -X[j] : X[j];
        for (; m && m < 8192 && E < 20; m *= 2) {
          E++;
          for (int j = 0; j < RN; j++) X[j] = (S16)(X[j] * 2);
        }
      }
      ex[c][b + 1] = (S8)E, lg[c][b + 1] = ts + 8;
    }
    Head& F = hd[c][b >> 3];
    if (!ns && !F.fs) return;
    // the gains' sums, the errors for the steps
    const LpV is = lp_ld(hi);
    LpV y = F.fs ? lp_ld(gr[c][b][bi].yr) * is : lp_all(0.0f);
    for (int i = 0; i < ns; i++) {
      LpV& z = ys[src[i]];
      if (src[i] == c) z += lp_ld(wo);
      z *= is, y += z;
    }
    const LpV d = is > 0.0f ? lp_ld(he) - y : lp_all(0.0f), a = d * is / (PN + KP * sx * (is * is));
    for (int i = 0; i < ns; i++) {
      const int s = src[i];
      const LpV z = ys[s];
      S.gn[s] = S.gn[s] * GD + lp_sum(z * (d + z)), S.gd[s] = S.gd[s] * GD + lp_sum(z * z) + 1e-9f;
    }
    if (F.fs) {
      Gr& G = gr[c][b][bi];
      const LpV yg = (lp_ld(hy) - lp_ld(G.yg) + lp_ld(wo) * g[c]) * is;  // (the near part's, with its gains)
      lp_st(G.e, d * is), lp_st(G.e1, (lp_ld(he) - yg) * is), F.iv[b & 7] += lp_sum(is * is);
    }
    const float gm = lp_top(lp_abs(a));
    if (!(gm > 1e-20f)) return;
    const LpI A = round(a * (4095.0f / gm));
    for (int q = 0; q < 8; q++) S.a[q] = (S16)A[q];
    S.gm = gm, S.t = ts;
  }
};
