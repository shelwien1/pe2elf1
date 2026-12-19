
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
  };

  static float sqf( float x ) { return 1.0f/(1.0f+expf(-x)); }

  void Init() { w.Init(CP::WX0); b.Init(0.0f); age = 0; GInit(); }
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
    r.wv = sqf( w.val );
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? r.wv : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? 1.0f - r.wv : 0.0f;
    r.z  = r.wv*r.s1 + (1.0f-r.wv)*r.s2 + b.val;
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
  void Update( int bit, const Pred& pr, float ef ) {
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
    float diff = pr.s1 - pr.s2;
    float w_1  = pr.wv * (1.0f - pr.wv);
    float w_2  = w_1 * (1.0f - 2.0f * pr.wv);
    float dz_dW   = diff * w_1;
    float d2z_dW2 = diff * w_2;

    w.Update( ee * dz_dW, e_o * dz_dW, e_o * (c2 * (dz_dW * dz_dW) + d2z_dW2), -CP::Wclip, CP::Wclip, 1.0f,
              CP::Config_W::stepMax * (1.0f + CP::AGAw * agd) );

    // bias: dz/db = 1, d2z/db2 = 0
    b.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f,
              CP::Config_B::stepMax * (1.0f + CP::AGAb * agd) );
  }
};
