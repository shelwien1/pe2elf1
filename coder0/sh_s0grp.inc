// -------------------------------------------------------------
// sh_s0grp.inc -- SRF (068r2j): one Kalman filter across a group of S0 rows.
//
// Since 2e, the ln K of an S0 row's NB knots are learned by one Kalman
// filter per row (sh_rowkf.inc, RKF 1), covariance NB x NB.  SRF groups the
// rows (the bit-tree nodes 1..255) into sets of R that differ in one field
// and learns the group's R*NB ln K with one covariance:
//   SRF 1: the node's low 2 bits (the 4 nodes 4m..4m+3: a node's
//          grandchildren, the last two coded bits; nodes 1..3 make a row of 3)
//   SRF 2: the node's low bit (the 2 children of node m), R = 2
//   SRF 4: the node's low 3 bits (the 8 great-grandchildren of node m), R = 8
//   SRF 3: the top 2 bits of the coded prefix (bits 7 and 6 of the byte) at
//          depth 2 and below; the nodes 1, 2, 3 are rows of their own
// The prior is P0_K * ((1-rho) I_R + rho 11') (x) I_NB: one knot's ln K is
// correlated across the group's rows (S0_RGR), and the knots of a row are
// not (2e: rho 0 along the row).  The event, noise and caps are 2e's, on
// the event row: rho = 0 reproduces RKF 1 exactly.
// Default SRF 1 (R2-RESULTS.md sec.0j): rho 0.80, RK0 0.041, RKS 2.30; -192 on
// the corpus, -343 on the holdout.  At rho 0.5 on 2h's constants: SRF 1 -179,
// 2 -93, 3 -71, 4 -182.
// 2l: on RowFilter (sh_rowfilter.inc): member = row, entries = its NB knots' ln K.
// -------------------------------------------------------------

struct S0GrpT {   // RowFilter traits: member = S0 row, entries = its NB knots' ln K (one type)
  enum { R = SRF == 2 ? 2 : SRF == 4 ? 8 : 4, MMAX = R*SSE_NB_MAX, PER_ENTRY = 0, CLAMP_S = 1 };
  static int NE() { return CP_S0::NB; }
  static float p0( int )  { return fmaxf( float(S0_RK0) / 65536.0f, 1e-9f ); }
  static float rho( int ) { return float(S0_RGR) / 256.0f; }
  static float qn( int )  { return float(S0_RKQ) / float(1<<30); }
  static float th0( int ) { return 0.0f; }   // init loads the cells' ln K
  static float lo( int )  { return CP_S0::KYLO; }
  static float hi( int )  { return CP_S0::KYHI; }
};

struct S0GroupKF : RowFilter<S0GrpT> {
  // node (1..255) -> group, the node's place a, the members' nodes (0: none)
  static uint GroupOf( uint node, int& a, uint* mem ) {
    if( SRF == 3 ) {
      int d = 0; while( (2u << d) <= node ) d++;   // depth: node in [2^d, 2^(d+1))
      if( d < 2 ) { a = 0; mem[0] = node; for( int i=1; i<R; i++ ) mem[i] = 0; return node; }
      const uint sh = uint(d - 2), base = node & ~(3u << sh) | (1u << d);
      a = int((node >> sh) & 3);
      for( int i=0; i<R; i++ ) mem[i] = base | (uint(i) << sh);
      return base;
    }
    const uint b = SRF == 2 ? 1 : SRF == 4 ? 3 : 2, m = node >> b;
    a = int(node & ((1u << b) - 1));
    for( int i=0; i<R; i++ ) { const uint n = (m << b) | uint(i); mem[i] = n >= 1 && n <= 255 ? n : 0; }
    return m;
  }

  void Sync( int a, SSE_Cell* row ) const { for( int i=0; i<CP_S0::NB; i++ ) row[i].k_state.val = th[a*CP_S0::NB + i]; }

  // 2e's update (sh_rowkf.inc, RKF 1) on the group's state; a = the event row
  void Update( int a, const SSE_Pred<CP_S0>& pr, float e, float h ) {
    const int NB = CP_S0::NB, o = a*NB; const float v = S0GrpT::qn(0);
    if( v != 0.0f ) kf.NoiseScale( M(), o, NB, v, S0GrpT::p0(0) );   // 2e: P only shrinks when q = 0
    int ixs[2]; float Jv[2]; int nz = 0;
    if( pr.sh0 != 0.0f ) { ixs[nz] = o + pr.j;   Jv[nz] = pr.sh0 * pr.pr0.z; nz++; }
    if( pr.sh1 != 0.0f ) { ixs[nz] = o + pr.j+1; Jv[nz] = pr.sh1 * pr.pr1.z; nz++; }
    if( nz == 0 ) return;
    Step( nz, ixs, Jv, 0, e, float(S0_RKS) / 256.0f, h );
  }
};

static S0GroupKF* SGK;                           // SRF: the S0 group filters (256: by group id)
