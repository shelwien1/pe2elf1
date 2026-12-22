// -------------------------------------------------------------
// sh_c0row.inc -- ZRF (068r2k, dropped): one Kalman filter across a row of C0 cells.
// Off by default; build with -DZRF=n -DZRMC=0.  It loses (R2-RESULTS.md sec.0k.2):
// C0's per-cell filter is +519 against the Newton step, the row filter +92 on
// the tuning pair after a fit.  The default couples C0's Newton steps instead (ZRMC).
//
// C0's mw logit x and ln K y are learned by Newton steps per cell (2d: a
// per-cell Kalman filter on C0, CEKF 1, loses +166 on the tuning pair).
// ZRF learns them as sh_c1row.inc does for C1: one filter per row of R = 4
// C0 cells [c2, c1, node] that differ in one field, covariance 8x8,
// exchangeable prior within a type (C0_ZRRM for x, C0_ZRRK for y):
//   ZRF 1: c2&3     ZRF 2: c2>>6     ZRF 3: the node's low 2 bits     ZRF 4: c1&3
// The row record keeps the 4 cells' (x, y) and P; a cell gets its (x, y)
// from the record before it predicts (only PredictF reads them), so an
// update writes the record only.  Records start as zero pages and are set
// up at first use (P[0] == 0).  rho = 0 is the per-cell filter (CEKF 3).
// 2l: on RowFilter (sh_rowfilter.inc), same streams.
// -------------------------------------------------------------

struct C0RowT {   // RowFilter traits: member = cell, entries (mw logit x, ln K y)
  enum { R = 4, MMAX = 2*R, PER_ENTRY = 1, CLAMP_S = 1 };
  static int NE() { return 2; }
  static float p0( int k )  { return k==0 ? CP_C0::EKP0M : CP_C0::EKP0K; }
  static float rho( int k ) { return float( k==0 ? C0_ZRRM : C0_ZRRK ) / 256.0f; }
  static float qn( int k )  { return k==0 ? CP_C0::EKQM : CP_C0::EKQK; }
  static float th0( int k ) { return k==0 ? CP_C0::MWX0 : CP_C0::KY0; }
  static float lo( int k )  { return k==0 ? CP_C0::MWXLO : CP_C0::KYLO; }
  static float hi( int k )  { return k==0 ? CP_C0::MWXHI : CP_C0::KYHI; }
};

struct ALIGN(64) C0RowKF : RowFilter<C0RowT> {
  void Sync( int a, C0_Cell& c ) const { c.mw_state.val = th[a*2]; c.k_state.val = th[a*2+1]; }

  // (c2, c1, node) -> row, the cell's place a
  static uint RowOf( uint c2, uint c1, uint node, int& a ) {
    const uint n = node - 1;
    if( ZRF == 3 ) { a = int(node & 3); return (c2*256 + c1)*64 + (node >> 2); }
    if( ZRF == 2 ) { a = int(c2 >> 6);  return ((c2 & 63)*256 + c1)*255 + n; }
    if( ZRF == 4 ) { a = int(c1 & 3);   return (c2*64 + (c1 >> 2))*255 + n; }
    a = int(c2 & 3); return ((c2 >> 2)*256 + c1)*255 + n;
  }
  static const uint ROWS = 65536u*64u;   // the bound over the four groupings

  // the per-cell step of sh_counter.inc (CEKF, mw/K only) on the row's state;
  // a member is boxed once it moves (C0's initial mw may lie outside the box)
  void Update( int a, float Jx, float Jy, float ee, float g, float pK ) {
    NoiseMin( a, g );
    const int c[2] = { a*2, a*2+1 }; const float J[2] = { Jx, Jy }, E[2] = { ee, ee };
    Step( 2, c, J, E, ee, CP_C0::EKSC * g, g * ( CEKH ? 0.0f : pK * (1.0f - pK) ),
          [this, a]( int i, int k, float pg, float ks ) { if( i/2 == a || pg != 0.0f ) Put( i, k, pg, ks ); } );
  }
};
static_assert( sizeof(C0RowKF) == 192, "C0RowKF: 3 cache lines" );

static C0RowKF* ZRK;                       // ZRF: the C0 row filters (zero pages until used)
static C0RowKF* zrf_row; static int zrf_a; // the row and place of the cell being updated
static void zrf_update( float Jx, float Jy, float ee, float g, float pK ) { zrf_row->Update( zrf_a, Jx, Jy, ee, g, pK ); }
