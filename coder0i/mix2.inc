// -------------------------------------------------------------
// mix2.inc -- 2-input logistic mixer, fixed point.
//
//   z = G*(w*z1 + (1-w)*z2) + b,   w = squash( W ),   G = e^gamma,   p = squash( z )
//
// theta = (W, b, gamma) per cell, learned by an extended Kalman filter with
// covariance P: J = dz/dtheta, h = the Fisher information in z,
//   P += diag(Q), capped at the prior;  q = P*J,  s = J'q,  k = 1/(1 + h*s)
//   theta += GAIN*k*e*q;  P -= h*k*q*q';  then the pseudo-observations b = 0
// and gamma = 0.  The mathematics of coder0/sh_mix2.inc.
//
// Bounds: P <= 1, and it stays positive definite (fixmath.inc, limit_info and
// limit_q), so |P_ij| <= 1 too; J clipped to 64 (22 is the most seen), h to 4;
// |q| < 16 (1.1).
// -------------------------------------------------------------

struct Mix2 {
  typedef CP_M0 CP;
  Sx<24> W, b, gm;
  Sx<30> P[6];            // WW Wb Wg bb bg gg
  uint   age;
  enum { NP = 3 };        // for the coupler: the parameters, and which kind each is
  INLINE Sx<24>& Par( int k ) { return k==0 ? W : k==1 ? b : gm; }
  static constexpr int Kind( int k ) { return k; }

  struct Pred {
    Fx<24> z, s1, s2, zw, G;   // the output logit; the clipped inputs; w*s1 + (1-w)*s2; the gain
    Fx<30> p, wv;              // squash( z ); w
    Fx<24> d[2];               // dz/dz1, dz/dz2: 0 where the input clip binds
  };

  static void* operator new[]( size_t n ) { return zeroed( n ); }
  static void  operator delete[]( void* p ) { free( p ); }

  void Init() {
    *this = Mix2{};
    W = CP::SEEDW; P[0] = CP::P0W; P[3] = CP::P0B; P[5] = CP::P0G;
  }

  INLINE Pred Mix( const Fx<24> (&in)[2] ) const {
    const Fx<24> z1 = in[0], z2 = in[1];
    const Fx<30> one = Fx<30>::one(); const Fx<24> zero = Fx<24>::zero();
    Pred r;
    r.s1 = clip( z1, CP::ZM ); r.s2 = clip( z2, CP::ZM );
    r.wv = squash( W ); r.G = exp<24>( gm );
    r.d[0] = abs( z1 ) < CP::ZM ? mul<24>( r.G, r.wv ) : zero;
    r.d[1] = abs( z2 ) < CP::ZM ? mul<24>( r.G, one - r.wv ) : zero;
    r.zw = mul<24>( r.wv, r.s1 ) + mul<24>( one - r.wv, r.s2 );
    r.z  = mul<24>( r.G, r.zw ) + b;
    r.p  = squash( r.z );
    return r;
  }

  // the filter's working copy
  struct Filter {
    typedef Fx<24> T; typedef Fx<30> C; typedef Fx<28> V;
    T t[3]; C P[6];
    INLINE void Move( const V* q, T e ) {
      t[0] = clip( t[0] + mul<24>( q[0], e ), CP::WBOX );
      t[1] = clip( t[1] + mul<24>( q[1], e ), CP::BBOX );
      t[2] = clip( t[2] + mul<24>( q[2], e ), CP::GBOX );
    }
    INLINE void Down( const V* q, V k ) {       // P -= k*q*q'
      const V x0 = clip( mul<28>( k, q[0] ), 4 ), x1 = clip( mul<28>( k, q[1] ), 4 ), x2 = clip( mul<28>( k, q[2] ), 4 );
      P[0] -= mul<30>( x0, q[0] ); P[1] -= mul<30>( x0, q[1] ); P[2] -= mul<30>( x0, q[2] );
      P[3] -= mul<30>( x1, q[1] ); P[4] -= mul<30>( x1, q[2] ); P[5] -= mul<30>( x2, q[2] );
    }
    // observe t[i] = 0 with precision lam; c0..c2 = column i of P
    INLINE void Zero( int i, C lam, C c0, C c1, C c2, C pii ) {
      const C k = quot<30>( lam, C::one() + mul<30>( lam, max( pii, C::zero() ) ) );
      const V q[3] = { to<28>( c0 ), to<28>( c1 ), to<28>( c2 ) };
      Move( q, -mul<24>( t[i], k ) ); Down( q, to<28>( k ) );
    }
  };

  // ef = dL_final/dz, |ef| <= 16; hf = the final stage's Fisher information in z, <= 4
  INLINE void Update( const int bit, const Pred& pr, const Fx<24> ef, const Fx<28> hf ) {
    typedef Fx<24> T; typedef Fx<28> V;
    const Fx<30> one = Fx<30>::one(), eo = (bit ? Fx<30>::zero() : one) - pr.p;
    const T ee = mul<24>( one - CP::E2E, eo ) - mul<24>( CP::E2E, ef );
    const V own = mul<28>( pr.p, one - pr.p ), blend = own + mul<28>( CP::E2E, hf - own );
    age += (age != ~0u);

    const T J0 = clip( mul<24>( mul<24>( pr.G, pr.s1 - pr.s2 ), mul<30>( pr.wv, one - pr.wv ) ), 64 ), J2 = clip( mul<24>( pr.G, pr.zw ), 64 );   // J1 = 1
    Filter f = { { W, b, gm }, { min( Fx<30>( P[0] ) + CP::QW, CP::P0W ), P[1], P[2], min( Fx<30>( P[3] ) + CP::QB, CP::P0B ), P[4], min( Fx<30>( P[5] ) + CP::QG, CP::P0G ) } };
    V q[3] = { mul<28>( f.P[0], J0 ) + to<28>( f.P[1] ) + mul<28>( f.P[2], J2 ),
               mul<28>( f.P[1], J0 ) + to<28>( f.P[3] ) + mul<28>( f.P[4], J2 ),
               mul<28>( f.P[2], J0 ) + to<28>( f.P[4] ) + mul<28>( f.P[5], J2 ) };
    const int n = limit_q( q );
    const T s = max( T::raw( (mul<24>( J0, q[0] ) + to<24>( q[1] ) + mul<24>( J2, q[2] )).v >> n ), T::zero() );
    const V h = limit_info( blend, s );
    const Fx<30> k = inv<30>( T::one() + mul<24>( h, s ) );
    f.Move( q, clip( mul<24>( mul<24>( CP::GAIN, ee ), k ), 64 ) );
    f.Down( q, mul<28>( h, k ) );
    if( CP::LAMB.v ) f.Zero( 1, CP::LAMB, f.P[1], f.P[3], f.P[4], f.P[3] );
    if( CP::LAMG.v ) f.Zero( 2, CP::LAMG, f.P[2], f.P[4], f.P[5], f.P[5] );
    W = f.t[0]; b = f.t[1]; gm = f.t[2];
    for( int i=0; i<6; i++ ) P[i] = f.P[i];
    for( int i : { 0, 3, 5 } ) if( P[i].v < 1 ) P[i].v = 1;
  }
};
