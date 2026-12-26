// cls.inc -- the class of a sample's index (since format 260): which of 15 it falls in, 0, 1, 2, 3, 4 to
// 7, 8 to 15, 16 to 31 or 32 on, on either side of the index nearest its outside prediction, in one step
// of the range coder. The masses the prediction gives the classes, corrected in their logarithms, by a
// weight of each class and by three factors, of the logarithms, of their squares and of their odd parts
// about 0; each weight and factor the sum of those of the rows the sample's contexts pick, a row of each
// set, learned as they go by the price's gradient over the curvature each has had, by a least step or more.
// The rows of most sets start, as a sample first picks each, from what those of some of their contexts came
// to on the 12 test pieces (clstab.inc), the others from 0.
#include "clstab.inc"
struct Cls {
  // the sets: how many rows each has, their first step
#define CLS_SETS(X)                                                                                             \
  X(24, 0.006f) X(2240, 0.006f) X(640, 0.006f) X(192, 0.003f) X(5376, 0.003f) X(896, 0.0015f) X(320, 0.0015f)   \
  X(320, 0.0015f) X(640, 0.003f) X(1, 0.03f)
#define CLS_ONE(n, s) +1
#define CLS_SUM(n, s) +n
#define CLS_ROWS(n, s) n,
#define CLS_STEP(n, s) s,
  enum { NS = 0 CLS_SETS(CLS_ONE), NR = 0 CLS_SETS(CLS_SUM) };
  // a row: the classes' weights, of 0 and the residual's positive side's and of the negative's (its lane 0
  // none), and the factors' (its lane 7 whether the row has started); how far the step of each has come down
  // from its first
  struct Row {
    LpV w[3], d[3];
  };
  // one more set's, by the subband's last magnitude: without the factors
  struct RowL {
    LpV w[2], d[2];
  };
  enum { NL = 32 * NSUB };
  static constexpr float SL = 0.012f;                           // (its first step)
  static constexpr float SF = 1.5e-4f, FLO = 1e-5f, OC = 2.0f;  // (the least step; a share's floor; the odd part's top)
  static constexpr float K0 = 0.5477226f, K1 = 0.5477226f;      // (the logarithms' scale, their squares')
  static constexpr float P0 = 50.0f, PF = 5e-4f;                // (the powers' first curvature, their least step)
  static constexpr int NB = 16;
  Row row[NR];
  RowL rowl[NL];
  Row* r[NS];
  RowL* rl;
  // (the sample's classes' logarithms, their squares and odd parts, as the factors take them; their shares)
  LpV la[2], lb[2], od, p[2];
  float tz;  // (the sum of the masses as they came)
  // the rows' level, 0 to 6: their first steps are 2^(lv/2) times their sets'. It goes by how far the last set's row,
  // the one all samples pick, has come from 0, so by how wrong the masses are throughout a stream; whether it has
  // been above 0
  int lv;
  bool up;
  // what the subbands' samples were: the last's magnitude but 0 and half its step, how many before it have
  // been its, when, how many times 0 since; the errors' running mean, in their scales
  struct Last {
    float a, h, e;
    int n;
    S64 t;
  } last[NCH][NSUB];
  // what else picks a sample's rows: its subband, ABITS and side of the subband's transient (0 none, 1 before, 2
  // after); the path that codes it (1 the z path), that's slow spread's class, ql (1 to 21), and its centre's against
  // that, nl (0 to 15); the budget's state, kind and pressure (bu, bk, bp: nw_budget()); the centre's index's,
  // nw_cx()'s
  struct At {
    int b, ab, tr, zp, ql, nl, bu, bk, bp, cx;
  };
  // inside a class, the powers of its parts' masses, by what it is and its mass, and their curvatures
  float pw[6][NB], ph[6][NB];
  LpV pl, pp;
  float *pa, *pc;

  // e^x of x -80 to 80 (pvmix.inc's)
  static INLINE LpV ex(LpV x) {
    const LpV z = x * 1.44269504f + 127.0f;
    const LpI k = __builtin_convertvector(z, LpI);
    const LpV f = z - __builtin_convertvector(k, LpV), g = f * f;
    const LpV a = 0.240159273f + 0.055818677f * f, b = 0.008990996f + 0.001879319f * f;
    return ((1.0f + 0.693151712f * f) + g * (a + g * b)) * (LpV)(k << 23);
  }
  static INLINE float s0(int k) {  // (a set's first step)
    static const float S0[NS] = {CLS_SETS(CLS_STEP)};
    return S0[k];
  }
  static INLINE LpV sel(LpI m, LpV a, float b) { return m ? a : lp_all(b); }
  // a row's first sample: its weights the tables' rows a and b
  static void start(Row& q, const S8* a, const S8* b) {
    float w[24] = {0.0f};
    for (int k = 0; k < 18; k++) w[k < 8 ? k : k + 1] = (float)((a ? a[k] : 0) + (b ? b[k] : 0)) * (1.0f / 128);
    w[23] = 1.0f;
    for (int k = 0; k < 3; k++) q.w[k] = lp_ld(w + 8 * k);
  }
  // (at each 8 samples of a subband)
  INLINE void level() {
    const LpV a = row[NR - 1].w[0], b = row[NR - 1].w[1];
    const float s = lp_sum(a + b), q = lp_sum(a * a + b * b) - s * s * (1.0f / 16);
    // (1 + 2 (q - 1.2) past 2^(1/4), 2^(3/4) and so on to 2^(11/4))
    static const float T[6] = {1.295f, 1.54f, 1.89f, 2.38f, 3.08f, 4.07f};
    lv = 0;
    for (float t : T) lv += q > t;
    up |= lv != 0;
  }
  // a row's steps, as they would have come down from the level's first step rather than the one's it was last picked at
  // (that in the lane of its second d that has no weight)
  INLINE void relevel(LpV* d, int n, float f) {
    static const float V[7] = {1.0f, 0.70710678f, 0.5f, 0.35355339f, 0.25f, 0.17677670f, 0.125f};
    const int o = (int)d[1][0];
    if (o == lv) return;
    const float c = (V[lv] - V[o]) / f;
    for (int k = 0; k < n; k++) d[k] = f - 1.0f / (1.0f / lp_max(f - d[k], lp_all(SF)) + c);
    d[1][0] = (float)lv;
  }
  // a sample's rows, one a set: s its contexts, q its subband's last ones, at its slot, ss its step, ns its scale,
  // z whether its centre's index is 0, nd how its masses are made (1 a cell for each |v|, 2 a budget, 4 two logistics)
  INLINE void pick(const At& s, const Last& q, S64 at, float ss, double ns, bool z, int nd) {
    int e;
    const double m = nw_frexp(ns, &e);
    const int n = clip(2 * e + (m >= 0.70710678118654752440 ? 1 : 0) + 6, 0, 23);  // (floor(2 log2 ns) + 8)
    const float a = q.a * (1.0f / (ss < 1.0f ? 1.0f : ss));
    // (the last magnitude but 0, in this step, and how often it was that before, where within 64 slots)
    int v = 0;
    if (z && q.n && at - q.t < 64)
      v = 4 * (a < 0.5f ? 7 : a < 1.5f ? 1 : a < 2.5f ? 2 : a < 3.5f ? 3 : a < 4.5f ? 4 : a < 6.5f ? 5 : 6) +
          imin(q.n - 1, 3);
    const int d = clip(s.ql - n + 4, 0, 7), u = clip((int)(q.e * 4.0f), 0, 15);  // (the slow spread against the scale)
    rl = &rowl[s.b * 32 + v];
    const int x[NS] = {n,
                       (s.cx * 8 + s.bp) * 28 + s.ab,
                       (u * 8 + nd) * 5 + s.bk,
                       (s.bp * 8 + s.bu) * 3 + s.tr,
                       (n * 8 + d) * 28 + s.ab,
                       s.ab * 32 + s.b,
                       (s.cx * 16 + s.nl) * 2 + s.zp,
                       s.b * 10 + s.cx,
                       (s.cx * 8 + d) * 8 + nd,
                       0};
    static const int N[NS] = {CLS_SETS(CLS_ROWS)};
    Row* p_ = row;
    for (int k = 0; k < NS; k++) r[k] = p_ + x[k], p_ += N[k];
    auto first = [&](int k) { return r[k]->w[2][7] == 0.0f; };
    if (first(0)) start(*r[0], CLS_NS[n], nullptr);
    if (first(1)) start(*r[1], CLS_AB[s.ab * 8 + s.bp], CLS_CX[s.cx]);
    if (first(2)) start(*r[2], CLS_VA[u], nullptr);
    if (first(3)) start(*r[3], CLS_BU[s.bp * 8 + s.bu], nullptr);
    if (first(6)) start(*r[6], CLS_NL[s.nl * 2 + s.zp], nullptr);
    if (first(8)) start(*r[8], CLS_DQ[d * 8 + nd], nullptr);
    if (up) {
      for (int k = 0; k < NS; k++) relevel(r[k]->d, 3, s0(k));
      relevel(rl->d, 2, SL);
    }
  }
  // the classes' frequencies q, each 1 or more where there can be one, by the masses past 1/2, 3/2, 5/2,
  // 7/2, 15/2, 31/2, 63/2 and the end on the positive side, P, and on the negative, N, and 0's, m; hi and lo the
  // greatest there may be on either side
  INLINE void shares(LpV P, LpV N, float m, float hi, float lo, LpI* q) {
    const LpV zr = lp_all(0.0f), first = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 8.0f, 16.0f, 32.0f};
    const LpV m0 = lp_all(m > 0.0f ? m : 0.0f);
    const LpV a = LP_MIX(lp_max(LP_MIX(P, P, 0, 0, 1, 2, 3, 4, 5, 6) - P, zr), m0, 8, 1, 2, 3, 4, 5, 6, 7);
    const LpV b = lp_max(LP_MIX(N, N, 0, 0, 1, 2, 3, 4, 5, 6) - N, zr);
    const LpI fa = first <= lp_all(hi), fb = (first <= lp_all(lo)) & LpI{0, -1, -1, -1, -1, -1, -1, -1};
    const float t = lp_sum(a + b), i = t > 1e-30f ? 1.0f / t : 0.0f;
    tz = t;
    const LpV A = lp_ln(a * i + FLO), B = lp_ln(b * i + FLO), h = (A - B) * 0.5f;
    od = LP_MIX(lp_max(lp_min(h, lp_all(OC)), lp_all(-OC)), zr, 8, 1, 2, 3, 4, 5, 6, 7);
    la[0] = A * K0, la[1] = B * K0, lb[0] = A * A * (-0.125f * K1), lb[1] = B * B * (-0.125f * K1);
    LpV u = rl->w[0], v = rl->w[1], f = zr;
    for (int k = 0; k < NS; k++) u += r[k]->w[0], v += r[k]->w[1], f += r[k]->w[2];
    const LpV f0 = lp_all(f[0]), f1 = lp_all(f[1]), f2 = lp_all(f[2]), top = lp_all(60.0f);
    const LpV x = (A + u) + (la[0] * f0 + lb[0] * f1) + od * f2, y = (B + v) + (la[1] * f0 + lb[1] * f1) - od * f2;
    const LpV ea = sel(fa, ex(lp_max(lp_min(x, top), -top)), 0.0f);
    const LpV eb = sel(fb, ex(lp_max(lp_min(y, top), -top)), 0.0f);
    const float iz = 1.0f / lp_sum(ea + eb);
    p[0] = ea * iz, p[1] = eb * iz;
    q[0] = (__builtin_convertvector(p[0] * (float)(CO_ONE - 16), LpI) + 1) & fa;
    q[1] = (__builtin_convertvector(p[1] * (float)(CO_ONE - 16), LpI) + 1) & fb;
  }
  // the class known, k, 8 more on the negative side: the rows' steps
  INLINE void learn(int k) {
    const LpV zr = lp_all(0.0f), one = lp_all(1.0f);
    const LpI n = {0, 1, 2, 3, 4, 5, 6, 7}, c = {k, k, k, k, k, k, k, k};
    const int s = k >> 3, l = k & 7;
    const LpV t[8] = {p[0] * la[0] + p[1] * la[1],
                      p[0] * lb[0] + p[1] * lb[1],
                      (p[0] - p[1]) * od,
                      zr,
                      p[0] * la[0] * la[0] + p[1] * la[1] * la[1],
                      p[0] * lb[0] * lb[0] + p[1] * lb[1] * lb[1],
                      (p[0] + p[1]) * od * od,
                      zr};
    const LpV e = lp_sums(t), m = LP_MIX(e, zr, 0, 1, 2, 8, 8, 8, 8, 8), m2 = LP_MIX(e, zr, 4, 5, 6, 8, 8, 8, 8, 8);
    const LpV g[3] = {sel(n == c, one, 0.0f) - p[0], sel(n + 8 == c, one, 0.0f) - p[1],
                      LpV{la[s][l], lb[s][l], s ? -od[l] : od[l], 0.0f, 0.0f, 0.0f, 0.0f, 0.0f} - m};
    const LpV h[3] = {p[0] * (1.0f - p[0]), p[1] * (1.0f - p[1]), m2 - m * m};
    auto step = [&](LpV& w, LpV& d, float s0, int j) {
      const LpV a = lp_max(s0 - d, lp_all(SF));
      w += a * g[j], d += a * a * h[j];
    };
    for (int q = 0; q < NS; q++)
      for (int j = 0; j < 3; j++) step(r[q]->w[j], r[q]->d[j], s0(q), j);
    for (int j = 0; j < 2; j++) step(rl->w[j], rl->d[j], SL, j);
  }
  // 8 parts of what is left, e the masses past each, t0 those past before them, f where there can be one:
  // their frequencies q, by a power of their masses, by the kind c and what the mass is of the whole
  INLINE void parts(LpV e, float t0, LpI f, int c, LpI* q) {
    const LpV b = LP_MIX(LP_MIX(e, e, 0, 0, 1, 2, 3, 4, 5, 6), lp_all(t0), 8, 1, 2, 3, 4, 5, 6, 7) - e;
    const LpV a = sel(f, lp_max(b, lp_all(0.0f)), 0.0f);
    const float t = lp_sum(a), i = t > 1e-30f ? 1.0f / t : 0.0f;
    S32 w;
    memcpy(&w, &t, sizeof w);
    w = 126 - (w >> 23), w = w < 0 ? 0 : w > NB - 1 ? NB - 1 : w;  // (halvings)
    pa = &pw[c][w], pc = &ph[c][w];
    pl = lp_ln(a * i + FLO);
    const LpV x = sel(f, ex(lp_max(pl * (1.0f + *pa), lp_all(-60.0f))), 0.0f);
    pp = x * (1.0f / lp_sum(x));
    *q = (__builtin_convertvector(pp * (float)(CO_ONE - 8), LpI) + 1) & f;
  }
  INLINE void learn_part(int k) {
    const LpV u = pp * pl;
    const float m = lp_sum(u), v = lp_sum(u * pl) - m * m, s = 1.0f / (*pc + P0);
    *pa += (s > PF ? s : PF) * (pl[k] - m), *pc += v;
  }
};
