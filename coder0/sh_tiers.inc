// -------------------------------------------------------------
// sh_tiers.inc -- the additional tiers of 068r2 (R2-RESULTS.md sec.1; a different
// model, off by default): more SSE rows beside S0[node], and an output curve
// for C0.  Each switch brings its own IDX/sh_model-*.idx (cloned from S0, M0).
//   GTIER   one global row (G0)
//   NXT     rows by the contexts of XTSPEC (T0)
//   NYT     rows by the byte contexts of YTSPEC (T1)
//   CALIB   C0's logit through a curve of its own before the mixer (Q0)
// S0's and the tiers' logits are blended by a MixN cell (B0; B1 with NYT), one
// per TMC context (0: one cell, 1: the node).
// -------------------------------------------------------------

#if NTIER > 1
#include "sh_mixN.inc"

// N rows of SSE<CP> cells, tier k's context by spec[k] = {c2 top bits, c1 top
// bits, node: 0 none, 1 the node, 2 its bit depth}
template<class CP, int N> struct TierSet {
  typedef Counter<CP> Cell;
  const int (*spec)[3];
  Cell* tbl[N];
  Cell* row[N];         // the rows of the bit being coded, and what they predicted
  SSE_Pred<CP> pr[N];

  static qword Rows( const int* t ) { return qword(1) << (t[0] + t[1] + (t[2]==1 ? 8 : t[2]==2 ? 3 : 0)); }
  static qword RowOf( const int* t, uint c2, uint c1, uint cxt ) {
    qword r = ((qword(c2) >> (8-t[0])) << t[1]) | (qword(c1) >> (8-t[1]));
    if( t[2]==1 ) r = (r<<8) | cxt;
    if( t[2]==2 ) r = (r<<3) | (31-__builtin_clz(cxt));
    return r;
  }
  void Init( const int (*s)[3] ) {
    spec = s;
    for( int k=0; k<N; k++ ) {
      const qword rows = Rows( spec[k] );
      tbl[k] = new Cell[rows*CP::NB];
      for( qword r=0; r<rows; r++ ) SSE<CP>::Init( &tbl[k][r*CP::NB] );
    }
  }
  // the tiers' logits and slopes at the mixer's logit zm
  void Predict( uint c2, uint c1, uint cxt, float zm, float* z, float* dz ) {
    for( int k=0; k<N; k++ ) {
      row[k] = &tbl[k][ RowOf( spec[k], c2, c1, cxt ) * CP::NB ];
      pr[k]  = SSE<CP>::Predict( row[k], zm );
      z[k] = pr[k].z; dz[k] = pr[k].dzdz;
    }
  }
  // share[k] of the final error e_f each
  void Update( int bit, const float* share, float e_f ) { for( int k=0; k<N; k++ ) SSE<CP>::Update( row[k], bit, pr[k], share[k] * e_f ); }
};
template<class CP> struct TierSet<CP, 0> {
  void Init( const int (*)[3] ) {}
  void Predict( uint, uint, uint, float, float*, float* ) {}
  void Update( int, const float*, float ) {}
};

struct CP_G0; struct CP_T0; struct CP_T1;   // the bundles of the tiers that are off stay incomplete
#if GTIER
 #define CP_NAME CP_G0
 #define CP_PFX  G0_
 #define CP_SSE  1
 #include "config.hpp"
#endif
#if NXT
 #define CP_NAME CP_T0
 #define CP_PFX  T0_
 #define CP_SSE  1
 #include "config.hpp"
#endif
#if NYT
 #define CP_NAME CP_T1
 #define CP_PFX  T1_
 #define CP_SSE  1
 #include "config.hpp"
#endif
#define CP_NAME CP_TB
#define CP_BLEND 1
#if NYT
 #define CP_PFX B1_
#else
 #define CP_PFX B0_
#endif
#include "config_mix2.hpp"

struct SseTiers {
  static constexpr int xspec[][3] = XTSPEC, yspec[][3] = YTSPEC, gspec[1][3] = {{0,0,0}};
  static_assert( !NXT || sizeof(xspec)/sizeof(xspec[0]) == NXT, "XTSPEC: one entry per T0 tier" );
  static_assert( !NYT || sizeof(yspec)/sizeof(yspec[0]) == NYT, "YTSPEC: one entry per T1 tier" );
  typedef MixN<CP_TB, NTIER> Blend;
  TierSet<CP_G0, GTIER> g;
  TierSet<CP_T0, NXT>   x;
  TierSet<CP_T1, NYT>   y;
  Blend blend[TMC ? 256 : 1];
  Blend* tb; typename Blend::Pred tp;

  void Init() { g.Init( gspec ); x.Init( xspec ); y.Init( yspec ); for( Blend& t : blend ) t.Init0(); }
  // ps = S0's prediction; the final logit zf and its slope dzf in the mixer's logit zm
  void Predict( const SSE_Pred<CP_S0>& ps, uint c2, uint c1, uint cxt, float zm, float& zf, float& dzf ) {
    float z[NTIER], dz[NTIER];
    z[0] = ps.z; dz[0] = ps.dzdz;
    g.Predict( c2, c1, cxt, zm, z+1, dz+1 );
    x.Predict( c2, c1, cxt, zm, z+1+GTIER, dz+1+GTIER );
    y.Predict( c2, c1, cxt, zm, z+1+GTIER+NXT, dz+1+GTIER+NXT );
    tb = &blend[ TMC ? cxt : 0 ];
    tp = tb->Mix( z );
    zf = tp.z; dzf = 0.0f;
    for( int k=0; k<NTIER; k++ ) dzf += tp.d[k]*dz[k];
  }
  // each tier trains on (FULL + (1-FULL)*w_k) of the final error, w_k its blend
  // weight (FULL = 1: as if it were the final prediction); returns S0's share
  float Update( int bit, float e_f ) {
    float share[NTIER];
    for( int k=0; k<NTIER; k++ ) share[k] = CP_TB::FULL + (1.0f - CP_TB::FULL)*tp.d[k];
    g.Update( bit, share+1, e_f ); x.Update( bit, share+1+GTIER, e_f ); y.Update( bit, share+1+GTIER+NXT, e_f );
    tb->Update( bit, tp, e_f );
    return share[0];
  }
};
static SseTiers tiers;
#endif

#if CALIB
#define CP_NAME CP_Q0
#define CP_PFX  Q0_
#define CP_SSE  1
#include "config.hpp"

// C0's output curve: two rows, by whether the C0 cell has coded only one symbol so far
struct C0Curve {
  Counter<CP_Q0> cell[2*SSE_NB_MAX];
  byte* seen;                  // per C0 cell, the symbols it has coded: bit0 a 0, bit1 a 1
  Counter<CP_Q0>* row; SSE_Pred<CP_Q0> pr;
  void Init( size_t cells ) { seen = new byte[cells](); for( int i=0; i<2; i++ ) SSE<CP_Q0>::Init( &cell[i*CP_Q0::NB] ); }
  float Predict( uint ox, float z ) { row = &cell[ (seen[ox] != 3)*CP_Q0::NB ]; pr = SSE<CP_Q0>::Predict( row, z ); return pr.z; }
  void Update( uint ox, int bit, float ef ) { SSE<CP_Q0>::Update( row, bit, pr, ef ); seen[ox] |= 1u << bit; }
};
static C0Curve calib;
#endif
