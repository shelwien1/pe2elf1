// -------------------------------------------------------------
// bundles.inc -- the four parameter bundles CP_C0, CP_C1, CP_S0 and CP_M0, from
// the IDX integers through CFloat.  (fixtest.cpp compiles this file a second
// time with a long double in place of CFloat.)
// -------------------------------------------------------------

#define KNOB(x) CFloat( int( x ) )
constexpr int sbit0( int x ) { return x & 1 ? -(x >> 1) : x >> 1; }   // a knob with its sign in bit 0

// n0, n1 of a fresh SSE row: knot j predicts squash( s_j ), its own place on the
// input axis, from its seeds of K and mw; its mass is T0
struct Seeds { i32 a[NB_MAX], b[NB_MAX]; };
constexpr Seeds knot_seeds( int nb, CFloat lim, CFloat K, CFloat mw, CFloat p0, CFloat T0 ) {
  Seeds s{};
  for( int j=0; j<nb; j++ ) {
    const CFloat x = clamp( (CFloat( 2*j )*lim/CFloat( nb-1 ) - lim)/K, CFloat( -20 ), CFloat( 20 ) );
    const CFloat pm = CFloat( 1 )/(CFloat( 1 ) + exp( -x ));
    const CFloat q0 = clamp( (pm - p0*mw)/max( CFloat( 1 ) - mw, CFloat( 1,-12 ) ), CFloat( 1,-12 ), CFloat( 1 ) - CFloat( 1,-12 ) );
    s.a[j] = i32( fx<16>( q0*T0 ).v ); s.b[j] = i32( fx<16>( (CFloat( 1 ) - q0)*T0 ).v );
  }
  return s;
}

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
#define CP_SSE
#include "config.hpp"
#include "config_mix2.hpp"
