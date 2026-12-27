// sftrim.inc -- the last touch on the logistic of the scale factors a channel the WAV doesn't bind
// takes first (since format 260): as trim.inc's on the samples', by linear models learned as they go,
// of the fit's things (sfl_x()), of how far more fits' values lie from the fit's, and of how far
// the scale factors about, in the subframe and in the ones before, lay from theirs; since format 263 two pairs of them,
// a quick one and a slow one, each by its own errors, and the means of their moves.
struct TrimSf {
  // the steps', the centre's and the scale's, and what the quick models' and the slow ones' are times
  static constexpr float RC = 0.00019f, RS = 5.2e-5f;
  static INLINE float rc_(int j) { return j ? 0.4f : 2.65f; }
  static INLINE float rs_(int j) { return j ? 0.5f : 2.4f; }
  static constexpr float RG = 40.0f, RA = 48.0f;  // (the slopes' ridge, their sums' memory)
  enum {
    NX = 7, NY = 4,  // the centre's inputs and the scale's, by 8
    NS = 8           // the weights' sets each takes: everyone's, the channel's, the subband's class's, the subband's;
                     // since format 263 four more: by the last one's level, 8 scale factors wide, of the channel and of
                     // the subband's class; by how far the fit moves from it (mc), of both; by that and the fit's scale
  };
  struct Set {
    LpV x[NX], s[NX], y[NY];  // (s of the inputs times their slopes)
  };
  struct Sets {
    Set wa, wc[NCH], wk[6], wb[NSUB], wl[NCH][16], wr[6][16], wm[NCH][6][8], ws[8][8];
  } ss[2];
  // the value's centre and scale by each, and what the scale is times
  double mk[2], sk[2];
  float dk[2];
  // the sums the slopes are from, of the inputs' products with the errors and their squares, over the
  // channel's subbands so far this subframe, and which that is (1 more)
  LpV pz[NX], py[NX];
  S64 pg;
  // each channel's subbands' last 3 distances from the fit's value, their last 2 moves, the subframe the
  // first of them are of (1 more), the logs of the last distance over its scale, those logs' running mean
  float e[NCH][NSUB][3], mv[NCH][NSUB][2], le[NCH][NSUB], ma[NCH][NSUB];
  S64 t[NCH][NSUB];
  LpV x[NX], sl[NX], y[NY];
  Set* w[2][NS];
  double m0, s0;
  float ds;
  int cc, cb, last;
  S64 cg;
  // the value's centre and scale
  double mu, sn;

  static INLINE LpV cut(LpV v, float m) { return lp_max(lp_min(v, lp_all(m)), lp_all(-m)); }
  static INLINE float clip1(float v, float m) { return v < -m ? -m : v > m ? m : v; }
  typedef double D4u __attribute__((vector_size(32), aligned(8), may_alias));  // (in memory, as LpVu)
  static INLINE LpV ld8(const double* p) { return Trim::flo(*(const D4u*)p, *(const D4u*)(p + 4)); }
  // subframe g's scale factor of channel c's subband b (g 1 or more): the fit's value and its logistic's
  // scale, the fit's things X, 1 + the last subframe's A, how far the two other fits' values and the experts'
  // mean lie from the fit's, the subframe's samples
  void at(int c, int b, S64 g, double mu0, double s, const double* X, int A, float d2, float d5, float d6, int nsmp) {
    cc = c, cb = b, cg = g, m0 = mu0, s0 = s, last = A - 1;
    const float fs = (float)s, m = (float)(mu0 - (double)(A - 1)), am = m < 0.0f ? -m : m;
    // (the distance, or the move, i subframes back: this subframe's 0 where it isn't there yet)
    auto E = [&](int q, int k, int i) {
      if (q < 0 || k < 0 || k >= NSUB || !t[q][k]) return 0.0f;
      return t[q][k] == g ? e[q][k][i] : i ? e[q][k][i - 1] : 0.0f;
    };
    for (int i = 0; i < 4; i++) x[i] = cut(ld8(X + 8 * i), 8.0f);
    const float mm = m * am;
    x[4] = LpV{clip1((float)X[32], 8.0f), (float)X[33], clip1(m, 6.0f), clip1(m, 1.5f), clip1(mm, 9.0f), d2, d5, 0.0f};
    const float up = c + 1 < NCH ? E(c + 1, b, 1) : 0.0f;
    const float mb = b ? t[c][b - 1] == g ? mv[c][b - 1][1] : mv[c][b - 1][0] : 0.0f;
    x[5] = LpV{E(c, b, 2), E(c, b, 3), mv[c][b][1], E(c, b + 1, 1), E(c, b - 1, 1), E(c - 1, b, 1), up, mb};
    x[6] = LpV{E(c, b - 2, 0), E(c, b - 3, 0), E(c, b + 2, 1), E(c - 3, b, 0),
               E(c - 4, b, 0), E(c, b - 1, 0), E(c - 1, b, 0), d6};
    const float ad = (d2 < 0.0f ? -d2 : d2) + (d5 < 0.0f ? -d5 : d5);
    const LpV l = lp_ln(LpV{fs, 0.5f + am, 0.2f + ad, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f});
    auto L = [&](int k) { return b >= k ? le[c][b - k] : 0.0f; };  // (the k-th subband below's)
    auto F = [&](int k) { return (float)X[k]; };
    y[0] = LpV{1.0f, l[0], 1.0f / (0.3f + fs), (float)b * (1.0f / 32.0f),
               (float)A * (1.0f / 64.0f), l[1], F(24), (float)nsmp * (1.0f / 32.0f)};
    y[1] = LpV{L(1), c ? le[c - 1][b] : 0.0f, ma[c][b], L(2), l[2], L(4), c ? ma[c - 1][b] : 0.0f, 0.0f};
    y[2] = lp_ln(0.5f + lp_abs(LpV{F(4), F(5), F(6), F(7), F(8), F(12), F(13), F(14)}));
    y[3] = lp_ln(0.5f + lp_abs(LpV{F(19), F(22), F(23), F(26), F(28), F(30), F(31), 0.5f}));
    const S64 h = g * NCH + c + 1;
    if (pg != h) {
      pg = h;
      for (int k = 0; k < NX; k++) pz[k] = py[k] = lp_all(0.0f);
    }
    static const LpV G[NX] = {
        {6.36f, 4.98f, 6.21f, 1.00f, 8.15f, 7.94f, 7.92f, 16.0f},
        {14.1f, 0.969f, 0.729f, 1.00f, 16.5f, 16.4f, 8.33f, 3.34f},
        {2.09f, 1.63f, 1.00f, 1.00f, 1.62f, 7.45f, 1.00f, 1.00f},
        {0.0613f, 0.0614f, 1.00f, 0.970f, 1.00f, 1.00f, 3.06f, 2.32f},
        {4.06f, 1.00f, 4.85f, 1.30f, 19.7f, 0.767f, 0.847f, 1.00f},
        {3.81f, 3.80f, 8.28f, 3.66f, 3.70f, 2.95f, 2.70f, 8.11f},
        {3.60f, 3.49f, 3.49f, 1.68f, 0.932f, 3.71f, 2.96f, 1.00f}};
    const int k = b < 2 ? 0 : b < 4 ? 1 : b < 8 ? 2 : b < 16 ? 3 : b < 24 ? 4 : 5;
    for (int k = 0; k < NX; k++) sl[k] = cut(pz[k] / (py[k] + G[k] * RG), 1.0f);
    const int al = A >> 3 > 15 ? 15 : A >> 3;
    const int mc = (m >= -3.5f) + (m >= -1.5f) + (m >= -0.5f) + (m >= 0.5f) + (m >= 1.5f) + (m >= 3.5f);
    const int sc =
        (fs >= 0.7f) + (fs >= 1.0f) + (fs >= 1.4f) + (fs >= 2.0f) + (fs >= 2.8f) + (fs >= 4.0f) + (fs >= 6.0f);
    float ps = 0.0f, qs = 0.0f;
    for (int j = 0; j < 2; j++) {
      Sets& Z = ss[j];
      w[j][0] = &Z.wa, w[j][1] = &Z.wc[c], w[j][2] = &Z.wk[k], w[j][3] = &Z.wb[b];
      w[j][4] = &Z.wl[c][al], w[j][5] = &Z.wr[k][al], w[j][6] = &Z.wm[c][k][mc], w[j][7] = &Z.ws[sc][mc];
      LpV p = lp_all(0.0f), q = p;
      for (int k = 0; k < NX; k++) {
        LpV u = lp_all(0.0f), v = u;
        for (int n = 0; n < NS; n++) u += w[j][n]->x[k], v += w[j][n]->s[k];
        p += x[k] * (u + v * sl[k]);
      }
      for (int k = 0; k < NY; k++) {
        LpV u = lp_all(0.0f);
        for (int n = 0; n < NS; n++) u += w[j][n]->y[k];
        q += y[k] * u;
      }
      const float a = clip1(lp_sum(p), 2.0f), d = clip1(lp_sum(q), 1.5f);
      dk[j] = Trim::ex(d), mk[j] = mu0 + (double)a * s, sk[j] = s * (double)dk[j];
      ps += 0.5f * a, qs += 0.5f * d;
    }
    ds = Trim::ex(qs);
    mu = mu0 + (double)ps * s, sn = s * (double)ds;
  }
  // it known
  void learn(int v) {
#define TR_C(a) (RC * (a))
#define TR_S(a) (RS * (a))
    static const LpV RX[NX] = {
        {TR_C(0.157f), TR_C(0.2f), TR_C(0.16f), 0.0f, TR_C(0.122f), TR_C(0.126f), TR_C(0.126f), TR_C(0.0626f)},
        {TR_C(0.0707f), TR_C(1.01f), TR_C(1.33f), TR_C(0.98f), TR_C(0.0605f), TR_C(0.061f), TR_C(0.12f), TR_C(0.298f)},
        {TR_C(0.473f), TR_C(0.607f), 0.0f, 0.0f, TR_C(0.611f), TR_C(0.134f), 0.0f, 0.0f},
        {TR_C(12.3f), TR_C(12.3f), 0.0f, TR_C(1.01f), 0.0f, 0.0f, TR_C(0.325f), TR_C(0.426f)},
        {TR_C(0.245f), 0.0f, TR_C(0.205f), TR_C(0.755f), TR_C(0.0508f), TR_C(1.27f), TR_C(1.15f), 0.0f},
        {TR_C(0.261f), TR_C(0.262f), TR_C(0.12f), TR_C(0.271f), TR_C(0.269f), TR_C(0.337f), TR_C(0.368f), TR_C(0.123f)},
        {TR_C(0.276f), TR_C(0.285f), TR_C(0.285f), TR_C(0.589f), TR_C(1.05f), TR_C(0.268f), TR_C(0.336f), TR_C(1.15f)}};
    static const LpV RL[NX] = {
        {TR_C(2.96f), TR_C(3.72f), TR_C(3.02f), 0.0f, TR_C(2.34f), TR_C(2.4f), TR_C(2.41f), TR_C(1.22f)},
        {TR_C(1.38f), TR_C(14.6f), TR_C(17.7f), TR_C(14.3f), TR_C(1.18f), TR_C(1.19f), TR_C(2.29f), TR_C(5.35f)},
        {TR_C(8.03f), TR_C(9.86f), 0.0f, 0.0f, TR_C(9.91f), TR_C(2.55f), 0.0f, 0.0f},
        {TR_C(43.4f), TR_C(43.3f), 0.0f, TR_C(14.6f), 0.0f, 0.0f, TR_C(5.78f), TR_C(7.34f)},
        {TR_C(4.49f), 0.0f, TR_C(3.81f), TR_C(11.7f), TR_C(0.997f), TR_C(17.1f), TR_C(16.0f), 0.0f},
        {TR_C(4.75f), TR_C(4.76f), TR_C(2.3f), TR_C(4.92f), TR_C(4.88f), TR_C(5.97f), TR_C(6.46f), TR_C(2.35f)},
        {TR_C(5.0f), TR_C(5.13f), TR_C(5.14f), TR_C(9.63f), TR_C(15.0f), TR_C(4.87f), TR_C(5.96f), TR_C(16.0f)}};
    static const LpV RY[NY] = {
        {TR_S(0.98f), TR_S(6.15f), TR_S(1.51f), TR_S(2.96f), TR_S(1.46f), TR_S(1.23f), TR_S(12.3f), TR_S(2.53f)},
        {TR_S(1.37f), TR_S(1.77f), TR_S(4.16f), TR_S(1.41f), TR_S(1.87f), TR_S(1.51f), TR_S(5.42f), 0.0f},
        {TR_S(0.856f), TR_S(0.869f), TR_S(0.957f), TR_S(0.524f),
         TR_S(0.575f), TR_S(0.461f), TR_S(0.447f), TR_S(0.846f)},
        {TR_S(1.31f), TR_S(2.03f), TR_S(2.02f), TR_S(5.41f), TR_S(1.49f), TR_S(1.54f), TR_S(1.63f), 0.0f}};
#undef TR_C
#undef TR_S
    const float z = (float)(((double)v - m0) / s0), az = z < 0.0f ? -z : z, z4 = clip1(z, 4.0f);
    for (int j = 0; j < 2; j++) {
      const double i = 1.0 / sk[j], a = ((double)v - 0.5 - mk[j]) * i, b = ((double)v + 0.5 - mk[j]) * i;
      const double ta = nw_tail(a < 0.0 ? -a : a), tb = nw_tail(b < 0.0 ? -b : b);
      const double fa = a < 0.0 ? ta : 1.0 - ta, fb = b < 0.0 ? tb : 1.0 - tb;
      const double pm = a < 0.0 && b >= 0.0 ? 1.0 - ta - tb : a < 0.0 ? tb - ta : ta - tb;
      const float g = (float)(fa + fb - 1.0) * (1.0f / dk[j]) * rc_(j);
      const float h =
          clip1((float)(a * (fa + fb - 1.0) - (b - a) * tb * (1.0 - tb) / (pm > 1e-12 ? pm : 1e-12)), 8.0f) * rs_(j);
      for (int k = 0; k < NX; k++) {
        const LpV u = x[k] * g, dx = u * RX[k], dl = u * sl[k] * RL[k];
        for (int n = 0; n < NS; n++) w[j][n]->x[k] += dx, w[j][n]->s[k] += dl;
      }
      for (int k = 0; k < NY; k++) {
        const LpV d = y[k] * h * RY[k];
        for (int n = 0; n < NS; n++) w[j][n]->y[k] += d;
      }
    }
    for (int k = 0; k < NX; k++)
      pz[k] = pz[k] * (1.0f - 1.0f / RA) + x[k] * z4, py[k] = py[k] * (1.0f - 1.0f / RA) + x[k] * x[k];
    const float l = lp_ln(lp_all(0.25f + (az < 1e6f ? az : 1e6f)))[0] + 0.2f;
    le[cc][cb] = l, ma[cc][cb] += (l - ma[cc][cb]) * (1.0f / 16.0f);
    float *const q = e[cc][cb], *const r = mv[cc][cb];
    q[2] = q[1], q[1] = q[0], q[0] = clip1((float)((double)v - m0), 6.0f);
    r[1] = r[0], r[0] = clip1((float)(v - last), 8.0f);
    t[cc][cb] = cg;
  }
};
