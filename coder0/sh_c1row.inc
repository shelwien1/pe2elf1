// -------------------------------------------------------------
// sh_c1row.inc -- CRF (068r2h): one Kalman filter across a row of C1 cells.
//
// Since 2d, C1's mw logit x and ln K y are learned by a per-cell Kalman filter
// (sh_counter.inc, KF), covariance 2x2.  CRF groups the C1 cells [c1, node]
// into rows of R = 4 that differ only in c1&3 and learns the row's 8
// parameters with one covariance.  The prior is exchangeable within a type, P0 = diag(P0_x, P0_y) (x) C,
// C = (1-rho) I + rho 11' (C1_CRRM for x, C1_CRRK for y).  The event is the
// cell's own (its J, error, event weight, h = pK(1-pK), noise on its own
// diagonal capped at P0), as in the per-cell filter: rho = 0 reproduces it.
// The row record keeps its cells' (x, y): a cell gets them before it predicts
// (Sync), and Counter::C_Update hands its event over instead of stepping.
// The default from 2h to 2l (R2-RESULTS.md sec.0h); off since 2m: C1's steps are
// coupled across rows of 16 instead (YRMC, sh_coupler.inc; sec.0m, which has
// the knob values for -DCRF=1 -DYRMC=0).
// -------------------------------------------------------------

struct C1RowT {   // RowFilter traits: member = cell, entries (mw logit x, ln K y)
  enum { R = 4, MMAX = 2*R, PER_ENTRY = 1, CLAMP_S = 1 };
  static int NE() { return 2; }
  static float p0( int k )  { return k==0 ? CP_C1::EKP0M : CP_C1::EKP0K; }
  static float rho( int k ) { return float( k==0 ? C1_CRRM : C1_CRRK ) / 256.0f; }
  static float qn( int k )  { return k==0 ? CP_C1::EKQM : CP_C1::EKQK; }
  static float th0( int k ) { return k==0 ? CP_C1::MWX0 : CP_C1::KY0; }
  static float lo( int k )  { return k==0 ? CP_C1::MWXLO : CP_C1::KYLO; }
  static float hi( int k )  { return k==0 ? CP_C1::MWXHI : CP_C1::KYHI; }
};

struct C1RowKF : RowFilter<C1RowT> {
  // (c1, node cxt) -> row, the cell's place a
  static const int ROWS = 256/R*255;
  static uint RowOf( uint c1, uint cxt, int& a ) { a = int(c1 % R); return (c1 / R)*255 + cxt - 1; }
  void Sync( int a, C1_Cell& c ) const { c.mw_state.val = th[a*2]; c.k_state.val = th[a*2+1]; }

  // the per-cell step of sh_counter.inc (KF) on the row's state; pK = the cell's prediction
  void Update( int a, const C1_Cell::Event& ev, float pK ) {
    NoiseMin( a, 1.0f );
    const int c[2] = { a*2, a*2+1 }; const float J[2] = { ev.Jx, ev.Jy };
    Step( 2, c, J, ev.ee, CP_C1::EKSC, pK * (1.0f - pK) );
  }
};
