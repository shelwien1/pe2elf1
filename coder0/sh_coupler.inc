// -------------------------------------------------------------
// sh_coupler.inc -- StepCoupler: a parameter optimizer with its own context.
//
// The component's cells keep their parameters and their own step rule; the
// coupler is indexed by a coarser context (a "row") and holds only the row's
// sums S of rho*d over its cells' steps d.  A cell's step d on parameter k
// moves every other cell j of its row by rho_k*d*w_j, w_j = 1/(1 + age_j*c).
// Lazily and exactly (age_j changes only at j's own update): each cell keeps
// its copy of S from its last update and takes w*(S - copy) before it predicts.
// Arrays start as zero pages.
//
// The traits T: Cell and its NP parameters par(cell, k) with boxes lo(k),
// hi(k); rho(k) and the age damping c (IDX knobs ZRR*, ZRAG); ROWS and
// Row(c2, c1, cxt).  Default since 2m on C0 (ZRMC, 2k), C1 (YRMC) and M0 (XRMC),
// in place of C1's and M0's Kalman row filters (R2-RESULTS.md sec.0m).
// ON = false: no coupling, the calls compile to nothing.
// -------------------------------------------------------------

template<class T, bool ON> struct StepCoupler {
  enum { NP = T::NP };
  typedef typename T::Cell Cell;
  float* S;   // ROWS x NP: the sums of rho*d
  float* C;   // cells x NP: each cell's copy of its row's sums
  void Init( size_t cells ) {
    S = (float*)calloc( size_t(T::ROWS) * NP, sizeof(float) ); C = (float*)calloc( cells * NP, sizeof(float) );
    if( !S || !C ) { fprintf( stderr, "StepCoupler: out of memory\n" ); exit(1); }
  }
  struct Ref { Cell* p; float* s; float* c; float x0[NP]; };
  // before the cell predicts: each parameter takes w*(S - copy), boxed
  INLINE Ref Pull( uint c2, uint c1, uint cxt, uint cell, Cell& p ) const {
    Ref r; r.p = &p; r.s = S + size_t( T::Row( c2, c1, cxt ) ) * NP; r.c = C + size_t(cell) * NP;
    const float w = 1.0f / (1.0f + float(p.age) * (float(T::damp()) / 256.0f));
    for( int k=0; k<NP; k++ ) {
      float& x = T::par( p, k );
      const float g = r.s[k] - r.c[k];
      if( g != 0.0f ) x = clamp( x + w * g, T::lo(k), T::hi(k) );
      r.x0[k] = x;
    }
    return r;
  }
  // after the cell's update: its steps into the row's sums; its copy = the sums
  INLINE void Push( const Ref& r ) const {
    for( int k=0; k<NP; k++ ) { r.s[k] += float(T::rho(k)) / 256.0f * (T::par( *r.p, k ) - r.x0[k]); r.c[k] = r.s[k]; }
  }
};
template<class T> struct StepCoupler<T, false> {
  struct Ref {};
  void Init( size_t ) {}
  Ref  Pull( uint, uint, uint, uint, typename T::Cell& ) const { return Ref(); }
  void Push( const Ref& ) const {}
};

// a counter's (mw logit, ln K)
template<class CP> struct CounterSteps {
  enum { NP = 2 };
  typedef Counter<CP> Cell;
  static float& par( Cell& c, int k ) { return k==0 ? c.mw_state.val : c.k_state.val; }
  static float lo( int k ) { return k==0 ? CP::MWXLO : CP::KYLO; }
  static float hi( int k ) { return k==0 ? CP::MWXHI : CP::KYHI; }
};
// C0: a row = the cells of one node whose (c1, c2) differ only in the low ZRMB bits
struct C0Steps : CounterSteps<CP_C0> {
  enum { ROWS = ((65535u >> ZRMB) + 1) * 255 };
  static uint Row( uint c2, uint c1, uint cxt ) { return ((c1*256 + c2) >> ZRMB)*255 + cxt - 1; }
  static int  rho( int k ) { return k==0 ? C0_ZRRM : C0_ZRRK; }
  static int  damp() { return C0_ZRAG; }
};
// C1: ... whose c1 differ only in the low YRMB bits
struct C1Steps : CounterSteps<CP_C1> {
  enum { ROWS = ((255u >> YRMB) + 1) * 255 };
  static uint Row( uint, uint c1, uint cxt ) { return (c1 >> YRMB)*255 + cxt - 1; }
  static int  rho( int k ) { return k==0 ? C1_ZRRM : C1_ZRRK; }
  static int  damp() { return C1_ZRAG; }
};
// M0: (W, b, gamma); ... whose (c1>>6, c2) differ only in the low XRMB bits
struct M0Steps {
  enum { NP = 3, ROWS = ((1023u >> XRMB) + 1) * 255 };
  typedef Mix2<CP_M0> Cell;
  static float& par( Cell& c, int k ) { return k==0 ? c.w.val : k==1 ? c.b.val : c.gm.val; }
  static float hi( int k ) { return k==0 ? CP_M0::Wclip : k==1 ? CP_M0::Bclip : CP_M0::GB; }
  static float lo( int k ) { return -hi(k); }
  static uint Row( uint c2, uint c1, uint cxt ) { return (((c1 >> 6)*256 + c2) >> XRMB)*255 + cxt - 1; }
  static int  rho( int k ) { return k==0 ? M0_ZRRW : k==1 ? M0_ZRRB : M0_ZRRG; }
  static int  damp() { return M0_ZRAG; }
};
