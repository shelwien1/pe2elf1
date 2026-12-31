// -------------------------------------------------------------
// config.hpp -- parameter bundle of Counter<CP>, from the IDX integers.
//
//   #define CP_NAME  CP_C0     // the bundle to define
//   #define CP_PFX   C0_       // prefix of its IDX constants (C0_wr, ...)
//   #define CP_LEARN NEWTON    // who learns mw and K: NEWTON (C0), KALMAN (C1),
//                              // EXTERN: K belongs to a KnotFilter (S0, S2)
//   #define CP_SSE  1          // also the knobs of an SSE of one input (S0), or 2 (S2)
//   #include "config.hpp"
//
// Same knobs and scales as coder0/config.hpp; here each constant ends in the
// fixed-point format the loop uses (fx<F>).  The shipping build folds them, the
// tuning build computes them at start-up in the order below, with the same
// result: it is all integer arithmetic.  The clamps keep every constant inside
// the bounds that counter.inc relies on, whatever a tuner writes into a knob.
// -------------------------------------------------------------

#define CP_CAT2(a,b) a##b
#define CP_CAT(a,b)  CP_CAT2(a,b)
#define CPX(n)       CP_CAT(CP_PFX, n)
#define KN(n)        CFloat( int( CPX(n) ) )
#define LOGMIN       (CFloat( 1, -24 ))        // the floor of what goes through a log

struct CP_NAME {
  static constexpr int LEARN = CP_LEARN;
  static constexpr bool WW = CP_LEARN != EXTERN;   // second-order traces: worth nothing in the SSE's knots
  static const Newton U, V;
  static const AgeTab LIMU, LIMV;              // step limits by age
#if CP_LEARN != KALMAN
  static const Newton X; static const AgeTab LIMX;
#endif
#if CP_LEARN == NEWTON
  static const Newton Y; static const AgeTab LIMY;
#elif CP_LEARN == KALMAN
  static const Fx<28> P0X, P0Y, QX, QY;        // prior variances = caps; noise per event
  static const Fx<24> GAIN;
#endif
  static const Fx<30> MWMIN, MWSPAN, MWP0;     // mw = MWMIN + MWSPAN*squash( x )
  static const CFloat W0, W1, K0, M0, S0, VLN;
  static const Fx<24> UVLO, UVHI, VBOX, XLO, XHI, YLO, YHI;
  static const Fx<24> SEEDU, SEEDV, SEEDX, SEEDY;
#if CP_LEARN != EXTERN
  static const Fx<24> STMIN;                   // K does not learn where |stretch( P )| is below
#endif
  static const Fx<20> SEEDRU; static const Fx<16> SEEDRV;
  static const Fx<30> E2E, E2EUV;              // share of the end-to-end error: x and y; u and v
  static const Fx<30> DETMIN, KEEPUV, LEAK1;   // LEAK: decay of the traces beyond that of the counts
#if CP_LEARN != EXTERN
  static const Fx<30> LEAK2;
#endif
  static const Fx<24> CROSS, CROSSH;           // R_uv: weight, and that of h_uu - h_vv in it
  static const Fx<20> CLIPH;
#ifdef CP_SSE
  static const int    NB;                      // knots per row
 #if CP_SSE == 1
  enum { KMAX = NB_MAX };
  static const Axis   AX;
 #else
  enum { KMAX = NB2_MAX };
  static const Axis   AXA, AXB;                // the inputs a and b: NB = AXA.nb*AXB.nb
  static const Fx<30> E2EK, GSKIP;             // the filter's share of the end-to-end error; the least share that is updated
 #endif
  static const Fx<24> ZMAX;                    // clip of a knot's logit
  static const Fx<30> GMIN;                    // floor of an event's weight
  static const Seeds<KMAX> SEEDS;              // n0, n1 of a fresh knot
  static const Fx<30> P0K, QK; static const Fx<24> GAINK; static const CFloat RHOK;   // the filter of the ln K (sse.inc)
#else
  static const Fx<16> SEEDN0, SEEDN1;
#endif
};

#define CP_AXIS(a,M1,M2,NW,INC,G2,G3,G4,DMAX) \
  KCONST Newton CP_NAME::a = { \
    fx<30>( CFloat(1) - KN(M1)/CFloat(1<<23) ), fx<30>( CFloat(1) - KN(M2)/CFloat(1<<23) ), \
    fx<30>( min( KN(NW)/CFloat(1<<23), CFloat(1) ) ), fx<24>( max( KN(INC), CFloat(1) )/CFloat(1<<23) ), \
    fx<20>( KN(G2)/CFloat(32) ), fx<24>( min( KN(G3), CFloat(DMAX) ) ), fx<24>( KN(G4) ) };
CP_AXIS( U, M1_u, M2_u, NWu, RUinc, G2_u, G3_u, G4_u, 256 )
CP_AXIS( V, M1_v, M2_v, NWv, RVinc, G2_v, G3_v, G4_v, 256 )
#if CP_LEARN != KALMAN
CP_AXIS( X, M1_m, M2_m, NWm, MWinc, G2_m, G3_m, G4_m, 127 )
#endif
#if CP_LEARN == NEWTON
CP_AXIS( Y, M1_k, M2_k, NWk, RKinc, G2_k, G3_k, G4_k, 127 )
#elif CP_LEARN == KALMAN
KCONST Fx<28> CP_NAME::P0X = fx<28>( clamp( KN(EP0M)/CFloat(65536), CFloat(1,-20), CFloat(2) ) );
KCONST Fx<28> CP_NAME::P0Y = fx<28>( clamp( KN(EP0K)/CFloat(65536), CFloat(1,-20), CFloat(2) ) );
KCONST Fx<28> CP_NAME::QX  = fx<28>( KN(EQM)/CFloat(1<<30) );
KCONST Fx<28> CP_NAME::QY  = fx<28>( KN(EQK)/CFloat(1<<30) );
KCONST Fx<24> CP_NAME::GAIN = fx<24>( min( KN(EKSC)/CFloat(256), CFloat(8) ) );
#endif

// step limits: stepMax*(1 + AGA/(1 + age*16/AGB))
#define CP_LIM(name,STEP,AGA_,AGB_) \
  KCONST AgeTab CP_NAME::name = age_tab( KN(STEP)/CFloat(1<<23), KN(AGA_)/CFloat(256), CFloat(16)/max( KN(AGB_), CFloat(1) ) );
CP_LIM( LIMU, uStep, AGAu, AGBuv )
CP_LIM( LIMV, vStep, AGAv, AGBuv )
#if CP_LEARN != KALMAN
CP_LIM( LIMX, mwStep, AGAm, AGB )
#endif
#if CP_LEARN == NEWTON
CP_LIM( LIMY, kStep, AGAk, AGB )
#endif

#define KF(n)  KCONST CFloat CP_NAME::n =
#define K24(n) KCONST Fx<24> CP_NAME::n = fx<24>
#define K30(n) KCONST Fx<30> CP_NAME::n = fx<30>
K30( MWMIN )( KN(mwMin)/CFloat(1<<18) );
K30( MWSPAN )( max( (KN(mwMax) - KN(mwMin))/CFloat(1<<18), CFloat(1,-12) ) );
K30( MWP0 )( KN(mwP0)/CFloat(SCALE) );
// the decay rates of the two counts, seeds: wr and wr1b + wr1 (sign in its low bit)
KF( W0 ) clamp( KN(wr)/CFloat(SCALE), LOGMIN, CFloat(1) );
KF( W1 ) clamp( CFloat( CPX(wr1b) + sbit0( CPX(wr1) ) )/CFloat(SCALE), LOGMIN, CFloat(1) );
KF( K0 ) max( KN(K)/CFloat(SCALE), LOGMIN );
KF( M0 ) KN(mw)/CFloat(SCALE);
KF( S0 ) clamp( (CP_NAME::M0 - KN(mwMin)/CFloat(1<<18)) / max( (KN(mwMax) - KN(mwMin))/CFloat(1<<18), CFloat(1,-12) ), CFloat(1,-12), CFloat(1) - CFloat(1,-12) );
KF( VLN ) ln( max( KN(vMax)/CFloat(1<<23), LOGMIN ) ) - ln( max( KN(vMin)/CFloat(1<<18), LOGMIN ) );
K24( UVLO )( ln( max( KN(uMin)/CFloat(1<<18), LOGMIN ) ) );
K24( UVHI )( ln( clamp( KN(uMax)/CFloat(1<<23), LOGMIN, CFloat(1) ) ) );
K24( VBOX )( CP_NAME::VLN * KN(UVH)/CFloat(2048) );
K24( XLO )( (KN(mwXlo) - CFloat(8192))/CFloat(1024) );
K24( XHI )( (KN(mwXhi) - CFloat(8192))/CFloat(1024) );
K24( YLO )( ln( max( KN(kMin)/CFloat(1<<23), LOGMIN ) ) );
K24( YHI )( ln( clamp( KN(kMax)/CFloat(1<<13), LOGMIN, CFloat(4) ) ) );   // K <= 4: counter.inc's bounds
#if CP_LEARN != EXTERN
K24( STMIN )( KN(stP_min)/CFloat(SCALE) );
#endif
K24( SEEDU )( (ln( CP_NAME::W0 ) + ln( CP_NAME::W1 ))/CFloat(2) );
K24( SEEDV )( (ln( CP_NAME::W0 ) - ln( CP_NAME::W1 ))/CFloat(2) );
K24( SEEDX )( ln( CP_NAME::S0/(CFloat(1) - CP_NAME::S0) ) );
K24( SEEDY )( ln( CP_NAME::K0 ) );
KCONST Fx<20> CP_NAME::SEEDRU = fx<20>( KN(R0_u)/CFloat(256) );
KCONST Fx<16> CP_NAME::SEEDRV = fx<16>( KN(R0_v)/CFloat(256) );
K30( E2E   )( min( KN(E2E)/CFloat(256), CFloat(2) ) );
K30( E2EUV )( min( KN(E2Euv)/CFloat(256), CFloat(2) ) );
K30( DETMIN )( KN(UVDET)/CFloat(1024) );
K30( KEEPUV )( CFloat(1) - KN(M2_x)/CFloat(1<<23) );
K30( LEAK1 )( min( KN(leak1)/CFloat(SCALE), CFloat(1) ) );
#if CP_LEARN != EXTERN
K30( LEAK2 )( min( KN(leak2)/CFloat(SCALE), CFloat(1) ) );
#endif
K24( CROSS )( KN(CXW)/CFloat(1024) );
K24( CROSSH )( (KN(XHW) - CFloat(1024))/CFloat(1024) );
KCONST Fx<20> CP_NAME::CLIPH = fx<20>( KN(XHC)/CFloat(32) );

#ifdef CP_SSE
#define CP_SEED CP_NAME::K0, CP_NAME::M0, KN(mwP0)/CFloat(SCALE), clamp( KN(T0)/CFloat(256), CFloat(1), CFloat(4096) )
#if CP_SSE == 1
KCONST Axis CP_NAME::AX = make_axis( axis_nb( CPX(NB), int( NB_MAX ) ), axis_lim( CPX(LIM) ) );
KCONST int CP_NAME::NB = CP_NAME::AX.nb;
KCONST Seeds<NB_MAX> CP_NAME::SEEDS = knot_seeds( CP_NAME::NB, axis_lim( CPX(LIM) ), CP_SEED );
#else
KCONST Axis CP_NAME::AXA = make_axis( axis_nb( CPX(NBa), int( NBA_MAX ) ), axis_lim( CPX(LIMa) ) );
KCONST Axis CP_NAME::AXB = make_axis( axis_nb( CPX(NBb), int( NBA_MAX ) ), axis_lim( CPX(LIMb) ) );
KCONST int CP_NAME::NB = CP_NAME::AXA.nb * CP_NAME::AXB.nb;
KCONST Seeds<NB2_MAX> CP_NAME::SEEDS = knot_seeds2( CP_NAME::AXA.nb, CP_NAME::AXB.nb, axis_lim( CPX(LIMa) ), axis_lim( CPX(LIMb) ), KN(VA)/CFloat(1024), KN(VB)/CFloat(1024), CP_SEED );
K30( E2EK )( min( KN(RKE)/CFloat(256), CFloat(1) ) );
K30( GSKIP )( KN(GSKIP)/CFloat(256) );
#endif
#undef CP_SEED
K24( ZMAX )( ln( CFloat(65535) ) );
K30( GMIN )( min( KN(UPMIN)/CFloat(256), CFloat(1) ) );
K30( P0K )( clamp( KN(RK0)/CFloat(65536), CFloat(1,-20), CFloat(1,-4) ) );
K30( QK )( KN(RKQ)/CFloat(1<<30) );
K24( GAINK )( min( KN(RKS)/CFloat(256), CFloat(16) ) );
#if CP_SSE == 1
KF( RHOK ) min( KN(RGR)/CFloat(256), CFloat(1) );
#else
KF( RHOK ) CFloat( 0 );      // one row per filter
#endif
#else
// at least 1/4 each: n0 + n1 >= 1/2 is what keeps 1/n below 2
KCONST Fx<16> CP_NAME::SEEDN0 = fx<16>( max( KN(P0)*CFloat(2)/CFloat(SCALE), CFloat(1,-2) ) );
KCONST Fx<16> CP_NAME::SEEDN1 = fx<16>( max( CFloat( CPX(P0) + sbit0( CPX(P1) ) )*CFloat(2)/CFloat(SCALE), CFloat(1,-2) ) );
#endif

#undef CP_AXIS
#undef CP_LIM
#undef KF
#undef K24
#undef K30
#undef KN
#undef LOGMIN
#undef CPX
#undef CP_CAT
#undef CP_CAT2
#undef CP_NAME
#undef CP_PFX
#undef CP_LEARN
#undef CP_SSE
