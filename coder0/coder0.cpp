
// -------------------------------------------------------------
// LOGWR+UVROT port (2026-07-15): wr optimized in log space, in the
// rotated basis u=(ln wr0+ln wr1)/2 [memory length], v=(ln wr0-ln wr1)/2
// [hit/miss asymmetry], each with a dedicated updater class (Config_U /
// Config_V); relaxed wr box [0.00145, 0.3125]. Flat version: no globals,
// no tiers.  (Originally diagonal Newton only with the shared h00+h11
// curvature; the 2x2 (u,v) solve with the R_uv cross EMA of 050c below is
// now unconditional in Counter::C_Update.) RTRL traces stay in linear wr
// space.
// gcc 13.3 -O3 -march=haswell -ffast-math (linux, relative deltas only):
//   book1        345650 -> 344968 (-682,  -0.197%)
//   wcc386       313265 -> 311301 (-1964, -0.627%)
//   book1_wcc386 660884 -> 658352 (-2532, -0.383%)   total -5178 (-0.392%)
// Isolated contributions on top of baseline: LOGWR+UVROT alone (old box)
// -443; + relaxed box -4722 cum; + v/u step & clip re-tune -5178 cum.
// New C0_*_u / C0_*_v constants defined in sh_model-C0_h.inc style.
// -------------------------------------------------------------
// Both cell components adapt all four parameters (wr as the rotated u/v
// pair, mw and K) and both carry the A2 end-to-end gradient term; the
// ADAPT_WR/ADAPT_MW/ADAPT_K and C0_E2E_ON/S0_E2E_ON switches that used to
// make those optional are gone, along with the branches they selected.
// The rates themselves stay tunable: E2E = 0 in an .idx still turns the
// end-to-end blend off numerically.
// -------------------------------------------------------------

// -------------------------------------------------------------
// Optimizer-proposal toggles (coder0_counter_scope.md / r8 doc).
// Every toggle defaults to 0 == bit-identical to the 050b-opt baseline.
// All changes live in Counter / ParamUpdater + new constants only.
// -------------------------------------------------------------
// 050c results (book1/wcc386/book1_wcc386 vs 050b 345333/310485/657402):
//   final: 344956/310144/656681 = -377/-341/-721; decode verified.
//   (Order-1 model alone, before the SSE and mixer stages existed; with both
//   stages bypassed the current coder gives 344899/309702, SSE-DESIGN.md
//   sec.5.  The pipeline numbers are in log.txt.)
// ON  (constants in sh_model-C0_h.inc retuned jointly for this stack):
//   OPT_MWLGT  mw in logit coords, own x-box mwXlo/mwXhi   -210 isolated
//   OPT_KLOG   K in ln coords, box = ln(kMin/kMax)          -96 isolated
//   OPT_UV2X2  2x2 u/v solve, R_uv EMA cross (+1 float/ctr) -74 isolated
//   OPT_DIAMP  diamond proj of (u,v) step                   ~-17 on stack only
//   joint retune of NWm/M1m/M2m/mwStep/NWk/kStep/M1k/M2k/CXW/XHW: rest.
//   EFISH_m (-88 on linear mw) is subsumed by MWLGT: EFW_m -> 0 on stack.
// OFF (tested, no win): OPT_G1 (+366..), OPT_AWIND (0 on stack), OPT_AWOSC
//   (+3768), OPT_HBETA (file-antagonistic), OPT_EFISH (see above), OPT_ALEAK
//   (book1-only, concat +), OPT_CSHRK (=UV2X2 at weak coupling), OPT_SMASS
//   (+1349, stale mass at file boundary), OPT_BIASC (+43..+294 monotone),
//   OPT_MKCPL (all 4 variants: realized/EFISH cross x RAYCL/per-axis, both
//   signs; best dose CMK=16/EFISH = +6 noise, everything else worse; the
//   g_m*g_k channel is empty -- gradients already share dpK_dpmix/stP
//   structure. Side finding: joint RAYCL on (mw,K) costs +131 by itself
//   [OPT_MKRAY], mw/K saturate too often for a shared trust region).
// d2p/ww note: the u/v d2p channel is only dead while G2_u = G2_v = 0 and
//   XHW*XHC = 0.  In the tuned constants C0_G2_v = 4 (clip 0.125) and
//   S0_G2_u = 1 (clip 0.031), so the channel is live through h_d, and in C0
//   the n?_ww? traces also feed the cross term h_x (XHC = 100).  Deleting the
//   ww traces would need all of those set to 0, tested as one toggle.
// Baseline recovery: -DOPT_MWLGT=0 -DOPT_KLOG=0 -DOPT_UV2X2=0 -DOPT_DIAMP=0
//   plus 050b values of the 16 retuned constants (kept in .inc comments).
// -------------------------------------------------------------
// (OPT_UV2X2 is the only variant carried: the 2x2 (u,v) solve is unconditional in
// Counter::C_Update; OPT_MKCPL was dropped with the template refactor.)
// -------------------------------------------------------------
// 061 (2026-09), from coder0_optimizer_improvements_v3.md; measurements in
// SSE-DESIGN.md sec.6.11 (reference 235391/275195/512847 book1/wcc386/book1wcc):
//   A1  per-cell update count (Counter: in the former pK slot, the caller
//       passes pK to C_Update; Mix2: +4 B) and the young-cell step limit
//       stepMax*(1 + AGA/(1 + age/B)), knobs *_AGAu/AGAm/AGAk/AGB, M0_AGAw/AGAb/AGB.
//       S0 (mw, K, u/v ray) -472, M0 bias -498; C0 and the M0 weight: no.
//   A2  end-to-end gradients: C_Update(bit, pK, g, ef) blends the cell's own
//       error with the final coder's, chained through the mixer weight and
//       the SSE interpolation (main() computes the chain).  C0_E2E = 1 -2161
//       (with C0 rates x1.5 -2534), S0_E2E = 0.25 -137.  The stack -3781.
//   A3  hypergradient on the stage rates: loses at every setting, removed.
//   F4  NW after the 2x2 solve: +112 alone, -63 vs. the stack; off.
//   F13 [[no_unique_address]] on the members that could be empty (none are
//       left: the cell is 96 B of state, its wr cache became a local).
//   The compile-time diagnostics E2E_NOCHAIN (chain factor = the mixer weight
//   alone), E2E_SSEI (SSE cells train on the interpolated output's own loss)
//   and UV_NW_AFTER (F4) all measured worse and have been removed, as was
//   E2E_HESS, the end-to-end curvature.
//   Divisions/transcendentals per bit cut from ~62/36 to ~33/24 (SSE-DESIGN
//   sec.6.12): PredictF hands its intermediates to C_Update, the stages
//   pass logits, the gradient chain runs in the logit domain.
//   Schraudolph's bit-trick exp/log/stretch (schrau.inc) in place of libm's:
//   -16% time, +0.014% size (sec.6.14).  Unconditional -- the knobs in IDX/
//   are tuned for it, so the libm variant is no longer a build option.
//   Tuned (optv.pl): 234213/273291/509525 = -0.63% vs. the 061 baseline.
//   Build identity (F5): rt_logf/rt_expf now carry a volatile barrier (they
//   were inlined and folded under LTO), and the RTRL leaks are clamped to
//   [0,1] (a leak above 1 overflows the traces, and clip() of inf differs
//   between the builds).  -DTRACE_P dumps the per-bit probabilities.

// -------------------------------------------------------------
// 068r2o (2026-12): R2-RESULTS.md sec.0.  S0's step and row-filter knobs refit
// on the tuning pair plus the holdout (10 of 16 move).  275074/256165/533176 =
// 1064415, -20 vs. 2n, -1.89% vs. 068; holdout -90; check set -24, on every
// file.  S0 was at its optimum: the objective is flat around its knobs.
// -------------------------------------------------------------
// 068r2n (2026-12): R2-RESULTS.md sec.0n.  M0's coupler refit on the tuning pair
// plus the holdout: rho W 0.33, b 0.5, gamma 0.28, c 6/256.  275077/256181/
// 533177 = 1064435, -114 vs. 2m, -1.88% vs. 068; holdout -43; a new check set
// (vim version7.txt, perl5db.pl, tar, gpg) -110.  The per-cell part of the fit
// (more noise on W and gamma) trades text for binaries and is left out.
// -------------------------------------------------------------
// 068r2m (2026-12): coupler round, R2-RESULTS.md sec.0m.  C1 and M0 leave their
// Kalman row filters (CRF 0, MRF 0) for the per-cell filters with their steps
// coupled across rows (YRMC: node, c1>>4, 16 cells; XRMC: node, c1>>6, c2>>6,
// 64 cells), as C0's (ZRMC, 2k).  C1's filter and coupler and C0's coupler
// refit; M0's coupler at rho 0.5, c 8/256 (its fit loses on the holdout).
// 275073/256229/533247 = 1064549, -1977 vs. 2l, -1.87% vs. 068; holdout
// -2792.  -21% instructions, -16% user time.  S0 on a coupler (WRMC, per
// knot across nodes) loses to its group filter: off.
// -------------------------------------------------------------
// 068r2l (2026-12): R2-RESULTS.md sec.0l.  The five Kalman row filters (MRF,
// CRF, SRF, RKF, ZRF) on one template, sh_rowfilter.inc: PackedKF<MMAX> (the
// packed covariance and its steps) and RowFilter<Traits> (theta and P of R
// members).  Same streams for every switch (22 configurations, md5); C1's
// theta now in its row record, synced before predict.  +1.0% instructions,
// -12% D1 misses.  Screens, off: StepCoupler (sh_coupler.inc) on M0 (XRMC)
// and C1 (YRMC), C0 optimizer state by row (ZOPT); couplers on C0, C1, M0
// with M0's and C1's filters off: 1064734, -1792 vs. 2k, holdout -2744,
// -22% instructions, unfitted.
// -------------------------------------------------------------
// 068r2k (2026-12): C0 row round, R2-RESULTS.md sec.0k.  ZRMC: a C0 cell's
// Newton step d on its mw logit / ln K also moves the other cells of its row
// (one node and c1, c2>>6: 64 cells) by rho*d/(1 + age*c), age = the
// receiving cell's; done lazily (row sums of rho*d, a per-cell copy), exact.
// rho 0.14 (mw), 1.75 (ln K), c 0.035.  275352/257047/534127 = 1066526,
// -308 vs. 2j, -1.69% vs. 068; holdout -247.  +89 instructions per bit,
// +110 MB RSS.  ZRF (sh_c0row.inc): C0 mw/K on a Kalman filter per row of
// 4 cells, measured and dropped (+92 on the tuning pair after a fit).
// -------------------------------------------------------------
// 068r2j (2026-12): S0 row-group round, R2-RESULTS.md sec.0j.  SRF: S0's ln K
// learned by one Kalman filter per group of the 4 rows (nodes 4m..4m+3)
// that differ only in the last two coded bits (sh_s0grp.inc), 28x28
// covariance, prior correlation of a knot across the rows rho 0.80.
// 275342/257229/534263 = 1066834, -192 vs. 2h, -1.66% vs. 068; holdout -343.
// rho = 0 is 2e's row filter (1067026 exactly).  +1375 instructions per bit.
// -------------------------------------------------------------
// 068r2i (2026-12): S0 mw on the row filter, R2-RESULTS.md sec.0i; dropped,
// the default build stayed 2h's stream for stream.  RKF 3 (+ RKFB 1: ln K and
// mw as two filters), fitted: +114 on the corpus, +380 on the holdout.  mw's
// information per event is 1/1000 of K's, so its P stays at the prior and
// the filter is plain SGD.  Coupling the mw Newton steps across the row
// (RKMC 1-3) loses too.
// -------------------------------------------------------------
// 068r2h (2026-12): C1 row round, R2-RESULTS.md sec.0h.  CRF: C1's mw logit
// and ln K learned by one Kalman filter per row of the 4 cells that differ
// only in c1&3 (sh_c1row.inc), 8x8 covariance, exchangeable prior (rho mw
// 0.56, ln K 0.70); each cell predicts from its own theta.  C1 filter refit
// and one refit pass of the other live knobs: 275373/257307/534346 =
// 1067026, -365 vs. 2g, -1.64% vs. 068; holdout -351.  rho = 0 is the 2d
// per-cell filter (1067391 exactly).  +550 instructions per bit.
// -------------------------------------------------------------
// 068r2g (2026-12): M0 row round, R2-RESULTS.md sec.0g.  MRF: the mixer
// cells' (W, b, gamma) learned by one Kalman filter per row of the 4 cells
// that differ only in c1>>6 (sh_mixrow.inc), 12x12 covariance, exchangeable
// prior (rho W 0.28, b 0.66, gamma 0.53); each cell predicts from its own
// theta.  275377/257493/534521 = 1067391, -1508 vs. 2f, -1.61% vs. 068;
// holdout -2063.  rho = 0 is the 2f per-cell filter (1068898, rounding).
// -------------------------------------------------------------
// 068r2f (2026-12): full refit, R2-RESULTS.md sec.0f.  Same code; three optv
// passes over the 142 live knobs of C0 C1 S0 M0 (11 widened by a bit):
// 275340/258284/535275 = 1068899, -1289 vs. 2e, -1.47% vs. 068; holdout
// (topics.py, bash, make) -1520.
// -------------------------------------------------------------
// 068r2e (2026-12): S0 row round, R2-RESULTS.md sec.0e.  RKF: one Kalman
// filter per S0 row over its knots' ln K (sh_rowkf.inc), 7x7 covariance,
// joint update of the two bracketing knots, q at its floor, no smoothness
// prior.  Default RKF 1: 275496/258745/535947 = 1070188, -421 vs. 2d
// (the refitted old K updater: -96).  mw in the filter and forgetting lose.
// -------------------------------------------------------------
// 068r2d (2026-12): counter round, R2-RESULTS.md sec.0d.  CEKF: a per-cell
// extended Kalman filter for a counter's (u, v, mw logit, ln K), P in the
// slots the Newton step leaves unused (cell stays 96 B).  Default: C1's mw
// and ln K only (CEKF 2, CEKFP 6): 275565/258895/536149 = 1070609, -243 vs.
// 2c.  On C0 and S0, and with u/v in the filter, it loses after fitting;
// forgetting CEFG and empirical Fisher CEKH are off.
// -------------------------------------------------------------
// 068r2c (2026-12): mixer round, R2-RESULTS.md sec.0c.  Same model; the
// mixer cell learns (W, b, gamma) with an extended Kalman filter (EKF,
// ECM: h = the Fisher information of the blended E2E objective) in place of
// its three ParamUpdaters; pseudo-observations b = 0 and gamma = 0 replace
// BPRI; boxes refit 2.0-4.5x wider; C0 C1 S0 M0 refit.
// 275578/258949/536325 = 1070852, -0.63% vs. 2b, -1.29% vs. 068.
// Measured and off: per-parameter E2E (E2EW/B/G), ECM on the ParamUpdaters,
//   linear/log-linear pool blend MIXL, input-confidence gate MGT, age-
//   scheduled boxes BXM; on EKF: free weights EKL, moderation EKM,
//   forgetting EFG, tempered likelihood EKH, W prior EKWP, diagonal EKD.
//   -DEKF=0 -DECM=0 with the 2b constants gives 1077652.
// -------------------------------------------------------------
// 068r2b (2026-12), measured on book1 / wcc386 / book1wcc (baseline 276878 /
// 264911 / 543080 = 1084869; R2-RESULTS.md sec.0b).  Default build: the
// components only -- no tiers, no shared cells, no new context:
//   SSE cells   SSE_SINGLE: one interpolation factor on the E2E error;
//               SSEJ: the cells' own error is the interpolated output's.
//   mixer       MIXG: per-cell log gain of the blend, |gamma| <= GBOX/256
//               (Config_G, own updater knobs); M0_BPRI: L2 pull of the bias
//               toward 0 per event (D += lam*b, R += lam), box widened.
//   knobs       S0 NB 7, S0_E2E 0.95; C0 C1 S0 M0 refit with optv.pl.
// Optimizer variants measured and off (code kept, 0 = identical stream):
//   anti-windup AW*, R from the descent gradient RG*, priors toward the
//   seed PR*, initial curvature R0*, exact u/v Hessian UVHX, v residual
//   weight LVB, g^2 curvature weight SQW, gradient clip GCL*, step-size
//   adaptation SMD, iterate averaging PAV, joint (W,b) step MX2, soft box
//   SBL, dual bias B2T, joint own error CJ (R2-RESULTS.md sec.0b.2).
// 068r2 tiers (a model change; constants of that build: commit 7e81239),
// off here: GTIER/G0 global and NXT/T0 depth SSE tiers blended by B0,
//   CALIB/Q0 C0 output curve, MIXSH/MIXSH_B/MIXAGE mixer tiers, CSH shared
//   C0 K/mw tier, NYT/T1 byte-context tiers (B1).
// Also measured and off: SURPA/SURPB surprise retention, PC0/PC1
//   pseudo-counts, MISSB miss-rate top, CALIB1, SLOPE, TMC.
// -------------------------------------------------------------

// C library headers
#include <stdlib.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <filesystem>

// Intel SSE/AVX intrinsics to fix the denormal microcode penalty
#if defined(__SSE3__) || defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

typedef unsigned short word;
typedef unsigned int   uint;
typedef unsigned char  byte;
typedef unsigned long long qword;

// gradtest.cpp (gt.sh) and gradtest_mix.cpp (gtm.sh) build the coder with
// -DGRAD_TEST and check the gradient and curvature terms its updaters take
// against finite differences; the hook records them (gd = -dL/dtheta as the
// updater descends it, gr = the own error's, hc the curvature term, 0 from the
// Kalman filters) and is empty otherwise.
#ifdef GRAD_TEST
 void grad_test_hook( float gd, float gr, float hc );
 #define GRAD_HOOK(gd,gr,hc) grad_test_hook(gd,gr,hc)
#else
 #define GRAD_HOOK(gd,gr,hc) ((void)0)
#endif


#ifdef __GNUC__
 #define INLINE   __attribute__((always_inline))
 #define NOINLINE __attribute__((noinline))
 #define ALIGN(n) __attribute__((aligned(n)))
 #define restrict __restrict
#else
 #define INLINE   __forceinline
 #define NOINLINE __declspec(noinline)
 #define ALIGN(n) __declspec(align(n))
#endif

// length of a seekable file; false for a pipe
static bool flen( FILE* f, qword& len ) {
#ifdef _WIN32
  if( _fseeki64( f, 0, SEEK_END ) ) return false;
  const long long n = _ftelli64( f );
#else
  if( fseeko( f, 0, SEEK_END ) ) return false;
  const long long n = ftello( f );
#endif
  if( n<0 || fseek( f, 0, SEEK_SET ) ) return false;
  len = n;
  return true;
}

static int fail( int code, const char* what, const char* name ) {
  fprintf( stderr, "coder0: %s: %s\n", name, what );
  return code;
}

#include "sh_v2f.inc"
static const int mSCALE = SCALE-1;
static const float iSCALE = 1.0f/SCALE;

#include "sh_mapping.inc"
// C0/C1/S0/M0 knobs, context masks and context builders (their Table()
// storage comes with the _h.inc headers below, once the cell types are
// complete)
#include "MOD/sh_model-C0_p.inc"
#include "MOD/sh_model-C1_p.inc"
#include "MOD/sh_model-S0_p.inc"
#include "MOD/sh_model-M0_p.inc"
#include "MOD/sh_model-G0_p.inc"
#include "MOD/sh_model-Q0_p.inc"
#include "MOD/sh_model-T0_p.inc"
#include "MOD/sh_model-T1_p.inc"
#include "MOD/sh_model-B0_p.inc"
#include "MOD/sh_model-B1_p.inc"

// Table() element counts of the tuning build (IDX-FORMAT.md sec.9)
static inline unsigned long long tbl_n( unsigned long long n ) { return n; }



// ---------------------------------------------


static inline float clip(float x, float d) {
  return fminf(fmaxf(x, -d), d);
}

static inline float clamp(float p) {
  return fminf(fmaxf(p, 1.0f), float(mSCALE));
}

static inline float clamp(float x, float min_val, float max_val) {
  return fminf(fmaxf(x, min_val), max_val);
}

// Schraudolph's approximations replace logf/expf from here on, the init-time
// wrappers below included (schrau.inc).
#ifdef GRAD_TEST
 #include "schrau_exact.inc"
#else
 #include "schrau.inc"
#endif

// Init-time transcendentals that must not be constant-folded: the shipping
// build would fold a log/exp of a folded knob at compile time while the
// tuning build evaluates it at runtime, and the two can differ by an ulp --
// enough to change the stream by a byte.  The volatile copy is the barrier:
// a plain static wrapper is inlined under -O3/LTO and folded anyway (seen on
// KYHI = ln(kMax) at kMax = 1.0311, where libm's logf is an ulp below MPFR's:
// the K box wall differed and the streams drifted by a byte).  gc.sh also
// passes -fno-builtin-logf -fno-builtin-expf, which closes the same hole for
// any libm logf/expf of a constant elsewhere.
static float rt_logf( float x ) { volatile float v = x; return logf(v); }
static float rt_expf( float x ) { volatile float v = x; return expf(v); }

// SSE stage geometry the CP_S0 bundle needs, ahead of config.hpp: the bound
// on the bucket count (the seed arrays are sized by it), the clamp
// of the NB knob into it, and the per-bucket seeds of a fresh row -- the
// identity init of sh_SSE.inc: bucket j at its own probability sq(s_j),
// inverted through the cell's output map p = sq( K * st( q0*(1-mw) +
// mwP0*mw ) ) at the seed K and mw, with total mass T0 so the first updates
// move it at a controlled rate.  Evaluated once per bundle (rt_expf: not
// constant-folded).
#ifndef SSE_NB_MAX
#define SSE_NB_MAX 16          // bound on the bucket count (the seed arrays)
#endif
static constexpr int sse_nb_clamp( int nb ) { return nb<2 ? 2 : nb>SSE_NB_MAX ? SSE_NB_MAX : nb; }

struct SSE_Seeds { float a[SSE_NB_MAX], b[SSE_NB_MAX]; };   // InitN( a[j], b[j] ) of bucket j
static SSE_Seeds sse_seeds( int nb, float lim, float K, float M, float mwP0, float T0 ) {
  SSE_Seeds s = {};
  for( int j=0; j<nb; j++ ) {
    float s_j = -lim + float(j)*(2.0f*lim/float(nb-1));
    float pm  = 1.0f/(1.0f+rt_expf( -(s_j / K) ));
    float q0  = (pm - mwP0*M) / (1.0f - M);
    q0 = clamp( q0, 1.0f/4096, 1.0f-1.0f/4096 );
    s.a[j] = q0*T0; s.b[j] = (1.0f-q0)*T0;
  }
  return s;
}


// --- Component-improvement variants (compile-time; 0 = the baseline) ---
#ifndef MISSB
#define MISSB 0          // bit mask C0=1 C1=2 S0=4: the miss rate's top is the v box's vMax
#endif
#define C0_MISSBIT 1
#define C1_MISSBIT 2
#define S0_MISSBIT 4
#define G0_MISSBIT 8
#define Q0_MISSBIT 16
#define T0_MISSBIT 32
#define T1_MISSBIT 64
// optimizer round (0 = the previous stream)
#ifndef AWK
#define AWK 0            // anti-windup on ln K: bundle mask (C0 1, C1 2, S0 4)
#endif
#ifndef AWM
#define AWM 0            // ... on the mw logit
#endif
#ifndef AWUV
#define AWUV 0           // ... on u/v at their own boxes
#endif
#ifndef AWDI
#define AWDI 0           // ... on u/v at the (ln wr0, ln wr1) clamp
#endif
#ifndef AWMIX
#define AWMIX 0          // ... mixer: W 1, b 2, gain 4
#endif
#ifndef AWF
#define AWF 0.0f         // D is scaled by AWF when a box binds
#endif
#ifndef RGK
#define RGK 0            // R's Fisher part from the descent gradient: ln K, bundle mask
#endif
#ifndef RGM
#define RGM 0            // ... mw logit
#endif
#ifndef RGUV
#define RGUV 0           // ... u/v
#endif
#ifndef RGMIX
#define RGMIX 0          // ... mixer: W 1, b 2, gain 4
#endif
#ifndef SSEJ
#define SSEJ 1           // SSE cells: own error = the interpolated output's
#endif
#ifndef SMD
#define SMD 0            // mixer step multipliers (delta-bar-delta): W 1, b 2
#endif
#ifndef SMB
#define SMB 0.02f        // ... log step per update
#endif
#ifndef SML
#define SML 1.0f         // ... |log multiplier| bound
#endif
#ifndef PRB
#define PRB 0            // L2 prior toward the seed: bundle mask, strengths PRK PRM PRU PRV
#endif
#ifndef PRK
#define PRK 0.0f
#endif
#ifndef PRM
#define PRM 0.0f
#endif
#ifndef PRU
#define PRU 0.0f
#endif
#ifndef PRV
#define PRV 0.0f
#endif
#ifndef PRW
#define PRW 0.0f         // mixer W toward WX0
#endif
#ifndef PRBB
#define PRBB 0.0f        // mixer b toward 0
#endif
#ifndef UVHX
#define UVHX 0           // exact u/v Hessian: 1 without, 2 with the cross trace (bundle mask UVHB)
#endif
#ifndef UVHB
#define UVHB 0
#endif
#ifndef R0MASK
#define R0MASK 0         // initial curvature sums of ln K and mw (R0K, R0M): bundle mask
#endif
#ifndef R0K
#define R0K 0.0f
#endif
#ifndef R0M
#define R0M 0.0f
#endif
#ifndef R0W
#define R0W 0.0f         // mixer W, b initial curvature sums
#endif
#ifndef R0BB
#define R0BB 0.0f
#endif
#ifndef PRG
#define PRG 0.0f         // mixer log gain toward 0
#endif
#ifndef SQW
#define SQW 0            // curvature of a fractional event weighted g^2, not g: bundle mask
#endif
#ifndef GCLB
#define GCLB 0           // u/v descent gradient clipped at GCLU/GCLV x RMS: bundle mask
#endif
#ifndef GCLU
#define GCLU 3.0f
#endif
#ifndef GCLV
#define GCLV 3.0f
#endif
#ifndef SBL
#define SBL 0.0f         // mixer b: soft box pull beyond +-SBW
#endif
#ifndef SBW
#define SBW 0.59f
#endif
#ifndef B2T
#define B2T 0            // mixer: second, leaky bias (prior B2L, step multiplier B2N)
#endif
#ifndef B2L
#define B2L 0.1f
#endif
#ifndef B2N
#define B2N 1.0f
#endif
#ifndef LVB
#define LVB 0            // v: weight LVL of its clipped curvature residual (R role split): bundle mask
#endif
#ifndef LVL
#define LVL 1.0f
#endif
#ifndef E2EW
#define E2EW -1.0f       // mixer: per-parameter E2E of W, b, gain (< 0: M0_E2E)
#endif
#ifndef E2EB
#define E2EB -1.0f
#endif
#ifndef E2EG
#define E2EG -1.0f
#endif
#ifndef ECM
#define ECM 1            // mixer curvature of the blended objective: 1 shift, 2 Gauss-Newton form
#endif
#ifndef ECP
#define ECP 7            // ... on W 1, b 2, gain 4
#endif
#ifndef ECL
#define ECL -1.0f        // ... lam (< 0: the parameter's E2E)
#endif
#ifndef MIXL
#define MIXL 0           // mixer: blend of log-linear and linear pooling, weight MLA
#endif
#ifndef MLA
#define MLA 0.25f
#endif
#ifndef MGT
#define MGT 0            // mixer: input-confidence gate W_eff = W + v*MGS*(|s1|-|s2|), |v| <= MGB
#endif
#ifndef MGS
#define MGS 0.125f
#endif
#ifndef MGB
#define MGB 1.0f
#endif
#ifndef BXM
#define BXM 0            // mixer: age-scheduled boxes on W 1, b 2, gain 4
#endif
#ifndef BXK
#define BXK 0.0f
#endif
#ifndef BXY
#define BXY 1.0f
#endif
#ifndef BXT
#define BXT 256.0f
#endif
#ifndef EKF
#define EKF 1            // mixer: extended Kalman filter on (W, b, gamma) in place of the ParamUpdaters
#endif
#ifndef EFG
#define EFG 0.0f         // ... exponential forgetting of P per event
#endif
#ifndef EKD
#define EKD 0            // ... diagonal covariance only (diagnostic)
#endif
#ifndef EKM
#define EKM 0.0f         // ... Bayesian moderation of the mixed logit by its variance J'PJ
#endif
#ifndef EKH
#define EKH 1.0f         // ... information scale of an event in the covariance update
#endif
#ifndef EKL
#define EKL 0            // ... free weights z = a1*s1 + a2*s2 + b in place of (W, gamma)
#endif
#ifndef ELA
#define ELA 0.04f        // ... EKL prior variance of a1, a2
#endif
#ifndef ELQ
#define ELQ 1e-7f        // ... EKL process noise of a1, a2
#endif
#ifndef ALO
#define ALO -0.25f       // ... EKL box of a1, a2
#endif
#ifndef AHI
#define AHI 2.0f
#endif
#ifndef ZRF
#define ZRF 0            // C0: one Kalman filter per row of 4 cells (mw, ln K): over c2&3 (1), c2>>6 (2), node&3 (3), c1&3 (4)
#endif
#ifndef ZRMB
#define ZRMB 6           // ZRMC: a row = the C0 cells of one node and c1 whose c2 differ only in the low ZRMB bits (> 8: c1's too)
#endif
#ifndef ZOPT
#define ZOPT 0           // C0's optimizer state by row (rows of ZRMB): curvature R (1), momentum D (2), pull toward the row's mean (4), new cells at the row's mean (8)
#endif
#ifndef XRMC
#define XRMC (!(MRF || MIXSH || MIXAGE)) // M0 (MRF 0, no mixer tiers): the cells' (W, b, gamma) steps coupled across a row (M0_ZRRW/B/G, M0_ZRAG); default since 2m
#endif
#ifndef XRMB
#define XRMB 6           // XRMC: row = node, ((c1>>6)*256 + c2) >> XRMB (XRMK 0) or (c2*4 + (c1>>6)) >> XRMB (XRMK 1)
#endif
#ifndef XRMK
#define XRMK 0
#endif
#ifndef YRMC
#define YRMC (!(CRF || CALIB1)) // C1 (CRF 0): the cells' mw/K steps coupled across a row (C1_ZRRM, C1_ZRRK, C1_ZRAG); row = node, c1 >> YRMB; default since 2m
#endif
#ifndef YRMB
#define YRMB 4
#endif
#ifndef WRMC
#define WRMC 0           // S0: the knots' (mw logit, ln K) steps coupled across nodes, per knot (S0_ZRRM, S0_ZRRK, S0_ZRAG)
#endif
#ifndef WRMK
#define WRMK 0           // WRMC rows: the nodes with the same cxt >> WRMB (0), the node's depth (1), all nodes (2)
#endif
#ifndef WRMB
#define WRMB 2
#endif
#ifndef ZRMC
#define ZRMC (!(ZRF || CALIB)) // C0: a cell's mw/K Newton steps also move its row's cells, by rho (C0_ZRRM, C0_ZRRK) / (1 + age*C0_ZRAG/256) (1); a shared row offset (2)
#endif
#ifndef CEKF
#define CEKF (ZRF ? 3 : 2) // counters: extended Kalman filter on (u, v, mw, K): C0 1, C1 2, S0 4
#endif
#ifndef CEKFP
#define CEKFP 6          // ... parameters in the filter: u,v 1, mw 2, K 4
#endif
#ifndef CEKFX
#define CEKFX 0          // ... covariance in its own slots (screening; required unless CEKFP 7)
#endif
#ifndef CEFG
#define CEFG 0.0f       // ... exponential forgetting of P per unit event
#endif
#ifndef CEKH
#define CEKH 0           // ... h = e_o^2 (empirical Fisher) instead of pK(1-pK)
#endif
#ifndef CRFR
#define CRFR 4           // ... CRF 4: cells per row (4, 8, 16)
#endif
#ifndef CRF
#define CRF 0            // C1: one Kalman filter per row of 4 cells (mw, ln K): over c1>>6 (1), c1 bits 5..6 (2), node&3 (3), c1&3 (4, 2h-2l); 0: per-cell (2d), default since 2m (YRMC); needs -DYRMC=0
#endif
#ifndef MRF
#define MRF 0            // M0: one Kalman filter per row of 4 cells: over c1>>6 (1, 2g-2l), over c2 bits 5..6 (2); 0: per-cell (2c), default since 2m (XRMC); needs -DXRMC=0
#endif
#ifndef SRF
#define SRF (RKF == 1)   // S0 (RKF 1): one Kalman filter per group of rows (ln K): node&3 (1), node&1 (2), the prefix's top 2 bits (3)
#endif
#ifndef RKMC
#define RKMC 0           // S0: the mw Newton steps of the two bracketing knots move the row's other knots: rho^|i-k| (1), rho (2), -rho within the pair (3)
#endif
#ifndef RKFB
#define RKFB 0           // RKF 3: K and mw as two filters (block-diagonal P)
#endif
#ifndef RKF
#define RKF (NTIER == 1) // S0 (no SSE tiers): one Kalman filter per row over the knots' ln K (1) and/or mw (2); 0: the Newton steps
#endif
#ifndef CJ
#define CJ 0             // C0 (1), C1 (2): own error from the mixer output (joint loss)
#endif
#ifndef MX2
#define MX2 0            // mixer: joint (W, b) Newton step with a cross-curvature EMA
#endif
#ifndef XWB
#define XWB 1.0f         // ... weight of the cross term
#endif
#ifndef XHB
#define XHB 0.0f         // ... weight of its exact (residual) part
#endif
#ifndef XMB
#define XMB 0.999f       // ... decay of the cross EMA
#endif
#ifndef MXDET
#define MXDET 0.1f       // ... det guard
#endif
#ifndef PAV
#define PAV 0            // mixer: predict from iterate averages of W (1), b (2), rate PAVA
#endif
#ifndef PAVA
#define PAVA 0.1f
#endif
#ifndef SMDN
#define SMDN 0           // ... 1: normalized correlation instead of the sign
#endif
#ifndef SURPF
#define SURPF 0          // surprise function of the retention scaling: 0 p_o, 1 -ln(1-p_o), 2 p_o^2
#endif
#ifndef SSE_SINGLE
#define SSE_SINGLE 1     // SSE cells: one interpolation factor on the end-to-end error
#endif
#ifndef MIXSH
#define MIXSH 0          // mixer: additive shared tier per bit-tree node (M0 cell W + node cell W)
#endif
#ifndef MIXSH_B
#define MIXSH_B 0        // ... the bias as well
#endif
#ifndef MIXG
#define MIXG 1           // mixer log gain on the blended logit: 1 per cell, 2 per node tier, 3 both
#endif
#ifndef SLOPE
#define SLOPE 0          // end-to-end chain through the SSE: 0 its slope, 1 slope = 1, 2 slope >= 0
#endif
#ifndef CSH
#define CSH 0            // C0: additive shared tier of K (1), mw (2), both (3); context CSHC: 0 node, 1 (c1,node)
#endif
#ifndef CSHC
#define CSHC 1
#endif
#ifndef CSHBK
#define CSHBK 1.0f       // box of the shared ln K offset
#endif
#ifndef CSHBU
#define CSHBU 1.0f       // box of the shared u/v offsets
#endif
#ifndef CSHBM
#define CSHBM 2.0f       // box of the shared mw-logit offset
#endif
#ifndef MIXAGE
#define MIXAGE 0         // mixer: a second additive tier by C0 cell age bucket: 1 (age), 2 (age, node), 3 (age x det, node)
#endif
#ifndef CALIB1
#define CALIB1 0         // C1 output curve (Q0 cells), rows by det-so-far of the C1 cell
#endif
#ifndef CALIB
#define CALIB 0          // shared C0 output curve (Q0 cells): 0 off, 1 one row, 2 det-so-far, 3 age bucket, 4 age x det
#endif
#ifndef GTIER
#define GTIER 0          // global SSE tier (G0 cells, no context) beside S0[node]
#endif
#ifndef NXT
#define NXT 0            // extra SSE tiers (T0 cells), contexts in XTSPEC: {c2 top bits, c1 top bits, node?}
#endif
#ifndef XTSPEC
#define XTSPEC {{0,0,2}} // default: one tier per bit depth
#endif
#ifndef NYT
#define NYT 0            // byte-context SSE tiers (T1 cells), contexts in YTSPEC: {c2 top bits, c1 top bits, node?}
#endif
#if NYT && !defined(YTSPEC)
#error "NYT > 0 needs YTSPEC"
#endif
#define NTIER (1+GTIER+NXT+NYT)
#ifndef TMC
#define TMC 0            // context of the tier blend (B0 cells): 0 one, 1 node
#endif
#if MIXAGE && !MIXSH
#error "MIXAGE needs MIXSH: the second mixer tier is added to the first"
#endif

// --- Configuration Struct Declarations ---

#define def_Config(Config) struct Config {\
  static const float momentum_D, momentum_R, NW, inc, stepMax, minVal,maxVal, grad2_clip, D_clip, R_clip, R0; \
  static const int NAG; };

// Parameter bundles of the two counter tables the mixer blends: C0_* and
// C1_* constants from IDX/sh_model-C0.idx / -C1.idx.  Same cell, same
// derived constants, independent knobs; the context each table is indexed
// by is its .idx's Index Cx.
#define CP_NAME     CP_C0
#define CP_PFX      C0_
#include "config.hpp"

#define CP_NAME     CP_C1
#define CP_PFX      C1_
#include "config.hpp"

// Parameter bundle of the SSE cells: S0_* constants from IDX/sh_model-S0.idx.
#define CP_NAME     CP_S0
#define CP_PFX      S0_
#define CP_SSE      1
#include "config.hpp"

// Parameter bundles of the other SSE cells, each its own IDX/sh_model-*.idx
// (cloned from S0): G0 the global tier, Q0 the C0 output curve, T0 the extra
// tiers.
#define CP_NAME     CP_G0
#define CP_PFX      G0_
#define CP_SSE      1
#include "config.hpp"
#define CP_NAME     CP_Q0
#define CP_PFX      Q0_
#define CP_SSE      1
#include "config.hpp"
#define CP_NAME     CP_T0
#define CP_PFX      T0_
#define CP_SSE      1
#include "config.hpp"
#define CP_NAME     CP_T1
#define CP_PFX      T1_
#define CP_SSE      1
#include "config.hpp"

// Parameter bundle of the 2-input mixer: M0_* constants from IDX/sh_model-M0.idx.
#define CP_NAME     CP_M0
#define CP_PFX      M0_
#include "config_mix2.hpp"
// ... and of the tier blend: B0_* from IDX/sh_model-B0.idx (cloned from M0)
#define CP_NAME     CP_B0
#define CP_PFX      B0_
#include "config_mix2.hpp"
// ... and of the tier blend with the byte-context tiers (NYT > 0): B1_*
#define CP_NAME     CP_B1
#define CP_PFX      B1_
#include "config_mix2.hpp"
#if NYT
 #define CP_TB CP_B1
 static const float B0_FULLf = clamp( float(B1_FULL)/256, 0.0f, 1.0f );
#else
 #define CP_TB CP_B0
 static const float B0_FULLf = clamp( float(B0_FULL)/256, 0.0f, 1.0f );
#endif


#include "sh_pupdater.inc"

#if CRF || ZRF
typedef void (*CrfFn)( float Jx, float Jy, float ee, float g, float pK );
#endif
#if CRF
static CrfFn crf_fn = 0;   // CRF: the C1 row filter step (sh_c1row.inc)
#endif
#if ZRMC==2
static float ZRO[ ((65535u >> ZRMB) + 1u) * 255u * 2u ];   // ZRMC 2: the C0 rows' (x, y) offsets
#endif
#include "sh_coupler.inc"
#if ZRMC==1
static StepCoupler<2> ZCP;   // ZRMC 1: C0's (mw logit, ln K) steps coupled across rows
#endif
#if ZOPT
static float* ZOT;   // ZOPT: C0's optimizer state by row (D, R of mw; D, R of K; the row's mean mw, K)
#endif
#if XRMC
enum { XNP = (MIXG&1) ? 3 : 2 };
static StepCoupler<XNP> XCP; // XRMC: M0's (W, b, gamma) steps coupled across rows (MIXG 0: W, b)
#endif
#if YRMC
static StepCoupler<2> YCP;   // YRMC: C1's (mw logit, ln K) steps coupled across rows
#endif
#if WRMC
static StepCoupler<2> WCP;   // WRMC: S0's knots' (mw logit, ln K) steps coupled across nodes; slot (row, knot)
static inline uint wrm_row( uint cxt ) { return WRMK==2 ? 0u : WRMK==1 ? uint(31 - __builtin_clz(cxt)) : (cxt >> WRMB); }
#endif
#if ZRF
static CrfFn zrf_fn = 0;   // ZRF: the C0 row filter step (sh_c0row.inc)
#endif
#include "sh_counter.inc"
#include "sh_SSE.inc"
#include "sh_mix2.inc"
#include "sh_mixN.inc"

// Element types of the tables, then the generated structs that hold them
// (IDX-FORMAT.md sec.9).  M0_T::M0_tbl is a Table() of mixer cells: a fixed
// array in the shipping build, a pointer allocated by M0_Init() in the tuning
// build.  So are the counter tables and the SSE's: S0_T::S0_tbl holds NB
// cells per row context, a row being NB consecutive cells, and SSE<CP_S0>
// is the mapping over one (sh_SSE.inc).
typedef Counter<CP_C0> C0_Cell;
typedef Counter<CP_C1> C1_Cell;
typedef Counter<CP_S0> SSE_Cell;
typedef SSE<CP_S0>     S0_SSE;
#if RKF || SRF || CRF || MRF || ZRF
#include "sh_rowfilter.inc"
#endif
#if RKF
#include "sh_rowkf.inc"
#endif
#if SRF
#include "sh_s0grp.inc"
#endif
typedef Counter<CP_G0> G0_Cell;  typedef SSE<CP_G0> G0_SSE;
typedef Counter<CP_Q0> Q0_Cell;  typedef SSE<CP_Q0> Q0_SSE;
typedef Counter<CP_T0> T0_Cell;  typedef SSE<CP_T0> T0_SSE;
typedef Counter<CP_T1> T1_Cell;  typedef SSE<CP_T1> T1_SSE;
#include "MOD/sh_model-C0_h.inc"   // C0_T: the C0 cells, one per context (IDX Index Cx of sh_model-C0.idx)
#include "MOD/sh_model-C1_h.inc"   // C1_T: the C1 cells, one per context (IDX Index Cx of sh_model-C1.idx)
typedef Mix2<CP_M0> Mix2_Cell;


#include "MOD/sh_model-S0_h.inc"
#include "MOD/sh_model-M0_h.inc"
#if MRF
#include "sh_mixrow.inc"
static_assert( EKF && EKM == 0.0f && !EKL && EFG == 0.0f && !EKD && !MIXL && !MGT && !BXM && !MIXSH && !MIXAGE, "MRF: the plain mixer EKF path only" );
#endif
#include "MOD/sh_model-G0_h.inc"
#include "MOD/sh_model-Q0_h.inc"
#include "MOD/sh_model-T0_h.inc"
#include "MOD/sh_model-T1_h.inc"
#include "MOD/sh_model-B0_h.inc"
#include "MOD/sh_model-B1_h.inc"
#if NXT
static const int xts[][3] = XTSPEC;   // {c2 bits, c1 bits, node: 0 none, 1 node, 2 bit depth}
static_assert( sizeof(xts)/sizeof(xts[0]) == NXT, "XTSPEC: one entry per T0 tier" );
#endif
#if NYT
static const int yts[][3] = YTSPEC;
static_assert( sizeof(yts)/sizeof(yts[0]) == NYT, "YTSPEC: one entry per T1 tier" );
#endif
// row of a tier context {c2 top bits, c1 top bits, node: 0 none, 1 node, 2 bit depth}
static inline qword tier_row( const int* t, uint c2, uint c1, uint cxt ) {
  qword r = ((qword(c2) >> (8-t[0])) << t[1]) | (qword(c1) >> (8-t[1]));
  if( t[2]==1 ) r = (r<<8) | cxt;
  if( t[2]==2 ) r = (r<<3) | (31-__builtin_clz(cxt));
  return r;
}
static inline qword tier_rows( const int* t ) { return qword(1) << (t[0] + t[1] + (t[2]==1 ? 8 : t[2]==2 ? 3 : 0)); }

static const uint CNUM = 256;

ALIGN(64) Rangecoder rc;
C0_T C0;           // the C0 cells: C0.C0_tbl[C0_MakeCx(..)]
C1_T C1;           // the C1 cells: C1.C1_tbl[C1_MakeCx(..)]
#if CRF
#include "sh_c1row.inc"
static_assert( (CEKF & 2) && (CEKFP & 6) == 6 && !(CEKFP & 1) && !CEKFX && !CEKH && CEFG == 0.0f, "CRF: the C1 mw/K filter path only" );
#endif
static_assert( !(ZRMC && (ZRF || CALIB)), "ZRMC: C0's Newton steps, not with ZRF or CALIB" );
static_assert( !(YRMC && CRF) && !(XRMC && MRF), "YRMC, XRMC: the couplers replace C1's and M0's row filters" );
static_assert( !(WRMC && NTIER > 1), "WRMC: S0 alone (no tiers)" );
static_assert( !(RKF && NTIER > 1), "RKF: S0 alone; with SSE tiers its ln K stays on the Newton step" );
static_assert( !(SRF && RKF != 1), "SRF: S0 ln K on the row filter (RKF 1)" );
static_assert( !(XRMC && (MIXSH || MIXAGE)), "XRMC: the plain mixer path only" );
static_assert( !(YRMC && CALIB1), "YRMC: not with CALIB1" );
#if ZRF
#include "sh_c0row.inc"
static_assert( (CEKF & 1) && (CEKFP & 6) == 6 && !(CEKFP & 1) && !CEKFX && !CEKH && CEFG == 0.0f && !CSH, "ZRF: the C0 mw/K filter path only" );
#endif

S0_T S0;           // the SSE cells, NB per context: row at S0.S0_tbl[S0_MakeCx(..)*CP_S0::NB]
M0_T M0;           // the mixer cells: M0.M0_tbl[context]
#if MRF
static MixRowKF* MRK;   // MRF: the M0 row filters
#endif

int main( int argc, char** argv ) {
  uint f_DEC, i, c=0, f_len, f_pos, cxt, bit=0, p;
  FILE* f;
  FILE* g;

#if defined(__SSE3__) || defined(__x86_64__) || defined(_M_X64)
  _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
  _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif

  const char mode = argc>=4 ? argv[1][0] : 0;
  if( mode!='c' && mode!='d' ) {
    printf(
      "Counter-mix compressor - SSE( mix2( C0, C1 ) ) of adaptive counter tables\n"
      "\n"
      "Usage: %s <mode> <input> <output>\n"
      "\n"
      "Arguments:\n"
      "  <mode>    'c' for compress, 'd' for decompress\n"
      "  <input>   Input file path\n"
      "  <output>  Output file path\n"
      "\n", argv[0]
    );
    return 1;
  }

  // everything that can be refused is, before the output file is opened (and truncated)
  f_DEC = (mode=='d');
  f = fopen(argv[2],"rb"); if( f==0 ) return fail( 2, "cannot open the input", argv[2] );
  if( f_DEC==0 ) {   // the header is the length in 32 bits
    qword len;
    if( !flen( f, len ) || len>0xFFFFFFFFu ) return fail( 2, "the input must be a seekable file under 4 GB", argv[2] );
    f_len = uint(len);
  } else {
    if( fread( &f_len, 1,sizeof(f_len), f ) != sizeof(f_len) ) return fail( 4, "no header: not a coder0 file", argv[2] );
  }
  std::error_code ec;
  if( std::filesystem::equivalent( argv[2], argv[3], ec ) ) return fail( 3, "the output is the input file", argv[3] );
  g = fopen(argv[3],"wb"); if( g==0 ) return fail( 3, "cannot open the output", argv[3] );

  if( f_DEC==0 ) {
    fwrite( &f_len, 1,sizeof(f_len), g );
    rc.StartEncode(g);
  } else rc.StartDecode(f);

  C0.C0_Init(); for( i=0; i<uint(C0_Cx_Volume); i++ ) C0.C0_tbl[i].Init();
  C1.C1_Init(); for( i=0; i<uint(C1_Cx_Volume); i++ ) C1.C1_tbl[i].Init();
#if CRF
  CRK = new C1RowKF[16384]; for( i=0; i<16384u; i++ ) CRK[i].Init(); crf_fn = crf_update;
#endif
#if ZRMC==1
  ZCP.Init( ((65535u >> ZRMB) + 1u) * 255u, C0_Cx_Volume );
#endif
#if XRMC
  XCP.Init( ((1023u >> XRMB) + 1u) * 255u, M0_Cx_Volume );
#endif
#if YRMC
  YCP.Init( ((255u >> YRMB) + 1u) * 255u, C1_Cx_Volume );
#endif
#if WRMC
  WCP.Init( 256u * SSE_NB_MAX, 256u * SSE_NB_MAX );
#endif
#if ZOPT
  ZOT = new float[ ((65535u >> ZRMB) + 1u) * 255u * 6u ];
  for( i=0; i<((65535u >> ZRMB) + 1u) * 255u; i++ ) { float* t = &ZOT[i*6];
    t[0] = C0.C0_tbl[0].mw_state.D; t[1] = C0.C0_tbl[0].mw_state.R; t[2] = C0.C0_tbl[0].k_state.D; t[3] = C0.C0_tbl[0].k_state.R;
    t[4] = C0.C0_tbl[0].mw_state.val; t[5] = C0.C0_tbl[0].k_state.val; }
#endif
#if ZRF
  {  // zero pages: a record is set up at its first use
    void* zp = calloc( size_t(C0RowKF::ROWS) * sizeof(C0RowKF) + 64, 1 );
    if( !zp ) { fprintf( stderr, "ZRF: out of memory\n" ); exit(1); }
    ZRK = (C0RowKF*)( (size_t(zp) + 63) & ~size_t(63) ); zrf_fn = zrf_update;
  }
#endif
  M0.M0_Init(); for( i=0; i<uint(M0_Cx_Volume); i++ ) M0.M0_tbl[i].Init();
  S0.S0_Init(); for( i=0; i<uint(S0_Cx_Volume); i++ ) S0_SSE::Init( &S0.S0_tbl[ qword(i)*CP_S0::NB ] );
#if MRF
  MRK = new MixRowKF[M0_Cx_Volume/4]; for( i=0; i<uint(M0_Cx_Volume/4); i++ ) MRK[i].Init();
#endif
#if RKF && !SRF
  static RowKF* S0K = new RowKF[S0_Cx_Volume]; for( i=0; i<uint(S0_Cx_Volume); i++ ) S0K[i].Init();
#endif
#if SRF
  if( S0_Cx_Volume != 255 ) { fprintf( stderr, "SRF: the S0 rows must be the 255 nodes\n" ); exit(1); }
  SGK = new S0GroupKF[256]; for( i=0; i<256u; i++ ) SGK[i].Init();
  for( i=1; i<256u; i++ ) {   // the filters' ln K from the seeded cells
    int a; uint mem[S0GroupKF::R]; S0GroupKF& g = SGK[ S0GroupKF::GroupOf( i, a, mem ) ];
    const SSE_Cell* row = &S0.S0_tbl[ qword(S0_MakeCx(0, i)) * CP_S0::NB ];
    for( int k=0; k<CP_S0::NB; k++ ) g.th[a*CP_S0::NB + k] = row[k].k_state.val;
  }
#endif

  int last_c = 0, c2 = 0;
#if MIXSH
  static Mix2_Cell MS[256]; for( i=0; i<256; i++ ) MS[i].Init0();   // the mixer's node tier
#endif
#if CSH
  typedef Counter<CP_C0>::Shared C0Sh;
  static C0Sh* c0sh = new C0Sh[CSHC ? 65536 : 256]; for( i=0; i<(CSHC ? 65536u : 256u); i++ ) c0sh[i].Init();
  C0Sh* csh = 0;
#else
  Counter<CP_C0>::Shared* csh = 0;
#endif
#if MIXAGE
  static Mix2_Cell MA[16*256]; for( i=0; i<16*256; i++ ) MA[i].Init0();   // the mixer's C0-age tier
#endif
#if CALIB1
  static Q0_Cell Q1r[2*SSE_NB_MAX]; for( i=0; i<2; i++ ) Q0_SSE::Init( &Q1r[i*CP_Q0::NB] );
  static byte* C1seen = new byte[C1_Cx_Volume]();
#endif
#if CALIB || MIXAGE
  static byte* C0seen = new byte[C0_Cx_Volume]();
#endif
#if CALIB
  // the C0 output curve: 8 rows of Q0 cells (CALIB selects the row), and
  // per C0 cell which symbols it has coded (bit0: a 0, bit1: a 1)
  static Q0_Cell Q0r[8*SSE_NB_MAX]; for( i=0; i<8; i++ ) Q0_SSE::Init( &Q0r[i*CP_Q0::NB] );
#endif
#if GTIER
  static G0_Cell G0r[SSE_NB_MAX]; G0_SSE::Init( G0r );             // the global SSE row
#endif
#if NXT
  static T0_Cell* xtt[NXT];
  for( int k=0; k<NXT; k++ ) {
    qword rows = tier_rows( xts[k] );
    xtt[k] = new T0_Cell[rows*CP_T0::NB];
    for( qword r=0; r<rows; r++ ) T0_SSE::Init( &xtt[k][r*CP_T0::NB] );
  }
#endif
#if NYT
  static T1_Cell* ytt[NYT];
  for( int k=0; k<NYT; k++ ) {
    qword rows = tier_rows( yts[k] );
    ytt[k] = new T1_Cell[rows*CP_T1::NB];
    for( qword r=0; r<rows; r++ ) T1_SSE::Init( &ytt[k][r*CP_T1::NB] );
  }
#endif
#if NTIER > 1
  typedef MixN<CP_TB, NTIER> TMix;                                  // the tier blend, per TMC context
  static TMix* tmx = new TMix[256]; for( i=0; i<256; i++ ) tmx[i].Init0();
#endif

  for( f_pos=0; f_pos<f_len; f_pos++ ) {
    if( f_DEC==0 ) {
      const int ch = getc(f); if( ch==EOF ) return fail( 2, "read error", argv[2] );
      c = ch;
    }

    for( cxt=1; cxt<CNUM; ) {
      if( f_DEC==0 ) bit=(c>>7)&1;

      // p = SSE( mix2( C0', C1 ) ): each counter table's cell for this
      // context predicts; C0's logit goes through the shared output curve
      // (CALIB); the mixer cell of this context (plus its node tier, MIXSH)
      // blends the two logits in the stretch domain, z_m = w*z0 + (1-w)*z1 + b,
      // w = sq(W); the SSE stage maps z_m to the final logit: the S0 row of
      // this node and the other tiers (the global row G0, the T0 rows) each
      // interpolate between their bucket cells, and the B0 cell of this node
      // blends the tier logits.  Logits all the way; the one squash is the
      // final probability's.
      uint ox = C0_MakeCx(c2, last_c, cxt);    // C0 cell
      uint oy = C1_MakeCx(c2, last_c, cxt);    // C1 cell
      uint mx = M0_MakeCx(c2, last_c, cxt);    // mixer cell
#if MRF
      int mra; MixRowKF& mrow = MRK[ MixRowKF::RowOf( mx, mra ) ];   // MRF: the row record holds the cell
      if( cxt < 128 ) for( uint nb=0; nb<2; nb++ ) {   // the next bit's two candidate rows
        int t; MRK[ MixRowKF::RowOf( M0_MakeCx(c2, last_c, cxt*2 + nb), t ) ].Prefetch();
      }
#endif
      const uint s0row = S0_MakeCx(last_c, cxt);
      SSE_Cell* sr = &S0.S0_tbl[ qword(s0row) * CP_S0::NB ];   // SSE row: its NB cells
#if SRF
      int srf_a; uint srf_mem[S0GroupKF::R]; S0GroupKF& sg = SGK[ S0GroupKF::GroupOf( cxt, srf_a, srf_mem ) ];
      sg.Sync( srf_a, sr );   // the row's ln K from its group filter
#endif
#if WRMC
      // WRMC: each knot k of the row takes w*(its slot's sums - its copy) (sh_coupler.inc), before S0 predicts
      StepCoupler<2>::Ref wrf[SSE_NB_MAX];
      { const float lo[2] = { CP_S0::MWXLO, CP_S0::KYLO }, hi[2] = { CP_S0::MWXHI, CP_S0::KYHI };
        const size_t wrow = size_t( wrm_row( cxt ) ) * SSE_NB_MAX, wcell = size_t( cxt ) * SSE_NB_MAX;
        for( int k=0; k<CP_S0::NB; k++ ) {
          float* const p[2] = { &sr[k].mw_state.val, &sr[k].k_state.val };
          WCP.Pull( wrf[k], wrow + k, wcell + k, p, StepCoupler<2>::Age( sr[k].age, S0_ZRAG ), lo, hi );
        } }
#endif
#if CSH
      csh = &c0sh[ CSHC ? last_c*256 + cxt : cxt ];
#endif
#if ZRF
      zrf_row = &ZRK[ C0RowKF::RowOf( c2, last_c, cxt, zrf_a ) ];   // ZRF: the cell's (x, y) from its row record
      zrf_row->Touch(); zrf_row->Sync( zrf_a, C0.C0_tbl[ox] );
#endif
#if ZRMC==2
      // ZRMC 2: the cell's (x, y) = its own part + w * its row's offset, w = 1/(1 + age*ZRAG/256);
      // a step d goes rho*d to the row and (1 - w*rho)*d to the cell's own part
      float* zro = &ZRO[ ( ((last_c*256u + c2) >> ZRMB)*255u + cxt - 1 ) * 2 ];
      C0_Cell& zc = C0.C0_tbl[ox];
      const float zwa = C0_ZRAG ? 1.0f / (1.0f + float(zc.age) * (float(C0_ZRAG) / 256.0f)) : 1.0f;
      const float zox = zc.mw_state.val, zoy = zc.k_state.val;
      zc.mw_state.val = clamp( zox + zwa * zro[0], CP_C0::MWXLO, CP_C0::MWXHI );
      zc.k_state.val  = clamp( zoy + zwa * zro[1], CP_C0::KYLO, CP_C0::KYHI );
      const float zex = zc.mw_state.val, zey = zc.k_state.val;
#endif
#if ZRMC==1
      // ZRMC 1: a step d of a cell moves each other cell of its row by rho*w*d, w = 1/(1 + age*ZRAG/256)
      // of that cell; lazily: a cell takes w*(its row's sums of rho*d - its copy of them) at its turn,
      // which is exact as its age changes only at its own update
      C0_Cell& zc = C0.C0_tbl[ox];
      float* const zp[2] = { &zc.mw_state.val, &zc.k_state.val };
      StepCoupler<2>::Ref zr;
      { const float lo[2] = { CP_C0::MWXLO, CP_C0::KYLO }, hi[2] = { CP_C0::MWXHI, CP_C0::KYHI };
        ZCP.Pull( zr, ((last_c*256u + c2) >> ZRMB)*255u + cxt - 1, ox, zp, StepCoupler<2>::Age( zc.age, C0_ZRAG ), lo, hi ); }
#endif
#if ZOPT & 8
      { float* t = &ZOT[ ( ((last_c*256u + c2) >> ZRMB)*255u + cxt - 1 ) * 6 ];   // ZOPT 8: a new cell starts at its row's mean
        C0_Cell& q = C0.C0_tbl[ox]; if( q.age == 0 ) { q.mw_state.val = t[4]; q.k_state.val = t[5]; } }
#endif
      Counter<CP_C0>::Pred pr0 = C0.C0_tbl[ox].PredictF( csh );
#if YRMC
      C1_Cell& yc = C1.C1_tbl[oy];
      float* const yp[2] = { &yc.mw_state.val, &yc.k_state.val };
      StepCoupler<2>::Ref yr;
      { const float lo[2] = { CP_C1::MWXLO, CP_C1::KYLO }, hi[2] = { CP_C1::MWXHI, CP_C1::KYHI };
        YCP.Pull( yr, (last_c >> YRMB)*255u + cxt - 1, oy, yp, StepCoupler<2>::Age( yc.age, C1_ZRAG ), lo, hi ); }
#endif
#if CRF
      crf_row = &CRK[ C1RowKF::RowOf( last_c, cxt, crf_a ) ];   // CRF: the cell's (x, y) from its row record
      crf_row->Sync( crf_a, C1.C1_tbl[oy] );
#endif
      Counter<CP_C1>::Pred pr1 = C1.C1_tbl[oy].PredictF();
      float z0in = pr0.z;
#if CALIB
      Q0_Cell* crow;
      {
        int det = (C0seen[ox] != 3);           // only one symbol coded so far in this C0 cell
        uint ag = C0.C0_tbl[ox].age;
        int ab = ag==0 ? 0 : ag<3 ? 1 : ag<15 ? 2 : 3;
        int ci = CALIB==1 ? 0 : CALIB==2 ? det : CALIB==3 ? ab : ab*2+det;
        crow = &Q0r[ci*CP_Q0::NB];
      }
      SSE_Pred<CP_Q0>      pc  = Q0_SSE::Predict( crow, pr0.z );
      z0in = pc.z;
#endif
      float z1in = pr1.z;
#if CALIB1
      Q0_Cell* crow1 = &Q1r[ (C1seen[oy] != 3) * CP_Q0::NB ];
      SSE_Pred<CP_Q0>      pc1 = Q0_SSE::Predict( crow1, pr1.z );
      z1in = pc1.z;
#endif
#if MIXAGE
      Mix2_Cell* mag;
      {
        uint ag = C0.C0_tbl[ox].age;
        int ab = ag==0 ? 0 : ag<3 ? 1 : ag<15 ? 2 : 3;
        int det = (C0seen[ox] != 3);
        mag = &MA[ MIXAGE==1 ? ab : MIXAGE==2 ? ab*256+cxt : MIXAGE==3 ? (ab*2+det)*256+cxt :
                   MIXAGE==4 ? (last_c>>6)*256+cxt : MIXAGE==5 ? (c2>>6)*256+cxt : MIXAGE==6 ? ((c2>>6)*4+(last_c>>6))*256+cxt : 0 ];
      }
      Mix2_Cell::Pred      pm  = M0.M0_tbl[mx].MixS( z0in, z1in, MS[cxt], mag );
#elif MIXSH
      Mix2_Cell::Pred      pm  = M0.M0_tbl[mx].MixS( z0in, z1in, MS[cxt] );
#elif MRF
      Mix2_Cell::Pred      pm  = mrow.Cell( mra ).Mix( z0in, z1in );
#else
#if XRMC
      Mix2_Cell& xc = M0.M0_tbl[mx];
      float* const xp[XNP] = { &xc.w.val, &xc.b.val,
 #if MIXG&1
        &xc.gm.val
 #endif
      };
      StepCoupler<XNP>::Ref xr;
      { const float lo[3] = { -CP_M0::Wclip, -CP_M0::Bclip, -CP_M0::GB }, hi[3] = { CP_M0::Wclip, CP_M0::Bclip, CP_M0::GB };
        const uint key = XRMK ? (c2*4u + (last_c >> 6)) >> XRMB : ((last_c >> 6)*256u + c2) >> XRMB;
        XCP.Pull( xr, key*255u + cxt - 1, mx, xp, StepCoupler<XNP>::Age( xc.age, M0_ZRAG ), lo, hi ); }
#endif
      Mix2_Cell::Pred      pm  = M0.M0_tbl[mx].Mix( z0in, z1in );
#endif
      SSE_Pred<CP_S0>      ps  = S0_SSE::Predict( sr, pm.z );
      float zf = ps.z, dzf = ps.dzdz;          // final logit, d zf / d z_mix
#if NTIER > 1
      float tz[NTIER], tdz[NTIER];
      tz[0] = ps.z; tdz[0] = ps.dzdz;
 #if GTIER
      SSE_Pred<CP_G0>      pg  = G0_SSE::Predict( G0r, pm.z );
      tz[1] = pg.z; tdz[1] = pg.dzdz;
 #endif
 #if NXT
      T0_Cell* t0r[NXT]; SSE_Pred<CP_T0> t0p[NXT];
      for( int k=0; k<NXT; k++ ) {
        t0r[k] = &xtt[k][ tier_row( xts[k], c2, last_c, cxt ) * CP_T0::NB ];
        t0p[k] = T0_SSE::Predict( t0r[k], pm.z );
        tz[1+GTIER+k] = t0p[k].z; tdz[1+GTIER+k] = t0p[k].dzdz;
      }
 #endif
 #if NYT
      T1_Cell* t1r[NYT]; SSE_Pred<CP_T1> t1p[NYT];
      for( int k=0; k<NYT; k++ ) {
        t1r[k] = &ytt[k][ tier_row( yts[k], c2, last_c, cxt ) * CP_T1::NB ];
        t1p[k] = T1_SSE::Predict( t1r[k], pm.z );
        tz[1+GTIER+NXT+k] = t1p[k].z; tdz[1+GTIER+NXT+k] = t1p[k].dzdz;
      }
 #endif
      TMix& tm = tmx[ TMC==1 ? cxt : TMC==2 ? (31-__builtin_clz(cxt)) : 0 ];
      typename TMix::Pred tp = tm.Mix( tz );
      zf = tp.z; dzf = 0.0f;
      for( int k=0; k<NTIER; k++ ) dzf += tp.d[k]*tdz[k];
#endif
      float pf = sq( zf );                     // final P(bit==0)
      p = uint( clamp( pf*float(SCALE) ) );
#ifdef TRACE_P
      // -DTRACE_P: per-bit trace of (p_C0, p_C1, p_mix, p_final, p) as
      // floats to $TRACE_P, to find the first divergent bit between two builds
      { static FILE* trf = fopen( getenv("TRACE_P") ? getenv("TRACE_P") : "trace.bin", "wb" );
        float v[5] = { pr0.pK, pr1.pK, pm.p, pf, float(p) }; if( trf ) fwrite( v, 4, 5, trf ); }
#endif

      bit = rc.rc_BProcess( p, bit );

      // A2 end to end.  The loss is the coded bit's -ln p_final, so its
      // gradient w.r.t. the final logit is e_f = p_final - [bit==0].
      // Backwards through the stages:
      //   SSE tiers    e_f times (FULL + (1-FULL)*w_k), w_k the tier's blend
      //                weight (FULL = 1: each tier trains as if it were the
      //                final prediction), times their interpolation share
      //   mixer        e_m = e_f * dz_f/dz_m, the blend of the tiers' slopes
      //                (0 where an SSE input clip +-LIM binds)
      //   C0, C1       e_m * dz_m/dz0 (through the output curve's slope) and
      //                e_m * dz_m/dz1 (0 where the mixer's input clip binds)
      // Each stage blends its end-to-end error with its own by its E2E knobs;
      // the curvature stays its own.
      float e_f = pf - float(1 - bit);
      if( SLOPE==1 ) dzf = 1.0f;
      if( SLOPE==2 ) dzf = fmaxf( dzf, 0.0f );
      float e_m = e_f * dzf;
#if CALIB
      C0.C0_tbl[ox].C_Update( bit, pr0, 1.0f, e_m * pm.d1 * pc.dzdz, csh );
      Q0_SSE::Update( crow, bit, pc, e_m * pm.d1 );
      C0seen[ox] |= 1u << bit;
#else
      if( CJ&1 ) pr0.pK = pm.p;   // CJ: the cell's own error = the mixer output's
#if ZOPT
      // ZOPT: C0's optimizer state by row: 1 curvature R, 2 momentum D; 4 an L2 pull toward the row's
      // mean (C0_ZOL, C0_ZOK /1024, times w(age)); the mean an EMA of the row's updated cells (C0_ZOE /65536)
      float* zot = &ZOT[ ( ((last_c*256u + c2) >> ZRMB)*255u + cxt - 1 ) * 6 ];
      C0_Cell& zq = C0.C0_tbl[ox];
      if( ZOPT & 1 ) { zq.mw_state.R = zot[1]; zq.k_state.R = zot[3]; }
      if( ZOPT & 2 ) { zq.mw_state.D = zot[0]; zq.k_state.D = zot[2]; }
      if( ZOPT & 4 ) { const float w = StepCoupler<2>::Age( zq.age, C0_ZRAG );
        zq.mw_state.Prior( zot[4], float(C0_ZOL) / 1024.0f * w ); zq.k_state.Prior( zot[5], float(C0_ZOK) / 1024.0f * w ); }
#endif
      C0.C0_tbl[ox].C_Update( bit, pr0, 1.0f, e_m * pm.d1, csh );
#if ZOPT
      if( ZOPT & 1 ) { zot[1] = zq.mw_state.R; zot[3] = zq.k_state.R; }
      if( ZOPT & 2 ) { zot[0] = zq.mw_state.D; zot[2] = zq.k_state.D; }
      if( ZOPT & 12 ) { const float e = float(C0_ZOE) / 65536.0f; zot[4] += e * (zq.mw_state.val - zot[4]); zot[5] += e * (zq.k_state.val - zot[5]); }
#endif
#if ZRMC==1
      { const float rho[2] = { float(C0_ZRRM) / 256.0f, float(C0_ZRRK) / 256.0f }; ZCP.Push( zr, zp, rho ); }
#elif ZRMC==2
      {
        const float dx = zc.mw_state.val - zex, dy = zc.k_state.val - zey;
        const float rx = float(C0_ZRRM) / 256.0f, ry = float(C0_ZRRK) / 256.0f;
        zro[0] += rx * dx; zro[1] += ry * dy;
        zc.mw_state.val = zox + dx * (1.0f - zwa * rx); zc.k_state.val = zoy + dy * (1.0f - zwa * ry);
      }
#endif
 #if MIXAGE
      C0seen[ox] |= 1u << bit;
 #endif
#endif
#if CALIB1
      C1.C1_tbl[oy].C_Update( bit, pr1, 1.0f, e_m * pm.d2 * pc1.dzdz );
      Q0_SSE::Update( crow1, bit, pc1, e_m * pm.d2 );
      C1seen[oy] |= 1u << bit;
#else
      if( CJ&2 ) pr1.pK = pm.p;
      C1.C1_tbl[oy].C_Update( bit, pr1, 1.0f, e_m * pm.d2 );
#if YRMC
      { const float rho[2] = { float(C1_ZRRM) / 256.0f, float(C1_ZRRK) / 256.0f }; YCP.Push( yr, yp, rho ); }
#endif
#endif
#if MIXAGE
      M0.M0_tbl[mx].UpdateS( bit, pm, e_m, MS[cxt], mag );
#elif MIXSH
      M0.M0_tbl[mx].UpdateS( bit, pm, e_m, MS[cxt] );
#elif MRF
      mrow.Update( mra, bit, pm, e_m, pf * (1.0f - pf) * dzf * dzf );
#else
      M0.M0_tbl[mx].Update( bit, pm, e_m, pf * (1.0f - pf) * dzf * dzf );
#if XRMC
      { const float rho[3] = { float(M0_ZRRW) / 256.0f, float(M0_ZRRB) / 256.0f, float(M0_ZRRG) / 256.0f }; XCP.Push( xr, xp, rho ); }
#endif
#endif
#if NTIER > 1
      {
        const float F = B0_FULLf, F1 = 1.0f - B0_FULLf;
        S0_SSE::Update( sr, bit, ps, (F + F1*tp.d[0]) * e_f );
 #if GTIER
        G0_SSE::Update( G0r, bit, pg, (F + F1*tp.d[1]) * e_f );
 #endif
 #if NXT
        for( int k=0; k<NXT; k++ ) T0_SSE::Update( t0r[k], bit, t0p[k], (F + F1*tp.d[1+GTIER+k]) * e_f );
 #endif
 #if NYT
        for( int k=0; k<NYT; k++ ) T1_SSE::Update( t1r[k], bit, t1p[k], (F + F1*tp.d[1+GTIER+NXT+k]) * e_f );
 #endif
        tm.Update( bit, tp, e_f );
      }
#else
#if RKMC
      const float mx0 = sr[ps.j].mw_state.val, mx1 = sr[ps.j+1].mw_state.val;
#endif
      S0_SSE::Update( sr, bit, ps, e_f );
#if RKMC
      {  // RKMC: the two knots' mw Newton steps also move the row, by rho^|i-k| (1) or rho (2)
        const float d0 = sr[ps.j].mw_state.val - mx0, d1 = sr[ps.j+1].mw_state.val - mx1, r = float(S0_RMR) / 256.0f;
        if( d0 != 0.0f || d1 != 0.0f ) for( int i=0; i<CP_S0::NB; i++ ) {
          float a;
          if( i == ps.j )        a = RKMC == 3 ? -d1 * r : d1 * r;
          else if( i == ps.j+1 ) a = RKMC == 3 ? -d0 * r : d0 * r;
          else if( RKMC == 3 )   continue;   // 3: the bracketing pair only, opposite sign
          else if( RKMC == 1 )   { const float r0 = powf( r, float(abs(i - ps.j)) ), r1 = powf( r, float(abs(i - ps.j - 1)) ); a = d0 * r0 + d1 * r1; }
          else                   a = (d0 + d1) * r;
          sr[i].mw_state.val = clamp( sr[i].mw_state.val + a, CP_S0::MWXLO, CP_S0::MWXHI );
        }
      }
#endif
 #if SRF
      sg.Update( srf_a, ps, -e_f, pf * (1.0f - pf) );   // SRF: the event row's group filter (sh_s0grp.inc)
 #elif RKF
      S0K[s0row].Update( sr, ps, -e_f, pf * (1.0f - pf), float(1 - bit) );
 #endif
 #if WRMC
      { const float rho[2] = { float(S0_ZRRM) / 256.0f, float(S0_ZRRK) / 256.0f };   // every knot's change (RKF writes the whole row)
        for( int k=0; k<CP_S0::NB; k++ ) { float* const p[2] = { &sr[k].mw_state.val, &sr[k].k_state.val }; WCP.Push( wrf[k], p, rho ); } }
 #endif
#endif

      c<<=1; cxt+=cxt+bit;
    }

    cxt = byte(cxt);

    if( f_DEC==1 ) putc(cxt,g);

    c2 = last_c; last_c = cxt; 
  }

  if( f_DEC==0 ) rc.FinishEncode();
#if defined(MDIAG) && !MRF   // (MRF keeps the cells in its row records, not in M0)
  {   // -DMDIAG: mixer cell statistics (cells with age > 0), weighted by cells and by age
    double nc=0, na=0, wl=0, wh=0, bl=0, bh=0, gl=0, gh=0, aw=0, ab=0, ag=0;
    int hw[21]={0}, hb[21]={0}, hg[21]={0}, ha[12]={0};
    for( uint k=0; k<uint(M0_Cx_Volume); k++ ) {
      Mix2_Cell& m = M0.M0_tbl[k]; if( m.age==0 ) continue;
      double a = m.age; nc++; na += a;
      int lg = 0; while( lg<11 && (1u<<lg) <= m.age ) lg++; ha[lg]++;
      if( m.w.val <= -CP_M0::Wclip*0.999f ) wl += a; if( m.w.val >= CP_M0::Wclip*0.999f ) wh += a;
      if( m.b.val <= -CP_M0::Bclip*0.999f ) bl += a; if( m.b.val >= CP_M0::Bclip*0.999f ) bh += a;
      aw += a*m.w.val; ab += a*m.b.val;
      hw[ int( (m.w.val/CP_M0::Wclip + 1.0f)*10.0f + 0.5f ) ]++;
      hb[ int( (m.b.val/CP_M0::Bclip + 1.0f)*10.0f + 0.5f ) ]++;
 #if MIXG&1
      if( m.gm.val <= -CP_M0::GB*0.999f ) gl += a; if( m.gm.val >= CP_M0::GB*0.999f ) gh += a;
      ag += a*m.gm.val; hg[ int( (m.gm.val/CP_M0::GB + 1.0f)*10.0f + 0.5f ) ]++;
 #endif
    }
    fprintf( stderr, "cells %.0f events %.0f | W at -box %.3f +box %.3f mean %.3f (WX0 %.3f box %.3f) | b at -box %.3f +box %.3f mean %.3f (box %.3f) | g at - %.3f + %.3f mean %.3f (box %.3f)\n",
      nc, na, wl/na, wh/na, aw/na, CP_M0::WX0, CP_M0::Wclip, bl/na, bh/na, ab/na, CP_M0::Bclip, gl/na, gh/na, ag/na, CP_M0::GB );
    fprintf( stderr, "hist W:" ); for( int k=0;k<21;k++ ) fprintf( stderr, " %d", hw[k] ); fprintf( stderr, "\n" );
    fprintf( stderr, "hist b:" ); for( int k=0;k<21;k++ ) fprintf( stderr, " %d", hb[k] ); fprintf( stderr, "\n" );
    fprintf( stderr, "hist g:" ); for( int k=0;k<21;k++ ) fprintf( stderr, " %d", hg[k] ); fprintf( stderr, "\n" );
    fprintf( stderr, "age log2:" ); for( int k=0;k<12;k++ ) fprintf( stderr, " %d", ha[k] ); fprintf( stderr, "\n" );
  }
#endif
  C0.C0_Quit(); C1.C1_Quit(); M0.M0_Quit(); S0.S0_Quit();

  // a full disk shows here at the latest: the last buffer is written by fclose
  const bool werr = ferror(g)!=0;
  if( fclose(g)!=0 || werr ) return fail( 5, "write error", argv[3] );
  fclose(f);
  // the coder reads a few bytes past the end of a complete stream, no more
  if( f_DEC && rc.past>16 ) return fail( 4, "the input is truncated: the output is wrong from there on", argv[2] );

  return 0;
}
