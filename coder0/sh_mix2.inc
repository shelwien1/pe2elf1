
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
#if B2T
  float bfv() const { return bf.val; }
#else
  float bfv() const { return 0.0f; }
#endif

  void Init() { w.Init(CP::WX0); b.Init(0.0f); age = 0; GInit(); w.R = R0W; b.R = R0BB; XInit(); }
  void XInit() {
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
    r.wv = sqf( wread() );
#if MIXG&1
    float G = expf( gm.val );
#else
    const float G = 1.0f;
#endif
    r.d1 = ( z1 > -CP::ZM && z1 < CP::ZM ) ? G*r.wv : 0.0f;
    r.d2 = ( z2 > -CP::ZM && z2 < CP::ZM ) ? G*(1.0f - r.wv) : 0.0f;
    r.zw = r.wv*r.s1 + (1.0f-r.wv)*r.s2;
    r.G  = G;
    r.z  = G*r.zw + bread();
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
    float dz_dW   = pr.G * diff * w_1;
    float d2z_dW2 = pr.G * diff * w_2;
#if MIXG&1
    {   // z = G*zw + b, G = exp(gamma): dz/dgamma = d2z/dgamma2 = G*zw
      float zg = pr.G * pr.zw;
      if( PRG != 0.0f ) gm.Prior( 0.0f, PRG );
      gm.Update( ee * zg, e_o * zg, e_o * (c2 * (zg * zg) + zg), -CP::GB, CP::GB, 1.0f, CP::Config_G::stepMax, (AWMIX&4) ? AWF : 1.0f, 1.0f, (RGMIX&4) != 0 );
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
    w.Update( ee * dz_dW, e_o * dz_dW, e_o * (c2 * (dz_dW * dz_dW) + d2z_dW2), -CP::Wclip, CP::Wclip, 1.0f,
              CP::Config_W::stepMax * (1.0f + CP::AGAw * agd), (AWMIX&1) ? AWF : 1.0f, smw, (RGMIX&1) != 0 );

    // bias: dz/db = 1, d2z/db2 = 0
    b.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f,
              CP::Config_B::stepMax * (1.0f + CP::AGAb * agd), (AWMIX&2) ? AWF : 1.0f, smb, (RGMIX&2) != 0 );
#endif
#if B2T
    bf.Prior( 0.0f, B2L );
    bf.Update( ee, e_o, e_o * c2, -CP::Bclip, CP::Bclip, 1.0f, CP::Config_B::stepMax * (1.0f + CP::AGAb * agd), 1.0f, B2N );
#endif
    pav();
  }
};
