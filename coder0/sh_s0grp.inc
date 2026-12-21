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
// Default SRF 1 (R2-RESULTS.md sec.0): rho 0.80, RK0 0.041, RKS 2.30; -192 on
// the corpus, -343 on the holdout.  At rho 0.5 on 2h's constants: SRF 1 -179,
// 2 -93, 3 -71, 4 -182.
// -------------------------------------------------------------

struct S0GroupKF {
  enum { R = SRF == 2 ? 2 : SRF == 4 ? 8 : 4, MMAX = R*SSE_NB_MAX, MPMAX = MMAX*(MMAX+1)/2 };
  float th[MMAX];     // the group's ln K, (row a, knot i) at a*NB + i: the filter's own copy; a row's
                      // cells get theirs (Sync) before the row predicts, so an update writes here only
  float P[MPMAX];     // the upper triangle of P (M = R*NB), row by row
  static int ix( int i, int j ) { const int M = R*CP_S0::NB; if( i > j ) { int t = i; i = j; j = t; } return i*M - (i*(i-1))/2 + (j-i); }
  float& at( int i, int j ) { return P[ix(i,j)]; }

  static float rho() { return float(S0_RGR) / 256.0f; }
  static float s2() { return fmaxf( float(S0_RK0) / 65536.0f, 1e-9f ); }
  static float qn() { return float(S0_RKQ) / float(1<<30); }

  void Init() {
    const int NB = CP_S0::NB;
    for( int i=0; i<MPMAX; i++ ) P[i] = 0.0f;
    const float v = s2(), r = rho();
    for( int a=0; a<R; a++ ) for( int c=a; c<R; c++ ) for( int i=0; i<NB; i++ ) at(a*NB+i, c*NB+i) = a==c ? v : v*r;
  }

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
    const int NB = CP_S0::NB, M = R*NB, o = a*NB; const float v = qn();
    if( v != 0.0f ) {   // noise on the event row's diagonal, capped at P0 (2e: P only shrinks when q = 0)
      const float cap = s2();
      for( int i=0; i<NB; i++ ) at(o+i, o+i) += v;
      for( int i=0; i<NB; i++ ) {
        const float d = at(o+i, o+i);
        if( d > cap ) {
          const float f = sqrtf( cap / d );
          for( int k=0; k<M; k++ ) if( k != o+i ) at(o+i, k) *= f;
          float& dd = at(o+i, o+i); dd *= f; dd *= f;
        }
      }
    }
    int ixs[2]; float Jv[2]; int nz = 0;
    if( pr.sh0 != 0.0f ) { ixs[nz] = o + pr.j;   Jv[nz] = pr.sh0 * pr.pr0.z; nz++; }
    if( pr.sh1 != 0.0f ) { ixs[nz] = o + pr.j+1; Jv[nz] = pr.sh1 * pr.pr1.z; nz++; }
    if( nz == 0 ) return;
    float qv[MMAX], s = 0.0f;
    for( int i=0; i<M; i++ ) qv[i] = 0.0f;
    for( int k=0; k<nz; k++ ) {   // column c of the packed upper triangle: (i, c) steps by M-1-i, then row c
      const int c = ixs[k]; const float jv = Jv[k]; int pos = c;
      for( int i=0; i<c; i++ ) { qv[i] += P[pos] * jv; pos += M - 1 - i; }
      for( int i=c; i<M; i++ ) qv[i] += P[pos + (i - c)] * jv;
    }
    for( int k=0; k<nz; k++ ) s += Jv[k] * qv[ixs[k]];
    const float kk = 1.0f / (1.0f + h * fmaxf( s, 0.0f ));
    const float ek = float(S0_RKS) / 256.0f * e * kk, hk = h * kk;
    for( int i=0; i<M; i++ ) th[i] = clamp( th[i] + qv[i] * ek, CP_S0::KYLO, CP_S0::KYHI );
    for( int i=0, t=0; i<M; i++ ) {
      const float x = hk * qv[i];
      P[t] = fmaxf( P[t] - x * qv[i], 1e-12f ); t++;
      for( int k=i+1; k<M; k++, t++ ) P[t] -= x * qv[k];
    }
  }
};

static S0GroupKF* SGK;                           // SRF: the S0 group filters (256: by group id)
