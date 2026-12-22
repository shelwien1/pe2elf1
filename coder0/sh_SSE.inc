
// -------------------------------------------------------------
// sh_SSE.inc -- SSE / APM stage made of Counter<CP> cells.
//
//   row     : NB consecutive cells of the S0 Table(), one row per row
//             context (IDX Index Cx of sh_model-S0.idx): the row for context
//             cx starts at cell cx*NB
//   columns : NB buckets, uniform in stretch(p) over [-LIM, +LIM]
//   cell    : Counter<CP> -- the same n0/n1 + ParamUpdater(wr, mw, K)
//             machinery as the counter tables, with its own bundle CP_S0;
//             identity-initialized with mass T0 (CP::SEEDS)
//
//   Predict(z):   s = clip(z, +-LIM);  x = (s+LIM)(NB-1)/(2 LIM)      (z = the input logit)
//                 j = floor(x);  wt = x-j
//                 z_sse = z_j + wt*(z_j+1 - z_j)          (z_j = the cells' logits)
//                 (the caller squashes; p_sse = sq(z_sse))
//   Update(bit):  UPD 1: c[j].C_Update(bit); c[j+1].C_Update(bit)
//                 UPD 2: the same with weights 1-wt and wt (floored at
//                        UPMIN) -- the interpolated update, each cell
//                        runs its own step on a fractional event
//                 Under RKF the cells' ln K belongs to sh_s0grp.inc.
//
// The state is the cells, and the cells are the Table() elements, so the
// table is allocated like every other one (a fixed array in the shipping
// build, new[] in S0_Init() in the tuning build).  SSE<CP> is the mapping
// over a row: it holds nothing, takes the row's cells, and Predict()
// returns what Update() needs in an SSE_Pred the caller keeps.  NB is a
// knob, clamped in the bundle to [2, SSE_NB_MAX]: a folded constant in the
// shipping build (it sizes the table, and the loops over a row unroll), a
// load-time value in the tuning build.  Every other knob is clamped in the
// bundle too (IDX-FORMAT.md sec.5), so opt.pl may sweep any bit pattern
// without crashing the coder.
// -------------------------------------------------------------


// What Predict() computes and Update() needs back.
template<class CP> struct SSE_Pred {
  typename Counter<CP>::Pred pr0, pr1;   // the two bracketing cells' predictions and intermediates
  int   j;                               // left bucket
  float wt;                              // interpolation weight of c[j+1]
  float z;                               // the output logit z0 + wt*(z1-z0)
  float dzdz;                            // d z_sse / d z_in: (NB-1)/(2 LIM) * (z1-z0), 0 where the input clip binds
  float sh0, sh1;                        // d z_sse / d z_cell: 1-wt and wt, or 0 where the cell's logit clip binds
};

template<class CP> struct SSE {
  typedef Counter<CP> Cell;

  // every bucket at its own probability: the seeds are in the bundle
  static void Init( Cell* c ) { for( int j=0; j<CP::NB; j++ ) c[j].InitN( CP::SEEDS.a[j], CP::SEEDS.b[j] ); }

  // c = the row's NB cells; z = the input logit of P(bit==0)
  static SSE_Pred<CP> Predict( const Cell* c, float z ) {
    SSE_Pred<CP> r;
    float s  = clamp( z, -CP::LIM, CP::LIM );
    float x  = (s + CP::LIM) * CP::QSCALE;
    int   j  = int(x); if( j > CP::NB-2 ) j = CP::NB-2;
    r.j   = j;
    r.wt  = x - float(j);
    r.pr0 = c[j].PredictF();
    r.pr1 = c[j+1].PredictF();
    float z0 = clamp( r.pr0.z, -CP::ZMAX, CP::ZMAX ), z1 = clamp( r.pr1.z, -CP::ZMAX, CP::ZMAX );
    r.dzdz = ( z > -CP::LIM && z < CP::LIM ) ? CP::QSCALE * (z1 - z0) : 0.0f;
    r.sh0  = Free( r.pr0.z ) ? 1.0f - r.wt : 0.0f;
    r.sh1  = Free( r.pr1.z ) ? r.wt : 0.0f;
    r.z    = z0 + r.wt*(z1-z0);
    return r;
  }

  // ef = A2 end-to-end error at the SSE output, dL/dz_sse; each cell gets
  // it times the derivative of the output w.r.t. its logit (its
  // interpolation share, 0 where its clip binds).
  static void Update( Cell* c, int bit, const SSE_Pred<CP>& pr, float ef ) {
    float g0 = 1.0f, g1 = 1.0f, e0 = ef*pr.sh0, e1 = ef*pr.sh1;
    typename Cell::Pred p0 = pr.pr0, p1 = pr.pr1;
    if( CP::UPD==2 ) {
      g0 = fmaxf( 1.0f-pr.wt, CP::UPMIN ); g1 = fmaxf( pr.wt, CP::UPMIN );
      // SSE_SINGLE: the event weight g already scales the cell's loss, so
      // the end-to-end error enters unscaled (one interpolation factor, not two)
      if( SSE_SINGLE ) { e0 = Free( p0.z ) ? ef : 0.0f; e1 = Free( p1.z ) ? ef : 0.0f; }
      // SSEJ: the cells' own error is the interpolated output's
      if( SSEJ ) p0.pK = p1.pK = sq( pr.z );
    }
    c[pr.j].C_Update( bit, p0, g0, e0 );
    c[pr.j+1].C_Update( bit, p1, g1, e1 );
  }

  static bool Free( float z ) { return z > -CP::ZMAX && z < CP::ZMAX; }   // the cell's logit clip does not bind
};
