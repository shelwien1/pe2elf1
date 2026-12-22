// -------------------------------------------------------------
// sh_s0grp.inc -- RKF, SRF: S0's ln K learned by Kalman filters over rows.
//
// An S0 row's NB cells interpolate, z = (1-wt)*z_j + wt*z_j+1, so one event is
// evidence about two knots at once.  RKF (068r2e) learns the ln K of a whole
// row with one covariance.  SRF (068r2j) learns those of a group of 4 rows, the
// nodes 4m..4m+3 of the bit tree -- a node's grandchildren, the last two coded
// bits; nodes 1..3 make a group of 3 -- as one filter over 4*NB states, with
// the prior P0 * ((1-rho) I + rho 11') (x) I: one knot's ln K is correlated
// across the rows (S0_RGR), the knots of a row are not.  rho = 0 is RKF alone.
// The event: J = d(z_sse)/d(ln K) on the two bracketing knots, e = the final
// error (S0 is the last stage), h = pf(1-pf); noise RKQ and the cap P0 = RK0
// on the event row; gain scale RKS.  The mw logits stay on their Newton steps.
// R2-RESULTS.md sec.0e, 0j.
// -------------------------------------------------------------

struct S0GrpT {   // RowFilter traits: member = S0 row, entries = its NB knots' ln K (one type)
  enum { R = SRF ? 4 : 1, MMAX = R*SSE_NB_MAX, PER_ENTRY = 0, CLAMP_S = 1 };
  static int NE() { return CP_S0::NB; }
  static float p0( int )  { return fmaxf( float(S0_RK0) / 65536.0f, 1e-9f ); }
  static float rho( int ) { return float(S0_RGR) / 256.0f; }
  static float qn( int )  { return float(S0_RKQ) / float(1<<30); }
  static float th0( int ) { return CP_S0::KY0; }   // the cells' seed
  static float lo( int )  { return CP_S0::KYLO; }
  static float hi( int )  { return CP_S0::KYHI; }
};

struct S0GroupKF : RowFilter<S0GrpT> {
  static uint Groups() { return SRF ? 64 : S0_Cx_Volume; }
  // S0 row (= the node cxt under SRF) -> group, the row's place a in it
  static uint GroupOf( uint row, uint cxt, int& a ) { a = SRF ? int(cxt & 3) : 0; return SRF ? cxt >> 2 : row; }

  // before S0 predicts: the row's ln K from the filter
  void Sync( int a, SSE_Cell* row ) const { for( int i=0; i<CP_S0::NB; i++ ) row[i].k_state.val = th[a*CP_S0::NB + i]; }

  // a = the event row; e = [bit==0] - pf
  void Update( int a, const SSE_Pred<CP_S0>& pr, float e, float h ) {
    const int NB = CP_S0::NB, o = a*NB; const float v = S0GrpT::qn(0);
    if( v != 0.0f ) kf.NoiseScale( M(), o, NB, v, S0GrpT::p0(0) );   // P only shrinks when q = 0
    int ixs[2]; float Jv[2]; int nz = 0;
    if( pr.sh0 != 0.0f ) { ixs[nz] = o + pr.j;   Jv[nz] = pr.sh0 * pr.pr0.z; nz++; }
    if( pr.sh1 != 0.0f ) { ixs[nz] = o + pr.j+1; Jv[nz] = pr.sh1 * pr.pr1.z; nz++; }
    if( nz ) Step( nz, ixs, Jv, e, float(S0_RKS) / 256.0f, h );
  }
};
