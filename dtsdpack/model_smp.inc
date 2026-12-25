// model_smp.inc -- the model's elements against the audio (model.inc): the WAV's subband samples by
// the encoder's analysis (anal.inc), which the core's own step sizes, scale factors and ADPCM
// predictions quantize to nearly every index the core has (the hit and smp families), whose RMS
// makes nearly every scale factor (scl), and whose code book searches as the encoder's make nearly
// every ADPCM predictor and HF VQ vector (vqr); the WAV's LFE channel decimated, nearly every LFE
// sample. Where the WAV isn't bound to a channel, against the last values and the neighbours'.

// (since format 160) the logistic distribution's tail past a >= 0 (in its units), 1 / (1 + e^a): a
// table of NW_LGK knots a unit to 32 made with + - * / alone, as every machine makes it, linear
// between; past 32, 0
// (each knot's value and its difference to the next, side by side: the same differences as made
// where read, read with it)
static constexpr int NW_LGK = 16;  // (64 before format 258, 32 KB of the caches)
struct NwLg {
  double t[2 * (32 * NW_LGK + 1)];
};
static NwLg nw_lg_make(void) {
  NwLg g;
  double q = 0.0, u = 1.0;  // (e^(-1 / NW_LGK), by its series)
  for (int k = 0; k < 24; k++) q += u, u *= -1.0 / (double)NW_LGK / (double)(k + 1);
  double e = 1.0, v[32 * NW_LGK + 2];  // (e^-a)
  for (int i = 0; i < 32 * NW_LGK + 2; i++) v[i] = e / (1.0 + e), e *= q;
  for (int i = 0; i < 32 * NW_LGK + 1; i++) g.t[2 * i] = v[i], g.t[2 * i + 1] = v[i + 1] - v[i];
  return g;
}
static const NwLg nw_lg = nw_lg_make();
static INLINE double nw_tail(double a) {
  if (!(a < 32.0)) return 0.0;
  const double x = a * (double)NW_LGK;
  const int i = (int)x;
  const double* const p = nw_lg.t + 2 * i;
  return p[0] + p[1] * (x - (double)i);
}
// llround(): the nearest integer, halves away from 0 (x under 2^52 or so: its part past the point exact)
static INLINE S64 nw_llround(double x) {
  const S64 t = (S64)x;
  const double d = x - (double)t;
  return t + (d >= 0.5) - (d <= -0.5);
}
// (since format 234) the gradient in the log of the scale s of -log P, P the logistic's mass over
// the value's bin, |r| - 1/2 to |r| + 1/2 (ar = |r|, is = 1 / s, x = |r| / s, th = tanh(x / 2));
// past NW_DGT units of s from the bin's near end the density's, 1 - x th, as before it
static constexpr double NW_DGT = 8.0;
static INLINE double nw_dgs(double ar, double is, double x) {
  const double tp = (ar + 0.5) * is, tm = (ar - 0.5) * is;
  if (tm > NW_DGT) return 1.0 - x * (1.0 - 2.0 * nw_tail(x));
  const double Fp = nw_tail(tp), fp = Fp * (1.0 - Fp);
  const double Fm = nw_tail(tm >= 0.0 ? tm : -tm), fm = Fm * (1.0 - Fm);
  const double P = tm >= 0.0 ? Fm - Fp : 1.0 - Fm - Fp;
  const double iP = 1.0 / (P > 1e-12 ? P : 1e-12);
  return (tp * fp - tm * fm) * iP;
}
// (since format 183) log2 x, x > 0, by frexp() and lg2tab's table (to about 2^-8), as every build
// makes it
// (since format 225) frexp() by the bits where x is normal (frexp() itself else): the same m and e
static INLINE double nw_frexp(double x, int* e) {
  U64 u;
  memcpy(&u, &x, sizeof u);
  const int be = (int)(u >> 52 & 2047);
  if (be == 0 || be == 2047) return frexp(x, e);
  *e = be - 1022;
  const U64 mu = (u & ~((U64)2047 << 52)) | (U64)1022 << 52;
  double m;
  memcpy(&m, &mu, sizeof m);
  return m;
}
static INLINE double nw_log2(double x) {
  int e;
  const double m = nw_frexp(x, &e);
  return (double)e - 32.0 + (double)lg2tab.log2x((U64)(m * 4294967296.0)) / 65536.0;
}
// (since format 255) the knots in up of the shift of the fit's value (model_smp.inc's nw_cs), and
// the reciprocals of their gaps
static constexpr double NW_CSU[7] = {-3.0, -1.4, -0.45, 0.0, 0.45, 1.4, 3.0};
static constexpr double NW_CSR[6] = {1.0 / (NW_CSU[1] - NW_CSU[0]), 1.0 / (NW_CSU[2] - NW_CSU[1]),
                                     1.0 / (NW_CSU[3] - NW_CSU[2]), 1.0 / (NW_CSU[4] - NW_CSU[3]),
                                     1.0 / (NW_CSU[5] - NW_CSU[4]), 1.0 / (NW_CSU[6] - NW_CSU[5])};
// the log2 of the scale factor table tb's (n entries) step at entry si: its next one's over its, or
// (its last) over the one before; 0 where it is 0 or past the table. Since format 197 by the pair
// below where the next is 0, as SF6's last entry and SF7's last 3 are (FFmpeg's tables'): its log2
// was taken before, a scale factor at the last step's (SF6's entry 62, SF7's 124) left to how the
// machine counts a 0's leading 0s
static INLINE double nw_step_lr(const U32* tb, int n, int si) {
  int s0 = si + 1 < n ? si : si - 1;
  if (s0 >= 0 && tb[s0] > 0 && !(tb[s0 + 1] > 0)) s0--;
  return s0 >= 0 && tb[s0] > 0 ? nw_log2((double)tb[s0 + 1]) - nw_log2((double)tb[s0]) : 0.0;
}
// (since format 225 by tables of SF6's and SF7's entries, nw_step_lr()'s own values)
struct NwLr {
  double t6[64], t7[128];
};
static NwLr nw_lr_make(void) {
  NwLr g;
  for (int i = 0; i < 64; i++) g.t6[i] = nw_step_lr(SF6, 64, i);
  for (int i = 0; i < 128; i++) g.t7[i] = nw_step_lr(SF7, 128, i);
  return g;
}
static const NwLr nw_lr = nw_lr_make();
static INLINE double nw_step_lrt(bool s7, int si) {  // (SF7's where s7, else SF6's)
  return s7 ? (si >= 0 && si < 128 ? nw_lr.t7[si] : nw_step_lr(SF7, 128, si))
            : (si >= 0 && si < 64 ? nw_lr.t6[si] : nw_step_lr(SF6, 64, si));
}
// (since format 173) e^-x, x >= 0: a table of 64ths to 64 made with + - * / alone, as every machine
// makes it, linear between; past 64, 0 (code_hfvq_nw()'s guesses)
struct HvEx {
  double t[64 * 64 + 2];
};
static HvEx hv_ex_make(void) {
  HvEx g;
  double q = 0.0, u = 1.0;  // (e^-1/64, by its series)
  for (int k = 0; k < 24; k++) q += u, u *= -1.0 / 64.0 / (double)(k + 1);
  double e = 1.0;
  for (int i = 0; i < 64 * 64 + 2; i++) g.t[i] = e, e *= q;
  return g;
}
static const HvEx hv_ex = hv_ex_make();
static INLINE double hv_exp(double x) {
  if (!(x > 0.0)) return 1.0;
  if (!(x < 64.0)) return 0.0;
  const double y = x * 64.0;
  const int i = (int)y;
  return hv_ex.t[i] + (hv_ex.t[i + 1] - hv_ex.t[i]) * (y - (double)i);
}

// the chi-square distribution's CDF of m = 1..47 degrees of freedom (1.5 times a part's samples after
// the one coded, 31 at most: nw_bud()) at x = i / 8, i to 96 * 8, made with + - * / and sqrt alone,
// as every machine makes it: P(1/2, x/2) by its series, e^-y y^a sum y^n / G(a + n + 1), P(1, y)
// 1 - e^-y, and the rest by P(a + 1, y) = P(a, y) - y^a e^-y / G(a + 1); linear between, past 96 1;
// made where first asked for (a run without the WAV), 64 x's at a time (a short stream asks for the
// first few alone: the DTS:X sample's x's under 32); since format 258 as floats, each m's x's a row
// (before, each x's 47 values one, and once a stream was 64 frames in a copy by m)
static constexpr int NW_CM = 47, NW_CX = 96, NW_CR = NW_CX * 8 + 2;
struct NwChi {
  alignas(64) float t[NW_CM][NW_CR];  // (m's row at m - 1: x = i / 8)
  int nr;                             // (the x's made, from the first: 0 as the program starts, as the rest)
  double e, q;                        // (e^-y at x nr's y, i / 16, each x's the one before's times q, e^-1/16)
  void make(int i) {                  // (the x's to the end of i + 1's 64: x = i / 8's two)
    if (!nr) {
      double u = 1.0;  // (q by its series)
      q = 0.0, e = 1.0;
      for (int k = 0; k < 24; k++) q += u, u *= -1.0 / 16.0 / (double)(k + 1);
    }
    const int re = imin(((i + 1) / 64 + 1) * 64, NW_CR);
    while (nr < re) cols(nr, imin(nr + 64, NW_CR)), nr = imin(nr + 64, NW_CR);
  }
  const float* row(int m, double z) {  // (m's row, made to x = z / 8)
    const int i = z < 8.0 * NW_CX ? (int)z : 8 * NW_CX;
    if (UNLIKELY(i + 2 > nr)) make(i);
    return t[m - 1];
  }
  void cols(int r0, int r1) {  // (x's r0 to r1 - 1, 64 at most, r0 nr)
    double ev[64];              // (e^-y)
    for (int c = 0; c < r1 - r0; c++, e *= q) ev[c] = e;
    int i = r0;
#ifdef DTSD_AVX2  // (4 x's at a time, each by the same IEEE operations as col()'s, its series summed
                  // to its own end: 1.2 million instructions to 0.3 for the whole table)
    const __m256d zero = _mm256_setzero_pd(), one = _mm256_set1_pd(1.0), g32 = _mm256_set1_pd(0.88622692545275801365);
    for (; i + 4 <= r1; i += 4) {
      const __m256d y = _mm256_div_pd(_mm256_setr_pd((double)i, (double)(i + 1), (double)(i + 2), (double)(i + 3)), _mm256_set1_pd(16.0));
      const __m256d ry = _mm256_sqrt_pd(y), e4 = _mm256_loadu_pd(ev + (i - r0));
      __m256d s1 = zero, tt = _mm256_set1_pd(1.0 / 0.88622692545275801365);
      __m256d on = _mm256_cmp_pd(y, zero, _CMP_GT_OQ);  // (the columns whose series runs on)
      for (int n = 0; n < 1000 && _mm256_movemask_pd(on); n++) {
        s1 = _mm256_blendv_pd(s1, _mm256_add_pd(s1, tt), on);
        tt = _mm256_blendv_pd(tt, _mm256_mul_pd(tt, _mm256_div_pd(y, _mm256_set1_pd((double)n + 1.5))), on);
        on = _mm256_andnot_pd(_mm256_cmp_pd(tt, _mm256_mul_pd(s1, _mm256_set1_pd(1e-17)), _CMP_LT_OQ), on);
      }
      const __m256d er = _mm256_mul_pd(e4, ry);
      __m256d fo = _mm256_mul_pd(er, s1), fe = _mm256_sub_pd(one, e4);  // (f[m - 2]: odd m's, even m's)
      __m256d to = _mm256_div_pd(er, g32), te = _mm256_mul_pd(e4, y);
      auto put = [&](int m, __m256d f) {  // (as col()'s: under 0 is 0, over 1 is 1)
        f = _mm256_blendv_pd(f, zero, _mm256_cmp_pd(f, zero, _CMP_LT_OQ));
        f = _mm256_blendv_pd(f, one, _mm256_cmp_pd(f, one, _CMP_GT_OQ));
        _mm_storeu_ps(&t[m - 1][i], _mm256_cvtpd_ps(f));
      };
      put(1, fo), put(2, fe);
      for (int m = 3; m <= NW_CM; m++) {
        const __m256d r = _mm256_div_pd(y, _mm256_set1_pd(0.5 * (double)m));
        if (m & 1) fo = _mm256_sub_pd(fo, to), to = _mm256_mul_pd(to, r), put(m, fo);
        else fe = _mm256_sub_pd(fe, te), te = _mm256_mul_pd(te, r), put(m, fe);
      }
    }
#endif
    for (; i < r1; i++) col(i, ev[i - r0]);
  }
  void col(int i, double e) {  // (x = i / 8's: y = i / 16, e its e^-y)
    const double y = (double)i / 16.0, ry = sqrt(y);
    double s1 = 0.0, tt = 1.0 / 0.88622692545275801365;  // (1 / G(3/2), then y^n / G(n + 3/2))
    for (int n = 0; n < 1000 && y > 0.0; n++) {
      s1 += tt;
      tt *= y / ((double)n + 1.5);
      if (tt < s1 * 1e-17) break;
    }
    double f[NW_CM + 1];
    f[1] = e * ry * s1, f[2] = 1.0 - e;
    double to = e * ry / 0.88622692545275801365, te = e * y;  // (y^a e^-y / G(a + 1), a 1/2 and 1)
    for (int m = 3; m <= NW_CM; m++)
      if (m & 1) f[m] = f[m - 2] - to, to *= y / (0.5 * (double)m);
      else f[m] = f[m - 2] - te, te *= y / (0.5 * (double)m);
    for (int m = 1; m <= NW_CM; m++) t[m - 1][i] = (float)(f[m] < 0.0 ? 0.0 : f[m] > 1.0 ? 1.0 : f[m]);
  }
};
static NwChi nw_chi;
// (since format 163) the learned cell's bins, eighths of a doubling of a part's energy against its
// cell's centre from 2^-4 to 2^8: t[k] = 2^(k / 8 - 4), made with sqrt and ldexp alone (code_q())
static constexpr int NW_HB = 96;
struct NwLe {
  double t[NW_HB + 1];
  NwLe() {
    double f[8];
    f[0] = 1.0, f[4] = sqrt(2.0), f[2] = sqrt(f[4]), f[1] = sqrt(f[2]);
    f[3] = f[1] * f[2], f[5] = f[1] * f[4], f[6] = f[2] * f[4], f[7] = f[3] * f[4];
    for (int k = 0; k <= NW_HB; k++) t[k] = ldexp(f[k % 8], k / 8 - 4);
  }
  int bin(double x) const {  // (the last k with t[k] <= x, 0 to NW_HB - 1; 0 below t[0])
    int a = 0, z = NW_HB - 1;
    while (a < z) {
      const int h = (a + z + 1) >> 1;
      if (t[h] <= x) a = h;
      else z = h - 1;
    }
    return a;
  }
};
static const NwLe nw_le;
// (since format 163) the peak rule's cell (FFmpeg's encoder's: the least scale factor that keeps the
// subband's peak within the quantizer's top index): for each ABITS, 11 and up as one, its parts'
// peaks in 64ths of the top index, NW_PH bins (the last past it), a part's NW_PM places (code_q())
static constexpr int NW_PA = 12, NW_PH = 66, NW_PM = NSMP;
struct NwPc {
  double h[NW_PH], n;             // (the peaks' bins, each part a 512th less, and how many)
  int p0, p1;                     // (their 3% and 99.7% points' bins)
  double rc[NW_PM], rt[NW_PM];    // (of the places, m after them, where the part's peak hadn't reached
                                  // the cell, how many it reached later, rc of rt, each a 256th less)
  double ks, kn;                  // (the parts' mean squares over the top's square, each a 64th less)
};
#include "loops.inc"

// the logistic's tails past |y|, 8 at once: 1 / (1 + e^|y|), 2^f (f 0 to 1) by a polynomial exact at its
// ends, within 2e-7 of it between; past 32, 0
static INLINE LpV nw_tails(LpV y) {
  const LpV a = lp_min(lp_abs(y), lp_all(32.0f)), z = a * 1.44269504f;
  const LpI k = __builtin_convertvector(z, LpI);
  const LpV f = z - __builtin_convertvector(k, LpV), g = f * f;
  const LpV p =
      (1.0f + 0.693151712f * f) + g * ((0.240159273f + 0.055818677f * f) + g * (0.008990996f + 0.001879319f * f));
  return a < 32.0f ? 1.0f / (1.0f + (LpV)((LpI)p + (k << 23))) : lp_all(0.0f);
}
// t's 8 at k
static INLINE LpV nw_pick(const float* t, LpI k) {
#ifdef DTSD_AVX2
  return (LpV)_mm256_i32gather_ps(t, (__m256i)k, 4);
#else
  return LpV{t[k[0]], t[k[1]], t[k[2]], t[k[3]], t[k[4]], t[k[5]], t[k[6]], t[k[7]]};
#endif
}
// the chi-square's CDF at 8 x = z / 8 by its table's row t, linear between: 0 at z under 0, past x 96 96's
static INLINE LpV nw_cdfs(const float* t, LpV z) {
  z = lp_min(lp_max(z, lp_all(0.0f)), lp_all(8.0f * NW_CX));
  const LpI k = __builtin_convertvector(z, LpI);
  const LpV a = nw_pick(t, k);
  return a + (nw_pick(t + 1, k) - a) * (z - __builtin_convertvector(k, LpV));
}
// v's sums to each of its lanes, from the first on; and from the last back
static INLINE LpV nw_run(LpV v) {
  const LpV z = lp_all(0.0f);
  v += LP_MIX(v, z, 8, 0, 1, 2, 12, 4, 5, 6), v += LP_MIX(v, z, 8, 9, 0, 1, 12, 13, 4, 5);
  return v + LP_MIX(v, z, 8, 8, 8, 8, 3, 3, 3, 3);
}
static INLINE LpV nw_runr(LpV v) {
  const LpV z = lp_all(0.0f);
  v += LP_MIX(v, z, 1, 2, 3, 8, 5, 6, 7, 12), v += LP_MIX(v, z, 2, 3, 8, 9, 6, 7, 12, 13);
  return v + LP_MIX(v, z, 4, 4, 4, 4, 12, 12, 12, 12);
}
// the budget of a part's indexes, as a weight of each (code_q(), code_index_nw()): constant over cells of
// |v|, 8 of them, or 16 (two), the last to the end (since format 258; before, over 16 pieces of like
// widths in v^2, in doubles, one by one)
struct NwBud {
  LpV w[2], e[2];   // (the cells' weights; the edges past them, their last |v| and 1/2, the last's NW_FAR)
  float c;          // (the residual of the index 0)
  float r, q0, q1;  // (the cell of |v|: r times it, or, r 0, whether it is q0 or more, and q1)
  int two, dir;     // (dir: a cell for each |v| there is, and the predicted index one)
};
static constexpr float NW_FAR = 1e9f;
template <int f_DEC, class LV>
struct ModelSmp : ModelSide<f_DEC, LV> {
  Loops loops;
  typedef ModelSide<f_DEC, LV> B;
  using B::ENC;
  using B::c;
  using B::hist;
  using B::checked;
  using B::cat;
  M_FAM(scl)
  M_FAM(scd)
  M_FAM(scn)
  M_FAM(hit)
  M_FAM(hid)
  M_FAM(smp)
  M_FAM(smd)
  M_FAM(smn)
  M_FAM(vqr)
  M_FAM(vqp)
  M_FAM(vpd)
  M_FAM(vpn)
  WavIn* wav;     // the WAV (none: ok 0)
  Bind bind;      // how the core lines up with it
  const S64* fir; // the prototype filter of the frame's FILTS
  S64 tnext;      // the blocks so far: the next frame's first (since the stream's first frame)
  S64 tframe;     // the frame's first
  S64 t0;         // the subframe's first
  int nsmp;       // the subframe's samples
  int ext_set;    // (the WAV's continuation past its end: 1 made, 2 taken or not: smp_subframe())
  int past_on;    // (and whether the audio far past it is the encoder's: past_end())
  // (a cut stream's WAV whose last frame a decoder made from that frame alone, vend_swap(): whether
  // that's been decided, whether that frame's samples are the continuation from its start now,
  // where it starts, the WAV's own there, the analyses' reach as it was)
  int vend_set, vend_on, vend_past;
  S64 vend_e, vend_ag;
  S32* vend_buf;
  int bound[NCH];  // whether the subframe's channel has the audio's subband samples (X)
  S64 X[NCH][NSUB][NSMP];  // the audio's subband samples in the subframe (2^-AQ_F)
  // (a mixed channel with a second pair of gains before the mix (Bind's alt): the binding with every
  // such channel's second pair, bind2; which one a channel's subframe takes, gsel; the audio's by
  // the other, XO; of the subframe's samples so far those whose index each makes, the taken's and
  // the other's, gh; and by how much the other has made more of them lately, gsc: gain_pick())
  Bind bind2;
  U8 gsel[NCH];
  S32 gsc[NCH];
  U32 gh[NCH][2];
  S64 XO[NCH][NSUB][NSMP];
  S64 xh[NCH][NSUB][4];    // the audio's last 4 before the subframe (xh[.][.][0] the last)
  S32 yh[NCH][NSUB][4];    // the decoder's last 4
  S32 q1[NCH][NSUB], q2[NCH][NSUB];  // the subband's last two indexes (1 + their length, 0 none; with their signs in qs)
  S8 qs[NCH][NSUB];
  U8 miss[NCH][NSUB];      // the subband's last 8 indexes, a bit each: not the audio's
  // the decoded values less the audio's, by subband: their running mean (halved each sample: in
  // 2^-AQ_F), and how often the audio's index was the value, and the audio's with that mean added
  // (but for half a step of it), halved at 256: where the encoder's input had more than the WAV (the
  // Cymatics DTS:X stream's surround channels: its height channels, it seems, not in the WAV's
  // 7.1), slow, the last values tell it where it is more than the step (their bottom subband,
  // finely quantized, missed 9% of the time, 70% where it's loud; 20% there with the mean)
  S64 qcar[NCH][NSUB];
  U32 qcn[NCH][NSUB][2];
  U32 chm[NCH];            // and the channel's last 32 (those coded against the audio)
  int ac[NCH][NSUB], es[NCH][NSUB], ec[NCH][NSUB];  // the subframe's subbands' autocorrelation, energy, its change
  // (since format 217 the transient rule's TMODE at each of its thresholds (er_guess()), since format
  // 218 with how near its energy ratios came to the threshold; and the energy of the subband's last
  // subsubframe before the subframe, kept at the subframe's end: since format 218 the last
  // subframe's in which the subband didn't predict)
  static constexpr int ER_NT = 7, ER_NC = 7;
  U8 erule[NCH][NSUB][ER_NT], emarg[NCH][NSUB][ER_NT];
  S128 elast[NCH][NSUB];
  S128 nw_elast[NCH][NSUB];  // (since format 219, a channel the WAV doesn't bind: the same of its decoded values)
  // (since format 247 the transient rule on r16_get()'s values, r16_rule(), where the channel's
  // place coder has made an index of them (r16_qc): its energy before the subframe, kept as elast
  // is (r16_el: of those values where the rule ran in the subframe, r16_tsf, else of the
  // decode's); and by the subband's group (r16_grp()), where its TMODE and the search's differed,
  // how often each was the core's (r16_wc: the search's, the rule's, halved at 1024))
  S128 r16_el[NCH][NSUB];
  U32 r16_tsf[NCH], r16_wc[8][2];
  U8 r16_qc[NCH];
  int eq[NCH][NSUB];       // and where in its scale factor's bucket the energy lies (scale_quarter())
  int esmax[NCH];          // the channel's loudest subband's energy (es)
  S64 tlev[NCH][NSMP];     // the channel's level at each of the subframe's samples: the root of the sum of its subband
                           // samples' squares (2^-AQ_F)
  S64 tlvl[NCH];           // (and the root of their mean square)
  // a lossless WAV's at the core's rate, by subband: the level along the subband's path through the
  // encoder's FFT (path_levels()), at each sample and over the subframe (the root of their mean square)
  S64 plev[NCH][NSUB][NSMP], plvl[NCH][NSUB];
  int eab[NCH][NSUB];      // the energy ABITS was coded against (es; an ADPCM subband's residual's)
  U8 ab_seen[2][NSUB][129];  // the ABITS each subband had the last time it had that energy (by pm; 1 + it, 0 none)
  // the bit allocations' staircases (stair_guess()), by pass (the core's, the extension's) and
  // subband (an ADPCM subband's, by its residual's energy, the same); each pass's level
  // (the energies in 128ths of a doubling)
  static constexpr int AL_ND = 512, AL_NK = 2 * AL_ND + 1;  // (the level's search: 4 doublings either side)
  static constexpr int AB_RC = 1024;  // (the rate control's: 8 doublings either side of the last level)
  static constexpr int AB_RB = 4096;  // (the core's budget's, where the bits meet the frame's only further: 32)
  static constexpr S32 FE_NONE = -(1 << 30), AL_C = 1 << 15;
  struct AbStair {
    S32 lo[32], hi[32];  // each ABITS's energies, less the level
    U32 has;             // (a bit per ABITS)
  } ab_st[2][NSUB], ab_snap[2][NSUB];  // (ab_snap: as they were at the subframe's first ABITS)
  struct AbLevel {
    S32 c0, d;      // the subframe's centre and the shift from it
    S32 sc[AL_NK];  // how many of the subframe's ABITS each shift (less AL_ND) made the staircases'
    S64 cost, tgt;  // their cost (ab_bits()), and what the next subframe's aims at (the last ones' average)
    int n, set;     // (how many; whether the centre is set: at the subframe's first ABITS)
    S64 avail, rb;  // the frame's bits from the subframe's first ABITS on, and what the samples' bits
                    // (bud_bits()) come to past them, the last subframes' average (quarter bits)
    int rn;         // (how many subframes rb is of, to 1000)
    int nobs;       // the subframe's ABITS so far: each one's subband, ABITS and fine energy
    struct {
      S32 x;
      U8 b, v;
    } obs[NCH * NSUB];
  } abl[2];
  S32 fe_s[NCH][NSUB];  // the subframe's subbands' fine energies (FE_NONE: none)
  S32 fe_a[NCH][NSUB];  // (a transient's, where the encoders take one: its values' from it on; else FE_NONE)
  // the core's subframe's bit budget as its ABITS come (ab_budget()): the subbands coded, the bits
  // their ABITS' samples take
  U8 bg_done[NCH][NSUB];
  S64 bg_used;
  S16 bud_b[NCH][NSUB][27];    // the bits (in quarters) their samples would take at each ABITS (bud_bits(); -1 not yet)
  S64 bud_v[NCH][NSUB][NSMP];  // their values (an ADPCM subband's residual)
  int bud_n[NCH][NSUB], bud_si[NCH][NSUB];  // (how many; the RMS rule's scale factor)
  int bud_xs[NCH][NSUB];  // (a transient's second scale factor's and TMODE's bits, in quarters: format 125)
  U64 n_st, n_sthit;  // (-s: the ABITS a staircase said, those it said right)
  // FFmpeg's encoder's bit allocations made again from the WAV (ffenc.inc), where the core's code
  // books have been its (sel_ff): ffe, allocated then; ffe_ok, whether the frame's are made; how
  // often its ABITS was the core's, by its margin (FfEnc::margin()), the side of its range that is
  // nearer, whether under 8 and the lattice the values fit (FfEnc::lattice(): none, its, one above,
  // one below), and the other where not (the lattice's, else the one across the nearer end) (-s:
  // those it said, those it said right)
  FfEnc* ffe;
  int ffe_ok;
  // (since format 143 its transform of the WAV rounded to 16 bits too, where it has more than 16:
  // a decode of an encode of a 16-bit WAV gives the encoder's input back so, wherever the encode's
  // noise lies under half its LSB (FFmpeg's decode as 24 bits of its encode of the 16-bit WAV
  // below: 94.6% of the samples, all of them in its quiet blocks); ffr, allocated then; ffr_ok,
  // whether the frame's is made; ffr_c, how often the WAV's quantization as it is and as rounded
  // was the core's index where the two differ, halved at 4096 (it is the encoder's input where
  // the signal is quiet, not where loud: at 2^16, that decode 10% bigger; by level instead, 0.16%
  // smaller), the indexes by the rounded where it has been twice as often and 64 more (by a 16th
  // and 4, `s.2.dts`'s first 3 MB as decoded 2.1% bigger, by a quarter and 64 1.1%: in its first
  // 16 frames the rounded was right a third of the time, ahead for a while, then all but never), it
  // made no more where clearly less; ffr_l the same halved at 2^16, and where it says the rounded
  // as a rule (a 16-bit WAV's decode), the one not taken is the other candidate, the alternative,
  // where the two differ (since format 144: that decode 3.5% smaller; by the quick counts alone,
  // FFmpeg's decodes of 24-bit WAVs' encodes up to 19 bytes bigger))
  FfEnc* ffr;
  int ffr_ok;
  U32 ffr_c[2], ffr_l[2];
  U16 ffn[2][FfEnc::NMG][4][2][2], ffd[FfEnc::NMG][4][2];
  U64 n_ff, n_ffhit;
  // and its indexes: its encoder's quantization of the values it makes from the WAV, how often the
  // core's where it isn't the model's prediction (that one, it) and in all (all, it); where it has
  // been both more often and all but always, the WAV is the encoder's input
  U32 qff_c[2], qff_n[2];
  bool qff_on() const { return qff_n[0] >= 256 && (U64)qff_n[1] * 1000 >= (U64)qff_n[0] * 995 && jx_more(qff_c, 4, 1); }
  // and its LFE: its 8 values (lfe_downsample()) from each of two WAV channels no core channel
  // takes, with the history FFmpeg's encoder has (its input's last channel's, a sample late:
  // shift_history() fills the LFE's from the slot before its input's first channel), or the
  // channel's own; how often each one's quantization at the core's scale factor was the core's
  // value; where the best's all but always, the values and their scale factor by it
  static constexpr int FFL_N = 4;
  S32 ffl[FFL_N][8];
  U8 ffl_v[FFL_N];          // (whether made: the frame's channels)
  int ffl_ok;               // (whether any)
  int ffl_use;              // (whether the subframe's LFE goes by them)
  U32 ffl_h[FFL_N], ffl_n;  // (the values each made, of those tallied)
  int ffl_best() const {
    int k = 0;
    for (int i = 1; i < FFL_N; i++)
      if (ffl_h[i] > ffl_h[k]) k = i;
    return k;
  }
  bool ffl_on() const { return ffl_ok && ffl_v[ffl_best()] && ffl_n >= 8 && (U64)ffl_h[ffl_best()] * 200 >= (U64)ffl_n * 199; }
  // and its scale factors: by the ABITS (to 12), how often each of four was the core's: the
  // model's prediction, FFmpeg's encoder's rule on the decode's peak (calc_one_scale()) and the
  // least whose step puts that peak within 3/32 and 1/4 of the quantizer's top level (FfEnc::
  // scale_within()); since format 137 by the second's scale factor too (in fours, to 40) and the
  // first's difference from it (to 2)
  U16 ffs_w[13][11][5][4];
  int pscale[NCH][NSUB];   // their first scale factor's prediction (1 + it, 0 none)
  // A lossless WAV's top subbands, VQ ones, as its encoder has them: subband NSUB - 1 - c with m
  // 2^-23 of subband c added, c 0 to CPL_N - 1, m one of cpl_m(c, k), k 0 to CPL_K - 1 (CPL_D[c]
  // the first): how often each has made the RMS rule's scale factor right, and the HF VQ search's
  // group (code_scale(), code_hfvq()); the subframe's subbands as the analysis has them (a WAV at
  // the core's rate: a 64-band analysis's subbands 30 and 31 aren't the top ones)
  static constexpr int CPL_N = 2, CPL_K = 9;
  static int cpl_m(int c, int k) {
    static const S8 M[CPL_N][CPL_K] = {{0, -2, -4, -6, -8, -10, -12, -14, -16}, {-2, -1, 0, 1, 2, 3, 4, 5, 6}};
    return M[c][k];
  }
  static int cpl_d(int c) { return c ? 5 : 4; }  // (-8: 2^-20 of the bottom subband from the top one; +3)
  U32 cpl_hit[CPL_N][CPL_K], cpl_n[CPL_N];
  // The HF VQ groups' scores as this stream's encoder has them (code_hfvq()): hfgroups.inc's as it
  // starts, learned on where a lossless WAV's 16 samples' first group wasn't the encoder's -- a
  // perceptron's step of the vector (1/512 of it, then as the steps double from 1024, half as much
  // each time, to 1/16384) to the encoder's group's W and from the first's, the same of 64 to their
  // bias (anal.inc's hf_group_score(): e = -2 bias - |W|^2, kept from 0); the steps so far. (Not
  // from a vector whose peak is over 8 times the code book's: where the WAV isn't the encoder's
  // input, as at a splice, a few such moved the scores so far that `s.2.dts`'s first 1.2 MB twice
  // over had 18% of its second copy's groups wrong, from 6%)
  static constexpr int HF_VQ_PEAK = 89;  // (HF_VQ's largest magnitude)
  S32 hgw[32][16];
  S64 hge[32];
  U32 hg_n;
  // (the entries' distances in each group, hf_pair_dists()'s, a group's made where first asked for)
  double hpd[32][32][32];
  U32 hpd_on;
  // (the distances between their W to the power 1.5, d sqrt(d), as hf_bound_grp() computes them:
  // group g's with each other's, again where g's W moves)
  double hgd[32][32];
  void hg_dist(int g) {
    for (int f = 0; f < 32; f++) {
      double s2 = 0;
      for (int j = 0; j < 16; j++) {
        const double e = (double)hgw[g][j] - (double)hgw[f][j];
        s2 += e * e;
      }
      const double d = sqrt(s2);
      hgd[g][f] = hgd[f][g] = d * sqrt(d);
    }
  }
  void hg_learn(const S64* x, S64 sc, int t, int f) {
    if (sc <= 0) return;  // (a scale factor of 0, the tables' padding: no encoder's, but it parses)
    S64 mx = 0;
    for (int j = 0; j < 16; j++) mx = x[j] > mx ? x[j] : -x[j] > mx ? -x[j] : mx;
    if (mx > ((S64)8 * HF_VQ_PEAK * sc << (AQ_F - 4))) return;  // (x: HF_VQ's values times sc / 16)
    const int sh = 9 + imin(bit_len((U64)(hg_n >> 10)), 5);
    hg_n += hg_n < (1u << 30);
    const S64 den = sc << (sh + 3);  // (x / den: the vector u times 2^-sh, in 512ths)
    for (int k = 0; k < 2; k++) {
      const int g = k ? f : t;
      S64 n0 = 0, n1 = 0;
      for (int j = 0; j < 16; j++) {
        const S64 a = x[j] < 0 ? -((-x[j] + den / 2) / den) : (x[j] + den / 2) / den;
        n0 += (S64)hgw[g][j] * hgw[g][j];
        hgw[g][j] = (S32)clip((S64)hgw[g][j] + (k ? -a : a), -65535, 65535);
        n1 += (S64)hgw[g][j] * hgw[g][j];
      }
      hge[g] += (k ? 1 : -1) * ((S64)1 << (25 - sh)) - (n1 - n0);
      hg_dist(g);
    }
    S64 m = hge[0];
    for (int g = 1; g < 32; g++) m = hge[g] < m ? hge[g] : m;
    for (int g = 0; g < 32; g++) hge[g] = clip(hge[g] - m, 0, (S64)1 << 40);
  }
#ifdef DTSD_PVQDUMP
  // (./mk.sh pvqdump: a lossless WAV's ADPCM predictor, appended to $DTSD_PVQDUMP: its index as a
  // 32-bit integer and 32 bits of 0, the subband's LPC (lpc4()'s, 2^-24) as 64-bit ones;
  // tools/pvqblocks.py reads them)
  static void pvq_dump(const S64* alpha, int v) {
    static FILE* f = getenv("DTSD_PVQDUMP") ? fopen(getenv("DTSD_PVQDUMP"), "ab") : nullptr;
    if (!f) return;
    const S32 h[2] = {v, 0};
    fwrite(h, 4, 2, f);
    fwrite(alpha, 8, 4, f);
  }
#endif
#ifdef DTSD_LFEDUMP
  // (./mk.sh lfedump: an LFE value, appended to $DTSD_LFEDUMP: the value as a 32-bit
  // integer and 32 bits of 0, its step and the prototype's decimations by 32 around it (lfe_f3's)
  // as 64-bit ones; tools/lfefilter.py reads them)
  static void lfe_dump(const S64* f, S64 st, int v) {
    static FILE* fp = getenv("DTSD_LFEDUMP") ? fopen(getenv("DTSD_LFEDUMP"), "ab") : nullptr;
    if (!fp) return;
    const S32 h[2] = {v, 0};
    fwrite(h, 4, 2, fp);
    fwrite(&st, 8, 1, fp);
    fwrite(f, 8, LFE_N2, fp);
  }
#endif
#ifdef DTSD_HFDUMP
  // (./mk.sh hfdump: a lossless WAV's vector of 16 samples, appended to $DTSD_HFDUMP: its index and
  // scale factor as 32-bit integers, its samples as 64-bit ones; tools/hfgroups.py reads them)
  static void hf_dump(const S64* x, S64 sc, int v) {
    static FILE* f = getenv("DTSD_HFDUMP") ? fopen(getenv("DTSD_HFDUMP"), "ab") : nullptr;
    if (!f) return;
    const S32 h[2] = {v, (S32)sc};
    fwrite(h, 4, 2, f);
    fwrite(x, 8, 16, f);
  }
#endif
  S64 xcpl[CPL_N][NCH][NSMP];
  // the k taken: the first's, but where another's has been right clearly more often
  int cpl_k(int c) const {
    int k = 0;
    const U32* h = cpl_hit[c];
    for (int i = 1; i < CPL_K; i++)
      if (h[i] > h[k]) k = i;
    return h[k] > h[cpl_d(c)] + 16 + h[cpl_d(c)] / 32 ? k : cpl_d(c);
  }
  // channel ch's subband b (one of them: on) as k's: n values into y
  void cpl_values(int c, int ch, int k, S64* y, int n) const {
    for (int i = 0; i < n; i++) y[i] = xcpl[c][ch][i] + rshift(X[ch][c][i] * cpl_m(c, k), 23);
  }
  bool cpl_on(const CoreRec& r, int ch, int b) const {
    return b >= NSUB - CPL_N && b >= r.nvqsub[ch] && bound[ch] && !x96a && !ss_rule() && bind.up == 1;
  }
  // subband c's power over subband b's (NSUB - 1 - c's, one of them: on), in doublings, less o,
  // halved: in 0..hi (how much of the leak is left in it, the contexts of its scale factor and VQ
  // vector, where the others' want them as they were: -1)
  int cpl_leak(const CoreRec& r, int ch, int b, int o, int hi) const {
    if (!cpl_on(r, ch, b)) return -1;
    const int c = NSUB - 1 - b;
    S128 p0 = 0, p1 = 0;
    for (int i = 0; i < nsmp; i++) p0 += (S128)X[ch][c][i] * X[ch][c][i], p1 += (S128)X[ch][b][i] * X[ch][b][i];
    return clip((bitlen128((U128)(p0 + 1)) - bitlen128((U128)(p1 + 1)) - o) / 2, 0, hi);
  }
  int hm[NCH];             // whether the channel's scale factor before was the prediction (0 none, 1 it was, 2 not)
  // how often the RMS rule's scale factor was the core's and scale_ceil()'s (halved as they grow);
  // where the search was tried, found one and it wasn't rule k's, how often rule k's was the core's
  // and the search's (sfq[k], halved the same); the search's tries (to 2048)
  U32 sfr[2], sfq[2][2], ss_n;
  bool ssr_on;  // (ss_rule(): false where the counts are 0s, as the run starts)
  // how often a scale factor the search was tried on lay below its window (3 under the RMS rule's), of
  // how many (low_on())
  U32 sfl[2];
  // (since format 198) where the search was unsure of a scale factor (its best not 4 times nearer than
  // the next), by the band of that ratio (2 to 4, 1.25 to 2, under 1.25): where its best and the RMS
  // rule's differ, how often the rule's was the core's and the best (halved past SSU_LIM); the best
  // taken where it has been the core's more often, by SSU_M
  U32 ssu[3][2];
  static constexpr U32 SSU_M = 4, SSU_LIM = 128;
  bool ssu_take(int u) const { return ssu[u][1] > ssu[u][0] + SSU_M; }
  // the same of the bit allocation search's ABITS (abits_search()) and the first guess's without
  // it, where it was tried; its tries; the ABITS (-s: those it said, those it said right)
  U32 abr[2], ab_n;
  // (since format 202) by the search's sureness (gc, to 7): how often the first guess without it (the
  // staircase's, else the ABITS seen) and its own were the ABITS, halved past ABG_LIM; the search's
  // its first guess where the rule holds, as before, or where it has been the ABITS more often in that
  // band by ABG_M and a 32nd (FFmpeg's 16-bit decode of `open bitrate.dts`: its search right 77% of
  // the time at sureness 0, 99.9% from 1 on, where the rule, by all, wasn't taken)
  U32 abg[8][2];
  static constexpr U32 ABG_M = 8, ABG_LIM = 4096;
  bool abg_take(int g) const {
    const U32* const c = abg[g < 7 ? g : 7];
    return ab_rule() || c[1] > c[0] + ABG_M + c[0] / 32;
  }
  // (PMODE's searches whose ABITS's step lay 8 of the WAV's LSBs or more above, the subband not
  // predicted: those that found its values on a lattice (fit 0), and all, halved at 256; and
  // PMODE's chances to search: pm_lossless())
  U32 pmz[2];
  U64 n_pm;
  // where the search's ABITS lie 2 or more from the staircase's (the first guess without it, or the
  // table's), how often the staircase's was right and the search's, by the search's sureness (0-3);
  // where they differ at all and the search's missed, how often the staircase's was right and the
  // last ABITS (ab2); each halved at 2^12
  U32 abq[4][2], ab2[2];
  // (since format 151, a decoded WAV's indexes (code_q()): the noise's mean square, by channel, of
  // the audio's subband samples less the decoder's where those are within 64 of 0, in 2^-32 of the
  // core's units squared (-1 none yet); each subband's subframe's root mean square, in 2^-16; the
  // places of the indexes among those that decode to the WAV's value, by how many there are (2-15,
  // more) and the value (0, 1, more), from the one nearest 0, halved at 2^12; and where the place's
  // index and the one before it differ, how often each was the core's, and the soft threshold's and
  // the audio's, FFmpeg's encoder's apart (dv_sq[1]), each halved at 2^16)
  double dv_n[NCH], dv_r[NCH][NSUB];
  // (since format 152, by subband: the decoded values less the audio's where those lie within 64 of
  // 0, a running mean (each sample a 64th), in 2^-16 of the core's units)
  S64 dv_off[NCH][NSUB];
  // (and a 16-bit decode's subband values by an 8-tap NLMS fit of their last 4 (yh) and, since
  // format 154, the 4 earlier channels' of the sample (tw_y), its error's mean square (-1 none
  // yet), and where the index of the audio's value fused with the fit's and the one before it
  // differ, how often each was the core's, FFmpeg's encoder's apart, halved at 2^16)
  double dv_lw[NCH][NSUB][8], dv_le[NCH][NSUB];
  U32 dv_lq[2][2];
  // (since format 157 a channel the WAV doesn't bind, as code_q() has it: its subband values by a
  // least squares fit of their last NW_NO (nw_y, a ring of the last NW_NY from nw_yp, those of a
  // channel not bound alone) and the 4 earlier channels' of the sample (since format 159 too the 2
  // nearest's either side of it, where it isn't first or last of its 8: NW_NX), refitted every
  // NW_K samples (nw_refit()), each sample weighed by 1 over its step squared (since format 171
  // over the spread's square and NW_WG's of its error too) and by NW_LAM a sample since (since
  // format 170 those of the subbands under NW_BL by NW_LAML); the mean
  // distance of the indexes from 0 and from the fit's value, in steps (each sample a 64th of it,
  // from 1, at 0.3 at least), the samples to NW_WARM, and the last two
  // residuals' lengths, 1 + their bits. A fit's memory is zeroed as its subband's first sample is
  // coded: a bound channel's never are, its pages never touched. Since format 161 the ring the
  // last NW_NY, whose LPC the subband's predictor and PMODE go by: nw_lpc(); and the subband's
  // scale factors' and ABITS' running means, each an 8th of theirs (nw_sm, nw_am; nw_sn whether
  // there is one, nw_an how many ABITS have gone into it, to 255). Since format 168, in the
  // subbands under NW_BL, a long fit beside that one, the short: of NW_NG regressors, the short
  // fit's NW_NS and then NW_NL more, NW_NLP of the subband's past, the 17th to the 52nd value
  // before (to the 56th before format 172), and since format 172 the NW_NE earlier channels' fit
  // errors of the sample (nwc_r's, 0 where there is none); the
  // short fit the first NW_NS of the long one's (its sums the first rows of the long one's), both
  // by one Cholesky (nw_refit()), its own as before; the long one's value taken where the mean
  // square of its errors, in steps, has been under NW_LT of the short one's, each sample a 64th of
  // them (nw_el, nw_es). Since format 188 under NW_BL 8 (4 before), those from NW_BS (4) up
  // forgetting by NW_LAM as the short fits do and refitted every other NW_K samples, the short one
  // from its sums every NW_K still (nw_refit()); since format 189 under NW_BL 14, those from NW_B4
  // (8) up refitted every 4th NW_K samples; since format 190 under NW_BL 16. Since format 222 the
  // long fits from subband 1 up NW_NB more after the errors: the subband below's decoded values
  // from NW_NBO about the sample's time on, the subsubframe's last at most (0 past it, and all 0
  // where the subband below has no ABITS). Since format 223 every long fit NW_NC more after those
  // (subband 0's after the LFE's): the 2 earlier channels' values of the subband about the sample
  // past the short fit's, NW_NC1 of the channel before's and NW_NC2 of the one before it, from the
  // 2nd before the sample's time and the 2nd after on, by turns, the subsubframe's last at most (0
  // past it, and all 0 where the channel has no ABITS there). Since format 231 the long fits from
  // subband NW_BA up, in the NW_NLP lags' place, the 2 earlier channels' values of the subbands
  // either side: the channel before's subband above's, its subband below's, then the one before
  // it's, so, each at the sample's time and the NW_NAD either side of it, by turns from it
  // (nw_nad()), the subsubframe's last at most (0 past it, and all 0 where the channel has no ABITS
  // in that subband): a delay between two channels that isn't a whole number of the bank's 32
  // samples puts their likeness into the subbands either side as well, where the subband's own far
  // past is worth less
  static constexpr int NW_NO = 16, NW_NX = 8, NW_NS = NW_NO + NW_NX, NW_NLP = 36, NW_NE = 4, NW_NB = 8, NW_NBO = -6,
                       NW_NC1 = 8, NW_NC2 = 4, NW_NC = NW_NC1 + NW_NC2, NW_NL = NW_NLP + NW_NE + NW_NB + NW_NC,
                       NW_NG = NW_NS + NW_NL, NW_K = 16, NW_BA = 4, NW_NAD = 4;
  // (since format 231 the offset of the k-th of a subband's 2 NW_NAD + 1 values from the sample's
  // time: 0, -1, 1, -2, 2, ...)
  static constexpr int nw_nad(int k) { return k & 1 ? -(k + 1) / 2 : k / 2; }
  // (since format 220 subband 0's long fit has NW_NG0 of its own: the short fit's NW_NS, the
  // subband's past from the 17th value before to the 56th (NW_NLP0), the NW_NE earlier channels'
  // errors, and NW_NF of the LFE's decoded values, every NW_LFS-th back from the one whose time the
  // sample's is in, each by NW_LFG (nw_f0 and nw_qh0, nw_lfy))
  static constexpr int NW_NLP0 = 40, NW_NF = 12, NW_LFS = 2, NW_NG0 = NW_NS + NW_NLP0 + NW_NE + NW_NF + NW_NC;
  static constexpr double NW_LFG = 0.0625;
  static constexpr int NW_BL = 16, NW_BS = 4, NW_B4 = 8, NW_WARM = 32, NW_NY = 64;
  static_assert(NW_NY >= NW_NO + NW_NLP0 && NW_NG0 % 4 == 0, "subband 0's past in the ring, its fit by whole 4s");
  static_assert(NW_NG <= NW_NG0 && NW_NBO < 0 && NW_NBO + NW_NB > 0 && NW_NY >= 8 - NW_NBO,
                "code_q()'s regressors (nwh) as many as subband 0's at most, the subband below's values in the ring");
  static_assert(NW_NC1 >= NW_NC2 && NW_NC1 % 2 == 0 && NW_NY >= 9 + NW_NC1 / 2, "the channels before's values in the ring");
  static_assert(4 * (2 * NW_NAD + 1) == NW_NLP && NW_NY >= 8 + NW_NAD,
                "the channels before's values of the subbands either side as many as the lags, in the ring");
  // (since format 192 a subband under NW_BL by the short fit alone for its first NW_LS0 values, the
  // long one after them, from the short one's sums and fit (nw_lstart()); the fit's error cascade
  // after the subband's first NW_CS0 values, its rings kept before: nw_sc counts them)
  static constexpr int NW_LS0 = 128, NW_CS0 = 128;
  static_assert(NW_LS0 > 0 && NW_LS0 < 255 && NW_CS0 <= 255, "nw_sc meets NW_LS0 once, on its way to 255");
  // (since format 232 from NW_BA up, from the subband's NW_HS0-th value on, the short fit's last
  // NW_NH lags' slots the 2 earlier channels' values of the subbands either side: the channel
  // before's subband above's and below's at the sample's time, then 1 either side of it, the one
  // before it's at it, then the channel before's 2 either side (code_q()'s ngs: of each the
  // first nw_hn() of nw_nad()'s turns), the subsubframe's last at most (0 past it, and all 0 where
  // the channel has no ABITS in that subband; a core channel's in the extension pass, the frame's);
  // their rows and columns of the fit's sums, their weights and the samples' yet to come zeroed
  // then (nw_hstart()): a subband's first values, a short stream's, by its own lags alone. Under
  // NW_BL, where the long fit's first NW_NS are the short one's, the long fit's NW_NLP slots
  // then the subband's own values the short fit's lost, the 5th to the 16th last, and format 231's
  // channels' values but the short fit's: its regressors as before, in another order)
  static constexpr int NW_NH = 12, NW_HS0 = 64;
  static constexpr int nw_hn(int q) { return q < 2 ? 5 : 1; }
  static_assert(NW_NH <= NW_NO && NW_BA >= 1 && NW_HS0 > 0 && NW_HS0 < NW_LS0 && NW_NY >= 10, "nw_sc meets NW_HS0 once, before NW_LS0");
  static_assert(nw_hn(0) + nw_hn(1) + nw_hn(2) + nw_hn(3) == NW_NH && nw_hn(0) <= 2 * NW_NAD + 1 && NW_NY >= NW_NO + NW_NLP,
                "the short fit's channels' values, the long fit's place for the rest and the subband's own");
  static_assert((NW_NY & (NW_NY - 1)) == 0 && NW_NY >= NW_NO + NW_NLP && 256 % NW_NY == 0 && NW_NS % 4 == 0 && NW_NL % 4 == 0,
                "nw_y's ring a power of 2 (nw_yp's wrap a whole number of them), R's rows in 4s");
  static constexpr double NW_TH = 0.9701, NW_LAM = 0.99947, NW_LAML = 0.99669, NW_RIDGE = 1.35e-6, NW_LT = 0.97;
  // (NW_LAML 0.9965 before format 185, 0.996 before format 230, 0.99636 before format 233; NW_TH
  // 0.95 before format 226, 0.977 before format 227, 0.9823 before format 238, 0.977 before format
  // 241; NW_LAM 0.9985 and NW_LT 0.95 before format 230, NW_LAM 0.9991 and NW_RIDGE 1e-5 before
  // format 233, NW_RIDGE 1.1e-5 before format 241)
  // (since format 187, where the stream's scale factors keep to their rule, nw_rule(), the two fits'
  // values weighed by their errors' mean squares, the long one's and NW_LT of the short one's, (m /
  // m_i)^NW_SWP, m the less; elsewhere, as before, the one whose was the less taken)
  static constexpr int NW_SWP = 4;
  // (since format 160 the residual's logistic scale, of the spread: 0.6 before format 170, 0.75 before format 226; since
  // format 173 where nw_lsc starts, and smn's z path's ql and nl go by it)
  static constexpr double NW_LS = 1.07;
  // (since format 184 the z path's scale by where the last part fell: code_q(); 0.6 before format
  // 226, 0.36 before format 241)
  static constexpr double NW_ZU = 0.277;
  // (since format 171 each sample weighed by 1 over its step squared times s^2 + NW_WG e^2, s the
  // spread before it and e the fit's error, both in steps: least squares fits of what the coder
  // pays for, the error over its spread, robust to the error a fit can't follow)
  static constexpr double NW_WG = 0.0685;  // (0.25 before format 185, 0.15 before format 230, 0.089 before format 233)
  static_assert(NW_K == 16, "NW_LK and NW_LKL are NW_LAM and NW_LAML to the 16th");
  static constexpr double NW_L2 = NW_LAM * NW_LAM, NW_L4 = NW_L2 * NW_L2, NW_L8 = NW_L4 * NW_L4;
  static constexpr double NW_LK = NW_L8 * NW_L8;  // (NW_LAM to the NW_K)
  static constexpr double NW_LL2 = NW_LAML * NW_LAML, NW_LL4 = NW_LL2 * NW_LL2, NW_LL8 = NW_LL4 * NW_LL4;
  static constexpr double NW_LKL = NW_LL8 * NW_LL8;  // (NW_LAML's)
  // (since format 243 the long fits from NW_BL up forgetting by NW_LAMU, half NW_LAM's rate)
  static constexpr double NW_LAMU = 1.0 - (1.0 - NW_LAM) * 0.5;
  static constexpr double NW_LU2 = NW_LAMU * NW_LAMU, NW_LU4 = NW_LU2 * NW_LU2, NW_LU8 = NW_LU4 * NW_LU4;
  static constexpr double NW_LKU = NW_LU8 * NW_LU8;  // (NW_LAMU's)
  // (since format 242 the rate the long fits under NW_BS forget by learned, nw_afupd(): the drift's
  // weight against the fits' noise NW_AFK, the rate's step NW_AFM, the drift's sums' decay an
  // update NW_AFR, the rate kept within NW_AFL and NW_AFH times NW_LAML's, a block's errors by
  // older weights NW_AFC times its own at most; a fit's errors counted after its first NW_AFW
  // refits, the rate moved after the sums' first NW_AFN updates)
  static constexpr double NW_AFK = 3.55, NW_AFM = 0.2, NW_AFR = 0.996, NW_AFL = 0.1, NW_AFH = 4.0, NW_AFC = 3.08;
  static constexpr U32 NW_AFW = 32, NW_AFN = 64;
  template <int N> struct alignas(64) NwFitT {  // (N regressors: NW_NS the short fit, NW_NG the long one)
    double R[8 * (N / 4) * (N / 4 + 1)];  // the weighed sums of h h': row i's first i + 1 (from nw_ro(i), to a whole 4)
    double c[N];       // and of h y
    double w[N];       // the fit
    double ws[N > NW_NS ? NW_NS : 1];  // (the long one's: the short fit, its first NW_NS's; since format 229 one entry, unread, in a fit of NW_NS or fewer)
    U32 n;             // the samples since it was refitted
    U32 k;             // (since format 188 its refits: the long one's from NW_BS up every other one, since format 189 from NW_B4 up every 4th)
    U32 np;            // (the samples whose h h' are yet to come into R: nw_flush_f()'s, nw_flush_d()'s)
    U32 nb;            // (since format 258 the whole NW_K samples among those, their forgetting yet to come too)
    U64 pm;            // (since format 193 those of them whose long regressors' rows don't take them, by bits)
    U8 ha, hq;         // (since format 193 the period's highest ABITS; the quiet periods since the last refit)
  };
  typedef NwFitT<NW_NS> NwFit;
  typedef NwFitT<NW_NG> NwFitL;
  // (since format 234 in unsigned arithmetic, as 4 (q + 1) (2 q + r) for q = i / 4 and r = i % 4:
  // the same, i never negative, without signed division's fixups)
  static constexpr int nw_ro(int i) { return (int)(4u * ((unsigned)i / 4u + 1u) * (2u * ((unsigned)i / 4u) + (unsigned)i % 4u)); }
  static constexpr int nw_p4(int n) { return (n + 3) & ~3; }  // (n to a whole 4)
  // the sum of a[k] b[k], k < n, n a whole 4: 4 sums, of every fourth from 0, 1, 2, 3 (AVX2's
  // lanes, the same sums)
  static INLINE double nw_dot(const double* a, const double* b, int n) {
#ifdef DTSD_AVX2
    __m256d v = _mm256_setzero_pd();
    for (int k = 0; k < n; k += 4) v = _mm256_add_pd(v, _mm256_mul_pd(_mm256_loadu_pd(a + k), _mm256_loadu_pd(b + k)));
    alignas(32) double t[4];
    _mm256_store_pd(t, v);
    return (t[0] + t[1]) + (t[2] + t[3]);
#else
    double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
    for (int k = 0; k < n; k += 4) s0 += a[k] * b[k], s1 += a[k + 1] * b[k + 1], s2 += a[k + 2] * b[k + 2], s3 += a[k + 3] * b[k + 3];
    return (s0 + s1) + (s2 + s3);
#endif
  }
  // (since format 242) nw_dot(a, c, n) and nw_dot(b, c, n) in one pass, each summed as there
  static INLINE void nw_dot2(const double* a, const double* b, const double* c, int n, double& sa, double& sb) {
#ifdef DTSD_AVX2
    __m256d u = _mm256_setzero_pd(), v = _mm256_setzero_pd();
    for (int k = 0; k < n; k += 4) {
      const __m256d h = _mm256_loadu_pd(c + k);
      u = _mm256_add_pd(u, _mm256_mul_pd(_mm256_loadu_pd(a + k), h));
      v = _mm256_add_pd(v, _mm256_mul_pd(_mm256_loadu_pd(b + k), h));
    }
    alignas(32) double t[4], w[4];
    _mm256_store_pd(t, u), _mm256_store_pd(w, v);
    sa = (t[0] + t[1]) + (t[2] + t[3]), sb = (w[0] + w[1]) + (w[2] + w[3]);
#else
    double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0, r0 = 0.0, r1 = 0.0, r2 = 0.0, r3 = 0.0;
    for (int k = 0; k < n; k += 4) {
      s0 += a[k] * c[k], s1 += a[k + 1] * c[k + 1], s2 += a[k + 2] * c[k + 2], s3 += a[k + 3] * c[k + 3];
      r0 += b[k] * c[k], r1 += b[k + 1] * c[k + 1], r2 += b[k + 2] * c[k + 2], r3 += b[k + 3] * c[k + 3];
    }
    sa = (s0 + s1) + (s2 + s3), sb = (r0 + r1) + (r2 + r3);
#endif
  }
  // dst[k] = g ring[(p - 1 - k) mod M], k < n <= M, p < M: the ring's last n, newest first, by g, as
  // two runs backward, from p down and from the ring's end down
  template <int M> static INLINE void nw_rev(double* dst, const double* ring, int p, int n, double g) {
    const int n1 = p < n ? p : n;
    for (int k = 0; k < n1; k++) dst[k] = ring[p - 1 - k] * g;
    for (int k = n1; k < n; k++) dst[k] = ring[M - 1 + n1 - k] * g;
  }
  template <int M, class T> static INLINE void nw_rev(double* dst, const T* ring, int p, int n) {
    const int n1 = p < n ? p : n;
    for (int k = 0; k < n1; k++) dst[k] = ring[p - 1 - k];
    for (int k = n1; k < n; k++) dst[k] = ring[M - 1 + n1 - k];
  }
  // h (in steps) into the sums, y its value (R's rows by 4s: rows 4q to 4q + 3 4 (q + 1) wide; since
  // format 189 the AVX2 build's the block's 4 rows by each 4 of h in turn and c by 4s, each entry's
  // sum the same as before)
  template <int N> static INLINE void nw_add(NwFitT<N>& f, const double* h, double y) {
    double* Ri = f.R;
#ifdef DTSD_AVX2
    for (int q = 0; q < N / 4; q++) {
      const int W = 4 * (q + 1);
      const __m256d h0 = _mm256_set1_pd(h[4 * q]), h1 = _mm256_set1_pd(h[4 * q + 1]);
      const __m256d h2 = _mm256_set1_pd(h[4 * q + 2]), h3 = _mm256_set1_pd(h[4 * q + 3]);
      double* const R1 = Ri + W;
      double* const R2 = R1 + W;
      double* const R3 = R2 + W;
      for (int k = 0; k < W; k += 4) {
        const __m256d hk = _mm256_loadu_pd(h + k);
        _mm256_storeu_pd(Ri + k, _mm256_add_pd(_mm256_loadu_pd(Ri + k), _mm256_mul_pd(h0, hk)));
        _mm256_storeu_pd(R1 + k, _mm256_add_pd(_mm256_loadu_pd(R1 + k), _mm256_mul_pd(h1, hk)));
        _mm256_storeu_pd(R2 + k, _mm256_add_pd(_mm256_loadu_pd(R2 + k), _mm256_mul_pd(h2, hk)));
        _mm256_storeu_pd(R3 + k, _mm256_add_pd(_mm256_loadu_pd(R3 + k), _mm256_mul_pd(h3, hk)));
      }
      Ri += 4 * W;
    }
    const __m256d yv = _mm256_set1_pd(y);
    for (int i = 0; i < N; i += 4) _mm256_storeu_pd(f.c + i, _mm256_add_pd(_mm256_loadu_pd(f.c + i), _mm256_mul_pd(_mm256_loadu_pd(h + i), yv)));
#else
    for (int q = 0; q < N / 4; q++)
      for (int m = 0; m < 4; m++) {
        const int i = 4 * q + m, W = 4 * (q + 1);
        for (int k = 0; k <= i; k++) Ri[k] += h[i] * h[k];
        f.c[i] += h[i] * y;
        Ri += W;
      }
#endif
  }
  // the np samples' h's of H into R, each entry's sum sample by sample as nw_add() makes it (the AVX2
  // build's 2 of a block's 4-wide parts at a time where there are 2, its 4 rows in registers over the
  // samples): R read and written once for them, not once a sample. Since format 230 where FG each
  // entry then by LK, the forgetting that came after (nw_refit()'s and nw_forget()'s, which forget c
  // alone): the same values, R not read and written again
  template <int N, bool FG = false> static INLINE void nw_flush_d(NwFitT<N>& f, const double (*H)[N], double LK = 1.0) {
    const int S0 = (int)f.np;
    const U64 pm = f.pm;
    f.np = 0, f.pm = 0;
    if (!S0) {
      if (FG)
        for (double& r : f.R) r *= LK;
      return;
    }
    // (since format 193 the rows past the short regressors' by the samples not marked in pm alone,
    // in order: pa all of them, px those; since format 234 their h's, not their places in H)
    const double* pa[NW_K];
    const double* px[NW_K];
    int nx = 0;
    for (int t = 0; t < S0; t++) {
      pa[t] = H[t];
      if (!(pm >> t & 1)) px[nx++] = H[t];
    }
    double* Ri = f.R;
#ifdef DTSD_AVX2
    const __m256d lk = _mm256_set1_pd(LK);
    for (int q = 0; q < N / 4; q++) {
      if (q + 1 < N / 4) {  // (the next block's rows on their way meanwhile: the sums' rows, out of the cache since the last flush)
        const char* const nb = (const char*)(Ri + 16 * (q + 1));
        for (int o = 0; o < 32 * (4 * q + 8); o += 64) _mm_prefetch(nb + o, _MM_HINT_T0);
      }
      const double* const* const it = 4 * q < NW_NS ? pa : px;
      const int S = 4 * q < NW_NS ? S0 : nx;
      const int W = 4 * (q + 1);
      double* const R1 = Ri + W;
      double* const R2 = R1 + W;
      double* const R3 = R2 + W;
      int k = 0;
      for (; k + 8 <= W; k += 8) {
        __m256d a0 = _mm256_loadu_pd(Ri + k), a1 = _mm256_loadu_pd(R1 + k), a2 = _mm256_loadu_pd(R2 + k), a3 = _mm256_loadu_pd(R3 + k);
        __m256d b0 = _mm256_loadu_pd(Ri + k + 4), b1 = _mm256_loadu_pd(R1 + k + 4), b2 = _mm256_loadu_pd(R2 + k + 4), b3 = _mm256_loadu_pd(R3 + k + 4);
        for (int u = 0; u < S; u++) {
          const double* const h = it[u];
          const __m256d hk = _mm256_loadu_pd(h + k), hl = _mm256_loadu_pd(h + k + 4);
          const __m256d h0 = _mm256_broadcast_sd(h + 4 * q), h1 = _mm256_broadcast_sd(h + 4 * q + 1);
          const __m256d h2 = _mm256_broadcast_sd(h + 4 * q + 2), h3 = _mm256_broadcast_sd(h + 4 * q + 3);
          a0 = _mm256_add_pd(a0, _mm256_mul_pd(h0, hk)), b0 = _mm256_add_pd(b0, _mm256_mul_pd(h0, hl));
          a1 = _mm256_add_pd(a1, _mm256_mul_pd(h1, hk)), b1 = _mm256_add_pd(b1, _mm256_mul_pd(h1, hl));
          a2 = _mm256_add_pd(a2, _mm256_mul_pd(h2, hk)), b2 = _mm256_add_pd(b2, _mm256_mul_pd(h2, hl));
          a3 = _mm256_add_pd(a3, _mm256_mul_pd(h3, hk)), b3 = _mm256_add_pd(b3, _mm256_mul_pd(h3, hl));
        }
        if (FG) {
          a0 = _mm256_mul_pd(a0, lk), a1 = _mm256_mul_pd(a1, lk), a2 = _mm256_mul_pd(a2, lk), a3 = _mm256_mul_pd(a3, lk);
          b0 = _mm256_mul_pd(b0, lk), b1 = _mm256_mul_pd(b1, lk), b2 = _mm256_mul_pd(b2, lk), b3 = _mm256_mul_pd(b3, lk);
        }
        _mm256_storeu_pd(Ri + k, a0), _mm256_storeu_pd(R1 + k, a1), _mm256_storeu_pd(R2 + k, a2), _mm256_storeu_pd(R3 + k, a3);
        _mm256_storeu_pd(Ri + k + 4, b0), _mm256_storeu_pd(R1 + k + 4, b1), _mm256_storeu_pd(R2 + k + 4, b2), _mm256_storeu_pd(R3 + k + 4, b3);
      }
      if (k < W) {
        __m256d a0 = _mm256_loadu_pd(Ri + k), a1 = _mm256_loadu_pd(R1 + k), a2 = _mm256_loadu_pd(R2 + k), a3 = _mm256_loadu_pd(R3 + k);
        for (int u = 0; u < S; u++) {
          const double* const h = it[u];
          const __m256d hk = _mm256_loadu_pd(h + k);
          a0 = _mm256_add_pd(a0, _mm256_mul_pd(_mm256_broadcast_sd(h + 4 * q), hk));
          a1 = _mm256_add_pd(a1, _mm256_mul_pd(_mm256_broadcast_sd(h + 4 * q + 1), hk));
          a2 = _mm256_add_pd(a2, _mm256_mul_pd(_mm256_broadcast_sd(h + 4 * q + 2), hk));
          a3 = _mm256_add_pd(a3, _mm256_mul_pd(_mm256_broadcast_sd(h + 4 * q + 3), hk));
        }
        if (FG) a0 = _mm256_mul_pd(a0, lk), a1 = _mm256_mul_pd(a1, lk), a2 = _mm256_mul_pd(a2, lk), a3 = _mm256_mul_pd(a3, lk);
        _mm256_storeu_pd(Ri + k, a0), _mm256_storeu_pd(R1 + k, a1), _mm256_storeu_pd(R2 + k, a2), _mm256_storeu_pd(R3 + k, a3);
      }
      Ri += 4 * W;
    }
#else
    for (int q = 0; q < N / 4; q++)
      for (int m = 0; m < 4; m++) {
        const double* const* const it = 4 * q < NW_NS ? pa : px;
        const int S = 4 * q < NW_NS ? S0 : nx;
        const int i = 4 * q + m, W = 4 * (q + 1);
        for (int k = 0; k <= i; k++) {
          double a = Ri[k];
          for (int u = 0; u < S; u++) a += it[u][i] * it[u][k];
          Ri[k] = FG ? a * LK : a;
        }
        Ri += W;
      }
#endif
  }
  // (since format 242) nw_flush_d()'s with its sums in floats, for the long fits' and the third
  // quick fit's regressors: the samples' h's rounded to floats, each entry's products summed in
  // floats sample by sample from 0, the sum then added to the entry, and the entry by LK where FG;
  // the AVX2 build 8 or 4 of a row's entries at a time, each lane one entry's sum in the samples'
  // order as the plain build's (no fused multiply-adds): the same values either way
  // (since format 258 the samples' h's kept as floats, and NW_KB blocks of NW_K of them taken at
  // once where nothing asks for the sums between: nw_put())
  template <int N> static constexpr int nw_n8() { return (N + 7) & ~7; }
  static constexpr int NW_KB = 4, NW_KP = NW_KB * NW_K;
  static_assert(NW_KP <= 64, "a sample's bit in pm");
  template <int N, bool FG = false>
  static void nw_flush_f(NwFitT<N>& f, const float (*H)[nw_n8<N>()], double LK = 1.0) {
    const int S0 = (int)f.np;
    const U64 pm = f.pm;
    f.np = 0, f.pm = 0, f.nb = 0;
    if (!S0) {
      if (FG)
        for (double& r : f.R) r *= LK;
      return;
    }
    const float* pa[NW_KP];
    const float* px[NW_KP];
    int nx = 0;
    for (int t = 0; t < S0; t++) {
      pa[t] = H[t];
      if (!(pm >> t & 1)) px[nx++] = H[t];
    }
    double* Ri = f.R;
#ifdef DTSD_AVX2
    const __m256d lk = _mm256_set1_pd(LK);
    auto put4 = [&](double* r, __m128 v) {
      __m256d x = _mm256_add_pd(_mm256_loadu_pd(r), _mm256_cvtps_pd(v));
      if (FG) x = _mm256_mul_pd(x, lk);
      _mm256_storeu_pd(r, x);
    };
    auto put8 = [&](double* r, __m256 v) {
      put4(r, _mm256_castps256_ps128(v));
      put4(r + 4, _mm256_extractf128_ps(v, 1));
    };
    for (int q = 0; q < N / 4; q++) {
      if (q + 1 < N / 4) {  // (the next block's rows on their way meanwhile)
        const char* const nb = (const char*)(Ri + 16 * (q + 1));
        for (int o = 0; o < 32 * (4 * q + 8); o += 64) _mm_prefetch(nb + o, _MM_HINT_T0);
      }
      const float* const* const it = 4 * q < NW_NS ? pa : px;
      const int S = 4 * q < NW_NS ? S0 : nx;
      const int W = 4 * (q + 1);
      double* const R1 = Ri + W;
      double* const R2 = R1 + W;
      double* const R3 = R2 + W;
      int k = 0;
      for (; k + 16 <= W; k += 16) {
        __m256 a0 = _mm256_setzero_ps(), a1 = a0, a2 = a0, a3 = a0, b0 = a0, b1 = a0, b2 = a0, b3 = a0;
        for (int u = 0; u < S; u++) {
          const float* const h = it[u];
          const __m256 hk = _mm256_loadu_ps(h + k), hl = _mm256_loadu_ps(h + k + 8);
          const __m256 h0 = _mm256_broadcast_ss(h + 4 * q), h1 = _mm256_broadcast_ss(h + 4 * q + 1);
          const __m256 h2 = _mm256_broadcast_ss(h + 4 * q + 2), h3 = _mm256_broadcast_ss(h + 4 * q + 3);
          a0 = _mm256_add_ps(a0, _mm256_mul_ps(h0, hk)), b0 = _mm256_add_ps(b0, _mm256_mul_ps(h0, hl));
          a1 = _mm256_add_ps(a1, _mm256_mul_ps(h1, hk)), b1 = _mm256_add_ps(b1, _mm256_mul_ps(h1, hl));
          a2 = _mm256_add_ps(a2, _mm256_mul_ps(h2, hk)), b2 = _mm256_add_ps(b2, _mm256_mul_ps(h2, hl));
          a3 = _mm256_add_ps(a3, _mm256_mul_ps(h3, hk)), b3 = _mm256_add_ps(b3, _mm256_mul_ps(h3, hl));
        }
        put8(Ri + k, a0), put8(Ri + k + 8, b0), put8(R1 + k, a1), put8(R1 + k + 8, b1);
        put8(R2 + k, a2), put8(R2 + k + 8, b2), put8(R3 + k, a3), put8(R3 + k + 8, b3);
      }
      if (k + 8 <= W) {
        __m256 a0 = _mm256_setzero_ps(), a1 = a0, a2 = a0, a3 = a0;
        for (int u = 0; u < S; u++) {
          const float* const h = it[u];
          const __m256 hk = _mm256_loadu_ps(h + k);
          a0 = _mm256_add_ps(a0, _mm256_mul_ps(_mm256_broadcast_ss(h + 4 * q), hk));
          a1 = _mm256_add_ps(a1, _mm256_mul_ps(_mm256_broadcast_ss(h + 4 * q + 1), hk));
          a2 = _mm256_add_ps(a2, _mm256_mul_ps(_mm256_broadcast_ss(h + 4 * q + 2), hk));
          a3 = _mm256_add_ps(a3, _mm256_mul_ps(_mm256_broadcast_ss(h + 4 * q + 3), hk));
        }
        put8(Ri + k, a0), put8(R1 + k, a1), put8(R2 + k, a2), put8(R3 + k, a3);
        k += 8;
      }
      if (k < W) {
        __m128 a0 = _mm_setzero_ps(), a1 = a0, a2 = a0, a3 = a0;
        for (int u = 0; u < S; u++) {
          const float* const h = it[u];
          const __m128 hk = _mm_loadu_ps(h + k);
          a0 = _mm_add_ps(a0, _mm_mul_ps(_mm_broadcast_ss(h + 4 * q), hk));
          a1 = _mm_add_ps(a1, _mm_mul_ps(_mm_broadcast_ss(h + 4 * q + 1), hk));
          a2 = _mm_add_ps(a2, _mm_mul_ps(_mm_broadcast_ss(h + 4 * q + 2), hk));
          a3 = _mm_add_ps(a3, _mm_mul_ps(_mm_broadcast_ss(h + 4 * q + 3), hk));
        }
        put4(Ri + k, a0), put4(R1 + k, a1), put4(R2 + k, a2), put4(R3 + k, a3);
      }
      Ri += 4 * W;
    }
#else
    for (int q = 0; q < N / 4; q++)
      for (int m = 0; m < 4; m++) {
        const float* const* const it = 4 * q < NW_NS ? pa : px;
        const int S = 4 * q < NW_NS ? S0 : nx;
        const int i = 4 * q + m, W = 4 * (q + 1);
        for (int k = 0; k <= i; k++) {
          float a = 0.0f;
          for (int u = 0; u < S; u++) a += it[u][i] * it[u][k];
          Ri[k] = FG ? (Ri[k] + (double)a) * LK : Ri[k] + (double)a;
        }
        Ri += W;
      }
#endif
  }
  // (since format 258) a sample's h by sc, its place's weight's root, into hl as floats, and times y
  // (over that root: nw_grow()) into the first n of the sums c
  template <int N> static INLINE void nw_put(NwFitT<N>& f, float* hl, const double* h, double sc, double y, int n = N) {
#ifdef DTSD_AVX2
    const __m256d sv = _mm256_set1_pd(sc), yv = _mm256_set1_pd(y);
    for (int k = 0; k < n; k += 4) {
      const __m256d x = _mm256_mul_pd(_mm256_loadu_pd(h + k), sv);
      _mm_storeu_ps(hl + k, _mm256_cvtpd_ps(x));
      _mm256_storeu_pd(f.c + k, _mm256_add_pd(_mm256_loadu_pd(f.c + k), _mm256_mul_pd(x, yv)));
    }
#else
    for (int k = 0; k < n; k++) {
      const double x = h[k] * sc;
      hl[k] = (float)x, f.c[k] += x * y;
    }
#endif
    f.np++;
  }
  // (since format 258 where the sums take NW_KB blocks at once: a block m after the first weighs L^-2m
  // times as much till they're forgotten together, L the forgetting over half a block; its samples'
  // roots L^-m, and L^m)
  static INLINE double nw_grow(double iL, U32 m) {
    return m == 0 ? 1.0 : m == 1 ? iL : m == 2 ? iL * iL : iL * iL * iL;
  }
  static INLINE double nw_lkn(double LK, U32 m) {
    return m == 1 ? LK : m == 2 ? LK * LK : m == 3 ? LK * LK * LK : (LK * LK) * (LK * LK);
  }
  // (since format 193 the sums forgotten as a refit forgets them, where the refit is skipped; since
  // format 230 c alone, R as it takes the samples: nw_flush_f(), nw_flush_d())
  template <int N> static void nw_forget(NwFitT<N>& f, double LK) {
    for (int i = 0; i < N; i++) f.c[i] *= LK;
  }
  // the sample's y into c (since format 193 into its first n alone), its h kept for nw_flush_d()
  template <int N> static INLINE void nw_add_c(NwFitT<N>& f, const double* h, double y, int n = N) {
#ifdef DTSD_AVX2
    const __m256d yv = _mm256_set1_pd(y);
    for (int i = 0; i < n; i += 4) _mm256_storeu_pd(f.c + i, _mm256_add_pd(_mm256_loadu_pd(f.c + i), _mm256_mul_pd(_mm256_loadu_pd(h + i), yv)));
#else
    for (int i = 0; i < n; i++) f.c[i] += h[i] * y;
#endif
    f.np++;
  }
  // (the long fits' samples' h's since their sums last took them)
  alignas(64) float nw_qh[NCH][NW_BL][NW_KP][nw_n8<NW_NG>()];
  alignas(64) double nw_qs[NCH][NSUB][NW_K][NW_NS];  // (the short fits')
  NwFit nw_f[NCH][NSUB];
  NwFitL nw_fl[NCH][NW_BL];  // (the subbands under NW_BL's after their first NW_LS0 values, nw_f's before)
  NwFitT<NW_NG0> nw_f0[NCH];  // (since format 220 subband 0's in nw_fl's place)
  // (since format 243 long fits from NW_BL to NW_BU - 1 too, of NW_NGU regressors: the short fit's
  // NW_NS, the 2 earlier channels' values of the subbands either side past the short fit's
  // (NW_NLP - NW_NH of them, the long fits' under NW_BL after the subband's own lags), the NW_NE
  // earlier channels' errors and the NW_NC channels' values about the sample: nwh's without the
  // subband's own lags and the subband below's values (nwhu))
  static constexpr int NW_BU = 32, NW_NGU = NW_NS + (NW_NLP - NW_NH) + NW_NE + NW_NC;
  static_assert(NW_BU > NW_BL && NW_BU <= NSUB && NW_NGU % 4 == 0, "the upper long fits' subbands and regressors by 4s");
  NwFitT<NW_NGU> nw_fu[NCH][NW_BU - NW_BL];
  alignas(64) float nw_qhu[NCH][NW_BU - NW_BL][NW_KP][nw_n8<NW_NGU>()];
  alignas(64) float nw_qh0[NCH][NW_KP][nw_n8<NW_NG0>()];
  // (since format 230 the long fits under NW_BS whole every NW_PC-th refit, between by a step from
  // the factor of the last whole one, kept: nw_lf for subbands 1 to NW_BS - 1, nw_lf0 for subband
  // 0's; nw_learn_l(), nw_prefit())
  static constexpr int NW_PC = 4, NW_LFN = 8 * (NW_NG / 4) * (NW_NG / 4 + 1) + 2 * NW_NG + 5,
                       NW_LFN0 = 8 * (NW_NG0 / 4) * (NW_NG0 / 4 + 1) + 2 * NW_NG0 + 5;  // (nw_lff()'s, and 1)
  alignas(64) double nw_lf[NCH][NW_BS - 1][NW_LFN];
  alignas(64) double nw_lf0[NCH][NW_LFN0];
  // (since format 242) the rate the long fits under NW_BS forget by, one for them all, learned from
  // what their weights lose as they age: each fit's weights before its last refit (nw_afo) and
  // before the one before (nw_afo2), the block's squared errors by them and by its own (nw_afe,
  // each sample's weighed as the fits' are; those by older weights NW_AFC times its own at most),
  // its refits (nw_afu), the blocks since the last (nw_afb), between the last two (nw_afg) and the
  // two before (nw_afg2); from its first NW_AFW refits on, the decayed sums of the errors by wo2
  // and by wo and of its own by the samples between wo2's refit and wo's (nw_afs): the drift r,
  // what a sample more of age costs a fit over its own error, (wo2's - wo's) / that; the rate
  // nw_afp stepped NW_AFM of the way to sqrt(r / (n NW_AFK)), n the fit's regressors (the rate
  // whose drift costs as much as the noise of the fit's weights, n times the rate's half, by
  // NW_AFK), within NW_AFL and NW_AFH times NW_LAML's; nw_aflk its NW_K-th power, NW_LKL till its
  // first step (nw_afn the updates)
  alignas(32) double nw_afo[NCH][NW_BS][NW_NG0], nw_afo2[NCH][NW_BS][NW_NG0];
  double nw_afe[NCH][NW_BS][3];
  U32 nw_afu[NCH][NW_BS], nw_afb[NCH][NW_BS], nw_afg[NCH][NW_BS], nw_afg2[NCH][NW_BS];
  double nw_afs[3], nw_afp, nw_aflk;
  U32 nw_afn;
  void nw_afupd(int ch, int b, int NN, const double* wt, const double* wc) {
    const U32 nb = ++nw_afb[ch][b];
    double* const e = nw_afe[ch][b];
    if (nw_afu[ch][b] >= NW_AFW) {
      const double en = e[2], eo = e[0] < NW_AFC * en ? e[0] : NW_AFC * en, eo2 = e[1] < NW_AFC * en ? e[1] : NW_AFC * en;
      nw_afs[0] = nw_afs[0] * NW_AFR + eo2;
      nw_afs[1] = nw_afs[1] * NW_AFR + eo;
      nw_afs[2] = nw_afs[2] * NW_AFR + en * (double)(NW_K * nw_afg2[ch][b]);
      const double p0 = 1.0 - NW_LAML;
      if (!(nw_afp > 0.0)) nw_afp = p0;
      if (++nw_afn >= NW_AFN && nw_afs[2] > 0.0) {
        double r = (nw_afs[0] - nw_afs[1]) / nw_afs[2];
        if (!(r > 0.0)) r = 0.0;
        double ps = sqrt(r / ((double)NN * NW_AFK));
        if (!(ps > p0 * NW_AFL)) ps = p0 * NW_AFL;
        if (ps > p0 * NW_AFH) ps = p0 * NW_AFH;
        nw_afp += NW_AFM * (ps - nw_afp);
        double l = 1.0 - nw_afp;
        l *= l, l *= l, l *= l, l *= l;
        nw_aflk = l;
      }
    }
    e[0] = e[1] = e[2] = 0.0;
    if (memcmp(wt, wc, NN * sizeof(double))) {
      if (nw_afu[ch][b] + 2 >= NW_AFW) {  // (the two copies the first errors counted take, and on)
        memcpy(nw_afo2[ch][b], nw_afo[ch][b], NN * sizeof(double));
        memcpy(nw_afo[ch][b], wt, NN * sizeof(double));
      }
      nw_afg2[ch][b] = nw_afg[ch][b], nw_afg[ch][b] = nb, nw_afb[ch][b] = 0, nw_afu[ch][b]++;
    }
  }
  // (since format 229 two quick fits beside the subband's fits, in every subband: one of NW_XN
  // regressors, the subband's last NW_XO values and the NW_NX earlier channels' of the sample the
  // short fit has (nwh's first NW_XO, and its NW_NX from NW_NO), each sample weighed as the fits'
  // are and by NW_XLAM a sample since (nw_fx); one of the 4 earlier channels' values of the sample
  // alone (nwh's 4 from NW_NO), by NW_X2LAM a sample since (nw_fx2); each refitted every NW_K
  // samples, its ridge NW_XRIDGE of its mean diagonal (nw_xrefit()); their values less the fit's, in
  // steps, the blend's fourth and fifth inputs: the channels' ties as they have been of late, where
  // the fits, of some hundreds of samples, follow them slowly; and two choices beside the cascade's
  // four, weighed by their errors' means as those are (nwc_ms). From the subband's NW_XS0-th value,
  // 2 NW_K before the cascade's start, the only reader of their values: a short stream, whose
  // subbands have fewer, without them. Each sample into their sums as it comes (nw_add()), not
  // kept till a refit as the fits' are: the same sums, R small, on fewer pages)
  static constexpr int NW_XO = 4, NW_XN = NW_XO + NW_NX, NW_X2N = 4, NW_XS0 = NW_CS0 - 2 * NW_K;
  // (NW_XLAM 0.97 before format 233; NW_X2LAM 0.995 before format 241, 0.9935 before format 244)
  static constexpr double NW_XLAM = 0.9645, NW_X2LAM = 0.99155, NW_XRIDGE = 1e-4;
  static constexpr double NW_XL2 = NW_XLAM * NW_XLAM, NW_XL4 = NW_XL2 * NW_XL2, NW_XL8 = NW_XL4 * NW_XL4;
  static constexpr double NW_XLK = NW_XL8 * NW_XL8;  // (NW_XLAM to the NW_K)
  static constexpr double NW_X2L2 = NW_X2LAM * NW_X2LAM, NW_X2L4 = NW_X2L2 * NW_X2L2, NW_X2L8 = NW_X2L4 * NW_X2L4;
  static constexpr double NW_X2LK = NW_X2L8 * NW_X2L8;  // (NW_X2LAM to the NW_K)
  static_assert(NW_XN % 4 == 0 && NW_X2N == 4 && NW_XO + NW_X2N <= NW_XN && NW_XO <= NW_NO && NW_K == 16,
                "the quick fits' regressors by 4s, the second's the first's from NW_XO, the LKs' 16 samples");
  static_assert(NW_XS0 >= 0 && NW_XS0 < NW_CS0 && NW_CS0 < 255, "nw_sc meets NW_XS0 and NW_CS0 once, on its way to 255");
  static_assert(NW_NO - NW_NH >= NW_XO, "(since format 232) the quick fit's lags not the channels' values");
  NwFitT<NW_XN> nw_fx[NCH][NSUB];
  NwFitT<NW_X2N> nw_fx2[NCH][NSUB];
  // (since format 230 a third quick fit, in the subbands under NW_BL, since format 242 in every
  // subband: of NW_X3N regressors, the first quick fit's 12, the subband below's NW_NB values of
  // the long fits (subband 0's first NW_NB of the LFE's) and the 2 earlier channels' NW_NC about
  // the sample (nwh's from NW_NS + NW_NLP + NW_NE, or NW_NS + NW_NLP0 + NW_NE, and its NW_NC after
  // the long fit's NW_NB or NW_NF), each sample weighed as the fits' are and by NW_X3LAM a sample
  // since (nw_fx3); its samples' h's kept till its sums take them, as the long fits' are (nw_qx3,
  // nw_flush_f(); every NW_K samples before format 258, since then as the fit is solved), and the
  // sums forgotten by NW_K samples, the fit solved every NW_X3S-th time (nw_x3learn(); before format
  // 243 every 2nd, from NW_BL up every 4th since format 242):
  // the channels' ties of a few hundred samples, which the first quick fit, of fewer, forgets: its
  // value less the fit's the blend's sixth input and a seventh choice. Since format 243 not from
  // NW_BL to NW_BU - 1, beside the long fits there)
  static constexpr int NW_X3N = NW_XN + NW_NB + NW_NC, NW_X3S = 4;
  static constexpr double NW_X3LAM = 0.99, NW_X3RIDGE = 1e-4;
  static constexpr double NW_X3L2 = NW_X3LAM * NW_X3LAM, NW_X3L4 = NW_X3L2 * NW_X3L2, NW_X3L8 = NW_X3L4 * NW_X3L4;
  static constexpr double NW_X3LK = NW_X3L8 * NW_X3L8;  // (NW_X3LAM to the NW_K)
  static_assert(NW_X3N % 4 == 0 && NW_NB <= NW_NF, "the third quick fit's regressors by 4s, subband 0's the LFE's");
  NwFitT<NW_X3N> nw_fx3[NCH][NSUB];
  alignas(64) float nw_qx3[NCH][NSUB][NW_KP][nw_n8<NW_X3N>()];
  static void nw_x3learn(NwFitT<NW_X3N>& f, float (*H)[nw_n8<NW_X3N>()], const double* hx, double scw, double ysw,
                         int st) {
    constexpr int N = NW_X3N, RT = 8 * (N / 4) * (N / 4 + 1);
    static_assert(NW_X3S <= NW_KB, "its solves within its samples' ring");
    nw_put(f, H[f.np], hx, scw * nw_grow(1.0 / NW_X3L8, f.nb), ysw * nw_grow(NW_X3L8, f.nb));
    if (++f.n < NW_K) return;
    f.n = 0, f.nb++;
    for (int i = 0; i < N; i++) f.c[i] *= NW_X3LK;
    if (++f.k % st) return;
    nw_flush_f<N, true>(f, H, nw_lkn(NW_X3LK, f.nb));
    alignas(32) double A[RT + N + 4];
    double tr = 0.0;
    for (int t = 0; t < RT; t++) A[t] = f.R[t];
    for (int i = 0; i < N; i++) A[RT + i] = f.c[i];
    for (int i = 0; i < N; i++) tr += A[nw_ro(i) + i];
    if (!(tr > 0.0)) return;
    double ws[NW_NS];  // (nw_chol()'s short fit, which a fit of more than NW_NS regressors has; unread)
    nw_chol<N>(A, tr / N * NW_X3RIDGE, f.w, ws);
  }
  template <int N> static void nw_xrefit(NwFitT<N>& f, double LK) {
    constexpr int RT = 8 * (N / 4) * (N / 4 + 1);
    alignas(32) double A[RT + N + 4];
    double tr = 0.0;
    for (int t = 0; t < RT; t++) A[t] = f.R[t] *= LK;
    for (int i = 0; i < N; i++) A[RT + i] = f.c[i] *= LK;
    for (int i = 0; i < N; i++) tr += A[nw_ro(i) + i];
    if (!(tr > 0.0)) return;
    nw_chol<N>(A, tr / N * NW_XRIDGE, f.w, nullptr);
  }
  double nw_el[NCH][NW_BU], nw_es[NCH][NW_BU];
  U8 nw_sc[NCH][NSUB];  // (since format 192 the subband's values so far, to 255)
  S8 nw_rs[NCH][NSUB];  // (since format 225 the sign of the subband's last value less the fit's value, 0 none)
  // (since format 193 the running share of the unbound values at ABITS 1 or under, in 65536ths, each
  // value a 4096th of it; at NW_LEAN or more the stream is lean: code_q()'s)
  S32 nw_lq;
  static constexpr S32 NW_LEAN = 40960;
  static constexpr int NW_RQ = 4;
  // (since format 243 from NW_BS up, of the long fits' refits of the short regressors alone (those
  // not whole), the ones on every NW_SRP-th turn alone made, the others' sums forgotten as the
  // refit would forget them: nw_learn_l())
  static constexpr int NW_SRP = 4;
  // (since format 232 channel ch's subband b's short fit, from NW_BA up, at its NW_HS0-th value: its
  // last NW_NH lags' rows and columns of its sums, their weights and the samples' yet to come zeroed,
  // those slots the channels' values from then on)
  void nw_hstart(int ch, int b) {
    NwFit& f = nw_f[ch][b];
    for (int m = NW_NO - NW_NH; m < NW_NO; m++) {
      for (int i = 0; i < NW_NS; i++)
        if (m < 4 * (i / 4 + 1)) f.R[nw_ro(i) + m] = 0.0;
      for (int k = 0; k < 4 * (m / 4 + 1); k++) f.R[nw_ro(m) + k] = 0.0;
      f.c[m] = f.w[m] = 0.0;
      for (U32 p = 0; p < f.np; p++) nw_qs[ch][b][p][m] = 0.0;
    }
  }
  // (since format 192 the long fit of channel ch's subband b from its short one's sums and fit, as if
  // its other regressors had been 0 before)
  void nw_lstart(int ch, int b) {
    if (b >= NW_BL) nw_lstart_t(nw_fu[ch][b - NW_BL], ch, b);
    else if (b) nw_lstart_t(nw_fl[ch][b], ch, b);
    else nw_lstart_t(nw_f0[ch], ch, b);
  }
  template <int N> void nw_lstart_t(NwFitT<N>& g, int ch, int b) {
    const NwFit& f = nw_f[ch][b];
    nw_flush_d(nw_f[ch][b], nw_qs[ch][b]);
    memset(&g, 0, sizeof g);
    memcpy(g.R, f.R, sizeof f.R);
    for (int i = 0; i < NW_NS; i++) g.c[i] = f.c[i], g.w[i] = f.w[i], g.ws[i] = f.w[i];
    g.n = f.n;
    nw_el[ch][b] = nw_es[ch][b] = 0.0;
  }
  // a long fit's sample (code_q()'s): h by scw into its sums (kept in qh till nw_flush_f() takes
  // them), y by ysw; every NW_K samples refitted (since format 220 for subband 0's too; since format
  // 242 under NW_BS forgetting by LKL, nw_aflk's)
  template <int N>
  static void nw_learn_l(NwFitT<N>& g, float (*qh)[nw_n8<N>()], const double* nwh, double scw, double ysw, bool part,
                         int a, int b, bool lean, double* Lf, double LKL) {
    // (since format 258 from NW_BS up the samples of NW_KB blocks into the sums at once, or of those
    // before a refit, each block by its forgetting: nw_grow())
    const bool df = b >= NW_BS;
    const double L8 = b >= NW_BL ? NW_LU8 : NW_L8, i8 = b >= NW_BL ? 1.0 / NW_LU8 : 1.0 / NW_L8;
    if (part) g.pm |= (U64)1 << g.np;
    if (df) nw_put(g, qh[g.np], nwh, scw * nw_grow(i8, g.nb), ysw * nw_grow(L8, g.nb), part ? NW_NS : N);
    else nw_put(g, qh[g.np], nwh, scw, ysw, part ? NW_NS : N);
    g.ha = (U8)(a > g.ha ? a : g.ha);
    if (++g.n == NW_K) {
      g.n = 0, g.nb++;
      const double LK = b >= NW_BL ? NW_LKU : b >= NW_BS ? NW_LK : LKL;  // (since format 243 NW_LKU from NW_BL up)
      auto flush = [&]() { nw_flush_f<N, true>(g, qh, nw_lkn(LK, g.nb)); };
      if (!df) flush();
      if (g.ha > 1 || !lean || ++g.hq >= NW_RQ) {
        g.hq = 0;
        // (since format 226 from NW_BS up half as often as before: to NW_B4 every 4th, past it every
        // 8th (lean, every 8th and 16th); between, the long fit's first NW_NS by its others as they
        // are, nw_refit())
        // (since format 230 under NW_BS, but where lean, whole every NW_PC-th time and where the factor
        // kept (Lf) isn't whole; between, nw_prefit())
        if (Lf && !lean) {
          if (g.k++ % NW_PC == 0 || !(Lf[nw_lff<N>()] > 0.0)) nw_refit(g, false, true, Lf, LKL);
          else nw_prefit(g, Lf, LKL);
        } else {
          const bool lg = lean ? (b < NW_BS ? (++g.k & 1) == 1 : b < NW_B4 ? (++g.k & 7) == 1 : (++g.k & 15) == 1)
                               : b < NW_BS || (b < NW_B4 ? (++g.k & 3) == 1 : b < NW_BL ? (++g.k & 7) == 1 : (++g.k & 15) == 1);
          if (!lg && b >= NW_BS && g.k % NW_SRP != 0) nw_forget(g, LK);  // (since format 243)
          else {
            if (df) flush();
            nw_refit(g, b >= NW_BS && b < NW_BL, lg, lg ? Lf : nullptr, b >= NW_BL ? NW_LKU : LKL);
          }
        }
      } else
        nw_forget(g, LK);
      if (g.nb == NW_KB) flush();
      g.ha = 0;
    }
  }
  // (since format 169 the fit's errors, in steps, cascaded (code_q()): an NLMS fit of its last
  // NWC_K (nwc_e, a ring of them in values, from nwc_p; its weights nwc_w, each step NWC_MU of their
  // power), and of what that leaves a least squares fit by the 2 nearest earlier channels' errors
  // and values of the sample, forgetting by NWC_LAM a sample (nwc_R, the sums of h h', its lower 4
  // by 4 by rows, and nwc_c, of h by what's left: nwc_solve()); the mean squares of the errors of
  // the fit alone, with the NLMS fit's value and with both parts', each sample a 64th of them
  // (nwc_ms, by MS_1, MS_O, MS_2; a 128th since format 170, since format 171 the means of NWC_GS's
  // measure), the least of them taken; the fit's errors of the subband's 8, in values, for the
  // channels after it (nwc_r, 0 where there is no step). Since format 185 a second least squares
  // fit beside that one, of the same, forgetting by NWC_LAM2 (nwc_Rs, nwc_cs), its errors' mean
  // as the first's (MS_2S): the one whose mean has been the less is the least squares part)
  static constexpr int NWC_K = 32;
  static_assert((NWC_K & (NWC_K - 1)) == 0 && NWC_K % 4 == 0, "nwc_e's ring a power of 2, nw_dot()'s 4s");
  // (NWC_MU 0.02 and NWC_LAM 0.88 before format 171, 0.08 and 0.85 before format 185, NWC_MU 0.1 before format 226,
  // 0.13 before format 227, 0.169 before format 230, NWC_LAM 0.9 before format 229, 0.915 before format 230; NWC_LAM2
  // 0.97 before format 229, 0.95 before format 233; NWC_RIDGE 0.04 before format 171, 0.02 before format 226, 0.026
  // before format 229, 0.075 before format 233)
  static constexpr double NWC_MU = 0.13, NWC_LAM = 0.9065, NWC_LAM2 = 0.9615, NWC_RIDGE = 0.0444;
  // (since format 187 each NLMS fit's step by its error times s / sqrt(s^2 + NWC_RK e^2), s the
  // spread: robust to the errors it can't follow, as the fits' samples' weights are (NW_WG))
  static constexpr double NWC_RK = 0.05;
  // (since format 186 NWC_M more NLMS fits beside that one, of the same, stepping by 0.25, 0.03,
  // 0.01 and 0.003 of the power (nwc_mux(); nwc_wx), each by its own error, their errors' means as
  // its (nwc_ms's first): the NLMS part their values weighed by (m / m_i)^NWC_P, m_i a fit's errors'
  // mean and m the least of them (the weighed value's errors' mean MS_OC); the cascade's four choices,
  // where the least was taken, weighed so too, by NWC_PT (64 before format 229, where with the quick
  // fits' two they became six)
  static constexpr int NWC_M = 4, NWC_P = 32, NWC_PT = 32;
  static constexpr double nwc_mux(int i) { return i == 0 ? 0.25 : i == 1 ? 0.03 : i == 2 ? 0.01 : 0.003; }
  // (since format 258 four doubles at once, the compiler's vectors: AVX2's registers, elsewhere two of
  // SSE2's, the same sums)
  typedef double NwV __attribute__((vector_size(32)));
  static INLINE NwV nv_ld(const double* p) {
    NwV v;
    memcpy(&v, p, sizeof v);
    return v;
  }
  static INLINE void nv_st(double* p, NwV v) { memcpy(p, &v, sizeof v); }
  static INLINE NwV nv_all(double x) { return NwV{x, x, x, x}; }
  static INLINE double nv_sum(NwV v) { return (v[0] + v[1]) + (v[2] + v[3]); }
  static INLINE NwV nv_sum4(NwV a, NwV b, NwV c, NwV d) {  // (each one's nv_sum())
#ifdef DTSD_AVX2
    const __m256d t = _mm256_hadd_pd((__m256d)a, (__m256d)b), u = _mm256_hadd_pd((__m256d)c, (__m256d)d);
    return (NwV)_mm256_add_pd(_mm256_permute2f128_pd(t, u, 0x20), _mm256_permute2f128_pd(t, u, 0x31));
#else
    return NwV{nv_sum(a), nv_sum(b), nv_sum(c), nv_sum(d)};
#endif
  }
  static INLINE NwV nv_sqrt(NwV v) {
#ifdef DTSD_AVX2
    return (NwV)_mm256_sqrt_pd((__m256d)v);
#else
    return NwV{sqrt(v[0]), sqrt(v[1]), sqrt(v[2]), sqrt(v[3])};
#endif
  }
  template <int Q> static INLINE NwV nv_pow(NwV r) {  // (r^Q, Q a power of 2)
    for (int k = 1; k < Q; k *= 2) r *= r;
    return r;
  }
  // the cascade's NLMS fits' values of x, w's and the NWC_M of wx's (to y); 1 + the sum of x's squares
  static INLINE double nwc_out(const double* w, const double (*wx)[NWC_K], const double* x, double& y0, double* y) {
    NwV a = nv_all(0.0), b = a, c = a, d = a, e = a, q = a;
    for (int k = 0; k < NWC_K; k += 4) {
      const NwV h = nv_ld(x + k);
      a += nv_ld(w + k) * h, q += h * h;
      b += nv_ld(wx[0] + k) * h, c += nv_ld(wx[1] + k) * h, d += nv_ld(wx[2] + k) * h, e += nv_ld(wx[3] + k) * h;
    }
    y0 = nv_sum(a), nv_st(y, nv_sum4(b, c, d, e));
    return 1.0 + nv_sum(q);
  }
  // their weights' steps along x, by s and by t
  static INLINE void nwc_step(double* w, double (*wx)[NWC_K], const double* x, double s, NwV t) {
    const NwV s0 = nv_all(s), t0 = nv_all(t[0]), t1 = nv_all(t[1]), t2 = nv_all(t[2]), t3 = nv_all(t[3]);
    for (int k = 0; k < NWC_K; k += 4) {
      const NwV h = nv_ld(x + k);
      nv_st(w + k, nv_ld(w + k) + s0 * h);
      nv_st(wx[0] + k, nv_ld(wx[0] + k) + t0 * h), nv_st(wx[1] + k, nv_ld(wx[1] + k) + t1 * h);
      nv_st(wx[2] + k, nv_ld(wx[2] + k) + t2 * h), nv_st(wx[3] + k, nv_ld(wx[3] + k) + t3 * h);
    }
  }
  template <int Q> static INLINE double nwc_pow(double r) {  // (r^Q, Q a power of 2)
    for (int k = 1; k < Q; k *= 2) r *= r;
    return r;
  }
  // (since format 171 each choice's errors measured by g = e^2 / (e^2 + NWC_GS s^2), s the spread,
  // in steps, and not by their squares, their means an NWC_GR-th a sample (a 128th before, a 256th
  // before format 226, a 150th before format 227, a 115th before format 229): a choice is as good as
  // how often it's near, not how far its misses go; NWC_GS 16 before format 226)
  static constexpr double NWC_GS = 13.5, NWC_GR = 90.0;
  // (since format 171 the two parts blended, and in the subbands under NW_BL the other fit's value
  // less the one taken (nwb_x()): a least squares fit of the fit's error on the three, forgetting by
  // NWB_LAM a sample, its ridge NWB_RIDGE of its mean diagonal (nwb_R, the sums of their products,
  // its lower 3 by 3 by rows, nwb_c, of them by the error; nwb_solve()): a fourth choice, by the
  // mean square of its errors (MS_B) as the other three's; since format 229 on five, the quick
  // fits' values less the fit's the fourth and fifth (nw_fx, nw_fx2; its lower 5 by 5), its
  // coefficients kept (nwb_a) and re-solved every NWB_P-th sample, 0 till the first; since format 230
  // on six, the third quick fit's the sixth (nw_fx3, before format 242 0 from NW_BL up))
  // (NWB_LAM 0.998 before format 185, 0.997 before format 229; NWB_RIDGE 0.01 before format 229)
  static constexpr double NWB_LAM = 0.998, NWB_RIDGE = 0.075;
  // (since format 185 a second blend beside it, of the same, forgetting by NWB_LAM2 (nwb_Rf, nwb_cf), its
  // errors' mean as the first's (MS_BF): the fourth choice the one whose mean has been the less, the faster's
  // where under NWB_K of the other's)
  static constexpr double NWB_LAM2 = 0.95, NWB_K = 0.992;  // (NWB_LAM2 0.98 before format 229, NWB_K 0.99 before format 226)
  static constexpr int NWB_N = 6, NWB_P = 4;  // (since format 229; NWB_N 5 before format 230)
  alignas(64) double nwb_R[NCH][NSUB][24], nwb_c[NCH][NSUB][8];
  alignas(64) double nwb_Rf[NCH][NSUB][24], nwb_cf[NCH][NSUB][8];
  alignas(64) double nwb_a[NCH][NSUB][8], nwb_af[NCH][NSUB][8];  // (since format 229 the two blends' coefficients)
  // (in steps: the other fit's value less the one taken, nwo less nwy, since format 187 where both
  // are weighed the less weighed one's less the two's weighed; 0 outside the subbands under NW_BL)
  static double nwb_x(bool nwl, double nwy, double nwo, double sc) { return nwl ? (nwo - nwy) * sc : 0.0; }
#ifdef DTSD_AVX2
  // (the cascade's and the blend's sums of a sample (code_q_t()'s), the AVX2 build's: R's lower
  // triangle by rows, each entry L R + x_i x_k (and M R2 + x_i x_k), c's L c + x_i y (M c2 + x_i y),
  // 4 entries at a time, the products' lanes made by permutes: each entry as the rows' loops make it.
  // nw_tri4: 4 by 4 (10 entries); nw_tri6: 6 by 6 (21), its last row and c's last where x6, else
  // untouched)
  static INLINE void nw_lup(double* R, double* R2, __m256d hh, __m256d L, __m256d M) {
    _mm256_storeu_pd(R, _mm256_add_pd(_mm256_mul_pd(L, _mm256_loadu_pd(R)), hh));
    _mm256_storeu_pd(R2, _mm256_add_pd(_mm256_mul_pd(M, _mm256_loadu_pd(R2)), hh));
  }
  static INLINE void nw_tri4(double* R, double* R2, double* c, double* c2, const double* x, double y, double l, double m) {
    const __m256d L = _mm256_set1_pd(l), M = _mm256_set1_pd(m), v = _mm256_loadu_pd(x);
    nw_lup(R, R2, _mm256_mul_pd(_mm256_permute4x64_pd(v, 0x94), _mm256_permute4x64_pd(v, 0x10)), L, M);  // (1 1 2 | 0 0 1 0 -> 0,1,1,2 by 0,0,1,0)
    nw_lup(R + 4, R2 + 4, _mm256_mul_pd(_mm256_permute4x64_pd(v, 0xFA), _mm256_permute4x64_pd(v, 0x49)), L, M);
    const double h83 = x[3] * x[2], h93 = x[3] * x[3];
    R[8] = l * R[8] + h83, R2[8] = m * R2[8] + h83;
    R[9] = l * R[9] + h93, R2[9] = m * R2[9] + h93;
    const __m256d hy = _mm256_mul_pd(v, _mm256_set1_pd(y));
    _mm256_storeu_pd(c, _mm256_add_pd(_mm256_mul_pd(L, _mm256_loadu_pd(c)), hy));
    _mm256_storeu_pd(c2, _mm256_add_pd(_mm256_mul_pd(M, _mm256_loadu_pd(c2)), hy));
  }
  static INLINE void nw_tri6(double* R, double* R2, double* c, double* c2, const double* x, double y, double l, double m, bool x6) {
    const __m256d L = _mm256_set1_pd(l), M = _mm256_set1_pd(m), v = _mm256_loadu_pd(x);
    const __m256d h4 = _mm256_set1_pd(x[4]);
    nw_lup(R, R2, _mm256_mul_pd(_mm256_permute4x64_pd(v, 0x94), _mm256_permute4x64_pd(v, 0x10)), L, M);  // (0,1,1,2 by 0,0,1,0)
    nw_lup(R + 4, R2 + 4, _mm256_mul_pd(_mm256_permute4x64_pd(v, 0xFA), _mm256_permute4x64_pd(v, 0x49)), L, M);  // (2,2,3,3 by 1,2,0,1)
    nw_lup(R + 8, R2 + 8, _mm256_mul_pd(_mm256_blend_pd(_mm256_permute4x64_pd(v, 0xFF), h4, 0xC), _mm256_permute4x64_pd(v, 0x4E)), L,
           M);  // (3,3,4,4 by 2,3,0,1)
    // (entries 12 to 15: 4,4,4,5 by 2,3,4,0; the last, row 5's first, where x6)
    const __m256d a3 = _mm256_setr_pd(x[4], x[4], x[4], x[5]), b3 = _mm256_blend_pd(_mm256_permute4x64_pd(v, 0x0E), h4, 0x4);
    const __m256d hh3 = _mm256_mul_pd(a3, b3);
    const __m256d r3 = _mm256_add_pd(_mm256_mul_pd(L, _mm256_loadu_pd(R + 12)), hh3);
    const __m256d s3 = _mm256_add_pd(_mm256_mul_pd(M, _mm256_loadu_pd(R2 + 12)), hh3);
    const __m256d hy = _mm256_mul_pd(v, _mm256_set1_pd(y));
    _mm256_storeu_pd(c, _mm256_add_pd(_mm256_mul_pd(L, _mm256_loadu_pd(c)), hy));
    _mm256_storeu_pd(c2, _mm256_add_pd(_mm256_mul_pd(M, _mm256_loadu_pd(c2)), hy));
    const double h4y = x[4] * y;
    c[4] = l * c[4] + h4y, c2[4] = m * c2[4] + h4y;
    if (x6) {
      _mm256_storeu_pd(R + 12, r3), _mm256_storeu_pd(R2 + 12, s3);
      nw_lup(R + 16, R2 + 16, _mm256_mul_pd(_mm256_set1_pd(x[5]), _mm256_setr_pd(x[1], x[2], x[3], x[4])), L, M);  // (5 by 1,2,3,4)
      const double h20 = x[5] * x[5], h5y = x[5] * y;
      R[20] = l * R[20] + h20, R2[20] = m * R2[20] + h20;
      c[5] = l * c[5] + h5y, c2[5] = m * c2[5] + h5y;
    } else {
      _mm256_storeu_pd(R + 12, _mm256_blend_pd(r3, _mm256_loadu_pd(R + 12), 0x8));
      _mm256_storeu_pd(R2 + 12, _mm256_blend_pd(s3, _mm256_loadu_pd(R2 + 12), 0x8));
    }
  }
#endif
  // (R + d I) a = c by L D L' (R's lower N by N by rows, 3 by 3 before format 229, d its mean
  // diagonal by NWB_RIDGE): a, 0 where a pivot isn't positive (since format 185 L's products by the
  // pivots, dv, not over their inverses: fewer divisions; before format 229 a h, every sample; since
  // format 230 N the blend's inputs, NWB_N where the third quick fit is, NWB_N - 1 elsewhere: by x3,
  // the two below)
  template <int N> static void nwb_solve(const double* R, const double* c, double* a) {
    double tr = 0.0;
    for (int i = 0; i < N; i++) tr += R[i * (i + 3) / 2];
    const double d = tr / N * NWB_RIDGE + 1e-9;
    double L[N * (N + 1) / 2], iD[N], dv[N], z[N];
    for (int i = 0, ri = 0; i < N; ri += ++i) {
      for (int k = 0, rk = 0; k < i; rk += ++k) {
        double t = R[ri + k];
        for (int m = 0; m < k; m++) t -= L[ri + m] * L[rk + m] * dv[m];
        L[ri + k] = t * iD[k];
      }
      double t = R[ri + i] + d;
      for (int m = 0; m < i; m++) t -= L[ri + m] * L[ri + m] * dv[m];
      if (!(t > 0.0)) {
        for (int k = 0; k < N; k++) a[k] = 0.0;
        return;
      }
      dv[i] = t, iD[i] = 1.0 / t;
    }
    for (int i = 0, ri = 0; i < N; ri += ++i) {
      double t = c[i];
      for (int m = 0; m < i; m++) t -= L[ri + m] * z[m];
      z[i] = t;
    }
    for (int i = N - 1; i >= 0; i--) {
      double t = z[i] * iD[i];
      for (int m = i + 1; m < N; m++) t -= L[m * (m + 1) / 2 + i] * a[m];
      a[i] = t;
    }
  }
  template <int N> static double nwb_dot(const double* a, const double* h) {
    double t = a[0] * h[0];
    for (int k = 1; k < N; k++) t += a[k] * h[k];
    return t;
  }
  // (since format 230 the blend's coefficients solved, by its inputs, and its value)
  static void nwb_solve(bool x3, const double* R, const double* c, double* a) {
    if (x3) nwb_solve<NWB_N>(R, c, a);
    else nwb_solve<NWB_N - 1>(R, c, a);
  }
  static double nwb_dot(bool x3, const double* a, const double* h) { return x3 ? nwb_dot<NWB_N>(a, h) : nwb_dot<NWB_N - 1>(a, h); }
#ifdef DTSD_AVX2
  // (the AVX2 build's: two of the solves at once, (R, c) into a and (R2, c2) into a2, each in a lane
  // of its own, by the same operations as nwb_solve()'s and nwc_solve()'s, a pivot's two divisions
  // in one instruction: the chains of divisions, the solves' time, side by side; a lane whose pivot
  // isn't positive goes on, its values unread, the lane's results 0 at the end)
  static INLINE __m128d nw_ld2(const double* a, const double* b, int i) { return _mm_loadh_pd(_mm_load_sd(a + i), b + i); }
  template <int N> static INLINE __m128d nw_ldl2(const double* R, const double* R2, __m128d d, __m128d* L, __m128d* iD) {
    __m128d dv[N], ok = _mm_castsi128_pd(_mm_set1_epi32(-1));
    for (int i = 0, ri = 0; i < N; ri += ++i) {
      for (int k = 0, rk = 0; k < i; rk += ++k) {
        __m128d t = nw_ld2(R, R2, ri + k);
        for (int m = 0; m < k; m++) t = _mm_sub_pd(t, _mm_mul_pd(_mm_mul_pd(L[ri + m], L[rk + m]), dv[m]));
        L[ri + k] = _mm_mul_pd(t, iD[k]);
      }
      __m128d t = _mm_add_pd(nw_ld2(R, R2, ri + i), d);
      for (int m = 0; m < i; m++) t = _mm_sub_pd(t, _mm_mul_pd(_mm_mul_pd(L[ri + m], L[ri + m]), dv[m]));
      ok = _mm_and_pd(ok, _mm_cmpgt_pd(t, _mm_setzero_pd()));
      dv[i] = t, iD[i] = _mm_div_pd(_mm_set1_pd(1.0), t);
    }
    return ok;
  }
  template <int N> static INLINE void nw_back2(const double* c, const double* c2, const __m128d* L, const __m128d* iD, __m128d* a) {
    __m128d z[N];
    for (int i = 0, ri = 0; i < N; ri += ++i) {
      __m128d t = nw_ld2(c, c2, i);
      for (int m = 0; m < i; m++) t = _mm_sub_pd(t, _mm_mul_pd(L[ri + m], z[m]));
      z[i] = t;
    }
    for (int i = N - 1; i >= 0; i--) {
      __m128d t = _mm_mul_pd(z[i], iD[i]);
      for (int m = i + 1; m < N; m++) t = _mm_sub_pd(t, _mm_mul_pd(L[m * (m + 1) / 2 + i], a[m]));
      a[i] = t;
    }
  }
  template <int N> static INLINE void nwb_solve2(const double* R, const double* c, double* a, const double* R2, const double* c2, double* a2) {
    __m128d tr = _mm_setzero_pd();
    for (int i = 0; i < N; i++) tr = _mm_add_pd(tr, nw_ld2(R, R2, i * (i + 3) / 2));
    const __m128d d = _mm_add_pd(_mm_mul_pd(_mm_div_pd(tr, _mm_set1_pd((double)N)), _mm_set1_pd(NWB_RIDGE)), _mm_set1_pd(1e-9));
    __m128d L[N * (N + 1) / 2], iD[N], x[N];
    const __m128d ok = nw_ldl2<N>(R, R2, d, L, iD);
    nw_back2<N>(c, c2, L, iD, x);
    for (int k = 0; k < N; k++) x[k] = _mm_and_pd(x[k], ok), _mm_storel_pd(a + k, x[k]), _mm_storeh_pd(a2 + k, x[k]);
  }
  static INLINE void nwb_solve2(bool x3, const double* R, const double* c, double* a, const double* R2, const double* c2, double* a2) {
    if (x3) nwb_solve2<NWB_N>(R, c, a, R2, c2, a2);
    else nwb_solve2<NWB_N - 1>(R, c, a, R2, c2, a2);
  }
#endif
  alignas(64) double nwc_w[NCH][NSUB][NWC_K], nwc_e[NCH][NSUB][NWC_K];
  // (since format 258 the errors' means side by side, by place: the NWC_M fits' 0-3, then as MS_* say:
  // the fit's alone, with NWC_MU's fit's value, with the NLMS part, with the least squares part, by
  // either of its fits, the blend's, the faster's, and the three quick fits')
  enum { MS_1 = 4, MS_O = 5, MS_OC = 6, MS_2 = 7, MS_2S = 8, MS_B = 9, MS_BF = 10, MS_X = 11 };
  alignas(64) double nwc_ms[NCH][NSUB][16];
  alignas(64) double nwc_wx[NCH][NSUB][NWC_M][NWC_K];
  alignas(64) double nwc_r[NCH][NSUB][8], nwc_R[NCH][NSUB][12], nwc_c[NCH][NSUB][4], nwc_Rs[NCH][NSUB][12],
      nwc_cs[NCH][NSUB][4];
  U8 nwc_p[NCH][NSUB];
  // (R + d I) a = c by L D L' (R's lower 4 by 4 by rows, d its mean diagonal by NWC_RIDGE): a h, 0
  // where a pivot isn't positive (a damaged stream's; since format 185 L's products by the pivots,
  // dv, not over their inverses: 10 fewer divisions, the solve about 15% quicker)
  static double nwc_solve(const double* R, const double* c, const double* h) {
    const double d = (R[0] + R[2] + R[5] + R[9]) / 4.0 * NWC_RIDGE + 1e-9;
    double L[10], iD[4], dv[4], z[4], a[4];
    for (int i = 0, ri = 0; i < 4; ri += ++i) {
      for (int k = 0, rk = 0; k < i; rk += ++k) {
        double t = R[ri + k];
        for (int m = 0; m < k; m++) t -= L[ri + m] * L[rk + m] * dv[m];
        L[ri + k] = t * iD[k];
      }
      double t = R[ri + i] + d;
      for (int m = 0; m < i; m++) t -= L[ri + m] * L[ri + m] * dv[m];
      if (!(t > 0.0)) return 0.0;
      dv[i] = t, iD[i] = 1.0 / t;
    }
    for (int i = 0, ri = 0; i < 4; ri += ++i) {
      double t = c[i];
      for (int m = 0; m < i; m++) t -= L[ri + m] * z[m];
      z[i] = t;
    }
    for (int i = 3; i >= 0; i--) {
      double t = z[i] * iD[i];
      for (int m = i + 1; m < 4; m++) t -= L[m * (m + 1) / 2 + i] * a[m];
      a[i] = t;
    }
    return a[0] * h[0] + a[1] * h[1] + a[2] * h[2] + a[3] * h[3];
  }
#ifdef DTSD_AVX2
  // (the AVX2 build's: two at once, as nwb_solve2(), the values into *y and *y2)
  static INLINE void nwc_solve2(const double* R, const double* c, const double* R2, const double* c2, const double* h, double* y, double* y2) {
    const __m128d s = _mm_add_pd(_mm_add_pd(_mm_add_pd(nw_ld2(R, R2, 0), nw_ld2(R, R2, 2)), nw_ld2(R, R2, 5)), nw_ld2(R, R2, 9));
    const __m128d d = _mm_add_pd(_mm_mul_pd(_mm_div_pd(s, _mm_set1_pd(4.0)), _mm_set1_pd(NWC_RIDGE)), _mm_set1_pd(1e-9));
    __m128d L[10], iD[4], a[4];
    const __m128d ok = nw_ldl2<4>(R, R2, d, L, iD);
    nw_back2<4>(c, c2, L, iD, a);
    __m128d v = _mm_add_pd(_mm_mul_pd(a[0], _mm_set1_pd(h[0])), _mm_mul_pd(a[1], _mm_set1_pd(h[1])));
    v = _mm_add_pd(_mm_add_pd(v, _mm_mul_pd(a[2], _mm_set1_pd(h[2]))), _mm_mul_pd(a[3], _mm_set1_pd(h[3])));
    v = _mm_and_pd(v, ok);
    _mm_storel_pd(y, v), _mm_storeh_pd(y2, v);
  }
#endif
  alignas(64) S32 nw_y[NCH][NSUB][NW_NY];
  U8 nw_yp[NCH][NSUB];
  // (since format 232 the ring's last NW_YD values as doubles, twice over: the one at p (mod NW_YD)
  // at p and p + NW_YD, and 0 at the NW_YZ to come, push_y() zeroing as it goes; code_q()'s
  // regressors about the sample's time read whole from it, past the subsubframe's last 0: the same
  // values, without the ring's wrap, the test or the conversion)
  static constexpr int NW_YD = 32, NW_YZ = 5;
  alignas(64) double nw_yd[NCH][NSUB][2 * NW_YD];
  // channel c's subband b's value at the time of its subsubframe's jj-th in nw_yd (its ring's last 8
  // that subsubframe's), from NW_YD / 2 before it to NW_YD / 2 - 1 after it at the offsets
  const double* nw_ydt(int c, int b, int jj) const {
    return nw_yd[c][b] + ((nw_yp[c][b] + jj + 2 * NW_YD - 8 - NW_YD / 2) & (NW_YD - 1)) + NW_YD / 2;
  }
  static_assert((NW_YD & (NW_YD - 1)) == 0 && 256 % NW_YD == 0 && NW_NO <= NW_YD - NW_YZ && NW_NO <= NW_YD,
                "nw_yd a power of 2 (nw_yp's wrap a whole number of them), the own lags in it");
  static_assert(NW_YZ >= NW_NAD && NW_YZ >= 1 + NW_NC1 / 2 && NW_YZ >= NW_NBO + NW_NB - 1 && 8 + NW_NAD <= NW_YD - NW_YZ &&
                    9 + NW_NC1 / 2 <= NW_YD - NW_YZ && 8 - NW_NBO <= NW_YD - NW_YZ && -NW_NBO <= NW_YD / 2 && 1 + NW_NC1 / 2 < NW_YD / 2,
                "nw_yd's 0 past the subsubframe's last, its values before, as far as code_q() reads them");
  // (since format 232) code_q()'s channel c's values of the subbands above and below b about the
  // sample j's time, the one at it at [0] (*va, *vb), from jra and jrb before it to after it at
  // least: nw_yd's, xa's and xb's of the core channel's in the extension pass, 0's where it has none
  INLINE void nw_ngv(const CoreRec& r, const CoreSub& s, int c, int b, int j, int jra, int jrb, double* xa, double* xb,
                     const double** va, const double** vb) const {
    static const double ngz[2 * NW_NAD + 1] = {};
    *va = *vb = ngz + NW_NAD;
    if (nw_xc(r, c) && nw_fok[c]) {
      if (b + 1 < NSUB) nw_cvr(c, b + 1, j, jra, xa + NW_NAD), *va = xa + NW_NAD;
      nw_cvr(c, b - 1, j, jrb, xb + NW_NAD), *vb = xb + NW_NAD;
    } else if (c >= r.ch0() && !bound[c]) {
      const int nv = r.nvqsub[c];
      if (b + 1 < nv && s.abits[c][b + 1]) *va = nw_ydt(c, b + 1, j & 7);
      if (b - 1 < nv && s.abits[c][b - 1]) *vb = nw_ydt(c, b - 1, j & 7);
    }
  }
  // the long fit's: v's from its k0-th of nw_nad()'s turns on, at o; past them
  static_assert(NW_NH == 12 && nw_hn(0) == 5 && nw_hn(1) == 5 && nw_hn(2) == 1 && nw_hn(3) == 1 && NW_XS0 >= NW_HS0,
                "code_q()'s short fit's channels' values as written out, the long fit's (nx3) where they are (nwgn)");
  static INLINE double* nw_ngl(double* o, const double* v, int k0) {
    for (int k = k0; k <= 2 * NW_NAD; k++) *o++ = v[nw_nad(k)];
    return o;
  }
  // (since format 224 the extension pass's channels (XCH's, XXCH's: model.inc's xpass 1) take the
  // core's of the same time as their earlier channels: a decoder mixes an extension channel into the
  // core's (6.1's back centre into the surrounds, at 1/sqrt(2)) and takes it out again. The core's
  // pass is the frame's first, so their rings hold their values of the frame (nw_cv()): nw_nt the
  // frame's subband samples, nw_fok whether a core channel's rings took each of them (the WAV bound
  // it in none of its subframes); hist's scale factors as the core's first subframe found them,
  // nw_hs0, and the subframe nw_sf, for their last ones as each of the core's subframes had them
  // (nw_xscale()))
  int nw_nt, nw_sf;
  U8 nw_fok[NCH];
  S32 nw_hs0[NCH][NSUB];
  // whether channel c is one of the core's that the extension pass's channels take as earlier ones
  bool nw_xc(const CoreRec& r, int c) const { return r.xpass == 1 && c >= 0 && c < r.ch0(); }
  // the core's channel c's value of subband b at the extension pass's subframe's sample j (0 out of
  // the frame, or past its ring)
  double nw_cv(int c, int b, int j) const {
    const int t = fb0 + j;
    if (t < 0 || t >= nw_nt || nw_nt - t > NW_NY) return 0.0;
    return (double)nw_y[c][b][(nw_yp[c][b] - nw_nt + t) & (NW_NY - 1)];
  }
  // (since format 232) nw_cv()'s of the samples j - jr to j + jr at o[-jr] to o[jr]
  INLINE void nw_cvr(int c, int b, int j, int jr, double* o) const {
    const int t0 = fb0 + j, lo = nw_nt > NW_NY ? nw_nt - NW_NY : 0, p = nw_yp[c][b] - nw_nt;
    const S32* const y = nw_y[c][b];
    for (int d = -jr; d <= jr; d++) {
      const int t = t0 + d;
      o[d] = t >= lo && t < nw_nt ? (double)y[(p + t) & (NW_NY - 1)] : 0.0;
    }
  }
  // the core's channel c's first scale factor of subband k, 1 + it where it has ABITS there (else 0),
  // this subframe (s) and the last, as nw_e0 and hist.scale have them in the core's pass
  S32 nw_xe0(const CoreRec& r, const CoreSub& s, int c, int k) const {
    return k < r.nvqsub[c] && s.abits[c][k] ? s.scale[c][k][0] + 1 : 0;
  }
  S32 nw_xscale(const CoreRec& r, int c, int k) const {
    if (!nw_sf) return nw_hs0[c][k];
    const CoreSub& p = r.sub[nw_sf - 1];
    return k < r.nsubs[c] && (k >= r.nvqsub[c] || p.abits[c][k]) ? p.scale[c][k][0] + 1 : 0;
  }
  struct NwLc {  // (nw_lpc()'s, while ok)
    S64 al[4];
    int g, g4, ac;
    bool ok;
  } nw_lc[NCH][NSUB];
  double nw_sm[NCH][NSUB], nw_am[NCH][NSUB];
  U8 nw_sn[NCH][NSUB], nw_an[NCH][NSUB];
  double nw_ba[NCH][NSUB], nw_bb[NCH][NSUB];
  // (since format 172 the spread nw_bb a blend of two, (1 - w) nw_bs + w nw_bf, nw_bs a 64th a
  // sample as nw_bb was, nw_bf an NW_BF-th; the channel's w, nw_bw, from 0 in 0..1, learned by
  // the logistic's log-loss of the fit's residuals: by NW_BE of its gradient a sample, where the
  // spread is NW_BM or more; the blend the logistic's scale and the fits' weights', the slow one
  // what the fit's use and smn's contexts go by)
  double nw_bs[NCH][NSUB], nw_bf[NCH][NSUB], nw_bw[NCH];
  // (NW_BF 8 and NW_BE 0.005 before format 185, NW_BE 0.008 and NW_BM 0.5 before format 230, NW_BF
  // 6 before format 234, NW_BM 0.385 before format 238, 0.35 before format 242)
  static constexpr double NW_BF = 6.6, NW_BE = 0.0176, NW_BM = 0.32;
  // (since format 173 the logistic's scale of the spread the channel's, nw_lsc, from NW_LS, by the
  // same log-loss: each sample its log a step NW_LCE of the gradient, (1 - x tanh(x / 2)), kept
  // within NW_LCL..NW_LCH: FFmpeg's encodes the channels' scales move away from 0.75 to their
  // cost, `e16.dts` 356 bytes bigger within 0.5..1.2)
  double nw_lsc[NCH];
  // (0.002, 0.7 and 0.9 before format 185; NW_LCL 0.65 before format 226; since format 226 NW_LS over NW_LCH,
  // nw_lsc NW_LCH after its first step; NW_LCH 1 before format 238, 1.3 before format 241)
  static constexpr double NW_LCE = 0.004, NW_LCL = 0.55, NW_LCH = 1.69;
  // (since format 225 times the channel's own two by the sample's place in its 8, each from 1,
  // learned as nw_lsc is, within NW_LJL..NW_LJH: nw_lj by the subband's group (subband 0, 1-3,
  // 4-15, the rest: nw_ljg()) at NW_LJE, nw_ls by the subband at NW_LSE; nw_lsj() their product)
  // Since format 233 times a third, nw_la by the ABITS a (15 the rest), learned so at NW_LAE: the
  // low ABITS' values the nearer their centres than the spread says, the scale at ABITS 1-2 some
  // 0.85 of the rest's)
  alignas(64) double nw_lj[NCH][4][8], nw_ls[NCH][NSUB][8], nw_la[NCH][16];
  // (NW_LJL 0.5 before format 226, 0.65 before format 240; NW_LJE 0.0005 before format 238)
  static constexpr double NW_LJE = 0.00065, NW_LSE = 0.001, NW_LJL = 0.845, NW_LJH = 2.0;
  static constexpr double NW_LAE = 0.0005;
  static int nw_ljg(int b) { return b == 0 ? 0 : b < 4 ? 1 : b < 16 ? 2 : 3; }
  double nw_lsj(int ch, int b, int j, int a) const {
    return nw_lj[ch][nw_ljg(b)][j & 7] * nw_ls[ch][b][j & 7] * nw_la[ch][a < 15 ? a : 15];
  }
  // (since format 225 the z path's logistic scale, zsc, times the channel's nw_zc and its nw_za by
  // the subband below's surprise at the sample's place this subsubframe: nw_zx, the |residual| over
  // the scale it was coded at, either path's (its subsubframe nw_zxi), in nw_zbk()'s 8 buckets, 8
  // none; each from 1, learned as nw_lsc is, at NW_ZE, within NW_LJL..NW_LJH and NW_ZAL..NW_ZAH)
  alignas(64) double nw_zc[NCH], nw_za[NCH][9], nw_zx[NCH][NSUB][8];
  alignas(64) S64 nw_zxi[NCH][NSUB][8];
  // (NW_ZAL 0.3 before format 226, 0.39 before format 240; NW_ZE 0.002 before format 240)
  static constexpr double NW_ZE = 0.00118, NW_ZAL = 0.507, NW_ZAH = 3.0;
  static int nw_zbk(double x) { return x < 0.35 ? 0 : x < 0.7 ? 1 : x < 1.05 ? 2 : x < 1.4 ? 3 : x < 2.0 ? 4 : x < 2.8 ? 5 : x < 4.0 ? 6 : 7; }
  // (since format 233 nw_za's bucket the root mean square of the subband below's surprises at the
  // sample's place and either side of it, those coded this subsubframe, 8 none (nw_zbs()): the one
  // at the place alone the noisier)
  INLINE int nw_zbs(int ch, int b, int jj, S64 id) const {
    const double* const x = nw_zx[ch][b - 1];
    const S64* const xi = nw_zxi[ch][b - 1];
    double t = 0.0;
    int n = 0;
    if (jj > 0 && xi[jj - 1] == id) t += x[jj - 1] * x[jj - 1], n++;
    if (jj < 7 && xi[jj + 1] == id) t += x[jj + 1] * x[jj + 1], n++;
    if (xi[jj] == id) t += x[jj] * x[jj], n++;
    return n ? nw_zbk(sqrt(t / n)) : 8;
  }
  // (since format 233 the z path's centre, the fit's value nwd0 shrunk by its gain g (nwg), as nwd0 (g
  // (1 + k1) + (1 - g) k2): k1 and k2 the channel's by the ABITS' class (nw_akc(): 0-2, 3-6, 7-10, the
  // rest), from NW_KC0 and 0, each value they code a step NW_KCE of the log-loss's gradient, tanh(e /
  // 2) times its regressor (g nwd0 and (1 - g) nwd0 over the scale, e the residual over it) over 1
  // plus their squares, within -1..1: the values the z path codes lie nearer 0 than g nwd0, k1 some
  // -0.4 in hindsight in every class; NW_KC0 -0.4 before format 234, -0.52 before format 238)
  double nw_ck[NCH][4][2];
  static constexpr double NW_KCE = 0.04, NW_KC0 = -0.676;
  static int nw_akc(int a) { return a <= 2 ? 0 : a <= 6 ? 1 : a <= 10 ? 2 : 3; }
  // (since format 225, where both the fit and the z path can code a sample, the fit warm and a cell's
  // rule held: how each one's logistic has priced the subband's values, -log2 of its mass at the
  // value, at least 2^-40 (nw_lmass()), the one not taken's at the scale it would have had; the fit's
  // price less the z path's, its sum decayed by NW_KD a value (nw_dk): the fit taken where that is
  // under 0, its spread under NW_TH of the values' or not)
  double nw_dk[NCH][NSUB];
  static constexpr double NW_KD = 0.0015;  // (1/512 before format 226)
  // (since format 226 where the z path codes such a value, its logistic mixed with the fit's, the
  // fit's weight 1 / (1 + 2^dq), dq the price difference decayed by NW_QD a value (nw_dq), where
  // NW_QL or more, NW_QH at most: code_index_nw()'s tails; the prices on every value the z path
  // codes, the switch's every 4th still)
  double nw_dq[NCH][NSUB];
  static constexpr double NW_QD = 0.5, NW_QL = 0.1, NW_QH = 0.7;
  // (since format 234 dq plus a bias, nw_qb, the channel's by the ABITS' class (nw_akc()) and the
  // subband below's surprise's bucket (nw_zbs()'s, 0-8), from 0: each value the z path codes there
  // a step NW_QBE of the gradient in it of the mixture's price, as the weight's before its limits w
  // weighs the two logistics' masses at the value, pf and pz: (pf - pz) w (1 - w) / (w pf + (1 - w)
  // pz), within -8..8)
  double nw_qb[NCH][36];
  static constexpr double NW_QBE = 0.01;
  // (since format 255 the fit's value, shrunk by g, moved toward 0 or away from it by a share of
  // se, its spread at the logistic's scale (nw_lsc nw_lsj nw_bb), from the channel's table nw_cs,
  // from 0: by up, where the subband's last part's RMS fell less this part's scale factor in its
  // steps, and log2 |value| / se, bilinear between knots at up -3, -1.4, -0.45, 0, 0.45, 1.4, 3
  // (NW_CSU, up within -3..3; a row of its own where no part came before) and at |value| / se 1/4,
  // 1/2, 1, 2, 4, 8, 16 (within them; its knot by its exponent, its weight the log2 of its mantissa
  // by a quadratic, within 0.0077), by the side of the subband's transient (none, before, after)
  // and the PMODE; each value the fit codes a step NW_CSE of the log-loss's gradient, tanh(e / 2)
  // se / s, e the residual over the scale s it was coded at, shared by the entries' weights, each
  // within -1..1; the spreads (nw_bs, nw_bf) the residuals of the value unmoved, as before. The
  // louder this part than the last, the more away; the quieter, the more toward 0, 0.3-0.6 se where
  // the value is 2-8 se (`dtswavsample16.wav`'s). On the 12 test pieces without their WAVs 1852
  // bytes smaller, every one smaller (`padded.dtsc` 440, `ma71b.dtsc` 360, `dtswavsample16.wav`
  // 63), `dts_es.dtsc` compressed without its WAV in 1.0% more instructions. On the corpus's 31
  // runs without their WAVs 5180 smaller, but the whole `dtswavsample16.wav` 4836 bigger: there the
  // shift makes the logistic's own price 31 KB lower, but smn's lead over it falls 26 KB
  // (README.md's note). By classes, up's 1-7 under -2, -0.75, -0.15, 0.15, 0.75, 2, more and
  // |value| / se's 0-6 under 1/4, 1/2, 1, 2, 4, 8, more: one table for every channel, 1037 smaller
  // (`dtswavsample16.wav` 427 bigger); by the side and PMODE too, 1410 (291 bigger); the channel's,
  // 1547 (5 bigger); the spreads of the value unmoved, 1613. Interpolated in log2 |value| / se
  // alone, 1725, at NW_CSE 0.0025 1762; bilinear at NW_CSE 0.002 and 0.003, 1781 and 1834; the
  // weight linear in |value| / se between the knots, 1824)
  double nw_cs[NCH][8 * 7 * 6];
  static constexpr double NW_CSE = 0.0025;
  static double nw_lmass(double c, double sc, double x) {
    const double is = 1.0 / sc, a = (x - 0.5 - c) * is, z = (x + 0.5 - c) * is;
    const double p = a >= 0.0 ? nw_tail(a) - nw_tail(z) : z <= 0.0 ? nw_tail(-z) - nw_tail(-a) : 1.0 - nw_tail(-a) - nw_tail(z);
    return p > 9.094947017729282e-13 ? p : 9.094947017729282e-13;
  }
  // (since format 187 nw_lsc times the root of the spread's square plus nw_hl times the cascade's
  // four choices' variance about their weighed value (by their weights) and, in the subbands under
  // NW_BL, nw_hd times the two fits' (by theirs), in steps: each weight the channel's, from 0, by
  // NW_HE of the log-loss's gradient a sample as nw_bw is, d s / d l being v / (2 s), within 0..NW_HL)
  double nw_hl[NCH], nw_hd[NCH];
  // (NW_HE 0.004 before format 188, 0.008 before format 238, 0.0104 before format 240; NW_HL 4
  // before format 226)
  static constexpr double NW_HE = 0.01352, NW_HL = 2.4;
  // (since format 188, where the stream's scale factors keep to their rule, the square plus nw_hz
  // times the spread's square times z^2 - 1, z the same channel's subband below's surprise at the
  // sample, its 8 coded before: its residual's distance over its spread (nw_z, 1 where not coded
  // by the fit); the sum a quarter of the spread's square at least; nw_hz learned as nw_hl is)
  alignas(64) double nw_hz[NCH], nw_z[NCH][NSUB][8];
  // (since format 189 nw_hz's rate, NW_HE's before; 0.001 before format 234, 0.000769 before
  // format 240)
  static constexpr double NW_HZ = 0.000455;
  // (since format 189 the square plus nw_hc times the spread's square times z^2 - 1 too, z the
  // channel before's surprise in the subband at the sample, its 8 coded before, where the fit coded
  // them: nw_z's; nw_hc learned as nw_hz is; since format 190 plus nw_h3 times the same of the
  // channel two before's, nw_h3 learned so too)
  double nw_hc[NCH], nw_h3[NCH];
  // (since format 233 plus nw_hy times the spread's square times the mean of z^2 - 1 of the subband
  // below's samples either side of the sample's place in its 8 (nw_zb1()), where nw_hz's is; nw_hy
  // learned as nw_hz is)
  double nw_hy[NCH];
  // (since format 239 plus nw_hw times the spread's square times m over pi^2 / 3, less 1, too, m
  // the mean square of the channel's surprises (nw_zx's) at the sample's place this subsubframe in
  // the subbands under the one below, each weighed NW_WD times the one above it's (nw_wm(), -1
  // none), and nw_hw2 times the same of the mean of those at the places either side (nw_wsnap()),
  // where the stream's rule held, learned as nw_hz is at NW_HWR and NW_HWR2; and the z path's scale
  // times the root of 1 plus nw_zw and nw_zw2 times the same two, the root at least 1/2, each from
  // 0 a step NW_ZWR or NW_ZWR2 of its gradient as nw_za's, within 0..2: the subbands' surprises go
  // together, a loud moment's in every one. The four by the channel and the ABITS' class
  // (nw_akc()). nw_wa the sums by the channel and place this subsubframe (id): s1 and n1 through
  // the last subband coded there (b1), s0 and n0 through the one before it, each weighed by the
  // distance from its last, the mean the same at every subband above (nw_wput()); nw_wv the means
  // at every place as the subband's first sample in the subsubframe finds them, at the place and of
  // the places either side (nw_wsnap(), -1 none), the subband's own not in them yet: those its
  // samples go by, as they would at each sample)
  struct NwW {
    S64 id;
    double s1, n1, s0, n0;
    int b1;
  };
  NwW nw_wa[NCH][8];
  double nw_wv[NCH][2][8];
  S64 nw_wvk[NCH];  // (the subband's and subsubframe's, nw_wv's: zxid * 32 + b; 0 none)
  double nw_hw[NCH][4], nw_hw2[NCH][4], nw_zw[NCH][4], nw_zw2[NCH][4];
  static constexpr double NW_WD = 0.88, NW_HWR = 0.005, NW_HWR2 = 0.0025, NW_ZWR = 0.015, NW_ZWR2 = 0.01;
  // (NW_WD 0.8 before format 240)
  INLINE static double nw_wm(const NwW& w, int b, S64 id) {
    if (w.id != id) return -1.0;
    const bool o = w.b1 < b - 1;
    const double n = o ? w.n1 : w.n0;
    return n > 0.0 ? (o ? w.s1 : w.s0) / n : -1.0;
  }
  void nw_wsnap(int ch, int b, S64 id) {
    double* const m = nw_wv[ch][0];
    double* const m2 = nw_wv[ch][1];
    for (int p = 0; p < 8; p++) m[p] = nw_wm(nw_wa[ch][p], b, id);
    for (int p = 0; p < 8; p++) {
      const double l = p > 0 ? m[p - 1] : -1.0, r = p < 7 ? m[p + 1] : -1.0;
      m2[p] = l >= 0.0 ? (r >= 0.0 ? 0.5 * (l + r) : l) : r;
    }
  }
  INLINE void nw_wput(int ch, int b, int jj, S64 id, double x) {
    NwW& w = nw_wa[ch][jj];
    if (w.id != id) w.id = id, w.s1 = w.n1 = 0.0, w.b1 = b;
    double f = 1.0;
    for (int k = w.b1; k < b; k++) f *= NW_WD;
    w.s0 = w.s1, w.n0 = w.n1;
    w.s1 = w.s1 * f + x * x, w.n1 = w.n1 * f + 1.0, w.b1 = b;
  }
  INLINE double nw_zb1(int ch, int b, int jj) const {
    const double* const z = nw_z[ch][b - 1];
    return jj == 0 ? z[1] * z[1] : jj == 7 ? z[6] * z[6] : 0.5 * (z[jj - 1] * z[jj - 1] + z[jj + 1] * z[jj + 1]);
  }
  // (since format 173 a channel the WAV doesn't bind, its HF VQ indexes, after sdn's flag of
  // whether the subband's last one, by a mixture over the code book's HV_N entries, that one left
  // out, code_hfvq_nw(): how often each has been the index in the stream and in the subband (hv_t0,
  // hv_tb: counts as trees, node 1 the root and HV_N + k entry k's leaf, each leaf 1 + HV_INC times
  // its count), and where the 2 nearest earlier channels have a vector at the subband in the
  // subframe, the entries near each one's, by exp(beta (cos - 1)) normalized, beta HV_B0 and HV_B1
  // (hv_row(): their sums from entry 0 up, a row of them for each vector, made as first asked for;
  // the zero vector, entry 0, near itself alone, the others as far from it as can be); the
  // mixture's weights by which of the two there are (hv_w: the counts', then the two channels' at
  // HV_B0, then at HV_B1), each a step HV_ETA toward its share of the index's probability, at least
  // HV_WMIN; since format 190 the entries near the subband's last one too, it left out, near the
  // subband below's in the channel's subframe where it has one, and near the subband above's last
  // one, each at HV_B0 and HV_B1, the weights by which of the five there are; since format 191 each
  // guess twice, the second by the entries a subframe decodes, its first nsmp, where those are fewer
  // than the 32 (hv_row()'s ni: an entry whose first nsmp are an earlier entry's as far as can
  // be, the encoders' search taking the first of them), two more counts, how often each entry has
  // been the index in the channel's subband (hv_tc) and lately so (hv_tf, its tree halved at
  // 2^HV_CF), the other trees halved at 2^HV_CS (2^28 before), and the weights the channel's, by
  // which of the five guesses there are, each a step HV_ETA (1/32 before) toward its share; since
  // format 239 one count more, how often each has been the index in the stream where the subband's
  // scale factor is 0 and where it isn't, by which it is (hv_tq, the mixture's HV_KZ-th, its
  // weight from 0.35 as the stream's): a silent subband's index the encoder's one entry there)
  static constexpr int HV_N = 1024, HV_BITS = 10, HV_KG = 22, HV_KZ = HV_KG + 2, HV_K = HV_KZ + 1, HV_CS = 16, HV_CF = 12;
  static constexpr U32 HV_INC = 8;
  // (HV_B1 12 before format 241)
  static constexpr double HV_B0 = 5.0, HV_B1 = 9.23, HV_ETA = 1.0 / 11.0, HV_WMIN = 1e-3;
  struct HvRow {
    double c[2][HV_N + 1];
  };
  HvRow* hv_r[4][HV_N];  // (by the entries they go by, ni: the first 8 (ni + 1))
  U32 hv_t0[2 * HV_N], hv_tb[NSUB][2 * HV_N], hv_tc[NCH][NSUB][2 * HV_N], hv_tf[NCH][NSUB][2 * HV_N];
  U32 hv_tq[2][2 * HV_N];
  U8 hv_tz[NCH][NSUB];  // (whether hv_tc's and hv_tf's trees there are made: as first used)
  U8 hv_bz[NSUB], hv_wz[NCH];  // (and hv_tb's, hv_w's: as first used too, as they started)
  // (since format 252 each of the ten bits at 3/8 the mixture's probability and 5/8 two APMs' mean of it, their rows
  // by the bit's place, the core's 0-9 and X96's 10-19 (x96_hfvq_nw()), the first's by whether the subband's scale
  // factor is 0 too, the second's by whether the index's bits before it have each gone the way the mixture favoured:
  // width HV_AQ, rate HV_AR, hv_bit(). The 12 test pieces without their WAVs 500 bytes smaller (95 more with the APMs'
  // steps rounded, cm_apm.inc), FATE's X96 samples 22 each; by one APM by the place, at width 33 and rate 6, 392 and
  // 17; the APMs' mean, by the place and scale factor and by the place and path, 555 smaller in an offline model of
  // x728's dump of the bits, against 361 by one by the place, 404 by the place and the guesses' mask with one by the
  // place, 545 with a third by the place, 525 and 544 at halves and 3/4)
  static constexpr int HV_AQ = 65, HV_AR = 8;
  cm_apme hv_ae[2][4 * HV_BITS * cm_apm_q(HV_AQ)];
  cm_apm hv_ap[2];
  // (a bit's coded probability of a 0 from the mixture's, p, in row k: z whether the scale factor is 0, f whether the
  // bits before have been the mixture's favoured, after it this one too)
  int hv_bit(U32 p, int k, int z, int& f, int bit) {
    const int pm = (int)(p >> (CO_PBITS - CM_PBITS));
    const int st = cm_stretch(pm < 1 ? 1 : pm > CM_PONE - 1 ? CM_PONE - 1 : pm);
    const U32 pa = (U32)(hv_ap[0].pps(st, (u32)(2 * k + z)) + hv_ap[1].pps(st, (u32)(2 * k + f)));
    U32 q = (3 * p + 5 * (pa << (CO_PBITS - CM_PBITS - 1)) + 4) >> 3;
    q = q < 1 ? 1 : q > CO_ONE - 1 ? CO_ONE - 1 : q;
    const int b = c->code_bit(q, bit);
    hv_ap[0].upd(b, cm_apm_limit(HV_AR)), hv_ap[1].upd(b, cm_apm_limit(HV_AR));
    f &= (p >= CO_ONE / 2) == (b == 0);
    return b;
  }
  double hv_w[NCH][32][HV_K];
  static void hv_tree0(U32* t) {  // (every leaf 1)
    for (int i = HV_N; i < 2 * HV_N; i++) t[i] = 1;
    for (int i = HV_N - 1; i >= 1; i--) t[i] = t[2 * i] + t[2 * i + 1];
  }
  void hv_reset() {  // (on the coroutine's zeroed pages: hv_tz, hv_bz and hv_wz 0)
    hv_tree0(hv_t0), hv_tree0(hv_tq[0]), hv_tree0(hv_tq[1]);
  }
  void hv_tmake(int ch, int b) {
    if (!hv_bz[b]) hv_tree0(hv_tb[b]), hv_bz[b] = 1;  // (hv_t0 as it started)
    if (!hv_wz[ch]) {
      for (int m = 0; m < 32; m++) {
        const double g1 = m & 1 ? 0.075 : 0.0, g2 = m & 2 ? 0.075 : 0.0, g3 = m & 4 ? 0.075 : 0.0, g4 = m & 8 ? 0.075 : 0.0;
        const double g5 = m & 16 ? 0.075 : 0.0, t = 0.7 + 4.0 * (g1 + g2) + 4.0 * (g3 + g4 + g5) + 0.35;
        const double w[HV_K] = {0.35, 0.35, g1, g2, g1, g2, g3, g3, g4, g4, g5, g5, g1, g2, g1, g2, g3, g3, g4, g4, g5, g5, 0.35, 0.35, 0.35};
        for (int i = 0; i < HV_K; i++) hv_w[ch][m][i] = w[i] / t;
      }
      hv_wz[ch] = 1;
    }
    if (hv_tz[ch][b]) return;
    hv_tree0(hv_tc[ch][b]), hv_tree0(hv_tf[ch][b]), hv_tz[ch][b] = 1;
  }
  static void hv_add(U32* t, int v, int cap = HV_CS) {
    for (int n = HV_N + v; n >= 1; n >>= 1) t[n] += HV_INC;
    if (t[1] >= 1u << cap) {  // (halved, a leaf 1 at least)
      for (int i = HV_N; i < 2 * HV_N; i++) t[i] = (t[i] >> 1) | 1;
      for (int i = HV_N - 1; i >= 1; i--) t[i] = t[2 * i] + t[2 * i + 1];
    }
  }
  static U64 hv_w8(int k, int w) {  // (entry k's w-th 8 values as one word)
    U64 x;
    memcpy(&x, HF_VQ[k] + 8 * w, 8);
    return x;
  }
  struct HvDup {  // (whether an entry's first 8 (i + 1) values are an earlier entry's, i under 3)
    U8 d[HV_N];
    explicit HvDup(int i) {  // (each entry's first values looked up among the earlier entries', by a hash)
      U16 tab[2 * HV_N];
      for (int t = 0; t < 2 * HV_N; t++) tab[t] = 0xffff;
      for (int k = 0; k < HV_N; k++) {
        const U64 a0 = hv_w8(k, 0), a1 = i >= 1 ? hv_w8(k, 1) : 0, a2 = i >= 2 ? hv_w8(k, 2) : 0;
        const U64 h = a0 * 0x9E3779B97F4A7C15ull ^ a1 * 0xC2B2AE3D27D4EB4Full ^ a2 * 0x165667B19E3779F9ull;
        d[k] = 0;
        for (int t = (int)(h >> (64 - HV_BITS - 1));; t = (t + 1) & (2 * HV_N - 1)) {
          const int j = tab[t];
          if (j == 0xffff) {
            tab[t] = (U16)k;
            break;
          }
          if (hv_w8(j, 0) == a0 && (i < 1 || hv_w8(j, 1) == a1) && (i < 2 || hv_w8(j, 2) == a2)) {
            d[k] = 1;
            break;
          }
        }
      }
    }
  };
  static const U8* hv_dups(int i) {  // (each level's made as first asked for)
    if (i == 0) {
      static const HvDup t(0);
      return t.d;
    }
    if (i == 1) {
      static const HvDup t(1);
      return t.d;
    }
    static const HvDup t(2);
    return t.d;
  }
  struct HvNq {  // (each entry's square sum over its first 8 (i + 1) values)
    S32 q[HV_N];
    explicit HvNq(int i) {
      for (int k = 0; k < HV_N; k++) {
        S32 t = 0;
        for (int j = 0; j < 8 * (i + 1); j++) t += HF_VQ[k][j] * HF_VQ[k][j];
        q[k] = t;
      }
    }
  };
  static const S32* hv_nq(int i) {
    if (i == 0) {
      static const HvNq t(0);
      return t.q;
    }
    if (i == 1) {
      static const HvNq t(1);
      return t.q;
    }
    if (i == 2) {
      static const HvNq t(2);
      return t.q;
    }
    static const HvNq t(3);
    return t.q;
  }
  const HvRow* hv_row(int u, int ni = 3) {
    const int nn = 8 * (ni + 1);
    if (!hv_r[ni][u]) {
      HvRow* const g = (HvRow*)xmalloc(sizeof(HvRow));
      const S8* const a = HF_VQ[u];
      const U8* const dp = ni < 3 ? hv_dups(ni) : nullptr;
      S32 na = 0;
      for (int i = 0; i < nn; i++) na += a[i] * a[i];
      alignas(32) double e0[HV_N], e1[HV_N];
      double z0 = 0.0, z1 = 0.0;
#ifdef DTSD_AVX2
      if (na > 0) {  // (the dot products 8 entries at a time; the doubles' steps 4 at a time, as below)
        const S32* const nq = hv_nq(ni);
        alignas(32) S8 am[32];
        for (int i = 0; i < 32; i++) am[i] = i < nn ? a[i] : 0;
        const __m256i av = _mm256_load_si256((const __m256i*)am), aa = _mm256_abs_epi8(av), one = _mm256_set1_epi16(1);
        alignas(32) S32 dd[HV_N];
        for (int k = 0; k < HV_N; k += 8) {  // (|a| times q signed as a: |values| under 90, no pair saturates)
          __m256i t[8];
          for (int m = 0; m < 8; m++)
            t[m] = _mm256_madd_epi16(_mm256_maddubs_epi16(aa, _mm256_sign_epi8(_mm256_loadu_si256((const __m256i*)HF_VQ[k + m]), av)), one);
          const __m256i h0 = _mm256_hadd_epi32(_mm256_hadd_epi32(t[0], t[1]), _mm256_hadd_epi32(t[2], t[3]));
          const __m256i h1 = _mm256_hadd_epi32(_mm256_hadd_epi32(t[4], t[5]), _mm256_hadd_epi32(t[6], t[7]));
          _mm256_store_si256((__m256i*)(dd + k), _mm256_add_epi32(_mm256_permute2x128_si256(h0, h1, 0x20), _mm256_permute2x128_si256(h0, h1, 0x31)));
        }
        const __m256d nad = _mm256_set1_pd((double)na), zero = _mm256_setzero_pd(), ones = _mm256_set1_pd(1.0);
        const __m256d mone = _mm256_set1_pd(-1.0), b0 = _mm256_set1_pd(HV_B0), b1 = _mm256_set1_pd(HV_B1), s64 = _mm256_set1_pd(64.0);
        auto vexp = [&](__m256d x) {  // (hv_exp()'s, 4 at a time)
          const __m256d y = _mm256_mul_pd(x, s64);
          const __m128i i = _mm256_cvttpd_epi32(y);
          const __m256d t0 = _mm256_i32gather_pd(hv_ex.t, i, 8), t1 = _mm256_i32gather_pd(hv_ex.t + 1, i, 8);
          const __m256d r = _mm256_add_pd(t0, _mm256_mul_pd(_mm256_sub_pd(t1, t0), _mm256_sub_pd(y, _mm256_cvtepi32_pd(i))));
          return _mm256_blendv_pd(r, ones, _mm256_cmp_pd(x, zero, _CMP_NGT_UQ));
        };
        for (int k = 0; k < HV_N; k += 4) {
          const __m256d dv = _mm256_cvtepi32_pd(_mm_load_si128((const __m128i*)(dd + k)));
          const __m256d qv = _mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)(nq + k)));
          __m256d cs = _mm256_div_pd(dv, _mm256_sqrt_pd(_mm256_mul_pd(nad, qv)));
          cs = _mm256_blendv_pd(cs, zero, _mm256_cmp_pd(qv, zero, _CMP_EQ_OQ));
          if (dp) {
            S32 m4;
            memcpy(&m4, dp + k, 4);
            const __m256i dm = _mm256_cvtepu8_epi64(_mm_cvtsi32_si128(m4));
            cs = _mm256_blendv_pd(cs, mone, _mm256_castsi256_pd(_mm256_cmpgt_epi64(dm, _mm256_setzero_si256())));
          }
          const __m256d om = _mm256_sub_pd(ones, cs);
          _mm256_store_pd(e0 + k, vexp(_mm256_mul_pd(b0, om))), _mm256_store_pd(e1 + k, vexp(_mm256_mul_pd(b1, om)));
        }
        for (int k = 0; k < HV_N; k++) z0 += e0[k], z1 += e1[k];
        const __m256d iz0 = _mm256_set1_pd(z0), iz1 = _mm256_set1_pd(z1);
        for (int k = 0; k < HV_N; k += 4)
          _mm256_store_pd(e0 + k, _mm256_div_pd(_mm256_load_pd(e0 + k), iz0)), _mm256_store_pd(e1 + k, _mm256_div_pd(_mm256_load_pd(e1 + k), iz1));
        g->c[0][0] = g->c[1][0] = 0.0;
        for (int k = 0; k < HV_N; k++) g->c[0][k + 1] = g->c[0][k] + e0[k], g->c[1][k + 1] = g->c[1][k] + e1[k];
        hv_r[ni][u] = g;
        return g;
      }
#endif
      for (int k = 0; k < HV_N; k++) {
        const S8* const q = HF_VQ[k];
        S32 d = 0, nq = 0;
        for (int i = 0; i < nn; i++) d += a[i] * q[i], nq += q[i] * q[i];
        const double cs = dp && dp[k] ? -1.0 : na > 0 && nq > 0 ? (double)d / sqrt((double)na * (double)nq) : na > 0 ? 0.0 : nq > 0 ? -1.0 : 1.0;
        e0[k] = hv_exp(HV_B0 * (1.0 - cs)), e1[k] = hv_exp(HV_B1 * (1.0 - cs));
        z0 += e0[k], z1 += e1[k];
      }
      g->c[0][0] = g->c[1][0] = 0.0;
      for (int k = 0; k < HV_N; k++) g->c[0][k + 1] = g->c[0][k] + e0[k] / z0, g->c[1][k + 1] = g->c[1][k] + e1[k] / z1;
      hv_r[ni][u] = g;
    }
    return hv_r[ni][u];
  }
  // (since format 162 a part's indexes' energy so far, nw_pe; the stream's ratio of the parts'
  // energies to their scale factors' cells' centres, nw_gs over nw_gn, and the share of them in
  // their cells, nw_bi of nw_bn: nw_cell(); the fit's shrink, its sums, nw_hs and nw_hq, and its
  // switch, the mean distances of the index from the fit's value shrunk and not, nw_ha and nw_hb)
  double nw_pe[NCH][NSUB], nw_gs, nw_gn, nw_bi, nw_bn;
  // (since format 163 the learned cell: the stream's parts' energies against their cells' centres,
  // nw_lh in nw_le's bins (each part a 512th less), nw_ln of them; the 3% and 97% points' bins,
  // nw_l0 and nw_l1)
  double nw_lh[NW_HB], nw_ln;
  int nw_l0, nw_l1;
  // (since format 163 the peak rule's cells, by ABITS (NwPc); a part's peak so far, nw_pk, and its
  // place where it first reached the cell, nw_pf, -1 not yet)
  NwPc nw_pc[NW_PA];
  S64 nw_pk[NCH][NSUB];
  S8 nw_pf[NCH][NSUB];
  // (since format 164 the louder 8's rule (nw_cell8()): a part's 8-block's energy so far, nw_be,
  // its finished ones' largest, nw_bm, and the first that reached the cell's lower end, nw_bh (-1
  // none); the share of the stream's parts whose largest lay in its cell, nw_ci of nw_cn, and their
  // ratio to its centre, nw_cgs over nw_cgn; of the 8-blocks with k more after them in the part,
  // before any reached the cell, how often a later one did, nw_cr[k] of nw_ct[k], 1-3)
  double nw_be[NCH][NSUB], nw_bm[NCH][NSUB];
  S8 nw_bh[NCH][NSUB];
  double nw_ci, nw_cn, nw_cgs, nw_cgn, nw_cr[4], nw_ct[4];
  // (since format 187 whether the stream's scale factors keep to the RMS rule, by format 162's gate,
  // or to the louder 8's, by format 164's: where so the fits' values, and the fit's value shrunk and
  // not, are weighed, not chosen)
  bool nw_rule() const { return nw_bn < 16.0 || nw_bi >= 0.8 * nw_bn || (nw_cn >= 16.0 && nw_ci >= 0.8 * nw_cn); }
  static constexpr int NW_SSP = 8;
  // (since format 165 a channel the WAV doesn't bind codes each subband's first scale factor with
  // its ABITS (model.inc): it, 1 + it, 0 none, this subframe, nw_e0; how often its ABITS have been 0
  // and not, by whether the last one was (none, 0, more), nwz_n (nw_zflag()); the subframe's ABITS
  // above and below the ABITS seen at their energy, nwd_n; and the misses of the first guess as before
  // and of the one seen at the energy, each by its distance and the last 256 or so weighing most,
  // nwg_p (nw_gpen()))
  S16 nw_e0[NCH][NSUB];
  // (since format 183) where the subband's last part, the last subframe's last, fell in its cell, in
  // scale factors from that subframe's first, by the part's RMS, its louder 8-block's and its peak
  // index against the top (code_q()); nw_us 1 + that first (0 none); nw_sp the running mean of that
  // first plus the place by the RMS, each part an 8th of the way, nw_spn whether there is one
  double nw_u[NCH][NSUB][3], nw_sp[NCH][NSUB];
  S16 nw_us[NCH][NSUB];
  U8 nw_spn[NCH][NSUB];
  U16 nwz_n[3][2];
  int nwd_n[2];
  int nwg_p[2];
  // (since format 174) an unbound channel's ABITS counted by its last one (1 + it, 0 none), de and
  // lbd (how its energy and the subband below's ABITS moved, model.inc), each count from NWA_A,
  // halved where they reach NWA_L: its first two candidates' outside predictions (model.inc)
  U16 nwa_n[28][10][10][27];
  U32 nwa_t[28][10][10];
  static constexpr double NWA_A = 0.39;  // (0.1 before format 226, 0.3 before format 238)
  static constexpr U32 NWA_L = 512;
  // (since format 177) an unbound channel's ABITS by its first scale factor e (1 + it, coded before
  // them) less its subband's offset and the channel's level this subframe, y = e - off[b] - L: the
  // encoders allocate by such a table, the level the subframe's budget's (`dtswavsample16.wav`'s:
  // in a subframe's channel, at ABITS 10 and up, e - 5.55 ABITS less the subband's offset spreads
  // by 1.61 scale factors, as it would were each ABITS exactly 5.55 of them, the rest uniform:
  // 1.60). The ABITS counted at y (cnt, tot: two maps, of the subbands under AM_GB and of the rest,
  // since format 178 each three, by how many subbands of its own the level has had, none, one or
  // more; y between its two nearest whole ones, linearly; each from AM_A, a y's halved where they
  // pass AM_L), mixed with format 174's counts by a weight for how much of the level the subframe
  // has given (wk: none of its own yet, one subband, more), each weight the two's posterior after
  // the ABITS, AM_S of it shared back: the outside predictions of the first two decisions and the
  // rest's (abits_val_n()). The level, the mean of e - off - the ABITS' centre over the channel's
  // subbands at ABITS 2 and up so far this subframe (Ls, Ln), before any the last subframe's (Lp,
  // set whether there is one). Since format 178 the level is the mean of three by their precisions
  // (level()): the last subframe's, the channel before's this subframe less the learned difference
  // between the two channels' levels (D, each subframe an AM_DR-th of it; Dn whether there is one),
  // and each subband's of its own; their variances learned, each subframe an AM_VR-th: of its own
  // level from the last one's (vl), from the channel before's less D (vc, against pcv, the one it
  // had, pco whether it had one), and of a subband's from the mean of the subframe's (ve, by Lq,
  // their squares' sum); tp the subframe Lp is the level of.
  // Since format 241 two such models (AmModel, am_m), whose ABITS' centres are fixed (cen; learned
  // before: the mean y at each ABITS, an AM_C-th, 432, at a time, from 5 ABITS + 10), AM_TA and
  // AM_TB of the way from about the corpus's streams' least-squares centres (C0, 5 a step from
  // ABITS 10 up) to `dtswavsample16.wav`'s (C1), mixed by the first's share (am_al, its posterior
  // after each ABITS, AM_MS of it shared back). The subbands' offsets learned as the channel's
  // subframe ends (before, as each ABITS came), from e - the centre - the whole subframe's level,
  // at first a running mean, then each update an AM_O-th; y less a learned sum of residuals e - off
  // - L - the centre this subframe (u.g: of the channel's subbands 1-4 below, then the channels 1-3
  // before's at b), the weights (fw) by normalized least mean squares, each step AM_MU of it. The
  // second model's rates are its own: AM_O2, AM_MU2, AM_VR2, AM_DR2 and AM_L2 for AM_O, AM_MU,
  // AM_VR, AM_DR and AM_L.
  static constexpr int AM_YO = 64, AM_YN = 256, AM_GB = 8;
  // (AM_S 0.1 before format 226, 0.06 before format 241; AM_O 24 before format 238, 18.5 before
  // format 241; AM_VR 64 before format 230, 29 before format 241, 22.3 before format 242; AM_A
  // 0.02, AM_V0 9 and AM_L 128 before format 241)
  static constexpr double AM_A = 0.0154, AM_S = 0.0162, AM_O = 150.7, AM_W0 = 0.2;
  static constexpr double AM_DR = 16.0, AM_VR = 17.2, AM_V0 = 6.92, AM_E0 = 3.0;
  static constexpr double AM_TA = 0.325, AM_TB = 1.25, AM_MS = 0.002, AM_MU = 0.003;
  static constexpr double AM_O2 = 1000.0, AM_MU2 = 1.66e-4, AM_VR2 = 82.8, AM_DR2 = 1.96;
  static constexpr int AM_NG = 7;  // (how many residuals y goes by)
  static constexpr float AM_L = 75.8f, AM_L2 = 300.0f;
  struct AmUse1 {  // (what one model's mix() found, for its learn())
    int y, m, kc;
    double f, po[27], pn[27], g[AM_NG], raw;  // (raw: e - off[b] - L)
  };
  struct AmModel {
    // (cnt and tot start as the run's zeroed pages are, its coroutine's: a page of them is made
    // where the stream first reaches it, not for the 360 KB of them as the model is first used)
    float cnt[6][AM_YN][27], tot[6][AM_YN];
    double off[NSUB], cen[27], Ls[NCH], Lp[NCH], wk[3];
    double D[NCH], vl[NCH], vc[NCH], pcv[NCH], Lq[NCH], ve;
    // (q*: the subframe's subbands at ABITS 2 and up, each's b, e and ABITS)
    int Ln[NCH], qb[NCH][NSUB], qe[NCH][NSUB], qv[NCH][NSUB];
    double fw[AM_NG], R[NCH][NSUB];  // (the residuals' weights; each subband's, of subframe RT)
    S64 t[NCH], tp[NCH], RT[NCH][NSUB];
    U16 on[NSUB];  // (each offset's updates so far, to its AM_O)
    double ro, rmu, rvr, rdr;  // (its AM_O, AM_MU, AM_VR and AM_DR, or the second's own)
    float rl;  // (and its AM_L)
    U8 set[NCH], Dn[NCH], pco[NCH];
    // (model m: the centres AM_TA, the second's AM_TB, of the way from the consensus table to
    // `dtswavsample16.wav`'s; its rates)
    void start(int m) {
      static const double C0[27] = {0, 0, 38.25, 41.5, 43.5, 45.45, 48.0, 50.4, 52.4, 55.2, 60,
                                    65, 70, 75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 125, 130,
                                    135, 140};
      static const double C1[27] = {0, 0, 32.9, 35.4, 38.3, 40.8, 43.4, 46.0, 50.0, 54.8, 60.0,
                                    65.1, 70.2, 75.2, 80.5, 85.8, 91.0, 96.2, 101.3, 106.3, 111.4,
                                    116.6, 121.6, 126.6, 131.6, 136.6, 141.6};
      const double th = m ? AM_TB : AM_TA;
      for (int v = 0; v < 27; v++) cen[v] = C0[v] + th * (C1[v] - C0[v]);
      if (m)
        ro = AM_O2, rmu = AM_MU2, rvr = AM_VR2, rdr = AM_DR2, rl = AM_L2;
      else
        ro = AM_O, rmu = AM_MU, rvr = AM_VR, rdr = AM_DR, rl = AM_L;
      ve = AM_E0;
      for (int k = 0; k < NSUB; k++) off[k] = 0.0, on[k] = 0;
      for (int k = 0; k < AM_NG; k++) fw[k] = 0.0;
      for (int c = 0; c < NCH; c++)
        for (int k = 0; k < NSUB; k++) R[c][k] = 0.0, RT[c][k] = -9;
      for (int k = 0; k < NCH; k++)
        t[k] = -1, tp[k] = -2, D[k] = pcv[k] = Lq[k] = Ls[k] = Lp[k] = 0.0, vl[k] = vc[k] = AM_V0,
        Dn[k] = pco[k] = set[k] = 0, Ln[k] = 0;
      for (int k = 0; k < 3; k++) wk[k] = AM_W0;
    }
    // (the level of channel ch's subframe t0 so far, *L; false where there is none. A subframe
    // begins: what the channel's last one teaches, the subbands' offsets, its variances, the
    // difference from the channel before's)
    bool level(int ch, S64 t0, double* L) {
      if (t[ch] != t0) {
        if (Ln[ch]) {
          const double Lf = Ls[ch] / Ln[ch];
          double r[NSUB];
          const int n = imin(Ln[ch], NSUB);  // (a failed frame's subframe can be met again)
          for (int k = 0; k < n; k++)
            r[k] = (double)qe[ch][k] - off[qb[ch][k]] - cen[qv[ch][k]] - Lf;
          for (int k = 0; k < n; k++) {  // (the first updates a running mean's)
            const int bb = qb[ch][k];
            const double a = (double)on[bb] + 1.0;
            off[bb] += r[k] / (a < ro ? a : ro);
            if (a < ro) on[bb]++;
          }
          if (set[ch]) {
            const double d = Lf - Lp[ch];
            vl[ch] += (d * d - vl[ch]) / rvr;
          }
          if (pco[ch]) {
            const double d = Lf - pcv[ch];
            vc[ch] += (d * d - vc[ch]) / rvr;
          }
          if (Ln[ch] >= 2) {
            const double v = (Lq[ch] - Ln[ch] * Lf * Lf) / (Ln[ch] - 1);
            ve += (v - ve) / rvr;
          }
          Lp[ch] = Lf, set[ch] = 1;
          if (ch > 0 && set[ch - 1] && tp[ch - 1] == t[ch]) {
            const double d = Lp[ch] - Lp[ch - 1];
            D[ch] = Dn[ch] ? D[ch] + (d - D[ch]) / rdr : d, Dn[ch] = 1;
          }
          tp[ch] = t[ch];
        }
        Ls[ch] = 0.0, Lq[ch] = 0.0, Ln[ch] = 0, t[ch] = t0, pco[ch] = 0;
      }
      double num = 0.0, den = 0.0;
      if (set[ch]) {
        const double a = 1.0 / (vl[ch] + 1e-3);
        num += a * Lp[ch], den += a;
      }
      if (ch > 0 && t[ch - 1] == t0 && Ln[ch - 1] && Dn[ch]) {
        const double Pc = Ls[ch - 1] / Ln[ch - 1] + D[ch], c = 1.0 / (vc[ch] + 1e-3);
        if (!pco[ch]) pcv[ch] = Pc, pco[ch] = 1;
        num += c * Pc, den += c;
      }
      if (Ln[ch]) {
        const double e = 1.0 / (ve + 1e-3);
        num += e * Ls[ch], den += e * Ln[ch];
      }
      if (den <= 0.0) return *L = 0.0, false;
      return *L = num / den, true;
    }
    // (channel ch's subband b at e: the map's probabilities mixed into q, format 174's counts of
    // sum qs, which then hold the mixture's; false where there is no level yet, q as it was)
    bool mix(int ch, int b, int e, S64 t0, double* q, double qs, AmUse1& u) {
      double L;
      if (!level(ch, t0, &L)) return false;
      u.raw = (double)e - off[b] - L;
      for (int k = 0; k < 4; k++)
        u.g[k] = b - 1 - k >= 0 && RT[ch][b - 1 - k] == t0 ? R[ch][b - 1 - k] : 0.0;
      for (int k = 0; k < 3; k++)
        u.g[4 + k] = ch - 1 - k >= 0 && RT[ch - 1 - k][b] == t0 ? R[ch - 1 - k][b] : 0.0;
      double sh = 0.0;
      for (int k = 0; k < AM_NG; k++) sh += fw[k] * u.g[k];
      const double yy = u.raw - sh + (double)AM_YO;
      u.y = clip((int)floor(yy), 0, AM_YN - 2), u.f = clip(yy - (double)u.y, 0.0, 1.0);
      u.kc = imin(Ln[ch], 2), u.m = (b >= AM_GB) + 2 * u.kc;
      const float* const c0 = cnt[u.m][u.y];
      const float* const c1 = u.f > 0.0 ? cnt[u.m][u.y + 1] : c0;
      const double tt = (1.0 - u.f) * tot[u.m][u.y] + u.f * (u.f > 0.0 ? tot[u.m][u.y + 1] : 0.0);
      const double w = wk[u.kc];
      for (int k = 0; k < 27; k++) {
        const double ck = (1.0 - u.f) * (double)c0[k] + u.f * (double)c1[k];
        u.po[k] = q[k] / qs, u.pn[k] = (ck + AM_A) / (tt + 27.0 * AM_A);
        q[k] = (1.0 - w) * u.po[k] + w * u.pn[k];
      }
      return true;
    }
    // (and what its ABITS v teach: the weight, the counts at y where mix() had a level, ud; the
    // subband into the level's sums, and kept for the offsets as the subframe ends)
    void learn(int ch, int b, int e, int v, bool ud, const AmUse1& u) {
      if (ud) {
        double& W = wk[u.kc];
        const double pa = (1.0 - W) * u.po[v], pc = W * u.pn[v];
        W = pc / (pa + pc + 1e-300) * (1.0 - AM_S) + AM_S * 0.5;
        for (int h = 0; h < (u.f > 0.0 ? 2 : 1); h++) {
          const float wv = (float)(u.f > 0.0 ? (h ? u.f : 1.0 - u.f) : 1.0);
          float* const cc = cnt[u.m][u.y + h];
          float& tt = tot[u.m][u.y + h];
          cc[v] += wv, tt += wv;
          if (tt > rl) {
            tt = 0.0f;
            for (int k = 0; k < 27; k++) cc[k] *= 0.5f, tt += cc[k];
          }
        }
      }
      RT[ch][b] = -9;
      if (ud && v >= 2) {  // (the weights by NLMS; the residual kept)
        const double d = u.raw - cen[v];
        double er = d, nn = 1.0;
        for (int k = 0; k < AM_NG; k++) er -= fw[k] * u.g[k], nn += u.g[k] * u.g[k];
        for (int k = 0; k < AM_NG; k++) fw[k] += rmu * er * u.g[k] / nn;
        R[ch][b] = d, RT[ch][b] = t[ch];
      }
      if (v >= 2) {
        const double d = (double)e - off[b] - cen[v];
        Lq[ch] += d * d, Ls[ch] += d;
        if (Ln[ch] < NSUB) qb[ch][Ln[ch]] = b, qe[ch][Ln[ch]] = e, qv[ch][Ln[ch]] = v;
        Ln[ch]++;
      }
    }
  };
  AmModel am_m[2];
  double am_al;  // (the first model's share)
  // (what am_mix() found, for am_learn(): each model's, whether it had a level, its probabilities)
  struct AmUse {
    AmUse1 a[2];
    bool d[2];
    double p[2][27];
  };
  // (channel ch's subband b at e: the two models' mixtures, each format 174's counts in q of sum
  // qs with its map's, mixed by the share into q; false where neither has a level yet, q as it was)
  bool am_mix(int ch, int b, int e, double* q, double qs, AmUse& u) {
    for (int m = 0; m < 2; m++) {
      double* const p = u.p[m];
      for (int k = 0; k < 27; k++) p[k] = q[k];
      u.d[m] = am_m[m].mix(ch, b, e, t0, p, qs, u.a[m]);
      if (!u.d[m])
        for (int k = 0; k < 27; k++) p[k] = q[k] / qs;
    }
    if (!u.d[0] && !u.d[1]) return false;
    for (int k = 0; k < 27; k++) q[k] = am_al * u.p[0][k] + (1.0 - am_al) * u.p[1][k];
    return true;
  }
  // (and what its ABITS v teach: the share, its posterior after v, AM_MS of it shared back, where
  // am_mix() had a level, ud; each model)
  void am_learn(int ch, int b, int e, int v, bool ud, const AmUse& u) {
    if (ud) {
      const double pa = am_al * u.p[0][v], pb = (1.0 - am_al) * u.p[1][v];
      am_al = pa / (pa + pb + 1e-300) * (1.0 - AM_MS) + AM_MS * 0.5;
    }
    for (int m = 0; m < 2; m++) am_m[m].learn(ch, b, e, v, ud && u.d[m], u.a[m]);
  }
  // (since format 176) an unbound channel's first scale factor's move from its last one by a least
  // squares fit of SFL_X things (sfl_x(); SFL_N with the 0s that make them a whole 4), one for each
  // channel's group of subbands (sfl_g()) and one for the channel's whole, the whole's taken where
  // the group's has had fewer than SFL_GN: each scale factor's things into its fits' sums (nw_add()),
  // which are refitted every SFL_K, their sums decayed by SFL_LK, SFL_K scale factors' worth of
  // SFL_LAM, first (sfl_fit()); each subband's mean distance from the fit's value, a 16th a scale
  // factor (sfl_e, sfl_m whether there is one), and 1 + the last one's last one (sfl_p, 0 none): the
  // outside predictions of the scale factor's decisions by a logistic distribution about that value,
  // of scale SFL_SA + SFL_SB times that mean, at least SFL_S0 (SFL_S1 where there is none yet:
  // scale_val_n()), and that value rounded the first guess where it has been the scale factor more
  // often than the first guess as before (the last one, the channel before's move or the running
  // mean's, above), by SFL_TA and a fourth, where the two differ (sfl_t, by channel, halved at
  // SFL_TL); the channel before's moves' mean this
  // subframe, sfl_c1 (sfl_cv whether it is there yet), and the sum and count of the channel's own
  // moves in its subbands below sfl_k0 (sfl_s0, sfl_n0). Since format 179 an HF VQ subband's scale
  // factor (which the scale factors' pass codes, after every channel's ABITS) by a fit of its own,
  // sfl_f's SFL_G + 1, the same things, its first guess by a tally of its own (sfl_tv), and it
  // this subframe's first (nw_e0), as an ADPCM subband's is; and a transient's second scale
  // factor's move from its first by another, SFL_G + 2, of sf2_x()'s things, its mean distance
  // from the fit's value by channel (sfl_e2, sfl_m2), its tally sfl_t2. Since format 183 five more
  // things: where the subband's last part fell in its cell (nw_u, nw_sp; sfl_x()). With the peak
  // rule's switch priced by the coder's length (code_q()), without their WAVs the 55 streams 17094
  // bytes smaller (`dtswavsample16.wav` 4232, `chs/m.dtsc` 3406; 22 of them 1-14 bytes bigger).
  // Since format 221 four more, the subband's PMODE's: the gain of its ADPCM predictor on its last
  // SFL_PG decoded values (sfl_pgain()), this subframe's and the last's, and whether it has each;
  // and where its PMODE has switched from the last subframe's, the logistic SFL_PS times as wide
  static constexpr int SFL_X = 34, SFL_N = 36, SFL_K = 32, SFL_G = 6, SFL_PG = 16;
  // (sfl_fit()'s L by columns: each column's SFL_X entries and the 4-lane stores past them)
  static constexpr int SFL_LW = (SFL_X + 3 + 3) & ~3;
  static constexpr double SFL_PS = 1.25;
  static_assert(SFL_PG > 4 && SFL_PG <= NW_NY, "sfl_pgain()'s values, in the ring");
  static constexpr U32 SFL_GN = 256, SFL_TA = 64, SFL_TL = 1024;
  // (since format 191 the scale SFL_SA + SFL_SB times that mean, not SFL_S (0.85) times it: where the
  // mean is large it overstates the distance to come, the next one's nearer by about as much as it
  // lies over 0.8 or so; the transients' second's the same)
  // (SFL_LAM 0.999 before format 226, 0.9983 before format 240; SFL_SB 0.5 before format 230)
  static constexpr double SFL_LAM = 0.9987, SFL_SA = 0.4, SFL_SB = 0.455, SFL_S0 = 0.3, SFL_S1 = 2.0, SFL_RIDGE = 1e-3;
  static constexpr double SFL_L2 = SFL_LAM * SFL_LAM, SFL_L4 = SFL_L2 * SFL_L2, SFL_L8 = SFL_L4 * SFL_L4;
  static constexpr double SFL_LK = SFL_L8 * SFL_L8 * SFL_L8 * SFL_L8;  // (SFL_LAM to the SFL_K)
  static_assert(SFL_K == 32 && SFL_N % 4 == 0 && SFL_N >= SFL_X, "SFL_LK is SFL_LAM to the 32nd; nw_add()'s whole 4s");
  NwFitT<SFL_N> sfl_f[NCH][SFL_G + 3];
  U32 sfl_n[NCH][SFL_G];
  double sfl_e[NCH][NSUB], sfl_c1[NCH], sfl_s0[NCH], sfl_n0[NCH], sfl_e2[NCH];
  // (since format 239 the logistic's scale times the root of 1 plus sfw_w times m over pi^2 / 3,
  // less 1, at least 1/2, m the mean square of the channel's first scale factors' surprises this
  // subframe (sfw_id) in its subbands below, |v - mu| over the scale each was coded at, each
  // weighed NW_WD times the one above it's (sfw_s, sfw_n, through the last, sfw_b); sfw_w from 0 a
  // step SFW_R of the logistic's log-loss gradient, within 0..2: a subframe's scale factors move
  // together, an onset's in every subband (the channel before's whole subframe's as a second term,
  // 41 bytes bigger on the 12 pieces))
  S64 sfw_id[NCH];
  double sfw_s[NCH], sfw_n[NCH], sfw_w[NCH];
  int sfw_b[NCH];
  // (and since format 239 the surprises themselves, v - mu: their sum and count in the channel's
  // subbands this subframe, sfw_ma and sfw_na (by sfw_id), and each subband's, sfw_eb, at the
  // subframe sfw_ei: sfl_x()'s things, sf2_x()'s and an unbound channel's TMODE's (model.inc); and
  // each subband's running mean of them, sfw_bm over sfw_bn, each a 1 - SFW_BD of it)
  double sfw_ma[NCH], sfw_na[NCH], sfw_eb[NCH][NSUB], sfw_bm[NCH][NSUB], sfw_bn[NCH][NSUB];
  S64 sfw_ei[NCH][NSUB];
  static constexpr double SFW_BD = 0.99;
  static constexpr double SFW_R = 0.003;
  int sfl_k0[NCH];
  U8 sfl_m[NCH][NSUB], sfl_cv[NCH], sfl_all[NCH], sfl_m2[NCH];  // (sfl_all: every group's fit has had SFL_GN, the whole's needed no more)
  S16 sfl_p[NCH][NSUB];
  U32 sfl_t[NCH][2], sfl_tv[NCH][2], sfl_t2[NCH][2];
  U8 sfl_z[NCH];  // (since format 177 whether the channel's fits are zeroed for the stream: as first used)
  // (the subbands' groups: 0-1, 2-3, 4-7, 8-11, 12-19, 20-31)
  static int sfl_g(int b) { return b < 4 ? b >> 1 : b < 12 ? 2 + (b >= 8) : 4 + (b >= 20); }
  // (a miss's weight, in 16ths: 1 + the log2 of its distance, to 16)
  static int nw_gpen(int g, int v) {
    static const U8 L16[17] = {0, 0, 16, 25, 32, 37, 41, 45, 48, 51, 53, 55, 57, 59, 61, 63, 64};
    const int d = v > g ? v - g : g - v;
    return d ? 16 + L16[d < 16 ? d : 16] : 0;
  }
  double nw_hs[NCH][NSUB], nw_hq[NCH][NSUB], nw_ha[NCH][NSUB], nw_hb[NCH][NSUB];
  double nw_qr[NCH][NSUB];  // (since format 160 the step the spreads are in, over the root of its scale factor; 0 none)
  // (since format 225 the subframe whose step change rescaled the spreads, 1 + its place in the
  // stream (0 none), and which way: 1 the step grew, 2 it shrank)
  S64 nw_qt[NCH][NSUB];
  U8 nw_qd[NCH][NSUB];
  U8 nw_n[NCH][NSUB], nw_r1[NCH][NSUB], nw_r2[NCH][NSUB];
  // the fit of the sums decayed by NW_LK, NW_K samples' worth of NW_LAM (the long fit's, of the
  // subbands under NW_BL, by NW_LKL, of NW_LAML, since format 188 under NW_BS alone: up, those from
  // it up): (R + d I) w = c by
  // Cholesky, d the mean diagonal by NW_RIDGE (w as it was where a pivot isn't positive or w
  // isn't finite: a damaged stream's); the long fit's the same, d the short one's first NW_NS's,
  // the short one's from L's first NW_NS rows (L's columns from the left: the first NW_NS rows
  // those of the short fit's own L, z's first NW_NS its z), each where its own pivots are positive;
  // since format 188 where not lg the long fit's short one alone, of its sums' first NW_NS rows (the
  // same ws as the whole's); since format 226 there the long fit's first NW_NS too, by its others as
  // they are: (R_s + d I) w_s = c_s - R_ls' w_l, R_s and c_s the sums' first NW_NS rows, R_ls the
  // rows after them, their first NW_NS columns, w_l the long fit's others (a block Gauss-Seidel step,
  // by the short fit's factor: nw_chol()'s u2)
  // (the sums forgotten by LK (since format 230 R as it takes the samples, nw_flush_f(), c here),
  // into the factor's matrix as they are: nw_chol()'s A, its first RT the sums of h h', the next N
  // of h y; since format 230 where lg and Lf is given, Lf that matrix, the factor kept there: L's
  // rows in R's place, the 4 past z's its diagonal's inverses, and after them 1, or 0 where it isn't
  // whole: nw_lff())
  template <int N> static void nw_refit(NwFitT<N>& f, bool up = false, bool lg = true, double* Lf = nullptr, double LKL = 0.0) {
    constexpr int RT = 8 * (N / 4) * (N / 4 + 1);
    // (since format 242 LKL where given)
    const double LK = N == NW_NS || up ? NW_LK : LKL > 0.0 ? LKL : NW_LKL;
    double tr = 0.0;
    if (N > NW_NS && !lg) {
      for (int i = 0; i < N; i++) f.c[i] *= LK;
      for (int i = 0; i < NW_NS; i++) tr += f.R[nw_ro(i) + i];
      if (!(tr > 0.0)) return;
      constexpr int RS = 8 * (NW_NS / 4) * (NW_NS / 4 + 1);
      alignas(32) double A[RS + NW_NS + 4];
      for (int i = 0; i < RS; i++) A[i] = f.R[i];
      for (int i = 0; i < NW_NS; i++) A[RS + i] = f.c[i];
      // (c_s - R_ls' w_l, each entry's products in the rows' order; since format 230 the AVX2 build's
      // in 6 registers over the rows, the same products)
      alignas(32) double u[NW_NS];
#ifdef DTSD_AVX2
      static_assert(NW_NS == 24, "the block step's u in 6 registers");
      __m256d u0 = _mm256_loadu_pd(f.c), u1 = _mm256_loadu_pd(f.c + 4), u2 = _mm256_loadu_pd(f.c + 8);
      __m256d u3 = _mm256_loadu_pd(f.c + 12), u4 = _mm256_loadu_pd(f.c + 16), u5 = _mm256_loadu_pd(f.c + 20);
      for (int k = NW_NS; k < N; k++) {
        const double* const Rk = f.R + nw_ro(k);
        const __m256d wk = _mm256_set1_pd(f.w[k]);
        u0 = _mm256_sub_pd(u0, _mm256_mul_pd(_mm256_loadu_pd(Rk), wk)), u1 = _mm256_sub_pd(u1, _mm256_mul_pd(_mm256_loadu_pd(Rk + 4), wk));
        u2 = _mm256_sub_pd(u2, _mm256_mul_pd(_mm256_loadu_pd(Rk + 8), wk)), u3 = _mm256_sub_pd(u3, _mm256_mul_pd(_mm256_loadu_pd(Rk + 12), wk));
        u4 = _mm256_sub_pd(u4, _mm256_mul_pd(_mm256_loadu_pd(Rk + 16), wk)), u5 = _mm256_sub_pd(u5, _mm256_mul_pd(_mm256_loadu_pd(Rk + 20), wk));
      }
      _mm256_store_pd(u, u0), _mm256_store_pd(u + 4, u1), _mm256_store_pd(u + 8, u2);
      _mm256_store_pd(u + 12, u3), _mm256_store_pd(u + 16, u4), _mm256_store_pd(u + 20, u5);
#else
      for (int i = 0; i < NW_NS; i++) u[i] = f.c[i];
      for (int k = NW_NS; k < N; k++) {
        const double* const Rk = f.R + nw_ro(k);
        const double wk = f.w[k];
        for (int i = 0; i < NW_NS; i++) u[i] -= Rk[i] * wk;
      }
#endif
      nw_chol<NW_NS>(A, tr / NW_NS * NW_RIDGE, f.ws, nullptr, u, f.w);
      return;
    }
    alignas(32) double Ab[RT + N + 4];
    double* const A = Lf ? Lf : Ab;
    if (Lf) Lf[nw_lff<N>()] = 0.0;
#ifdef DTSD_AVX2
    for (int t = 0; t < RT; t += 4) _mm256_storeu_pd(A + t, _mm256_loadu_pd(f.R + t));
#else
    for (int t = 0; t < RT; t++) A[t] = f.R[t];
#endif
    for (int i = 0; i < N; i++) A[RT + i] = f.c[i] *= LK;
    for (int i = 0; i < NW_NS; i++) tr += A[nw_ro(i) + i];
    if (!(tr > 0.0)) return;
    int nf = 0;
    nw_chol<N>(A, tr / NW_NS * NW_RIDGE, f.w, N > NW_NS ? f.ws : nullptr, nullptr, nullptr, &nf);
    if (Lf && nf == N) {
      for (int i = 0; i < N; i++) Lf[RT + N + 4 + i] = 1.0 / A[nw_ro(i) + i];
      Lf[nw_lff<N>()] = 1.0;
    }
  }
  // (since format 230 the place of the flag of a factor kept, Lf's last: nw_refit()'s)
  template <int N> static constexpr int nw_lff() { return 8 * (N / 4) * (N / 4 + 1) + 2 * N + 4; }
  // (since format 230) y = (R + d I) x, R's lower triangle by rows: each row's products with x's
  // entries before its own 4 by 4 lanes, their sum (l0 + l1) + (l2 + l3), then those of its own 4
  // before its own entry one by one; and each row's entries before its own by x's entry into y's
  // before it, in the rows' order (both builds' sums alike)
  template <int N> static void nw_symv(const double* R, double d, const double* x, double* y) {
    for (int i = 0; i < N; i++) y[i] = d * x[i];
    for (int i = 0; i < N; i++) {
      const double* const Ri = R + nw_ro(i);
      const double xi = x[i];
      const int k0 = i & ~3;
#ifdef DTSD_AVX2
      __m256d s = _mm256_setzero_pd();
      const __m256d xv = _mm256_set1_pd(xi);
      for (int k = 0; k < k0; k += 4) {
        const __m256d r = _mm256_loadu_pd(Ri + k);
        s = _mm256_add_pd(s, _mm256_mul_pd(r, _mm256_loadu_pd(x + k)));
        _mm256_storeu_pd(y + k, _mm256_add_pd(_mm256_loadu_pd(y + k), _mm256_mul_pd(r, xv)));
      }
      alignas(32) double l[4];
      _mm256_store_pd(l, s);
      double t = (l[0] + l[1]) + (l[2] + l[3]);
#else
      double l0 = 0.0, l1 = 0.0, l2 = 0.0, l3 = 0.0;
      for (int k = 0; k < k0; k += 4) {
        l0 += Ri[k] * x[k], l1 += Ri[k + 1] * x[k + 1], l2 += Ri[k + 2] * x[k + 2], l3 += Ri[k + 3] * x[k + 3];
        y[k] += Ri[k] * xi, y[k + 1] += Ri[k + 1] * xi, y[k + 2] += Ri[k + 2] * xi, y[k + 3] += Ri[k + 3] * xi;
      }
      double t = (l0 + l1) + (l2 + l3);
#endif
      for (int k = k0; k < i; k++) t += Ri[k] * x[k], y[k] += Ri[k] * xi;
      y[i] += t + Ri[i] * xi;
    }
  }
  // (since format 230) z = (L L')^-1 r by the factor kept (nw_refit()'s Lf, iL its diagonal's
  // inverses): L y = r by L's rows, each row's products with y's entries before its own 4 by 4
  // lanes as nw_symv()'s; then L' z = y, each row's entries before its own by z's entry from z's
  // before it
  template <int N> static void nw_psolve(const double* L, const double* iL, const double* r, double* z) {
    for (int i = 0; i < N; i++) {
      const double* const Li = L + nw_ro(i);
      const int k0 = i & ~3;
#ifdef DTSD_AVX2
      __m256d s = _mm256_setzero_pd();
      for (int k = 0; k < k0; k += 4) s = _mm256_add_pd(s, _mm256_mul_pd(_mm256_loadu_pd(Li + k), _mm256_loadu_pd(z + k)));
      alignas(32) double l[4];
      _mm256_store_pd(l, s);
      double t = (l[0] + l[1]) + (l[2] + l[3]);
#else
      double l0 = 0.0, l1 = 0.0, l2 = 0.0, l3 = 0.0;
      for (int k = 0; k < k0; k += 4)
        l0 += Li[k] * z[k], l1 += Li[k + 1] * z[k + 1], l2 += Li[k + 2] * z[k + 2], l3 += Li[k + 3] * z[k + 3];
      double t = (l0 + l1) + (l2 + l3);
#endif
      for (int k = k0; k < i; k++) t += Li[k] * z[k];
      z[i] = (r[i] - t) * iL[i];
    }
    for (int i = N - 1; i >= 0; i--) {
      const double* const Li = L + nw_ro(i);
      const double zi = z[i] *= iL[i];
      const int k0 = i & ~3;
      for (int k = k0; k < i; k++) z[k] -= Li[k] * zi;
#ifdef DTSD_AVX2
      const __m256d zv = _mm256_set1_pd(zi);
      for (int k = 0; k < k0; k += 4) _mm256_storeu_pd(z + k, _mm256_sub_pd(_mm256_loadu_pd(z + k), _mm256_mul_pd(_mm256_loadu_pd(Li + k), zv)));
#else
      for (int k = 0; k < k0; k++) z[k] -= Li[k] * zi;
#endif
    }
  }
  // (since format 230 a long fit's refit between whole ones under NW_BS: the sums forgotten, the
  // short fit and the block step as where not lg (nw_refit()), then one preconditioned conjugate
  // gradient step by the factor kept at the last whole one, Lf: r = c - (R + d I) w, z its
  // solution by the factor, w += a z, a = r'z / z'(R + d I) z, where finite. The factor of a few
  // NW_K samples before solves the sums now nearly, the step takes w most of the way: a sixth of a
  // whole refit's work)
  template <int N> static void nw_prefit(NwFitT<N>& f, const double* Lf, double LKL = 0.0) {
    constexpr int RT = 8 * (N / 4) * (N / 4 + 1);
    nw_refit(f, false, false, nullptr, LKL);
    double tr = 0.0;
    for (int i = 0; i < NW_NS; i++) tr += f.R[nw_ro(i) + i];
    if (!(tr > 0.0)) return;
    const double d = tr / NW_NS * NW_RIDGE;
    alignas(32) double r[N], z[N], q[N], wn[N];
    nw_symv<N>(f.R, d, f.w, q);
    for (int i = 0; i < N; i++) r[i] = f.c[i] - q[i];
    nw_psolve<N>(Lf, Lf + RT + N + 4, r, z);
    const double rz = nw_dot(r, z, N);
    nw_symv<N>(f.R, d, z, q);
    const double zq = nw_dot(z, q, N);
    if (!(zq > 0.0) || !(rz == rz)) return;
    const double al = rz / zq;
    for (int i = 0; i < N; i++) {
      wn[i] = f.w[i] + al * z[i];
      if (!(fabs(wn[i]) < 1e6)) return;
    }
    for (int i = 0; i < N; i++) f.w[i] = wn[i];
  }
  // (A as nw_refit() fills it: the fit w where finite, and of a long one its short one ws too; since
  // format 226 where u2 is given, by the same factor (L L' = R + d I) the solution of u2 into fw2's
  // first N, where finite: L y = u2 by L's rows, then L' x = y as w's; since format 230 where nfo is
  // given the columns factored into it, 0 where a pivot under NW_NS isn't positive)
  template <int N> static void nw_chol(double* const A, const double d, double* const fw, double* const fws,
                                       const double* const u2 = nullptr, double* const fw2 = nullptr, int* const nfo = nullptr) {
    constexpr int RT = 8 * (N / 4) * (N / 4 + 1);
    // (L in R's place, by blocks of 4 columns: in each, the columns one by one, each its pivot, its
    // column below scaled (U, the block's own entries to it 0) and the block's 4 of each row below
    // less their products with it (but the last column's, which has none after it); then the rows
    // below the block less their products with its 4 columns, by whole 4s, by each column in turn:
    // each entry's products the same, in the same order, as column by column (as before), each
    // column's scaled entries as they were when it was scaled; the entries past a row's own, both
    // builds' alike, read by nothing. Below R's rows one more, c's, which the same steps make z of
    // L z = c: its entry j scaled at column j, less its products with each column's entries below,
    // as L's columns would take them from z. Where a pivot isn't positive, the entries past its
    // block, which nothing more reads, as they are. Since format 189 the block's own 4 rows column
    // by column, then each row below it its 4 entries in turn, scaled and less their products with
    // the entries before them: the same products in the same order as column by column, which took
    // from each entry before a column's own 0 times it, leaving it as it was, its values finite)
    alignas(32) double U[4][N + 4];
    double iL[N], z[N], w[N];
    if (nfo) *nfo = 0;
    for (int i = 0; i < N; i++) A[nw_ro(i) + i] += d;
    for (int i = N; i < N + 4; i++) A[RT + i] = 0.0, U[0][i] = U[1][i] = U[2][i] = U[3][i] = 0.0;
    int nf = N;  // (the columns factored: to the first whose pivot isn't positive)
    for (int j0 = 0; j0 < N && nf == N; j0 += 4) {
      const int jw = j0 + 4;  // (the block's columns j0 to jw - 1)
      for (int j = j0, rj = nw_ro(j0); j < jw; rj += jw, j++) {  // (each row of the block jw wide)
        if (!(A[rj + j] > 0.0)) {
          if (j < NW_NS) return;
          nf = j;
          break;
        }
        A[rj + j] = sqrt(A[rj + j]), iL[j] = 1.0 / A[rj + j];
        double* const u = U[j - j0];
        for (int k = j0; k <= j; k++) u[k] = 0.0;
        for (int i = j + 1, ri = rj + jw; i < jw; ri += jw, i++) u[i] = A[ri + j] *= iL[j];
        if (j + 1 < jw)
          for (int i = j + 1, ri = rj + jw; i < jw; ri += jw, i++) {
            double* const Ai = A + ri + j0;
#ifdef DTSD_AVX2
            _mm256_storeu_pd(Ai, _mm256_sub_pd(_mm256_loadu_pd(Ai), _mm256_mul_pd(_mm256_set1_pd(u[i]), _mm256_loadu_pd(u + j0))));
#else
            for (int k = 0; k < 4; k++) Ai[k] -= u[i] * u[j0 + k];
#endif
          }
      }
      if (nf < N) break;
      {  // (the rows below the block, c's too, each its 4 entries in turn)
        const double l10 = U[0][j0 + 1], l20 = U[0][j0 + 2], l30 = U[0][j0 + 3];
        const double l21 = U[1][j0 + 2], l31 = U[1][j0 + 3], l32 = U[2][j0 + 3];
        const double i0 = iL[j0], i1 = iL[j0 + 1], i2 = iL[j0 + 2], i3 = iL[j0 + 3];
        for (int i = jw, ri = nw_ro(jw); i <= N; ri += 4 * (i / 4 + 1), i++) {
          double* const Ai = A + ri + j0;
          double a0 = Ai[0], a1 = Ai[1], a2 = Ai[2], a3 = Ai[3];
          a0 *= i0;
          a1 -= a0 * l10, a2 -= a0 * l20, a3 -= a0 * l30;
          a1 *= i1;
          a2 -= a1 * l21, a3 -= a1 * l31;
          a2 *= i2;
          a3 -= a2 * l32;
          a3 *= i3;
          Ai[0] = a0, Ai[1] = a1, Ai[2] = a2, Ai[3] = a3;
          U[0][i] = a0, U[1][i] = a1, U[2][i] = a2, U[3][i] = a3;
        }
      }
#ifdef DTSD_AVX2
      // (since format 234 two rows of a 4 at a time, the same width, the block's columns' values
      // loaded once for both: each entry less the same products in the same order)
      for (int i = jw, ri = nw_ro(jw); i <= N;) {
        double* const Ai = A + ri;
        const int W = 4 * (i / 4 + 1);
        const __m256d b0 = _mm256_set1_pd(U[0][i]), b1 = _mm256_set1_pd(U[1][i]), b2 = _mm256_set1_pd(U[2][i]), b3 = _mm256_set1_pd(U[3][i]);
        if (i + 1 < W && i + 1 <= N) {
          double* const Aj = Ai + W;
          const __m256d c0 = _mm256_set1_pd(U[0][i + 1]), c1 = _mm256_set1_pd(U[1][i + 1]);
          const __m256d c2 = _mm256_set1_pd(U[2][i + 1]), c3 = _mm256_set1_pd(U[3][i + 1]);
          for (int k = jw; k < W; k += 4) {
            const __m256d u0 = _mm256_loadu_pd(U[0] + k), u1 = _mm256_loadu_pd(U[1] + k);
            const __m256d u2 = _mm256_loadu_pd(U[2] + k), u3 = _mm256_loadu_pd(U[3] + k);
            __m256d t = _mm256_loadu_pd(Ai + k), s = _mm256_loadu_pd(Aj + k);
            t = _mm256_sub_pd(t, _mm256_mul_pd(b0, u0)), s = _mm256_sub_pd(s, _mm256_mul_pd(c0, u0));
            t = _mm256_sub_pd(t, _mm256_mul_pd(b1, u1)), s = _mm256_sub_pd(s, _mm256_mul_pd(c1, u1));
            t = _mm256_sub_pd(t, _mm256_mul_pd(b2, u2)), s = _mm256_sub_pd(s, _mm256_mul_pd(c2, u2));
            t = _mm256_sub_pd(t, _mm256_mul_pd(b3, u3)), s = _mm256_sub_pd(s, _mm256_mul_pd(c3, u3));
            _mm256_storeu_pd(Ai + k, t), _mm256_storeu_pd(Aj + k, s);
          }
          ri += 2 * W, i += 2;
          continue;
        }
        for (int k = jw; k < W; k += 4) {
          __m256d t = _mm256_loadu_pd(Ai + k);
          t = _mm256_sub_pd(t, _mm256_mul_pd(b0, _mm256_loadu_pd(U[0] + k)));
          t = _mm256_sub_pd(t, _mm256_mul_pd(b1, _mm256_loadu_pd(U[1] + k)));
          t = _mm256_sub_pd(t, _mm256_mul_pd(b2, _mm256_loadu_pd(U[2] + k)));
          t = _mm256_sub_pd(t, _mm256_mul_pd(b3, _mm256_loadu_pd(U[3] + k)));
          _mm256_storeu_pd(Ai + k, t);
        }
        ri += W, i++;
      }
#else
      for (int i = jw, ri = nw_ro(jw); i <= N; ri += 4 * (i / 4 + 1), i++) {
        double* const Ai = A + ri;
        const int W = 4 * (i / 4 + 1);
        const double a0 = U[0][i], a1 = U[1][i], a2 = U[2][i], a3 = U[3][i];
        for (int k = jw; k < W; k++) {
          double t = Ai[k];
          t -= a0 * U[0][k], t -= a1 * U[1][k], t -= a2 * U[2][k], t -= a3 * U[3][k];
          Ai[k] = t;
        }
      }
#endif
    }
    if (nfo) *nfo = nf;
    for (int i = 0; i < nf; i++) z[i] = A[RT + i];  // (L z = c's, the columns factored)
    // (each row's products in whole 4s with AVX2: those past z's entries before the row's own, the
    // row's and those after it, which nothing reads after, as they come; the row's 4s within its
    // width, its own entry and those past it finite)
    auto back = [&](double* zz, int i, double wi) {
#ifdef DTSD_AVX2
      const double* const Li = A + nw_ro(i);
      const __m256d wv = _mm256_set1_pd(wi);
      for (int k = 0; k < i; k += 4) _mm256_storeu_pd(zz + k, _mm256_sub_pd(_mm256_loadu_pd(zz + k), _mm256_mul_pd(_mm256_loadu_pd(Li + k), wv)));
#else
      const double* const Li = A + nw_ro(i);
      for (int k = 0; k < i; k++) zz[k] -= Li[k] * wi;
#endif
    };
    if (N > NW_NS) {  // (the long fit's short one: L' ws = z on L's first NW_NS rows)
      static_assert(NW_NS % 4 == 0, "back()'s 4s within zs");
      double zs[NW_NS], ws[NW_NS];
      for (int i = 0; i < NW_NS; i++) zs[i] = z[i];
      for (int i = NW_NS - 1; i >= 0; i--) {
        ws[i] = zs[i] * iL[i];
        back(zs, i, ws[i]);
      }
      bool ok = true;
      for (int i = 0; i < NW_NS; i++)
        if (!(fabs(ws[i]) < 1e6)) ok = false;
      if (ok)
        for (int i = 0; i < NW_NS; i++) fws[i] = ws[i];
    }
    if (nf < N) return;
    static_assert(N % 4 == 0, "back()'s 4s within z");
    if (u2) {
      double y[N], x[N];
      for (int i = 0; i < N; i++) {
        const double* const Li = A + nw_ro(i);
        double s = u2[i];
        for (int k = 0; k < i; k++) s -= Li[k] * y[k];
        y[i] = s * iL[i];
      }
      for (int i = N - 1; i >= 0; i--) {
        x[i] = y[i] * iL[i];
        back(y, i, x[i]);
      }
      bool ok = true;
      for (int i = 0; i < N; i++)
        if (!(fabs(x[i]) < 1e6)) ok = false;
      if (ok)
        for (int i = 0; i < N; i++) fw2[i] = x[i];
    }
    for (int i = N - 1; i >= 0; i--) {  // (L' w = z, by L's rows)
      w[i] = z[i] * iL[i];
      back(z, i, w[i]);
    }
    for (int i = 0; i < N; i++)
      if (!(fabs(w[i]) < 1e6)) return;
    for (int i = 0; i < N; i++) fw[i] = w[i];
  }
  U32 dv_pos[15][3][8], dv_pq[2], dv_sq[2][2];
  // (since format 235, where a decoded WAV's step lies under its LSB (code_q_t()'s dq), the index by
  // its place among those that decode to the WAV's value, as code_q_t() hands them to code_ix():
  // [lo, hi], dy the side of 0 the value lies on (-1, 0, 1), sg the audio's sign; and the mix's
  // contexts, dpl_bit()'s. Since format 245, where code_q_t() made r16_get()'s index (zon), that
  // index, zc, and the side of it the rest of [lo, hi] is ranked from by turns, zs)
  struct DqPlace {
    int on;
    S64 lo, hi;
    int dy, sg, cx, hk, cb, ka, kj, kd, mr, ch, b, kr;
    S64 zc;
    int zs, zon;
  } dpl;
  // (each of the place coder's decisions, whether the index lies in [lo, hi] (node 0), its rank's
  // length in unary (node 1 + the length so far) and the two bits below the rank's top one (node 1 +
  // DPL_LN + 3 times its length + which: the first, the second after a 0, after a 1), by a mix of
  // six counters' two probabilities (cm_cnt2's), by cx (the subband, 0, 1-4, 5-27 or more; the
  // value's size, 0, 1, under 8 or more; how many indexes decode to it, by their length), cx and hk
  // (the subband's last misses, 0-3, and which guess the audio's index is: the audio's own, the
  // place's, the soft threshold's or the fusion's), cx and cb (the channel's last misses, code_ix()'s
  // cb), ka (the ABITS, to 15, and the subband's RMS over the subframe, dv_r, in quarter LSBs by its
  // length), kj (the place in the 8-block and the subband's last rank's length, dpl_hl) and kd (the
  // ABITS and the value's size against that RMS); the mixer's row by the decision and how many
  // decode to the value, under 4, 16, 128 or more. On the corpus's 36 WAV runs format 234's code of
  // these (the place guess, then the generic misses) 3.2% bigger (`padded.dts` with its WAV 4.4%,
  // dtswavsample14's 10.2%), the decisions by counts by cx alone 1.2%. Since format 244 a seventh
  // counter, by cx and kr (whether code_q_t() made r16_get()'s index: 0 not, the counter's inputs
  // then 0 and it not updated; else 1 + 2 times how far outside the interval that index lay, 0, 1
  // or more, + whether, clamped into it, it isn't the place coder's first candidate; since format
  // 245, where it lay inside, + 10, 8 or 6 where its value lay within a 16th, an 8th or a quarter
  // of the step of the rounding boundary; since format 246, + 13 where the open loop's prediction
  // made the index, 26 where that prediction lay within a sixth of a unit of its own rounding
  // boundary: DPL_KR of them), and the mix through two APMs (by the decision and ka, and by it and
  // cx: width DPL_AQ, rate DPL_AR), the probability coded half the mix and half the APMs' mean: on
  // 9 WAV runs (README, format 244's note) the APMs 0.1% smaller)
  static constexpr int DPL_NB = 13, DPL_NC = 16 * DPL_NB, DPL_LN = 24, DPL_ND = 1 + DPL_LN + (DPL_LN + 1) * 3;
  static constexpr int DPL_KR = 39;
  static constexpr int DPL_N = 15, DPL_LR = 14, DPL_MB = 33, DPL_LIM = 255, DPL_MW = 32, DPL_AQ = 24, DPL_AR = 6;
  cm_cnt2 dpl_c0[DPL_NC][DPL_ND], dpl_c1[DPL_NC * 16][DPL_ND], dpl_c2[DPL_NC * 4][DPL_ND];
  cm_cnt2 dpl_c3[256][DPL_ND], dpl_c4[256][DPL_ND], dpl_c5[256][DPL_ND], dpl_c6[DPL_NC * DPL_KR][DPL_ND];
  i32 dpl_w[DPL_ND * 4 * DPL_N];
  u8 dpl_wn[DPL_ND * 4];
  cm_mix<DPL_N> dpl_mx;
  cm_apme dpl_ae[2][DPL_ND * 256 * cm_apm_q(DPL_AQ)];
  cm_apm dpl_ap[2];
  U8 dpl_hl[NCH][NSUB];  // (the subband's last rank's length: 1 + it, 31 where outside, 0 none yet)
  // (since format 244, a 24-bit decode's samples rounded to the 16-bit lattice, as an encoder fed
  // 16-bit PCM had them, analysed as the core's channel is (through the binding, as
  // analyze_bound() makes a decoded WAV's: each WAV channel's analysis, by the gains), by channel
  // and subband sample, made where first asked for in the subframe (r16_at against r16_sf, the
  // subframes' count); and, where its index clamped into the place coder's interval isn't the place
  // coder's first candidate, how often each was the core's (r16_c: by the interval's size, 2, 3, 4
  // or more, and how far outside it the index lay, 0, 1 or more). Since format 245 from j -4, the 4
  // samples before the subframe's; and, for an ADPCM subband, where the index by the closed loop's
  // prediction and by the open loop's differ, how often each was the core's (r16_oc). Since format
  // 246, by subband, the gain its values are taken at (r16_g, Q20, by its offset from 1): the least
  // squares' (r16_gl, of the indexes on the values in steps, drawn to 1 by R16_P0; r16_gs its sums,
  // decayed by R16_LAM, each where code_q_t() made a non-ADPCM subband's index) where its indexes
  // have been the core's more often than gain 1's by R16_GM (r16_gk, the counts decayed by R16_GH),
  // else 1; and R16_NT, kr's nearness of the open loop's prediction: within 1/R16_NT unit of its
  // rounding boundary)
  S64 r16_x[NCH][NSMP + 4][NSUB];
  U32 r16_at[NCH][NSMP + 4], r16_sf, r16_c[4][3][2], r16_oc[2];
  S64 r16_g[NSUB], r16_gl[NSUB];
  double r16_gs[NSUB][2], r16_gk[NSUB][2];
  static constexpr double R16_LAM = 0.999, R16_P0 = 10000.0, R16_GH = 0.999, R16_GM = 2.0;
  static constexpr int R16_NT = 6;
  // r16_get()'s value x at gain g (Q20)
  static INLINE S64 r16_gx(S64 x, S64 g) { return (S64)(((S128)x * g + (1 << 19)) >> 20); }
  // the open loop's prediction at gain g (Q20) from its sum s (2^-AQ_F by ADPCM_VB's Q13), rounded
  // to whole units of the decoder's, as the encoder's
  static INLINE S64 r16_gp(S128 s, S64 g) {
    return (S64)((s * g + ((S128)1 << (32 + AQ_F))) >> (33 + AQ_F)) * ((S64)1 << AQ_F);
  }
  const S64* r16_get(int ch, int j) {
    S64* const x = r16_x[ch][j + 4];
    if (r16_at[ch][j + 4] == r16_sf) return x;
    r16_at[ch][j + 4] = r16_sf;
    const Bind& bb = gsel[ch] ? bind2 : bind;
    const S64 o = 32 * t0 + bind.off + 32 * (S64)j;  // (X's: bind's offset, whichever binding is taken)
    auto ana = [&](int c, S64* y) {
      S32 buf[512], m[512];
      const S32* const sp = wav->span(c, o - 512, 512, buf);
      for (int i = 0; i < 512; i++) m[i] = (S32)(rshift((S64)sp[i], 8) * 256);
      analyze_sp<32>(m, fir, COSQ, y, NSUB);
    };
    ana(bb.map[ch], x);
    if (!bb.unit(ch)) {
      S64 x2[NSUB];
      if (bb.map2[ch] >= 0) ana(bb.map2[ch], x2);
      const S64 e1 = pre_gain(bb.g1[ch], bb.p1[ch]), e2 = pre_gain(bb.g2[ch], bb.p2[ch]);
      for (int k = 0; k < NSUB; k++) {
        const S128 v = (S128)x[k] * e1 + (bb.map2[ch] >= 0 ? (S128)x2[k] * e2 : 0);
        x[k] = (S64)((v + (1 << 22)) >> 23);
      }
    }
    return x;
  }
  static int dpl_cx(int b, S64 dy, S64 n) {
    const int bg = b == 0 ? 0 : b < 5 ? 1 : b < 28 ? 2 : 3;
    const S64 ad = dy < 0 ? -dy : dy;
    const int dc = ad == 0 ? 0 : ad == 1 ? 1 : ad < 8 ? 2 : 3;
    return (bg * 4 + dc) * DPL_NB + imin(bit_len((U64)n), DPL_NB - 1);
  }
  int dpl_bit(int node, int bit) {
    const DqPlace& I = dpl;
    cm_cnt2* const k[7] = {&dpl_c0[I.cx][node], &dpl_c1[I.cx * 16 + I.hk][node], &dpl_c2[I.cx * 4 + I.cb][node],
                           &dpl_c3[I.ka][node], &dpl_c4[I.kj][node], &dpl_c5[I.kd][node], &dpl_c6[I.cx * DPL_KR + I.kr][node]};
    const int nk = I.kr ? 7 : 6;
    for (int i = 0; i < nk; i++) dpl_mx.set(2 * i, cm_stretch(k[i]->P())), dpl_mx.set(2 * i + 1, cm_stretch(k[i]->Q()));
    if (!I.kr) dpl_mx.set(12, 0), dpl_mx.set(13, 0);
    dpl_mx.set(14, 256);
    const int pm = dpl_mx.mix((u32)(node * 4 + I.mr));
    const int pa = (dpl_ap[0].pp(pm, (u32)node * 256 + (u32)I.ka) + dpl_ap[1].pp(pm, (u32)node * 256 + (u32)I.cx)) >> 1;
    const int p = (pm + pa + 1) >> 1;
    const int b = c->code_bit((U32)(p < 1 ? 1 : p > CM_PONE - 1 ? CM_PONE - 1 : p) << (CO_PBITS - CM_PBITS), bit);
    dpl_mx.upd(b, DPL_LR, DPL_MB);
    for (int i = 0; i < 2; i++) dpl_ap[i].upd(b, cm_apm_limit(DPL_AR));
    for (int i = 0; i < nk; i++) k[i]->upd(b, DPL_LIM, DPL_MW);
    return b;
  }
  // (a rank r in 0..N-1: its length in unary, the two bits below its top one by the mix, the rest
  // even; a bit that would take it past N - 1, none)
  S64 dpl_rank(S64 r, S64 N) {
    const int Lm = bit_len((U64)(N - 1)), L = ENC ? bit_len((U64)r) : 0;
    int l = 0;
    for (; l < Lm; l++)
      if (dpl_bit(1 + imin(l, DPL_LN - 1), ENC && L == l)) break;
    if (l == 0) return 0;
    S64 m = 1;
    for (int p = l - 2; p >= 0; p--) {
      if (((2 * m + 1) << p) > N - 1) {
        m = 2 * m;
        continue;
      }
      const int bt = ENC && ((r >> p) & 1), q = l - 2 - p;
      const int bm = q < 2 ? dpl_bit(1 + DPL_LN + imin(l, DPL_LN) * 3 + (q == 0 ? 0 : 1 + (int)(m & 1)), bt) : c->code_bit(CO_ONE / 2, bt);
      m = 2 * m + bm;
    }
    return m;
  }
  // (the index: whether it lies in [lo, hi], and if so its rank there, the guess first, then alt,
  // where they lie in it, then the rest from the end nearest 0 (dy 0: 0, then the audio's side and
  // the other by turns); false where it lies outside, coded on as before. Since format 245, where
  // zon, the rest from zc outward, by turns from its zs side (zf of them there, zo the other side,
  // zl the fewer): dtswavsample14's, dtswavsample16's and `padded.dts`'s 24-bit decodes 0.05%,
  // 0.03% and 0.10% smaller)
  bool dpl_code(S64 v, S64 qp, S64 alt, S64* out) {
    const DqPlace& I = dpl;
    const S64 a = I.lo, b = I.hi, n = b - a + 1;
    const S64 ps = I.sg > 0 ? b : -a, po = I.sg > 0 ? -a : b, mn = ps < po ? ps : po;
    const S64 zf = I.zs > 0 ? b - I.zc : I.zc - a, zo = I.zs > 0 ? I.zc - a : b - I.zc, zl = zf < zo ? zf : zo;
    auto kof = [&](S64 x) -> S64 {
      if (I.zon) {
        if (x == I.zc) return 0;
        const S64 m = x > I.zc ? x - I.zc : I.zc - x;
        return 1 + (m - 1 < zf ? m - 1 : zf) + (m - 1 < zo ? m - 1 : zo) + ((x > I.zc) != (I.zs > 0) && m <= zf);
      }
      if (I.dy > 0) return x - a;
      if (I.dy < 0) return b - x;
      if (x == 0) return 0;
      const S64 m = x < 0 ? -x : x;
      return m <= mn ? 2 * m - ((x > 0) == (I.sg > 0) ? 1 : 0) : mn + m;
    };
    auto vof = [&](S64 k) -> S64 {
      if (I.zon) {
        if (k == 0) return I.zc;
        const S64 m = k <= 2 * zl ? (k + 1) / 2 : k - zl;
        return k <= 2 * zl ? ((k & 1) ? I.zc + I.zs * m : I.zc - I.zs * m) : zf > zo ? I.zc + I.zs * m : I.zc - I.zs * m;
      }
      if (I.dy > 0) return a + k;
      if (I.dy < 0) return b - k;
      if (k == 0) return 0;
      if (k <= 2 * mn) {
        const S64 m = (k + 1) / 2;
        return (k & 1) ? I.sg * m : -I.sg * m;
      }
      return ps > po ? I.sg * (k - mn) : -I.sg * (k - mn);
    };
    S64 ex[2], fv[2];
    int ne = 0, nf = 0;
    if (qp >= a && qp <= b) ex[ne++] = kof(qp), fv[nf++] = qp;
    if (alt != qp && alt >= a && alt <= b) ex[ne++] = kof(alt), fv[nf++] = alt;
    if (ne == 2 && ex[0] > ex[1]) {
      const S64 t = ex[0];
      ex[0] = ex[1], ex[1] = t;
    }
    if (!dpl_bit(0, ENC && v >= a && v <= b)) return dpl_hl[I.ch][I.b] = 31, false;
    S64 r = 0;
    if (ENC) {
      if (nf > 0 && v == fv[0]) r = 0;
      else if (nf > 1 && v == fv[1]) r = 1;
      else {
        const S64 k = kof(v);
        r = nf + k - (ne > 0 && ex[0] < k) - (ne > 1 && ex[1] < k);
      }
    }
    r = dpl_rank(r, n);
    dpl_hl[I.ch][I.b] = (U8)(1 + imin(bit_len((U64)r), 29));
    if (r < nf) {
      *out = fv[r];
      return true;
    }
    S64 k = r - nf;
    for (int i = 0; i < ne; i++) k += ex[i] <= k;
    *out = vof(k);
    return true;
  }
  bool abq_stair(int k) const { return abq[k][0] > abq[k][1] + 8 + abq[k][1] / 16; }
  void abq_add(int k, bool s, bool g) {
    abq[k][0] += s, abq[k][1] += g;
    if (abq[k][0] + abq[k][1] >= 1u << 12) abq[k][0] >>= 1, abq[k][1] >>= 1;
  }
  U64 n_ab, n_abs, n_abhit;
  int abfit_a[NCH][NSUB];   // the subframe's subbands' search's ABITS (-1 none), and its fit's distance
  U64 abfit_d[NCH][NSUB];
  struct AbCache {          // a bit allocation search's, where PMODE's made it (its window, its result,
    int g, a0, a1, p, G, gc, G1, Gc;  // its ab_g1 and ab_gc)
    U64 gd;
  } abc[NCH][NSUB];
  U32 pv_n, pv_none;        // (code_pvq(): the predictors tried, those of which none fit)
  // (one where none is tried: X96 codes the subband too, where none would fit; a 96/24 stream's
  // other subbands fit seldom past the first 4, and trying more there takes long for little)
  // (code_pvq()'s predictors tried where few fit: `96-24.dts`'s core 1.0% smaller than by 4, about
  // 3% slower)
  static constexpr int PV_KLOW = 32;
  void pv_nofit() {
    pv_none++;
    if (++pv_n >= 1u << 16) pv_n >>= 1, pv_none >>= 1;
  }
  // (since format 194 code_pvq()'s searches made, those whose fit was the predictor coded, and the
  // searches left out since the last made: where fewer than an eighth of 4 or more fit it, the
  // search is left out but every 16th, as the DTS:X sample's are, none of whose 14 found it)
  U32 pvf_n, pvf_h, pvf_k;
  // (since format 212, where the search takes the first PV_KLOW alone, by subband: of its fits, how
  // many were found 16 or more down the order (pvd_far of pvd_n, halved at 256); where an eighth or
  // more of 8 or more were, the subband's search takes the first PV_KDEEP: in `ES 6.1 16bit.dts`'s
  // 16-bit decode, whose noise leaves most searches without a fit, 460 predictors that fit lay 32
  // to 512 down, 442 of them in subbands 20 to 27)
  U32 pvd_n[NSUB], pvd_far[NSUB];
  static constexpr int PV_KDEEP = 256;
  // (and until one has, the first fit looked for in the first PV_KCAP of the order alone: the DTS:X
  // sample's 4 searches found theirs 66 to 980 down, none of them the predictor coded; where the
  // searches find it, as on the decoded WAVs, the first's is near the order's start)
  static constexpr int PV_KCAP = 64;
  U32 pvr[2];               // (code_pvq2(): how often the two-stage search's first was the predictor, the nearest of all's)
  U64 n_pv, n_pvhit;        // (-s: the predictors, those first)
  // the same of the HF VQ groups' nearest entries (code_hfvq()): how often one was near, of how
  // many tries; the tries (to 2048); the vectors
  U32 hfr[2], hf_n;
  // (since format 208, of a decoded WAV's HF VQ vectors whose values its entries' decodes say, how
  // often the encoder chose each entry, halved as they reach 2^14 in all: code_hfvq())
  U32 hz_n[1024], hz_t;
  // (since format 209, a 16-bit decode's, where none decodes to them: the values' mean square from
  // the coded entry's decode, a running mean, each a 64th of it, and how many so far: code_hfvq())
  double hs_e2;
  U32 hs_n;
  U64 n_hfvq;
  S64 lpc[NCH][NSUB][4];   // the subframe's subbands' LPC (lpc4(): the encoder's ADPCM predictor is its search's, pvq_first())
  int lpg[NCH][NSUB];      // and its prediction gain in halvings
  int lpg4[NCH][NSUB];     // and in quarters of them
  U8 lrank[NCH][NSUB][VK_N];  // the subband's last rank of each kind (vqr's lh)
  KeyIx cand[4096];        // the candidates of a rank
  S64 pvqd[4096];          // (the ADPCM code book's distances: pvq_dists(); not on the stack, which a
                           // coroutine's yield copies, 64 KB at most: Lib3/coro3b.inc)
  // the LFE (64x) against the WAV's LFE channel (bind.lfe)
  int lfe_on;              // the subframe's LFE samples are coded against the audio's
  S64 lfe_g;               // the fixed filters' gain, Q15 (smp_start(): a DTS:X encoder's downmix's where so bound)
  int lfe_n;               // how many
  S64 lfe_n0;              // the first's place (its interpolation's 64 samples from 64 times it)
  S64 lfe_f[4 * NSSF][LFE_NF];  // each one's decimated samples around it (the last values after them: code_lfe()'s)
  S64 lfe_f3[4 * NSSF][LFE_N2];  // and the prototype's decimations by 32 around it (lfit3's, LFE_W2's)
  S64 lfe_past[LFE_NP];    // the last LFE values (times their steps; [0] the last)
  S64 lfe_p[4 * NSSF];     // and its prediction (the value times its step)
  int lfe_scl;             // their scale factor (the walk has it after them: coded with the first)
  // (since format 159 the LFE where it isn't against the audio's: its decoded values, newest first
  // (lfn_y), and a least squares fit of each by the LFN_N before it (lfn_v), forgetting by LFN_LAM
  // a sample, made again every 4th (lfn_learn()); its scale factor coded with its first value,
  // as against the audio's (lfn_scl, -1 none); since format 181 the fit's mean distance from the
  // value, in steps, from LFN_E0, each value a LFN_RE of the way (lfn_e): lfe_val_n()'s scale. Since
  // format 227 a second fit beside it, of the same, forgetting by LFN_LAM2 (lfn_R2, lfn_c2, lfn_v2),
  // and the value the two fits' weighed by the mean squares of their errors, each value LFN_RQ of the
  // way (lfn_q, made before the value goes into the sums), each fit's weight the other's mean over
  // the two's sum: lfn_pred())
  static constexpr int LFN_N = 8;
  // (LFN_LAM 0.99 before format 226, 0.983 before format 227)
  static constexpr double LFN_LAM = 0.995, LFN_LAM2 = 0.93, LFN_RQ = 0.15, LFN_RIDGE = 1e-6;
  static constexpr double LFN_E0 = 4.0, LFN_RE = 0.25, LFN_K = 0.6, LFN_S0 = 0.3;
  double lfn_y[LFN_N], lfn_R[LFN_N][LFN_N], lfn_c[LFN_N], lfn_v[LFN_N], lfn_e;
  double lfn_R2[LFN_N][LFN_N], lfn_c2[LFN_N], lfn_v2[LFN_N], lfn_q[2];
  U32 lfn_n;
  int lfn_scl;
  // (since format 220 the LFE's decoded values where it isn't bound, for subband 0's long fit: a
  // ring of the last NW_LFY, from nw_lfp; nw_lfn of them this subframe, the core's)
  static constexpr int NW_LFY = 64;
  static_assert(NW_LFS * (NW_NF - 1) < NW_LFY && (NW_LFY & (NW_LFY - 1)) == 0, "the LFE's values the fit takes in the ring");
  double nw_lfy[NW_LFY];
  U32 nw_lfp;
  int nw_lfn;
  void nw_lfe(double y) { nw_lfy[nw_lfp++ & (NW_LFY - 1)] = y, nw_lfn++; }
  // the fits' value of the next LFE sample
  double lfn_pred() const {
    double p = 0.0, p2 = 0.0;
    for (int k = 0; k < LFN_N; k++) p += lfn_v[k] * lfn_y[k];
    for (int k = 0; k < LFN_N; k++) p2 += lfn_v2[k] * lfn_y[k];
    const double a = lfn_q[1] + 1e-12, b = lfn_q[0] + 1e-12;
    return (a * p + b * p2) / (a + b);
  }
  // Since format 181 such an LFE value v (0..max - 1, 128 up) by sdn's decisions under outside
  // predictions, as scale_val_n() codes a scale factor: a logistic distribution's about mu (the
  // fit's value, 128 up, in steps) of scale LFN_K times lfn_e, at least LFN_S0; whether it is c, the
  // fit's value rounded (it the place before's value, P, as before: 1 + it), then its distance's
  // magnitude and sign, each the share of the values left. Without their WAVs the 12 streams 4042
  // bytes smaller (0.0071%: `dtswavsample16.wav` 2567, `padded.dts` 721, Fire 311, `chs/m.dtsc`
  // 216). On eight (`chs/m.dtsc`, Fire, `dtswavsample14.wav`, `s2h.dtsc`, `mid.dtsc`,
  // `ES_6.1_16bit.dtsc`, `dts_es.dtsc`, `open_bitrate.dtsc`) 1268 bytes smaller; of scale 0.7, 0.85
  // or 1.0 of the distance each value a 16th of the way, 1097, 1061 and 1019; 0.6 of it an 8th or
  // half of the way, 1212 and 1241; the fit of 12 or 16 values, 811 and 228; the scale by the
  // value's size too (0.02 or, at 0.5, 0.05 of it), 1042 and 876.
  template <class F, class V>
  S64 lfe_val_n(F& f, V& D, S64 v, int c, int max, double mu) {
    tcx X;
    f.make(D, X);
    f.select(X);
    const double s = LFN_K * lfn_e, is = 1.0 / (s > LFN_S0 ? s : LFN_S0);
    auto C = [&](int k) {  // (the mass of the values to k, all of it from max - 1)
      if (k < 0) return 0.0;
      if (k >= max - 1) return 1.0;
      const double z = ((double)k + 0.5 - mu) * is;
      return z >= 0.0 ? 1.0 - nw_tail(z) : nw_tail(-z);
    };
    // (C at c less 1, 2, 3, 4, 6, 10, .. 258, the lengths' lower edges, and at c plus 0, 1, 2, 3, 5,
    // 9, .. 257, their upper edges)
    static const int OL[11] = {1, 2, 3, 4, 6, 10, 18, 34, 66, 130, 258}, OU[11] = {0, 1, 2, 3, 5, 9, 17, 33, 65, 129, 257};
    double cl[11], cu[11];
    for (int k = 0; k < 11; k++) cl[k] = C(c - OL[k]), cu[k] = C(c + OU[k]);
    int pa[SN_N];
    for (int k = 0; k < SN_N; k++) pa[k] = -1;
    const double pc = cu[0] - cl[0];
    pa[HN_SAME] = B::q_op(pc, 1.0);
    f.prpa = pa;
    S64 out = c;
    if (!f.bit(HN_SAME, ENC && v == c)) {
      double r = 1.0 - pc;
      const double w[TC_SMALL] = {0.0, (cl[0] - cl[1]) + (cu[1] - cu[0]), (cl[1] - cl[2]) + (cu[2] - cu[1])};
      for (int j = 0; j < TC_SMALL; j++) pa[j] = B::q_op(w[j], r), r -= w[j];
      for (int j = 0; j < 8; j++) {  // (the length: magnitudes 2^j + 2 .. 2^(j+1) + 1)
        const double g = (cl[2 + j] - cl[3 + j]) + (cu[3 + j] - cu[2 + j]);
        pa[tc_node_len(j)] = B::q_op(g, r), r -= g;
      }
      const S64 d = ENC ? v - c : 0, m = f.code(X, d < 0 ? -d : d);
      if (m) {
        const S64 vn = c - m, vp = c + m;
        const bool cn = vn >= 0, cp = vp < max;
        if (cn != cp) out = cp ? vp : vn;
        else {
          const double qn = C((int)vn) - C((int)vn - 1), qp = C((int)vp) - C((int)vp - 1);
          pa[SN_SIGN] = B::q_op(qn, qn + qp);
          out = f.bit(SN_SIGN, ENC && d < 0) ? vn : vp;
        }
      }
    }
    f.prpa = nullptr;
    out = checked(out, 0, max - 1);
    const double e = (double)out - mu;
    lfn_e += ((e < 0.0 ? -e : e) - lfn_e) * LFN_RE;
    return out;
  }
  // the sample decoded as y: each fit's error at it into its mean square, it into both fits' sums
  // (then the values, by one), the fits again every 4th
  void lfn_learn(double y) {
    double p = 0.0, p2 = 0.0;
    for (int k = 0; k < LFN_N; k++) p += lfn_v[k] * lfn_y[k];
    for (int k = 0; k < LFN_N; k++) p2 += lfn_v2[k] * lfn_y[k];
    lfn_q[0] += ((y - p) * (y - p) - lfn_q[0]) * LFN_RQ, lfn_q[1] += ((y - p2) * (y - p2) - lfn_q[1]) * LFN_RQ;
    for (int i = 0; i < LFN_N; i++) {
      for (int k = 0; k <= i; k++) {
        lfn_R[i][k] = LFN_LAM * lfn_R[i][k] + lfn_y[i] * lfn_y[k];
        lfn_R2[i][k] = LFN_LAM2 * lfn_R2[i][k] + lfn_y[i] * lfn_y[k];
      }
      lfn_c[i] = LFN_LAM * lfn_c[i] + lfn_y[i] * y, lfn_c2[i] = LFN_LAM2 * lfn_c2[i] + lfn_y[i] * y;
    }
    for (int k = LFN_N - 1; k > 0; k--) lfn_y[k] = lfn_y[k - 1];
    lfn_y[0] = y;
    if (++lfn_n & 3) return;
    lfn_solve(lfn_R, lfn_c, lfn_v);
    lfn_solve(lfn_R2, lfn_c2, lfn_v2);
  }
  // (a fit by Cholesky's factors of its sums R and c, with a ridge of LFN_RIDGE of the mean
  // diagonal, into v; v as it was where a pivot isn't positive or the fit isn't finite)
  static void lfn_solve(const double (&R)[LFN_N][LFN_N], const double (&c)[LFN_N], double (&v)[LFN_N]) {
    double L[LFN_N][LFN_N], z[LFN_N], w[LFN_N], tr = 0.0;
    for (int i = 0; i < LFN_N; i++) tr += R[i][i];
    if (!(tr > 0.0)) return;
    const double d = tr / LFN_N * LFN_RIDGE;
    for (int i = 0; i < LFN_N; i++)
      for (int k = 0; k <= i; k++) {
        double a = R[i][k] + (i == k ? d : 0.0);
        for (int m = 0; m < k; m++) a -= L[i][m] * L[k][m];
        if (i > k) L[i][k] = a / L[k][k];
        else if (!(a > 0.0)) return;
        else L[i][i] = sqrt(a);
      }
    for (int i = 0; i < LFN_N; i++) {
      double a = c[i];
      for (int m = 0; m < i; m++) a -= L[i][m] * z[m];
      z[i] = a / L[i][i];
    }
    for (int i = LFN_N - 1; i >= 0; i--) {
      double a = z[i];
      for (int m = i + 1; m < LFN_N; m++) a -= L[m][i] * w[m];
      w[i] = a / L[i][i];
    }
    for (int i = 0; i < LFN_N; i++)
      if (!(fabs(w[i]) < 1e6)) return;
    for (int i = 0; i < LFN_N; i++) v[i] = w[i];
  }
  S64 lfe_st;              // its step
  int lfe_hm, lfe_lp;      // whether the last was the prediction (as hm), the last less its prediction (as lp)
  // (where a decoded WAV's: how often each of five was the LFE's scale factor, the predictions' RMS
  // rule's, FFmpeg's encoder's rule on their peak (its LFE's, calc_one_scale() at ABITS 11, of the
  // peak in its units, 128 times the decoder's), the least whose step puts the peak within 3/32 of
  // 127 (FfEnc::scale_within_peak()), the RMS rule's on LFE_W2D's predictions, and the one whose
  // lattice the WAV's LFE fits (lfe_lattice()), halved as they grow: before the scale factor the
  // fifth's predictions after the subframe's first have only predictions for the values before,
  // and its inversion of FFmpeg's interpolation makes their errors grow (by 2 to 4 times a value),
  // where LFE_W2D's don't)
  U16 lfs_w[5];
  S64 lfe_cn[128], lfe_cv[128];  // the decimations by 32 by place (m mod 128: m, the value)
  S32 lq1, lq2;            // the last two LFE indexes (as q1, q2, qs, miss)
  S8 lqs;
  U8 lmiss;
  LfeFit<LFE_NT> lfit;      // the correction without the last values
  LfeFit<LFE_NF> lfit2;     // and with them
  // the first by the decimations by 32 (those halfway between too, where the LFE's rate aliases
  // the filter's band), forgetting 1/2048 a subframe, not 1/32, refitted every 16th subframe
  // (lfe_nsf): the encoders' filter doesn't change, so over a long stream that one learns it far
  // better, over a short one the first, learning faster, is often the better (`s.2.dts`'s LFE
  // values 99.3% the prediction from 96.7%, its core 2.6% smaller); and the DTS-HD MA encoders'
  // filter as fitted to `s.2.dts`'s values, LFE_W2 (lfe_fixed()), the fourth, the better of all
  // where it is their filter, from a stream's start (`s.2.dts`'s LFE 3184 bytes to 223, its core
  // 3.0% smaller in all; FFmpeg's master_audio_7.1_24bit.dts's LFE 262 to 44, its core 5.9%, its
  // filter the same; `Master Audio 7.1.dts`'s, no linear filter of its WAV's, 0.4% bigger); and the
  // fifth the same of FFmpeg's decodes, its LFE interpolation undone (since format 135 exactly,
  // lfe_dec(), where the WAV is at the core's rate; else, and before, LFE_W2D, a fit of it), the
  // better from a decoded WAV's first values, which the fits haven't learned yet; and the sixth the
  // third's at each place of a frame's values apart (lfit4, by lfe_pl): `Master Audio 7.1.dts`'s
  // encoder decimates its LFE by another filter at each (once learned, the fits at each place make
  // 93% of its values, the best of the rest 30%), refitted only where the first five missed more
  // than a quarter of the values since the last refit (lfe_poor(): refitted every time, they'd cost
  // nearly as much as all the others); the third leaves out the values far from its prediction
  // (LfeFit's RJ: the Cymatics stream's LFE 659 bytes smaller, where the others gained nothing)
  static constexpr int LFE_PL = 16;  // (a frame's values: 8 a 512-sample frame's)
  LfeFit<LFE_N2, LFE_K2, 7, true> lfit3;
  LfeFit<LFE_N2, LFE_K2, 7> lfit4[LFE_PL];
  U32 lfe_nsf;
  U8 lfe_pn[LFE_PL];        // (whether lfit4's has taken values since its last refit)
  int lfe_pl[4 * NSSF];     // (each value's place in its frame)
  // (and each one's half a step up, rounded: a DTS:X stream's encoder rounded its LFE values up, to
  // the integer at or above, so that their prediction, the nearest, was half a step low: the third
  // fit's 50% of its loud LFE values, half a step up 81%)
  U32 lfh[24];              // how often each one's prediction was the value (halved as they grow)
  U32 lfw[10], lfwn;        // (the first five's since the last refit, and the values)
  // (and since format 123 the same by the class of the best's prediction, its sign and how many
  // steps it is from 0, under 4, 16, 32 or more: lfc, 16 a value, halved at LFC_N values of the
  // class, lfcn; and how often the best's and its class's best's have been the value lately, lsw,
  // halved at LSW_N values, lswn: the class's taken where it has been LSW_M more often. The
  // Cymatics stream's fits err by sign and size differently: its best was the value 85.2% of the
  // time, the classes' 88.6%; `Master Audio 7.1.dts`'s 89.2% and 89.3%, the others' the same)
  static constexpr int LFC_N = 32, LSW_N = 256, LSW_M = 4;
  U32 lfc[8][24], lfcn[8];
  U32 lsw[2], lswn;
  // (and since format 127 each of the twelve again, less its error as a linear function of it, a +
  // b x / 64 in steps, for each sign of it (lfl, a and b in 2^-16): least mean squares, normalized,
  // learning at 1/LFL_R from the values within 2 steps of it; the 24 taken as the twelve were,
  // those as they are first. The Cymatics stream's fits err by sign and size: their values are a
  // little more than 0.7% bigger than the predictions, those near 0 a sixth of a step less)
  static constexpr int LFL_R = 32, LFE_NC = 24;
  // (since format 236 the inversion's prediction, the fifth (lfe_dec()), where it is exact (a decoded
  // WAV's at the core's rate) and the step is LFE_T5 times the root of its errors' mean square or
  // more: lfe_e5, made from the values decoded, each a 16th of the way, an error at most 4 times the
  // root; -1 none yet)
  static constexpr double LFE_T5 = 5.0;
  double lfe_e5;
  // (and where the step is under that, by the bucket of its ratio to the root (under 1, 1.5, 2, 3,
  // 4 or 5), the guess the choice's or the inversion's weighed with it, 1/4, 1/2 or 3/4 of the way to
  // the inversion's: whichever has been right most often there lately (lfe_bc, the four's counts,
  // halved at LFE_BH), the weighed ones by more than 2; since format 247 the best of the
  // predictions but the inversion's four (by lfh), or it weighed with the inversion's 1 to 16 16ths
  // of the way, the weighed ones by any more: the choice there was the inversion's own more often
  // than not, which weighing with it left where it was. With their 24-bit decodes the LFE of
  // `dtswavsample14.wav` 91 bytes smaller, of `dtswavsample16.wav` 40, of `padded.dts` 35)
  static constexpr U32 LFE_BH = 1024;
  static constexpr int LFE_BL = 17;
  U32 lfe_bc[6][LFE_BL];
  // (the prediction p moved k 16ths of the way to the inversion's, p5)
  static S64 lfe_mix(S64 p, S64 p5, int k) { return (S64)(((S128)(16 - k) * p + (S128)k * p5) / 16); }
  // (since format 247) a decoded WAV's LFE where FFmpeg made it, by its float interpolation
  // (lfe_fir0_float()'s: ff_dca_lfe_fir_64 over 2^23, LFE_FIRB, as floats, lfx_c): that made again
  // sample for sample in the order of its sums the WAV's blocks have lately matched (lfx_o, by
  // lfx_run: FMA3's, SSE's and AVX's, C's, C's fused), each value's candidates are searched
  // (lfx_search()): FFmpeg's values (the index times the step, >> 27, of 24 bits) within lfx_k of
  // either inversion (lfx_base(): lfe_dec()'s, LFE_LSH, and one blind to an offset, LFE_LDH, which
  // errs less where the WAV is digitally silent) or within LFX_K3 of the prediction, whose block,
  // and the LFX_L after it with some continuation (each value after within lfx_k of either of its
  // own inversions, from those before it), are the WAV's exactly. lfx_k is LFX_K, or LFX_KW where
  // the inversions' squared error has lately been over LFX_ET (lfx_er: its mean, each a 16th of the
  // way, an error at most 8); a value's search checks at most LFX_B blocks (lfx_nb), and at most
  // lfx_tok's: LFX_TB a value, banked to LFX_TC (past them it has none: on `padded.dts`'s quiet
  // first and last tenths, where the least squares inversion errs by 4 to 6 RMS and the blind one
  // by 2 to 3, its checks 37% of those without, 17 bytes fewer). A value is searched where its
  // step is under LFX_TS times the root of the inversion's errors' mean square (lfe_e5: where it is
  // coarser the inversion is the index all but always) and its own block lies within the WAV
  // (outside it every block passes): lfx_gate(). Since format 248 a 16-bit decode's too, FFmpeg's
  // 16-bit samples the same value times 2^15 rounded to the nearest, ties to even, and clipped
  // (lrintf()'s): where the step is LFX_M16 units or more, the windows LFX_K16 times as wide (the
  // 16-bit LSB's units), the values after the subframe's last taken on its step too, and a value
  // searched for in vain hit-flagged by its bucket, as one not searched
  static constexpr int LFX_L = 4, LFX_T = 8, LFX_R = 32, LFX_C = 48, LFX_S = 8;
  static constexpr double LFX_K16 = 256.0;
  static constexpr S64 LFX_M16 = 64;
  static constexpr double LFX_K = 4.0, LFX_KW = 8.0, LFX_ET = 2.25, LFX_K3 = 2.0, LFX_TS = 16.0;
  static constexpr S64 LFX_B = 4096, LFX_TB = 128, LFX_TC = 65536;
  U8 lfx_run[4];
  int lfx_o;
  S64 lfx_tg[LFX_R];  // (lfx_base()'s by block: which, and its two inversions' parts)
  double lfx_bl[LFX_R], lfx_bd[LFX_R];
  S64 lfx_nb, lfx_tok, lfx_bud;
  float lfx_c[256];
  double lfx_el, lfx_ed, lfx_er, lfx_k;  // (the value's two inversions)
  S64 lfl[2][12][2];
  // X96's, where the frame has it and the WAV is at twice the core's rate: each bound channel's
  // 64-band analysis by block of the frame, and the core's decoded samples (X96's residuals are the
  // one less the other: model_x96.inc)
  int x96a;  // the frame's core pass keeps them
  int fb0;   // the subframe's first block in the frame
  S64 xa[NCH][NSUB96][128];
  S32 yc[NCH][NSUB][128];
  // Where X96 codes the core's subband too (residuals: from its X96START), the decode's value is the
  // core's plus X96's, each on its own lattice, and X96's step is like the core's (`96-24.dts`'s 0.3
  // to 0.7 of it in subbands 27-29, 0.9-2.1 in 30, 35-85 in 31, where its own decimation to 48 kHz
  // left the core little: its values there are 0.4 and 0.02 of the decode's): there the core's index
  // is the one whose value leaves the rest on X96's lattice (jx_search(), jx_fit()). From the frames
  // before: the lowest subband X96 codes (NSUB none yet); by subband, how often X96's step was
  // 2^(i/16 - 8) of the core's (jx_h, and their sum), and its vector's scale factor where it codes
  // the subband by its HF VQ (jx_hv); the core's values against the decode's (their products' sums:
  // the gain); the core subbands' steps, by subframe (0 none); the subframe's fit: 1 + X96's step's
  // place in jx_steps (0 none), else by each 16 samples, 1 + X96's vector's entry and its scale factor
  static constexpr S64 JX_LOW = 2458;  // (a gain under 0.6, in 2^-12: the core's values aren't the decode's)
  // Each counted as the stream goes, where the two differ (halved as they grow), by subband: how
  // often the decode's nearest index was the core's, and the fit's (jx_r); where the gain is under
  // JX_LOW, how often the scale factor was the audio's prediction, and the last one (jx_sr), and the
  // same of the ADPCM predictor, its search's first (jx_pr): the second taken where it has been
  // right more often, by a margin (jx_more())
  U32 jx_r[NSUB][2], jx_sr[NSUB][2], jx_pr[NSUB][2];
  // the same of the scale factor the fit's lattice says (jx_jr, against the prediction), and whether
  // X96 coded the subband by its vectors the last time
  U32 jx_jr[NSUB][2];
  U8 jx_wv[NCH][NSUB];
  int jx_lo;
  U32 jx_h[NSUB][256], jx_hn[NSUB], jx_hv[NSUB][256], jx_hvn[NSUB];
  U64 jx_hb[NSUB][4];  // (jx_h's bins that aren't 0, by bit)
  S128 jx_yw[NSUB], jx_ww[NSUB];
  S64 jx_cs[NSF][NCH][NSUB];
  int jx_k[NCH][NSUB], jx_vq[NCH][NSUB][NSMP / 16], jx_vs[NCH][NSUB][NSMP / 16];
  // Some decoded WAVs' bottom subband isn't the core's values there, but a filter of them (as if the
  // decode had been high-passed: `96-24.dts`'s, `ES 6.1 16bit.dts`'s): the decode less the core's
  // value, as the core's last 16 values, the decode's present one, its last 8 and its next 12 in the
  // subframe (0 past it) say it (least squares, LfeFit's: every channel's together, refitted each 64
  // samples; on `96-24.dts`'s, R^2 0.97; the next ones `ES 6.1 16bit.dts`'s core 2.1% smaller,
  // `96-24.dts`'s 0.3%, 4 of them 0.1%, 16 as 12); the decode less the fit's is the audio's value
  // where its index has been the core's more often than the decode's own, by a margin (b0r:
  // jx_tally()'s). Since format 203 the next 12 past the subframe too (the WAV's analysis there as
  // the subframe's own: b0nx, made for the subframe from b0nx_t - 1, as the fit first reaches past
  // it), and the present one where the channel takes its binding's second pair of gains (0
  // elsewhere): the decoder's synthesis and the analysis together make the decode the core's
  // values plus 7.0e-5 of them, 4.1e-5 of those 10 either side and less of the rest (FFmpeg's
  // decodes of `padded.dts` and `dtswavsample14.wav` alike), more than a step where the bottom
  // subband is loud and finely quantized, as in `padded.dts`'s frames 4000-6000 (its indexes there
  // missed 21-33% of the time); and the gains' 2^-15 too, where they switch (16 as 12, 53 bytes
  // bigger in all). Since format 247 its last 8 analyses are their differences from the decoded
  // values there (b0w less b0y), and each term is ridged by its own sum of squares (LfeFit's DG):
  // the decode less the core's value is mostly a fixed linear function of the values about it plus
  // an offset, FFmpeg's 24-bit decodes flooring their PCM by half an LSB (the bottom subband takes
  // its DC), which those differences say, but the mean's ridge (their squares 10^-8 to 10^-10
  // of the values') kept the fit from them: `dtswavsample14.wav`'s indexes there missed 6.4% of
  // the time where its steps were the LSB or more, in its quiet first 60%, where by least squares
  // on the same terms the fit lies 0.06 LSB RMS from the core's; its 24-bit decode 49.3% smaller,
  // `padded.dts`'s 4.9% (with the ridge the mean's 2^-40 instead 48.6% and 2.5%; the last 16 the
  // same and 0.02% bigger; forgetting by 2^-4 0.12% and 0.03% bigger, by 2^-6 the same and 0.26%)
  static constexpr int B0_F = 12;
  static constexpr int B0_N = 26 + B0_F;
  LfeFit<B0_N, -1, 5, false, true> b0fit;
  // Since format 204 subbands 1 to 3 the same way, by a fit of their own (b1fit: the channels' and
  // those subbands' together), of symmetric terms, the synthesis and the analysis being symmetric:
  // the decode's present value; the sums of its values 2, 4, ..., 12 either side (its last as the
  // subframe started, xprv; its next past the subframe as b0_next() makes them); the sums of the
  // bottom subband's 8 and 10 either side (1.7e-6 and 3.4e-7 of those, where it is loud, reach
  // subbands 1 and 2: in `padded.dts`'s frames 4000-6000 their indexes missed 1-4% of the time, the
  // fit's error there 0.017 steps RMS, 0.25 without those terms, by least squares on them); and the
  // second gains' term. Only where the value and a 32nd of the bottom subband's come to 4 steps or
  // more (else its part lies under a 20th of a step); taken where it has been the index more often
  // than the decode's own by 16 (b1r: by 4, FATE's X96 sample with its lossless WAV 11 bytes bigger)
  static constexpr int B1_B = 4, B1_N = 10;
  LfeFit<B1_N, -1> b1fit;
  U32 b1r[2], b1n;
  S64 xprv[NCH][B1_B][16];  // (the 16 values before the subframe of its subbands 0 to B1_B - 1, 0s none)
  S64 xs_t[NCH], xp_t[NCH];
  int xs_n[NCH], xp_n[NCH];
  S64 b0nx[NCH][B1_B][B0_F], b0nx_t[NCH];
  // (since format 204 the lookahead's analyses whole, every band the subframe's take, are the next
  // subframe's first where made the same way (lax: for the subframe from la_t - 1, la_v of them, by
  // the binding la_g, the rule la_p, la_n bands, the filters la_f, the WAV's last frame as vend_on
  // had it, la_e; the same values), so that a subframe takes 16 analyses again, not 28; and the
  // lookahead stops at the WAV's end (0s past it), whose continuation, fitted for each channel
  // there, took 1.4% of the instructions of FATE's XCH sample with its WAV, decompressing)
  alignas(32) S64 lax[NCH][B0_F][NSUB96];
  S64 la_t[NCH];
  int la_g[NCH], la_p[NCH], la_n[NCH], la_e[NCH], la_v[NCH];
  const S64* la_f[NCH];
  void b0_next(int ch) {
    if (b0nx_t[ch] == t0 + 1) return;
    b0nx_t[ch] = t0 + 1;
    const int up = bind.up, nb = x96a ? NSUB96 : NSUB, pcm = !ss_rule() && !x96a;
    const S64 o0 = 32 * up * t0 + bind.off;
    int k = 0;
    for (; k < B0_F; k++) {
      const S64 o = o0 + 32 * up * (S64)(nsmp + k);
      if ((U64)o > wav->nsamp) break;  // (past the WAV's end: 0s, as without the WAV)
      S64* const x = lax[ch][k];
      analyze_bound(*wav, gsel[ch] ? bind2 : bind, ch, o, fir, x, nb, pcm);
      for (int b = 0; b < B1_B; b++) b0nx[ch][b][k] = x[b];
    }
    la_v[ch] = k;
    for (; k < B0_F; k++)
      for (int b = 0; b < B1_B; b++) b0nx[ch][b][k] = 0;
    la_t[ch] = t0 + nsmp + 1, la_g[ch] = gsel[ch], la_p[ch] = pcm, la_n[ch] = nb, la_f[ch] = fir, la_e[ch] = vend_on;
  }
  // Where X96 codes the core's subbands too, the core's values against the decode's, by channel and
  // subband from JE_B0 up: a least squares fit of the core's decoded values on the 64-band
  // analysis's of the subband about each, 3 either side (je_feat()), the older forgotten. The
  // core's input was the 96 kHz audio decimated, so near its top the core has little of the
  // decode's values and those shaped: the fit's are within half a step of the core's 83.5% of the
  // time in `96-24.dts`'s subband 30, the decode's 62.5%, and its predictors' median rank by their
  // LPC is 7, by the decode's 1147. The subframes it has had (to 255); the last one's last 3
  // values and the block after them (je_hx, je_ht: the values before the subframe); how often the
  // decode's LPC's first was the predictor, and the fit's values' (je_pr)
  static constexpr int JE_B0 = NSUB - 8, JE_W = 3, JE_N = 2 * JE_W + 1, JE_MIN = 4;
  LfeFit<JE_N, -1> je_fit[NCH][NSUB - JE_B0];
  U8 je_n[NCH][NSUB - JE_B0];
  S64 je_hx[NCH][NSUB - JE_B0][JE_W], je_ht[NCH][NSUB - JE_B0];
  U32 je_pr[NSUB][2], je_qn[NSUB][2];  // (and of the samples, how many, and how many the fit's index was: halved as they grow)
  // subband b's features at block t of the frame, the subframe's blocks t0 to t1 - 1 (0 past them,
  // and before them where the last subframe wasn't the one before)
  void je_feat(int ch, int b, int t, int t0, int t1, S64* f) const {
    const int k = b - JE_B0;
    const bool hv = je_ht[ch][k] == tframe + t0;
    for (int o = -JE_W; o <= JE_W; o++) {
      const int u = t + o;
      f[o + JE_W] = u >= t0 && u < t1 ? xa[ch][b][u] : u < t0 && u >= t0 - JE_W && hv ? je_hx[ch][k][JE_W + u - t0] : 0;
    }
  }
  // whether the fit has had JE_MIN subframes of channel ch's subband b (where X96 is there)
  bool je_on(int ch, int b) const { return x96a && b >= JE_B0 && je_n[ch][b - JE_B0] >= JE_MIN; }
  // the fit's value of the subframe's sample j
  S64 je_one(int ch, int b, int j) const {
    S64 f[JE_N];
    je_feat(ch, b, fb0 + j, fb0, fb0 + nsmp, f);
    return je_fit[ch][b - JE_B0].predict(f);
  }
  // the LPC (lpc4()) of channel ch's subband b's last 4 decoded values and the fit's of the
  // subframe's (into al, its gain in halvings *g and quarters *g4; the fit's values into y)
  void je_lpc(int ch, int b, S64* al, int* g, int* g4, S64* y) const {
    S64 x[4 + NSMP];
    for (int k = 0; k < 4; k++) x[3 - k] = shl64(yh[ch][b][k], AQ_F);
    for (int j = 0; j < nsmp; j++) x[4 + j] = y[j] = je_one(ch, b, j);
    lpc4(x, 4 + nsmp, al, g, g4);
  }
  // the gains PMODE goes by (lpg4's, pmode_gain()'s) of the fit's values
  void je_gains(int ch, int b, int* g4, int* pg) {
    S64 y[NSMP], al[4], hd[4];
    int g;
    je_lpc(ch, b, al, &g, g4, y);
    const int k = *g4;
    if (k < 2 || k > 9) {
      *pg = k < 2 ? 0 : 9;
      return;
    }
    for (int i = 0; i < 4; i++) hd[i] = shl64(yh[ch][b][i], AQ_F);
    *pg = clip(pvq_gain4(pvq_first_of(al, this->pvqd), hd, y, nsmp) - 2, 1, 8);
  }
  // the subframe's core values decoded (yc): each X96-coded subband's fit again
  void je_learn(const CoreRec& r) {
    if (!x96a) return;
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bound[ch]) continue;
      for (int b = imax(jx_lo, JE_B0); b < r.nsubs[ch]; b++) {
        const int k = b - JE_B0;
        for (int j = 0; j < nsmp; j++) {
          S64 f[JE_N];
          je_feat(ch, b, fb0 + j, fb0, fb0 + nsmp, f);
          je_fit[ch][k].add(f, shl64(yc[ch][b][fb0 + j], AQ_F), (S64)1 << 22);
        }
        je_fit[ch][k].refit();
        je_n[ch][k] += je_n[ch][k] < 255;
        if (nsmp >= JE_W) {
          for (int i = 0; i < JE_W; i++) je_hx[ch][k][i] = xa[ch][b][fb0 + nsmp - JE_W + i];
          je_ht[ch][k] = tframe + fb0 + nsmp;
        }
      }
    }
  }
  S64 b0y[NCH][16], b0w[NCH][8];  // (2^-AQ_F; [0] the last)
  U32 b0r[2], b0n;
  U64 n_smp, n_hit, n_sf, n_sfhit;  // (-s: the samples, those the audio predicted; the same of the scale factors)
  U64 n_vq[VK_N], n_vqhit[VK_N];    // (and the ranks, those 0)
  // how often a subband sample's index wasn't the audio's, of how many (code_index()), by pm, hm, cb
  // (4 more where the fit of the core's values says another: code_q()) and nearness: in each cell
  // (nr, nl), and in each row (nl); in 256ths (HIT_ONE), a flag counted in the cells either side of
  // where its nearnesses lie. Halved as they pass their limits: a row's at 2^12 flags; a cell's
  // counts twice over, at 16 flags and at 2^18, its rate the geometric mean of the two, as the
  // encoder's arithmetic errs by more or less than the level says as the signal goes (format 71's
  // one count at 128: `s.2.dts`'s core 0.4% smaller than at 2^18, `96-24.dts`'s 0.1% bigger; with
  // both, at 64, those two 0.08% and 0.11% smaller still; at 16, with HIT_PRIOR 1 rather than 2,
  // FATE's samples 1.0-1.6% smaller, the 7-frame xll ones 0.3-0.7%, `s.2.dts`'s core 0.04%; since
  // format 106, with the calibration below, HIT_PRIOR 2 again: `s.2.dts`'s core 42 bytes smaller,
  // the short streams 8 bigger; at 3, 7 bytes bigger in all; the fast counts at 8 or 32 flags, or
  // the rows at 2^14, the short streams' and `s.2.dts`'s gains each the other's loss)
  static constexpr U32 HIT_ONE = 256, HIT_PRIOR = 2, HIT_LIMIT = 1u << 4, HIT_SLIMIT = 1u << 18, HIT_RLIMIT = 1u << 12;
  U32 hit_c[2][4][16][QB_N][QB_N][4], hit_r[2][4][16][QB_N][2];
  // (format 104) And then calibrated: by its miss probability's log2 (HAP_N bins, in halves until
  // format 107, one between two weighing on both by how near), the misses each bin's flags were
  // expected to make and those they made (2^26 a miss), its probability times their ratio ((made +
  // 2) / (expected + 2)); in two tables, one halved at 4 misses (expected and made; at 32 until
  // format 106: with HIT_PRIOR 2, at 16 the short streams 19 bytes smaller, at 8 45, at 4 54, at 2
  // the same), one at 4096, and of the fast one's, the slow one's and their mean (of the logs) the
  // one whose flags have cost the least so far (hap_k, 2^-16 bits): the cells' rates' geometric
  // mean, from counts that start empty, is not how often their flags miss (with the cap's fourth
  // bin, tc_fam.inc's, 12 bytes of it: the regression set 0.16% smaller, FATE's samples 0.4-1.8%,
  // the 7-frame xll ones 0.4-1.0%, `s.2.dts`'s core 0.10%, `dts_es.dts`'s 0.17% bigger; one table,
  // halved at 1024 misses, 0.08% smaller, by the cells' class of recent misses too 0.07%, by
  // quarters of a log2 0.07%). Since format 107 the bins are whole log2s, the fast table's prior 1
  // miss, and the tables the same for subbands with ADPCM prediction and without (by PMODE until
  // then): the short streams 22 bytes smaller, `s.2.dts`'s core 5; each alone 9-12 of it, the bins
  // by two log2s 17 bytes bigger than by one, the fast table's prior 1 alongside the rest 21
  // smaller
  static constexpr int HAP_N = 20;
  static constexpr U64 HAP_A = (U64)2 << 26, HAP_FAST = (U64)1 << 28, HAP_SLOW = (U64)1 << 38;
  U64 hap_e[2][HAP_N], hap_m[2][HAP_N];  // (the fast table and the slow one)
  S64 hap_k[3];
  // (format 108) And what is calibrated is the cells' rates mixed, not their mean: its log2 the sum
  // of the fast counts' rates' log2 (their mean's over the cells, by how near), the slow ones', the
  // rows' (their rates', by how near) and 1, each times a weight learned as the flags go (from 1/2,
  // 1/2, 0 and 0, by the gradient of the flag's cost, HMX_R of it), each weight the sum of one for
  // the mean's whole log2 and one for that in the subband (hmx_d, hmx_b; the X96 subbands' own),
  // no surer of a miss than 2^-0.05 nor of a hit than 2^-19: the regression set's short streams
  // 0.13% smaller, `s.2.dts`'s core 3 bytes bigger (with the weights for the log2 alone, 23 bytes
  // smaller in all, mixing the rates' logits 2, learning at 1/1000 or 1/500 21 and 12; with the
  // subband's alone 14 more, with both 37; the rows' rates 15 more; by the cells' class of recent
  // misses, 14 bigger; the cells where a channel coded before missed as an input too, 1 smaller;
  // at 1/1024, the short streams 13 smaller and `s.2.dts` 13 bigger; faster at a stream's start,
  // or slower, bigger; the calibration's tables' probabilities mixed in place of the cheaper's,
  // 171 bigger)
  static constexpr double HMX_R = 1.0 / 2048;
  double hmx_d[HAP_N][4], hmx_b[NSUB + NSUB96 + 1][HAP_N][4];
  // (format 109) A miss neither within HIT_NEAR of the audio's index nor alt (the audio's 4 or
  // more): by its distance past HIT_NEAR and its side, where so far such misses' distances would
  // have taken fewer bits than their magnitudes (fm_c: 2 for each bit of each one's length and 2
  // more, either way, halved past 2^16), else by its magnitude, as all were until then. Where a cut
  // stream's WAV ends, its last frame decoded alone (format 101), its far misses lie nearer the
  // audio's index than 0: `Master Audio 7.1.dts`'s core 2.0% smaller, `Master Audio 5.0
  // 96khz.dts`'s 1.8%, `mid.dtsc` 1.6%, `s2h.dtsc` 1.2%, the regression set's short streams 0.6%
  // (`s.2.dts`'s, uncut, the same); FATE's XXCH samples', where they don't, 18-76% bigger by
  // their distances alone, `open bitrate.dts`'s 11%. (The switch by core, X96 and the LFE apart,
  // the side as alt's or not, the last far miss's length as the length's context: within 2 bytes)
  U64 fm_c[2];
  // (format 80) An index's miss in the channels coded before, at the same subband's same sample:
  // where the WAV isn't what the encoder had, or a decoder's values aren't the core's, the channels
  // miss together (in 3 MB from `s.2.dts`'s middle, cut from it, a sample missed 0.11% of the time
  // where none had, 20% where one had, 85% where two; in a lossless WAV as it goes, the channels'
  // near ties, which the nearness has, 0.09% and 0.5%). So such a sample's hit flag has cells of its
  // own (the class cb + 8), counted always, and taken while they have coded those flags in fewer
  // bits than the others, by 4 bits and a 32nd (xm_loss); while they are, the others don't count
  // those flags: the short streams 0.2% smaller, `master_audio_7.1_24bit.dts`'s core 1.8%, the
  // 7-frame XLL samples with XCH and X96 2-3%, `s.2.dts`'s the same
  S64 xm_id[NSUB][NSMP];  // (the subframe each count is of)
  U8 xm_cnt[NSUB][NSMP];  // how many channels' indexes missed at subband b's sample j of the subframe so far
  S64 xm_loss[2];         // (those flags' costs, 2^-16 bits: by the others' cells, by their own; halved as they grow)
  // The encoder's arithmetic errs more in some subbands than in others, the same ones through a
  // stream (`s.2.dts`'s encoder's: those next to the multiples of 3 kHz, 15 and 16 most, then 23,
  // 24, 7 and 8, an index this near the boundary missing there 3 to 15 times as often as in
  // subband 5's; no direction to it): the nearness those counts are by (nl, its distance against
  // the level) is against the level times the subband's error's scale, which is learned as the
  // stream goes, in quarter doublings (from HC_S0, -9 before format 73: most streams' end up at -3
  // to -15, a decoded WAV's near -3; from 0, a short stream's were still on their way down at its
  // end, `s.2.dts`'s first 1.2 MB 0.3% bigger): a step up where the subband's misses since its
  // last step are more than those its cells expected by 1.25 times the root of those (once 2 or
  // more were), down where fewer by as much (to HC_MAX either way); both halved as those expected
  // pass 1024. After its first HC_K steps, by 2 times the root: a long stream's scales then stray
  // less (`s.2.dts`'s core 0.05% smaller after 16, the short streams the same; after 8, from -10,
  // 0.03% more). The core's subbands', then X96's. Where the WAV is at the core's rate, the core's
  // start where the lossless WAVs' end, on average (HC_B: `s.2.dts`'s, `Master Audio 7.1.dts`'s,
  // `master_audio_7.1_24bit.dts`'s and `3-1.dts`'s, three encoders': -4 to -8 next to the multiples
  // of 6 kHz, 7-8, 15-16 and 23-24, -12 to -16 elsewhere), and once the scale factor search's rule
  // holds (a decoded WAV's), from HC_S0 at the least (hc_dec): the short streams 0.1% smaller,
  // `master_audio_7.1_24bit.dts`'s core 0.7%, `3-1.dts`'s 0.5%, the 7-frame FATE samples, too short
  // for the rule, 2-4 bytes bigger
  static constexpr int HC_MAX = 32, HC_S0 = -10, HC_K = 8;
  // A decoded WAV's indexes miss by its own rounding, the same through the stream, more than by its
  // decoder's arithmetic, which errs by the level: their hit cells' nearness is against 2^DW_HC of
  // its LSBs (16-bit: 256 of the core's units) rather than against the level, under which its quiet
  // subbands' error scales ran down to -HC_MAX and stayed (a 16-bit decode's subbands 18-24, 2-3),
  // and the family's nearness (nl) against the level floored at 2^DW_NL (format 142: the 16-bit
  // decodes of FFmpeg's encodes 1.2-2.8% smaller, the 24-bit ones up to 4%; the scales then end
  // at -16 to 1)
  static constexpr int DW_HC = 21, DW_NL = 19;
  struct HitCal {
    S32 s;   // (the scale: 2^(s/4))
    U32 m;   // (the misses)
    U64 e;   // (those expected: the probabilities coded, in CO_ONE)
    U32 k;   // (its steps so far, to HC_K)
  };
  HitCal hcal[NSUB + NSUB96];
  int hc_dec;  // (whether the scales have been raised to HC_S0 at the least since ss_rule() first held)
  // unit u times hc's scale
  static S128 hc_unit(S128 u, int s) {
    static const int QM[4] = {128, 152, 181, 215};  // (2^(k/4), in 128ths)
    const int e = s >> 2;
    return (e >= 0 ? u << e : u >> -e) * QM[s & 3] >> 7;
  }
  // (the core's subbands' scales' mean, rounded)
  int hc_mean() const {
    int sm = 0;
    for (int k = 0; k < NSUB; k++) sm += hcal[k].s;
    return sm >= 0 ? (sm + NSUB / 2) / NSUB : -((-sm + NSUB / 2) / NSUB);
  }
  // (after a hit flag: hit, at probability pq of a miss)
  static void hc_learn(HitCal& hc, int hit, U32 pq) {
    hc.m += !hit, hc.e += pq;
    if (hc.e < 2 * (U64)CO_ONE) return;
    const S64 d = (S64)hc.m * CO_ONE - (S64)hc.e;  // ((d / CO_ONE)^2 > 1.25^2 e / CO_ONE)
    if (16 * (U128)((S128)d * d) > (hc.k < HC_K ? 25u : 64u) * (U128)hc.e * CO_ONE) {
      if (d > 0) hc.s += hc.s < HC_MAX;
      else hc.s -= hc.s > -HC_MAX;
      hc.m = 0, hc.e = 0;
      hc.k += hc.k < HC_K;
    } else if (hc.e > 1024 * (U64)CO_ONE) {
      hc.m >>= 1, hc.e >>= 1;
    }
  }

  // A lossless WAV's subband samples as the encoder's arithmetic makes them: its cosine modulation
  // runs through a 16-point FFT (subbands 2k and 31 - 2k its bin k), whose rounding errs by the
  // values on a bin's path, so most where the bin shares the most stages with bin 0 (subbands 0 and
  // 31, where the signal mostly is): bin 8 (subbands 15 and 16), then 4 and 12 (7, 8, 23, 24), then
  // 2, 6, 10 and 14 (3, 4, 11, 12, 19, 20, 27, 28); 72% of `s.2.dts`'s indexes' bytes are theirs.
  // Where the bottom subband has 90% of the level, the misses lie within a few 2^-23 of its value of
  // their boundary (subbands 1 to 4 within 1, 7 and 8 3 to 4, 23 and 24 6, 15 and 16 12), and part
  // of that is a bias: subband 7's lie 0 to 3 of them below it, 8's 0 to 4 above (none from the
  // other subbands, nor at other times: the noise is the rounding's). So a subband's value is taken
  // with m 2^-25 of the bottom subband's value added, m from -12 to 12: the m that has made the
  // audio's indexes clearly more often (by LK_H, the counts halved each LK_T samples whose index an m
  // could change), from where the encoders' are, the WAV at the core's rate (`s.2.dts`'s,
  // `Master Audio 7.1.dts`'s, `master_audio_7.1_24bit.dts`'s, `3-1.dts`'s, the same signs: subband 7's
  // -6 to -9, 8's 3 to 6, 15 and 16 -7 to 9), else from 0 (`s.2.dts`'s core 0.7% smaller, the
  // other lossless WAVs' 0.1-0.3%)
  static constexpr int LK_M = 12, LK_N = 2 * LK_M + 1, LK_H = 8, LK_T = 16384;
  S8 lk_c[NSUB];                     // (each subband's m)
  U32 lk_s[NSUB][LK_N], lk_t[NSUB];  // (each m's count of the indexes it made the audio's; how many counted)
  // (after an index v of subband b: x its value without the bias, x0 the bottom subband's, p its
  // prediction, ss, lo, hi requant()'s; qp, alt, dist requant()'s of the value with it)
  void bias_learn(int b, S64 x, S64 x0, S64 p, S64 ss, S64 lo, S64 hi, S64 v, S64 qp, S64 alt, S128 dist) {
    if (v != qp && v != alt) return;
    const S64 a0 = x0 < 0 ? -x0 : x0;
    if ((((S128)a0 * (2 * LK_M) << 22) >> 25) + ((S128)1 << 22) < dist) return;  // (no m makes another index)
    for (int m = -LK_M; m <= LK_M; m++) {
      S128 d;
      S64 o;
      lk_s[b][m + LK_M] += requant(x + rshift(x0 * m, 25) - p, ss, lo, hi, &d, &o) == v;
    }
    if (++lk_t[b] >= LK_T) {
      lk_t[b] >>= 1;
      for (int k = 0; k < LK_N; k++) lk_s[b][k] >>= 1;
    }
    int best = lk_c[b] + LK_M;
    for (int k = 0; k < LK_N; k++)
      if (lk_s[b][k] > lk_s[b][best] + LK_H || (lk_s[b][k] > lk_s[b][best] && k == LK_M)) best = k;
    lk_c[b] = (S8)(best - LK_M);
  }
  // The noise goes by the values on the subband's path: at sample j of channel ch, of the 16 bins'
  // energies (the squares of subbands 2k and 31 - 2k), the root of a fifth of the sum of all of them,
  // of those that share the bin's first FFT stage, its first two, its first three, and its own, into
  // plev (for the indexes' nearness, against the level of all of them: `s.2.dts`'s core 0.14%
  // smaller; weighted 1, 2, 4, 8 by stage 0.1% bigger, 1, 4, 16, 64 0.6%)
  // (since format 87 bin 0's in the stages it shares with the other even bins as hf_stair2() has
  // its bottom subband's value, the binade's: those stages' sums are its value's halves, quarters
  // and eighths, their rounding in units of its last place, where the first stage's, the FFT's
  // inputs, is the twiddled values': `s.2.dts`'s core 0.13% smaller, its even bins' subbands'
  // indexes; in the first stage too 0.1% less, the odd bins' bigger; each bin's own last stage by
  // its own binades, or the first stage's weight doubled or halved, bigger)
  void path_levels(int ch, int j) {
    U128 E[16], S1[2] = {0, 0}, S2[4] = {0, 0, 0, 0}, S3[8] = {0, 0, 0, 0, 0, 0, 0, 0}, T = 0;
    for (int k = 0; k < 16; k++) {
      const S64 a = X[ch][2 * k][j], c = X[ch][31 - 2 * k][j];
      E[k] = (U128)((S128)a * a) + (U128)((S128)c * c);
      T += E[k];
      if (!k) E[0] = hf_stair2(a) + (U128)((S128)c * c);
      S1[k & 1] += E[k], S2[k & 3] += E[k], S3[k & 7] += E[k];
    }
    for (int b = 0; b < NSUB; b++) {
      const int k = b & 1 ? (31 - b) / 2 : b / 2;
      plev[ch][b][j] = isqrt128((T + S1[k & 1] + S2[k & 3] + S3[k & 7] + E[k]) / 5);
    }
  }

  // A twin: a core channel bound to the same WAV channels by the same gains as an earlier one, or,
  // for a subframe, one whose analysis there is an earlier one's and not all 0 (dtwin_find()). The
  // encoder's input is the same for both, and so, nearly always, are its choices: each side field of
  // a twin's coded first as whether it's the earlier channel's (twin_flag()), an index as the earlier
  // one's where its step and prediction are the same (code_q()). (The 9 short samples with twins by
  // their binding 22% smaller, 12272 bytes to 9573: `cx_xbr_xxch_71_24_48_3840.dts` 4035 to 2734;
  // `master_audio_7.1_24bit.dts`, 4 of whose channels are the same for 8% of it, 1.7% smaller; a
  // silent subframe's channels as twins, `Master Audio 7.1.dts` 0.4% bigger.)
  int twin[NCH];   // (the earlier channel: -1 none)
  int dtwin[NCH];  // (else the subframe's: an earlier one of the pass whose analysis is this one's)
  // (since format 158 a channel the WAV doesn't bind, and the one before it in the pass: their
  // subframes' side fields' agreement, how many were the same of how many (twin_field()'s, where
  // 95% were, of 32 or more: stw_on), counted as each subframe ends; and the channel's scale
  // factors' and ABITS' counts, how often each was its last and how often its last moved as the
  // earlier channel's moved (code_scale(), model.inc's abits): that prediction first where it has
  // been the value more often by 4 and an 8th)
  U32 stw_n[NCH][2], sfx_n[NCH][2], abx_n[NCH][2];
  bool stw_on[NCH];
  U16 tw_n[6][2];  // (by field, twin_field()'s k: how often the twin's value wasn't (0) and was (1))
  // A lossless WAV's scale factors (code_scale()): the encoder's RMS rule (scale_pred_ms()) on the
  // values with the FFT's noise in them, its power at each sample SP_K of the bottom subband's
  // binade's (hf_stair2()) in the top subband, else SP_K2 (the HF VQ subbands 28-30) or SP_K3 (the
  // rest, by 2^((s - m) / 8), s the subband's index error scale and m the subbands' mean, hc_mean():
  // the scale says how far the WAV's path is from the encoder's there, and so its noise; the
  // regression set's 18 streams and `s.2.dts` 0.12% smaller, `s.2.dts`'s core 0.19%; at 2^-42,
  // SP_K3's best without it, by 2^((s - m) / 4) 0.15% bigger than by 2^((s - m) / 8), by
  // 2^(3 (s - m) / 16), 2^((s - m) / 12) or 2^((s - m) / 16) 0.01-0.03%; the HF VQ subbands by their
  // FFT partner's (31 - b) too 0.14%, the top subband by subband 0's 0.25%) of the square of the
  // subband's FFT path's level (path_levels()); their mean square taken as a normal variable, the
  // mean and variance theirs: each entry's cell's probability
  // (sf_post()). Where the likeliest's is under SP_PT, coded by rank, each "this one?" at its share
  // of what those before left, past SP_R as f_scl's difference from the likeliest (sf_post_code());
  // the share calibrated (since format 105): by rank (the first, the second, the rest) and SP_NB
  // buckets of its logit, -8 to 8 (24 until format 107, 6 bytes bigger; 8 as 12), its odds times
  // the bucket's hits made against those expected (the shares' sum) over its misses so (each with a
  // prior of 2), between its bucket's and the nearer neighbour's by how far it lies from its
  // bucket's middle, the counts halved past SP_LIM (where they had been mixed with the share at 16,
  // halved past 1023, which leaves the bucket's rate as its counts grow, not the share's own odds
  // within it: `s.2.dts`'s core 0.13% smaller, its scale factors 0.7%, the other streams within 3
  // bytes; without the neighbours 7 bytes less of it, halved past 1023 4 less, past 255 25 bytes
  // bigger; a prior of 1 or 4 as 2); surer than that, the RMS rule's hit flag
  // as before. And only where the stream's indexes have been the audio's at least SP_HPM thousandths
  // of the time, after SP_HN of them (sp_on()): the noise is the analysis's where the WAV is the
  // encoder's input to the bit, its indexes then the audio's 99.66-99.92% of the time (the lossless
  // WAVs' streams at hand), and a WAV that isn't (FATE's clipped decodes, 79-83%) or another
  // encoder's (FFmpeg's 7-frame DTS-HD MA samples, 97.5-99.2%) has noise of its own: without the
  // switch, their cores 1-7% bigger (the counts learning from nothing what f_scl's tuned hit flag
  // knows), FATE's XXCH samples 3.0-5.3%. `s.2.dts`'s core 5.7% smaller, its scale factors 24% (the
  // top subband's 12188 bytes to 9409, subbands 28-30's 4539 to 3275, the rest's 4042 to 3157; the
  // top subband's alone 2.9%; at the RMS rule's own noise there, 3/4 of 2^-40, `s.2.dts`'s first 3
  // MB and 3 MB of its middle 0.7% bigger than at 2.4 2^-40); the other lossless WAVs' 0.1-2.9%
  // (`mid.dtsc`'s most), the short samples' up to 2.3% bigger. Every scale factor this way, the
  // lossless WAVs' short streams 1.2-1.8% bigger; behind a switch by whether the likeliest or the
  // RMS rule's guess has been the encoder's more often, `s.2.dts`'s core 2.3% bigger; the noise's
  // power adapted to each stream (a step toward the likelier of 2^(1/4) times it and 2^(-1/4), by
  // how much), 12 bytes less in all; the switch at 99% the same in all, at 98% 23 bytes more
  static constexpr int SP_R = 6, SP_NB = 12, SP_W = 8, SP_LIM = 4095;
  static constexpr double SP_K = 2.4 / 1099511627776.0;   // (2.4 2^-40; 3 2^-40 0.4% bigger)
  static constexpr double SP_K2 = 1.0 / 8796093022208.0;  // (2^-43)
  static constexpr double SP_K3 = 1.0 / 17592186044416.0;  // (2^-44; 2^-43 0.01% bigger, 2^-45 0.05%)
  static constexpr double SP_PT = 0.999;
  // (the top subband's, subbands 28-30's, the rest's: by rank and bucket, the hits, the misses, the
  // hits expected and the misses so)
  double sp_x[3][3][SP_NB][4];
  // (a bucket's calibration: its hits made against expected over its misses so, with a prior of 2)
  static double sp_k(const double* x) { return (x[1] + 2.0) * (x[2] + 2.0) / ((x[0] + 2.0) * (x[3] + 2.0)); }
  static constexpr U64 SP_HN = 2560, SP_HPM = 995;  // (a 5.1 frame's indexes)
  bool sp_on() const { return n_smp >= SP_HN && n_hit * 1000 >= n_smp * SP_HPM; }
  double sp_t[SP_NB - 1];    // (the buckets' edges)
  S32 tw_pr[NCH][NSUB][8];  // (each channel's ADPCM predictions in the subsubframe, and its decoded
  S32 tw_y[NCH][NSUB][8];   // values: its twins' after it)
  U32 tw_t[2];  // (how often the audio's index was a twin's where the earlier channel's decoded value's
                // wasn't, and the other way around)
  int twin_of(int ch) const { return ch < NCH ? (twin[ch] >= 0 ? twin[ch] : dtwin[ch]) : -1; }
  // whether an unbound channel's subband's ABITS is 0 (z), by its last ABITS (k: none, 0, more)
  int nw_zflag(int k, int z) {
    U16* const n = nwz_n[k];
    U32 p = (U32)((U64)(2 * n[0] + 1) * CO_ONE / (2 * ((U64)n[0] + n[1]) + 2));
    p = p < 1 ? 1 : p > CO_ONE - 1 ? CO_ONE - 1 : p;
    const int bit = c->code_bit(p, z);
    if (++n[bit] >= 4096) n[0] >>= 1, n[1] >>= 1;
    return bit;
  }
  // whether v is the twin's value tv, at the field k's odds so far (v then tv)
  bool twin_flag(int k, S64& v, S64 tv) {
    U16* const n = tw_n[k];
    U32 p = (U32)((U64)(2 * n[0] + 1) * CO_ONE / (2 * ((U64)n[0] + n[1]) + 2));
    p = p < 1 ? 1 : p > CO_ONE - 1 ? CO_ONE - 1 : p;
    const int hit = c->code_bit(p, ENC && v == tv);
    if (++n[hit] >= 1024) n[0] >>= 1, n[1] >>= 1;
    if (hit) v = tv;
    return hit;
  }

  // FFmpeg's encoder's bit allocations for the core's frame r, its subframe s (ffenc.inc): where the
  // core's code books have been its, the frame as its are (one subframe of 16 blocks, at 32, 44.1 or
  // 48 kHz; to 6 channels, each a WAV channel as it is), from the WAV's 512 samples from o (where
  // its first block's analysis ends), and the 512 before them (FFmpeg's s32: 24 bits shifted up)
  bool ff_frame(const CoreRec& r, const CoreSub& s, S64 o) {
    ffl_ok = 0, ffr_ok = 0;
    if (!B::sel_ff || r.nsubfs != 1 || r.nblks != 15 || s.nssc != 2 || r.npchs > FfEnc::MAXC || bind.up != 1 || wav->dec != 1)
      return false;
    const int ri = r.sfreq == 13 ? 2 : r.sfreq == 8 ? 1 : r.sfreq == 3 ? 0 : -1;
    if (ri < 0) return false;
    for (int ch = 0; ch < r.npchs; ch++)
      if (bind.map[ch] < 0 || bind.map2[ch] >= 0 || bind.map[ch] >= wav->nch) return false;
    if (!ffe) {
      ffe = (FfEnc*)xmalloc(sizeof(FfEnc));
      ffe->init();
    }
    ffe->set(r.npchs, ri, 8 * (r.fsize + 1), r.lff != 0);
    const bool rd = wav->bps >= 3 && !(ffr_c[0] >= 64 && ffr_c[0] > 4 * (U64)ffr_c[1]);
    if (rd && !ffr) {
      ffr = (FfEnc*)xmalloc(sizeof(FfEnc));
      ffr->init();
    }
    if (rd) ffr->set(r.npchs, ri, 8 * (r.fsize + 1), r.lff != 0);
    wav->need(o - 512, o + 512);
    for (int ch = 0; ch < r.npchs; ch++) {
      S32 buf[1024];
      const S32* x = wav->span(bind.map[ch], o - 512, 1024, buf);
      for (int i = 0; i < 512; i++) ffe->hist[ch][i] = (S32)((U32)x[i] << 8), ffe->in[ch][i] = (S32)((U32)x[512 + i] << 8);
      for (int i = 0; rd && i < 1024; i++) {
        const S32 v = imin((S32)((((S64)x[i] + 128) >> 8) * 256), 0x7FFF00);  // (as 16 bits, clipped)
        (i < 512 ? ffr->hist[ch][i] : ffr->in[ch][i - 512]) = (S32)((U32)v << 8);
      }
    }
    ffe->frame();
    if (rd) ffr->transform(), ffr_ok = 1;
    ffl_ok = 0;
    if (r.lff == 2) {
      int nc = 0;
      for (int c = 0; c < wav->nch && nc < 2; c++) {
        bool used = false;
        for (int ch = 0; ch < r.npchs; ch++) used |= bind.map[ch] == c;
        if (used) continue;
        S32 b1[512], b2[512], b3[512], hl[512], lx[512];
        const S32* const x = wav->span(c, o, 512, b1);
        const S32* const h0 = wav->span(wav->nch - 1, o - 513, 512, b2);
        const S32* const h1 = wav->span(c, o - 512, 512, b3);
        for (int i = 0; i < 512; i++) lx[i] = (S32)((U32)x[i] << 8);
        for (int k = 0; k < 2; k++) {
          for (int i = 0; i < 512; i++) hl[i] = (S32)((U32)(k ? h1 : h0)[i] << 8);
          if (!k) hl[0] = 0;  // (input[-1]: the memory before the frame's buffer, as 0)
          FfEnc::lfe_down(hl, lx, ffl[2 * nc + k]);
          ffl_v[2 * nc + k] = 1;
        }
        nc++;
      }
      for (int k = 2 * nc; k < FFL_N; k++) ffl_v[k] = 0;
      ffl_ok = nc > 0;
    }
    return true;
  }
  // the quantization of FFmpeg's LFE values at scale factor sf (its LFE's ABITS 11's step): q, or
  // false where its exponent is out of range
  static bool ffl_quant(int sf, FfSoft& q) {
    const int ns = sf & 127, e = FE_SF_INV[ns].e + FE_STEP_INV[11].e - 17;
    if (e < 1 || e > 30) return false;
    q = FfSoft{fe_mul32(FE_SF_INV[ns].m, FE_STEP_INV[11].m), e};
    return true;
  }
  // (each candidate's values against the subframe's s, at its scale factor sf: after the walk has
  // them all)
  void ffl_tally(const CoreSub& s, int sf) {
    FfSoft q;
    if (!ffl_ok || !ffl_quant(sf, q)) return;
    for (int i = 0; i < 8; i++) {
      for (int k = 0; k < FFL_N; k++) ffl_h[k] += ffl_v[k] && (S8)(fe_quant(ffl[k][i], q) & 0xff) == s.lfe[i];
      ffl_n++;
    }
    if (ffl_n >= 1u << 16) {
      ffl_n >>= 1;
      for (int k = 0; k < FFL_N; k++) ffl_h[k] >>= 1;
    }
  }
  // channel ch's subband b's ABITS v (in lo..hi) against FFmpeg's encoder's made again: whether it
  // is that, by how near its SNR lies the nearer end of its range, else whether the ABITS across
  // that end; false where neither (the family codes it then, as any)
  bool ff_abits(int ch, int b, S64& v, S64 lo, S64 hi) {
    int dir;
    const int ga = ffe->abits[ch][b], mb = ffe->margin(ch, b, &dir), al = ffe->lattice(ch, b);
    const int lc = !al ? 0 : al == ga ? 1 : al == ga + 1 ? 2 : al == ga - 1 ? 3 : 0;
    if (ga < lo || ga > hi) return false;
    n_ff++;
    if (ff_flag(ffn[ga >= 8][mb][lc][dir > 0], v, ga)) return n_ffhit++, true;
    const int g2 = lc == 2 ? ga + 1 : lc == 3 ? ga - 1 : ga + dir;
    return g2 >= lo && g2 <= hi && ff_flag(ffd[mb][lc], v, g2);
  }
  // whether v is tv, by the counts n (of not, of so), v then tv
  bool ff_flag(U16* n, S64& v, S64 tv) {
    U32 p = (U32)((U64)(2 * n[0] + 1) * CO_ONE / (2 * ((U64)n[0] + n[1]) + 2));
    p = p < 1 ? 1 : p > CO_ONE - 1 ? CO_ONE - 1 : p;
    const int hit = c->code_bit(p, ENC && v == tv);
    if (++n[hit] >= 4096) n[0] >>= 1, n[1] >>= 1;
    if (hit) v = tv;
    return hit;
  }

  void smp_start(WavIn* w, const Bind& b) {
    wav = w;
    bind = bind2 = b;
    for (int ch = 0; ch < NCH; ch++) {
      if (b.alt[ch]) bind2.p1[ch] = b.pa1[ch], bind2.p2[ch] = b.pa2[ch];
      gsel[ch] = 0, gsc[ch] = 0, gh[ch][0] = gh[ch][1] = 0;
      twin[ch] = -1;
      for (int e = 0; e < ch && twin[ch] < 0 && b.map[ch] >= 0 && !b.alt[ch]; e++)
        if (b.map[e] == b.map[ch] && b.map2[e] == b.map2[ch] && b.g1[e] == b.g1[ch] && b.g2[e] == b.g2[ch] && b.p1[e] == b.p1[ch] &&
            b.p2[e] == b.p2[ch] && !b.alt[e])
          twin[ch] = e;
    }
    // (the run's coroutine is on zeroed pages, made for it: what starts at 0 is left untouched here,
    // its pages not made for nothing; a run with its WAV leaves most of those of the no-WAV state so)
    for (int k = 0; k < 6; k++) tw_n[k][0] = 1, tw_n[k][1] = 7;
    ffe_ok = 0, n_ff = n_ffhit = 0;
    ffr_ok = 0, ffr_c[0] = ffr_c[1] = 0, ffr_l[0] = ffr_l[1] = 0;
    abk[0] = abk[1] = ab_ex[0] = ab_ex[1] = 0, ab_g1 = ab_gc = 0;
    for (int k = 0; k < 4; k++) abq[k][0] = abq[k][1] = 0;
    ab2[0] = ab2[1] = 0;
    for (int c = 0; c < NCH; c++) dv_n[c] = -1.0;
    lfn_n = 0, lfn_scl = -1, lfn_e = LFN_E0;
    memset(nw_lfy, 0, sizeof nw_lfy), nw_lfp = 0, nw_lfn = 0;
    nw_gs = nw_gn = 0.0, nw_bi = nw_bn = 0.0;
    nw_ln = 0.0, nw_l0 = 0, nw_l1 = NW_HB - 1;
    memset(nw_pf, -1, sizeof nw_pf);
    for (int k = 0; k < NW_PA; k++) nw_pc[k].p1 = NW_PH - 1;
    memset(nw_bh, -1, sizeof nw_bh);
    nw_ci = nw_cn = nw_cgs = nw_cgn = 0.0;
    for (int k = 0; k < 3; k++) nwz_n[k][0] = 32, nwz_n[k][1] = 1;
    nwd_n[0] = nwd_n[1] = 0, nwg_p[0] = nwg_p[1] = 0;
    am_m[0].start(0), am_m[1].start(1), am_al = 0.5;
    for (int c = 0; c < NCH; c++)
      for (int k = 0; k < NSUB; k++) nw_ba[c][k] = nw_bb[c][k] = nw_bs[c][k] = nw_bf[c][k] = 1.0;
    for (int c = 0; c < NCH; c++) nw_bw[c] = 0.0, nw_lsc[c] = NW_LS, nw_hl[c] = nw_hd[c] = nw_hz[c] = nw_hc[c] = nw_h3[c] = nw_hy[c] = 0.0;
    for (int c = 0; c < NCH; c++) {
      for (int k = 0; k < 4 * 8; k++) nw_lj[c][k >> 3][k & 7] = 1.0;
      for (int k = 0; k < 16; k++) nw_la[c][k] = 1.0;
      for (int k = 0; k < 4; k++) nw_ck[c][k][0] = NW_KC0, nw_ck[c][k][1] = 0.0;
      for (int k = 0; k < NSUB * 8; k++) nw_ls[c][k >> 3][k & 7] = 1.0;
      nw_zc[c] = 1.0;
      for (int k = 0; k < 9; k++) nw_za[c][k] = 1.0;
      for (int k = 0; k < NSUB; k++) nw_dk[c][k] = nw_dq[c][k] = 0.0;
      for (int k = 0; k < 36; k++) nw_qb[c][k] = 0.0;
    }
    for (int c = 0; c < NCH; c++)
      for (int k = 0; k < NSUB; k++)
        for (int i = 0; i < 8; i++) nw_z[c][k][i] = 1.0;
    hv_reset();
    dpl_mx.init(dpl_w, dpl_wn);
    for (int i = 0; i < 14; i++) dpl_mx.set_w0(i, 21 << (CM_WBITS - 8));
    dpl_mx.set_w0(14, 0);
    for (int i = 0; i < 2; i++) dpl_ap[i].init(dpl_ae[i], DPL_AQ);
    for (int i = 0; i < 2; i++) hv_ap[i].init(hv_ae[i], HV_AQ);
    for (int c = 0; c < NCH; c++)
      for (int k = 0; k < NSUB; k++) dv_le[c][k] = -1.0;
    qff_c[0] = qff_c[1] = qff_n[0] = qff_n[1] = 0;
    ffl_ok = ffl_use = 0, ffl_n = 0;
    // (since format 140 the two fixed filters' predictions, LFE_W2's and LFE_W2D's, times the DTS:X
    // encoders' downmix gain, 23170/32768, where the binding mixes two WAV channels with a gain before
    // the mix, as Call::pick_level() takes for their sign: the Cymatics stream's LFE runs at 0.69-0.70
    // of LFE_W2's where it is loud, as the core's channels do at 0.707092 of the WAV's, and those two
    // predictions were the value 43% of the time, in its silences; its LFE 1.4% smaller, its core
    // 0.19%, at 0.695 a little less. Its filter is not quite theirs, though: that gain falls to
    // 0.50-0.61 over frames 7000-13000. The fits' errors learnt from larger misses too, up to a
    // quarter of the prediction, so that theirs would learn the gain: its LFE 3.6% bigger)
    lfe_g = BIND_Q15;
    for (int ch = 0; ch < NCH; ch++)
      if (b.map[ch] >= 0 && b.map2[ch] >= 0 && (b.p1[ch] != BIND_Q15 || b.p2[ch] != BIND_Q15 || b.alt[ch])) lfe_g = 23170;
    for (int k = 0; k < FFL_N; k++) ffl_h[k] = 0, ffl_v[k] = 0;
    for (int m = 0; m < FfEnc::NMG; m++)
      for (int c = 0; c < 4; c++) {
        for (int g = 0; g < 2; g++)
          for (int d = 0; d < 2; d++) ffn[g][m][c][d][0] = 1, ffn[g][m][c][d][1] = 7;
        ffd[m][c][0] = 1, ffd[m][c][1] = 7;
      }
    tw_t[0] = tw_t[1] = 0;
    for (int k = 1; k < SP_NB; k++) {  // (det_exp_neg(): the same everywhere)
      const double z = -8.0 + 16.0 * k / SP_NB;
      sp_t[k - 1] = z < 0 ? det_exp_neg(z) / (1.0 + det_exp_neg(z)) : 1.0 / (1.0 + det_exp_neg(-z));
    }
    tnext = 0;
    memcpy(hgw, HF_GW, sizeof hgw);
    memcpy(hge, HF_GE, sizeof hge);
    for (int g = 0; g < 32; g++) hg_dist(g);
    hg_n = 0;
    static const S8 HC_B[NSUB] = {-12, -14, -15, -14, -13, -16, -15, -8, -7, -14, -15, -12, -12, -14, -13, -4,
                                  -4,  -12, -13, -9,  -11, -14, -12, -6, -7, -12, -13, -9,  -10, -10, -10, -10};
    for (int k = 0; k < NSUB + NSUB96; k++) hcal[k].s = k < NSUB && b.up == 1 ? HC_B[k] : HC_S0;
    hc_dec = 0;
    hpd_on = 0;
    static const S8 LK0[NSUB] = {0, 0, 0, -1, 1, 0, 0, -7, 5, 0, 0, 0, 0, 0, 0, -4, 4, 0, 0, 0, 0, 0, 0, -1, 2};
    for (int k = 0; k < NSUB; k++) lk_c[k] = b.up == 1 ? LK0[k] : 0;
    for (int i = 0; i < 128; i++) lfe_cn[i] = -1;
    lfe_nsf = 0;
    lfe_lp = 9;
    lfe_e5 = -1.0;
    memset(lfe_bc, 0, sizeof lfe_bc);
    memset(lfx_run, 0, sizeof lfx_run);
    lfx_o = -1;
    lfx_nb = 0, lfx_tok = LFX_TC, lfx_bud = LFX_B;
    lfx_el = lfx_ed = lfx_er = 0.0, lfx_k = LFX_K;
    for (int k = 0; k < LFX_R; k++) lfx_tg[k] = -((S64)1 << 62);
    memcpy(lfx_c, LFE_FIRB, sizeof lfx_c);
    lfs_w[0] = lfs_w[1] = lfs_w[2] = lfs_w[3] = lfs_w[4] = 0;
    jx_lo = NSUB;
    for (int ch = 0; ch < NCH; ch++)
      for (int k = 0; k < NSUB - JE_B0; k++) je_n[ch][k] = 0, je_ht[ch][k] = -1;
  }
  // the LFE's decimated sample n (64x: its window ends at 64 n + the offset)
  S64 lfe_d(S64 n) { return lfe_d2(2 * n); }
  // the prototype's decimation by 32 whose window ends at 32 m + the offset (m even: the LFE's own)
  S64 lfe_d2(S64 m) {
    const int i = (int)(m & 127);
    if (lfe_cn[i] != m) lfe_cn[i] = m, lfe_cv[i] = lfe_decim(*wav, bind.lfe, 32 * bind.up * m + bind.off, bind.up);
    return lfe_cv[i];
  }
  // a core frame not coded as records (kept as bytes): its blocks go by
  void skip_blocks(int n) { tnext += n; }
  // whether block t's analysis window lies past the WAV's end by more than WAV_PAST samples (at the
  // core's rate), and the continuation there isn't the encoder's input: a stream cut from a longer
  // one ends with its WAV, but its last frame, 512 samples ahead, has the audio that went on, which
  // no continuation makes; there an index is coded without the audio (past_on, a bit, as smp_subframe()
  // finds the continuation making fewer than half of those indexes)
  // (past vend_e, while the frames before a cut stream's last take the continuation from there:
  // VEND_PAST, the one that makes the frames before most of their indexes; 128 to 384 tried)
  static constexpr int VEND_PAST = 256;
  bool past_far(S64 t) const {
    return wav && 32 * bind.up * t + bind.off - (vend_on ? vend_e : (S64)wav->nsamp) > (vend_on ? VEND_PAST : WAV_PAST) * bind.up;
  }
  bool past_end(S64 t) const { return (vend_on ? vend_past : past_on) && past_far(t); }
  // every channel but the LFE's samples from vend_e to the WAV's end: the continuation from vend_e
  // (on), or their own again (the continuation of the WAV's end fitted before, on its own samples)
  void vend_swap(bool on) {
    WavIn& w = *wav;
    const S64 n = (S64)w.nsamp - vend_e;
    if (on) {
      for (int c = 0; w.ext && c < w.nch; c++)
        if (w.ext_done[c] < 0) w.ext_more(c, 0);
      vend_buf = (S32*)xmalloc(sizeof(S32) * (size_t)(w.nch * n));
      S32* const run = (S32*)xmalloc(sizeof(S32) * (size_t)n);
      for (int c = 0; c < w.nch; c++) {
        S32* const sv = vend_buf + (size_t)c * n;
        for (S64 k = 0; k < n; k++) sv[k] = w.ring[c][(vend_e + k) & (WAV_WIN - 1)];
        if (c == bind.lfe) continue;
        S64 q[WAV_LPC + 1], qa;
        wav_fit(w, c, vend_e, q, qa);
        wav_run(w, c, vend_e, q, qa, run, (int)n);
        for (S64 k = 0; k < n; k++) w.ring[c][(vend_e + k) & (WAV_WIN - 1)] = run[k];
      }
      free(run);
      vend_ag = w.ana_got, w.ana_got = imin64(w.ana_got, vend_e);
    } else {
      for (int c = 0; c < w.nch; c++)
        for (S64 k = 0; k < n; k++) w.ring[c][(vend_e + k) & (WAV_WIN - 1)] = vend_buf[(size_t)c * n + k];
      free(vend_buf);
      vend_buf = nullptr;
      w.ana_got = vend_ag;
    }
    vend_on = on;
  }
  // (c) of the subframe's samples j0 on, those of its bound channels' subbands that neither predict
  // nor are VQ ones whose index the analysis makes (as ext_hits())
  int vend_hits(const CoreRec& r, const CoreSub& s, S64 o0, int j0, int* hp = nullptr, int* np = nullptr) {
    int h = 0;
    S64 x[64];
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bind.bound(ch, wav->nch)) continue;
      for (int j = j0; j < nsmp; j++) {
        analyze_bound(*wav, gsel[ch] ? bind2 : bind, ch, o0 + 32 * bind.up * j, fir, x, x96a ? NSUB96 : NSUB, !ss_rule() && !x96a);
        for (int b = 0; b < r.nvqsub[ch]; b++) {
          const int a = s.abits[ch][b];
          if (!a || s.pmode[ch][b]) continue;
          S64 qlo, qhi, alt;
          S128 dist;
          quant_range(r, ch, a, qlo, qhi);
          const int hit = requant(x[b], step_scale(r, s, ch, b, j >> 3), qlo, qhi, &dist, &alt) == s.q[ch][b][j];
          h += hit;
          if (hp && past_far(t0 + j)) *hp += hit, ++*np;
        }
      }
    }
    return h;
  }

  // --- the subframe's audio --------------------------------------------------------------------------

  // which of its pairs of gains before the mix mixed channel ch's subframe takes: the other, where
  // it has made more of the channel's indexes lately (the difference, a quarter of it gone each
  // subframe, past 1). (A DTS:X encoder put its sides into the core's surrounds times 32767/32768,
  // rounded: the Cymatics stream's. Where the sides are under 2^14 that is them as they are, and
  // a binding by a stretch of those can't tell the two apart: the stream's frames 3000-5999,
  // bound by their quiet start, take 1, and this the other from their 22nd frame: 10611 bytes,
  // 21449 in format 121)
  void gain_pick(int ch) {
    gsc[ch] += (S32)gh[ch][1] - (S32)gh[ch][0] - gsc[ch] / 4;
    if (gsc[ch] > 1) gsel[ch] ^= 1, gsc[ch] = 0;
    gh[ch][0] = gh[ch][1] = 0;
  }
  // the subframe sf of the frame c starts (its SSC known): the audio's subband samples of its bound
  // channels, and their subbands' energy and how it goes
  void smp_subframe(const CoreRec& r, int sf) {
    const CoreSub& s = r.sub[sf];
    if (!r.xpass) nw_lfn = 0;
    memset(nw_e0, 0, sizeof nw_e0), memset(sfl_cv, 0, sizeof sfl_cv);
    nwd_n[0] = nwd_n[1] = 0;
    level_start(r.xpass ? 1 : 0);
    t0 = tframe + r.nblk;
    fb0 = r.nblk;
    if (++r16_sf == 0) memset(r16_at, 0, sizeof r16_at), r16_sf = 1;  // (r16_get()'s analyses made anew)
    nsmp = s.nssc * 8;
    if (!r.xpass) {  // (since format 224 the frame's core values and scale factors for the extension pass)
      if (!sf) memset(nw_fok, 1, sizeof nw_fok), memcpy(nw_hs0, hist.scale, sizeof nw_hs0);
      nw_nt = r.nblk + nsmp;
    }
    nw_sf = sf;
    // (as the header says: whether X96 is there comes after the core's subframes)
    if (!r.xpass) x96a = r.ext && r.ext_id == EXT_X96 && bind.up == 2 && wav && wav->ok;
    if (x96a) jx_steps.make();
    if (x96a) memset(jx_cs[sf], 0, sizeof jx_cs[sf]);
    fir = r.filts ? FIR_PERFECT : FIR_NONPERFECT;
    for (int ch = 0; ch < NCH; ch++) bound[ch] = 0, dtwin[ch] = -1;
    lfe_on = 0;
    if (!r.xpass) ffl_ok = ffl_use = 0;
    if (!wav || !wav->ok) return;
    const int up = bind.up;
    const S64 o0 = 32 * up * t0 + bind.off, hs = o0 + 32 * up * (S64)(nsmp - 1);
    S64 lo = o0 - 512 * up, hi = hs;
    // the LFE (64x only), its samples' windows and the correction's around them
    const S64 n0 = t0 / 2;
    lfe_n0 = n0;
    if (r.lff == 2 && !r.xpass && bind.lfe >= 0 && bind.lfe < wav->nch) {
      lfe_on = 1;
      lfe_n = 2 * r.lff * s.nssc;
      lo = imin(lo, 64 * up * (n0 - LFE_K) + bind.off - 544 * up);
      hi = imax(hi, 64 * up * (n0 + lfe_n - 1 + LFE_K) + bind.off + 32 * up);
    }
    wav->need(lo, hi);
    wav->need(lo, hs + 32 * up * (S64)B0_F);  // (b0_next()'s: whatever the rules, as the LFE's below)
    // (lfe_dec()'s, to its last value's, whether it is taken or not: the WAV read the same at both
    // ends whatever the rules (the binding's first pass reads on at the coding end); since format
    // 247 lfx_search()'s, LFX_L values on)
    if (lfe_on && up == 1) wav->need(lo, 64 * (n0 + lfe_n + 7 + LFX_L) + bind.off);
    if (!r.xpass && !sf) ffe_ok = ff_frame(r, s, 32 * (S64)t0 + bind.off);
    // (where the analysis first reaches into the WAV's last frame (of the core's frame's length), but
    // not past its end: a cut stream's WAV whose last frame a decoder made from that frame's own
    // subband samples alone, its synthesis without the frames before (FFmpeg's, where the lossless
    // extension ends before the core does), lacks what those frames' samples add there, and nothing
    // there says what that was; so the frames before take the continuation from that frame's start
    // instead (each channel but the LFE, whose decoding has no such gap) where it makes more of the
    // subframe's indexes, a bit, and code without the audio their samples whose windows lie past
    // that by more than VEND_PAST where the continuation makes fewer than half of those, a second
    // bit; the WAV's own again where the analysis reaches past its end. Since format 101: 3 MB of
    // `s.2.dts`'s middle 8.4% smaller, FATE's `Master Audio 5.0 96khz.dts` 5.0%, `Master Audio
    // 7.1.dts` 2.9%; with that frame as the decoder made it going on (a bound) 28%; the last frame
    // taking the continuation too, bigger)
    const S64 fr = 32 * (S64)up * (r.nblks + 1), ve = (S64)wav->nsamp - fr;
    if (!vend_set && hs > ve && hs <= (S64)wav->nsamp && ve >= fr && fr <= WAV_EXT) {
      vend_set = 1;
      wav->need(lo, (S64)wav->nsamp);
      if (wav->got == wav->nsamp) {
        vend_e = ve;
        int m = 0, hp = 0, np = 0;
        if (ENC) {
          const int j0 = (int)clip((ve - o0) / (32 * (S64)up) + 1, 0, nsmp);
          const int h0 = vend_hits(r, s, o0, j0);
          vend_swap(true);
          m = vend_hits(r, s, o0, j0, &hp, &np) > h0;
          if (!m) vend_swap(false);
        }
        if (c->code_bit(CO_ONE / 2, m) && !vend_on) vend_swap(true);
        if (vend_on) vend_past = c->code_bit(CO_ONE / 2, ENC && 2 * hp < np);
      }
    }
    if (vend_on && hs > (S64)wav->nsamp) vend_swap(false);
    // (past the WAV's end, its continuation: from where the subbands' analysis first reaches past
    // it, or 0s, whichever makes more of that subframe's indexes, a bit: the encoder's input went
    // on, or ended; the LFE's windows, reaching on further, have it before)
    if (ext_set < 2 && hi > (S64)wav->nsamp && wav->got == wav->nsamp) {
      if (!ext_set) ext_set = 1, wav_extend(*wav), wav->ext_on = 1;
      if (hs > (S64)wav->nsamp) {
        ext_set = 2;
        int m = 0, hp[2] = {0, 0}, np = 0;
        if (ENC) m = ext_choose(r, s, o0, hp, &np);
        wav->ext_on = c->code_bit(CO_ONE / 2, m);
        past_on = c->code_bit(CO_ONE / 2, ENC && 2 * hp[wav->ext_on] < np);
      }
    }
    S64 past[LFE_NP];  // (for the scale factor's prediction: the subframe's values as predicted)
    for (int k = 0; k < LFE_NP; k++) past[k] = lfe_past[k];
    for (int i = 0; lfe_on && i < lfe_n; i++) {
      for (int k = 0; k < LFE_NT; k++) lfe_f[i][k] = lfe_d(n0 + i + k - LFE_K);
      for (int k = 0; k < LFE_N2; k++) lfe_f3[i][k] = lfe_d2(2 * (n0 + i) + k - LFE_K2);
      lfe_pl[i] = (int)clip(n0 + i - tframe / 2, 0, LFE_PL - 1);
      for (int k = 0; k < LFE_NP; k++) lfe_f[i][LFE_NT + k] = past[k];
      lfe_p[i] = lfe_pred(i);
      for (int k = LFE_NP - 1; k > 0; k--) past[k] = past[k - 1];
      past[0] = lfe_p[i];
    }
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bind.bound(ch, wav->nch)) continue;
      bound[ch] = 1;
      S64 x[64];
      if (bind.alt[ch]) {
        gain_pick(ch);
        for (int j = 0; j < nsmp; j++) {
          analyze_bound(*wav, gsel[ch] ? bind : bind2, ch, o0 + 32 * up * j, fir, x, NSUB, !ss_rule() && !x96a);
          for (int b = 0; b < NSUB; b++) XO[ch][b][j] = x[b];
        }
      }
      if (xs_t[ch] && xs_t[ch] - 1 + xs_n[ch] == t0) {
        for (int b = 0; b < B1_B; b++) {
          S64 h[16 + NSMP];
          const int n = xs_n[ch];
          for (int k = 0; k < 16; k++) h[k] = xprv[ch][b][k];
          for (int k = 0; k < n; k++) h[16 + k] = X[ch][b][k];
          for (int k = 0; k < 16; k++) xprv[ch][b][k] = h[n + k];
        }
      } else {
        memset(xprv[ch], 0, sizeof xprv[ch]);
      }
      xp_t[ch] = xs_t[ch], xp_n[ch] = xs_n[ch];
      xs_t[ch] = t0 + 1, xs_n[ch] = nsmp;
      const int lnb = x96a ? NSUB96 : NSUB, lpcm = !ss_rule() && !x96a;
      const int lah = la_t[ch] == t0 + 1 && la_g[ch] == gsel[ch] && la_p[ch] == lpcm && la_n[ch] == lnb && la_f[ch] == fir &&
                              la_e[ch] == vend_on
                          ? la_v[ch]
                          : 0;
      la_t[ch] = 0;
      for (int j = 0; j < nsmp; j++) {
        if (j < lah) memcpy(x, lax[ch][j], sizeof(S64) * (size_t)lnb);
        else analyze_bound(*wav, gsel[ch] ? bind2 : bind, ch, o0 + 32 * up * j, fir, x, lnb, lpcm);
        for (int b = 0; b < NSUB; b++) X[ch][b][j] = x[b];
        for (int c = 0; c < CPL_N; c++) {
          const int tb = NSUB - 1 - c;
          xcpl[c][ch][j] = x[tb];
          if (tb >= r.nvqsub[ch] && !x96a && !ss_rule() && up == 1) X[ch][tb][j] += rshift(x[c] * cpl_m(c, cpl_k(c)), 23);
        }
        for (int b = 0; x96a && b < NSUB96; b++) xa[ch][b][fb0 + j] = x[b];
      }
      const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
      const int nt = sf_entries(r.shuff[ch]);
      for (int b = 0; b < r.nsubs[ch]; b++) {  // (the LPC over the subframe and the 4 before it: hist4())
        S64 x[4 + NSMP];
        S64 h[4];
        hist4(ch, b, h);
        for (int k = 0; k < 4; k++) x[3 - k] = h[k];
        for (int j = 0; j < nsmp; j++) x[4 + j] = X[ch][b][j];
        lpc4(x, 4 + nsmp, lpc[ch][b], &lpg[ch][b], &lpg4[ch][b]);
      }
      for (int b = 0; b < NSUB; b++) {
        const S64* v = X[ch][b];
        S128 e = 0, cr = (S128)v[0] * xh[ch][b][0], ee[NSSF] = {0, 0, 0, 0};
        for (int j = 0; j < nsmp; j++) {
          e += (S128)v[j] * v[j];
          ee[j >> 3] += (S128)v[j] * v[j];
          if (j) cr += (S128)v[j] * v[j - 1];
        }
        ac[ch][b] = ratio_bucket(cr, e, 8);
        int near;
        es[ch][b] = 1 + scale_pred(v, nsmp, tab, nt, &near);
        eq[ch][b] = scale_quarter(v, nsmp, tab, nt, es[ch][b] - 1);
        // how the energy changes: the largest rise from a subsubframe to the next, in halvings
        // (0 none: one subsubframe; 1 none to 8 more than 2^7 times). (Formats 211-216 took the
        // subsubframe it rises to, of the largest ratio, as TMODE's second guess: since format 217 the
        // transient rule's, er_guess())
        int up = 0;
        for (int k = 1; k < s.nssc; k++) {
          const S128 a = ee[k - 1] + 1, z = ee[k];
          int h = 0;
          while (h < 7 && z > (a << (h + 1))) h++;
          if (z > a && h + 1 > up) up = h + 1;
        }
        ec[ch][b] = s.nssc > 1 ? 1 + up : 0;
        for (int t = 0; t < ER_NT; t++) {  // (the first subsubframe over T times the one before, as er_guess() says;
                                           // the margin the least of those up to it)
          static const int tn[ER_NT - 1] = {21, 11, 5, 3, 17, 2}, td[ER_NT - 1] = {20, 10, 4, 2, 10, 1};
          const int tn_ = t < ER_NT - 1 ? tn[t] : 19 + b, td_ = t < ER_NT - 1 ? td[t] : 19;
          int k1 = 0, mg = 5;
          for (int k = 0; k < s.nssc; k++) {
            const S128 a = (k ? ee[k - 1] : elast[ch][b]) + 1, z = ee[k] + 1;
            const S128 zt = z * td_, at = a * tn_, hi = zt > at ? zt : at, lo = zt > at ? at : zt;
            static const int mn[5] = {21, 11, 11, 3, 9}, md[5] = {20, 10, 9, 2, 4};
            int m = 0;
            while (m < 5 && hi * md[m] > lo * mn[m]) m++;
            if (m < mg) mg = m;
            if (zt > at) {
              k1 = k;
              break;
            }
          }
          erule[ch][b][t] = (U8)k1;
          emarg[ch][b][t] = (U8)mg;
        }
      }
      esmax[ch] = 0;
      for (int b = 0; b < NSUB; b++) esmax[ch] = imax(esmax[ch], es[ch][b]);
      U128 tl = 0;
      for (int j = 0; j < nsmp; j++) {
        U128 t = 0;
        for (int b = 0; b < NSUB; b++) t += (U128)((S128)X[ch][b][j] * X[ch][b][j]);
        tlev[ch][j] = isqrt128(t);
        tl += (U128)((S128)tlev[ch][j] * tlev[ch][j]);
        if (!ss_rule() && up == 1) path_levels(ch, j);
      }
      tlvl[ch] = nsmp ? isqrt128(tl / (U128)nsmp) : 0;
      for (int b = 0; !ss_rule() && up == 1 && b < NSUB; b++) {
        U128 pl = 0;
        for (int j = 0; j < nsmp; j++) pl += (U128)((S128)plev[ch][b][j] * plev[ch][b][j]);
        plvl[ch][b] = nsmp ? isqrt128(pl / (U128)nsmp) : 0;
      }
    }
    dtwin_find(r);
  }
  // each bound channel's twin for the subframe, without one by its binding: the first bound channel
  // before it in the pass whose subband samples in it are all this one's, not all 0
  void dtwin_find(const CoreRec& r) {
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bound[ch] || twin[ch] >= 0) continue;
      for (int e = r.ch0(); e < ch && dtwin[ch] < 0; e++) {
        if (!bound[e]) continue;
        bool same = true, live = false;
        for (int b = 0; same && b < NSUB; b++) {
          same = !memcmp(X[e][b], X[ch][b], nsmp * sizeof X[ch][b][0]);
          for (int j = 0; same && !live && j < nsmp; j++) live = X[ch][b][j] != 0;
        }
        if (same && live) dtwin[ch] = e;
      }
    }
  }
  // (c) the subframe's indexes the analysis makes with the WAV's continuation past its end (on) or
  // with 0s there, of channel ch's samples j0..j1 - 1: those of its bound channels' subbands that
  // neither predict nor are VQ ones (hp: those of the samples whose windows lie past the WAV's end by
  // WAV_PAST, and of them, np)
  int ext_hits(const CoreRec& r, const CoreSub& s, S64 o0, int on, int ch, int j0, int j1, int* hp, int* np) {
    wav->ext_on = on;
    int h = 0;
    S64 x[64];
    for (int j = j0; j < j1; j++) {
      analyze_bound(*wav, gsel[ch] ? bind2 : bind, ch, o0 + 32 * bind.up * j, fir, x, x96a ? NSUB96 : NSUB, !ss_rule() && !x96a);
      for (int b = 0; b < r.nvqsub[ch]; b++) {
        const int a = s.abits[ch][b];
        if (!a || s.pmode[ch][b]) continue;
        S64 qlo, qhi, alt;
        S128 dist;
        quant_range(r, ch, a, qlo, qhi);
        const int hit = requant(x[b], step_scale(r, s, ch, b, j >> 3), qlo, qhi, &dist, &alt) == s.q[ch][b][j];
        h += hit;
        if (past_far(t0 + j)) *hp += hit, ++*np;
      }
    }
    return h;
  }
  // (c) whether the continuation makes more of them than 0s do (ext_hits()), hp[on] and np theirs: of
  // the samples whose windows reach past the WAV's end (those that end in it are the same either way,
  // and none of them far past it); the continuation's channel by channel only while its count could
  // still go past the 0s' (or where it has, for hp[1])
  int ext_choose(const CoreRec& r, const CoreSub& s, S64 o0, int* hp, int* np) {
    const S64 st = 32 * (S64)bind.up;
    const int jin = (int)clip(((S64)wav->nsamp - o0) / st + 1, 0, nsmp);  // (the samples whose windows end in the WAV)
    int h0 = 0, room = 0, chs[NCH], nc = 0, rest[NCH];
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bind.bound(ch, wav->nch)) continue;
      int k = 0;
      for (int b = 0; b < r.nvqsub[ch]; b++) k += s.abits[ch][b] && !s.pmode[ch][b];
      chs[nc] = ch, rest[nc++] = k * (nsmp - jin), room += k * (nsmp - jin);
      h0 += ext_hits(r, s, o0, 0, ch, jin, nsmp, hp, np);
    }
    int h1 = 0, m = -1, n1 = 0;
    for (int i = 0; i < nc; i++) {
      h1 += ext_hits(r, s, o0, 1, chs[i], jin, nsmp, hp + 1, &n1);
      room -= rest[i];
      if (m < 0 && h1 > h0) m = 1;
      if (m < 0 && h1 + room <= h0) {
        m = 0;
        break;
      }
    }
    return m > 0;
  }
  // the subframe done: the audio's last subband samples, as the next one's history (and the energy
  // of their last subsubframe, the transient rule's, where the subband didn't predict); the LFE's
  // correction fit again
  void smp_subframe_end(const CoreRec& r, const CoreSub& s) {
    if (lfe_on) {
      lfit.refit(), lfit2.refit();
      if (!(++lfe_nsf & 15)) {
        lfit3.refit();
        if (lfe_poor())
          for (int k = 0; k < LFE_PL; k++)
            if (lfe_pn[k]) lfit4[k].refit(), lfe_pn[k] = 0;
        for (int k = 0; k < 10; k++) lfw[k] = 0;
        lfwn = 0;
      }
    }
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (!bound[ch]) {
        for (int b = 0; b < NSUB; b++) {
          if (b < r.nsubs[ch] && s.pmode[ch][b]) continue;
          S128 e = 0;
          for (int k = 1; k <= 8; k++) {
            const S64 y = nw_y[ch][b][(nw_yp[ch][b] + NW_NY - k) & (NW_NY - 1)];
            e += (S128)y * y;
          }
          nw_elast[ch][b] = e;
        }
        continue;
      }
      for (int b = 0; b < NSUB; b++) {
        for (int k = 0; k < 4; k++) xh[ch][b][k] = X[ch][b][nsmp - 1 - k];
        S128 e = 0;
        for (int j = nsmp - 8; j < nsmp; j++) e += (S128)X[ch][b][j] * X[ch][b][j];
        if (b >= r.nsubs[ch] || !s.pmode[ch][b]) {
          elast[ch][b] = e;
          if (r16_on()) {
            S128 e2 = e;
            if (r16_tsf[ch] == r16_sf) {
              e2 = 0;
              for (int j = nsmp - 8; j < nsmp; j++) {
                const S64 v = r16_get(ch, j)[b];
                e2 += (S128)v * v;
              }
            }
            r16_el[ch][b] = e2;
          }
        }
      }
    }
  }

  // --- the bit allocations' staircases ---------------------------------------------------------------

  // An encoder's ABITS rise with a subband's energy, at thresholds its rate control moves from frame
  // to frame. A subband's staircase keeps, for each ABITS, the fine energies (fine_energy(), less the
  // level) it was last seen at, as intervals monotone in the energy, the newest winning; its guess
  // at an energy, the ABITS of the interval it lies in, or of the nearer of the two either side.
  // The pass's level: from the subframe's centre, the rate control's (level_centre()), the shift at
  // which the staircases made the most of the subframe's ABITS so far (within AL_ND; of those, the
  // nearest). The encoders seen fill their frames to within 16 bits, and the bits a subband's
  // samples take at an ABITS are the audio's (bud_bits(): its values quantized at the RMS rule's
  // scale factor, by the frame's codes, are the stream's to the bit): so the core's centre is where
  // the staircases' ABITS would take the bits the frame has for them (its bits from the subframe's
  // first ABITS on, less what those of the last subframes' ABITS left of theirs); until a subframe
  // has been seen, and in the extension's pass, where they would cost (ab_bits()) what the last
  // subframes' did. The subframe's ABITS all known, the staircases have them at its last level.
  // the fine energy of the n values v: 128 times the log2 of their mean square (FE_NONE: all 0);
  // since format 237 less nz (fe_nz's), fe_less()'s
  static S32 fine_energy(const S64* v, int n, U128 nz = 0) {
    U128 e = 0;
    for (int j = 0; j < n; j++) e += (U128)((S128)v[j] * v[j]);
    if (!e) return FE_NONE;
    if (nz) e = fe_less(e, n, nz);
    return fine_log2(e) - fine_log2((U128)n);
  }
  // the same in 2^-AP_FB of a log2 (AP_FB 9 before format 95: quarters of fine_energy()'s units)
  static constexpr int AP_FB = 18;
  static constexpr S64 AP_XU = (S64)1 << (AP_FB - 7), AP_XQ = (S64)1 << (AP_FB - 9);  // (a 128th, a quarter of one, so)
  static S32 fine_energy_x(const S64* v, int n, U128 nz = 0) {
    U128 e = 0;
    for (int j = 0; j < n; j++) e += (U128)((S128)v[j] * v[j]);
    if (!e) return FE_NONE;
    if (nz) e = fe_less(e, n, nz);
    return (S32)(log2_bits(e, AP_FB) - log2_bits((U128)n, AP_FB));
  }
  S32 fe_sx[NCH][NSUB];  // (fe_s's energies so: fine_energy_x()'s)
  // (since format 237 a decoded WAV's (ss_rule()): the mean square its rounding adds to a value
  // (a 32nd of the LSB's square over 12), which the encoder's values hadn't, so the staircases'
  // energies are its values' less it (fe_s, fe_sx, the transient's part's), at least 2^-FE_NZF of
  // it: `padded.dtsc`'s ABITS 16378 bytes to 15731, by half the noise 16282, by twice it 15843;
  // with the floor all of it 15867, 1/256 of it 16268; 0 else)
  U128 fe_nz = 0;
  static constexpr int FE_NZF = 2;
  // (the n values' sum of squares e less n times nz, floored so)
  static U128 fe_less(U128 e, int n, U128 nz) {
    const U128 z = nz * (U128)n, f = z >> FE_NZF;
    return e > z + f ? e - z : f;
  }
  // the staircase t's ABITS at the energy x (-1 none)
  static int stair_guess(const AbStair& t, S32 x) {
    int kb = -1;
    for (U32 m = t.has; m; m &= m - 1) {
      const int k = __builtin_ctz(m);
      if (x < t.lo[k]) return kb < 0 || t.lo[k] - x < x - t.hi[kb] ? k : kb;
      if (x <= t.hi[k]) return k;
      kb = k;
    }
    return kb;
  }
  // the energies at which it is v: a to z (false: v isn't on it)
  static bool stair_region(const AbStair& t, int v, S64* a, S64* z) {
    if (!(t.has >> v & 1)) return false;
    const U32 below = t.has & ((1u << v) - 1), above = t.has & ~((2u << v) - 1);
    *a = -((S64)1 << 40), *z = (S64)1 << 40;
    if (below) {
      const S64 h = (S64)t.hi[31 - __builtin_clz(below)] + t.lo[v];
      *a = (h - (h & 1)) / 2 + 1;
    }
    if (above) {
      const S64 h = (S64)t.hi[v] + t.lo[__builtin_ctz(above)];
      *z = (h - (h & 1)) / 2;
    }
    return true;
  }
  // it is v at x: the intervals either side give way
  static void stair_add(AbStair& t, S32 x, int v) {
    const U32 bit = 1u << v;
    if (t.has & bit) t.lo[v] = imin(t.lo[v], x), t.hi[v] = imax(t.hi[v], x);
    else t.has |= bit, t.lo[v] = t.hi[v] = x;
    for (U32 m = t.has & ~(bit | (bit - 1)); m; m &= m - 1) {
      const int k = __builtin_ctz(m);
      if (t.hi[k] <= x) t.has &= ~(1u << k);
      else if (t.lo[k] <= x) t.lo[k] = x + 1;
    }
    for (U32 m = t.has & (bit - 1); m; m &= m - 1) {
      const int k = __builtin_ctz(m);
      if (t.lo[k] >= x) t.has &= ~(1u << k);
      else if (t.hi[k] >= x) t.hi[k] = x - 1;
    }
  }
  // a subframe of pass p starts: the last one's level, its cost into the target
  void level_start(int p) {
    AbLevel& L = abl[p];
    L.c0 = clip(L.c0 + L.d, -AL_C, AL_C), L.d = 0;
    memset(L.sc, 0, sizeof L.sc);
    if (L.n) L.tgt = L.tgt ? (L.tgt + L.cost) >> 1 : L.cost;
    L.cost = 0, L.n = 0, L.set = 0;
  }
  // the bits a sample at each ABITS takes, in 64ths (log2 of its levels)
  static int ab_bits(int a) {
    static const S16 t[27] = {0,   101, 149, 180, 203, 237, 262,  297,  320,  384,  448,  512,  576, 640,
                              704, 768, 832, 896, 960, 1024, 1088, 1152, 1216, 1280, 1344, 1408, 1472};
    return a >= 0 && a < 27 ? t[a] : 0;
  }
  // the subframe's first ABITS (all its PMODE and PVQ known): its subbands' fine energies, and the
  // centre as the encoder's rate control would make it: the level at which the staircases' ABITS
  // cost what the last subframes' did (the nearer of the two either side; within AB_RC); the
  // core's, where their samples would take the frame's bits (above), and the same of the
  // allocation table's ABITS (apl's c0t), each within AB_RC of the last or, where only further,
  // within AB_RB: since format 124, as a DTS:X encoder's level rises 8-23 doublings from a
  // subframe to the next at a loud onset (37 times in the Cymatics stream, whose bit allocations
  // came to 14.1 KB from 16.0; within 64 doublings, `Master Audio 7.1.dts`'s core 1.4% smaller,
  // but two of FATE's 7-frame XXCH samples' 1.3% and 1.7% bigger; anywhere, more of them bigger)
  // (at the subframe's first ABITS, at bit at of the frame)
  void level_centre(const CoreRec& r, const CoreSub& s, int p, U64 at) {
    AbLevel& L = abl[p];
    L.set = 1;
    if (!p) bg_used = 0, memset(bg_done, 0, sizeof bg_done);
    L.nobs = 0;
    memcpy(ab_snap[p], ab_st[p], sizeof ab_snap[p]);
    fe_nz = wav && ss_rule() ? (wav->bps == 2 ? (U128)1 << 48 : (U128)1 << 32) / 384 : 0;
    for (int ch = r.ch0(); ch < r.ch1(); ch++)
      for (int b = 0; b < r.nvqsub[ch]; b++) {
        fe_s[ch][b] = fe_a[ch][b] = fe_sx[ch][b] = FE_NONE;
        if (!bound[ch]) continue;
        S64* const x = bud_v[ch][b];
        const int n = scale_values(s, ch, b, 0, s.nssc, x);
        int near;
        fe_s[ch][b] = fine_energy(x, n, fe_nz);
        // (a transient's: the encoders' energy is the part from it on, where its second scale factor
        // is: ab_transient())
        int tk_ = 0;
        fe_s[ch][b] = ab_transient(s, ch, b, x, n, fe_s[ch][b], &fe_a[ch][b], &tk_);
        fe_sx[ch][b] = fe_s[ch][b] == FE_NONE   ? FE_NONE
                       : fe_a[ch][b] != FE_NONE ? fine_energy_x(x + 8 * tk_, n - 8 * tk_, fe_nz)
                                                : fine_energy_x(x, n, fe_nz);
        bud_n[ch][b] = n;
        bud_si[ch][b] = scale_pred(x, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &near);
        // (a transient's: the bits of its second scale factor, where the code book codes differences
        // the RMS rule's for its values from the transient on less the one for those before, and of
        // its TMODE's code above a 0's)
        bud_xs[ch][b] = 0;
        if (fe_a[ch][b] != FE_NONE) {
          const int sh = r.shuff[ch];
          int xb = sh + 1;
          if (sh < 5) {
            const int ne = sf_entries(sh);
            xb = SB[sh].bits(scale_pred(x + 8 * tk_, n - 8 * tk_, SF6, ne, &near) - scale_pred(x, 8 * tk_, SF6, ne, &near));
          }
          if (s.nssc > 1) xb += TB[r.thuff[ch]].bits(tk_) - TB[r.thuff[ch]].bits(0);
          bud_xs[ch][b] = 4 * xb;
        }
        memset(bud_b[ch][b], 0xFF, sizeof bud_b[ch][b]);
      }
    L.avail = 4 * ((S64)r.fsize * 8 - (S64)at);
    if (!p && L.rn) {  // (the samples' bits fall as the level rises: the nearer either side)
      const S64 T = L.avail + L.rb;
      S32 lo = L.c0 - AB_RC, hi = L.c0 + AB_RC;
      S64 tl = bud_total(r, s, lo), th = bud_total(r, s, hi);
      if (tl <= T) {  // (lower: to AB_RB, where the bits take the frame's there; else the edge)
        const S32 l2 = L.c0 - AB_RB;
        const S64 t2 = bud_total(r, s, l2);
        if (t2 > T) hi = lo, th = tl, lo = l2, tl = t2;
        else hi = lo, th = tl;
      } else if (th > T) {
        const S32 h2 = L.c0 + AB_RB;
        const S64 t2 = bud_total(r, s, h2);
        if (t2 <= T) lo = hi, tl = th, hi = h2, th = t2;
        else lo = hi, tl = th;
      }
      while (hi - lo > 1) {
        const S32 m = lo + (hi - lo) / 2;
        const S64 tm = bud_total(r, s, m);
        if (tm > T) lo = m, tl = tm;
        else hi = m, th = tm;
      }
      L.c0 = clip(tl - T < T - th ? lo : hi, -AL_C, AL_C);
      // (and the table's: where its ABITS take those bits)
      AbParLevel& A = apl[0];
      const S32 ct = A.cset ? A.c0t : L.c0;
      lo = ct - AB_RC, hi = ct + AB_RC;
      tl = bud_total_tab(r, lo), th = bud_total_tab(r, hi);
      if (tl <= T) {
        const S32 l2 = ct - AB_RB;
        const S64 t2 = bud_total_tab(r, l2);
        if (t2 > T) hi = lo, th = tl, lo = l2, tl = t2;
        else hi = lo, th = tl;
      } else if (th > T) {
        const S32 h2 = ct + AB_RB;
        const S64 t2 = bud_total_tab(r, h2);
        if (t2 <= T) lo = hi, tl = th, hi = h2, th = t2;
        else lo = hi, tl = th;
      }
      while (hi - lo > 1) {
        const S32 m = lo + (hi - lo) / 2;
        const S64 tm = bud_total_tab(r, m);
        if (tm > T) lo = m, tl = tm;
        else hi = m, th = tm;
      }
      A.c0t = clip(tl - T < T - th ? lo : hi, -AL_C, AL_C), A.cset = 1;
      return;
    }
    if (L.tgt <= 0) return;
    auto cost = [&](S32 l) {
      S64 c = 0;
      for (int ch = r.ch0(); ch < r.ch1(); ch++)
        for (int b = 0; b < r.nvqsub[ch]; b++)
          if (fe_s[ch][b] != FE_NONE) c += ab_bits(stair_guess(ab_st[p][b], fe_s[ch][b] - l));
      return c;
    };
    S32 lo = L.c0 - AB_RC, hi = L.c0 + AB_RC;  // (the cost falls as the level rises)
    S64 clo = cost(lo), chi = cost(hi);
    if (clo <= L.tgt) hi = lo, chi = clo;
    else if (chi > L.tgt) lo = hi, clo = chi;
    while (hi - lo > 1) {
      const S32 m = lo + (hi - lo) / 2;
      const S64 cm = cost(m);
      if (cm > L.tgt) lo = m, clo = cm;
      else hi = m, chi = cm;
    }
    L.c0 = clip(clo - L.tgt < L.tgt - chi ? lo : hi, -AL_C, AL_C);
  }
  // The bits (in quarters) the core's subframe's samples may still take as channel ch's subband b's
  // ABITS comes, less what the guesses for it and the subbands after it would take at the level as
  // it is (the table's where they are the first ones, else the staircases'; the encoders fill their
  // frames: abt's bg): what they take from the subframe's first ABITS on (abl's avail + rb), less
  // the ABITS coded's, less those guesses'
  S64 ab_budget(const CoreRec& r) {
    const AbLevel& L = abl[0];
    S64 rest = 0;
    for (int c = r.ch0(); c < r.ch1(); c++)
      if (bound[c])
        for (int k = 0; k < r.nvqsub[c]; k++) {
          if (bg_done[c][k]) continue;
          int g = -1, m;
          if (fe_s[c][k] != FE_NONE && ap_rule(0)) g = ap_guess(0, k, fe_s[c][k], &m);
          if (g < 0) g = fe_s[c][k] == FE_NONE ? -1 : level_guess(0, ab_st[0][k], fe_s[c][k]);
          if (g < 0) g = hist.abits[c][k] ? hist.abits[c][k] - 1 : 0;
          rest += bud_bits(r, c, k, g);
        }
    return L.avail + L.rb - bg_used - rest;
  }
  // and channel ch's subband b's ABITS is v
  void ab_budget_add(const CoreRec& r, int ch, int b, int v) {
    if (bg_done[ch][b]) return;
    bg_done[ch][b] = 1;
    bg_used += bud_bits(r, ch, b, v);
  }
  // the bits (in quarters) channel ch's subband b's samples would take at ABITS a: its values
  // quantized at the RMS rule's scale factor (as requant() does), by the code the frame's header
  // gives the ABITS; and where the encoders take a transient (ab_transient()), the side
  // information's that it adds, a second scale factor and the TMODE's code (since format 125:
  // without them the budget's level lay low where a subframe has more transients than the last
  // ones, 31 128ths of a doubling with 20-49 of them, 69 with 50 or more, in the Cymatics stream;
  // its values quantized at each part's scale factor besides, the same)
  int bud_bits(const CoreRec& r, int ch, int b, int a) {
    if (a <= 0 || a > 26) return 0;
    S16& t = bud_b[ch][b][a];
    if (t >= 0) return t;
    const int how = sample_coding(r, ch, a), n = bud_n[ch][b];
    int sum = bud_xs[ch][b];
    if (how == 2) {
      sum += 4 * (a - 3) * n;
    } else if (how == 3) {
      sum += BLOCK_BITS[a - 1] * n;
    } else {
      const HuffBook& hb = QB[a - 1][r.sel[ch][a - 1]];
      const S64 ss = step_for(r, ch, a, bud_si[ch][b]), lo = hb.minlev, hi = hb.minlev + hb.nlev - 1;
      for (int j = 0; j < n; j++) {
        const S64 v = bud_v[ch][b][j];  // (|v| < 2^41)
        S64 q = ss > 0 ? ((v < 0 ? -v : v) * 128 + ss) / (2 * ss) : 0;
        if (v < 0) q = -q;
        sum += 4 * hb.elen[(q < lo ? lo : q > hi ? hi : q) - lo];
      }
    }
    return t = (S16)sum;
  }
  // the bits the core's bound subbands' samples would take at level l (a subband the staircase says
  // nothing of, at its last ABITS)
  S64 bud_total(const CoreRec& r, const CoreSub& s, S32 l) {
    S64 t = 0;
    for (int ch = r.ch0(); ch < r.ch1(); ch++)
      if (bound[ch])
        for (int b = 0; b < r.nvqsub[ch]; b++) {
          int g = fe_s[ch][b] == FE_NONE ? -1 : stair_guess(ab_st[0][b], fe_s[ch][b] - l);
          if (g < 0) g = hist.abits[ch][b] ? hist.abits[ch][b] - 1 : 0;
          t += bud_bits(r, ch, b, g);
        }
    return t;
  }
  // A lossless WAV's subband with a transient (where a subsubframe's mean square is 8 times the one
  // before's or more, the largest such rise's; not an ADPCM subband's: tmode_rule()):
  // the encoders seen allocate its bits by the mean square of its values from the transient on,
  // where they take one, the rise rise_thr() or more, else by the subframe's: the fine energy the
  // ABITS are guessed by (fe the subframe's; *fa those values' where they take one, else FE_NONE).
  // As the threshold is theirs, the other of the two mean squares is no second guess (`s.2.dts`'s
  // core 0.15% smaller without it, the other lossless WAVs' up to 0.45%), nor is a subband that
  // doesn't predict where its gain says it would a transient by that alone.
  S32 ab_transient(const CoreSub& s, int ch, int b, const S64* x, int n, S32 fe, S32* fa_, int* tko = nullptr) const {
    *fa_ = FE_NONE;
    if (s.pmode[ch][b] || s.nssc < 2 || fe == FE_NONE) return fe;
    int tk = 0;
    S32 tr = 0;
    for (int k = 1; k < s.nssc; k++) {
      const S32 e0 = fine_energy(x + 8 * (k - 1), 8), e1 = fine_energy(x + 8 * k, 8);
      if (e1 == FE_NONE) continue;
      const S32 rr = e0 == FE_NONE ? (S32)1 << 20 : e1 - e0;
      if (rr > tr) tr = rr, tk = k;
    }
    if (!tk || tr < 3 * 128) return fe;
    int k;
    if (rise_max(s, ch, b, &k) < rise_thr(b)) return fe;
    if (tko) *tko = tk;
    return *fa_ = fine_energy(x + 8 * tk, n - 8 * tk, fe_nz);
  }
  // the bits the core's bound subbands' samples would take at the table's ABITS at level l (where it
  // has none, the staircases', else the last ABITS)
  S64 bud_total_tab(const CoreRec& r, S32 l) {
    S64 t = 0;
    for (int ch = r.ch0(); ch < r.ch1(); ch++)
      if (bound[ch])
        for (int b = 0; b < r.nvqsub[ch]; b++) {
          int g = -1;
          if (fe_s[ch][b] != FE_NONE) {
            bool ok;
            const S32 o = ap_off(0, b, &ok);
            g = ok ? ap_abits((S64)fe_s[ch][b] - l - o) : abp[0][b].one ? 1 : stair_guess(ab_st[0][b], fe_s[ch][b] - l);
          }
          if (g < 0) g = hist.abits[ch][b] ? hist.abits[ch][b] - 1 : 0;
          t += bud_bits(r, ch, b, g);
        }
    return t;
  }
  // pass p's subframe's ABITS all known: the staircases as they were at its first, each of its ABITS
  // then added at its last level; and (the core's) what its samples' bits came to past the frame's
  // bits from its first ABITS on
  void level_commit(const CoreRec& r, const CoreSub& s, int p) {
    AbLevel& L = abl[p];
    if (!L.set) return;
    ap_commit(p);
    memcpy(ab_st[p], ab_snap[p], sizeof ab_snap[p]);
    for (int i = 0; i < L.nobs; i++) stair_add(ab_st[p][L.obs[i].b], L.obs[i].x - L.c0 - L.d, L.obs[i].v);
    if (p) return;
    S64 e = 0;
    for (int ch = r.ch0(); ch < r.ch1(); ch++)
      if (bound[ch])
        for (int b = 0; b < r.nvqsub[ch]; b++) e += bud_bits(r, ch, b, s.abits[ch][b]);
    L.rb = L.rn ? L.rb + (e - L.avail - L.rb) / 2 : e - L.avail;
    L.rn += L.rn < 1000;
  }
  // pass p's guess on the staircase t at the energy x
  int level_guess(int p, const AbStair& t, S32 x) const { return stair_guess(t, x - abl[p].c0 - abl[p].d); }
  // and how sure it is, its guess g: how near x lies to the energies where the guess changes, the
  // nearer's side (0 none; 1-8 below, 9-16 above: within 0, 1, 3, 7, 15, 31, 63 128ths of a
  // doubling or farther)
  int level_margin(int p, const AbStair& t, S32 x, int g) const {
    S64 a, z;
    if (g < 0 || !stair_region(t, g, &a, &z)) return 0;
    const S64 y = (S64)x - abl[p].c0 - abl[p].d, lo = y - a, hi = z - y, m = lo < hi ? lo : hi;
    int k = 0;
    while (k < 7 && m >= ((S64)1 << k)) k++;
    return 1 + 8 * (lo >= hi) + k;
  }
  // and its ABITS was v: the shifts at which the staircase would have said it count, then the
  // staircase has it
  void level_add(int p, AbStair& t, S32 x, int v) {
    AbLevel& L = abl[p];
    S64 a, z;
    // (the shift the most say, a 16th of an ABITS's score off for each unit from the centre, of
    // equals the nearer the centre, then the lower: as a scan from the centre out finds it. Only
    // the shifts k0..k1 gain, by as much each: where the best is among them, it stays; else the
    // best of them, where better)
    int bk = L.d + AL_ND;
    if (stair_region(t, v, &a, &z)) {  // (x - c0 - (k - AL_ND) in a..z)
      const S64 k0 = clip((S64)x - L.c0 - z + AL_ND, 0, AL_NK), k1 = clip((S64)x - L.c0 - a + AL_ND, -1, AL_NK - 1);
      for (S64 k = k0; k <= k1; k++) L.sc[k]++;
      if (k0 <= k1 && (bk < k0 || bk > k1)) {
        auto score = [&](int k) { return 16 * L.sc[k] - (k > AL_ND ? k - AL_ND : AL_ND - k); };
        auto rank = [](int k) { return k > AL_ND ? 2 * (k - AL_ND) : k < AL_ND ? 2 * (AL_ND - k) - 1 : 0; };
        S32 bs = score(bk);
        for (int k = (int)k0; k <= (int)k1; k++) {
          const S32 s = score(k);
          if (s > bs || (s == bs && rank(k) < rank(bk))) bs = s, bk = k;
        }
      }
    }
    stair_add(t, x - L.c0 - L.d, v);
    L.obs[L.nobs].x = x, L.obs[L.nobs].b = (U8)(&t - ab_st[p]), L.obs[L.nobs].v = (U8)v, L.nobs++;
    L.cost += ab_bits(v), L.n++;
    L.d = bk - AL_ND;
  }

  // --- the lossless WAVs' encoders' allocation table ----------------------------------------------

  // The DTS-HD MA encoders seen allocate by one table: a subband's ABITS is a (2 to 26; else 1)
  // where its fine energy, less the level and its band's offset, is ap_edge(a) or more (in 1.5 dB
  // steps: 64 units), the next's less; the bands' offsets are one offset for the stream and a shape
  // (ap_shape()): bands 5-19 the same, 20-27 2 dB more each, and the bottom five the same or, the
  // shape of `s.2.dts`'s encoder and FFmpeg's `master_audio_7.1_24bit.dts`'s, 18, 15, 12, 7.5 and
  // 4.5 dB lower (the offsets each band's own ABITS make, at the end of a stream, lie within 2 units
  // of the shape's: within 10 of it in `Master Audio 7.1.dts`'s, a downmix's), or, a DTS:X
  // encoder's (the Cymatics stream's; format 124), 18, 15, 12, 9 and 6 dB lower: with a level for
  // each subframe fitted afterwards, it makes all but 0.10% of that stream's ABITS (the first
  // shape is 1.5 dB off in its bands 3 and 4, so that the staircases' guesses were taken). Fitted afterwards, a
  // level per subframe, the staircases miss 0.6% of a lossless WAV's ABITS where their intervals as
  // they come miss 1.6%. So the stream's offset is the one most of the last ABITS of all the bands
  // (the newer the more) say at their subframes' levels, for each shape, the shape the one most of
  // them say (app: from a stream's first frames, where a band of its own has few; and far more
  // exactly, as every band's ABITS count, than each band's offset by its own ABITS, which the table
  // goes by until a stream's first ABITS above 1: `s.2.dts`'s core 2.2% smaller, the other lossless
  // WAVs' 2-6%); a subframe's level, the core's from the budget as the staircases' centre is
  // (level_centre(), at the table's ABITS: c0t), the extension's that centre, plus how far the last
  // subframes' levels lay from it, then the shift at which the table makes the most of the
  // subframe's ABITS so far (as the staircases' level). Its guesses are the first ones but where
  // they have missed far more than the staircases' (ap_rule()). That level is a whole 128th, the
  // encoders' lies between them: with the energies exact, a level for each subframe makes all but
  // 0.033% of `s.2.dts`'s ABITS, the nearest 128th 0.21% wrong. So how the table's guess stands
  // against the levels at which it makes all of the subframe's ABITS so far, from the energies in
  // quarters of a 128th (apl's ilo, ihi: ap_range()), is abt's context sx (ap_strad()): where
  // every one of them makes the guess it misses 0.025% of the time, where some don't 5-24%.
  static constexpr int AP_W = 1024;  // (a band's offsets: within AP_W of its first)
  static constexpr int AP_SH = 96;   // (the level: within AP_SH of the prior; 64 before format 78)
  static constexpr S64 AP_FAR = (S64)1 << 40;
  struct AbPar {
    S32 c, o;              // the scores' centre (the band's first ABITS above 1's), its offset
    U8 set, one, out;      // (whether c is set; ABITS 1 seen, with c unset; ABITS in a row the scores miss)
    U32 sc[2 * AP_W + 1];  // each offset's score (ap_inc's)
  } abp[2][NSUB];
  // band b's offset in shape k, less the stream's
  static constexpr int AP_NK = 3;  // (the shapes: `s.2.dts`'s encoder's, the flat one, the DTS:X encoder's)
  static S32 ap_shape(int k, int b) {
    static const S16 LOW[2][5] = {{-768, -640, -512, -320, -192}, {-768, -640, -512, -384, -256}};
    return (b < 5 && k != 1 ? LOW[k >> 1][b] : 0) + (b > 19 ? (S32)((256 * (b - 19) + 1) / 3) : 0);
  }
  struct AbPool {
    S32 c, best[AP_NK];      // the scores' centre (the stream's first ABITS above 1's); each shape's offset
    U8 set, k, out;          // (whether c is set; the shape taken; ABITS in a row the scores miss)
    U32 sc[AP_NK][2 * AP_W + 1];  // each shape's offsets' scores (ap_inc's)
  } app[2];
  // band b's offset (*ok: whether it has one): the stream's in its shape, or where none is set yet,
  // the band's own
  S32 ap_off(int p, int b, bool* ok) const {
    const AbPool& q = app[p];
    *ok = true;
    if (q.set) return q.best[q.k] + ap_shape(q.k, b);
    *ok = abp[p][b].set;
    return abp[p][b].o;
  }
  struct AbParLevel {
    U32 inc;          // (the scores' step: it grows, the older ones count less)
    S32 pri, d;       // the subframe's prior level, the shift from it
    S64 drift;        // the last subframes' levels less their centres (2^-10 units, an average)
    int dset;         // (whether drift is)
    S32 sc[AL_NK];    // how many of the subframe's ABITS each shift (less AL_ND) made the table's
    int anch;         // whether the centre is the budget's (the core's) or the cost's (the extension's)
    S32 c0t, cb;      // (the core's) the centre the budget makes of the table's ABITS; the one the prior is from
    int cset;         // (whether c0t is)
    U32 miss[2];      // the staircases' first guesses wrong, the table's (where both have one)
    S64 ilo, ihi;     // (the levels, in fe_sx's units, at which the table makes all of the subframe's ABITS so far: ilo < l <= ihi)
  } apl[2];
  U64 n_tb, n_tbhit;  // (-s: the ABITS the table said, those it said right)
  // ABITS a's lower edge (a 2-27: 27 none)
  static S64 ap_edge(int a) {
    static const S16 K[11] = {0, 0, 0, 3, 5, 6, 8, 10, 12, 13, 17};
    return a > 26 ? AP_FAR : a < 2 ? -AP_FAR : 64 * (S64)(a <= 10 ? K[a] : 17 + 4 * (a - 10));
  }
  // the table's ABITS at y
  static int ap_abits(S64 y) {
    if (y < 0) return 1;
    if (y >= ap_edge(10)) return (int)imin(10 + (int)((y - ap_edge(10)) >> 8), 26);
    int a = 2;
    while (y >= ap_edge(a + 1)) a++;
    return a;
  }
  // the subframe of pass p starts, its centre known
  void ap_start(int p) {
    AbParLevel& A = apl[p];
    A.cb = !p && A.cset && abl[p].rn ? A.c0t : abl[p].c0;
    A.pri = (S32)clip((S64)A.cb + (A.drift >= 0 ? (A.drift + 512) >> 10 : -((-A.drift + 512) >> 10)), -AL_C, AL_C);
    A.d = 0;
    A.anch = p ? abl[p].tgt > 0 : abl[p].rn > 0;
    memset(A.sc, 0, sizeof A.sc);
    A.ilo = -AP_INF, A.ihi = AP_INF;
  }
  static constexpr S64 AP_INF = (S64)1 << 50;
  static S64 imax64(S64 a, S64 b) { return a > b ? a : b; }
  static S64 imin64(S64 a, S64 b) { return a < b ? a : b; }
  // band b's offset in quarters (ap_off()'s, its shape's slope exact)
  S64 ap_off4(int p, int b, bool* ok) const {
    const AbPool& q = app[p];
    *ok = true;
    if (q.set)
      return 4 * (S64)q.best[q.k] + (b < 5 ? 4 * ap_shape(q.k, b) : 0) + (b > 19 ? (1024 * (S64)(b - 19) + 1) / 3 : 0);
    *ok = abp[p][b].set;
    return 4 * (S64)abp[p][b].o;
  }
  // The share of the levels lo..hi of those the subframe's ABITS so far allow (apl's ilo..ihi): of
  // a lossless WAV's, under a normal prior about the subframe's level, the table's (pri + d), at a
  // deviation of AP_SD 128ths, 1/AP_UM of it the share's as it is; of a decoded WAV's (whose first
  // guess is the search's) the share as it is. The subframe's level lies within about half a
  // 128th of that one half the time (3 MB of `s.2.dts`'s middle: the share's first decision 82
  // bytes where the range is straddled, 524 as it was), but the margin (abt's sm) already has much
  // of it: since format 100 `s.2.dts`'s core 0.09% smaller, the lossless WAVs' short streams 0.05%;
  // at 0.35, 0.5 or 0.7 of a 128th, 0.08%, 0.05% and 0.03%; at an eighth, 0.06%; a decoded WAV's
  // too, its streams 0.04-0.8% bigger
  static constexpr double AP_SD = 0.25;
  static constexpr int AP_UM = 100;
  // (the normal's mass between a and b, about mu at deviation s; det_q()'s tails)
  static double ap_mass(double a, double b, double mu, double s) {
    const double za = (a - mu) / s, zb = (b - mu) / s;
    return za >= 0 ? det_q(za) - det_q(zb) : zb <= 0 ? det_q(-zb) - det_q(-za) : 1.0 - det_q(-za) - det_q(zb);
  }
  double ap_pshare(int p, S64 lo, S64 hi) const {
    const AbParLevel& A = apl[p];
    const S64 w = A.ihi - A.ilo, a = imax64(A.ilo, lo), z = imin64(A.ihi, hi);
    const double u = z > a ? (double)(z - a) / (double)w : 0.0;
    if (ss_rule()) return u;
    const double mu = (double)((S64)(A.pri + A.d) * AP_XU), s = AP_SD * (double)AP_XU;
    const double t = ap_mass((double)A.ilo, (double)A.ihi, mu, s);
    if (!(t > 1e-9)) return u;
    const double m = z > a ? ap_mass((double)a, (double)z, mu, s) : 0.0;
    return (1.0 - 1.0 / AP_UM) * (m / t) + u / AP_UM;
  }
  // how the table's guess g for channel ch's band b stands against the levels at which it makes the
  // subframe's ABITS so far: 0 they don't bound it, 1 all of them say g; else by its share of them
  // (ap_pshare()'s since format 100), 2 over nine tenths, 3 over half, 4 over a tenth, 5 less
  // (since format 95 the levels and the energies in 2^-18 of a log2, fe_sx's, rather than in
  // quarters of fine_energy()'s 128ths: the table's misses are 71% of `s.2.dts`'s ABITS' bytes, 82%
  // of them within a 128th of an edge, and there the energy's quarters still put a third of them on
  // the wrong side; the levels the ABITS so far allow, so measured, are narrower: `s.2.dts`'s core
  // 0.29% smaller, the short streams 8 bytes (in 32nds 0.24%, in 256ths 0.28%). The guess itself by
  // the quarters, 0.04%, or by these 0.03%, with the level clamped into the range the short streams
  // 0.2% smaller but `s.2.dts`'s core 0.05% bigger; the range's middle as the level, far bigger)
  // (*sh: the share of those levels at which the table says g, in 4096ths, -1 where they're
  // unbounded: abits_code()'s outside prediction since format 97)
  int ap_strad(int p, int ch, int b, int g, int* sh = nullptr) const {
    const AbParLevel& A = apl[p];
    bool ok;
    const S64 o = ap_off4(p, b, &ok);
    if (sh) *sh = -1;
    if (!ok || fe_sx[ch][b] == FE_NONE || g < 1 || g > 26) return 0;
    const S64 y = fe_sx[ch][b] - o * AP_XQ, glo = y - ap_edge(g + 1) * AP_XU, ghi = y - ap_edge(g) * AP_XU;
    if (glo <= A.ilo && A.ihi <= ghi) {
      if (sh) *sh = 4096;
      return 1;
    }
    if (A.ilo <= -AP_INF || A.ihi >= AP_INF) return 0;
    const double ps = ap_pshare(p, glo, ghi);
    if (sh) *sh = (int)(ps * 4096.0 + 0.5);
    return ps > 0.9 ? 2 : ps > 0.5 ? 3 : ps > 0.1 ? 4 : 5;
  }
  // (the same share for ABITS a)
  int ap_share(int p, int ch, int b, int a) const {
    const AbParLevel& A = apl[p];
    bool ok;
    const S64 o = ap_off4(p, b, &ok);
    if (!ok || fe_sx[ch][b] == FE_NONE || a < 1 || a > 26 || A.ilo <= -AP_INF || A.ihi >= AP_INF) return -1;
    const S64 y = fe_sx[ch][b] - o * AP_XQ, alo = y - ap_edge(a + 1) * AP_XU, ahi = y - ap_edge(a) * AP_XU;
    return (int)(ap_pshare(p, alo, ahi) * 4096.0 + 0.5);
  }
  // and its ABITS was v
  void ap_range(int p, int ch, int b, int v) {
    AbParLevel& A = apl[p];
    bool ok;
    const S64 o = ap_off4(p, b, &ok);
    if (!ok || fe_sx[ch][b] == FE_NONE || v < 1 || v > 26) return;
    const S64 y = fe_sx[ch][b] - o * AP_XQ, lo = v < 26 ? y - ap_edge(v + 1) * AP_XU : -AP_INF, hi = v > 1 ? y - ap_edge(v) * AP_XU : AP_INF;
    A.ilo = imax64(A.ilo, lo), A.ihi = imin64(A.ihi, hi);
    if (A.ilo >= A.ihi) A.ilo = lo, A.ihi = hi;  // (none: from this one on)
  }
  // the table's ABITS for band b at the fine energy x (-1 none), and how sure it is (*m, as
  // level_margin()'s)
  int ap_guess(int p, int b, S32 x, int* m) const {
    *m = 0;
    bool ok;
    const S32 o = ap_off(p, b, &ok);
    if (!ok) return abp[p][b].one ? 1 : -1;
    const S64 y = (S64)x - apl[p].pri - apl[p].d - o;
    const int g = ap_abits(y);
    const S64 lo = y - ap_edge(g), hi = ap_edge(g + 1) - 1 - y, mm = lo < hi ? lo : hi;
    int k = 0;
    while (k < 7 && mm >= ((S64)1 << k)) k++;
    *m = 1 + 8 * (lo >= hi) + k;
    return g;
  }
  // and its ABITS was v: the shifts at which the table would have said it count
  void ap_add(int p, int b, S32 x, int v) {
    AbParLevel& A = apl[p];
    bool ok;
    const S32 o = ap_off(p, b, &ok);
    if (!ok || v < 1 || v > 26) return;
    // (edge(v) <= x - pri - s - o < edge(v + 1): x - pri - o - edge(v + 1) < s <= x - pri - o - edge(v))
    const S64 y = (S64)x - A.pri - o;
    const S64 k0 = clip(y - ap_edge(v + 1) + 1 + AL_ND, AL_ND - AP_SH, AL_ND + AP_SH + 1),
              k1 = clip(y - ap_edge(v) + AL_ND, AL_ND - AP_SH - 1, AL_ND + AP_SH);
    // (as the staircases': a 16th of an ABITS's score off for each unit from the prior; the best,
    // the last one or one of those this ABITS raised; of equal ones the nearer the prior, then the
    // lower)
    auto score = [&](S64 k) { return 16 * (S64)A.sc[k] - (k > AL_ND ? k - AL_ND : AL_ND - k); };
    auto better = [&](S64 k, S64 j) {
      const S64 a = score(k), z = score(j);
      const S64 dk = k > AL_ND ? k - AL_ND : AL_ND - k, dj = j > AL_ND ? j - AL_ND : AL_ND - j;
      return a > z || (a == z && (dk < dj || (dk == dj && k < j)));
    };
    S64 bk = A.d + AL_ND;
    for (S64 k = k0; k <= k1; k++) {
      A.sc[k]++;
      if (k != bk && better(k, bk)) bk = k;
    }
    A.d = (S32)(bk - AL_ND);
  }
  // sc[i0..i1] each raised by inc: the most of them (8 at a time where AVX2 is)
  static U32 ap_raise(U32* sc, int i0, int i1, U32 inc) {
    U32 m = 0;
    int k = i0;
#ifdef DTSD_AVX2
    const __m256i vi = _mm256_set1_epi32((int)inc);
    __m256i vm = _mm256_setzero_si256();
    for (; k + 8 <= i1 + 1; k += 8) {
      const __m256i v = _mm256_add_epi32(_mm256_loadu_si256((const __m256i*)(sc + k)), vi);
      _mm256_storeu_si256((__m256i*)(sc + k), v);
      vm = _mm256_max_epu32(vm, v);
    }
    alignas(32) U32 m8[8];
    _mm256_store_si256((__m256i*)m8, vm);
    for (int i = 0; i < 8; i++) m = m8[i] > m ? m8[i] : m;
#endif
    for (; k <= i1; k++) {
      sc[k] += inc;
      m = sc[k] > m ? sc[k] : m;
    }
    return m;
  }
  // the stream's offset in each shape: an ABITS v of band b at whose offset lo to hi (as ap_commit()
  // has them) say it is, as a band's own scores go (from its first ABITS above 1; again where two in
  // a row lie past the scores, the level having moved)
  void ap_pool(int p, int b, int v, S64 lo, S64 hi) {
    AbPool& q = app[p];
    const U32 inc = apl[p].inc;
    if (q.set) {
      const S64 sh = ap_shape(q.k, b);
      if (hi - sh < (S64)q.c - AP_W || lo - sh > (S64)q.c + AP_W) {
        if (++q.out >= 2) q.set = 0;
      } else
        q.out = 0;
    }
    if (!q.set) {
      if (v < 2) return;
      const S64 m = ((lo > hi - 255 ? lo : hi - 255) + hi) >> 1;
      q.set = 1, q.out = 0, q.k = 0, q.c = (S32)(m - ap_shape(0, b));
      for (int k = 1; k < AP_NK; k++) q.best[k] = (S32)(m - ap_shape(k, b));
      memset(q.sc, 0, sizeof q.sc);
    }
    U32 mx[AP_NK];
    for (int k = 0; k < AP_NK; k++) {
      const S64 sh = ap_shape(k, b), cur = clip((S64)q.best[k] - q.c, -AP_W, AP_W) + AP_W;
      const S64 j0 = clip(lo - sh - q.c, -AP_W, AP_W + 1) + AP_W, j1 = clip(hi - sh - q.c, -AP_W - 1, AP_W) + AP_W;
      U32 best = q.sc[k][cur];
      S64 bo = cur;
      if (j0 <= j1) {  // (the best: the last one, or of those this raised the nearest it)
        const U32 m = ap_raise(q.sc[k], (int)j0, (int)j1, inc);
        best = q.sc[k][cur];
        if (m > best) {
          best = m, bo = -1;
          for (S64 j = j0; j <= j1; j++)
            if (q.sc[k][j] == best && (bo < 0 || (j > cur ? j - cur : cur - j) < (bo > cur ? bo - cur : cur - bo))) bo = j;
        }
      }
      q.best[k] = (S32)(bo - AP_W + q.c);
      mx[k] = best;
    }
    int kb = q.k;  // (another where it says more)
    for (int k = 0; k < AP_NK; k++)
      if (mx[k] > mx[kb]) kb = k;
    q.k = (U8)kb;
  }
  // pass p's subframe's ABITS all known (abl[p]'s obs): each band's offsets scored at its level, the
  // level's distance from the centre into the average
  void ap_commit(int p) {
    AbParLevel& A = apl[p];
    const AbLevel& L = abl[p];
    const S64 lv = (S64)A.pri + A.d;
    if (!A.anch) return;  // (a level of nothing yet: the stream's first subframe)
    if (!A.inc) A.inc = 1 << 10;
    for (int i = 0; i < L.nobs; i++) {
      AbPar& t = abp[p][L.obs[i].b];
      const int v = L.obs[i].v;
      if (v < 1 || v > 26) continue;
      const S64 x = (S64)L.obs[i].x - lv;
      const S64 lo = v < 26 ? x - ap_edge(v + 1) + 1 : -AP_FAR, hi = v > 1 ? x - ap_edge(v) : AP_FAR;
      ap_pool(p, L.obs[i].b, v, lo, hi);
      // (a band's scores start at its first ABITS above 1; again where two in a row lie past them:
      // the level has moved, as from a silence)
      if (t.set && (hi < (S64)t.c - AP_W || lo > (S64)t.c + AP_W) && ++t.out >= 2) t.set = 0;
      if (!t.set) {
        if (v < 2) {
          t.one = 1;
          continue;
        }
        t.set = 1, t.out = 0, t.c = t.o = (S32)(((lo > hi - 255 ? lo : hi - 255) + hi) >> 1);
        memset(t.sc, 0, sizeof t.sc);
      }
      const S64 i0 = clip(lo - t.c, -AP_W, AP_W + 1) + AP_W, i1 = clip(hi - t.c, -AP_W - 1, AP_W) + AP_W;
      if (i0 > i1) continue;
      t.out = 0;
      // (the best: the last one, or one of those the ABITS raised; of equal ones, the nearer it, then
      // the lower: the most of them, then of those the nearest)
      const S64 cur = t.o - t.c + AP_W;
      U32 best = ap_raise(t.sc, (int)i0, (int)i1, A.inc);
      if (t.sc[cur] > best) best = t.sc[cur];
      S64 bo = -1;
      if (t.sc[cur] == best) bo = cur;
      else
        for (S64 k = i0; k <= i1; k++)
          if (t.sc[k] == best && (bo < 0 || (k > cur ? k - cur : cur - k) < (bo > cur ? bo - cur : cur - bo))) bo = k;
      t.o = (S32)(bo - AP_W + t.c);
      A.inc += A.inc >> 10;  // (each ABITS: the older ones' scores 1023/1024 of the newer's)
      if (A.inc >= 1u << 20) {
        for (int c = 0; c < NSUB; c++)
          for (int k = 0; k <= 2 * AP_W; k++) abp[p][c].sc[k] >>= 10;
        for (int k = 0; k < AP_NK; k++)
          for (int j = 0; j <= 2 * AP_W; j++) app[p].sc[k][j] >>= 10;
        A.inc >>= 10;
      }
    }
    const S64 dd = (lv - A.cb) * 1024;
    A.drift = A.dset ? A.drift + (dd - A.drift) / 32 : dd;
    A.dset = 1;
  }
  // whether the table's guesses are the first ones: but where its misses, of the last 1024 or so
  // where both had one, are the staircases' and 128 more (format 77's: where they were fewer by
  // 2, from a stream's start on the staircases)
  bool ap_rule(int p) const { return apl[p].miss[1] < apl[p].miss[0] + 128; }
  // pass p's ABITS v: the staircases' guess sg, the table's tg
  void ap_score(int p, int sg, int tg, int v) {
    if (sg < 0 || tg < 0) return;
    U32* m = apl[p].miss;
    m[0] += v != sg, m[1] += v != tg;
    if (m[0] + m[1] >= 1024) m[0] >>= 1, m[1] >>= 1;
  }

  // the largest rise of subband b's energy from a subsubframe to the next (the ratio of the two,
  // each 1 more; 0 with one subsubframe), where it is (*tk, 1 to nssc - 1; 0 none)
  double rise_max(const CoreSub& s, int ch, int b, int* tk) const {
    double qm = 0;
    *tk = 0;
    for (int k = 1; k < s.nssc; k++) {
      S128 e0 = 1, e1 = 1;
      for (int j = 0; j < 8; j++) {
        const S64 x0 = X[ch][b][8 * (k - 1) + j], x1 = X[ch][b][8 * k + j];
        e0 += (S128)x0 * x0, e1 += (S128)x1 * x1;
      }
      const double q = (double)e1 / (double)e0;
      if (q > qm) qm = q, *tk = k;
    }
    return qm;
  }
  // The rise from a subsubframe to the next at which the encoders seen take a transient in subband
  // b: below 20 (where they predict), 8 (19 + b) / 19 times the energy (to 0.1% in each subband:
  // `s.2.dts`'s 2441 subbands below 20 that would gain by prediction and rise by it or more don't
  // predict, of the 216367 that rise less 130 don't; its TMODEs follow it but for 9 of the 2.27
  // million that don't predict, all within 2% of it; FFmpeg's master_audio_7.1_24bit.dts's as well,
  // but for its first subframe); from 20 up, 2000 times (since format 125: the Cymatics stream's
  // encoder takes 2719 of its 2721 transients there where the rise reaches it, and 88 more subbands
  // reach it; `s.2.dts`'s its one, the only subband there that rises 1500 times)
  static double rise_thr(int b) { return b < 20 ? 8.0 * (19 + b) / 19 : 2000.0; }
  // How subband b's energy rises against that, for its PMODE and TMODE (a sid context, tr:
  // model.inc): 0 by less than 20 eighths of a doubling (the largest rise; or one subsubframe), else
  // by the rise in eighths of a doubling past rise_thr(), floored: 1 -4 or less, 2 -3 or -2, 3 -1,
  // 4 0, 5 more (0 from subband 20 before format 125)
  struct Rise8 {  // (2^(r/8), r 0 to 48)
    double t[49];
    Rise8() {
      static const double R8[8] = {1.0, 1.0905077326652577, 1.189207115002721, 1.2968395546510096,
                                   1.4142135623730951, 1.5422108254079407, 1.681792830507429, 1.8340080864093424};
      for (int r = 0; r <= 48; r++) t[r] = ldexp(R8[r & 7], r >> 3);
    }
  };
  int pm_rise(const CoreSub& s, int ch, int b) const {
    static const Rise8 rise8;
    int tk;
    const double q = rise_max(s, ch, b, &tk);
    if (q < rise8.t[20]) return 0;
    const double u = q / rise_thr(b);  // (2^(d/8) at least, d the largest)
    return u >= rise8.t[1] ? 5 : u >= 1 ? 4 : 2 * u >= rise8.t[7] ? 3 : 2 * u >= rise8.t[5] ? 2 : 1;
  }
  // A lossless WAV's transient (TMODE) as encoders make it: where a subsubframe's energy is 8 times
  // the one before's at least, the largest such rise's (*tg, 1 to nssc - 1, else 0); how likely, the
  // class returned: 0 no such rise; 1 the subband predicts (the encoders seen make no transient
  // there); else 3 + 2 times the rise's doublings past 3 (to 2) + whether ABITS is 10 or more (the
  // likelier, the more of both; 2 from subband 20 up, before format 125)
  int tmode_rule(const CoreSub& s, int ch, int b, int* tg) {
    S128 e[NSSF];
    for (int k = 0; k < s.nssc; k++) {
      e[k] = 1;
      for (int j = 8 * k; j < 8 * k + 8; j++) e[k] += (S128)X[ch][b][j] * X[ch][b][j];
    }
    int best = 0, bh = -1;
    for (int k = 1; k < s.nssc; k++) {
      int h = 0;  // (the rise in doublings, to 6)
      while (h < 6 && e[k] >= (e[k - 1] << (h + 1))) h++;
      if (h > bh) bh = h, best = k;
    }
    *tg = 0;
    if (bh < 3) return 0;
    *tg = best;
    if (s.pmode[ch][b]) return 1;
    return 3 + 2 * imin(bh - 3, 2) + (s.abits[ch][b] >= 10);
  }
  // the 4 samples before the subframe's of channel ch's subband b (h[0] the last) as the encoder's
  // ADPCM had them: the decoder's (an encoder runs its ADPCM closed, so a lossless WAV's predictor,
  // PMODE and residual start from them), the audio's own where the scale factor search's rule is
  // taken (a decoded WAV's: its values are the decoder's, the decoder's history theirs before)
  void hist4(int ch, int b, S64* h) {
    const int closed = !ss_rule();
    for (int k = 0; k < 4; k++) h[k] = closed ? shl64(yh[ch][b][k], AQ_F) : xh[ch][b][k];
  }
  // the audio's values a scale factor scales (n of them into v): channel ch's subband b over its
  // subsubframes j0 to j1 (8 samples each), less the ADPCM prediction where the subband predicts:
  // from the 4 samples before the subframe as the encoder had them (hist4()), then from its own
  // (the subframe's decoder's samples aren't decoded yet)
  // (since format 206 the searches (the scale factors', the ABITS', the transients') see a decoded
  // WAV's subbands 0 to 3 less their fits' corrections, where those fits have been the index more
  // often than the decode's own by 64 (by 4 and 16, as the indexes take them, FATE's XCH sample
  // with its WAV 36 bytes bigger), the subframe's values in place of the decoded ones before them,
  // which the side information comes before: xcv, made for the subframe from xcv_t - 1. Since
  // format 207 their ADPCM history, the 4 values before the subframe, the last subframe's corrected
  // values too where it had them (xhc, else hist4()'s), and the ADPCM predictor search sees them
  // with it: by those values with the audio's history, 340 bytes bigger in all)
  S64 xcv[NCH][B1_B][NSMP], xcv_t[NCH][B1_B], xhc[NCH][B1_B][4];
  const S64* xs_vals(int ch, int b) {
    if (b >= B1_B || !bound[ch] || !(x96a || ss_rule())) return X[ch][b];
    if (b == 0 ? !jx_more(b0r, 64, 1) : !jx_more(b1r, 64, 1)) return X[ch][b];
    S64* const o = xcv[ch][b];
    if (xcv_t[ch][b] == t0 + 1) return o;
    const bool hv = ss_rule() && xp_t[ch] && xcv_t[ch][b] == xp_t[ch] && xp_t[ch] - 1 + xp_n[ch] == t0 && xp_n[ch] >= 4;
    S64 hb[4];
    hist4(ch, b, hb);
    for (int k = 0; k < 4; k++) xhc[ch][b][k] = hv ? o[xp_n[ch] - 1 - k] : hb[k];
    xcv_t[ch][b] = t0 + 1;
    const int n = nsmp;
    b0_next(ch);
    if (b == 0) {
      for (int j = 0; j < n; j++) {
        S64 f[B0_N];
        // (since format 247 the subframe's values before the sample are the fit's own, and their
        // differences its corrections)
        for (int k = 0; k < 16; k++) {
          const int t = j - 1 - k;
          f[k] = t >= 0 ? o[t] : b0y[ch][-1 - t];
        }
        f[16] = X[ch][0][j];
        for (int k = 0; k < 8; k++) {
          const int t = j - 1 - k;
          f[17 + k] = t >= 0 ? X[ch][0][t] - o[t] : b0w[ch][-1 - t] - b0y[ch][-1 - t];
        }
        for (int k = 0; k < B0_F; k++) f[25 + k] = j + 1 + k < n ? X[ch][0][j + 1 + k] : b0nx[ch][0][j + 1 + k - n];
        f[25 + B0_F] = bind.alt[ch] && gsel[ch] ? X[ch][0][j] : 0;
        o[j] = X[ch][0][j] - b0fit.predict(f);
      }
    } else {
      auto xa = [&](int bb, int t) -> S64 { return t < 0 ? (t >= -16 ? xprv[ch][bb][16 + t] : 0) : t < n ? X[ch][bb][t] : b0nx[ch][bb][t - n]; };
      for (int j = 0; j < n; j++) {
        S64 f1[B1_N];
        f1[0] = X[ch][b][j];
        for (int k = 1; k <= 6; k++) f1[k] = xa(b, j - 2 * k) + xa(b, j + 2 * k);
        f1[7] = xa(0, j - 8) + xa(0, j + 8);
        f1[8] = xa(0, j - 10) + xa(0, j + 10);
        f1[9] = bind.alt[ch] && gsel[ch] ? X[ch][b][j] : 0;
        o[j] = X[ch][b][j] - b1fit.predict(f1);
      }
    }
    return o;
  }
  int scale_values(const CoreSub& s, int ch, int b, int j0, int j1, S64* v) {
    S64 h[4];
    const S64* const xs = xs_vals(ch, b);
    if (xs != X[ch][b]) for (int k = 0; k < 4; k++) h[k] = xhc[ch][b][k];
    else hist4(ch, b, h);
    const int pm = s.pmode[ch][b], pvq = s.pvq[ch][b];
    int n = 0;
    for (int j = 0; j < j1 * 8; j++) {
      const S64 x = xs[j];
      if (j >= j0 * 8) v[n++] = pm ? x - adpcm_pred_x(pvq, h) : x;
      h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = x;
    }
    return n;
  }

  // --- the code books' indexes ----------------------------------------------------------------------

  // A rank r in 0..2^nb - 1 (nb <= RANK_BITS), vqr's contexts selected (from D): its bucket (0; 1;
  // 2-3; 4-7; ...) in unary, then its bits below the bucket's top. Past the first, whether it is
  // past bucket t's top (r >= 2^t) goes by how far the next bucket's first candidate (of the n, c,
  // by their keys) lies from the best against this one's (gr, the contexts selected again): where
  // the encoder's arithmetic makes another its choice, the nearer ones are likelier, and how many
  // lie near goes by where the keys jump (`s.2.dts`'s core 0.7% smaller)
  template <class F, class V>
  int code_rank(F& f, int r, int nb, V& D, const KeyIx* c, int n, const double* qr = nullptr) {
    // (qr: each rank's probability, the outside prediction of each decision, its stretch doubled)
    auto setp = [&](int lo, int mid, int hi) {
      if (!qr) return;
      double a = 0, t = 0;
      for (int i = lo; i < hi && i < n; i++) t += qr[i], a += i >= mid ? qr[i] : 0;
      const int p0 = t > 0 ? clip((int)((1.0 - a / t) * CM_PONE + 0.5), 1, CM_PONE - 1) : CM_PHALF;
      f.prp = cm_pclip(cm_squash(2 * cm_stretch(p0)));
    };
    const int bk = ENC ? bit_len((U64)r) : 0;
    int t = 0;
    S128 sk[64];  // (the keys, sorted, once past the first bucket)
    const int ns = n < 64 ? n : 64;
    while (t < nb) {
      if (t == 1) {
        // (the least 33 of the first ns, sorted: the gaps read sk[0] and sk[1 << t] under ns, the
        // 33rd at the most; each key put after those not above it, found by halving, the last out
        // where they are 33, one not under the last not taken)
        const int K = ns < 33 ? ns : 33;
        int m = 0;
        for (int i = 0; i < ns; i++) {
          const S128 x = c[i].k;
          if (m == K && !(x < sk[K - 1])) continue;
          int a = 0;  // (the last not above it, each halving's step a move, then past it)
          if (m) {
            for (int nn = m; nn > 1;) {
              const int h = nn >> 1;
              a = sk[a + h] > x ? a : a + h, nn -= h;
            }
            a += !(sk[a] > x);
          }
          for (int q = m < K ? m : K - 1; q > a; q--) sk[q] = sk[q - 1];
          sk[a] = x;
          if (m < K) m++;
        }
      }
      if (t >= 1) {
        D.gr = 7;
        if ((1 << t) < ns) {  // (the gaps' ratio in doublings: 0 within 2, 6 by 64 or more)
          const S128 a = sk[1 << t] - sk[0], g = sk[1 << (t - 1)] - sk[0];
          D.gr = !g ? (a ? 6 : 0) : 0;
          if (g)
            while (D.gr < 6 && a >= g << (D.gr + 1)) D.gr++;
        }
        B::sel(f, D);
      }
      setp(t ? 1 << (t - 1) : 0, 1 << t, n);
      if (!f.bit(VN_BKT + t, ENC && bk > t)) break;
      t++;
    }
    if (t < 2) {
      f.prp = -1;
      return t;
    }
    int m = 1;
    for (int p = 0; p < t - 1; p++) {
      const int sh = t - 2 - p;
      setp(m << (sh + 1), (2 * m + 1) << sh, (m + 1) << (sh + 1));
      m = 2 * m + f.bit(VN_BIT + 3 * t + imin(p, 2), ENC && ((r >> sh) & 1));
    }
    f.prp = -1;
    return m;
  }
  // the rank of index v among the n candidates (c), or the index of the rank coded (d); kind kd, the
  // subband's last rank of the kind lh (lrank's, or X96's)
  // (mu > 0: how far the best beats the next against mu, not against the best, while that has been
  // wrong where sure (8 or more) no more than 2 times more often than the other: a decoded WAV's
  // vectors are nearly its own, and miss at near ties by the best's distance)
  U32 hvs[2];  // (the misses where each was sure: against the best, against mu)
  U32 hrs[2];  // (code_hfvq(): which ranked the encoder's group higher, the values as they are or scaled into its scale factor's region)
  U32 hpw[2];  // (code_hfvq(): where a group wasn't the first, the vectors' order that ranked the encoder's higher, the values as they are or moved)
  // A lossless WAV's HF VQ subbands at the core's rate (code_hfvq()): the groups and the entries by
  // a Monte Carlo posterior too, the encoder's choice made on samples of its noisy values. The noise
  // is drawn about each value at its deviation (in the top subband 3 2^-40 of the bottom subband's
  // binade's square, hf_stair2()'s, in subbands 28-30 2^-41 of the square of the level along the
  // subband's FFT path, plev's, 2^-40 before format 98), the samples whose mean square the scale
  // factor's region (the RMS rule's, code_scale()'s) doesn't hold left out; each sample's group the
  // scores' rule's (hf_group_score()'s, the scores as the model has learned them), its entry the
  // group's nearest.
  // The counts, with a prior of MC_A to each per MC_N kept, give each candidate's probability, and
  // each decision of its rank (code_rank()) the probability of its outcome as vqr's outside
  // prediction, its stretch doubled; the entry's probabilities are those of the samples that took
  // the encoder's group, or where fewer than MC_NG did, the group's nearest entries of all the
  // samples. Taken alone, the posterior codes about as the model does (3 MB of `s.2.dts`'s middle:
  // its top subband's groups 407 bytes against the model's 420, the entries 457 against 459), and
  // the two differ: mixed at a fixed weight, 6% less than either. As the outside prediction,
  // `s.2.dts`'s core 0.72% smaller (the top subband's alone, the stretch as it is, the prior 1/4);
  // doubled, the prior 1/20, 0.25% more (by 3 0.01% less, by 4 0.04%); more passes where the region
  // leaves few, 0.18% (format 94's to 256 kept, at most 512, 0.19% more; since format 96 to MC_T, at
  // most MC_K, 0.20% more again, to MC_P passes rather than 8 0.10%, the prior 1/80 0.02%; 64 passes,
  // 0.01% more; the top subband's noise at 2, 3.25, 3.5 or 4 2^-40, 0.15%, 0.02%, 0.05% and 0.10%
  // bigger); subbands 28-30 too, 0.27% (since format 98 their noise at 2^-41, 0.05% smaller; at
  // 2^-42 0.02%, 2^-43 or 2^-39 bigger; their scale factors' noise at half of SP_K2 bigger, at twice
  // the same; their noise at 2^-38 0.11% less; at format 88's 2^-44, the short streams 0.17%
  // bigger): 81703 bytes to 80550
  // in format 93, 3 MB of its middle 0.9% smaller, its first 3 MB 0.2%, the rest as they were. The
  // top subband's noise at 2 or 4 2^-40, 0.14% and 0.02% bigger; with heavier tails (Laplace's,
  // Student's t with 5 or 3 degrees of freedom, at the same variance), the short streams 1-5 bytes
  // bigger; the scores not learning from a miss the samples gave 1/2 or more, bigger (from 1/20, 15
  // bytes in the short streams); the samples' groups by the scores weighed
  // as the model's are (gw), the same; the posterior's first as the near-tie count's context, bigger.
  // A stop once MC_B samples agree on both, 5 bytes more; with it and the scores' sums in AVX2,
  // `s.2.dts`'s core compresses in 61 seconds where format 92's took 38 (100 without them). Since
  // format 96 the samples are made four at a time, the scores' least found in AVX2 and the entries'
  // nearest by 64-bit keys (hf_near()), the same in a third less time (3 MB of `s.2.dts`'s middle in
  // 1.27 seconds where format 95's took 1.93): four times the samples, about as fast. The samples:
  // MC_Q's 256 quantiles in an order of each value's own, a pass taking them in another pairing (all
  // in IEEE's basic arithmetic, the scores' products and sums in the same order in the AVX2 build and
  // the plain one)
  static constexpr int MC_N = 256, MC_K = 2048, MC_B = 32, MC_P = 32, MC_T = 1024, MC_NG = 16;
  static constexpr double MC_A = 0.0125;
  double mcz[MC_N][16];      // (the noise's samples)
  double mczt[16][MC_N + 4];  // (the same by value, the first 4 again at the end)
  bool mc_made;               // (made where hf_mc() or sf_mc() first asks: a run without the WAV never does)
  // MC's samples: the quantiles in an order of each value's own, by an LCG's Fisher-Yates
  void mc_make() {
    U64 rs = 0x243F6A8885A308D3ull;
    for (int j = 0; j < 16; j++) {
      int pm[MC_N];
      for (int t = 0; t < MC_N; t++) pm[t] = t;
      for (int t = MC_N - 1; t > 0; t--) {
        rs = rs * 6364136223846793005ull + 1442695040888963407ull;
        const int u = (int)((rs >> 33) % (U64)(t + 1)), w = pm[t];
        pm[t] = pm[u], pm[u] = w;
      }
      for (int t = 0; t < MC_N; t++) mcz[t][j] = MC_Q[pm[t]];
      for (int t = 0; t < MC_N + 4; t++) mczt[j][t] = mcz[t & (MC_N - 1)][j];
    }
    mc_made = true;
  }
  S64 mcy[MC_K][16];         // (the samples kept, the encoder's group and entry for each)
  int mcg[MC_K], mce[MC_K];
  // (the entry of group g nearest y, hf_dists()'s least, the first of equals: as each distance is
  // 256 y y + 2^21 sc (2^11 sc e - y v), e the entry's energy, by the latter in 64 bits where
  // 0 < sc < 2^31 and |y| < 2^40 (sm: known to be), 2^11 sc e within 2^60 and y v 2^51)
  static int hf_near(int g, const S64* y, S64 sc, bool sm = false) {
    const HfEnergies& hf_energies = hf_energies_get();
    if (!sm) {
      S64 mx = 0;
      for (int j = 0; j < 16; j++) mx |= y[j] < 0 ? -y[j] : y[j];
      sm = mx < (S64)1 << 40;
    }
    if (sc < 1 || sc >= (S64)1 << 31 || !sm) {
      S128 dd[32];
      hf_dists(g, y, 16, sc, dd);
      int be = 0;
      for (int i = 1; i < 32; i++) be = dd[i] < dd[be] ? i : be;
      return be;
    }
    alignas(32) double a[32];
    hf_gdots(g, y, 16, a);
    const S32* const ee = hf_energies.e[1] + g * 32;
#ifdef DTSD_AVX2  // (the keys in 64 bits, the dot products' by the magic number 1.5 2^52 as |y v| < 2^51; the least's first)
    const __m256d mg = _mm256_set1_pd(6755399441055744.0);
    const __m256i mgi = _mm256_castpd_si256(mg), sv = _mm256_set1_epi64x(sc);
    __m256i k[8];
    for (int i = 0; i < 8; i++)
      k[i] = _mm256_sub_epi64(_mm256_slli_epi64(_mm256_mul_epu32(_mm256_cvtepu32_epi64(_mm_loadu_si128((const __m128i*)(ee + 4 * i))), sv), 11),
                              _mm256_sub_epi64(_mm256_castpd_si256(_mm256_add_pd(_mm256_load_pd(a + 4 * i), mg)), mgi));
    __m256i m = k[0];
    for (int i = 1; i < 8; i++) m = _mm256_blendv_epi8(m, k[i], _mm256_cmpgt_epi64(m, k[i]));
    __m256i w = _mm256_permute4x64_epi64(m, 0x4E);
    m = _mm256_blendv_epi8(m, w, _mm256_cmpgt_epi64(m, w));
    w = _mm256_permute4x64_epi64(m, 0xB1);
    m = _mm256_blendv_epi8(m, w, _mm256_cmpgt_epi64(m, w));
    U32 eq = 0;
    for (int i = 0; i < 8; i++) eq |= (U32)_mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(k[i], m))) << (4 * i);
    return __builtin_ctz(eq);
#else
    int be = 0;
    S64 bk = ((S64)ee[0] * sc << 11) - (S64)a[0];
    for (int i = 1; i < 32; i++) {
      const S64 k = ((S64)ee[i] * sc << 11) - (S64)a[i];
      if (k < bk) be = i, bk = k;
    }
    return be;
#endif
  }
  // hf_mc(): the encoder's values sampled about x, the noise's deviation sg at each, those whose mean
  // square lies in lo2..hi2 kept (to MC_K), each one's group by the scores' rule (hf_group_score()'s,
  // in doubles) and its entry there; a block of MC_B at a time, of MC_N in a pass, a pass taking the
  // values' samples in another pairing, until MC_B kept agree, or after a pass MC_T are kept, or MC_P
  // passes, or 8 with none kept; how many were kept
  int hf_mc(const S64* x, const double* sg, double lo2, double hi2, S64 sc) {
    if (!mc_made) mc_make();
    alignas(32) double kq[32], wt[16][32];
    for (int q = 0; q < 32; q++) {
      double w2 = 0;
      for (int j = 0; j < 16; j++) w2 += (double)hgw[q][j] * (double)hgw[q][j], wt[j][q] = (double)hgw[q][j];
      kq[q] = (double)sc * (ldexp(w2, AQ_F) + ldexp((double)hge[q], 32 - AQ_F)) / 16384.0;
    }
    int mk = 0;
    bool same = true;
#ifdef DTSD_AVX2  // (four samples at a time, where each value lies within 2^51: x within 2^50, the noise 2^49)
    S64 mx = 0;
    double sm = 0;
    for (int j = 0; j < 16; j++) mx |= x[j] < 0 ? -x[j] : x[j], sm = sm < fabs(sg[j]) ? fabs(sg[j]) : sm;
    const bool v4 = mx < (S64)1 << 50 && sm < 70368744177664.0;  // (|MC_Q| < 3: 2^46)
    const bool ys = mx < (S64)1 << 39 && sm < 68719476736.0;    // (and the samples within 2^40: 2^36)
    alignas(32) S64 y4[16][4];
    alignas(32) double ms4[4];
#else
    const bool ys = false;
#endif
    for (int pass = 0; pass < MC_P; pass++) {
      for (int t0 = 0; t0 < MC_N; t0 += MC_B) {
        for (int t = t0; t < t0 + MC_B && mk < MC_K; t++) {
          S64* y = mcy[mk];
          double ms = 0;
#ifdef DTSD_AVX2
          if (v4) {
            if (!(t & 3)) {  // (as below, the rounding by truncation, to 64 bits and back by the magic number 1.5 2^52)
              const __m256d mg = _mm256_set1_pd(6755399441055744.0), hp = _mm256_set1_pd(0.5), hn = _mm256_set1_pd(-0.5);
              const __m256i mgi = _mm256_castpd_si256(mg);
              __m256d s = _mm256_setzero_pd();
              for (int j = 0; j < 16; j++) {
                const __m256d e = _mm256_mul_pd(_mm256_set1_pd(sg[j]), _mm256_loadu_pd(mczt[j] + ((t + pass * (53 * j + 1)) & (MC_N - 1))));
                const __m256d r = _mm256_round_pd(_mm256_add_pd(e, _mm256_blendv_pd(hn, hp, _mm256_cmp_pd(e, _mm256_setzero_pd(), _CMP_GE_OQ))),
                                                  _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC);
                const __m256i v = _mm256_add_epi64(_mm256_set1_epi64x(x[j]), _mm256_sub_epi64(_mm256_castpd_si256(_mm256_add_pd(r, mg)), mgi));
                _mm256_store_si256((__m256i*)y4[j], v);
                const __m256d vd = _mm256_sub_pd(_mm256_castsi256_pd(_mm256_add_epi64(v, mgi)), mg);
                s = _mm256_add_pd(s, _mm256_mul_pd(vd, vd));
              }
              _mm256_store_pd(ms4, s);
            }
            for (int j = 0; j < 16; j++) y[j] = y4[j][t & 3];
            ms = ms4[t & 3];
          } else
#endif
          for (int j = 0; j < 16; j++) {
            const double e = sg[j] * mcz[(t + pass * (53 * j + 1)) & (MC_N - 1)][j];
            y[j] = x[j] + (S64)(e + (e >= 0 ? 0.5 : -0.5));
            ms += (double)y[j] * (double)y[j];
          }
          ms /= 16;
          if (ms < lo2 || ms >= hi2) continue;
          int bq = 0;  // (the least of kq - y.W, the first of equals: the products and sums in order, as the plain C++'s)
#ifdef DTSD_AVX2
          __m256d a0 = _mm256_setzero_pd(), a1 = a0, a2 = a0, a3 = a0, a4 = a0, a5 = a0, a6 = a0, a7 = a0;
          for (int j = 0; j < 16; j++) {
            const __m256d v = _mm256_set1_pd((double)y[j]);
            const double* const w = wt[j];
            a0 = _mm256_add_pd(a0, _mm256_mul_pd(v, _mm256_load_pd(w))), a1 = _mm256_add_pd(a1, _mm256_mul_pd(v, _mm256_load_pd(w + 4)));
            a2 = _mm256_add_pd(a2, _mm256_mul_pd(v, _mm256_load_pd(w + 8))), a3 = _mm256_add_pd(a3, _mm256_mul_pd(v, _mm256_load_pd(w + 12)));
            a4 = _mm256_add_pd(a4, _mm256_mul_pd(v, _mm256_load_pd(w + 16))), a5 = _mm256_add_pd(a5, _mm256_mul_pd(v, _mm256_load_pd(w + 20)));
            a6 = _mm256_add_pd(a6, _mm256_mul_pd(v, _mm256_load_pd(w + 24))), a7 = _mm256_add_pd(a7, _mm256_mul_pd(v, _mm256_load_pd(w + 28)));
          }
          a0 = _mm256_sub_pd(_mm256_load_pd(kq), a0), a1 = _mm256_sub_pd(_mm256_load_pd(kq + 4), a1);
          a2 = _mm256_sub_pd(_mm256_load_pd(kq + 8), a2), a3 = _mm256_sub_pd(_mm256_load_pd(kq + 12), a3);
          a4 = _mm256_sub_pd(_mm256_load_pd(kq + 16), a4), a5 = _mm256_sub_pd(_mm256_load_pd(kq + 20), a5);
          a6 = _mm256_sub_pd(_mm256_load_pd(kq + 24), a6), a7 = _mm256_sub_pd(_mm256_load_pd(kq + 28), a7);
          __m256d m = _mm256_min_pd(_mm256_min_pd(_mm256_min_pd(a0, a1), _mm256_min_pd(a2, a3)), _mm256_min_pd(_mm256_min_pd(a4, a5), _mm256_min_pd(a6, a7)));
          m = _mm256_min_pd(m, _mm256_permute2f128_pd(m, m, 1));
          m = _mm256_min_pd(m, _mm256_permute_pd(m, 5));  // (the least in each lane; the first lane equal to it)
          bq = __builtin_ctz((U32)_mm256_movemask_pd(_mm256_cmp_pd(a0, m, _CMP_EQ_OQ)) | (U32)_mm256_movemask_pd(_mm256_cmp_pd(a1, m, _CMP_EQ_OQ)) << 4 |
                             (U32)_mm256_movemask_pd(_mm256_cmp_pd(a2, m, _CMP_EQ_OQ)) << 8 | (U32)_mm256_movemask_pd(_mm256_cmp_pd(a3, m, _CMP_EQ_OQ)) << 12 |
                             (U32)_mm256_movemask_pd(_mm256_cmp_pd(a4, m, _CMP_EQ_OQ)) << 16 | (U32)_mm256_movemask_pd(_mm256_cmp_pd(a5, m, _CMP_EQ_OQ)) << 20 |
                             (U32)_mm256_movemask_pd(_mm256_cmp_pd(a6, m, _CMP_EQ_OQ)) << 24 | (U32)_mm256_movemask_pd(_mm256_cmp_pd(a7, m, _CMP_EQ_OQ)) << 28);
#else
          double dt[32];
          for (int q = 0; q < 32; q++) {
            double a = 0;
            for (int j = 0; j < 16; j++) a += (double)y[j] * wt[j][q];
            dt[q] = kq[q] - a;
          }
          for (int q = 1; q < 32; q++)
            if (dt[q] < dt[bq]) bq = q;
#endif
          const int be = hf_near(bq, y, sc, ys);
          mcg[mk] = bq, mce[mk] = be;
          same = same && (!mk || (bq == mcg[0] && be == mce[0]));
          mk++;
        }
        if (mk >= MC_K || (same && mk >= MC_B)) return mk;
      }
      if (mk >= MC_T || (!mk && pass >= 7)) return mk;  // (none kept in 8 passes: none to be had)
    }
    return mk;
  }
  // (mlu > 0: ml's unit)
  // (ord: where given, the ranks' order instead of the keys', which the margins go by: each
  // candidate's, by its index)
  int code_cand(int n, int nb, int v, int kd, int ch, int b, int gn, S128 mu = 0, S128 mlu = 0, const S128* ord = nullptr,
                const double* pq = nullptr) {
    return code_cand(n, nb, v, kd, ch, b, gn, lrank[ch][b][kd], mu, mlu, ord, pq);
  }
  int code_cand(int n, int nb, int v, int kd, int ch, int b, int gn, U8& lh, S128 mu = 0, S128 mlu = 0, const S128* ord = nullptr,
                const double* pq = nullptr, bool nw = false) {
    M_vqr_v D;
    D.kd = kd;
    D.cc = chan_class(ch);
    D.bd = b;
    const int mr = key_margin(cand, n), ml = mu > 0 ? key_margin_u(cand, n, mu) : 0;
    D.mg = mu > 0 && hvs[1] <= hvs[0] + 2 ? ml : mr;
    D.ml = mlu > 0 ? key_margin_u(cand, n, mlu, 25, 14) : 15;
    D.nc = 6;
    if (mlu > 0 && (kd == VK_HFV || kd == VK_HFG)) {  // (how many are near ties with the nearest: where
                                                      // the encoder's arithmetic makes another its choice,
                                                      // which one; the groups' too, in their unit's terms:
                                                      // `s.2.dts`'s core 0.06% smaller; within 2^-20 of
                                                      // the unit for the groups and 2^-19 for the
                                                      // vectors, from 2^-18 for both, 0.18% more)
      S128 d1 = cand[0].k;
      for (int i = 1; i < n; i++) d1 = cand[i].k < d1 ? cand[i].k : d1;
      int c = -1;
      const S128 tie = mlu >> (kd == VK_HFG ? 20 : 19);
      for (int i = 0; i < n; i++) c += cand[i].k - d1 <= tie;
      D.nc = c <= 2 ? c : c <= 4 ? 3 : c <= 8 ? 4 : 5;
    }
    D.gn = gn;
    D.lh = lh;
    D.gr = 7;
    if (ord)
      for (int i = 0; i < n; i++) cand[i].k = ord[cand[i].i];
    if (ord && mlu > 0) {  // (and ml in the order's terms: the second's boundary key against the unit,
                           // the groups' 2^-22 of it, the vectors' 2^-5, as their W, in 512ths of the
                           // vectors' units, run to the power 1.5: `s.2.dts`'s core 0.5% smaller; 0
                           // where the rest tie with the first)
      S128 k2 = -1;
      for (int i = 0; i < n; i++)
        if (cand[i].k >= 0 && (k2 < 0 || cand[i].k < k2)) k2 = cand[i].k;
      S128 u = mlu >> (kd == VK_HFG ? 22 : 5);
      if (u < 1) u = 1;
      D.ml = k2 < 0 ? 0 : imin(near_bucket(k2, u, 25), 13);
    }
    // (pq, each candidate's probability, by rank; and how sure that is, mq, the likeliest one's
    // probability, which selects the first mixer's weights and a table's rows: how far to trust the
    // posterior goes with how sure it is. Since format 99: `s.2.dts`'s core 0.07% smaller, 0.11%
    // with vqr tuned again, the short streams 0.03%; the likeliest one's against the first in the
    // order too, or 5 or 12 classes rather than 8, the same; in the other mixers' indexes, bigger)
    double qr[64];
    D.mq = 0;
    if (pq) {
      int ix[64];
      for (int a = 0; a < n; a++) {
        int k = a;
        for (; k > 0 && key_less(cand[a], cand[ix[k - 1]]); k--) ix[k] = ix[k - 1];
        ix[k] = a;
      }
      for (int k = 0; k < n; k++) qr[k] = pq[cand[ix[k]].i];
      double pt = qr[0];
      for (int k = 1; k < n; k++) pt = qr[k] > pt ? qr[k] : pt;
      D.mq = 1 + (pt < 0.3 ? 0 : pt < 0.45 ? 1 : pt < 0.6 ? 2 : pt < 0.75 ? 3 : pt < 0.9 ? 4 : pt < 0.97 ? 5 : pt < 0.995 ? 6 : 7);
    }
    int at = 0;
    if (ENC)
      while (cand[at].i != v) at++;
    const int r0 = ENC ? rank_of(cand, n, at) : 0;
    int r;
    if (kd == VK_PVQ || kd == VK_PVE) {  // (the predictors' ranks, by the vqp family: format 116; vpd's where the WAV is decoded)
      if (nw) {  // (since format 167 a channel the WAV doesn't bind: a family of its own, vpn)
        M_vpn_v E;
#define M_COPY(f) E.f = D.f;
        M_vqr_VARS(M_COPY)
#undef M_COPY
        B::sel(f_vpn, E);
        r = code_rank(f_vpn, r0, nb, E, cand, n, pq ? qr : nullptr);
      } else if (dw_rule()) {
        M_vpd_v E;
#define M_COPY(f) E.f = D.f;
        M_vqr_VARS(M_COPY)
#undef M_COPY
        B::sel(f_vpd, E);
        r = code_rank(f_vpd, r0, nb, E, cand, n, pq ? qr : nullptr);
      } else {
        M_vqp_v E;
#define M_COPY(f) E.f = D.f;
        M_vqr_VARS(M_COPY)
#undef M_COPY
        B::sel(f_vqp, E);
        r = code_rank(f_vqp, r0, nb, E, cand, n, pq ? qr : nullptr);
      }
    } else {
      B::sel(f_vqr, D);
      r = code_rank(f_vqr, r0, nb, D, cand, n, pq ? qr : nullptr);
    }
    if (!ENC) v = select_rank(cand, n, r);
    if (mu > 0 && r) {
      hvs[0] += mr >= 8, hvs[1] += ml >= 8;
      if (hvs[0] + hvs[1] > 4096) hvs[0] >>= 1, hvs[1] >>= 1;
    }
    lh = r ? 2 : 1;
    n_vq[kd]++;
    n_vqhit[kd] += !r;
    return v;
  }
  // The ADPCM predictor's search, as the encoder's: the two stages (anal.inc's pvq_block_dist()),
  // but where the nearest of all has been the predictor clearly more often (another encoder's)
  bool pv_nearest() const { return pvr[1] > pvr[0] + 64 + pvr[0] / 8; }
  // the predictor it would choose for the coefficients alpha, the entries' distances d
  int pvq_first(const S64* alpha, const S64* d) const {
    int g = 0;
    if (pv_nearest()) {
      for (int q = 1; q < 4096; q++)
        if (d[q] < d[g]) g = q;
      return g;
    }
    S64 bd = pvq_block_dist(0, alpha);
    for (int k = 1; k < 64; k++) {
      const S64 x = pvq_block_dist(k, alpha);
      if (x < bd) bd = x, g = k;
    }
    int e = g * 64;
    for (int q = e + 1; q < g * 64 + 64; q++)
      if (d[q] < d[e]) e = q;
    return e;
  }
  // (the same, the distances it reads alone made, into d: all where pv_nearest(), else the nearest
  // codeword's block's 64; pmode_gain()'s and je_gains()'s, which read no more of them: with a
  // decoded WAV's, 64 entries rather than 4096 for each subband PMODE codes, the same output)
  int pvq_first_of(const S64* alpha, S64* d) const {
    if (pv_nearest()) pvq_dists(alpha, d);
    else {
      int g = 0;
      S64 bd = pvq_block_dist(0, alpha);
      for (int k = 1; k < 64; k++) {
        const S64 x = pvq_block_dist(k, alpha);
        if (x < bd) bd = x, g = k;
      }
      pvq_dists_block(alpha, d, g);
    }
    return pvq_first(alpha, d);
  }
  // Predictor v (index of the code book) for the coefficients alpha, the entries' distances d: its
  // block's rank (by the codewords, or by each one's nearest entry: pv_nearest()) and its rank in
  // the block (by d); fit, where >= 0, first in both (a decoded WAV's: code_pvq()); gn vqr's, the
  // subband's last ranks of the two lb, le. The rule's tallies kept.
  int code_pvq2(const S64* alpha, const S64* d, int fit, int v, int ch, int b, int gn, U8& lb, U8& le, const int* more = nullptr,
                int nmore = 0) {
    const bool nr = pv_nearest();
    int g0 = 0, q0 = 0;  // (the two stages' first, the nearest of all)
    S64 bd = -1;
    for (int k = 0; k < 64; k++) {
      S64 m = d[k * 64];
      int mq = k * 64;
      for (int q = k * 64 + 1; q < k * 64 + 64; q++)
        if (d[q] < m) m = d[q], mq = q;
      if (d[mq] < d[q0]) q0 = mq;
      const S64 x = pvq_block_dist(k, alpha);
      if (bd < 0 || x < bd) bd = x, g0 = k;
      cand[k].k = nr ? m : x, cand[k].i = k;
    }
    // (more: other fits after it, each first after those before it)
    const int nf = fit >= 0 ? 1 + nmore : 0;
    for (int i = 0; i < nf; i++) {
      const int q = i ? more[i - 1] : fit;
      if (cand[q >> 6].k > -(S64)(nf - i)) cand[q >> 6].k = -(S64)(nf - i);
    }
    const S64 h0 = n_vqhit[VK_PVQ] + n_vqhit[VK_PVE];
    const int g = code_cand(64, 6, ENC ? v >> 6 : 0, VK_PVQ, ch, b, gn, lb);
    for (int i = 0; i < 64; i++) cand[i].k = d[g * 64 + i], cand[i].i = i;
    for (int i = 0; i < nf; i++) {
      const int q = i ? more[i - 1] : fit;
      if (q >> 6 == g && cand[q & 63].k > -(S64)(nf - i)) cand[q & 63].k = -(S64)(nf - i);
    }
    v = g * 64 + code_cand(64, 6, ENC ? v & 63 : 0, VK_PVE, ch, b, gn, le);
    n_pv++;
    n_pvhit += (S64)(n_vqhit[VK_PVQ] + n_vqhit[VK_PVE]) == h0 + 2;
    int e0 = g0 * 64;
    for (int q = e0 + 1; q < g0 * 64 + 64; q++)
      if (d[q] < d[e0]) e0 = q;
    pvr[0] += e0 == v, pvr[1] += q0 == v;
    if (pvr[0] + pvr[1] >= 1u << 16) pvr[0] >>= 1, pvr[1] >>= 1;
    return v;
  }
  // (since format 162) the stream's ratio of the parts' energies to their cells' centres, from 1, 0 or
  // more (nw_cell())
  // (since format 164) the louder 8's rule, `dtswavsample16.wav`'s encoder's: the scale factor
  // the entry nearest the RMS of the louder of the part's 8-blocks (its subsubframes' values), 88%
  // of its scale factors, 95% of those of ABITS 8 or more (the part's RMS at its best ratio 49%):
  // that 8-block's cell, as nw_cell()'s for 8 values, its ratio the stream's own (nw_g8())
  double nw_g8(void) const {
    const double g = (nw_cgs + 4.0) / (nw_cgn + 4.0);
    return g > 0.0 ? g : 0.0;
  }
  void nw_cell8(const CoreRec& r, const CoreSub& s, int ch, int b, int j, S64 ss, double& c0, double& c1, double& cm) const {
    const int tm = s.tmode[ch][b], part = tm && (j >> 3) >= tm ? 1 : 0;
    const int si = s.scale[ch][b][part], nt = r.shuff[ch] == 6 ? 128 : 64;
    const U32* tb = r.shuff[ch] == 6 ? SF7 : SF6;
    const double st = (double)ss / 4194304.0, tq = (double)tb[si] / st;
    const double lq = ((double)tb[imax(si - 1, 0)] + (double)tb[si]) / 2.0 / st;
    const double uq = ((double)tb[si] + (double)tb[imin(si + 1, nt - 1)]) / 2.0 / st;
    const double g = nw_g8();
    cm = 8.0 * tq * tq;
    const double tau = sqrt(cm / 3.0 + 8.0 / 180.0);
    c0 = 8.0 * lq * lq * g + 8.0 / 12.0 - tau, c1 = 8.0 * uq * uq * g + 8.0 / 12.0 + tau;
  }
  double nw_g(void) const {
    const double g = (nw_gs + 4.0) / (nw_gn + 4.0);
    return g > 0.0 ? g : 0.0;
  }
  // (since format 162) the RMS rule's cell of the part of channel ch's subband b that its sample j
  // lies in (the subsubframes before the transient, s.tmode, or those from it on), pb to pe: the
  // energy of its indexes (their squares' sum) as the encoder's scale factor makes it, the value
  // nearest the RMS (the RMS rule), from the midpoint with the entry below to that with the one
  // above, in the step ss: times the stream's ratio of the parts' energies to their cells' centres
  // (nw_gs / nw_gn, from 1: the encoders' rule meets the indexes less the rounding), plus the
  // rounding's n / 12 and its spread either way, the root of a third of the centre's; e0..e1, the
  // centre em (n tq^2, tq the scale factor in steps)
  void nw_cell(const CoreRec& r, const CoreSub& s, int ch, int b, int j, S64 ss, int& pb, int& pe, double& e0, double& e1,
               double& em, double& tq) const {
    const int tm = s.tmode[ch][b], part = tm && (j >> 3) >= tm ? 1 : 0;
    pb = part ? tm : 0, pe = part ? s.nssc : (tm ? tm : s.nssc);
    const int si = s.scale[ch][b][part], nt = r.shuff[ch] == 6 ? 128 : 64, n = (pe - pb) * 8;
    const U32* tb = r.shuff[ch] == 6 ? SF7 : SF6;
    const double st = (double)ss / 4194304.0;
    tq = (double)tb[si] / st;
    const double lq = ((double)tb[imax(si - 1, 0)] + (double)tb[si]) / 2.0 / st;
    const double uq = ((double)tb[si] + (double)tb[imin(si + 1, nt - 1)]) / 2.0 / st;
    const double g = nw_g();
    em = (double)n * tq * tq;
    const double tau = sqrt(em / 3.0 + (double)n / 180.0);
    e0 = (double)n * lq * lq * g + (double)n / 12.0 - tau;
    e1 = (double)n * uq * uq * g + (double)n / 12.0 + tau;
  }
  // (since format 161) the LPC (lpc4()) of a channel the WAV doesn't bind: of its subband b's last
  // NW_NY decoded values, the oldest first, into al, its gain in halvings *g and in quarters *g4;
  // their correlation with the values one before as ratio_bucket()'s of 8 (*ac, where asked); *g4
  // 0 where they are all 0 (lpc4() leaves it). Kept (nw_lc) till push_y() changes the ring: PMODE's
  // and the predictor's the same
  // (since format 240 lpc4_r()'s sums of the NW_NY values y by 2^AQ_F as each lag l's sum of
  // y[i] y[i - l] in 64 bits, every value within 2^26 (clip23()'s are within 2^23: the 64 products'
  // sum within 2^58), then by 2^(2 AQ_F); else lpc4_r() itself. The same values)
  static void nw_lpc_r(const S32* y, S128* r) {
    U32 m = 0;
    for (int i = 0; i < NW_NY; i++) m |= (U32)(y[i] ^ (y[i] >> 31));
    if (m < (1u << 26)) {
      for (int l = 0; l <= 4; l++) {
        S64 a = 0;
        for (int i = l; i < NW_NY; i++) a += (S64)y[i] * y[i - l];
        r[l] = shl128(a, 2 * AQ_F);
      }
      return;
    }
    S64 x[NW_NY];
    for (int k = 0; k < NW_NY; k++) x[k] = shl64(y[k], AQ_F);
    lpc4_r(x, NW_NY, r);
  }
  void nw_lpc(int ch, int b, S64* al, int* g, int* g4, int* ac = nullptr) {
    NwLc& c = nw_lc[ch][b];
    if (!c.ok) {
      S32 y[NW_NY];
      for (int k = 0; k < NW_NY; k++) y[k] = nw_y[ch][b][(nw_yp[ch][b] + k) & (NW_NY - 1)];
      S128 rr[5];
      nw_lpc_r(y, rr);
      c.g4 = 0;
      lpc4_solve(rr, c.al, &c.g, &c.g4);
      c.ac = ratio_bucket(rr[1], rr[0], 8);
      c.ok = true;
    }
    for (int k = 0; k < 4; k++) al[k] = c.al[k];
    *g = c.g, *g4 = c.g4;
    if (ac) *ac = c.ac;
  }
  // Since format 161 the ADPCM predictor v of a channel the WAV doesn't bind, against the LPC
  // alpha of its subband's last NW_NY decoded values (nw_lpc()): the 64 groups by their codewords'
  // distance from it, as the encoders' two-stage search goes (pvq_block_dist()), then the group's
  // entries by theirs, the last predictor (fit, -1 none) first in both (code_cand()'s ranks):
  // without their WAVs the 12 streams 21391 bytes smaller (0.16%: `mid.dtsc` 0.53%, `master audio
  // 7.1 24bit` 0.37%, `s.2.dts`'s first 3 MB 0.28%; their predictors 18-20% smaller). Against
  // it: the LPC of the last 16 values, 5896 bytes bigger, 32's 1333, 128's 445; the groups by
  // their nearest entries, the same, all 4096 distances; the last one not first, 1273 bigger;
  // vqp's ranks rather than vpd's, 471 bigger. Since format 180 the channel before's predictor at
  // the subband this subframe (c1, -1 none: it predicts there) first in both, and the last one
  // second: without their WAVs the 12 streams 8479 bytes smaller (0.015%: `dtswavsample16.wav` 4854,
  // Fire 2961; the last one first and it second, on six of them 114 fewer). Since format 181 the
  // channel two before's too (c2), the three first in the order of how often each has been the
  // predictor in the channel (pvt: each time 4, halved at 1024 in all), ties c1, the last one, c2:
  // without their WAVs the 12 streams 1204 bytes smaller (0.0021%: `dtswavsample16.wav` 482, Fire
  // 267, `padded.dts` 196, `96-24.dts` 157, `mid.dtsc` 118; `chs/m.dtsc` 17 bytes bigger, `3-1.dts`
  // 6). Since format 234 the distances from the LPC moved toward the code book's coefficients of
  // the last one, c1 and c2, where there are those, by PV_BF, PV_B1 and PV_B2 64ths of the way each
  // (alpha + w (theirs - alpha), rounded to the nearest, halves away from 0): the encoders' LPC is
  // of the subframe's values, which the last 64 before it say less of than the predictors of their
  // own and of the channels before add
  static constexpr int PV_BF = 10, PV_B1 = 22, PV_B2 = 10;
  U32 pvt[NCH][3];
  // (since format 238 each key the distance over the mean of the 64 it ranks among plus PV_G times the
  // prediction error over theirs, each codeword's (the blocks') and each entry's of the block: its
  // error on the subband's last NW_NY decoded values, the latest weighed 1, each before PV_LAM times
  // the one after it (pv_corr(), pv_err()), as an encoder's search by the error over the subframe's
  // values goes; the distances alone where the values are all 0)
  static constexpr double PV_G = 3.0, PV_LAM = 0.9;
  static double pv_g() { return PV_G; }
  static double pv_lam() { return PV_LAM; }
  // (the weighed sums c[i][j] of y[t - i] y[t - j], t the last NW_NY - 4 values' places, y the
  // values oldest first; whether c[0][0] > 0)
  bool pv_corr(int ch, int b, double (*c)[5]) const {
    S32 y[NW_NY];
    for (int k = 0; k < NW_NY; k++) y[k] = nw_y[ch][b][(nw_yp[ch][b] + k) & (NW_NY - 1)];
    return pv_corr_y(y, c);
  }
  // (the same of the values yv: since format 251 X96's too, model_x96.inc's x96_pvq_nw())
  static bool pv_corr_y(const S32* yv, double (*c)[5]) {
    double y[NW_NY];
    for (int k = 0; k < NW_NY; k++) y[k] = (double)yv[k];
    for (int i = 0; i < 5; i++)
      for (int j = 0; j < 5; j++) c[i][j] = 0.0;
    const double lam = pv_lam();
    double w = 1.0;
    for (int t = NW_NY - 1; t >= 4; t--, w *= lam) {
      const double u0 = y[t], u1 = y[t - 1], u2 = y[t - 2], u3 = y[t - 3], u4 = y[t - 4];
      const double v0 = w * u0, v1 = w * u1, v2 = w * u2, v3 = w * u3, v4 = w * u4;
      c[0][0] += v0 * u0, c[0][1] += v0 * u1, c[0][2] += v0 * u2, c[0][3] += v0 * u3, c[0][4] += v0 * u4;
      c[1][1] += v1 * u1, c[1][2] += v1 * u2, c[1][3] += v1 * u3, c[1][4] += v1 * u4;
      c[2][2] += v2 * u2, c[2][3] += v2 * u3, c[2][4] += v2 * u4;
      c[3][3] += v3 * u3, c[3][4] += v3 * u4;
      c[4][4] += v4 * u4;
    }
    return c[0][0] > 0.0;
  }
  // (the weighed error sum of the predictor of coefficients a times sc, by c: at least 0)
  template <class T> static double pv_err(const double (*c)[5], const T* a, double sc) {
    const double p0 = (double)a[0] * sc, p1 = (double)a[1] * sc, p2 = (double)a[2] * sc, p3 = (double)a[3] * sc;
    double e = c[0][0] - 2.0 * (p0 * c[0][1] + p1 * c[0][2] + p2 * c[0][3] + p3 * c[0][4]);
    e += p0 * p0 * c[1][1] + p1 * p1 * c[2][2] + p2 * p2 * c[3][3] + p3 * p3 * c[4][4];
    e += 2.0 * (p0 * p1 * c[1][2] + p0 * p2 * c[1][3] + p0 * p3 * c[1][4] + p1 * p2 * c[2][3] + p1 * p3 * c[2][4] + p2 * p3 * c[3][4]);
    return e > 0.0 ? e : 0.0;
  }
  // (cand's 64 keys: d over its mean plus PV_G times e over its, in 2^-40, where e is there (ce))
  void pv_keys(const double* d, const double* e, bool ce) {
    double sd = 0.0, se = 0.0;
    for (int k = 0; k < 64; k++) sd += d[k], se += e[k];
    const double id = sd > 0.0 ? 64.0 / sd : 0.0, ie = ce && se > 0.0 ? pv_g() * 64.0 / se : 0.0;
    for (int k = 0; k < 64; k++) cand[k].k = (S128)(S64)((d[k] * id + e[k] * ie) * 1099511627776.0), cand[k].i = k;
  }
  // (since format 182) the peak rule's switch above ABITS 2, by ABITS (PKZ_A - 1 and up as one): the
  // indexes measured, their costs as coded (mode 0) and by the z path's logistic, 2^-16 bits, whether on
  static constexpr int PKZ_A = 27;
  static constexpr U32 PKZ_N = 512;
  U32 pkz_n[PKZ_A];
  S64 pkz_c0[PKZ_A], pkz_cz[PKZ_A];
  U8 pkz_on[PKZ_A];
  int code_pvq_nw(const S64* al, int fit, int c1, int c2, int v, int ch, int b, int gn, U8& lb, U8& le) {
    double pc[5][5];
    const bool ce = pv_corr(ch, b, pc);
    return code_pvq_nw_c(al, fit, c1, c2, v, ch, b, gn, lb, le, pc, ce, pvt[ch]);
  }
  // (the same by the weighed sums pc of the values the LPC al is of (ce whether pc[0][0] > 0), and the counts t of how
  // often each of the three first has been the predictor: since format 251 X96's too, model_x96.inc's x96_pvq_nw())
  int code_pvq_nw_c(const S64* al, int fit, int c1, int c2, int v, int ch, int b, int gn, U8& lb, U8& le,
                    const double (*pc)[5], bool ce, U32* t) {
    S64 alpha[4];
    for (int m = 0; m < 4; m++) {
      S64 a = al[m] * 64;
      if (fit >= 0) a += PV_BF * (shl64(ADPCM_VB[fit][m], 11) - al[m]);
      if (c1 >= 0) a += PV_B1 * (shl64(ADPCM_VB[c1][m], 11) - al[m]);
      if (c2 >= 0) a += PV_B2 * (shl64(ADPCM_VB[c2][m], 11) - al[m]);
      alpha[m] = a >= 0 ? (a + 32) >> 6 : -((-a + 32) >> 6);
    }
    const U32 a1 = c1 >= 0 ? t[0] : 0, af = fit >= 0 ? t[1] : 0, a2 = c2 >= 0 ? t[2] : 0;
    const S128 k1 = -1 - (a1 >= af) - (a1 >= a2), kf = -1 - (af > a1) - (af >= a2), k2 = -1 - (a2 > a1) - (a2 > af);
    auto put = [&](int i, S128 k) {
      if (cand[i].k > k) cand[i].k = k;
    };
    double dk[64], ek[64];
    for (int k = 0; k < 64; k++) dk[k] = (double)pvq_block_dist(k, alpha), ek[k] = ce ? pv_err(pc, PV_GC[k], 1.0 / 65536.0) : 0.0;
    pv_keys(dk, ek, ce);
    if (fit >= 0) put(fit >> 6, kf);
    if (c1 >= 0) put(c1 >> 6, k1);
    if (c2 >= 0) put(c2 >> 6, k2);
    const int g = code_cand(64, 6, ENC ? v >> 6 : 0, VK_PVQ, ch, b, gn, lb, 0, 0, nullptr, nullptr, true);
    for (int i = 0; i < 64; i++)
      dk[i] = (double)pvq_dist(g * 64 + i, alpha), ek[i] = ce ? pv_err(pc, ADPCM_VB[g * 64 + i], 1.0 / 8192.0) : 0.0;
    pv_keys(dk, ek, ce);
    if (fit >= 0 && fit >> 6 == g) put(fit & 63, kf);
    if (c1 >= 0 && c1 >> 6 == g) put(c1 & 63, k1);
    if (c2 >= 0 && c2 >> 6 == g) put(c2 & 63, k2);
    const int r = g * 64 + code_cand(64, 6, ENC ? v & 63 : 0, VK_PVE, ch, b, gn, le, 0, 0, nullptr, nullptr, true);
    t[0] += 4 * (c1 >= 0 && r == c1), t[1] += 4 * (fit >= 0 && r == fit), t[2] += 4 * (c2 >= 0 && r == c2);
    if (t[0] + t[1] + t[2] >= 1024) t[0] >>= 1, t[1] >>= 1, t[2] >>= 1;
    return r;
  }
  // Whether channel ch's subband b is quiet as the encoders seen take it, where they make no
  // prediction: its values' RMS over the subframe under 100 (`s.2.dts`'s subbands that would gain
  // by it from 99.5 to 100 predict 2.4% of the time, from 100 to 100.5 97%; where the RMS rule's
  // scale factor under 100 was taken, an RMS under 99.5, 78 more of them the other way: its core
  // 0.05% smaller, `master_audio_7.1_24bit.dts`'s 0.5%)
  bool pm_quiet(int ch, int b) const {
    S128 e = 0;
    for (int j = 0; j < nsmp; j++) e += (S128)X[ch][b][j] * X[ch][b][j];
    return e < (S128)nsmp * (((S128)100 << AQ_F) * ((S128)100 << AQ_F));
  }
  // How the encoder would gain by predicting channel ch's subband b: 0 by less than 2^(1/2) (the
  // LPC's gain), 9 by more than 2^(9/4), else by the gain of the entry its search would choose for
  // the LPC (pvq_first()) over the subframe, in quarters of halvings less 2 (1-8)
  int pmode_gain(int ch, int b) {
    const int k = lpg4[ch][b];
    if (k < 2 || k > 9) return k < 2 ? 0 : 9;
    const int bq = pvq_first_of(lpc[ch][b], this->pvqd);
    S64 hd[4];
    hist4(ch, b, hd);
    return clip(pvq_gain4(bq, hd, X[ch][b], nsmp) - 2, 1, 8);
  }
  // Channel ch's subband b's ADPCM predictor v: its ranks as the encoder's search would make them
  // from the subband's LPC (code_pvq2()). (Where the scale factor search's rule is taken, a decoded
  // WAV's: of the first 1024 by the distance from the LPC, or 4 where few have fitted, the first
  // whose prediction leaves values that fit a quantizer's lattice, by the bit allocation search, to
  // a 64th of a step squared a value, first: a decoded WAV's values less the decoder's prediction
  // are its dequantized indexes. Others fit too, nearly, where their predictions are near the
  // encoder's: where that fit isn't within a 1024th of a step squared a value (as the encoder's
  // nearly always is), the rest of the 1024 on that fit's lattice, the nearest taken, the first of
  // equals: `ES 6.1 16bit.dts`'s predictors 99.38% the audio's from 90.60%, its core 21.3% smaller,
  // `open bitrate.dts`'s 16.2%, FATE's `dts_es.dts`'s 3.6%.)
  KeyIx pvsel[4096];  // (code_pvq()'s selection, and its candidates' heap)
  int pvtop[4096];
  int pvsv[4096];  // (and the candidates past its fit that might fit nearer, their error sums)
  S128 pver[4096];
  U64 pvpk[4096], pvpks[4096];  // (and its keys packed, d 2^12 + q, and their selection)
  S64 code_pvq(const CoreRec& r, const CoreSub& s, int ch, int b, S64 v) {
    S64* const d = this->pvqd;
    pvq_dists(lpc[ch][b], d);
    int fit = -1;
    U64 fd = ~0ull;  // (the fit's distance; its lattice, and the error sum fd makes on it)
    QErr fq;
    S128 flim = 0;
    bool srch = ss_rule() && !pm_lossless();
    if (srch && pvf_n >= 4 && pvf_h * 8 < pvf_n && (++pvf_k & 15)) srch = false;
    if (srch) {
      // (fewer, PV_KLOW, where few of the first 4 fit: a 96/24 stream's core's; there, whether few
      // do goes by the first 4 however many are tried)
      const int Kg = imin(pv_none * 4 > pv_n ? PV_KLOW : 1024, pvf_h ? 1024 : PV_KCAP), kn = Kg < 1024 ? 4 : Kg;
      const int K = Kg == PV_KLOW && pvd_n[b] >= 8 && pvd_far[b] * 8 >= pvd_n[b] ? PV_KDEEP : Kg;  // (pvd_n, pvd_far)
      // (the order's first K: the K-th by selection, those up to it on a heap, taken in order. By
      // keys d 2^12 + q, the order of d and q, where the K-th's d is under 2^52 - 1: those of it or
      // more held at that come after the first K as they do; else by the 128-bit keys)
      int nk = 0, hn;
      int* const top = pvtop;
      const U64* const pk = pvpk;
      constexpr S64 PK_SAT = ((S64)1 << 52) - 1;
      for (int q = 0; q < 4096; q++) pvpk[q] = (U64)(d[q] < PK_SAT ? d[q] : PK_SAT) << 12 | (U64)q;
      memcpy(pvpks, pvpk, sizeof pvpks);
      const U64 kp = select_u64(pvpks, 4096, K - 1);
      const bool packed = (S64)(kp >> 12) < PK_SAT;
      if (packed) {
        for (int q = 0; q < 4096; q++)
          if (pk[q] <= kp) top[nk++] = q;
      } else {
        for (int q = 0; q < 4096; q++) cand[q].k = d[q], cand[q].i = q;
        memcpy(pvsel, cand, sizeof pvsel);
        const KeyIx kk = cand[select_rank(pvsel, 4096, K - 1)];
        for (int q = 0; q < 4096; q++)
          if (!key_less(kk, cand[q])) top[nk++] = q;
      }
      auto before = [&](int a, int b) { return packed ? pk[a] < pk[b] : key_less(cand[a], cand[b]); };
      auto sift = [&](int i, int n) {
        for (;;) {
          const int l = 2 * i + 1, rt = l + 1;
          int m = i;
          if (l < n && before(top[l], top[m])) m = l;
          if (rt < n && before(top[rt], top[m])) m = rt;
          if (m == i) return;
          const int t = top[i];
          top[i] = top[m], top[m] = t;
          i = m;
        }
      };
      for (int i = nk / 2 - 1; i >= 0; i--) sift(i, nk);
      hn = nk;
      const S64* const pxs = xs_vals(ch, b);
      const S64* const phs = pxs != X[ch][b] ? xhc[ch][b] : xh[ch][b];
      // (each prediction's ABITS tried within 3 of the one seen last at its values' energy, and since
      // format 210 up to 3 over gu, the one a subband that doesn't predict had last at the energy of
      // the values unpredicted, where that is more: an encoder may give a predicting subband the
      // ABITS it would without, as `dtswavsample16.wav`'s does, 4 to 12 over the one seen)
      const int gu = ab_seen[0][b][imin(es[ch][b], 128)] - 1;
      ac_cur++, ac_on = true, ac_cut = (U64)(s.nssc * 8) << 10;
      for (int k = 0; k < nk; k++) {
        const int qk = top[0];  // (the next in the order)
        top[0] = top[--hn];
        sift(0, hn);
        S64 x[NSMP];
        S64 h[4] = {phs[0], phs[1], phs[2], phs[3]};
        const int n = s.nssc * 8;
        for (int j = 0; j < n; j++) {
          const S64 y = pxs[j];
          x[j] = y - adpcm_pred_x(qk, h);
          h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
        }
        if (fit >= 0) {  // (past the fit: on its lattice)
          S128 er = 0;
          int nz = 0;
          for (int j = 0; j < n && er < flim; j++) er += fq.err(x[j], &nz);
          if (er < flim) {
            fit = qk, fd = norm_dist(er, fq.ss);
            flim = (S128)((double)fd * (double)fq.ss * (double)fq.ss / 268435456.0 * (1 + 1e-9)) + 1;
          }
          continue;
        }
        int near;
        const int e = 1 + scale_pred(x, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &near);
        const U8 sv = ab_seen[1][b][imin(e, 128)];
        const S32 og = sv ? sv : hist.abits[ch][b];
        if (!og) break;
        const int g = og - 1, a0 = imax(1, g - 3), a1 = imin(26, imax(g, gu) + 3);
        int conf, fi = -1;
        U64 d = ~0ull;
        const int G = abits_search(r, ch, x, n, g, a0, a1, e - 1, &conf, &d, (U64)n << 10, &fi);
        if (G) {
          if (Kg == PV_KLOW) {
            pvd_n[b]++, pvd_far[b] += k >= 16;
            if (pvd_n[b] >= 256) pvd_n[b] >>= 1, pvd_far[b] >>= 1;
          }
          fit = qk, fd = d;
          if (fd < (U64)n << 6) break;
          S64 lo, hi;
          quant_range(r, ch, G - 1, lo, hi);
          fq.set(step_for(r, ch, G - 1, fi), lo, hi);
          flim = (S128)((double)fd * (double)fq.ss * (double)fq.ss / 268435456.0 * (1 + 1e-9)) + 1;
          // (the rest on its lattice, in the order: the limit only falls, so those whose sums reach it
          // now never fit; the others' sums kept, and taken in the order as they would be, a heap pop
          // and all n values each before)
          int ns = 0;
          for (int i = 0; i < hn; i++) {
            const int q = top[i];
            S64 hh[4] = {phs[0], phs[1], phs[2], phs[3]};
            S128 er = 0;
            int nz = 0;
            for (int j = 0; j < n && er < flim; j++) {
              const S64 y = pxs[j];
              er += fq.err(y - adpcm_pred_x(q, hh), &nz);
              hh[3] = hh[2], hh[2] = hh[1], hh[1] = hh[0], hh[0] = y;
            }
            if (er < flim) {  // (in the order: few do)
              int i2 = ns++;
              for (; i2 > 0 && before(q, pvsv[i2 - 1]); i2--) pvsv[i2] = pvsv[i2 - 1];
              pvsv[i2] = q, pver[q] = er;
            }
          }
          for (int i = 0; i < ns; i++) {
            const S128 er = pver[pvsv[i]];
            if (er < flim) {
              fit = pvsv[i], fd = norm_dist(er, fq.ss);
              flim = (S128)((double)fd * (double)fq.ss * (double)fq.ss / 268435456.0 * (1 + 1e-9)) + 1;
            }
          }
          break;
        }
        pv_none += k == imin(nk, kn) - 1;
      }
      ac_on = false;
      if (++pv_n >= 1u << 16) pv_n >>= 1, pv_none >>= 1;
    }
#ifdef DTSD_PVQDUMP
    if (ENC && !ss_rule()) pvq_dump(lpc[ch][b], (int)v);
#endif
    const int pv = code_pvq2(lpc[ch][b], d, fit, (int)v, ch, b, lpg[ch][b], lrank[ch][b][VK_PVQ], lrank[ch][b][VK_PVE]);
    if (srch) {
      pvf_n++, pvf_h += fit == pv;
      if (pvf_n >= 256) pvf_n >>= 1, pvf_h >>= 1;
    }
    return pv;
  }
  // The HF VQ code book's entries by their first value, ord, from at[value + 128] on (those whose
  // first value decodes to the values' first are looked at alone), and each entry's least and
  // greatest value: made once
  struct HzIndex {
    U16 ord[1024], at[257];
    S8 lo[1024], hi[1024];
  };
  static HzIndex hz_build() {
    HzIndex z;
    U16 at[257] = {0};
    for (int k = 0; k < 1024; k++) at[HF_VQ[k][0] + 129]++;
    for (int a = 1; a <= 256; a++) at[a] = (U16)(at[a] + at[a - 1]);
    for (int a = 0; a <= 256; a++) z.at[a] = at[a];
    for (int k = 0; k < 1024; k++) z.ord[at[HF_VQ[k][0] + 128]++] = (U16)k;
    for (int k = 0; k < 1024; k++) {
      int l = 127, h = -128;
      for (int j = 0; j < 16; j++) l = imin(l, HF_VQ[k][j]), h = imax(h, HF_VQ[k][j]);
      z.lo[k] = (S8)l, z.hi[k] = (S8)h;
    }
    return z;
  }
  static const HzIndex& hz_index() {
    static const HzIndex z = hz_build();
    return z;
  }
  // whether some entry of the code book decodes at the scale sc to the 16 values xi (whole units)
  static bool hz_any(const S64* xi, S64 sc) {
    const HzIndex& H = hz_index();
    int a0 = -128, a1 = 127;  // (a first value a decodes to (a sc + 8) >> 4, as code_hfvq()'s; where a decode may clip, every entry)
    if (sc > 0 && sc < (S64)1 << 19) {
      const S64 lo = 16 * xi[0] - 8, hi = 16 * xi[0] + 7;
      const S64 c0 = lo >= 0 ? (lo + sc - 1) / sc : -((-lo) / sc), c1 = hi >= 0 ? hi / sc : -((-hi + sc - 1) / sc);
      a0 = (int)(c0 < -128 ? -128 : c0 > 128 ? 128 : c0), a1 = (int)(c1 < -129 ? -129 : c1 > 127 ? 127 : c1);
    }
    for (int a = a0; a <= a1; a++)
      for (int u = H.at[a + 128]; u < H.at[a + 129]; u++) {
        const int k = H.ord[u];
        bool in = true;
        for (int j = 0; j < 16 && in; j++) in = clip23(((S64)HF_VQ[k][j] * sc + 8) >> 4) == xi[j];
        if (in) return true;
      }
    return false;
  }
  // Channel ch's subband b's HF VQ vector v (its scale factor coded): the rank of its group by the
  // groups' scores (anal.inc's hf_group_score(), as hgw learns them), then its rank in the group
  // (The groups by their nearest entries instead, where the nearest of all lies within 1/64 of the
  // values' energy: a decoded WAV's values are the vector's, whatever the encoder's search; a
  // lossless WAV's aren't, and where the encoder's order misses, the group is near its first. A
  // group's nearest entry counts at 16 times the nearest of all at most. They are found in the
  // first 2048 vectors, while that has been so in 1 of 8, and in 1 vector in 64. Since format 205,
  // where the scale factor search's rule is taken (a decoded WAV), every time, and the groups go
  // by them wherever the nearest of all lies nearer than 0: the decoder rounds the vector's values,
  // so at the small scale factors the nearest isn't within 1/64 though it is the vector (the coded
  // one the nearest, or tied with it, in each of `padded.dts`'s 33585), and its quiet start had
  // left the search out from the 2049th vector on, ranking by the scores through its louder rest)
  // (since format 214, a decoded WAV's, where the channel before has a vector at the subband this
  // subframe and the stream links its channels' vectors, they having been the same 8 times as often as
  // not and by 16 (lkv): first whether it is that one (lkv_f's counts). `open bitrate.dts`'s
  // encoder gives its second channel the first's vectors, every one of its 32060: its 16-bit decode's
  // vectors 3626 bytes to 1977. Where a third of the vectors were the same, that and `dtswavsample16.wav`
  // 715 bytes bigger and `Master Audio 7.1.dts` 749, whose channels' quiet vectors match but are coded
  // as well without; at 8 times, a lossless WAV's too, that one 187 bigger)
  S64 code_hfvq(const CoreRec& r, const CoreSub& s, int ch, int b, S64 v) {
    const int c = ch - 1;
    const int vb = ss_rule() && c >= r.ch0() && b >= r.nvqsub[c] && b < r.nsubs[c] ? s.hfvq[c][b] : -1;
    if (vb < 0) return code_hfvq0(r, s, ch, b, v);
    if (!(lkv[1] > 8 * lkv[0] + 16 && ff_flag(lkv_f, v, vb))) v = code_hfvq0(r, s, ch, b, v);
    lkv[0] += v != vb, lkv[1] += v == vb;
    if (lkv[0] + lkv[1] >= 1u << 12) lkv[0] >>= 1, lkv[1] >>= 1;
    return v;
  }
  // (since format 217, a decoded WAV's VQ subband whose channel after links its vector to this one's
  // (link_vq()): the decoder's values the same in both, but for the rounding)
  bool link_vq(const CoreRec& r, int ch, int b) const {
    return bound[ch] && ss_rule() && ch + 1 < r.npchs && bound[ch + 1] && b >= r.nvqsub[ch + 1] && b < r.nsubs[ch + 1] &&
           r.shuff[ch + 1] == r.shuff[ch] && lks[1] > 4 * lks[0] + 32 && lkv[1] > 8 * lkv[0] + 16;
  }
  S64 code_hfvq0(const CoreRec& r, const CoreSub& s, int ch, int b, S64 v) {
    const int si = s.scale[ch][b][0];
    const S64 sc = r.shuff[ch] == 6 ? SF7[si] : SF6[si & 63];
    const S64* x = X[ch][b];
    // (since format 217, where the channel after links its vector to this one's, the vectors are
    // searched for on the mean of the two channels' values: `open bitrate.dts`'s 16-bit decode 4.4%
    // smaller again)
    S64 xa[NSMP];
    if (link_vq(r, ch, b)) {
      const S64* const x1 = X[ch + 1][b];
      for (int i = 0; i < nsmp; i++) xa[i] = (x[i] + x1[i]) >> 1;
      x = xa;
    }
    const int tried = (hf_min_on() || ss_rule()) && !pm_lossless();
    // (a lossless WAV's, where the RMS rule's region of the encoder's scale factor (code_scale()'s
    // rule: the top subband's with the leak's noise in it) doesn't hold the values' RMS: the
    // encoder's values were louder or quieter than these, so the groups and the vectors go by these
    // scaled into the region, where that has ranked the encoder's group higher clearly more often
    // than the values as they are: `s.2.dts`'s top subband's group the first 64.3% of the time there
    // from 62.7%, its vector the nearest 59.8% from 58.3%, its core 0.5% smaller, a quarter of the way
    // in; a sixteenth of the way, just past the edge, 0.1% more)
    // (since format 87 the top subband's, at the core's rate, go by the mean of the encoder's values
    // given that their RMS lies in that region, the noise's mean there: the RMS's square errs by
    // D = 2/16 x n (and n n / 16, its mean the rule's noise), a normal variable of variance
    // 4/256 sum x_j^2 s_j (s_j the noise power at sample j, hf_stair2()'s at twice the RMS rule's,
    // 1.5 2^-40), so given D in the region, the noise at sample j has the mean 2/16 x_j s_j / that
    // variance times D's mean there (det_trunc()), and the values as they are are never taken:
    // `s.2.dts`'s core 0.66% smaller; at the RMS rule's power 0.04% less, 4 times it 0.02%; where
    // the RMS lies outside the region alone 0.07% less. And the noise's variance left along x is
    // less, its share D's given the region: the boundary orders' spreads less that much of it,
    // hf_less_along() (0.02%). Subbands 28-30's the same, the noise 2^-44 of the power along their
    // FFT path, 0.03%, but the short streams 0.06% bigger; subband 28's by the bottom subband's
    // binade nothing)
    // (since format 88 subbands 28-30's the same, their noise 2^-44 of the power along their FFT
    // path, plev's, where the switch below, which the top subband's comparisons keep, takes the
    // values moved, the scores of the values taken alone: 0.04%; taken always, 0.03% with the short
    // streams 0.06% bigger; by their own comparisons 0.01% less, and slower)
    S64 xr[NSMP];
    bool resc = false, tg = false, tgo = false;  // (tgo: the values moved by the noise's mean)
    double tgv = 1;  // (D's variance's share left)
    if (bound[ch] && !ss_rule() && !x96a && nsmp == 16) {
      const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
      const int nt = sf_entries(r.shuff[ch]);
      if (si < nt) {
        S128 ms = 0, nz = 0;
        for (int j = 0; j < nsmp; j++) ms += (S128)x[j] * x[j];
        ms /= nsmp;
        if (b == NSUB - 1 && cpl_on(r, ch, b)) {
          S128 m0 = 0;
          for (int j = 0; j < nsmp; j++) m0 += (S128)hf_stair2(X[ch][0][j]);
          nz = m0 / nsmp * 3 >> 42;  // (3/4 of 2^-40 of its power, as that rule's: 0.03% smaller than 2^-40)
        }
        const U32 V = tab[si];  // (the region: a run's first's below its value, its last's from it on)
        int r0 = si, r1 = si;
        while (r0 > 0 && tab[r0 - 1] == V) r0--;
        while (r1 + 1 < nt && tab[r1 + 1] == V) r1++;
        const S64 vv = (S64)V << AQ_F;
        const S64 lo = si != r0 ? vv : r0 > 0 ? ((S64)tab[r0 - 1] + V) << (AQ_F - 1) : 0;
        const S64 hi = si != r1 ? vv : r1 + 1 < nt ? ((S64)V + tab[r1 + 1]) << (AQ_F - 1) : -1;
        const S64 rr = isqrt128((U128)(ms + nz));
        double sp[16], sv = 0;  // (in doubles, IEEE's arithmetic, in the samples' order)
        const bool t31 = b == NSUB - 1 && cpl_on(r, ch, b);
        if ((t31 || (b >= 28 && b < NSUB - 1)) && bind.up == 1 && ms > 0 && (hi > lo || (hi < 0 && lo > 0)))
          for (int j = 0; j < nsmp; j++) {
            if (t31) {
              sp[j] = ldexp((double)hf_stair2(X[ch][0][j]), -40) * 1.5;
            } else {
              const double l = ldexp((double)plev[ch][b][j], -22);
              sp[j] = l * l;
            }
            sv += (double)x[j] * (double)x[j] * sp[j];
          }
        if (sv > 0) {
          const double vd = sv * (4.0 / 256), sd = sqrt(vd), m = (double)(ms + nz);
          const double a = ((double)lo * (double)lo - m) / sd, e = hi < 0 ? 1e30 : ((double)hi * (double)hi - m) / sd;
          const double md = det_trunc(a, e, &tgv) * sd;
          resc = tgo = true, tg = t31;
          for (int j = 0; j < nsmp && resc; j++) {
            const double y = (double)x[j] * (1.0 + (2.0 / 16) * sp[j] * md / vd);
            if (y > 1e12 || y < -1e12) resc = false;  // (within 2^40: hf_dist()'s)
            else xr[j] = nw_llround(y);
          }
          if (!resc) tg = tgo = false;
          if (!tg) tgv = 1;
        } else if (ms > 0 && hi > lo && (rr < lo || rr >= hi)) {
          const S64 t = rr < lo ? lo + (hi - lo) / 16 : hi - (hi - lo) / 16;
          const double t2 = (double)t * (double)t - (double)nz;
          if (t2 > 0) {
            const double a = sqrt(t2 / (double)ms);
            resc = true;
            for (int j = 0; j < nsmp && resc; j++) {
              const double y = (double)x[j] * a;
              if (y > 1e12 || y < -1e12) resc = false;  // (within 2^40: hf_dist()'s)
              else xr[j] = nw_llround(y);
            }
          }
        }
      }
    }
    const bool ur = resc && (tg || hrs[1] > hrs[0] + 64 + hrs[0] / 32);
    S128 gm[32], go[32], md[32], en = 0;  // (the scores of the values taken, and of the others)
    int f0 = 0;
    // (a lossless WAV's top subband at the core's rate: the scores' squares weighed as its vectors'
    // distances are below, by T 2^27 times a quarter of the code book's unit, at a mean of 1:
    // `s.2.dts`'s core 0.18% smaller at 2^26; 2^25 0.4% bigger; 2^27 with the noise below, 2^26
    // 0.04% bigger, 2^28 0.03%, 2^25 0.7%)
    U32 gw[16], gs = 0;
    const bool gwo = b == NSUB - 1 && bound[ch] && !ss_rule() && !x96a && bind.up == 1 && nsmp == 16;
    // (and since format 87 subband 28's boundary orders, FFT bin 14's, by that noise too, the bottom
    // subband's binade's at a quarter of the top one's power (T twice as large): bin 14 shares the
    // FFT's first stage with bin 0, whose sums go by that value: `s.2.dts`'s core 0.04% smaller; at
    // the top one's power or 1/16 of it 0.02% less; the distances' and scores' weights nothing;
    // subbands 29 and 30's, odd bins', by the bottom subband's power nothing)
    const bool gwn = gwo || (b == 28 && bound[ch] && !ss_rule() && !x96a && bind.up == 1 && nsmp == 16);
    const int gt = gwo ? 0 : 2;  // (T^2's exponent over the top subband's)
    if (gwo) hf_weights(X[ch][0], sc, 74, gw, &gs);
    auto gscore = [&](int g, const S64* xx) {
      return gwo && gs ? hf_group_score_w(hgw, hge, g, xx, sc, gw, gs) : hf_group_score(hgw, hge, g, xx, nsmp, sc);
    };
    for (int g = 0; g < 32; g++) {
      const bool one = tgo && !tg;  // (subbands 28-30: the scores of the values taken alone)
      const S128 k0 = one && ur ? 0 : gscore(g, x), k1 = resc && !(one && !ur) ? gscore(g, xr) : k0;
      gm[g] = ur ? k1 : k0, go[g] = ur ? k0 : k1;
      f0 = gm[g] < gm[f0] ? g : f0;
    }
    if (ur) x = xr;
    int mn = 0;
    if (tried) {
      const S64* dot;
      const double* dd;
      const bool small = hf_dots(x, nsmp, &dot, &dd);
      for (int j = 0; j < nsmp; j++) en += (S128)x[j] * 16 * ((S128)x[j] * 16);  // (hf_dist()'s units)
      hf_group_mins(dot, small, nsmp, sc, en, md);
      S128 near = en + 1;  // (the nearest of all)
      for (int g = 0; g < 32; g++) near = md[g] < near ? md[g] : near;
      const S128 cap = 16 * near + 1;
      for (int g = 0; g < 32; g++) md[g] = md[g] < cap ? md[g] : cap;
      mn = ss_rule() ? near < en : near * 64 < en;
    }
    for (int g = 0; g < 32; g++) cand[g].k = mn ? md[g] : gm[g], cand[g].i = g;
    const int lk = cpl_leak(r, ch, b, 26, 15), gn = lk >= 0 ? lk : imin(si >> 3, 15);
    // (a lossless WAV's: the unit of the margins against the level, below; the groups' scores run
    // 2^19 times the vectors' distances: `s.2.dts`'s groups' within 2^-4 of that unit were the
    // first half the time, 98% from 2 times it; at the core's rate the level along the subband's
    // FFT path, plvl, rather than the channel's: `s.2.dts`'s core 0.1% smaller)
    S128 mu = bound[ch] && !ss_rule() && !x96a ? (S128)(bind.up == 1 ? plvl[ch][b] : tlvl[ch]) * sc << 24 : 0;
    // (the top subband's with its leak's noise in too: the root of its square and that of 2^46 times
    // the noise's RMS times the scale factor, 2^-2 of the RMS's unit, where it is the encoder's
    // values' noise more than the level's is: `s.2.dts`'s core 0.2% smaller; the bottom one's power
    // as hf_stair2() has it, 0.03% more)
    if (mu > 0 && b == NSUB - 1 && cpl_on(r, ch, b)) {
      S128 m0 = 0;
      for (int j = 0; j < nsmp; j++) m0 += (S128)hf_stair2(X[ch][0][j]);
      const double sl = sqrt((double)(m0 / nsmp >> 40)) * (double)sc * 70368744177664.0;  // (2^46)
      mu = (S128)sqrt((double)mu * (double)mu + sl * sl);
    }
    // (the boundary order, hf_bound_grp(): the learned scores' W to the power 1.5, as they have
    // been learned, rather than the boundary's 1: `s.2.dts`'s core 0.3% smaller; the centroids' to
    // the power 1)
    // (there too, the boundary order's distance between two groups' W the noise's spread across
    // their boundary, each value's squared difference weighed by its noise power, hf_noise()'s at T
    // 2^23 times a quarter of the code book's unit (2^23.5 before format 85, of x0 as it is), as the
    // vectors' below: `s.2.dts`'s core 0.3%
    // smaller; 2^24.5 0.12% bigger than that, 2^22.5 0.05%; to the power 1.5 as the W's, 1.25 or
    // 1.75 0.5% and 0.3% bigger)
    double rg[16];
    if (gwn) hf_noise(X[ch][0], sc, 66 + gt, rg);
    // (each group's boundary key the largest against the 8 nearest of those nearer, hf_bound_grp_m(),
    // the vectors' against 4; in every subband of 16 values, the others' by the distances unweighed:
    // `s.2.dts`'s core 0.03% smaller than in its top subband alone, the short streams 14 bytes)
    double ug[16], kg = 0;  // (the noise's variance left along x, above)
    if (gwo && tg && tgv < 1) {
      double sx = 0;
      for (int j = 0; j < 16; j++) ug[j] = (double)X[ch][b][j] * rg[j], sx += (double)X[ch][b][j] * ug[j];
      kg = sx > 0 ? (1 - tgv) / sx : 0;
    }
    auto bgrp = [&](const S128* k, S128* o, int* am) { hf_bound_grp_m(k, hgw, gwn ? rg : nullptr, hgd, 8, o, am, kg > 0 ? ug : nullptr, kg); };
    S128 og[32];
    int am[32];
    for (int i = 0; i < 32; i++) am[i] = f0;
    if (!mn) {
      if (nsmp == 16) bgrp(gm, og, am);
      else hf_bound_grp(gm, &HF_GC[0][0], 32, nsmp, false, og);
    }
    double mpg[32];  // (a lossless WAV's: the groups' probabilities by hf_mc(), above)
    int mk = 0;
    const bool m28 = b >= 28 && b < NSUB - 1 && bound[ch] && !ss_rule() && !x96a && bind.up == 1 && nsmp == 16;
    if (!mn && ((gwo && cpl_on(r, ch, b)) || m28) && sp_on()) {
      const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
      const int nt = sf_entries(r.shuff[ch]);
      if (si < nt) {
        const U32 V = tab[si];
        int r0 = si, r1 = si;
        while (r0 > 0 && tab[r0 - 1] == V) r0--;
        while (r1 + 1 < nt && tab[r1 + 1] == V) r1++;
        const S64 vv = (S64)V << AQ_F;
        const S64 lo = si != r0 ? vv : r0 > 0 ? ((S64)tab[r0 - 1] + V) << (AQ_F - 1) : 0;
        const S64 hi = si != r1 ? vv : r1 + 1 < nt ? ((S64)V + tab[r1 + 1]) << (AQ_F - 1) : -1;
        double sg[16];
        for (int j = 0; j < 16; j++)
          sg[j] = m28 ? ldexp((double)plev[ch][b][j], -20) * 0.7071067811865476 : sqrt(ldexp((double)hf_stair2(X[ch][0][j]), -40) * 3.0);
        mk = hf_mc(X[ch][b], sg, (double)lo * (double)lo, hi < 0 ? 1e300 : (double)hi * (double)hi, sc);
        int cg[32] = {0};
        for (int t = 0; t < mk; t++) cg[mcg[t]]++;
        const double al = MC_A * mk / MC_N;
        for (int q = 0; q < 32; q++) mpg[q] = (cg[q] + al) / (mk + 32 * al);
      }
    }
    // (since format 208 a decoded WAV's: the code book's entries whose decode at the scale factor is
    // the values rounded to whole units (those that decode to 0s by their least and greatest value),
    // as often as the encoder has chosen each so (plus 0.4), give the groups' and the entries'
    // probabilities, the outside predictions of their ranks' decisions. The decode says nothing of
    // which of those the encoder chose, though it chose some far more often than others (in
    // `padded.dts`'s quiet parts, of the 102 that decode to 0s at their small scale factors, the
    // zero vector 13% of the time, two others 6% and 5%), and where one alone decodes so, the
    // distances to the values unrounded can rank another first. By the 0s alone, 2388 bytes bigger
    // in all; with the 0s alone, those ordered by the counts too 128 smaller, but five of FATE's
    // samples 1-8 bigger)
    double zpg[32], zpv[32];
    bool zq = false;
    int zm[1024], nz = 0;  // (the entries whose decode is the values', in order)
    if (!mk && bound[ch] && ss_rule() && nsmp == 16) {
      const HzIndex& H = hz_index();  // (the code book by first value: hz_build())
      const U16 *const hz_ord = H.ord, *const hz_at = H.at;
      const S8 *const hz_lo = H.lo, *const hz_hi = H.hi;
      S64 xi[16];
      bool zero = true;
      for (int j = 0; j < 16; j++) xi[j] = (X[ch][b][j] + ((S64)1 << 15)) >> 16, zero &= xi[j] == 0;
      // (those that decode to 0s at each scale factor, by its table and index, made as first asked:
      // hz_zb's bits, in order)
      static U64 hz_zb[192][16];
      static bool hz_zm[192];
      const int zk = r.shuff[ch] == 6 ? si & 127 : 128 + (si & 63);
      if (zero && !hz_zm[zk]) {
        for (int w = 0; w < 16; w++) hz_zb[zk][w] = 0;
        for (int k = 0; k < 1024; k++)  // (each value's decode 0: from -8 to 7 times sc)
          if ((S64)hz_lo[k] * sc >= -8 && (S64)hz_hi[k] * sc <= 7) hz_zb[zk][k >> 6] |= (U64)1 << (k & 63);
        hz_zm[zk] = true;
      }
      // (a first value a decodes to (a sc + 8) >> 4: those from ceil((16 t - 8) / sc) to
      // floor((16 t + 7) / sc) to t; where a decode may clip, every entry)
      int a0 = -128, a1 = 127;
      if (zero) a0 = 128, a1 = -129;  // (none: the bits above)
      else if (sc > 0 && sc < (S64)1 << 19) {
        const S64 lo = 16 * xi[0] - 8, hi = 16 * xi[0] + 7;
        const S64 c0 = lo >= 0 ? (lo + sc - 1) / sc : -((-lo) / sc), c1 = hi >= 0 ? hi / sc : -((-hi + sc - 1) / sc);
        a0 = (int)(c0 < -128 ? -128 : c0 > 128 ? 128 : c0), a1 = (int)(c1 < -129 ? -129 : c1 > 127 ? 127 : c1);
      }
      for (int a = a0; a <= a1; a++)
        for (int u = hz_at[a + 128]; u < hz_at[a + 129]; u++) {
          const int k = hz_ord[u];
          bool in = true;
          for (int j = 0; j < 16 && in; j++) in = clip23(((S64)HF_VQ[k][j] * sc + 8) >> 4) == xi[j];
          if (in) zm[nz++] = k;
        }
      for (int w = 0; zero && w < 16; w++)
        for (U64 m = hz_zb[zk][w]; m; m &= m - 1) zm[nz++] = w * 64 + __builtin_ctzll(m);
      if (nz >= 1) {
        zq = true;
        for (int i = 1; i < nz; i++) {  // (in order, as the sums go)
          const int k = zm[i];
          int t = i;
          for (; t > 0 && zm[t - 1] > k; t--) zm[t] = zm[t - 1];
          zm[t] = k;
        }
        double W = 0, gw[32] = {0};
        for (int i = 0; i < nz; i++) {
          const double w = (double)hz_n[zm[i]] + 0.4;
          W += w, gw[zm[i] >> 5] += w;
        }
        for (int q = 0; q < 32; q++) zpg[q] = gw[q] / W * (1 - 32e-4) + 1e-4;
      }
    }
    // (since format 209, where none does in a 16-bit decode, whose rounding leaves the values about
    // 13 units RMS from their entry's decode in `open bitrate.dts`'s top subbands: each group's
    // counts, and then each entry's, times e^(-d / (2 s2)), d its (its nearest entry's) distance
    // past the nearest's and s2 the values' mean square from the coded entries' decodes, from the
    // 16th such vector on; e^x in IEEE's basic arithmetic. In 24-bit decodes too, 9 bytes bigger)
    bool sq = false;
    const bool sq_on = !mk && !zq && mn && bound[ch] && ss_rule() && nsmp == 16 && wav->bps == 2 && hs_n >= 16 && hs_e2 > 0;
    const double sk = sq_on ? 1.0 / (2.0 * hs_e2 * 1099511627776.0) : 0;
    if (sq_on) {
      S128 nr = md[0];
      for (int q = 1; q < 32; q++) nr = md[q] < nr ? md[q] : nr;
      double W = 0;
      for (int q = 0; q < 32; q++) {
        double m = 0;
        for (int i = 0; i < 32; i++) m += (double)hz_n[q * 32 + i] + 0.4;
        zpg[q] = m * det_exp_neg(-(double)(md[q] - nr) * sk), W += zpg[q];
      }
      if (W > 0) {
        sq = true;
        for (int q = 0; q < 32; q++) zpg[q] = zpg[q] / W * (1 - 32e-4) + 1e-4;
      }
    }
    const int g = code_cand(32, 5, (int)v >> 5, VK_HFG, ch, b, gn, 0, mu << 19, mn ? nullptr : og, mk ? mpg : zq || sq ? zpg : nullptr);
    if (zq) {
      double t = 0, vw[32] = {0};
      for (int i = 0; i < nz; i++)
        if (zm[i] >> 5 == g) {
          const double w = (double)hz_n[zm[i]] + 0.4;
          t += w, vw[zm[i] & 31] = w;
        }
      for (int i = 0; i < 32; i++) zpv[i] = t > 0 ? vw[i] / t * (1 - 32e-4) + 1e-4 : 1.0 / 32;
    }
    if (resc && !mn && !(tgo && !tg)) {  // (which ranked the encoder's group higher, in the boundary orders)
      int rc = 0, ro = 0;
      S128 oo[32];
      bgrp(go, oo, nullptr);
      for (int k = 0; k < 32; k++) rc += og[k] < og[g], ro += oo[k] < oo[g];
      const int rs = ur ? rc : ro, rp = ur ? ro : rc;
      if (rs != rp) hrs[rs < rp]++;
      if (hrs[0] + hrs[1] >= 1u << 16) hrs[0] >>= 1, hrs[1] >>= 1;
    }
    if (tried) {
      hfr[0] += mn, hfr[1]++;
      if (hfr[1] >= 1u << 16) hfr[0] >>= 1, hfr[1] >>= 1;
      hf_n += hf_n < 2048;
    }
    n_hfvq++;
    // (a lossless WAV's, where the group isn't the scores' first: the encoder's values lay past the
    // scores' boundary between the two, so the vectors go by the values moved onto it along the
    // scores' gradient where that has ranked the encoder's vector higher clearly more often than the
    // values as they are: `s.2.dts`'s top subband's vector the nearest 63.1% of the time there from
    // 62.2%, its core 0.1% smaller; FFmpeg's `master_audio_7.1_24bit.dts`'s and `3-1.dts`'s less)
    // (the top subband's, as above, onto the boundary's point the likeliest under the noise: each
    // value moved by its noise power times the gradient's, hf_noise()'s at T 2^19.5 times a quarter
    // of the code book's unit, `s.2.dts`'s core 0.17% smaller; from 2^17 to 2^22 within 0.02%. Since
    // format 85 onto its boundary with the group its largest key is against, hf_bound_grp_m()'s,
    // the one that binds, rather than with the first: 0.02%)
    // (since format 87 the top subband's, at the core's rate, by the mean of the noise given that
    // the encoder's group won: a normal variable along the gradient past the boundary, as above (the
    // values' noise sc 2^10 in these units), its mean there, det_trunc(), rather than the boundary
    // itself: `s.2.dts`'s core 0.11% smaller; sc 2^8.5 or 2^11.5 0.04-0.06% less. And where the
    // group was the scores' first too, given it won against the next: 0.06%)
    S64 xs[NSMP];
    bool pushed = false;
    int f1 = -1;  // (the next, where the group was the first)
    if (gwo && !mn && nsmp == 16 && g == f0)
      for (int q = 0; q < 32; q++)
        if (q != g && (f1 < 0 || gm[q] < gm[f1])) f1 = q;
    if (!mn && nsmp == 16 && (g != f0 || f1 >= 0)) {
      const int fk = g == f0 ? f1 : am[g] != g ? am[g] : f0;
      double g2 = 0, gx[16], rp[16];
      for (int j = 0; j < 16; j++) rp[j] = 1;
      if (gwn) hf_noise(X[ch][0], sc, 59 + gt, rp);
      for (int j = 0; j < 16; j++) gx[j] = 2.0 * (double)(hgw[fk][j] - hgw[g][j]) * (double)sc * 65536.0, g2 += gx[j] * gx[j] * rp[j];
      if (g2 > 0) {
        double lam = (double)(gm[g] - gm[fk]) / g2 / 8192.0;  // (hf_group_score()'s units: x 8192)
        if (gwo) {
          double vq;
          const double tau = ldexp((double)sc, 10), sg = sqrt(g2);
          lam = det_trunc(lam * sg / tau, 1e30, &vq) * tau / sg;
        }
        pushed = true;
        for (int j = 0; j < 16 && pushed; j++) {
          const double d = lam * gx[j] * rp[j];
          if (d > 1e12 || d < -1e12) pushed = false;  // (the values within 2^40: hf_dist()'s)
          else xs[j] = x[j] - nw_llround(d);
        }
        // (since format 88 the top subband's, then given that the group won against the one the
        // scores of the values pushed rank first of the rest too, the same way: 0.05%; against
        // two more, or the first again, less)
        if (gwo && pushed) {
          S128 s2[32];
          int f2 = -1;
          for (int q = 0; q < 32; q++) {
            s2[q] = gscore(q, xs);
            if (q != g && q != fk && (f2 < 0 || s2[q] < s2[f2])) f2 = q;
          }
          double h2 = 0, hx[16];
          for (int j = 0; j < 16; j++) hx[j] = 2.0 * (double)(hgw[f2][j] - hgw[g][j]) * (double)sc * 65536.0, h2 += hx[j] * hx[j] * rp[j];
          if (h2 > 0) {
            double vq;
            const double tau = ldexp((double)sc, 10), sh = sqrt(h2);
            const double mu = det_trunc((double)(s2[g] - s2[f2]) / h2 / 8192.0 * sh / tau, 1e30, &vq) * tau / sh;
            S64 xt[16];
            bool ok = true;
            for (int j = 0; j < 16 && ok; j++) {
              const double dd = mu * hx[j] * rp[j];
              if (dd > 1e12 || dd < -1e12) ok = false;
              else xt[j] = xs[j] - nw_llround(dd);
            }
            if (ok)
              for (int j = 0; j < 16; j++) xs[j] = xt[j];
          }
        }
      }
    }
    const bool up = pushed && hpw[1] > hpw[0] + 16 + hpw[0] / 32;
    KeyIx oc[32], cc[32];  // (the other order's boundary keys; the order's, as code_cand() may reorder cand)
    S128 kv[32], ko[32], ov[32], oo[32];
    S128 d0[32], d1[32];
    // (a lossless WAV's top subband at the core's rate: each value's distance weighed against the
    // encoder's noise there, its FFT's bin 0's, which goes with the bottom subband's value at the
    // sample: by T^2 / (T^2 + x0^2), T 2^26.5 times a quarter of the code book's unit (an entry's
    // step times the scale factor): `s.2.dts`'s core 0.28% smaller at 2^25.5; by the total level or
    // the path's about the same; 2^25 0.03% smaller, 2^24 2.4% bigger; 2^26.5 with the noise in
    // the boundary order below, 2^25.5 0.06% bigger, 2^24.5 1.4%, 2^27.5 0.07%. And the boundary
    // order's distance between two entries the noise's spread across their boundary: the encoder's
    // values are these and the noise, so its choice flips from the first to another where the noise
    // along the two entries' difference crosses their boundary, its spread the root of their squared
    // differences weighed by each value's noise power, hf_noise()'s at T 2^22.5 times that unit:
    // `s.2.dts`'s core 0.2% smaller; 2^24 0.05% bigger than that, 2^22 0.02%; the distances
    // between the entries weighed by T^2 / (T^2 + x0^2) instead 0.07% bigger than none; to the
    // power 1.25 or 0.75 0.1% bigger; the boundary keys of the distances unweighed, from their own
    // first, 0.2% bigger)
    double rv[16];
    if (gwn) hf_noise(X[ch][0], sc, 65 + gt, rv);
    if (gwo) {
      hf_dists_w(g, x, sc, X[ch][0], d0);
      if (pushed) hf_dists_w(g, xs, sc, X[ch][0], d1);
    } else {
      hf_dists(g, x, nsmp, sc, d0);
      if (pushed) hf_dists(g, xs, nsmp, sc, d1);
    }
    for (int i = 0; i < 32; i++) {
      const S128 k0 = d0[i], k1 = pushed ? d1[i] : k0;
      cand[i].k = kv[i] = up ? k1 : k0, cand[i].i = i;
      ko[i] = up ? k0 : k1;
    }
    if (nsmp == 16 && !gwn && !(hpd_on >> g & 1)) hf_pair_dists(g, hpd[g]), hpd_on |= 1u << g;
    double uv[16], kq = 0;  // (the noise's variance left along x, above)
    if (gwo && tg && tgv < 1) {
      double sx = 0;
      for (int j = 0; j < 16; j++) uv[j] = (double)X[ch][b][j] * rv[j], sx += (double)X[ch][b][j] * uv[j];
      kq = sx > 0 ? (1 - tgv) / sx : 0;
    }
    if (nsmp == 16) hf_bound_vec_m(kv, g, gwn ? rv : nullptr, hpd[g], 4, ov, kq > 0 ? uv : nullptr, kq);
    else hf_bound_vec(kv, g, nsmp, ov);
    if (pushed) {
      if (nsmp == 16) hf_bound_vec_m(ko, g, gwn ? rv : nullptr, hpd[g], 4, oo, kq > 0 ? uv : nullptr, kq);
      else hf_bound_vec(ko, g, nsmp, oo);
      for (int i = 0; i < 32; i++) cc[i].k = ov[i], cc[i].i = i, oc[i].k = oo[i], oc[i].i = i;
    }
    // (a lossless WAV's vectors: how far the nearest beats the next against the channel's level in
    // the subframe times the scale factor, as the encoder's arithmetic errs by its level: `s.2.dts`'s
    // encoder took the nearest of subband 28's 97% of the time within 2^-19 of that, 85% within
    // 2^-20, 49% within 2^-24; by the nearest's distance, 63% within 1/256 of it, 99% by 2^4 times
    // it or more)
    double mpv[32];
    if (mk) {  // (the entry's: of the samples of the encoder's group, or where fewer than MC_NG, of all)
      int ce[32] = {0}, ng = 0;
      for (int t = 0; t < mk; t++)
        if (mcg[t] == g) ce[mce[t]]++, ng++;
      if (ng < MC_NG) {
        ng = mk;
        for (int t = 0; t < mk; t++)
          if (mcg[t] != g) ce[hf_near(g, mcy[t], sc)]++;
      }
      const double al = MC_A * ng / MC_N;
      for (int i = 0; i < 32; i++) mpv[i] = (ce[i] + al) / (ng + 32 * al);
    }
    if (sq) {
      S128 dm = d0[0];
      for (int i = 1; i < 32; i++) dm = d0[i] < dm ? d0[i] : dm;
      double W = 0;
      for (int i = 0; i < 32; i++) zpv[i] = ((double)hz_n[g * 32 + i] + 0.4) * det_exp_neg(-(double)(d0[i] - dm) * sk), W += zpv[i];
      if (W > 0)
        for (int i = 0; i < 32; i++) zpv[i] = zpv[i] / W * (1 - 32e-4) + 1e-4;
      else
        sq = false;
    }
    v = g * 32 + code_cand(32, 5, (int)v & 31, VK_HFV, ch, b, gn, mu, mu, ov, mk ? mpv : zq || sq ? zpv : nullptr);
    if (!mk && bound[ch] && ss_rule() && nsmp == 16 && wav->bps == 2 && !zq) {  // (s2: hs_e2)
      double e2 = 0;
      for (int j = 0; j < 16; j++) {
        const double d = (double)X[ch][b][j] / 65536.0 - (double)clip23(((S64)HF_VQ[v][j] * sc + 8) >> 4);
        e2 += d * d;
      }
      e2 /= 16;
      hs_e2 = hs_n ? hs_e2 + (e2 - hs_e2) / 64 : e2;
      hs_n += hs_n < 1u << 30;
    }
    if (zq || sq) {
      hz_n[v]++;
      if (++hz_t >= 1u << 14) {
        hz_t = 0;
        for (int k = 0; k < 1024; k++) hz_n[k] >>= 1, hz_t += hz_n[k];
      }
    }
    if (pushed) {  // (which order ranked the encoder's vector higher, in the boundary orders)
      const int at = (int)v & 31, rc = rank_of(cc, 32, at), ro = rank_of(oc, 32, at);
      const int rp = up ? rc : ro, r0 = up ? ro : rc;
      if (rp != r0) hpw[rp < r0]++;
      if (hpw[0] + hpw[1] >= 1u << 16) hpw[0] >>= 1, hpw[1] >>= 1;
    }
    if (cpl_on(r, ch, b)) {  // (each m's group by the centroids)
      const int c = NSUB - 1 - b;
      for (int k = 0; k < CPL_K; k++) {
        S64 y[NSMP];
        cpl_values(c, ch, k, y, nsmp);
        int gb = 0;
        S128 db = hf_group_score(hgw, hge, 0, y, nsmp, sc);
        for (int gg = 1; gg < 32; gg++) {
          const S128 d = hf_group_score(hgw, hge, gg, y, nsmp, sc);
          if (d < db) db = d, gb = gg;
        }
        cpl_hit[c][k] += gb == (int)(v >> 5);
      }
    }
    if (!mn && nsmp == 16) {  // (the scores, where they ranked the groups)
#ifdef DTSD_HFDUMP
      if (ENC) hf_dump(x, sc, (int)v);
#endif
      // (not where the bottom subband's leak, 2^32 times as loud or more, swamps the top ones': their
      // groups go by its noise as much as by the encoder's scores; `s.2.dts`'s core 0.3% smaller)
      if (f0 != (int)(v >> 5) && lk < 3) hg_learn(x, sc, (int)(v >> 5), f0);
    }
    return v;
  }

  // --- the scale factors -----------------------------------------------------------------------------

  // The scale factor a decoded WAV says (the scale factor search): its values v (n of them, the
  // ADPCM prediction off) are what the decoder made of the indexes, or of a VQ vector (hfb), at the
  // step and scale factor; so of the entries from p - 3 to p + 5 (a VQ subband's to p + 12; where
  // low_on(), from p - 16), and past the window's top the two either side of the peak's
  // (peak_scale()) or the three about the vector's least-squares scale (vq_scale(); since format
  // 146: the 7-bit table's are 13-25 entries above the RMS rule's, `dtswavsample16.wav`'s a
  // quarter of the time, its core 69 KB to 18 KB), the one whose reconstruction lies nearest them,
  // where nearer by 4 times the next best's error at least (else -1; a lossless WAV's values are the
  // encoder's input: none is; a VQ subband's all the same, *conf -1); *conf the log2 of that ratio
  // less 2, to 7
  // (pa: a VQ subband's last scale factor, -1 none: since format 153 the vector the two-stage search
  // finds at its scale is a candidate too, at its own least-squares scale: a VQ subband's encoder
  // picks a scale factor 13-25 entries above the RMS rule's a quarter of the time in
  // `dtswavsample16.wav`, the vector then a quiet one, which the searches about the RMS rule's
  // didn't find where the shape search's was another: its scale factors there the core's 35% of
  // the time, the last one's scale 8 or more entries above the search's in 98% of the far misses;
  // its core 7.5% smaller)
  // (since format 198, where it is unsure outside the VQ subbands, its best into *pu and the band of the
  // ratio into *ub, 0 for 2 to 4, 1 for 1.25 to 2, 2 under 1.25: code_scale()'s switch, ssu)
  int scale_search(const CoreRec& r, const CoreSub& s, int ch, int b, int hfb, const S64* v, int n, int p, int* conf,
                   int pa = -1, int* pu = nullptr, int* ub = nullptr) {
    const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
    const int nt = sf_entries(r.shuff[ch]), a = s.abits[ch][b];
    S64 lo = 0, hi = 0;
    int vq = 0;
    if (!hfb) {
      quant_range(r, ch, a, lo, hi);
    } else {  // (the vector: the two-stage search's at the RMS's scale factor and 3 above, and the
              // entry most nearly a multiple of the values at its best scale factor, the nearest of
              // those: a decoded WAV's is the vector, its scale factor 1-12 above the RMS rule's)
      S128 bd = -1;
      for (int k = 0; k < 2; k++) {
        const S64 sc = tab[clip(p + 3 * k, 0, nt - 1)];
        S128 dd[32];
        hf_group_dists(v, n, sc, dd);
        for (int g = 0; g < 32; g++) cand[g].k = dd[g], cand[g].i = g;
        const int g = select_rank(cand, 32, 0);
        hf_dists(g, v, n, sc, dd);
        for (int e = 0; e < 32; e++) cand[e].k = dd[e], cand[e].i = e;
        const int q2 = g * 32 + select_rank(cand, 32, 0);
        const S128 d = vq_err(v, n, q2, sc, bd);
        if (bd < 0 || d < bd) bd = d, vq = q2;
      }
      if (pa >= 0) {  // (the two-stage search's at the last one, at the vector's best scale factor)
        const S64 sc = tab[clip(pa, 0, nt - 1)];
        S128 dd[32];
        hf_group_dists(v, n, sc, dd);
        for (int g = 0; g < 32; g++) cand[g].k = dd[g], cand[g].i = g;
        const int g = select_rank(cand, 32, 0);
        hf_dists(g, v, n, sc, dd);
        for (int e = 0; e < 32; e++) cand[e].k = dd[e], cand[e].i = e;
        const int q2 = g * 32 + select_rank(cand, 32, 0), c = vq_scale(v, n, q2, tab, nt);
        for (int i = c - 1; c >= 0 && i <= c + 1; i++)
          if (i >= 0 && i < nt) {
            const S128 d = vq_err(v, n, q2, tab[i], bd);
            if (d < bd) bd = d, vq = q2;
          }
      }
      {  // (the entry most nearly a multiple of the values, at its best scale factor)
        const int qs = hf_shape(v, n), c = vq_scale(v, n, qs, tab, nt);
        for (int i = imax(p - 3, 0); i <= imin(p + 12, nt - 1); i++) {
          const S128 d = vq_err(v, n, qs, tab[i], bd);
          if (d < bd) bd = d, vq = qs;
        }
        for (int i = c - 1; c >= 0 && i <= c + 1; i++)  // (and about its least-squares scale, past them)
          if (i > p + 12 && i < nt) {
            const S128 d = vq_err(v, n, qs, tab[i], bd);
            if (d < bd) bd = d, vq = qs;
          }
      }
    }
    S128 e1 = -1, e2 = -1;
    int best = -1, sec = -1;  // (sec: the second's)
    auto cand = [&](int i) {
      S128 e;
      if (hfb) {
        e = vq_err(v, n, vq, tab[i], e2);  // (past the second least: neither of the two then)
      } else {
        const S64 ss = step_for(r, ch, a, i);
        if (ss <= 0) return;
        e = quant_err(v, n, ss, lo, hi, e2);
      }
      if (best < 0 || e < e1) e2 = e1, e1 = e, sec = best, best = i;
      else if (e2 < 0 || e < e2) e2 = e, sec = i;
    };
    const int top = imin(p + (hfb ? 12 : 5), nt - 1);
    for (int i = imax(p - (hfb || !low_on() ? 3 : 16), 0); i <= top; i++) cand(i);
    const int c = hfb ? vq_scale(v, n, vq, tab, nt) : peak_scale(r, ch, a, lo, hi, v, n, top);
    for (int i = c - 1; c >= 0 && i <= c + hfb; i++)  // (past the window: the vector's three, the peak's two)
      if (i > top && i < nt) cand(i);
    if (best < 0 || e2 < 0) return -1;
    const S128 eps = (S128)n << (2 * AQ_F - 6);  // (an eighth of a unit a value)
    const S128 ratio = (e2 + eps) / (e1 + eps);
    if (ratio < 4) {
      const int u = ratio >= 2 ? 0 : (e2 + eps) * 4 >= (e1 + eps) * 5 ? 1 : 2;
      if (hfb) {  // (the RMS's is rarely a decoded VQ subband's; since format 201 its band, and the second's side)
        if (ub) *ub = u, *pu = sec;
        return *conf = -1, best;
      }
      if (pu) *pu = best, *ub = u;
      return -1;
    }
    *conf = imin(bitlen128((U128)ratio) - 3, SB_N - 1);
    return best;
  }
  // whether to try the search: in its first 2048 tries, while its rule is the one taken, and in 1
  // of 64 scale factors (it costs, and a lossless WAV's gains nothing); the rule: the search's
  // where it is right clearly more often than the better of the others
  int sf_base() const { return sfr[1] > sfr[0] + 64 + sfr[0] / 8 ? 1 : 0; }
  // (by a 32nd, the search's: on a lossless WAV it tracks the better rule, on a decoded one it is
  // ahead by a fifth or more within two frames. Since format 119, and the decoded WAVs' families
  // (abd, scd) with it, by a 16th in format 118; before, by 64 more and an 8th, which FATE's
  // 7-frame decoded samples never reached: the short streams 0.47% smaller, the decoded WAVs'
  // 0.69%, the lossless ones' the same; by any lead, FATE's x96_xch sample, whose search is no
  // better than the RMS rule, 32 bytes bigger). Until format 149 the search's count grew where it was
  // tried and the rules' on every scale factor: once off past its first 2048 tries, tried on 1 in
  // 64, it never came on again; and where it found none (no scale factor 4 times nearer than the
  // next) it was counted as the rule's. Since then they are counted where it found one, and only where the
  // two differ: `padded.dts` (FFmpeg's samples; 5.1 at 1509 kbps, under -66 dBFS for its first 340
  // frames and -40 after), whose search, unsure on its quiet start, was counted there as the RMS
  // rule's against scale_ceil()'s, which won, was taken from its 47th frame on, from never: its core
  // 418846 bytes to 167352, 60% smaller (counted where tried, 186653; where it differs but its none
  // as the rule's, 181522)
  bool ss_rule_of() const {
    const int k = sf_base();
    return sfq[k][1] > sfq[k][0] + sfq[k][0] / 32;
  }
  bool ss_rule() const { return ssr_on; }  // (ss_rule_of()'s, made again where sfr and sfq change)
  // whether the search goes down to 16 under the RMS rule's: where after 256 tries more than an
  // eighth of the scale factors have lain under its window. FFmpeg's encoder takes, at its fine
  // steps, the least scale factor whose range holds the subband's peak (dcaenc.c's
  // calc_one_scale()), 3-14 entries under the RMS rule's: its streams' scale factors then 76-99%
  // the prediction from 33-71%, their cores 18-51% smaller; every stream's so, the DTS encoders'
  // decodes found finer lattices than theirs as near (`ES 6.1 16bit.dts`'s core 11% bigger)
  bool low_on() const { return sfl[1] >= 256 && sfl[0] * 8 > sfl[1]; }
  bool search_on() const { return ss_n < 2048 || ss_rule() || !(n_sf & 63); }
  // the same of the bit allocation search, of the ABITS: in its first 512 (the 7-frame samples' the
  // same, 4-8% faster), and while it has been right clearly more often than the first guess without
  // it (a lossless WAV's search, which rarely finds one, as often: then it ran on, for nothing, its
  // streams the same and 7.6% faster); since format 148, of those first 512 only every 8th where it
  // has been right 24 times fewer than the first guess (FATE's 7-frame samples', whose first
  // guesses win from their first frames, and the lossless WAVs': the decoded ones' searches lead
  // from their first tries; FATE's XCH sample 4% faster, the sets' sizes the same to a few bytes);
  // since format 150 wherever the scale factor search's rule holds too, its ABITS the first guess
  // or the second wherever it runs (`padded.dts`'s, not clearly more often right than the first
  // guess it is counted against, ran on 36% of its ABITS: its core 10.5% smaller, as fast); since
  // format 195 every 8th of the first 512 where it has been right no more often than the first
  // guess (the DTS:X sample's, right 36 times to the first guess's 99, ran on all 280 of its ABITS:
  // 5% of its instructions); since format 196 as where the scale factor search's rule isn't taken
  // wherever the WAV isn't the core's audio (pm_lossless())
  // (the rule: by 16 and a 32nd since format 119, by 32 before: the decoded WAVs' streams but
  // FATE's 1-7 bytes smaller; by 8 and a 64th, a lossless WAV's too, `s.2.dts`'s first 3 MB's 5
  // bytes bigger)
  bool ab_rule() const { return abr[1] > abr[0] + 16 + abr[0] / 32; }
  // whether the families of a decoded WAV's (sdd, hid, smd, vpd) take the decisions: where either
  // search has been right clearly more often (abd's rule), and at -9 where after a 5.1 frame's
  // indexes under 90% of them have been the audio's (the decodes of FATE's XBR and XXCH samples,
  // whose searches fail too: 82.9-85% the audio's; `x96_xch_61_24_96_3840.dtsc` 23 bytes bigger with
  // the others' families, at 95% the lossless WAVs' noisy first frames theirs; at -8 the 8-frame cut
  // of the Cymatics stream, 75.5%, 20 bytes bigger)
  bool dw_rule() const {
    return ss_rule() || ab_rule() || (LV::id == 9 && n_smp >= SP_HN && n_hit * 100 < n_smp * 90);
  }
  // sid's side information, sdd's where the WAV is decoded (the joint scale factors jsc's either way);
  // since format 167 sdn's for a channel the WAV doesn't bind (nw), the LFE's too where it isn't bound
  S64 side_code(int fld, int ch, int b, S64 v, S64 lo, S64 hi, int bit1, S32 A, S32 P, int ac, int ab, int ec, int tr = 0,
                bool nw = false) {
    if (nw && fld != SF_JSCALE) return B::template side_val<M_sdn_v>(B::f_sdn, fld, ch, b, v, lo, hi, bit1, A, P, ac, ab, ec, tr);
    if (fld == SF_JSCALE || !dw_rule()) return B::side_code(fld, ch, b, v, lo, hi, bit1, A, P, ac, ab, ec, tr);
    return B::template side_val<M_sdd_v>(B::f_sdd, fld, ch, b, v, lo, hi, bit1, A, P, ac, ab, ec, tr);
  }
  S64 side_index(int fld, int ch, int b, S64 v, int nbits, S32 A, int ac, int ab, bool nw = false) {
    if (nw) return B::template side_ix<M_sdn_v>(B::f_sdn, fld, ch, b, v, nbits, A, ac, ab);
    if (!dw_rule()) return B::side_index(fld, ch, b, v, nbits, A, ac, ab);
    return B::template side_ix<M_sdd_v>(B::f_sdd, fld, ch, b, v, nbits, A, ac, ab);
  }
  // whether PMODE's searches (where the scale factor search's rule is taken) have found the values
  // on a lattice in under a 16th of their last 32 or more, of those where the step lay 8 of the
  // WAV's LSBs or more above (a decoded WAV's values on it within its rounding) and the subband
  // wasn't predicted: a WAV whose values aren't the core's decode, the core's audio or not. Since
  // format 196 there PMODE's search runs on every 16th of its chances alone, its fit else 1 (near a
  // lattice), and the bit allocation search as where the rule isn't taken: the DTS:X sample's,
  // whose 7.1 WAV is its bed without the heights (its indexes the audio's 36.8% of the time), 2 of
  // the first 32 so, 3% fewer instructions; the other 66 runs of the corpus the same, none of
  // theirs under a 16th. Since format 197 there the scale factor search (code_scale(), the better
  // RMS rule's taken), the transient search (the lossless WAVs' rule's), the HF VQ code book's
  // nearest entries (code_hfvq()) and the ADPCM predictor search (code_pvq()) are left out too:
  // the DTS:X sample's 7.6% fewer instructions compressing and 9.5% decompressing, its core 20
  // bytes smaller (its scale factor search right less often there than the RMS rules)
  bool pm_lossless() const { return pmz[1] >= 32 && pmz[0] * 16 < pmz[1]; }
  bool pm_on() const { return !pm_lossless() || !(n_pm & 15); }
  bool pm_loud(const CoreRec& r, int ch, int a, int p) const {  // (ABITS a's step at scale factor p)
    return a > 0 && step_for(r, ch, a, p) >= ((S64)1 << (wav->bps == 2 ? 33 : 25));
  }
  void pm_add(int fit) {
    pmz[0] += fit == 0, pmz[1]++;
    if (pmz[1] >= 256) pmz[0] >>= 1, pmz[1] >>= 1;
  }
  bool ab_search_on() const {
    if ((ss_rule() && !pm_lossless()) || abr[1] > abr[0] + 32 + abr[0] / 64) return true;
    if (ab_n < 512) return abr[0] < abr[1] || !(n_ab & 7);
    return !(n_ab & 63);
  }
  bool hf_min_on() const { return hf_n < 2048 || hfr[0] * 8 > hfr[1] || !(n_hfvq & 63); }

  // The ABITS a decoded WAV says (the bit allocation search): its values v (n of them, the ADPCM
  // prediction off) are what the decoder made of indexes at the step of the ABITS and a scale
  // factor; so of ABITS a0..a1 (g the guess) and the scale factors p - 3 to p + 5, the pair whose
  // lattice lies nearest them in its steps (a finer one fits as nearly but in more of its steps, a
  // coarser one misses the values between its points), of pairs as near the coarser lattice, then
  // the scale factor nearer p (where the values all lie on both, as a 3-level quantizer's do on the
  // 7-level one's at the same scale factor: `ES 6.1 16bit.dts`'s search right 99.23% of the time
  // from 97.90%, its core 2.1% smaller): 1 + its ABITS, where an index it makes isn't 0 (else 0:
  // the values say nothing); *conf the log2 of the next pair's distance over its, 0-7 (a pair as
  // near isn't counted), *dbest its distance (norm_dist()'s), *ibest its scale factor. And where
  // none fits within 3 eps (but where FFmpeg's encoder is made again: it takes no transients), a
  // transient's: of the ABITS a0..a1, the one whose lattice fits the subsubframes before some one
  // and those from it on, each part at a scale factor of its own (part_fit()), the nearest, where 4
  // times nearer than the pair at least (*dbest still the pair's: `ES 6.1 16bit.dts`'s search right
  // 99.71%, its core 12.8% smaller still, FATE's `dts_es.dts`'s 9.2%, `open bitrate.dts`'s 10.0%).
  // Until format 147 that only where none fit within a 64th of a step squared a value, as the
  // transient search did until format 146: but a transient's quiet first part lies near 0 on the
  // second's lattice, and one lattice fits its values that well (the DTS CD's sample's search right
  // in 97.8% of its ABITS from 90.6%, its bit allocations 2.2 KB to 0.4; `dtswavsample14.wav`'s,
  // right too seldom before to be taken, 15.3 KB to 2.1, its PMODEs 1.3 KB to 0.5). And a split
  // where the pair fits to that 64th yields to a coarse lattice's one scale factor (below) as near
  // as it, by the cut at its distance and eps (`dtswavsample16.wav`'s encoder takes no transients:
  // without it, its bit allocations 3.7% bigger). (Only the pairs under cut: 0 where none is, and
  // no transients.) Since format 146, but where FFmpeg's encoder is made again (its ABITS its own),
  // and not after another transient's: the coarse lattices under a0..a1 by themselves, ABITS 1 to
  // AB_COARSE, by the cut at the range pair's distance and eps (as near as it, or nearer): theirs
  // taken where 4 times nearer, and where as near, the one of the two that has been the ABITS more
  // often (abk, by an eighth and 2: a 3-level quantizer's values, 0 and a step either side, lie as
  // well on the lattices of more levels at a finer step, and which of them an encoder takes is its
  // own: `dtswavsample16.wav`'s the coarse one, `ES 6.1 16bit.dts`'s the range's). Since format 148,
  // where the range's pair is within 3 eps and no coarse lattice as near, the ABITS between those
  // and the range the same way, their ties learned with the coarse ones' (a subband whose signal
  // falls takes the quantizer of fewer levels its values lie on, under the window as often as in
  // it: 72% of `dtswavsample16.wav`'s misses, its core 14% smaller). Then where the pair isn't
  // within 3 eps, the other ABITS of af0..af1 by the cut at 3 eps, theirs taken where 4 times
  // nearer (a subband's ABITS leaps from about its last where its signal does:
  // `dtswavsample16.wav`'s bit allocations 98 KB to 15 KB, the DTS CD's 2.6 KB to 2.2; every ABITS
  // in the first pass instead, its window's guess lost, the DTS CD's 4.3 KB); since format 148
  // while a quarter of the range's pairs at least have been within 3 eps lately (ab_ex: FATE's
  // 7-frame samples' decodes, noise near full scale and clipped, 12% of theirs, and the pass, which
  // found none of theirs, cost them 4% of the time; `dtswavsample16.wav` 8 bytes bigger).
  // (The pairs by their distance at the 2 largest values, each one's whole distance, the largest
  // values first, while it could still be less than the second best's: as trying them all does.)
  // a pair of abits_pass()'s: its step and range, its ABITS and scale factor, and a bound under its
  // distance (norm_dist()'s of its exact squared distance), lb (ab_bounds())
  struct AbPair {
    S64 ss, lo, hi;
    double lb;
    S8 a, i;
  };
  // The pairs pr's (np of them) distances at the values w (n of them) in doubles: each value's index
  // as QErr::err() finds it, floor(|64 w| / ss + 1/2), exact in doubles but within 1e-7 of a half
  // (where the estimate's rounding could decide: then the pair's indexes by QErr's exact rule), its
  // point as dequantize() makes it (exact), the squares summed (each within 2^-53 of it) and normed:
  // so within 2^-47 of the exact distance before norm_dist()'s floor, lb 1e-12 under that less 2.
  static void ab_bounds(const S64* w, int n, AbPair* pr, int np) {
    alignas(32) double ua[NSMP + 4], sg[NSMP + 4], vd[NSMP + 4];
    const int n4 = (n + 3) & ~3;
    for (int j = 0; j < n4; j++) {
      const S64 v = j < n ? w[j] : 0;
      ua[j] = (double)(v < 0 ? -v : v) * 64, sg[j] = v < 0 ? -0.0 : 0.0, vd[j] = (double)v;
    }
    for (int k = 0; k < np; k++) {
      AbPair& x = pr[k];
      int shift = 0;
      S64 ssh = x.ss;
      if (x.ss > (1 << 23)) shift = ilog2((U64)(x.ss >> 23)) + 1, ssh = x.ss >> shift;
      const int sh = 22 - shift;
      const double inv = 1.0 / (double)x.ss, dh = sh > 0 ? (double)((U64)1 << (sh - 1)) : 0.0,
                   dsc = sh > 0 ? 1.0 / (double)((U64)1 << sh) : 1.0, dssh = (double)ssh, dlo = (double)x.lo, dhi = (double)x.hi;
      double e = 0;
      bool tie = false;
#ifdef DTSD_AVX2
      const __m256d vinv = _mm256_set1_pd(inv), half = _mm256_set1_pd(0.5), tl = _mm256_set1_pd(1e-7), th = _mm256_set1_pd(1 - 1e-7),
                    big = _mm256_set1_pd(16777216.0), vlo = _mm256_set1_pd(dlo), vhi = _mm256_set1_pd(dhi),
                    vssh = _mm256_set1_pd(dssh), vdh = _mm256_set1_pd(dh), vdsc = _mm256_set1_pd(dsc),
                    c23lo = _mm256_set1_pd(-8388608.0), c23hi = _mm256_set1_pd(8388607.0), f16 = _mm256_set1_pd(65536.0);
      __m256d acc = _mm256_setzero_pd(), tm = _mm256_setzero_pd();
      for (int j = 0; j < n4; j += 4) {
        const __m256d tq = _mm256_add_pd(_mm256_mul_pd(_mm256_load_pd(ua + j), vinv), half);
        const __m256d qa = _mm256_floor_pd(tq), fr = _mm256_sub_pd(tq, qa);
        tm = _mm256_or_pd(tm, _mm256_and_pd(_mm256_cmp_pd(tq, big, _CMP_LT_OQ),
                                            _mm256_or_pd(_mm256_cmp_pd(fr, tl, _CMP_LT_OQ), _mm256_cmp_pd(fr, th, _CMP_GT_OQ))));
        const __m256d qv = _mm256_min_pd(_mm256_max_pd(_mm256_xor_pd(qa, _mm256_load_pd(sg + j)), vlo), vhi);
        __m256d y = _mm256_mul_pd(qv, vssh);
        if (sh > 0) y = _mm256_floor_pd(_mm256_mul_pd(_mm256_add_pd(y, vdh), vdsc));
        y = _mm256_min_pd(_mm256_max_pd(y, c23lo), c23hi);
        const __m256d d = _mm256_sub_pd(_mm256_load_pd(vd + j), _mm256_mul_pd(y, f16));
        acc = _mm256_add_pd(acc, _mm256_mul_pd(d, d));
      }
      alignas(32) double a4[4];
      _mm256_store_pd(a4, acc);
      e = (a4[0] + a4[1]) + (a4[2] + a4[3]);
      tie = _mm256_movemask_pd(tm) != 0;
#else
      for (int j = 0; j < n; j++) {
        const double tq = ua[j] * inv + 0.5, qa = floor(tq), fr = tq - qa;
        if (tq < 16777216.0 && (fr < 1e-7 || fr > 1 - 1e-7)) tie = true;
        double qv = sg[j] != 0 || signbit(sg[j]) ? -qa : qa;
        qv = qv < dlo ? dlo : qv > dhi ? dhi : qv;
        double y = qv * dssh;
        if (sh > 0) y = floor((y + dh) * dsc);
        y = y < -8388608.0 ? -8388608.0 : y > 8388607.0 ? 8388607.0 : y;
        const double d = vd[j] - y * 65536.0;
        e += d * d;
      }
#endif
      if (tie) {  // (the indexes exact, as QErr::err() finds them; the squares in doubles still)
        QErr q;
        int nz = 0;
        q.set(x.ss, x.lo, x.hi);
        e = 0;
        for (int j = 0; j < n; j++) {
          const double d = (double)q.dev(w[j], &nz);
          e += d * d;
        }
      }
      x.lb = e * 268435456.0 / ((double)x.ss * (double)x.ss) * (1 - 1e-12) - 2;
    }
  }
  // The cut's search, where nearly always no pair fits (a lossless WAV's predictors, and a decoded
  // one's but the decoder's): whether one could, its error sum within lim (the heap's, d2 cut, while
  // none has fitted: those popped then are all of them, each failing at its lim or fitting), its
  // values' squared distances in doubles, each index as ab_bounds() finds it, 4 pairs at a time;
  // false only where each pair's sum is past its lim by more than the doubles' rounding ((n + 1)
  // 2^-53 of it at most; lim at most l + 1) before any index of it lies within 1e-7 of a rounding
  // boundary (there the estimate could be off by 1: then true, as the exact search finds)
  // (code_pvq()'s searches, one for each predictor it tries, the core's frame, the channel and the
  // cut ac_cut the same in each: the pairs' entries as the first of them that took each made it
  // (ac_on; ac_cur the subband's search's, an entry its st's), k 1 where the pair has no step, 2
  // where its limit is past the doubles' range; on the coroutine's zeroed pages, st 0 none's. The
  // searches abits_search() makes within them, at cuts of their own, as before. The DTS:X sample
  // with its WAV 6-7% fewer instructions, its first subbands' searches hundreds of tries)
  struct AcEnt {
    double inv, ssh, dh, dsc, plo, phi, lim;
    U32 st;
    U8 k;
  };
  mutable AcEnt ac_e[27][SF7_N];
  U32 ac_cur;
  U64 ac_cut;
  bool ac_on;
  bool ab_cut_any(const CoreRec& r, int ch, const S64* v, int n, int a0, int a1, int p, U64 cut) const {
    constexpr int NP = 27 * 9;
    alignas(32) double inv[NP + 3], ssh[NP + 3], dh[NP + 3], dsc[NP + 3], plo[NP + 3], phi[NP + 3], lim[NP + 3];
    const int nt = sf_entries(r.shuff[ch]), i0 = imax(p - 3, 0), i1 = imin(p + 5, nt - 1);
    int m = 0;
    // (a pair's entries: its step ss, the range lo..hi; false where the pair has no step, its limit
    // l past the doubles' range then the search's: ok false)
    auto entry = [&](int a, int i, S64 lo, S64 hi, bool& ok) {
      ok = true;
      const S64 ss = step_for(r, ch, a, i);
      if (ss <= 0) return false;
      const double l = (double)cut * (double)ss * (double)ss / 268435456.0 * (1 + 1e-9);
      if (!(l < 1e36) || ss >= (S64)1 << 48) return ok = false, false;
      int shift = 0;
      S64 sh_ss = ss;
      if (ss > (1 << 23)) shift = ilog2((U64)(ss >> 23)) + 1, sh_ss = ss >> shift;
      const int sh = 22 - shift;
      inv[m] = 1.0 / (double)ss, ssh[m] = (double)sh_ss, dh[m] = sh > 0 ? (double)((U64)1 << (sh - 1)) : 0.0;
      dsc[m] = sh > 0 ? 1.0 / (double)((U64)1 << sh) : 1.0, plo[m] = (double)lo, phi[m] = (double)hi;
      lim[m] = (l + 1) * (1 + 1e-12);
      return true;
    };
    if (!ac_on || cut != ac_cut)
      for (int a = a0; a <= a1; a++) {
        S64 lo, hi;
        quant_range(r, ch, a, lo, hi);
        for (int i = i0; i <= i1; i++) {
          bool ok;
          if (entry(a, i, lo, hi, ok)) m++;
          else if (!ok) return true;
        }
      }
    else
      for (int a = a0; a <= a1; a++) {
        S64 lo = 0, hi = 0;
        bool qr = false;
        for (int i = i0; i <= i1; i++) {
          AcEnt& c = ac_e[a][i];
          if (c.st != ac_cur) {
            if (!qr) quant_range(r, ch, a, lo, hi), qr = true;
            bool ok;
            c.st = ac_cur;
            if (entry(a, i, lo, hi, ok)) {
              c.inv = inv[m], c.ssh = ssh[m], c.dh = dh[m], c.dsc = dsc[m], c.plo = plo[m], c.phi = phi[m], c.lim = lim[m];
              c.k = 0, m++;
              continue;
            }
            c.k = ok ? 1 : 2;
          } else if (!c.k) {
            inv[m] = c.inv, ssh[m] = c.ssh, dh[m] = c.dh, dsc[m] = c.dsc, plo[m] = c.plo, phi[m] = c.phi, lim[m] = c.lim;
            m++;
            continue;
          }
          if (c.k == 2) return true;
        }
      }
    alignas(32) double ua[NSMP], sg[NSMP], vd[NSMP];
    for (int j = 0; j < n; j++) {
      const S64 x = v[j], ax = x < 0 ? -x : x;
      if (ax >= (S64)1 << 44) return true;  // (the doubles exact within 2^53)
      ua[j] = (double)ax * 64, sg[j] = x < 0 ? -0.0 : 0.0, vd[j] = (double)x;
    }
#ifdef DTSD_AVX2
    for (; m & 3; m++) inv[m] = 0, ssh[m] = 0, dh[m] = 0, dsc[m] = 1, plo[m] = 0, phi[m] = 0, lim[m] = -1;  // (past at once)
    const __m256d half = _mm256_set1_pd(0.5), tl = _mm256_set1_pd(1e-7), th = _mm256_set1_pd(1 - 1e-7),
                  big = _mm256_set1_pd(16777216.0), c23lo = _mm256_set1_pd(-8388608.0), c23hi = _mm256_set1_pd(8388607.0),
                  f16 = _mm256_set1_pd(65536.0);
    for (int k = 0; k < m; k += 4) {
      const __m256d vinv = _mm256_load_pd(inv + k), vssh = _mm256_load_pd(ssh + k), vdh = _mm256_load_pd(dh + k),
                    vdsc = _mm256_load_pd(dsc + k), vlo = _mm256_load_pd(plo + k), vhi = _mm256_load_pd(phi + k),
                    vlim = _mm256_load_pd(lim + k);
      __m256d acc = _mm256_setzero_pd();
      int past = _mm256_movemask_pd(_mm256_cmp_pd(acc, vlim, _CMP_GT_OQ));
      for (int j = 0; j < n && past != 15; j++) {
        const __m256d tq = _mm256_add_pd(_mm256_mul_pd(_mm256_broadcast_sd(ua + j), vinv), half);
        const __m256d qa = _mm256_floor_pd(tq), fr = _mm256_sub_pd(tq, qa);
        const __m256d tie = _mm256_and_pd(_mm256_cmp_pd(tq, big, _CMP_LT_OQ),
                                          _mm256_or_pd(_mm256_cmp_pd(fr, tl, _CMP_LT_OQ), _mm256_cmp_pd(fr, th, _CMP_GT_OQ)));
        if (_mm256_movemask_pd(tie) & ~past) return true;
        const __m256d qv = _mm256_min_pd(_mm256_max_pd(_mm256_xor_pd(qa, _mm256_broadcast_sd(sg + j)), vlo), vhi);
        __m256d y = _mm256_floor_pd(_mm256_mul_pd(_mm256_add_pd(_mm256_mul_pd(qv, vssh), vdh), vdsc));
        y = _mm256_min_pd(_mm256_max_pd(y, c23lo), c23hi);
        const __m256d d = _mm256_sub_pd(_mm256_broadcast_sd(vd + j), _mm256_mul_pd(y, f16));
        acc = _mm256_add_pd(acc, _mm256_mul_pd(d, d));
        past = _mm256_movemask_pd(_mm256_cmp_pd(acc, vlim, _CMP_GT_OQ));
      }
      if (past != 15) return true;
    }
#else
    for (int k = 0; k < m; k++) {
      double e = 0;
      int j = 0;
      for (; j < n && !(e > lim[k]); j++) {
        const double tq = ua[j] * inv[k] + 0.5, qa = floor(tq), fr = tq - qa;
        if (tq < 16777216.0 && (fr < 1e-7 || fr > 1 - 1e-7)) return true;
        double qv = signbit(sg[j]) ? -qa : qa;
        qv = qv < plo[k] ? plo[k] : qv > phi[k] ? phi[k] : qv;
        double y = floor((qv * ssh[k] + dh[k]) * dsc[k]);
        y = y < -8388608.0 ? -8388608.0 : y > 8388607.0 ? 8388607.0 : y;
        const double d = vd[j] - y * 65536.0;
        e += d * d;
      }
      if (!(e > lim[k])) return true;
    }
#endif
    return false;
  }
  int abits_search(const CoreRec& r, int ch, const S64* v, int n, int g, int a0, int a1, int p, int* conf, U64* dbest,
                   U64 cut = ~0ull, int* ibest = nullptr, int af0 = 0, int af1 = -1) {
    constexpr int NP = 27 * 9, NK = 2;
    const int nt = sf_entries(r.shuff[ch]), nk = imin(n, NK);
    if (cut != ~0ull && !ab_cut_any(r, ch, v, n, a0, a1, p, cut)) return ab_v = v, 0;
    auto mag = [](S64 x) { return x < 0 ? -x : x; };
    S64 w[NSMP];  // (the values, the largest first)
    for (int j = 0; j < n; j++) {
      int k = j;
      while (k > 0 && mag(w[k - 1]) < mag(v[j])) w[k] = w[k - 1], k--;
      w[k] = v[j];
    }
    if (!n || !w[0]) return 0;  // (all 0s: every pair's indexes are 0s)
    ab_v = v;
    struct Pair {
      U64 d;  // (its distance at the largest values: at most its whole one's)
      S128 e;
      int nz;
      S8 a, i;
    } pr[NP];
    QErr qe[NP];
    int np = 0;
    const int i0 = imax(p - 3, 0), i1 = imin(p + 5, nt - 1);
    // (from the guesses out, g's and p: of equal distances the nearer pair; the scale factors' order
    // made once)
    int io[17], ni = 0;
    for (int ki = 0; ki <= 2 * (i1 - i0); ki++) {
      const int i = ki & 1 ? p + (ki + 1) / 2 : p - ki / 2;
      if (i >= i0 && i <= i1) io[ni++] = i;
    }
    const int ga = clip(g, a0, a1);
    if (cut == ~0ull) {
      const U64 t0 = ab_tdist, eps = 2 * (U64)n;
      ab_tdist = ~0ull;
      int G = abits_pass(r, ch, w, n, ga, a0, a1, p, io, ni, conf, dbest, ibest);
      const bool tr = ab_tdist != ~0ull;  // (a transient's)
      if (!tr) ab_tdist = t0;
      ab_g1 = ab_gc = 0;
      if (ffe_ok || (tr && *dbest >= (U64)n << 10)) return G;
      if (tr) {  // (a split where one lattice fits to a 64th: a coarse lattice's one scale factor as near, rather)
        if (a0 > 1) {
          int cc = 0, ic = 0;
          U64 dc = ~0ull;
          const U64 td = ab_tdist, cutt = td > ~0ull - 2 * eps ? ~0ull - 1 : td + eps + 1;
          const int Gc = abits_search(r, ch, w, n, 1, 1, imin(AB_COARSE, a0 - 1), p, &cc, &dc, cutt, &ic);
          if (Gc) {
            G = Gc, *conf = cc, *dbest = dc, ab_tdist = t0;
            if (ibest) *ibest = ic;
          }
        }
        return G;
      }
      if (a0 > 1) {  // (the coarse lattices)
        int cc = 0, ic = 0;
        U64 dc = ~0ull;
        const U64 cutc = !G ? (U64)n << 20 : *dbest > ~0ull - 2 * eps ? ~0ull - 1 : *dbest + eps + 1;
        const int Gc = abits_search(r, ch, w, n, 1, 1, imin(AB_COARSE, a0 - 1), p, &cc, &dc, cutc, &ic);
        if (Gc) {
          const bool clear = !G || (*dbest + eps) / (dc + eps) >= 4, tie = !clear && dc <= *dbest + eps;
          if (tie) ab_g1 = G, ab_gc = Gc;
          if (clear || (tie && abk[1] > abk[0] + abk[0] / 8 + 2)) {
            G = Gc, *conf = cc, *dbest = dc;
            if (ibest) *ibest = ic;
          }
        }
      }
      if (G - 1 >= a0 && *dbest < 3 * eps && !ab_g1 && af0 <= a0 - 1 && a0 - 1 > AB_COARSE) {
        // (the range's pair within 3 eps, no coarse lattice as near: the ABITS between the coarse ones
        // and the range by the cut at its distance and eps, as near as it, the one of the two that has
        // been the ABITS more often, as the coarse pass's)
        const int l0 = imax(af0, AB_COARSE + 1), l1 = a0 - 1;
        int c2 = 0, i2 = 0;
        U64 d2 = ~0ull;
        const int G2 = abits_search(r, ch, w, n, l1, l0, l1, p, &c2, &d2, *dbest + eps + 1, &i2);
        if (G2) {
          ab_g1 = G, ab_gc = G2;
          if (abk[1] > abk[0] + abk[0] / 8 + 2) {
            G = G2, *conf = c2, *dbest = d2;
            if (ibest) *ibest = i2;
          }
        }
      }
      ab_ex[0] += G && *dbest < 3 * eps, ab_ex[1]++;
      if (ab_ex[1] >= 1u << 12) ab_ex[0] >>= 1, ab_ex[1] >>= 1;
      if (af1 >= af0 && (af0 < a0 || af1 > a1) && (!G || *dbest >= 3 * eps) && (ab_ex[1] < 64 || 4 * ab_ex[0] >= ab_ex[1])) {
        // (the rest of af0..af1, under and over: no pair of the range's or the coarse pass's lies within 3 eps)
        const int l0 = imax(af0, a0 > 1 ? imin(AB_COARSE, a0 - 1) + 1 : af0), l1 = imin(af1, a0 - 1),
                  u0 = imax(af0, a1 + 1), u1 = af1;
        int G2 = 0, c2 = 0, i2 = 0;
        U64 d2 = ~0ull;
        if (l0 <= l1) G2 = abits_search(r, ch, w, n, l1, l0, l1, p, &c2, &d2, 3 * eps, &i2);
        if (u0 <= u1) {
          int c3 = 0, i3 = 0;
          U64 d3 = ~0ull;
          const int G3 = abits_search(r, ch, w, n, u0, u0, u1, p, &c3, &d3, G2 && d2 < 3 * eps ? d2 + 1 : 3 * eps, &i3);
          if (G3 && (!G2 || d3 < d2)) G2 = G3, c2 = c3, d2 = d3, i2 = i3;
        }
        if (G2 && d2 < 3 * eps && (!G || (*dbest + eps) / (d2 + eps) >= 4)) {
          G = G2, *conf = c2, *dbest = d2;
          if (ibest) *ibest = i2;
        }
      }
      return G;
    }
    for (int ka = 0; ka <= 2 * (a1 - a0); ka++) {
      const int a = ka & 1 ? ga + (ka + 1) / 2 : ga - ka / 2;
      if (a < a0 || a > a1) continue;
      S64 lo, hi;
      quant_range(r, ch, a, lo, hi);
      for (int z = 0; z < ni; z++) {
        const int i = io[z];
        const S64 ss = step_for(r, ch, a, i);
        if (ss <= 0 || np >= NP) continue;
        QErr& q = qe[np];
        Pair& x = pr[np];
        q.set(ss, lo, hi);
        x.e = 0, x.nz = 0;
        for (int k = 0; k < nk; k++) x.e += q.err(w[k], &x.nz);
        x.d = norm_dist(x.e, ss), x.a = (S8)a, x.i = (S8)i;
        np++;
      }
    }
    U128 ord[NP];  // (those under cut, by that distance, the first of equals first: a heap of d 2^8 + k)
    int no = 0;
    for (int k = 0; k < np; k++)
      if (pr[k].d < cut) ord[no++] = (U128)pr[k].d << 8 | (unsigned)k;
    if (!no) return 0;
    auto down = [&](int i) {
      for (int c; (c = 2 * i + 1) < no; i = c) {
        if (c + 1 < no && ord[c + 1] < ord[c]) c++;
        if (!(ord[c] < ord[i])) break;
        const U128 t = ord[c];
        ord[c] = ord[i], ord[i] = t;
      }
    };
    for (int i = no / 2 - 1; i >= 0; i--) down(i);
    U64 d1 = ~0ull, d2 = cut;
    int best = -1, bnz = 0;
    while (no > 0 && ((U64)(ord[0] >> 8) < d2 || (best >= 0 && (U64)(ord[0] >> 8) <= d1))) {
      const int at = (int)(ord[0] & 255);
      ord[0] = ord[--no];
      down(0);
      const QErr& q = qe[at];
      S128 e = pr[at].e, lim = ~(U128)0 >> 1;
      int nz = pr[at].nz, j = nk;
      if (d2 != ~0ull) {  // (a distance past lim is past d2's: in doubles, made larger)
        const double l = (double)d2 * (double)q.ss * (double)q.ss / 268435456.0 * (1 + 1e-9);
        if (l < 1e36) lim = (l < 9e18 ? (S128)(S64)l : (S128)l) + 1;  // (in 64 bits where it fits: the same)
      }
      while (j < n && e <= lim) e += q.err(w[j++], &nz);
      if (e > lim) continue;
      const U64 d = norm_dist(e, q.ss);
      if (d < d1) {
        d2 = d1, d1 = d, best = at, bnz = nz;
      } else if (d == d1) {  // (of equals, the coarser lattice, then the scale factor nearer p's)
        if (q.ss > qe[best].ss || (q.ss == qe[best].ss && abs(pr[at].i - p) < abs(pr[best].i - p))) best = at, bnz = nz;
      } else if (d < d2) {
        d2 = d;
      }
    }
    if (best < 0 || !bnz) return 0;
    const U64 eps = 2 * (U64)n;  // (2^-15 steps squared a value)
    const U64 ratio = d2 == ~0ull ? ~0ull : (d2 + eps) / (d1 + eps);
    *conf = imin(bit_len(ratio) - 1, 7);
    *dbest = d1;
    if (ibest) *ibest = pr[best].i;
    return 1 + pr[best].a;
  }
  // (abits_search()'s coarse lattices, ABITS 1 to AB_COARSE; abk, how often the range's pair and the
  // coarse one were the ABITS where they fit as near and differ, halved at 4096 (and the ties under
  // the range's, which go the same way); ab_g1, ab_gc, those two of the last search, else 0; ab_ex,
  // of how many searches the range's pair, after them, has been within 3 eps, halved at 4096)
  static constexpr int AB_COARSE = 3;
  U32 abk[2], ab_ex[2];
  U32 ab_lt[2];  // (since format 213: where the last ABITS' lattice fits as nearly as the search's, how often each was the ABITS, halved at 4096)
  // (since format 214, the channel before's at the subband this subframe: where its scale factor, its
  // ABITS isn't the guess, how often the guess was the value and how often it (lks, lka); how often an
  // ABITS was its, and not (lam: 0 not); an HF VQ vector (lkv, 0 not) and where flagged, the flag's
  // counts (lkv_f); each pair halved at 4096)
  U32 lks[2], lka[2], lam[2], lkv[2];
  U16 lkv_f[2];
  int ab_g1, ab_gc;
  U64 ab_tdist;  // (the transient's fit's distance, where abits_search() took one; the caller sets it to ~0)
  // The distances under which a split's is 4 times nearer than a whole's, dw ((dw + eps) / (d + eps)
  // >= 4 for d under it, as the searches take one: 0 where none is), eps 2 n
  static U64 split_bound(U64 dw, U64 eps) {
    const U64 q4 = (dw + eps) / 4;
    return q4 >= eps ? q4 - eps + 1 : 0;
  }
  // abits_search() without a cut: of the pairs (in their order, from the guesses out), the nearest
  // and the second nearest under 128 times its distance and 127 eps (where *conf is 7), as the heap
  // finds them: of pairs as near, the coarser lattice, then the scale factor nearer p, then the
  // nearer at the 2 largest values, then the first. Each pair's distance in doubles first (ab_dists()),
  // a bound under its exact one; then the exact ones, by the bounds from the least, while one could
  // still be under the second nearest's (or the bound past which *conf is 7).
  int abits_pass(const CoreRec& r, int ch, const S64* w, int n, int ga, int a0, int a1, int p, const int* io, int ni,
                 int* conf, U64* dbest, int* ibest) {
    constexpr int NP = 27 * 9, NK = 2;
    const int nk = imin(n, NK);
    const U64 eps = 2 * (U64)n;  // (2^-15 steps squared a value)
    AbPair pr[NP];
    int np = 0;
    for (int ka = 0; ka <= 2 * (a1 - a0); ka++) {
      const int a = ka & 1 ? ga + (ka + 1) / 2 : ga - ka / 2;
      if (a < a0 || a > a1) continue;
      S64 lo, hi;
      quant_range(r, ch, a, lo, hi);
      for (int z = 0; z < ni; z++) {
        const int i = io[z];
        const S64 ss = step_for(r, ch, a, i);
        if (ss <= 0 || np >= NP) continue;
        AbPair& x = pr[np++];
        x.ss = ss, x.lo = lo, x.hi = hi, x.a = (S8)a, x.i = (S8)i;
      }
    }
    ab_bounds(w, n, pr, np);
    U64 d1 = ~0ull, d2 = ~0ull, t = ~0ull;
    int ba = -1, bi = 0, bnz = 0, bk = -1;
    S64 bss = 0;
    S128 bpe = 0;  // (the best's distance at the 2 largest values, unnormed; bk its place among the pairs)
    U64 done[(NP + 63) / 64] = {0};
    int lo4[4], n4 = 0;  // (the 4 least bounds' pairs, the least first: of equal bounds, the first)
    for (int m = 0; m < np; m++) {
      if (n4 == 4 && !(pr[m].lb < pr[lo4[3]].lb)) continue;
      int z = n4 < 4 ? n4++ : 3;
      while (z > 0 && pr[m].lb < pr[lo4[z - 1]].lb) lo4[z] = lo4[z - 1], z--;
      lo4[z] = m;
    }
    QErr q;
    for (int step = 0;; step++) {
      int k = -1;
      double lb = 0;
      if (step < n4) k = lo4[step], lb = pr[k].lb;
      else if (n4 == 4)
        for (int m = 0; m < np; m++)
          if (!(done[m >> 6] >> (m & 63) & 1) && (k < 0 || pr[m].lb < lb)) k = m, lb = pr[m].lb;
      if (k < 0) break;
      const U64 B = d2 < t ? d2 : t;
      if (B != ~0ull && lb > (double)B * (1 + 1e-15) + 2) break;  // (the rest are all past B)
      done[k >> 6] |= 1ull << (k & 63);
      const AbPair& x = pr[k];
      q.set(x.ss, x.lo, x.hi);
      S128 e = 0, lim = ~(U128)0 >> 1, pe = 0;
      if (B != ~0ull) {  // (a distance past lim is B's at least: in doubles, made larger)
        const double l = (double)B * (double)x.ss * (double)x.ss / 268435456.0 * (1 + 1e-9);
        if (l < 1e36) lim = (l < 9e18 ? (S128)(S64)l : (S128)l) + 1;
      }
      int nz = 0, j = 0;
      for (; j < nk; j++) e += q.err(w[j], &nz);
      pe = e;
      while (j < n && e <= lim) e += q.err(w[j++], &nz);
      if (e > lim) continue;
      const U64 d = norm_dist(e, x.ss);
      if (d == ~0ull) continue;
      const S64 ss = x.ss;
      const int a = x.a, i = x.i;
      if (d < d1) {
        d2 = d1, d1 = d, ba = a, bi = i, bnz = nz, bss = ss, bpe = pe, bk = k;
        t = d1 > (~0ull - 127 * eps) / 128 ? ~0ull : 128 * d1 + 127 * eps;
      } else if (d == d1) {
        bool take = ss > bss || (ss == bss && abs(i - p) < abs(bi - p));
        if (!take && ss == bss && abs(i - p) == abs(bi - p)) {
          const U64 u = norm_dist(pe, ss), ub = norm_dist(bpe, bss);
          take = u < ub || (u == ub && k < bk);
        }
        if (take) ba = a, bi = i, bnz = nz, bss = ss, bpe = pe, bk = k;
      } else if (d < d2) {
        d2 = d;
      }
    }
    if (ba < 0 || !bnz) return 0;
    if (n >= 16 && d1 >= 3 * eps && !ffe_ok && ab_rule()) {  // (a transient's: abits_search()'s)
      const int ns = n / 8;
      const S64* v = ab_v;
      U64 bk = split_bound(d1, eps);  // (only a split 4 times nearer is taken: the parts' fits under that alone)
      int bta = -1;
      for (int a = a0; bk && a <= a1; a++) {
        S64 lo, hi;
        quant_range(r, ch, a, lo, hi);
        for (int k = 1; k < ns; k++) {
          const U64 dA = part_fit(r, ch, a, lo, hi, v, 8 * k, bk);
          if (dA >= bk) continue;
          const U64 dB = part_fit(r, ch, a, lo, hi, v + 8 * k, n - 8 * k, bk - dA);
          const U64 d = dA + dB < dA ? ~0ull : dA + dB;
          if (d < bk) bk = d, bta = a;
        }
      }
      if (bta >= 0 && bk != ~0ull && (d1 + eps) / (bk + eps) >= 4) {
        ab_tdist = bk;
        const U64 ratio = (d1 + eps) / (bk + eps);
        *conf = imin(bit_len(ratio) - 3, 7);
        *dbest = d1;
        return 1 + bta;
      }
    }
    const U64 ratio = d2 == ~0ull ? ~0ull : (d2 + eps) / (d1 + eps);
    *conf = imin(bit_len(ratio) - 1, 7);
    *dbest = d1;
    if (ibest) *ibest = bi;
    return 1 + ba;
  }
  const S64* ab_v;  // (abits_search()'s values, in their order: abits_pass()'s transients'; its own passes
                    // after the first get them the largest first, as their cuts are past soonest so)
  // Where the largest of the m values v lies past the top of ABITS a's lattice (its range lo..hi) at
  // scale factor i1, the first entry above i1 whose step puts it at the top or under (the table's
  // end where none does), else -1: a lone index's RMS among 16 lies 12 dB under its peak, its
  // encoder's scale factor 6 entries above the RMS rule's at 2.2 dB an entry (11 at 1.1), out of
  // the searches' windows (`dtswavsample16.wav`'s quiet subbands, and the DTS CD's)
  int peak_scale(const CoreRec& r, int ch, int a, S64 lo, S64 hi, const S64* v, int m, int i1) const {
    S64 pk = 0;
    for (int k = 0; k < m; k++) pk = imax64(pk, v[k] < 0 ? -v[k] : v[k]);
    const S128 top = hi > -lo ? hi : -lo, pv = (S128)pk * 64;
    if (top <= 0 || (S128)step_for(r, ch, a, i1) * top >= pv) return -1;
    int l = i1 + 1, h = sf_entries(r.shuff[ch]);
    while (l < h) {
      const int m2 = (l + h) >> 1;
      if ((S128)step_for(r, ch, a, m2) * top >= pv) h = m2;
      else l = m2 + 1;
    }
    return l;
  }
  // the nearest fit of the values v (m of them) to ABITS a's lattice (its range lo..hi) at a scale
  // factor from 3 below their RMS rule's to 5 above, and the two either side of the peak's past
  // that (peak_scale(): since format 146): its distance (norm_dist()'s)
  U64 part_fit(const CoreRec& r, int ch, int a, S64 lo, S64 hi, const S64* v, int m, U64 lim = ~0ull) const {
    const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
    const int nt = sf_entries(r.shuff[ch]);
    int near;
    const int p = scale_pred(v, m, tab, nt, &near);
    U64 bd = ~0ull;
    // (from p out, each one's distance only while it could be under the nearest's and lim: those
    // under lim as trying them all finds; ~0 where none is)
    const int i0 = imax(p - 3, 0), i1 = imin(p + 5, nt - 1);
    auto fit = [&](int i) {
      const S64 ss = step_for(r, ch, a, i);
      if (ss <= 0) return;
      QErr q;
      q.set(ss, lo, hi);
      const U64 dl = bd < lim ? bd : lim;
      S128 e = 0, el = ~(U128)0 >> 1;
      const double l = (double)dl * (double)ss * (double)ss / 268435456.0 * (1 + 1e-9);  // (a distance past el is
      if (l < 1e36) el = (l < 9e18 ? (S128)(S64)l : (S128)l) + 1;                        // past dl's)
      int nz = 0, k = 0;
      while (k < m && e <= el) e += q.err(v[k++], &nz);
      if (e > el) return;
      const U64 d = norm_dist(e, ss);
      if (d < bd) bd = d;
    };
    for (int ki = 0; ki <= 2 * 5; ki++) {
      const int i = ki & 1 ? p + (ki + 1) / 2 : p - ki / 2;
      if (i >= i0 && i <= i1) fit(i);
    }
    const int pi = peak_scale(r, ch, a, lo, hi, v, m, i1);
    for (int i = pi - 1; pi >= 0 && i <= pi; i++)
      if (i > i1 && i < nt) fit(i);
    return bd < lim ? bd : ~0ull;
  }
  // The TMODE the encoders' transient detectors seem to take (since format 217, a decoded WAV's
  // second guess, model.inc): the first subsubframe whose energy (its values' squares' sum) is over T
  // times the one's before, the subframe before's last subsubframe counted, so that where the rise
  // is into the subframe's first there is none; none in a subband that predicts (ADPCM) where those
  // have had a transient under a 16th of the time, nor in a subband that has had one under a 32nd of
  // the time; T 21/20, 11/10, 5/4, 3/2, 17/10, 2 or (since format 218) 1 + b/19 in subband b, the
  // one whose rule has been the TMODE most often at the subband's class of ABITS (er_class(); 1 +
  // b/19 at first; 3/2 before format 218). The counts are halved at 4096. And (since format 218) *mg
  // how near the ratios of the subsubframes' energies up to the TMODE came to that T: 0 within 21/20
  // of it, 1 11/10, 2 11/9, 3 3/2, 4 9/4, 5 further or no rule. Fire's and `dtswavsample14.wav`'s
  // encoder (and `padded.dts`'s) takes no transient above subband 19 nor in a subband that
  // predicts, its T is 1 + b/19, and the energy before the subframe that it compares with is that
  // of the last subframe in which the subband didn't predict (its detector skips those, keeping the
  // energy it had: after a subframe that predicted, the rule was Fire's TMODE 65% of the time by
  // the subframe before's energy, 99% by that one's, at ABITS 9 and up; `dtswavsample14.wav`'s 69%
  // and 99%). By the decode's values, the rule was Fire's TMODE in subbands 0-19 98% of the time at
  // ABITS 9-10, 99% at 11-12, 99.7% at 13-15, 98.7% at 16 and up, but 72% at ABITS 1 (coarse steps
  // round a quiet subsubframe's values to 0, and its decode rises more: the six fixed T right most
  // often fall as the ABITS rise, 2 at ABITS 1, 3/2 at 9-10, 21/20 at 16 and up; a floor of the
  // noise of the least step in each subsubframe's energy, 74% at ABITS 1 at best, left out).
  // Where the largest rise is into the subframe's first subsubframe, it took a transient
  // 0-3% of the time, against 53-88% where that lay within the subframe (at ABITS 5 and up)
  U32 er_hit[ER_NC][ER_NT], er_n[ER_NC], er_pm[2], er_sb[NSUB][2];
  static int er_class(int a) { return a <= 1 ? 0 : a <= 4 ? 1 : a <= 8 ? 2 : a <= 10 ? 3 : a <= 12 ? 4 : a <= 15 ? 5 : 6; }
  bool er_cut(int b) const { return er_sb[b][0] >= 64 && er_sb[b][1] * 32 < er_sb[b][0]; }
  // the chance that a standard normal lies under z, by erf as Abramowitz and Stegun's 7.1.27 has it
  // (to 5e-4; in arithmetic alone)
  static double nr_phi(double z) {
    const double x = (z < 0 ? -z : z) * 0.70710678118654752;
    const double t = 1.0 + x * (0.278393 + x * (0.230389 + x * (0.000972 + x * 0.078108)));
    const double t2 = t * t, e = 1.0 - 1.0 / (t2 * t2);
    return z < 0 ? 0.5 * (1.0 - e) : 0.5 * (1.0 + e);
  }
  // The transient rule (er_guess()'s T, 19 + b over 19) on the values the encoder may have had
  // (since format 237): each the decode's and its quantization's error, uniform over the step s of
  // the subband's ABITS at the RMS rule's scale factor, so that each subsubframe's energy, and that
  // of the subband's last 8 values where it last didn't predict (elast), is near a normal: the
  // decoded values' squares' sum and 8 s^2/12, its variance s^2/3 that sum and 8 s^4/180; and the
  // chance that the first rise past T is at each subsubframe (a rise at the first, or none, TMODE
  // 0), each rise's chance as if the energies were apart. *sp 1 + the bucket of the chance of a
  // transient (1-10: under 0.001, 0.01, 0.05, 0.15, 0.35, 0.65, 0.85, 0.95, 0.99, more), *sk where
  // the likeliest TMODE lies (1 at k0, the rule's, 2 none, 3 another); 0 each without a TMODE
  void noise_rule(const CoreRec& r, const CoreSub& s, int ch, int b, int k0, int* sp, int* sk) {
    const int ns = s.nssc, a = s.abits[ch][b];
    if (ns < 2 || !a) return void(*sp = *sk = 0);
    S64 xr[NSMP];
    const int n = scale_values(s, ch, b, 0, ns, xr);
    const U32* tab = r.shuff[ch] == 6 ? SF7 : SF6;
    int near;
    const int p = scale_pred(xr, n, tab, sf_entries(r.shuff[ch]), &near);
    const double sd = (double)step_for(r, ch, a, p) / 64.0, s2 = sd * sd, s4 = s2 * s2;
    const double T = (19.0 + b) / 19.0;
    double mp = (double)elast[ch][b], vp = s2 / 3.0 * mp + 8.0 * s4 / 180.0;
    mp += 8.0 * s2 / 12.0;
    double q[NSSF] = {0, 0, 0, 0}, surv = 1.0;
    for (int k = 0; k < ns; k++) {
      double e = 0;
      for (int j = 8 * k; j < 8 * k + 8; j++) e += (double)X[ch][b][j] * (double)X[ch][b][j];
      const double mu = e + 8.0 * s2 / 12.0, va = s2 / 3.0 * e + 8.0 * s4 / 180.0;
      const double P = nr_phi((mu - T * mp) / (sqrt(va + T * T * vp) + 1e-9));
      if (k == 0) q[0] = P, surv = 1.0 - P;
      else q[k] = surv * P, surv *= 1.0 - P;
      mp = mu, vp = va;
    }
    q[0] += surv;
    const double p1 = 1.0 - q[0];
    static const double E[9] = {0.001, 0.01, 0.05, 0.15, 0.35, 0.65, 0.85, 0.95, 0.99};
    int bk = 0;
    while (bk < 9 && p1 >= E[bk]) bk++;
    int km = 0;
    for (int k = 1; k < ns; k++)
      if (q[k] > q[km]) km = k;
    *sp = 1 + bk;
    *sk = 1 + (km == k0 ? 0 : km == 0 ? 1 : 2);
  }
  int er_guess(const CoreSub& s, int ch, int b, int* mg = nullptr) const {
    if (mg) *mg = 5;
    if ((s.pmode[ch][b] && er_pm[1] * 16 < er_pm[0]) || er_cut(b)) return 0;
    const int c = er_class(s.abits[ch][b]);
    int bt = ER_NT - 1;
    for (int t = 0; t < ER_NT; t++)
      if (er_hit[c][t] > er_hit[c][bt]) bt = t;
    if (mg) *mg = emarg[ch][b][bt];
    return erule[ch][b][bt];
  }
  void er_update(const CoreSub& s, int ch, int b, int v) {  // (the TMODE v coded)
    if (s.pmode[ch][b]) {
      er_pm[v > 0]++;
      if (er_pm[0] + er_pm[1] >= 4096) er_pm[0] >>= 1, er_pm[1] >>= 1;
      return;
    }
    const bool cut = er_cut(b);
    er_sb[b][v > 0]++;
    if (er_sb[b][0] + er_sb[b][1] >= 4096) er_sb[b][0] >>= 1, er_sb[b][1] >>= 1;
    if (cut) return;
    const int c = er_class(s.abits[ch][b]);
    for (int t = 0; t < ER_NT; t++) er_hit[c][t] += erule[ch][b][t] == v;
    if (++er_n[c] >= 4096) {
      er_n[c] >>= 1;
      for (int t = 0; t < ER_NT; t++) er_hit[c][t] >>= 1;
    }
  }
  // (since format 247) whether r16_get() is made: a 24-bit WAV at the core's rate, without X96
  bool r16_on() const { return wav && wav->bps == 3 && bind.up == 1 && !x96a; }
  // The transient rule's TMODE (erule's at its last threshold, T(b) = 1 + b/19) on r16_get()'s
  // values: the first subsubframe whose energy (+ 1) exceeds T(b) times the one's before (r16_el's
  // before the first), 0 where none or the first
  int r16_rule(const CoreSub& s, int ch, int b) {
    S128 ee[NSSF] = {0, 0, 0, 0};
    for (int j = 0; j < nsmp; j++) {
      const S64 v = r16_get(ch, j)[b];
      ee[j >> 3] += (S128)v * v;
    }
    r16_tsf[ch] = r16_sf;
    for (int k = 0; k < s.nssc; k++)
      if ((ee[k] + 1) * 19 > ((k ? ee[k - 1] : r16_el[ch][b]) + 1) * (19 + b)) return k;
    return 0;
  }
  // (since format 248) the transient rule's TMODE (r16_rule()'s, T(b) = 1 + b/19) the other way, on
  // r16_get()'s values where r16 (r16_rule()'s energies), else on the decode's (elast the energy
  // before): the TMODE were the nearest of the comparisons that made the rule's the other way (by
  // the ratio of a subsubframe's energy (+ 1) to T times the one's before, or its inverse): where
  // that is the rise the rule took, the next rise past T (0 none), else a rise there; *pr the rule's
  int rule_alt(const CoreSub& s, int ch, int b, bool r16, int* pr) {
    S128 e[NSSF] = {0, 0, 0, 0}, e0;
    if (r16) {
      for (int j = 0; j < nsmp; j++) {
        const S64 v = r16_get(ch, j)[b];
        e[j >> 3] += (S128)v * v;
      }
      e0 = r16_el[ch][b];
    } else {
      for (int j = 0; j < nsmp; j++) e[j >> 3] += (S128)X[ch][b][j] * X[ch][b][j];
      e0 = elast[ch][b];
    }
    const int ns = s.nssc;
    bool up[NSSF];
    double rr[NSSF];
    int first = -1;
    for (int k = 0; k < ns; k++) {
      const S128 pv = k ? e[k - 1] : e0;
      up[k] = (e[k] + 1) * 19 > (pv + 1) * (19 + b);
      if (up[k] && first < 0) first = k;
      const double q = (double)(e[k] + 1) * 19.0 / ((double)(pv + 1) * (19.0 + b));
      rr[k] = q >= 1.0 ? q : 1.0 / q;
    }
    *pr = first > 0 ? first : 0;
    int ks = 0;
    for (int k = 1; k <= (first >= 0 ? first : ns - 1); k++)
      if (rr[k] < rr[ks]) ks = k;
    if (first < 0 || ks != first) return ks;
    for (int k = first + 1; k < ns; k++)
      if (up[k]) return k;
    return 0;
  }
  static int r16_grp(int b) { return b < 8 ? b >> 1 : b < 16 ? 4 + ((b - 8) >> 2) : b < 24 ? 6 : 7; }
  // (where they differed: whether the search's was the core's, and the rule's)
  void r16_wcount(int b, bool sr, bool rr) {
    U32* const c = r16_wc[r16_grp(b)];
    c[0] += sr, c[1] += rr;
    if (c[0] + c[1] >= 1024) c[0] >>= 1, c[1] >>= 1;
  }
  // The TMODE a decoded WAV says (the transient search), its ABITS known: the subsubframe from which
  // two scale factors' fit best, where 4 times better than one at least, *conf the log2 of that ratio
  // less 2, to 7; else where the subband's values fit one scale factor's lattice to a 64th of a step
  // squared a value, none (0, *conf 7), and -1 where not. (Each part's scale factor the nearest of
  // those from 3 below its RMS rule's to 5 above, and the peak's (part_fit()); the whole's fit the
  // bit allocation search's, where that found this ABITS, or its own where nearer.) Until format 146
  // a fit to that 64th was none, 4 times better or not: but where a transient's first part is
  // quiet, its scale factor far under the second's, its values lie near 0 on the second's lattice,
  // and the DTS CD's TMODEs were 18905 such of 53430 transients (its core 16.8 KB to 11.6; the
  // peak's scale factors, which a lone index's subband fits only at, 3.6% smaller again). Since
  // then none only where within 3 eps, as no split's can be 4 times nearer, or where FFmpeg's
  // encoder is made again, which takes no transients.
  int tmode_search(const CoreRec& r, const CoreSub& s, int ch, int b, int* conf) {
    const int a = s.abits[ch][b], ns = s.nssc;
    if (!a || ns < 2) return -1;
    S64 x[NSMP];
    const int n = scale_values(s, ch, b, 0, ns, x);
    S64 lo, hi;
    quant_range(r, ch, a, lo, hi);
    const U64 eps = 2 * (U64)n;
    U64 d0 = abfit_a[ch][b] == a ? abfit_d[ch][b] : part_fit(r, ch, a, lo, hi, x, n);
    if (d0 < 3 * eps || (ffe_ok && d0 < ((U64)n << 10))) return *conf = 7, 0;
    if (abfit_a[ch][b] == a) {  // (the whole's own fit too, the peak's scale factors among its)
      const U64 dw = part_fit(r, ch, a, lo, hi, x, n);
      if (dw < d0) d0 = dw;
      if (d0 < 3 * eps) return *conf = 7, 0;
    }
    const bool one = d0 < ((U64)n << 10);
    U64 bk = d0 == ~0ull ? ~0ull : split_bound(d0, eps);  // (only a split 4 times nearer is taken)
    int best = -1;
    for (int k = 1; bk && k < ns; k++) {  // (each part's fit only while under the best's, as all would find)
      const U64 d1 = part_fit(r, ch, a, lo, hi, x, 8 * k, bk);
      if (d1 >= bk) continue;
      const U64 d2 = part_fit(r, ch, a, lo, hi, x + 8 * k, 8 * (ns - k), bk - d1), d = d1 + d2 < d1 ? ~0ull : d1 + d2;
      if (d < bk) bk = d, best = k;
    }
    if (best < 0 || bk == ~0ull || (d0 == ~0ull ? false : (d0 + eps) / (bk + eps) < 4)) return one ? (*conf = 7, 0) : -1;
    const U64 ratio = d0 == ~0ull ? ~0ull : (d0 + eps) / (bk + eps);
    *conf = imin(bit_len(ratio) - 3, 7);
    return best;
  }
  // a squared distance e (2^-2AQ_F) in the step ss's (2^-22) squared, times 2^16 (to 2^64 - 1)
  static U64 norm_dist(S128 e, S64 ss) {
    const U128 num = (U128)e << 28, den = (U128)((S128)ss * ss);
    if (!(num >> 64) && !(den >> 64)) return (U64)num / (U64)den;  // (the same, in 64 bits)
    if (!(num >> 120) && den) {  // (the same, from an estimate in doubles within 1 of it where under 10^15: then
                                 // q den is under num + den, under 2^127)
      auto dbl = [](U128 x) { return (double)(U64)(x >> 64) * 18446744073709551616.0 + (double)(U64)x; };
      const double qd = dbl(num) / dbl(den);
      if (qd < 1e15) {
        U64 q = (U64)qd;
        const U128 p = (U128)q * den;
        if (p > num) q--;
        else if (num - p >= den) q++;
        return q;
      }
    }
    const U128 q = num / den;
    return q >> 64 ? ~0ull : (U64)q;
  }

  // A lossless WAV's subband: how near the RMS of its n values v lies to the boundary
  // between tab's entry p (nt entries) and the one beside it on the RMS's side, as the encoder's
  // arithmetic errs, for the RMS rule's nearness (code_scale()): the nearer of the distance times
  // the root of n against the channel's level in the subframe times the subband's error's scale
  // (hcal's, less their mean), from 2^-25 (2^-24 before format 74: `s.2.dts`'s core 0.24% smaller),
  // and against the RMS itself, from 2^-16, in doublings
  // (0-15; -1 where there is no boundary). Where p ends a run of entries with its value, the value
  // is a boundary too, the one between the run's two ends (anal.inc's sf_run()): the nearer counts
  // (`s.2.dts`'s core 0.6% smaller; pn's nearness, the relative one, stays the midpoint's: which side
  // it lies on says which way a miss goes, to the run's other end or past the midpoint)
  // (add: a power the RMS's square has in it too, the top subband's leak's noise: the nearness then
  // against the root of the level's unit squared and 2^48 times it, the noise's as the level's is,
  // `s.2.dts`'s core 0.13% smaller)
  // (lv: the level instead of the channel's, where 0 or more)
  int scale_near_lev(int ch, int b, const S64* v, int n, const U32* tab, int nt, int p, S128 add = 0, S64 lv = -1) const {
    S128 ms = 0;
    for (int i = 0; i < n; i++) ms += (S128)v[i] * v[i];
    const S64 rr = isqrt128((U128)(ms / n + add)), lev = lv >= 0 ? lv : tlvl[ch], e = (S64)tab[p] << AQ_F;
    S64 bd = -1;
    if (rr > e && p + 1 < nt) bd = ((S64)tab[p] + tab[p + 1]) << (AQ_F - 1);
    else if (rr <= e && p > 0) bd = ((S64)tab[p - 1] + tab[p]) << (AQ_F - 1);
    if (bd < 0 || lev <= 0) return -1;
    const int sm = hc_mean();
    S64 dd = rr > bd ? rr - bd : bd - rr;
    if (sf_run(tab, nt, p)) {
      const S64 de = rr > e ? rr - e : e - rr;
      if (de < dd) dd = de;
    }
    const S128 ul = hc_unit((S128)lev, hcal[b].s - sm);
    const S128 u = add > 0 ? (S128)isqrt128((U128)(ul * ul + shl128(add, 48))) : ul;
    const int a = near_bucket((S128)dd * isqrt128((U128)n << 8) >> 4, u, 25);
    return imin(a, near_bucket((S128)dd, (S128)rr, 16));
  }

  // (sf_post(): the n values v (2^-AQ_F) with noise of power s2 at each: the entries of tab (nt)
  // within SP_W of c0, the probability of each one's cell of the RMS (the run of equal entries'
  // first takes up to its value, its last from it on, those between none: scale_pred_ms()'s), into
  // ci and pv, the likelier first (the lower where equal): their number, 0 where there's no noise;
  // in doubles, IEEE's arithmetic, in the samples' order)
  static int sf_post(const S64* v, const double* s2, int n, const U32* tab, int nt, int c0, int* ci, double* pv) {
    double sx = 0, sn = 0, sxn = 0, snn = 0;
    for (int i = 0; i < n; i++) {
      const double a = (double)v[i] * (double)v[i];
      sx += a, sn += s2[i], sxn += a * s2[i], snn += s2[i] * s2[i];
    }
    const double vr = (4 * sxn + 2 * snn) / ((double)n * n);
    if (!(vr > 0)) return 0;
    const double m = (sx + sn) / n, sd = sqrt(vr), U = 65536.0;
    int k = 0;
    for (int i = imax(c0 - SP_W, 0); i <= imin(c0 + SP_W, nt - 1); i++) {
      const bool rl = i > 0 && tab[i - 1] == tab[i], rh = i + 1 < nt && tab[i + 1] == tab[i];
      if (rl && rh) continue;
      const double lo = rl ? (double)tab[i] * U : i ? ((double)tab[i - 1] + tab[i]) * (U / 2) : 0.0;
      const bool top = i + 1 >= nt;
      const double hi = rh ? (double)tab[i] * U : top ? 0.0 : ((double)tab[i] + tab[i + 1]) * (U / 2);
      const double za = (lo * lo - m) / sd, zb = top ? 1e30 : (hi * hi - m) / sd;
      const double qb = top ? 0.0 : zb >= 0 ? det_q(zb) : 0.0;
      double pp = za >= 0 ? det_q(za) - qb : zb <= 0 ? det_q(-zb) - det_q(-za) : 1.0 - det_q(-za) - qb;
      if (!(pp > 0)) pp = 0;
      int at = k++;
      while (at > 0 && pv[at - 1] < pp) ci[at] = ci[at - 1], pv[at] = pv[at - 1], at--;
      ci[at] = i, pv[at] = pp;
    }
    return k;
  }
  // (sf_mc(): sf_post()'s by sampling, n at most 16: the values with the noise drawn as hf_mc()'s
  // (SF_P passes of MC_N samples in its pairings, MC_A of a sample to each cell), each sample's mean
  // square counted in its cell (since format 96 16 passes, 0.07% smaller than 1; 4, 0.05%).
  // The top subband's since format 94: where it is weak against the noise, its mean square's
  // distribution is skewed, where sf_post()'s normal one isn't: `s.2.dts`'s core 0.13% smaller,
  // the short streams 6 bytes; subbands 28-30's and the rest's, by any power of their noise from
  // 1/2 to 8 of theirs, 0.1-1.4% bigger, with 4096 samples the same)
  static constexpr int SF_P = 16;  // (sf_mc()'s passes of MC_N samples)
  int sf_mc(const S64* v, const double* s2, int n, const U32* tab, int nt, int c0, int* ci, double* pv) {
    if (!mc_made) mc_make();
    double clo[2 * SP_W + 1], chi[2 * SP_W + 1], sd[16];
    int cix[2 * SP_W + 1], k = 0;
    const double U = 65536.0;
    for (int i = imax(c0 - SP_W, 0); i <= imin(c0 + SP_W, nt - 1); i++) {
      const bool rl = i > 0 && tab[i - 1] == tab[i], rh = i + 1 < nt && tab[i + 1] == tab[i];
      if (rl && rh) continue;
      const double lo = rl ? (double)tab[i] * U : i ? ((double)tab[i - 1] + tab[i]) * (U / 2) : 0.0;
      const bool top = i + 1 >= nt;
      const double hi = rh ? (double)tab[i] * U : top ? 0.0 : ((double)tab[i] + tab[i + 1]) * (U / 2);
      clo[k] = lo * lo, chi[k] = top ? 1e300 : hi * hi, cix[k++] = i;
    }
    bool any = false;
    for (int i = 0; i < n; i++) sd[i] = sqrt(s2[i]), any = any || sd[i] > 0;
    if (!any || !k) return 0;
    int cnt[2 * SP_W + 1] = {0};
    double vd[16];
    for (int i = 0; i < n; i++) vd[i] = (double)v[i];
    for (int pass = 0; pass < SF_P; pass++)
      for (int t = 0; t < MC_N; t += 4) {  // (four samples at a time, each one's sums in order, as the plain C++'s)
        alignas(32) double ms[4];
#ifdef DTSD_AVX2
        __m256d a = _mm256_setzero_pd();
        for (int i = 0; i < n; i++) {
          const __m256d z = _mm256_loadu_pd(mczt[i] + ((t + pass * (53 * i + 1)) & (MC_N - 1)));
          const __m256d y = _mm256_add_pd(_mm256_set1_pd(vd[i]), _mm256_mul_pd(_mm256_set1_pd(sd[i]), z));
          a = _mm256_add_pd(a, _mm256_mul_pd(y, y));
        }
        _mm256_store_pd(ms, _mm256_div_pd(a, _mm256_set1_pd((double)n)));
#else
        for (int u = 0; u < 4; u++) {
          double a = 0;
          for (int i = 0; i < n; i++) {
            const double y = vd[i] + sd[i] * mczt[i][((t + pass * (53 * i + 1)) & (MC_N - 1)) + u];
            a += y * y;
          }
          ms[u] = a / n;
        }
#endif
        for (int u = 0; u < 4; u++)
          for (int c = 0; c < k; c++)
            if (ms[u] >= clo[c] && ms[u] < chi[c]) {
              cnt[c]++;
              break;
            }
      }
    int m = 0;
    for (int c = 0; c < k; c++) {
      const double pp = (cnt[c] + MC_A) / (MC_N * SF_P + k * MC_A);
      int at = m++;
      while (at > 0 && pv[at - 1] < pp) ci[at] = ci[at - 1], pv[at] = pv[at - 1], at--;
      ci[at] = cix[c], pv[at] = pp;
    }
    return m;
  }
  // (the scale factor v by sf_post()'s k entries ci, pv, of class g (the top subband, 28-30, the
  // rest); past the first SP_R, f_scl's difference from the likeliest)
  template <class F>
  int sf_post_code(F& f, int g, const int* ci, const double* pv, int k, S64 v, tcx& X_, int max) {
    double rem = 1.0;
    for (int r = 0; r < k && r < SP_R; r++) {
      double pc = rem > 1e-12 ? pv[r] / rem : 0.0;
      pc = pc < 1e-4 ? 1e-4 : pc > 1 - 1e-4 ? 1 - 1e-4 : pc;
      int bk = 0;
      while (bk < SP_NB - 1 && pc >= sp_t[bk]) bk++;
      double(*const xr)[4] = sp_x[g][r < 2 ? r : 2];
      // (between the bucket's calibration and the nearer neighbour's, by the odds' place from the
      // bucket's middle toward its edge, half of the neighbour's there; the outer buckets alone)
      const double od = pc / (1.0 - pc);
      double kk = sp_k(xr[bk]);
      if (bk > 0 && bk < SP_NB - 1) {
        const double olo = sp_t[bk - 1] / (1.0 - sp_t[bk - 1]), ohi = sp_t[bk] / (1.0 - sp_t[bk]);
        const double om = sqrt(olo * ohi), ed = od < om ? olo : ohi;
        double wn = 0.5 * (od - om) / (ed - om);
        wn = wn < 0.0 ? 0.0 : wn > 0.5 ? 0.5 : wn;
        kk = kk * (1.0 - wn) + sp_k(xr[od < om ? bk - 1 : bk + 1]) * wn;
      }
      const double ph = 1.0 / (1.0 + (1.0 - pc) / pc * kk);
      U32 q = (U32)((1.0 - ph) * CO_ONE);
      const U32 qe = CO_ONE >> 14;  // (no surer than 2^-14: 2^-11 until format 103's 18-bit coder)
      q = q < qe ? qe : q > CO_ONE - qe ? CO_ONE - qe : q;
      const int hit = c->code_bit(q, ENC && v == ci[r]);
      double* const xx = xr[bk];
      xx[hit ? 0 : 1] += 1.0, xx[2] += pc, xx[3] += 1.0 - pc;
      if (xx[0] + xx[1] > SP_LIM) xx[0] *= 0.5, xx[1] *= 0.5, xx[2] *= 0.5, xx[3] *= 0.5;
      if (hit) return ci[r];
      rem -= pv[r];
    }
    auto ruled = [&](S64 x) {  // (the entries tried)
      for (int r = 0; r < k && r < SP_R; r++)
        if (x == ci[r]) return true;
      return false;
    };
    return (int)checked(ci[0] + B::code_diff(f, X_, ENC ? v - ci[0] : 0, ci[0], 0, max - 1, ruled), 0, max - 1);
  }
  // A scale factor v in 0..max-1 by the family f (scl's; a decoded WAV's scd's, since format 118:
  // scale()), its variables D: by sf_post()'s k entries where spu (sf_post_code()), else against
  // p (>= 0: whether it is p, else its difference from it) or the last one A (1 + it, 0 none); since
  // format 212, where p2 (>= 0, not p) is a second guess, whether it is p, whether p2, else its
  // difference from p (CN_SAME's node, which goes unused where p is)
  template <class F, class V>
  S64 scale_val(F& f, V& D, S64 v, int p, S32 A, int max, int spu = 0, int sg = 0, const int* spc = nullptr,
                const double* spp = nullptr, int spk = 0, int p2 = -1) {
    tcx X;
    f.make(D, X);
    f.select(X);
    auto none = [](S64) { return false; };
    if (spu) return sf_post_code(f, sg, spc, spp, spk, v, X, max);
    if (p >= 0 && p2 >= 0 && p2 != p) {
      if (f.bit(CN_HIT, ENC && v == p)) return p;
      if (f.bit(CN_SAME, ENC && v == p2)) return p2;
      auto ex = [p2](S64 x) { return x == p2; };
      return checked(p + B::code_diff(f, X, ENC ? v - p : 0, p, 0, max - 1, ex), 0, max - 1);
    }
    if (p >= 0) return f.bit(CN_HIT, ENC && v == p) ? p : checked(p + B::code_diff(f, X, ENC ? v - p : 0, p, 0, max - 1, none), 0, max - 1);
    if (A && f.bit(CN_SAME, ENC && v == A - 1)) return A - 1;
    const S64 base = A ? A - 1 : 0;
    return checked(base + B::code_diff(f, X, ENC ? v - base : 0, base, 0, max - 1, none), 0, max - 1);
  }
  // (since format 176) scale_val() for an unbound channel's first scale factor, with every
  // decision's outside prediction by a logistic distribution about mu, of scale 1 / is, over the
  // values 0..max-1 (sfl_q()): the first (whether it is p, else the last one A - 1), its difference's
  // magnitude's (code()'s nodes 0-2 and the length 1-7 of the magnitude less 2) and its sign's, each
  // by the distribution's shares of the values left
  template <class F, class V>
  S64 scale_val_n(F& f, V& D, S64 v, int p, S32 A, int max, double mu, double is) {
    tcx X;
    f.make(D, X);
    f.select(X);
    // (the mass of the values to k, all of it from max - 1)
    auto C = [&](int k) {
      if (k < 0) return 0.0;
      if (k >= max - 1) return 1.0;
      const double z = ((double)k + 0.5 - mu) * is;
      return z >= 0.0 ? 1.0 - nw_tail(z) : nw_tail(-z);
    };
    const int c1 = p >= 0 ? p : A - 1, nd = p >= 0 ? CN_HIT : CN_SAME;
    // (C at c1 less 1, 2, 3, 4, 6, 10, .. 130, the lengths' lower edges, and at c1 plus 0, 1, 2, 3, 5,
    // 9, .. 129, their upper edges)
    static const int OL[10] = {1, 2, 3, 4, 6, 10, 18, 34, 66, 130}, OU[10] = {0, 1, 2, 3, 5, 9, 17, 33, 65, 129};
    double cl[10], cu[10];
    for (int k = 0; k < 10; k++) cl[k] = C(c1 - OL[k]), cu[k] = C(c1 + OU[k]);
    int pa[CN_N];
    for (int k = 0; k < CN_N; k++) pa[k] = -1;
    const double pc = cu[0] - cl[0];
    pa[nd] = B::q_op(pc, 1.0);
    f.prpa = pa;
    S64 out = c1;
    if (!f.bit(nd, ENC && v == c1)) {
      double r = 1.0 - pc;
      const double w[TC_SMALL] = {0.0, (cl[0] - cl[1]) + (cu[1] - cu[0]), (cl[1] - cl[2]) + (cu[2] - cu[1])};
      for (int j = 0; j < TC_SMALL; j++) pa[j] = B::q_op(w[j], r), r -= w[j];
      for (int j = 0; j < 7; j++) {  // (the length: magnitudes 2^j + 2 .. 2^(j+1) + 1)
        const double g = (cl[2 + j] - cl[3 + j]) + (cu[3 + j] - cu[2 + j]);
        pa[tc_node_len(j)] = B::q_op(g, r), r -= g;
      }
      const S64 d = ENC ? v - c1 : 0, m = f.code(X, d < 0 ? -d : d);
      if (m) {
        const S64 vn = c1 - m, vp = c1 + m;
        const bool cn = vn >= 0, cp = vp < max;
        if (cn != cp) out = cp ? vp : vn;
        else {
          const double qn = C((int)vn) - C((int)vn - 1), qp = C((int)vp) - C((int)vp - 1);
          pa[CN_SIGN] = B::q_op(qn, qn + qp);
          out = f.bit(CN_SIGN, ENC && d < 0) ? vn : vp;
        }
      }
    }
    f.prpa = nullptr;
    return checked(out, 0, max - 1);
  }
  // (since format 176) an unbound channel's first scale factor's things, sfl's, in scale factors:
  // how the channel before moved at the subband, the one before that, the channel before at the
  // subbands either side, the subband below and the one below that, this subframe; the running
  // mean's distance from the last one A - 1; the subband below's value this subframe and the one
  // above's last, against A - 1; whether the subband below has moved and the channel before; 1; the
  // channel before's value at the subband this subframe and the one before that's, against A - 1;
  // how the last one moved; how the subbands below moved this subframe, on average, and the channel
  // before's; since format 183 where the subband's last part fell in its cell by its RMS, its louder
  // 8-block and its peak (nw_u, 0s where it was another than A - 1's), where the channel before's
  // did by its RMS, and the running mean of the subband's level so found against A - 1 (nw_sp);
  // since format 221 the gain of the subband's predictor (sfl_pgain()) this subframe and the last,
  // 0 where it has none, and whether it has each; since format 225 its trend (below); since format
  // 239 how the first scale factors so far this subframe came out against their fits' values, v -
  // mu: the mean of the channel's in its subbands below, the one just below's, the channel before's
  // mean, its at the subband and the channel before that's there (sfw_ma, sfw_na, sfw_eb), and the
  // subband's own the last time it had one and their running mean (sfw_bm, sfw_bn), 0 where there
  // is none; 0s to SFL_N. Whether its PMODE has switched from the last subframe's (or it has one
  // where it had no PMODE then)
  // (since format 224 the channels before of an extension pass's channel the core's: nw_xc())
  bool sfl_x(const CoreRec& r, const CoreSub& s, int ch, int b, int A, double* x) {
    const int c1 = (ch - 1 >= r.ch0() || nw_xc(r, ch - 1)) && r.shuff[ch - 1] == r.shuff[ch] ? ch - 1 : -1;
    const int c2 = (ch - 2 >= r.ch0() || nw_xc(r, ch - 2)) && r.shuff[ch - 2] == r.shuff[ch] ? ch - 2 : -1;
    auto e0 = [&](int c, int k) { return c >= r.ch0() ? nw_e0[c][k] : nw_xe0(r, s, c, k); };
    auto hs = [&](int c, int k) { return c >= r.ch0() ? hist.scale[c][k] : nw_xscale(r, c, k); };
    auto ok = [&](int c, int k) { return c >= 0 && k >= 0 && k < NSUB && e0(c, k) && hs(c, k); };
    auto mv = [&](int c, int k) { return ok(c, k) ? (double)(e0(c, k) - hs(c, k)) : 0.0; };
    x[0] = mv(c1, b), x[1] = mv(c2, b), x[2] = mv(c1, b - 1), x[3] = mv(c1, b + 1);
    x[4] = mv(ch, b - 1), x[5] = mv(ch, b - 2);
    x[6] = nw_sn[ch][b] ? nw_sm[ch][b] - (double)(A - 1) : 0.0;
    x[7] = b && nw_e0[ch][b - 1] ? (double)(nw_e0[ch][b - 1] - A) : 0.0;
    x[8] = b + 1 < NSUB && hist.scale[ch][b + 1] ? (double)(hist.scale[ch][b + 1] - A) : 0.0;
    x[9] = ok(ch, b - 1), x[10] = ok(c1, b), x[11] = 1.0;
    x[12] = c1 >= 0 && e0(c1, b) ? (double)(e0(c1, b) - A) : 0.0;
    x[13] = c2 >= 0 && e0(c2, b) ? (double)(e0(c2, b) - A) : 0.0;
    x[14] = sfl_p[ch][b] ? (double)(A - sfl_p[ch][b]) : 0.0;
    if (!sfl_cv[ch]) {  // (the channel before's whole is coded before this one's first)
      double s1 = 0.0, n1 = 0.0;
      for (int k = 0; k < NSUB; k++)
        if (ok(c1, k)) s1 += mv(c1, k), n1 += 1.0;
      sfl_c1[ch] = n1 > 0.0 ? s1 / n1 : 0.0, sfl_cv[ch] = 1;
      sfl_s0[ch] = sfl_n0[ch] = 0.0, sfl_k0[ch] = 0;
    }
    for (int k = sfl_k0[ch]; k < b; k++)  // (the subbands below b are coded, in order)
      if (ok(ch, k)) sfl_s0[ch] += mv(ch, k), sfl_n0[ch] += 1.0;
    if (sfl_k0[ch] < b) sfl_k0[ch] = b;
    x[15] = sfl_n0[ch] > 0.0 ? sfl_s0[ch] / sfl_n0[ch] : 0.0, x[16] = sfl_c1[ch];
    const bool uo = nw_us[ch][b] == A;
    for (int k = 0; k < 3; k++) x[17 + k] = uo ? nw_u[ch][b][k] : 0.0;
    x[20] = c1 >= r.ch0() && hist.scale[c1][b] && nw_us[c1][b] == hist.scale[c1][b] ? nw_u[c1][b][0] : 0.0;
    // (since format 225 an extension pass's channel whose two channels before are the core's: the
    // scale factor their values' sum's RMS over 2 would take this subframe (scale_pred_ms()), against
    // A - 1, as a decoder mixes 6.1's back centre into both surrounds)
    if (c1 >= 0 && c2 >= 0 && nw_xc(r, c1) && nw_xc(r, c2) && nw_fok[c1] && nw_fok[c2] && A) {
      S128 es = 0;
      for (int t = 0; t < nsmp; t++) {
        const S64 u = (S64)nw_cv(c1, b, t) + (S64)nw_cv(c2, b, t);
        es += (S128)u * u;
      }
      if (es > 0) {
        int nr;
        const int p = scale_pred_ms((es << (2 * AQ_F)) / 4 / nsmp, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &nr);
        x[20] = (double)(p - (A - 1));
      }
    }
    x[21] = nw_spn[ch][b] ? nw_sp[ch][b] - (double)(A - 1) : 0.0;
    const bool pn = b < r.nvqsub[ch] && s.pmode[ch][b];
    const bool pl = b < r.nvqsub[ch] && hist.pmode[ch][b] == 2 && hist.pvq[ch][b];
    x[22] = pn ? sfl_pgain(ch, b, s.pvq[ch][b]) : 0.0, x[23] = pl ? sfl_pgain(ch, b, hist.pvq[ch][b] - 1) : 0.0;
    x[24] = pn, x[25] = pl;
    {  // (since format 225 the subband's trend: its last 8 values' energy over the 8 before's, in halved log2, within -4..4)
      double e1 = 0.0, e0 = 0.0;
      for (int k = 0; k < 8; k++) {
        const double u = (double)nw_y[ch][b][(nw_yp[ch][b] + NW_NY - 1 - k) & (NW_NY - 1)];
        const double v = (double)nw_y[ch][b][(nw_yp[ch][b] + NW_NY - 9 - k) & (NW_NY - 1)];
        e1 += u * u, e0 += v * v;
      }
      const double g = e1 > 0.0 && e0 > 0.0 ? 0.5 * nw_log2(e1 / e0) : 0.0;
      x[26] = g < -4.0 ? -4.0 : g > 4.0 ? 4.0 : g;
    }
    {  // (since format 239 the surprises so far this subframe: without their WAVs the 12 pieces 1981
       // bytes smaller, with the channel before's at the subband above 75 bigger; the subband's own
       // before 1238 more, the running mean's each a 1 - 0.9 of it 1153, 0.97 1205, 0.998 1234)
      const S64 sfid = tframe * 16 + (&s - r.sub) + 1;
      const int cb = ch - 1 >= r.ch0() ? ch - 1 : -1, cb2 = ch - 2 >= r.ch0() ? ch - 2 : -1;
      x[27] = sfw_id[ch] == sfid && sfw_na[ch] > 0.0 ? sfw_ma[ch] / sfw_na[ch] : 0.0;
      x[28] = b && sfw_ei[ch][b - 1] == sfid ? sfw_eb[ch][b - 1] : 0.0;
      x[29] = cb >= 0 && sfw_id[cb] == sfid && sfw_na[cb] > 0.0 ? sfw_ma[cb] / sfw_na[cb] : 0.0;
      x[30] = cb >= 0 && sfw_ei[cb][b] == sfid ? sfw_eb[cb][b] : 0.0;
      x[31] = cb2 >= 0 && sfw_ei[cb2][b] == sfid ? sfw_eb[cb2][b] : 0.0;
      x[32] = sfw_ei[ch][b] && sfw_ei[ch][b] != sfid ? sfw_eb[ch][b] : 0.0;
      x[33] = sfw_bn[ch][b] > 0.0 ? sfw_bm[ch][b] / sfw_bn[ch][b] : 0.0;
    }
    for (int k = SFL_X; k < SFL_N; k++) x[k] = 0.0;
    return pn != pl;
  }
  // (since format 221) the gain of ADPCM predictor pvq on the subband's last SFL_PG decoded values,
  // in doublings of their RMS: half the log2 of the energy of the last SFL_PG - 4 over that of the
  // prediction's error at them, each plus 1, within -2..6
  double sfl_pgain(int ch, int b, int pvq) const {
    double y[SFL_PG];
    for (int k = 0; k < SFL_PG; k++) y[k] = (double)nw_y[ch][b][(nw_yp[ch][b] + NW_NY - SFL_PG + k) & (NW_NY - 1)];
    double ey = 0.0, ee = 0.0;
    for (int n = 4; n < SFL_PG; n++) {
      double p = 0.0;
      for (int k = 0; k < 4; k++) p += y[n - 1 - k] * (double)ADPCM_VB[pvq][k];
      const double e = y[n] - p * (1.0 / 8192.0);
      ey += y[n] * y[n], ee += e * e;
    }
    const double g = 0.5 * nw_log2((ey + 1.0) / (ee + 1.0));
    return g < -2.0 ? -2.0 : g > 6.0 ? 6.0 : g;
  }
  // (a transient's second scale factor's things, its move from its first s1: 1; the first's move
  // from the last subframe's, and whether there is one; the transient's place; the channel before's
  // second's move from its first, at the subband, where it is a transient there too, and whether;
  // the subband below's, the same; the channel before's first's move from its last, and whether;
  // since format 239 how the first came out against its fit's value, v - mu, and whether there is
  // that, and the subband below's first's: without their WAVs `dtswavsample14.wav` 551 bytes
  // smaller, Fire 258, `padded.dts` 206; the subband below's 78 more on the 12 pieces)
  void sf2_x(const CoreRec& r, const CoreSub& s, int ch, int b, int A, int s1, int tm, double* x) const {
    for (int k = 0; k < SFL_N; k++) x[k] = 0.0;
    const int c1 = (ch - 1 >= r.ch0() || nw_xc(r, ch - 1)) && r.shuff[ch - 1] == r.shuff[ch] ? ch - 1 : -1;
    auto e0 = [&](int c, int k) { return c >= r.ch0() ? nw_e0[c][k] : nw_xe0(r, s, c, k); };
    auto hs = [&](int c, int k) { return c >= r.ch0() ? hist.scale[c][k] : nw_xscale(r, c, k); };
    x[0] = 1.0;
    if (A) x[1] = (double)(s1 - (A - 1)), x[2] = 1.0;
    x[3] = (double)tm;
    if (c1 >= 0 && b < r.nvqsub[c1] && s.tmode[c1][b] && e0(c1, b)) x[4] = (double)(s.scale[c1][b][1] - (e0(c1, b) - 1)), x[5] = 1.0;
    if (b && s.tmode[ch][b - 1] && nw_e0[ch][b - 1]) x[6] = (double)(s.scale[ch][b - 1][1] - (nw_e0[ch][b - 1] - 1)), x[7] = 1.0;
    if (c1 >= 0 && b < r.nvqsub[c1] && e0(c1, b) && hs(c1, b)) x[8] = (double)(e0(c1, b) - hs(c1, b)), x[9] = 1.0;
    const S64 sfid = tframe * 16 + (&s - r.sub) + 1;
    if (sfw_ei[ch][b] == sfid) x[10] = sfw_eb[ch][b], x[11] = 1.0;
    if (b && sfw_ei[ch][b - 1] == sfid) x[12] = sfw_eb[ch][b - 1];
  }
  // (the fit's value, A - 1 and the move it makes, within the table; its logistic's scale's inverse,
  // *is; hv, an HF VQ subband's; sw, its PMODE has switched (sfl_x()'s))
  double sfl_q(int ch, int b, int A, int max, const double* x, double* is, bool hv, bool sw) const {
    const int g = sfl_g(b);
    const double* w = hv ? sfl_f[ch][SFL_G + 1].w : sfl_f[ch][sfl_n[ch][g] >= SFL_GN ? g : SFL_G].w;
    double mu = (double)(A - 1);
    for (int k = 0; k < SFL_X; k++) mu += w[k] * x[k];
    mu = mu < 0.0 ? 0.0 : mu > (double)(max - 1) ? (double)(max - 1) : mu;
    const double s0 = SFL_SA + SFL_SB * sfl_e[ch][b];
    const double s = sfl_m[ch][b] ? (s0 > SFL_S0 ? s0 : SFL_S0) : SFL_S1;
    *is = 1.0 / (sw ? SFL_PS * s : s);
    return mu;
  }
  // (x and the move y into the fits of the subband's group and the channel's whole; an HF VQ
  // subband's, hv, into its own)
  void sfl_learn(int ch, int b, const double* x, double y, bool hv) {
    if (hv) {
      sfl_fit(sfl_f[ch][SFL_G + 1], x, y);
      return;
    }
    const int g = sfl_g(b);
    if (!sfl_all[ch]) {
      sfl_fit(sfl_f[ch][SFL_G], x, y);
      if (sfl_n[ch][g] < SFL_GN && ++sfl_n[ch][g] == SFL_GN) {
        int k = 0;
        while (k < SFL_G && sfl_n[ch][k] >= SFL_GN) k++;
        sfl_all[ch] = k == SFL_G;
      }
    }
    sfl_fit(sfl_f[ch][g], x, y);
  }
  // (into the sums; every SFL_K, the sums decayed by SFL_LK and refitted: Cholesky, of R's first
  // SFL_X and a ridge of SFL_RIDGE times their mean diagonal, the fit as it was where that fails)
  static void sfl_fit(NwFitT<SFL_N>& f, const double* x, double y) {
    nw_add(f, x, y);
    if (++f.n < SFL_K) return;
    f.n = 0;
    for (double& a : f.R) a *= SFL_LK;
    for (double& a : f.c) a *= SFL_LK;
    double d = 0.0;
    for (int i = 0; i < SFL_X; i++) d += f.R[nw_ro(i) + i];
    d = d / SFL_X * SFL_RIDGE + 1e-9;
    // (since format 240 by columns: column k's diagonal, then its rows below, each entry's sum over
    // j < k in the order the rows' way took it, the AVX2 build's 4 rows at a time; LT[k][i] is L's
    // row i, column k. A diagonal not over 1e-12 is the first such either way, and the fit stays as
    // it was)
    alignas(32) double LT[SFL_X][SFL_LW];
    for (int j = 0; j < SFL_X; j++)  // (the lanes past SFL_X - 1: 0s, never read for the others)
      for (int i = SFL_X; i < SFL_LW; i++) LT[j][i] = 0.0;
    for (int k = 0; k < SFL_X; k++) {
      double a = f.R[nw_ro(k) + k] + d;
      for (int j = 0; j < k; j++) a -= LT[j][k] * LT[j][k];
      if (!(a > 1e-12)) return;
      const double lk = sqrt(a);
      LT[k][k] = lk;
      int i = k + 1;
#ifdef DTSD_AVX2
      const __m256d vk = _mm256_set1_pd(lk), z0 = _mm256_setzero_pd();
      for (; i < SFL_X; i += 4) {
        const double r1 = i + 1 < SFL_X ? f.R[nw_ro(i + 1) + k] : 0.0, r2 = i + 2 < SFL_X ? f.R[nw_ro(i + 2) + k] : 0.0;
        const double r3 = i + 3 < SFL_X ? f.R[nw_ro(i + 3) + k] : 0.0;
        __m256d v = _mm256_add_pd(_mm256_set_pd(r3, r2, r1, f.R[nw_ro(i) + k]), z0);
        for (int j = 0; j < k; j++)
          v = _mm256_sub_pd(v, _mm256_mul_pd(_mm256_loadu_pd(&LT[j][i]), _mm256_set1_pd(LT[j][k])));
        _mm256_storeu_pd(&LT[k][i], _mm256_div_pd(v, vk));
      }
#endif
      for (; i < SFL_X; i++) {
        double b = f.R[nw_ro(i) + k] + 0.0;
        for (int j = 0; j < k; j++) b -= LT[j][i] * LT[j][k];
        LT[k][i] = b / lk;
      }
    }
    alignas(32) double z[SFL_LW];
    for (int i = 0; i < SFL_LW; i++) z[i] = i < SFL_X ? f.c[i] : 0.0;
    for (int j = 0; j < SFL_X; j++) {
      const double zj = z[j] / LT[j][j];
      z[j] = zj;
      int i = j + 1;
#ifdef DTSD_AVX2
      const __m256d vz = _mm256_set1_pd(zj);
      for (; i < SFL_X; i += 4)
        _mm256_storeu_pd(z + i, _mm256_sub_pd(_mm256_loadu_pd(z + i), _mm256_mul_pd(_mm256_loadu_pd(&LT[j][i]), vz)));
#endif
      for (; i < SFL_X; i++) z[i] -= LT[j][i] * zj;
    }
    for (int i = SFL_X - 1; i >= 0; i--) {
      double a = z[i];
      for (int j = i + 1; j < SFL_X; j++) a -= LT[i][j] * f.w[j];
      f.w[i] = a / LT[i][i];
    }
  }
  // (since format 237) where the RMS of a decoded WAV's values whose scale factor the search is
  // unsure of, their mean square ms less the WAV's rounding noise's (its variance a 32nd of the
  // LSB's square over 12 a value, half that where two channels' values are meaned), lies against
  // the guess's scale factor sc: 1 + how many of the k edges the ratio's square passes, the first
  // lo, each the last times f (code_scale()'s: outside the VQ subbands eighth octaves from 1/2 to 2,
  // in theirs quarter octaves from 1/16 to 2^(1/2)). Where the decode's values are small, several
  // scale factors' lattices fit them, and which the encoder's is goes with how loud they are against
  // each: in `dtswavsample16.wav`'s unsure VQ scale factors, under 1/13.5 the guess right 63% of the
  // time, from 1/13.5 to 1/6.7 37%, the next one up 42%; outside the VQ subbands
  // `dtswavsample14.wav`'s right 98% under 1, the next one up 82% from 1 to 1.09, and the 16-bit
  // decode of `ES_6.1_16bit.dtsc`'s 96% from 0.84 to 1, the next one up 30% from 1 to 1.09, the
  // third up 83% from 1.30 to 1.41
  static int sf_gq(double ms, U32 sc, double lo, int k, double f) {
    const double t2 = (double)sc * (double)sc * 4294967296.0;  // (sc's square, 2^-2AQ_F)
    double t = t2 * lo;
    int q = 1;
    for (int i = 0; i < k && ms >= t; i++, t *= f) q++;
    return q;
  }
  // (scl's, or scd's where the scale factor search shows the WAV decoded: ss_rule(); p2 scd's second guess)
  S64 scale(M_scl_v& D, S64 v, int p, S32 A, int max, int spu = 0, int sg = 0, const int* spc = nullptr,
            const double* spp = nullptr, int spk = 0, bool nw = false, double smu = -1.0, double sis = 0.0, int p2 = -1) {
    if (nw) {  // (since format 166 a channel the WAV doesn't bind: a family of its own)
      M_scn_v E;
#define M_COPY(f) E.f = D.f;
      M_scl_VARS(M_COPY)
#undef M_COPY
      if (smu >= 0.0) return scale_val_n(f_scn, E, v, p, A, max, smu, sis);
      return scale_val(f_scn, E, v, p, A, max, spu, sg, spc, spp, spk);
    }
    if (!ss_rule()) return scale_val(f_scl, D, v, p, A, max, spu, sg, spc, spp, spk);
    M_scd_v E;
#define M_COPY(f) E.f = D.f;
    M_scl_VARS(M_COPY)
#undef M_COPY
    return scale_val(f_scd, E, v, p, A, max, spu, sg, spc, spp, spk, p2);
  }

  // Scale factor j (0 the first, 1 the second, after a transient) of channel ch's subband b, v in
  // 0..max-1: against the one the audio makes, where the channel is bound, else the last. Three
  // rules make it from the audio's values, the one right clearly more often taken: the RMS rule; the
  // first entry above 0.99 times the RMS (a 96/24 encoder's); the scale factor search (a decoded
  // WAV's; where it isn't sure, the better of the others'), its sureness then the context the RMS
  // rule's nearness is
  // (early: an unbound channel's first, coded with its ABITS, before them and its TMODE: since format 165)
  S64 code_scale(const CoreRec& r, const CoreSub& s, int ch, int b, int j, S64 v, int pex = -1, bool early = false) {
    const int hfb = b >= r.nvqsub[ch], tm = hfb || early ? 0 : s.tmode[ch][b];
    const int max = r.shuff[ch] == 6 ? 128 : 64;
    M_scl_v D;
    int p = -1, pc = -1, ps = -1, near = SB_N - 1, conf = 0, tried = 0, nlev = -1, pu = -1, ub = 0, uk = 0, up = -1, sec = -1;
    const int sg = b == NSUB - 1 ? 0 : hfb ? 1 : 2;  // (the posterior's: sf_post(), its class)
    double gms = -1.0;  // (the values' mean square less the WAV's rounding noise: gq's)
    int spc[2 * SP_W + 1], spk = 0;
    double spp[2 * SP_W + 1];
    if (bound[ch]) {
      S64 v_[NSMP];
      int n = tm ? (j ? scale_values(s, ch, b, tm, s.nssc, v_) : scale_values(s, ch, b, 0, tm, v_))
                 : scale_values(s, ch, b, 0, s.nssc, v_);
      if (past_on && n) {  // (without the values whose windows lie far past the WAV's end, where some are left)
        const int j0 = tm && j ? tm * 8 : 0;
        int m = 0;
        for (int i = 0; i < n; i++)
          if (!past_end(t0 + j0 + i)) v_[m++] = v_[i];
        if (m) n = m;
      }
      // (since format 217, a decoded WAV's VQ subband where the channel after has it in its VQ too and
      // the stream links the two's scale factors and HF VQ vectors (lks, lkv; model.inc): the mean of
      // the two channels' values, whose subband the decoder made of the same vector at the same scale
      // factor where the encoder gave the channel after this one's, the decode's rounding in each its
      // own. `open bitrate.dts`'s 16-bit decode 4.5% smaller)
      bool lv = false;
      if (hfb && !j && !early && n == nsmp && link_vq(r, ch, b)) {
        const S64* const x1 = xs_vals(ch + 1, b);
        for (int i = 0; i < n; i++) v_[i] = (v_[i] + x1[i]) >> 1;
        lv = true;
      }
      if (n && ss_rule()) {  // (gq's: the mean square less the rounding noise's, halved where two channels' mean)
        double e = 0.0;
        for (int i = 0; i < n; i++) e += (double)v_[i] * (double)v_[i];
        const double u = wav->bps == 2 ? 16777216.0 : 65536.0;
        gms = e / n - u * u / (lv ? 768.0 : 384.0);
        if (gms < 0.0) gms = 0.0;
      }
      if (n) {
        // (a lossless WAV's top subband: its RMS with the bottom one's leak's noise in it, 2^-40 of
        // that one's power, as the encoder's scale factor goes: 81.6% of `s.2.dts`'s, from 79.2%; and
        // pl's, the nearness as that rule's: `s.2.dts`'s core 0.02% smaller than on the values as
        // they are. Since format 84 3/4 of 2^-40, with the HF VQ's noise by the value: 0.03%
        // smaller; 1/2 or 3/2 of it bigger. The nearness's noise there the bottom subband's power
        // at each sample weighed by the top one's, as the encoder's RMS goes: it errs by twice the
        // value times the noise, a sample at a time: 0.05% smaller than the power as it is; 1/2 or
        // 2 times it 0.12% and 0.06% bigger. Since format 85 the bottom subband's power as
        // hf_stair2() has it, and the nearness's noise with the noise's own square in it too, the
        // sum of the noise powers' squares over the top subband's power, at twice the Gaussian's
        // half: 0.02%; at the Gaussian's, or 4 times it, 0.01% less)
        if (b == NSUB - 1 && cpl_on(r, ch, b)) {
          S128 ms = 0, m0 = 0;
          for (int i = 0; i < n; i++) ms += (S128)v_[i] * v_[i];
          for (int i = 0; i < nsmp; i++) m0 += (S128)hf_stair2(X[ch][0][i]);
          p = scale_pred_ms(ms / n + (m0 / nsmp * 3 >> 42), r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &near);
          if (!ss_rule() && !x96a && p >= 0) {
            S128 nz = m0 / nsmp * 3 >> 42;
            if (n == nsmp) {  // (in doubles, IEEE's arithmetic, in the samples' order)
              double nu = 0, de = 0, q4 = 0;
              for (int i = 0; i < n; i++) {
                const double a = (double)v_[i] * (double)v_[i], c = (double)hf_stair2(X[ch][0][i]);
                nu += a * c, de += a, q4 += c * c;
              }
              if (de > 0) nz = (S128)(ldexp(nu / de * 3, -42) + q4 / de * ldexp(9.0, -84));
            }
            nlev = scale_near_lev(ch, b, v_, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p, nz);
            if (n == nsmp) {
              double s2[NSMP];
              for (int i = 0; i < n; i++) s2[i] = (double)hf_stair2(X[ch][0][i]) * SP_K;
              spk = n <= 16 ? sf_mc(v_, s2, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p, spc, spp) : sf_post(v_, s2, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p, spc, spp);
              if (spk && (spp[0] >= SP_PT || !sp_on())) spk = 0;
            }
          }
        } else {
          p = scale_pred(v_, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &near);
          // (a lossless WAV's: pn's outside the VQ subbands, whose contexts want the RMS's nearness
          // as it was: `s.2.dts`'s core 1.1% smaller, `3-1.dts`'s 0.1%; and pl's)
          // (since format 87 at the core's rate against the level along the subband's FFT path,
          // the indexes' (path_levels()), at each sample weighed by the value's power there, as
          // the encoder's RMS errs by twice the value times the noise, times 2^(3/4): `s.2.dts`'s
          // core 0.16% smaller, the subbands 15-30's; as it is 0.16% less, times 2^(1/2) or 2 0.03%
          // and 0.04% less, the power's mean bigger than the channel's level)
          S64 lv = -1;
          if (!ss_rule() && !x96a && bind.up == 1 && p >= 0) {  // (in doubles, IEEE's arithmetic, in the samples' order)
            const int j0 = tm && j ? tm * 8 : 0;
            double nu = 0, de = 0, pm = 0;
            int c = 0;
            for (int i = 0; i < n && j0 + i < nsmp; i++, c++) {
              const double a = (double)v_[i] * (double)v_[i], l = (double)plev[ch][b][j0 + i] * (double)plev[ch][b][j0 + i];
              nu += a * l, de += a, pm += l;
            }
            if (c) lv = (S64)hc_unit((S128)sqrt(de > 0 ? nu / de : pm / c), 3);
          }
          if (!ss_rule() && !x96a && p >= 0)
            nlev = scale_near_lev(ch, b, v_, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p, 0, lv);
          if ((!hfb || (b >= NSUB - 4 && n == nsmp)) && !ss_rule() && !x96a && bind.up == 1 && p >= 0) {
            const int j0 = tm && j ? tm * 8 : 0;
            if (j0 + n <= nsmp) {
              double s2[NSMP];
              double kb = hfb ? SP_K2 : SP_K3;
              if (!hfb) {  // (SP_K3 by 2^((s - m) / 8), s the subband's error scale, m their mean)
                const int d = (hcal[b].s - hc_mean()) / 2, q = d >= 0 ? d / 2 : -((-d + 1) / 2);
                kb = ldexp(d - 2 * q ? 1.4142135623730951 * kb : kb, q);
              }
              for (int i = 0; i < n; i++) s2[i] = (double)plev[ch][b][j0 + i] * (double)plev[ch][b][j0 + i] * kb;
              spk = sf_post(v_, s2, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p, spc, spp);
              if (spk && (spp[0] >= SP_PT || !sp_on())) spk = 0;
            }
          }
        }
        pc = scale_ceil(v_, n, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]));
        // (since format 217, a decoded WAV's subband outside the VQ where the channel after has the same
        // ABITS, neither has a transient and the stream links the two's scale factors (lks): the
        // search on both channels' values, which then lie on the same lattice: `open bitrate.dts`'s
        // 16-bit decode 1.6% smaller again)
        S64 vj[NSMP];
        const S64* vs = v_;
        int nj = n;
        if (!hfb && !tm && !j && !early && ss_rule() && ch + 1 < r.npchs && bound[ch + 1] && b < r.nvqsub[ch + 1] &&
            s.abits[ch][b] > 0 && s.abits[ch + 1][b] == s.abits[ch][b] && !s.tmode[ch + 1][b] && r.shuff[ch + 1] == r.shuff[ch] &&
            lks[1] > 4 * lks[0] + 32 && n == nsmp && 2 * n <= NSMP) {
          for (int i = 0; i < n; i++) vj[i] = v_[i];
          nj = n + scale_values(s, ch + 1, b, 0, s.nssc, vj + n);
          vs = vj;
        }
        if (search_on() && !pm_lossless())
          ps = scale_search(r, s, ch, b, hfb, vs, nj, p, &conf, hfb && hist.scale[ch][b] ? hist.scale[ch][b] - 1 : -1, &pu, &ub),
          tried = 1;
        if (hfb) sec = pu, pu = -1;  // (a VQ subband's: the second nearest)
      }
    }
    // (the better of the two RMS rules, and the search where it is better still: where it isn't
    // sure, that rule's)
    const int pr = p, pb = sf_base() ? pc : p;
    const int pss = ps >= 0 ? ps : pb;
    if (p >= 0) {
      if (tried && ss_rule()) {
        p = pss;
        // (a VQ subband's sureness one up, its unsure result (-1) the bottom alone: since format
        // 153; before, with the least sure of the rest, right 98.8% of the time where it was 35%:
        // `dtswavsample16.wav`'s core 3.2% smaller)
        // (since format 201 a VQ subband's unsure one's band a context too, uk: 5 for 2 to 4, 4 for 1.25
        // to 2, and under, 3 where the second nearest lies above, 2 below)
        if (ps >= 0) {
          near = hfb ? imin(conf + 1, SB_N - 1) : imax(conf, 0);
          if (hfb && conf < 0) uk = ub == 0 ? 5 : ub == 1 ? 4 : sec > ps ? 3 : 2, up = ps;
        }
        // (since format 198 where it was unsure: its best where the switch says (ssu), the nearness
        // the least; and the kind and band, uk, a context: the best taken, 14 - band; the rule's taken
        // where they differ, 11 - band; where they're the same, 8 - band; ssu's counts too, of those
        // that differ. Against the rule's always (format 197): with their WAVs the corpus's 38 runs
        // 7.9% smaller, the 16-bit decodes' 14-41%. The best always where 2 times nearer, 4.6%
        // smaller, 1.25 times, 3.4%, `padded.dts` 0.6% and 3.3% bigger)
        else if (pu >= 0) {
          if (pu != pb && ssu_take(ub)) p = pu, near = 0, uk = 14 - ub;
          else uk = pu != pb ? 11 - ub : 8 - ub;
          up = p;
        }
      } else {
        p = pb;
      }
    }
    // (where X96 codes the subband too, a scale factor alone in its subframe: of the prediction and
    // the 2 either side of it, the first whose step the fit finds, by their distance from it (jx_try();
    // X96's vectors tried only where it had them the last time), or where the core has little of the
    // decode's values, which say little of the scale factor, of the last one and the 8 either side of
    // it; where that has been right more often than the prediction, by a margin: `96-24.dts`'s scale
    // factors 98.1% the audio's from 89.5%, its core 10.5% smaller (5.8% of that the last ones'), 26%
    // slower)
    int pj = -1;
    if (bound[ch] && x96a && b >= jx_lo && !hfb && !tm && s.abits[ch][b] && p >= 0 && (jx_hn[b] | jx_hvn[b])) {
      const int a = s.abits[ch][b], nt = sf_entries(r.shuff[ch]);
      S64 lo, hi;
      quant_range(r, ch, a, lo, hi);
      const bool lg = jx_low(b) && hist.scale[ch][b];
      const int c0 = lg ? hist.scale[ch][b] - 1 : p, no = lg ? 17 : 5;
      // (those, in order from the RMS rule's of the core's values as the decode's fit has them, less
      // the prediction (je_one()): where the core's quantizer has 3 levels, a few scale factors' steps
      // fit the values, and the one nearest the last isn't the encoder's often; `96-24.dts`'s
      // subband 30's 88.8% right from 75.7%, its core 1.4% smaller)
      int ce = -1;
      if (lg && ss_rule() && je_on(ch, b)) {
        S64 ve[NSMP], h[4];
        for (int k = 0; k < 4; k++) h[k] = shl64(yh[ch][b][k], AQ_F);
        for (int i = 0; i < nsmp; i++) {
          const S64 y = je_one(ch, b, i);
          ve[i] = s.pmode[ch][b] ? y - adpcm_pred_x(s.pvq[ch][b], h) : y;
          h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
        }
        int ne;
        ce = scale_pred(ve, nsmp, r.shuff[ch] == 6 ? SF7 : SF6, nt, &ne);
      }
      const int cc = ce >= 0 ? ce : c0, nw = ce >= 0 ? 2 * (8 + (ce > c0 ? ce - c0 : c0 - ce)) + 1 : no;
      for (int o = 0; o < nw && pj < 0; o++) {
        const int i = cc + (o & 1 ? (o + 1) / 2 : -(o / 2));
        if (ce >= 0 && (i < c0 - 8 || i > c0 + 8)) continue;
        const S64 st = i >= 0 && i < nt ? step_for(r, ch, a, i) : 0;
        if (st <= 0) continue;
        S64 ss[NSMP];
        for (int k = 0; k < nsmp; k++) ss[k] = st;
        int k9, vq[NSMP / 16], vs[NSMP / 16];
        if (jx_try(s, ch, b, ss, lo, hi, &k9, vq, vs, !jx_wv[ch][b])) pj = i;
      }
    }
    const int pp = p;
    if (pj >= 0 && jx_more(jx_jr[b], 4, 1)) p = pj, near = SB_N - 1;
    if (pex >= 0 && !hfb && !tm) p = pex, near = SB_N - 1;  // (the core's values': jx_core_scale())
    const S32 A = hist.scale[ch][b], P = hist.pscale[ch][b];
    // (where X96 codes the subband too and the core has little of the decode's values, the last
    // one where it has been right more often, by a margin: `96-24.dts`'s core 0.3% smaller)
    const int lw = bound[ch] && jx_low(b), pa = p;
    if (lw && jx_more(jx_sr[b], 4, 1)) p = -1, near = SB_N - 1;
    // (where FFmpeg's encoder's bit allocations are made again, the first guess the one of four that
    // has been the scale factor most often at the subband's ABITS (to 12): the model's prediction,
    // FFmpeg's encoder's rule on the decode's peak (calc_one_scale()), and the least scale factor
    // whose step puts that peak within 3/32 or 8/32 of the quantizer's top level (FfEnc::
    // scale_within(): the decode's peak is an index times the step, the index at most that level).
    // FFmpeg's decode of its encode of `s.2.dts`'s first 3 MB: the model's prediction right in
    // 76.5% of its scale factors, the rule in 74.0% (the decode's peak 3 under at ABITS 1-3), the
    // two within 95.9% and 81.9%, the four so chosen 96.7%; its core 26% smaller, `open
    // bitrate.dts`'s encode's 7%, the two others' 37% and 58%. The nearness the model's own, the
    // run its choice's: set to the surest where the choice isn't the model's, 0.3% bigger. Since
    // format 137 most often there and at the rule's scale factor (in fours, to 40) and the model's
    // prediction's difference from it (to 2): which one is right goes by both, the rule and the
    // two within where the steps are under the WAV's unit, the model's prediction more often
    // where they aren't. The five FFmpeg encodes' first guesses wrong 1545 times in their
    // 1301664 scale factors, from 8263 (by the ABITS and the rule's scale factor in twos, 4578):
    // their scale factors 8.4 KB to 1.8, the five 34892 bytes to 28360 (31715 so, 32533 by the
    // rule's in eights; by the difference to 1 or 3 the first guesses wrong 2572 and 1639 times))
    int fc[4] = {-1, -1, -1, -1}, p0 = p, fb = 0;
    if (ffe_ok && !r.xpass && bound[ch] && !hfb && !tm && !s.pmode[ch][b] && p >= 0 && r.shuff[ch] == 6) {
      FfSoft qq;
      const int a = s.abits[ch][b];
      fc[0] = p, fc[1] = FfEnc::one_scale(ffe->peak[ch][b], a, &qq);
      fc[2] = ffe->scale_within(ch, b, a, 3), fc[3] = ffe->scale_within(ch, b, a, 8);
      fb = (imin(fc[1], 40) >> 2) * 5 + clip(fc[0] - fc[1], -2, 2) + 2;
      const U16* const w = ffs_w[imin(a, 12)][fb / 5][fb % 5];
      int k = 0;
      for (int i = 1; i < 4; i++)
        if (w[i] > w[k]) k = i;
      if (qff_on()) k = 1;  // (since format 138 the rule's where the WAV is the encoder's input)
      if (k) p = fc[k];
    }
    // (since format 214 the channel before's scale factor at the subband this subframe, on the same table,
    // where it isn't the guess: the guess, the guess the second (lkp), where it has been the value 4
    // times as often as the guess where the two differ and by 32 (lks): `open bitrate.dts`'s encoder
    // gives its second channel the first's scale factors, 99.98% of them, 12228 of the 12230 the
    // scale factor search's missed in its 16-bit decode, mostly where the decode is silent)
    int lkc = -1, lkp = -1, lko = -1;  // (that one, the guess displaced, the guess it competes with)
    if (bound[ch] && !early && p >= 0 && ch - 1 >= r.ch0() && r.shuff[ch - 1] == r.shuff[ch]) {
      const int c = ch - 1;
      if ((b < r.nvqsub[c]) == !hfb && b < r.nsubs[c] && (hfb ? !j : s.abits[c][b] > 0 && (!j || s.tmode[c][b] > 0)))
        lkc = s.scale[c][b][j];
      if (lkc == p) lkc = -1;
      if (lkc >= 0) {
        lko = p;
        if (lks[1] > 4 * lks[0] + 32) lkp = p, p = lkc;
      }
    }
    D.dp = p >= 0 ? sf_run(r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p) : 0;
    D.kd = hfb ? 2 : j;
    D.ab = hfb ? 0 : early ? vvar(hist.abits[ch][b], 27) : vvar(s.abits[ch][b] + 1, 27);  // (early: the last ABITS)
    D.pm = s.pmode[ch][b];
    D.pk = p >= 0;
    D.pn = nlev >= 0 && p == pr && !hfb ? imin(nlev, SB_N - 1) : near;
    D.pl = uk && p == up ? uk : nlev >= 0 && p == pr ? imin(nlev, 14) : 15;  // (where the guess is still that one)
    D.lp = A && P ? dvar(A - P) : 9;
    // (since format 215 a decoded WAV's, where its values are silent, all under half the WAV's LSB, or
    // the scale factor search is unsure (pl 2-14): the guess less the last one, in place of the last
    // less its prediction. In a 16-bit decode's silent subbands the guess is the rounding noise's scale
    // factor, the encoder's about it, and how far the last lies from the guess says which way: in
    // `open bitrate.dts`'s silent VQ subbands' scale factors 9160 bytes of entropy about the guess,
    // 8119 by its distance from the last)
    if (bound[ch] && ss_rule() && !early && A && p >= 0) {
      const S64 half = wav->bps == 2 ? (S64)128 << AQ_F : (S64)1 << (AQ_F - 1);
      bool quiet = true;
      for (int i = 0; i < nsmp && quiet; i++) quiet = (X[ch][b][i] < 0 ? -X[ch][b][i] : X[ch][b][i]) < half;
      if (quiet || (D.pl >= 2 && D.pl <= 14)) D.lp = dvar(p - (A - 1));
    }
    D.hm = hm[ch];
    D.bd = b;
    D.cc = chan_class(ch);
    D.nb = bound[ch] && b ? clip((es[ch][b - 1] - es[ch][b]) / 2, -4, 4) + 4 : 9;
    if (cpl_leak(r, ch, b, 24, 8) >= 0) D.nb = cpl_leak(r, ch, b, 24, 8);
    // (since format 158 a channel the WAV doesn't bind, its first scale factor where the channel
    // before it in the pass has one in the subband, on the same table, this subframe and the last:
    // pn how that moved (2 or more down, 1, none, 1 up, 2 or more: 0, 2, 4, 5, 6), and the
    // prediction the last one moved by as much, where that has been the value more often than the
    // last by 4 and an 8th (sfx_n): without their WAVs, the 12 streams 0.83% smaller, `open
    // bitrate.dts` 5.5%, FATE's 7-frame samples 5.6%, the rest 0.02%; the prediction always, the
    // others 0.34% bigger; pn alone, 0.36% smaller; the band below's move as nb, 132 bytes
    // smaller alone, 35 bigger with pn)
    int pf = -1;
    if (!bound[ch] && !j && ch - 1 >= r.ch0() && r.shuff[ch - 1] == r.shuff[ch]) {
      const int c = ch - 1;
      const bool kn = early ? b < r.nvqsub[c] && nw_e0[c][b] : b < r.nsubs[c] && (b >= r.nvqsub[c] || s.abits[c][b]);
      if (kn && hist.scale[c][b]) {
        const int d = (early ? nw_e0[c][b] - 1 : s.scale[c][b][0]) - (hist.scale[c][b] - 1);
        D.pn = d <= -2 ? 0 : d == -1 ? 2 : d == 0 ? 4 : d == 1 ? 5 : 6;
        if (A) {
          const U32* const n = sfx_n[ch];
          pf = (int)clip(A - 1 + d, 0, max - 1);
          if (n[1] > n[0] + 4 + n[0] / 8) p = pf, D.pk = 1, D.dp = sf_run(r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), p);
        }
      }
    }
    // (since format 161 its first scale factor, where it has a last one: nb how far the subband's
    // scale factors' running mean (nw_sm) lies from that, rounded (-4..4 as 0-8), and where there
    // is no prediction, the last one moved 0.85 of the way to the mean, rounded, where it moves:
    // without their WAVs the 12 streams 50072 bytes smaller (0.38%: `s.2.dts`'s first 3 MB 0.45%,
    // `ES 6.1 16bit.dts` 0.44%, FATE's 7-frame samples 0.5-1.0%). Against it: the whole way 1903
    // bytes bigger, half of it 9245; with half the way, the mean by a 4th, a 16th or a 32nd, 2668,
    // 2212 and 7308 bigger, and the RMS of the last 128 decoded values, as the rule's index, in its
    // place, 11307 bigger (of the last 32, 28769); nb alone, by the last 32's RMS, 0.01% smaller)
    if (!bound[ch] && !j && A) {
      const int sm_r = nw_sn[ch][b] ? (int)floor(nw_sm[ch][b] + 0.5) : A - 1;
      const int sm_s = nw_sn[ch][b] ? (int)nw_llround(0.85 * (nw_sm[ch][b] - (double)(A - 1))) : 0;
      D.nb = clip(sm_r - (A - 1), -4, 4) + 4;
      if (p < 0 && sm_s) p = (int)clip(A - 1 + sm_s, 0, max - 1), D.pk = 1;
    }
    const int spu = spk && p >= 0 && p == pr;
    // (since format 176 an unbound channel's first, where it has a last one: by sfl's fit, its first
    // guess the fit's value rounded where that has been right more often, sfl_t)
    double sfx[SFL_N], smu = -1.0, sis = 0.0;
    // (since format 179 an HF VQ subband's, hv, by its own; a transient's second, h2, by its move from
    // the first: without their WAVs, the 12 streams 0.064% smaller, Fire 0.21%, `padded.dts` 0.10%)
    const bool hv = hfb && !j && !bound[ch], sfu = (early || hv) && A;
    const bool h2 = j == 1 && !hfb && !bound[ch] && nw_e0[ch][b];
    const int pold = p >= 0 ? p : A - 1;
    int pfit = -1;
    const S64 sfid = tframe * 16 + (&s - r.sub) + 1;
    double sfwq = 0.0, sfuu = 1.0;  // (since format 239 sfw's term and the square of the scale's factor)
    if (sfu) {
      if (!sfl_z[ch]) memset(sfl_f[ch], 0, sizeof sfl_f[ch]), sfl_z[ch] = 1;
      const bool sw = sfl_x(r, s, ch, b, A, sfx);
      smu = sfl_q(ch, b, A, max, sfx, &sis, hv, sw), pfit = (int)floor(smu + 0.5);
      if (sfw_id[ch] == sfid && sfw_n[ch] > 0.0) sfwq = sfw_s[ch] / sfw_n[ch] * 0.30396355092701331 - 1.0;
      sfuu = 1.0 + sfw_w[ch] * sfwq;
      sis /= sqrt(sfuu < 0.25 ? 0.25 : sfuu);
      const U32* const tl = hv ? sfl_tv[ch] : sfl_t[ch];
      if (tl[1] > tl[0] + SFL_TA + (tl[0] >> 2)) p = pfit;
    }
    const int s1 = h2 ? nw_e0[ch][b] - 1 : 0, p2old = p >= 0 ? p : s1;
    int p2fit = -1;
    double s2x[SFL_N];
    if (h2) {
      if (!sfl_z[ch]) memset(sfl_f[ch], 0, sizeof sfl_f[ch]), sfl_z[ch] = 1;
      sf2_x(r, s, ch, b, A, s1, tm, s2x);
      const double* w = sfl_f[ch][SFL_G + 2].w;
      double mu = (double)s1;
      for (int k = 0; k < SFL_X; k++) mu += w[k] * s2x[k];
      smu = mu < 0.0 ? 0.0 : mu > (double)(max - 1) ? (double)(max - 1) : mu;
      sis = 1.0 / (sfl_m2[ch] ? (SFL_SA + SFL_SB * sfl_e2[ch] > SFL_S0 ? SFL_SA + SFL_SB * sfl_e2[ch] : SFL_S0) : SFL_S1);
      p2fit = (int)floor(smu + 0.5);
      const U32* const tl = sfl_t2[ch];
      if (tl[1] > tl[0] + SFL_TA + (tl[0] >> 2)) p = p2fit;
    }
    // (since format 212 a decoded WAV's VQ subband where the scale factor search is unsure (pl 2-5):
    // its values rounded to whole units are some entry's decode at the scale factor the encoder took,
    // and where they are small, at several: in `dtswavsample16.wav`'s top subbands at 2-4 of the guess
    // and those above it, the encoder's the next one up 37-41% of the time where one or two lie above
    // it. So the first of the 4 above the guess at which an entry decodes to them (hz_any()) is the
    // second guess, and where none does but the guess itself, pl is as where the search is sure: the
    // guess right 97% of the time there, 32-62% where some above it decode so. Not where the values
    // are all 0s)
    int pz = -1;
    if (hfb && bound[ch] && ss_rule() && nsmp == 16 && !j && !x96a && !s.pmode[ch][b] && p >= 0 && !spu && D.pl >= 2 && D.pl <= 5) {
      const U32* tz = r.shuff[ch] == 6 ? SF7 : SF6;
      const int nz = sf_entries(r.shuff[ch]);
      S64 xi[16];
      bool zero = true;
      for (int k = 0; k < 16; k++) xi[k] = (X[ch][b][k] + ((S64)1 << 15)) >> 16, zero &= !xi[k];
      for (int i = p + 1; !zero && i <= imin(p + 4, nz - 1) && pz < 0; i++)
        if (hz_any(xi, tz[i])) pz = i;
      if (!zero && pz < 0 && hz_any(xi, tz[p])) D.pl = 15;
    }
    // (since format 237 a decoded WAV's scale factor where the search is unsure: gq, sf_gq())
    D.gq = 0;
    if (bound[ch] && ss_rule() && p >= 0 && gms >= 0.0) {
      const U32 sc = (r.shuff[ch] == 6 ? SF7 : SF6)[p];
      if (hfb && D.pl >= 2 && D.pl <= 5) D.gq = 18 + sf_gq(gms, sc, 1.0 / 256.0, 19, 1.4142135623730951);
      else if (!hfb && D.pl >= 6 && D.pl <= 14) D.gq = sf_gq(gms, sc, 0.25, 17, 1.1892071150027210);
    }
    // (since format 238 there, a first one's: the subband below's this subframe less the guess, bq)
    D.bq = 0;
    if (bound[ch] && ss_rule() && p >= 0 && !j && b && D.pl >= 2 && D.pl <= 14 && (b - 1 >= r.nvqsub[ch] || s.abits[ch][b - 1] > 0))
      D.bq = 4 + clip((int)s.scale[ch][b - 1][0] - p, -3, 3);
    v = scale(D, v, p, A, max, spu && p == p0, sg, spc, spp, spk, !bound[ch], smu, sis, lkp >= 0 ? lkp : pz);
    if (lkc >= 0) {
      lks[0] += v == lko, lks[1] += v == lkc;
      if (lks[0] + lks[1] >= 1u << 12) lks[0] >>= 1, lks[1] >>= 1;
    }
    if (h2) {
      if (p2fit != p2old) {
        U32* const tl = sfl_t2[ch];
        tl[0] += v == p2old, tl[1] += v == p2fit;
        if (tl[0] + tl[1] >= SFL_TL) tl[0] >>= 1, tl[1] >>= 1;
      }
      const double e = (double)v - smu, ae = e < 0 ? -e : e;
      sfl_e2[ch] = sfl_m2[ch] ? sfl_e2[ch] + (ae - sfl_e2[ch]) / 16.0 : ae, sfl_m2[ch] = 1;
      sfl_fit(sfl_f[ch][SFL_G + 2], s2x, (double)(v - s1));
    }
    if (sfu) {
      if (pfit != pold) {
        U32* const tl = hv ? sfl_tv[ch] : sfl_t[ch];
        tl[0] += v == pold, tl[1] += v == pfit;
        if (tl[0] + tl[1] >= SFL_TL) tl[0] >>= 1, tl[1] >>= 1;
      }
      const double e = (double)v - smu, ae = e < 0 ? -e : e;
      {  // (since format 239)
        const double x = ae * sis, th = 1.0 - 2.0 * nw_tail(x), g = 1.0 - x * th;
        if (sfuu > 0.25) {
          double& w = sfw_w[ch];
          w -= SFW_R * g * sfwq / (2.0 * sfuu);
          w = w < 0.0 ? 0.0 : w > 2.0 ? 2.0 : w;
        }
        if (sfw_id[ch] != sfid) sfw_id[ch] = sfid, sfw_s[ch] = sfw_n[ch] = sfw_ma[ch] = sfw_na[ch] = 0.0, sfw_b[ch] = b;
        double f = 1.0;
        for (int k = sfw_b[ch]; k < b; k++) f *= NW_WD;
        sfw_s[ch] = sfw_s[ch] * f + x * x, sfw_n[ch] = sfw_n[ch] * f + 1.0, sfw_b[ch] = b;
        sfw_ma[ch] += e, sfw_na[ch] += 1.0, sfw_eb[ch][b] = e, sfw_ei[ch][b] = sfid;
        sfw_bm[ch][b] = sfw_bm[ch][b] * SFW_BD + e, sfw_bn[ch][b] = sfw_bn[ch][b] * SFW_BD + 1.0;
      }
      sfl_e[ch][b] = sfl_m[ch][b] ? sfl_e[ch][b] + (ae - sfl_e[ch][b]) / 16.0 : ae, sfl_m[ch][b] = 1;
      sfl_learn(ch, b, sfx, (double)(v - (A - 1)), hv);
      sfl_p[ch][b] = (S16)A;
    }
    if (hv) nw_e0[ch][b] = (S16)(1 + v);
    if (!bound[ch] && !j) nw_sm[ch][b] = nw_sn[ch][b] ? nw_sm[ch][b] + ((double)v - nw_sm[ch][b]) / 8 : (double)v, nw_sn[ch][b] = 1;
    if (pf >= 0) {
      U32* const n = sfx_n[ch];
      n[0] += v == A - 1, n[1] += v == pf;
      if (n[0] + n[1] >= 1u << 10) n[0] >>= 1, n[1] >>= 1;
    }
    if (fc[0] >= 0) {
      U16* const w = ffs_w[imin(s.abits[ch][b], 12)][fb / 5][fb % 5];
      for (int i = 0; i < 4; i++) w[i] += v == fc[i];
      if (w[0] + w[1] + w[2] + w[3] >= 4096)
        for (int i = 0; i < 4; i++) w[i] >>= 1;
    }
    if (spu) p = spc[0];
    if (p >= 0) {
      hm[ch] = v == p ? 1 : 2;
      n_sfhit += v == p;
    }
    if (lw) jx_tally(jx_sr[b], v, pa, A - 1);
    if (pj >= 0) jx_tally(jx_jr[b], v, pp, pj);
    if (!j) pscale[ch][b] = p + 1;
    if (!j && cpl_on(r, ch, b)) {  // (each m's RMS rule)
      const int c = NSUB - 1 - b;
      for (int k = 0; k < CPL_K; k++) {
        S64 y[NSMP];
        int nr;
        cpl_values(c, ch, k, y, nsmp);
        cpl_hit[c][k] += scale_pred(y, nsmp, r.shuff[ch] == 6 ? SF7 : SF6, sf_entries(r.shuff[ch]), &nr) == v;
      }
      if (++cpl_n[c] >= 1u << 16) {
        cpl_n[c] >>= 1;
        for (int k = 0; k < CPL_K; k++) cpl_hit[c][k] >>= 1;
      }
    }
    n_sf++;
    if (pr >= 0) {
      sfr[0] += v == pr, sfr[1] += v == pc;
      if (tried) {
        // (the unsure bests not counted: those of band 0 too, FATE's x96_xch sample's core 6.6%
        // smaller, but the rule then held for the DTS:X sample, 7% more instructions; every band's,
        // the 38 runs with their WAVs 5.8% bigger)
        if (ps >= 0 && ps != pr) sfq[0][0] += v == pr, sfq[0][1] += v == ps;
        if (ps >= 0 && ps != pc) sfq[1][0] += v == pc, sfq[1][1] += v == ps;
        for (int k = 0; k < 2; k++)
          if (sfq[k][0] + sfq[k][1] >= 1u << 16) sfq[k][0] >>= 1, sfq[k][1] >>= 1;
        if (pu >= 0 && pu != pb) {
          U32* const u = ssu[ub];
          u[0] += v == pb, u[1] += v == pu;
          if (u[0] + u[1] >= SSU_LIM) u[0] >>= 1, u[1] >>= 1;
        }
        ss_n += ss_n < 2048;
        sfl[0] += v < pr - 3;
        if (++sfl[1] >= 1u << 16) sfl[0] >>= 1, sfl[1] >>= 1;
      }
      if (sfr[0] + sfr[1] >= 1u << 16) sfr[0] >>= 1, sfr[1] >>= 1;
      ssr_on = ss_rule_of();
    }
    return v;
  }

  // --- the subband samples ---------------------------------------------------------------------------

  // whether e (2^-AQ_F) is within half a unit
  static INLINE bool jx_near(S64 e) { return e < (S64)1 << (AQ_F - 1) && e > -((S64)1 << (AQ_F - 1)); }
  // a histogram's count of bin i (jx_h's, jx_hv's; its sum n), halved as they grow
  static void jx_count(U32* h, U32& n, int i, U64* hb = nullptr) {
    if (i < 0 || i > 255) return;
    h[i]++;
    if (hb) hb[i >> 6] |= 1ull << (i & 63);
    if (++n < 1u << 16) return;
    for (int k = 0; k < 256; k++) h[k] >>= 1;
    n >>= 1;
    if (hb)
      for (int k = 0; k < 256; k++)
        if (!h[k]) hb[k >> 6] &= ~(1ull << (k & 63));
  }
  // whether bin i or one beside it has been seen
  static INLINE bool jx_seen(const U32* h, int i) { return i >= 1 && i <= 254 && (h[i - 1] | h[i] | h[i + 1]); }
  // the core's gain over the decode in subband b (in 2^-12, to 2; 1 where unknown)
  S64 jx_gain(int b) const {
    if (jx_ww[b] <= 0) return 4096;
    const S128 g = shl128(jx_yw[b], 12) / jx_ww[b];
    return g < 0 ? 0 : g > 8192 ? 8192 : (S64)g;
  }
  // whether X96 codes the core's subband b too and the core has little of the decode's values there
  bool jx_low(int b) const { return x96a && b >= jx_lo && jx_gain(b) < JX_LOW; }
  // whether a tally's second guess has been right more often than its first by k and m 2^-4 of that
  static bool jx_more(const U32* c, U32 k, int m) { return c[1] > c[0] + k + (c[0] * m >> 4); }
  // a tally c of v against two guesses: c[0] where it is a, c[1] where it is l (where both are, -1
  // none, and differ)
  static void jx_tally(U32* c, S64 v, S64 a, S64 l) {
    if (a < 0 || l < 0 || a == l) return;
    if (v == a) c[0]++;
    else if (v == l) c[1]++;
    if (c[0] + c[1] >= 1u << 16) c[0] >>= 1, c[1] >>= 1;
  }
  // The core's index at a sample whose decode's value is w, at its step ss and ADPCM prediction
  // pred, that leaves the rest of w on X96's lattice of step s9 (within half a unit): of the indexes
  // within 2 of the gain al's (2^-12) and the nearest w's, the one leaving X96 the least index, then
  // the nearest the gain's (*rr: 64 times that index's magnitude plus its distance from the gain's;
  // *ok whether any did)
  static S64 jx_fit(S64 w, S32 pred, S64 ss, S64 lo, S64 hi, S64 s9, S64 al, S64* rr, int* ok) {
    S128 d;
    S64 o, cb = 0, sb = -1;
    const S64 ca = requant(((w >> 4) * al >> 8) - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
    for (int k = 0; k <= 5; k++) {
      const S64 c = k < 5 ? ca + k - 2 : requant(w - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
      if (c < lo || c > hi || (k == 5 && c >= ca - 2 && c <= ca + 2)) continue;
      const S64 res = w - shl64(clip23((S64)dequantize((S32)c, ss) + pred), AQ_F);
      const S64 r = requant(res, s9, -4095, 4095, &d, &o);
      if (!jx_near(res - shl64(dequantize((S32)r, s9), AQ_F))) continue;
      const S64 sc = (r < 0 ? -r : r) * 64 + (c < ca ? ca - c : c - ca);
      if (sb < 0 || sc < sb) sb = sc, cb = c, *rr = sc;
    }
    *ok = sb >= 0;
    return cb;
  }
  // (jx_fit()'s candidates at a sample, but for X96's step: the core's indexes it tries, the rests
  // they leave and the decoder's samples they make)
  struct JxCand {
    S64 res;
    S32 c, dc, y;  // (the index, its distance from the gain's, the decoder's sample)
  };
  struct JxTest {  // (jx_pick()'s test's parts, each candidate's: res in the decoder's units, its bound but
                   // for the step's part, the steps under which the test holds)
    double x[8], cb[8], lim[8];
  };
  static INLINE int jx_cands(S64 w, S32 pred, S64 ss, S64 lo, S64 hi, S64 al, JxCand* cd, JxTest& ct) {
    S128 d;
    S64 o;
    const S64 ca = requant(((w >> 4) * al >> 8) - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
    int n = 0;
    for (int k = 0; k <= 5; k++) {
      const S64 c = k < 5 ? ca + k - 2 : requant(w - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
      if (c < lo || c > hi || (k == 5 && c >= ca - 2 && c <= ca + 2)) continue;
      const S32 y = clip23((S64)dequantize((S32)c, ss) + pred);
      JxCand& e = cd[n];
      e.res = w - shl64(y, AQ_F), e.c = (S32)c, e.dc = (S32)(c < ca ? ca - c : c - ca), e.y = y;
      const double x = (double)e.res * (1.0 / 65536), ax = x < 0 ? -x : x;
      ct.x[n] = x, ct.cb[n] = 1.0 + 1e-6 + 4e-7 * ax, ct.lim[n] = 4194304.0 - ax;
      n++;
    }
    for (int i = n; i < 8; i++) ct.x[i] = 0, ct.cb[i] = 0, ct.lim[i] = 0;  // (the rest, which jx_pick() reads 4 at a time)
    return n;
  }
  // of the candidates cd (n of them), the one jx_fit() takes at X96's step k: its place in cd (-1
  // none), *rr its score. (A test in doubles first, whether the rest x can lie on X96's lattice of
  // step t, in the decoder's units: where it does, x lies within 1 + |q| t 2^-22 of q t, its index
  // q's point, by dequantize()'s rounding and shift, and |q| t is at most |x| + t / 2: so where it
  // lies 1 + (|x| + t) 4e-7 + 1e-6 away or more, it doesn't. Only at a step of 3 or more can x lie
  // that far; past 4095, and where clip23() could decide, the exact test's.)
  static INLINE int jx_pick(const JxCand* cd, const JxTest& ct, int n, int k, S64* rr) {
    const S64 s9 = jx_steps.v[k];
    const double it = jx_steps.it[k], t = jx_steps.t[k], tb = jx_steps.tb[k];
    U32 off = 0;  // (the candidates the test rules out, by bit: 4 at a time where AVX2 is, as the loop below)
    if (t >= 3) {
#ifdef DTSD_AVX2
      const __m256d vit = _mm256_set1_pd(it), vt = _mm256_set1_pd(t), vtb = _mm256_set1_pd(tb), half = _mm256_set1_pd(0.5),
                    qlo = _mm256_set1_pd(-4095.0), qhi = _mm256_set1_pd(4095.0), sgn = _mm256_set1_pd(-0.0);
      for (int h = 0; h < 8; h += 4) {
        const __m256d x = _mm256_loadu_pd(ct.x + h);
        const __m256d q = _mm256_floor_pd(_mm256_add_pd(_mm256_mul_pd(x, vit), half));
        const __m256d ad = _mm256_andnot_pd(sgn, _mm256_sub_pd(x, _mm256_mul_pd(q, vt)));
        const __m256d m = _mm256_and_pd(_mm256_and_pd(_mm256_cmp_pd(vt, _mm256_loadu_pd(ct.lim + h), _CMP_LT_OQ), _mm256_cmp_pd(q, qlo, _CMP_GE_OQ)),
                                        _mm256_and_pd(_mm256_cmp_pd(q, qhi, _CMP_LE_OQ), _mm256_cmp_pd(ad, _mm256_add_pd(_mm256_loadu_pd(ct.cb + h), vtb), _CMP_GE_OQ)));
        off |= (U32)_mm256_movemask_pd(m) << h;
      }
#else
      for (int i = 0; i < n; i++) {
        if (!(t < ct.lim[i])) continue;
        const double q = floor(ct.x[i] * it + 0.5);
        if (!(q >= -4095 && q <= 4095)) continue;
        const double d = ct.x[i] - q * t;
        if ((d < 0 ? -d : d) >= ct.cb[i] + tb) off |= 1u << i;
      }
#endif
    }
    S64 sb = -1;
    int ib = -1;
    for (int i = 0; i < n; i++) {
      if (off >> i & 1) continue;
      S128 d;
      S64 o;
      const S64 r = requant(cd[i].res, s9, -4095, 4095, &d, &o);
      if (!jx_near(cd[i].res - shl64(dequantize((S32)r, s9), AQ_F))) continue;
      const S64 sc = (r < 0 ? -r : r) * 64 + cd[i].dc;
      if (sb < 0 || sc < sb) sb = sc, ib = i;
    }
    *rr = sb;
    return ib;
  }
  // Channel ch's subband b's fit (jx_k, jx_vq) in the subframe, where its values aren't all on the
  // core's lattice (the subframe decoded with the indexes each one makes, its ADPCM predictions
  // from them): X96's step, of those whose ratio to the core's (to 1/16 octave or beside) has been
  // X96's in the subband, that leaves each sample's rest on its lattice with the least sum of
  // jx_fit()'s scores (the largest step of equals); else X96's vectors (jx_search_vq()). (The
  // scores' indexes' distances count: X96's step plus the core's makes the same values, the core's
  // index off by X96's (`96-24.dts`'s subband 30, a quarter of its subframes' steps, its core 5.6%
  // bigger by the X96 indexes alone).)
  void jx_search(const CoreRec& r, const CoreSub& s, int ch, int b, S64 lo, S64 hi) {
    S64 ss[NSMP];
    for (int j = 0; j < nsmp; j++) ss[j] = step_scale(r, s, ch, b, j >> 3);
    jx_try(s, ch, b, ss, lo, hi, &jx_k[ch][b], jx_vq[ch][b], jx_vs[ch][b]);
  }
  // (the fit at the core's steps ss, into *k9, vq and vs: 0 none, 1 all on the core's lattice, 2
  // X96's step, 3 its vectors, unless novq)
  int jx_try(const CoreSub& s, int ch, int b, const S64* ss, S64 lo, S64 hi, int* k9, int* vq, int* vs, bool novq = false) {
    const int pm = s.pmode[ch][b], n = nsmp;
    const S64* w = X[ch][b];
    *k9 = 0;
    for (int q = 0; q < NSMP / 16; q++) vq[q] = 0;
    if (ss[0] <= 0) return 0;
    S32 h[4];
    memcpy(h, yh[ch][b], sizeof h);
    bool plain = true;
    for (int j = 0; j < n && plain; j++) {
      const S32 pred = pm ? adpcm_pred(s.pvq[ch][b], h) : 0;
      S128 d;
      S64 o;
      const S64 c = requant(w[j] - shl64(pred, AQ_F), ss[j], lo, hi, &d, &o);
      const S32 y = clip23((S64)dequantize((S32)c, ss[j]) + pred);
      plain = jx_near(w[j] - shl64(y, AQ_F));
      h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
    }
    if (plain) return 1;  // (X96 adds nothing there)
    const int l0 = lg16((U64)ss[0]);
    const S64 al = jx_gain(b);
    S64 best = -1, bs9 = 0;
    // (each sample's candidates made once: where there's no ADPCM prediction, they are the same at
    // every step; else where the samples before were decoded the same, as the first one's always
    // are)
    JxCand cd[NSMP][6];
    JxTest ct[NSMP];
    S32 ck[NSMP][4];
    int nc[NSMP];
    for (int j = 0; j < n; j++) nc[j] = -1;
    // (the steps by their lg16(), ascending: those a seen bin or one beside it holds; the same
    // fit as all of them in order would make, the scores' sums only growing)
    // (the bins i, 1 to 254, where i - 1, i or i + 1 isn't 0: jx_hb's bits and those beside them)
    U64 sb[4];
    for (int x = 0; x < 4; x++) {
      const U64 m = jx_hb[b][x];
      sb[x] = m | m << 1 | m >> 1 | (x ? jx_hb[b][x - 1] >> 63 : 0) | (x < 3 ? jx_hb[b][x + 1] << 63 : 0);
    }
    sb[0] &= ~1ull, sb[3] &= ~(1ull << 63);
    for (int x = 0; x < 4 && jx_hn[b]; x++)
     for (U64 bits = sb[x]; bits; bits &= bits - 1) {
      const int i = 64 * x + __builtin_ctzll(bits);
      const int l = i + l0 - 128 - jx_steps.lg0;
      if (l < 0 || l >= jx_steps.nl) continue;
      for (int z = jx_steps.at[l]; z < jx_steps.at[l + 1]; z++) {
        const int k = jx_steps.by[z];
        const S64 s9 = jx_steps.v[k];
        memcpy(h, yh[ch][b], sizeof h);
        S64 tot = 0;
        int j = 0;
        for (; j < n; j++) {
          if (nc[j] < 0 || (pm && memcmp(ck[j], h, sizeof h))) {
            nc[j] = jx_cands(w[j], pm ? adpcm_pred(s.pvq[ch][b], h) : 0, ss[j], lo, hi, al, cd[j], ct[j]);
            memcpy(ck[j], h, sizeof h);
          }
          S64 rr;
          const int ib = jx_pick(cd[j], ct[j], nc[j], k, &rr);
          if (ib < 0) break;
          tot += rr;
          if (best >= 0 && tot > best) break;
          const S32 y = cd[j][ib].y;
          h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
        }
        if (j == n && (best < 0 || tot < best || s9 > bs9)) best = tot, bs9 = s9, *k9 = k + 1;
      }
    }
    if (*k9) return 2;
    return !novq && jx_hvn[b] && jx_search_vq(s, ch, b, lo, hi, ss, l0, vq, vs) ? 3 : 0;
  }
  // X96's vector of each 16 samples (an entry of its code book at a scale factor whose ratio to the
  // core's step has been X96's in the subband, or beside) whose values leave each sample's rest on
  // the core's lattice: the first such, by the first sample's entry values first (into vq and vs;
  // whether each has one, none after one none fits)
  bool jx_search_vq(const CoreSub& s, int ch, int b, S64 lo, S64 hi, const S64* ss, int l0, int* vq, int* vs) {
    const HfFirst& hf_first = hf_first_get();
    const int pm = s.pmode[ch][b], n = nsmp;
    const S64* w = X[ch][b];
    S32 h[4];
    memcpy(h, yh[ch][b], sizeof h);
    for (int q = 0; q < n / 16; q++) {
      const int j0 = 16 * q;
      for (int si = 0; si < 64 && !vq[q]; si++) {
        if (!jx_seen(jx_hv[b], lg16((U64)SF6[si] << 22) - l0 + 128)) continue;
        if (!pm) {  // (without ADPCM prediction, each sample's test by its entry's value there alone:
                    // of the entries whose values pass at every place, the first, as trying them in
                    // order finds; each value tried where an entry still in has it)
          if (!hf_places.made) hf_places.make();
          U64 in[16];
          for (int x = 0; x < 16; x++) in[x] = ~0ull;
          bool any = true;
          for (int j = 0; j < 16 && any; j++) {
            alignas(32) U64 mj[16] = {0};
#ifdef DTSD_AVX2  // (the masks 4 words at a time)
            const __m256i i0 = _mm256_loadu_si256((const __m256i*)in), i1 = _mm256_loadu_si256((const __m256i*)(in + 4)),
                          i2 = _mm256_loadu_si256((const __m256i*)(in + 8)), i3 = _mm256_loadu_si256((const __m256i*)(in + 12));
            __m256i m0 = _mm256_setzero_si256(), m1 = m0, m2 = m0, m3 = m0;
#endif
            for (int e = 0; e < hf_places.nv[j]; e++) {
              const U64* const me = hf_places.m[j][e];
#ifdef DTSD_AVX2
              const __m256i e0 = _mm256_loadu_si256((const __m256i*)me), e1 = _mm256_loadu_si256((const __m256i*)(me + 4)),
                            e2 = _mm256_loadu_si256((const __m256i*)(me + 8)), e3 = _mm256_loadu_si256((const __m256i*)(me + 12));
              const __m256i hv = _mm256_or_si256(_mm256_or_si256(_mm256_and_si256(e0, i0), _mm256_and_si256(e1, i1)),
                                                 _mm256_or_si256(_mm256_and_si256(e2, i2), _mm256_and_si256(e3, i3)));
              if (_mm256_testz_si256(hv, hv)) continue;
#else
              U64 hit = 0;
              for (int x = 0; x < 16; x++) hit |= me[x] & in[x];
              if (!hit) continue;
#endif
              const S64 u = w[j0 + j] - shl64(clip23(((S64)hf_places.v[j][e] * SF6[si] + 8) >> 4), AQ_F);
              S128 d;
              S64 o;
              const S64 c = requant(u, ss[j0 + j], lo, hi, &d, &o);
              if (!jx_near(u - shl64(clip23((S64)dequantize((S32)c, ss[j0 + j])), AQ_F))) continue;
#ifdef DTSD_AVX2
              m0 = _mm256_or_si256(m0, e0), m1 = _mm256_or_si256(m1, e1), m2 = _mm256_or_si256(m2, e2), m3 = _mm256_or_si256(m3, e3);
#else
              for (int x = 0; x < 16; x++) mj[x] |= me[x];
#endif
            }
#ifdef DTSD_AVX2
            _mm256_store_si256((__m256i*)mj, m0), _mm256_store_si256((__m256i*)(mj + 4), m1);
            _mm256_store_si256((__m256i*)(mj + 8), m2), _mm256_store_si256((__m256i*)(mj + 12), m3);
#endif
            U64 left = 0;
            for (int x = 0; x < 16; x++) in[x] &= mj[x], left |= in[x];
            any = left != 0;
          }
          for (int x = 0; x < 16 && any && !vq[q]; x++)
            if (in[x]) vq[q] = 64 * x + __builtin_ctzll(in[x]) + 1, vs[q] = si;
          continue;
        }
        const S32 p0 = pm ? adpcm_pred(s.pvq[ch][b], h) : 0;
        // (the entries whose first value leaves the first sample's rest on the lattice, in order)
        U64 mk[16] = {0};
        for (int e = 0; e < hf_first.nv; e++) {
          const int e8 = hf_first.v[e];
          const S64 u = w[j0] - shl64(clip23(((S64)(e8 - 128) * SF6[si] + 8) >> 4), AQ_F);
          S128 d;
          S64 o;
          const S64 c = requant(u - shl64(p0, AQ_F), ss[j0], lo, hi, &d, &o);
          if (jx_near(u - shl64(clip23((S64)dequantize((S32)c, ss[j0]) + p0), AQ_F)))
            for (int x = 0; x < 16; x++) mk[x] |= hf_first.m[e][x];
        }
        for (int x = 0; x < 16 && !vq[q]; x++)
          for (U64 bits = mk[x]; bits && !vq[q]; bits &= bits - 1) {
            const int k = 64 * x + __builtin_ctzll(bits);
            S32 g[4];
            memcpy(g, h, sizeof g);
            int j = j0;
            for (; j < j0 + 16; j++) {
              const S32 pred = pm ? adpcm_pred(s.pvq[ch][b], g) : 0;
              const S64 u = w[j] - shl64(clip23(((S64)HF_VQ[k][j - j0] * SF6[si] + 8) >> 4), AQ_F);
              S128 d;
              S64 o;
              const S64 c = requant(u - shl64(pred, AQ_F), ss[j], lo, hi, &d, &o);
              const S32 y = clip23((S64)dequantize((S32)c, ss[j]) + pred);
              if (!jx_near(u - shl64(y, AQ_F))) break;
              g[3] = g[2], g[2] = g[1], g[1] = g[0], g[0] = y;
            }
            if (j == j0 + 16) vq[q] = k + 1, vs[q] = si, memcpy(h, g, sizeof h);
          }
      }
      if (!vq[q]) return false;
    }
    return n >= 16;
  }

  // Sample j of channel ch's subband b (its index v in lo..hi): whether it is the index the audio's
  // subband sample quantizes to, whether the one on the other side of the rounding boundary, else
  // its magnitude and sign by the subband's indexes before; then the decoder's sample, for the
  // ADPCM predictions after it
  // (a channel the WAV binds and one it doesn't each by code of its own, code_q_t(): the same steps,
  // the other's left out, neither's registers given up to the other's; NWP the channel's unbound)
  S64 code_q(const CoreRec& r, const CoreSub& s, int ch, int b, int j, S64 v, S64 lo, S64 hi) {
    return bound[ch] ? code_q_t<false>(r, s, ch, b, j, v, lo, hi) : code_q_t<true>(r, s, ch, b, j, v, lo, hi);
  }
  template <bool NWP>
  S64 code_q_t(const CoreRec& r, const CoreSub& s, int ch, int b, int j, S64 v, S64 lo, S64 hi) {
    if (!hc_dec && ss_rule()) {
      hc_dec = 1;
      for (int k = 0; k < NSUB; k++) hcal[k].s = hcal[k].s < HC_S0 ? HC_S0 : hcal[k].s;
    }
    const int a = s.abits[ch][b], pm = s.pmode[ch][b];
    const S64 ss = step_scale(r, s, ch, b, j >> 3);
    const S32 pred = pm ? adpcm_pred(s.pvq[ch][b], yh[ch][b]) : 0;
    tw_pr[ch][b][j & 7] = pred;
    S64 qp = 0, alt = 0;
    S128 dist = 0;
    const int bnd = !NWP && !past_end(t0 + j);  // (`s.2.dts`'s first 3 MB 5.0% smaller, cut streams 0.5-5.7%)
    // (where X96 codes the subband too, the audio's value as the core's: the decode's less X96's
    // part as its fit has it, where that has been the core's index clearly more often than the
    // nearest: `96-24.dts`'s core 26% smaller)
    S64 xv = X[ch][b][j], qf = 0;
    int xfit = 0;  // (whether xv is b0fit's or b1fit's)
    int fx = 0;  // (whether a fit says an index: qf)
    if (x96a && j == 0) {
      jx_cs[&s - r.sub][ch][b] = ss;  // (s: r.sub's)
      jx_k[ch][b] = 0;
      for (int q = 0; q < NSMP / 16; q++) jx_vq[ch][b][q] = 0;
      if (bnd && b >= jx_lo) jx_search(r, s, ch, b, lo, hi);
    }
    if (x96a && bnd && jx_k[ch][b]) {
      S64 rr;
      int ok;
      const S64 c = jx_fit(xv, pred, ss, lo, hi, jx_steps.v[jx_k[ch][b] - 1], jx_gain(b), &rr, &ok);
      if (ok) fx = 1, qf = c;
    } else if (x96a && bnd && j < 16 * (NSMP / 16) && jx_vq[ch][b][j >> 4]) {
      const int k = jx_vq[ch][b][j >> 4] - 1;
      const S64 u = xv - shl64(clip23(((S64)HF_VQ[k][j & 15] * SF6[jx_vs[ch][b][j >> 4]] + 8) >> 4), AQ_F);
      S128 d;
      S64 o;
      const S64 c = requant(u - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
      if (jx_near(u - shl64(clip23((S64)dequantize((S32)c, ss) + pred), AQ_F))) fx = 1, qf = c;
    }
    S64 q0 = 0, qb = 0, f0[B0_N];
    // (a decoded WAV's bottom subband: the fit's value; `96-24.dts`'s indexes there 99.9% the audio's
    // from 94.5%, its core 2.3% smaller, `ES 6.1 16bit.dts`'s 3.4%)
    const int b0 = (x96a || ss_rule()) && bnd && b == 0;
    if (b0) {
      for (int k = 0; k < 16; k++) f0[k] = b0y[ch][k];
      f0[16] = xv;
      for (int k = 0; k < 8; k++) f0[17 + k] = b0w[ch][k] - b0y[ch][k];
      if (j + B0_F >= s.nssc * 8) b0_next(ch);
      for (int k = 0; k < B0_F; k++) f0[25 + k] = j + 1 + k < s.nssc * 8 ? X[ch][0][j + 1 + k] : b0nx[ch][0][j + 1 + k - s.nssc * 8];
      f0[25 + B0_F] = bind.alt[ch] && gsel[ch] ? xv : 0;
      const S64 xc = xv - b0fit.predict(f0);
      S128 d;
      S64 o;
      qb = requant(xc - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
      if (jx_more(b0r, 4, 1)) xv = xc, xfit = 1;
    }
    const int b1 = (x96a || ss_rule()) && bnd && b >= 1 && b < B1_B &&
                   (xv < 0 ? -xv : xv) + ((X[ch][0][j] < 0 ? -X[ch][0][j] : X[ch][0][j]) >> 5) >= 4 * ss;
    S64 f1[B1_N], q1f = 0;
    if (b1) {
      const int n = s.nssc * 8;
      if (j + 12 >= n) b0_next(ch);
      auto xa = [&](int bb, int t) -> S64 { return t < 0 ? (t >= -16 ? xprv[ch][bb][16 + t] : 0) : t < n ? X[ch][bb][t] : b0nx[ch][bb][t - n]; };
      f1[0] = xv;
      for (int k = 1; k <= 6; k++) f1[k] = xa(b, j - 2 * k) + xa(b, j + 2 * k);
      f1[7] = xa(0, j - 8) + xa(0, j + 8);
      f1[8] = xa(0, j - 10) + xa(0, j + 10);
      f1[9] = bind.alt[ch] && gsel[ch] ? xv : 0;
      const S64 xc = xv - b1fit.predict(f1);
      S128 d;
      S64 o;
      q1f = requant(xc - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
      if (jx_more(b1r, 16, 1)) xv = xc, xfit = 1;
    }
    // (a lossless WAV's: with its bias, m 2^-25 of the bottom subband's value, bias_learn()'s)
    const bool lk = bnd && b > 0 && !ss_rule() && !x96a && !fx;
    const S64 xu = xv;
    if (lk) xv += rshift(X[ch][0][j] * lk_c[b], 25);
    if (bnd) q0 = qp = requant(xv - shl64(pred, AQ_F), ss, lo, hi, &dist, &alt);
    if (b0 || b1) {  // (the decode's own index, for the tally)
      S128 d;
      S64 o;
      q0 = requant(X[ch][b][j] - shl64(pred, AQ_F), ss, lo, hi, &d, &o);
    }
    if (fx && jx_more(jx_r[b], 4, 1)) {  // (the fit's index, as the audio's: on its lattice point)
      xv = shl64(clip23((S64)dequantize((S32)qf, ss) + pred), AQ_F);
      qp = requant(xv - shl64(pred, AQ_F), ss, lo, hi, &dist, &alt);
    }
    // (a twin's index as its earlier channel's, far from a boundary, where the ABITS, the step and
    // the prediction are the same: the same value quantized the same way; in a pass the earlier
    // channel is in, bound[]'s, which has coded the subsubframe's samples of the subband. Else,
    // where the earlier channel's step is no coarser, its decoded value as the audio's, where that
    // has been the index clearly more often: `cx_xbr_xxch_71_24_48_3840.dts` 2770 bytes to 2734,
    // the twins of lossless WAVs' streams as they were)
    const int tw = twin_of(ch);
    S64 qa = 0, qt = 0;
    int tq = 0;
    if (bnd && tw >= 0 && bound[tw] && s.abits[tw][b] == a && step_scale(r, s, tw, b, j >> 3) == ss && tw_pr[tw][b][j & 7] == pred) {
      qp = s.q[tw][b][j];
      alt = qp + (qp >= 0 ? 1 : -1);
      dist = (S128)1 << 100;
    } else if (bnd && tw >= 0 && bound[tw] && b < r.nvqsub[tw] && s.abits[tw][b] && step_scale(r, s, tw, b, j >> 3) <= ss) {
      S128 dt;
      S64 at;
      qa = qp;
      qt = requant(shl64(tw_y[tw][b][j & 7], AQ_F) - shl64(pred, AQ_F), ss, lo, hi, &dt, &at);
      tq = 1;
      if (jx_more(tw_t, 4, 1)) qp = qt, dist = dt, alt = at;
    }
    // (since format 138 an FFmpeg encode's index as its encoder quantizes the values it makes from
    // the WAV, at the core's scale factor and ABITS (ffenc.inc's transform, its quantize_value()):
    // where the WAV is the encoder's input, the core's every time; taken, sure, where it has been
    // all but always and more often than the audio's, as it is not for the encode's own decodes;
    // else where it has been more often where the two differ, taken with the one next to it toward
    // the audio's as the other (a 16-bit decode's of its encode of a 16-bit WAV, whose ABITS are its
    // again: 445344 bytes to 381290))
    S64 qff = 0, qfa = 0, qfr = 0;
    const S64 qm = qp;
    int hq = 0, hr = 0;
    if (ffe_ok && !r.xpass && bnd && !pm && a > 0 && a <= 26 && r.shuff[ch] == 6 && j < FfEnc::NS) {
      const int ns = s.scale[ch][b][0] & 127, e = FE_SF_INV[ns].e + FE_STEP_INV[a].e - 17;
      if (e >= 1 && e <= 30) {
        const FfSoft qq{fe_mul32(FE_SF_INV[ns].m, FE_STEP_INV[a].m), e};
        qff = fe_quant(ffe->sub[ch][b][j], qq);
        qff = qff < lo ? lo : qff > hi ? hi : qff;
        hq = 1;
        if (ffr_ok) {
          qfa = qff, qfr = fe_quant(ffr->sub[ch][b][j], qq), hr = 1;
          qfr = qfr < lo ? lo : qfr > hi ? hi : qfr;
          if (jx_more(ffr_c, 64, 16)) qff = qfr;
        }
        if (qff_on()) qp = qff, alt = qff + (qff >= 0 ? 1 : -1), dist = (S128)1 << 100;
        else if (qff != qp && jx_more(qff_c, 4, 1)) alt = qff + (qp > qff ? 1 : -1), qp = qff;
        if (hr && qfa != qfr && qp == qff && jx_more(ffr_l, 64, 16)) alt = qff == qfr ? qfa : qfr;
      }
    }
    // (a sample past the WAV's end coded without it: its continuation's index as context)
    const int pe = !NWP && !bnd;
    S64 qc = 0;
    if (pe) {
      S128 dc;
      S64 ac;
      qc = requant(xv - shl64(pred, AQ_F), ss, lo, hi, &dc, &ac);
    }
    // (the audio's with the decoded values' running difference from it added, but for half a step
    // of it (a step is ss / 64 in 2^-AQ_F), where that has been the index more often by 16 (by 0,
    // the short streams 92 bytes bigger, the noise at `3-1.dts`'s start enough to switch; by 16,
    // as they were, the Cymatics stream 1455 bytes smaller): not a twin's sure one)
    const int cq = bnd && dist != (S128)1 << 100;
    S64 qk = 0, xq = xv;
    const S64 qp0 = qp;
    if (cq) {
      S128 dk;
      S64 ak;
      const S64 u = ss >> 7, c = qcar[ch][b], cc = c > u ? c - u : c < -u ? c + u : 0;
      qk = cc ? requant(xv + cc - shl64(pred, AQ_F), ss, lo, hi, &dk, &ak) : qp;
      if (cc && qcn[ch][b][1] > qcn[ch][b][0] + 16) qp = qk, dist = dk, alt = ak, xq = xv + cc;
    }
    // (since format 151, a decoded WAV's: the decoder rounds its subband samples to the LSB, so
    // where the step lies under it the WAV says the rounded value, the index no more (the audio's
    // value less the decoded one spreads the same, 0.05 LSB, whichever of them is the core's): the
    // audio's index is one of those that decode to it, no likelier than the rest. Of those, the one
    // in the place most often the core's (from the one nearest 0, to 7, by how many there are and
    // the value: 0, 1 or more), where it has been the core's more often than the one before it by
    // 16, the second most often the other candidate, nearness 0: `padded.dts`'s 241632 such
    // indexes, most in its first 340 frames, quiet at 1509 kbps, the audio's 75.1% of the time,
    // the place's 78.9%)
    const bool dq = bnd && !x96a && !fx && !tq && !hq && ss_rule() && ss > 0 && ss < ((S64)1 << 22) &&
                    dist != (S128)1 << 100;  // (ss 0, a scale factor at a table's 0s, only in damaged data: divided by below)
    S64 dlo = 0, dhi = -1, dy = 0, dqp = qp;
    int dnc = 0, dyc = 0, dact = 0, dok = 0, dsg = 1, gk = 0;  // (gk: which guess qp is, dpl's hk)
    const S64 dq0 = qp;
    if (dq) {
      // (the decoded value, less the ADPCM prediction: since format 152 from the audio's value with
      // the subband's offset (dv_off), ADPCM subbands too: `padded.dts`'s bottom subband's offset
      // half an LSB in its quiet start, the others' 0, sd 0.05 LSB; its core 0.27% smaller, and
      // ADPCM subbands too without the offset 0.13% bigger. Since format 247 a fit's value where
      // taken (xfit), the offset in it: `dtswavsample14.wav`'s 24-bit decode 0.9% smaller)
      const S64 xd = xfit ? xv : X[ch][b][j] + dv_off[ch][b];
      const S64 dxs = xd - shl64(pred, AQ_F);  // (an ADPCM residual's sign)
      dy = rshift(xd, AQ_F) - pred;
      {
        // (the indexes q whose (q ss + 2^21) >> 22 is dy: from ceil(n0 / ss) to ceil(n1 / ss) - 1)
        const S64 n0 = dy * ((S64)1 << 22) - ((S64)1 << 21), n1 = n0 + ((S64)1 << 22);
        dlo = n0 > 0 ? (n0 + ss - 1) / ss : -((-n0) / ss);
        dhi = (n1 > 0 ? (n1 + ss - 1) / ss : -((-n1) / ss)) - 1;
      }
      dlo = dlo < lo ? lo : dlo, dhi = dhi > hi ? hi : dhi;
      const S64 n = dhi - dlo + 1;
      if (n >= 2) {
        dok = 1, dsg = (pm ? dxs : xq) < 0 ? -1 : 1;
        dnc = (int)(n < 16 ? n - 2 : 14), dyc = dy == 0 ? 0 : dy == 1 || dy == -1 ? 1 : 2;
        const U32* const c = dv_pos[dnc][dyc];
        int k1 = 0, k2 = -1;
        U32 tot = c[0];
        for (int k = 1; k < 8; k++) tot += c[k], k1 = c[k] > c[k1] ? k : k1;
        for (int k = 0; k < 8; k++)
          if (k != k1 && (k2 < 0 || c[k] > c[k2])) k2 = k;
        auto at = [&](int k) -> S64 {  // (the index at place k)
          const S64 q = dy == 0 ? ((pm ? dxs : xq) < 0 ? -k : k) : dy > 0 ? dlo + k : dhi - k;
          return q < dlo ? dlo : q > dhi ? dhi : q;
        };
        dqp = at(k1);
        dact = tot >= 32 && dv_pq[1] > dv_pq[0] + 16;
        if (dact && dqp != qp) {
          const S64 a2 = at(k2);
          alt = a2 != dqp ? a2 : qp;
          if (alt == dqp) alt = dqp + (dqp >= 0 ? 1 : -1);
          qp = dqp, dist = 0, gk = 1;
        }
      } else dhi = -1;
    }
    // (where that isn't taken, the audio's value soft-thresholded toward 0 by c N / R (N the
    // noise's mean square, R the subframe's root mean square), where that has been the index more
    // often than the audio's by 16: c 48, nearness 0 and the audio's the other candidate, the noise
    // not apart from the signal, as where the WAV's rounding loses a quiet one; 1.4, about a
    // Laplacian prior's sqrt(2), the threshold's own nearness and other side, where FFmpeg's
    // encoder is made again, whose 16-bit decodes' noise is their rounding's (FFmpeg's encodes'
    // 16-bit decodes 1083008 bytes to 1073569; nearness 0 there, the f1 encode's 0.6% bigger))
    if (bnd && j == 0 && ss_rule()) {
      double P = 0.0;
      const int ns = 8 * s.nssc;
      for (int k = 0; k < ns; k++) P += (double)X[ch][b][k] * (double)X[ch][b][k];
      dv_r[ch][b] = sqrt(P / (double)ns);
    }
    const int ds = bnd && !pm && !x96a && !fx && !tq && ss_rule() && dist != (S128)1 << 100 &&
                   !dact && dv_n[ch] > 0.0 && dv_r[ch][b] > 0.0;
    S64 dsq = qp;
    const S64 ds0 = qp;
    if (ds) {
      const double lam = (hq ? 1.4 : 48.0) * dv_n[ch] / dv_r[ch][b];
      const double ax = xq < 0 ? -(double)xq : (double)xq;
      const double xs = ax > lam ? (xq < 0 ? -(ax - lam) : ax - lam) : 0.0;
      S128 d2;
      S64 a2;
      dsq = requant((S64)xs, ss, lo, hi, &d2, &a2);
      const U32* const sq = dv_sq[hq ? 1 : 0];
      if (dsq != qp && sq[1] > sq[0] + 16) {
        gk = 2;
        if (hq) alt = a2, dist = d2;
        else alt = ds0, dist = 0;
        qp = dsq;
      }
    }
    // (since format 152, a 16-bit decode's: the audio's value fused with the fit of the subband's
    // decoded values (dv_lw) by their noises (the WAV's at half the mean square learned, the fit's
    // error's), taken where its index has been the core's more often than the one before by 16,
    // nearness 0 and that one the other candidate: the noise of the 16-bit rounding hides the finer
    // steps, the fit, of exact values, much of them; FFmpeg's encodes' 16-bit decodes 1.3% smaller.
    // Since format 154 the fit has the 4 earlier channels' decoded values of the sample in it too
    // (FFmpeg's stereo encode's 16-bit decode 25% smaller, its 5.1 ones' 0.6-1.5%; with those
    // channels' samples either side of it too, or the WAV's next values, bigger again, as at a
    // step of 0.03 or 0.08), and ADPCM subbands too, by the whole value (xq), the prediction
    // taken off the fused one: `open bitrate.dts`'s 16-bit decode 0.15% smaller)
    const int lz = wav->bps == 2 && bnd && !x96a && !fx && !tq && ss_rule() &&
                   dist != (S128)1 << 100 && dv_n[ch] > 0.0;
    S64 lzq = qp;
    const S64 lz0 = qp;
    double lzp = 0.0, lzh[8] = {};
    if (lz) {
      for (int k = 0; k < 4; k++) lzh[k] = yh[ch][b][k];
      for (int k = 0; k < 4; k++) {
        const int c = ch - 1 - k;
        if (c >= r.ch0() && b < r.nvqsub[c] && s.abits[c][b]) lzh[4 + k] = tw_y[c][b][j & 7];
      }
      const double* const w = dv_lw[ch][b];
      for (int k = 0; k < 8; k++) lzp += w[k] * lzh[k];  // (in the core's units)
      const double V = dv_le[ch][b], N = 0.5 * dv_n[ch] / 4294967296.0;
      if (V > 0.0) {
        const double x = (double)xq / 65536.0, xf = (x * V + lzp * N) / (V + N);
        S128 d3;
        S64 a3;
        lzq = requant((S64)(xf * 65536.0) - shl64(pred, AQ_F), ss, lo, hi, &d3, &a3);
        const U32* const q = dv_lq[hq ? 1 : 0];
        if (lzq != qp && q[1] > q[0] + 16) alt = lz0, qp = lzq, dist = 0, gk = 3;
      }
    }
    // (since format 244, a 24-bit decode's where the place coder takes the index up: the index of
    // r16_get()'s analysis of its samples rounded to the 16-bit lattice, clamped into the place
    // coder's interval, taken where it has been the core's more often than the place coder's first
    // candidate by 16 (r16_c's, by the interval's size and how far outside it the index lay),
    // nearness 0 and that candidate the other one; and the place coder's kr. An encoder fed 16-bit
    // PCM analysed those samples where the decode's errors stay under half the 16-bit LSB: than
    // format 243's, dtswavsample14's 24-bit decode 9.5% smaller, dtswavsample16's 3.3% (the index
    // not taken up, 8.2% and 2.0%). Since format 245 an ADPCM subband's by the prediction from
    // r16_get()'s values of the 4 samples before, not the decoder's (the encoder's open loop: its
    // residual the audio's value less the prediction from the audio's values), unless the index by
    // the decoder's prediction has been the core's more often where they differ by 32 (r16_oc); 10,
    // 8 or 6 added to kr where the index lay inside the interval and its value within a 16th, an
    // 8th or a quarter of the step of the rounding boundary; taken where it has been the core's
    // more often than the place coder's first at all; then the second candidate: where taken (or
    // the same), the index across the rounding boundary nearer its value, or where it lay outside
    // the interval the next one in; where not taken, it. And the rest ranked from it outward
    // (dpl_code()'s zc and zs). Than format 244's, dtswavsample14's 24-bit decode 4.2% smaller,
    // dtswavsample16's 0.65%, `padded.dts`'s 0.35%, Fire's 0.41%. Without the open loop the first
    // 3.3% bigger, the next two 0.006% and 0.05% smaller; without the nearness 0.48% and 0.14%
    // bigger, the third the same; without these second candidates 0.30%, 0.12% and 0.38% bigger;
    // without the ranking 0.05%, 0.03% and 0.10%; taken only where more often by 16, as before,
    // 0.11% and 0.19% bigger, `padded.dts` 0.02% smaller, Fire 0.38% bigger. Since format 246 the
    // values at the subband's gain (r16_g), and the open loop's prediction from them rounded to
    // whole units: dtswavsample14's encoder analysed its subbands 0 and 1 about 0.3% quieter, the
    // gain drifting, and rounded its prediction so; and kr by whether the open loop's prediction
    // made the index and lay near its rounding boundary (rpn). Its 24-bit decode 10.1% smaller than
    // format 245's, dtswavsample16's 0.01%, `padded.dts`'s and Fire's the same (without rpn 9.9%,
    // 0.03%, `padded.dts`'s 0.004% bigger; the gain gated by counts decayed by 0.995 and a lead of
    // 1, 9.8%; by a hill climb on the counts of the indexes at a step either side, 8.7%; the gain
    // without the rounding 1.5%, the rounding without the gain 0.9%; the least squares not gated,
    // 9.8%, but dtswavsample16's 0.29% bigger))
    int kr = 0, rn = 0, rk = 0, kol = 0, rzs = 1, rzon = 0, rpn = 0;
    S64 rq = 0, rf = 0, qcl = 0, qol = 0, rgx = 0;  // (rgx, rgs: the value, the open loop's sum)
    S128 rgs = 0;
    if (dq && dok && wav->bps == 3 && bind.up == 1 && !x96a) {
      S128 rd;
      S64 ra;
      r16_qc[ch] = 1;  // (since format 247 r16_rule()'s gate)
      const S64* const rx = r16_get(ch, j);
      const S64 gb = ((S64)1 << 20) + r16_g[b];
      S64 pr = shl64(pred, AQ_F);
      rgx = rx[b];
      const S64 xg = r16_gx(rgx, gb);
      if (pm) {  // (the open loop's prediction, and both its index and the closed loop's)
        for (int k = 0; k < 4; k++) rgs += (S128)r16_get(ch, j - 1 - k)[b] * ADPCM_VB[s.pvq[ch][b]][k];
        const S64 po = r16_gp(rgs, gb);
        S128 d2;
        S64 a2;
        const S64 q1 = requant(xg - pr, ss, lo, hi, &d2, &a2), q2 = requant(xg - po, ss, lo, hi, &d2, &a2);
        kol = 1, qcl = q1 < dlo ? dlo : q1 > dhi ? dhi : q1, qol = q2 < dlo ? dlo : q2 > dhi ? dhi : q2;
        if (r16_oc[0] <= r16_oc[1] + 32) {  // (rpn 2 where its sum lay near its rounding boundary)
          const S128 m = (S128)1 << (33 + AQ_F), f = (rgs * gb + (m >> 1)) & (m - 1);
          pr = po, rpn = 1 + ((f < m - f ? f : m - f) * R16_NT < m);
        }
      }
      const S64 r0 = requant(xg - pr, ss, lo, hi, &rd, &ra), nn = dhi - dlo + 1;
      rq = r0 < dlo ? dlo : r0 > dhi ? dhi : r0;
      const S64 dd = r0 < dlo ? dlo - r0 : r0 - rq;
      rk = dd == 0 ? 0 : dd == 1 ? 1 : 2, rn = nn < 5 ? (int)nn - 2 : 3;
      rf = qp >= dlo && qp <= dhi ? qp : alt >= dlo && alt <= dhi ? alt : qp;  // (dpl_code()'s first)
      kr = 1 + 2 * rk + (rq != rf);
      const S128 st = (S128)ss << AQ_F;  // (the step, in rd's units: rd the distance to the boundary)
      if (rk == 0) kr += rd * 16 < st ? 10 : rd * 8 < st ? 8 : rd * 4 < st ? 6 : 0;
      kr += 13 * rpn;
      if (rq != rf && r16_c[rn][rk][1] > r16_c[rn][rk][0]) alt = rf, qp = rq, dist = 0;
      const S64 rb = ra < dlo ? dlo : ra > dhi ? dhi : ra;  // (requant()'s other: across the boundary)
      if (qp != rq) alt = rq;
      else if (rk == 0) {
        if (rb != rq) alt = rb;
      } else if (nn > 1) alt = rq == dlo ? rq + 1 : rq - 1;
      rzs = rk == 0 ? (rb != rq ? (rb > rq ? 1 : -1) : (rq < dhi ? 1 : -1)) : (rq == dlo ? 1 : -1), rzon = 1;
    }
    // (since format 156, a channel the WAV doesn't bind: its decoded value by a fit of the subband's
    // last values and the 4 earlier channels' of the sample (tw_y); where the indexes have been
    // nearer that fit's index than 0 by a 20th, after NW_WARM samples, the index coded as its
    // residual from that one, ql 1 + the residuals' mean distance in half doublings, m1 and m2 the
    // last two residuals' lengths: without a WAV, `open bitrate.dts` (its two channels nearly the
    // same) 42.6% smaller, the other streams 0.35-6.3%, by format 156's 8-tap NLMS fit (of the
    // last 4). Around its settings, the residual where nearer by any 0.04% bigger in all, by a 10th
    // 0.1%, by a 5th 0.5%; the means by a 32nd 0.02%, by a 16th 0.14%; the earlier channels' values
    // of the sample before in the fit too 0.04%; without nr's mark 0.15%, ql's spread 0.12%, the
    // residuals' lengths 0.02%.
    // Since format 157 the fit by least squares (nw_refit()), of the last NW_NO, the residual
    // toward the fit's own value positive (sg), nr 15 down to 12 as that value lies further from
    // its index, in the residuals' mean distances; 32 samples' warm-up: the 12 streams without
    // their WAVs 13807365 bytes to 13659882 (1.07%; `mid.dtsc` 4.5%, `s.2.dts`'s first 3 MB 2.2%,
    // FATE's 7-frame samples 2.0-3.0%, `Master Audio 7.1.dts` 0.03%). Against it: the NLMS fit of
    // the last 32 at its best step, 0.15, 0.42% bigger; 12 taps 0.10%; refitted every 32 samples
    // 0.04% (every 8, 0.02% smaller); a ridge of 1e-3 0.26%, of 1e-4 0.02%; forgetting by 0.994 or
    // 0.996, 293 or 1345 bytes; the 7 earlier channels, 8 bytes; the spreads against the scale
    // factor, 0.03%; the fit's and an NLMS fit's mixed by their errors 0.03% smaller, twice the
    // work; the residual where nearer by any 2062 bytes bigger, by a 10th 0.08%; the warm-up 128
    // samples, the 7-frame samples 2.4%, 64, 641 bytes; smd's family from the first sample, 389
    // bytes smaller, smp's throughout 3279 bigger.
    // Since format 159 the fit's regressors the 2 nearest earlier channels' either side of the
    // sample too (where in its 8: their blocks are whole before it), refitted every 32 samples,
    // and the residual by a family of its own, smn (code_index_nw(), smp's or smd's before), tuned
    // on 9 streams' no-WAV dumps: the 12 streams 0.63% smaller with the LFE's fit (model.inc),
    // FATE's 7-frame samples 0.5-1.5% bigger. Of that the regressors 0.16%, as fast; refitted every
    // 16 instead, 0.21%, for 8% more instructions. The 4 earlier channels' either side, or 2 either
    // side, no smaller; the nearest's either side in place of the third and fourth's of the sample,
    // 0.007% smaller only; 12 of the subband's past in place of 4 of its 16, 0.11%; the 2 nearest's
    // values less their fit's too, 0.08% smaller still, for 28 regressors; smn untuned, 0.03% bigger)
    // Since format 160 each decision of the residual's with the probability a logistic distribution
    // about the fit's value, of scale NW_LS of the spread, gives it within lo..hi, as smn's outside
    // prediction (code_index_nw(): alone it codes `mid.dtsc`'s residuals 0.9% smaller than smn,
    // `96-24.dts`'s as small; a 50/50 mix of the two 0.6-0.8% smaller still); the spreads following
    // the subband's step where it changes, by the ratio of the step over the root of its scale
    // factor (the ABITS' share whole, the scale factor's half, since format 184 its 3/8: nw_qr); smn's
    // nl the fit's value against the spread, in half doublings, pk whether the nearest earlier
    // channel has no values
    // here; smn retuned: the 12 streams 13384188 bytes to 13338083 (0.34%: `mid.dtsc` 1.13%,
    // `96-24.dts` 0.66%, `master audio 7.1 24bit` 0.60%, `s.2.dts`'s first 3 MB 0.47%, the others
    // 0.08-0.31%; FATE's 7-frame samples 1.3-2.9% bigger), of which the outside prediction 0.18%,
    // nl and pk 0.05%, the spreads 0.08%, the retune 0.04%. Against it: the outside prediction's
    // scale 0.72 or 0.85 of the spread, 570 and 2113 bytes bigger, a Laplace distribution's (best
    // at 1.0) 0.6% bigger than the logistic's alone on `mid.dtsc`, the scale by the last residuals
    // too, no smaller; the spreads by the ABITS' share alone 0.04% bigger, by the step whole the 12
    // streams 784 bytes bigger (`open bitrate.dts` 0.45%, the others 0.10% smaller), the scale
    // factor's power 0.4 rather than a half 1424 bytes bigger, 0.65 363 smaller (pow() isn't the
    // same on every machine, a square root is: the logistic's scale 0.72 there), rescaled only
    // after the warm-up the same, the ratio held within 1/4..4 301 bytes bigger (the 7-frame
    // samples 0.4-1.2% smaller, the rest bigger; their means from a plain mean for the first 64, no
    // smaller); their means by 1/32 or 1/128 a sample, 0.01-0.02% bigger; the sample's place in its
    // 8 as a context, 228 bytes bigger; the samples the fit doesn't serve (`3-1.dts`'s are mostly
    // such: noise, the fit no nearer than 0) through smn with the indexes' spread, 2322 bytes
    // smaller with FATE's 7-frame samples 2.8-5.6% bigger, through their own family with the
    // logistic's probabilities about 0 or about the fit's value, `3-1.dts` 0.02% or 0.07% smaller
    // only.
    // Since format 168, in the subbands under NW_BL (4), a long fit beside that one: 40 more of the
    // subband's past, to the 56th value before (NW_NG regressors, 64 then), the short fit the first 24
    // of its sums, the two by one Cholesky (nw_refit()); its value taken where the mean square of
    // its errors has been under NW_LT (0.95) of the short one's, each sample a 64th of them: 9
    // streams without their WAVs 10539100 bytes to 10497784 (0.39%: `96-24.dts` 0.81%, `mid.dtsc`
    // 0.75%, `3-1.dts` 0.73%, open bitrate 0.40%, `s.2.dts`'s first 3 MB 0.29%, the rest 0.004-0.12%),
    // for 10.8% more instructions (`mid.dtsc`). Against it: a single fit of 8 or 16 more of the past,
    // 0.01%, the DTS CD sample 0.33% and 0.63% bigger; the long fit in every subband, 8, 16 or 24
    // more, 0.16%, 0.30% and 0.35% (24: 29.7% more instructions), 40 more under 8 subbands 0.40%
    // (20.1%), under 2 0.36%, 48 more under 4 0.39%; with 16 more in every subband, taken where
    // nearer at all, its errors a 32nd a sample, 0.26% (a 16th 0.25%, a 64th 0.27%), at 0.97 of
    // the short one's 0.28%, at 0.90 and a 64th 0.28%, the two mixed by their errors (inverse)
    // 0.25%; with 40 more under 8, the long one refitted every 64 samples 0.37%, both forgetting by
    // 0.996 the same, 0.997 0.36%.
    // Since format 169 the fit's errors cascaded: an NLMS fit of its last 32 (NWC_K), in steps, each
    // step 0.02 of their power (NWC_MU), and of what that leaves a least squares fit by the 2 nearest
    // earlier channels' errors and values of the sample, forgetting by 0.88 a sample, its ridge 0.04
    // of its mean diagonal (nwc_solve()); the fit's value alone, with the NLMS fit's or with both,
    // whichever's errors have the least mean square, each sample a 64th of it; the NLMS fit stepped
    // by the error with both where that has been the less, else by its own: 9 streams without their
    // WAVs 10497257 bytes to 10427485 (0.66%: `Fire__VooDoo_Studio_30_sec.wav` 2.17%, `mid.dtsc`
    // 0.58%, `96-24.dts` 0.41%, `dts_es.dts` 0.10%, `s.2.dts`'s first 3 MB 0.06%, the rest
    // 0.02-0.04%; FATE's 7-frame XCH sample 37 bytes bigger, 1.4%). Against it: the NLMS fit alone,
    // 0.15% (16 or 64 taps at their best steps 0.13%; with 4 or 8 of the fit's own regressors too
    // 0.10% and 0.09%, those alone 0.003% bigger; by the error's sign 0.11%); the 4 earlier channels'
    // errors in it at their own step, 0.1, 0.34%; by least squares forgetting by 0.9 0.55%, by 0.95
    // 0.52%, by 0.98 0.40%, by 0.8 0.50%; their values too, 8 by 8, 0.59% (the 4's or the 8's by
    // their errors 0.60%, each input's ridge of its own diagonal 0.57%); the 2 nearest's errors
    // either side of the sample too 0.42%; both parts taken or neither 0.62%; the NLMS fit stepped by
    // its own error 0.63%, by both's 0.65%; a warm-up of 16 or 32 samples, or the fit's errors at
    // 0.98, no smaller; the earlier channels' errors as the fit's own regressors 0.03%; the subband
    // below's values of the 8 there 0.06% bigger.
    // Since format 170 the fits refitted every 16 samples (NW_K, 32 before), forgetting by 0.9985 a
    // sample (NW_LAM, 0.995 before), those of the subbands under NW_BL by 0.9965 (NW_LAML), the
    // cascade's mean squares a 128th a sample, the logistic's scale 0.75 of the spread (NW_LS, 0.6
    // before): with the cascade to follow what moves fast, the fits want a longer memory than they
    // did. 9 streams without their WAVs 10427485 bytes to 10403585 (0.23%:
    // `Fire__VooDoo_Studio_30_sec.wav` 0.54%, `s.2.dts`'s first 3 MB 0.35%, `mid.dtsc` 0.28%,
    // `Master Audio 5.0 96khz.dts` 0.23%, `dts_es.dts` 0.11%, `3-1.dts` 0.09%, open bitrate 0.08%;
    // `96-24.dts` 0.10% bigger, FATE's 7-frame XCH sample 19 bytes), for 15.5% more instructions on
    // that sample, 8.8% on `mid.dtsc`. Against it, on the 9: refitted every 32 as before 0.20%
    // smaller, every 8 0.25% for 45% more instructions on the XCH sample (`dtswavsample16.wav` 0.17%
    // smaller, by every 16 0.11%, by every 32 0.01%), the short fits every 8 and the long ones every
    // 32 0.22% (12% more); between refits, every 1-8 samples, a step by the last refit's factor, w +=
    // (L L')^-1 (c - (R + d I) w), 0.6-2.2% bigger (it overshoots where a new sample lies along what
    // the fit has seen little of; the exact update costs what the refit does). With refits every
    // 32: both fits forgetting by 0.997, 0.10% smaller, by 0.998 0.12% (`96-24.dts` 0.20% bigger), by
    // 0.999 0.02%, by 0.993 0.13% bigger; at 0.997 the subbands under NW_BL's by 0.996 0.11%, by 0.998
    // 0.07%; at 0.995 refitted every 16 0.05%, the long fit alone so 0.02%; the cascade's forgetting
    // 0.85 or 0.92, its ridge 0.02, 0.03 or 0.08, its step 0.01, 0.015, 0.03 or 0.04, its mean
    // squares a 256th, none 0.002% smaller; the fits' ridge 1e-6 or 1e-4, 0.01% bigger, their switch
    // (NW_TH) 0.90 or 0.98, 0.005% and 0.007% bigger. With refits every 8: the logistic's scale 0.7,
    // 0.002% bigger, 0.75 but in the contexts of the values the fit doesn't serve 0.6 (zsc's, as it
    // was), 0.005%; the spread a 32nd a sample, 0.02% smaller, but FFmpeg's `f4.dts` 1.7% bigger and
    // `e16.dts` 0.5%, a 48th at 0.7 0.01% smaller, `f4.dts` 0.4% bigger.
    // Since format 171 the cascade's two parts blended, in the subbands under NW_BL with the other
    // fit's value less the one taken (nwb_x()), by a least squares fit of the fit's error on the
    // three, forgetting by 0.998 a sample (NWB_LAM), its ridge 0.01 of its mean diagonal
    // (nwb_solve()): a fourth choice, after the warm-up where the mean square of its errors has been
    // the least (a 128th a sample, as the others'). 9 streams without their WAVs 10403585 bytes to
    // 10398604 (0.05%: `96-24.dts` 0.10%, `mid.dtsc` 0.09%, `Fire__VooDoo_Studio_30_sec.wav`
    // 0.06%, `s.2.dts`'s first 3 MB 0.04%, `Master Audio 5.0 96khz.dts` 0.05%, the rest 0.015-0.035%;
    // FATE's 7-frame XCH sample 2 bytes bigger). Against it: the blend of the two parts in the
    // gate's place, forgetting by 0.998, 0.015% smaller, by 0.995 0.011%, by 0.999 0.002% bigger,
    // by 0.99 0.013%, by 0.97 0.13%; the fit's own value among its inputs, the blend the whole
    // prediction, 0.52% bigger; as a fourth choice with the two parts alone 0.031% smaller; with the
    // subband below's error of the sample too, 0.041%; forgetting by 0.9985 or 0.999, its ridge
    // 0.003 or 0.03, the same; for the third outside those subbands, the fit's value by its weights
    // before the last refit, less its value, 0.002% smaller than with none, a 16-tap NLMS fit's of
    // the last 16 values (each step 0.1 or 0.03 of their power), 0.04-0.05% bigger. (The fits'
    // Cholesky by rows, each entry less a dot product of whole 4s, nw_dot(): the same output, 6.3%
    // fewer instructions on the XCH sample without its WAV, but 7% slower on `mid.dtsc` and 14% on
    // the XCH sample, the dot products' sums waiting on each other.)
    // Since format 171 too each sample in the fits' sums weighed by 1 / (s^2 + NW_WG e^2) as well
    // (s the spread, nw_bb, e the fit's error, in steps): with the blend, 10398604 bytes to 10342716
    // (0.54%: `Fire__VooDoo_Studio_30_sec.wav` 1.99%, the XCH sample 1.8%, `96-24.dts` 0.29%,
    // `dts_es.dtsc` 0.09%, `s.2.dts`'s first 3 MB 0.05%, `mid.dtsc` 0.03%; `open_bitrate.dts`
    // 0.03% and `3-1.dts` 0.014% bigger). Against it: by 1 / s^2 alone 0.34% smaller (`mid.dtsc`
    // 0.34% bigger, `s.2.dts`'s 0.15%), by 1 / s 0.29%, by 1 / (1 + e^2 / 10) 0.10%; NW_WG 0.1,
    // 0.15, 0.5, 1 or 2 0.53%, 0.54%, 0.52%, 0.49%, 0.42%; s^2.5 for s^2 the same, s^1.5 0.45%; a
    // floor of 0.1 or 0.5 added 0.54% and 0.52%; for s^2 the mean square of the fit's own errors, a
    // 64th, 16th or 8th a sample, 0.35%, 0.48%, 0.52%; the error term left out in the warm-up, FATE's
    // short samples 1.9% smaller but FFmpeg's `f2.dts` 2.7% bigger, `f1c.dts`'s packing 3.6%; the
    // cascade's least squares sums weighed alike too 0.003% smaller, the blend's 0.026% bigger, the
    // NLMS fit's steps by s^2 / (s^2 + NW_WG e^2) 0.012% bigger (by its root 0.004%).
    // Since format 171 too the four choices by the means of e^2 / (e^2 + NWC_GS s^2), a 256th a
    // sample (NWC_GR), the NLMS fit stepping by 0.08 of the power (0.02 before), the least squares
    // part forgetting by 0.85 (0.88), its ridge 0.02 (0.04): with the weights and the blend,
    // 10342716 bytes to 10333421 (0.09%: `Fire__VooDoo_Studio_30_sec.wav` 0.17%, `open_bitrate.dts`
    // 0.14%, `mid.dtsc` 0.10%, `96-24.dts` 0.08%, `3-1.dts` 0.05%; `dts_es.dtsc` 17 bytes bigger,
    // `s.2.dts`'s first 3 MB 30). Against it: the three constants alone 0.03% smaller (the step 0.04
    // or 0.1, 0.026% and 0.030%; forgetting by 0.82 or 0.91, or the ridge 0.01 or 0.08, all less);
    // the choices by the mean of log(1 + e^2 / (c s^2)) at a 128th, c 1, 4, 16 or 64, 0.039%,
    // 0.044%, 0.044% and 0.042% smaller without those, with them and at a 256th 0.088% at 4; by e^2
    // / s^2, 0.060%; NWC_GS 4, 8 or 32 0.087%, 0.090%, 0.088%; a 64th, a 128th, a 512th a sample (by
    // the log, at 4) 0.056%, 0.082%, 0.086%; the two fits' switch measured alike too, 0.002% smaller
    // Since format 172 the spread a blend of the residuals' mean distances a 64th a sample (as it
    // was, nw_bs) and an NW_BF-th (nw_bf), (1 - w) nw_bs + w nw_bf, w the channel's (nw_bw), from 0
    // within 0..1, by NW_BE of the gradient of the residual's log-loss under the logistic a sample
    // (the update's), the blend the logistic's scale and the fits' weights' (and the cascade's
    // measures'), the slow one what the fit's use (nwr) and smn's contexts go by: with the long
    // fit's errors below, on 9 no-WAV streams 10333421 bytes to 10312315 (0.204%:
    // `Fire__VooDoo_Studio_30_sec.wav` 0.66%, its weights near 1, `96-24.dts` 0.19%, `mid.dtsc`
    // 0.11%, its weights near 0, `open_bitrate.dts` and `Master_Audio_5.0_96khz.dts` 0.05%,
    // `dts_es.dtsc` 0.03%, `s2h.dtsc` 0.015%, the XCH sample 6 bytes; `3-1.dts` 0.010% bigger).
    // Against it: the blend in every place of the spread, the fit's use and the contexts too, 0.195%,
    // but FFmpeg's `f4.dts` 1.03% bigger (by the use alone), the logistic's scale alone 0.09% on it
    // (0.24% with the weights), with the contexts too 0.202%; the fast spread alone in its place, a
    // 16th a sample, 0.109% smaller (Fire 0.43%, but `s2h.dtsc` 0.07%, `dts_es.dtsc` 0.09%,
    // `mid.dtsc` 0.03% bigger), from subband 8 or 16 up 0.042% and 0.009%; one weight for the
    // stream (steps of 0.002), the fast one a 16th 0.155%, an 8th 0.182%, from 0.25 0.183%, by
    // three groups of subbands 0.178%, each subband's (0.005) 0.180% (the XCH sample 23-86 bytes
    // bigger); the channel's, the fast one an 11th or 6th 0.183% and 0.191% (the 8th 0.195%), steps
    // of 0.003, 0.008 or 0.012 0.191%, 0.199%, 0.201% (the XCH sample to 87 bytes bigger), the slow
    // one a 96th or 128th 0.198% and 0.196% (these with the blend in every place).
    // Since format 172 too the long fit's 4 oldest values, the 53rd to 56th before, the 4 earlier
    // channels' fit errors of the sample (NW_NE): 0.022% smaller still (`96-24.dts` 0.14%,
    // `mid.dtsc` 0.10%; `3-1.dts` 0.011% bigger), the fit's size the same. Against it: as 4 more of
    // the long fit's 0.028% (2.4% more instructions), of both fits' 0.040% (the XCH sample 3.9%
    // bigger, 2-3% more instructions), in the short fit's place of the 2 nearest's either side
    // 0.24% bigger (`96-24.dts` 1.0%); in the cascade's least squares fit (the 4 errors and 2 or 4
    // values) 0.001-0.002% bigger, its sums forgetting too fast for them; among the blend's inputs
    // 0.023-0.026% bigger (Fire 0.2%), with a ridge of each one's own diagonal 0.008-0.020%.
    // (Offline, on format 170's `mid.dtsc`: the surround channels' errors 2.6-5.2% less in RMS by a
    // fit on the four earlier channels' errors, 1.5-2.9% by the 2 nearest's; the subband below's
    // values and errors, at the sample and either side, nothing.)
    // Since format 185 the cascade's least squares part two fits of the same, forgetting by 0.9 and
    // by 0.97 a sample (NWC_LAM, NWC_LAM2), the one whose errors' mean (format 171's measure, a
    // 256th a sample) has been the less taken (ncs); the blend two as well, forgetting by 0.997 and
    // by 0.98 (NWB_LAM, NWB_LAM2), the faster's taken where its mean is under 0.99 of the other's
    // (NWB_K: by the raw least, `padded.dts` and `open_bitrate.dtsc` 850 and 540 bytes bigger on the
    // switch's noise); with the no-WAV model's older constants retuned (NWC_MU 0.1, NW_LAML 0.996,
    // NW_WG 0.15, NW_BF 6, NW_BE 0.008, NW_LCE 0.004, NW_LCL 0.65, NW_LCH 1.0, NWB_LAM 0.997). What
    // an earlier channel's error says of this one's holds a few samples in some streams (Fire's, by
    // one fit at 0.94 12.6 KB bigger) and some tens in others (`dtswavsample16.wav`'s, 43 KB smaller).
    // Since format 186 the NLMS part five fits of the same, stepping by NWC_MU (0.1) and by 0.25,
    // 0.03, 0.01 and 0.003 of the power (nwc_mux()), each by its own error, the part's value theirs
    // weighed by (m / m_i)^NWC_P (32), m_i a fit's errors' mean and m the least of them, its errors'
    // mean the weighed value's (MS_OC); and the four choices, where the least was taken, weighed
    // so too, by NWC_PT (64): without their WAVs the 55 streams 104187 bytes smaller (0.086%:
    // `dtswavsample16.wav` 47030, `chs/n.dtsc` 7835, `chs/m.dtsc` 7782; FFmpeg's `f4.dts` 1953
    // bigger, `e16.dts` 1071, FATE's short samples 2-59), `s.2.dts`'s core 20172. Against format 185:
    // one more fit, the less of the two means taken, at 0.25 or 0.03, 29006 and 9946 smaller; two
    // more 34898-37795, three (0.25, 0.03, 0.01) 43921; those three weighed by 1 / m_i^P, P 4, 8, 16
    // or 32, 45082, 53828, 61538 and 63973, with 0.003 too (16) 67099; the choices weighed too, by
    // 1 / m_k^4 or ^16 28057 and 90159, by (m / m_k)^32, ^64 or ^128 102748, 98689 and 89736. Tried
    // and dropped: the least squares part's two fits and the two blends weighed so too, 107068 and
    // 108748 smaller but the core 1763 and 3411 bigger; the choices by the least in the warm-up, the
    // same within 7 bytes; a fast fit of the subband's last 8 values (forgetting by 0.98) among the
    // blend's inputs, 4341 bigger; the long fit in subband 4 too, 15250 smaller still (10618 of it
    // `dtswavsample16.wav`'s) for 2.8% more instructions.
    // Since format 187, where the stream's scale factors keep to their rule (nw_rule(): format 162's
    // gate, the RMS rule's, or format 164's, the louder 8's), the long and short fits' values weighed
    // by their errors' mean squares, (m / m_i)^NW_SWP (4), and the fit's value shrunk and as it is by
    // their mean distances, (m / m_i)^NW_SSP (8), where the one whose was the less was taken; the
    // logistic's scale the root of the spread's square plus the cascade's four choices' variance
    // about their weighed value and, under NW_BL, the two fits', each times a weight of the
    // channel's learned as the spread's blend is (nw_hl, nw_hd); and the NLMS fits' steps by s /
    // sqrt(s^2 + NWC_RK e^2) (0.05), as the fits' samples are weighed: without their WAVs the 55
    // streams 84282 bytes smaller (0.069%: `dtswavsample16.wav` 47913, `chs/m.dtsc` 6566,
    // `lfe/l0.dtsc` 5176, `chs/n.dtsc` 4776; FFmpeg's `e16.dts` 851 bigger, `e_32000.dts` 185, `f3.dts`
    // 142, `e_44100.dts` 126, FATE's short samples 5-28 each but 48 smaller in all), `s.2.dts`'s
    // core 11839. Against format 186, each alone: the fits weighed everywhere, at P 1, 2, 4, 8 or 16,
    // 10206, 17807, 21209, 18954 and 14073 smaller (the core 1095 bigger to 4924 smaller); the
    // choices' variance in the scale's square 14167, added to it as their spread 13621 (the NLMS fits'
    // spread too 15372; the earlier channel's surprise 19561 but the core 1087 bigger); the robust
    // steps at NWC_RK 0.02, 0.05, 0.15 or 0.5, 13097, 21505, 17592 and 2213 (the core 4 smaller to
    // 2664 bigger); the shrink weighed everywhere, at 4, 16, 32 or 64, 6190, 15750, 15598 and 12965,
    // FFmpeg's encodes 18009, 8441, 4642 and 2355 bytes bigger (their parts' peaks keep to the peak
    // rule, nw_rule() false). Together, ungated (the shrink at 16) 73197 smaller, FFmpeg's encodes
    // 10686 bigger; behind the gate, the shrink at 32, 76898; the fits too 78728 (FFmpeg's encodes
    // 657 bigger); their variance too 79640, the shrink at 16 or 8 83322 and 84282. Tried and
    // dropped: the shrink soft or hard per channel by their running mean distances, 2340 less smaller,
    // the fits so too, 4942 less (the core 3330 bigger); the robust steps only after the warm-up (the
    // short samples 273 smaller, the rest 3337 bigger) or behind the gate too (930 bigger, FFmpeg's
    // encodes 638 smaller); the blend's third input by the hard choice, 567 bigger; a second short
    // fit forgetting faster, 18387 smaller but the core 17492 bigger; the cascade's two least squares
    // fits and its two blends weighed so too, 19998 bigger and 6048 smaller (the core 4687 and 3624
    // bigger).
    // Since format 188 the long fit in the subbands under NW_BL 8 (4 before), those from NW_BS (4)
    // up forgetting by NW_LAM (0.9985) as the short fits do, not NW_LAML, and refitted every other
    // NW_K samples (between, the short one from its sums' first NW_NS rows alone: the same values);
    // where the stream's scale factors keep to their rule (nrl) the cascade's four choices weighed
    // by (m / m_k)^(NWC_PT / 2), 32 (64 elsewhere, as before); NW_HE 0.008 (0.004); and, where nrl,
    // the logistic's scale's square plus nw_hz times the spread's square times z^2 - 1, z the same
    // channel's subband below's surprise at the sample (its residual's distance over its spread
    // there, its 8 coded before: nw_z), the sum a quarter of the spread's square at least, nw_hz
    // learned as nw_hl is: what moves a subband's values far from their fit moves its neighbour's
    // at the same moment (an onset spreads over the bank's bands). Without their WAVs the 55
    // streams 69580 bytes smaller (0.057%: `dtswavsample16.wav` 36280, `lfe/l0.dtsc` 7757,
    // `chs/n.dtsc` 6742, `pc/p1.dtsc` 5632, `chs/m.dtsc` 3312; 24 bigger, 918 in all: FFmpeg's
    // `f4.dts` and its packing 156 each, FATE's short samples 1-23 each), `s.2.dts`'s core 17710.
    // Against format 187, each alone: the long fit to subband 4, 5 or 7, 17289, 27622 and 44874
    // smaller (the core 1455, 2873 and 4314), to 5 and 7 for 4.1% and 8.2% more instructions; the
    // choices' power halved where nrl 9060 (everywhere 4083; doubled 12524 bigger); NW_HE 0.008 716
    // (0.002 761 bigger); the surprise 22584 (the core 7326) but FFmpeg's encodes 2414 bigger. With
    // the long fit to subband 7, the halved power and NW_HE, 55322 (the core 5264); the long fit
    // forgetting by NW_LAM from subband 4 up 54017 (13432), by 0.9975 59926 (11310); refitted
    // every other NW_K from 4 up 53482 (5556) for 5.4% more instructions, not 8.1%, everywhere
    // 37810 (5721, 2.6%); the surprise too 68978 (9352; FFmpeg's encodes 2766 bigger), behind the
    // gate 71883 (9463; FFmpeg's 137), one-sided (z > 1 alone) 69687 (10431); ungated with the
    // slower forgetting 68541 (17599); all of it 69580 (17710). Tried and dropped: a second
    // surprise term with a weight of its own, the subband below's either side of the sample 2096
    // smaller, the one two below's 200 bigger, the earlier channel's 2740 smaller, but the core
    // 1041, 2475 and 6098 bigger; the surprise's one-sided part too 15023 bigger; the earlier
    // channel's surprise alone 7364-14200 smaller but the core 1962-2255 bigger; the NLMS fits'
    // power doubled outside the gate 6736 smaller but `sur/s.dts` 3345 bigger; NWC_P 16 or 64,
    // NW_SWP 2 or 8, NW_SSP 4, NW_HL 2 or 8, NWC_RK 0.03 or 0.08, 16-8399 bigger.
    // Since format 189 the long fit in the subbands under NW_BL 14 (8 before), from NW_B4 (8) up
    // refitted every 4th NW_K samples (from NW_BS to it every other, as before); nw_hz learned at
    // NW_HZ 0.001, not NW_HE's 0.008; and, where nrl, the logistic's scale's square plus nw_hc times
    // the spread's square times z^2 - 1 too, z the channel before's surprise in the subband at the
    // sample (its 8 coded before, where the fit coded them: nw_z), nw_hc learned as nw_hz: what
    // moves one channel's values far from their fit moves the next one's at the same moment.
    // Without their WAVs the 55 streams 58976 bytes smaller (0.049%: `dtswavsample16.wav` 21508,
    // `lfe/l0.dtsc` 7424, `pc/p1.dtsc` 6249, `chs/n.dtsc` 5968, `chs/m.dtsc` 2501; 13 bigger, 397 in
    // all: FFmpeg's 32 kHz encode `e_32000.dts` 293, the others 1-20 each), `s.2.dts`'s core 19683.
    // Against format 188, each alone: the long fit to subband 9, 11, 13 or 15 refitted every 4th
    // NW_K from subband 4 up (to 9 every other) 12681, 21175, 29607 and 33060 smaller (the core
    // 5506, 9887, 14513 and 18360) for 2.6%, 2.5%, 4.5% and 6.4% more instructions; to 11 every
    // other NW_K 24984 (10191) for 5.1%, every 4th from 8 up 24108 (10049) for 3.9%; nw_hz at 0.004,
    // 0.002, 0.001, 0.0005 or 0.00025 7857, 11286, 12323, 12057 and 11292 smaller (the core 2976,
    // 4584, 5392, 5745 and 5863), at 0.016 15306 bigger, at 0 (the term off) 17055 bigger. With
    // nw_hz at 0.001: the channel before's surprise 14482 smaller still (the core 332 bigger), the
    // same subband's at the sample before 1238 (213 bigger); NW_HE 0.016 or 0.004 550 smaller and
    // 418 bigger. All of it 58976 (19683); every 4th NW_K from subband 4 up 56197 (19519, FFmpeg's
    // 32 kHz encode 433 bigger) for 1.3% fewer instructions. Tried and dropped: nw_hz by 2 or 3
    // groups of subbands 3118 and 4895 bigger; forgetting from subband 8 up by 0.999 (to 11) 3919
    // bigger (the core 211 smaller); the cascade's least squares part by the subband below's fit
    // error 119837 bigger (the core 7377); the scale's floor an eighth or a half of the spread's
    // square 526 smaller and 949 bigger. nw_chol()'s blocks row by row and nw_add()'s sums 4 rows
    // at once (the same values): 4.8% fewer instructions without the WAV.
    // Since format 190 the long fit in the subbands under NW_BL 16 (14 before); where nrl, the
    // logistic's scale's square plus nw_h3 times the spread's square times z^2 - 1 too, z the
    // channel two before's surprise in the subband at the sample, nw_h3 learned as nw_hc; and the
    // HF VQ indexes' mixture with the entries near the subband's last vector, near the subband
    // below's in the channel's subframe and near the subband above's last one too (hv_row()'s at
    // HV_B0 and HV_B1). Without their WAVs the 55 streams 12781 bytes smaller (0.0105%:
    // `dtswavsample16.wav` 4100, `lfe/l0.dtsc` 2719, `sil/v.dtsc` 2209, `pc/p1.dtsc` 1449,
    // `chs/n.dtsc` 1348, `sil/t.dtsc` 1076; 18 bigger, 3506 in all: `sur/s.dts` 3325, the others
    // 1-33 each), `s.2.dts`'s core 3633. Against format 189, each alone: the long fit to subband 15
    // 3089 smaller (the core 3823), the channel two before's surprise 4371 (the core 297 bigger).
    // With the two, the HF VQ guesses: the subband's last vector's 3384 smaller (the core 3 bigger),
    // the subband below's 2744 (86 smaller), both 4538 (78), with the subband above's last one's
    // too 5275 (117). Tried and dropped: in both fits the encoder's ADPCM prediction of the sample
    // in place of the 16th value back, 2693 bigger; the fits' samples weighed by the scale with the
    // surprises 4347 bigger, the cascade's steps so too 13439; the channel before's surprise by the
    // mean of z^2 over its subbands either side too 1885 bigger (the core 1287 smaller), over its
    // samples either side 3530, over both 1412; NW_WG 0.1 or 0.2, NW_LCE 0.003 or 0.006, NW_BE
    // 0.005 or 0.012, NW_HL 8, 754 smaller to 2855 bigger (the core 641 smaller to 1215 bigger).
    // With the long fit to 15 and the third surprise: the terms by z^2 less their channel's running
    // mean of it, or by |z| less its mean, 4802 and 11266 bigger; the channel three before's
    // surprise 542 smaller (the core 305 bigger), the channel before's subbands either side as a
    // term of their own 713 (78). code_index_nw()'s pieces' tails from each side's first piece on,
    // the piece holding 0 from where they end; nw_bud()'s roots and the chi-square's arguments 4 at
    // a time in the AVX2 build (the same values): 2.0% fewer instructions without the WAV.
    // Since format 191 the scale factors' logistic's scale SFL_SA + SFL_SB times the fit's mean
    // distance, at least SFL_S0 (SFL_S times it before), the transients' second's too; and the HF
    // VQ indexes' mixture with each guess again by the entries the subframe decodes, where those
    // are fewer than the 32, with how often each entry has been the index in the channel's subband
    // (hv_tc) and lately so (hv_tf, halved at 2^HV_CF), the other trees halved at 2^HV_CS (2^28
    // before), and its weights the channel's, each a step HV_ETA (1/32 before). Without their WAVs
    // the 55 streams 36494 bytes smaller (0.0300%: `chs/n.dtsc` 6208, `lfe/l0.dtsc` 5527,
    // `chs/m.dtsc` 5132, `sil/v.dtsc` 4310, `sil/t.dtsc` 3723, `dtswavsample16.wav` 2940,
    // `pc/p1.dtsc` 2460; 6 bigger, 1 each: FATE's short XCH and XLL samples), `s.2.dts`'s core
    // 3579. Against format 190, each alone: the scale 0.3 + 0.55 times the mean 4848 smaller (the
    // core 1258), the transients' second's so too 5253 (1267); 0.2 + 0.6, 0.4 + 0.5, 0.5 + 0.45 or
    // 0.6 + 0.4 times it 4387, 5758, 5902 and 5691 (the core 1194, 1227, 1114 and 936; `pc/p1.dtsc`
    // 94 and 199 bigger at the last two); the guesses by the decoded entries in place of the 32 518
    // bigger (the core 1342 smaller), with an entry whose decoded ones are an earlier entry's as
    // far as can be 776 smaller (1672), both kinds of guess 2320 (1494). With the scale at 0.3 +
    // 0.55 and both kinds, the weights the channel's 9020 smaller still (the core 361). With the
    // scale at 0.4 + 0.5, both kinds and the channel's weights, their step 1/64, 1/16, 1/11.3 or
    // 1/8 13614, 19135, 19610 and 19716 smaller in all (the core 2946, 3089, 3025 and 2903), at
    // 1/32 by channel and subband 16057 (3103); at 1/16 the trees halved at 2^20 19213 (3121),
    // hv_tc too 26383 (3125); at 1/11 with hv_tc, the trees halved at 2^20, 2^18, 2^16 or 2^14
    // 27026, 28628, 33245 and 31548 (the core 3103, 3348, 3491 and 668); with hv_tf at 2^12 too,
    // the others at 2^20, 2^18, 2^17 or 2^16 32861, 33845, 35134 and 36494 (the core 3792, 3833,
    // 3778 and 3579), hv_tf at 2^14 or 2^11 (the others at 2^20 and 2^18) 30097 and 32109 (3528 and
    // 3566). Tried and dropped: the first scale factors' scale by a calibration of the mean
    // distance (by its quarter binade, each bucket's running mean distance) 3514 smaller (the core
    // 538); the LFE's logistic's scale LFN_K 0.75 (0.6), with the scale at 0.3 + 0.55, the same in
    // all. Measured offline and left: the indexes' logistic's scale and centre, by buckets of
    // either, within 0.02% of their calibration; `s.2.dts`'s HF VQ vectors from the ones before
    // them and the earlier channels' by least squares, 0.29 dB of prediction gain. For 0.6% more
    // instructions without the WAV (FATE's 7-frame XCH sample 5.9%) and there up to 17 MB more
    // memory, the second rows' (16 KB a vector seen; `mid.dtsc` 25.7 MB to 38.8 at the peak).
    // Since format 192 a subband under NW_BL is by the short fit alone for its first NW_LS0 values
    // (128, 8 frames' worth), the long fit after them, started from the short one's sums and fit as
    // if its other regressors had been 0 before (nw_lstart()); and the fit's error cascade only
    // after the subband's first NW_CS0 values (128), its rings kept before (nw_sc counts the
    // values): the 7-frame samples (112 values a subband) go by the short fit alone. Without their
    // WAVs the 55 streams 5629 bytes smaller (0.0046%: `ffe/f2.dts` 1452, `ffe/f4.dts` and its
    // 16-bit word copy 769 each, the short samples 1.1-5.1% each, 29-262 bytes; 17 bigger, 889 in
    // all: `Fire__VooDoo_Studio_30_sec.wav` and its two copies 159-162 each, `ff16src/e16.dts` 126,
    // the others 1-69 each), `s.2.dts`'s core 47 bigger. Against format 191, each alone: the long
    // fit after the stream's first 4, 8 or 16 frames (the cascade from the start) 8669, 7236 and
    // 7157 smaller (the core 75, 42 and 12 smaller), after its first 8 with the cascade after them
    // too 4743 (the core 47 bigger); by the subband's values, the long fit after the first 128 with
    // the cascade after the first 64 6943 (the core 11 bigger), but slower on the short samples.
    // Tried and dropped: an unbound channel's values at ABITS 1 without the fits (by the index
    // coder about 0), `ffe/f3.dts` 4.8% bigger; with the long fit after the first 8 frames, its
    // sums at ABITS 1 by the short fit's regressors alone, the refits only where NW_K values over
    // ABITS 1 had come, 6623 smaller (`dtswavsample16.wav` 1193 bigger, the core 77); the fits'
    // sums and refits on a thread of their own, the same output, 6% faster only (each sample's
    // record passed between the cores cost about what it saved). hv_row()'s rows in AVX2 (the dot
    // products 8 entries at a time in integers, the doubles' steps 4 at a time as the scalar code
    // takes them, the sums in order), the entries' square sums from a table, HvDup's marks by a
    // hash; nw_refit()'s sums scaled into nw_chol()'s matrix in one pass: the same values. For 2.4%
    // fewer instructions without the WAV (FATE's 7-frame XCH sample 42%) and 0.3 MB more memory
    // (`mid.dtsc` 38.8 MB to 39.1 at the peak).
    // Since format 193, without the WAV, a stream whose unbound values have lately been at ABITS 1
    // or under 5/8 of the time or more (nw_lq, each value a 4096th of the share: NW_LEAN) is lean:
    // there the fit's error cascade is skipped at ABITS 1 (its rings kept, as before its start), a
    // long fit takes its ABITS 1 values into its short regressors' rows of its sums alone
    // (nw_flush_f()'s pm, nw_put()'s n), a fit whose NW_K values since its last refit were all at
    // ABITS 1 or under refits only every NW_RQ-th time (4; else its sums forgotten as a refit
    // forgets them, nw_forget()), and the long fits' long refits come half as often. `ffe/f3.dts`
    // (FFmpeg's encoder at 768 kbps, 72% of its values at ABITS 1) 407 bytes bigger (0.09%); of the
    // 55 streams 4 more changed, `open_bitrate.dtsc` 19 bigger, `sil/v.dtsc` 4, `z.dtsc` 2,
    // `padded.dts` 28 smaller; `s.2.dts`'s core the same. In turn on `f3.dts`: the lean mode with
    // the cascade skipped and the quiet refits 289 bigger, the long rows 72 more, the long refits
    // 46; the first two in every stream, not the lean ones alone, 54174 bigger on the 55
    // (`dtswavsample16.wav` 12832, `lfe/l0.dtsc` 9550), or where the subband's own share of ABITS 1
    // is past 1/2, 3/4 or 9/10, 41081, 36859 and 33324 on 8 of them; the quiet refits every 8th 185
    // more for 0.7% fewer instructions, the long fit's short part alone at ABITS 1 9 more for 0.4%.
    // The same values: the fits' sums of h h' a refit's NW_K samples at a time (each sample's h
    // kept till then, nw_qh and nw_qs; each entry's sum in the samples' order), R read and written
    // once a refit, not once a sample (`dts_es.dtsc`'s long fits' sums 1.6 MB); smn's decisions
    // without the next node's rows prefetched (famcfg.inc's pf). For 3.6% fewer instructions
    // without the WAV (`mid.dtsc`; `f3.dts` 22.5%) and 1.1 MB more memory (`mid.dtsc` 39.1 MB to
    // 40.2 at the peak).
    const bool nwp = NWP, nwl = nwp && b < NW_BU && nw_sc[ch][b] >= NW_LS0;  // (nwl: the long fit's subband)
    if (nwl && nw_sc[ch][b] == NW_LS0) nw_lstart(ch, b);
    const bool lean = nw_lq >= NW_LEAN;
    const bool nwcs = nwp && (nw_sc[ch][b] < NW_CS0 || (lean && a <= 1));  // (since format 192: the cascade not yet; since 193 nor where lean at ABITS 1)
    alignas(32) double nwhx[NW_XN] = {};
    double nwyx = 0.0, nwyx2 = 0.0;  // (since format 229 the quick fits' h and values)
    // (since format 230 the third's, in the subbands under NW_BL from their NW_XS0-th value; since
    // format 242 in every subband)
    const bool nx3 = nwp && nw_sc[ch][b] >= NW_XS0;
    const bool nx3f = nx3 && (b < NW_BL || b >= NW_BU);  // (since format 243 the fit itself not beside the upper long fits)
    alignas(32) double nwhx3[NW_X3N];
    double nwyx3 = 0.0;
    // (since format 230 nwh zeroed where it's read alone, not whole: its NW_NX from NW_NO, which may
    // not be set, and where nx3, the long fits' and the third quick fit's, from NW_NS + NW_NLP on,
    // before the lags, NW_NLP or NW_NLP0 of them, are set; the same values; since format 231 from
    // NW_BA up from NW_NS on; since format 242 from NW_BL up the third quick fit's NW_NB and NW_NC)
    alignas(32) double nwh[NW_NG0];
    alignas(32) double nwhu[NW_NGU];  // (since format 243 the upper long fits')
    double nwy = 0.0, nwd = 0.0, nwd0 = 0.0, nwg = 1.0, nwys = 0.0, nwyl = 0.0;
    // (the cascade's: its inputs in steps (nwx set where it's read), its two parts, their blend)
    alignas(64) double nwx[NWC_K];
    alignas(32) double nwxc[4] = {};
    double nwco = 0.0, nwcx = 0.0, nwbv = 0.0;
    double nwen = 1.0;  // (1 + nwx's squares' sum, the NLMS fit's step's, made with nwx: its 32 additions in turn under the rest)
    double nwcxf = 0.0, nwcxs = 0.0;  // (since format 185 the two least squares fits' values, the faster's and the slower's)
    double nwbf = 0.0;  // (since format 185 the faster blend's)
    alignas(32) double nwcm[NWC_M] = {};
    double nwc1 = 0.0;  // (since format 186 the NLMS fits' own values, NWC_MU's and the others')
    // (since format 187 the other fit's value; the choices' variance, the two fits', the scale's spread)
    double nwo = 0.0, nhv = 0.0, nhd = 0.0, nsh = 0.0;
    double nhz = 0.0;  // (since format 188 the subband below's surprise's term)
    double nhc = 0.0;  // (since format 189 the channel before's)
    double nh3 = 0.0;  // (since format 190 the channel two before's)
    double nhy = 0.0;  // (since format 233 the subband below's either side)
    double nhw = 0.0, nhw2 = 0.0;  // (since format 239 those under the subband below, at the place and either side)
    S64 nwq = 0;
    bool nwr = false;
    // (since format 255 nw_cs's entry, -1 none, the weights of the next row's and the next knot's, the value's side,
    // se, the value unmoved, and nw_lsc nw_lsj)
    int csk = -1;
    double csu = 0.0, csw = 0.0, csg = 0.0, cse = 0.0, nwdu = 0.0, lsj = 0.0;
    const bool nrl = nwp && nw_rule();  // (since format 187 the stream's rule held)
    if (nwp) {
      if (!nw_n[ch][b]) {  // (the subband's first)
        if (nwl && !b) memset(&nw_f0[ch], 0, sizeof nw_f0[ch]);
        else if (nwl && b >= NW_BL) memset(&nw_fu[ch][b - NW_BL], 0, sizeof nw_fu[ch][b - NW_BL]);
        else if (nwl) memset(&nw_fl[ch][b], 0, sizeof(NwFitL));
        else memset(&nw_f[ch][b], 0, sizeof(NwFit));
        memset(nwc_e[ch][b], 0, sizeof(nwc_e[ch][b])), nwc_p[ch][b] = 0;
      }
      // (since format 229 the quick fits' from the subband's NW_XS0-th value, and the cascade's
      // things, which nothing reads or writes before, at its NW_CS0-th: a short stream's subbands,
      // with fewer, leave their pages untouched)
      if (nw_sc[ch][b] == NW_XS0) {
        memset(&nw_fx[ch][b], 0, sizeof nw_fx[ch][b]), memset(&nw_fx2[ch][b], 0, sizeof nw_fx2[ch][b]);
        if (nx3f) memset(&nw_fx3[ch][b], 0, sizeof nw_fx3[ch][b]);
      }
      if (nw_sc[ch][b] == NW_CS0) {
        memset(nwc_w[ch][b], 0, sizeof(nwc_w[ch][b]));
        memset(nwc_wx[ch][b], 0, sizeof(nwc_wx[ch][b])), memset(nwc_ms[ch][b], 0, sizeof(nwc_ms[ch][b]));
        memset(nwc_R[ch][b], 0, sizeof(nwc_R[ch][b])), memset(nwc_c[ch][b], 0, sizeof(nwc_c[ch][b]));
        memset(nwc_Rs[ch][b], 0, sizeof(nwc_Rs[ch][b])), memset(nwc_cs[ch][b], 0, sizeof(nwc_cs[ch][b]));
        memset(nwb_R[ch][b], 0, sizeof(nwb_R[ch][b])), memset(nwb_c[ch][b], 0, sizeof(nwb_c[ch][b]));
        memset(nwb_Rf[ch][b], 0, sizeof(nwb_Rf[ch][b])), memset(nwb_cf[ch][b], 0, sizeof(nwb_cf[ch][b]));
        memset(nwb_a[ch][b], 0, sizeof nwb_a[ch][b]), memset(nwb_af[ch][b], 0, sizeof nwb_af[ch][b]);
      }
      // (since format 231 the 2 earlier channels' values of the subbands either side about the
      // sample, the long fits' from NW_BA up: theirs of the subsubframe coded before the channel's,
      // the rings' last; a core channel's in the extension pass, the frame's; since format 232 from
      // NW_BA up, from the subband's NW_HS0-th value on (nwgn), of each source the first nw_hn() the
      // short fit's, in its last NW_NH lags' place (ngs their order), and under NW_BL the long fit's
      // NW_NLP slots the subband's own values the short fit lost, then the channels' it hasn't)
      // (nw_yd's; each source's values found once (nw_ngv(), a channel's two at once), the short fit's
      // written out: ngP the channel before's subband above's, ngM its subband below's, ngQ and ngN
      // the one before it's)
      const bool nwgn = b >= NW_BA && nw_sc[ch][b] >= NW_HS0, nwgl = nx3 && b >= NW_BA && b < NW_BU;
      const double* const nyo = nw_yd[ch][b] + (nw_yp[ch][b] & (NW_YD - 1)) + NW_YD;  // (the subband's own: its k-th last at -k)
      memset(nwh + NW_NO, 0, NW_NX * sizeof(double));
      for (int k = 0; k < NW_NO; k++) nwh[k] = nyo[-1 - k];  // (where nwgn, its last NW_NH the channels' in their place below)
      if (nwgn) {
        if (nw_sc[ch][b] == NW_HS0) nw_hstart(ch, b);
        double ngx[4][2 * NW_NAD + 1];
        const double *ngP, *ngM, *ngQ, *ngN;
        nw_ngv(r, s, ch - 1, b, j, nwgl ? NW_NAD : (nw_hn(0) - 1) / 2, nwgl ? NW_NAD : (nw_hn(1) - 1) / 2, ngx[0], ngx[1], &ngP, &ngM);
        nw_ngv(r, s, ch - 2, b, j, nwgl ? NW_NAD : (nw_hn(2) - 1) / 2, nwgl ? NW_NAD : (nw_hn(3) - 1) / 2, ngx[2], ngx[3], &ngQ, &ngN);
        double* const ngs = nwh + NW_NO - NW_NH;  // (P0 M0 P-1 P1 M-1 M1 Q0 N0 P-2 P2 M-2 M2)
        ngs[0] = ngP[0], ngs[1] = ngM[0], ngs[2] = ngP[-1], ngs[3] = ngP[1], ngs[4] = ngM[-1], ngs[5] = ngM[1];
        ngs[6] = ngQ[0], ngs[7] = ngN[0], ngs[8] = ngP[-2], ngs[9] = ngP[2], ngs[10] = ngM[-2], ngs[11] = ngM[2];
        if (nwgl) {  // (the long fit's NW_NLP: the subband's own the short fit lost, then the channels' it hasn't)
          double* ngl = nwh + NW_NS;
          memset(nwh + NW_NS + NW_NLP, 0, (NW_NG0 - NW_NS - NW_NLP) * sizeof(double));
          for (int k = 0; k < NW_NH; k++) ngl[k] = nyo[-(NW_NO - NW_NH) - 1 - k];
          ngl = nw_ngl(ngl + NW_NH, ngP, nw_hn(0));
          ngl = nw_ngl(ngl, ngM, nw_hn(1));
          ngl = nw_ngl(ngl, ngQ, nw_hn(2));
          nw_ngl(ngl, ngN, nw_hn(3));
        }
      }
      if (nx3) {  // (the long fits' regressors; since format 230 from the third quick fit's start, NW_XS0)
        const int nlp = b ? NW_NLP : NW_NLP0;
        if (b < NW_BA) {
          memset(nwh + NW_NS + NW_NLP, 0, (NW_NG0 - NW_NS - NW_NLP) * sizeof(double));
          nw_rev<NW_NY>(nwh + NW_NS, nw_y[ch][b], (nw_yp[ch][b] + NW_NY - NW_NO) & (NW_NY - 1), nlp);
        } else if (b >= NW_BU)  // (since format 242: the third quick fit's NW_NB and NW_NC alone; since 243 from NW_BU)
          memset(nwh + NW_NS + NW_NLP + NW_NE, 0, (NW_NB + NW_NC) * sizeof(double));
        const int ne = b < NW_BU ? NW_NE : 0;  // (since format 242 the long fits' alone)
        for (int k = 0; k < ne; k++) {  // (since format 172 the earlier channels' fit errors of the sample)
          const int c = ch - 1 - k;
          if (c >= r.ch0() && b < r.nvqsub[c] && s.abits[c][b] && !bound[c]) nwh[NW_NS + nlp + k] = nwc_r[c][b][j & 7];
        }
        // (since format 222 the subband below's values, its subsubframe's 8 coded before the
        // subband's and the ring's last, from the -NW_NBO-th before the sample's time; none where it
        // has no ABITS, its values pushed at the subframe's end: smp_fill())
        if (b && s.abits[ch][b - 1]) {  // (since format 232 from nw_yd: past the subsubframe's last 0)
          const double* const ngb = nw_ydt(ch, b - 1, j & 7) + NW_NBO;
          for (int k = 0; k < NW_NB; k++) nwh[NW_NS + NW_NLP + NW_NE + k] = ngb[k];
        }
        // (since format 223 the 2 earlier channels' values of the subband about the sample, past the
        // short fit's: theirs of the subsubframe coded before the channel's, the ring's last; since
        // format 224 a core channel's in the extension pass, the frame's, to its last)
        for (int q = 0, o = b ? NW_NS + NW_NLP + NW_NE + NW_NB : NW_NS + NW_NLP0 + NW_NE + NW_NF; q < 2; q++) {
          const int c = ch - 1 - q;
          if (nw_xc(r, c) && nw_fok[c]) {  // (since format 232 as a run, nw_cvr())
            double ngc[3 + NW_NC1];
            nw_cvr(c, b, j, 1 + (q ? NW_NC2 : NW_NC1) / 2, ngc + 1 + NW_NC1 / 2);
            for (int k = 0; k < (q ? NW_NC2 : NW_NC1); k++) nwh[o + (q ? NW_NC1 : 0) + k] = ngc[1 + NW_NC1 / 2 + (k & 1 ? 2 + k / 2 : -2 - k / 2)];
          }
          if (c < r.ch0() || b >= r.nvqsub[c] || !s.abits[c][b] || bound[c]) continue;
          const double* const ngw = nw_ydt(c, b, j & 7);  // (since format 232 from nw_yd: past the subsubframe's last 0)
          for (int k = 0; k < (q ? NW_NC2 : NW_NC1); k++) nwh[o + (q ? NW_NC1 : 0) + k] = ngw[k & 1 ? 2 + k / 2 : -2 - k / 2];  // (-2, 2, -3, 3, ...)
        }
        // (since format 220 the LFE's values: the one whose time the sample's is in and every
        // NW_LFS-th before it, where its subframe's divide the subband's; 0 for those not yet coded)
        if (!b && !r.xpass && nw_lfn > 0 && nsmp % nw_lfn == 0) {
          const S64 i0 = (S64)nw_lfp - nw_lfn + j / (nsmp / nw_lfn);
          for (int k = 0; k < NW_NF; k++) {
            const S64 i = i0 - k * NW_LFS;
            nwh[NW_NS + NW_NLP0 + NW_NE + k] = i >= 0 && i >= (S64)nw_lfp - NW_LFY ? nw_lfy[i & (NW_LFY - 1)] * NW_LFG : 0.0;
          }
        }
      }
      for (int k = 0; k < 4; k++) {
        const int c = ch - 1 - k;
        if (c >= r.ch0() && b < r.nvqsub[c] && s.abits[c][b]) nwh[NW_NO + k] = tw_y[c][b][j & 7];
      }
      for (int k = 0, jj = j & 7; k < 2; k++) {  // (the 2 nearest's either side of the sample, where in its 8)
        const int c = ch - 1 - k;
        if (c >= r.ch0() && b < r.nvqsub[c] && s.abits[c][b]) {
          if (jj > 0) nwh[NW_NO + 4 + 2 * k] = tw_y[c][b][jj - 1];
          if (jj < 7) nwh[NW_NO + 5 + 2 * k] = tw_y[c][b][jj + 1];
        }
      }
      if (r.xpass == 1)  // (since format 224 the core channels' in the extension pass, the frame's)
        for (int k = 0; k < 4; k++) {
          const int c = ch - 1 - k;
          if (!nw_xc(r, c) || !nw_fok[c]) continue;
          if (k < 2) {  // (since format 232 as a run, nw_cvr())
            double ngt[3];
            nw_cvr(c, b, j, 1, ngt + 1);
            nwh[NW_NO + k] = ngt[1], nwh[NW_NO + 4 + 2 * k] = ngt[0], nwh[NW_NO + 5 + 2 * k] = ngt[2];
          } else
            nwh[NW_NO + k] = nw_cv(c, b, j);
        }
      if (nwl) {
        if (b >= NW_BL) {  // (since format 243 the upper long fit's regressors, from nwh)
          constexpr int o1 = NW_NS + NW_NH, n1 = NW_NLP - NW_NH + NW_NE, o2 = NW_NS + NW_NLP + NW_NE + NW_NB;
          for (int k = 0; k < NW_NS; k++) nwhu[k] = nwh[k];
          for (int k = 0; k < n1; k++) nwhu[NW_NS + k] = nwh[o1 + k];
          for (int k = 0; k < NW_NC; k++) nwhu[NW_NS + n1 + k] = nwh[o2 + k];
          nwys = nw_dot(nw_fu[ch][b - NW_BL].ws, nwh, NW_NS), nwyl = nw_dot(nw_fu[ch][b - NW_BL].w, nwhu, NW_NGU);
        } else if (b) nwys = nw_dot(nw_fl[ch][b].ws, nwh, NW_NS), nwyl = nw_dot(nw_fl[ch][b].w, nwh, NW_NG);
        else nwys = nw_dot(nw_f0[ch].ws, nwh, NW_NS), nwyl = nw_dot(nw_f0[ch].w, nwh, NW_NG0);
        {  // (since format 187 the two weighed where nrl; their variance, in steps)
          const double ml = nw_el[ch][b] + 1e-9, ms = NW_LT * nw_es[ch][b] + 1e-9, mm = ml < ms ? ml : ms;
          const double wl = nwc_pow<NW_SWP>(mm / ml), wt = nwc_pow<NW_SWP>(mm / ms);
          if (nrl) nwy = (wl * nwyl + wt * nwys) / (wl + wt), nwo = wl >= wt ? nwys : nwyl;
          else nwy = nw_el[ch][b] < NW_LT * nw_es[ch][b] ? nwyl : nwys, nwo = nwy == nwyl ? nwys : nwyl;
          const double dd = (nwyl - nwys) * (4194304.0 / (double)(ss > 0 ? ss : 1));
          nhd = dd * dd * wl * wt / ((wl + wt) * (wl + wt));
        }
      } else
        nwy = nw_dot(nw_f[ch][b].w, nwh, NW_NS);
      if (nw_sc[ch][b] >= NW_XS0) {  // (since format 229 the quick fits': their h, and where the cascade reads them their values)
        for (int k = 0; k < NW_XO; k++) nwhx[k] = nwh[k];
        for (int k = 0; k < NW_NX; k++) nwhx[NW_XO + k] = nwh[NW_NO + k];
        if (!nwcs) nwyx = nw_dot(nw_fx[ch][b].w, nwhx, NW_XN), nwyx2 = nw_dot(nw_fx2[ch][b].w, nwhx + NW_XO, NW_X2N);
      }
      if (nx3f) {  // (since format 230 the third's)
        const int o = b ? NW_NS + NW_NLP + NW_NE : NW_NS + NW_NLP0 + NW_NE, oc = b ? o + NW_NB : o + NW_NF;
        for (int k = 0; k < NW_XN; k++) nwhx3[k] = nwhx[k];
        for (int k = 0; k < NW_NB; k++) nwhx3[NW_XN + k] = nwh[o + k];
        for (int k = 0; k < NW_NC; k++) nwhx3[NW_XN + NW_NB + k] = nwh[oc + k];
        if (!nwcs) nwyx3 = nw_dot(nw_fx3[ch][b].w, nwhx3, NW_X3N);
      }
      // (since format 255 ahead of the fit's value: the transient's side and the scale factor, nw_lsc nw_lsj,
      // se and its reciprocal, nw_cs's row by up and the next row's weight)
      const int tm = s.tmode[ch][b], pzs = tm && (j >> 3) >= tm ? 1 : 0, si = s.scale[ch][b][pzs];
      lsj = nw_lsc[ch] * nw_lsj(ch, b, j, a);
      int csr = -1;
      double rse = 0.0;
      if (ss > 0 && nw_n[ch][b] >= NW_WARM) {
        cse = lsj * nw_bb[ch][b];
        if (cse > 0.0) {
          rse = 1.0 / cse, csr = (tm ? 1 + pzs : 0) * 2 + (s.pmode[ch][b] ? 1 : 0);
          if (nw_us[ch][b] > 0) {  // (the knot under up, within -3..3, by a sum, not a search; row 0 where none)
            const double up = (double)(nw_us[ch][b] - 1) + nw_u[ch][b][0] - (double)si;
            const double uc = up < -3.0 ? -3.0 : up > 3.0 ? 3.0 : up;
            const int i = (uc >= NW_CSU[1]) + (uc >= NW_CSU[2]) + (uc >= NW_CSU[3]) + (uc >= NW_CSU[4]) +
                          (uc >= NW_CSU[5]);
            csr += (1 + i) * 42, csu = (uc - NW_CSU[i]) * NW_CSR[i];
          }
        }
      }
      nwd = (nwy - (double)pred) / ((double)ss / 4194304.0);  // (the fit's index, in steps: in lo..hi,
      if (ss > 0 && !nwcs) {  // (the cascade's, in steps: its parts where their errors have been the least)
        const double sc = 4194304.0 / (double)ss;
        nw_rev<NWC_K>(nwx, nwc_e[ch][b], nwc_p[ch][b] & (NWC_K - 1), NWC_K, sc);
        const double* const ms = nwc_ms[ch][b];
        nwen = nwc_out(nwc_w[ch][b], nwc_wx[ch][b], nwx, nwc1, nwcm);
        {  // (the NLMS part: the fits' values weighed by their errors' means)
          double mm = ms[MS_O];
          for (int m = 0; m < NWC_M; m++) mm = ms[m] < mm ? ms[m] : mm;
          mm += 1e-6;
          const double w0 = nwc_pow<NWC_P>(mm / (ms[MS_O] + 1e-6));
          const NwV w = nv_pow<NWC_P>(mm / (nv_ld(ms) + 1e-6));
          nwco = (w0 * nwc1 + nv_sum(w * nv_ld(nwcm))) / (w0 + nv_sum(w));
        }
        bool any = false;
        for (int k = 0; k < 2; k++) {
          const int c = ch - 1 - k;
          if (c >= r.ch0() && b < r.nvqsub[c] && s.abits[c][b] && !bound[c])
            nwxc[k] = nwc_r[c][b][j & 7] * sc, nwxc[2 + k] = tw_y[c][b][j & 7] * sc, any = true;
          else if (nw_xc(r, c) && nw_fok[c])  // (since format 224 a core channel's value, without its error)
            nwxc[2 + k] = nw_cv(c, b, j) * sc, any = true;
        }
#ifdef DTSD_AVX2
        if (any) nwc_solve2(nwc_R[ch][b], nwc_c[ch][b], nwc_Rs[ch][b], nwc_cs[ch][b], nwxc, &nwcxf, &nwcxs);
#else
        if (any) nwcxf = nwc_solve(nwc_R[ch][b], nwc_c[ch][b], nwxc), nwcxs = nwc_solve(nwc_Rs[ch][b], nwc_cs[ch][b], nwxc);
#endif
        const bool ncs = ms[MS_2S] < ms[MS_2];  // (the slower fit's where its errors' mean has been the less)
        nwcx = ncs ? nwcxs : nwcxf;
        const double m2 = ncs ? ms[MS_2S] : ms[MS_2], mb = ms[MS_B];
        {  // (the blend; since format 229 its coefficients re-solved every NWB_P-th sample)
          const double h[NWB_N] = {nwco, nwcx, nwb_x(nwl, nwy, nwo, sc), (nwyx - nwy) * sc, (nwyx2 - nwy) * sc,
                                   nx3f ? (nwyx3 - nwy) * sc : 0.0};
          double* const A = nwb_a[ch][b];
          double* const Af = nwb_af[ch][b];
#ifdef DTSD_AVX2
          if (j % NWB_P == 0) nwb_solve2(nx3f, nwb_R[ch][b], nwb_c[ch][b], A, nwb_Rf[ch][b], nwb_cf[ch][b], Af);
#else
          if (j % NWB_P == 0) nwb_solve(nx3f, nwb_R[ch][b], nwb_c[ch][b], A), nwb_solve(nx3f, nwb_Rf[ch][b], nwb_cf[ch][b], Af);
#endif
          nwbv = nwb_dot(nx3f, A, h), nwbf = nwb_dot(nx3f, Af, h);
        }
        const bool nbf = ms[MS_BF] < NWB_K * mb;  // (the faster blend's where its errors' mean has been the less)
        const double mbx = nbf ? ms[MS_BF] : mb;
        {  // (the choices weighed by their errors' means, the blend's after the warm-up, since format 229 the quick fits')
          const bool wb = nw_n[ch][b] >= NW_WARM;
          // (the fit's value as it is, the NLMS part, it with the other, the blend; the quick fits' three; the
          // absent ones' means 1, more than any, and their weights 0)
          const NwV ma = {ms[MS_1], ms[MS_OC], m2, wb ? mbx : 1.0}, ka = {1.0, 1.0, 1.0, wb ? 1.0 : 0.0};
          const NwV mq = {ms[MS_X], ms[MS_X + 1], nx3f ? ms[MS_X + 2] : 1.0, 1.0},
                    kq = {1.0, 1.0, nx3f ? 1.0 : 0.0, 0.0};
          const NwV mn = ma < mq ? ma : mq;
          double mm = mn[0] < mn[1] ? mn[0] : mn[1];
          mm = mn[2] < mm ? mn[2] : mm, mm = mn[3] < mm ? mn[3] : mm;
          mm += 1e-6;
          // (since format 188 where the stream's rule holds by NWC_PT / 2)
          NwV wa = nv_pow<NWC_PT / 2>(mm / (ma + 1e-6)), wq = nv_pow<NWC_PT / 2>(mm / (mq + 1e-6));
          if (!nrl) wa *= wa, wq *= wq;
          wa *= ka, wq *= kq;
          const double yv = nbf ? nwbf : nwbv, rs = 1.0 / nv_sum(wa + wq);
          const NwV ya = {0.0, nwco, nwco + nwcx, yv},
                    yq = {(nwyx - nwy) * sc, (nwyx2 - nwy) * sc, (nwyx3 - nwy) * sc, 0.0};
          const double yc = nv_sum(wa * ya + wq * yq) * rs;
          nwd += yc;
          const NwV da = ya - yc, dq = yq - yc;  // (since format 187 their variance about it)
          nhv = nv_sum(wa * da * da + wq * dq * dq) * rs;
        }
      }
      nwd = nwd > (double)lo ? nwd : (double)lo;                // lo where a damaged stream's fit isn't
      nwd = nwd < (double)hi ? nwd : (double)hi;                // a number)
      // (since format 162 the fit's value shrunk toward 0 by the subband's least squares gain of the
      // indexes on it, g = (sum v nwd + 32) / (sum nwd^2 + 32), each term an 64th a sample less,
      // within 0..1, where the indexes have lain nearer it so than as it is, by their mean distances
      // (nw_ha, nw_hb): the fit's 24 regressors over some 200 samples' memory fit some of their noise)
      nwd0 = nwd;
      {
        double g = (nw_hs[ch][b] + 32.0) / (nw_hq[ch][b] + 32.0);
        g = g < 0.0 ? 0.0 : g > 1.0 ? 1.0 : g;
        nwg = g;
        if (nrl) {  // (since format 187 the two weighed where the stream's rule holds)
          const double ha = nw_ha[ch][b] + 1e-9, hb = nw_hb[ch][b] + 1e-9, mh = ha < hb ? ha : hb;
          const double wa = nwc_pow<NW_SSP>(mh / ha), wb = nwc_pow<NW_SSP>(mh / hb);
          nwd = (wa * (g * nwd) + wb * nwd) / (wa + wb);
        } else if (nw_ha[ch][b] <= nw_hb[ch][b])
          nwd = g * nwd;
      }
      nwdu = nwd;
      if (csr >= 0) {  // (since format 255 nw_cs's shift)
        // (|value| / se as (1 + f) 2^E: its knot E + 2 within 0..5 and its weight log2 (1 + f), 0 under 1/4, 1 past
        // 16)
        const double x = fabs(nwd) * rse;
        U64 xb, mb;
        memcpy(&xb, &x, sizeof xb);
        mb = (xb & 0xfffffffffffffull) | 0x3ff0000000000000ull;
        double f;
        memcpy(&f, &mb, sizeof f);
        const int k = (int)(xb >> 52 & 2047) - 1021;
        const double fm = f - 1.0;
        csw = k < 0 ? 0.0 : k > 5 ? 1.0 : fm + 0.3466 * fm * (1.0 - fm);  // (log2 (1 + fm) within 0.0077)
        csk = csr + (k < 0 ? 0 : k > 5 ? 5 : k) * 6;  // (the next knot's 6 on, the next row's 42)
        csg = nwd >= 0.0 ? 1.0 : -1.0;
        const double* const T = nw_cs[ch] + csk;
        const double a0 = T[0] + csw * (T[6] - T[0]), a1 = T[42] + csw * (T[48] - T[42]);
        nwd += csg * (a0 + csu * (a1 - a0)) * cse;
        nwd = nwd > (double)lo ? nwd : (double)lo;
        nwd = nwd < (double)hi ? nwd : (double)hi;
      }
      nwq = nw_llround(nwd);
      const double sv = (double)(r.shuff[ch] == 6 ? SF7[si & 127] : SF6[si & 63]);
      // (since format 184 over its scale factor's 3/8 power, the root of its root times its root's
      // root, rather than over its root: nw_qr; on 20 streams at 0.3, 0.375, 0.4 or 0.625 3729, 5026
      // and 4902 bytes smaller and 15585 bigger; the root where the scale factor rose and its root's
      // root where it fell, or the other way, 5383 and 15359 bigger; learned by channel 11004-15172)
      const double svc = sv > 1.0 ? sv : 1.0, sv4 = sqrt(sqrt(svc));
      const double qr = (double)ss / sqrt(sqrt(svc) * sv4);
      if (qr > 0.0) {  // (the spreads where the step changes)
        if (nw_qr[ch][b] > 0.0 && qr != nw_qr[ch][b]) {
          const double m = nw_qr[ch][b] / qr;
          nw_qt[ch][b] = tframe * 8 + (&s - r.sub) + 1, nw_qd[ch][b] = m < 1.0 ? 1 : 2;
          nw_ba[ch][b] *= m, nw_bs[ch][b] *= m, nw_bf[ch][b] *= m;
          if (nw_ba[ch][b] < 0.3) nw_ba[ch][b] = 0.3;
          if (nw_bs[ch][b] < 0.3) nw_bs[ch][b] = 0.3;
          if (nw_bf[ch][b] < 0.3) nw_bf[ch][b] = 0.3;
          nw_bb[ch][b] = (1.0 - nw_bw[ch]) * nw_bs[ch][b] + nw_bw[ch] * nw_bf[ch][b];
          if (nw_bb[ch][b] < 0.3) nw_bb[ch][b] = 0.3;
        }
        nw_qr[ch][b] = qr;
      }
      nwr = nw_n[ch][b] >= NW_WARM && nw_bs[ch][b] < NW_TH * nw_ba[ch][b];  // (the slow spread's, since format 172)
    }
    M_smp_v D;
    D.ab = a;
    D.hw = sample_coding(r, ch, a);
    // (since format 225 smn's: the sample's place in its 8, how many values the subband has had (by
    // their bits, to 8), which side of the subband's transient (0 none, 1 before, 2 after), whether
    // this subframe's step change rescaled the spreads and which way (nw_qd), the extension pass, the
    // channel's place in the pass (to 7); the budget's state, kind and pressure, the residual's
    // spread's terms against its base and the signs of the subband's last residual and the channel
    // before's fit error of the sample, against the fit's side, below)
    D.jp = j & 7;
    D.wn = imin(bit_len((U64)nw_sc[ch][b]), 8);
    D.tr = s.tmode[ch][b] ? ((j >> 3) >= s.tmode[ch][b] ? 2 : 1) : 0;
    D.qd = nw_qt[ch][b] == tframe * 8 + (&s - r.sub) + 1 ? nw_qd[ch][b] : 0;
    D.xp = r.xpass ? 1 : 0;
    D.cv = imin(ch - r.ch0(), 7);
    D.bu = D.bk = D.bp = D.bq = D.vi = D.rs = D.cs = D.zp = 0;
    D.pk = bnd;
    D.nr = bnd ? near_bucket(dist, (S128)ss << AQ_F, 17) : 0;
    // (the encoder's arithmetic errs by about its signal's level: the channel's loudest subband's;
    // a decoded WAV's nearness against that level floored at 2^DW_NL, its hit cells' (code_index())
    // against its rounding's unit, DW_HC doublings above its LSB)
    const S128 lvu = (S128)(r.shuff[ch] == 6 ? SF7 : SF6)[imax(esmax[ch] - 1, 0)] << 38;
    const bool dw = ss_rule();
    D.nl = bnd ? near_bucket(dist, dw ? lvu + ((S128)1 << (38 + DW_NL)) : lvu, 28) : 0;
    D.ql = bnd ? imin(bit_len((U64)(qp < 0 ? -qp : qp)), 21) : pe ? imin(bit_len((U64)(qc < 0 ? -qc : qc)), 21) : 0;
    D.hm = imin(__builtin_popcount(miss[ch][b]), 3);
    D.pm = pm;
    D.bd = b;
    D.m1 = q1[ch][b] ? imin(q1[ch][b] - 1, 21) : 22;
    D.m2 = q2[ch][b] ? imin(q2[ch][b] - 1, 21) : 22;
    D.sq = bnd ? svar(qp) : pe ? svar(qc) : 0;
    D.s1 = qs[ch][b];
    // (since format 162 the part's cell, nw_cell(), where the RMS rule has held: in 80% of the
    // stream's parts or more, nw_bi of nw_bn, or before 16 of them; then the samples the fit doesn't
    // serve as the fit's are, but about its value shrunk by its gain g (nwg) and with the
    // logistic's scale the RMS the scale factor says, sqrt(3) / pi its root of g tq^2 + 1 / 12
    // (nw_cell()'s); smn's contexts as the fit's, nl that centre against the spread, nr 0)
    int kpb = 0, kpe = 0;
    double ke0 = 0.0, ke1 = 0.0, kem = 0.0, ktq = 0.0;
    if (nwp && ss > 0) {
      nw_cell(r, s, ch, b, j, ss, kpb, kpe, ke0, ke1, kem, ktq);
      if (j == kpb * 8) nw_pe[ch][b] = 0.0, nw_pk[ch][b] = 0, nw_pf[ch][b] = -1, nw_bm[ch][b] = 0.0, nw_bh[ch][b] = -1;
      if (!(j & 7)) nw_be[ch][b] = 0.0;
    }
    const double kt0 = ke0, kt1 = ke1;  // (the rule's own cell, whose share the gate counts)
    // (since format 163, where the rule's cell hasn't held, the learned one, where 94% of the
    // stream's last 512 or so parts have been within 2 doublings, from 64 of them: the 3% and 97%
    // points of their energies against their cells' centres)
    const bool nwth = nw_bn < 16.0 || nw_bi >= 0.8 * nw_bn;
    // (since format 164, where the part's rule hasn't held, the louder 8's where it has, in 80% of
    // the stream's last 256 or so parts' largest 8-blocks, from 16 of them: before the learned cell)
    double kc0 = 0.0, kc1 = 0.0, kcm = 0.0;
    if (nwp && ss > 0) nw_cell8(r, s, ch, b, j, ss, kc0, kc1, kcm);
    const bool nw8 = !nwth && nwp && ss > 0 && kpe > kpb && nw_cn >= 16.0 && nw_ci >= 0.8 * nw_cn;
    const bool nwlc = !nwth && !nw8 && nw_ln >= 64.0 && nw_l1 + 1 - nw_l0 <= 16 && kem > 0.0;
    const bool nwok = nwth || nw8 || nwlc;
    if (nwlc) ke0 = kem * nw_le.t[nw_l0], ke1 = kem * nw_le.t[nw_l1 + 1];
    // (since format 163, where neither cell has held, at ABITS 1 and 2 where 97% of the parts' peaks
    // have reached 3/4 of the top index or more, from 32 parts (FFmpeg's encodes): the samples the fit
    // doesn't serve the same, but with the logistic's scale the parts' root mean square at that
    // ABITS, sqrt(3) / pi of the root of ks hi^2 + 1 / 12; since format 182 above ABITS 2 too,
    // where the switch below has found it the cheaper)
    const int nca = a < NW_PA ? a : NW_PA - 1;
    const NwPc& nwc = nw_pc[nca];
    const bool pk_ok = !nwok && nwp && ss > 0 && kpe > kpb && hi > 0 && nwc.n >= 32.0 && nwc.p0 >= 48;
    const int pka = a < PKZ_A ? a : PKZ_A - 1;
    const bool nwpk = pk_ok && (a <= 2 || pkz_on[pka]);
    // (since format 225 where both can code it, the fit where its logistic has priced the values the less)
    const bool nwk0 = nwp && ss > 0 && nw_n[ch][b] >= NW_WARM && (nwok || nwpk);
    if (nwk0 && nw_dk[ch][b] < 0.0) nwr = true;
    const bool nwk4 = nwk0 && ((j + (j >> 3)) % 4) == 0, nwk = nwk4 || (nwk0 && !nwr);
    const S64 zxid = (tframe * 8 + (&s - r.sub)) * 32 + (j >> 3) + 1;
    // (since format 239 the mean squares of the surprises under the subband below, nw_wv's, -1
    // none, their terms over pi^2 / 3, less 1, and their weights' class)
    if (nwp && nw_wvk[ch] != zxid * 32 + b) nw_wsnap(ch, b, zxid), nw_wvk[ch] = zxid * 32 + b;
    const double wm = nwp ? nw_wv[ch][0][j & 7] : -1.0, wq = wm >= 0.0 ? wm * 0.30396355092701331 - 1.0 : 0.0;
    const double wm2 = nwp ? nw_wv[ch][1][j & 7] : -1.0, wq2 = wm2 >= 0.0 ? wm2 * 0.30396355092701331 - 1.0 : 0.0;
    const int wk = nw_akc(a);
    if (nwr) {  // (since format 187; the subband below's surprise since format 188)
      const double bb2 = nw_bb[ch][b] * nw_bb[ch][b];
      if (nrl && b > 0 && s.abits[ch][b - 1]) {
        const double z = nw_z[ch][b - 1][j & 7];
        nhz = bb2 * (z * z - 1.0);
        nhy = bb2 * (nw_zb1(ch, b, j & 7) - 1.0);
      }
      if (nrl && ch - 1 >= r.ch0() && b < r.nvqsub[ch - 1] && s.abits[ch - 1][b] && !bound[ch - 1]) {  // (since format 189)
        const double z = nw_z[ch - 1][b][j & 7];
        nhc = bb2 * (z * z - 1.0);
      }
      if (nrl && ch - 2 >= r.ch0() && b < r.nvqsub[ch - 2] && s.abits[ch - 2][b] && !bound[ch - 2]) {  // (since format 190)
        const double z = nw_z[ch - 2][b][j & 7];
        nh3 = bb2 * (z * z - 1.0);
      }
      if (nrl && wm >= 0.0) nhw = bb2 * wq;  // (since format 239)
      if (nrl && wm2 >= 0.0) nhw2 = bb2 * wq2;
      const double t = bb2 + nw_hl[ch] * nhv + nw_hd[ch] * nhd + nw_hz[ch] * nhz + nw_hc[ch] * nhc + nw_h3[ch] * nh3 + nw_hy[ch] * nhy +
                       nw_hw[ch][wk] * nhw + nw_hw2[ch][wk] * nhw2;
      nsh = sqrt(t < 0.25 * bb2 ? 0.25 * bb2 : t);
      const double q = t / bb2;  // (since format 225 smn's vi: 0-7 under 0.8, 1.1, 1.5, 2, 3, 5, 9, more)
      D.vi = q < 0.8 ? 0 : q < 1.1 ? 1 : q < 1.5 ? 2 : q < 2.0 ? 3 : q < 3.0 ? 4 : q < 5.0 ? 5 : q < 9.0 ? 6 : 7;
    }
    // (since format 258 the loop predictor's part, loops.inc: the subband's 8 samples' corrections,
    // lpy in their scales, and those' factors, lpr; the fit's value and scale by them)
    if (NWP && !(j & 7)) {
      if (!loops.at(ch, t0 + j)) {
        U32 m = 0;
        for (int k = 0; k < r.nvqsub[ch]; k++) m |= (U32)(s.abits[ch][k] > 0) << k;
        loops.begin(ch, t0 + j, m);
      }
      loops.band(b);
    }
    const double lps = NWP ? (double)loops.scale(j & 7) : 0.0;  // (0 without lags)
    const bool lpo = lps > 0.0;
    const double lpr = lpo ? lps : 1.0, lpy = lpo ? (double)loops.shift(j & 7) : 0.0;
    const double nws = lsj * nsh, nwsL = nws * lpr;
    double nwdL = nwd;
    S64 nwqL = nwq;
    if (lpo && nwr) {
      nwdL = nwd + lpy * nws;
      nwdL = nwdL > (double)lo ? nwdL : (double)lo;
      nwdL = nwdL < (double)hi ? nwdL : (double)hi;
      nwqL = nw_llround(nwdL);
    }
    if (nwr) {  // (the residual's: its spread, floor(2 log2) + 5 by frexp(), exact)
      int e2;
      const double lbs = nw_bs[ch][b] * lpr;
      const double mt = nw_frexp(lbs, &e2);  // (the slow spread's, since format 172)
      const double t = fabs(nwdL - (double)nwqL) / lbs;  // (nr: how far the fit's value from its index)
      D.ql = 1 + clip(2 * e2 + (mt >= 0.70710678118654752440 ? 1 : 0) + 3, 0, 20);
      D.nr = t < 0.05 ? 15 : t < 0.12 ? 14 : t < 0.25 ? 13 : 12;
      D.m1 = imin(nw_r1[ch][b] - 1, 21) + 23 * (nw_r1[ch][b] == 0);  // (22 for 0: a select, as code_index_nw()'s)
      D.m2 = imin(nw_r2[ch][b] - 1, 21) + 23 * (nw_r2[ch][b] == 0);
      const double q3 = fabs(nwdL) / lbs;
      int e3 = 0;
      const double m3 = q3 > 0.0 ? nw_frexp(q3, &e3) : 0.0;
      D.nl = q3 > 0.0 ? clip(2 * e3 + (m3 >= 0.70710678118654752440 ? 1 : 0) + 6, 0, 15) : 0;
      D.pk = !(ch - 1 >= r.ch0() && b < r.nvqsub[ch - 1] && s.abits[ch - 1][b]);
    }
    // (since format 182, above ABITS 2 where the fit isn't taken: the indexes' costs as coded and as
    // the z path's logistic would have them, to PKZ_N of them at the ABITS; then that path where
    // cheaper. Without their WAVs the 55 streams 30903 bytes smaller: `sur/s.dts` 28196, on at ABITS
    // 3-8, 10-12 and 14-16; FFmpeg's encodes 39-1150 each; `f4.dts` the same, off at every ABITS,
    // where its lattice codes as mode 0 at half the z path's cost or less. On 20 streams, from 256,
    // 1024 or 2048 indexes 27210, 30614 and 30348 bytes smaller against 512's 30864 (at 256
    // `e16.dts` 136 bigger); the z path at every ABITS, no switch, 103792 bigger (`f4.dts` 105735,
    // `e16.dts` 24440; `sur/s.dts` 22913 smaller); the peak rule's cells by ABITS to 26, 29985 smaller.
    // Since format 183 mode 0's cost by the coder's length (coded_len()), and the z path where its
    // price less a 256th of it is the less: the logistic's price runs 0-1.1% over what the z path
    // codes (`sur/s.dts`'s at ABITS 3-15), format 182's sum of rounded logs (lg2tab's, down) as far
    // over smp's; at par, `sur/s.dts` 6530 bytes bigger, less a 128th or 64th, 2932 and 5427)
    const bool pkm = pk_ok && a > 2 && !nwr && !pkz_on[pka] && pkz_n[pka] < PKZ_N;
    const bool nwz = nwp && !nwr && ss > 0 && (nwok || nwpk);
    const double* const nwk_c = nw_ck[ch][nw_akc(a)];  // (since format 233)
    const double zc = nwz ? nwd0 * (nwg * (1.0 + nwk_c[0]) + (1.0 - nwg) * nwk_c[1]) : 0.0;
    S64 zq = nw_llround(zc), zs = zc < (double)zq ? -1 : 1;
    double zcL = zc;
    double zsc = 0.0;
    int zb = 8;
    double zse = zsc, zwf = 1.0, zwu = 1.0;  // (since format 239 the z path's scale's factor by wq and wq2, its square zwu)
    if ((wm >= 0.0 || wm2 >= 0.0) && (nwz || nwk)) {
      const double u = 1.0 + nw_zw[ch][wk] * wq + nw_zw2[ch][wk] * wq2;
      zwf = sqrt(u < 0.25 ? 0.25 : u), zwu = u;
    }
    if (nwz) {
      // (since format 184, by a cell's rule, the scale ktq times 2^(NW_ZU u): u where the subband's
      // last part fell, by its RMS (nw_u's, format 183's), against this part's scale factor, in the
      // log2 of the RMS, within half the table's step there; 2^x by the first terms of its series.
      // With the spreads by the scale factor's 3/8 power (nw_qr), without their WAVs the 55 streams
      // 14568 bytes smaller, `s.2.dts`'s whole core 10396; on 20 streams NW_ZU alone at 0.4, 0.5,
      // 0.6, 0.75 2934, 3401, 3713 and 4000 smaller, at 0.75 `padded.dts` 89 bigger)
      double ktz = ktq;
      if (nwok && nw_us[ch][b] > 0) {
        const int tz = s.tmode[ch][b], pz = tz && (j >> 3) >= tz ? 1 : 0, sz = s.scale[ch][b][pz];
        const double lr = nw_step_lrt(r.shuff[ch] == 6, sz);
        double up = (double)(nw_us[ch][b] - 1) + nw_u[ch][b][0] - (double)sz;
        up = up < -0.5 ? -0.5 : up > 0.5 ? 0.5 : up;
        const double y = NW_ZU * up * lr * 0.69314718055994531;
        ktz = ktq * (1.0 + y * (1.0 + y * (0.5 + y * (1.0 / 6.0 + y / 24.0))));
      }
      const double ms = nwok ? nw_g() * ktz * ktz : nwc.ks / nwc.kn * (double)hi * (double)hi;
      zsc = 0.55132889542179204 * sqrt(ms + 1.0 / 12.0);
      if (b) zb = nw_zbs(ch, b, j & 7, zxid);
      zse = zsc * nw_za[ch][zb] * nw_zc[ch] * zwf;
      if (lpo) {
        zcL = zc + lpy * zse;
        zcL = zcL > (double)lo ? zcL : (double)lo;
        zcL = zcL < (double)hi ? zcL : (double)hi;
        zq = nw_llround(zcL), zs = zcL < (double)zq ? -1 : 1;
      }
      const double zsL = zsc * lpr;
      int e2;
      const double mt = nw_frexp(zsL / NW_LS, &e2);
      D.ql = 1 + clip(2 * e2 + (mt >= 0.70710678118654752440 ? 1 : 0) + 3, 0, 20);
      D.nr = 0;
      D.m1 = imin(nw_r1[ch][b] - 1, 21) + 23 * (nw_r1[ch][b] == 0);  // (22 for 0: a select, as code_index_nw()'s)
      D.m2 = imin(nw_r2[ch][b] - 1, 21) + 23 * (nw_r2[ch][b] == 0);
      const double q3 = fabs(zcL) * NW_LS / zsL;
      int e3 = 0;
      const double m3 = q3 > 0.0 ? nw_frexp(q3, &e3) : 0.0;
      D.nl = q3 > 0.0 ? clip(2 * e3 + (m3 >= 0.70710678118654752440 ? 1 : 0) + 6, 0, 15) : 0;
      D.pk = !(ch - 1 >= r.ch0() && b < r.nvqsub[ch - 1] && s.abits[ch - 1][b]);
    }
    int how;
    // (cb: how many of the channel's last 32 missed, 0, 1-2, 3-7, more (0, 1, 2-3, more before format
    // 74): where the WAV isn't what the encoder had, as in the frames after a cut stream's start (its
    // decoder's state not the encoder's), nearly all of a channel's indexes miss by a step or two
    // for a while; its subbands' own last 8 tell it 32 times later)
    const int pc = __builtin_popcount(chm[ch]);
    // (where the core has little of the decode's values, the index of the fit's value (je_one()),
    // where it isn't the audio's and has been the core's more than 3/4 of the time, the second guess,
    // and the hit's cell by whether it is: `96-24.dts`'s subband 30's misses 0.6% where it is, 9.2%
    // where not, and then that one 99.5% of the time; its core 1.1% smaller)
    int jd = 0;
    S64 qe = 0;
    const S64 xid = tframe * 8 + (&s - r.sub);
    const int xm = bnd && xm_id[b][j] == xid ? xm_cnt[b][j] : 0;
    const bool je = bnd && x96a && ss_rule() && jx_low(b) && je_on(ch, b);
    if (je) {
      S128 d1;
      S64 o1;
      qe = requant(je_one(ch, b, j) - shl64(pred, AQ_F), ss, lo, hi, &d1, &o1);
      if (qe != qp && (U64)je_qn[b][1] * 4 > (U64)je_qn[b][0] * 3) jd = 1, alt = qe;
    }
    // (a lossless WAV's nearness against the level at the sample, at the core's rate the level along
    // the subband's FFT path)
    const S64 lv = !dw ? bind.up == 1 ? plev[ch][b][j] : tlev[ch][j] : 0;
    const S128 hu = !dw ? (S128)lv << 22 : (S128)(wav->bps == 2 ? 256 : 1) << (38 + DW_HC);
    // (since format 162 the RMS rule's budget, ABITS 2 or more: the index's weight by how likely
    // the m after it in its part then put the part's energy in its cell, nw_bud(); at ABITS 1 too, 9
    // streams without their WAVs 0.03% bigger, every one bigger: there a part's energy lies in its
    // cell 81-89% of the time, at 9 or more 96-98%)
    NwBud bud;
    bool bon = false;
    // (since format 225 smn's context bu, the budget's state: 0 none, 1 the last value of its 8 or
    // part, 2-6 one to five before it, 7 six or more; bk its kind: 1 the louder 8's rule, 2 the RMS
    // rule's part, 3 the peak rule's, its peak short of the cell, 4 reached; bp the budget's
    // pressure, the middle of what the rest may take over what they would at the cell's middle
    // (0 none or the peak rule's, 1-7 under 1/4, 1/2, 0.8, 1.25, 2, 4, more); bq the peak rule's, where
    // the part's peak is short of the cell, how likely it then reaches it (R: 0 none, 1-7 under 0.1, 0.25,
    // 0.5, 0.75, 0.9, 0.97, more)
    int bum = -1;
    auto bpr = [](double rho) { return rho < 0.25 ? 1 : rho < 0.5 ? 2 : rho < 0.8 ? 3 : rho < 1.25 ? 4 : rho < 2.0 ? 5 : rho < 4.0 ? 6 : 7; };
    // (since format 164, by the louder 8's rule, each index of ABITS 2 or more by how likely the rest
    // of its 8-block then keep that block's energy under its cell's upper end, and, where no 8-block
    // before it in the part has reached the lower end: at the part's last, put it in the cell; before
    // it, in the cell or under it as often as a later 8-block then has reached it (the chi-square
    // of the block's rest as nw_bud()'s, lam the lower end's weight); its floor 0.005, `dtswavsample
    // 16.wav` 7139 bytes smaller than at 0.02)
    if ((nwr || nwz) && a >= 2 && ss > 0 && nw8) {
      const int nb = kpe - kpb, h = (j >> 3) - kpb, m8 = 7 - (j & 7);
      const double e = nw_be[ch][b], lo2 = kc0 - e, hi2 = kc1 - e, s2 = (lo2 + hi2 + 2.0 * e) / 16.0;
      double lam = 1.0;
      if (nw_bh[ch][b] >= 0) lam = 0.0;
      else if (h < nb - 1) {
        const int k = imin(nb - 1 - h, 3);
        lam = 1.0 - (nw_cr[k] + 0.5) / (nw_ct[k] + 1.0);
      }
      if (hi2 > 0.0 && s2 > 0.0)
        bon = nw_bud(bud, m8, lo2, hi2, s2, nwz ? zq : nwqL, nwz ? zs : nwdL >= (double)nwqL ? 1 : -1, lo, hi,
                     0.005, lam);
      if (bon) bum = m8, D.bk = 1, D.bp = bpr(0.5 * (lo2 + hi2) / (s2 * (double)(m8 + 1)));
    } else if ((nwr || nwz) && a >= 2 && ss > 0 && nwok) {
      const int n = (kpe - kpb) * 8, m = n - 1 - (j - kpb * 8);
      const double c0 = nw_pe[ch][b], lo2 = ke0 - c0, hi2 = ke1 - c0;
      const double s2 = (lo2 + hi2 + 2.0 * c0) / (2.0 * (double)n);
      if (hi2 > 0.0 && s2 > 0.0 && n > 0)
        bon = nw_bud(bud, m, lo2, hi2, s2, nwz ? zq : nwqL, nwz ? zs : nwdL >= (double)nwqL ? 1 : -1, lo, hi, 0.02);
      if (bon) bum = m, D.bk = 2, D.bp = bpr(0.5 * (lo2 + hi2) / (s2 * (double)(m + 1)));
    }
    // (since format 163 the peak rule's budget where the RMS rule's isn't, from 32 parts at the
    // ABITS: an index whose part's peak hasn't reached the cell's lower end p0 weighs, where under
    // it, 0.98 of how often such parts' peaks have then reached it in the m places after, plus
    // 0.02, any past the cell's upper end p1 0.02 (nw_bud_c()); FFmpeg's encodes: at ABITS 1-6
    // 99% of their parts' peaks the top index, at 7-10 within 0.84 of it)
    if (!bon && (nwr || nwz) && nwp && ss > 0 && kpe > kpb && hi > 0 && nwc.n >= 32.0) {
      const S64 p0 = ((S64)nwc.p0 * hi + 63) / 64;
      const S64 p1 = nwc.p1 >= NW_PH - 1 ? (S64)1 << 60 : (((S64)nwc.p1 + 1) * hi - 1) / 64;
      const int m = (kpe - kpb) * 8 - 1 - (j - kpb * 8);
      const bool got = nw_pk[ch][b] >= p0;
      const double R = m ? (nwc.rc[m] + 0.5) / (nwc.rt[m] + 1.0) : 0.0;
      bon = nw_bud_c(bud, got ? 0 : p0, p1 + 1, got ? 1.0 : 0.98 * R + 0.02, 0.02, nwz ? zq : nwqL,
                     nwz ? zs : nwdL >= (double)nwqL ? 1 : -1, lo, hi);
      if (bon) bum = m, D.bk = got ? 4 : 3, D.bq = got ? 0 : R < 0.1 ? 1 : R < 0.25 ? 2 : R < 0.5 ? 3 : R < 0.75 ? 4 : R < 0.9 ? 5 : R < 0.97 ? 6 : 7;
    }
    D.bu = bon ? 1 + (bum <= 0 ? 0 : bum < 6 ? bum : 6) : 0;
    // (since format 225 both paths' logistics where both can code it, the one not taken's as it would
    // have been: sf, the fit's scale; zc2 and zs2, the z path's centre and scale; since format 226
    // where the z path codes it, the fit's weight in the mixture, mxw, its centre and scale in the z
    // path's terms, mxc and mxs; since format 234 the weight before its limits, mxu, and nw_qb's index, mqk)
    double nshf = nsh, sf = 1.0, zs2 = zse, zc2 = 0.0, mxw = 0.0, mxc = 0.0, mxs = 1.0, mxu = 0.0;
    int mqk = 0;
    if (nwk) {
      if (!nwr) {
        const double bb2 = nw_bb[ch][b] * nw_bb[ch][b];
        double hz = 0.0, hc = 0.0, h3 = 0.0, hy = 0.0;
        if (nrl && b > 0 && s.abits[ch][b - 1]) {
          const double z = nw_z[ch][b - 1][j & 7];
          hz = bb2 * (z * z - 1.0);
          hy = bb2 * (nw_zb1(ch, b, j & 7) - 1.0);
        }
        if (nrl && ch - 1 >= r.ch0() && b < r.nvqsub[ch - 1] && s.abits[ch - 1][b] && !bound[ch - 1]) {
          const double z = nw_z[ch - 1][b][j & 7];
          hc = bb2 * (z * z - 1.0);
        }
        if (nrl && ch - 2 >= r.ch0() && b < r.nvqsub[ch - 2] && s.abits[ch - 2][b] && !bound[ch - 2]) {
          const double z = nw_z[ch - 2][b][j & 7];
          h3 = bb2 * (z * z - 1.0);
        }
        const double hw = nrl && wm >= 0.0 ? bb2 * wq : 0.0, hw2 = nrl && wm2 >= 0.0 ? bb2 * wq2 : 0.0;
        const double t = bb2 + nw_hl[ch] * nhv + nw_hd[ch] * nhd + nw_hz[ch] * hz + nw_hc[ch] * hc + nw_h3[ch] * h3 + nw_hy[ch] * hy +
                         nw_hw[ch][wk] * hw + nw_hw2[ch][wk] * hw2;
        nshf = sqrt(t < 0.25 * bb2 ? 0.25 * bb2 : t);
      }
      sf = lsj * nshf;
      zc2 = nwg * nwd0;
      if (!nwz) {
        double ktz = ktq;
        if (nwok && nw_us[ch][b] > 0) {
          const int tz = s.tmode[ch][b], pz = tz && (j >> 3) >= tz ? 1 : 0, sz = s.scale[ch][b][pz];
          const double lr = nw_step_lrt(r.shuff[ch] == 6, sz);
          double up = (double)(nw_us[ch][b] - 1) + nw_u[ch][b][0] - (double)sz;
          up = up < -0.5 ? -0.5 : up > 0.5 ? 0.5 : up;
          const double y = NW_ZU * up * lr * 0.69314718055994531;
          ktz = ktq * (1.0 + y * (1.0 + y * (0.5 + y * (1.0 / 6.0 + y / 24.0))));
        }
        const double ms = nwok ? nw_g() * ktz * ktz : nwc.ks / nwc.kn * (double)hi * (double)hi;
        const double z0 = 0.55132889542179204 * sqrt(ms + 1.0 / 12.0);
        const int zb2 = b ? nw_zbs(ch, b, j & 7, zxid) : 8;
        zs2 = z0 * nw_za[ch][zb2] * nw_zc[ch] * zwf;
      } else {
        mqk = nw_akc(a) * 9 + zb;
        const double dq = (nw_dq[ch][b] + nw_qb[ch][mqk]) * 0.69314718055994531;
        const double w = dq >= 0.0 ? nw_tail(dq) : 1.0 - nw_tail(-dq);  // (1 / (1 + 2^dq))
        mxu = w;
        if (w >= NW_QL) mxw = w < NW_QH ? w : NW_QH, mxc = (double)zs * (nwd + lpy * sf - (double)zq), mxs = sf * lpr;
      }
    }
    if (nwr) {  // (the residual toward the fit's own value positive)
      const S64 sg = nwdL < (double)nwqL ? -1 : 1, rlo = sg > 0 ? lo - nwqL : nwqL - hi,
                rhi = sg > 0 ? hi - nwqL : nwqL - lo;
      // (since format 225 smn's rs, the sign of the subband's last residual from the fit's value, and
      // cs, that of the channel before's fit error of the sample past a quarter of a step: 0 none, 1
      // the fit's side, 2 the other)
      D.rs = nw_rs[ch][b] ? (nw_rs[ch][b] == sg ? 1 : 2) : 0;
      if (ch - 1 >= r.ch0() && b < r.nvqsub[ch - 1] && s.abits[ch - 1][b] && !bound[ch - 1]) {
        const double e = nwc_r[ch - 1][b][j & 7];
        D.cs = e > 0.25 ? (sg > 0 ? 1 : 2) : e < -0.25 ? (sg < 0 ? 1 : 2) : 0;
      }
      v = nwqL + sg * code_index_nw(D, ENC ? sg * (v - nwqL) : 0, rlo, rhi, &how, 0, sg * (nwdL - (double)nwqL),
                                    nwsL, nw_cx(nwqL, sg, s.pmode[ch][b]), bon ? &bud : nullptr);
      const double ez = ((double)v - nwd) / nws;
      if (NWP) loops.learn(j & 7, ez);
      if (lpo) {
        const double e = fabs((double)v - (nwd + lpy * nws)), is = 1.0 / nwsL;
        loops.learn_scale(j & 7, nw_dgs(e, is, e * is));
      }
      nw_zx[ch][b][j & 7] = fabs(ez), nw_zxi[ch][b][j & 7] = zxid;
      nw_wput(ch, b, j & 7, zxid, nw_zx[ch][b][j & 7]);
    } else if (nwz) {  // (the same about the shrunk fit's value)
      const S64 rlo = zs * ((zs > 0 ? lo : hi) - zq), rhi = zs * ((zs > 0 ? hi : lo) - zq);  // (zs 1 or -1)
      v = zq + zs * code_index_nw(D, ENC ? zs * (v - zq) : 0, rlo, rhi, &how, 1, zs * (zcL - (double)zq), zse * lpr,
                                  nw_cx(zq, zs, s.pmode[ch][b]), bon ? &bud : nullptr, mxw, mxc, mxs);
      const double ez = ((double)v - zc) / zse;
      if (NWP) loops.learn(j & 7, ez);
      if (lpo) {
        const double e = fabs((double)v - (zc + lpy * zse)), is = 1.0 / (zse * lpr);
        loops.learn_scale(j & 7, nw_dgs(e, is, e * is));
      }
      nw_zx[ch][b][j & 7] = fabs(ez), nw_zxi[ch][b][j & 7] = zxid;
      nw_wput(ch, b, j & 7, zxid, nw_zx[ch][b][j & 7]);
    } else {
      const S64 len0 = pkm ? c->coded_len() : 0;
      const int cbc = pc >= 8 ? 3 : pc >= 3 ? 2 : pc >= 1 ? 1 : 0;
      dpl.on = bnd && dok;
      if (dpl.on) {
        const S64 n = dhi - dlo + 1, ady = dy < 0 ? -dy : dy;
        const double ru = dv_r[ch][b] * (1.0 / 65536);  // (the RMS in LSBs: dv_r in 2^-AQ_F)
        const int nb = bit_len((U64)n), lr = imin(bit_len((U64)(ru * 4.0)), 15);
        const int ld = imin(bit_len((U64)(((double)ady + 0.5) * 8.0 / (ru + 0.25))), 15);
        dpl.lo = dlo, dpl.hi = dhi, dpl.dy = dy > 0 ? 1 : dy < 0 ? -1 : 0, dpl.sg = dsg, dpl.ch = ch, dpl.b = b;
        dpl.cx = dpl_cx(b, dy, n), dpl.hk = D.hm + 4 * gk, dpl.cb = cbc;
        dpl.ka = imin(a, 15) * 16 + lr, dpl.kj = (j & 7) * 32 + dpl_hl[ch][b], dpl.kd = imin(a, 15) * 16 + ld;
        dpl.mr = nb < 3 ? 0 : nb < 5 ? 1 : nb < 8 ? 2 : 3, dpl.kr = kr;
        dpl.zon = rzon, dpl.zc = rq, dpl.zs = rzs;
      }
      v = code_index(D, v, bnd, qp, alt, lo, hi, &how, &hcal[b], dist, hu, cbc + 4 * jd, bnd ? (S128)ss << AQ_F : 0,
                     __builtin_popcount(miss[ch][b]), xm > 0);
      dpl.on = 0;
      if (pkm) {
        const double zm = nwg * nwd0, zz = 0.55132889542179204 * sqrt(nwc.ks / nwc.kn * (double)hi * (double)hi + 1.0 / 12.0);
        const double iz = 1.0 / zz;
        auto F = [&](double x) { const double t = (x - zm) * iz; return t >= 0.0 ? 1.0 - nw_tail(t) : nw_tail(-t); };
        const double tot = F((double)hi + 0.5) - F((double)lo - 0.5), pv = F((double)v + 0.5) - F((double)v - 0.5);
        const double q = tot > 0.0 ? pv / tot * 281474976710656.0 : 0.0;  // (2^48)
        const U64 qi = q >= 1.0 ? (q < 281474976710656.0 ? (U64)q : (U64)1 << 48) : 1;
        pkz_cz[pka] += ((S64)48 << 16) - lg2tab.log2x(qi), pkz_c0[pka] += c->coded_len() - len0;
        if (++pkz_n[pka] == PKZ_N) pkz_on[pka] = pkz_cz[pka] - (pkz_cz[pka] >> 8) < pkz_c0[pka];
      }
    }
    if (nwk) {  // (since format 225 the fit's price less the z path's: one log2, of the ratio of the masses)
      const double pz = nw_lmass(zc2 + lpy * zs2, zs2 * lpr, (double)v),
                   pf = nw_lmass(nwd + lpy * sf, sf * lpr, (double)v);
      const double d = nw_log2(pz / pf);
      if (nwz) {  // (since format 234 the mixture's bias)
        double& q = nw_qb[ch][mqk];
        q -= NW_QBE * (pf - pz) * mxu * (1.0 - mxu) / (mxu * pf + (1.0 - mxu) * pz);
        q = q < -8.0 ? -8.0 : q > 8.0 ? 8.0 : q;
      }
      if (nwk4) nw_dk[ch][b] = nw_dk[ch][b] * (1.0 - NW_KD) + d;
      nw_dq[ch][b] = nw_dq[ch][b] * (1.0 - NW_QD) + d;
    }
    if (nwp) {  // (the fit's sums, in steps, and its refit; the distances, the residual's length)
      if (ss > 0) {
        const double sc = 4194304.0 / (double)ss, ys = (double)clip23((S64)dequantize((S32)v, ss) + pred) * sc;
        // (since format 171 the sample's weight's root, NW_WG's, on h and y: scw, ysw)
        const double ew = ys - nwy * sc, bw = nw_bb[ch][b], wr = 1.0 / sqrt(bw * bw + NW_WG * ew * ew);
        const double scw = sc * wr, ysw = ys * wr;
        if (nw_sc[ch][b] >= NW_XS0) {  // (since format 229 the quick fits')
          NwFitT<NW_XN>& f = nw_fx[ch][b];
          NwFitT<NW_X2N>& g = nw_fx2[ch][b];
          double hh[NW_XN];
          for (int k = 0; k < NW_XN; k++) hh[k] = nwhx[k] * scw;
          nw_add(f, hh, ysw), nw_add(g, hh + NW_XO, ysw);
          if (++f.n == NW_K) f.n = 0, nw_xrefit(f, NW_XLK);
          if (++g.n == NW_K) g.n = 0, nw_xrefit(g, NW_X2LK);
        }
        if (nx3f) nw_x3learn(nw_fx3[ch][b], nw_qx3[ch][b], nwhx3, scw, ysw, NW_X3S);  // (since format 230)
        if (nwl) {  // (the long fit's, and the two fits' errors)
          // (since format 193 into the short regressors' rows alone where lean and its ABITS under
          // 2, since format 243 from subband 1 to NW_BL - 1 too where it's under 3)
          const bool part = (lean && a <= 1) || (b && b < NW_BL && a <= 2);
          // (since format 242 under NW_BS the block's errors by the fit's older weights and its
          // own, its weights before the block's refit, and after it the rate's update: nw_afupd())
          const bool af = b < NW_BS;
          double* const wc = !af ? nullptr : b ? nw_fl[ch][b].w : nw_f0[ch].w;
          const int NN = b ? NW_NG : NW_NG0;
          const bool be = af && (b ? nw_fl[ch][b].n : nw_f0[ch].n) + 1 == NW_K;
          alignas(32) double wt[NW_NG0];
          if (af) {
            if (!part && nw_afu[ch][b] >= NW_AFW) {  // (where nw_afupd() takes them)
              double yo, yo2;
              nw_dot2(nw_afo[ch][b], nw_afo2[ch][b], nwh, NN, yo, yo2);
              double* const e = nw_afe[ch][b];
              const double eo = (ys - yo * sc) * wr, eo2 = (ys - yo2 * sc) * wr, en = (ys - nwyl * sc) * wr;
              e[0] += eo * eo, e[1] += eo2 * eo2, e[2] += en * en;
            }
            if (be) memcpy(wt, wc, NN * sizeof(double));
          }
          const double lkb = nw_aflk > 0.0 ? nw_aflk : NW_LKL;
          if (b >= NW_BL) nw_learn_l(nw_fu[ch][b - NW_BL], nw_qhu[ch][b - NW_BL], nwhu, scw, ysw, part, a, b, lean, nullptr, lkb);
          else if (b) nw_learn_l(nw_fl[ch][b], nw_qh[ch][b], nwh, scw, ysw, part, a, b, lean, b < NW_BS ? nw_lf[ch][b - 1] : nullptr, lkb);
          else nw_learn_l(nw_f0[ch], nw_qh0[ch], nwh, scw, ysw, part, a, b, lean, nw_lf0[ch], lkb);
          if (be) nw_afupd(ch, b, NN, wt, wc);
          const double el = ys - nwyl * sc, es = ys - nwys * sc;
          nw_el[ch][b] += (el * el - nw_el[ch][b]) / 64.0, nw_es[ch][b] += (es * es - nw_es[ch][b]) / 64.0;
        } else {
          NwFit& f = nw_f[ch][b];
          double* const hh = nw_qs[ch][b][f.np];
          for (int k = 0; k < NW_NS; k++) hh[k] = nwh[k] * scw;
          nw_add_c(f, hh, ysw);
          f.ha = (U8)(a > f.ha ? a : f.ha);
          if (++f.n == NW_K) {
            f.n = 0;
            nw_flush_d<NW_NS, true>(f, nw_qs[ch][b], NW_LK);
            if (f.ha > 1 || !lean || ++f.hq >= NW_RQ) f.hq = 0, nw_refit(f);
            else nw_forget(f, NW_LK);
            f.ha = 0;
          }
        }
        if (nwcs)  // (since format 192 before the cascade's start its rings alone, as they'd be)
          nwc_e[ch][b][nwc_p[ch][b]++ & (NWC_K - 1)] = nwc_r[ch][b][j & 7] = (ys - nwy * sc) / sc;
        else {  // (the cascade's: the NLMS fit's step by the error with the other part's value too where
           // that has been the better, the mean squares, the least squares fit's sums, the rings)
          const double e1 = ys - nwy * sc, eo = e1 - nwco, e1o = e1 - nwc1;
          double* const ms = nwc_ms[ch][b];
          const double h[NWB_N] = {nwco, nwcx, nwb_x(nwl, nwy, nwo, sc), (nwyx - nwy) * sc, (nwyx2 - nwy) * sc,
                                   nx3f ? (nwyx3 - nwy) * sc : 0.0};
          const double m2u = ms[MS_2S] < ms[MS_2] ? ms[MS_2S] : ms[MS_2], b2 = bw * bw;
          const double eu = m2u < ms[MS_O] ? e1o - nwcx : e1o;
          // (since format 186 each fit by its own error; since format 187 the steps' weight s / sqrt(s^2 + NWC_RK e^2))
          const NwV ex = e1 - nv_ld(nwcm), ev = nv_all(m2u) < nv_ld(ms) ? ex - nwcx : ex;
          const NwV mu4 = {nwc_mux(0), nwc_mux(1), nwc_mux(2), nwc_mux(3)};
          nwc_step(nwc_w[ch][b], nwc_wx[ch][b], nwx, NWC_MU * eu * bw / (nwen * sqrt(b2 + NWC_RK * eu * eu)),
                   mu4 * ev * bw / (nwen * nv_sqrt(b2 + NWC_RK * ev * ev)));
          const double gb = NWC_GS * b2;
          auto gm = [gb](double* m, NwV e) {
            const NwV q = e * e, o = nv_ld(m);
            nv_st(m, o + (q / (gb + q) - o) * (1.0 / NWC_GR));
          };
          gm(ms, ex), gm(ms + 4, NwV{e1, e1o, eo, eo - nwcxf});
          gm(ms + 8, NwV{eo - nwcxs, e1 - nwbv, e1 - nwbf, e1 - h[3]});
          gm(ms + 12, NwV{e1 - h[4], e1 - h[5], 0.0, 0.0});
          if (ch - 1 >= r.ch0() || nw_xc(r, ch - 1)) {
            const double t = eo;
            double* const R = nwc_R[ch][b];
            double* const c = nwc_c[ch][b];
            double* const Rs = nwc_Rs[ch][b];
            double* const cs = nwc_cs[ch][b];
#ifdef DTSD_AVX2
            // (the AVX2 build's: the entries 4 at a time, each by the same products and sums)
            nw_tri4(R, Rs, c, cs, nwxc, t, NWC_LAM, NWC_LAM2);
#else
            for (int i = 0, ri = 0; i < 4; ri += ++i) {
              for (int k = 0; k <= i; k++) {
                const double hh = nwxc[i] * nwxc[k];
                R[ri + k] = NWC_LAM * R[ri + k] + hh, Rs[ri + k] = NWC_LAM2 * Rs[ri + k] + hh;
              }
              const double ht = nwxc[i] * t;
              c[i] = NWC_LAM * c[i] + ht, cs[i] = NWC_LAM2 * cs[i] + ht;
            }
#endif
          }
          {  // (the blend's sums)
            double* const R = nwb_R[ch][b];
            double* const c = nwb_c[ch][b];
            double* const Rf = nwb_Rf[ch][b];
            double* const cf = nwb_cf[ch][b];
#ifdef DTSD_AVX2
            // (the AVX2 build's: the entries 4 at a time, each by the same products and sums)
            nw_tri6(R, Rf, c, cf, h, e1, NWB_LAM, NWB_LAM2, nx3f);
#else
            for (int i = 0, ri = 0; i < (nx3f ? NWB_N : NWB_N - 1); ri += ++i) {
              for (int k = 0; k <= i; k++) {
                const double hh = h[i] * h[k];
                R[ri + k] = NWB_LAM * R[ri + k] + hh, Rf[ri + k] = NWB_LAM2 * Rf[ri + k] + hh;
              }
              const double he = h[i] * e1;
              c[i] = NWB_LAM * c[i] + he, cf[i] = NWB_LAM2 * cf[i] + he;
            }
#endif
          }
          nwc_e[ch][b][nwc_p[ch][b]++ & (NWC_K - 1)] = nwc_r[ch][b][j & 7] = e1 / sc;
        }
      } else
        nwc_r[ch][b][j & 7] = 0.0;
      nw_pe[ch][b] += (double)v * (double)v;
      nw_lq += ((a <= 1 ? 65536 : 0) - nw_lq) / 4096;  // (since format 193)
      if (ss > 0 && kpe > kpb) {  // (the louder 8's: the 8-block's energy; at its end, whether it reached the cell)
        nw_be[ch][b] += (double)v * (double)v;
        if ((j & 7) == 7) {
          if (nw_bh[ch][b] < 0 && nw_be[ch][b] >= kc0) nw_bh[ch][b] = (S8)((j >> 3) - kpb);
          if (nw_be[ch][b] > nw_bm[ch][b]) nw_bm[ch][b] = nw_be[ch][b];
        }
        if (a >= 3 && j == kpe * 8 - 1) {  // (the part's end: the share, the ratio, the reach counts)
          const double E8 = nw_bm[ch][b];
          nw_ci += (E8 >= kc0 && E8 <= kc1 ? 1.0 : 0.0) - nw_ci / 256.0, nw_cn += 1.0 - nw_cn / 256.0;
          if (kcm > 0.0) nw_cgs += (E8 - 8.0 / 12.0) / kcm - nw_cgs / 64.0, nw_cgn += 1.0 - nw_cgn / 64.0;
          const int nb = kpe - kpb, f = nw_bh[ch][b] < 0 ? nb : nw_bh[ch][b];
          for (int h = 0; h < f && h < nb - 1; h++) {
            const int k = imin(nb - 1 - h, 3);
            nw_ct[k] += 1.0 - nw_ct[k] / 256.0, nw_cr[k] += (f < nb ? 1.0 : 0.0) - nw_cr[k] / 256.0;
          }
        }
      }
      if (ss > 0 && kpe > kpb && hi > 0) {  // (the peak rule's: the part's peak, where it first reached the cell)
        NwPc& q = nw_pc[nca];
        const S64 av = v < 0 ? -v : v, p0 = ((S64)q.p0 * hi + 63) / 64;
        nw_pk[ch][b] = av > nw_pk[ch][b] ? av : nw_pk[ch][b];  // (a select, as code_index_nw()'s)
        if (nw_pf[ch][b] < 0 && av >= p0) nw_pf[ch][b] = (S8)(j - kpb * 8);
        if (j == kpe * 8 - 1) {  // (the part's end: the counts, the peak's bin, the cell, the mean square)
          const int n = (kpe - kpb) * 8, f = nw_pf[ch][b] < 0 ? n : nw_pf[ch][b];
          for (int i = 0; i < f; i++) {
            const int m = n - 1 - i;
            q.rt[m] += 1.0 - q.rt[m] / 256.0, q.rc[m] += (f < n ? 1.0 : 0.0) - q.rc[m] / 256.0;
          }
          const S64 pk = nw_pk[ch][b];
          for (int i = 0; i < NW_PH; i++) q.h[i] -= q.h[i] / 512.0;
          q.h[pk > hi ? NW_PH - 1 : (int)(pk * 64 / hi)] += 1.0, q.n += 1.0 - q.n / 512.0;
          double c = 0.0;
          int l0 = -1, l1 = NW_PH - 1;
          for (int i = 0; i < NW_PH; i++) {
            c += q.h[i];
            if (l0 < 0 && c >= 0.03 * q.n) l0 = i;
            if (c >= 0.997 * q.n) {
              l1 = i;
              break;
            }
          }
          q.p0 = l0 < 0 ? 0 : l0, q.p1 = l1;
          q.ks += nw_pe[ch][b] / ((double)n * (double)hi * (double)hi) - q.ks / 64.0, q.kn += 1.0 - q.kn / 64.0;
        }
      }
      // (since format 183, at the part's end: where it fell in its cell, by its RMS (its energy over
      // its RMS rule's, its scale factor's square times its samples), its louder 8-block's and its
      // peak index against the top, half the log2 of each over the log2 of the table's step there,
      // within -2..2 (-2 where 0), plus how far its scale factor lies from the subframe's first)
      if (ss > 0 && kpe > kpb && j == kpe * 8 - 1 && ktq > 0.0) {
        const int tm = s.tmode[ch][b], part = tm && (j >> 3) >= tm ? 1 : 0, si = s.scale[ch][b][part];
        const double lr = nw_step_lrt(r.shuff[ch] == 6, si);
        const double t2 = ktq * ktq, d = (double)(si - s.scale[ch][b][0]);
        auto U = [&](double e, double m) {
          if (!(e > 0.0) || !(lr > 0.0)) return d - 2.0;
          const double x = 0.5 * nw_log2(e / (m * t2)) / lr;
          return d + (x < -2.0 ? -2.0 : x > 2.0 ? 2.0 : x);
        };
        nw_u[ch][b][0] = U(nw_pe[ch][b], (double)((kpe - kpb) * 8));
        nw_u[ch][b][1] = U(nw_bm[ch][b], 8.0);
        nw_u[ch][b][2] = hi > 0 ? U((double)nw_pk[ch][b] * (double)nw_pk[ch][b], (double)hi * (double)hi / t2) : 0.0;
        nw_us[ch][b] = (S16)(1 + s.scale[ch][b][0]);
        if (nw_pe[ch][b] > 0.0) {
          const double y = (double)s.scale[ch][b][0] + nw_u[ch][b][0];
          nw_sp[ch][b] = nw_spn[ch][b] ? nw_sp[ch][b] + (y - nw_sp[ch][b]) / 8.0 : y, nw_spn[ch][b] = 1;
        }
      }
      if (a >= 3 && ss > 0 && j == kpe * 8 - 1) {  // (the part's end: whether in its cell, the ratio)
        const double E = nw_pe[ch][b];
        nw_bi += (E >= kt0 && E <= kt1 ? 1.0 : 0.0) - nw_bi / 256.0, nw_bn += 1.0 - nw_bn / 256.0;
        if (kem > 0.0) {  // (the learned cell's histogram and its 3% and 97% points)
          for (int i = 0; i < NW_HB; i++) nw_lh[i] -= nw_lh[i] / 512.0;
          nw_lh[nw_le.bin(E / kem)] += 1.0, nw_ln += 1.0 - nw_ln / 512.0;
          double c = 0.0;
          int lo = -1, hi = NW_HB - 1;
          for (int i = 0; i < NW_HB; i++) {
            c += nw_lh[i];
            if (lo < 0 && c >= 0.03 * nw_ln) lo = i;
            if (c >= 0.97 * nw_ln) {
              hi = i;
              break;
            }
          }
          nw_l0 = lo < 0 ? 0 : lo, nw_l1 = hi;
        }
        if (kem > 0.0) nw_gs += (E - (double)((kpe - kpb) * 8) / 12.0) / kem - nw_gs / 64.0, nw_gn += 1.0 - nw_gn / 64.0;
      }
      nw_ha[ch][b] += fabs((double)v - nwg * nwd0) - nw_ha[ch][b] / 64.0;
      nw_hb[ch][b] += fabs((double)v - nwd0) - nw_hb[ch][b] / 64.0;
      nw_hs[ch][b] += (double)v * nwd0 - nw_hs[ch][b] / 64.0, nw_hq[ch][b] += nwd0 * nwd0 - nw_hq[ch][b] / 64.0;
      const double av = (double)(v < 0 ? -v : v), ar = fabs((double)v - nwd);
      const double aru = csk >= 0 ? fabs((double)v - nwdu) : ar;  // (since format 255 the spreads')
      nw_z[ch][b][j & 7] = nwr ? ar / nw_bb[ch][b] : 1.0;  // (since format 188)
      // (since format 172 the blend's weight by the gradient of the residual's log-loss at the
      // spread s it was coded at: d/dw of -log p, the logistic's density at x = |r| / (c s), c the
      // logistic's scale (NW_LS before format 173, nw_lsc since), (1 - x tanh(x / 2)) (nw_bf -
      // nw_bs) / s, tanh(x / 2) as 1 - 2 nw_tail(x); since format 173 c by it too, d/d(log c) of
      // -log p being (1 - x tanh(x / 2)); since format 234 every such gradient that of -log of the
      // logistic's mass over the value's bin, nw_dgs()'s, in that one's place)
      if (csk >= 0 && nwr) {  // (since format 255 nw_cs's step, each entry's by its weight)
        const double rsl = 1.0 / (lsj * nsh), e = ((double)v - nwd) * rsl;
        const double th = e >= 0.0 ? 1.0 - 2.0 * nw_tail(e) : 2.0 * nw_tail(-e) - 1.0;
        const double g0 = NW_CSE * th * csg * cse * rsl, g1 = csu * g0, gq = g0 - g1;
        double* const T = nw_cs[ch] + csk;
        auto step = [](double& q, double dq) { q += dq, q = q < -1.0 ? -1.0 : q > 1.0 ? 1.0 : q; };
        step(T[42], g1 * (1.0 - csw)), step(T[48], g1 * csw), step(T[0], gq * (1.0 - csw)), step(T[6], gq * csw);
      }
      if (nwr && ss > 0 && nw_bb[ch][b] >= NW_BM) {
        const double sb = nsh, sl = lsj * sb, x = ar / sl;
        const double gl = nw_dgs(ar, 1.0 / sl, x);  // (since format 234)
        double& w = nw_bw[ch];
        w -= NW_BE * gl / sb * (nw_bf[ch][b] - nw_bs[ch][b]);
        double& l = nw_hl[ch];  // (since format 187 the variances' weights)
        l -= NW_HE * gl / sb * nhv / (2.0 * sb);
        l = l < 0.0 ? 0.0 : l > NW_HL ? NW_HL : l;
        double& ld = nw_hd[ch];
        ld -= NW_HE * gl / sb * nhd / (2.0 * sb);
        ld = ld < 0.0 ? 0.0 : ld > NW_HL ? NW_HL : ld;
        double& lz = nw_hz[ch];  // (since format 188)
        lz -= NW_HZ * gl / sb * nhz / (2.0 * sb);
        lz = lz < 0.0 ? 0.0 : lz > NW_HL ? NW_HL : lz;
        double& lh = nw_hc[ch];  // (since format 189)
        lh -= NW_HZ * gl / sb * nhc / (2.0 * sb);
        lh = lh < 0.0 ? 0.0 : lh > NW_HL ? NW_HL : lh;
        double& l3 = nw_h3[ch];  // (since format 190)
        l3 -= NW_HZ * gl / sb * nh3 / (2.0 * sb);
        l3 = l3 < 0.0 ? 0.0 : l3 > NW_HL ? NW_HL : l3;
        double& ly = nw_hy[ch];  // (since format 233)
        ly -= NW_HZ * gl / sb * nhy / (2.0 * sb);
        ly = ly < 0.0 ? 0.0 : ly > NW_HL ? NW_HL : ly;
        double& lw = nw_hw[ch][wk];  // (since format 239)
        lw -= NW_HWR * gl / sb * nhw / (2.0 * sb);
        lw = lw < 0.0 ? 0.0 : lw > NW_HL ? NW_HL : lw;
        double& lw2 = nw_hw2[ch][wk];
        lw2 -= NW_HWR2 * gl / sb * nhw2 / (2.0 * sb);
        lw2 = lw2 < 0.0 ? 0.0 : lw2 > NW_HL ? NW_HL : lw2;
        w = w < 0.0 ? 0.0 : w > 1.0 ? 1.0 : w;
        double& lc = nw_lsc[ch];
        lc *= 1.0 - NW_LCE * gl;
        lc = lc < NW_LCL ? NW_LCL : lc > NW_LCH ? NW_LCH : lc;
        double& lj = nw_lj[ch][nw_ljg(b)][j & 7];  // (since format 225)
        lj *= 1.0 - NW_LJE * gl;
        lj = lj < NW_LJL ? NW_LJL : lj > NW_LJH ? NW_LJH : lj;
        double& ls = nw_ls[ch][b][j & 7];
        ls *= 1.0 - NW_LSE * gl;
        ls = ls < NW_LJL ? NW_LJL : ls > NW_LJH ? NW_LJH : ls;
        double& la = nw_la[ch][a < 15 ? a : 15];  // (since format 233)
        la *= 1.0 - NW_LAE * gl;
        la = la < NW_LJL ? NW_LJL : la > NW_LJH ? NW_LJH : la;
      }
      if (nwz && zsc > 0.0) {  // (since format 225: zse's multipliers)
        const double x = fabs((double)v - zc) / zse, th = 1.0 - 2.0 * nw_tail(x), g = 1.0 - x * th;
        {  // (since format 233 the centre's gains)
          double* const k = nw_ck[ch][nw_akc(a)];
          const double x1 = nwg * nwd0 / zse, x2 = (1.0 - nwg) * nwd0 / zse;
          const double m = NW_KCE * ((double)v >= zc ? th : -th) / (1.0 + x1 * x1 + x2 * x2);
          k[0] += m * x1, k[1] += m * x2;
          k[0] = k[0] < -1.0 ? -1.0 : k[0] > 1.0 ? 1.0 : k[0];
          k[1] = k[1] < -1.0 ? -1.0 : k[1] > 1.0 ? 1.0 : k[1];
        }
        double& za = nw_za[ch][zb];
        za *= 1.0 - NW_ZE * g;
        za = za < NW_ZAL ? NW_ZAL : za > NW_ZAH ? NW_ZAH : za;
        if (zwu > 0.25 && (wq != 0.0 || wq2 != 0.0)) {  // (since format 239)
          double& zw = nw_zw[ch][wk];
          zw -= NW_ZWR * g * wq / (2.0 * zwu);
          zw = zw < 0.0 ? 0.0 : zw > 2.0 ? 2.0 : zw;
          double& zw2 = nw_zw2[ch][wk];
          zw2 -= NW_ZWR2 * g * wq2 / (2.0 * zwu);
          zw2 = zw2 < 0.0 ? 0.0 : zw2 > 2.0 ? 2.0 : zw2;
        }
        double& zm = nw_zc[ch];
        zm *= 1.0 - NW_ZE * g;
        zm = zm < NW_LJL ? NW_LJL : zm > NW_LJH ? NW_LJH : zm;
      }
      nw_ba[ch][b] += (av - nw_ba[ch][b]) / 64, nw_bs[ch][b] += (aru - nw_bs[ch][b]) / 64;
      nw_bf[ch][b] += (aru - nw_bf[ch][b]) / NW_BF;
      if (nw_ba[ch][b] < 0.3) nw_ba[ch][b] = 0.3;
      if (nw_bs[ch][b] < 0.3) nw_bs[ch][b] = 0.3;
      if (nw_bf[ch][b] < 0.3) nw_bf[ch][b] = 0.3;
      nw_bb[ch][b] = (1.0 - nw_bw[ch]) * nw_bs[ch][b] + nw_bw[ch] * nw_bf[ch][b];
      if (nw_bb[ch][b] < 0.3) nw_bb[ch][b] = 0.3;
      nw_n[ch][b] += nw_n[ch][b] < NW_WARM;
      nw_sc[ch][b] += nw_sc[ch][b] < 255;
      nw_r2[ch][b] = nw_r1[ch][b];
      const S64 vd = v - (nwr ? nwqL : lpo ? nw_llround(nwd + lpy * sf) : nwq);
      const S64 vs = vd >> 63;  // (|vd| by its sign's mask: a select, as code_index_nw()'s)
      nw_r1[ch][b] = (U8)(1 + bit_len((U64)((vd ^ vs) - vs)));
      nw_rs[ch][b] = nwr ? ((double)v > nwdL ? 1 : (double)v < nwdL ? -1 : 0) : 0;
    }
    if (lk) bias_learn(b, xu, X[ch][0][j], shl64(pred, AQ_F), ss, lo, hi, v, qp, alt, dist);
    if (kr && rq != rf) {  // (r16_get()'s index's counts)
      U32* const cc = r16_c[rn][rk];
      cc[0] += v == rf, cc[1] += v == rq;
      if (cc[0] + cc[1] >= 1u << 16) cc[0] >>= 1, cc[1] >>= 1;
    }
    if (kol && qcl != qol) {  // (the closed loop's and the open loop's counts)
      r16_oc[0] += v == qcl, r16_oc[1] += v == qol;
      if (r16_oc[0] + r16_oc[1] >= 1u << 16) r16_oc[0] >>= 1, r16_oc[1] >>= 1;
    }
    if (kr) {  // (the gain: gain 1's and the least squares' indexes counted, and its sums)
      double* const gk = r16_gk[b];
      S64 qg[2];
      for (int k = 0; k < 2; k++) {
        const S64 gg = ((S64)1 << 20) + (k ? r16_gl[b] : 0);
        S128 d4;
        S64 a4;
        const S64 q = requant(r16_gx(rgx, gg) - (pm ? r16_gp(rgs, gg) : 0), ss, lo, hi, &d4, &a4);
        qg[k] = q < dlo ? dlo : q > dhi ? dhi : q;
      }
      gk[0] = gk[0] * R16_GH + (double)(qg[0] == v), gk[1] = gk[1] * R16_GH + (double)(qg[1] == v);
      if (!pm) {
        double* const gs = r16_gs[b];
        const double xs = (double)rgx * 64.0 / (double)ss;  // (the value in steps)
        gs[0] = gs[0] * R16_LAM + xs * (double)v, gs[1] = gs[1] * R16_LAM + xs * xs;
        const double g = (gs[0] + R16_P0) / (gs[1] + R16_P0);
        r16_gl[b] = g < 0.9 || g > 1.1 ? 0 : (S64)(g * 1048576.0 + 0.5) - ((S64)1 << 20);
      }
      r16_g[b] = gk[1] > gk[0] + R16_GM ? r16_gl[b] : 0;
    }
    if (dq && dhi >= dlo) {  // (the places, and the counts)
      if (v >= dlo && v <= dhi) {
        const S64 o = dy == 0 ? (v < 0 ? -v : v) : dy > 0 ? v - dlo : dhi - v;
        U32* const c = dv_pos[dnc][dyc];
        c[o > 7 ? 7 : o]++;
        if (c[0] + c[1] + c[2] + c[3] + c[4] + c[5] + c[6] + c[7] >= 1u << 12)
          for (int k = 0; k < 8; k++) c[k] >>= 1;
      }
      if (dqp != dq0) {
        dv_pq[0] += v == dq0, dv_pq[1] += v == dqp;
        if (dv_pq[0] + dv_pq[1] >= 1u << 16) dv_pq[0] >>= 1, dv_pq[1] >>= 1;
      }
    }
    if (lz) {  // (the fit, its error, the counts)
      double* const w = dv_lw[ch][b];
      const double e = (double)((S64)dequantize((S32)v, ss) + pred) - lzp;
      double& le = dv_le[ch][b];
      le = le < 0.0 ? e * e + 1.0 : le + (e * e - le) / 64.0;
      double en = 1.0;
      for (int k = 0; k < 8; k++) en += lzh[k] * lzh[k];
      for (int k = 0; k < 8; k++) w[k] += 0.05 * e * lzh[k] / en;
      if (lzq != lz0) {
        U32* const q = dv_lq[hq ? 1 : 0];
        q[0] += v == lz0, q[1] += v == lzq;
        if (q[0] + q[1] >= 1u << 16) q[0] >>= 1, q[1] >>= 1;
      }
    }
    if (ds && dsq != ds0) {
      U32* const sq = dv_sq[hq ? 1 : 0];
      sq[0] += v == ds0, sq[1] += v == dsq;
      if (sq[0] + sq[1] >= 1u << 16) sq[0] >>= 1, sq[1] >>= 1;
    }
    if (bnd && ss_rule()) {  // (the offset, where the decoder's value lies near 0)
      const S64 y = (S64)dequantize((S32)v, ss) + pred;
      if (y >= -64 && y <= 64) dv_off[ch][b] += (shl64(y, AQ_F) - X[ch][b][j] - dv_off[ch][b]) >> 6;
    }
    if (bnd && !x96a && b > 0 && b < 31 && ss_rule()) {  // (the noise, where the decoder's near 0)
      const S64 y = (S64)dequantize((S32)v, ss) + pred;
      if (y >= -64 && y <= 64) {
        const double e = (double)(X[ch][b][j] - shl64(y, AQ_F)), e2 = e * e;
        dv_n[ch] = dv_n[ch] < 0.0 ? e2 : dv_n[ch] + (e2 - dv_n[ch]) / 256.0;
      }
    }
    if (bnd && how != 0) {
      if (xm_id[b][j] != xid) xm_id[b][j] = xid, xm_cnt[b][j] = 0;
      xm_cnt[b][j] += xm_cnt[b][j] < 255;
    }
    if (je) {
      je_qn[b][0]++, je_qn[b][1] += qe == v;
      if (je_qn[b][0] >= 1u << 16) je_qn[b][0] >>= 1, je_qn[b][1] >>= 1;
    }
    if (hq) {
      if (qff != qm) qff_c[0] += v == qm, qff_c[1] += v == qff;
      qff_n[0]++, qff_n[1] += v == qff;
      if (qff_c[0] + qff_c[1] >= 1u << 16) qff_c[0] >>= 1, qff_c[1] >>= 1;
      if (qff_n[0] >= 1u << 16) qff_n[0] >>= 1, qff_n[1] >>= 1;
    }
    if (hr) {
      if (qfa != qfr) ffr_c[0] += v == qfa, ffr_c[1] += v == qfr;
      if (ffr_c[0] + ffr_c[1] >= 1u << 12) ffr_c[0] >>= 1, ffr_c[1] >>= 1;
      if (qfa != qfr) ffr_l[0] += v == qfa, ffr_l[1] += v == qfr;
      if (ffr_l[0] + ffr_l[1] >= 1u << 16) ffr_l[0] >>= 1, ffr_l[1] >>= 1;
    }
    miss[ch][b] = (U8)(miss[ch][b] << 1 | (bnd && how != 0));
    if (bnd) chm[ch] = chm[ch] << 1 | (how != 0);
    if (bnd && bind.alt[ch]) {  // (gain_pick()'s counts: the index each pair's audio makes as it is)
      S128 dg;
      S64 ag;
      gh[ch][0] += requant(X[ch][b][j] - shl64(pred, AQ_F), ss, lo, hi, &dg, &ag) == v;
      gh[ch][1] += requant(XO[ch][b][j] - shl64(pred, AQ_F), ss, lo, hi, &dg, &ag) == v;
    }
    n_smp++;
    n_hit += how == 0;
    q2[ch][b] = q1[ch][b];
    q1[ch][b] = 1 + bit_len((U64)(v < 0 ? -v : v));
    qs[ch][b] = (S8)svar(v);
    const S32 y = clip23((S64)dequantize((S32)v, ss) + pred);
    if (cq) {
      U32* const n = qcn[ch][b];
      n[0] += qp0 == v, n[1] += qk == v;
      if (n[0] + n[1] >= 1u << 8) n[0] >>= 1, n[1] >>= 1;
      qcar[ch][b] += (shl64(y, AQ_F) - xv - qcar[ch][b]) >> 1;
    }
    push_y(ch, b, y);
    tw_y[ch][b][j & 7] = y;
    if (tq && qa != qt) {
      if (v == qa) tw_t[0]++;
      else if (v == qt) tw_t[1]++;
      if (tw_t[0] + tw_t[1] >= 1u << 16) tw_t[0] >>= 1, tw_t[1] >>= 1;
    }
    if (x96a) yc[ch][b][fb0 + j] = y;
    if (fx) jx_tally(jx_r[b], v, q0, qf);
    if (b1) {
      jx_tally(b1r, v, q0, q1f);
      b1fit.add(f1, X[ch][b][j] - shl64(y, AQ_F), ss >> 6 > (S64)1 << 22 ? ss >> 6 : (S64)1 << 22);
      if (++b1n >= 64) b1fit.refit(), b1n = 0;
    }
    if (b0) {  // (the fit, and the last values)
      jx_tally(b0r, v, q0, qb);
      b0fit.add(f0, X[ch][0][j] - shl64(y, AQ_F), ss >> 6 > (S64)1 << 22 ? ss >> 6 : (S64)1 << 22);
      if (++b0n >= 64) b0fit.refit(), b0n = 0;
      for (int k = 15; k > 0; k--) b0y[ch][k] = b0y[ch][k - 1];
      for (int k = 7; k > 0; k--) b0w[ch][k] = b0w[ch][k - 1];
      b0y[ch][0] = shl64(y, AQ_F), b0w[ch][0] = X[ch][0][j];
    }
    if (x96a && bnd) {  // (the gain, forgetting as it grows)
      const S64 w = X[ch][b][j];
      jx_yw[b] += (S128)y * w, jx_ww[b] += (S128)w * (w >> AQ_F);
      if (jx_ww[b] > (S128)1 << 100) jx_yw[b] /= 2, jx_ww[b] /= 2;
    }
    return v;
  }
  // An index v (in lo..hi), smp's variables D: whether it is the audio's qp (where pk), whether the
  // one on the other side of the rounding boundary (alt), else its magnitude and sign; *how which
  // (0 the audio's, 1 the other side's, 2 coded)
  // (nt: how near the boundary against the channel's level at the sample, a lossless WAV's: the
  // encoder's arithmetic errs by about the level of all its signal there, its loudest subband's
  // the lesser guess; -1 none: against that, D.nl; su, the unit of D.nr's nearness against the
  // step, 0 none)
  // (hit's and smp's, or hid's and smd's where the WAV is decoded: dw_rule())
  S64 code_index(const M_smp_v& D, S64 v, int pk, S64 qp, S64 alt, S64 lo, S64 hi, int* how, HitCal* hc = nullptr,
                 S128 dist = 0, S128 unit = 0, int cb = 0, S128 su = 0, int hn = -1, bool xm = false) {
    if (!dw_rule()) return code_ix<M_hit_v>(f_hit, f_smp, LV::smp::mt, D, v, pk, qp, alt, lo, hi, how, hc, dist, unit, cb, su, hn, xm);
    M_smd_v E;
#define M_COPY(f) E.f = D.f;
    M_smp_VARS(M_COPY)
#undef M_COPY
    return code_ix<M_hid_v>(f_hid, f_smd, LV::smd::mt, E, v, pk, qp, alt, lo, hi, how, hc, dist, unit, cb, su, hn, xm);
  }
  // A residual v (in lo..hi) from the fit of a channel the WAV doesn't bind: its magnitude and
  // sign, by smn's family (code_q()); since format 160 each decision of its length, of the two bits
  // below its top one and of its sign with the probability a logistic distribution about the fit's
  // value (nc from the residual's 0, toward it positive: 0-1/2) of scale ns gives it, within lo..hi,
  // as the family's outside prediction (its mantissa's further bits by the family alone)
  // the budget's cells (NwBud): the index v's weight, (1 - eps) P(the m indexes after it put the part's
  // energy past this one's in lo2..hi2) + eps, each m's of variance s2 (chi-square), at the cell's
  // middle (nw_bud()): each |v| a cell where hi2 or the index's range has 15 of them at most, else 15
  // cells of like widths to the lesser of the two; eps past hi2. Where m is 0, exact: v^2 in lo2..hi2.
  // False where one cell has them all
  // (nw_bud_c(), since format 163 the peak rule's too: |v| under q0 weighs wl, from q0 to q1 - 1 1, past
  // them eps)
  static bool nw_bud_c(NwBud& bd, S64 q0, S64 q1, double wl, double eps, S64 nwq, S64 sg, S64 lo, S64 hi) {
    const S64 Q = hi > -lo ? hi : -lo;
    const float a = q0 < 1000000000 ? (float)q0 : NW_FAR, b = q1 < 1000000000 ? (float)q1 : NW_FAR;
    const LpV wv = lp_all((float)wl), ev = lp_all((float)eps), o1 = lp_all(1.0f);
    bd.c = (float)(sg > 0 ? -nwq : nwq);
    if (Q <= 14 && nwq <= Q && nwq >= -Q) {
      const LpV j0 = LpV{0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f}, j1 = j0 + 8.0f;
      bd.w[0] = j0 < a ? wv : j0 < b ? o1 : ev, bd.w[1] = j1 < a ? wv : j1 < b ? o1 : ev;
      nw_bud_e(bd, Q > 6), bd.dir = 1;
    } else {  // (the cells as they are, two or three)
      bd.two = bd.dir = 0, bd.r = 0.0f, bd.w[0] = ev, bd.e[0] = lp_all(NW_FAR);
      if (q0 > 0)
        bd.q0 = a, bd.q1 = b, bd.w[0][0] = (float)wl, bd.w[0][1] = 1.0f, bd.e[0][0] = a - 0.5f, bd.e[0][1] = b - 0.5f;
      else bd.q0 = b, bd.q1 = NW_FAR, bd.w[0][0] = 1.0f, bd.e[0][0] = b - 0.5f;
    }
    return Q >= (q0 > 0 ? q0 : q1);
  }
  static INLINE void nw_bud_e(NwBud& bd, bool two) {  // (each |v| a cell: the edges)
    const LpV e = LpV{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f};
    const LpV f = LpV{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, NW_FAR};
    bd.two = two, bd.r = 1.0f, bd.e[0] = two ? e : f, bd.e[1] = f + LpV{8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 0.0f};
  }
  // (since format 164 lam the lower end's weight: 1 the cell, 0 none, between the two the cell's and
  // the part under it, that by 1 - lam)
  static bool nw_bud(NwBud& bd, int m, double lo2, double hi2, double s2, S64 nwq, S64 sg, S64 lo, S64 hi, double eps,
                     double lam = 1.0) {
    if (!m) {
      auto isq = [](double x) {  // (the least integer whose square is x or more)
        if (!(x > 0.0)) return (S64)0;
        S64 r = (S64)sqrt(x);
        while ((double)r * (double)r < x) r++;
        while (r > 0 && (double)(r - 1) * (double)(r - 1) >= x) r--;
        return r;
      };
      const S64 qh = isq(hi2);
      return nw_bud_c(bd, isq(lo2), qh + ((double)qh * (double)qh == hi2 ? 1 : 0), (1.0 - eps) * (1.0 - lam) + eps, eps,
                      nwq, sg, lo, hi);
    }
    // (the m indexes' squares' sum as s2 times a chi-square of 1.5 m degrees of freedom, rounded,
    // of the same mean: lighter-tailed than the normal's, the scale factor following the values'
    // level)
    const S64 Q = hi > -lo ? hi : -lo;
    const int k = (3 * m + 1) / 2;
    const double r = 8.0 * (double)k / (s2 * (double)m);
    const float* const t = nw_chi.row(k < NW_CM ? k : NW_CM, hi2 * r);
    const float zh = (float)(hi2 * r), zl = (float)(lo2 * r), rf = (float)r, em = (float)(1.0 - eps), ef = (float)eps,
                lf = (float)lam;
    const bool lw = lam != 0.0 && lo2 > 0.0;  // (the lower end's where it weighs)
    auto wt = [&](LpV u) {                    // (the weight at squares u)
      LpV p = nw_cdfs(t, zh - u * rf);
      if (lw) p = p - lf * nw_cdfs(t, zl - u * rf);
      return em * lp_max(p, lp_all(0.0f)) + ef;
    };
    bd.c = (float)(sg > 0 ? -nwq : nwq);
    if (Q <= 14 || hi2 < 225.0) {
      const bool two = Q > 6 && (Q <= 14 || hi2 >= 49.0);
      bd.w[0] = wt(LpV{0.0f, 1.0f, 4.0f, 9.0f, 16.0f, 25.0f, 36.0f, 49.0f});
      if (two) bd.w[1] = wt(LpV{64.0f, 81.0f, 100.0f, 121.0f, 144.0f, 169.0f, 196.0f, 225.0f});
      nw_bud_e(bd, two), bd.dir = Q <= 14 && nwq <= Q && nwq >= -Q;
    } else {
      const double rq = sqrt(hi2);
      const float v1 = (float)((rq < (double)Q ? (S64)rq : Q) + 1), g = v1 / 15.0f;
      const LpV j0 = LpV{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f}, far = lp_all(NW_FAR), o1 = lp_all(1.0f),
                z = lp_all(0.0f);
      auto up = [&](LpV x) {  // (the next integer, v1 at most)
        const LpV f = __builtin_convertvector(__builtin_convertvector(x, LpI), LpV);
        return lp_min(f + (f < x ? o1 : z), lp_all(v1));
      };
      const LpV u0 = up(j0 * g), u1 = LP_MIX(up((j0 + 8.0f) * g), far, 0, 1, 2, 3, 4, 5, 6, 8);
      const LpV m0 = (LP_MIX(u0, z, 8, 0, 1, 2, 3, 4, 5, 6) + u0 - 1.0f) * 0.5f,
                m1 = (LP_MIX(u0, u1, 7, 8, 9, 10, 11, 12, 13, 14) + u1 - 1.0f) * 0.5f;
      bd.w[0] = wt(m0 * m0), bd.w[1] = wt(m1 * m1), bd.e[0] = u0 - 0.5f, bd.e[1] = u1 - 0.5f;
      bd.two = 1, bd.dir = 0, bd.r = 15.0f / v1;
    }
    return true;
  }
  // A channel's HF VQ index v (unbound) of subband b, A 1 + the subband's last one (0 none): sdn's
  // flag of whether that one, as side_ix()'s; else by the mixture (hv_w) without it (A2 1 + the
  // subband above's last one, 0 none; z whether the subband's scale factor, coded before, is 0),
  // its 10 bits
  // sent to the coder straight, each by the masses of its node's two halves; then the weights and
  // the counts
  S64 code_hfvq_nw(const CoreRec& r, const CoreSub& s, int ch, int b, S64 v, S32 A, S32 A2) {
    int pv = -1;  // (the last one, left out)
    const int z = s.scale[ch][b][0] == 0;
    if (A) {
      M_sdn_v D;
      D.fld = SF_HFVQ, D.cc = chan_class(ch), D.bd = b, D.lv = vvar(A, kVal), D.pq = 0, D.st = this->sst, D.ac = 8, D.ab = 0;
      D.ec = 9, D.tr = 0, D.sa = D.sb = D.sp = D.sk = 0;
      B::sel(B::f_sdn, D);
      if (B::f_sdn.bit(SN_SAME, ENC && v == A - 1)) {
        this->sst = 1;
        hv_tmake(ch, b);
        hv_add(hv_t0, A - 1), hv_add(hv_tb[b], A - 1), hv_add(hv_tc[ch][b], A - 1), hv_add(hv_tf[ch][b], A - 1, HV_CF);
        hv_add(hv_tq[z], A - 1);
        return A - 1;
      }
      pv = (A - 1) & (HV_N - 1);
    }
    this->sst = A ? 2 : 0;
    // (the guesses' sums: ch-1's and ch-2's at HV_B0, then at HV_B1; since format 190 the last one's,
    // the subband below's and the subband above's last one's, each at HV_B0 and HV_B1)
    const double* g[HV_K] = {};
    int m = 0;
    for (int k = 0; k < 2; k++) {  // (since format 224 an extension pass's channel's by the core's: nw_xc())
      const int e = ch - 1 - k;
      if ((e >= r.ch0() || nw_xc(r, e)) && b >= r.nvqsub[e] && b < r.nsubs[e]) {
        const HvRow* const h = hv_row(s.hfvq[e][b] & (HV_N - 1));
        g[2 + k] = h->c[0], g[4 + k] = h->c[1], m |= 1 << k;
      }
    }
    if (pv >= 0) {
      const HvRow* const h = hv_row(pv);
      g[6] = h->c[0], g[7] = h->c[1], m |= 4;
    }
    if (b - 1 >= r.nvqsub[ch] && b - 1 < r.nsubs[ch]) {
      const HvRow* const h = hv_row(s.hfvq[ch][b - 1] & (HV_N - 1));
      g[8] = h->c[0], g[9] = h->c[1], m |= 8;
    }
    if (A2) {
      const HvRow* const h = hv_row((A2 - 1) & (HV_N - 1));
      g[10] = h->c[0], g[11] = h->c[1], m |= 16;
    }
    // (since format 191 each again by the entries the subframe decodes, where fewer than 32)
    const int ni = nsmp <= 8 ? 0 : nsmp >= 32 ? 3 : nsmp / 8 - 1;
    if (ni < 3) {
      for (int k = 0; k < 2; k++) {
        const int e = ch - 1 - k;
        if ((e >= r.ch0() || nw_xc(r, e)) && b >= r.nvqsub[e] && b < r.nsubs[e]) {
          const HvRow* const h = hv_row(s.hfvq[e][b] & (HV_N - 1), ni);
          g[12 + k] = h->c[0], g[14 + k] = h->c[1];
        }
      }
      if (pv >= 0) {
        const HvRow* const h = hv_row(pv, ni);
        g[16] = h->c[0], g[17] = h->c[1];
      }
      if (b - 1 >= r.nvqsub[ch] && b - 1 < r.nsubs[ch]) {
        const HvRow* const h = hv_row(s.hfvq[ch][b - 1] & (HV_N - 1), ni);
        g[18] = h->c[0], g[19] = h->c[1];
      }
      if (A2) {
        const HvRow* const h = hv_row((A2 - 1) & (HV_N - 1), ni);
        g[20] = h->c[0], g[21] = h->c[1];
      }
    }
    hv_tmake(ch, b);
    double* const w = hv_w[ch][m];
    const U32* const t0 = hv_t0;
    const U32* const tb = hv_tb[b];
    const U32* const tc = hv_tc[ch][b];
    const U32* const tf = hv_tf[ch][b];
    const U32* const tq = hv_tq[z];
    const double i0 = 1.0 / (double)t0[1], ib = 1.0 / (double)tb[1], ic = 1.0 / (double)tc[1], jf = 1.0 / (double)tf[1];
    const double iq = 1.0 / (double)tq[1];
    int node = 1, lo = 0, f = 1;
    for (int d = HV_BITS - 1; d >= 0; d--) {
      const int h = 1 << d;
      double L = w[0] * (double)t0[2 * node] * i0 + w[1] * (double)tb[2 * node] * ib;
      double R = w[0] * (double)t0[2 * node + 1] * i0 + w[1] * (double)tb[2 * node + 1] * ib;
      L += w[HV_KG] * (double)tc[2 * node] * ic, R += w[HV_KG] * (double)tc[2 * node + 1] * ic;
      L += w[HV_KG + 1] * (double)tf[2 * node] * jf, R += w[HV_KG + 1] * (double)tf[2 * node + 1] * jf;
      for (int k = 2; k < HV_KG; k++)
        if (g[k]) L += w[k] * (g[k][lo + h] - g[k][lo]), R += w[k] * (g[k][lo + 2 * h] - g[k][lo + h]);
      L += w[HV_KZ] * (double)tq[2 * node] * iq, R += w[HV_KZ] * (double)tq[2 * node + 1] * iq;
      if (pv >= lo && pv < lo + 2 * h) {  // (the last one's mass out of its half)
        double M = w[0] * (double)t0[HV_N + pv] * i0 + w[1] * (double)tb[HV_N + pv] * ib;
        M += w[HV_KG] * (double)tc[HV_N + pv] * ic;
        M += w[HV_KG + 1] * (double)tf[HV_N + pv] * jf;
        for (int k = 2; k < HV_KG; k++)
          if (g[k]) M += w[k] * (g[k][pv + 1] - g[k][pv]);
        M += w[HV_KZ] * (double)tq[HV_N + pv] * iq;
        (pv < lo + h ? L : R) -= M;
        L = L < 0.0 ? 0.0 : L, R = R < 0.0 ? 0.0 : R;
      }
      U32 p = (U32)(L / (L + R) * (double)CO_ONE + 0.5);
      p = p < 1 ? 1 : p > CO_ONE - 1 ? CO_ONE - 1 : p;
      const int bit = hv_bit(p, d, z, f, ENC && ((v >> d) & 1));
      node = 2 * node + bit, lo += bit * h;
    }
    double P[HV_K] = {(double)t0[HV_N + lo] * i0, (double)tb[HV_N + lo] * ib}, T = 0.0;
    for (int k = 2; k < HV_KG; k++)
      if (g[k]) P[k] = g[k][lo + 1] - g[k][lo];
    P[HV_KG] = (double)tc[HV_N + lo] * ic, P[HV_KG + 1] = (double)tf[HV_N + lo] * jf, P[HV_KZ] = (double)tq[HV_N + lo] * iq;
    for (int k = 0; k < HV_K; k++) T += w[k] * P[k];
    if (T > 0.0) {
      double sum = 0.0;
      for (int k = 0; k < HV_K; k++) {
        if (k >= 2 && k < HV_KG && !g[k]) continue;
        w[k] += HV_ETA * (w[k] * P[k] / T - w[k]);
        w[k] = w[k] < HV_WMIN ? HV_WMIN : w[k];
        sum += w[k];
      }
      for (int k = 0; k < HV_K; k++) w[k] /= sum;
    }
    hv_add(hv_t0, lo), hv_add(hv_tb[b], lo), hv_add(hv_tc[ch][b], lo), hv_add(hv_tf[ch][b], lo, HV_CF);
    hv_add(hv_tq[z], lo);
    return lo;
  }
  // (since format 227 a decision of code_index_nw()'s whose outside prediction is within NW_PX of
  // 4096 sure, either way, by that prediction alone, as is each of the fit's magnitudes' top bits
  // (zp 0, not the z path's), once the stream has had NW_PW of its decisions (nw_qn counts them):
  // qbit())
  static constexpr int NW_PX = 4;
  static constexpr U32 NW_PW = 100000;
  // (since format 253 its decisions' calibrations, FC_PRP's and FC_NW's kinds, by the class of its logistic's scale ns
  // in steps: under NW_FS, twice it, 4 times, more; tc_fam.inc's FC_NSC)
  static constexpr double NW_FS = 0.25;
  U32 nw_qn;
  // (since format 256 the class of code_index_nw()'s residual's centre c (its cx): 0 c 0, 1 the residual's positive
  // way toward 0 from +-1, 2 toward from further, 3 away from +-1, 4 away from further; twice that, and 1 more where
  // the subband is ADPCM's (pm, PMODE). Its sign's decision through smn's mixers calibrated by cx (tc_fam.inc's
  // fc_sx), its zero decision's by |c|'s class (0, 1, more) and pm (fc_zx, 1-6))
  static INLINE int nw_cx(S64 c, S64 sg, int pm) {
    const int k = c == 0 ? 0 : ((c > 0) == (sg < 0) ? 1 : 3) + (c > 1 || c < -1 ? 1 : 0);
    return 2 * k + (pm ? 1 : 0);
  }
  S64 code_index_nw(const M_smp_v& D, S64 v, S64 lo, S64 hi, int* how, int zp, double nc, double ns, int cx,
                    const NwBud* bd = nullptr, double mw = 0.0, double nc2 = 0.0, double ns2 = 1.0) {
    M_smn_v E;
#define M_COPY(f) E.f = D.f;
    M_smp_VARS(M_COPY)
#undef M_COPY
    E.zp = zp;
    auto& f = f_smn;
    *how = 2;
    B::sel(f, E);
    const int fsc = ns < NW_FS ? 0 : ns < 2.0 * NW_FS ? 1 : ns < 4.0 * NW_FS ? 2 : 3;
    f.fc_bc = 4 * zp + fsc;  // (since format 258 the class of smn's share of APM 2: tc_fam.inc's mix_code())
    // (a decision k, 0 the length's, 1 and 3 the top bits' first and second, 2 the sign's: by smn,
    // or by the outside prediction alone (pbit()), calibrated by the path and k, a kind of its own;
    // since format 228 smn's too, by the path and k, the length's by its tree's level, to 4: FC_NW's)
    auto qbit = [&](int k, int node, int bv) -> int {
      const int q = f.prp, t = k < 3 ? 3 * zp + k : 6 + zp;
      if (nw_qn < NW_PW) nw_qn++;
      else if (q >= 0 && ((!zp && (k == 1 || k == 3)) || q <= NW_PX || q >= CM_PONE - NW_PX))
        return f.pbit(q, bv, 10 * fsc + t);
      const int lv = k ? 0 : 31 - __builtin_clz((unsigned)(node - QN_LEN));
      return f.bit(node, bv, f.FC_NW + 16 * fsc + 8 * zp + (k == 0 ? (lv < 4 ? lv : 4) : k == 1 ? 5 : k == 3 ? 6 : 7));
    };
    // (the masses past x, x from 1/2, on either side, 8 at once: P the positive's to hi, N the negative's to
    // lo; since format 226 where mw > 0, the mixture's: 1 - mw of the logistic's about nc of scale ns, mw of
    // that about nc2 of scale ns2, whose centre may lie either side)
    const LpV nv = lp_all((float)nc), iv = lp_all((float)(1.0 / ns)), hp = lp_all((float)hi + 0.5f),
              hn = lp_all(0.5f - (float)lo);
    const LpV nv2 = lp_all((float)nc2), iv2 = lp_all((float)(1.0 / ns2)), w1v = lp_all((float)(1.0 - mw)),
              w2v = lp_all((float)mw);
    const bool mx = mw > 0.0;
    auto t2 = [](LpV a) {
      const LpV t = nw_tails(a);
      return a >= 0.0f ? t : 1.0f - t;
    };
    // (with a budget: the cells of r, from the lowest, each cell of |v|'s two either side of the one of
    // v = 0, cell C: their weights gw, the tails at the lower edge of each on its own side, tu the upper's, tl the
    // lower's, and the weighed masses of those from it on, gp, and of those before it, gn; what lies on
    // 0's other side in either unused)
    alignas(32) float gp[40], gn[40], tu[40], tl[40], gw[40];
    const int C = bd ? 8 * bd->two + 7 : 0;
    const LpV cv = lp_all(bd ? bd->c : 0.0f);
    if (bd) {
      const int nk = 2 * bd->two + 2;
      LpV e[4], w[4], a[4], b[4];
      if (bd->two) {
        e[0] = cv - lp_rev(bd->e[1]), e[1] = cv - lp_rev(bd->e[0]), e[2] = cv + bd->e[0], e[3] = cv + bd->e[1];
        w[0] = lp_rev(bd->w[1]), w[1] = lp_rev(bd->w[0]), w[2] = LP_MIX(bd->w[0], bd->w[1], 1, 2, 3, 4, 5, 6, 7, 8);
        w[3] = LP_MIX(bd->w[1], bd->w[1], 1, 2, 3, 4, 5, 6, 7, 7);
      } else {
        e[0] = cv - lp_rev(bd->e[0]), e[1] = cv + bd->e[0];
        w[0] = lp_rev(bd->w[0]), w[1] = LP_MIX(bd->w[0], bd->w[0], 1, 2, 3, 4, 5, 6, 7, 7);
      }
      for (int k = 0; k < nk; k++) {
        const LpV x = lp_min(lp_max(e[k], -hn), hp), t = nw_tails((x - nv) * iv);
        a[k] = b[k] = t;
        if (mx) {
          const LpV y = (x - nv2) * iv2, u = nw_tails(y), v1 = 1.0f - u;
          a[k] = w1v * t + w2v * (y >= 0.0f ? u : v1), b[k] = w1v * t + w2v * (y > 0.0f ? v1 : u);
        }
        lp_st(tu + 8 * k, a[k]), lp_st(tl + 8 * k, b[k]), lp_st(gw + 8 * k, w[k]);
      }
      LpV s = lp_all(0.0f);
      for (int k = nk - 1; k >= 0; k--) {
        const LpV n =
            k + 1 < nk ? LP_MIX(a[k], a[k + 1], 1, 2, 3, 4, 5, 6, 7, 8) : LP_MIX(a[k], a[k], 1, 2, 3, 4, 5, 6, 7, 7);
        s = nw_runr(w[k] * (a[k] - n)) + LP_MIX(s, s, 0, 0, 0, 0, 0, 0, 0, 0), lp_st(gp + 8 * k, s);
      }
      s = lp_all(0.0f), gn[0] = 0.0f;
      for (int k = 0; k < nk; k++) {
        const LpV n =
            k + 1 < nk ? LP_MIX(b[k], b[k + 1], 1, 2, 3, 4, 5, 6, 7, 8) : LP_MIX(b[k], b[k], 1, 2, 3, 4, 5, 6, 7, 7);
        s = nw_run(w[k] * (n - b[k])) + LP_MIX(s, s, 7, 7, 7, 7, 7, 7, 7, 7), lp_st(gn + 1 + 8 * k, s);
      }
    }
    const bool dir = bd && bd->dir;
    // (the cells of v - the index 0's r)
    auto cell = [&](LpV v) {
      const LpV a = lp_abs(v);
      LpI j;
      if (bd->r > 0.0f) j = __builtin_convertvector(lp_min(a * bd->r, lp_all((float)C)), LpI);
      else j = -((LpI)(a >= bd->q0)) - (LpI)(a >= bd->q1);
      return v < 0.0f ? C - j : C + j;
    };
    auto past = [&](LpV x, LpV& P, LpV& N) {
      const LpV xp = lp_min(x, hp), xn = lp_min(x, hn);
      P = nw_tails((xp - nv) * iv), N = nw_tails((xn + nv) * iv);
      if (mx) P = w1v * P + w2v * t2((xp - nv2) * iv2), N = w1v * N + w2v * t2((xn + nv2) * iv2);
    };
    auto cells = [&](LpV x, LpV& P, LpV& N) {  // (weighed: the cell's part past x, and the cells past it)
      const LpI i = cell(x + 0.5f - cv), k = cell(-0.5f - x - cv);
      P = nw_pick(gp + 1, i) + nw_pick(gw, i) * (P - nw_pick(tu + 1, i));
      N = nw_pick(gn, k) + nw_pick(gw, k) * (N - nw_pick(tl, k));
    };
    auto pr = [](float a0, float a1) {  // (a0 of a0 + a1, as the family's probabilities)
      const float t = a0 + a1;
      return t > 1e-30f ? cm_pclip((int)(a0 / t * (float)CM_PONE + 0.5f)) : -1;
    };
    // the lengths' edges: the masses past 2^n - 1/2 on either side, n to maxnb, those of lengths a-z
    // their differences; p0 the mass at 0
    const S64 mmax = -lo > hi ? -lo : hi;
    const int maxnb = imax(bit_len((U64)mmax), 1);
    alignas(32) float ep[LEN_MAX + 8], en[LEN_MAX + 8];
    float p0;
    const int c0 = bd ? (int)bd->c : 0;
    if (dir) {
      const LpV x = LpV{1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f};
      const LpV lc = lp_all((float)C);
      const LpI i = __builtin_convertvector(lp_min(x - cv, lc), LpI) + C,
                k = __builtin_convertvector(lp_max(-x - cv, -lc), LpI) + C;
      lp_st(ep, nw_pick(gp, i)), lp_st(en, nw_pick(gn + 1, k));
      const int i0 = C - c0;
      p0 = gw[i0] * (1.0f - tu[i0 + 1] - tl[i0]);
    } else {
      LpV x = LpV{1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f};
      p0 = 1.0f;
      for (int n = 0; n <= maxnb; n += 8, x = x * 256.0f) {
        LpV P, N;
        past(x - 0.5f, P, N);
        if (!n) p0 = 1.0f - P[0] - N[0];
        if (bd) cells(x - 0.5f, P, N);
        lp_st(ep + n, P), lp_st(en + n, N);
      }
      if (bd) p0 *= gw[cell(-cv)[0]];
    }
    auto lens = [&](int a, int z) {
      if (z > maxnb) z = maxnb;
      if (a > z) return 0.0f;
      if (a) return (ep[a - 1] - ep[z]) + (en[a - 1] - en[z]);
      return bd ? p0 + (ep[0] - ep[z]) + (en[0] - en[z]) : 1.0f - ep[z] - en[z];
    };
    const int depth = U32_BITS - __builtin_clz((unsigned)maxnb);
    const S64 av = ENC ? (v < 0 ? -v : v) : 0;
    int nb = ENC ? bit_len((U64)av) : 0, t = 1;
    // (the zero decision's class, |c|'s and pm: since format 256)
    const int ck = cx >> 1, zx = 1 + (ck == 0 ? 0 : (ck & 1) ? 2 : 4) + (cx & 1);
    for (int d = depth - 1; d >= 0; d--) {
      const int n0 = (t << (d + 1)) - (1 << depth), n1 = n0 + (1 << d);
      f.prp = pr(lens(n0, n1 - 1), lens(n1, n1 + (1 << d) - 1));
      f.fc_zx = zx & -(int)((d == 0) & (n0 == 0));  // (a select, as the interval's ends below)
      t = 2 * t + qbit(0, QN_LEN + t, ENC && ((nb >> d) & 1));
    }
    f.fc_zx = 0;
    nb = t - (1 << depth);
    S64 m = 0;
    if (nb > maxnb) {
      f.prp = -1;
      return checked(-1, 0, mmax);
    }
    // (the magnitudes' interval so far, m's: the tails at its ends, at its first and past its last,
    // less 1/2, pa and pz on the positive side, na and nz on the negative; each decision's halves
    // meet at a midpoint, whose tails are the next interval's end; once every bit after the
    // length's has had its decision, the last interval m's alone, whose tails the sign's. Since
    // format 228 the bits past LEN_TOP too by the outside prediction alone, calibrated by the path
    // (kinds 8 and 9), where it has mass and once the stream has had NW_PW of qbit()'s decisions;
    // else by smn's mantissa counters. Since format 256's speed-up the ends in pairs, P pa and pz,
    // N na and nz, each midpoint stored at the end its bit moves, P[bm ^ 1] and N[bm ^ 1], not by a
    // branch on the bit, which the processor, decoding, the bit just decoded, mispredicted; with
    // the range decoder's bytes by one load (rc.inc's ShiftCode()) and other branches on decoded
    // values made selects (the sign's below, nw_r1's magnitude, nw_pk's, fc_zx's, D.m1's and
    // D.m2's, rlo's and rhi's, svar()'s, step_for()'s table, Lg2Tab's steps), by 400 runs paired
    // with format 256's build without it, decoding the DTS:X sample without its WAV 1.7% sooner and
    // compressing it 1.2% sooner (by 400 more each, decoding, the ends alone 0.8% sooner, the loads
    // 0.6% more, the selects 0.5% more); by callgrind's simulated branches, decoding it,
    // mispredicted branches 258565 to 221033, with 1.0% more instructions)
    float P[2] = {0.0f, 0.0f}, N[2] = {0.0f, 0.0f};
    float &pa = P[0], &pz = P[1], &na = N[0], &nz = N[1];
    if (nb) {
      m = 1;
      pa = ep[nb - 1], pz = ep[nb], na = en[nb - 1], nz = en[nb];
      // (the midpoints' tails: a cell for each |v|, read; else three bits' at once, the first's at 1, the next's at
      // 2 and 3 and its next's at 4 to 7, by the bits so far)
      alignas(32) float mp[8], mn[8];
      int l = 1;
      for (int p = 0; p < nb - 1; p++) {
        const int sh = nb - 2 - p, bt = ENC && ((av >> sh) & 1);
        float pm, nm;
        if (dir) {
          const int x = (int)((2 * m + 1) << sh);
          pm = gp[C + imin(x - c0, C)], nm = gn[C + 1 + imax(-x - c0, -C)];
        } else {
          if (p % 3 == 0) {
            const float sc = (float)((S64)2 << sh);
            const LpV x = ((float)m + LpV{0.0f, 0.5f, 0.25f, 0.75f, 0.125f, 0.375f, 0.625f, 0.875f}) * sc - 0.5f;
            LpV P3, N3;
            past(x, P3, N3);
            if (bd) cells(x, P3, N3);
            lp_st(mp, P3), lp_st(mn, N3), l = 1;
          }
          pm = mp[l], nm = mn[l];
        }
        f.prp = pr((pa - pm) + (na - nm), (pm - pz) + (nm - nz));
        int bm;
        if (p < LEN_TOP)
          bm = qbit(p ? 3 : 1, QN_LEN + LEN_NODES + nb * ((1 << LEN_TOP) - 1) + (int)m - 1, bt);
        else if (f.prp >= 0 && nw_qn >= NW_PW)
          bm = f.pbit(f.prp, bt, 10 * fsc + 8 + zp);
        else {
          f.prp = -1;
#ifdef DTSD_DUMP  // (as code_len() dumps them)
          if (ENC) f.dump_.rec('m', nb, p, bt, f.hs, f.prp, f.prpa != nullptr, (i64)m);
#endif
          bm = f.bitm(tc_node_man(nb, p, (u64)m, LV::smn::mt), bt);
        }
        m = 2 * m + bm, l = 2 * l + bm;
        P[bm ^ 1] = pm, N[bm ^ 1] = nm;  // (1: pa and na, 0: pz and nz)
      }
    }
    int neg = 0;
    if (m && m <= hi && m <= -lo) {
      f.prp = pr(pa - pz, na - nz);
      f.fc_sx = cx;
      neg = qbit(2, QN_SIGN, ENC && v < 0);
      f.fc_sx = 0;
    } else if (m > hi)
      neg = 1;
    f.prp = -1;
    return (m ^ -(S64)neg) + neg;  // (-m where neg: a select, as the interval's ends)
  }
  template <class VH, class FH, class FS, class VS>
  S64 code_ix(FH& fh, FS& fs, int mt, const VS& D, S64 v, int pk, S64 qp, S64 alt, S64 lo, S64 hi, int* how, HitCal* hc,
              S128 dist, S128 unit, int cb, S128 su, int hn, bool xm) {
    *how = 2;
    bool far = false;  // (a miss past HIT_NEAR: by distance or by magnitude, fm_c's)
    if (pk && dpl.on) {  // (by its place, dpl_code(), where it lies there)
      S64 w;
      if (dpl_code(v, qp, alt, &w)) return *how = w == qp ? 0 : w == alt ? 1 : 2, w;
    }
    if (pk) {
      const int kd = D.ab == 27 ? 2 : D.pm;
      VH H;
      H.pm = kd;
      H.nr = D.nr;
      H.nl = D.nl;
      H.ab = D.ab;
      H.ql = D.ql;
      H.hm = D.hm;
      H.lk = H.lj = kd == 2 ? D.bk : 0;  // (since format 247 an LFE value's, code_lfe()'s)
      int hit;
      if (kd < 2) {
        // a subband sample's index is the audio's but where the encoder's arithmetic and this
        // analysis's differ, by how near the boundary it lies: by how often an index this near
        // wasn't (the cell's counts, from its row's where it has few), straight to the coder (its
        // probabilities are finer than the families'; the nearness against the level, unit, times
        // the subband's error's scale, hc's, where the channel's last 32 missed 3 times or fewer:
        // the encoder's arithmetic's misses, not those of a WAV that isn't what it had)
        // (the nearnesses with their fractions, near_frac()'s: the cells at their floors and the
        // next ones, each by how near; the probability their rates' geometric mean, each cell's
        // (misses + HIT_PRIOR times its row's (misses + 1/2) / (all + 1)) / (all + HIT_PRIOR), the
        // row's by the nearness against the level alone; each counts the flag by its weight, in
        // 256ths. Within a doubling the rate changes several times over: `s.2.dts`'s core 0.7%
        // smaller, FATE's samples' 1.3-2.6%; the subbands' error scales, which the scale factors'
        // nearness goes by too, learn from these probabilities)
        const bool hk = hc && (cb & 3) < 3;
        int i0 = D.nl, w1 = 0, j0 = D.nr, v1 = 0;
        const int ld = lg16n(dist);
        if (hc) near_frac(ld, lg16n(hc_unit(unit, hk ? hc->s : 0)), 28, &i0, &w1);
        if (su > 0) near_frac(ld, lg16n(su), 16, &j0, &v1);
        const int i1 = i0 + (w1 > 0), j1 = j0 + (v1 > 0), w0 = 16 - w1, v0 = 16 - v1;
        // (the cells' classes of the subband's last 8: 0, 1-3, 4-6, more, where hn says how many
        // missed; D.hm's 0, 1, 2, more where not, X96's: the core's 0.04-0.2% smaller, FATE's
        // samples 0.4-1.6%)
        const int hq = hn < 0 ? D.hm : hn >= 7 ? 3 : hn >= 4 ? 2 : hn >= 1 ? 1 : 0;
        const U32 cw[4] = {(U32)(v0 * w0), (U32)(v0 * w1), (U32)(v1 * w0), (U32)(v1 * w1)}, rw[2] = {16u * w0, 16u * w1};
        // (a class's cells' probability of a miss, its fast and slow counts' and its rows' log2s,
        // and their counts after the flag)
        S64 cl_f = 0, cl_s = 0, cl_r = 0;
        auto cprob = [&](int cl) {
          U32* const ce[4] = {hit_c[kd][hq][cl][j0][i0], hit_c[kd][hq][cl][j0][i1], hit_c[kd][hq][cl][j1][i0],
                              hit_c[kd][hq][cl][j1][i1]};
          U32* const ro[2] = {hit_r[kd][hq][cl][i0], hit_r[kd][hq][cl][i1]};
          const U64 rd[2] = {2 * (U64)ro[0][1] + 2 * HIT_ONE, 2 * (U64)ro[1][1] + 2 * HIT_ONE},
                    rn[2] = {HIT_PRIOR * HIT_ONE * (2 * (U64)ro[0][0] + HIT_ONE), HIT_PRIOR * HIT_ONE * (2 * (U64)ro[1][0] + HIT_ONE)};
          S64 lf = 0, ls = 0, lr = 0;  // (the weights' sums of the rates' log2, 2^-16 units)
          for (int k = 0; k < 4; k++) {
            if (!cw[k]) continue;
            const U32* ck = ce[k];
            const U64 r = rd[k & 1];
            lf += (S64)cw[k] * (lg2tab.log2x((U64)ck[0] * r + rn[k & 1]) - lg2tab.log2x(((U64)ck[1] + HIT_PRIOR * HIT_ONE) * r));
            ls += (S64)cw[k] * (lg2tab.log2x((U64)ck[2] * r + rn[k & 1]) - lg2tab.log2x(((U64)ck[3] + HIT_PRIOR * HIT_ONE) * r));
          }
          for (int k = 0; k < 2; k++)
            if (rw[k]) lr += (S64)rw[k] * (lg2tab.log2x(2 * (U64)ro[k][0] + 1) - lg2tab.log2x(2 * (U64)ro[k][1] + 2));
          cl_f = lf >> 8, cl_s = ls >> 8, cl_r = lr >> 8;
          return lg2tab.prob((lf + ls) >> 9);
        };
        auto cupd = [&](int cl, int ht) {
          U32* const ce[4] = {hit_c[kd][hq][cl][j0][i0], hit_c[kd][hq][cl][j0][i1], hit_c[kd][hq][cl][j1][i0],
                              hit_c[kd][hq][cl][j1][i1]};
          U32* const ro[2] = {hit_r[kd][hq][cl][i0], hit_r[kd][hq][cl][i1]};
          for (int k = 0; k < 4; k++)
            if (cw[k]) {
              ce[k][0] += ht ? 0 : cw[k], ce[k][2] += ht ? 0 : cw[k];
              if ((ce[k][1] += cw[k]) >= HIT_ONE * HIT_LIMIT) ce[k][0] >>= 1, ce[k][1] >>= 1;
              if ((ce[k][3] += cw[k]) >= HIT_ONE * HIT_SLIMIT) ce[k][2] >>= 1, ce[k][3] >>= 1;
            }
          for (int k = 0; k < 2; k++)
            if (rw[k]) {
              ro[k][0] += ht ? 0 : rw[k];
              if ((ro[k][1] += rw[k]) >= HIT_ONE * HIT_RLIMIT) ro[k][0] >>= 1, ro[k][1] >>= 1;
            }
        };
        // (where a channel coded before missed at this sample, the cells of their own, cb + 8, while
        // they have cost less: xm_loss)
        const U32 p0 = cprob(cb);
        S64 mf = cl_f, ms = cl_s, mr = cl_r;
        const U32 p1 = xm ? cprob(cb + 8) : 0;
        const bool ux = xm && xm_loss[1] + ((S64)4 << 16) + xm_loss[0] / 32 < xm_loss[0];
        if (ux) mf = cl_f, ms = cl_s, mr = cl_r;
        const U32 pm = ux ? p1 : p0;
        // (the rates mixed by the weights for the mean's log2, and the subband's)
        const double mx[4] = {(double)mf / 65536.0, (double)ms / 65536.0, (double)mr / 65536.0, 1.0};
        int mxb = (int)(((S64)lg2tab.one - (S64)lg2tab.log2x(pm)) >> 16);
        mxb = mxb > HAP_N - 1 ? HAP_N - 1 : mxb;
        double* const md = hmx_d[mxb];
        double* const mb = hmx_b[hc ? (int)(hc - hcal) : NSUB + NSUB96][mxb];
        double xs = (0.5 + md[0] + mb[0]) * mx[0] + (0.5 + md[1] + mb[1]) * mx[1] + (md[2] + mb[2]) * mx[2] + (md[3] + mb[3]) * mx[3];
        xs = xs > -0.05 ? -0.05 : xs < -19.0 ? -19.0 : xs;
        const U32 pq = lg2tab.prob((S64)(xs * 65536.0));
        const S64 hap_l = (S64)lg2tab.log2x(pq) - (S64)lg2tab.one;  // (its log2, 2^-16)
        int hap_b = (int)(-hap_l >> 16), hap_f = (int)(-hap_l >> 8) & 255;  // (its bin, 256ths past it)
        if (hap_b >= HAP_N - 1) hap_b = HAP_N - 2, hap_f = 255;
        S64 hap_c[2];
        for (int t = 0; t < 2; t++) {
          const U64* const he = hap_e[t];
          const U64* const hm2 = hap_m[t];
          const U64 ha = t ? HAP_A : HAP_A / 2;  // (the fast table's prior a miss, the slow one's 2)
          const S64 c0 = (S64)lg2tab.log2x(hm2[hap_b] + ha) - (S64)lg2tab.log2x(he[hap_b] + ha);
          const S64 c1 = (S64)lg2tab.log2x(hm2[hap_b + 1] + ha) - (S64)lg2tab.log2x(he[hap_b + 1] + ha);
          hap_c[t] = ((256 - hap_f) * c0 + hap_f * c1) >> 8;
        }
        const U32 hap_p[3] = {lg2tab.prob(hap_l + hap_c[0]), lg2tab.prob(hap_l + hap_c[1]),
                              lg2tab.prob(hap_l + (hap_c[0] + hap_c[1]) / 2)};
        S64* const hap_s = hap_k;
        int hap_i = 2;
        if (hap_s[0] < hap_s[hap_i]) hap_i = 0;
        if (hap_s[1] < hap_s[hap_i]) hap_i = 1;
        hit = c->code_bit(hap_p[hap_i], ENC && v == qp);
        {
          const S64 one = lg2tab.one;
          for (int t = 0; t < 3; t++) hap_s[t] += one - lg2tab.log2x(hit ? CO_ONE - hap_p[t] : hap_p[t]);
          if (hap_s[0] + hap_s[1] + hap_s[2] >= (S64)1 << 40) hap_s[0] >>= 1, hap_s[1] >>= 1, hap_s[2] >>= 1;
        }
        for (int t = 0; t < 2; t++) {
          U64* const he = hap_e[t];
          U64* const hm2 = hap_m[t];
          const U64 lim = t ? HAP_SLOW : HAP_FAST;
          for (int k = 0; k < 2; k++) {
            const U64 w = k ? (U64)hap_f : (U64)(256 - hap_f);
            he[hap_b + k] += (U64)pq * w;
            if (!hit) hm2[hap_b + k] += w << CO_PBITS;
            if (he[hap_b + k] + hm2[hap_b + k] >= lim) he[hap_b + k] >>= 1, hm2[hap_b + k] >>= 1;
          }
        }
        {
          const double pd = (double)pq / (double)CO_ONE, er = (hit ? (pd > 0.8 ? -4.0 : -pd / (1.0 - pd)) : 1.0) * HMX_R;
          for (int k = 0; k < 4; k++) md[k] += er * mx[k], mb[k] += er * mx[k];
        }
        if (hk) hc_learn(*hc, hit, pm);
        if (!ux) cupd(cb, hit);
        if (xm) {
          cupd(cb + 8, hit);
          const S64 one = lg2tab.one;
          xm_loss[0] += one - lg2tab.log2x(hit ? CO_ONE - p0 : p0);
          xm_loss[1] += one - lg2tab.log2x(hit ? CO_ONE - p1 : p1);
          if (xm_loss[0] + xm_loss[1] >= (S64)1 << 40) xm_loss[0] >>= 1, xm_loss[1] >>= 1;
        }
        if (hit) return *how = 0, qp;
        B::sel(fh, H);  // (the family's rows for a miss only)
      } else {
        B::sel(fh, H);
        hit = fh.bit(HT_HIT, ENC && v == qp);  // (the LFE's misses are the fit's: by the family)
      }
      if (hit) return *how = 0, qp;
      if (alt != qp && fh.bit(HT_ALT, ENC && v == alt)) return *how = 1, alt;
      far = (qp < 0 ? -qp : qp) >= 4;
      // (neither, the audio's 4 or more: where within HIT_NEAR of it, its side, alt's or the other
      // (up or down where none is), and its distance in unary, from 2 on alt's side (1 is alt), else
      // from 1; else its distance past HIT_NEAR or its magnitude, below. A miss next to a small
      // index costs less as its magnitude: 96-24.dts's, the X96 residuals' in its core's values)
      if ((qp < 0 ? -qp : qp) >= 4) {
        const int sa = alt > qp ? 1 : alt < qp ? -1 : 0;
        const S64 d = ENC ? v - qp : 0, ad = d < 0 ? -d : d;
        if (fh.bit(HT_NEAR, ENC && ad <= HIT_NEAR)) {
          const int same = fh.bit(HT_SIDE, ENC && (sa ? (d > 0) == (sa > 0) : d > 0));
          int k = same && sa && alt == qp + sa ? 2 : 1;  // (alt one away: 1 is alt)
          while (k < HIT_NEAR && fh.bit(HT_DIST + (same ? HIT_NEAR : 0) + k, ENC && ad > k)) k++;
          const S64 w = qp + (same ? (sa ? sa : 1) : (sa ? -sa : -1)) * k;
          return w < lo ? lo : w > hi ? hi : w;
        }
      }
    }
    B::sel(fs, D);
    S64 w;
    if (far && fm_c[1] < fm_c[0]) {
      // (its distance past HIT_NEAR, as far as either side allows, then which side where both do)
      const S64 d = ENC ? v - qp : 0, ad = d < 0 ? -d : d;
      const S64 up = hi - qp - HIT_NEAR - 1, dn = qp - lo - HIT_NEAR - 1, fmax = up > dn ? up : dn;
      const int fnb = imax(bit_len((U64)(fmax > 0 ? fmax : 0)), 1);
      const S64 m = checked(code_len(fs, QN_LEN, fnb, mt, ENC ? ad - HIT_NEAR - 1 : 0, ENC), 0, fmax);
      int neg = 0;
      if (m <= up && m <= dn) neg = fs.bit(QN_SIGN, ENC && d < 0);
      else if (m > up) neg = 1;
      w = neg ? qp - (m + HIT_NEAR + 1) : qp + (m + HIT_NEAR + 1);
      w = w < lo ? lo : w > hi ? hi : w;
    } else {
      const S64 mmax = -lo > hi ? -lo : hi;
      const int maxnb = imax(bit_len((U64)mmax), 1);
      const S64 m = checked(code_len(fs, QN_LEN, maxnb, mt, ENC ? (v < 0 ? -v : v) : 0, ENC), 0, mmax);
      int neg = 0;
      if (m && m <= hi && m <= -lo) neg = fs.bit(QN_SIGN, ENC && v < 0);
      else if (m > hi) neg = 1;
      w = neg ? -m : m;
    }
    if (far) {
      const S64 aw = w < 0 ? -w : w, dw = w - qp, af = (dw < 0 ? -dw : dw) - HIT_NEAR - 1;
      fm_c[0] += 2 * (U64)bit_len((U64)aw) + 2, fm_c[1] += 2 * (U64)bit_len((U64)(af > 0 ? af : 0)) + 2;
      if (fm_c[0] + fm_c[1] >= (U64)1 << 16) fm_c[0] >>= 1, fm_c[1] >>= 1;
    }
    return w;
  }

  // --- the LFE -----------------------------------------------------------------------------------------

  // The subframe's LFE scale factor v (coded with its first sample, the walk's order notwithstanding:
  // the samples are coded by its step): against the one the predictions' RMS makes
  int code_lfe_scale(int v) {
    S64 x[4 * NSSF];
    for (int i = 0; i < lfe_n; i++) x[i] = lfe_p[i] >> (LFE_Q - 12);  // (RMS / 16, in 2^-AQ_F: scale_pred()'s)
    int near;
    int p = scale_pred(x, lfe_n, SF7, SF7_N, &near);
    int lc[5] = {p, -1, -1, -1, -1};
    if (ss_rule() && bind.up == 1) {
      S64 m = 0;
      for (int i = 0; i < lfe_n; i++) m = imax64(m, lfe_p[i] < 0 ? -lfe_p[i] : lfe_p[i]);
      const S32 pk = (S32)(m >> 20 < 0x7fffffff ? m >> 20 : 0x7fffffff);  // (the encoder's units: 2^-20 of the model's)
      FfSoft qq;
      lc[1] = FfEnc::one_scale(fe_get_cb(pk), 11, &qq), lc[2] = FfEnc::scale_within_peak(pk, 11, 3);
      S64 x2[4 * NSSF];
      for (int i = 0; i < lfe_n; i++) x2[i] = lfe_fixed(i, true) >> (LFE_Q - 12);
      int near2;
      lc[3] = scale_pred(x2, lfe_n, SF7, SF7_N, &near2);
      lc[4] = lfe_lattice(imin(lc[0], lc[1]) - 8, imax(lc[0], lc[1]) + 8);
      int k = 0;
      for (int i = 1; i < 5; i++)
        if (lc[i] >= 0 && lfs_w[i] > lfs_w[k]) k = i;
      p = lc[k];
      if (k == 3) near = near2;
    }
    M_scl_v D;
    D.kd = 3;
    D.ab = 0;
    D.pm = 0;
    D.pk = 1;
    D.gq = D.bq = 0;
    D.pn = near;
    D.lp = lfe_lp;
    D.pl = 15;
    D.hm = lfe_hm;
    D.bd = 0;
    D.dp = sf_run(SF7, SF7_N, p);
    D.cc = 0;
    D.nb = 9;
    v = (int)scale(D, v, p, 0, 128);
    if (lc[1] >= 0) {
      for (int i = 0; i < 5; i++) lfs_w[i] += v == lc[i];
      if (lfs_w[0] + lfs_w[1] + lfs_w[2] + lfs_w[3] + lfs_w[4] >= 1024)
        for (int i = 0; i < 5; i++) lfs_w[i] >>= 1;
    }
    lfe_hm = v == p ? 1 : 2;
    lfe_lp = dvar(v - p);
    n_sf++;
    n_sfhit += v == p;
    lfe_scl = v;
    lfe_st = ss_rule() ? lfe_scale_dec(v) : lfe_scale(v);
    return v;
  }
  // (where FFmpeg's encoder's LFE values have been the core's (ffl_on()): the scale factor v by its
  // rule on the best's peak (calc_one_scale())
  int code_lfe_scale_ff(int v) {
    const S32* const x = ffl[ffl_best()];
    S32 m = 0;
    for (int i = 0; i < 8; i++) {
      const S32 a = x[i] < 0 ? (S32)(0u - (U32)x[i]) : x[i];  // (as abs(): -2^31 stays so, below any)
      if (a > m) m = a;
    }
    FfSoft qq;
    const int p = FfEnc::one_scale(ffe->get_cb(m), 11, &qq);
    M_scl_v D;
    D.kd = 3;
    D.ab = 0;
    D.pm = 0;
    D.pk = 1;
    D.gq = D.bq = 0;
    D.pn = SB_N - 1;
    D.lp = lfe_lp;
    D.pl = 15;
    D.hm = lfe_hm;
    D.bd = 0;
    D.dp = sf_run(SF7, SF7_N, p);
    D.cc = 0;
    D.nb = 9;
    v = (int)scale(D, v, p, 0, 128);
    lfe_hm = v == p ? 1 : 2;
    lfe_lp = dvar(v - p);
    n_sf++;
    n_sfhit += v == p;
    lfe_scl = v;
    lfe_st = ss_rule() ? lfe_scale_dec(v) : lfe_scale(v);
    return v;
  }
  // and value i, v, by the best's quantization at that scale factor, sure
  S64 code_lfe_ff(int i, S64 v) {
    FfSoft q;
    S64 qp = 0, alt = 1;
    S128 dist = 0;
    if (ffl_quant(lfe_scl, q)) {
      qp = (S8)(fe_quant(ffl[ffl_best()][i], q) & 0xff);
      alt = qp + (qp >= 0 ? 1 : -1);
      alt = alt > 127 ? 126 : alt < -128 ? -127 : alt;
      dist = (S128)1 << 100;
    }
    M_smp_v D;
    D.ab = 27;
    D.hw = 0;
    D.pk = 1;
    D.nr = near_bucket(dist, (S128)1 << 22, 17);
    D.nl = 0;
    D.ql = imin(bit_len((U64)(qp < 0 ? -qp : qp)), 21);
    D.hm = imin(__builtin_popcount(lmiss), 3);
    D.pm = 0;
    D.bd = 0;
    D.m1 = lq1 ? imin(lq1 - 1, 21) : 22;
    D.m2 = lq2 ? imin(lq2 - 1, 21) : 22;
    D.sq = svar(qp);
    D.s1 = lqs;
    int how;
    v = code_index(D, v, 1, qp, alt, -128, 127, &how);
    lmiss = (U8)(lmiss << 1 | (how != 0));
    lq2 = lq1;
    lq1 = 1 + bit_len((U64)(v < 0 ? -v : v));
    lqs = (S8)svar(v);
    n_smp++;
    n_hit += how == 0;
    for (int k = LFE_NP - 1; k > 0; k--) lfe_past[k] = lfe_past[k - 1];
    lfe_past[0] = v * lfe_st;
    return v;
  }
  // the LFE's prediction from its features f: the fit's that has predicted the values more often
  // (with the last values the better against a decoded WAV, and for some lossless ones)
  // (the fixed one's on a tie: so from the stream's start)
  // (6-11: those half a step up, where better)
  int lfe_best() const {
    int k = 3;
    for (int j = 0; j < 3; j++)
      if (lfh[j] > lfh[k]) k = j;
    if (lfh[4] > lfh[k]) k = 4;
    if (lfh[5] > lfh[k]) k = 5;
    for (int j = 6; j < LFE_NC; j++)
      if (lfh[j] > lfh[k]) k = j;
    return k;
  }
  bool lfe_poor() const {
    U32 b = lfw[0];
    for (int k = 1; k < 10; k++) b = lfw[k] > b ? lfw[k] : b;
    return 4 * (U64)b < 3 * (U64)lfwn;
  }
  // half a step less a unit: a prediction half a step up rounds up (an exact one, to itself)
  S64 lfe_half() const { return lfe_st > 0 ? lfe_st / 2 - 1 : 0; }
  // the DTS-HD MA encoders' filter's (LFE_W2, in 2^-30), FFmpeg's decodes' (LFE_W2D, in 2^-24: d)
  S64 lfe_fixed(int i, bool d = false) const {
    const S32* const w = d ? LFE_W2D : LFE_W2;
    S128 p = 0;
    for (int k = 0; k < LFE_N2; k++) p += (S128)w[k] * lfe_f3[i][k];
    return (S64)(p >> (d ? 24 : 30));
  }
  // value i's by FFmpeg's decoder's LFE interpolation undone, where a decoded WAV's (ss_rule()):
  // its 1024 samples from value i's through LFE_LSH, less the 7 values before (lfe_f[i]'s past ones,
  // times their steps) as FFmpeg dequantized them (the value times the step's 16 times, floored)
  // through LFE_LSU; the WAV's samples at 24 bits or more half a unit up (FFmpeg's floats floored
  // there). On FFmpeg's decode of its encode of `s.2.dts`'s first 3 MB 5058 of its 5072 LFE
  // values within 0.04 of a step, all but the last 14, whose samples pass the WAV's end (the
  // noise's power 3.7 times the WAV's: a 16-bit WAV's, 256 times as far, makes only the louder
  // ones; where a step is a few of FFmpeg's integer LFE units, those blur it), where LFE_W2D's was
  // a fit of the decimations
  S64 lfe_dec(int i) const {
    if (!ss_rule() || bind.up != 1) return lfe_fixed(i, true);
    S32 buf[1024];
    const S32* const s = wav->span(bind.lfe, 64 * (lfe_n0 + i) + bind.off - 512, 1024, buf);
    const S64 h = wav->bps >= 3;
    S128 acc = 0;
    for (int k = 0; k < 1024; k++) acc += (S128)LFE_LSH[k] * (2 * (S64)s[k] + h);
    for (int k = 0; k < 7; k++) acc -= (S128)LFE_LSU[k] * (2 * clip23(lfe_f[i][LFE_NT + k] >> 27));
    // (acc 2^41 times the value as dequantized, x: the value times its step, (16 x + 15/2) 2^23)
    return (S64)((acc * ((S128)1 << 26) + ((S128)15 << 62)) >> 40);
  }
  // (a decoded WAV's at the core's rate: the scale factor from s0 to s1 whose lattice the WAV's LFE
  // fits best: at each, the subframe's values as FFmpeg's decoder would have them at it, each the
  // inversion's (lfe_dec()'s) from the WAV and the values before it so decoded, rounded to its step,
  // and their squared distances from those lattice points against its step's square; where the
  // step is right, the values before each are the decoder's and the inversion exact (within 0.04
  // of a step), where not, they drift. The best where its values come within 0.06 of a step at the
  // root of their mean square, some not 0, else -1: on FFmpeg's encodes of `s.2.dts`'s first 3 MB
  // and of the noise, 99.5% and 100% of their LFE scale factors so, all right; `ES 6.1
  // 16bit.dts`'s 87.7%, all right, the rest where its LFE is quiet)
  static constexpr double LFE_LAT_T = 0.0036;  // (0.06 squared)
  int lfe_lattice(int s0, int s1) const {
    S128 base[4 * NSSF];  // (the samples' part of each value's inversion, the same at any step)
    const S64 h = wav->bps >= 3;
    for (int i = 0; i < lfe_n; i++) {
      S32 buf[1024];
      const S32* const s = wav->span(bind.lfe, 64 * (lfe_n0 + i) + bind.off - 512, 1024, buf);
      S128 acc = 0;
      for (int k = 0; k < 1024; k++) acc += (S128)LFE_LSH[k] * (2 * (S64)s[k] + h);
      base[i] = acc;
    }
    int best = -1;
    double br = 0;
    for (int sf = imin(s1, SF7_N - 1); sf >= imax(s0, 0); sf--) {
      const S64 st = lfe_scale_dec(sf);
      if (st <= 0) continue;
      S64 pi[7];  // (the 7 values before, as FFmpeg dequantized them; [0] the last)
      for (int k = 0; k < 7; k++) pi[k] = clip23(lfe_past[k] >> 27);
      S128 res = 0;
      int nz = 0;
      for (int i = 0; i < lfe_n; i++) {
        S128 acc = base[i];
        for (int k = 0; k < 7; k++) acc -= (S128)LFE_LSU[k] * (2 * pi[k]);
        const S64 e = (S64)((acc * ((S128)1 << 26) + ((S128)15 << 62)) >> 40);
        S64 q = e >= 0 ? (e + st / 2) / st : -((-e + st / 2) / st);
        q = q < -128 ? -128 : q > 127 ? 127 : q;
        const S64 d = e - q * st;
        res += (S128)d * d;
        nz += q != 0;
        for (int k = 6; k > 0; k--) pi[k] = pi[k - 1];
        pi[0] = clip23((q * st) >> 27);
      }
      const double rel = (double)res / ((double)st * st);
      if (nz && (best < 0 || rel < br)) best = sf, br = rel;
    }
    return best >= 0 && br <= LFE_LAT_T * lfe_n ? best : -1;
  }
  // a fixed filter's prediction p at their gain (lfe_g)
  S64 lfe_gain(S64 p) const { return lfe_g == BIND_Q15 ? p : (S64)((S128)p * lfe_g / BIND_Q15); }
  S64 lfe_pred(int i) const {
    const int k = lfe_best() % 6;  // (the step not yet known: as is)
    return k == 5 ? lfit4[lfe_pl[i]].predict(lfe_f3[i])
         : k == 4 ? lfe_gain(lfe_dec(i))
         : k >= 3 ? lfe_gain(lfe_fixed(i))
         : k == 2 ? lfit3.predict(lfe_f3[i])
         : k == 1 ? lfit2.predict(lfe_f[i])
                  : lfit.predict(lfe_f[i]);
  }
  // (since format 247, lfx_block()'s) FFmpeg's fmaf(a, b, c), FMA3's: a b + c rounded once to a
  // float; the hardware's where the build has FMA, else from doubles: the product exact, the sum's
  // error (TwoSum's) breaking the tie a second rounding, to the float, can get wrong (the same: of
  // 180 million triples, random, cancelling, the filter's and ties, none differs)
  static float lfx_fma(float a, float b, float c) {
#ifdef __FMA__
    return fmaf(a, b, c);
#else
    const double p = (double)a * (double)b, s = p + (double)c, z = s - p;
    const double e = (p - (s - z)) + ((double)c - z);
    float r = (float)s;
    if (e != 0.0 && (double)r != s) {
      U32 u;
      memcpy(&u, &r, 4);
      const bool up = (double)r > s;  // (r above s: its neighbour below, else above)
      u = (r > 0.0f) == up ? u - 1 : u + 1;
      float r2;
      memcpy(&r2, &u, 4);
      if ((double)r + (double)r2 == 2.0 * s) r = e > 0.0 ? (r > r2 ? r : r2) : (r < r2 ? r : r2);
    }
    return r;
#endif
  }
  // block m of the LFE's 64 samples (h[k]: value m - k) as FFmpeg makes them by order o (0 FMA3's
  // lfe_fir0_float_fma3, 1 SSE's and AVX's, 2 C's, 3 C's with each product fused into the sum, a
  // compiler's contraction): the WAV's exactly (its lrintf(y 2^31), clipped to 32 bits, at 24 of
  // them)? Outside the WAV, yes
  bool lfx_block(S64 m, const S32* h, int o) {
    lfx_nb++;
    const S64 s0 = 64 * m + bind.off - 512;
    if (s0 < 0 || s0 + 64 > (S64)wav->nsamp) return true;
    S32 buf[64];
    const S32* const w = wav->span(bind.lfe, s0, 64, buf);
    float x[8];
    for (int k = 0; k < 8; k++) x[k] = (float)h[k];
    for (int j = 0; j < 64; j++) {
      float c[8], cm[8], xm[8];  // (tap k's coefficient, and by its SIMD lane)
      for (int k = 0; k < 8; k++) {
        c[k] = j < 32 ? lfx_c[8 * j + k] : lfx_c[255 - 8 * (j - 32) - k];
        const int q = j < 32 ? k : 7 - k;
        cm[q] = c[k], xm[q] = x[k];
      }
      float y;
      if (o == 0) {
        float l[4];
        for (int i = 0; i < 4; i++) l[i] = lfx_fma(cm[i + 4], xm[i + 4], cm[i] * xm[i]);
        y = (l[0] + l[1]) + (l[2] + l[3]);
      } else if (o == 1) {
        float q[4];
        for (int i = 0; i < 4; i++) q[i] = cm[i] * xm[i] + cm[i + 4] * xm[i + 4];
        y = (q[1] + q[3]) + (q[0] + q[2]);
      } else if (o == 2) {
        y = 0.0f;
        for (int k = 0; k < 8; k++) y += c[k] * x[k];
      } else {
        y = 0.0f;
        for (int k = 0; k < 8; k++) y = lfx_fma(c[k], x[k], y);
      }
      const double M = 6755399441055744.0;  // (1.5 2^52: the nearest integer, ties to even)
      if (wav->bps == 2) {  // (a 16-bit decode's: lrintf(), its 16 bits in the WAV's 24)
        double u = ((double)y * 32768.0 + M) - M;
        u = u < -32768.0 ? -32768.0 : u > 32767.0 ? 32767.0 : u;
        if ((S32)u * 256 != w[j]) return false;
        continue;
      }
      double t = ((double)y * 2147483648.0 + M) - M;
      t = t < -2147483648.0 ? -2147483648.0 : t > 2147483647.0 ? 2147483647.0 : t;
      if ((S32)((S64)t >> 8) != w[j]) return false;
    }
    return true;
  }
  // value m's inversions' parts from the WAV (its 1024 samples from block m's, half a unit up):
  // LFE_LSH's and LFE_LDH's, each the value's at the values before it all 0; kept by block
  void lfx_base(S64 m, double* el, double* ed) {
    const int r = (int)(m & (LFX_R - 1));
    if (lfx_tg[r] != m) {
      S32 buf[1024];
      const S32* const s = wav->span(bind.lfe, 64 * m + bind.off - 512, 1024, buf);
      double a = 0.0, b = 0.0;
      for (int k = 0; k < 1024; k++) {
        const double u = (double)s[k] + 0.5;
        a += (double)LFE_LSH[k] * u;
        b += (double)LFE_LDH[k] * u;
      }
      lfx_tg[r] = m, lfx_bl[r] = a / 1099511627776.0, lfx_bd[r] = b / 1099511627776.0;
    }
    *el = lfx_bl[r], *ed = lfx_bd[r];
  }
  // a value's candidates within K of el or ed, or (K3 not 0) within K3 of ep: on step st's lattice
  // (where 0, not yet known: every integer, those of each window alone, in order: past the WAV's end
  // the inversions can lie millions apart), the nearer to el or ed first; how many, LFX_C at most
  static int lfx_cands(double el, double ed, S64 st, S32* c, double K, double ep = 0.0, double K3 = 0.0) {
    double lo = (el < ed ? el : ed) - K, hi = (el < ed ? ed : el) + K;
    if (K3 > 0.0) lo = ep - K3 < lo ? ep - K3 : lo, hi = ep + K3 > hi ? ep + K3 : hi;
    auto near = [&](double x) {
      const double d1 = x - el, d2 = x - ed, d3 = x - ep;
      return (d1 < 0 ? -d1 : d1) <= K || (d2 < 0 ? -d2 : d2) <= K || (K3 > 0.0 && (d3 < 0 ? -d3 : d3) <= K3);
    };
    int n = 0;
    if (lo > 8388607.0 || hi < -8388608.0) return 0;
    if (st > 0) {
      const double u = (double)st / 134217728.0;
      const double w0 = lo / u, w1 = hi / u;  // (to S64 within 256 of 0: the same past -128..127)
      S64 v0 = (S64)(w0 < -256.0 ? -256.0 : w0 > 256.0 ? 256.0 : w0) - 2;
      S64 v1 = (S64)(w1 < -256.0 ? -256.0 : w1 > 256.0 ? 256.0 : w1) + 2;
      v0 = v0 < -128 ? -128 : v0 > 127 ? 127 : v0;
      v1 = v1 < -128 ? -128 : v1 > 127 ? 127 : v1;
      S32 last = 0;
      for (S64 v = v0; v <= v1 && n < LFX_C; v++) {
        const S32 x = clip23((v * st) >> 27);
        if (v > v0 && x == last) continue;
        last = x;
        if (near((double)x)) c[n++] = x;
      }
    } else {
      const S64 x0 = (S64)lo - 1, x1 = (S64)hi + 1, xa = x0 < -8388608 ? -8388608 : x0, xz = x1 < 8388607 ? x1 : 8388607;
      S64 wa[3], wz[3];  // (the windows' integers, each a few past its ends, by their starts)
      int nw = 0;
      auto win = [&](double x, double k) {
        S64 a = (S64)(x - k) - 2, z = (S64)(x + k) + 2;
        a = a < xa ? xa : a, z = z > xz ? xz : z;
        int q = nw++;
        for (; q > 0 && wa[q - 1] > a; q--) wa[q] = wa[q - 1], wz[q] = wz[q - 1];
        wa[q] = a, wz[q] = z;
      };
      win(el, K), win(ed, K);
      if (K3 > 0.0) win(ep, K3);
      S64 x = xa;
      for (int q = 0; q < nw; q++)
        for (x = x > wa[q] ? x : wa[q]; x <= wz[q] && n < LFX_C; x++)
          if (near((double)x)) c[n++] = (S32)x;
    }
    auto dmin = [&](S32 x) {  // (the distance to the nearer inversion)
      const double d1 = (double)x - el, d2 = (double)x - ed, a1 = d1 < 0 ? -d1 : d1, a2 = d2 < 0 ? -d2 : d2;
      return a1 < a2 ? a1 : a2;
    };
    for (int a = 1; a < n; a++) {  // (the nearer first; a tie as found)
      const S32 x = c[a];
      const double dx = dmin(x);
      int b = a;
      for (; b > 0 && dmin(c[b - 1]) > dx; b--) c[b] = c[b - 1];
      c[b] = x;
    }
    return n;
  }
  // the deepest block (to LFX_L past value n's) some continuation of the candidates hx[7..7 + d]
  // (hx[0..6]: values n - 7 to n - 1) makes the WAV's, from block n + d's (value i of the
  // subframe's, n's; past the subframe's values each a value of any step)
  int lfx_deep(S64 n, int d, S32* hx, int i) {
    S32 h[8];
    for (int k = 0; k < 8; k++) h[k] = hx[7 + d - k];
    if (!lfx_block(n + d, h, lfx_o)) return d - 1;
    if (d == LFX_L || lfx_nb > lfx_bud) return d;
    double el, ed;
    lfx_base(n + d + 1, &el, &ed);
    for (int k = 0; k < 7; k++) {
      const double x = (double)hx[7 + d - k];
      el -= (double)LFE_LSU[k] / 1099511627776.0 * x, ed -= (double)LFE_LDU[k] / 1099511627776.0 * x;
    }
    S32 c[LFX_C];
    const int nc = lfx_cands(el, ed, i + d + 1 < lfe_n || wav->bps == 2 ? lfe_st : 0, c, lfx_k);
    int best = d;
    for (int a = 0; a < nc && best < LFX_L; a++) {
      hx[8 + d] = c[a];
      const int g = lfx_deep(n, d + 1, hx, i);
      best = g > best ? g : best;
    }
    return best;
  }
  // value i's candidates (FFmpeg's values) with a continuation to LFX_L (lfx_deep()), xp the
  // prediction's: up to LFX_S of them into sv, the nearer to either inversion first; how many (-1
  // where the search's checks passed lfx_bud)
  int lfx_search(int i, S32* sv, double xp) {
    S32 hx[8 + LFX_L];
    for (int k = 0; k < 7; k++) hx[6 - k] = clip23(lfe_past[k] >> 27);
    const S64 n = lfe_n0 + i;
    double el, ed;
    lfx_base(n, &el, &ed);
    for (int k = 0; k < 7; k++) {
      const double x = (double)hx[6 - k];
      el -= (double)LFE_LSU[k] / 1099511627776.0 * x, ed -= (double)LFE_LDU[k] / 1099511627776.0 * x;
    }
    S32 c[LFX_C];
    const int nc = lfx_cands(el, ed, lfe_st, c, lfx_k, xp, wav->bps == 2 ? LFX_K3 * LFX_K16 : LFX_K3);
    lfx_el = el, lfx_ed = ed;
    lfx_nb = 0;
    int ns = 0;
    for (int a = 0; a < nc; a++) {
      hx[7] = c[a];
      if (lfx_deep(n, 0, hx, i) == LFX_L) {
        if (ns < LFX_S) sv[ns] = c[a];
        ns++;
      }
      if (lfx_nb > lfx_bud) return -1;
    }
    return ns < LFX_S ? ns : LFX_S;
  }
  // whether value i (the subframe's) is searched: its step under LFX_TS times the inversion's RMS
  // error, its own block within the WAV
  bool lfx_gate(int i) const {
    if (lfe_e5 >= 0.0 && (double)lfe_st * (double)lfe_st >= LFX_TS * LFX_TS * lfe_e5) return false;
    const S64 s0 = 64 * (lfe_n0 + i) + bind.off - 512;
    return s0 >= 0 && s0 + 64 <= (S64)wav->nsamp;
  }
  // after value n (its X): block n by each order where none has made LFX_T in a row, else by the
  // one in use, all again from 0 where it misses; the longest run's order in use from LFX_T
  void lfx_track(S64 n, S32 x) {
    S32 h[8];
    h[0] = x;
    for (int k = 1; k < 8; k++) h[k] = clip23(lfe_past[k - 1] >> 27);
    if (lfx_o >= 0) {
      if (lfx_block(n, h, lfx_o)) {
        lfx_run[lfx_o] += lfx_run[lfx_o] < 255;
        return;
      }
      memset(lfx_run, 0, sizeof lfx_run), lfx_o = -1;
    }
    int b = 0;
    for (int o = 0; o < 4; o++) {
      lfx_run[o] = lfx_block(n, h, o) ? (U8)(lfx_run[o] + (lfx_run[o] < 255)) : 0;
      if (lfx_run[o] > lfx_run[b]) b = o;
    }
    lfx_o = lfx_run[b] >= LFX_T ? b : -1;
  }
  // LFE sample i of the subframe (its value v): against its prediction at the scale factor's step
  S64 code_lfe(int i, S64 v) {
    S64 alt;
    S128 dist;
    int how;
    for (int k = 0; k < LFE_NP; k++) lfe_f[i][LFE_NT + k] = lfe_past[k];  // (the values decoded)
    const S64 p1 = lfit.predict(lfe_f[i]), p2 = lfit2.predict(lfe_f[i]), p3 = lfit3.predict(lfe_f3[i]),
              p4 = lfe_gain(lfe_fixed(i)), p5 = lfe_gain(lfe_dec(i)), p6 = lfit4[lfe_pl[i]].predict(lfe_f3[i]);
    const S64 pk[6] = {p1, p2, p3, p4, p5, p6};
    const int lb = lfe_best();
    const S64 pg = pk[lb % 6] + (lb % 12 >= 6 ? lfe_half() : 0), ag = pg < 0 ? -pg : pg;
    const int cx = 2 * (ag < 4 * lfe_st ? 0 : ag < 16 * lfe_st ? 1 : ag < 32 * lfe_st ? 2 : 3) + (pg < 0);
    S64 pc[LFE_NC], lu[12], lc[12];  // (the twelve, and less their error's fit; each x / 64 and the fit's
    for (int k = 0; k < 12; k++) {    // value, in 2^-16 of a step)
      pc[k] = pk[k % 6] + (k >= 6 ? lfe_half() : 0);
      lu[k] = lfe_st > 0 ? (S64)((S128)pc[k] * 1024 / lfe_st) : 0;
      lu[k] = lu[k] > 1 << 20 ? 1 << 20 : lu[k] < -(1 << 20) ? -(1 << 20) : lu[k];
      const S64* const w = lfl[pc[k] < 0][k];
      lc[k] = w[0] + w[1] * lu[k] / 65536;
      pc[12 + k] = pc[k] - (S64)((S128)lc[k] * lfe_st / 65536);
    }
    int kc = lb;  // (the class's best, the best where none is better there)
    for (int k = 0; k < LFE_NC; k++)
      if (lfc[cx][k] > lfc[cx][kc]) kc = k;
    const bool x5 = ss_rule() && bind.up == 1;
    const bool sure = x5 && lfe_e5 >= 0.0 && (double)lfe_st * (double)lfe_st >= LFE_T5 * LFE_T5 * lfe_e5;
    const int kk = sure ? 4 : lsw[1] > lsw[0] + LSW_M ? kc : lb;
    int bk = -1, bw = 0, kb = kk;  // (the bucket, the prediction, its 16ths toward the inversion's)
    if (x5 && lfe_e5 >= 0.0 && !sure) {
      const double r2 = (double)lfe_st * (double)lfe_st, e = lfe_e5;
      bk = r2 < e ? 0 : r2 < 2.25 * e ? 1 : r2 < 4.0 * e ? 2 : r2 < 9.0 * e ? 3 : r2 < 16.0 * e ? 4 : 5;
      kb = 0;
      for (int k = 1; k < LFE_NC; k++)
        if (k % 6 != 4 && lfh[k] > lfh[kb]) kb = k;
      const U32* const bc = lfe_bc[bk];
      for (int j = 1; j < LFE_BL; j++)
        if (bc[j] > bc[bw]) bw = j;
    }
    lfe_p[i] = bw ? lfe_mix(pc[kb], p5, bw) : pc[kb];
    S64 qp = requant(lfe_p[i], lfe_st << 6, -128, 127, &dist, &alt);
    // (since format 247, where FFmpeg made the WAV's LFE, by the search's candidates (lfx_search();
    // lx, the hit flag's lk: 12 where it has none, none passing or its checks spent, else 9 where
    // one passes whose value one index makes, 10 where several make it, 11 several): the index the
    // nearest the prediction of those of the candidate nearest it, as a value the prediction's
    // floor (the second the next nearest of them, else the nearest of the second nearest
    // candidate's, where several, else the nearer of the indexes either side). With their 24-bit
    // decodes, FFmpeg's, `dtswavsample14.wav`'s LFE 716 bytes smaller, `dtswavsample16.wav`'s 178,
    // `padded.dts`'s 206)
    const bool xo = x5 && wav->bps >= 2 && lfe_st > 0;
    int lx = 0;
    S64 xlo = 1, xhi = 0;  // (the nearest candidate's indexes, where several: xlo under xhi)
    if (xo && lfx_o >= 0 && lfx_gate(i) && (wav->bps >= 3 || lfe_st >= LFX_M16 << 27)) {
      lfx_tok = lfx_tok + LFX_TB < LFX_TC ? lfx_tok + LFX_TB : LFX_TC;
      lfx_bud = lfx_tok < LFX_B ? lfx_tok : LFX_B;
      lfx_k = (lfx_er > LFX_ET ? LFX_KW : LFX_K) * (wav->bps == 2 ? LFX_K16 : 1.0);
      S32 sv[LFX_S];
      const double xp = (double)lfe_p[i] / 134217728.0, pv = (double)lfe_p[i] / (double)lfe_st;
      const int xs = lfx_search(i, sv, xp);
      lfx_tok -= lfx_nb;
      lx = xs < 1 && wav->bps == 2 ? 0 : 12;
      if (xs >= 1) {
        auto dp = [&](S32 x) {  // (the prediction's distance from x's middle)
          const double d = (double)x + 0.5 - xp;
          return d < 0 ? -d : d;
        };
        int b = 0;
        for (int a = 1; a < xs; a++)
          if (dp(sv[a]) < dp(sv[b])) b = a;
        auto vrange = [&](S32 x, S64* lo, S64* hi) {  // (the indexes whose value is x)
          const S64 a0 = shl64(x, 27), a1 = shl64((S64)x + 1, 27), st = lfe_st;
          *lo = x <= -(1 << 23) ? -128 : (a0 >= 0 ? (a0 + st - 1) / st : -((-a0) / st));
          *hi = x >= (1 << 23) - 1 ? 127 : (a1 >= 0 ? (a1 + st - 1) / st : -((-a1) / st)) - 1;
          *lo = *lo < -128 ? -128 : *lo, *hi = *hi > 127 ? 127 : *hi;
        };
        auto nearest = [&](S64 lo, S64 hi) {
          const double pc = pv < -256.0 ? -256.0 : pv > 256.0 ? 256.0 : pv;  // (lo, hi: -128..127)
          const S64 q = (S64)(pc < 0 ? pc - 0.5 : pc + 0.5);
          return q < lo ? lo : q > hi ? hi : q;
        };
        S64 lo, hi;
        vrange(sv[b], &lo, &hi);
        xlo = lo, xhi = hi;
        if (lo <= hi) {
          qp = nearest(lo, hi);
          if (hi > lo) {
            alt = qp + 1 <= hi && (qp - 1 < lo || pv > (double)qp) ? qp + 1 : qp - 1;
            lx = xs == 1 ? 10 : 11;
          } else if (xs >= 2) {
            int b2 = b == 0 ? 1 : 0;
            for (int a = 0; a < xs; a++)
              if (a != b && dp(sv[a]) < dp(sv[b2])) b2 = a;
            S64 l2, h2;
            vrange(sv[b2], &l2, &h2);
            alt = l2 <= h2 ? nearest(l2, h2) : (qp < 127 ? qp + 1 : qp - 1);
            lx = 11;
          } else {
            if (alt == qp) alt = qp < 127 ? qp + 1 : qp - 1;
            lx = 9;
          }
        }
      }
    }
    // (where several indexes make the candidate's value or several candidates pass, xn: how near
    // the half way to the second the prediction lies, D.nr; where several make it, xc, D.nl's
    // predictions' indexes taken within them)
    const bool xn = lx == 10 || lx == 11, xc = xn && xlo < xhi;
    M_smp_v D;
    D.ab = 27;
    D.hw = 0;
    D.pk = 1;
    D.nr = near_bucket(dist, (S128)lfe_st << 22, 17);
    if (xn && alt != qp) {
      const double pv = (double)lfe_p[i] / (double)lfe_st, m = 0.5 * (double)(qp + alt);
      double dv = alt > qp ? m - pv : pv - m;
      dv = dv < 0.0 ? 0.0 : dv > 64.0 ? 64.0 : dv;
      D.nr = near_bucket((S128)(dv * (double)lfe_st * 4194304.0), (S128)lfe_st << 22, 17);
    }
    // (since format 139 nl, a subband sample's loudness nearness, which an LFE value has no use for,
    // how many of the 24 predictions make qp too, each weighed by how often it has been the value
    // lately (lfh's counts, which the choice above goes by, plus 1), in 0-15: where all 24 agree the
    // value is the prediction (the Cymatics stream's 42% of its values, every one of them), where 8
    // or fewer do 72% of the time or less. Its core 0.4% smaller, `ES 6.1 16bit.dts`'s 1.2%, the
    // others within 3 bytes; the predictions unweighed, 0.01% less; the alternative's count for the
    // flag after a miss, nothing more, as the predictions' means or medians, which miss more often)
    {
      U64 wa = 0, wt = 0;
      for (int k = 0; k < LFE_NC; k++) {
        S128 dd;
        S64 al;
        const U64 w = (U64)lfh[k] + 1;
        wt += w;
        S64 rq = requant(pc[k], lfe_st << 6, -128, 127, &dd, &al);
        if (xc) rq = rq < xlo ? xlo : rq > xhi ? xhi : rq;  // (since format 247 in xlo..xhi)
        if (rq == qp) wa += w;
      }
      D.nl = (int)(wa * 15 / wt);
    }
    D.ql = imin(bit_len((U64)(qp < 0 ? -qp : qp)), 21);
    D.hm = imin(__builtin_popcount(lmiss), 3);
    D.pm = 0;
    D.bd = 0;
    D.m1 = lq1 ? imin(lq1 - 1, 21) : 22;
    D.m2 = lq2 ? imin(lq2 - 1, 21) : 22;
    D.sq = svar(qp);
    D.s1 = lqs;
    // (since format 247 the hit flag's lk, lj: the search's lx where it ran, else 8 where the
    // inversion's is sure, else 1 + the bucket, 0 where none: with the blend's weighed ones taken
    // by any more, `dtswavsample14.wav`'s with its 24-bit decode 54 bytes smaller,
    // `dtswavsample16.wav`'s 13, `padded.dts`'s 29)
    D.bk = lx ? lx : bk >= 0 ? 1 + bk : sure ? 8 : 0;
    v = code_index(D, v, 1, qp, alt, -128, 127, &how);
    if (lx) {  // (the nearer inversion's error, into lfx_er)
      const double xv = (double)clip23((v * lfe_st) >> 27), e1 = lfx_el - xv, e2 = lfx_ed - xv;
      double e = (e1 < 0 ? -e1 : e1) < (e2 < 0 ? -e2 : e2) ? e1 : e2;
      e = e * e > 64.0 ? 64.0 : e * e;
      lfx_er += (e - lfx_er) / 16.0;
    }
    if (xo) lfx_track(lfe_n0 + i, clip23((v * lfe_st) >> 27));
    lmiss = (U8)(lmiss << 1 | (how != 0));
    lq2 = lq1;
    lq1 = 1 + bit_len((U64)(v < 0 ? -v : v));
    lqs = (S8)svar(v);
    n_smp++;
    n_hit += how == 0;
    lfit.add(lfe_f[i], v * lfe_st, lfe_st);
    lfit2.add(lfe_f[i], v * lfe_st, lfe_st);
    lfit3.add(lfe_f3[i], v * lfe_st, lfe_st);
    lfit4[lfe_pl[i]].add(lfe_f3[i], v * lfe_st, lfe_st), lfe_pn[lfe_pl[i]] = 1;
#ifdef DTSD_LFEDUMP
    if (ENC) lfe_dump(lfe_f3[i], lfe_st, (int)v);
#endif
    {  // (whether each prediction's index was the value)
      S128 dd;
      S64 al;
      U32 hk[LFE_NC];
      for (int k = 0; k < LFE_NC; k++) {
        hk[k] = requant(pc[k], lfe_st << 6, -128, 127, &dd, &al) == v;
        lfh[k] += hk[k];
      }
      for (int k = 0; k < 5; k++) lfw[k] += hk[k], lfw[5 + k] += hk[6 + k];
      lfwn++;
      bool hv = false;  // (by the first four's sums, as before the fifth; or theirs half a step up, or
      for (int g = 0; g < LFE_NC; g += 6)  // less their error's fit)
        hv |= lfh[g] + lfh[g + 1] + lfh[g + 2] + lfh[g + 3] >= 4u << 11;
      if (hv)
        for (int k = 0; k < LFE_NC; k++) lfh[k] >>= 1;
      for (int k = 0; k < LFE_NC; k++) lfc[cx][k] += hk[k] << 4;
      if (++lfcn[cx] >= LFC_N) {
        for (int k = 0; k < LFE_NC; k++) lfc[cx][k] >>= 1;
        lfcn[cx] >>= 1;
      }
      if (lfe_st > 0)
        for (int k = 0; k < 12; k++) {
          const S128 d = (S128)pc[k] - (S128)v * lfe_st;
          if ((d < 0 ? -d : d) >= 2 * (S128)lfe_st) continue;
          S64* const w = lfl[pc[k] < 0][k];
          const S64 er = (S64)(d * 65536 / lfe_st) - lc[k], nm = 65536 + lu[k] * lu[k] / 65536;
          w[0] += er * 65536 / nm / LFL_R, w[1] += er * lu[k] / nm / LFL_R;
        }
      lsw[0] += hk[lb], lsw[1] += hk[kc];
      if (++lswn >= LSW_N) lsw[0] >>= 1, lsw[1] >>= 1, lswn >>= 1;
    }
    if (bk >= 0) {  // (the bucket's counts: which of the 17 was the value)
      U32* const bc = lfe_bc[bk];
      bool hf = false;
      for (int j = 0; j < LFE_BL; j++) {
        S128 dd;
        S64 al;
        bc[j] += requant(j ? lfe_mix(pc[kb], p5, j) : pc[kb], lfe_st << 6, -128, 127, &dd, &al) == v;
        hf |= bc[j] >= LFE_BH;
      }
      if (hf)
        for (int j = 0; j < LFE_BL; j++) bc[j] >>= 1;
    }
    if (x5) {  // (the inversion's error, into its mean square)
      const double e = (double)(p5 - v * lfe_st), e2 = e * e;
      lfe_e5 = lfe_e5 < 0.0 ? e2 : lfe_e5 + ((e2 < 16.0 * lfe_e5 ? e2 : 16.0 * lfe_e5) - lfe_e5) / 16.0;
    }
    for (int k = LFE_NP - 1; k > 0; k--) lfe_past[k] = lfe_past[k - 1];
    lfe_past[0] = v * lfe_st;
    return v;
  }

  // (as a stream starts, tc_touch: the pages of the rings push_y() writes, each unbound channel's
  // every subband's (smp_fill()), touched as written as its subframe starts, before nw_lpc() and
  // code_q() read them)
  void nw_touch(const CoreRec& r) {
    for (int ch = r.ch0(); ch < r.ch1(); ch++) {
      if (bound[ch]) continue;
      for (const char *p = (const char*)nw_y[ch], *e = (const char*)(nw_y[ch] + NSUB); p < e; p += 4096) CM_TOUCH(p);
      CM_TOUCH((const char*)(nw_y[ch] + NSUB) - 1);
      for (const char *p = (const char*)nw_yd[ch], *e = (const char*)(nw_yd[ch] + NSUB); p < e; p += 4096) CM_TOUCH(p);
      CM_TOUCH((const char*)(nw_yd[ch] + NSUB) - 1);
      CM_TOUCH(nw_lc[ch]);
      CM_TOUCH((const char*)(nw_lc[ch] + NSUB) - 1);
      CM_TOUCH(nw_yp[ch]);
      CM_TOUCH((const char*)(nw_yp[ch] + NSUB) - 1);
    }
  }
  // the decoder's next sample of channel ch's subband b
  INLINE void push_y(int ch, int b, S32 y) {
    S32* h = yh[ch][b];
    h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
    if (!bound[ch]) {
      const int p = nw_yp[ch][b]++, pd = p & (NW_YD - 1), pz = (p + NW_YZ) & (NW_YD - 1);
      nw_y[ch][b][p & (NW_NY - 1)] = y, nw_lc[ch][b].ok = false;
      double* const yd = nw_yd[ch][b];
      yd[pd] = yd[pd + NW_YD] = (double)y, yd[pz] = yd[pz + NW_YD] = 0.0;
    }
  }
  // the decoder's samples of the subframe's subbands without indexes: none where ABITS is 0 but the
  // ADPCM prediction, the VQ vector's (and the prediction) past VQSUB, none past SUBS
  void smp_fill(const CoreRec& r, const CoreSub& s) {
    if (!r.xpass)
      for (int ch = r.ch0(); ch < r.ch1(); ch++) nw_fok[ch] &= !bound[ch];
    for (int ch = r.ch0(); ch < r.ch1(); ch++)
      for (int b = 0; b < NSUB; b++) {
        if (b < r.nvqsub[ch] && s.abits[ch][b]) continue;  // (pushed as decoded)
        const int pm = b < r.nsubs[ch] && s.pmode[ch][b];
        for (int j = 0; j < nsmp; j++) {
          S64 y = 0;
          if (b >= r.nvqsub[ch] && b < r.nsubs[ch]) {
            const S64 sc = r.shuff[ch] == 6 ? SF7[s.scale[ch][b][0]] : SF6[s.scale[ch][b][0] & 63];
            y = clip23((HF_VQ[s.hfvq[ch][b]][j] * sc + 8) >> 4);
          }
          if (pm) y = clip23(y + adpcm_pred(s.pvq[ch][b], yh[ch][b]));
          push_y(ch, b, (S32)y);
          if (x96a) yc[ch][b][fb0 + j] = (S32)y;
        }
        if (b >= r.nsubs[ch] || (b < r.nvqsub[ch] && !s.abits[ch][b])) q1[ch][b] = q2[ch][b] = 0, qs[ch][b] = 0;
      }
  }
};
