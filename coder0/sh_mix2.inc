// -------------------------------------------------------------
// sh_mix2.inc -- 2-input logistic mixer.
//
//   p = sq( G*(w*z1 + (1-w)*z2) + b ),   w = sq(W),   G = exp(gamma),
//   z = st(p) of the inputs
//
// One Mix2<CP> is one mixer context (IDX Index of sh_model-M0.idx).  It learns
// W (logit coordinate, box +-Wclip), the stretch-domain bias b (box +-Bclip)
// and the log gain gamma (MIXG, box +-GB), two ways:
//
// EKF 1 (default since 068r2c): an extended Kalman filter on theta = (W, b,
// gamma), covariance P (6 floats), J = dz/dtheta, h = the Fisher information
// in z of the blended objective:  P += diag(q), its diagonal capped at the
// prior P0;  theta += EKS*P*J*e/(1 + h*J'PJ);  P -= h*P*J*J'P/(1 + h*J'PJ);
// then the pseudo-observations b = 0 and gamma = 0 (precisions EKBP, EKGP).
// R2-RESULTS.md sec.0c.
//
// EKF 0, and the shared mixer tiers (MIXSH, MIXAGE): a ParamUpdater each --
// the diagonal Newton step of newton.inc's BinaryMixer (with a Nesterov
// look-ahead, NAGw/NAGb/NAGg), the same first and second derivative chain,
// here for two arbitrary probabilities instead of the two model trees.
//
// Like Counter, the cell holds model state only: Mix() returns what
// Update() needs in a Pred the caller keeps, and the table of cells is the
// Table() of the generated M0_T, indexed by the caller.
// -------------------------------------------------------------

template<class CP> struct Mix2 {
  static constexpr bool KF = EKF && !MIXSH;
  template<class cfg> using Param = typename std::conditional< KF, ParamVal, ParamUpdater<cfg> >::type;

  Param<typename CP::Config_W> w;    // logit of the weight of z1
  Param<typename CP::Config_B> b;    // stretch-domain bias
  Param<typename CP::Config_G> gm;   // log gain of the blended logit
  float P[6];                        // KF: covariance of (W, b, gamma): WW Wb Wg bb bg gg
  uint age;   // updates seen (saturating): the young-cell step schedule (A1)

  // What Mix() computes and Update() needs back: per-query state, kept by
  // the caller between the two calls
  struct Pred {
    float z;        // the mixed logit G*zw + b: what the next stage takes
    float p;        // sq(z), the mixed P(bit==0): the mixer's own prediction
    float s1, s2;   // the two inputs after the +-ZM clip
    float wv;       // sq(W), the weight of z1
    float d1, d2;   // dz/dz1, dz/dz2 (the A2 chain): G*wv and G*(1-wv), or 0 where the input clip binds
    float zw, G;    // the convex blend w*s1 + (1-w)*s2, the gain
  };

  void Init( float W0 = CP::WX0 ) {   // the shared tiers start at W0 = 0: no offset
    w.Init( W0 ); b.Init( 0.0f ); gm.Init( 0.0f ); age = 0;
    P[0] = CP::EKP0W; P[1] = P[2] = 0.0f; P[3] = CP::EKP0B; P[4] = 0.0f; P[5] = CP::EKP0G;
  }

  // the blend of two logits of P(bit==0) at weight logit W and log gain g;
  // the caller adds the bias (Out)
  static Pred Blend( float z1, float z2, float W, float g ) {
    Pred r;
    r.s1 = clamp( z1, -CP::ZM, CP::ZM );
    r.s2 = clamp( z2, -CP::ZM, CP::ZM );
    r.wv = sq( W );
    r.G  = MIXG ? expf( g ) : 1.0f;
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? r.G*r.wv : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? r.G*(1.0f - r.wv) : 0.0f;
    r.zw = r.wv*r.s1 + (1.0f-r.wv)*r.s2;
    return r;
  }
  static Pred& Out( Pred& r, float z ) { r.z = z; r.p = sq( z ); return r; }

  Pred Mix( float z1, float z2 ) const {
    Pred r = Blend( z1, z2, w.val, gm.val );
    return Out( r, r.G*r.zw + b.val );
  }

  // MIXSH, MIXAGE: additive shared tiers sh, sh2 (one cell per coarser context):
  // W and b are the sums, every part trained on the same gradient by its own updaters
  Pred MixS( float z1, float z2, const Mix2& sh, const Mix2* sh2 ) const {
    Pred r = Blend( z1, z2, w.val + sh.w.val + (sh2 ? sh2->w.val : 0.0f), gm.val );
    return Out( r, r.G*r.zw + b.val + sh.b.val + (sh2 ? sh2->b.val : 0.0f) );
  }

  // Logit-domain chain (see Counter::C_Update): with p = sq(z), the gradient
  // of -ln p w.r.t. a parameter t is e_o*dz/dt and the curvature term
  // e_o*((1-2p)*(dz/dt)^2 + d2z/dt2), e_o = sign*p_o, p_o = the other
  // symbol's probability; no reciprocal.
  // ef = A2 end-to-end error: dL_final/dz where z is this cell's mixed
  // logit, i.e. (p_final - [bit==0]) * dz_final/dz -- the same convention as
  // Counter::C_Update.  The gradient uses (1-E2E)*own + E2E*end-to-end
  // error; the updaters' curvature stays the mixer's own.  When the mixer's
  // output is the final prediction, ef = p - [bit==0] and the two coincide.
  struct Err { float e_o, ee, c2; };   // own error, descent error -dL/dz, 1-2p
  static Err Error( int bit, const Pred& pr, float ef ) {
    const float p_o = bit ? pr.p : (1.0f - pr.p), sign = bit ? -1.0f : 1.0f, e_o = sign * p_o;
    return Err{ e_o, (1.0f - CP::E2E) * e_o - CP::E2E * ef, 1.0f - 2.0f * pr.p };
  }
  // the Fisher information in z of the blended objective: own p(1-p), and the
  // final stage's hf = pf(1-pf)*(dzf/dz)^2 (< 0: none)
  static float Fisher( const Pred& pr, float hf ) {
    const float own = pr.p * (1.0f - pr.p);
    return hf < 0.0f ? own : own + CP::E2E * (hf - own);
  }
  // dz/dW = G*(s1-s2)*w(1-w)
  static float dW( const Pred& pr ) { return pr.G * (pr.s1 - pr.s2) * (pr.wv * (1.0f - pr.wv)); }

  // The Newton steps of W and b, and of the log gain (which only the cell
  // itself has, not the shared tiers).  A1: young-cell step schedule,
  // stepMax*(1 + AGA/(1 + age/B)); AGA = 0 is the plain limit bit for bit.
  void Newton( const Pred& pr, const Err& e, bool gain ) {
    const float agd = 1.0f / (1.0f + float(age) * CP::AGiB);
    if( age != ~0u ) age++;
    if( gain && MIXG ) {   // dz/dgamma = d2z/dgamma2 = G*zw
      const float zg = pr.G * pr.zw;
      gm.Update( e.ee * zg, e.e_o * zg, e.e_o * (e.c2 * (zg * zg) + zg), -CP::GB, CP::GB, 1.0f, CP::Config_G::stepMax );
    }
    // d2z/dW2 = G*(s1-s2)*w(1-w)(1-2w)
    const float w_2 = (pr.wv * (1.0f - pr.wv)) * (1.0f - 2.0f * pr.wv);
    const float dz_dW = dW( pr ), d2z_dW2 = pr.G * (pr.s1 - pr.s2) * w_2;
    w.Update( e.ee * dz_dW, e.e_o * dz_dW, e.e_o * (e.c2 * (dz_dW * dz_dW) + d2z_dW2), -CP::Wclip, CP::Wclip, 1.0f,
              CP::Config_W::stepMax * (1.0f + CP::AGAw * agd) );
    // bias: dz/db = 1, d2z/db2 = 0
    b.Update( e.ee, e.e_o, e.e_o * e.c2, -CP::Bclip, CP::Bclip, 1.0f,
              CP::Config_B::stepMax * (1.0f + CP::AGAb * agd) );
  }

  void UpdateS( int bit, const Pred& pr, float ef, Mix2& sh, Mix2* sh2 ) {
    const Err e = Error( bit, pr, ef );
    Newton( pr, e, true ); sh.Newton( pr, e, false );
    if( sh2 ) sh2->Newton( pr, e, false );
  }

  void Update( int bit, const Pred& pr, float ef, float hf = -1.0f ) {
    const Err e = Error( bit, pr, ef );
    if constexpr( KF ) Kalman( pr, e.ee, e.e_o, Fisher( pr, hf ) );
    else { b.Pull( CP::BPRI ); Newton( pr, e, true ); }
  }

  void Kalman( const Pred& pr, float ee, [[maybe_unused]] float e_o, float h ) {
    if( age != ~0u ) age++;
    const float J0 = dW( pr ), J1 = 1.0f, J2 = MIXG ? pr.G * pr.zw : 0.0f;
    if( MIXG ) GRAD_HOOK( ee*J2, e_o*J2, 0.0f );   // in the order of Newton()
    GRAD_HOOK( ee*J0, e_o*J0, 0.0f ); GRAD_HOOK( ee*J1, e_o*J1, 0.0f );
    P[0] = fminf( P[0] + CP::EKQW, CP::EKP0W ); P[3] = fminf( P[3] + CP::EKQB, CP::EKP0B ); P[5] = fminf( P[5] + CP::EKQG, CP::EKP0G );
    const float q0 = P[0]*J0 + P[1]*J1 + P[2]*J2;
    const float q1 = P[1]*J0 + P[3]*J1 + P[4]*J2;
    const float q2 = P[2]*J0 + P[4]*J1 + P[5]*J2;
    const float s  = J0*q0 + J1*q1 + J2*q2;
    const float k  = 1.0f / (1.0f + h * s);
    Move( q0, q1, q2, CP::EKS * ee * k );
    Down( q0, q1, q2, h * k );
    // pseudo-observations b = 0 and gamma = 0 with precision lam: the scalar
    // Kalman update on one coordinate, (c0, c1, c2) its column of P
    if( CP::EKBP != 0.0f ) Observe( P[1], P[3], P[4], P[3], b.val, CP::EKBP );
    if( CP::EKGP != 0.0f ) Observe( P[2], P[4], P[5], P[5], gm.val, CP::EKGP );
    P[0] = fmaxf( P[0], 1e-12f ); P[3] = fmaxf( P[3], 1e-12f ); P[5] = fmaxf( P[5], 1e-12f );
  }
  INLINE void Observe( float c0, float c1, float c2, float pii, float th, float lam ) {
    const float kk = 1.0f / (pii + 1.0f / lam);
    Move( c0, c1, c2, -(th * kk) );
    P[0] -= c0*c0*kk; P[1] -= c0*c1*kk; P[2] -= c0*c2*kk;   // Down()'s terms; its order of products rounds differently
    P[3] -= c1*c1*kk; P[4] -= c1*c2*kk; P[5] -= c2*c2*kk;
  }
  INLINE void Move( float d0, float d1, float d2, float sc ) {   // theta += sc*d, boxed
    w.val  = clamp( w.val  + d0 * sc, -CP::Wclip, CP::Wclip );
    b.val  = clamp( b.val  + d1 * sc, -CP::Bclip, CP::Bclip );
    gm.val = clamp( gm.val + d2 * sc, -CP::GB, CP::GB );
  }
  INLINE void Down( float q0, float q1, float q2, float hk ) {   // P -= hk*q*q'
    P[0] -= hk*q0*q0; P[1] -= hk*q0*q1; P[2] -= hk*q0*q2;
    P[3] -= hk*q1*q1; P[4] -= hk*q1*q2; P[5] -= hk*q2*q2;
  }
};
