// -------------------------------------------------------------
// coupler.inc -- StepCoupler: the steps of a cell's parameters, shared with the
// cells of its row (a coarser context).  The row holds the sums S of rho*step;
// each cell a copy of S from its last update; before it predicts it takes
// w*(S - copy), w = 1/(1 + age*damp).  coder0/sh_coupler.inc has the reasons.
// -------------------------------------------------------------

template<class T> struct StepCoupler {
  enum { NP = T::NP };
  typedef typename T::Cell Cell;
  Sx<24>* S;                 // ROWS x NP
  Sx<24>* C;                 // cells x NP
  bool Init( size_t cells ) {
    S = (Sx<24>*)calloc( size_t( T::ROWS ) * NP, sizeof(Sx<24>) ); C = (Sx<24>*)calloc( cells * NP, sizeof(Sx<24>) );
    return S && C;
  }
  struct Ref { Sx<24> *s, *c; Fx<24> x0[NP]; };
  INLINE Ref Pull( uint c2, uint c1, uint cxt, uint cell, Cell& p ) const {
    Ref r; r.s = S + size_t( T::Row( c2, c1, cxt ) ) * NP; r.c = C + size_t( cell ) * NP;
    const Fx<24> w = T::DAMP[p.age];
    for( int k=0; k<NP; k++ ) {
      Sx<24>& x = T::Par( p, k );
      x = clamp( Fx<24>( x ) + mul<24>( w, Fx<24>( r.s[k] ) - r.c[k] ), T::Lo( k ), T::Hi( k ) );
      r.x0[k] = x;
    }
    return r;
  }
  INLINE void Push( const Ref& r, Cell& p ) const {
    for( int k=0; k<NP; k++ ) { r.s[k] = Fx<24>( r.s[k] ) + mul<24>( T::Rho( k ), Fx<24>( T::Par( p, k ) ) - r.x0[k] ); r.c[k] = r.s[k]; }
  }
};
constexpr AgeTab damp_tab( int c ) {           // 1/(1 + age*c/256)
  AgeTab t{};
  for( int i=0; i<AGES; i++ ) t.a[i] = i32( fx<24>( CFloat(256)/(CFloat(256) + CFloat(i)*CFloat(c)) ).v );
  return t;
}
constexpr Fx<8> rho( int k ) { return Fx<8>::raw( k ); }

// C0: a row = the cells of one node whose (c1, c2) differ in the low 6 bits of c2
struct C0Steps {
  enum { NP = 2, BITS = 6, ROWS = (65536 >> BITS)*255 };
  typedef C0_Cell Cell; typedef CP_C0 CP;
  static const AgeTab DAMP;
  static INLINE inline uint Row( uint c2, uint c1, uint cxt ) { return ((c1*256 + c2) >> BITS)*255 + cxt - 1; }
  static INLINE inline Sx<24>& Par( Cell& c, int k ) { return k==0 ? c.k.x.val : c.k.y.val; }
  static INLINE inline Fx<24> Lo( int k ) { return k==0 ? CP::XLO : CP::YLO; }
  static INLINE inline Fx<24> Hi( int k ) { return k==0 ? CP::XHI : CP::YHI; }
  static INLINE inline Fx<8>  Rho( int k ) { return k==0 ? rho( C0_ZRRM ) : rho( C0_ZRRK ); }
};
// C1: ... whose c1 differ in the low 4 bits
struct C1Steps {
  enum { NP = 2, BITS = 4, ROWS = (256 >> BITS)*255 };
  typedef C1_Cell Cell; typedef CP_C1 CP;
  static const AgeTab DAMP;
  static INLINE inline uint Row( uint, uint c1, uint cxt ) { return (c1 >> BITS)*255 + cxt - 1; }
  static INLINE inline Sx<24>& Par( Cell& c, int k ) { return k==0 ? c.k.x.val : c.k.y.val; }
  static INLINE inline Fx<24> Lo( int k ) { return k==0 ? CP::XLO : CP::YLO; }
  static INLINE inline Fx<24> Hi( int k ) { return k==0 ? CP::XHI : CP::YHI; }
  static INLINE inline Fx<8>  Rho( int k ) { return k==0 ? rho( C1_ZRRM ) : rho( C1_ZRRK ); }
};
// M0: (W, b, gamma); ... whose (c1>>6, c2) differ in the low 6 bits of c2
struct M0Steps {
  enum { NP = 3, BITS = 6, ROWS = (1024 >> BITS)*255 };
  typedef Mix2 Cell; typedef CP_M0 CP;
  static const AgeTab DAMP;
  static INLINE inline uint Row( uint c2, uint c1, uint cxt ) { return (((c1 >> 6)*256 + c2) >> BITS)*255 + cxt - 1; }
  static INLINE inline Sx<24>& Par( Cell& c, int k ) { return k==0 ? c.W : k==1 ? c.b : c.gm; }
  static INLINE inline Fx<24> Hi( int k ) { return k==0 ? CP::WBOX : k==1 ? CP::BBOX : CP::GBOX; }
  static INLINE inline Fx<24> Lo( int k ) { return -Hi( k ); }
  static INLINE inline Fx<8>  Rho( int k ) { return k==0 ? rho( M0_ZRRW ) : k==1 ? rho( M0_ZRRB ) : rho( M0_ZRRG ); }
};
KCONST AgeTab C0Steps::DAMP = damp_tab( C0_ZRAG );
KCONST AgeTab C1Steps::DAMP = damp_tab( C1_ZRAG );
KCONST AgeTab M0Steps::DAMP = damp_tab( M0_ZRAG );
