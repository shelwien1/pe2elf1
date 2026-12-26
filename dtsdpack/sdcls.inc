// sdcls.inc -- the side information of a channel the WAV doesn't bind (since format 262), each value in one step of
// the range coder: its values, or classes of them, each have a mass by what the model knows (a logistic about the
// scale factor's or the LFE's fit's value, the ABITS' distribution by the levels' maps, none for a flag), corrected in
// its logarithm by the sum of the weights of the rows its contexts pick; the weights learned as the values come, by
// the price's gradient, each step over the curvature the weight has had, at least a least step. Before, such values
// went by the scn, abn and sdn families' counters and mixers, a binary decision at a time

// A value in 0..MX-1 by a logistic: the 13 values about its centre a class each, those past them on either side one
template <int MX>
struct SfCls {
  enum { C0 = 7, NV = 2 * MX + 48 };  // (the centre's lane; a set of values' places)
  struct Row {
    LpV w[2], h[2];  // (the classes' weights, the curvatures they have had)
  };
  Row all, fr[40], la[88], ce[MX], l2[12];
  // the values' own: by the value, by how far it lies from the channel before's, from the last moved as that one's
  // has, by the channel
  float v0[NV], h0[NV], v1[NV], h1[NV], v2[NV], h2[NV], v3[NCH][MX + 32], h3[NCH][MX + 32];
  Row* r[5];
  float *vw[4], *vh[4];
  LpV p[2];
  int c;  // (the centre rounded)
  // the classes' frequencies' sums in f, by a logistic about mu of scale 1 / is; the last value l, the one before it q,
  // the channel before's value cv and its last one cl, -1 where there is none
  INLINE void shares(double mu, double is, int mx, int l, int q, int cv, int cl, int ch, U32* f) {
    c = (int)floor(mu + 0.5);
    const float z = (float)((double)c - mu), s = (float)is;
    const LpV n0 = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f}, n1 = n0 + 8.0f;
    // (the classes' edges against the centre, within the values'; the first's lower and the last's upper the values')
    const LpV lo = lp_all((float)-c - 0.5f), hi = lp_all((float)(mx - 1 - c) + 0.5f);
    auto edge = [&](LpV e) { return (lp_max(lp_min(e, hi), lo) + z) * s; };
    const LpV b0 = edge(n0 - 6.5f), a1 = edge(n1 - 7.5f);
    const LpV a0 = LP_MIX(edge(n0 - 7.5f), edge(lo), 8, 1, 2, 3, 4, 5, 6, 7);
    const LpV b1 = LP_MIX(edge(n1 - 6.5f), edge(hi), 0, 1, 2, 3, 4, 5, 8, 8);
    auto F = [&](LpV x) {
      const LpV t = nw_tails(x);
      return x < 0.0f ? t : 1.0f - t;
    };
    const LpV m0 = F(b0) - F(a0), m1 = F(-a1) - F(-b1);
    // (the classes that hold a value)
    const LpI k0 = {-7, -6, -5, -4, -3, -2, -1, 0}, k1 = k0 + 8;
    const LpI on0 = (LP_MIX(k0, k0 - k0, 0, 1, 2, 3, 4, 5, 6, 7) + c >= 0) & (k0 + c < mx);
    const LpI on1 = ((k1 + c >= 0) & (k1 + c < mx)) & LpI{-1, -1, -1, -1, -1, -1, -1, 0};
    // (the contexts: the scale and the centre's fraction; the last value; the centre; the one before the last)
    static const double SB[7] = {1 / .35, 1 / .45, 1 / .6, 1 / .8, 1 / 1.1, 1 / 1.6, 1 / 2.4};
    int sb = 0;
    while (sb < 7 && !(is > SB[sb])) sb++;
    const int fb = clip((int)floor((0.5f - z) * 5.0f), 0, 4);
    r[0] = &all, r[1] = &fr[sb * 5 + fb], r[2] = &la[(clip(l - c, -5, 5) + 5) * 8 + sb], r[3] = &ce[c];
    r[4] = &l2[q < 0 ? 0 : clip(q - c, -5, 5) + 6];
    LpV u = lp_all(0.0f), v = u;
    for (int k = 0; k < 5; k++) u += r[k]->w[0], v += r[k]->w[1];
    const int o = c - C0 + 16;
    vw[0] = v0 + o, vh[0] = h0 + o, vw[3] = v3[ch] + o, vh[3] = h3[ch] + o, vw[1] = vw[2] = nullptr;
    if (cv >= 0) {
      vw[1] = v1 + (o + MX + 16 - cv), vh[1] = h1 + (o + MX + 16 - cv);
      if (cl >= 0) {
        const int d = clip(l + cv - cl, 0, MX - 1);
        vw[2] = v2 + (o + MX + 16 - d), vh[2] = h2 + (o + MX + 16 - d);
      }
    }
    for (int k = 0; k < 4; k++)
      if (vw[k]) u += (LpV)((LpI)lp_ld(vw[k]) & in(0)), v += (LpV)((LpI)lp_ld(vw[k] + 8) & in(1));
    auto share = [&](LpV m, LpV w, LpI on) {
      const LpV t = lp_all(4.0f);
      return (LpV)((LpI)((lp_max(m, lp_all(0.0f)) + 1e-6f) * Cls::ex(lp_max(lp_min(w, t), -t))) & on);
    };
    const LpV e0 = share(m0, u, on0), e1 = share(m1, v, on1);
    const float iz = 1.0f / lp_sum(e0 + e1);
    p[0] = e0 * iz, p[1] = e1 * iz;
    const LpI g[2] = {(__builtin_convertvector(p[0] * (float)(CO_ONE - 16), LpI) + 1) & on0,
                      (__builtin_convertvector(p[1] * (float)(CO_ONE - 16), LpI) + 1) & on1};
    U32 w = 0;
    for (int k = 0; k < 16; k++) f[k] = w += (U32)g[k >> 3][k & 7];
  }
  // (the lanes of single values: the values' own weights have none for the tails)
  static INLINE LpI in(int k) { return k ? LpI{-1, -1, -1, -1, -1, -1, 0, 0} : LpI{0, -1, -1, -1, -1, -1, -1, -1}; }
  // the class known, k; the steps 1 / (rh + 3 the curvature), the values' own from rv
  INLINE void learn(int k, float rh, float rv) {
    const LpI n = {0, 1, 2, 3, 4, 5, 6, 7};
    const LpV one = lp_all(1.0f), ls = lp_all(0.001f);
    const LpV g[2] = {(LpV)((n == k) & (LpI)one) - p[0], (LpV)((n + 8 == k) & (LpI)one) - p[1]};
    const LpV h[2] = {p[0] * (1.0f - p[0]), p[1] * (1.0f - p[1])};
    for (int j = 0; j < 2; j++) {
      for (int q = 0; q < 5; q++) r[q]->h[j] += h[j], r[q]->w[j] += g[j] * lp_max(ls, 1.0f / (rh + 3.0f * r[q]->h[j]));
      for (int q = 0; q < 4; q++)
        if (vw[q]) {
          const LpV t = lp_ld(vh[q] + 8 * j) + (LpV)((LpI)h[j] & in(j));
          lp_st(vh[q] + 8 * j, t);
          lp_st(vw[q] + 8 * j, lp_ld(vw[q] + 8 * j) + (LpV)((LpI)(g[j] * lp_max(ls, 1.0f / (rv + 3.0f * t))) & in(j)));
        }
    }
  }
};

// ABITS 1-26: the levels' maps' distribution to a power, 1 and the sum of its contexts' terms, times the rows' weights
struct AbCls {
  struct Row {
    LpV w[4], h[4];
  };
  struct Rel {  // (a set by the value's distance from the last one's: the lanes from 26 less that)
    float w[64], h[64];
  };
  // (by the value: any, the subband below's and the channel before's this subframe, the channel and subband, the value
  // last seen at the level at this PMODE)
  Row all, bl[28], bc[28], cb[NCH][NSUB], sa[56];
  // (against the last: how the two channels before moved at the subband; the last's own move; the likeliest by the
  // entropy; those last seen at the level in the subband; the level's move; the moves so far this subframe)
  Rel mm[49], lm[8], md[8 * 27], ss[256], de[14], ud[13];
  float f[82], fh[82];  // (the power's terms: any, the subband, how the subband below and the channel before moved)
  U8 seen[NCH][NSUB][140], sall[2][140];  // (1 + the last ABITS at each level, by the channel's subband, by PMODE)
  U8 l2[NCH][NSUB];                       // (1 + the last but one)
  S64 id[NCH];                            // (the subframe mv is of)
  int mv[NCH];                            // (the subbands gone up less those gone down)
  Row* a[5];
  float *rw[6], *rh[6];
  int fx[3];
  LpV p[4], lq[4];
  static INLINE LpI num(int k) { return LpI{0, 1, 2, 3, 4, 5, 6, 7} + 8 * k; }
  // what s has at the level e, else at one within 2 of it, 28 more; 0 none
  static INLINE int near(const U8* s, int e) {
    if (s[e]) return s[e];
    for (int k = 1; k <= 2; k++) {
      if (e - k >= 1 && s[e - k]) return s[e - k] + 28;
      if (s[e + k]) return s[e + k] + 28;
    }
    return 0;
  }
  // the values' frequencies' sums in c, those past hi none, by the distribution q of the 27; A 1 + the last value,
  // la 1 + the one before it, B1 and C1 1 + the subband below's and the channel before's now, 0 none; e the level, el
  // the last subframe's (0 none), sn the ABITS seen at each level in the subband at this PMODE pm; m1, n1, n2 how the
  // subband below and the two channels before moved (-2..2 as 1-5, 6 no last one, 0 none)
  INLINE void shares(const double* q, int hi, int ch, int b, int A, int B1, int C1, int e, int el, int pm, const U8* sn,
                     int m1, int n1, int n2, U32* c) {
    float Q[32] = {0.0f};
    double z = 0.0;
    int t = 0;
    for (int k = 0; k < 27; k++) z += q[k];
    for (int k = 0; k < 27; k++) Q[k] = (float)(q[k] / z), t = Q[k] > Q[t] ? k : t;
    LpV en = lp_all(0.0f);
    for (int k = 0; k < 4; k++) {
      const LpV x = lp_ld(Q + 8 * k);
      lq[k] = lp_ln(x + 1e-5f), en += x * lq[k];
    }
    const int eb = clip((int)(-2.88539008f * lp_sum(en)), 0, 7), l = A ? A - 1 : 0;  // (the entropy in halves of a bit)
    const int s1 = near(sn, e), s2 = near(seen[ch][b], e);
    auto rl = [&](int s) { return s ? clip(s % 28 - A, -3, 3) + 4 + 8 * (s > 28) : 0; };
    a[0] = &all, a[1] = &bl[B1], a[2] = &bc[C1], a[3] = &cb[ch][b], a[4] = &sa[near(sall[pm], e)];
    Rel* const g[6] = {&mm[n2 * 7 + n1],
                       &lm[l2[ch][b] ? clip(A - l2[ch][b], -3, 3) + 4 : 0],
                       &md[eb * 27 + clip(t - (A - 1), -13, 13) + 13],
                       &ss[rl(s1) * 16 + rl(s2)],
                       &de[el ? clip(e - el, -6, 6) + 7 : 0],
                       &ud[clip(mv[ch], -6, 6) + 6]};
    for (int k = 0; k < 6; k++) rw[k] = g[k]->w + 26 - l, rh[k] = g[k]->h + 26 - l;
    fx[0] = 0, fx[1] = 1 + b, fx[2] = 33 + m1 * 7 + n1;
    const float ff = 1.0f + f[fx[0]] + f[fx[1]] + f[fx[2]];
    LpV P[4], s = lp_all(0.0f);
    for (int k = 0; k < 4; k++) {
      LpV u = lq[k] * ff;
      for (int j = 0; j < 5; j++) u += a[j]->w[k];
      for (int j = 0; j < 6; j++) u += lp_ld(rw[j] + 8 * k);
      const LpI n = num(k), on = (n >= 1) & (n <= hi);
      P[k] = (LpV)((LpI)Cls::ex(lp_max(lp_min(u, lp_all(60.0f)), lp_all(-60.0f))) & on), s += P[k];
    }
    const float iz = 1.0f / lp_sum(s);
    U32 w = 0;
    for (int k = 0; k < 4; k++) {
      p[k] = P[k] * iz;
      const LpI n = num(k), y = (__builtin_convertvector(p[k] * (float)(CO_ONE - 32), LpI) + 1) & (n >= 1) & (n <= hi);
      for (int j = 0; j < 8; j++) c[8 * k + j] = w += (U32)y[j];
    }
  }
  INLINE void learn(int v) {
    LpV e1 = lp_all(0.0f), e2 = e1;
    for (int k = 0; k < 4; k++) {
      const LpV g = (LpV)((num(k) == v) & (LpI)lp_all(1.0f)) - p[k], h = p[k] * (1.0f - p[k]), x = p[k] * lq[k];
      auto step = [&](LpV t) { return g * lp_max(lp_all(0.003f), 1.0f / (10.0f + 1.2f * t)); };
      for (int j = 0; j < 5; j++) a[j]->h[k] += h, a[j]->w[k] += step(a[j]->h[k]);
      for (int j = 0; j < 6; j++) {
        const LpV t = lp_ld(rh[j] + 8 * k) + h;
        lp_st(rh[j] + 8 * k, t), lp_st(rw[j] + 8 * k, lp_ld(rw[j] + 8 * k) + step(t));
      }
      e1 += x, e2 += x * lq[k];
    }
    // (the power's: the likelihood's logarithm less its mean, over its variance)
    const float m = lp_sum(e1), d = lq[v >> 3][v & 7] - m, r = lp_sum(e2) - m * m;
    for (int k = 0; k < 3; k++) {
      float& t = fh[fx[k]];
      t += r;
      const float s = 1.0f / (30.0f + 1.2f * t);
      f[fx[k]] += d * (s > 0.004f ? s : 0.004f);
    }
  }
};

// A value of 0 to 3: whether a subband predicts (PMODE), its transient (TMODE), whether its HF VQ index is its last one
struct FlCls {
  typedef LpV Row;  // (lanes 0-3 the values' weights, 4-7 the curvatures they have had)
  Row* r[16];
  int n;
  LpV p;
  void add(Row* t, int k) { r[n++] = t + k; }
  // the values' frequencies' sums in f, those past hi none; 0's weight 2 more than the others' to start with
  INLINE void shares(int hi, U32* f) {
    LpV u = {2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    for (int k = 0; k < n; k++) u += *r[k];
    const LpI j = {0, 1, 2, 3, 4, 5, 6, 7}, on = j <= (hi < 3 ? hi : 3);
    p = (LpV)((LpI)Cls::ex(lp_max(lp_min(u, lp_all(30.0f)), lp_all(-30.0f))) & on);
    p = p * (1.0f / lp_sum(p));
    const LpI y = (__builtin_convertvector(p * (float)(CO_ONE - 8), LpI) + 1) & on;
    U32 w = 0;
    for (int k = 0; k < 4; k++) f[k] = w += (U32)y[k];
  }
  INLINE void learn(int v) {
    const LpI j = {0, 1, 2, 3, 4, 5, 6, 7};
    const LpV z = lp_all(0.0f), g = (LpV)((j == v) & (LpI)lp_all(1.0f)) - p;
    const LpV h = LP_MIX(z, p * (1.0f - p), 0, 1, 2, 3, 8, 9, 10, 11);
    for (int k = 0; k < n; k++) {
      const LpV w = *r[k] + h, t = LP_MIX(w, w, 4, 5, 6, 7, 4, 5, 6, 7);
      *r[k] = w + LP_MIX(g * lp_max(lp_all(0.003f), 1.0f / (6.0f + 1.2f * t)), z, 0, 1, 2, 3, 8, 9, 10, 11);
    }
  }
};

// A least squares fit of the LFE's samples by the n before them, in the sums R and c, forgetting by lam a sample
struct LfFit {
  enum { M = 32 };
  typedef double D4 __attribute__((vector_size(32)));
  typedef double D4u __attribute__((vector_size(32), aligned(8)));
  double R[M][M], c[M], w[M];
  static INLINE D4 ld(const double* p) { return *(const D4u*)p; }
  static INLINE void st(double* p, D4 v) { *(D4u*)p = v; }
  static INLINE double dot(const double* a, const double* b, int n) {
    D4 s = {0.0, 0.0, 0.0, 0.0};
    for (int k = 0; k < n; k += 4) s += ld(a + k) * ld(b + k);
    return (s[0] + s[1]) + (s[2] + s[3]);
  }
  // the sample y, of weight wt, after x's, the last first
  void add(const double* x, double y, double wt, double lam, int n) {
    for (int i = 0; i < n; i++) {
      const double a = wt * x[i];
      for (int k = 0; k <= i; k += 4) st(R[i] + k, lam * ld(R[i] + k) + a * ld(x + k));
    }
    const double a = wt * y;
    for (int k = 0; k < n; k += 4) st(c + k, lam * ld(c + k) + a * ld(x + k));
  }
  // w by Cholesky's factors, with a ridge of rg of the mean diagonal; as it was where a pivot isn't positive or the fit
  // isn't finite
  void solve(double rg, int n) {
    double L[M][M] = {{0.0}}, z[M] = {0.0}, v[M], t = 0.0;
    for (int i = 0; i < n; i++) t += R[i][i];
    if (!(t > 0.0)) return;
    const double d = t / n * rg;
    for (int i = 0; i < n; i++) {
      for (int k = 0; k < i; k++) L[i][k] = (R[i][k] - dot(L[i], L[k], (k + 3) & ~3)) / L[k][k];
      const double a = R[i][i] + d - dot(L[i], L[i], (i + 3) & ~3);
      if (!(a > 0.0)) return;
      L[i][i] = sqrt(a);
    }
    for (int i = 0; i < n; i++) z[i] = (c[i] - dot(L[i], z, (i + 3) & ~3)) / L[i][i];
    for (int i = n - 1; i >= 0; i--) {
      const double a = v[i] = z[i] / L[i][i];
      if (!(fabs(a) < 1e6)) return;
      for (int k = 0; k < i; k += 4) st(z + k, ld(z + k) - a * ld(L[i] + k));
    }
    for (int i = 0; i < n; i++) w[i] = v[i];
  }
};
