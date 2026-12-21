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
// Counter::C_Update calls crf_fn in place of the per-cell step; the caller
// points crf_row, crf_a and crf_x/crf_y at the row before C1's update.
// Default CRF 4, CRFR 4 (R2-RESULTS.md sec.0h): rho mw 0.56, ln K 0.70.
// On 2g's constants, rho 0.5: CRF 1 +25, CRF 2 -14, CRF 3 -163, CRF 4 -249;
// CRFR 8 -276, 16 -311 at +1250 / +3050 instructions per bit (CRFR 4: +550).
// The cells' own 2x2 P slots (mw.D, mw.R, k.D) go unused.
// -------------------------------------------------------------

struct C1RowKF {
  enum { R = CRF == 4 ? CRFR : 4, M = 2*R, MP = M*(M+1)/2 };
  float P[MP];        // the upper triangle of P, row by row: x0 y0 x1 y1 ...
  static int ix( int i, int j ) { if( i > j ) { int t = i; i = j; j = t; } return i*M - (i*(i-1))/2 + (j-i); }
  float& at( int i, int j ) { return P[ix(i,j)]; }

  static float rho( int k ) { return float( k==0 ? C1_CRRM : C1_CRRK ) / 256.0f; }
  static float p0( int k ) { return k==0 ? CP_C1::EKP0M : CP_C1::EKP0K; }
  static float qn( int k ) { return k==0 ? CP_C1::EKQM : CP_C1::EKQK; }

  void Init() {
    for( int i=0; i<MP; i++ ) P[i] = 0.0f;
    for( int k=0; k<2; k++ ) {
      const float v = p0(k), r = rho(k);
      for( int a=0; a<R; a++ ) for( int c=a; c<R; c++ ) at(a*2+k, c*2+k) = a==c ? v : v*r;
    }
  }

  // (c1, node cxt) -> row, the cell's place a, the members' C1 cell indices (-1: none)
  static uint RowOf( uint c1, uint cxt, int& a, int* idx ) {
    const uint n = cxt - 1;   // C1_cx[cxt]
    if( CRF == 3 ) {
      const uint m = cxt >> 2; a = int(cxt & 3);
      for( int i=0; i<R; i++ ) { uint cx = m*4 + uint(i); idx[i] = cx >= 1 && cx <= 255 ? int( c1*255 + cx - 1 ) : -1; }
      return c1*64 + m;
    }
    uint base, sh;   // c1 = base | (i << sh)
    if( CRF == 2 )      { a = int((c1 >> 5) & 3); base = c1 & 0x9F; sh = 5; }
    else if( CRF == 4 ) { a = int(c1 & (R-1));    base = c1 & ~uint(R-1); sh = 0; }
    else                { a = int(c1 >> 6);       base = c1 & 0x3F; sh = 6; }
    for( int i=0; i<R; i++ ) idx[i] = int( (base | (uint(i) << sh)) * 255 + n );
    const uint r6 = CRF == 2 ? ((c1 & 0x1F) | ((c1 >> 2) & 0x20)) : CRF == 4 ? (c1 / R) : (c1 & 0x3F);
    return r6*255 + n;
  }

  // the per-cell step of sh_counter.inc (CEKF, mw/K only) on the row's state
  void Update( int a, float Jx, float Jy, float ee, float g, float pK, float* const* xs, float* const* ys ) {
    const int o = a*2;
    at(o, o)     = fminf( at(o, o)     + CP_C1::EKQM * g, CP_C1::EKP0M );
    at(o+1, o+1) = fminf( at(o+1, o+1) + CP_C1::EKQK * g, CP_C1::EKP0K );
    const float ex = ee * Jx, ey = ee * Jy;
    float q[M], pg[M], s;
    for( int i=0; i<M; i++ ) { const float p0i = at(i, o), p1i = at(i, o+1); q[i] = p0i * Jx + p1i * Jy; pg[i] = p0i * ex + p1i * ey; }
    s = Jx * q[o] + Jy * q[o+1];
    const float hh = g * ( CEKH ? 0.0f : pK * (1.0f - pK) );
    const float k  = 1.0f / (1.0f + hh * fmaxf( s, 0.0f ));
    const float ks = CP_C1::EKSC * g * k, hk = hh * k;
    for( int c=0; c<R; c++ ) {
      *xs[c] = clamp( *xs[c] + pg[c*2]   * ks, CP_C1::MWXLO, CP_C1::MWXHI );
      *ys[c] = clamp( *ys[c] + pg[c*2+1] * ks, CP_C1::KYLO, CP_C1::KYHI );
    }
    for( int i=0, t=0; i<M; i++ ) { const float x = hk * q[i]; for( int j=i; j<M; j++, t++ ) P[t] -= x * q[j]; }
    for( int i=0; i<M; i++ ) at(i, i) = fmaxf( at(i, i), 1e-12f );
  }
};

static C1RowKF* CRK;                       // CRF: the C1 row filters
static C1RowKF* crf_row; static int crf_a; // the row and place of the cell being updated
static float* crf_x[C1RowKF::R]; static float* crf_y[C1RowKF::R];
static float crf_dummy[2];                 // the absent members of a CRF 3 row
static void crf_update( float Jx, float Jy, float ee, float g, float pK ) { crf_row->Update( crf_a, Jx, Jy, ee, g, pK, crf_x, crf_y ); }
