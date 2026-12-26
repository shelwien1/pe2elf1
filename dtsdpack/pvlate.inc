// pvlate.inc -- the ADPCM predictors of the channels the WAV doesn't bind, after the samples they were
// chosen from (since format 261). An encoder takes a subband's predictor from the subframe's own values, the
// entry of the code book nearest the 4 coefficients they predict themselves by best: the values known, it is
// nearly said, where from the values before it costs about 9 bits. So where a subband's steps are fine enough
// (ABITS NW_LTA or more) its samples go first, each as the place of its value on a lattice of the step (of the
// values' unit, where the step is finer) about a prediction that both ends can make from the values before
// (PvRun::next()): every value lies in one cell of it, as one index of the predictor's own lattice. Then the
// predictor, by the values as the cells have them; and with it each cell's value itself, the one the
// predictor's lattice has there (where it has more, which: late_code()).

// A late subband's subframe so far
struct PvRun {
  // the autocorrelations of its last 60 or so values before the subframe, the subframe's so far with the 4
  // before it; the products of each value and the 4 before it, summed over its part of the subframe so far,
  // and over the 8 samples at hand; the coefficients at the sample
  double h[5], r[5], c[15], d[15], a[4];
  double e8;             // the last 8 samples' errors' energy, by the coefficients at their end
  S32 h0[4], hx[4];      // the 4 values before the subframe, the last first; compressing, the last 4 at the sample
  S32 o[NSMP], v[NSMP];  // the samples' lattices' origins, their values' places
  S64 lo, hi;            // what its indexes may be
  int bh;                // the first 8 samples of the part whose energy reached its cell (nw_bh's), -1 none

  // the 4 coefficients the autocorrelations r make (Levinson and Durbin's), as far as they make a stable predictor
  static void lpc(const double* r, double* a) {
    double q[5] = {1.0, 0.0, 0.0, 0.0, 0.0}, e = r[0] * 1.000001 + 1e-3;
    for (int i = 1; i <= 4; i++) {
      double s = r[i];
      for (int j = 1; j < i; j++) s += q[j] * r[i - j];
      const double k = -s / e;
      if (!(k < 1.0 && k > -1.0)) break;
      double t[5];
      for (int j = 0; j < 5; j++) t[j] = q[j];
      for (int j = 1; j < i; j++) q[j] = t[j] + k * t[i - j];
      q[i] = k, e *= 1.0 - k * k;
    }
    for (int i = 0; i < 4; i++) a[i] = -q[i + 1];
  }
  // the energy of the errors the coefficients leave, from the products' sums
  double energy(const double* q) const {
    const double x[5] = {1.0, -a[0], -a[1], -a[2], -a[3]};
    double e = 0.0;
    for (int i = 0, n = 0; i < 5; i++) {
      e += x[i] * x[i] * q[n++];
      for (int j = i + 1; j < 5; j++) e += 2.0 * x[i] * x[j] * q[n++];
    }
    return e > 0.0 ? e : 0.0;
  }
  // The subframe to come, y its first value's place, the last 60 before it
  void start(const double* y) {
    for (int l = 0; l < 5; l++) {
      double u = 0.0, w = 0.0;
      for (int k = 1; k + l <= 60; k++) u += y[-k] * y[-k - l];
      for (int k = 1; k + l <= 4; k++) w += y[-k] * y[-k - l];
      h[l] = u, r[l] = w;
    }
  }
  // Sample j of the subframe's n (part: its part's first): the prediction its lattice starts at, by the
  // coefficients of the subframe's values so far and, for the samples to come, of the values before it. y the
  // subband's next value's place, the last 5 before it
  S32 next(const float* yf, int j, int n, bool part) {
    const double y5[6] = {yf[-6], yf[-5], yf[-4], yf[-3], yf[-2], yf[-1]}, *const y = y5 + 6;
    if (j) {
      for (int l = 0; l < 5; l++) r[l] += y[-1] * y[-1 - l];
      for (int i = 0, m = 0; i < 5; i++)
        for (int k = i; k < 5; k++, m++) {
          const double x = y[-1 - i] * y[-1 - k];
          c[m] += x, d[m] += x;
        }
    }
    const double u = (double)(n - j) / 60.0 + 1e-3;
    double t[5];
    for (int l = 0; l < 5; l++) t[l] = u * h[l] + r[l];
    lpc(t, a);
    if (!(j & 7)) e8 = part ? -1.0 : energy(d), memset(d, 0, sizeof d);
    if (part) memset(c, 0, sizeof c), bh = -1;
    double p = 0.0;
    for (int k = 0; k < 4; k++) p += a[k] * y[-1 - k];
    p = p < -8388608.0 ? -8388608.0 : p > 8388607.0 ? 8388607.0 : p;
    return (S32)floor(p + 0.5);
  }
  // the place of the value x on the lattice of the step ss (2^-22's) about o: the nearest, halves up
  static INLINE S64 place(S32 x, S32 o, S64 ss) {
    const S64 n = ((S64)x - o) * 8388608 + ss, d = 2 * ss;
    return n >= 0 ? n / d : -((d - 1 - n) / d);
  }
};

// The predictor by the subframe's values: the block of 64 entries by its codeword, then the entry, each a
// softmax of a few numbers whose weights learn as they go (PvSoft). The numbers: whether it is the nearest to
// the values' coefficients (as the encoder searches, from the values as they were); how much further than the
// nearest it lies from the coefficients without the noise the lattices add, against how uncertain that noise
// leaves the difference, to 20, its square and its log; that distance in the noise's own metric; how far the
// energy of the errors it leaves lies from where the scale factors, made of the encoder's own errors, have
// had it, and its log; and how far it lies from the subband's last one
struct PvLate : PvSoft<8, 1> {
  enum { NEAR, OFF, OFF_Q, OFF_L, MET, LVL, LVL_L, LAST, K };
  double lv, ln;  // the errors' level against the scale factors', in doublings, summed, and the sums' weight
  // the predictor at hand: the values' coefficients with the noise and without it, the last predictor; the products
  // of the values and the 4 before each over their energy; 1 / how uncertain the noise leaves the coefficients,
  // the noise's metric; the noise's energy, 1 / the scale factors' squares, over the values' energy
  float a4[4], a5[4], al[4], ce[15], sg[10], mt[4], nz, si, x[N];
  bool any, old;
  const float (*u)[4][4096];

  void start() {
    static const float W[2][K] = {{0.804f, -0.481f, -0.291f, -0.974f, -0.018f, -0.34f, -0.072f, -0.426f},
                                  {0.834f, -0.594f, -0.318f, -1.135f, -0.196f, -1.099f, -1.051f, -0.447f}};
    for (int s = 0; s < 2; s++)
      for (int k = 0; k < K; k++) w[s][0][k] = W[s][k], g2[s][0][k] = 1.0f;
  }
  // The subframe's n values y (the 4 before them at y[-4]..y[-1]), the lattices' noise in them, all in all, ns; the
  // sum of their scale factors' squares, s2; v0 the last predictor (-1 none), u_ the code book (PvMix's)
  void begin(const double* y, int n, double ns, double s2, int v0, const float (*u_)[4][4096]) {
    if (g2[0][0][0] == 0.0f) start();
    u = u_, old = v0 >= 0;
    if (old)
      for (int k = 0; k < 4; k++) al[k] = u[1][k][v0];
    double r[5], q[5], a[4], c[15];
    for (int l = 0; l < 5; l++) {
      r[l] = 0.0;
      for (int k = l - 4; k < n; k++) r[l] += y[k] * y[k - l];
    }
    for (int i = 0, m = 0; i < 5; i++)
      for (int k = i; k < 5; k++, m++) {
        c[m] = 0.0;
        for (int j = 0; j < n; j++) c[m] += y[j - i] * y[j - k];
      }
    PvRun::lpc(r, a);
    for (int k = 0; k < 4; k++) a4[k] = (float)a[k];
    memcpy(q, r, sizeof q);
    q[0] = r[0] - ns < 0.05 * r[0] ? 0.05 * r[0] : r[0] - ns;
    PvRun::lpc(q, a);
    double aa = 1.0;
    for (int k = 0; k < 4; k++) a5[k] = (float)a[k], aa += a[k] * a[k];
    // (the coefficients' covariance: the inverse of the autocorrelations' matrix times the noise's variance at each)
    const double nv = ns / (double)n;
    double M[4][8];
    for (int i = 0; i < 4; i++)
      for (int j = 0; j < 8; j++)
        M[i][j] = j < 4 ? r[i < j ? j - i : i - j] + (i == j ? r[0] * 1e-6 + 1e-3 : 0.0) : j - 4 == i ? 1.0 : 0.0;
    for (int i = 0; i < 4; i++) {
      const double t = 1.0 / M[i][i];
      for (int j = 0; j < 8; j++) M[i][j] *= t;
      for (int k = 0; k < 4; k++) {
        if (k == i) continue;
        const double e = M[k][i];
        for (int j = 0; j < 8; j++) M[k][j] -= e * M[i][j];
      }
    }
    for (int i = 0, m = 0; i < 4; i++)
      for (int k = i; k < 4; k++) sg[m++] = (float)(M[i][4 + k] * nv * aa * (k > i ? 2.0 : 1.0));
    for (int k = 0; k < 4; k++) mt[k] = (float)(r[k] / (nv + 1e-9) * (k ? 2.0 : 1.0));
    any = c[0] > 0.0;
    const double e = any ? 1.0 / c[0] : 0.0;
    for (int i = 0, m = 0; i < 5; i++)
      for (int k = i; k < 5; k++, m++) ce[m] = (float)(c[m] * e * (k > i ? 2.0 : 1.0));
    nz = (float)(ns * e), si = (float)((any ? c[0] : 1.0) / (s2 + 1e-9));
  }
  // the least of 64
  static int least(const LpV* d) {
    alignas(32) float t[N];
    memcpy(t, d, sizeof t);
    int m = 0;
    for (int k = 1; k < N; k++) m = t[k] < t[m] ? k : m;
    return m;
  }
  // Stage s's masses: the blocks' (0), block g's entries' (1)
  void stage(int s, int g) {
    const int o = N * g;
    const LpV z = lp_all(0.0f);
    LpV c[4][V], d4[V], d5[V];
    for (int k = 0; k < 4; k++)
      for (int v = 0; v < V; v++) c[k][v] = lp_ld(u[s][k] + o + LP_W * v);
    auto apart = [&](const float* a, LpV* d) {
      for (int v = 0; v < V; v++) {
        d[v] = z;
        for (int k = 0; k < 4; k++) {
          const LpV e = c[k][v] - a[k];
          d[v] += e * e;
        }
      }
    };
    apart(a4, d4), apart(a5, d5);
    const int i4 = least(d4), i5 = least(d5);
    memset(F[NEAR], 0, sizeof F[0]), F[NEAR][i4 / LP_W][i4 % LP_W] = 1.0f;
    float b[4], d0 = d5[i5 / LP_W][i5 % LP_W];
    for (int k = 0; k < 4; k++) b[k] = c[k][i5 / LP_W][i5 % LP_W];
    const float lm = (float)(lv / (ln + 4.0));
    for (int v = 0; v < V; v++) {
      LpV e[4], f = z, m = z, w2 = z;
      for (int k = 0; k < 4; k++) e[k] = c[k][v] - b[k], w2 += e[k] * e[k];
      for (int i = 0, n = 0; i < 4; i++)
        for (int k = i; k < 4; k++) f += e[i] * e[k] * sg[n++];
      f = lp_max(f, z) + 1.6e-5f * w2 + 1e-12f;
      const LpV t = lp_max((d5[v] - d0) * 0.5f, z) / lp_sqrt(f), h = lp_min(t, lp_all(10.0f));
      F[OFF][v] = lp_min(t, lp_all(20.0f)), F[OFF_Q][v] = h * h * 0.5f, F[OFF_L][v] = lp_ln(1.0f + t);
      for (int k = 0; k < 4; k++) e[k] = c[k][v] - a5[k];
      m = d5[v] * mt[0];
      m += (e[0] * e[1] + e[1] * e[2] + e[2] * e[3]) * mt[1] + (e[0] * e[2] + e[1] * e[3]) * mt[2] +
           e[0] * e[3] * mt[3];
      F[MET][v] = lp_sqrt(lp_min(lp_max(m, z), lp_all(400.0f)));
      LpV E = lp_all(ce[0]), a2 = lp_all(1.0f);
      for (int k = 0; k < 4; k++) E -= c[k][v] * ce[1 + k], a2 += c[k][v] * c[k][v];
      for (int i = 0, n = 5; i < 4; i++)
        for (int k = i; k < 4; k++) E += c[i][v] * c[k][v] * ce[n++];
      E = lp_max(E, z);
      const LpV X = lp_ln(lp_max(E - nz * a2, 0.05f * E) * si + 1e-9f) * 0.72134752f;  // (half the log2)
      lp_st(x + LP_W * v, X);
      F[LVL][v] = lp_min(lp_abs(X - lm), lp_all(3.0f)), F[LVL_L][v] = lp_ln(F[LVL][v] + 0.05f);
      if (old) {
        for (int k = 0; k < 4; k++) e[k] = c[k][v] - al[k];
        F[LAST][v] = lp_sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2] + e[3] * e[3]);
      }
    }
    masses(s, 0, old ? (1u << K) - 1 : (1u << K) - 1 - (1u << LAST));
  }
  void known(int s, int v) {  // (it was the v-th)
    learn(s, 0, old ? (1u << K) - 1 : (1u << K) - 1 - (1u << LAST), v);
    if (!s) return;
    const double y = x[v] < -3.0f ? -3.0 : x[v] > 3.0f ? 3.0 : (double)x[v];
    lv = lv * 0.98 + y, ln = ln * 0.98 + 1.0;
  }
};
