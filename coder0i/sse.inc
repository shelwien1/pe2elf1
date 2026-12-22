// -------------------------------------------------------------
// sse.inc -- the last stage: a row of NB counters ("knots") per node, uniform in
// the input logit over [-LIM, LIM]; the output interpolates between two knots'
// logits.  Each of the two is updated as a fractional event with its share as
// the weight, its own error being that of the interpolated output.
//
// The knots' ln K belongs to the rows of a node's 4 grandchildren together
// (nodes 4m..4m+3): one Kalman filter over 4*NB values, prior P0*((1-RHO) I +
// RHO 11') over the rows and none between knots.  coder0/sh_SSE.inc and
// sh_s0grp.inc have the reasons.
//
// Bounds: P <= P0 <= 1/16, |J| <= ZMAX = 11.1 on two entries, so |P*J| < 1.4.
// -------------------------------------------------------------

typedef Counter<CP_S0> Knot;

struct S0Group {
  typedef CP_S0 CP;
  enum { ROWS = 4, MMAX = ROWS*NB_MAX, W = (MMAX + 7) & ~7 };     // a row of P is W wide: whole vectors of 8
  static const Fx<30> P0, Q; static const Fx<24> GAIN; static const CFloat RHO;
  alignas(32) i32 P[MMAX][W];          // Q30; symmetric, only [i][j >= i] is kept up to date
  alignas(32) Sx<24> lnK[W];           // row a, knot j at a*NB + j

  void Init() {
    memset( this, 0, sizeof(*this) );
    const int nb = CP::NB;
    const i32 p0 = i32( P0.v ), r = i32( mul<30>( P0, fx<30>( RHO ) ).v );
    for( int j=0; j<nb; j++ ) for( int a=0; a<ROWS; a++ ) {
      lnK[a*nb + j] = CP::SEEDY;
      for( int c=a; c<ROWS; c++ ) P[ a*nb + j ][ c*nb + j ] = c==a ? p0 : r;
    }
  }

  // product of a and b in 32 bits, shifted right by S with rounding.  The low 32
  // bits of the result are the same with a logical shift, which AVX2 has
  template<int S> static INLINE inline i32 mulr( i32 a, i32 b ) { return i32( u32( u64( i64( a )*b + (i64(1) << (S-1)) ) >> S ) ); }

  // the event: nz entries c[], J[] = dz/dlnK in Q26, the descent error e, h = pf(1-pf)
  INLINE inline void Update( const int row, const int nz, const int* c, const i32* J, const Fx<24> e, const Fx<30> h ) {
    const int nb = CP::NB, m = (ROWS*nb + 7) & ~7;
    const i32 p0 = i32( P0.v ), dq = i32( Q.v );
    for( int i=row*nb; i<row*nb+nb; i++ ) P[i][i] = P[i][i] + dq < p0 ? P[i][i] + dq : p0;
    if( nz == 0 ) return;
    alignas(32) i32 q[W];              // P*J, Q30: two terms of at most ZMAX*P0 = 0.7
    for( int k=0; k<nz; k++ ) {
      const int t = c[k]; const i32 Jk = J[k];
      alignas(32) i32 col[W];
      for( int i=0; i<m; i++ ) col[i] = P[t][i];
      for( int i=0; i<t; i++ ) col[i] = P[i][t];
      if( k==0 ) for( int i=0; i<m; i++ ) q[i]  = mulr<26>( col[i], Jk );
      else       for( int i=0; i<m; i++ ) q[i] += mulr<26>( col[i], Jk );
    }
    i64 s = 0;
    for( int k=0; k<nz; k++ ) s += i64( J[k] )*q[ c[k] ];                 // Q56
    const Fx<24> s24 = max( Fx<24>::raw( rshift<32>( s ) ), Fx<24>::zero() );
    const Fx<30> k = inv<30>( Fx<24>::one() + mul<24>( h, s24 ) );
    const i32 hk = i32( mul<30>( h, k ).v ), g = i32( mul<24>( mul<24>( GAIN, e ), k ).v );
    const i32 lo = i32( CP::YLO.v ), hi = i32( CP::YHI.v );
    for( int i=0; i<m; i++ ) {
      const i32 x = lnK[i].v + mulr<30>( q[i], g );
      lnK[i].v = x < lo ? lo : x > hi ? hi : x;
    }
    // P -= hk*q*q', q as 15-bit mantissas with one exponent: 32-bit products
    u32 big = 0;
    for( int i=0; i<m; i++ ) big |= u32( q[i] ^ (q[i] >> 31) );
    const int sh = 17 - std::countl_zero( big );                          // <= 16
    if( sh <= 0 ) return;                                                 // q < 2^-15: every term rounds to 0
    const int r = 32 - 2*sh, rnd = r ? 1 << (r-1) : 0;
    for( int i=0; i<m; i++ ) q[i] >>= sh;
    for( int i=0; i<ROWS*nb; i++ ) {
      const i32 x = mulr<28>( q[i], hk ); i32* const p = P[i];            // |x| <= 2^15
      for( int j = i & ~7; j<m; j++ ) p[j] -= (q[j]*x + rnd) >> r;
      if( p[i] < 1 ) p[i] = 1;
    }
  }
};
KCONST Fx<30> S0Group::P0   = fx<30>( clamp( KNOB(S0_RK0)/CFloat(65536), CFloat(1,-20), CFloat(1,-4) ) );
KCONST Fx<30> S0Group::Q    = fx<30>( KNOB(S0_RKQ)/CFloat(1<<30) );
KCONST Fx<24> S0Group::GAIN = fx<24>( min( KNOB(S0_RKS)/CFloat(256), CFloat(16) ) );
KCONST CFloat S0Group::RHO  = min( KNOB(S0_RGR)/CFloat(256), CFloat(1) );

struct SSE {
  typedef CP_S0 CP;
  struct Pred {
    Knot::Pred k0, k1;
    int j;                       // the left knot
    Fx<30> wt, p;                // share of the right one; the output probability
    Fx<24> z, dz;                // the output logit; dz/dz_in, |.| <= 16, 0 where the input clip binds
    bool free0, free1;           // the knot's logit clip does not bind
  };

  static INLINE inline Pred Predict( const Knot* c, const Sx<24>* lnK, Fx<24> z ) {
    Pred r;
    const Fx<24> x = mul<24>( clip( z, CP::LIM ) + CP::LIM, CP::SCALEX );
    r.j = int( x.v >> 24 ); if( r.j > CP::NB-2 ) r.j = CP::NB-2;
    r.wt = min( to<30>( x - Fx<24>::num( r.j ) ), Fx<30>::one() );
    r.k0 = c[r.j].Predict( lnK[r.j] ); r.k1 = c[r.j+1].Predict( lnK[r.j+1] );
    const Fx<24> z0 = clip( r.k0.z, CP::ZMAX ), d = clip( r.k1.z, CP::ZMAX ) - z0;
    r.free0 = abs( r.k0.z ) < CP::ZMAX; r.free1 = abs( r.k1.z ) < CP::ZMAX;
    r.dz = abs( z ) < CP::LIM ? clip( mul<24>( CP::SCALEX, d ), 16 ) : Fx<24>::zero();
    r.z  = z0 + mul<24>( r.wt, d );
    r.p  = squash( r.z );
    return r;
  }

  // e = p - [bit==0]: this is the final stage
  static INLINE inline void Update( Knot* c, S0Group& g, int row, int bit, const Pred& r, Fx<24> e, Fx<30> h ) {
    const Fx<30> one = Fx<30>::one(); const Fx<24> zero = Fx<24>::zero();
    c[r.j  ].Update( bit, r.k0, r.p, Part{ max( one - r.wt, CP::GMIN ) }, r.free0 ? e : zero );
    c[r.j+1].Update( bit, r.k1, r.p, Part{ max( r.wt,       CP::GMIN ) }, r.free1 ? e : zero );
    int ix[2], nz = 0; i32 J[2];
    if( r.free0 && r.wt < one )        { ix[nz] = row*CP::NB + r.j;     J[nz++] = i32( mul<26>( one - r.wt, r.k0.z ).v ); }
    if( r.free1 && r.wt > Fx<30>::zero() ) { ix[nz] = row*CP::NB + r.j + 1; J[nz++] = i32( mul<26>( r.wt, r.k1.z ).v ); }
    g.Update( row, nz, ix, J, -e, h );
  }
};
