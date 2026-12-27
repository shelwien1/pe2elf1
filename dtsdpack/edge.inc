// edge.inc -- the centres moved by the errors of the samples about (since format 263): those of the channels after in
// the group of 8 slots before the one at hand, and of the channels before and the subband below in it, slot by slot.
// Each of a source's 8 slots has a gain of its own for each slot of the group, a least squares one, shrunk by how far
// it stands above its noise: most say nothing, those next to each other in time, across the bank's channels' and
// subbands' overlaps, now and then something.
struct Edge {
  enum { NE = 11, NB = 7 };  // the sources, the first NB of the group before, for the group's first 3 slots alone
  // what a group leaves of the sums; the errors' squares' prior; the gains' noise: under the root of TC (and the
  // logistic's variance in its scales, 3.3) deviations of it they're 0
  static constexpr float LAM = 0.9995f, KP = 30.0f, TC = 3.19f * 3.3f;
  // the sums of the products of a source's slot's errors with what is left of the group's slots' (its lanes), and of
  // its slots' squares
  LpV p[NCH][NSUB][NE][8], x[NCH][NSUB][NE];
  LpV* cp;
  LpV* cx;
  LpV u[NE];  // (the sources' errors)
  U8 k[NE];
  int n;                             // (how many there are, which)
  alignas(32) float y[8], t[8];  // how far each slot's centre goes, in its scales; what was left without
  // channel c's subband b's group g; on, from the subband's first values on or not
  void band(const Trim& T, int c, int b, S64 g, bool on) {
    static const S8 at[NE][2] = {{1, 0}, {1, -1},  {1, 1},  {2, 0},  {2, -1}, {2, 1},
                                 {3, 0}, {-1, -1}, {-1, 1}, {0, -1}, {-2, 0}};
    const LpV z = lp_all(0.0f), one = lp_all(1.0f);
    LpV s = z;
    n = 0, cp = p[c][b][0], cx = x[c][b], lp_st(t, z);
    for (int i = 0; on && i < NE; i++) {
      const int e = c + at[i][0], f = b + at[i][1];
      const S64 h = i < NB ? g - 1 : g;
      const int o = (int)(h & (Trim::RG - 1));
      if (e < 0 || e >= NCH || f < 0 || f >= NSUB || T.zg[e][f][o] != h + 1) continue;
      const LpV v = lp_ld(T.z[e][f][o]), d = cx[i] + KP, a = v / d, m = d * TC;
      const LpV* const P = cp + 8 * i;
      for (int q = 0; q < 8; q++) s += P[q] * a[q] * lp_max(one - m[q] / (P[q] * P[q] + 1e-9f), z);
      k[n] = (U8)i, u[n++] = v;
    }
    lp_st(y, lp_max(lp_min(s, lp_all(2.0f)), lp_all(-2.0f)));
  }
  // the group known: t
  void learn() {
    const LpV e = lp_max(lp_min(lp_ld(t), lp_all(4.0f)), lp_all(-4.0f)),
              e3 = LP_MIX(e, lp_all(0.0f), 0, 1, 2, 8, 8, 8, 8, 8);
    for (int i = 0; i < n; i++) {
      LpV* const P = cp + 8 * k[i];
      const LpV v = u[i], w = k[i] < NB ? e3 : e;
      for (int q = 0; q < 8; q++) P[q] = (P[q] + w * v[q]) * LAM;
      cx[k[i]] = (cx[k[i]] + v * v) * LAM;
    }
  }
};
