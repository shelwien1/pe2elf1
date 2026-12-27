// lattice.inc -- what an earlier DTS encoder's steps have left in the samples (since format 263). In a stream made from
// another one's decoded sound, its bank's slots the other's again, a sample was one of the other's values and a little
// noise: a multiple of its step, by the scale factor and ABITS its block of 16 slots had there. An index in smaller
// steps is then one of a few, about those multiples. Which step a block had isn't known, but learned: 8 ABITS by 8
// scale factors about the stream's own, or none of them, each weighed first by what the blocks before were, then by how
// well its multiples fit the block's values so far; and a sample's masses go by each one's factors, by those weights.
// Few streams are such. A probe of 32 slots of a subband at a time tells whether it has such steps, and where their
// blocks begin.
struct Lattice {
  // the ABITS, 1 to NQ, are rows, the scale factors, SF7's from D0 before the stream's own on, their lanes; the
  // magnitudes there are; a block's slots; a probe's; the greatest ABITS served
  enum { NQ = 8, D0 = -3, UM = 72, NB = 16, PL = 32, AB = 10 };
  // a value's share off the multiples; the noise's deviation, of a step and of the decoder's units
  static constexpr float FL = 0.001f, SG = 0.02f, SN = 0.2f;
  // a block's ABITS: as the block's before, as at the stream's own ABITS there, any; those means' memory; the scale
  // factors' and what each has had from the first
  static constexpr float KL = 0.45f, KA = 0.54f, KU = 0.01f, LA = 0.92f, LD = 0.999f, H0 = 0.02f;
  // a probe's evidence, in halvings: the greatest there is, what switches a subband on, what the places' sums leave a
  // probe; what a subband has saved: at first, at most, what those beside it are tried on, for how many slots not again
  static constexpr float EC = 12.0f, ON = 14.0f, PD = 0.995f, G0 = 16.0f, GM = 32.0f, GT = 8.0f;
  enum { TT = 8192 };
  struct Sub {  // a subband's block
    LpV w[NQ];  // the weights
    float w0;   // (none's)
    float l[NQ + 1], a[AB + 1][NQ + 1];  // the last block's, by ABITS (none's first); their means by the stream's own
    float u[PL], st[PL];                 // its values so far, their steps
    int n, ab, k7, pa;  // how many; the stream's ABITS and scale factor (as SF7's); the ABITS its weights began by
    S64 bn;             // its number
  } sub[NCH][NSUB], *s;
  LpV pd[NQ];  // how often each has been, in all subbands
  // at the group of 8 at hand: the factor each gives a magnitude; the steps' lengths, in the decoder's units
  LpV f[NQ][UM], len[NQ];
  float step;
  int band, hi;
  // at the sample: the factors all together give the magnitudes, what each one's take back
  float W[UM];
  LpV iz[NQ];
  U32 on;          // the subbands served
  float gn[NSUB];  // what that has saved of late
  int ph;          // where the blocks begin, of 16 slots
  float pe[NB];    // the evidence for each
  float ev[NSUB];  // the evidence for each subband
  S64 tr[NSUB];    // when it may be tried again
  LpV lg[NQ][PL];  // (a probe's factors' logarithms)
  struct Probe {
    int c, b, n;  // the channel, the subband, the groups had
    S64 t;        // the first slot
    bool again;   // (whether the last one makes its subband worth another)
    int k7[4], hi[4];
    float st[4];
    int u[PL];
  } pr;

  static INLINE LpV tail(LpV x) { return 1.0f / (1.0f + Cls::ex(lp_max(lp_min(x, lp_all(40.0f)), lp_all(-40.0f)))); }
  static float qs(int a) { return (float)LOSSY_QUANT[a + 1] * (1.0f / 4194304.0f); }
  // the greatest multiple of a's quantizer
  static float top(int a) {
    static const float T[NQ] = {1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f};
    return T[a];
  }
  // the noise's scale's inverse (a logistic's) at the step st
  static float noise(float st) { return 1.0f / (0.551328895f * sqrtf(SG * SG + SN * SN / (st * st))); }
  // the steps about the scale factor k
  void lengths(int k) {
    LpV v;
    for (int i = 0; i < 8; i++) v[i] = (float)SF7[clip(k + D0 + i, 0, 124)];
    for (int a = 0; a < NQ; a++) len[a] = v * qs(a);
  }
  // the factor of the magnitude u by steps r (1 / ir) times the stream's own, m their greatest multiple; 1 of those
  // under mn
  static INLINE LpV fac(float u, LpV r, LpV ir, float m, float ig, float mn) {
    const LpV k = __builtin_convertvector(__builtin_convertvector(lp_min(u * ir + 0.5f, lp_all(m + 0.5f)), LpI), LpV);
    const LpV e = FL + r * tail((lp_abs(u - k * r) - 0.5f) * ig);
    return r < lp_all(mn) ? lp_all(1.0f) : e;
  }
  void factors(float st, float mn) {
    const float is = 1.0f / st, ig = noise(st);
    for (int a = 0; a < NQ; a++) {
      const LpV r = len[a] * is, ir = 1.0f / r;
      for (int u = 0; u <= hi; u++) f[a][u] = fac((float)u, r, ir, top(a), ig, mn);
    }
  }
  S64 block(S64 t) const { return ((t + NB - ph) >> 4) + 1; }
  // the weights a block of s begins with, by its values so far
  void prior() {
    const float* const h = s->a[s->ab];
    float sl = 0.0f, sh = 0.0f;
    for (int q = 0; q <= NQ; q++) sl += s->l[q], sh += h[q];
    const float kl = sl > 0.0f ? KL / sl : 0.0f, ka = KA / (sh + (NQ + 1) * H0),
                ku = (sl > 0.0f ? KU : KU + KL) * (1.0f / (NQ + 1));
    auto p = [&](int q) { return s->l[q] * kl + (h[q] + H0) * ka + ku; };
    float t = s->w0 = p(0);
    s->pa = s->ab;
    for (int a = 0; a < NQ; a++) {
      const LpV d = pd[a] + H0;
      LpV w = d * (p(a + 1) / lp_sum(d));
      for (int i = 0; i < s->n; i++) {
        const LpV r = len[a] / s->st[i];
        w *= fac(s->u[i], r, 1.0f / r, top(a), noise(s->st[i]), 1.0f);
      }
      s->w[a] = w, t += lp_sum(w);
    }
    if (s->n) {
      const float i = 1.0f / t;
      s->w0 *= i;
      for (LpV& w : s->w) w = lp_max(w * i, lp_all(1e-9f));
    }
  }
  // the 8 samples from slot t on of channel c's subband b: its ABITS, its scale factor's index in SF7, its step, its
  // greatest magnitude
  void begin(int c, int b, S64 t, int ab, int k7, float st, int mx) {
    s = &sub[c][b], band = b, step = st, hi = mx;
    lengths(k7), factors(st, 1.0f);
    const bool nw = s->ab != ab || s->k7 != k7;
    s->ab = ab, s->k7 = k7;
    if (nw && s->bn == block(t)) prior();
  }
  // the sample at slot t
  INLINE void at(S64 t) {
    const S64 n = block(t);
    if (s->bn == n) return;
    if (s->bn) {  // (the last block's weights are what it was)
      float* const h = s->a[s->pa];
      s->l[0] = s->w0;
      for (int a = 0; a < NQ; a++) pd[a] = pd[a] * LD + s->w[a], s->l[a + 1] = lp_sum(s->w[a]);
      for (int q = 0; q <= NQ; q++) h[q] = h[q] * LA + s->l[q];
    }
    s->bn = n, s->n = 0;
    prior();
  }
  // the masses m of the magnitudes 0 to hi: W
  void weigh(const float* m) {
    float t = 0.0f;
    for (int u = 0; u <= hi; u++) t += m[u];
    LpV v[NQ];
    for (int a = 0; a < NQ; a++) {
      LpV z = lp_all(1e-12f * t + 1e-30f);
      for (int u = 0; u <= hi; u++) z += f[a][u] * m[u];
      iz[a] = t / z, v[a] = s->w[a] * iz[a];
    }
    for (int u = 0; u <= hi; u++) {
      LpV z = v[0] * f[0][u];
      for (int a = 1; a < NQ; a++) z += v[a] * f[a][u];
      W[u] = s->w0 + lp_sum(z) + 1e-9f;
    }
  }
  // the sample known, its magnitude u
  void learn(int u) {
    const float i = 1.0f / W[u];
    s->w0 = s->w0 * i + 1e-9f;
    for (int a = 0; a < NQ; a++) s->w[a] = s->w[a] * iz[a] * f[a][u] * i + 1e-9f;
    s->u[s->n] = (float)u, s->st[s->n] = step;
    if (s->n < PL - 1) s->n++;
    float& g = gn[band];
    g += lp_ln(lp_all(W[u]))[0] * 1.44269504f;
    if (g > GM) g = GM;
    if (g < 0.0f) on &= ~((U32)1 << band), ev[band] = 0.0f;
  }
  // at slot t: the subbands beside those that save by it are tried
  void spread(S64 t) {
    U32 m = 0;
    for (int b = 0; b < NSUB; b++) m |= (U32)((on >> b & 1) && gn[b] > 0.5f * GM) << b;
    m = (m << 1 | m >> 1) & ~on;
    for (int b = 0; b < NSUB; b++)
      if ((m >> b & 1) && t >= tr[b]) on |= (U32)1 << b, gn[b] = GT, tr[b] = t + TT;
  }
  // the group of 8 samples v at slot t of the probe's subband
  void put(S64 t, int k7, float st, int mx, const S64* v) {
    const int n = pr.n;
    if (t != pr.t + 8 * n || n > 3 || k7 < 16) return;
    pr.k7[n] = k7, pr.hi[n] = mx, pr.st[n] = st;
    for (int q = 0; q < 8; q++) pr.u[8 * n + q] = (int)(v[q] < 0 ? -v[q] : v[q]);
    if (++pr.n == 4) test();
  }
  // the probe's evidence, at each of the 16 places a block may begin, for steps of the same kinds, against a normal
  // law's masses by the scale factor
  void test() {
    int nz = 0, mx = 0;
    for (int u : pr.u) nz += u != 0, mx = u > mx ? u : mx;
    pr.again = false;
    if (mx < 2 || nz < 8) return;
    LpI any[NQ];
    lengths((pr.k7[1] + pr.k7[2] + 1) >> 1);
    for (int k = 0; k < 4; k++) {
      alignas(32) float p[UM + 8];
      hi = pr.hi[k];
      const float is = pr.st[k] / (0.551328895f * (float)SF7[clip(pr.k7[k], 0, 124)]);
      const LpV i = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
      for (int u = 0; u <= hi; u += 8)
        lp_st(p + u, 2.0f * (tail((i + (float)u - 0.5f) * is) - tail((i + (float)u + 0.5f) * is)));
      p[0] *= 0.5f;
      factors(pr.st[k], 1.3f);
      for (int a = 0; a < NQ; a++) {
        LpV z = lp_all(0.0f);
        float t = 0.0f;
        for (int u = 0; u <= hi; u++) z += f[a][u] * p[u], t += p[u];
        z = lp_ln(z / t);
        for (int q = 0; q < 8; q++) lg[a][8 * k + q] = lp_ln(f[a][pr.u[8 * k + q]]) - z;
        const LpI m = len[a] >= lp_all(1.3f * pr.st[k]);
        any[a] = k ? any[a] | m : m;
      }
    }
    float e[NB] = {0.0f}, n = 1e-3f, m = 0.0f;
    for (int a = 0; a < NQ; a++) {
      const LpV one = any[a] ? lp_all(1.0f) : lp_all(0.0f);
      LpV z = lp_all(0.0f);
      n += lp_sum(one);
      for (int q = 0; q < NB; q++) z += lg[a][q];
      for (int p = 0; p < NB; p++)
        e[p] += lp_sum(one * Cls::ex(lp_max(lp_min(z, lp_all(40.0f)), lp_all(-80.0f)))), z += lg[a][NB + p] - lg[a][p];
    }
    for (float& x : e) {
      x = lp_ln(lp_all(0.5f + 0.5f * x / n))[0] * 1.44269504f, x = x > EC ? EC : x;
      m += x * (1.0f / NB);
    }
    float& v = ev[pr.b];
    v = v + m > 0.0f ? v + m : 0.0f;
    if (m > 1.0f) {
      for (int p = 0; p < NB; p++) pe[p] = pe[p] * PD + e[p];
      for (int p = 0; p < NB; p++) ph = pe[p] > pe[ph] ? p : ph;
    }
    if (!(on >> pr.b & 1)) {
      if (v > ON) on |= (U32)1 << pr.b, gn[pr.b] = G0;
      else pr.again = m > 1.0f;
    }
  }
};
