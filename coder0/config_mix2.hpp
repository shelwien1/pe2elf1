
// -------------------------------------------------------------
// config_mix2.hpp -- parameter bundle for Mix2<CP> (sh_mix2.inc) and
// MixN<CP,N> (sh_mixN.inc).
//
//   #define CP_NAME CP_M0     // bundle struct to define
//   #define CP_PFX  M0_       // prefix of the IDX constants (M0_W0, ...)
//   #define CP_BLEND 1           // a tier blend (B0, B1): no gain, no Kalman filter
//   #include "config_mix2.hpp"
//
// Config_W / Config_B / Config_G are ParamUpdater configs with the scalings of
// newton.inc (F_W_M1_F = 1 - I_W_M1/(SCALE<<9), ...) plus the Nesterov
// switch NAG; the rest are the mixer's seeds and boxes.  Constant expressions
// in the shipping build, runtime reads of the patchable knobs in the tuning
// build.
// -------------------------------------------------------------

#define CP_CAT2(a,b) a##b
#define CP_CAT(a,b)  CP_CAT2(a,b)
#define CPX(n)       CP_CAT(CP_PFX, n)

struct CP_NAME {
  def_Config(Config_W)
  def_Config(Config_B)
  static const float Wclip, Bclip, Pmin;
  // the |logit| bound of the inputs: the [Pmin, 1-Pmin] clip in the stretch domain
  static const float ZM;
  // A1 young-cell step schedule: stepMax*(1 + AGAx/(1 + age*AGiB)) on W (AGAw)
  // and b (AGAb); AGiB = 1/B with B = AGB/16 updates.
  static const float AGAw, AGAb, AGiB;
  // A2 end-to-end objective: the W and b gradients use (1-E2E)*own error +
  // E2E*final error chained to the mixer's logit (the curvature stays own)
  static const float E2E;
#ifdef CP_BLEND
  static constexpr float XW = 1.0f;   // MixN (N > 2): weight of the Gershgorin cross-curvature bound
  static const float FULL;            // the tiers train on (FULL + (1-FULL)*their blend weight) x the final error
#else
  // the seed of the weight logit: W0 kept inside (0,1), stretched, clipped to
  // the W box (the tiers of a blend start at equal weights, MixN::Init0)
  static const float W0, W0c, WX0;
  def_Config(Config_G)
  static const float GB;     // box of the log gain
  static const float BPRI;   // EKF 0: L2 pull of b toward 0 per event
  // EKF: prior variances of W, b, gamma (also the caps); process noise per
  // event; gain scale; precisions of the pseudo-observations b = 0, gamma = 0
  static const float EKP0W, EKP0B, EKP0G, EKQW, EKQB, EKQG, EKS, EKBP, EKGP;
#endif
};

#define set  const float CP_NAME::Config_W::
set momentum_D = 1.0f - float(CPX(M1w)) / (SCALE<<9);
set momentum_R = 1.0f - float(CPX(M2w)) / (SCALE<<11);
set NW         = float(CPX(NWw)) / (SCALE<<9);
set inc        = fmaxf( float(CPX(INCw)) / (SCALE<<11), 1.0f/(SCALE<<11) );   // never 0: R+inc divides
set stepMax    = float(CPX(STEPw)) / (SCALE<<8);
set grad2_clip = float(CPX(G2w)) / (1<<5);
set D_clip     = float(CPX(DCw)) / (1<<4);
set R_clip     = float(CPX(RCw)) / (1<<4);
set R0         = 0.0f;
#undef set
const int CP_NAME::Config_W::NAG = CPX(NAGw);

#define set  const float CP_NAME::Config_B::
set momentum_D = 1.0f - float(CPX(M1b)) / (SCALE<<9);
set momentum_R = 1.0f - float(CPX(M2b)) / (SCALE<<11);
set NW         = float(CPX(NWb)) / (SCALE<<9);
set inc        = fmaxf( float(CPX(INCb)) / (SCALE<<11), 1.0f/(SCALE<<11) );
set stepMax    = float(CPX(STEPb)) / (SCALE<<8);
set grad2_clip = float(CPX(G2b)) / (1<<5);
set D_clip     = float(CPX(DCb)) / (1<<4);
set R_clip     = float(CPX(RCb)) / (1<<4);
set R0         = 0.0f;
#undef set
const int CP_NAME::Config_B::NAG = CPX(NAGb);

#ifdef CP_BLEND
const float CP_NAME::FULL = clamp( float(CPX(FULL))/256, 0.0f, 1.0f );
#else
#define set  const float CP_NAME::Config_G::
set momentum_D = 1.0f - float(CPX(M1g)) / (SCALE<<9);
set momentum_R = 1.0f - float(CPX(M2g)) / (SCALE<<11);
set NW         = float(CPX(NWg)) / (SCALE<<9);
set inc        = fmaxf( float(CPX(INCg)) / (SCALE<<11), 1.0f/(SCALE<<11) );
set stepMax    = float(CPX(STEPg)) / (SCALE<<8);
set grad2_clip = float(CPX(G2g)) / (1<<5);
set D_clip     = float(CPX(DCg)) / (1<<4);
set R_clip     = float(CPX(RCg)) / (1<<4);
set R0         = 0.0f;
#undef set
const int CP_NAME::Config_G::NAG = CPX(NAGg);
const float CP_NAME::GB    = float(CPX(GBOX)) / 256;
const float CP_NAME::BPRI  = float(CPX(BPRI))/1024;
const float CP_NAME::EKP0W = float(CPX(E0W)) / 1024;
const float CP_NAME::EKP0B = float(CPX(E0B)) / 1024;
const float CP_NAME::EKP0G = float(CPX(E0G)) / 4096;
const float CP_NAME::EKQW  = float(CPX(EQW)) / float(1<<30);
const float CP_NAME::EKQB  = float(CPX(EQB)) / float(1<<30);
const float CP_NAME::EKQG  = float(CPX(EQG)) / float(1<<30);
const float CP_NAME::EKS   = float(CPX(EKS)) / 256;
const float CP_NAME::EKBP  = float(CPX(EKBP)) / 4096;
const float CP_NAME::EKGP  = float(CPX(EKGP)) / 4096;
#endif

const float CP_NAME::Wclip = float(CPX(Wclip)) / (1<<8);
const float CP_NAME::Bclip = float(CPX(Bclip)) / (1<<8);
const float CP_NAME::Pmin  = fmaxf( float(CPX(Pmin)) / (float(SCALE) * 65536.0f), 1.0f/(1<<24) );   // never 0: st() would be infinite
const float CP_NAME::ZM    = rt_logf( (1.0f - CP_NAME::Pmin) / CP_NAME::Pmin );
#ifndef CP_BLEND
const float CP_NAME::W0    = float(CPX(W0)) / SCALE;
const float CP_NAME::W0c   = clamp( CP_NAME::W0, 1.0f/65536, 1.0f-1.0f/65536 );
const float CP_NAME::WX0   = clip( rt_logf( CP_NAME::W0c/(1.0f-CP_NAME::W0c) ), CP_NAME::Wclip );
#endif
const float CP_NAME::AGAw  = float(CPX(AGAw)) / 256;
const float CP_NAME::AGAb  = float(CPX(AGAb)) / 256;
const float CP_NAME::AGiB  = 16.0f / float(CPX(AGB) < 1 ? 1 : CPX(AGB));   // never divides by 0
const float CP_NAME::E2E   = clamp( float(CPX(E2E))/256, 0.0f, 1.0f );

#undef CPX
#undef CP_CAT
#undef CP_CAT2
#undef CP_NAME
#undef CP_PFX
#undef CP_BLEND
