// trim.inc -- the last touch on the samples' logistic (since format 260): how far its centre moves, in
// its scales, and what its scale is times, by two linear models of what the predictors, the levels and
// the errors about the sample say, learned as they go by the price's gradient. Their weights are sums
// of several, every sample's, its scale's class's, that and its channel's, its slot's of the 8, its
// subband's group's, its channel's, its channel's subband's and ADPCM's, each taking its share of the
// step: what holds everywhere all learn at once, the rest where it is. And those of the errors about
// have a part times how those have gone with the subband's own lately: their slopes over this group of
// 8 slots' subbands, the subband's last groups and the channel's.
#include "waves.inc"
struct Trim {
  static constexpr float TH = 0.3f;  // (how far the waves' errors go to the moved centres')
  enum {
    NX = 3,         // the centre's inputs, by 8
    NY = 2,         // the scale's, by 8, those new at every sample
    NZ = NX + NY,   // then those of what is known before the subband's 8 at hand, and those the same for all 8,
    NW = NZ + 2,    // whose steps wait for these
    RG = 8,         // the groups of 8 slots whose errors are kept (a power of 2)
    NK = 7, NG = 5  // the scales' classes, the subbands' groups
  };
  // the shares of the step: the slot's, the scale's class's and that with the channel WJ, the rest's
  // together WT (every sample's 1 and ADPCM's, the subband's group's 2, the channel's, its subband's)
  static constexpr float WJ = 0.5f, WT = 13.5f;
  // each channel's subbands' last errors, in their scales, and the logs of their sizes, by the group,
  // and which it is (1 more, 0 none); those logs' running mean
  alignas(64) float z[NCH][NSUB][RG][2 * LP_W];
  S64 zg[NCH][NSUB][RG];
  float av[NCH][NSUB];
  // each channel's slots' sums of those logs, by the group, how many, and which it is
  LpV sm[NCH][RG], sn[NCH][RG];
  S64 sg[NCH][RG];
  LpV wa[NW], wk[NK][NZ], wkc[NCH][NK][NZ], wj[LP_W][NZ], wg[NG][NW], wc[NCH][NW], wb[NCH][NSUB][NW], wp[2][NW];
  LpV wjr[5], wjc[LP_W];  // (the slots' of those that wait, an input's 8 slots' together)
  // the weights of the errors about (x[1]) times their slopes: those over the group's subbands so far, the
  // subband's and the channel's; the slopes; the sums they are from, of the products and of the squares
  LpV ua[3], ug[NG][3], uc[NCH][3], ub[NCH][NSUB][3], sl[3];
  LpV az, ay, bz[NCH][NSUB], by[NCH][NSUB], gz[NCH], gy[NCH], pz, py;
  S64 cg;  // (the group and channel of az and ay, 1 more)
  // the subband's 8 samples at hand: the sum of the weights but its scale's class's, as it is and as
  // it was before them; the neighbours' errors by the sample; its own and their sizes' logs, the last
  // group's before them; the sample's inputs; the level's change; the rows of the scale's inputs, what
  // they and the constant ones make, the constant ones; the scale's gradients; which slots are coded
  LpV w[NW], w0[NZ], nb[LP_W], x[NZ], uv, ro[8], ry, rc;
  alignas(32) float ow[2 * LP_W], om[2 * LP_W], gs[LP_W], on[LP_W];
  alignas(32) float zw[LP_W];  // (the waves' errors: TH of the way from those kept to those of the moved centres)
  float *zp, *ap;  // (the group's errors, in z; the subband's mean, in av)
  int cc, cb, cf, kg, kk, kp, pp;
  float ds;        // (what the scale is times)
  Waves wv;

  typedef double D4 __attribute__((vector_size(32)));
  // a's and b's 4 doubles as floats
  static INLINE LpV flo(D4 a, D4 b) {
#ifdef DTSD_AVX2
    const __m256 l = _mm256_castps128_ps256(_mm256_cvtpd_ps((__m256d)a));
    return (LpV)_mm256_insertf128_ps(l, _mm256_cvtpd_ps((__m256d)b), 1);
#else
    return LpV{(float)a[0], (float)a[1], (float)a[2], (float)a[3], (float)b[0], (float)b[1], (float)b[2], (float)b[3]};
#endif
  }
  static INLINE LpV cut(LpV v, LpV m) { return lp_max(lp_min(v, m), -m); }
  // e^x of -1.5 to 1.5 (within 2e-5 of it)
  static INLINE float ex(float x) {
    const float u = x * 0.125f, p = 1.0f + u * (1.0f + u * (0.5f + u * (1.0f / 6.0f + u * (1.0f / 24.0f))));
    const float q = p * p, r = q * q;
    return r * r;
  }
  static INLINE LpV ex(LpV x) {
    const LpV u = x * 0.125f, p = 1.0f + u * (1.0f + u * (0.5f + u * (1.0f / 6.0f + u * (1.0f / 24.0f))));
    const LpV q = p * p, r = q * q;
    return r * r;
  }
  // the steps of each input over 1 / (its mean square + 0.02)
  static INLINE const LpV* rate() {
#define TR_C(a) (2.2e-4f * (a))
#define TR_S(a) (4e-5f * (a))
    static const LpV R[NW] = {
        // the centre: the predictors' less it, the two memories of the long ones, the cascade's correction
        // (and without it), the blend's; the short fits'
        {TR_C(0.78f), TR_C(0.774f), TR_C(1.188f), TR_C(1.527f), TR_C(1.819f), TR_C(0.743f), TR_C(0.525f), TR_C(0.753f)},
        // the errors of the 3 channels before, of the 2 slots before, of the waves (waves.inc's two), of the
        // second subband below
        {TR_C(0.410f), TR_C(0.612f), TR_C(0.923f), TR_C(0.323f), TR_C(0.323f), TR_C(0.05f), TR_C(0.1f), TR_C(0.347f)},
        // it, its sign's side, with the level's change, the loops' and the long filter's moves, the last two values
        {TR_C(0.112f), TR_C(2.135f), TR_C(0.064f), TR_C(5.664f),
         TR_C(13.3f), TR_C(0.0913f), TR_C(1.153f), TR_C(1.193f)},
        // the scale: the logs of it, of |centre| over it, of the loops' factor, of the usual size of its values
        // over it and of the last two's over that; 1 over it, the errors' sizes' running mean
        {TR_S(0.84f), TR_S(1.312f), TR_S(9.183f), TR_S(2.378f),
         TR_S(3.224f), TR_S(3.227f), TR_S(0.584f), TR_S(2.952f)},
        // the surprises about, the last 4 errors' sizes, the two moves' squares
        {TR_S(2.650f), TR_S(3.564f), TR_S(1.155f), TR_S(1.155f), TR_S(1.155f), TR_S(1.155f), TR_S(4.05f), TR_S(18.08f)},
        // the errors' sizes of the two subbands below, the slot's means so far, this channel's and the one's
        // before; the slot's energy as waves.inc has it
        {TR_S(1.199f), TR_S(1.301f), TR_S(3.761f), TR_S(5.695f), TR_S(40.0f), 0.0f, 0.0f, 0.0f},
        // 1, the level's change, that of the channel after, how many samples the subband has had, ADPCM, ABITS,
        // the subband, the 8 slots' energy
        {TR_S(0.980f), TR_S(0.237f), TR_S(0.913f), TR_S(3.083f), TR_S(9.85f), TR_S(1.0f), TR_S(3.445f), TR_S(19.3f)}};
#undef TR_C
#undef TR_S
    return R;
  }
  // the last 8 samples' steps, to each of their weights
  INLINE void step() {
    const LpV* const R = rate();
    const LpV f = lp_ld(gs);
    LpV p[8];
    for (int n = 0; n < 8; n++) p[n] = ro[n] * f;
    for (int n = 0; n < 5; n++) wjr[n] += p[n] * (R[NZ][n] * WJ);
    for (int n = 0; n < 8; n++) wjc[n] += f * (rc[n] * R[NZ + 1][n] * WJ);
    w[NZ] = lp_sums(p) * R[NZ];
    w[NZ + 1] = rc * (lp_all(lp_sum(f)) * R[NZ + 1]);
    for (int k = 0; k < NW; k++) {
      const LpV d = k < NZ ? (w[k] - w0[k]) * (1.0f / WT) : w[k], e = d + d;
      wa[k] += d, wp[kp][k] += d, wg[kg][k] += e, wc[cc][k] += e, wb[cc][cb][k] += e;
    }
    // (the slopes': by how those moved the weight; then the sums the next slopes are from)
    const LpV d = (w[1] - w0[1]) * (1.0f / WT);
    static const float M[3] = {20.0f, 66.7f, 100.0f};
    for (int e = 0; e < 3; e++) {
      const LpV u = d * sl[e] * M[e];
      ua[e] += u, ug[kg][e] += u, uc[cc][e] += u, ub[cc][cb][e] += u;
    }
    LpV &bz_ = bz[cc][cb], &by_ = by[cc][cb], &gz_ = gz[cc], &gy_ = gy[cc];
    az = az * 0.845f + pz, ay = ay * 0.845f + py;
    bz_ = bz_ * 0.9392f + pz, by_ = by_ * 0.9392f + py;
    gz_ = gz_ * 0.9961f + pz, gy_ = gy_ * 0.9961f + py;
    pz = py = lp_all(0.0f);
    sm[cc][pp] += lp_ld(zp + LP_W), sn[cc][pp] += lp_ld(on);
    wv.learn(cc, cb, cf, zw);
  }
  // the subband's next group, its number g; q the constant inputs but the last and 1, the first the
  // level's change (how far, in scale factors); f the filter bank
  void band(int c, int b, S64 g, const float* q, int f) {
    if (zp) step();
    cc = c, cb = b, cf = f, kg = b < 1 ? 0 : b < 4 ? 1 : b < 8 ? 2 : b < 16 ? 3 : 4;
    const LpV zr = lp_all(0.0f), o1 = lp_all(1.0f);
    const S64 h = g * NCH + c + 1;
    if (cg != h) cg = h, az = ay = zr;
    kp = q[3] > 0.0f;
    for (int k = 0; k < NW; k++) w[k] = (wa[k] + wp[kp][k]) + (wg[kg][k] + wc[cc][k] + wb[cc][cb][k]);
    sl[0] = cut(az / (ay + 10.0f), o1), sl[1] = cut(bz[c][b] / (by[c][b] + 10.0f), o1);
    sl[2] = cut(gz[c] / (gy[c] + 10.0f), o1);
    for (int e = 0; e < 3; e++) w[1] += sl[e] * (ua[e] + ug[kg][e] + uc[c][e] + ub[c][b][e]);
    for (int k = 0; k < NZ; k++) w0[k] = w[k];
    const int p = (int)(g & (RG - 1)), o = (int)((g - 1) & (RG - 1));
    auto row = [&](int s, int k, int d, int e) {  // (the errors' or, e 8, the logs', of the group or, d 1, the last)
      const int i = d ? o : p;
      return s >= 0 && k >= 0 && k < NSUB && zg[s][k][i] == g + 1 - d ? lp_ld(z[s][k][i] + e) : zr;
    };
    wv.band(c, b, g, f);
    nb[0] = row(c - 1, b, 0, 0), nb[1] = row(c - 2, b, 0, 0), nb[2] = row(c - 3, b, 0, 0), nb[3] = nb[4] = zr;
    nb[5] = wv.p, nb[6] = wv.p2, nb[7] = row(c, b - 2, 0, 0);
    lp_turn(nb);
    if (sg[c][p] != g + 1) sg[c][p] = g + 1, sm[c][p] = sn[c][p] = zr;
    ro[0] = row(c, b - 1, 0, 8), ro[1] = row(c, b - 2, 0, 8), ro[2] = sm[c][p] / (sn[c][p] + 1.0f);
    ro[3] = c && sg[c - 1][p] == g + 1 ? sm[c - 1][p] / (sn[c - 1][p] + 1.0f) : zr;
    ro[4] = wv.er, ro[5] = ro[6] = ro[7] = zr;
    const float u = q[0] < -3.0f ? -3.0f : q[0] > 3.0f ? 3.0f : q[0];
    rc = LpV{1.0f, u, q[1], q[2], q[3], q[4], q[5], wv.em};
    {
      const LpV v = w[NZ];
      LpV y = lp_all(lp_sum(rc * w[NZ + 1]));
      for (int n = 0; n < 5; n++) y += ro[n] * (v[n] + wjr[n]);
      for (int n = 0; n < 8; n++) y += wjc[n] * rc[n];
      ry = y;
    }
    lp_st(ow, row(c, b, 1, 0)), lp_st(om, row(c, b, 1, 8));
    lp_st(ow + LP_W, zr), lp_st(om + LP_W, zr), lp_st(gs, zr), lp_st(on, zr), lp_st(zw, zr);
    zg[c][b][p] = g + 1, zp = z[c][b][p], ap = &av[c][b], pp = p, lp_st(zp, zr), lp_st(zp + LP_W, zr);
    uv = LpV{1.0f, 1.0f, u, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
  }
  // the group's j-th sample: c and s its centre and scale, in steps; m what the predictors say,
  // from the fit's value on, o that less c; lp and ec the loop predictor's and the long filter's moves; y1
  // and y2 the subband's last two values, in steps, l their usual size; ls the loops' factor of the scale;
  // w1 and w2 the surprises about. How far the centre moves, in scales; ds what the scale is times
  INLINE float at(int j, float c, float s, LpV m, float o, float lp, float ec, float y1, float y2, float l, float ls,
                  float w1, float w2) {
    const LpV one = lp_all(1.0f);
    const float i = 1.0f / s, e = c * i, h = 1.0f / l, i3 = 1.0f / (0.3f + s);
    x[0] = cut((m + o) * i, one * 4.0f);
    const float z1 = ow[LP_W - 1 + j], z2 = ow[LP_W - 2 + j];
    x[1] = nb[j] + LpV{0.0f, 0.0f, 0.0f, z1, z2, 0.0f, 0.0f, 0.0f};
    const LpV v = {e, e, e, lp, ec, (y1 - c) * i, y1 * h, y2 * h};
    x[2] = cut(v, LpV{8.0f, 1.0f, 4.0f, 4.0f, 4.0f, 6.0f, 4.0f, 4.0f}) * uv;
    const float ae = e < 0.0f ? -e : e, a1 = y1 < 0.0f ? -y1 : y1, a2 = y2 < 0.0f ? -y2 : y2;
    const LpV g = {s, 0.1f + ae, ls, l * i3, (0.3f + a1) * h, (0.3f + a2) * h, 1.0f, 1.0f};
    x[3] = lp_ln(lp_max(g, one * 1e-6f)) * LpV{0.5f, 0.5f, 2.0f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f} +
           LpV{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, i3, ap[0]};
    const float* const q = om + LP_W + j;
    x[4] = lp_min(LpV{w1, w2, q[-1], q[-2], q[-3], q[-4], lp * lp, ec * ec}, one * 4.0f);
    kk = (s >= 0.3f) + (s >= 0.45f) + (s >= 0.7f) + (s >= 1.0f) + (s >= 2.0f) + (s >= 4.0f);
    const LpV *const k0 = wk[kk], *const k1 = wkc[cc][kk], *const k2 = wj[j];
    auto W = [&](int q) { return (w[q] + k0[q]) + (k1[q] + k2[q]); };
    const float f = ry[j] + lp_sum(W(3) * x[3] + W(4) * x[4]);
    ds = ex(f < -1.5f ? -1.5f : f > 1.5f ? 1.5f : f);
    const float d = lp_sum(W(0) * x[0] + W(1) * x[1] + W(2) * x[2]);
    return d < -3.0f ? -3.0f : d > 3.0f ? 3.0f : d;
  }
  // (since format 262) The moves of the group's 8 samples at once as its first has them, at() done: d, the scales'
  // factors ds_, by at()'s inputs, each of the 8's in a vector (m[k] what predictor k says, less the fit's value), the
  // weights but their slots', the errors between 0, the logs of their sizes the subband's mean
  void all(LpV c, LpV s, const LpV* m, LpV o, LpV lp, LpV ec, LpV y1, LpV y2, LpV l, LpV ls, LpV w1, LpV w2, LpV& d,
           LpV& ds_) {
    const LpV zr = lp_all(0.0f), one = lp_all(1.0f), f4 = lp_all(4.0f), i = 1.0f / s, e = c * i, h = 1.0f / l,
              i3 = 1.0f / (0.3f + s);
    alignas(32) float oe[2 * LP_W], ol[2 * LP_W];
    lp_st(oe, lp_ld(ow)), lp_st(oe + LP_W, zr), lp_st(ol, lp_ld(om)), lp_st(ol + LP_W, lp_all(ap[0]));
    auto ln = [&](LpV v) { return lp_ln(lp_max(v, lp_all(1e-6f))); };
    LpV r[NZ][8];
    for (int k = 0; k < 8; k++) r[0][k] = cut((m[k] + o) * i, f4), r[1][k] = nb[k];
    lp_turn(r[1]), r[1][3] = lp_ld(oe + 7), r[1][4] = lp_ld(oe + 6);
    r[2][0] = cut(e, lp_all(8.0f)), r[2][1] = cut(e, one), r[2][2] = cut(e, f4) * uv[2], r[2][3] = cut(lp, f4),
    r[2][4] = cut(ec, f4);
    r[2][5] = cut((y1 - c) * i, lp_all(6.0f)), r[2][6] = cut(y1 * h, f4), r[2][7] = cut(y2 * h, f4);
    r[3][0] = ln(s) * 0.5f, r[3][1] = ln(0.1f + lp_abs(e)) * 0.5f, r[3][2] = ln(ls) * 2.0f, r[3][3] = ln(l * i3) * 0.5f;
    r[3][4] = ln((0.3f + lp_abs(y1)) * h) * 0.5f, r[3][5] = ln((0.3f + lp_abs(y2)) * h) * 0.5f, r[3][6] = i3,
    r[3][7] = lp_all(ap[0]);
    r[4][0] = w1, r[4][1] = w2, r[4][6] = lp * lp, r[4][7] = ec * ec;
    for (int k = 2; k < 6; k++) r[4][k] = lp_ld(ol + 9 - k);
    for (int k = 0; k < 8; k++) r[4][k] = lp_min(r[4][k], f4);
    LpV v[2] = {zr, ry};
    for (int n = 0; n < NZ; n++) {
      const LpV W = w[n] + (wk[kk][n] + wkc[cc][kk][n]);
      for (int k = 0; k < 8; k++) v[n >= NX] += r[n][k] * W[k];
    }
    d = cut(v[0], lp_all(3.0f)), ds_ = ex(cut(v[1], lp_all(1.5f)));
  }
  // the sample known: v, lo and hi it, the least and the greatest there may be, less the centre it was
  // coded about, s its scale before at()'s ds; ez its error from the centre as at() had it, in that scale; bo whether a
  // budget weighed the masses, then bc and bs how their sum's log goes with the centre, in scales, and the scale's log
  INLINE void learn(int j, float v, float lo, float hi, float s, float ez, bool bo, float bc, float bs) {
    const LpV* const R = rate();
    // (the gradient of the log of the logistic's mass over the value's bin, of its mass from lo on to hi:
    // in the centre, F the logistic's distribution, F(v - 1/2) + F(v + 1/2) less the same of the ends; in
    // the scale's log, a and b a bin's ends and f F's density, -(a (1 - F(a) - F(b)) + (b - a) f(b) / (F(b)
    // - F(a))), less the same of theirs)
    const float is = 1.0f / (s * ds);
    const LpV y = (LpV{v, lo, v, lo, v, lo, v, lo} + LpV{-0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f}) * is;
    const LpV y1 = LP_MIX(y, lp_all((hi + 0.5f) * is), 0, 1, 2, 8, 4, 5, 6, 8);
    const LpV t = nw_tails(y1), f = y1 < 0.0f ? t : 1.0f - t;
    const float g = (f[0] + f[2]) - (bo ? 1.0f + bc : f[1] + f[3]);
    const float gc = g * (1.0f / ds);
    // (the masses without the 1s the upper tails are from)
    const float pv = y1[0] < 0.0f && y1[2] >= 0.0f ? 1.0f - t[0] - t[2] : y1[0] < 0.0f ? t[2] - t[0] : t[0] - t[2];
    const float pm = y1[1] < 0.0f && y1[3] >= 0.0f ? 1.0f - t[1] - t[3] : y1[1] < 0.0f ? t[3] - t[1] : t[1] - t[3];
    const float dv = pv > 1e-12f ? pv : 1e-12f, dm = pm > 1e-12f ? pm : 1e-12f;
    const float hv = y1[0] * (1.0f - f[0] - f[2]) + is * t[2] * (1.0f - t[2]) / dv;
    const float hm = y1[1] * (1.0f - f[1] - f[3]) + (y1[3] - y1[1]) * t[3] * (1.0f - t[3]) / dm;
    float gh = (bo ? -bs : hm) - hv;
    gh = gh < -8.0f ? -8.0f : gh > 8.0f ? 8.0f : gh;
    gs[j] = gh, on[j] = 1.0f;
    LpV *const k0 = wk[kk], *const k1 = wkc[cc][kk], *const k2 = wj[j];
    for (int q = 0; q < NZ; q++) {
      const LpV d = x[q] * (R[q] * (q < NX ? gc : gh)), e = d * WJ;
      k0[q] += e, k1[q] += e, k2[q] += e, w[q] += d * WT;
    }
    const float zz = ez < -6.0f ? -6.0f : ez > 6.0f ? 6.0f : ez, z4 = zz < -4.0f ? -4.0f : zz > 4.0f ? 4.0f : zz;
    const LpV a = cut(x[1], lp_all(4.0f));
    pz += a * z4, py += a * a;
    ow[LP_W + j] = zp[j] = zz;
    // (the size of the error left, in the scale the move was in)
    const float vs = v / s, av_ = vs < 0.0f ? -vs : vs, q = lp_ln(lp_all(0.25f + (av_ < 1e6f ? av_ : 1e6f)))[0] + 0.2f;
    zw[j] = zz + ((vs < -6.0f ? -6.0f : vs > 6.0f ? 6.0f : vs) - zz) * TH;
    om[LP_W + j] = zp[LP_W + j] = q;
    ap[0] += (q - ap[0]) * (1.0f / 8.0f);
  }
};
