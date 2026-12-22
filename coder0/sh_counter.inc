
// Real-Time Recurrent Learning traces of {n0, n1} w.r.t. wr0/wr1, plus the
// UV2X2 cross-curvature EMA.  Carried by every cell: wr, mw and K adapt in
// both components.  w[i][j] = d n_i / d wr_j and ww[i][j] the second
// derivative: eight floats laid out as one AVX register, since their
// recursion (C_Update, step 4) is the same multiply-subtract on every lane.
struct RTRLState {
  float w[2][2];    // [n0|n1][wr0|wr1]
  float ww[2][2];
  float R_uv;       // 2.1: EMA of the rotated (u,v) cross curvature (+1 float)
#if UVHX >= 2
  float m[2];       // UVH 2: d2 n_i / d wr0 d wr1, the cross trace of the exact u/v Hessian
#endif
};


#ifdef CDIAG
// -DCDIAG: per bundle (C0 C1 S0) and age bucket (0, 1-3, 4-31, 32-1023, 1024+):
// E[J^2], E[|step|] of u, v, x, y and E[h], E[g]; printed at exit
struct CDiagAcc {
  double n[3][5], j2[3][5][4], st[3][5][4], h[3][5], gw[3][5];
  ~CDiagAcc() {
    const char* nm[3] = { "C0", "C1", "S0" };
    for( int b=0; b<3; b++ ) for( int a=0; a<5; a++ ) if( n[b][a] > 0 ) {
      double c = n[b][a];
      fprintf( stderr, "%s age%d n %.0f | J2 u %.3g v %.3g x %.3g y %.3g | step u %.3g v %.3g x %.3g y %.3g | h %.3g g %.3g\n", nm[b], a, c,
        j2[b][a][0]/c, j2[b][a][1]/c, j2[b][a][2]/c, j2[b][a][3]/c, st[b][a][0]/c, st[b][a][1]/c, st[b][a][2]/c, st[b][a][3]/c, h[b][a]/c, gw[b][a]/c );
    }
  }
};
static CDiagAcc cdiag;
#endif

// CEKF (068r2d): per bundle, the cell's (u, v, mw logit, ln K) -- or the
// subset CEKFP -- can be learned by an extended Kalman filter in place of
// the Newton steps (C_Update, before 2.1); its covariance takes the slots
// those steps leave unused.  Default: C1's mw and ln K.  R2-RESULTS.md sec.0d.

// Counter<CP>: one adaptive binary probability cell.  CP is a parameter
// bundle made by config.hpp (CP_C0 for the order-1 model, CP_S0 for the SSE
// cells): it carries the four ParamUpdater configs and every derived
// constant the counter reads.  wr (as u/v), mw and K all adapt, and the A2
// end-to-end term is always in the gradient.
template<class CP> struct Counter {
  typedef typename CP::Config_U  Config_U;
  typedef typename CP::Config_V  Config_V;
  typedef typename CP::Config_MW Config_MW;
  typedef typename CP::Config_K  Config_K;

  // Real-Time Recurrent Learning helper states for the counts; first, so
  // that the eight traces sit at the cell's 32-byte boundary
  RTRLState rt;

  float n[2];   // the counts of bit 0 and bit 1
  // Updates this cell has seen (saturating).  Drives the young-cell step
  // schedule (A1): stepMax_eff = stepMax*(1 + AGA/(1 + age/B)) on the mw/K
  // steps and on the u/v ray clip, so a fresh cell may move faster than a
  // settled one.  It lives in what used to be the pK slot: the cell's own
  // prediction is now passed back into C_Update() by the caller (which has
  // it from PredictF() anyway), so the cell stays 96 B.
  uint  age;


  // Context-adaptive parameters logic encapsulating both wr limits
  // UVROT: wr0_state tracks u = (ln wr0 + ln wr1)/2,
  //        wr1_state tracks v = (ln wr0 - ln wr1)/2
  ParamUpdater<Config_U>  wr0_state;
  ParamUpdater<Config_V>  wr1_state;
  ParamUpdater<Config_MW> mw_state;
  ParamUpdater<Config_K>  k_state;
#if CEKF && CEKFX
  float Pk[10];   // CEKFX: the covariance in its own slots (screening layout, +40 B)
#endif

  // What PredictF() computes and C_Update() needs back.  The caller keeps it
  // between the two calls (per-query state), so nothing is stored in the
  // cell and nothing is recomputed: q0, the prior mix, its stretch, the
  // sigmoid of the mw coordinate and exp(K) each cost a division and/or a
  // transcendental, and C_Update used to redo all of them.
  struct Pred {
    float pK;      // P(bit==0), the cell's prediction
    float z;       // its logit K*st(p_mix): pK = sq(z); the stages pass logits on
    float q0;      // n0/(n0+n1)
    float inv_n;   // 1/(n0+n1)
    float p_mix;   // q0 mixed with the prior mwP0 at weight mw
    float stP;     // st(p_mix)
    float mws;     // sigma(mw_state.val); unused when mw is fixed
    float K;       // exp(k_state.val), or the fixed K
  };

  // CSH: an additive shared tier of the output-shaping parameters, one per
  // coarser context: mw_x = cell + shared, ln K = cell + shared (clamped to
  // the cell's boxes), both trained on the same gradient by their own
  // updaters.  sh = 0: the plain cell.
  struct Shared {
    ParamUpdater<Config_MW> mw;
    ParamUpdater<Config_K>  k;
    ParamUpdater<Config_U>  u;
    ParamUpdater<Config_V>  v;
    uint age;
    void Init() { mw.Init(0.0f); k.Init(0.0f); u.Init(0.0f); v.Init(0.0f); u.R = 0.0f; v.R = 0.0f; age = 0; }
  };

  static float st( const float p_ ) {
    float p = p_ * 0.999998f + 0.000001f;
    return ::st_schraudolph(p);   // the bit-difference stretch of schrau.inc, no division
  }

  static float sq( const float x ) {
    //return 1.0f/(1.0f+expf(-x));
    return ::sq_schraudolph(x);
  }

  // Init with explicit counts; SSE cells start at their bucket's probability.
  void InitN( float a, float b ) {
    n[0] = a;
    n[1] = b;
    if( n[0]+n[1]==0.0f ) {
      n[0] = iSCALE; 
      n[1] = iSCALE;
    }
    age = 0;


    wr0_state.Init(CP::UV_U0);
    wr1_state.Init(CP::UV_V0);
    mw_state.Init(CP::MWX0);
    k_state.Init(CP::KY0);

    for( int i=0; i<2; i++ ) for( int j=0; j<2; j++ ) { rt.w[i][j] = 0.0f; rt.ww[i][j] = 0.0f; }
    rt.R_uv = 0.0f;
#if UVHX >= 2
    rt.m[0] = rt.m[1] = 0.0f;
#endif
    if( R0MASK & CP::BIT ) { k_state.R = R0K; mw_state.R = R0M; }
#if CEKF
    if( CEKF & CP::BIT ) {
      const float P[10] = { CP::EKP0U, 0.0f, 0.0f, 0.0f, CP::EKP0V, 0.0f, 0.0f, CP::EKP0M, 0.0f, CP::EKP0K };
      ekf_put( P );
    }
#endif
  } 

  void Init() {
    InitN( CP::F0_P0, CP::F0_P1 );
  }

#if CEKF
 #if CEKFX
  float& Pk_( int i ) { return Pk[i]; }
  float  Pk_( int i ) const { return Pk[i]; }
 #else
  float& Pk_( int i ) { static float d; return d; }
  float  Pk_( int i ) const { return 0.0f; }
 #endif
  // CEKF: the 4x4 covariance of (u, v, x, y) lives in the slots that the
  // Newton updater and the second-order traces leave unused under it:
  // rt.ww (4 floats) and the D, R of u, v and mw (6); upper triangle
  // uu uv ux uy vv vx vy xx xy yy
  void ekf_get( float* P ) const {
    if( CEKFX ) { for( int i=0; i<10; i++ ) P[i] = Pk_(i); return; }
    if( !(CEKFP & 1) ) {   // mw and/or K only: their 2x2 block in the D, R of mw and K
      for( int i=0; i<10; i++ ) P[i] = 0.0f;
      P[7] = mw_state.D; P[8] = mw_state.R; P[9] = k_state.D; return;
    }
    P[0] = rt.ww[0][0]; P[1] = rt.ww[0][1]; P[2] = rt.ww[1][0]; P[3] = rt.ww[1][1];
    P[4] = wr0_state.D; P[5] = wr0_state.R; P[6] = wr1_state.D; P[7] = wr1_state.R; P[8] = mw_state.D; P[9] = mw_state.R;
  }
  void ekf_put( const float* P ) {
    if( CEKFX ) { for( int i=0; i<10; i++ ) Pk_(i) = P[i]; return; }
    if( !(CEKFP & 1) ) { mw_state.D = P[7]; mw_state.R = P[8]; k_state.D = P[9]; return; }
    rt.ww[0][0] = P[0]; rt.ww[0][1] = P[1]; rt.ww[1][0] = P[2]; rt.ww[1][1] = P[3];
    wr0_state.D = P[4]; wr0_state.R = P[5]; wr1_state.D = P[6]; wr1_state.R = P[7]; mw_state.D = P[8]; mw_state.R = P[9];
  }
#endif

  // Current logistic scale
  float cur_K() const { return expf(k_state.val); }

  // The prediction (P(bit==0) in .pK) and its intermediates; the caller
  // keeps the struct for C_Update()
  Pred PredictF( const Shared* sh = 0 ) const {
    Pred r;
    float mwx = mw_state.val, ky = k_state.val;
    if( sh ) {
      if( CSH&2 ) mwx = clamp( mwx + sh->mw.val, CP::MWXLO, CP::MWXHI );
      if( CSH&1 ) ky  = clamp( ky + sh->k.val, CP::KYLO, CP::KYHI );
    }
    r.mws = sq(mwx);
    const float cur_mw = Config_MW::minVal + CP::MWspan * r.mws;
    r.K = expf(ky);

    // additive pseudo-counts PC0/PC1 (a prior that never decays; 0 = off)
    float n_sum = (n[0] + CP::PC0) + (n[1] + CP::PC1) + 1e-8f;
    r.inv_n = 1.0f / n_sum;
    r.q0    = (n[0] + CP::PC0) * r.inv_n;
    r.p_mix = r.q0 * (1.0f - cur_mw) + CP::mwP0 * cur_mw;
    r.stP   = st(r.p_mix);
    r.z     = r.K * r.stP;
    r.pK    = sq(r.z);
    return r;
  }

  // pr = this cell's PredictF() for the bit being coded.
  // g = weight of this observation, 1 = a full event (bit-identical to the
  // unweighted update).  A fractional event scales the loss by g, and in the
  // count recursion every wr becomes wr*g and every injected count g, so
  // the RTRL traces stay the exact derivatives of the weighted recursion.
  // ef = A2 end-to-end error: dL_final/dz where z = st(pK) is this cell's
  // logit output, i.e. (p_final - [bit==0]) * dz_final/dz.  The cell's own
  // error is e = pK - [bit==0]; the gradient uses (1-E2E)*e + E2E*ef, the
  // curvature stays the cell's own.  E2E = 0 ignores ef (bit-identical).
  void C_Update( const int bit, const Pred& pr, const float g = 1.0f, const float ef = 0.0f, Shared* sh = 0 ) {
    const float pK = pr.pK;
    float sign = 1.0f - float(bit + bit); 

    // A1: young-cell step schedule, per axis: stepMax*(1 + AGA*agd),
    // agd = 1/(1 + age/B), B = AGB for mw and K and AGBuv for the u/v ray
    // clip.  AGA = 0 reproduces the plain limit bit for bit.
    float agd   = 1.0f / (1.0f + float(age) * CP::AGiB);
    float agduv = 1.0f / (1.0f + float(age) * CP::AGiBuv);
    if( age != ~0u ) age++;
    float agds = 1.0f;
    if( sh ) { agds = 1.0f / (1.0f + float(sh->age) * CP::AGiB); if( sh->age != ~0u ) sh->age++; }

    // Logit-domain chain.  z = K*st(p_mix) and pK = sq(z), so the loss
    // gradient w.r.t. z is pK - [bit==0] = -e_o with e_o = sign*p_o, p_o the
    // probability of the symbol that did not occur.  For a parameter t with
    // z' = dz/dt and z'' = d2z/dt2, the two terms ParamUpdater takes are
    //   g  = -dL/dt         = e_o*z'                    (was dpK/dt / p_t)
    //   hc = d2pK/dt2 / p_t = e_o*((1-2pK)*z'^2 + z'')
    // -- the p_t of the probability-domain form cancels, so no reciprocal
    // is needed and a surprise (p_t -> 0) inflates nothing: p_o <= 1.
    // A2 blends the cell's error with the final coder's in the gradient,
    // ee = (1-E2E)*e_o - E2E*ef; the curvature stays the cell's own.
    // (Where pK has saturated to exactly 1.0f, |z| > 16.6, the old chain's
    // pK*(1-pK) was 0 and the cell saw no gradient; here e_o*z' is the true
    // one.  Making that case a no-event changed nothing on the corpus.)
    const float p_o = bit ? pK : 1.0f - pK;
    const float e_o = sign * p_o;
#ifdef CDIAG
    const uint age0 = age - 1;
    const float th0[4] = { wr0_state.val, wr1_state.val, mw_state.val, k_state.val };
#endif
    const float ee   = (1.0f - CP::E2E)   * e_o - CP::E2E   * ef;   // mw and K
    const float eeuv = (1.0f - CP::E2Euv) * e_o - CP::E2Euv * ef;   // the u/v axes
    const float c2 = 1.0f - 2.0f * pK;

    // the pre-step wr pair, wr0 = exp(u+v) and wr1 = exp(u-v) (a local: it is
    // what the previous update's post-step pair was, recomputed rather than
    // kept in the cell)
    float cur_wr[2];
    const float shu = (sh && (CSH&4)) ? sh->u.val : 0.0f, shv = (sh && (CSH&4)) ? sh->v.val : 0.0f;
    cur_wr[0] = expf(clamp(wr0_state.val + shu + wr1_state.val + shv, CP::UVLO, CP::UVHI));
    cur_wr[1] = expf(clamp(wr0_state.val + shu - wr1_state.val - shv, CP::UVLO, CP::MISSHI));

    // from PredictF(): sigma(mw), mw, K, q0 and the prior mix
    const float mws = pr.mws;
    const float cur_mw = Config_MW::minVal + CP::MWspan * mws;
    const float curr_K = pr.K;

    const float q0 = pr.q0;
    const float p_mix = pr.p_mix;

    // st'(P) = c/(P(1-P)), st''(P) = c^2 (2P-1)/(P(1-P))^2 with c = 0.999998:
    // one reciprocal instead of 1/P and 1/(1-P)
    float P_adj = p_mix * 0.999998f + 0.000001f;
    float ipq = 1.0f / (P_adj * (1.0f - P_adj));
    float d_st_dP = 0.999998f * ipq;
    float d2_st_dP2 = (0.999998f * 0.999998f) * (2.0f * P_adj - 1.0f) * (ipq * ipq);

    // z = K*st(p_mix): its derivatives w.r.t. p_mix
    float dz_dpmix = curr_K * d_st_dP;
    float d2z_dpmix2 = curr_K * d2_st_dP2;

    // --- 1. Update WR0 and WR1 parameters based on current derivatives ---
    float dpmix_dq0 = (1.0f - cur_mw);
    float dz_dq0 = dz_dpmix * dpmix_dq0;
    float d2z_dq02 = d2z_dpmix2 * (dpmix_dq0 * dpmix_dq0);

    const float inv_n_sum = pr.inv_n;   // 1/n_sum from PredictF()
    float inv_n_sum2 = inv_n_sum * inv_n_sum;
    float inv_n_sum3 = inv_n_sum2 * inv_n_sum;

    // q0 = (n0+PC0)/(n0+n1+PC0+PC1): the same derivative forms in the
    // shifted counts (the traces dn/dwr are unchanged by a constant shift)
    const float n0p = n[0] + CP::PC0, n1p = n[1] + CP::PC1;
    float dq0_dn0 = n1p * inv_n_sum2;
    float dq0_dn1 = -n0p * inv_n_sum2;

    float d2q0_dn02 = -2.0f * n1p * inv_n_sum3;
    float d2q0_dn12 =  2.0f * n0p * inv_n_sum3;
    float cross = (n0p - n1p) * inv_n_sum3;

    // Chain to the two wr parameters through the traces, then LOGWR: to
    // log coordinates u_j = ln(wr_j), dz/du = dz/dwr * wr and d2z/du2 =
    // d2z/dwr2 * wr^2 + dz/dwr * wr.  The same expression per lane j.
    float dz_dwr[2], d2z_dwr[2];
    for( int j=0; j<2; j++ ) {
      float dq0_dwr  = dq0_dn0 * rt.w[0][j] + dq0_dn1 * rt.w[1][j];
      float d2q0_dwr = d2q0_dn02 * (rt.w[0][j]*rt.w[0][j]) + d2q0_dn12 * (rt.w[1][j]*rt.w[1][j]) + 2.0f * cross * rt.w[0][j] * rt.w[1][j] 
                     + dq0_dn0 * rt.ww[0][j] + dq0_dn1 * rt.ww[1][j];
      float dz  = dz_dq0 * dq0_dwr;
      float d2z = d2z_dq02 * (dq0_dwr * dq0_dwr) + dz_dq0 * d2q0_dwr;
      d2z_dwr[j] = d2z*(cur_wr[j]*cur_wr[j]) + dz*cur_wr[j];
      dz_dwr[j]  = dz * cur_wr[j];
    }

    // UVROT: rotate to u = (u0+u1)/2, v = (u0-u1)/2; diagonal Newton with
    // the shared curvature approximation h_uu ~ h_vv ~ h00 + h11, where
    // h?? = d2pK/dwr?2 / p_t = e_o*(c2*z'^2 + z'') per axis.
    float g_u = dz_dwr[0] + dz_dwr[1];
    float g_v = dz_dwr[0] - dz_dwr[1];
    float hz0 = c2 * (dz_dwr[0] * dz_dwr[0]) + d2z_dwr[0];
    float hz1 = c2 * (dz_dwr[1] * dz_dwr[1]) + d2z_dwr[1];
    float h_d = e_o * (hz0 + hz1);
#if UVHX
    // UVH: the exact rotated diagonals, z_uu = z00 + 2 z01 + z11 and
    // z_vv = z00 - 2 z01 + z11 (log coordinates), with the Gauss-Newton
    // part c2*g_u^2 consistent with gr^2 = (e_o g_u)^2; z01 from the
    // first-order traces (+ the cross trace m with UVH 2)
    float h_u, h_v;
    {
      float dq0_0 = dq0_dn0 * rt.w[0][0] + dq0_dn1 * rt.w[1][0];
      float dq0_1 = dq0_dn0 * rt.w[0][1] + dq0_dn1 * rt.w[1][1];
      float d2q0_01 = d2q0_dn02 * rt.w[0][0] * rt.w[0][1] + d2q0_dn12 * rt.w[1][0] * rt.w[1][1]
                    + cross * (rt.w[0][0] * rt.w[1][1] + rt.w[1][0] * rt.w[0][1]);
#if UVHX >= 2
      d2q0_01 += dq0_dn0 * rt.m[0] + dq0_dn1 * rt.m[1];
#endif
      float z01 = (d2z_dq02 * dq0_0 * dq0_1 + dz_dq0 * d2q0_01) * (cur_wr[0] * cur_wr[1]);
      h_u = e_o * (c2 * (g_u * g_u) + d2z_dwr[0] + d2z_dwr[1] + 2.0f * z01);
      h_v = e_o * (c2 * (g_v * g_v) + d2z_dwr[0] + d2z_dwr[1] - 2.0f * z01);
    }
#else
    const float h_u = h_d, h_v = h_d;
#endif

    const float wR = (SQW & CP::BIT) ? g * g : g;
    const bool ekf = (CEKF & CP::BIT) != 0;
    // CEKFP: which parameters the filter takes (u and v 1, mw 2, K 4); the
    // others keep their Newton updaters (needs CEKFX unless all three)
    const bool ekfuv = ekf && (CEKFP & 1), ekfm = ekf && (CEKFP & 2), ekfk = ekf && (CEKFP & 4);
#if CEKF
    if( ekf ) {
#if CRF
     if( CP::BIT == 2 && crf_fn ) {   // CRF: C1's mw and ln K on the row filter (sh_c1row.inc)
      const float dpm = CP::mwP0 - q0, f1m = CP::MWspan * mws * (1.0f - mws);
      crf_fn( ekfm ? dz_dpmix * dpm * f1m : 0.0f, ekfk && fabsf(pr.stP) >= CP::stP_min ? pr.z : 0.0f, ee, g, pK );
     } else
#endif
#if ZRF
     if( CP::BIT == 1 && zrf_fn ) {   // ZRF: C0's mw and ln K on the row filter (sh_c0row.inc)
      const float dpm = CP::mwP0 - q0, f1m = CP::MWspan * mws * (1.0f - mws);
      zrf_fn( ekfm ? dz_dpmix * dpm * f1m : 0.0f, ekfk && fabsf(pr.stP) >= CP::stP_min ? pr.z : 0.0f, ee, g, pK );
     } else
#endif
     {
      // CEKF: one extended-Kalman step on theta = (u, v, x, y), J = dz/dtheta
      // (u, v through the RTRL traces), the descent gradient with the
      // axes' own E2E blends, h = pK(1-pK) per unit event weight g:
      //   P += g*diag(q), capped at P0;  theta += EKSC*g*P*grad/(1 + g*h*J'PJ);
      //   P -= g*h*P*J*J'P/(1 + g*h*J'PJ).  The boxes clamp; DIAMP follows.
      const float dpm = CP::mwP0 - q0;
      const float f1m = CP::MWspan * mws * (1.0f - mws);
      const float J[4] = { ekfuv ? g_u : 0.0f, ekfuv ? g_v : 0.0f, ekfm ? dz_dpmix * dpm * f1m : 0.0f, ekfk && fabsf(pr.stP) >= CP::stP_min ? pr.z : 0.0f };
      const float E[4] = { eeuv, eeuv, ee, ee };
      for( int i = ekfuv ? 0 : 2; i<4; i++ ) GRAD_HOOK( E[i]*J[i], e_o*J[i], 0.0f );
      static const int ix[4][4] = { {0,1,2,3}, {1,4,5,6}, {2,5,7,8}, {3,6,8,9} };
      float P[10]; ekf_get( P );
      if( CEFG != 0.0f ) {   // CEFG: exponential forgetting, P *= 1 + CEFG*g while the diagonal stays under P0
        const float f = 1.0f + CEFG * g;
        if( P[0]*f <= CP::EKP0U && P[4]*f <= CP::EKP0V && P[7]*f <= CP::EKP0M && P[9]*f <= CP::EKP0K ) for( int i=0; i<10; i++ ) P[i] *= f;
      }
      P[0] = fminf( P[0] + CP::EKQU * g, CP::EKP0U ); P[4] = fminf( P[4] + CP::EKQV * g, CP::EKP0V );
      P[7] = fminf( P[7] + CP::EKQM * g, CP::EKP0M ); P[9] = fminf( P[9] + CP::EKQK * g, CP::EKP0K );
      float q[4], pg[4], s = 0.0f;
      for( int i=0; i<4; i++ ) {
        float a = 0.0f, c = 0.0f;
        for( int j=0; j<4; j++ ) { const float pij = P[ix[i][j]]; a += pij * J[j]; c += pij * (E[j] * J[j]); }
        q[i] = a; pg[i] = c;
      }
      for( int i=0; i<4; i++ ) s += J[i] * q[i];
      const float hh = g * ( CEKH ? e_o * e_o : pK * (1.0f - pK) );   // CEKH: empirical Fisher
      const float k  = 1.0f / (1.0f + hh * fmaxf( s, 0.0f ));
      const float ks = CP::EKSC * g * k, hk = hh * k;
      if( ekfuv ) {
        wr0_state.val = clamp( wr0_state.val + pg[0] * ks, CP::UVLO, CP::UVHI );
        wr1_state.val = clamp( wr1_state.val + pg[1] * ks, -CP::UV_VH, CP::UV_VH );
      }
      if( ekfm ) mw_state.val = clamp( mw_state.val + pg[2] * ks, CP::MWXLO, CP::MWXHI );
      if( ekfk ) k_state.val  = clamp( k_state.val  + pg[3] * ks, CP::KYLO, CP::KYHI );
      for( int i=0; i<4; i++ ) for( int j=i; j<4; j++ ) P[ix[i][j]] -= hk * q[i] * q[j];
      P[0] = fmaxf( P[0], 1e-12f ); P[4] = fmaxf( P[4], 1e-12f ); P[7] = fmaxf( P[7], 1e-12f ); P[9] = fmaxf( P[9], 1e-12f );
      ekf_put( P );
     }
    }
#endif
    if( !ekfuv ) {
    // 2.1 UV2X2 + XHESS + RAYCL: one EMA cross term, 2x2 Newton solve with
    // det guard (or P11 CSHRK soft shrink), joint direction-preserving
    // trust region. Reduces to the diagonal path when the guard trips.
    wr0_state.Accum(eeuv * g_u, e_o * g_u, (UVHB & CP::BIT) ? h_u : h_d, g, (RGUV & CP::BIT) != 0, wR, (GCLB & CP::BIT) ? GCLU : 0.0f);
    wr1_state.Accum(eeuv * g_v, e_o * g_v, (UVHB & CP::BIT) ? h_v : h_d, g, (RGUV & CP::BIT) != 0, wR, (GCLB & CP::BIT) ? GCLV : 0.0f, (LVB & CP::BIT) ? LVL : 1.0f);
    if( PRB & CP::BIT ) {
      if( PRU != 0.0f ) wr0_state.Prior( CP::UV_U0, PRU, g );
      if( PRV != 0.0f ) wr1_state.Prior( CP::UV_V0, PRV, g );
    }
    if( sh && (CSH&4) ) {
      float agsu = 1.0f + CP::AGAu * agds, agsv = 1.0f + CP::AGAv * agds;
      sh->u.Update(eeuv * g_u, e_o * g_u, h_d, -CSHBU, CSHBU, g, Config_U::stepMax * agsu);
      sh->v.Update(eeuv * g_v, e_o * g_v, h_d, -CSHBU, CSHBU, g, Config_V::stepMax * agsv);
    }

    // XHESS: exact rotated cross diagonal h_uv = h00 - h11 (MIXTR-free part),
    // exposed through the signed shaper XHW with its own clip (G2_u/v are 0
    // in the delivered constants, so the cross channel gets a dedicated one).
    // The cross gradient term is the cell's own (e_o), like the curvature.
    float h_x = clip( e_o * (hz0 - hz1), CP::XHC );
    // The EMA has its own decay, XM2 (M2_x), not the u axis's momentum_R.
    rt.R_uv = rt.R_uv * CP::XM2 + CP::CXW * ((e_o * g_u) * (e_o * g_v) - CP::XHW * h_x) * g;

    {
      float a_u = wr0_state.Denom();
      float a_v = wr1_state.Denom();
      float cc  = rt.R_uv;
      float det = a_u * a_v - cc * cc;
      if( det > CP::UVDET * a_u * a_v ) {
        float b_u = Config_U::NW * wr0_state.D;
        float b_v = Config_V::NW * wr1_state.D;
        float idet = 1.0f / det;
        float s_u = (b_u * a_v - cc * b_v) * idet;
        float s_v = (a_u * b_v - cc * b_u) * idet;
        // RAYCL: rescale jointly so neither component exceeds its stepMax
        // (widened by the age schedule while the cell is young).
        float agu = 1.0f + CP::AGAu * agduv;
        float agv = 1.0f + CP::AGAv * agduv;
        float r = fmaxf( fmaxf( fabsf(s_u)*CP::iStepU / agu, fabsf(s_v)*CP::iStepV / agv ), 1.0f );
        float ir = r > 1.0f ? 1.0f / r : 1.0f;   // the division only when the clip binds
        wr0_state.Apply(s_u * ir, CP::UVLO, CP::UVHI, Config_U::stepMax * agu, (AWUV & CP::BIT) ? AWF : 1.0f);
        wr1_state.Apply(s_v * ir, -CP::UV_VH, CP::UV_VH, Config_V::stepMax * agv, (AWUV & CP::BIT) ? AWF : 1.0f);
      } else {
        float agu = 1.0f + CP::AGAu * agduv;
        float agv = 1.0f + CP::AGAv * agduv;
        wr0_state.Apply(wr0_state.StepRaw(), CP::UVLO, CP::UVHI, Config_U::stepMax * agu, (AWUV & CP::BIT) ? AWF : 1.0f);
        wr1_state.Apply(wr1_state.StepRaw(), -CP::UV_VH, CP::UV_VH, Config_V::stepMax * agv, (AWUV & CP::BIT) ? AWF : 1.0f);
      }
    }
    }   // !ekfuv

    // 2.2 DIAMP: replace the two independent boxes by the clamp in original
    // (ln wr0, ln wr1) coordinates + back-rotation; kills the corner where
    // u,v are individually legal but u+-v is pinned at the exp-time clamp
    // (measured 26-37% of wr updates) while the stored coordinates drift.
    {
      float t0 = clamp(wr0_state.val + wr1_state.val, CP::UVLO, CP::UVHI);
      float t1 = clamp(wr0_state.val - wr1_state.val, CP::UVLO, CP::MISSHI);
      float nu = 0.5f * (t0 + t1);
      float nv = 0.5f * (t0 - t1);
      if( (AWDI & CP::BIT) && (t0 != wr0_state.val + wr1_state.val || t1 != wr0_state.val - wr1_state.val) ) {
        wr0_state.D *= AWF; wr1_state.D *= AWF;   // anti-windup at the (ln wr0, ln wr1) clamp
      }
      wr0_state.val = nu;
      wr1_state.val = nv;
    }

    // (The P10 MKCPL coupled (mw,K) variant that used to sit here was dead
    // code -- OPT_MKCPL=0, tested as a loss, see the header notes -- and is
    // not carried into the template.)

    // RKF: the S0 row filter holds K (1) and/or mw (2) of the SSE cells
    const bool kext = (RKF&1) && CP::BIT==4, mext = (RKF&2) && CP::BIT==4;
    if( !ekfm && !mext ) {
    // --- 2. Update MW parameter ---
    float dpmix_dmw = CP::mwP0 - q0;
    float dz_dmw = dz_dpmix * dpmix_dmw;
    float d2z_dmw2 = d2z_dpmix2 * (dpmix_dmw * dpmix_dmw);

    // P24: chain to the logit coordinate, mw = lo + span*sigma(x):
    // f' = span*s(1-s), f'' = f'*(1-2s) (the commonly-dropped term kept).
    {
      float f1m = CP::MWspan * mws * (1.0f - mws);
      float f2m = f1m * (1.0f - 2.0f * mws);
      float g_xm = dz_dmw * f1m;
      float h_xm = d2z_dmw2 * (f1m * f1m) + dz_dmw * f2m;
      if( (PRB & CP::BIT) && PRM != 0.0f ) mw_state.Prior( CP::MWX0, PRM, g );
      mw_state.Update(ee * g_xm, e_o * g_xm, e_o * (c2 * (g_xm * g_xm) + h_xm), CP::MWXLO, CP::MWXHI, g,
                      Config_MW::stepMax * (1.0f + CP::AGAm * agd), (AWM & CP::BIT) ? AWF : 1.0f, 1.0f, (RGM & CP::BIT) != 0, wR);
      if( sh && (CSH&2) )
        sh->mw.Update(ee * g_xm, e_o * g_xm, e_o * (c2 * (g_xm * g_xm) + h_xm), -CSHBM, CSHBM, g,
                      Config_MW::stepMax * (1.0f + CP::AGAm * agds));
    }

    }   // !ekfm
    if( !ekfk && !kext ) {
    // --- 3. Update K parameter ---
    const float stP = pr.stP;   // st(p_mix), from PredictF()
    if( fabsf(stP)>=CP::stP_min ) {
      // P24: y = ln K and z = K*st(p_mix), so dz/dy = d2z/dy2 = z
      const float zk = pr.z;
      if( (PRB & CP::BIT) && PRK != 0.0f ) k_state.Prior( CP::KY0, PRK, g );
      k_state.Update(ee * zk, e_o * zk, e_o * (c2 * (zk * zk) + zk), CP::KYLO, CP::KYHI, g,
                     Config_K::stepMax * (1.0f + CP::AGAk * agd), (AWK & CP::BIT) ? AWF : 1.0f, 1.0f, (RGK & CP::BIT) != 0, wR);
      if( sh && (CSH&1) )
        sh->k.Update(ee * zk, e_o * zk, e_o * (c2 * (zk * zk) + zk), -CSHBK, CSHBK, g,
                     Config_K::stepMax * (1.0f + CP::AGAk * agds));
    }


    }   // !ekfk

#ifdef CDIAG
    {
      int bi = CP::BIT==1 ? 0 : CP::BIT==2 ? 1 : CP::BIT==4 ? 2 : -1;
      if( bi >= 0 ) {
        int ab = age0==0 ? 0 : age0<4 ? 1 : age0<32 ? 2 : age0<1024 ? 3 : 4;
        float f1m = CP::MWspan * mws * (1.0f - mws);
        float J[4] = { g_u, g_v, dz_dpmix * (CP::mwP0 - q0) * f1m, fabsf(pr.stP)>=CP::stP_min ? pr.z : 0.0f };
        float th1[4] = { wr0_state.val, wr1_state.val, mw_state.val, k_state.val };
        cdiag.n[bi][ab] += 1; cdiag.h[bi][ab] += pK*(1.0f-pK); cdiag.gw[bi][ab] += g;
        for( int i=0; i<4; i++ ) { cdiag.j2[bi][ab][i] += J[i]*J[i]; cdiag.st[bi][ab][i] += fabsf(th1[i]-th0[i]); }
      }
    }
#endif
    // --- 4. Update the derivative states for the NEXT cycle using NEW parameter weights ---
    {
      const float su = (sh && (CSH&4)) ? sh->u.val : 0.0f, sv = (sh && (CSH&4)) ? sh->v.val : 0.0f;
      cur_wr[0] = expf(clamp(wr0_state.val + su + wr1_state.val + sv, CP::UVLO, CP::UVHI));
      cur_wr[1] = expf(clamp(wr0_state.val + su - wr1_state.val - sv, CP::UVLO, CP::MISSHI));
    }
    
    // The retention weights (1 - decay_rate) for an observation of weight
    // g: the count of the symbol that occurred (n[bit]) decays by wr0's,
    // the other by wr1's, and every trace of n_i decays with n_i.
    // Surprise-scaled retention: the decay of rate j is wr_j*g*sf_j with
    // sf_j = 1 + A_j*f(p_o), f = p_o (SURPF 0) or the surprisal -ln(1-p_o)
    // (SURPF 1); A_0 = SURPA for the hit count, A_1 = SURPB for the miss
    // count.  The RTRL injections carry the same factor (dp_o/dn ignored).
    // A = 0 is the plain retention bit for bit (the 0.05 floor cannot bind
    // there: wr <= UVHI).
    float sfj[2] = { 1.0f, 1.0f };
    if( CP::SURPA != 0.0f || CP::SURPB != 0.0f ) {
      float fo = p_o;
      if( SURPF==1 ) fo = -logf( fmaxf( 1.0f - p_o, 1e-6f ) );
      if( SURPF==2 ) fo = p_o*p_o;
      sfj[0] = 1.0f + CP::SURPA * fo;
      sfj[1] = 1.0f + CP::SURPB * fo;
    }
    float w0_retention = fmaxf( 1.0f - cur_wr[0]*g*sfj[0], 0.05f );
    float w1_retention = fmaxf( 1.0f - cur_wr[1]*g*sfj[1], 0.05f );

    const float ret[2] = { (bit == 0) ? w0_retention : w1_retention,
                           (bit == 0) ? w1_retention : w0_retention };

    // Applying the chain rule for d/d(alpha).  Since (1 - alpha) handles
    // retention, the injected variable acts negatively in the derivative,
    // d/d_alpha (1 - alpha)*n = -n: n_i's trace w.r.t. the wr that decayed
    // it this step (wr0 for n[bit], wr1 for the other, i.e. lane j = bit^i)
    // gets -n_i*g, its second-order trace -2*w*g.  Every lane is the same
    // multiply-subtract, with a 0 injected on the six lanes not selected --
    // x*r - 0 is exactly x*r, so this is the old per-lane code bit for bit.
    // The selection first, into lane arrays, so that the update below is a
    // plain elementwise loop the compiler vectorizes.
    const int sel[2] = { bit, bit ^ 1 };
#if UVHX >= 2
    for( int i=0; i<2; i++ ) rt.m[i] = rt.m[i] * ret[i] - g * rt.w[i][sel[i]^1];   // old traces
#endif
    float rn[2][2], dw[2][2], dww[2][2];
    for( int i=0; i<2; i++ ) for( int j=0; j<2; j++ ) {
      const bool inj = ( j == sel[i] );
      rn[i][j]  = ret[i];
      dw[i][j]  = inj ? n[i] * g * sfj[j] : 0.0f;
      dww[i][j] = inj ? 2.0f * rt.w[i][j] * g * sfj[j] : 0.0f;
    }
    const bool wwfree = ekf && !CEKFX && (CEKFP & 1);   // ww holds P
    if( !wwfree ) for( int i=0; i<2; i++ ) for( int j=0; j<2; j++ ) rt.ww[i][j] = rt.ww[i][j] * rn[i][j] - dww[i][j];
    for( int i=0; i<2; i++ ) for( int j=0; j<2; j++ ) rt.w[i][j] = rt.w[i][j] * rn[i][j] - dw[i][j];

    // --- 5. Update n0 and n1 model values ---
    const float cnt[2] = { (1.0f - float(bit)) * g, float(bit) * g };
    for( int i=0; i<2; i++ ) n[i] = n[i] * ret[i] + cnt[i];

    // the RTRL leaks (clamped to [0,1] in the bundle)
    for( int i=0; i<2; i++ ) for( int j=0; j<2; j++ ) { rt.w[i][j] *= CP::leakage1; if( !wwfree ) rt.ww[i][j] *= CP::leakage2; }
#if UVHX >= 2
    for( int i=0; i<2; i++ ) rt.m[i] *= CP::leakage2;
#endif
  }

}; // struct
