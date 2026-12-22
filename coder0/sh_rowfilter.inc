// -------------------------------------------------------------
// sh_rowfilter.inc -- the Kalman row filters' common code (068r2l).
//
// A row filter learns the parameters of a row of R cells (the members) with
// one covariance P, so that one member's evidence moves the others.  Each
// member still predicts from its own parameters: the row couples only the
// learning.  Five filters use it:
//   sh_mixrow.inc  MRF  M0 (W, b, gamma), rows of 4 cells        (2g)
//   sh_c1row.inc   CRF  C1 (mw logit, ln K), rows of 4 cells     (2h)
//   sh_s0grp.inc   SRF  S0 ln K of the NB knots, groups of rows  (2j)
//   sh_rowkf.inc   RKF  S0 ln K / mw of one row's knots          (2e, 2i)
//   sh_c0row.inc   ZRF  C0 (mw logit, ln K), rows of 4 (dropped, 2k)
//
// PackedKF<MMAX>: the covariance, M x M (M <= MMAX at run time), as the
// packed upper triangle, and the filter's matrix steps:
//   priors     exchangeable across members, P0_k ((1-rho_k) I + rho_k 11') per
//              entry type k (PriorExch); smooth along a block, v*r^|i-j| (PriorToeplitz)
//   noise      P_ii = min(P_ii + q, P0) (NoiseMin); P_ii += q, then row and
//              column i scaled by sqrt(P0/P_ii) where P_ii > P0 (NoiseScale, CapScale)
//   gain       q = P J (and P (J o E)) over rows lo..hi-1, J sparse (Gain, Quad)
//   downdate   P -= hk q q', the diagonal floored at 1e-12 (Downdate), or a sum
//              of up to three rank-1 terms in one pass (DowndateSqrt)
// RowFilter<T>: a record of R members x NE entries, entry (a, k) at a*NE + k:
// the members' parameters th (the filter's own copy: a member's cell gets
// them from Sync before it predicts) and P.  Its Step is the event:
//   q = P J,  s = J'q,  k = 1/(1 + h s),  th += kappa*k*P(J o E) (T::PER_ENTRY)
//   or th += kappa*e*k*q,  P -= h*k*q q'.
// The traits T give R, MMAX, NE(), the entry types' p0, rho, qn, th0, lo, hi,
// PER_ENTRY and CLAMP_S (s at least 0 in k).  The arithmetic is each filter's
// as it was, operation for operation: every switch gives its earlier streams.
// -------------------------------------------------------------

template<int MMAX> struct PackedKF {
  enum { MPMAX = MMAX*(MMAX+1)/2 };
  float P[MPMAX];   // the upper triangle, row by row: (i, j), i <= j, at i*M - i(i-1)/2 + (j-i)

  static int ix( int M, int i, int j ) { if( i > j ) { int t = i; i = j; j = t; } return i*M - (i*(i-1))/2 + (j-i); }
  static int dx( int M, int i ) { return i*M - (i*(i-1))/2; }   // (i, i); (i+1, i+1) is M-i further
  float& at( int M, int i, int j )       { return P[ix(M, i, j)]; }
  float  at( int M, int i, int j ) const { return P[ix(M, i, j)]; }

  void Zero() { for( int i=0; i<MPMAX; i++ ) P[i] = 0.0f; }
  // R members of NE entries: (a*NE+k, c*NE+k) = p0(k) * (a==c ? 1 : rho(k)); the rest 0
  void PriorExch( int R, int NE, float (*p0)( int ), float (*rho)( int ) ) {
    const int M = R*NE;
    for( int k=0; k<NE; k++ ) {
      const float v = p0(k), r = rho(k);
      for( int a=0; a<R; a++ ) for( int c=a; c<R; c++ ) at(M, a*NE+k, c*NE+k) = a==c ? v : v*r;
    }
  }
  // the block o..o+n-1: (o+i, o+j) = v*r[|i-j|]; += with Add
  void PriorToeplitz( int M, int o, int n, float v, const float* r ) {
    for( int i=0; i<n; i++ ) for( int j=i; j<n; j++ ) at(M, o+i, o+j) = v * r[j-i];
  }
  void AddToeplitz( int M, int o, int n, float v, const float* r ) {
    for( int i=0; i<n; i++ ) for( int j=i; j<n; j++ ) at(M, o+i, o+j) += v * r[j-i];
  }
  void ScaleAll( int M, float g ) { for( int t=0; t<M*(M+1)/2; t++ ) P[t] *= g; }

  INLINE void NoiseMin( int M, int i, float q, float cap ) { float& d = P[dx(M, i)]; d = fminf( d + q, cap ); }
  // where P_ii > cap: row and column i scaled by f = sqrt(cap/P_ii), so P_ii = P_ii*f*f
  void CapScale( int M, int i, float cap ) { CapScaleAt( M, i, dx(M, i), cap ); }
  INLINE void CapScaleAt( int M, int i, int t, float cap ) {   // t = (i, i)
    const float d = P[t];
    if( d > cap ) {
      const float f = sqrtf( cap / d );
      for( int k=0; k<M; k++ ) if( k != i ) at(M, i, k) *= f;
      P[t] *= f; P[t] *= f;
    }
  }
  // q on the diagonal of o..o+n-1, then the caps
  INLINE void NoiseScale( int M, int o, int n, float q, float cap ) {
    const int t0 = dx(M, o);
    for( int i=0, t=t0; i<n; t += M-o-i, i++ ) P[t] += q;
    for( int i=0, t=t0; i<n; t += M-o-i, i++ ) CapScaleAt( M, o+i, t, cap );
  }

  // q_i = sum_k P(i, c_k) J_k and, with PG, pg_i = sum_k P(i, c_k) JE_k, for
  // i = lo..hi-1, summed from 0 in the order of k; column c_k read
  // incrementally (above the diagonal (i, c) steps by M-1-i, then along row c)
  template<bool PG> INLINE void Gain( int M, int lo, int hi, int nz, const int* __restrict c, const float* __restrict J, float* __restrict q,
                               const float* __restrict JE = 0, float* __restrict pg = 0 ) const {
    if( MMAX <= 12 ) {   // small: all columns in one pass over the rows (the same sums, in registers)
      int pos[4];
      for( int k=0; k<nz; k++ ) pos[k] = ix(M, lo, c[k]);
      for( int i=lo; i<hi; i++ ) {
        float a = 0.0f, b = 0.0f;
        for( int k=0; k<nz; k++ ) { const float p = P[pos[k]]; a += p * J[k]; if( PG ) b += p * JE[k]; pos[k] += i < c[k] ? M - 1 - i : 1; }
        q[i] = a; if( PG ) pg[i] = b;
      }
      return;
    }
    for( int i=lo; i<hi; i++ ) q[i] = 0.0f;
    if( PG ) for( int i=lo; i<hi; i++ ) pg[i] = 0.0f;
    for( int k=0; k<nz; k++ ) {
      const int cc = c[k]; const float jv = J[k], je = PG ? JE[k] : 0.0f;
      int i = lo;
      if( i < cc ) {
        int pos = ix(M, i, cc); const int e = cc < hi ? cc : hi;
        for( ; i<e; i++ ) { const float p = P[pos]; q[i] += p * jv; if( PG ) pg[i] += p * je; pos += M - 1 - i; }
      }
      const int base = ix(M, cc, cc) - cc;
      for( ; i<hi; i++ ) { const float p = P[base + i]; q[i] += p * jv; if( PG ) pg[i] += p * je; }
    }
  }
  // column c: out_i = P(i, c), i < M
  INLINE void Column( int M, int c, float* __restrict out ) const {
    int pos = c;
    for( int i=0; i<c; i++ ) { out[i] = P[pos]; pos += M - 1 - i; }
    const int base = dx(M, c) - c;
    for( int i=c; i<M; i++ ) out[i] = P[base + i];
  }
  static float Quad( int nz, const int* c, const float* J, const float* q ) {
    float s = 0.0f;
    for( int k=0; k<nz; k++ ) s += J[k] * q[c[k]];
    return s;
  }
  // P -= hk q q' on the block lo..hi-1, its diagonal floored at 1e-12
  INLINE void Downdate( int M, int lo, int hi, const float* __restrict q, float hk ) {
    float* __restrict p = P;
    if( lo == 0 && hi == M ) {   // the whole matrix: row by row in storage order, then the floor
      for( int i=0, t=0; i<M; i++ ) { const float x = hk * q[i]; for( int k=i; k<M; k++, t++ ) p[t] -= x * q[k]; }
      for( int i=0, d=0; i<M; d += M-i, i++ ) p[d] = fmaxf( p[d], 1e-12f );   // each entry is written once: the same as at once
      return;
    }
    for( int i=lo, d=dx(M, lo); i<hi; d += M-i, i++ ) {
      const float x = hk * q[i];
      p[d] = fmaxf( p[d] - x * q[i], 1e-12f );
      for( int k=i+1; k<hi; k++ ) p[d + (k-i)] -= x * q[k];
    }
  }
  // P -= sum_m wgt_m u_m u_m' (nu <= 3) in one pass, each u_m scaled by sqrt(wgt_m)
  // first (exactly symmetric terms); then the diagonal floored at 1e-12
  INLINE void DowndateSqrt( int M, int nu, float (* __restrict u)[MMAX], const float* wgt ) {
    for( int m=0; m<nu; m++ ) for( int i=0; i<M; i++ ) u[m][i] *= sqrtf( wgt[m] );
    for( int i=0, t=0; i<M; i++ ) {
      const float x0 = u[0][i], x1 = nu > 1 ? u[1][i] : 0.0f, x2 = nu > 2 ? u[2][i] : 0.0f;
      if( nu == 3 )      for( int j=i; j<M; j++, t++ ) P[t] -= x0*u[0][j] + x1*u[1][j] + x2*u[2][j];
      else if( nu == 2 ) for( int j=i; j<M; j++, t++ ) P[t] -= x0*u[0][j] + x1*u[1][j];
      else               for( int j=i; j<M; j++, t++ ) P[t] -= x0*u[0][j];
    }
    for( int i=0, d=0; i<M; d += M-i, i++ ) P[d] = fmaxf( P[d], 1e-12f );
  }
};

template<class T> struct RowFilter {
  enum { R = T::R, MMAX = T::MMAX };
  float th[MMAX];          // the members' parameters: (a, k) at a*NE + k
  PackedKF<MMAX> kf;       // their covariance

  static int NE() { return T::NE(); }
  static int M()  { return R * T::NE(); }

  void Init() {
    const int ne = NE();
    kf.Zero(); kf.PriorExch( R, ne, T::p0, T::rho );
    for( int a=0; a<R; a++ ) for( int k=0; k<ne; k++ ) th[a*ne + k] = T::th0(k);
  }
  bool Fresh() const { return kf.P[0] == 0.0f; }   // a zero page: not set up yet
  void Touch() { if( Fresh() ) Init(); }

  // member a's diagonal: P_ii = min(P_ii + qn_k*g, P0_k)
  void NoiseMin( int a, float g ) { const int ne = NE(), m = M(); for( int k=0; k<ne; k++ ) kf.NoiseMin( m, a*ne + k, T::qn(k) * g, T::p0(k) ); }

  // the default write: th_i += g*sc, boxed by its entry type
  void Put( int i, int k, float g, float sc ) { th[i] = clamp( th[i] + g * sc, T::lo(k), T::hi(k) ); }
  INLINE void PutAll( const float* __restrict g, float sc ) {
    const int ne = NE();
    for( int i=0; i<R*ne; i++ ) th[i] = clamp( th[i] + g[i] * sc, T::lo(i % ne), T::hi(i % ne) );
  }

  // the event: nz entries (c_j, J_j); E_j their errors (PER_ENTRY) or e for all;
  // put(i, k, g_i, scale) writes th_i (default: Put); returns k
  // DEF: the default write (PutAll), else put(i, k, g_i, scale) per entry
  template<bool DEF, class F> INLINE float StepT( int nz, const int* c, const float* J, const float* E, float e, float kappa, float h, F put ) {
    const int ne = NE(), m = M();
    float q[MMAX], pg[MMAX], JE[4];
    if( T::PER_ENTRY ) { for( int j=0; j<nz; j++ ) JE[j] = J[j] * E[j]; kf.template Gain<true>( m, 0, m, nz, c, J, q, JE, pg ); }
    else kf.template Gain<false>( m, 0, m, nz, c, J, q );
    const float s  = PackedKF<MMAX>::Quad( nz, c, J, q );
    const float kk = 1.0f / (1.0f + h * (T::CLAMP_S ? fmaxf( s, 0.0f ) : s));
    const float sc = T::PER_ENTRY ? kappa * kk : kappa * e * kk;
    const float* g = T::PER_ENTRY ? pg : q;
    if( DEF ) PutAll( g, sc );
    else for( int a=0; a<R; a++ ) for( int k=0; k<ne; k++ ) put( a*ne + k, k, g[a*ne + k], sc );
    kf.Downdate( m, 0, m, q, h * kk );
    return kk;
  }
  template<class F> float Step( int nz, const int* c, const float* J, const float* E, float e, float kappa, float h, F put ) {
    return StepT<false>( nz, c, J, E, e, kappa, h, put );
  }
  float Step( int nz, const int* c, const float* J, const float* E, float e, float kappa, float h ) {
    return StepT<true>( nz, c, J, E, e, kappa, h, []( int, int, float, float ) {} );
  }
};
