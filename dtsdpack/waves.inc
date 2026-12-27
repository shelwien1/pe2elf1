// waves.inc -- where within a slot the sound is (since format 260). The errors of a channel's samples,
// in their scales, are as flat along the subbands as the predictors leave them, but not along time: an
// attack makes them loud for a few samples of the 32 a slot is. Then the errors of the subbands of a
// slot and of those beside it go together, as the filter bank's waves meet there. So the errors known
// are made a signal again, by the core's analysis filters turned round (their middle 192 samples), with
// its quadrature; that signal's energy says when it is loud, against the 96 samples about; and the
// errors to come are first the analysis of the signal weighted by that, second the analysis of the
// signal of the channel before by how the two channels' go together there.
struct Waves {
  enum {
    TL = 192, TV = TL / LP_W,  // the filters' middle, its first sample T0
    T0 = 256 - TL / 2,
    NK = 7 + TL / 32,          // the window of 8 slots, by 32 samples, by 8; that of the slots before in it
    NV = 4 * NK, PV = TV - 4
  };
  // the filter banks' (perfect or not) subbands' waves and their quadratures, energy 1 (made where needed)
  LpV at[2][NSUB][2][TV];
  bool made[2];
  // each channel's signal and quadrature, of all its errors so far, and its group (1 more, 0 none)
  LpV s[NCH][2][NV];
  S64 sg[NCH];
  // of the channel at hand: the same of the subbands so far, each step down .87 times as much, and of the
  // slots before; the channel's before's energy, and its signal over that smoothed
  LpV r[2][NV], h[2][PV], e1[NV], m1[NV];
  bool pc;
  // the errors the 8 slots' analyses say, by the channel's own signal and by the one's before; the logs
  // of the slots' energies over their mean, and of that
  LpV p, p2, er;
  float em;

  void make(int f) {
    // (cos k pi / 128, k odd, times 2^62: COSQ's first row has -cos (2 i - 63) pi / 128)
    auto cs = [](int k) {
      k = (k < 0 ? -k : k) & 255;
      if (k > 128) k = 256 - k;
      return k < 64 ? -(double)COSQ[0][(63 - k) >> 1] : (double)COSQ[0][(63 - (128 - k)) >> 1];
    };
    const S64* const fir = f ? FIR_PERFECT : FIR_NONPERFECT;
    double q = 0.0;
    for (int m = 0; m < 512; m++) q += (double)fir[m] * (double)fir[m];
    q = 1.0 / (sqrt(q * 0.5) * 4611686018427387904.0);
    for (int b = 0; b < NSUB; b++)
      for (int m = 0; m < TL; m++) {
        const int k = (2 * b + 1) * (2 * ((T0 + m) & 63) - 95);
        const double a = (double)fir[T0 + m] * ((b + 1) & 2 ? q : -q);
        at[f][b][0][m / LP_W][m % LP_W] = (float)(a * cs(k)), at[f][b][1][m / LP_W][m % LP_W] = (float)(a * cs(k - 64));
      }
    made[f] = true;
  }
  // the window's 32 samples from 32 K on: what the slots there add
  template <int K>
  INLINE void put(const LpV* w, const LpV (*a)[TV], LpV* s0, LpV* s1) {
    enum { J0 = K < 6 ? 0 : K - 5, J1 = K < 8 ? K : 7 };
    for (int i = 0; i < 4; i++) {
      LpV u = w[J0] * a[0][4 * (K - J0) + i], v = w[J0] * a[1][4 * (K - J0) + i];
#pragma GCC unroll 8
      for (int j = J0 + 1; j <= J1; j++) u += w[j] * a[0][4 * (K - j) + i], v += w[j] * a[1][4 * (K - j) + i];
      const int n = 4 * K + i;
      s0[n] += u, s1[n] += v, r[0][n] = r[0][n] * 0.853f + u, r[1][n] = r[1][n] * 0.853f + v;
    }
  }
  // the errors z of channel c's 8 samples of subband b known
  void learn(int c, int b, int f, const float* z) {
    LpV w[8];
    for (int j = 0; j < 8; j++) w[j] = lp_all(z[j]);
    const LpV (*const a)[TV] = at[f][b];
    LpV *const s0 = s[c][0], *const s1 = s[c][1];
    put<0>(w, a, s0, s1), put<1>(w, a, s0, s1), put<2>(w, a, s0, s1), put<3>(w, a, s0, s1), put<4>(w, a, s0, s1);
    put<5>(w, a, s0, s1), put<6>(w, a, s0, s1), put<7>(w, a, s0, s1), put<8>(w, a, s0, s1), put<9>(w, a, s0, s1);
    put<10>(w, a, s0, s1), put<11>(w, a, s0, s1), put<12>(w, a, s0, s1);
  }
  // v smoothed by its sums of 4: each by how far its middle is, 0 from 8 on (64 times a mean about; none past the ends)
  static INLINE void smooth(LpV* v) {
    alignas(32) float t[2 * NV + 2 * LP_W];
    float* const s = t + LP_W;
    lp_st(t, lp_all(0.0f)), lp_st(s + 2 * NV, lp_all(0.0f));
    for (int n = 0; n < NV; n += 4) {
      const LpV q = lp_hadd(lp_hadd(v[n], v[n + 1]), lp_hadd(v[n + 2], v[n + 3]));
      lp_st(s + 2 * n, LP_MIX(q, q, 0, 4, 1, 5, 2, 6, 3, 7));
    }
    const LpV a = {5.5f, 4.5f, 3.5f, 2.5f, 1.5f, 0.5f, 0.0f, 0.0f}, d = lp_rev(a);
    const LpV b = {6.5f, 7.5f, 7.5f, 6.5f, 5.5f, 4.5f, 3.5f, 2.5f}, c = lp_rev(b);
    for (int n = 0; n < NV; n++) {
      const float* const q = s + 2 * n;
      v[n] = (lp_all(q[-1]) * a + lp_all(q[0]) * b) + (lp_all(q[1]) * c + lp_all(q[2]) * d);
    }
  }
  // channel c's next group's, g its number
  void begin(int c, S64 g) {
    const LpV zr = lp_all(0.0f);
    for (int q = 0; q < 2; q++) {
      const bool on = sg[c] == g;
      for (int n = 0; n < PV; n++) s[c][q][n] = on ? s[c][q][n + 32] : zr, h[q][n] = s[c][q][n] * 0.2f;
      for (int n = PV; n < NV; n++) s[c][q][n] = zr;
      for (int n = 0; n < NV; n++) r[q][n] = zr;
    }
    sg[c] = g + 1, pc = c && sg[c - 1] == g + 1;
    if (!pc) return;
    const LpV *const a = s[c - 1][0], *const b = s[c - 1][1];
    for (int n = 0; n < NV; n++) m1[n] = a[n] * a[n] + b[n] * b[n], e1[n] = m1[n] * 0.02f;
    smooth(m1);
    for (int n = 0; n < NV; n++) m1[n] = a[n] / (m1[n] + 64.0f);
  }
  // the 8 slots' analyses of t by subband b's wave a
  static INLINE LpV ana(const LpV* a, const LpV* t) {
    LpV q[8];
    for (int k = 0; k < 8; k += 4) {
      LpV q0 = a[0] * t[4 * k], q1 = a[0] * t[4 * k + 4], q2 = a[0] * t[4 * k + 8], q3 = a[0] * t[4 * k + 12];
      for (int i = 1; i < TV; i++) {
        const LpV* const u = t + 4 * k + i;
        q0 += a[i] * u[0], q1 += a[i] * u[4], q2 += a[i] * u[8], q3 += a[i] * u[12];
      }
      q[k] = q0, q[k + 1] = q1, q[k + 2] = q2, q[k + 3] = q3;
    }
    return lp_sums(q);
  }
  // the errors to expect of subband b's 8 samples of channel c's group g, by filter bank f
  void band(int c, int b, S64 g, int f) {
    if (!made[f]) make(f);
    if (sg[c] != g + 1) begin(c, g);
    LpV e[NV], x[NV];
    const LpV *const s0 = s[c][0], *const a0 = s[c ? c - 1 : 0][0], *const a1 = s[c ? c - 1 : 0][1];
    for (int n = 0; n < NV; n++) {
      const LpV u = n < PV ? r[0][n] + h[0][n] : r[0][n], v = n < PV ? r[1][n] + h[1][n] : r[1][n];
      e[n] = u * u + v * v;
      if (pc) x[n] = u * a0[n] + v * a1[n], e[n] += e1[n];
    }
    // (the energy by 32 samples, one of 0 at either end)
    alignas(32) float t[NK + 2 + 8];
    t[0] = 0.0f;
    for (int k = 0; k < NK; k++) t[k + 1] = lp_sum((e[4 * k] + e[4 * k + 1]) + (e[4 * k + 2] + e[4 * k + 3]));
    for (int k = NK + 1; k < NK + 10; k++) t[k] = 0.0f;
    const LpV* const a = at[f][b][0];
    const LpV mx = lp_all(6.0f);
    LpV y[NV];
    for (int k = 0; k < NK; k++) {
      const LpV m = lp_all((t[k] + t[k + 1] + t[k + 2]) * (1.0f / 96.0f) + 4.0f);
      for (int n = 4 * k; n < 4 * k + 4; n++) {
        const LpV g = e[n] / (m + e[n]);
        y[n] = g * lp_sqrt(lp_sqrt(g)) * s0[n];
      }
    }
    p = lp_max(lp_min(ana(a, y) * 4.0f, mx), -mx), p2 = lp_all(0.0f);
    if (pc) {
      smooth(x);
      for (int n = 0; n < NV; n++) x[n] = x[n] * m1[n];
      p2 = lp_max(lp_min(ana(a, x) * 3.0f, mx), -mx);
    }
    // (the slots' energies, by the filters' there)
    const LpV q = (lp_ld(t + 1) + lp_ld(t + 6)) * (0.006f / 32) + (lp_ld(t + 2) + lp_ld(t + 5)) * (0.03f / 32) +
                  (lp_ld(t + 3) + lp_ld(t + 4)) * (0.464f / 32);
    const float qm = lp_sum(q) * 0.125f;
    er = lp_ln((q + 1.0f) / (qm + 1.0f)) * 0.5f, em = lp_ln(lp_all(qm + 0.5f))[0] * 0.5f;
  }
};
