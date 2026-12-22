// -------------------------------------------------------------
// sh_coupler.inc -- StepCoupler<NP>: a parameter optimizer with its own context.
//
// The component's cells keep their parameters and their own step rule; the
// coupler is indexed by a coarser context (a "row") and holds only the row's
// sums S of rho*d over its cells' steps d.  A cell's step d on parameter k
// moves every other cell j of its row by rho_k*d*w_j, w_j = 1/(1 + age_j*c).
// Lazily and exactly (age_j changes only at j's own update): each cell keeps
// its copy of S from its last update and takes w*(S - copy) before it predicts.
// Arrays start as zero pages.
// Default since 2m on C0 (ZRMC, 2k), C1 (YRMC) and M0 (XRMC), in place of C1's
// and M0's Kalman row filters; S0's (WRMC, per knot across nodes) loses to its
// group filter and stays off (R2-RESULTS.md sec.0m).
// -------------------------------------------------------------

template<int NP> struct StepCoupler {
  float* S;   // rows x NP: the sums of rho*d
  float* C;   // cells x NP: each cell's copy of its row's sums
  void Init( size_t rows, size_t cells ) {
    S = (float*)calloc( rows * NP, sizeof(float) ); C = (float*)calloc( cells * NP, sizeof(float) );
    if( !S || !C ) { fprintf( stderr, "StepCoupler: out of memory\n" ); exit(1); }
  }
  struct Ref { float* s; float* c; float x0[NP]; };
  // before the cell predicts: each parameter *p[k] takes w*(S - copy), boxed
  INLINE void Pull( Ref& r, size_t row, size_t cell, float* const* p, float w, const float* lo, const float* hi ) const {
    r.s = S + row * NP; r.c = C + cell * NP;
    for( int k=0; k<NP; k++ ) {
      const float g = r.s[k] - r.c[k];
      if( g != 0.0f ) *p[k] = clamp( *p[k] + w * g, lo[k], hi[k] );
      r.x0[k] = *p[k];
    }
  }
  // after the cell's update: its steps into the row's sums; its copy = the sums
  INLINE void Push( Ref& r, float* const* p, const float* rho ) const {
    for( int k=0; k<NP; k++ ) { const float d = *p[k] - r.x0[k]; r.s[k] += rho[k] * d; }
    for( int k=0; k<NP; k++ ) r.c[k] = r.s[k];
  }
  static float Age( uint age, int c ) { return c ? 1.0f / (1.0f + float(age) * (float(c) / 256.0f)) : 1.0f; }
};
