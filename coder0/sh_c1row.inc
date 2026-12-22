// -------------------------------------------------------------
// sh_c1row.inc -- CRF (068r2h): one Kalman filter across a row of C1 cells.
//
// Since 2d, C1's mw logit x and ln K y are learned by a per-cell extended
// Kalman filter (sh_counter.inc, CEKF 2, CEKFP 6), covariance 2x2.  CRF
// groups the C1 cells [c1, node] into rows of R = 4 that differ in one
// field only and learns the row's 8 parameters with one covariance:
//   CRF 1: c1>>6               (rows: c1&63, node)
//   CRF 2: c1 bits 5..6        (case, letter: 'E' 'e' '%' ^E share a row)
//   CRF 3: the bit-tree node's low 2 bits (the 4 nodes 4m..4m+3 of one c1:
//          a node's grandchildren; nodes 1..3 make a row of 3)
//   CRF 4: c1&(CRFR-1)         (rows: c1/CRFR, node; CRFR 4, 8, 16)
// The prior is exchangeable within a type, P0 = diag(P0_x, P0_y) (x) C,
// C = (1-rho) I + rho 11' (C1_CRRM for x, C1_CRRK for y).  The event is the
// cell's own (its J, error, event weight, h = pK(1-pK), noise on its own
// diagonal capped at P0), as in the per-cell filter: rho = 0 reproduces it.
// Counter::C_Update calls crf_fn in place of the per-cell step.  The row
// record keeps its cells' (x, y) (RowFilter, sh_rowfilter.inc); before C1
// predicts, the caller points crf_row, crf_a at the row and syncs the cell.
// CRF 4, CRFR 4 was the default from 2h to 2l (R2-RESULTS.md sec.0h): rho mw 0.56,
// ln K 0.70.  Off since 2m: C1's steps are coupled across rows of 16 instead
// (YRMC, sh_coupler.inc; sec.0m).  -DCRF=4 -DYRMC=0 and sec.0m's knob values bring it back.
// On 2g's constants, rho 0.5: CRF 1 +25, CRF 2 -14, CRF 3 -163, CRF 4 -249;
// CRFR 8 -276, 16 -311 at +1250 / +3050 instructions per bit (CRFR 4: +550).
// The cells' own 2x2 P slots (mw.D, mw.R, k.D) go unused.
// 2l: on RowFilter, the parameters in the record (they were the cells'): same streams.
// -------------------------------------------------------------

struct C1RowT {   // RowFilter traits: member = cell, entries (mw logit x, ln K y)
  enum { R = CRF == 4 ? CRFR : 4, MMAX = 2*R, PER_ENTRY = 1, CLAMP_S = 1 };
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
  static uint RowOf( uint c1, uint cxt, int& a ) {
    const uint n = cxt - 1;   // C1_cx[cxt]
    if( CRF == 3 ) { a = int(cxt & 3); return c1*64 + (cxt >> 2); }   // nodes 4m..4m+3; nodes 1..3: a row of 3
    if( CRF == 2 )      a = int((c1 >> 5) & 3);
    else if( CRF == 4 ) a = int(c1 & (R-1));
    else                a = int(c1 >> 6);
    const uint r6 = CRF == 2 ? ((c1 & 0x1F) | ((c1 >> 2) & 0x20)) : CRF == 4 ? (c1 / R) : (c1 & 0x3F);
    return r6*255 + n;
  }
  void Sync( int a, C1_Cell& c ) const { c.mw_state.val = th[a*2]; c.k_state.val = th[a*2+1]; }

  // the per-cell step of sh_counter.inc (CEKF, mw/K only) on the row's state
  void Update( int a, float Jx, float Jy, float ee, float g, float pK ) {
    NoiseMin( a, g );
    const int c[2] = { a*2, a*2+1 }; const float J[2] = { Jx, Jy }, E[2] = { ee, ee };
    Step( 2, c, J, E, ee, CP_C1::EKSC * g, g * ( CEKH ? 0.0f : pK * (1.0f - pK) ) );
  }
};

static C1RowKF* CRK;                       // CRF: the C1 row filters
static C1RowKF* crf_row; static int crf_a; // the row and place of the cell being updated
static void crf_update( float Jx, float Jy, float ee, float g, float pK ) { crf_row->Update( crf_a, Jx, Jy, ee, g, pK ); }
