// -------------------------------------------------------------
// mixstage.inc -- the stage between the counters and S0: from their logits to one.
//
//   default       Mix2 (mix2.inc)
//   -DUSE_MIXN=N  MixN<CP_M0, N> (mixn.inc) in its place.  N = 2 writes the same
//                 stream.  N = 3, 4: with a counter of order 0, and one of c2 alone,
//                 as further inputs -- there to test the mixer (N = 5..15: that of
//                 c2 again and again, to test its bounds)
//   -DUSE_SSE2=1  SSE2 (sse2.inc) in its place, with the knobs of sh_model-S2.idx
//
// The last two write other streams: CODE, a multiple of 16, is added to VERSION in
// the first byte.  All build as shipping and as tuning version:
// CXXEXTRA=-DUSE_SSE2=1 ./gc.sh [tune].
//
// A MixStage is this stage at one context: its constructor finds (and at the first
// use sets up) the cell, Predict() gives the logit z, d0 and d1 its derivatives by
// the two inputs, Update() learns from the bit, ef = dL_final/dz (|ef| <= 16) and
// hf = the final stage's Fisher information in z (<= 4).
// -------------------------------------------------------------

#if USE_SSE2

// S2_row[ S2_MakeCx(..) ]: allocated in the shipping build too.  An executable holds at
// most 2 GB of static tables; C0 takes 1.5, rows of 8 x 8 knots would take 1.3
static SSE2::Row* S2_row;

struct MixStage {
  enum { CODE = 0x10 };
  SSE2::Row& row; SSE2::Pred pr;
  static bool Init() { S2_row = new SSE2::Row[ S2_Cx_Volume ]; return true; }
  static void Quit() { delete[] S2_row; }
  INLINE MixStage( uint c2, uint c1, uint node ) : row( S2_row[ S2_MakeCx( c2, c1, node ) ] ) { if( row.used==0 ) row.Init(); }
  INLINE Fx<24> Predict( Fx<24> z0, Fx<24> z1 ) { pr = SSE2::Predict( row, { z0, z1 } ); return pr.z; }
  INLINE Fx<24> d0() const { return pr.d[0]; }
  INLINE Fx<24> d1() const { return pr.d[1]; }
  INLINE void Update( int bit, Fx<24> ef, Fx<28> hf ) { SSE2::Update( row, bit, pr, ef, to<30>( hf ) ); }
};

#else

static M0_T M0;                            // M0.M0_tbl[ M0_MakeCx(..) ]
static StepCoupler<M0Steps> ZM0;

struct MixStage {
  enum { CODE = USE_MIXN > 2 ? USE_MIXN*16 : 0, N = USE_MIXN ? USE_MIXN : 2 };
  Mix2_Cell& x; Mix2_Cell::Pred pr;
  StepCoupler<M0Steps>::Ref zm;
  static bool Init() { M0.M0_Init(); return ZM0.Init( M0_Cx_Volume ); }
  static void Quit() { M0.M0_Quit(); }

#if USE_MIXN > 2
  // the inputs: C0, the added ones, C1 (the reference).  The added ones start at e^-1 of C1's weight
  static C1_Cell more[N-2][65536];
  C1_Cell* xt[N-2]; C1_Cell::Pred pt[N-2];
  INLINE MixStage( uint c2, uint c1, uint node ) : x( M0.M0_tbl[ M0_MakeCx( c2, c1, node ) ] ) {
    if( x.age==0 ) { Fx<24> w[N-1] = { CP_M0::SEEDW }; for( int k=1; k<N-1; k++ ) w[k] = Fx<24>::num( -1 ); x.Init( w ); }
    zm = ZM0.Pull( c2, c1, node, uint( &x - M0.M0_tbl ), x );
    for( int k=0; k<N-2; k++ ) { xt[k] = &more[k][ (k ? c2*256 : 0) + node ]; if( xt[k]->age==0 ) xt[k]->Init( CP_C1::SEEDN0, CP_C1::SEEDN1 ); }
  }
  INLINE Fx<24> Predict( Fx<24> z0, Fx<24> z1 ) {
    Fx<24> z[N]; z[0] = z0; z[N-1] = z1;
    for( int k=0; k<N-2; k++ ) { pt[k] = xt[k]->Predict(); z[1+k] = pt[k].z; }
    pr = x.Mix( z ); return pr.z;
  }
  INLINE void Update( int bit, Fx<24> ef, Fx<28> hf ) {
    for( int k=0; k<N-2; k++ ) xt[k]->Update( bit, pt[k], pt[k].p, Whole{}, clip( mul<24>( ef, pr.d[1+k] ), 16 ) );
    x.Update( bit, pr, ef, hf ); ZM0.Push( zm, x );
  }
#else
  INLINE MixStage( uint c2, uint c1, uint node ) : x( M0.M0_tbl[ M0_MakeCx( c2, c1, node ) ] ) {
    if( x.age==0 ) x.Init();
    zm = ZM0.Pull( c2, c1, node, uint( &x - M0.M0_tbl ), x );
  }
  INLINE Fx<24> Predict( Fx<24> z0, Fx<24> z1 ) { pr = x.Mix( { z0, z1 } ); return pr.z; }
  INLINE void Update( int bit, Fx<24> ef, Fx<28> hf ) { x.Update( bit, pr, ef, hf ); ZM0.Push( zm, x ); }
#endif
  INLINE Fx<24> d0() const { return pr.d[0]; }
  INLINE Fx<24> d1() const { return pr.d[N-1]; }
};
#if USE_MIXN > 2
C1_Cell MixStage::more[N-2][65536];
#endif

#endif
