// -------------------------------------------------------------
// stress.cpp -- the components at the limits of what they are told to expect.
// Not part of the coder; tp.sh builds it with -DTUNE -DCHECKED and UBSan and runs
// it with random knobs, so that an overflow, a cast that drops bits or a broken
// precondition stops it.  Real data seldom comes near a bound stated in the code,
// a fresh cell with an extreme input does.
//
//   stress [seed] [events]
//
// Every event picks a context from a few, a bit, and for each component its inputs
// and errors at random, half of the time from the ends of their ranges: logits up
// to 44.4 = K*stretch, ef = dL/dz up to 16, Fisher information up to 4.  After it
// the covariances must be positive definite, as far as pairs of parameters tell.
// -------------------------------------------------------------

#define main coder0i_main
#include "coder0i.cpp"
#undef main

static u64 state;
static u32 rnd() { state = state*6364136223846793005u + 1442695040888963407u; return u32( state >> 32 ); }
static uint below( uint n ) { return uint( u64( rnd() )*n >> 32 ); }
// in [-lim, lim]: an end, near 0, or anywhere
template<int F> static Fx<F> pick( Fx<F> lim ) {
  const uint k = below( 8 ); const i64 u = i64( rnd() ) - (i64( 1 ) << 31);
  return k<2 ? lim : k<4 ? -lim : k==4 ? Fx<F>::raw( u >> 24 ) : Fx<F>::raw( (lim.v >> 8)*(u >> 8) >> 15 );
}

// P_ij^2 <= P_ii*P_jj, in units of 2^-30, but for the rounding of small ones
static void pair( const char* what, i64 ii, i64 ij, i64 jj ) {
  const i64 a = ij*ij, b = ii*jj, slack = (b >> 3) + (i64( 1 ) << 36);
  if( a - b > slack ) { fprintf( stderr, "%s: P_ii %lld, P_ij %lld, P_jj %lld: not positive definite\n", what, (long long)ii, (long long)ij, (long long)jj ); exit( 1 ); }
}

int main( int argc, char** argv ) {
  state = argc > 1 ? strtoull( argv[1], 0, 10 ) : 1;
  const uint events = argc > 2 ? uint( atoi( argv[2] ) ) : 200000;
  if( !model_init() ) return 6;
  const Fx<24> zlim = Fx<24>::num( 444, 10 ), elim = Fx<24>::num( 16 );
  u64 sum = 0;                                                  // so that nothing is optimized away
  uint skew = 0;
  for( uint n=0; n<events; n++ ) {
    if( n % 512 == 0 ) skew = below( 5 );                       // runs of one bit, and mixtures
    const uint c2 = below( 3 )*85, c1 = below( 3 )*127, node = 1 + below( 4 )*(1 + below( 63 ));
    const int bit = skew==0 ? 0 : skew==1 ? 1 : skew==2 ? below( 2 ) : skew==3 ? below( 64 )==0 : below( 64 )!=0;

    C0_Cell& x0 = C0.C0_tbl[ C0_MakeCx( c2, c1, 1 ) + ORDER.slot[node] ]; if( x0.age==0 ) x0.Init( CP_C0::SEEDN0, CP_C0::SEEDN1 );
    const auto r0 = ZC0.Pull( c2, c1, node, uint( &x0 - C0.C0_tbl ), x0 );
    const auto p0 = x0.Predict(); x0.Update( bit, p0, p0.p, Whole{}, pick( elim ) ); ZC0.Push( r0, x0 );
    C1_Cell& x1 = C1.C1_tbl[ C1_MakeCx( c2, c1, node ) ]; if( x1.age==0 ) x1.Init( CP_C1::SEEDN0, CP_C1::SEEDN1 );
    const auto r1 = ZC1.Pull( c2, c1, node, uint( &x1 - C1.C1_tbl ), x1 );
    const auto p1 = x1.Predict(); x1.Update( bit, p1, p1.p, Whole{}, pick( elim ) ); ZC1.Push( r1, x1 );

    MixStage xm( c2, c1, node );
    const Fx<24> z = xm.Predict( pick( zlim ), pick( zlim ) );
    xm.Update( bit, pick( elim ), abs( pick( Fx<28>::num( 4 ) ) ) );

    SSE_Cell* sr = &S0.S0_tbl[ S0_MakeCx( c1, node )*CP_S0::NB ]; S0Group& sg = SG[ node >> 2 ];
    const SSE::Pred ps = SSE::Predict( sr, &sg.lnK[ (node & 3)*CP_S0::NB ], below( 2 ) ? z : pick( zlim ) );
    SSE::Update( sr, sg, node & 3, bit, ps, to<24>( ps.p - (bit ? Fx<30>::zero() : Fx<30>::one()) ), mul<30>( ps.p, Fx<30>::one() - ps.p ) );

    pair( "C1", i64( x1.k.pxx.v )*4 >> 1, i64( x1.k.pxy.v )*4 >> 1, i64( x1.k.pyy.v )*4 >> 1 );    // Q28 and up to 2: half of it
#if !USE_SSE2
    for( int i=0, NP=Mix2_Cell::NP; i<NP; i++ ) for( int j=i+1; j<NP; j++ ) {      // the upper triangle by rows
      const auto at = [NP]( int i, int j ) { return i*NP - i*(i+1)/2 + j; };
      pair( "mixer", xm.x.P[ at( i,i ) ].v, xm.x.P[ at( i,j ) ].v, xm.x.P[ at( j,j ) ].v );
    }
#else
    for( int k=0; k<8; k++ ) { const int j = 1 + below( CP_S2::NB - 1 ), i = below( j ); pair( "SSE2", xm.row.g.P[i][i], xm.row.g.P[i][j], xm.row.g.P[j][j] ); }
#endif
    for( int k=0; k<8; k++ ) { const int j = 1 + below( 4*CP_S0::NB - 1 ), i = below( j ); pair( "S0", sg.P[i][i], sg.P[i][j], sg.P[j][j] ); }
    sum += u64( ps.p.v ) + u64( p0.p.v ) + u64( p1.p.v );
  }
  printf( "%llu\n", (unsigned long long)sum );
  return 0;
}
