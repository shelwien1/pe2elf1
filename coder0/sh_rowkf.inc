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
// 2i (sec.0i, all off): RKF 3 gives the mw entries the A2 error blend and
// their own gain RMS; RKFB 1 splits P into a ln K and an mw block.  Fitted,
// the block form is +114 on the corpus and +380 on the holdout.  mw's h*J^2
// is 1/1000 of K's (-DRKDIAG), so its P stays at the prior: plain SGD.
// 2l: P on PackedKF (sh_rowfilter.inc, packed upper triangle); same streams.
// -------------------------------------------------------------

#ifdef RKDIAG
static double dg_n[2], dg_I[2], dg_J[2], dg_P[2], dg_e[2];
static struct RKDiagOut { ~RKDiagOut() { for( int t=0; t<2; t++ ) if( dg_n[t] ) fprintf( stderr, "RKDIAG %c n %.0f  hJ2 %.4g  |J| %.4g  P %.4g  |e| %.4g\n", t ? 'm' : 'K', dg_n[t], dg_I[t]/dg_n[t], dg_J[t]/dg_n[t], dg_P[t]/dg_n[t], dg_e[t]/dg_n[t] ); } } rkdiag_out;
#endif
struct RowKF {
  enum { MM = 2*SSE_NB_MAX };
  PackedKF<MM> kf;   // over the row's ln K (offK) and mw logits (offM), M() of them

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
    kf.Zero();
    for( int t=0; t<2; t++ ) if( RKF & (1<<t) ) kf.PriorToeplitz( M(), t==0 ? offK() : offM(), CP_S0::NB, s2(t), rp() );
  }

  // e = the final error y - pf (y = [bit==0]), h = pf(1-pf).  The mw entries
  // take the A2 blend (1-E2E)*(y - pK_i) + E2E*e (S0's E2E, which RKF&2 frees),
  // the K entries e; gain scale RKS for K, RMS for mw.  RKFB: K and mw as two
  // filters (the cross block of P stays 0; two scalar updates per event).
  void Update( SSE_Cell* c, const SSE_Pred<CP_S0>& pr, float e, float h, float y ) {
    const int nb = CP_S0::NB, m = M(); const float* r = rp();
    if( S0_RKL ) kf.ScaleAll( m, 1.0f / (1.0f - float(S0_RKL) / float(1<<20)) );   // exponential forgetting
    // process noise, smooth within a type; then the diagonal back under the prior
    for( int t=0; t<2; t++ ) {
      if( !(RKF & (1<<t)) ) continue;
      const int o = t==0 ? offK() : offM(); const float v = qn(t);
      if( v == 0.0f && !S0_RKL ) continue; // P only shrinks: no noise, no cap
      if( v != 0.0f ) kf.AddToeplitz( m, o, nb, v, r );
      for( int i=0; i<nb; i++ ) kf.CapScale( m, o+i, s2(t) );
    }
    // the nonzero entries of J
    int ix[4]; float Jv[4], Ev[4]; int tv[4]; int nz = 0;
    const int jj[2] = { pr.j, pr.j+1 };
    const float sh[2] = { pr.sh0, pr.sh1 };
    const SSE_Cell::Pred* cp[2] = { &pr.pr0, &pr.pr1 };
    for( int a=0; a<2; a++ ) {
      if( sh[a] == 0.0f ) continue;
      const SSE_Cell::Pred& q = *cp[a];
      if( RKF&1 ) { ix[nz] = offK() + jj[a]; Jv[nz] = sh[a] * q.z; Ev[nz] = e; tv[nz] = 0; nz++; }
      if( RKF&2 ) {
        float Pa = q.p_mix * 0.999998f + 0.000001f;
        float dst = 0.999998f / (Pa * (1.0f - Pa));
        ix[nz] = offM() + jj[a];
        Jv[nz] = sh[a] * q.K * dst * (CP_S0::mwP0 - q.q0) * CP_S0::MWspan * q.mws * (1.0f - q.mws);
        Ev[nz] = (1.0f - CP_S0::E2E) * (y - q.pK) + CP_S0::E2E * e; tv[nz] = 1;
        nz++;
      }
    }
    if( nz == 0 ) return;
#ifdef RKDIAG
    for( int k=0; k<nz; k++ ) { const int t = tv[k]; dg_n[t]++; dg_I[t] += h*Jv[k]*Jv[k]; dg_J[t] += fabsf(Jv[k]); dg_P[t] += kf.at(m, ix[k], ix[k]); dg_e[t] += fabsf(Ev[k]); }
#endif
    if( RKFB && RKF == 3 ) { Step( c, ix, Jv, Ev, tv, nz, e, h, 0, 0, nb ); Step( c, ix, Jv, Ev, tv, nz, e, h, 1, nb, 2*nb ); }
    else Step( c, ix, Jv, Ev, tv, nz, e, h, -1, 0, m );
  }

  // one update with the entries of type t (-1: all) over P's rows lo..hi-1
  void Step( SSE_Cell* c, const int* ix, const float* Jv, const float* Ev, const int* tv, int nz, float e, float h, int t, int lo, int hi ) {
    const int nb = CP_S0::NB, m = M();
    int cf[4]; float Jf[4], JEf[4]; int nf = 0;
    for( int k=0; k<nz; k++ ) if( t < 0 || tv[k] == t ) { cf[nf] = ix[k]; Jf[nf] = Jv[k]; JEf[nf] = Jv[k] * Ev[k]; nf++; }
    float qv[MM], pg[MM];
    kf.Gain<true>( m, lo, hi, nf, cf, Jf, qv, JEf, pg );
    const float s  = PackedKF<MM>::Quad( nf, cf, Jf, qv );
    const float kk = 1.0f / (1.0f + h * fmaxf( s, 0.0f ));
    const float ek1 = float(S0_RKS) / 256.0f * e * kk;   // RKF 1: every entry's error is e (the 2e form, same rounding)
    const float ekK = float(S0_RKS) / 256.0f * kk, ekM = float(S0_RMS) / 256.0f * kk, hk = h * kk;
    for( int i=0; i<nb; i++ ) {
      if( (RKF&1) && t != 1 ) c[i].k_state.val  = clamp( c[i].k_state.val  + (RKF == 1 ? qv[offK()+i] * ek1 : pg[offK()+i] * ekK), CP_S0::KYLO, CP_S0::KYHI );
      if( (RKF&2) && t != 0 ) c[i].mw_state.val = clamp( c[i].mw_state.val + pg[offM()+i] * ekM, CP_S0::MWXLO, CP_S0::MWXHI );
    }
    kf.Downdate( m, lo, hi, qv, hk );
  }
};
