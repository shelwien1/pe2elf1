// -------------------------------------------------------------
// sh_rowkf.inc -- RKF (068r2e): one Kalman filter across an S0 row.
//
// The row's NB cells interpolate: z = (1-wt)*z_j + wt*z_j+1.  Per cell the
// Newton steps learn ln K and the mw logit on fractional events, each
// cell on its own.  RKF learns them for the whole row at once: theta = the
// row's ln K_i (RKF 1) and/or mw logits x_i (RKF 2), covariance P over all
// of them, a smoothness prior P0 = s2*rho^|i-k| within a parameter type
// (a knot's evidence moves its neighbours), process noise q*rho^|i-k|,
// the diagonal capped at the prior.  Per event, J = dz/dtheta has the two
// bracketing knots' entries, z_i' = share_i * dz_i/dtheta_i:
//   theta += RKS*P*J*e/(1 + h*J'PJ),  P -= h*P*J*J'P/(1 + h*J'PJ),
// e = the final error (S0 is the last stage), h = pf(1-pf).
// The cells' own K / mw Newton steps are off for S0 while RKF holds them.
// Default (2e): RKF 1, rho 0, q at its floor, mw on its Newton step;
// 1070188 vs. 1070609 (R2-RESULTS.md sec.0e).  Forgetting (S0_RKL) diverges.
// 2f refit: P0 0.042, RKS 2.04 (sec.0f).
// -------------------------------------------------------------

struct RowKF {
  enum { MM = 2*SSE_NB_MAX };
  float P[MM*MM];

  static int nt() { return (RKF&1) + ((RKF>>1)&1); }
  static int M()  { return CP_S0::NB * nt(); }
  static int offK() { return 0; }
  static int offM() { return (RKF&1) ? CP_S0::NB : 0; }
  static float rho() { return clamp( float(S0_RKR) / 256.0f, 0.0f, 0.999f ); }
  static float s2( int t ) { return fmaxf( float(t==0 ? S0_RK0 : S0_RM0) / 65536.0f, 1e-9f ); }
  static float qn( int t ) { return float(t==0 ? S0_RKQ : S0_RMQ) / float(1<<30); }
  // rho^d, d = 0..NB-1: once (the knobs are fixed for a run)
  static const float* rp() {
    static float t[SSE_NB_MAX]; static bool done = false;
    if( !done ) { float v = 1.0f; for( int d=0; d<SSE_NB_MAX; d++ ) { t[d] = v; v *= rho(); } done = true; }
    return t;
  }

  void Init() {
    const int nb = CP_S0::NB; const float* r = rp();
    for( int i=0; i<MM*MM; i++ ) P[i] = 0.0f;
    for( int t=0; t<2; t++ ) {
      if( !(RKF & (1<<t)) ) continue;
      const int o = t==0 ? offK() : offM(); const float v = s2(t);
      for( int i=0; i<nb; i++ ) for( int k=0; k<nb; k++ ) P[(o+i)*MM + o+k] = v * r[abs(i-k)];
    }
  }

  void Update( SSE_Cell* c, const SSE_Pred<CP_S0>& pr, float e, float h ) {
    const int nb = CP_S0::NB, m = M(); const float* r = rp();
    if( S0_RKL ) { // exponential forgetting
      const float g = 1.0f / (1.0f - float(S0_RKL) / float(1<<20));
      for( int i=0; i<m; i++ ) for( int k=0; k<m; k++ ) P[i*MM + k] *= g;
    }
    // process noise, smooth within a type; then the diagonal back under the prior
    for( int t=0; t<2; t++ ) {
      if( !(RKF & (1<<t)) ) continue;
      const int o = t==0 ? offK() : offM(); const float v = qn(t);
      if( v == 0.0f && !S0_RKL ) continue; // P only shrinks: no noise, no cap
      if( v != 0.0f ) for( int i=0; i<nb; i++ ) for( int k=0; k<nb; k++ ) P[(o+i)*MM + o+k] += v * r[abs(i-k)];
      const float cap = s2(t);
      for( int i=0; i<nb; i++ ) {
        float d = P[(o+i)*MM + o+i];
        if( d > cap ) {
          float f = sqrtf( cap / d );
          for( int k=0; k<m; k++ ) { P[(o+i)*MM + k] *= f; P[k*MM + o+i] *= f; }
        }
      }
    }
    // the nonzero entries of J
    int ix[4]; float Jv[4]; int nz = 0;
    const int jj[2] = { pr.j, pr.j+1 };
    const float sh[2] = { pr.sh0, pr.sh1 };
    const SSE_Cell::Pred* cp[2] = { &pr.pr0, &pr.pr1 };
    for( int a=0; a<2; a++ ) {
      if( sh[a] == 0.0f ) continue;
      const SSE_Cell::Pred& q = *cp[a];
      if( RKF&1 ) { ix[nz] = offK() + jj[a]; Jv[nz] = sh[a] * q.z; nz++; }
      if( RKF&2 ) {
        float Pa = q.p_mix * 0.999998f + 0.000001f;
        float dst = 0.999998f / (Pa * (1.0f - Pa));
        ix[nz] = offM() + jj[a];
        Jv[nz] = sh[a] * q.K * dst * (CP_S0::mwP0 - q.q0) * CP_S0::MWspan * q.mws * (1.0f - q.mws);
        nz++;
      }
    }
    if( nz == 0 ) return;
    float qv[MM], s = 0.0f;
    for( int i=0; i<m; i++ ) { float a = 0.0f; for( int k=0; k<nz; k++ ) a += P[i*MM + ix[k]] * Jv[k]; qv[i] = a; }
    for( int k=0; k<nz; k++ ) s += Jv[k] * qv[ix[k]];
    const float kk = 1.0f / (1.0f + h * fmaxf( s, 0.0f ));
    const float ek = float(S0_RKS) / 256.0f * e * kk, hk = h * kk;
    for( int i=0; i<nb; i++ ) {
      if( RKF&1 ) c[i].k_state.val  = clamp( c[i].k_state.val  + qv[offK()+i] * ek, CP_S0::KYLO, CP_S0::KYHI );
      if( RKF&2 ) c[i].mw_state.val = clamp( c[i].mw_state.val + qv[offM()+i] * ek, CP_S0::MWXLO, CP_S0::MWXHI );
    }
    for( int i=0; i<m; i++ ) {      // symmetric: the upper triangle, mirrored
      const float a = hk * qv[i];
      P[i*MM + i] = fmaxf( P[i*MM + i] - a * qv[i], 1e-12f );
      for( int k=i+1; k<m; k++ ) P[k*MM + i] = P[i*MM + k] -= a * qv[k];
    }
  }
};
