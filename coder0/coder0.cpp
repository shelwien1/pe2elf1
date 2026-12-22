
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
// 068r2 (2026-12): the component rounds; everything on them is in R2-RESULTS.md
// (sections in brackets).  Totals of book1 + wcc386 + book1wcc:
//   068   1084869  as delivered
//   2b    1077652  components only: MIXG mixer log gain, SSEJ + SSE_SINGLE own
//                  error of the SSE cells, S0 NB 7, knobs refit         [0b]
//   2c    1070852  EKF: the mixer cells learn by a Kalman filter        [0c]
//   2d    1070609  CEKF: C1's mw and ln K by a Kalman filter            [0d]
//   2e    1070188  RKF: S0's ln K by a Kalman filter per row            [0e]
//   2f    1068899  full refit                                           [0f]
//   2g    1067391  MRF: M0's filter over rows of 4 cells (until 2l)     [0g]
//   2h    1067026  CRF: C1's filter over rows of 4 cells (until 2l)     [0h]
//   2j    1066834  SRF: S0's filter over groups of 4 rows               [0j]
//   2k    1066526  ZRMC: C0's steps coupled across a row                [0k]
//   2m    1064549  YRMC, XRMC: the same for C1 and M0, MRF and CRF off  [0m]
//   2n    1064435  M0's coupler refit with a holdout                    [0n]
//   2o    1064415  S0's knobs refit with the holdout                    [0]
// The tiers measured first in 068r2 (sh_tiers.inc, CSH, MIXSH) are a different
// model and off.  The variants that lost are gone since the review (REVIEW.md);
// R2-RESULTS.md has their numbers, commit 273ee45 their code.
// -------------------------------------------------------------

// C library headers
#include <stdlib.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <type_traits>
#include <sys/stat.h>

// Intel SSE/AVX intrinsics to fix the denormal microcode penalty
#if defined(__SSE3__) || defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

// --- Switches (-DNAME=value) ---
// Components.  Value 0 gives the state before the round that added it.
#ifndef SSEJ
#define SSEJ 1            // SSE cells: own error = the interpolated output's (2b)
#endif
#ifndef SSE_SINGLE
#define SSE_SINGLE 1      // SSE cells: one interpolation factor on the end-to-end error (2b)
#endif
#ifndef MIXG
#define MIXG 1            // mixer: per-cell log gain of the blended logit (2b)
#endif
#ifndef EKF
#define EKF 1             // mixer: Kalman filter on (W, b, gamma); 0: ParamUpdaters (2c)
#endif
#ifndef CEKF
#define CEKF 1            // C1: Kalman filter on (mw logit, ln K); 0: ParamUpdaters (2d)
#endif
#ifndef RKF
#define RKF (NTIER == 1)  // S0 (without SSE tiers): Kalman filter on a row's ln K; 0: ParamUpdaters (2e)
#endif
#ifndef SRF
#define SRF RKF           // ... on those of the 4 rows of a node's grandchildren (2j)
#endif
// Step couplers (sh_coupler.inc): rows of 1<<xRMB cells
#ifndef ZRMC
#define ZRMC (!CALIB)     // C0: rows over c2 (then c1) (2k)
#endif
#ifndef ZRMB
#define ZRMB 6
#endif
#ifndef YRMC
#define YRMC (!CRF)       // C1: rows over c1 (2m)
#endif
#ifndef YRMB
#define YRMB 4
#endif
#ifndef XRMC
#define XRMC (!(MRF || MIXSH))   // M0: rows over c2 (then c1>>6) (2m)
#endif
#ifndef XRMB
#define XRMB 6
#endif
// ... and what they replaced
#ifndef CRF
#define CRF 0             // C1: Kalman filter per row of 4 cells, needs YRMC 0 (2h-2l)
#endif
#ifndef MRF
#define MRF 0             // M0: Kalman filter per row of 4 cells, needs XRMC 0 (2g-2l)
#endif
// Tiers (068r2, a different model; off).  sh_tiers.inc:
#ifndef GTIER
#define GTIER 0           // a global SSE row beside S0[node] (0, 1)
#endif
#ifndef NXT
#define NXT 0             // number of extra SSE tiers, contexts in XTSPEC: {c2 top bits, c1 top bits, node: 0 none, 1 node, 2 bit depth}
#endif
#ifndef XTSPEC
#define XTSPEC {{0,0,2}}
#endif
#ifndef NYT
#define NYT 0             // number of byte-context SSE tiers, contexts in YTSPEC
#endif
#ifndef YTSPEC
#define YTSPEC {{0,0,0}}
#endif
#ifndef TMC
#define TMC 0             // the tier blend's context: 0 none, 1 the node
#endif
#ifndef CALIB
#define CALIB 0           // C0's output curve
#endif
// ... and in the components:
#ifndef CSH
#define CSH 0             // C0: an additive shared tier of mw and K per (c1, node)
#endif
#ifndef MIXSH
#define MIXSH 0           // mixer: an additive shared tier of W and b per node
#endif
#ifndef MIXAGE
#define MIXAGE 0          // ... and a second one per (c2>>6, c1>>6, node)
#endif
#define NTIER (1+GTIER+NXT+NYT)

#if MIXAGE && !MIXSH
#error "MIXAGE needs MIXSH: the second mixer tier is added to the first"
#endif
static_assert( !(ZRMC && CALIB), "ZRMC: not with CALIB" );
static_assert( !(YRMC && CRF) && !(XRMC && MRF), "YRMC, XRMC: the couplers replace C1's and M0's row filters" );
static_assert( !(MIXSH && (XRMC || MRF)), "MIXSH: the mixer cells on their ParamUpdaters, not with XRMC or MRF" );
static_assert( !CRF || CEKF, "CRF: needs CEKF" );
static_assert( !MRF || EKF, "MRF: needs EKF" );
static_assert( !SRF || RKF, "SRF: needs RKF" );
static_assert( !(RKF && NTIER > 1), "RKF: S0 alone; with SSE tiers its ln K stays on its ParamUpdater" );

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

// do two paths name one file?  (Not std::filesystem::equivalent: linked
// statically it makes the executable 2.8 times as large.)
static bool same_file( const char* a, const char* b ) {
#ifdef _WIN32
  char x[4096], y[4096];   // no inode numbers: the full paths, so links are not seen through
  return _fullpath( x, a, sizeof(x) ) && _fullpath( y, b, sizeof(y) ) && _stricmp( x, y )==0;
#else
  struct stat x, y;
  return stat( a, &x )==0 && stat( b, &y )==0 && x.st_dev==y.st_dev && x.st_ino==y.st_ino;
#endif
}

static int fail( int code, const char* what, const char* name ) {
  fprintf( stderr, "coder0: %s: %s\n", name, what );
  return code;
}

#include "sh_v2f.inc"
static const float iSCALE = 1.0f/SCALE;

#include "sh_mapping.inc"
// C0/C1/S0/M0 knobs, context masks and context builders (their Table()
// storage comes with the _h.inc headers below, once the cell types are
// complete)
#include "MOD/sh_model-C0_p.inc"
#include "MOD/sh_model-C1_p.inc"
#include "MOD/sh_model-S0_p.inc"
#include "MOD/sh_model-M0_p.inc"
// ... and those of the tiers that are on (sh_tiers.inc)
#if GTIER
#include "MOD/sh_model-G0_p.inc"
#endif
#if NXT
#include "MOD/sh_model-T0_p.inc"
#endif
#if NYT
#include "MOD/sh_model-T1_p.inc"
#include "MOD/sh_model-B1_p.inc"
#elif NTIER > 1
#include "MOD/sh_model-B0_p.inc"
#endif
#if CALIB
#include "MOD/sh_model-Q0_p.inc"
#endif

// Table() element counts of the tuning build (IDX-FORMAT.md sec.9)
static inline unsigned long long tbl_n( unsigned long long n ) { return n; }

static inline float clip(float x, float d) {
  return fminf(fmaxf(x, -d), d);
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
#define CP_KF       CEKF
#include "config.hpp"

// Parameter bundle of the SSE cells: S0_* constants from IDX/sh_model-S0.idx.
#define CP_NAME     CP_S0
#define CP_PFX      S0_
#define CP_SSE      1
#define CP_KEXT     RKF
#include "config.hpp"

// Parameter bundle of the 2-input mixer: M0_* constants from IDX/sh_model-M0.idx.
#define CP_NAME     CP_M0
#define CP_PFX      M0_
#include "config_mix2.hpp"

#include "sh_pupdater.inc"

#if defined(CDIAG) || defined(MDIAG)
#include "sh_diag.inc"
#endif
#include "sh_counter.inc"
#include "sh_SSE.inc"
#include "sh_mix2.inc"
#include "sh_coupler.inc"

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
typedef Mix2<CP_M0>    Mix2_Cell;
#include "MOD/sh_model-C0_h.inc"   // C0_T: the C0 cells, one per context (IDX Index Cx of sh_model-C0.idx)
#include "MOD/sh_model-C1_h.inc"   // C1_T: the C1 cells, one per context (IDX Index Cx of sh_model-C1.idx)
#include "MOD/sh_model-S0_h.inc"
#include "MOD/sh_model-M0_h.inc"

#if RKF || CRF || MRF
#include "sh_rowfilter.inc"
#endif
#if RKF
#include "sh_s0grp.inc"
#endif
#if CRF
#include "sh_c1row.inc"
#endif
#if MRF
#include "sh_mixrow.inc"
#endif
#include "sh_tiers.inc"

ALIGN(64) Rangecoder rc;
C0_T C0;           // the C0 cells: C0.C0_tbl[C0_MakeCx(..)]
C1_T C1;           // the C1 cells: C1.C1_tbl[C1_MakeCx(..)]
S0_T S0;           // the SSE cells, NB per context: row at S0.S0_tbl[S0_MakeCx(..)*CP_S0::NB]
M0_T M0;           // the mixer cells: M0.M0_tbl[context]

static StepCoupler<C0Steps, ZRMC> ZCP;   // steps coupled across rows of cells (sh_coupler.inc)
static StepCoupler<C1Steps, YRMC> YCP;
static StepCoupler<M0Steps, XRMC> XCP;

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
  if( SRF && S0_Cx_Volume != 255 ) {   // the tuning build's masks may say otherwise
    fprintf( stderr, "coder0: SRF: the S0 rows must be the 255 nodes\n" ); return 1;
  }
  f_DEC = (mode=='d');
  f = fopen(argv[2],"rb"); if( f==0 ) return fail( 2, "cannot open the input", argv[2] );
  if( f_DEC==0 ) {   // the header is the length in 32 bits
    qword len;
    if( !flen( f, len ) || len>0xFFFFFFFFu ) return fail( 2, "the input must be a seekable file under 4 GB", argv[2] );
    f_len = uint(len);
  } else {
    if( fread( &f_len, 1,sizeof(f_len), f ) != sizeof(f_len) ) return fail( 4, "no header: not a coder0 file", argv[2] );
  }
  if( same_file( argv[2], argv[3] ) ) return fail( 3, "the output is the input file", argv[3] );
  g = fopen(argv[3],"wb"); if( g==0 ) return fail( 3, "cannot open the output", argv[3] );

  if( f_DEC==0 ) {
    fwrite( &f_len, 1,sizeof(f_len), g );
    rc.StartEncode(g);
  } else rc.StartDecode(f);

  C0.C0_Init(); for( i=0; i<uint(C0_Cx_Volume); i++ ) C0.C0_tbl[i].Init();
  C1.C1_Init(); for( i=0; i<uint(C1_Cx_Volume); i++ ) C1.C1_tbl[i].Init();
  M0.M0_Init(); for( i=0; i<uint(M0_Cx_Volume); i++ ) M0.M0_tbl[i].Init();
  S0.S0_Init(); for( i=0; i<uint(S0_Cx_Volume); i++ ) S0_SSE::Init( &S0.S0_tbl[ qword(i)*CP_S0::NB ] );
  ZCP.Init( C0_Cx_Volume ); YCP.Init( C1_Cx_Volume ); XCP.Init( M0_Cx_Volume );
#if RKF
  static S0GroupKF* SGK = new S0GroupKF[S0GroupKF::Groups()]; for( i=0; i<S0GroupKF::Groups(); i++ ) SGK[i].Init();
#endif
#if CRF
  static C1RowKF* CRK = new C1RowKF[C1RowKF::ROWS]; for( i=0; i<uint(C1RowKF::ROWS); i++ ) CRK[i].Init();
#endif
#if MRF
  static MixRowKF* MRK = new MixRowKF[M0_Cx_Volume/4]; for( i=0; i<uint(M0_Cx_Volume/4); i++ ) MRK[i].Init();
#endif
  C0_Cell::Shared* csh = 0;
#if CSH
  static C0_Cell::Shared* c0sh = new C0_Cell::Shared[65536]; for( i=0; i<65536; i++ ) c0sh[i].Init();
#endif
#if MIXSH
  static Mix2_Cell MS[256], MA[16*256];   // the mixer's node tier, its (c2>>6, c1>>6, node) tier
  for( Mix2_Cell& t : MS ) t.Init( 0.0f );
  for( Mix2_Cell& t : MA ) t.Init( 0.0f );
#endif
#if CALIB
  calib.Init( C0_Cx_Volume );
#endif
#if NTIER > 1
  tiers.Init();
#endif

  uint last_c = 0, c2 = 0;

  for( f_pos=0; f_pos<f_len; f_pos++ ) {
    if( f_DEC==0 ) {
      const int ch = getc(f); if( ch==EOF ) return fail( 2, "read error", argv[2] );
      c = ch;
    }

    for( cxt=1; cxt<256; ) {
      if( f_DEC==0 ) bit=(c>>7)&1;

      // p = SSE( mix2( C0, C1 ) ): each counter table's cell for this
      // context predicts, the mixer cell of this context blends the two
      // logits in the stretch domain, z_m = G*(w*z0 + (1-w)*z1) + b, w = sq(W),
      // and the SSE row of this node maps z_m to the final logit by
      // interpolating between its bucket cells.  Logits all the way; the one
      // squash is the final probability's.
      // A coupler's Pull, or a row filter's Sync, brings a cell's parameters
      // up to date with its row before the cell predicts.
      const uint ox = C0_MakeCx(c2, last_c, cxt), oy = C1_MakeCx(c2, last_c, cxt),
                 mx = M0_MakeCx(c2, last_c, cxt), sx = S0_MakeCx(last_c, cxt);
      C0_Cell&   x0 = C0.C0_tbl[ox];
      C1_Cell&   x1 = C1.C1_tbl[oy];
      Mix2_Cell& xm = M0.M0_tbl[mx];
      SSE_Cell*  sr = &S0.S0_tbl[ qword(sx) * CP_S0::NB ];   // SSE row: its NB cells
#if MRF
      int ma; MixRowKF& mrow = MRK[ MixRowKF::RowOf( mx, ma ) ];   // the record holds the mixer cell
      if( cxt < 128 ) for( uint nb=0; nb<2; nb++ ) {   // the next bit's two candidate rows
        int t; MRK[ MixRowKF::RowOf( M0_MakeCx(c2, last_c, cxt*2 + nb), t ) ].Prefetch();
      }
#endif
#if RKF
      int sa; S0GroupKF& sg = SGK[ S0GroupKF::GroupOf( sx, cxt, sa ) ];
      sg.Sync( sa, sr );
#endif
#if CRF
      int ca; C1RowKF& crow = CRK[ C1RowKF::RowOf( last_c, cxt, ca ) ];
      crow.Sync( ca, x1 );
#endif
#if CSH
      csh = &c0sh[ last_c*256 + cxt ];
#endif

      const auto zr = ZCP.Pull( c2, last_c, cxt, ox, x0 );
      const C0_Cell::Pred pr0 = x0.PredictF( csh );
      const auto yr = YCP.Pull( c2, last_c, cxt, oy, x1 );
      const C1_Cell::Pred pr1 = x1.PredictF();
#if CALIB
      const float z0 = calib.Predict( ox, pr0.z );
#else
      const float z0 = pr0.z;
#endif
#if MIXSH
      Mix2_Cell* const m2 = MIXAGE ? &MA[ ((c2>>6)*4 + (last_c>>6))*256 + cxt ] : 0;
      const Mix2_Cell::Pred pm = xm.MixS( z0, pr1.z, MS[cxt], m2 );
#elif MRF
      const Mix2_Cell::Pred pm = mrow.Cell( ma ).Mix( z0, pr1.z );
#else
      const auto xr = XCP.Pull( c2, last_c, cxt, mx, xm );
      const Mix2_Cell::Pred pm = xm.Mix( z0, pr1.z );
#endif
      const SSE_Pred<CP_S0> ps = S0_SSE::Predict( sr, pm.z );
      float zf = ps.z, dzf = ps.dzdz;          // final logit, d zf / d z_mix
#if NTIER > 1
      tiers.Predict( ps, c2, last_c, cxt, pm.z, zf, dzf );
#endif
      float pf = sq( zf );                     // final P(bit==0)
      p = uint( clamp( pf*float(SCALE), 1.0f, float(SCALE-1) ) );
#ifdef TRACE_P
      // -DTRACE_P: per-bit trace of (p_C0, p_C1, p_mix, p_final, p) as
      // floats to $TRACE_P, to find the first divergent bit between two builds
      { static FILE* trf = fopen( getenv("TRACE_P") ? getenv("TRACE_P") : "trace.bin", "wb" );
        float v[5] = { pr0.pK, pr1.pK, pm.p, pf, float(p) }; if( trf ) fwrite( v, 4, 5, trf ); }
#endif

      bit = rc.rc_BProcess( p, bit );

      // A2 end to end.  The loss is the coded bit's -ln p_final, so its
      // gradient w.r.t. the final logit -- the SSE's output -- is
      // e_f = p_final - [bit==0].  Backwards through the stages:
      //   SSE cells    e_f times their interpolation share (SSE::Update)
      //   mixer        e_m = e_f * dz_sse/dz_m, the slope of the
      //                interpolation (0 where the SSE's input clip +-LIM
      //                binds: there the final prediction does not depend on
      //                anything upstream)
      //   C0, C1       e_m * dz_m/dz0 and e_m * dz_m/dz1 (0 where the mixer's
      //                input clip binds)
      // Each stage blends its end-to-end error with its own by its E2E knobs;
      // the updaters' curvature stays its own, the mixer's Kalman filter blends
      // its Fisher information with the final stage's, h_f.
      const float e_f = pf - float(1 - bit);
      const float e_m = e_f * dzf;
      const float h_f = pf * (1.0f - pf);
#if CALIB
      x0.C_Update( bit, pr0, 1.0f, e_m * pm.d1 * calib.pr.dzdz, csh );
      calib.Update( ox, bit, e_m * pm.d1 );
#else
      x0.C_Update( bit, pr0, 1.0f, e_m * pm.d1, csh );
#endif
      ZCP.Push( zr );
#if CRF
      C1_Cell::Event ev;
      x1.C_Update( bit, pr1, 1.0f, e_m * pm.d2, 0, &ev );
      crow.Update( ca, ev, pr1.pK );
#else
      x1.C_Update( bit, pr1, 1.0f, e_m * pm.d2 );
#endif
      YCP.Push( yr );
#if MIXSH
      xm.UpdateS( bit, pm, e_m, MS[cxt], m2 );
#elif MRF
      mrow.Update( ma, bit, pm, e_m, h_f * dzf * dzf );
#else
      xm.Update( bit, pm, e_m, h_f * dzf * dzf );
      XCP.Push( xr );
#endif
#if NTIER > 1
      S0_SSE::Update( sr, bit, ps, tiers.Update( bit, e_f ) * e_f );
#else
      S0_SSE::Update( sr, bit, ps, e_f );
#endif
#if RKF
      sg.Update( sa, ps, -e_f, h_f );
#endif

      c<<=1; cxt+=cxt+bit;
    }

    cxt = byte(cxt);

    if( f_DEC==1 ) putc(cxt,g);

    c2 = last_c; last_c = cxt;
  }

  if( f_DEC==0 ) rc.FinishEncode();
#if defined(MDIAG) && !MRF   // (MRF keeps the cells in its row records, not in M0)
  mdiag( M0.M0_tbl, M0_Cx_Volume, { CP_M0::Wclip, CP_M0::Bclip, CP_M0::GB } );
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
