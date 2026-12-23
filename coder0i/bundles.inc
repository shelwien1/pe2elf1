// -------------------------------------------------------------
// bundles.inc -- the four parameter bundles CP_C0, CP_C1, CP_S0 and CP_M0, from
// the IDX integers through CFloat.  (fixtest.cpp compiles this file a second
// time with a long double in place of CFloat.)
// -------------------------------------------------------------

#define KNOB(x) CFloat( int( x ) )
constexpr int sbit0( int x ) { return x & 1 ? -(x >> 1) : x >> 1; }   // a knob with its sign in bit 0

// an input of an SSE: nb knots, uniform over [-lim, lim]
struct Axis {
  int nb; Fx<24> lim, scale;                    // scale: knots per unit
  INLINE inline bool in( Fx<24> z ) const { return abs( z ) < lim; }
  INLINE inline int place( Fx<24> z, Fx<30>& wt ) const {    // the knot to the left of z, the share of the one to its right
    const Fx<24> x = mul<24>( clip( z, lim ) + lim, scale );
    int j = int( x.v >> 24 ); if( j > nb-2 ) j = nb-2;
    wt = min( to<30>( x - Fx<24>::num( j ) ), Fx<30>::one() );
    return j;
  }
};
constexpr Axis make_axis( int nb, CFloat lim ) { return Axis{ nb, fx<24>( lim ), fx<24>( CFloat( nb-1 )/(CFloat( 2 )*lim) ) }; }
constexpr CFloat knot_at( int nb, CFloat lim, int j ) { return CFloat( 2*j )*lim/CFloat( nb-1 ) - lim; }
constexpr int axis_nb( int nb, int most ) { return nb < 2 ? 2 : nb > most ? most : nb; }
constexpr CFloat axis_lim( int lim ) { return clamp( CFloat( lim )/CFloat(256), CFloat(1,-2), CFloat(16) ); }

// n0, n1 of the knots of a fresh SSE row: a knot predicts squash( z ), z = its
// place on the input axis, or on the plane VA*z_a + VB*z_b over two of them, from
// its seeds of K and mw; its mass is T0
template<int KMAX> struct Seeds {
  i32 a[KMAX], b[KMAX];
  constexpr void set( int j, CFloat z, CFloat K, CFloat mw, CFloat p0, CFloat T0 ) {
    const CFloat x = clamp( z/K, CFloat( -20 ), CFloat( 20 ) );
    const CFloat pm = CFloat( 1 )/(CFloat( 1 ) + exp( -x ));
    const CFloat q0 = clamp( (pm - p0*mw)/max( CFloat( 1 ) - mw, CFloat( 1,-12 ) ), CFloat( 1,-12 ), CFloat( 1 ) - CFloat( 1,-12 ) );
    a[j] = i32( fx<16>( q0*T0 ).v ); b[j] = i32( fx<16>( (CFloat( 1 ) - q0)*T0 ).v );
  }
};
constexpr Seeds<NB_MAX> knot_seeds( int nb, CFloat lim, CFloat K, CFloat mw, CFloat p0, CFloat T0 ) {
  Seeds<NB_MAX> s{};
  for( int j=0; j<nb; j++ ) s.set( j, knot_at( nb, lim, j ), K, mw, p0, T0 );
  return s;
}
#if USE_SSE2
constexpr Seeds<NB2_MAX> knot_seeds2( int na, int nb, CFloat la, CFloat lb, CFloat va, CFloat vb, CFloat K, CFloat mw, CFloat p0, CFloat T0 ) {
  Seeds<NB2_MAX> s{};
  for( int j=0; j<nb; j++ ) for( int i=0; i<na; i++ ) s.set( j*na + i, va*knot_at( na, la, i ) + vb*knot_at( nb, lb, j ), K, mw, p0, T0 );
  return s;
}
#endif

#define CP_NAME  CP_C0
#define CP_PFX   C0_
#define CP_LEARN NEWTON
#include "config.hpp"
#define CP_NAME  CP_C1
#define CP_PFX   C1_
#define CP_LEARN KALMAN
#include "config.hpp"
#define CP_NAME  CP_S0
#define CP_PFX   S0_
#define CP_LEARN EXTERN
#define CP_SSE   1
#include "config.hpp"
#if USE_SSE2
#define CP_NAME  CP_S2
#define CP_PFX   S2_
#define CP_LEARN EXTERN
#define CP_SSE   2
#include "config.hpp"
#endif
#include "config_mix2.hpp"
