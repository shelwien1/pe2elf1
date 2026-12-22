// -------------------------------------------------------------
// constfloat.inc -- CFloat: the numbers between an IDX knob (an integer) and a
// fixed-point constant.  A mantissa of 31 bits and an exponent in two integers;
// everything rounds to nearest or, in a division, toward 0.  constexpr, so the
// shipping build folds the whole parameter bundle; the tuning build runs the
// same integer code at start-up and gets the same bits.  Too slow for the
// coding loop, which has none.
// -------------------------------------------------------------

struct CFloat {
  i64 m; int e;                // m * 2^e, 2^30 <= |m| < 2^31, or m = 0
  constexpr CFloat( i64 x, int e_ = 0 ) : m( x ), e( e_ ) {
    if( m == 0 ) { e = 0; return; }
    const bool neg = m < 0; u64 a = neg ? -u64( m ) : u64( m );
    const int s = 33 - std::countl_zero( a );
    if( s > 0 ) { a = (a + (u64(1) << (s-1))) >> s; if( a >> 31 ) a >>= 1, e++; } else a <<= -s;
    e += s; m = neg ? -i64( a ) : i64( a );
  }
  constexpr CFloat( int x ) : CFloat( i64( x ), 0 ) {}
  friend constexpr CFloat operator*( CFloat a, CFloat b ) { return CFloat( a.m * b.m, a.e + b.e ); }
  friend constexpr CFloat operator/( CFloat a, CFloat b ) { return CFloat( (a.m << 31) / b.m, a.e - b.e - 31 ); }
  friend constexpr CFloat operator+( CFloat a, CFloat b ) {
    if( a.m == 0 ) return b;
    if( b.m == 0 ) return a;
    if( a.e < b.e ) { const CFloat t = a; a = b; b = t; }
    const int d = a.e - b.e;
    return d > 60 ? a : CFloat( (a.m << 30) + ((b.m << 30) >> d), a.e - 30 );
  }
  constexpr CFloat operator-() const { CFloat r = *this; r.m = -m; return r; }
  friend constexpr CFloat operator-( CFloat a, CFloat b ) { return a + (-b); }
  friend constexpr bool operator<( CFloat a, CFloat b ) { return (a - b).m < 0; }
};
constexpr CFloat min( CFloat a, CFloat b ) { return b < a ? b : a; }
constexpr CFloat max( CFloat a, CFloat b ) { return a < b ? b : a; }
constexpr CFloat clamp( CFloat x, CFloat lo, CFloat hi ) { return min( max( x, lo ), hi ); }

// to a fixed-point constant, |x| < 2^(62-F)
template<int F> constexpr Fx<F> fx( CFloat x ) {
  const int s = -(x.e + F);
  return Fx<F>::raw( x.m == 0 || s > 60 ? 0 : s <= 0 ? x.m * (i64(1) << -s) : (x.m + (i64(1) << (s-1))) >> s );
}
// ln x, x > 0, and e^x, |x| < 60: a table (exptab.inc) for the first 8 bits, a
// series for the rest; within a unit of Q24, and 2^-26 of the value for |x| < 30
constexpr CFloat LN2( 1488522236, -31 );
constexpr CFloat ln( CFloat x ) {
  const int i = int( x.m >> 22 ) & 255;
  const CFloat r = CFloat( x.m & ((1 << 22) - 1) )/CFloat( i64( 256+i ) << 22 );
  return CFloat( (i64( x.e + 30 ) << 24) + t_log2[i], -24 )*LN2 + r*(CFloat( 1 ) - r*(CFloat( 1,-1 ) - r/CFloat( 3 )));
}
constexpr CFloat exp( CFloat x ) {
  const i64 t = fx<30>( x/LN2 ).v;
  const CFloat r = CFloat( t & ((1 << 22) - 1), -30 )*LN2;
  return CFloat( t_exp2[ (t >> 22) & 255 ], int( t >> 30 ) - 30 )*(CFloat( 1 ) + r*(CFloat( 1 ) + r*(CFloat( 1,-1 ) + r/CFloat( 6 ))));
}
