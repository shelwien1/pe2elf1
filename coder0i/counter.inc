// -------------------------------------------------------------
// counter.inc -- adaptive binary counter, fixed point.
//
//   P = (1-mw)*n0/(n0+n1) + mw*mwP0,   z = K*stretch( P ),   p = squash( z )
//
// n0, n1 decay by wr0 (the symbol that occurred) and wr1 (the other).  Learned
// online per cell: u = (ln wr0 + ln wr1)/2 and v = (ln wr0 - ln wr1)/2 by a 2x2
// Newton step, with exact forward derivatives of n0, n1 (the traces w, ww);
// x = logit of mw and y = ln K by CP::LEARN.  The same mathematics as
// coder0/sh_counter.inc, whose comments give the derivations; here the trace
// chain is normalised by wr/n, which keeps every term O(1):
//
//   om_ij = w_ij wr_j/n,  oo_ij = ww_ij wr_j^2/n,  q0 = n0/n, q1 = 1-q0
//   dq_j  = q1*om_0j - q0*om_1j                                  (dq0/du_j)
//   ddq_j = 2(q0*om_1j^2 - q1*om_0j^2 + (q0-q1)*om_0j*om_1j) + q1*oo_0j - q0*oo_1j
//   t1 = st'(P)(1-mw)*dq,   z' = K*t1,   z'' = K(2P-1)*t1^2 + K*st'(P)(1-mw)*ddq + z'
//
// Bounds.  n0+n1 >= 1/2 (seeds, and it never falls below min(1, itself)), so
// 1/n <= 2; n0, n1 < 2^15 (Sx), so n fits 32 bits and q0 <= 1.
// 2^-16 <= P <= 1-2^-16, so 1/(P(1-P)) <= 2^16.1.  K <= 4, |z| <= 42.
// The clips below (om 16, oo 128, ddq 64, t1 and z' 64, st'(P)(1-mw)*ddq 512) keep
// every raw product under 2^63.  They bind in 23 of book1's 12 million updates, 52
// of gpg's 18 million, none of wcc386's; with those three 2 to 4 times as wide the
// sizes of book1 and gpg are the same.
// -------------------------------------------------------------

// functions of a cell's age (its updates so far) by table: exact below 64, then
// 32 steps per octave, constant from 2^20 on
enum { AGES = 64 + 32*14 };
INLINE inline uint age_ix( uint age ) {
  if( age < 64 ) return age;
  age = std::min( age, (1u << 20) - 1 );
  const int e = 26 - std::countl_zero( age );                    // age >> e is in [32, 64)
  return 64 + (e-1)*32 + (age >> e) - 32;
}
struct AgeTab {
  i32 a[AGES];
  INLINE inline Fx<24> operator[]( uint ix ) const { return Fx<24>::raw( a[ix] ); }
};
constexpr CFloat ix_age( int ix ) {                              // the age an entry stands for: the middle of its step
  if( ix < 64 ) return CFloat( ix );
  const int e = (ix-64)/32 + 1;
  return CFloat( 2*((ix & 31) + 32)*(1 << e) + (1 << e) - 1, -1 );
}
// the step limit: lim*(1 + boost/(1 + age*rate)); above 1 it acts as 1 (quot)
constexpr AgeTab age_tab( CFloat lim, CFloat boost, CFloat rate ) {
  AgeTab t{};
  for( int i=0; i<AGES; i++ ) t.a[i] = narrow( fx<24>( min( lim*(CFloat(1) + boost/(CFloat(1) + ix_age( i )*rate)), CFloat(1) ) ).v );
  return t;
}
constexpr AgeTab damp_tab( int c ) {                             // a coupler's damping: 1/(1 + age*c/256)
  AgeTab t{};
  for( int i=0; i<AGES; i++ ) t.a[i] = narrow( fx<24>( CFloat(256)/(CFloat(256) + ix_age( i )*CFloat(c)) ).v );
  return t;
}

struct Newton {             // constants of one parameter's updater
  Fx<30> keepD, keepR;      // decays of the gradient sum D and the curvature sum R
  Fx<30> rate;              // step = rate*D/(R + floor)
  Fx<24> floor;
  Fx<20> clip2;             // clip of an event's second-order term
  Fx<24> capD, capR;
};
#define NEWTON 1            // CP::LEARN: who learns mw and K (macros: config.hpp tests them)
#define KALMAN 2
#define EXTERN 3

// a parameter with its Newton step.  dg = -dL/dparam, blended with the final
// error; own = the cell's own; h2 = its second-order term; g = the event's weight
template<int FD, int FR> struct NewtonParam {
  Sx<24> val; Sx<FD> D; Sx<FR> R;
  void Init( Fx<24> v ) { val = v; D.v = 0; R.v = 0; }
  template<class W> INLINE void Sums( const Newton& c, Fx<24> dg, Fx<24> own, Fx<20> h2, W g ) {
    D = clip( mul<FD>( D, c.keepD ) - g.template of<FD>( clip( dg, 127 ) ), to<FD>( c.capD ) );
    const Fx<20> r = mul<20>( g.template of<24>( own ), own ) - clip( g.template of<20>( h2 ), c.clip2 );
    R = clamp( mul<FR>( R, c.keepR ) + to<FR>( r ), Fx<FR>::zero(), to<FR>( c.capR ) );
  }
  template<class W> INLINE void Step( const Newton& c, Fx<24> dg, Fx<24> own, Fx<20> h2, W g, Fx<24> lo, Fx<24> hi, Fx<24> lim ) {
    Sums( c, dg, own, h2, g );
    val = clamp( Fx<24>( val ) - clip( quot<24>( mul<24>( c.rate, D ), to<24>( R ) + c.floor ), lim ), lo, hi );
  }
};

// the weight of an event: 1, or a fraction in Q30
struct Whole { template<int R, class A> INLINE Fx<R> of( A a ) const { return to<R>( a ); }  INLINE Fx<30> v30() const { return Fx<30>::one(); } };
struct Part  { Fx<30> g; template<int R, class A> INLINE Fx<R> of( A a ) const { return mul<R>( a, g ); }  INLINE Fx<30> v30() const { return g; } };

template<int LEARN> struct MwK {              // NEWTON
  NewtonParam<24,20> x; NewtonParam<24,14> y;
  template<class CP> void Init() { x.Init( CP::SEEDX ); y.Init( CP::SEEDY ); }
};
template<> struct MwK<KALMAN> {               // one covariance for both
  struct { Sx<24> val; } x, y; Sx<28> pxx, pxy, pyy;
  template<class CP> void Init() { x.val = CP::SEEDX; y.val = CP::SEEDY; pxx = CP::P0X; pxy.v = 0; pyy = CP::P0Y; }
};
template<> struct MwK<EXTERN> {
  NewtonParam<24,20> x;
  template<class CP> void Init() { x.Init( CP::SEEDX ); }
};

// allocated tables (the tuning build's, the rows of SSE2): zeroed, untouched memory
static inline void* zeroed( size_t n ) {
  void* p = calloc( 1, n );
  if( p==0 ) { fprintf( stderr, "coder0i: out of memory\n" ); exit( 6 ); }
  return p;
}

template<bool> struct Traces2 { Sx<8> ww[2][2]; };
template<> struct Traces2<false> {};

template<class CP> struct Counter {
  Sx<16> n[2];
  Sx<16> w[2][2];           // traces dn_i/dwr_j
  [[no_unique_address]] Traces2<CP::WW> t2;   // d2n_i/dwr_j^2, where the model uses them
  Sx<16> Ruv;               // the cross term of the (u, v) curvature
  NewtonParam<20,20> u;
  NewtonParam<20,16> v;
  MwK<CP::LEARN> k;
  uint age;                 // updates seen

  struct Pred {             // what Predict() hands to Update()
    Fx<30> p, P, q0, inv;   // the prediction, P, n0/n, 1/n
    Fx<30> s, mw;           // squash( x ), mw
    Fx<24> z, st, K;        // K*stretch( P ), stretch( P ), K
    Fx<16> n;
  };

  static void* operator new[]( size_t n ) { return zeroed( n ); }
  static void  operator delete[]( void* p ) { free( p ); }

  void Init( Fx<16> n0, Fx<16> n1 ) {
    *this = Counter{};
    n[0] = n0; n[1] = n1;
    u.Init( CP::SEEDU ); v.Init( CP::SEEDV ); u.R = CP::SEEDRU; v.R = CP::SEEDRV;
    k.template Init<CP>();
  }

  INLINE Pred Predict() const { return Predict( k.y.val ); }
  INLINE Pred Predict( Fx<24> lnK ) const {
    Pred r;
    r.s   = squash( k.x.val );
    r.mw  = CP::MWMIN + mul<30>( CP::MWSPAN, r.s );
    r.K   = exp<24>( lnK );
    r.n   = max( Fx<16>( n[0] ) + n[1], Fx<16>::num( 1, 2 ) );
    r.inv = inv<30>( r.n );
    r.q0  = mul<30>( n[0], r.inv );
    r.P   = clamp( mul<30>( r.q0, Fx<30>::one() - r.mw ) + mul<30>( CP::MWP0, r.mw ), Fx<30>::num( 1, 65536 ), Fx<30>::num( 65535, 65536 ) );
    r.st  = stretch( r.P );
    r.z   = mul<24>( r.K, r.st );
    r.p   = squash( r.z );
    return r;
  }

  static INLINE inline Fx<30> Rate( Fx<24> lnwr ) { return exp<30>( clamp( lnwr, CP::UVLO, CP::UVHI ) ); }

  // bit; pr = Predict()'s; own = the probability whose error is the cell's own
  // (pr.p, or the SSE's output for an SSE cell); g = the event's weight;
  // ef = dL_final/dz, the final error chained to this cell's z, |ef| <= 16
  template<class W> INLINE void Update( const int bit, const Pred& pr, const Fx<30> own, const W g, const Fx<24> ef ) {
    typedef Fx<30> P30; typedef Fx<24> L24; typedef Fx<20> C20;
    const P30 one = P30::one();
    const P30 eo = (bit ? P30::zero() : one) - own;                 // -dL/dz of the cell's own loss
    const L24 ee   = mul<24>( one - CP::E2E,   eo ) - mul<24>( CP::E2E,   ef );   // blended with the final one; |.| <= 33
    const L24 eeuv = mul<24>( one - CP::E2EUV, eo ) - mul<24>( CP::E2EUV, ef );
    const P30 c2 = one - own - own;
    const uint a = age_ix( age ); age += (age != ~0u);

    const P30 q0 = pr.q0, q1 = one - q0;
    const Fx<14> ipq = inv<14>( mul<30>( pr.P, one - pr.P ) );      // st'(P), <= 2^16.1
    const Fx<24> KtP = mul<24>( pr.K, pr.P + pr.P - one );          // K(2P-1)

    // --- u, v ---
    const P30 wr[2] = { Rate( Fx<24>( u.val ) + v.val ), Rate( Fx<24>( u.val ) - v.val ) };
    const Fx<14> dst = mul<14>( ipq, one - pr.mw );
    const L24 n16 = L24::raw( pr.n.v << 12 ); const C20 n128 = C20::raw( pr.n.v << 11 );
    L24 dz[2]; C20 hz[2];
    for( int j=0; j<2; j++ ) {
      const P30 wr2 = sqr<30>( wr[j] );
      const L24 o0 = mul<24>( clip( mul<24>( w[0][j], wr[j] ), n16 ), pr.inv ), o1 = mul<24>( clip( mul<24>( w[1][j], wr[j] ), n16 ), pr.inv );
      const Fx<28> dq = mul<28>( q1, o0 ) - mul<28>( q0, o1 );
      const L24 ddh = mul<24>( mul<24>( q0, o1 ), o1 ) - mul<24>( mul<24>( q1, o0 ), o0 ) + mul<24>( mul<24>( q0 - q1, o0 ), o1 );
      L24 ddq = ddh + ddh;
      if constexpr( CP::WW ) {
        const C20 oo0 = mul<20>( clip( mul<20>( t2.ww[0][j], wr2 ), n128 ), pr.inv ), oo1 = mul<20>( clip( mul<20>( t2.ww[1][j], wr2 ), n128 ), pr.inv );
        ddq += mul<24>( q1, oo0 ) - mul<24>( q0, oo1 );
      }
      ddq = clip( ddq, 64 );
      const L24 t1 = clip( mul<24>( dst, dq ), 64 ), t2 = clip( mul<24>( dst, ddq ), 512 );
      dz[j] = clip( mul<24>( pr.K, t1 ), 64 );
      hz[j] = clip( mul<20>( KtP, sqr<20>( t1 ) ) + mul<20>( pr.K, t2 ) + to<20>( dz[j] ) + mul<20>( c2, sqr<20>( dz[j] ) ), 2047 );
    }
    const L24 gu = dz[0] + dz[1], gv = dz[0] - dz[1], ou = mul<24>( eo, gu ), ov = mul<24>( eo, gv );
    const C20 hd = mul<20>( eo, hz[0] + hz[1] ), hx = clip( mul<20>( eo, hz[0] - hz[1] ), CP::CLIPH );
    u.Sums( CP::U, mul<24>( eeuv, gu ), ou, hd, g );
    v.Sums( CP::V, mul<24>( eeuv, gv ), ov, hd, g );
    Ruv = clip( mul<16>( Ruv, CP::KEEPUV ) + g.template of<16>( clip( mul<20>( mul<20>( ou, ov ) - mul<20>( CP::CROSSH, hx ), CP::CROSS ), 4095 ) ), 2047 );
    StepUV( CP::LIMU[a], CP::LIMV[a] );

    // --- mw, K ---
    const P30 f1 = mul<30>( CP::MWSPAN, mul<30>( pr.s, one - pr.s ) );                       // dmw/dx
    const L24 tx = clip( mul<24>( ipq, mul<30>( CP::MWP0 - q0, f1 ) ), 64 );                 // dstretch/dx
    const L24 gx = clip( mul<24>( pr.K, tx ), 64 );                                           // dz/dx
    if constexpr( CP::LEARN == KALMAN )                                                      // dz/dy = z
      KalmanStep( clip( gx, 32 ), abs( pr.st ) >= CP::STMIN ? clip( pr.z, 32 ) : L24::zero(), ee, mul<30>( own, one - own ) );
    else {
      const C20 hx2 = mul<20>( KtP, sqr<20>( tx ) ) + mul<20>( gx, one - pr.s - pr.s );       // d2z/dx2
      k.x.Step( CP::X, mul<24>( ee, gx ), mul<24>( eo, gx ), mul<20>( eo, clip( mul<20>( c2, sqr<20>( gx ) ) + hx2, 2047 ) ), g, CP::XLO, CP::XHI, CP::LIMX[a] );
      if constexpr( CP::LEARN == NEWTON ) if( abs( pr.st ) >= CP::STMIN )
        k.y.Step( CP::Y, mul<24>( ee, pr.z ), mul<24>( eo, pr.z ), mul<20>( eo, mul<20>( c2, sqr<20>( pr.z ) ) + to<20>( pr.z ) ), g, CP::YLO, CP::YHI, CP::LIMY[a] );
    }

    // --- counts and traces, with the new rates; count i decays by ret[i], and its
    // trace on that rate (j = bit^i) takes the derivative of the decay ---
    const P30 floor = P30::num( 1, 20 );
    const P30 r0 = max( one - g.template of<30>( Rate( Fx<24>( u.val ) + v.val ) ), floor ), r1 = max( one - g.template of<30>( Rate( Fx<24>( u.val ) - v.val ) ), floor );
    for( int i=0; i<2; i++ ) {
      const P30 ret = i==bit ? r0 : r1, k1 = mul<30>( ret, CP::LEAK1 );
      const int j = bit^i, o = j^1;
      const Fx<16> dn = g.template of<16>( n[i] ), dw = g.template of<16>( w[i][j] );
      if constexpr( CP::WW ) {
        const P30 k2 = mul<30>( ret, CP::LEAK2 );
        t2.ww[i][j] = clip( mul0<8>( t2.ww[i][j], k2 ) - mul<8>( dw + dw, CP::LEAK2 ), 1<<22 );
        t2.ww[i][o] = mul0<8>( t2.ww[i][o], k2 );
      }
      w[i][j]  = mul0<16>( w[i][j], k1 ) - mul<16>( dn, CP::LEAK1 );
      w[i][o]  = mul0<16>( w[i][o], k1 );
      n[i] = mul<16>( n[i], ret ) + (i==bit ? to<16>( g.v30() ) : Fx<16>::zero());
    }
  }

  // the Newton step on (u, v): [a_u c; c a_v] s = b, |s| <= 1, a = R + floor, b = rate*D;
  // the diagonal one where the determinant is small; the pair scaled so that
  // neither exceeds its limit; then u+v and u-v boxed
  INLINE void StepUV( const Fx<24> lu, const Fx<24> lv ) {
    typedef Fx<20> C20;
    const C20 au = Fx<20>( u.R ) + max( to<20>( CP::U.floor ), C20::raw( 1 ) ), av = to<20>( v.R ) + max( to<20>( CP::V.floor ), C20::raw( 1 ) ), c = to<20>( Ruv );
    const C20 bu = mul<20>( CP::U.rate, u.D ), bv = mul<20>( CP::V.rate, v.D );
    const Fx<40> aa = mul<40>( au, av ), det = aa - mul<40>( c, c );      // a, |c| <= 2^11.01, |b| <= 2^8
    Fx<24> su, sv;
    if( det.v > 0 && to<12>( det ) > mul<12>( to<12>( aa ), CP::DETMIN ) ) {
      su = quot<24>( mul<40>( bu, av ) - mul<40>( c, bv ), det ); sv = quot<24>( mul<40>( bv, au ) - mul<40>( c, bu ), det );
      const Fx<24> xu = abs( su ), xv = abs( sv );
      if( xu > lu || xv > lv ) {
        Fx<30> r = Fx<30>::one();
        if( xu > lu ) r = quot<30>( lu, xu );
        if( xv > lv ) r = min( r, quot<30>( lv, xv ) );
        su = mul<24>( su, r ); sv = mul<24>( sv, r );
      }
    } else { su = clip( quot<24>( bu, au ), lu ); sv = clip( quot<24>( bv, av ), lv ); }
    const Fx<24> nu = clamp( Fx<24>( u.val ) - su, CP::UVLO, CP::UVHI ), nv = clip( Fx<24>( v.val ) - sv, CP::VBOX );
    const Fx<24> a = clamp( nu + nv, CP::UVLO, CP::UVHI ), b = clamp( nu - nv, CP::UVLO, CP::UVHI );
    u.val = Fx<24>::raw( rshift<1>( a.v + b.v ) ); v.val = Fx<24>::raw( rshift<1>( a.v - b.v ) );
  }

  // one extended Kalman step on (x, y): J = dz/d(x, y), own = p(1-p), P the covariance
  INLINE void KalmanStep( const Fx<24> Jx, const Fx<24> Jy, const Fx<24> ee, const Fx<30> own ) {
    const Fx<28> pxx = min( Fx<28>( k.pxx ) + CP::QX, CP::P0X ), pxy = k.pxy, pyy = min( Fx<28>( k.pyy ) + CP::QY, CP::P0Y );
    const Fx<24> qx = mul<24>( pxx, Jx ) + mul<24>( pxy, Jy ), qy = mul<24>( pxy, Jx ) + mul<24>( pyy, Jy );
    const Fx<24> s = max( mul<24>( Jx, qx ) + mul<24>( Jy, qy ), Fx<24>::zero() );        // <= 2*32*128
    const Fx<30> h = limit_info( own, s );
    const Fx<30> gain = inv<30>( Fx<24>::one() + mul<24>( h, s ) ), hk = mul<30>( h, gain );
    const Fx<24> e = clip( mul<24>( mul<24>( CP::GAIN, ee ), gain ), 32 );
    k.x.val = clamp( Fx<24>( k.x.val ) + mul<24>( qx, e ), CP::XLO, CP::XHI );
    k.y.val = clamp( Fx<24>( k.y.val ) + mul<24>( qy, e ), CP::YLO, CP::YHI );
    const Fx<24> rx = mul<24>( hk, qx ), ry = mul<24>( hk, qy );
    k.pxx = max( pxx - mul<28>( rx, qx ), Fx<28>::raw( 1 ) );
    k.pxy = pxy - mul<28>( rx, qy );
    k.pyy = max( pyy - mul<28>( ry, qy ), Fx<28>::raw( 1 ) );
  }
};
