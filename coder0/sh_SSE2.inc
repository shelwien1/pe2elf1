
// -------------------------------------------------------------
// sh_SSE2.inc -- 2D SSE / APM stage made of Counter<CP> cells: the two-input
// counterpart of sh_SSE.inc, and a drop-in for Mix2 (same inputs, same
// outputs: a logit and its derivatives w.r.t. the two input logits).
// Design notes and measurements: SSE2D-DESIGN.md.
//
//   row     : NBa*NBb consecutive cells of the S2 Table(), one row per row
//             context (IDX Index Cx of sh_model-S2.idx); cell (i,j) at
//             row[j*NBa + i] -- i along input a, j along input b
//   axes    : uniform in stretch over [-LIMa, +LIMa] x [-LIMb, +LIMb]
//   cell    : Counter<CP> -- n0/n1 + ParamUpdater(u, v, mw, K), bundle CP_S2;
//             seeded on the plane z = VA*s_a + VB*s_b with mass T0 (SEEDS)
//
//   Predict(za, zb):
//     s_a = clip(za, +-LIMa);  x = (s_a+LIMa)*QSa;  i = floor(x) (<= NBa-2);  a = x-i
//     s_b = clip(zb, +-LIMb);  y = (s_b+LIMb)*QSb;  j = floor(y) (<= NBb-2);  b = y-j
//     z_lo = z00 + a*(z01-z00)          (row j,   corners (i,j), (i+1,j))
//     z_hi = z10 + a*(z11-z10)          (row j+1, corners (i,j+1), (i+1,j+1))
//     z    = z_lo + b*(z_hi-z_lo)       (the caller squashes, or passes z on)
//   derivatives (the A2 chain):
//     dz/dza = QSa*((1-b)*(z01-z00) + b*(z11-z10))   0 where the a clip binds
//     dz/dzb = QSb*(z_hi - z_lo)                     0 where the b clip binds
//     dz/dz_k = the bilinear weight of corner k      0 where its logit clip binds
//   Update(bit):
//     UPD 1: all four corners a full event
//     UPD 2: corner k gets the event at g_k = ga_k*gb_k, ga in {1-a, a},
//            gb in {1-b, b}, each factor floored at UPMIN (separable)
//     UPD 3: g_k = max(w_k, UPMIN), w_k the bilinear weight (product floor)
//     corners with g_k < GSKIP are not updated at all
//
// Corner order everywhere: 0 = (i,j), 1 = (i+1,j), 2 = (i,j+1), 3 = (i+1,j+1).
//
// Requirements (config.hpp, #define CP_SSE2D 1 for the bundle):
//   int   NBa, NBb, UPD            grid size per axis [2, SSE_NB_MAX]; update mode 1..3
//   float LIMa, LIMb, ZMAX         input clips; |logit| bound of the cells (ln 65535)
//   float QSa, QSb                 (NB-1)/(2 LIM) per axis
//   float UPMIN, GSKIP             weight floor; skip threshold
//   float VA, VB                   seed plane (SSE2P::Init reads them directly)
//   SSE2_Seeds SEEDS               InitN counts of cell (i,j) at [j*NBa+i], from
//                                  sse2_seeds() in coder0.cpp (plane VA/VB, mass T0,
//                                  inverted at the cell's effective initial mw MWeff)
//   float CPR, CPT; int CPM        SSE2P only: rate floor, initial rate state, update mode
//
// In mix2's slot (coder0.cpp):
//   SSE2D_Pred<CP_S2> pm = S2_SSE::Predict( qr, pr0.z, pr1.z );
//   SSE_Pred<CP_S0>   ps = S0_SSE::Predict( sr, pm.z );  ...
//   float e_m = e_f * ps.dzdz;
//   C0 cell: C_Update( bit, pr0, 1.0f, e_m * pm.dza );
//   C1 cell: C_Update( bit, pr1, 1.0f, e_m * pm.dzb );
//   S2_SSE::Update( qr, bit, pm, e_m );
// -------------------------------------------------------------

template<class CP> struct SSE2D_Pred {
  typename Counter<CP>::Pred pr[4];      // the four corners' predictions and intermediates
  int   o;                               // row offset of corner 0: j*NBa + i
  float wa, wb;                          // interpolation weights along a and b
  float z;                               // the output logit
  float dza, dzb;                        // dz/dza, dz/dzb (0 where that input's clip binds)
  float sh[4];                           // dz/dz_k (0 where corner k's logit clip binds)
};

template<class CP> struct SSE2D {
  typedef Counter<CP> Cell;

  static int RowSize() { return CP::NBa * CP::NBb; }

  // every cell on the seed plane
  static void Init( Cell* c ) { for( int k=0; k<CP::NBa*CP::NBb; k++ ) c[k].InitN( CP::SEEDS.a[k], CP::SEEDS.b[k] ); }

  // c = the row's cells; za, zb = the input logits of P(bit==0)
  static SSE2D_Pred<CP> Predict( const Cell* c, float za, float zb ) {
    SSE2D_Pred<CP> r;
    float sa0 = clamp( za, -CP::ZMAX, CP::ZMAX ), sb0 = clamp( zb, -CP::ZMAX, CP::ZMAX );
    float sa  = clamp( sa0, -CP::LIMa, CP::LIMa ), sb = clamp( sb0, -CP::LIMb, CP::LIMb );
    float x = (sa + CP::LIMa) * CP::QSa;
    float y = (sb + CP::LIMb) * CP::QSb;
    int i = int(x); if( i > CP::NBa-2 ) i = CP::NBa-2;
    int j = int(y); if( j > CP::NBb-2 ) j = CP::NBb-2;
    float a = x - float(i), b = y - float(j);
    r.o = j*CP::NBa + i; r.wa = a; r.wb = b;
    const Cell* q = c + r.o;
    r.pr[0] = q[0].PredictF();
    r.pr[1] = q[1].PredictF();
    r.pr[2] = q[CP::NBa].PredictF();
    r.pr[3] = q[CP::NBa+1].PredictF();
    float zk[4];
    for( int k=0; k<4; k++ ) zk[k] = clamp( r.pr[k].z, -CP::ZMAX, CP::ZMAX );
    float d_lo = zk[1] - zk[0], d_hi = zk[3] - zk[2];
    float z_lo = zk[0] + a*d_lo;
    float z_hi = zk[2] + a*d_hi;
    r.z   = z_lo + b*(z_hi - z_lo);
    r.dza = ( sa0 > -CP::LIMa && sa0 < CP::LIMa ) ? CP::QSa * ((1.0f-b)*d_lo + b*d_hi) : 0.0f;
    r.dzb = ( sb0 > -CP::LIMb && sb0 < CP::LIMb ) ? CP::QSb * (z_hi - z_lo) : 0.0f;
    const float w[4] = { (1.0f-a)*(1.0f-b), a*(1.0f-b), (1.0f-a)*b, a*b };
    for( int k=0; k<4; k++ ) r.sh[k] = ( r.pr[k].z > -CP::ZMAX && r.pr[k].z < CP::ZMAX ) ? w[k] : 0.0f;
    return r;
  }

  // ef = A2 end-to-end error at this stage's output, dL/dz; corner k gets it
  // times dz/dz_k.
  static void Update( Cell* c, int bit, const SSE2D_Pred<CP>& pr, float ef ) {
    Cell* q = c + pr.o;
    Cell* ck[4] = { q, q+1, q+CP::NBa, q+CP::NBa+1 };
    float g[4];
    if( CP::UPD==1 ) { g[0] = g[1] = g[2] = g[3] = 1.0f; }
    else if( CP::UPD==2 ) {
      float ga0 = fmaxf( 1.0f-pr.wa, CP::UPMIN ), ga1 = fmaxf( pr.wa, CP::UPMIN );
      float gb0 = fmaxf( 1.0f-pr.wb, CP::UPMIN ), gb1 = fmaxf( pr.wb, CP::UPMIN );
      g[0] = ga0*gb0; g[1] = ga1*gb0; g[2] = ga0*gb1; g[3] = ga1*gb1;
    } else {
      const float a = pr.wa, b = pr.wb;
      const float w[4] = { (1.0f-a)*(1.0f-b), a*(1.0f-b), (1.0f-a)*b, a*b };
      for( int k=0; k<4; k++ ) g[k] = fmaxf( w[k], CP::UPMIN );
    }
    // C_Update has effects that do not scale with g (EMA decays and a
    // Newton step in every ParamUpdater, the trace leak, age++): a corner
    // the query barely touches is skipped rather than updated at g ~ 0
    for( int k=0; k<4; k++ ) if( g[k] >= CP::GSKIP ) ck[k]->C_Update( bit, pr.pr[k], g[k], ef*pr.sh[k] );
  }
};

// -------------------------------------------------------------
// SSE2P<CP>: the reference point -- sh_SSE2.inc's SSE2i ported to float on
// the same stretch-domain grid (USE_SSE2D=2).  A cell is a probability
// control point P (no clamp: the uniform shift needs headroom outside [0,1],
// SSE2i's +8192 word offset) and a rate state t.  Interpolation is bilinear
// in P; the output logit is st(clamp(P, pmin, 1-pmin)).
//   CPM 1: SSE2i's update -- the interpolated value is snapped into [0,1],
//          moved toward the bit by r = 1/t of the base corner (t -> t*(1-CPR)+1),
//          and all four corners shift by the same amount (the patch keeps
//          its shape: the differences between the corners are preserved)
//   CPM 2: bilinear-weighted (LMS) -- corner k moves by r_k*w_k*(y - P),
//          its own t_k accumulating w_k
// The error is the stage's own (y - P): sh_SSE2.inc has no downstream stage.
// -------------------------------------------------------------
struct SSE2P_Cell { float P; float t; };

template<class CP> struct SSE2P_Pred {
  int   o;          // row offset of corner 0
  float wa, wb;     // interpolation weights
  float P;          // the raw interpolated control value
  float z;          // output logit st(clamp(P))
  float dza, dzb;   // dz/dza, dz/dzb
};

template<class CP> struct SSE2P {
  typedef SSE2P_Cell Cell;
  static int RowSize() { return CP::NBa * CP::NBb; }
  static float pclip( float P ) { return clamp( P, 1.0f/65536, 1.0f-1.0f/65536 ); }

  static void Init( Cell* c ) {
    for( int j=0; j<CP::NBb; j++ ) for( int i=0; i<CP::NBa; i++ ) {
      float sa = -CP::LIMa + float(i)*(2.0f*CP::LIMa/float(CP::NBa-1));
      float sb = -CP::LIMb + float(j)*(2.0f*CP::LIMb/float(CP::NBb-1));
      c[j*CP::NBa+i].P = 1.0f/(1.0f+expf( -(CP::VA*sa + CP::VB*sb) ));
      c[j*CP::NBa+i].t = CP::CPT;
    }
  }

  static SSE2P_Pred<CP> Predict( const Cell* c, float za, float zb ) {
    SSE2P_Pred<CP> r;
    float sa0 = clamp( za, -CP::ZMAX, CP::ZMAX ), sb0 = clamp( zb, -CP::ZMAX, CP::ZMAX );
    float sa  = clamp( sa0, -CP::LIMa, CP::LIMa ), sb = clamp( sb0, -CP::LIMb, CP::LIMb );
    float x = (sa + CP::LIMa) * CP::QSa, y = (sb + CP::LIMb) * CP::QSb;
    int i = int(x); if( i > CP::NBa-2 ) i = CP::NBa-2;
    int j = int(y); if( j > CP::NBb-2 ) j = CP::NBb-2;
    float a = x - float(i), b = y - float(j);
    r.o = j*CP::NBa + i; r.wa = a; r.wb = b;
    const Cell* q = c + r.o;
    float P0 = q[0].P, P1 = q[1].P, P2 = q[CP::NBa].P, P3 = q[CP::NBa+1].P;
    float d_lo = P1 - P0, d_hi = P3 - P2;
    float p_lo = P0 + a*d_lo, p_hi = P2 + a*d_hi;
    r.P = p_lo + b*(p_hi - p_lo);
    float p = pclip( r.P );
    r.z = logf( p / (1.0f - p) );
    float inside = ( r.P > 1.0f/65536 && r.P < 1.0f-1.0f/65536 ) ? 1.0f/(p*(1.0f-p)) : 0.0f;   // dz/dP
    r.dza = ( sa0 > -CP::LIMa && sa0 < CP::LIMa ) ? inside * CP::QSa * ((1.0f-b)*d_lo + b*d_hi) : 0.0f;
    r.dzb = ( sb0 > -CP::LIMb && sb0 < CP::LIMb ) ? inside * CP::QSb * (p_hi - p_lo) : 0.0f;
    return r;
  }

  static void Update( Cell* c, int bit, const SSE2P_Pred<CP>& pr, float /*ef*/ ) {
    Cell* q = c + pr.o;
    Cell* ck[4] = { q, q+1, q+CP::NBa, q+CP::NBa+1 };
    float yv = bit ? 0.0f : 1.0f;              // P is P(bit==0)
    float pc = clamp( pr.P, 0.0f, 1.0f );      // SSE2i: sseP snapped to [0, SCALE]
    if( CP::CPM==1 ) {
      float r = 1.0f / ck[0]->t;               // the base corner's rate state drives all four
      ck[0]->t = ck[0]->t*(1.0f - CP::CPR) + 1.0f;
      float shift = (pc + r*(yv - pc)) - pr.P; // the snap plus the move
      for( int k=0; k<4; k++ ) ck[k]->P += shift;
    } else {
      const float a = pr.wa, b = pr.wb;
      const float w[4] = { (1.0f-a)*(1.0f-b), a*(1.0f-b), (1.0f-a)*b, a*b };
      for( int k=0; k<4; k++ ) {
        ck[k]->t = ck[k]->t*(1.0f - CP::CPR*w[k]) + w[k];
        ck[k]->P += w[k] * (yv - pc) / ck[k]->t;
      }
    }
  }
};
