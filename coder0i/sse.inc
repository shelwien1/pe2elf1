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
  enum { ROWS = 4, MMAX = ROWS*NB_MAX };
  static const Fx<30> P0, Q; static const Fx<24> GAIN; static const CFloat RHO;
  Sx<24> lnK[MMAX];                    // row a, knot j at a*NB + j
  Sx<30> P[MMAX*(MMAX+1)/2];           // upper triangle by rows, row i from diag(i)

  static INLINE inline int M() { return ROWS*CP::NB; }
  static INLINE inline int diag( int i ) { return i*M() - i*(i-1)/2; }

  void Init() {
    const int nb = CP::NB;
    memset( P, 0, sizeof(P) );
    const Fx<30> r = mul<30>( P0, fx<30>( RHO ) );
    for( int j=0; j<nb; j++ ) for( int a=0; a<ROWS; a++ ) {
      lnK[a*nb + j] = CP::SEEDY;
      for( int c=a; c<ROWS; c++ ) P[ diag( a*nb + j ) + (c-a)*nb ] = c==a ? P0 : r;
    }
  }

  // the event: nz entries i[], J[] = dz/dlnK in Q26, the descent error e, h = pf(1-pf)
  INLINE void Update( int row, int nz, const int* c, const i32* J, Fx<24> e, Fx<30> h ) {
    const int m = M(), nb = CP::NB;
    for( int j=0; j<nb; j++ ) { Sx<30>& d = P[ diag( row*nb + j ) ]; d = min( Fx<30>( d ) + Q, P0 ); }
    if( nz == 0 ) return;
    i32 col[2][MMAX], q[MMAX];         // q = P*J, Q30
    for( int k=0; k<nz; k++ ) {
      const int cc = c[k];
      for( int i=0, t=cc; i<cc; t += m-1-i, i++ ) col[k][i] = P[t].v;
      const int b = diag( cc ) - cc;
      for( int i=cc; i<m; i++ ) col[k][i] = P[b+i].v;
    }
    if( nz == 1 ) for( int i=0; i<m; i++ ) q[i] = i32( rshift<26>( i64( col[0][i] )*J[0] ) );
    else          for( int i=0; i<m; i++ ) q[i] = i32( rshift<26>( i64( col[0][i] )*J[0] + i64( col[1][i] )*J[1] ) );
    i64 s = 0;
    for( int k=0; k<nz; k++ ) s += i64( J[k] )*q[ c[k] ];                 // Q56
    const Fx<24> s24 = max( Fx<24>::raw( rshift<32>( s ) ), Fx<24>::zero() );
    const Fx<30> k = inv<30>( Fx<24>::one() + mul<24>( h, s24 ) ), hk = mul<30>( h, k );
    const Fx<24> g = mul<24>( mul<24>( GAIN, e ), k );
    for( int i=0; i<m; i++ ) lnK[i] = clamp( Fx<24>( lnK[i] ) + mul<24>( Fx<30>::raw( q[i] ), g ), CP::YLO, CP::YHI );
    for( int i=0, t=0; i<m; i++ ) {                                       // P -= hk*q*q'
      const i32 x = i32( mul<30>( hk, Fx<30>::raw( q[i] ) ).v );
      i32* p = &P[t].v - i;
      for( int j=i; j<m; j++ ) p[j] -= i32( rshift<30>( i64( x )*q[j] ) );
      if( p[i] < 1 ) p[i] = 1;
      t += m-i;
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
