// -------------------------------------------------------------
// fixmath.inc -- fixed-point numbers with their format in the type.
//
//   Fx<F>   a value v / 2^F in 64 bits: every temporary
//   Sx<F>   the same in 32 bits: state, saturating when stored to
//
// The compiler derives every shift from the formats: mul<R>( a, b ) is the
// product in format R, rounded to nearest (ties up).  + - and comparisons take
// one format only.  Nothing checks for overflow at run time: a product of the
// raw values must fit 63 bits, which the code around it guarantees with a clamp
// or states with a bound.  UBSan sees an overflow, but not a cast that drops bits
// nor a broken precondition: CHECKED makes those stop too (tp.sh builds with both).
//
// C++20 semantics are assumed: two's complement, >> of a negative value rounds
// down, << of one is defined.
// -------------------------------------------------------------

typedef int32_t  i32;
typedef int64_t  i64;
typedef uint64_t u64;

#define FXI INLINE inline constexpr

#ifdef CHECKED
 #define FXCHECK(x) ((x) ? (void)0 : __builtin_trap())
#else
 #define FXCHECK(x) ((void)0)
#endif
FXI i32 narrow( i64 x ) { FXCHECK( x == i32( x ) ); return i32( x ); }

template<int S> FXI i64 rshift( i64 x ) {        // round( x / 2^S ), S < 0: a left shift
  if constexpr( S > 0 ) return (x + (i64(1) << (S-1))) >> S;
  else return x * (i64(1) << -S);
}
template<int S> FXI i64 rshift0( i64 x ) {       // x / 2^S toward 0: what decays must reach 0
  return (x + ((x >> 63) & ((i64(1) << S) - 1))) >> S;
}

template<int F_> struct Fx {
  static constexpr int F = F_;
  i64 v;
  static FXI Fx raw( i64 x ) { Fx r{}; r.v = x; return r; }
  static FXI Fx one() { return raw( i64(1) << F ); }
  static FXI Fx zero() { return raw( 0 ); }
  static FXI Fx num( i64 n, i64 d = 1 ) { return raw( n * (i64(1) << F) / d ); }   // n/d, toward 0
  FXI Fx operator-() const { return raw( -v ); }
  FXI Fx operator+( Fx b ) const { return raw( v + b.v ); }
  FXI Fx operator-( Fx b ) const { return raw( v - b.v ); }
  FXI Fx& operator+=( Fx b ) { v += b.v; return *this; }
  FXI Fx& operator-=( Fx b ) { v -= b.v; return *this; }
  FXI bool operator< ( Fx b ) const { return v <  b.v; }
  FXI bool operator> ( Fx b ) const { return v >  b.v; }
  FXI bool operator>=( Fx b ) const { return v >= b.v; }
};

template<int F_> struct Sx {
  static constexpr int F = F_;
  i32 v;
  FXI operator Fx<F>() const { return Fx<F>::raw( v ); }
  FXI void operator=( Fx<F> x ) { v = i32( x.v > INT32_MAX ? INT32_MAX : x.v < -INT32_MAX ? -INT32_MAX : x.v ); }
};

template<int F> FXI Fx<F> min( Fx<F> a, Fx<F> b ) { return a.v < b.v ? a : b; }
template<int F> FXI Fx<F> max( Fx<F> a, Fx<F> b ) { return a.v > b.v ? a : b; }
template<int F> FXI Fx<F> abs( Fx<F> a ) { return a.v < 0 ? -a : a; }
template<int F> FXI Fx<F> clamp( Fx<F> x, Fx<F> lo, Fx<F> hi ) { return x.v < lo.v ? lo : x.v > hi.v ? hi : x; }
template<int F> FXI Fx<F> clip( Fx<F> x, Fx<F> d ) { return clamp( x, -d, d ); }
template<int F> FXI Fx<F> clip( Fx<F> x, int d ) { return clip( x, Fx<F>::num( d ) ); }

template<int R, class A> FXI Fx<R> to( A a ) { return Fx<R>::raw( rshift<A::F - R>( a.v ) ); }
template<int R, class A, class B> FXI Fx<R> mul( A a, B b ) { return Fx<R>::raw( rshift<A::F + B::F - R>( i64(a.v) * b.v ) ); }
template<int R, class A, class B> FXI Fx<R> mul0( A a, B b ) { return Fx<R>::raw( rshift0<A::F + B::F - R>( i64(a.v) * b.v ) ); }
template<int R, class A> FXI Fx<R> sqr( A a ) { return mul<R>( a, a ); }

// Division: every quotient fits 32 bits, so that x86 can use div r32 (about 26
// cycles; the 64-bit divide a compiler emits for this takes 40 to 95 on CPUs
// before Ice Lake).
INLINE inline u32 udiv( u64 a, u32 b ) {                         // a/b toward 0, for a < b * 2^32
  FXCHECK( a >> 32 < b );
#if (defined(__x86_64__) || defined(__i386__)) && defined(__GNUC__)
  u32 q, r; __asm__( "divl %4" : "=a"( q ), "=d"( r ) : "0"( u32( a ) ), "1"( u32( a >> 32 ) ), "rm"( b ) : "cc" ); return q;
#else
  return u32( a/b );
#endif
}
template<int R, class B> INLINE inline Fx<R> inv( B b ) {        // 1/b, for 2^(R+F-32) < b < 2^32 (raw)
  FXCHECK( b.v > 0 && b.v >> 32 == 0 );
  return Fx<R>::raw( udiv( u64( 1 ) << (R + B::F), u32( b.v ) ) );
}
template<int R, int F> INLINE inline Fx<R> quot( Fx<F> a, Fx<F> b ) {   // a/b clipped to [-1, 1], b > 0
  static_assert( R < 32 );
  const u64 x = u64( abs( a ).v ), y = u64( b.v );
  const int s = std::max( 32 - std::countl_zero( y ), 0 );       // b to 32 bits
  const i64 q = x >= y ? i64( 1 ) << R : i64( udiv( (x >> s) << R, u32( y >> s ) ) );
  return Fx<R>::raw( a.v < 0 ? -q : q );
}

// --- Limits of a Kalman update theta += k*e*q, P -= h*k*q*q', q = P*J, s = J'q,
// k = 1/(1 + h*s), that leave P positive definite: they act on the observation, h
// and J, not on q, s or k alone.  None binds with the shipping knobs.
//
// h <= 4 to at most 252/s, so that 1 + h*s < 255
template<int F> INLINE inline Fx<F> limit_info( Fx<F> h, Fx<24> s ) {
  const Fx<24> most = Fx<24>::num( 63 );
  return s > most ? min( h, Fx<F>::raw( 4*quot<F>( most, s ).v ) ) : h;
}
// J/2^n in place of J, n the least with every |q| < 16: q becomes q/2^n, and s has to
// be divided by 2^n once more by the caller, who takes it from the whole J
template<int N> INLINE inline int limit_q( Fx<28> (&q)[N] ) {
  u64 m = 0; for( const Fx<28>& x : q ) m |= u64( abs( x ).v );
  const int n = std::max( int( std::bit_width( m ) ) - 32, 0 );
  if( n ) for( Fx<28>& x : q ) x.v >>= n;
  return n;
}

// --- The three functions of the model -------------------------------------
// squash( x ) = 1/(1+e^-x) and stretch( p ) = ln( p/(1-p) ) from stgen.cpp's
// two tables (logistic_s.inc): 15-bit probabilities, and logits in units of
// 1/UNIT nats, UNIT = 16383 / ln 32767, with the sign turned.  exp from
// 2^(i/256), linear in between (exptab.inc).
#include "logistic_s.inc"
#include "exptab.inc"

static constexpr i64 UNIT_Q10 = 1613533;    // UNIT * 2^10
static constexpr i64 UNIT_INV = 681431;     // 2^30 / UNIT
static constexpr i64 LOG2E    = 24204406;   // log2( e ), Q24

INLINE inline Fx<30> squash( Fx<24> x ) {   // |x| < 2^18
  i64 i = 16384 - rshift<34>( x.v * UNIT_Q10 );
  i = i < 0 ? 0 : i > 32768 ? 32768 : i;
  return Fx<30>::raw( i64( t_sq[i] ) << 15 );
}
INLINE inline Fx<24> stretch( Fx<30> p ) {  // 0 <= p <= 1
  return Fx<24>::raw( rshift<6>( (16384 - i64( t_st[ rshift<15>( p.v ) ] )) * UNIT_INV ) );
}
// 2^t, t in Q24, as m * 2^(e-30), m in [2^30, 2^31)
FXI i64 exp2m( i64 t, int& e ) {
  e = int( t >> 24 );
  const int i = int( t >> 16 ) & 255;
  return t_exp2[i] + rshift<16>( i64( t_exp2[i+1] - t_exp2[i] ) * (t & 65535) );
}
template<int R> FXI Fx<R> exp( Fx<24> x ) { // -128 < x, and e^x < 2^(30-R) * 2, so that the shift is to the right
  int e = 0;
  const i64 m = exp2m( rshift<24>( x.v * LOG2E ), e );
  const int s = 30 - R - e;
  FXCHECK( s >= 0 );
  return Fx<R>::raw( s <= 0 ? m : s > 40 ? 0 : (m + (i64(1) << (s-1))) >> s );
}
