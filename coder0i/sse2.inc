// -------------------------------------------------------------
// sse2.inc -- an SSE stage of two inputs: a row of NBa x NBb counters ("knots")
// per context, uniform in the two input logits over [-LIMa, LIMa] x [-LIMb, LIMb];
// the output is bilinear in the logits of the four knots around the input point.
// It takes two logits and returns one and its derivatives by them, as the mixer
// does, so it fits in the mixer's place (USE_SSE2, mixstage.inc).
//
// coder0/sh_SSE2.inc has the forms; what sse.inc learned since holds here too:
//   - each knot is updated as a fractional event with its share as the weight,
//     and the end-to-end error enters without that share: one factor, not two;
//   - the knots' own error is that of the interpolated output;
//   - the ln K of a row's knots belongs to one Kalman filter (KnotFilter).  This is
//     not the last stage, so its error and its Fisher information are blended
//     from the stage's own and the final one, as in mix2.inc;
//   - no second-order traces.
//
// Knot (i, j) is c[ j*NBa + i ].  Order of the four: (i,j) (i+1,j) (i,j+1) (i+1,j+1).
// Bounds: those of sse.inc: the shares sum to 1, so sum |J| <= ZMAX; h <= 1/4, |e| <= 16.
// -------------------------------------------------------------

struct SSE2 {
  typedef CP_S2 CP;
  typedef Counter<CP> Cell;
  struct Row {
    KnotFilter<CP, 1> g;
    Cell c[CP::KMAX];
    uint used;
    // zeroed memory for the filter's vectors: calloc's is aligned to 16 only
    static void* operator new[]( size_t n, std::align_val_t al ) {
      char* const p = (char*)zeroed( n + size_t( al ) ), * const q = p + size_t( al ) - uintptr_t( p ) % size_t( al );
      return ((void**)q)[-1] = p, q;       // q-p >= 8: calloc's memory is aligned to 8 or 16, al to 32
    }
    static void operator delete[]( void* q, std::align_val_t ) { if( q ) free( ((void**)q)[-1] ); }
    void Init() {
      g.Init(); used = 1;
      for( int k=0; k<CP::NB; k++ ) c[k].Init( Fx<16>::raw( CP::SEEDS.a[k] ), Fx<16>::raw( CP::SEEDS.b[k] ) );
    }
  };
  struct Pred {
    typename Cell::Pred k[4];
    int    c[4];                 // the knots
    Fx<30> w[4], p;              // their shares; the output probability
    Fx<24> z, d[2];              // the output logit; its derivatives, |.| <= 16, 0 where that input's clip binds
    bool   free[4];              // the knot's logit clip does not bind
  };

  static INLINE inline Pred Predict( const Row& row, const Fx<24> (&in)[2] ) {
    const Fx<30> one = Fx<30>::one();
    Pred r; Fx<30> a, b; Fx<24> z[4];
    const int i = CP::AXA.place( in[0], a ), j = CP::AXB.place( in[1], b );
    for( int k=0; k<4; k++ ) {
      r.c[k] = (j + (k>>1))*CP::AXA.nb + i + (k&1);
      r.w[k] = mul<30>( k&1 ? a : one - a, k>>1 ? b : one - b );
      r.k[k] = row.c[ r.c[k] ].Predict( row.g.lnK[ r.c[k] ] );
      z[k]   = clip( r.k[k].z, CP::ZMAX );
      r.free[k] = abs( r.k[k].z ) < CP::ZMAX;
    }
    const Fx<24> d0 = z[1] - z[0], d1 = z[3] - z[2], lo = z[0] + mul<24>( a, d0 ), hi = z[2] + mul<24>( a, d1 );
    r.z = lo + mul<24>( b, hi - lo );
    r.p = squash( r.z );
    r.d[0] = CP::AXA.in( in[0] ) ? clip( mul<24>( CP::AXA.scale, d0 + mul<24>( b, d1 - d0 ) ), 16 ) : Fx<24>::zero();
    r.d[1] = CP::AXB.in( in[1] ) ? clip( mul<24>( CP::AXB.scale, hi - lo ), 16 ) : Fx<24>::zero();
    return r;
  }

  // ef = dL_final/dz, |ef| <= 16; hf = the final stage's Fisher information in z, <= 4
  static INLINE inline void Update( Row& row, const int bit, const Pred& r, const Fx<24> ef, const Fx<30> hf ) {
    const Fx<30> one = Fx<30>::one(); const Fx<24> zero = Fx<24>::zero();
    int ix[4], nz = 0; i32 J[4];
    for( int k=0; k<4; k++ ) {
      if( r.w[k] >= CP::GSKIP ) row.c[ r.c[k] ].Update( bit, r.k[k], r.p, Part{ max( r.w[k], CP::GMIN ) }, r.free[k] ? ef : zero );
      if( r.free[k] && r.w[k] > Fx<30>::zero() ) { ix[nz] = r.c[k]; J[nz++] = narrow( mul<26>( r.w[k], r.k[k].z ).v ); }
    }
    const Fx<30> eo = (bit ? Fx<30>::zero() : one) - r.p, own = mul<30>( r.p, one - r.p );
    row.g.Update( 0, nz, ix, J, mul<24>( one - CP::E2EK, eo ) - mul<24>( CP::E2EK, ef ),
                  min( own + mul<30>( CP::E2EK, hf - own ), Fx<30>::num( 1, 4 ) ) );
  }
};
