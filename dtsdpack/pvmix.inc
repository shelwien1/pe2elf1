// pvmix.inc -- the ADPCM predictors of the channels the WAV doesn't bind (since format 259; by ranks
// of their distances before, code_cand()'s): each of the code book's entries has a probability, made
// of what the subband's decoded values and the other predictors say of it. An encoder takes the
// entry nearest the 4 coefficients its values predict themselves by best, by its block of 64
// entries first (anal.inc's pvq_block_dist()): so the block is coded, as its codeword among the 64,
// then the entry, among the block's, each by a logistic regression over the 64, a softmax of a few
// numbers of each, whose weights learn as it goes.
//
// The numbers: the logs of the errors it leaves as a predictor of the subband's last NY decoded values
// (the latest weighed 1, each LAM times the one after it; and by the values' autocorrelation), its
// distance from those values' own best coefficients (al), from the channel before's predictor at the
// subband, from the one's before that and from the subband's last one, and from what each of those two
// channels' predictor was off its values' best added to al; the distances but al's in the
// autocorrelation's metric too; the logs of how often it has been the one, in the stream and in the
// subband; and whether it is one of those three predictors.

// One of 64 by a logistic regression over them, a softmax of K numbers of each, F (those a mask on says
// there are), by one of C sets of weights that learn as it goes, for each of two stages
template <int K, int C>
struct PvSoft {
  enum { N = 64, V = N / LP_W };
  static constexpr float ETA = 0.2f;  // (the steps' size)
  // the weights, by the stage and the set; the steps' squares
  float w[2][C][K], g2[2][C][K];
  // the stage at hand: the numbers, the masses, and the masses' sums, a tree (1 the root, N + k the k-th's)
  LpV F[K][V], p[V];
  float t[2 * N];

  static INLINE LpV exp(LpV x) {  // (of -80 to 0; the fraction's part nw_tails()'s)
    const LpV z = x * 1.44269504f + 127.0f;
    const LpI k = __builtin_convertvector(z, LpI);
    const LpV f = z - __builtin_convertvector(k, LpV), g = f * f;
    const LpV a = 0.240159273f + 0.055818677f * f, b = 0.008990996f + 0.001879319f * f;
    return ((1.0f + 0.693151712f * f) + g * (a + g * b)) * (LpV)(k << 23);
  }
  void masses(int s, int c, U32 on) {
    LpV z[V], top = lp_all(-1e30f);
    memset(z, 0, sizeof z);
    for (int k = 0; k < K; k++)
      if (on >> k & 1)
        for (int v = 0; v < V; v++) z[v] += w[s][c][k] * F[k][v];
    for (int v = 0; v < V; v++) top = lp_max(top, z[v]);
    const float m = lp_top(top);
    for (int v = 0; v < V; v++) p[v] = exp(lp_max(z[v] - m, lp_all(-60.0f))), lp_st(t + N + LP_W * v, p[v]);
    for (int k = N - 1; k >= 1; k--) t[k] = t[2 * k] + t[2 * k + 1];
  }
  // it was the v-th: a step of the weights along their gradient, each by its past ones' (Adagrad)
  void learn(int s, int c, U32 on, int v) {
    for (int k = 0; k < K; k++) {
      if (!(on >> k & 1)) continue;
      LpV z = p[0] * F[k][0];
      for (int i = 1; i < V; i++) z += p[i] * F[k][i];
      const float d = F[k][v / LP_W][v % LP_W] - lp_sum(z) / t[1];
      float& g = g2[s][c][k];
      g += d * d, w[s][c][k] += ETA * d / sqrtf(g);
    }
  }
};

template <int NB>
struct PvMix : PvSoft<18, 4> {
  typedef PvSoft<18, 4> Soft;
  enum {
    E_W, E_A,              // the errors' logs, weighed and by the autocorrelation
    D_H,                   // the distances from al,
    D_P,                   // from the 3 predictors: the channel before's, the last one, the one's before,
    R_P = D_P + 3,         // the same in the metric,
    D_T = R_P + 3,         // from the 2 carried over: the channel before's, the one's before,
    R_T = D_T + 2,         // the same in the metric
    N_S = R_T + 2, N_B,    // the counts' logs
    IS,                    // whether it is one of the 3
    K = IS + 3
  };
  static_assert(K == 18, "PvSoft's K");
  static constexpr float LAM = 0.85f;
  // the counts, the blocks' (64 of them) and the entries': the stream's, the subbands'
  U16 cs[2][4096], cb[2][NB][4096];
  struct Last {  // a subband's last predictor, and the al it was coded by, where there was one
    float al[4];
    int v, on;
  } last[NCH][NB];
  // (the weights by which of the first two predictors there are)
  float u[2][4][4096];  // the 64 codewords' coefficients, and the 4096 entries'
  bool ini;
  // the predictor at hand: which numbers there are, a bit each; the errors' forms, 1, the 4 products
  // with the value and the 10 pairs' (twice where of two); the points the distances are from
  U32 on;
  int cls, pv[3];
  float ew[15], ea[15], al[4], pt[3][4], ct[2][4];

  void start() {
    static const float W[K] = {-1.3f, -1.5f, -0.3f, -0.8f, -0.25f, -0.85f, -1.2f, -0.6f, -0.8f,
                               -0.4f, -0.3f, -0.9f, -0.6f, 0.15f,  0.2f,   0.4f,  0.2f,  0.4f};
    for (int s = 0; s < 2; s++)
      for (int c = 0; c < 4; c++)
        for (int k = 0; k < K; k++) w[s][c][k] = W[k], g2[s][c][k] = 1.0f;
    for (int k = 0; k < 4; k++) {
      for (int i = 0; i < 64; i++) u[0][k][i] = (float)PV_GC[i][k] * (1.0f / 65536.0f);
      for (int i = 0; i < 4096; i++) u[1][k][i] = (float)ADPCM_VB[i][k] * (1.0f / 8192.0f);
    }
    ini = true;
  }

  // Channel ch's next predictor at subband b: y the last NY values there, the oldest first, a their
  // best coefficients (2^-24's); v0 the subband's last predictor, v1 the channel before's, v2 the one's
  // before that (-1 none)
  template <int NY>
  void begin(const S32* y, const S64* a, int ch, int b, int v0, int v1, int v2) {
    if (!ini) start();
    pv[0] = v1, pv[1] = v0, pv[2] = v2, cls = (v1 >= 0) + 2 * (v0 >= 0);
    on = 1u << N_S | 1u << N_B;
    U32 any = 0;
    for (int k = 0; k < NY; k++) any |= (U32)y[k];
    if (any) sums<NY>(y), on |= 1u << E_A | 1u << D_H;
    for (int k = 0; k < 4; k++) al[k] = (float)a[k] * (1.0f / 16777216.0f);
    for (int i = 0; i < 3; i++) {
      if (pv[i] < 0) continue;
      on |= 1u << (D_P + i) | 1u << (IS + i) | (any ? 1u << (R_P + i) : 0);
      for (int k = 0; k < 4; k++) pt[i][k] = u[1][k][pv[i]];
    }
    for (int i = 0; i < 2; i++) {
      const int q = pv[2 * i];
      if (!any || q < 0 || ch <= i) continue;
      const Last& l = last[ch - 1 - i][b];
      if (!l.on || l.v != q) continue;
      on |= 1u << (D_T + i) | 1u << (R_T + i);
      for (int k = 0; k < 4; k++) {
        const float x = al[k] + (u[1][k][q] - l.al[k]);
        ct[i][k] = x < -2.5f ? -2.5f : x > 2.5f ? 2.5f : x;
      }
    }
  }
  // the forms of the error a predictor leaves, over the values' energy
  template <int NY>
  void sums(const S32* y) {
    double x[NY], r[5], q[15], d = 1.0;
    for (int k = 0; k < NY; k++) x[k] = (double)y[k];
    for (int l = 0; l < 5; l++) {
      r[l] = 0.0;
      for (int k = l; k < NY; k++) r[l] += x[k] * x[k - l];
    }
    for (int k = 0; k < 15; k++) q[k] = 0.0;
    for (int k = NY - 1; k >= 4; k--, d *= (double)LAM)
      for (int i = 0, n = 0; i < 5; i++)
        for (int j = i; j < 5; j++) q[n++] += d * x[k - i] * x[k - j];
    for (int i = 0, n = 0; i < 5; i++)
      for (int j = i; j < 5; j++, n++) {
        const double m = i && j > i ? 2.0 : 1.0;
        ea[n] = (float)(m * r[j - i] / r[0]), ew[n] = q[0] > 0.0 ? (float)(m * q[n] / q[0]) : 0.0f;
      }
    if (q[0] > 0.0) on |= 1u << E_W;
  }

  // Stage s's masses: the blocks' (0), block g's entries' (1)
  void stage(int s, int b, int g) {
    const int o = N * g;
    LpV c[4][V], cc[10][V], c2[V], z[V];
    for (int k = 0; k < 4; k++)
      for (int v = 0; v < V; v++) c[k][v] = lp_ld(u[s][k] + o + LP_W * v);
    for (int i = 0, n = 0; i < 4; i++)
      for (int j = i; j < 4; j++, n++)
        for (int v = 0; v < V; v++) cc[n][v] = c[i][v] * c[j][v];
    for (int v = 0; v < V; v++) c2[v] = cc[0][v] + cc[4][v] + cc[7][v] + cc[9][v];
    if (on >> E_W & 1) form(ew, cc, z), error(E_W, ew, c, z);
    if (on >> E_A & 1) form(ea, cc, z), error(E_A, ea, c, z);  // (z the autocorrelation's from here on)
    if (on >> D_H & 1) dist(D_H, al, c, c2);
    for (int i = 0; i < 3; i++)
      if (on >> (D_P + i) & 1) {
        dist(D_P + i, pt[i], c, c2);
        if (on >> (R_P + i) & 1) metric(R_P + i, pt[i], c, z);
        memset(F[IS + i], 0, sizeof F[0]);
        const int k = s ? pv[i] - o : pv[i] >> 6;
        if (k >= 0 && k < N) F[IS + i][k / LP_W][k % LP_W] = 1.0f;
      }
    for (int i = 0; i < 2; i++)
      if (on >> (D_T + i) & 1) dist(D_T + i, ct[i], c, c2), metric(R_T + i, ct[i], c, z);
    count(N_S, cs[s] + o, s ? 0.02f : 1.0f), count(N_B, cb[s][b] + o, s ? 0.05f : 0.3f);
    masses(s, cls, on);
  }
  static INLINE void form(const float* e, const LpV (*cc)[V], LpV* z) {  // (the pairs' part of the form e)
    for (int v = 0; v < V; v++) z[v] = cc[0][v] * e[5];
    for (int n = 1; n < 10; n++)
      for (int v = 0; v < V; v++) z[v] += cc[n][v] * e[5 + n];
  }
  INLINE void error(int k, const float* e, const LpV (*c)[V], const LpV* z) {
    for (int v = 0; v < V; v++) {
      const LpV x = c[0][v] * e[1] + c[1][v] * e[2] + c[2][v] * e[3] + c[3][v] * e[4];
      F[k][v] = lp_ln(lp_max((e[0] - 2.0f * x) + z[v], lp_all(1e-6f)));
    }
  }
  // the distance from a, by the codewords' own forms z: in the metric whose product of a's with them is d's
  INLINE void apart(int k, const float* a, const float* d, const LpV (*c)[V], const LpV* z) {
    const float q = a[0] * d[0] + a[1] * d[1] + a[2] * d[2] + a[3] * d[3];
    for (int v = 0; v < V; v++) {
      const LpV x = c[0][v] * d[0] + c[1][v] * d[1] + c[2][v] * d[2] + c[3][v] * d[3];
      F[k][v] = lp_sqrt(lp_max((z[v] - 2.0f * x) + q, lp_all(0.0f)));
    }
  }
  INLINE void dist(int k, const float* a, const LpV (*c)[V], const LpV* c2) { apart(k, a, a, c, c2); }
  INLINE void metric(int k, const float* a, const LpV (*c)[V], const LpV* z) {
    float d[4];
    for (int i = 0; i < 4; i++) {
      d[i] = a[i];
      for (int j = 0; j < 4; j++)
        if (j != i) d[i] += a[j] * ea[j < i ? i - j : j - i];
    }
    apart(k, a, d, c, z);
  }
  INLINE void count(int k, const U16* n, float a) {
    for (int v = 0; v < V; v++) {
      LpI x;
      for (int i = 0; i < LP_W; i++) x[i] = n[LP_W * v + i];
      F[k][v] = lp_ln(__builtin_convertvector(x, LpV) + a);
    }
  }
  void known(int s, int v) { learn(s, cls, on, v); }  // (stage s's was its v-th)
  static void more(U16* c, int n, int v) {  // (one more v; all the n halved where its count is full)
    if (++c[v] == 65535)
      for (int k = 0; k < n; k++) c[k] >>= 1;
  }
  void seen(int b, int v) {  // (a predictor of subband b was v)
    more(cs[0], 64, v >> 6), more(cb[0][b], 64, v >> 6), more(cs[1], 4096, v), more(cb[1][b], 4096, v);
  }
  void done(int ch, int b, int v) {  // (the predictor was v)
    seen(b, v);
    Last& l = last[ch][b];
    l.v = v, l.on = on >> D_H & 1;
    memcpy(l.al, al, sizeof al);
  }
};
