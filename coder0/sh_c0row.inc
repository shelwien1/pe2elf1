// -------------------------------------------------------------
// sh_c0row.inc -- ZRF (068r2k, dropped): one Kalman filter across a row of C0 cells.
// Off by default; build with -DZRF=n -DZRMC=0.  It loses (R2-RESULTS.md sec.0.2):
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
// -------------------------------------------------------------

struct ALIGN(64) C0RowKF {
  enum { R = 4, M = 2*R, MP = M*(M+1)/2 };
  float th[M];        // x0 y0 x1 y1 ...: the cells' mw logit and ln K
  float P[MP];        // the upper triangle of P, row by row
  float pad[48 - M - MP];
  static int ix( int i, int j ) { if( i > j ) { int t = i; i = j; j = t; } return i*M - (i*(i-1))/2 + (j-i); }
  float& at( int i, int j ) { return P[ix(i,j)]; }

  static float rho( int k ) { return float( k==0 ? C0_ZRRM : C0_ZRRK ) / 256.0f; }
  static float p0( int k ) { return k==0 ? CP_C0::EKP0M : CP_C0::EKP0K; }

  void Touch() {
    if( P[0] != 0.0f ) return;
    for( int a=0; a<R; a++ ) { th[a*2] = CP_C0::MWX0; th[a*2+1] = CP_C0::KY0; }
    for( int i=0; i<MP; i++ ) P[i] = 0.0f;
    for( int k=0; k<2; k++ ) {
      const float v = p0(k), r = rho(k);
      for( int a=0; a<R; a++ ) for( int c=a; c<R; c++ ) at(a*2+k, c*2+k) = a==c ? v : v*r;
    }
  }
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

  // the per-cell step of sh_counter.inc (CEKF, mw/K only) on the row's state
  void Update( int a, float Jx, float Jy, float ee, float g, float pK ) {
    const int o = a*2;
    at(o, o)     = fminf( at(o, o)     + CP_C0::EKQM * g, CP_C0::EKP0M );
    at(o+1, o+1) = fminf( at(o+1, o+1) + CP_C0::EKQK * g, CP_C0::EKP0K );
    const float ex = ee * Jx, ey = ee * Jy;
    float q[M], pg[M], s;
    for( int i=0; i<M; i++ ) { const float p0i = at(i, o), p1i = at(i, o+1); q[i] = p0i * Jx + p1i * Jy; pg[i] = p0i * ex + p1i * ey; }
    s = Jx * q[o] + Jy * q[o+1];
    const float hh = g * ( CEKH ? 0.0f : pK * (1.0f - pK) );
    const float k  = 1.0f / (1.0f + hh * fmaxf( s, 0.0f ));
    const float ks = CP_C0::EKSC * g * k, hk = hh * k;
    for( int c=0; c<R; c++ ) {   // a member is boxed once it moves (C0's initial mw may lie outside the box)
      if( c == a || pg[c*2]   != 0.0f ) th[c*2]   = clamp( th[c*2]   + pg[c*2]   * ks, CP_C0::MWXLO, CP_C0::MWXHI );
      if( c == a || pg[c*2+1] != 0.0f ) th[c*2+1] = clamp( th[c*2+1] + pg[c*2+1] * ks, CP_C0::KYLO, CP_C0::KYHI );
    }
    for( int i=0, t=0; i<M; i++ ) { const float x = hk * q[i]; for( int j=i; j<M; j++, t++ ) P[t] -= x * q[j]; }
    for( int i=0; i<M; i++ ) at(i, i) = fmaxf( at(i, i), 1e-12f );
  }
};
static_assert( sizeof(C0RowKF) == 192, "C0RowKF: 3 cache lines" );

static C0RowKF* ZRK;                       // ZRF: the C0 row filters (zero pages until used)
static C0RowKF* zrf_row; static int zrf_a; // the row and place of the cell being updated
static void zrf_update( float Jx, float Jy, float ee, float g, float pK ) { zrf_row->Update( zrf_a, Jx, Jy, ee, g, pK ); }
