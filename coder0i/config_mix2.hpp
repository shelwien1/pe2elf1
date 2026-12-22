// -------------------------------------------------------------
// config_mix2.hpp -- CP_M0, the parameter bundle of the mixer (mix2.inc), from
// the M0_* knobs.  See config.hpp for how the constants are formed.
// -------------------------------------------------------------

struct CP_M0 {
  static const CFloat W0;
  static const Fx<24> WBOX, BBOX, GBOX;     // boxes of W, b, gamma
  static const Fx<24> ZM;                   // clip of the inputs
  static const Fx<24> SEEDW;
  static const Fx<30> E2E;
  static const Fx<30> P0W, P0B, P0G;        // prior variances of W, b, gamma, also the caps
  static const Fx<30> QW, QB, QG;           // noise per event
  static const Fx<24> GAIN;
  static const Fx<30> LAMB, LAMG;           // precisions of the pseudo-observations b = 0, gamma = 0
};
#define KN(n) CFloat( int( M0_##n ) )
KCONST Fx<24> CP_M0::WBOX = fx<24>( KN(Wclip)/CFloat(256) );
KCONST Fx<24> CP_M0::BBOX = fx<24>( KN(Bclip)/CFloat(256) );
KCONST Fx<24> CP_M0::GBOX = fx<24>( min( KN(GBOX)/CFloat(256), CFloat(11,-2) ) );      // e^gamma < 16
KCONST Fx<24> CP_M0::ZM   = fx<24>( ln( (CFloat(1) - max( KN(Pmin)*CFloat(1,-31), CFloat(1,-24) ))/max( KN(Pmin)*CFloat(1,-31), CFloat(1,-24) ) ) );
KCONST CFloat CP_M0::W0   = clamp( KN(W0)/CFloat(SCALE), CFloat(1,-16), CFloat(1) - CFloat(1,-16) );
KCONST Fx<24> CP_M0::SEEDW = clip( fx<24>( ln( CP_M0::W0/(CFloat(1) - CP_M0::W0) ) ), CP_M0::WBOX );
KCONST Fx<30> CP_M0::E2E  = fx<30>( min( KN(E2E)/CFloat(256), CFloat(1) ) );
KCONST Fx<30> CP_M0::P0W  = fx<30>( min( KN(E0W)/CFloat(1024), CFloat(1) ) );
KCONST Fx<30> CP_M0::P0B  = fx<30>( min( KN(E0B)/CFloat(1024), CFloat(1) ) );
KCONST Fx<30> CP_M0::P0G  = fx<30>( min( KN(E0G)/CFloat(4096), CFloat(1) ) );
KCONST Fx<30> CP_M0::QW   = fx<30>( KN(EQW)/CFloat(1<<30) );
KCONST Fx<30> CP_M0::QB   = fx<30>( KN(EQB)/CFloat(1<<30) );
KCONST Fx<30> CP_M0::QG   = fx<30>( KN(EQG)/CFloat(1<<30) );
KCONST Fx<24> CP_M0::GAIN = fx<24>( min( KN(EKS)/CFloat(256), CFloat(8) ) );
KCONST Fx<30> CP_M0::LAMB = fx<30>( min( KN(EKBP)/CFloat(4096), CFloat(1) ) );
KCONST Fx<30> CP_M0::LAMG = fx<30>( min( KN(EKGP)/CFloat(4096), CFloat(1) ) );
#undef KN
