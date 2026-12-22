
// -------------------------------------------------------------
// sh_mix2.inc -- 2-input logistic mixer with Newton weight updates.
//
//   p = sq( w*z1 + (1-w)*z2 + b ),   w = sq(W),   z = st(p) of the inputs
//
// One Mix2<CP> is one mixer context (IDX Index of sh_model-M0.idx): W
// (logit coordinate, box +-Wclip) and the stretch-domain bias b (box
// +-Bclip) are ParamUpdater states -- the diagonal Newton step of
// newton.inc's BinaryMixer (with a Nesterov look-ahead, NAGw/NAGb), the
// same first and second derivative chain, here for two arbitrary
// probabilities instead of the two model trees.  Frozen (NW = 0, b = 0)
// it is a static stretch-domain blend; adaptive it learns the blend per
// context.
//
// EKF (default since 068r2c): the plain path learns theta = (W, b, gamma)
// with an extended Kalman filter per cell instead -- covariance P (6
// floats), J = dz/dtheta, h = the Fisher information of the blended
// objective in z (ECM):  P += diag(q), capped at the prior P0;
// theta += EKS*P*J*e/(1 + h*J'PJ);  P -= h*P*J*J'P/(1 + h*J'PJ); then the
// pseudo-observations b = 0, gamma = 0 (precisions EKBP, EKGP).  The
// ParamUpdaters keep only val; their D, R are unused.  R2-RESULTS.md sec.0c.
// MRF (default since 068r2g, sh_mixrow.inc) runs this filter over rows of
// 4 cells with one covariance; the cells then live in its row records.
//
// Like Counter, the cell holds model state only: Mix() returns what
// Update() needs in a Pred the caller keeps, and the table of cells is the
// Table() of the generated M0_T, indexed by the caller.
// -------------------------------------------------------------

template<class CP> struct Mix2 {
  ParamUpdater<typename CP::Config_W> w;   // logit of the weight of z1
  ParamUpdater<typename CP::Config_B> b;   // stretch-domain bias
#if MIXG
  ParamUpdater<typename CP::Config_G> gm;  // MIXG: log gain of the blended logit, box +-GB
#endif
#if SMD
  float lsw, lsb;   // SMD: log step multipliers of W and b (delta-bar-delta)
#endif
#if PAV
  float wa, ba;     // PAV: iterate averages of W (1) and b (2), what Mix() reads
#endif
#if MX2
  float rwb;        // MX2: EMA of the (W, b) cross curvature
#endif
#if B2T
  ParamUpdater<typename CP::Config_B> bf;   // B2T: a fast, leaky second bias (prior B2L toward 0)
#endif
#if EKF
  float P[6];       // EKF: covariance of (W, b, gamma): WW Wb Wg bb bg gg
#endif
#if MGT
  ParamUpdater<typename CP::Config_W> v;    // MGT: gate slope, W_eff = W + v*fg, fg = MGS*(|s1|-|s2|) in +-1
#endif
  uint age;   // updates seen (saturating): the young-cell step schedule (A1)

  // What Mix() computes and Update() needs back: per-query state, kept by
  // the caller between the two calls
  struct Pred {
    float z;        // the mixed logit w*s1 + (1-w)*s2 + b: what the next stage takes
    float p;        // sq(z), the mixed P(bit==0): the mixer's own prediction
    float s1, s2;   // the two inputs after the +-ZM clip
    float wv;       // sq(w.val), the weight of z1
    float d1, d2;   // dz/dz1, dz/dz2 (the A2 chain): wv and 1-wv, or 0 where the input clip binds
    float zw, G;    // MixS: the convex blend before the gain, the gain
    float jw, hw2;  // MIXL/MGT: dzw/dW_eff, d2zw/dW_eff2 (before the gain)
    float fg;       // MGT: the gate feature
    float m;        // EKF/EKM: the moderation factor of z
  };

  static float sqf( float x ) { return 1.0f/(1.0f+expf(-x)); }
#if B2T
  float bfv() const { return bf.val; }
#else
  float bfv() const { return 0.0f; }
#endif
#if MIXG
  float gm_val() const { return gm.val; }
#else
  float gm_val() const { return 0.0f; }
#endif

  void Init() { w.Init(CP::WX0); b.Init(0.0f); age = 0; GInit(); w.R = R0W; b.R = R0BB; XInit(); }
  void XInit() {
#if EKF
    P[0] = EKL ? ELA : CP::EKP0W; P[1] = P[2] = 0.0f; P[3] = CP::EKP0B; P[4] = 0.0f; P[5] = EKL ? ELA : CP::EKP0G;
 #if EKL
    w.val = CP::W0c; gm.val = 1.0f - CP::W0c;   // EKL: a1, a2 seeded at the convex blend w0, 1-w0
 #endif
#endif
#if MGT
    v.Init(0.0f);
#endif
#if B2T
    bf.Init(0.0f);
#endif
#if MX2
    rwb = 0.0f;
#endif
#if SMD
    lsw = lsb = 0.0f;
#endif
#if PAV
    wa = CP::WX0; ba = 0.0f;
#endif
  }
#if PAV
  float wread() const { return (PAV&1) ? wa : w.val; }
  float bread() const { return ((PAV&2) ? ba : b.val) + bfv(); }
  void pav() { wa += PAVA * (w.val - wa); ba += PAVA * (b.val - ba); }
#else
  float wread() const { return w.val; }
  float bread() const { return b.val + bfv(); }
  void pav() {}
#endif
  // SMD: sign agreement of the new descent gradient with the running D
  // (D ~ sum of past dL/dtheta): consistent -> longer steps, else shorter
  static float smd( float& ls, float gd, float D ) {
    float a = -gd * D;
#if SMDN
    ls += SMB * a / ( fabsf(gd) * fabsf(D) + 1e-12f );
#else
    ls += a > 0.0f ? SMB : a < 0.0f ? -SMB : 0.0f;
#endif
    ls = clamp( ls, -SML, SML );
    return expf( ls );
  }
  void Init0() { w.Init(0.0f); b.Init(0.0f); age = 0; GInit(); }
#if MIXG
  void GInit() { gm.Init(0.0f); }
#else
  void GInit() {}
#endif   // w = 0.5, b = 0: blends, shared tiers

  // z1, z2 = logits of P(bit==0) of the two inputs
  Pred Mix( float z1, float z2 ) const {
    Pred r;
    r.s1 = clamp( z1, -CP::ZM, CP::ZM );
    r.s2 = clamp( z2, -CP::ZM, CP::ZM );
#if EKF && EKL
    // EKL: free weights, z = a1*s1 + a2*s2 + b (a1 in w.val, a2 in gm.val)
    r.wv = 0.5f; r.zw = 0.0f; r.G = 1.0f; r.m = 1.0f;
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? w.val : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? gm.val : 0.0f;
    r.z  = w.val * r.s1 + gm.val * r.s2 + bread();
    r.p  = sqf( r.z );
    return r;
#endif
#if MGT
    r.fg = clamp( MGS * ( fabsf(r.s1) - fabsf(r.s2) ), -1.0f, 1.0f );
    r.wv = sqf( wread() + v.val * r.fg );
#else
    r.wv = sqf( wread() );
#endif
#if MIXG&1
    float G = expf( gm.val );
#else
    const float G = 1.0f;
#endif
#if MIXL || MGT
    {
      float u = r.wv * (1.0f - r.wv), diff = r.s1 - r.s2;
      float dw1 = 1.0f, dw2 = 1.0f;   // dzw/ds1 / w, dzw/ds2 / (1-w)
 #if MIXL
      // MIXL: zw = (1-a)*(w*s1 + (1-w)*s2) + a*st(w*p1 + (1-w)*p2), a = MLA:
      // the log-linear and the linear pool of the two inputs
      float p1 = sqf( r.s1 ), q1 = sqf( -r.s1 ), p2 = sqf( r.s2 ), q2 = sqf( -r.s2 );
      float pl = r.wv*p1 + (1.0f-r.wv)*p2, ql = r.wv*q1 + (1.0f-r.wv)*q2;
      float ih = 1.0f / (pl * ql), dp = p1 - p2;
      r.zw  = (1.0f-MLA) * (r.wv*r.s1 + (1.0f-r.wv)*r.s2) + MLA * ( logf(pl) - logf(ql) );
      r.jw  = ( (1.0f-MLA) * diff + MLA * dp * ih ) * u;
      r.hw2 = (1.0f-MLA) * diff * u * (1.0f - 2.0f*r.wv)
            + MLA * ( dp * u * (1.0f - 2.0f*r.wv) * ih - (dp*u) * (dp*u) * ih * ih * (ql - pl) );
      dw1 = (1.0f-MLA) + MLA * p1 * q1 * ih;
      dw2 = (1.0f-MLA) + MLA * p2 * q2 * ih;
 #else
      r.zw  = r.wv*r.s1 + (1.0f-r.wv)*r.s2;
      r.jw  = diff * u;
      r.hw2 = diff * u * (1.0f - 2.0f*r.wv);
 #endif
      float g1 = 0.0f, g2 = 0.0f;   // the gate's share of dzw/ds1, dzw/ds2
 #if MGT
      if( fabsf( MGS * ( fabsf(r.s1) - fabsf(r.s2) ) ) < 1.0f ) {
        g1 = r.jw * v.val * MGS * ( r.s1 >= 0.0f ? 1.0f : -1.0f );
        g2 = -r.jw * v.val * MGS * ( r.s2 >= 0.0f ? 1.0f : -1.0f );
      }
 #endif
      r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? G*( r.wv*dw1 + g1 ) : 0.0f;
      r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? G*( (1.0f - r.wv)*dw2 + g2 ) : 0.0f;
    }
#else
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? G*r.wv : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? G*(1.0f - r.wv) : 0.0f;
    r.zw = r.wv*r.s1 + (1.0f-r.wv)*r.s2;
#endif
    r.G  = G;
    r.z  = G*r.zw + bread();
#if EKF
    r.m = 1.0f;
    if( EKM != 0.0f ) {   // EKM: Bayesian moderation z/sqrt(1 + EKM*J'PJ) (EKM = pi/8: the probit approximation)
      float J0 = G * (r.s1 - r.s2) * r.wv * (1.0f - r.wv), J2 = (MIXG&1) ? G * r.zw : 0.0f;
      float s = J0*(P[0]*J0 + 2.0f*P[1] + 2.0f*P[2]*J2) + P[3] + 2.0f*P[4]*J2 + P[5]*J2*J2;
      r.m = 1.0f / sqrtf( 1.0f + EKM * fmaxf( s, 0.0f ) );
      r.z *= r.m; r.d1 *= r.m; r.d2 *= r.m;
    }
#endif
    r.p  = sqf( r.z );
    return r;
  }

  // MIXSH: an additive shared tier sh (one cell per coarser context):
  // W_eff = W + sh.W (and b_eff = b + sh.b with MIXSH_B), both parts trained
  // on the same gradient by their own updaters.
  Pred MixS( float z1, float z2, const Mix2& sh, const Mix2* sh2 = 0 ) const {
    Pred r;
    r.s1 = clamp( z1, -CP::ZM, CP::ZM );
    r.s2 = clamp( z2, -CP::ZM, CP::ZM );
    r.wv = sqf( w.val + sh.w.val + (sh2 ? sh2->w.val : 0.0f) );
    float G = 1.0f;
#if MIXG
    G = expf( ((MIXG&1) ? gm.val : 0.0f) + ((MIXG&2) ? sh.gm.val : 0.0f) );
#endif
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? G*r.wv : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? G*(1.0f - r.wv) : 0.0f;
    r.zw = r.wv*r.s1 + (1.0f-r.wv)*r.s2;
    r.G  = G;
    r.z  = G*r.zw + b.val + (MIXSH_B ? sh.b.val : 0.0f) + (sh2 && MIXSH_B ? sh2->b.val : 0.0f);
    r.p  = sqf( r.z );
    return r;
  }
  void UpdateS( int bit, const Pred& pr, float ef, Mix2& sh, Mix2* sh2 = 0 ) {
    float p_o  = bit ? pr.p : (1.0f - pr.p);
    float sign = bit ? -1.0f : 1.0f;
    float e_o  = sign * p_o;
    float ee   = (1.0f - CP::E2E) * e_o - CP::E2E * ef;
    float c2   = 1.0f - 2.0f * pr.p;
    float agd = 1.0f / (1.0f + float(age) * CP::AGiB);
    if( age != ~0u ) age++;
    float agds = 1.0f / (1.0f + float(sh.age) * CP::AGiB);
    if( sh.age != ~0u ) sh.age++;
    float diff = pr.s1 - pr.s2;
    float w_1  = pr.wv * (1.0f - pr.wv);
    float w_2  = w_1 * (1.0f - 2.0f * pr.wv);
    float dz_dW   = pr.G * diff * w_1;
    float d2z_dW2 = pr.G * diff * w_2;
    float gw = ee * dz_dW, rw = e_o * dz_dW, hw = e_o * (c2 * (dz_dW * dz_dW) + d2z_dW2);
#if MIXG
    {   // z = G*zw + b, G = exp(gamma): dz/dgamma = d2z/dgamma2 = G*zw
      float zg = pr.G * pr.zw;
      float gg = ee * zg, rg = e_o * zg, hg = e_o * (c2 * (zg * zg) + zg);
      if( MIXG&1 ) gm.Update( gg, rg, hg, -CP::GB, CP::GB, 1.0f, CP::Config_G::stepMax );
      if( MIXG&2 ) sh.gm.Update( gg, rg, hg, -CP::GB, CP::GB, 1.0f, CP::Config_G::stepMax );
    }
#endif
    w.Update( gw, rw, hw, -CP::Wclip, CP::Wclip, 1.0f, CP::Config_W::stepMax * (1.0f + CP::AGAw * agd) );
    sh.w.Update( gw, rw, hw, -CP::Wclip, CP::Wclip, 1.0f, CP::Config_W::stepMax * (1.0f + CP::AGAw * agds) );
    b.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f, CP::Config_B::stepMax * (1.0f + CP::AGAb * agd) );
    if( MIXSH_B ) sh.b.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f, CP::Config_B::stepMax * (1.0f + CP::AGAb * agds) );
    if( sh2 ) {
      float agd2 = 1.0f / (1.0f + float(sh2->age) * CP::AGiB);
      if( sh2->age != ~0u ) sh2->age++;
      sh2->w.Update( gw, rw, hw, -CP::Wclip, CP::Wclip, 1.0f, CP::Config_W::stepMax * (1.0f + CP::AGAw * agd2) );
      if( MIXSH_B ) sh2->b.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f, CP::Config_B::stepMax * (1.0f + CP::AGAb * agd2) );
    }
  }

  // ef = A2 end-to-end error: dL_final/dz where z is this cell's mixed
  // logit, i.e. (p_final - [bit==0]) * dz_final/dz -- the same convention as
  // Counter::C_Update.  The gradient uses (1-E2E)*own + E2E*end-to-end
  // error, the curvature stays the mixer's own.  When the mixer's output is
  // the final prediction, ef = p - [bit==0] and the two coincide.
  // hf: the final stage's Fisher in this logit, pf(1-pf)*(dzf/dz)^2 (ECM; < 0 = none)
  void Update( int bit, const Pred& pr, float ef, float hf = -1.0f ) {
    // logit-domain chain (see Counter::C_Update): with z = w*s1+(1-w)*s2+b
    // and p = sq(z), the gradient of -ln p w.r.t. a parameter t is
    // e_o*dz/dt and the curvature term e_o*((1-2p)*(dz/dt)^2 + d2z/dt2),
    // e_o = sign*p_o, p_o = the other symbol's probability; no reciprocal.
    float p_o  = bit ? pr.p : (1.0f - pr.p);
    float sign = bit ? -1.0f : 1.0f;
    float e_o  = sign * p_o;
    float ee   = (1.0f - CP::E2E) * e_o - CP::E2E * ef;   // the descent error, -dL/dz
    float c2   = 1.0f - 2.0f * pr.p;

    // A1: young-cell step schedule, stepMax*(1 + AGA/(1 + age/B)); AGA = 0
    // reproduces the plain limit bit for bit.
    float agd = 1.0f / (1.0f + float(age) * CP::AGiB);
    if( age != ~0u ) age++;

    // weight: z = w*s1 + (1-w)*s2 + b, w = sq(W): dz/dW = (s1-s2) w(1-w),
    // d2z/dW2 = (s1-s2) w(1-w)(1-2w)
#if MIXL || MGT
    float dz_dW   = pr.G * pr.jw;
    float d2z_dW2 = pr.G * pr.hw2;
#else
    float diff = pr.s1 - pr.s2;
    float w_1  = pr.wv * (1.0f - pr.wv);
    float w_2  = w_1 * (1.0f - 2.0f * pr.wv);
    float dz_dW   = pr.G * diff * w_1;
    float d2z_dW2 = pr.G * diff * w_2;
#endif
    // E2EW/B/G: per-parameter E2E (< 0: CP::E2E)
    const float e2w = E2EW >= 0.0f ? E2EW : CP::E2E, e2b = E2EB >= 0.0f ? E2EB : CP::E2E, e2g = E2EG >= 0.0f ? E2EG : CP::E2E;
    const float eW = E2EW >= 0.0f ? (1.0f - e2w) * e_o - e2w * ef : ee;
    const float eB = E2EB >= 0.0f ? (1.0f - e2b) * e_o - e2b * ef : ee;
    const float eG = E2EG >= 0.0f ? (1.0f - e2g) * e_o - e2g * ef : ee;
    // ECM: the Gauss-Newton curvature of the blended objective,
    // F = (1-lam)*p(1-p) + lam*hf, lam = ECL (< 0: the parameter's E2E);
    // 1: own curvature + (F - p(1-p))*J^2; 2: F*J^2 + clipped residual e_o*d2z
    const float hown = pr.p * (1.0f - pr.p);
    auto cv = [&]( int m, float J, float d2, float e2, float& gr, float& hc, float& xr ) {
      gr = e_o * J; hc = e_o * (c2 * (J * J) + d2); xr = 0.0f;
      if( ECM == 0 || !(ECP & m) || hf < 0.0f ) return;
      float lam = ECL >= 0.0f ? ECL : e2;
      float F = hown + lam * (hf - hown);
      if( ECM == 1 ) xr = (F - hown) * (J * J);
      else { gr = sqrtf( fmaxf( F, 0.0f ) ) * J; hc = e_o * d2; }
    };
    // BXM: age-scheduled boxes, box*(BXY + (1+BXK-BXY)*a/(a+BXT)), on W 1, b 2, gain 4
    const float bxs = BXM ? BXY + (1.0f + BXK - BXY) * float(age) / (float(age) + BXT) : 1.0f;
    const float WB = (BXM&1) ? CP::Wclip * bxs : CP::Wclip, BB = (BXM&2) ? CP::Bclip * bxs : CP::Bclip, GBx = (BXM&4) ? CP::GB * bxs : CP::GB;
#if EKF
    {   // EKF: extended Kalman filter on theta = (W, b, gamma), J = dz/dtheta,
        // process noise diag(EKQ*), P diag capped at the prior EKP0*;
        // theta += P J e/(1 + h J'PJ), P -= h P J J'P/(1 + h J'PJ), h = p(1-p)
#if EKL
      const float J0 = pr.s1, J1 = 1.0f, J2 = pr.s2;
      const float p0w = ELA, p0g = ELA, qw = ELQ, qg = ELQ;
#else
      const float J0 = dz_dW * pr.m, J1 = pr.m;
 #if MIXG&1
      const float J2 = pr.G * pr.zw * pr.m;
 #else
      const float J2 = 0.0f;
 #endif
      const float p0w = CP::EKP0W, p0g = CP::EKP0G, qw = CP::EKQW, qg = CP::EKQG;
 #if MIXG&1
      GRAD_HOOK( ee*J2, e_o*J2, 0.0f );   // in the order of the ParamUpdaters below
 #endif
      GRAD_HOOK( ee*J0, e_o*J0, 0.0f ); GRAD_HOOK( ee*J1, e_o*J1, 0.0f );
#endif
      if( EFG != 0.0f ) {   // exponential forgetting, P *= 1 + EFG while the diagonal stays under the prior
        const float f = 1.0f + EFG;
        if( P[0]*f <= p0w && P[3]*f <= CP::EKP0B && P[5]*f <= p0g ) for( int i=0; i<6; i++ ) P[i] *= f;
      }
      P[0] = fminf( P[0] + qw, p0w ); P[3] = fminf( P[3] + CP::EKQB, CP::EKP0B ); P[5] = fminf( P[5] + qg, p0g );
      float q0 = P[0]*J0 + P[1]*J1 + P[2]*J2;
      float q1 = P[1]*J0 + P[3]*J1 + P[4]*J2;
      float q2 = P[2]*J0 + P[4]*J1 + P[5]*J2;
      float s  = J0*q0 + J1*q1 + J2*q2;
      float h  = hown;
      if( ECM && hf >= 0.0f ) h = hown + (ECL >= 0.0f ? ECL : CP::E2E) * (hf - hown);
      h *= EKH;   // EKH: tempered likelihood (information per event scaled)
      float k  = 1.0f / (1.0f + h * s);
      float ek = CP::EKS * ee * k, hk = h * k;
#if EKL
      w.val = clamp( w.val + q0 * ek, ALO, AHI );
      b.val = clamp( b.val + q1 * ek, -BB, BB );
      gm.val = clamp( gm.val + q2 * ek, ALO, AHI );
#else
      w.val = clamp( w.val + q0 * ek, -WB, WB );
      b.val = clamp( b.val + q1 * ek, -BB, BB );
 #if MIXG&1
      gm.val = clamp( gm.val + q2 * ek, -GBx, GBx );
 #endif
#endif
      P[0] -= hk*q0*q0; P[1] -= hk*q0*q1; P[2] -= hk*q0*q2;
      P[3] -= hk*q1*q1; P[4] -= hk*q1*q2; P[5] -= hk*q2*q2;
      // pseudo-observations theta_i = th0 with precision lam (W toward WX0,
      // b and gamma toward 0): the scalar Kalman update on one coordinate
      auto pobs = [&]( int i, float th0, float lam ) {
        static const int ix[3][3] = { {0,1,2}, {1,3,4}, {2,4,5} };
        float c0 = P[ix[i][0]], c1 = P[ix[i][1]], c2b = P[ix[i][2]];
        float th = i==0 ? w.val : i==1 ? b.val : gm_val();
        float kk = 1.0f / (P[ix[i][i]] + 1.0f / lam), bv = (th - th0) * kk;
        w.val = clamp( w.val - c0 * bv, -WB, WB );
        b.val = clamp( b.val - c1 * bv, -BB, BB );
 #if MIXG&1
        gm.val = clamp( gm.val - c2b * bv, -GBx, GBx );
 #endif
        P[0] -= c0*c0*kk; P[1] -= c0*c1*kk; P[2] -= c0*c2b*kk;
        P[3] -= c1*c1*kk; P[4] -= c1*c2b*kk; P[5] -= c2b*c2b*kk;
      };
      if( CP::EKBP != 0.0f ) pobs( 1, 0.0f, CP::EKBP );
      if( CP::EKWP != 0.0f ) pobs( 0, CP::WX0, CP::EKWP );
 #if MIXG&1
      if( CP::EKGP != 0.0f ) pobs( 2, 0.0f, CP::EKGP );
 #endif
      if( EKD ) P[1] = P[2] = P[4] = 0.0f;   // EKD: diagonal filter (diagnostic)
      P[0] = fmaxf( P[0], 1e-12f ); P[3] = fmaxf( P[3], 1e-12f ); P[5] = fmaxf( P[5], 1e-12f );
      return;
    }
#endif
    float grW, hcW, xrW, grB, hcB, xrB;
    cv( 1, dz_dW, d2z_dW2, e2w, grW, hcW, xrW );
    cv( 2, 1.0f, 0.0f, e2b, grB, hcB, xrB );
#if MIXG&1
    {   // z = G*zw + b, G = exp(gamma): dz/dgamma = d2z/dgamma2 = G*zw
      float zg = pr.G * pr.zw;
      float grG, hcG, xrG;
      cv( 4, zg, zg, e2g, grG, hcG, xrG );
      if( PRG != 0.0f ) gm.Prior( 0.0f, PRG );
      gm.Update( eG * zg, grG, hcG, -GBx, GBx, 1.0f, CP::Config_G::stepMax, (AWMIX&4) ? AWF : 1.0f, 1.0f, (RGMIX&4) != 0, -1.0f, xrG );
    }
#endif
#if MGT
    {   // W_eff = W + v*fg: dz/dv = fg*dz/dW, d2z/dv2 = fg^2*d2z/dW2
      float Jv = pr.fg * dz_dW, grV, hcV, xrV;
      cv( 1, Jv, pr.fg * pr.fg * d2z_dW2, e2w, grV, hcV, xrV );
      v.Update( eW * Jv, grV, hcV, -MGB, MGB, 1.0f, CP::Config_W::stepMax * (1.0f + CP::AGAw * agd), 1.0f, 1.0f, false, -1.0f, xrV );
    }
#endif

    if( PRW != 0.0f ) w.Prior( CP::WX0, PRW );
    if( PRBB != 0.0f ) b.Prior( 0.0f, PRBB );
    if( CP::BPRI != 0.0f ) b.Prior( 0.0f, CP::BPRI );
    if( SBL != 0.0f ) b.SoftBox( -SBW, SBW, SBL );
    float smw = 1.0f, smb = 1.0f;
#if SMD
    if( SMD&1 ) smw = smd( lsw, ee * dz_dW, w.D );
    if( SMD&2 ) smb = smd( lsb, ee, b.D );
#endif
#if MX2
    {   // MX2: joint (W, b) Newton step, the two diagonal sums plus an EMA of
        // the cross term, own error: (e_o dz/dW)(e_o) - XHB * e_o*c2*dz/dW
      float dpw = w.Accum( ee * dz_dW, e_o * dz_dW, e_o * (c2 * (dz_dW * dz_dW) + d2z_dW2), 1.0f, (RGMIX&1) != 0 );
      float dpb = b.Accum( ee, e_o, e_o * c2, 1.0f, (RGMIX&2) != 0 );
      rwb = rwb * XMB + XWB * ( (e_o * dz_dW) * e_o - XHB * e_o * c2 * dz_dW );
      float Dw = CP::Config_W::NAG ? w.D * CP::Config_W::momentum_D - dpw : w.D;
      float Db = CP::Config_B::NAG ? b.D * CP::Config_B::momentum_D - dpb : b.D;
      float bw = CP::Config_W::NW * Dw, bb = CP::Config_B::NW * Db;
      float a_w = w.Denom(), a_b = b.Denom(), cc = rwb;
      float det = a_w * a_b - cc * cc;
      float s_w, s_b;
      if( det > MXDET * a_w * a_b ) {
        float idet = 1.0f / det;
        s_w = (bw * a_b - cc * bb) * idet;
        s_b = (a_w * bb - cc * bw) * idet;
      } else { s_w = bw / a_w; s_b = bb / a_b; }
      w.Apply( s_w, -CP::Wclip, CP::Wclip, CP::Config_W::stepMax * (1.0f + CP::AGAw * agd), (AWMIX&1) ? AWF : 1.0f, smw );
      b.Apply( s_b, -CP::Bclip, CP::Bclip, CP::Config_B::stepMax * (1.0f + CP::AGAb * agd), (AWMIX&2) ? AWF : 1.0f, smb );
    }
#else
    w.Update( eW * dz_dW, grW, hcW, -WB, WB, 1.0f,
              CP::Config_W::stepMax * (1.0f + CP::AGAw * agd), (AWMIX&1) ? AWF : 1.0f, smw, (RGMIX&1) != 0, -1.0f, xrW );

    // bias: dz/db = 1, d2z/db2 = 0
    b.Update( eB, grB, hcB, -BB, BB, 1.0f,
              CP::Config_B::stepMax * (1.0f + CP::AGAb * agd), (AWMIX&2) ? AWF : 1.0f, smb, (RGMIX&2) != 0, -1.0f, xrB );
#endif
#if B2T
    bf.Prior( 0.0f, B2L );
    bf.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f, CP::Config_B::stepMax * (1.0f + CP::AGAb * agd), 1.0f, B2N );
#endif
    pav();
  }
};
