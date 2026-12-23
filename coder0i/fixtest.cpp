// -------------------------------------------------------------
// fixtest.cpp -- checks coder0i's functions and constants against long double.
// Not part of the coder; the only file here with floating point.
//
//   ./ft.sh
//
// 1. squash, stretch, exp, inv, quot of fixmath.inc, ln and exp of
//    constfloat.inc: the largest error over their range against a limit.
// 2. every constant of the five parameter bundles, the age tables and the knots'
//    seeds: the bundles are compiled a second time (namespace ref) with a long
//    double in place of CFloat; the two may differ by a few units in the last
//    place, stated per format.
// Exit status 1 if a limit is exceeded.
// -------------------------------------------------------------

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <bit>
#define INLINE   __attribute__((always_inline))
#define NOINLINE __attribute__((noinline))
typedef unsigned char byte; typedef unsigned short word; typedef unsigned int uint; typedef uint32_t u32;
typedef long double ld;
static const int SCALElog = 15, SCALE = 1<<SCALElog;

#include "fixmath.inc"
#include "sh_mapping.inc"
#include "MOD/sh_model-C0_p.inc"
#include "MOD/sh_model-C1_p.inc"
#include "MOD/sh_model-S0_p.inc"
#include "MOD/sh_model-M0_p.inc"
#include "MOD/sh_model-S2_p.inc"
#define USE_SSE2 1
enum { NB_MAX = 16, NBA_MAX = 8, NB2_MAX = 64 };
#define KCONST const

#include "constfloat.inc"
#include "counter.inc"
#include "bundles.inc"

// the same with a long double instead of CFloat
namespace ref {
struct CFloat {
  ld v;
  constexpr CFloat( i64 x, int e = 0 ) : v( ldexpl( ld( x ), e ) ) {}
  constexpr CFloat( int x ) : v( x ) {}
  constexpr explicit CFloat( ld x ) : v( x ) {}
  friend CFloat operator*( CFloat a, CFloat b ) { return CFloat( a.v*b.v ); }
  friend CFloat operator/( CFloat a, CFloat b ) { return CFloat( a.v/b.v ); }
  friend CFloat operator+( CFloat a, CFloat b ) { return CFloat( a.v+b.v ); }
  friend CFloat operator-( CFloat a, CFloat b ) { return CFloat( a.v-b.v ); }
  CFloat operator-() const { return CFloat( -v ); }
  friend bool operator<( CFloat a, CFloat b ) { return a.v < b.v; }
};
static CFloat min( CFloat a, CFloat b ) { return b < a ? b : a; }
static CFloat max( CFloat a, CFloat b ) { return a < b ? b : a; }
static CFloat clamp( CFloat x, CFloat lo, CFloat hi ) { return min( max( x, lo ), hi ); }
template<int F> static Fx<F> fx( CFloat x ) { return Fx<F>::raw( i64( floorl( ldexpl( x.v, F ) + 0.5L ) ) ); }
static CFloat ln( CFloat x ) { return CFloat( logl( x.v ) ); }
static CFloat exp( CFloat x ) { return CFloat( expl( x.v ) ); }
#include "counter.inc"
#include "bundles.inc"
}

static int bad = 0, checked = 0;
static void limit( const char* what, ld err, ld lim ) {
  printf( "%-34s largest error %9.3Lg  limit %8.3Lg%s\n", what, err, lim, err > lim ? "  FAILED" : "" ); bad += err > lim;
}
static i64 worst = 0; static char worst_name[64];
static void same( const char* n, i64 a, i64 b, i64 tol ) {
  const i64 d = a > b ? a-b : b-a; checked++;
  if( d > worst ) worst = d, snprintf( worst_name, sizeof(worst_name), "%s", n );
  if( d > tol ) printf( "%s: %lld, long double %lld  FAILED\n", n, (long long)a, (long long)b ), bad++;
}
// a constant may differ by 2 units of its format, or by 2^-29 of its value
template<int F> static void cmp( const char* n, Fx<F> a, Fx<F> b ) { same( n, a.v, b.v, 2 + ((b.v < 0 ? -b.v : b.v) >> 29) ); }
static void cmp( const char* n, const AgeTab& a, const ref::AgeTab& b ) { for( int i=0; i<AGES; i++ ) same( n, a.a[i], b.a[i], 2 ); }
static void cmp( const char* n, const Axis& a, const ref::Axis& b ) { same( n, a.nb, b.nb, 0 ); cmp( n, a.lim, b.lim ); cmp( n, a.scale, b.scale ); }
static void cmp( const char* n, const Newton& a, const ref::Newton& b ) {
  cmp( n, a.keepD, b.keepD ); cmp( n, a.keepR, b.keepR ); cmp( n, a.rate, b.rate ); cmp( n, a.floor, b.floor );
  cmp( n, a.clip2, b.clip2 ); cmp( n, a.capD, b.capD ); cmp( n, a.capR, b.capR );
}
#define C(x) cmp( #x, x, ref::x )
#define CELL(B) C( B::U ); C( B::V ); C( B::LIMU ); C( B::LIMV ); C( B::MWMIN ); C( B::MWSPAN ); C( B::MWP0 ); \
  C( B::UVLO ); C( B::UVHI ); C( B::VBOX ); C( B::XLO ); C( B::XHI ); C( B::YLO ); C( B::YHI ); C( B::SEEDU ); C( B::SEEDV ); C( B::SEEDX ); \
  C( B::SEEDY ); C( B::SEEDRU ); C( B::SEEDRV ); C( B::E2E ); C( B::E2EUV ); C( B::DETMIN ); C( B::KEEPUV ); C( B::LEAK1 ); C( B::CROSS ); \
  C( B::CROSSH ); C( B::CLIPH );
#define KNOTS(B) C( B::X ); C( B::LIMX ); C( B::ZMAX ); C( B::GMIN ); C( B::P0K ); C( B::QK ); C( B::GAINK ); \
  cmp( #B "::RHOK", fx<30>( B::RHOK ), ref::fx<30>( ref::B::RHOK ) ); \
  for( int j=0; j<B::NB; j++ ) { same( #B "::SEEDS.a", B::SEEDS.a[j], ref::B::SEEDS.a[j], 2 ); same( #B "::SEEDS.b", B::SEEDS.b[j], ref::B::SEEDS.b[j], 2 ); }

int main() {
  // functions
  const ld q30 = ldexpl( 1, 30 ), q24 = ldexpl( 1, 24 );
  ld e = 0;
  for( i64 x = -(i64(24) << 24); x <= i64(24) << 24; x += 9973 ) e = fmaxl( e, fabsl( squash( Fx<24>::raw( x ) ).v/q30 - 1/(1+expl( -x/q24 )) ) );
  limit( "squash( x ), absolute", e, 1.7e-4L );                  // a step of the table: 1/4 / 1575.7 = 1.59e-4
  e = 0; ld e1 = 0;
  for( i64 p = 1 << 14; p <= (1 << 30) - (1 << 14); p += 7919 ) {
    const ld d = fabsl( stretch( Fx<30>::raw( p ) ).v/q24 - logl( p/(q30-p) ) );
    e = fmaxl( e, d*(p/q30)*(1-p/q30) ); if( p > 1 << 20 && p < (1 << 30) - (1 << 20) ) e1 = fmaxl( e1, d );
  }
  limit( "stretch( p ) * p(1-p)", e, 1.8e-4L );                  // the same step
  limit( "stretch( p ), 0.001 < p < 0.999", e1, 2e-2L );
  e = 0; for( i64 x = -(i64(20) << 24); x < (i64(1) << 24)*2; x += 9973 ) { const ld y = expl( x/q24 ); e = fmaxl( e, fabsl( exp<24>( Fx<24>::raw( x ) ).v/q24 - y )/fmaxl( y, 1 ) ); }
  limit( "exp( x ) in Q24, x < 2", e, 1e-6L );
  e = 0; for( i64 x = -(i64(12) << 24); x <= 0; x += 9973 ) { const ld y = expl( x/q24 ); e = fmaxl( e, (fabsl( exp<30>( Fx<24>::raw( x ) ).v/q30 - y ) - 1/q30)/y ); }
  limit( "exp( x ) in Q30, x < 0, relative", e, 1e-6L );
  e = 0; for( i64 x = 1; x < i64(1) << 40; x += 1 + x/997 ) e = fmaxl( e, fabsl( ld( fx<24>( ln( CFloat( x, -20 ) ) ).v )/q24 - logl( ldexpl( x, -20 ) ) ) );
  limit( "CFloat ln( x ), units of Q24", e*q24, 1.5L );
  e = 0; for( i64 x = -(i64(30) << 24); x <= i64(30) << 24; x += 99991 ) { const CFloat y = exp( CFloat( x, -24 ) ); e = fmaxl( e, fabsl( ldexpl( y.m, y.e )/expl( x/q24 ) - 1 ) ); }
  limit( "CFloat exp( x ), relative", e, 1.5e-8L );                // 2^-26
  e = 0; for( i64 x = 1 << 15; x < i64(1) << 32; x += 1 + x/997 ) e = fmaxl( e, fabsl( inv<30>( Fx<16>::raw( x ) ).v - ldexpl( 1, 46 )/x ) );
  limit( "inv( n ), units of Q30", e, 1 );
  e = 0; for( i64 b = 1; b < i64(1) << 44; b += 1 + b/97 ) for( i64 a = 1; a < b; a += 1 + a/3 ) {
    const ld t = ldexpl( ld( a )/b, 24 ); e = fmaxl( e, fabsl( quot<24>( Fx<24>::raw( a ), Fx<24>::raw( b ) ).v - t ) ); same( "quot, odd", quot<24>( Fx<24>::raw( -a ), Fx<24>::raw( b ) ).v, -quot<24>( Fx<24>::raw( a ), Fx<24>::raw( b ) ).v, 0 ); }
  limit( "quot( a, b ), units of Q24", e, 1.01L );
  checked = 0;

  // constants
  CELL( CP_C0 ) CELL( CP_C1 ) CELL( CP_S0 ) CELL( CP_S2 ) KNOTS( CP_S0 ) KNOTS( CP_S2 )
  C( CP_S0::AX ); C( CP_S2::AXA ); C( CP_S2::AXB ); C( CP_S2::E2EK ); C( CP_S2::GSKIP );
  C( CP_C0::X ); C( CP_C0::Y ); C( CP_C0::LIMX ); C( CP_C0::LIMY ); C( CP_C0::LEAK2 ); C( CP_C0::STMIN ); C( CP_C0::SEEDN0 ); C( CP_C0::SEEDN1 );
  C( CP_C1::P0X ); C( CP_C1::P0Y ); C( CP_C1::QX ); C( CP_C1::QY ); C( CP_C1::GAIN ); C( CP_C1::LEAK2 ); C( CP_C1::STMIN ); C( CP_C1::SEEDN0 ); C( CP_C1::SEEDN1 );
  C( CP_M0::WBOX ); C( CP_M0::BBOX ); C( CP_M0::GBOX ); C( CP_M0::ZM ); C( CP_M0::SEEDW ); C( CP_M0::E2E ); C( CP_M0::P0W ); C( CP_M0::P0B ); C( CP_M0::P0G );
  C( CP_M0::QW ); C( CP_M0::QB ); C( CP_M0::QG ); C( CP_M0::GAIN ); C( CP_M0::LAMB ); C( CP_M0::LAMG );
  for( int k : { C0_ZRAG, C1_ZRAG, M0_ZRAG } ) cmp( "damp_tab", damp_tab( k ), ref::damp_tab( k ) );
  printf( "%i constants, largest difference %lld units (%s)\n%s\n", checked, (long long)worst, worst ? worst_name : "-", bad ? "FAILED" : "OK" );
  return bad != 0;
}
