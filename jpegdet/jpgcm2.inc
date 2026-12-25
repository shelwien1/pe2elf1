// The coefficients of what is badly predicted, or not at all: another model for them.
//
// CoefModel takes the prediction as it is, or nearly so, and needs a few hundred
// blocks to learn how good it is.  Where there is little to see of B in A, most is to
// be known from B itself: from the blocks above and to the left, and the components
// before.  Here is more of that, which takes some thousand blocks to learn:
//
// - Where a coefficient is likely to be: by least squares, from 16 values around it,
//   for each component and frequency.  The prediction is one of these, others tell
//   how the neighbours continue at the edges of this block.
// - The DC comes last: with all others known the edges tell where it is.  There are
//   several ways to continue them, and each counts by how well it did lately.
// - A component after the first is, near any place, much like the first times
//   something: colours change slowly.  That factor (for the third component two, with
//   the second) is fitted to the blocks around and to what is known of this one.
//   It is what tells the colours of a picture that A has only in grey.
// - Distributions as in CoefModel, two at the prediction and one at that place; for the
//   components after the first one of the two is where the others put it.
// - More adaptive probabilities, and a second layer to mix them.
//
// Values are in 1/16, of the coefficients themselves.

static int  gd_tab[TL_MAX+1];           // -t*d(tail)/dt, of 1<<30: what a tail grows by with log(width)
static uint pn_tab[16385];              // 2^40/(p*(16384-p))
static uint rn_tab[8192];               // 2^32/i
enum { N_RATE = 4095 };
static word ra_tab[2][N_RATE+1];        // how much weights change after n times: first layer, second
static int  dc_tab[8][8];               // the basis at each pixel, of 1024: [pixel][frequency]
// Two blocks side by side as one, with the mean of each two pixels: [frequency][that of the
// first], of 2048; for the second the odd ones (of the sum) are negative
static const int hf_tab[8][8] = {
  { 1024,0,0,0,0,0,0,0 }, { 928,418,-71,19,0,-13,29,-83 }, { 0,1004,0,0,0,0,0,-200 }, { -326,794,486,-83,0,55,-201,-158 },
  { 0,0,946,0,0,0,-392,0 }, { 218,-354,727,418,0,-279,-301,70 }, { 0,0,0,851,0,-569,0,0 }, { -185,279,-355,737,0,-493,147,-55 }
};

static void init_tables2( void ) {
  static const short c[9] = { 1448,1420,1338,1204,1024,805,554,282,0 };      // sqrt(2)*cos(i*pi/16)*1024
  uint i,j;
  if( rn_tab[1] ) return;
  for( i=0; i<=TL_MAX; i++ ) {
    const uint a = i ? i-1 : 0, b = i<TL_MAX ? i+1 : uint(TL_MAX);
    gd_tab[i] = int( qword(tl_tab[a]-tl_tab[b])*i/(b-a) );
  }
  for( i=0; i<=16384; i++ ) { const uint p = i<1 ? 1 : i>16383 ? 16383 : i; pn_tab[i] = uint( (qword(1)<<40)/(p*(16384-p)) ); }
  for( i=0; i<8; i++ ) for( j=0; j<8; j++ ) {
    const uint a = (i*2+1)*j%32, b = a>16 ? 32-a : a;        // cos(a*pi/16)
    dc_tab[i][j] = j==0 ? 1024 : b<=8 ? c[b] : -c[16-b];
  }
  for( i=0; i<=N_RATE; i++ ) { ra_tab[0][i] = word( 32+600*16/(i+16) ); ra_tab[1][i] = word( 8+60*16/(i+16) ); }
  for( i=8192; i-->0; ) rn_tab[i] = i>1 ? uint( (qword(1)<<32)/i ) : ~0u;
}

// log2(x), of 65536; x>0
static int log2_16( uint x ) {
  const uint n = nbits(x)-1, m = n>=12 ? (x>>(n-12))&4095 : (x<<(12-n))&4095;
  return int( (n<<16)+65536-co_tab[(4096+m)>>1] );
}

//=============================================================================
// y from x[N], by weights that are fitted to all there was, what is long ago less.
//=============================================================================

struct Least {
  enum { N = 16, LB = 16, W_MAX = 1<<20 };                   // LB: samples before the weights are made anew
  sqword A[N][N], b[N], yy;             // sums of products, of 1/16
  int    w[N];                          // of 65536
  short  xs[LB][N], ys[LB];
  uint   n,total,next, in;              // in: samples in the sums
  void init( void ) { memset( this, 0, sizeof(*this) ); next = 1; }
  static short lim( int x ) { return short( x<-32767 ? -32767 : x>32767 ? 32767 : x ); }
  static void lim( const int* x, short* o ) {
#if F_AVX2
    st( o, _mm256_max_epi16( _mm256_set1_epi16( -32767 ), _mm256_permute4x64_epi64( _mm256_packs_epi32( ld( x ), ld( x+8 ) ), 0xD8 ) ) );
#else
    uint i; for( i=0; i<N; i++ ) o[i] = lim( x[i] );
#endif
  }
  // What y was, for x.  prior: how much is held against weights that are not 0, in
  // terms of what y varies by.
  void add( const short* x, int y, uint sweeps, uint f_dec, uint prior ) {
    memcpy( xs[n], x, sizeof(xs[n]) ); ys[n] = lim( y ); n++; total++;
    if( (total>=next) || (n==LB) ) solve( sweeps, f_dec, prior );
  }
  // What there is in the sums gets less by 1/2^f_dec for LB samples; before there are
  // as many the weights are made more often.
  void solve( uint sweeps, uint f_dec, uint prior ) {
    uint i,s; sqword v=0,g,mx; const uint dec = n==LB ? f_dec : 62;
    next = total+(total<LB ? (total+1)/2 : uint(LB));
    sums( dec );
    for( i=0; i<n; i++ ) v += int(ys[i])*ys[i];
    yy += v/16-(yy>>dec); in += n-uint(sqword(in)>>dec);
    mx = g = yy*prior/(in+1)+25;
    n = 0; memset( xs, 0, sizeof(xs) ); memset( ys, 0, sizeof(ys) );
    for( i=0; i<N; i++ ) if( A[i][i]>mx ) mx = A[i][i];
    for( s=0; (mx>>s)>=(1<<30); s++ );
    g = (g>>s)+1;
    while( sweeps-- ) for( i=0; i<N; i++ ) {                 // Gauss-Seidel, from the weights that there are
      if( A[i][i]==0 ) continue;
      const sqword d = (A[i][i]>>s)+g, m = d*(W_MAX*4);
      v = (b[i]>>s)*65536-g*w[i]-row( i, s );
      v = w[i]+(v>=m ? W_MAX*4 : v<=-m ? -W_MAX*4 : CoefModel::quotient( v, d ));
      w[i] = int( v<-W_MAX ? -W_MAX : v>W_MAX ? sqword(W_MAX) : v );
    }
  }
#if F_AVX2
  int predict( const short* x ) const {
    const I8 x0 = _mm256_cvtepi16_epi32( _mm_loadu_si128( (const __m128i*)x ) ), x1 = _mm256_cvtepi16_epi32( _mm_loadu_si128( (const __m128i*)(x+8) ) ), w0 = ld( w ), w1 = ld( w+8 );
    const I8 a = _mm256_add_epi64( _mm256_mul_epi32( x0, w0 ), _mm256_mul_epi32( _mm256_srli_epi64( x0, 32 ), _mm256_srli_epi64( w0, 32 ) ) );
    const I8 c = _mm256_add_epi64( _mm256_mul_epi32( x1, w1 ), _mm256_mul_epi32( _mm256_srli_epi64( x1, 32 ), _mm256_srli_epi64( w1, 32 ) ) );
    return int( sum_64( _mm256_add_epi64( a, c ) )>>16 );
  }
  void sums( uint dec ) {
    uint i,k; const uint m = (n+1)/2; I8 x[LB]; __m128i y[LB/2]; const __m128i sh = _mm_cvtsi32_si128( int(dec) );
    const I8 sign = _mm256_set1_epi64x( sqword(qword(1)<<63) ), top = _mm256_set1_epi64x( sqword( (qword(1)<<63)>>dec ) );
    for( k=0; k<m; k++ ) {                                   // two samples side by side
      const I8 a = ld( xs[k*2] ), c = ld( xs[k*2+1] ), p = _mm256_unpacklo_epi16( a, c ), q = _mm256_unpackhi_epi16( a, c );
      x[k*2] = _mm256_permute2x128_si256( p, q, 0x20 ); x[k*2+1] = _mm256_permute2x128_si256( p, q, 0x31 );  // 0..7, 8..15
      y[k] = _mm_set1_epi32( int( uint(word(ys[k*2]))|(uint(word(ys[k*2+1]))<<16) ) );
    }
    for( i=0; i<=N; i++ ) {
      sqword* o = i<N ? A[i] : b; I8 r[2]; r[0] = r[1] = _mm256_setzero_si256();
      for( k=0; k<m; k++ ) {
        const I8 c = i<N ? _mm256_set1_epi32( int( uint(word(xs[k*2][i]))|(uint(word(xs[k*2+1][i]))<<16) ) ) : _mm256_broadcastsi128_si256( y[k] );
        r[0] = _mm256_add_epi32( r[0], _mm256_srai_epi32( _mm256_madd_epi16( x[k*2], c ), 4 ) ); r[1] = _mm256_add_epi32( r[1], _mm256_srai_epi32( _mm256_madd_epi16( x[k*2+1], c ), 4 ) );
      }
      for( k=0; k<4; k++ ) {
        const I8 a = ld( o+k*4 ), z = _mm256_cvtepi32_epi64( k&1 ? _mm256_extracti128_si256( r[k/2], 1 ) : _mm256_castsi256_si128( r[k/2] ) );
        const I8 less = _mm256_sub_epi64( _mm256_srl_epi64( _mm256_xor_si256( a, sign ), sh ), top );        // a>>dec
        st( o+k*4, _mm256_add_epi64( _mm256_sub_epi64( a, less ), z ) );
      }
    }
  }
  // The sum of A[i][j]/2^s*w[j]; the quotients have less than 32 bits
  sqword row( uint i, uint s ) const {
    uint j; I8 z = _mm256_setzero_si256(); const __m128i sh = _mm_cvtsi32_si128( int(s) );
    for( j=0; j<N; j+=4 ) z = _mm256_add_epi64( z, _mm256_mul_epi32( _mm256_srl_epi64( ld( A[i]+j ), sh ), _mm256_cvtepi32_epi64( _mm_loadu_si128( (const __m128i*)(w+j) ) ) ) );
    return sum_64( z );
  }
#else
  int predict( const short* x ) const {
    uint i; sqword s=0;
    for( i=0; i<N; i++ ) s += sqword(w[i])*x[i];
    return int( s>>16 );
  }
  void sums( uint dec ) {
    uint i,j,k; int v;
    for( i=0; i<=N; i++ ) for( j=0; j<N; j++ ) {
      sqword& o = i<N ? A[i][j] : b[j];
      for( v=0,k=0; k<n; k+=2 ) v += shr( xs[k][j]*(i<N ? xs[k][i] : ys[k])+xs[k+1][j]*(i<N ? xs[k+1][i] : ys[k+1]), 4 );
      o += v-(o>>dec);
    }
  }
  sqword row( uint i, uint s ) const { uint j; sqword v=0; for( j=0; j<N; j++ ) v += (A[i][j]>>s)*w[j]; return v; }
#endif
};

//=============================================================================
// Weights for the inputs from several sets, others for what each of these comes to,
// and then how often it was so.
//=============================================================================

template <uint N, uint SETS> struct Mixer2 {
  enum { ONE = 65536, STEPS = 32 };
  int  *w,*f; uint *wn,*fn;             // weights, and how often they were used
  word* e;                              // [map][STEPS+1]: what came of a result
  uint set[SETS], fin, map;             // to use now
  int  out[SETS], res; word* at; uint part;
  void init( uint sets, uint fins, uint maps, const int* w0 ) {
    uint i,j;
    w = (int*)malloc( size_t(sets)*N*sizeof(int) ); wn = (uint*)calloc( sets, sizeof(uint) );
    f = (int*)malloc( size_t(fins)*SETS*sizeof(int) ); fn = (uint*)calloc( fins, sizeof(uint) );
    e = (word*)malloc( size_t(maps)*(STEPS+1)*sizeof(word) );
    if( !w || !wn || !f || !fn || !e ) out_of_memory();
    for( i=0; i<sets; i++ ) memcpy( w+size_t(i)*N, w0, N*sizeof(int) );
    for( i=0; i<fins*SETS; i++ ) f[i] = ONE/SETS;
    for( i=0; i<maps; i++ ) for( j=0; j<=STEPS; j++ ) e[i*(STEPS+1)+j] = word( squash( (int(j)*2-STEPS)*ST_MAX/STEPS ) );
  }
  void done( void ) { free(w); free(wn); free(f); free(fn); free(e); }
  static int lim( sqword s ) { return s<-ST_MAX ? -ST_MAX : s>ST_MAX ? int(ST_MAX) : int(s); }
  static int rate( const word* r, uint& n ) { const uint i = n; n += n<N_RATE; return r[i]; }
  uint last( void ) {
    uint j,a; sqword s=0; const int* v = f+size_t(fin)*SETS;
    for( j=0; j<SETS; j++ ) s += sqword(v[j])*out[j];
    res = lim( s>>16 );
    a = uint(res+ST_MAX)*(STEPS/2); part = a%ST_MAX*64/ST_MAX; a /= ST_MAX; if( a>=STEPS ) { a = STEPS-1; part = 64; }
    at = e+size_t(map)*(STEPS+1)+a;
    return (squash( res )+((at[0]*(64-part)+at[1]*part)>>6)+1)>>1;
  }
  void update_last( uint b ) {
    uint j; const int g = b ? 65535 : 0; int* v = f+size_t(fin)*SETS;
    const int d = ((b ? 65536 : 0)-int(squash( res )))*rate( ra_tab[1], fn[fin] );
    for( j=0; j<SETS; j++ ) v[j] += int( (sqword(out[j])*d+(1<<21))>>22 );
    at[0] = word( at[0]+(g-at[0])*int(64-part)/4096 ); at[1] = word( at[1]+(g-at[1])*int(part)/4096 );
  }
  int step( uint j, uint b ) { return ((b ? 65536 : 0)-int(squash( out[j] )))*rate( ra_tab[0], wn[set[j]] ); }
#if F_AVX2
  typedef I8 In;                        // of 64 bits each
  uint mix( const In* x ) {
    uint i,j;
    for( j=0; j<SETS; j++ ) {
      const int* v = w+size_t(set[j])*N; I8 z = _mm256_setzero_si256();
      for( i=0; i<N; i+=4 ) z = _mm256_add_epi64( z, _mm256_mul_epi32( _mm256_cvtepi32_epi64( _mm_loadu_si128( (const __m128i*)(v+i) ) ), x[i/4] ) );
      out[j] = lim( sum_64( z )>>16 );
    }
    return last();
  }
  void update( const In* x, uint b ) {
    uint i,j; const I8 half = _mm256_set1_epi64x( 1<<21 ), low = _mm256_setr_epi32( 0,2,4,6,0,2,4,6 );
    for( j=0; j<SETS; j++ ) {
      int* v = w+size_t(set[j])*N; const I8 d = _mm256_set1_epi32( step( j, b ) );
      for( i=0; i<N; i+=4 ) {
        __m128i* q = (__m128i*)(v+i); const I8 a = _mm256_srli_epi64( _mm256_add_epi64( _mm256_mul_epi32( x[i/4], d ), half ), 22 );
        _mm_storeu_si128( q, _mm_add_epi32( _mm_loadu_si128( q ), _mm256_castsi256_si128( _mm256_permutevar8x32_epi32( a, low ) ) ) );
      }
    }
    update_last( b );
  }
#else
  typedef int In;
  uint mix( const In* x ) {
    uint i,j; sqword s;
    for( j=0; j<SETS; j++ ) {
      const int* v = w+size_t(set[j])*N;
      for( s=0,i=0; i<N; i++ ) s += sqword(v[i])*x[i];
      out[j] = lim( s>>16 );
    }
    return last();
  }
  void update( const In* x, uint b ) {
    uint i,j;
    for( j=0; j<SETS; j++ ) { int* v = w+size_t(set[j])*N; const int d = step( j, b ); for( i=0; i<N; i++ ) v[i] += int( (sqword(x[i])*d+(1<<21))>>22 ); }
    update_last( b );
  }
#endif
};

//=============================================================================
// The coefficients.
//=============================================================================

struct CoefModel2 {
  enum {
    NX = 3, NC = 8, NIN = NX+1+NC,      // distributions, 1, adaptive probabilities
    NT = 131072+1024, NW = 16384,       // of a kind of these, and of widths
    NWAY = 10,                          // ways to tell the DC
    V_MAX = 1<<17, E_MAX = 1<<20, M_MAX = 32768*QF1,
  };
  typedef int Ways[NWAY+1];
  typedef sqword Sums[5];               // of products, for what component is in others: first*this, first^2, second*this, second^2, first*second
  const Frame* F;
  uint f_still;                         // nothing is learned from what is coded: to see what it would take; skip() has to be next
  // Of a component: a band and the row above, with a block to the left and one to the right
  struct Part {
    int  *v,*d,*e;                      // coefficients; what they are more than predicted; what they were missed by
    signed char* s;                     // steps from where it was expected
    byte *z;                            // how many of these are not 0, from each place on
    Ways *c;                            // what the ways to tell the DC were off by; 1 if they are there
    Sums *f,g;                          // of each block; and of all, what is long ago less
    int  *y;                            // the first component at the resolution of this one, if that is half (for the second only)
    int  late[NWAY];                    // as c, a mean of the last
    uint w,rows,row,first;              // row: done; first: there is nothing above
  } part[4];
  Least* ls;                            // for each component and frequency
  Width* wd; Prob* t;
  Mixer2<NIN,3> M;
  uint ctx[NC];
  // For a decision: the distributions' probabilities, what these change by with
  // log(width), of 1<<14, and which widths they are of; and the adaptive ones
  uint pr[NX]; int gr[NX]; uint wi[NX]; Prob* ct[NC];

  void init( const Frame* _F, uint band ) {
    static const int w0[NIN] = { 15400,16400,21200, 0, 5300,600,4000,1600,1600,4100,2100,2100 };                // about what they become
    uint i; F=_F; f_still=0; init_tables2();
    ls = (Least*)malloc( sizeof(Least)*F->nc*64 ); wd = (Width*)calloc( NX*NW, sizeof(Width) ); t = (Prob*)malloc( size_t(NC)*NT*sizeof(Prob) );
    if( !ls || !wd || !t ) out_of_memory();
    for( i=0; i<F->nc*64; i++ ) ls[i].init();
    for( i=0; i<NC*NT; i++ ) t[i].init();
    M.init( 4096, 64, 2048, w0 );
    for( i=0; i<F->nc; i++ ) {
      Part& P = part[i]; memset( &P, 0, sizeof(P) );
      P.w = F->c[i].bw+3; P.rows = F->c[i].v*band+1; P.first = 1; const size_t n = size_t(P.w)*P.rows;
      P.v = (int*)calloc( n, 64*sizeof(int) ); P.d = (int*)calloc( n, 64*sizeof(int) ); P.e = (int*)calloc( n, 64*sizeof(int) );
      P.s = (signed char*)calloc( n, 64 ); P.z = (byte*)calloc( n, 64 ); P.c = (Ways*)calloc( n, sizeof(Ways) ); P.f = (Sums*)calloc( n, sizeof(Sums) );
      if( i==1 && halves() ) { P.y = (int*)calloc( n, 64*sizeof(int) ); if( !P.y ) out_of_memory(); }
      if( !P.v || !P.d || !P.e || !P.s || !P.z || !P.c || !P.f ) out_of_memory();
    }
  }
  void done( void ) {
    uint i; free(ls); free(wd); free(t); M.done();
    for( i=0; i<F->nc; i++ ) { Part& P = part[i]; free(P.v); free(P.d); free(P.e); free(P.s); free(P.z); free(P.c); free(P.f); free(P.y); }
  }
  bool same( uint i, uint j ) const { return (F->c[i].h==F->c[j].h) && (F->c[i].v==F->c[j].v); }
  // The first component has twice the resolution of the second in a direction, or both
  bool halves( void ) const {
    const Comp &a = F->c[0], &b = F->c[1];
    return !same( 0, 1 ) && (a.h==b.h || a.h==b.h*2) && (a.v==b.v || a.v==b.v*2);
  }
  void next_row( uint i ) { part[i].row++; }
  // The last row of a band is above the next one.  This is done when that begins, as
  // the components after this one still want to see the last.
  template <class T> static void roll( T* p, size_t row, uint rows ) { memcpy( p, p+row*(rows-1), row*sizeof(T) ); memset( p+row, 0, row*(rows-1)*sizeof(T) ); }
  static void next_band( Part& P ) {
    const size_t n = P.w; P.row = 0; P.first = 0;
    roll( P.v, n*64, P.rows ); roll( P.d, n*64, P.rows ); roll( P.e, n*64, P.rows ); roll( P.s, n*64, P.rows ); roll( P.z, n*64, P.rows ); roll( P.c, n, P.rows ); roll( P.f, n, P.rows );
    if( P.y ) roll( P.y, n*64, P.rows );
  }

  static uint lim_p( qword p ) { return p<1 ? 1 : p>65535 ? 65535 : uint(p); }
  static int  lim_v( sqword x ) { return x<-V_MAX ? -V_MAX : x>V_MAX ? V_MAX : int(x); }
  static int  lim_m( sqword x ) { return x<-M_MAX ? -M_MAX : x>M_MAX ? M_MAX : int(x); }                      // so coef() has less than 1<<17 to tell
  static uint least_of( uint a, uint b ) { return a<b ? a : b; }
  static uint band_of( uint k ) { return least_of( (k&7)+(k>>3), 12 ); }
  static uint near3( int x ) { return least_of( uint(absi(x)), 3 ); }
  static uint near5( int x ) { return x<-1 ? 0 : x>1 ? 4 : uint(x+2); }

  // The part of each distribution beyond x (1/QF1 steps), of 1<<30; g is what that grows
  // by with log(width).  qe: the quantiser by 2^-width, of 1<<sh.
  static void tails( const int* x, const uint* qe, const uint* sh, uint* T, int* g ) {
#if F_AVX2
    const __m128i a = _mm_loadu_si128( (const __m128i*)x ), neg = _mm_srai_epi32( a, 31 ); const I8 most = _mm256_set1_epi64x( TL_MAX );
    I8 i = _mm256_srlv_epi64( _mm256_mul_epu32( _mm256_cvtepu32_epi64( _mm_abs_epi32( a ) ), _mm256_cvtepu32_epi64( _mm_loadu_si128( (const __m128i*)qe ) ) ), _mm256_cvtepu32_epi64( _mm_loadu_si128( (const __m128i*)sh ) ) );
    i = _mm256_blendv_epi8( i, most, _mm256_cmpgt_epi64( i, most ) );
    const __m128i u = _mm256_i64gather_epi32( (const int*)tl_tab, i, 4 ), v = _mm256_i64gather_epi32( gd_tab, i, 4 );
    _mm_storeu_si128( (__m128i*)T, _mm_blendv_epi8( u, _mm_sub_epi32( _mm_set1_epi32( (1<<30)+1 ), u ), neg ) );
    _mm_storeu_si128( (__m128i*)g, _mm_sub_epi32( _mm_xor_si128( v, neg ), neg ) );
#else
    uint j;
    for( j=0; j<4; j++ ) {
      const qword y = (qword( uint(absi(x[j])) )*qe[j])>>sh[j]; const uint i = y<TL_MAX ? uint(y) : uint(TL_MAX);
      T[j] = x[j]<0 ? (1u<<30)+1-tl_tab[i] : tl_tab[i]; g[j] = x[j]<0 ? -gd_tab[i] : gd_tab[i];
    }
#endif
  }
  // 2^46/b, for 0<b<2^31.  A quotient of doubles is not rounded up to a whole number: it
  // would have to be nearer to that than 1/b.
  static void inverse( const uint* b, qword* o ) {
#if F_AVX2
    const D4 one = _mm256_set1_pd( double(qword(1)<<52) );
    const D4 q = CoefModel::as_is( _mm256_floor_pd( _mm256_div_pd( _mm256_set1_pd( double(qword(1)<<46) ), _mm256_cvtepi32_pd( _mm_loadu_si128( (const __m128i*)b ) ) ) ) );
    st( o, _mm256_xor_si256( _mm256_castpd_si256( CoefModel::as_is( _mm256_add_pd( q, one ) ) ), _mm256_castpd_si256( one ) ) );
#else
    uint j; for( j=0; j<4; j++ ) o[j] = (qword(1)<<46)/b[j];
#endif
  }

  // One decision, for what is in pr and ct.
  uint decide( uint b, uint s0, uint s1, uint s2, uint fin, uint limit ) {
    uint j;
    M.set[0] = s0; M.set[1] = 1024+s1; M.set[2] = 2048+s2; M.fin = fin; M.map = s0<96 ? s0*8+(s1&7) : 1024+s0;
#if F_AVX2
    typedef uint Both __attribute__(( may_alias, aligned(2) ));                // p and n of a Prob
    #define S(j) st_tab[ct[j]->p]
    #define C(j) int(*(Both*)ct[j])
    I8 x[3];
    const I8 c = _mm256_setr_epi32( C(0), C(1), C(2), C(3), C(4), C(5), C(6), C(7) ), n = _mm256_srli_epi32( c, 16 );
    const __m128i n8 = _mm_min_epi16( _mm_packs_epi32( _mm256_castsi256_si128( n ), _mm256_extracti128_si256( n, 1 ) ), _mm_set1_epi16( 8 ) );
    __m128i d = _mm_mullo_epi16( _mm_setr_epi16( S(0), S(1), S(2), S(3), S(4), S(5), S(6), S(7) ), n8 );
    d = _mm_srai_epi16( _mm_add_epi16( d, _mm_srli_epi16( _mm_srai_epi16( d, 15 ), 13 ) ), 3 );                // /8, towards 0
    x[0] = _mm256_setr_epi64x( stretch( pr[0] ), stretch( pr[1] ), stretch( pr[2] ), 256 );
    x[1] = _mm256_cvtepi16_epi64( d ); x[2] = _mm256_cvtepi16_epi64( _mm_srli_si128( d, 8 ) );
    #undef S
    #undef C
    b = CO.bit( M.mix( x ), b ); if( f_still ) return b;
    M.update( x, b );
    // Prob.update: 24 bits are enough for the quotient, and what is added keeps whole ones whole
    const I8 a = _mm256_sub_epi32( _mm256_set1_epi32( b ? 65535 : 0 ), _mm256_and_si256( c, _mm256_set1_epi32( 65535 ) ) );
    const __m256 q = _mm256_div_ps( _mm256_cvtepi32_ps( _mm256_slli_epi32( a, 1 ) ), _mm256_cvtepi32_ps( _mm256_add_epi32( _mm256_slli_epi32( n, 1 ), _mm256_set1_epi32( 3 ) ) ) );
    const I8 m = _mm256_cvttps_epi32( _mm256_mul_ps( q, _mm256_set1_ps( 1+1.0f/(1<<20) ) ) ); int o[NC];
    st( o, _mm256_sub_epi32( _mm256_add_epi32( c, m ), _mm256_slli_epi32( _mm256_cmpgt_epi32( _mm256_set1_epi32( int(limit) ), n ), 16 ) ) );
    for( j=0; j<NC; j++ ) *(Both*)ct[j] = uint(o[j]);
#else
    int x[NIN];
    for( j=0; j<NX; j++ ) x[j] = stretch( pr[j] );
    x[NX] = 256;
    for( j=0; j<NC; j++ ) x[NX+1+j] = stretch( ct[j]->p )*int(least_of( ct[j]->n, 8 ))/8;
    b = CO.bit( M.mix( x ), b ); if( f_still ) return b;
    M.update( x, b );
    for( j=0; j<NC; j++ ) ct[j]->update( b, limit );
#endif
    return b;
  }
  // The widths, after decide().  As CoefModel.learn(), except that there is no short way
  // to what a probability changes by if a distribution is not around 0.
  void learn( uint b ) {
    if( f_still ) return;
#if F_AVX2
    // (x+2^62)>>n, less 2^(62-n): a shift that rounds down, for |x|<2^62
    #define SHR(x,n) _mm256_sub_epi64( _mm256_srli_epi64( _mm256_add_epi64( x, _mm256_set1_epi64x( sqword(1)<<62 ) ), n ), _mm256_set1_epi64x( sqword(1)<<(62-(n)) ) )
    #define LIM(x,m) _mm256_blendv_epi8( _mm256_blendv_epi8( x, _mm256_set1_epi64x( m ), _mm256_cmpgt_epi64( x, _mm256_set1_epi64x( m ) ) ), _mm256_set1_epi64x( -sqword(m) ), _mm256_cmpgt_epi64( _mm256_set1_epi64x( -sqword(m) ), x ) )
    Width *const a = wd+wi[0], *const c = wd+wi[1], *const e = wd+wi[2]; I8 x,d; int l[4]; uint k[4];
    const __m128i P = _mm_setr_epi32( int(pr[0]>>2), int(pr[1]>>2), int(pr[2]>>2), 1 );
    const I8 p = _mm256_cvtepi32_epi64( P ), g = _mm256_setr_epi64x( gr[0], gr[1], gr[2], 0 ), r = _mm256_cvtepu32_epi64( _mm_i32gather_epi32( (const int*)pn_tab, P, 4 ) );
    const __m128i m = _mm_setr_epi32( int(a->n), int(c->n), int(e->n), 0 );
    x = _mm256_srli_epi64( _mm256_mul_epu32( _mm256_mul_epi32( g, g ), r ), 28 );
    const __m128i s = _mm_add_epi32( m, _mm256_castsi256_si128( _mm256_permutevar8x32_epi32( x, _mm256_setr_epi32( 0,2,4,6,0,2,4,6 ) ) ) );
    const __m128i i = _mm_min_epu32( _mm_srli_epi32( _mm_add_epi32( s, _mm_set1_epi32( 3*4096 ) ), 6 ), _mm_set1_epi32( 8191 ) );
    d = _mm256_mul_epi32( _mm256_mul_epi32( g, b ? _mm256_sub_epi64( _mm256_set1_epi64x( 16384 ), p ) : _mm256_sub_epi64( _mm256_setzero_si256(), p ) ), r );
    d = SHR( d, 24 );
    d = _mm256_add_epi64( _mm256_add_epi64( _mm256_add_epi64( d, _mm256_slli_epi64( d, 4 ) ), _mm256_slli_epi64( d, 5 ) ), _mm256_add_epi64( _mm256_slli_epi64( d, 6 ), _mm256_slli_epi64( d, 8 ) ) );
    d = SHR( d, 8 ); d = LIM( d, 0x7FFFFFFF );               // (that is more than enough for the limit below)
    d = _mm256_mul_epi32( d, _mm256_cvtepi32_epi64( _mm_i32gather_epi32( (const int*)rn_tab, i, 4 ) ) );
    d = SHR( d, 26 ); d = LIM( d, 3*65536 );
    const __m128i w = _mm_add_epi32( _mm_setr_epi32( a->l, c->l, e->l, 0 ), _mm256_castsi256_si128( _mm256_permutevar8x32_epi32( d, _mm256_setr_epi32( 0,2,4,6,0,2,4,6 ) ) ) );
    _mm_storeu_si128( (__m128i*)l, _mm_max_epi32( _mm_set1_epi32( LW_MIN ), _mm_min_epi32( _mm_set1_epi32( LW_MAX ), w ) ) );
    _mm_storeu_si128( (__m128i*)k, _mm_min_epu32( s, _mm_set1_epi32( 60*4096 ) ) );
    a->l = l[0]; a->n = k[0]; c->l = l[1]; c->n = k[1]; e->l = l[2]; e->n = k[2];
    #undef SHR
    #undef LIM
#else
    uint j;
    for( j=0; j<NX; j++ ) {
      Width& W = wd[wi[j]]; const uint p = pr[j]>>2; const sqword g = gr[j], r = pn_tab[p];
      const uint I = uint( g*g*r>>28 ), n = (W.n+I+3*4096)>>6;                   // Fisher's information, of 4096
      sqword d = (b ? g*(16384-p) : -g*p)*r>>24;                                // d(ln P)/d(ln width), of 65536
      d = (d*369>>8)*rn_tab[least_of( n, 8191 )]>>26;                           // /ln(2), and by what is known
      d = W.l+(d<-3*65536 ? -3*65536 : d>3*65536 ? sqword(3*65536) : d);
      W.l = int( d<LW_MIN ? sqword(LW_MIN) : d>LW_MAX ? sqword(LW_MAX) : d ); W.n = least_of( W.n+I, 60*4096 );
    }
#endif
  }

  // Coefficient k of component c0 (0: the first, 1: others), with quantiser q.
  struct About {
    uint c0,k,q;
    uint band,ba,bg,bo,bp;              // log2 of what was missed around it, in this block, in the other components; of the prediction
    int  loc[NX], wl[NX];               // where the distributions are, 1/QF1 steps, and how wide
  };
  // It is coded by how far it is from m0; m1 is where else it may be.
  int coef( int v, int m0, int m1, const About& C ) {
    uint T1[4],T2[4],T3[4],qe[4],sh[4]; int G1[4],G2[4],G3[4],X[4],Y[4],g; qword inv[4];
    uint j,b,up,d,lo,hi,mid,z,s; const uint c0 = C.c0, k = C.k, q = C.q, at = k ? 0 : 65536;
    const int R = shr( m0+QF1/2, QF ), x0 = m0-R*QF1;
    // (a fourth, of nothing, is there as it takes no time)
    for( j=0; j<NX; j++ ) { const int l = shr( C.wl[j], 8 ); qe[j] = q*ex_tab[l&255]; sh[j] = uint( 10+shr( l, 8 ) ); X[j] = C.loc[j]-R*QF1; }
    qe[3] = sh[3] = 0; X[3] = 0;
    #define TAILS(d,T,G) { for( j=0; j<4; j++ ) Y[j] = (d)-X[j]; tails( Y, qe, sh, T, G ); }
    TAILS( QF1/2, T1, G1 ) TAILS( -QF1/2, T2, G2 )           // (this one: all but what is beyond on the other side)
    for( g=0,j=0; j<4; j++ ) { T2[j] = (1u<<30)+1-T2[j]; }
    for( j=0; j<NX; j++ ) { pr[j] = lim_p( (T1[j]+T2[j])>>14 ); gr[j] = (G1[j]-G2[j])>>16; g += stretch( pr[j] ); }
    g = shr( g, 7 )/int(NX)+8; const uint sure = uint( g<0 ? 0 : g>15 ? 15 : g );                            // how likely it is as predicted
    d = uint(QF1/2-absi(x0)); const uint dq = d<2 ? d : 1+nbits(d);                                          // to where it rounds the other way, 0..8
    const uint sg = R>0 ? 1 : R<0 ? 2 : 0, x3 = uint(x0+QF1/2)>>3;
    g = shr( m1-R*QF1+QF1/2, 4 ); const uint xx = uint( g<-8 ? 0 : g>15 ? 23 : g+8 );                         // where m1 is
    #define CT(j,c) ct[j] = t+NT*(j)+(c)
    CT( 0, (c0*64+k)*32+xx );
    CT( 1, k ? 65536+ctx[1]*4 : (c0*16+dq)*16+sure );
    CT( 2, ((c0*16+C.ba)*16+C.bg)*2+(R!=0) );
    CT( 3, ((c0*16+C.bp)*16+C.ba)*16+C.band );
    for( j=4; j<NC; j++ ) CT( j, at+ctx[j]*4 );
    b = decide( v!=R, c0*16+C.band, sure*16+dq, c0*64+k, c0*2+(k==0), 60 );
    learn( b );
    if( b==0 ) return R;
    // Which side
    for( j=0; j<4; j++ ) T3[j] = T1[j]+T2[j];
    inverse( T3, inv );
    for( j=0; j<NX; j++ ) pr[j] = lim_p( (T1[j]*inv[j])>>30 );
    CT( 0, 16384+(c0*64+k)*32+xx );
    CT( 1, k ? 65536+ctx[1]*4+1 : 16384+x3*16+sure );
    CT( 2, 16384+(c0*16+C.band)*4+sg );
    CT( 3, 16384+C.ba*32+xx );
    for( j=4; j<NC; j++ ) CT( j, at+ctx[j]*4+1 );
    up = decide( v>R, 64+c0*3+sg, 256+x3*16+sure, 256+xx, 4+sg, 60 );
    if( up==0 ) for( j=0; j<4; j++ ) { T1[j] = T2[j]; G1[j] = -G2[j]; X[j] = -X[j]; }
    // How far
    d = uint( absi(v-R) ); const uint xu = up ? xx : 23-xx;
    for( lo=1,s=0;; s++ ) {
      hi = lo<4 ? lo+1 : lo+(1u<<(nbits(lo)-2)); z = least_of( s, 15 );
      inverse( T1, inv );
      TAILS( int(hi)*QF1-QF1/2, T2, G2 )
      for( j=0; j<NX; j++ ) {
        pr[j] = lim_p( (T2[j]*inv[j])>>30 );
        const sqword h = ((G2[j]-(sqword(G1[j])*pr[j]>>16))*sqword(inv[j]))>>32; gr[j] = int( h<-32768 ? -32768 : h>32768 ? 32768 : h );
      }
      CT( 0, 32768+(z*2+c0)*64+k );
      CT( 1, 32768+(z*16+C.ba)*16+C.bg );
      CT( 2, 32768+((z*16+C.bp)*2+c0)*32+xu );
      CT( 3, 32768+((z*2+c0)*16+C.ba)*16+C.bo );
      for( j=4; j<NC; j++ ) CT( j, z<2 ? at+ctx[j]*4+2+z : 131072+j*16+z );
      b = decide( d>=hi, 96+z*2+c0, 512+z*16+C.ba, 512+z*32+xu, 8+z*2+c0, 60 );
      learn( b );
      if( b==0 ) break;
      memcpy( T1, T2, sizeof(T1) ); memcpy( G1, G2, sizeof(G1) ); lo = hi;
      if( lo>=(1u<<17) ) break;                              // the .dif is damaged
    }
    // Where between lo and hi
    for( s=0; hi-lo>1; s++ ) {
      mid = (lo+hi)/2;
      TAILS( int(mid)*QF1-QF1/2, T3, G3 )
      for( j=0; j<4; j++ ) { T1[j] = T1[j]>T2[j] ? T1[j]-T2[j] : 1; T3[j] = T3[j]>T2[j] ? T3[j]-T2[j] : 0; }
      inverse( T1, inv );
      for( j=0; j<NX; j++ ) pr[j] = T1[j]>64 && T3[j] ? lim_p( (T3[j]*inv[j])>>30 ) : 32768;
      if( s<2 ) {
        const uint a = least_of( nbits(hi-lo), 7 ), h = a*8+least_of( nbits(lo), 7 );
        CT( 0, 49152+h*128+c0*64+k ); CT( 1, 49152+h*16+C.ba ); CT( 2, 49152+h*32+xu ); CT( 3, 49152+h*16+C.bg );
        for( j=4; j<NC; j++ ) CT( j, 131072+256+h*4+j-4 );
        b = decide( d>=mid, 160+h, 768+a*16+C.ba, 304+a, 40+a, 60 );
      } else b = CO.bit( (pr[0]+pr[1]+pr[2])/NX, d>=mid );
      if( b ) { lo = mid; for( j=0; j<4; j++ ) T1[j] = T3[j]+T2[j]; } else { hi = mid; for( j=0; j<4; j++ ) { T1[j] += T2[j]; T2[j] += T3[j]; } }
    }
    #undef CT
    #undef TAILS
    return up ? R+int(lo) : R-int(lo);
  }

  // The mean of n values, each by 1/off^2
  static int blend( const int* c, const int* off, uint n ) {
    uint j; qword s=0; sqword v=0;
    for( j=0; j<n; j++ ) {
      const qword e = uint(off[j])+1, a = ((qword(1)<<40)/(e*e+16)>>16)+1; s += a; v += sqword(a)*(c[j]-c[0]);
    }
    return c[0]+int( v/sqword(s) );
  }
  static void cross( const int* s, uint* o ) {
#if F_AVX2
    I8 a[8]; uint j; for( j=0; j<8; j++ ) a[j] = ld( s+j*8 );
    CoefModel::cross( a, o );
#else
    CoefModel::cross( (const uint*)s, o );
#endif
  }
  // What the neighbours' coefficients are at the edge to this block, by the frequency
  // along it: l to the left, u above.  And the slope there.
  static void edges( const int* l, const int* u, int h[2][8], int v[2][8] ) {
    uint i,j;
#if F_AVX2
    const I8 c = ld( dc_tab[7] ), e = _mm256_sub_epi32( c, ld( dc_tab[6] ) ); I8 a[2][8], b[2]; b[0] = b[1] = _mm256_setzero_si256();
    for( j=0; j<8; j++ ) {
      const I8 x = ld( l+j*8 ), y = ld( u+j*8 );
      a[0][j] = _mm256_mullo_epi32( x, c ); a[1][j] = _mm256_mullo_epi32( x, e );
      b[0] = _mm256_add_epi32( b[0], _mm256_mullo_epi32( y, _mm256_set1_epi32( dc_tab[7][j] ) ) );
      b[1] = _mm256_add_epi32( b[1], _mm256_mullo_epi32( y, _mm256_set1_epi32( dc_tab[7][j]-dc_tab[6][j] ) ) );
    }
    for( i=0; i<2; i++ ) {
      const I8 x = _mm256_hadd_epi32( _mm256_hadd_epi32( a[i][0], a[i][1] ), _mm256_hadd_epi32( a[i][2], a[i][3] ) ), y = _mm256_hadd_epi32( _mm256_hadd_epi32( a[i][4], a[i][5] ), _mm256_hadd_epi32( a[i][6], a[i][7] ) );
      st( h[i], _mm256_srai_epi32( _mm256_add_epi32( _mm256_permute2x128_si256( x, y, 0x20 ), _mm256_permute2x128_si256( x, y, 0x31 ) ), 10 ) ); st( v[i], _mm256_srai_epi32( b[i], 10 ) );
    }
#else
    for( j=0; j<8; j++ ) {
      int s[4]; memset( s, 0, sizeof(s) );
      for( i=0; i<8; i++ ) {
        const int c = dc_tab[7][i], e = c-dc_tab[6][i];
        s[0] += l[j*8+i]*c; s[1] += l[j*8+i]*e; s[2] += u[i*8+j]*c; s[3] += u[i*8+j]*e;
      }
      h[0][j] = shr( s[0], 10 ); h[1][j] = shr( s[1], 10 ); v[0][j] = shr( s[2], 10 ); v[1][j] = shr( s[3], 10 );
    }
#endif
  }

  // The first component where block x,y of the second is, with as few pixels
  void halve( uint x, uint y, int* o ) const {
    const Comp &A = F->c[0], &B = F->c[1]; const Part& P = part[0]; const uint sx = A.h/B.h, sy = A.v/B.v; uint a,b,i;
    memset( o, 0, 64*sizeof(int) );
    for( b=0; b<sy; b++ ) for( a=0; a<sx; a++ ) {
      const uint xx = x*sx+a, yy = y*sy+b; if( (xx>=A.bw) || (yy+1>=P.rows) ) continue;
      const int* v = P.v+((yy+1)*size_t(P.w)+xx+1)*64; int t[64];
      if( sx>1 ) halve( v, 1, 8, a, t ); else memcpy( t, v, sizeof(t) );
      if( sy>1 ) { int s[64]; halve( t, 8, 1, b, s ); memcpy( t, s, sizeof(t) ); }
      for( i=0; i<64; i++ ) o[i] += t[i];
    }
    for( i=0; i<64; i++ ) o[i] = lim_v( o[i] );
  }
  // In one direction, where frequencies are dk apart; side: which of the two it is
  static void halve( const int* v, uint dk, uint dj, uint side, int* o ) {
    uint i,j,k;
    for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) {
      int s=0; for( k=0; k<8; k++ ) { const int c = v[j*dj+k*dk]*hf_tab[i][k]; s += side && ((i+k)&1) ? -c : c; }
      o[j*dj+i*dk] = shr( s, 11 );
    }
  }
  // v/q, towards 0; |v|<=V_MAX
  static void steps( const int* v, const word* q, int* o ) {
#if F_AVX2
    // (V_MAX is less than what a float tells apart, so only whole numbers need more care)
    uint j; const __m256 e = _mm256_set1_ps( 1+1.0f/(1<<20) );
    for( j=0; j<64; j+=8 ) {
      const I8 d = _mm256_max_epi32( _mm256_cvtepu16_epi32( _mm_loadu_si128( (const __m128i*)(q+j) ) ), _mm256_set1_epi32( 1 ) );
      st( o+j, _mm256_cvttps_epi32( _mm256_mul_ps( _mm256_div_ps( _mm256_cvtepi32_ps( ld( v+j ) ), _mm256_cvtepi32_ps( d ) ), e ) ) );
    }
#else
    uint j; for( j=0; j<64; j++ ) o[j] = v[j]/int(q[j] ? q[j] : 1);
#endif
  }
  // a/b, of 65536, within +-16; |a|<2^63, 0<b<2^62
  static int factor( sqword a, sqword b ) {
    const sqword c = a<0 ? -a : a; if( (c>>4)>=b ) return a<0 ? -(1<<20) : 1<<20;
    const uint n = CoefModel::nbits64( qword(c) ), s = n>36 ? n-36 : 0; a >>= s; b >>= s; if( b<1 ) b = 1;
    return int( CoefModel::quotient( a*65536, b ) );
  }
  // What this component is of the first (fy) and of the second (fc; if two), by the sums
  // of the blocks around and those of this one
  static void factors( const Sums& a, const Sums& b, bool two, int& fy, int& fc ) {
    sqword s[5]; uint j; for( j=0; j<5; j++ ) s[j] = a[j]+b[j]*6;
    if( !two ) { fy = factor( s[0], s[1]+1 ); return; }
    const uint n = CoefModel::nbits64( qword(s[1]|s[3]) ), d = n>30 ? n-30 : 0; const sqword m = sqword(1)<<31;
    for( j=0; j<5; j++ ) s[j] >>= d;
    for( j=0; j<4; j+=2 ) s[j] = s[j]<-m ? -m : s[j]>m ? m : s[j];
    const sqword y = s[1]+(s[1]>>10)+1, c = s[3]+(s[3]>>10)+1; sqword e = y*c-s[4]*s[4]; if( e<1 ) e = 1;
    fy = factor( s[0]*c-s[2]*s[4], e ); fc = factor( s[2]*y-s[0]*s[4], e );
  }
  // log2 of 1+8*|x/q|, in halves and up to m, with the sign: 0..2*m
  static uint size_of( uint x, bool neg, uint q, uint m ) { const uint l = least_of( uint(log2_16( x/q+16 )-4*65536)>>15, m ); return neg ? m-l : m+l; }

  // Block x,y (y of the band) of component i: its coefficients, and their prediction.
  void block( uint i, uint x, uint y, short* p, const int* r, uint n_coef ) {
    const Comp& B = F->c[i]; Part& P = part[i]; uint j,k,z,u,h,n; const uint c0 = i>0;
    if( P.row+1==P.rows ) next_band( P );
    const size_t W = P.w, at = (y+1)*W+x+1;
    int *V = P.v+at*64, *D = P.d+at*64, *E = P.e+at*64; const int *VL = V-64, *VU = V-W*64, *VD = VU-64, *DL = D-64, *DU = D-W*64;
    signed char* S = P.s+at*64; const signed char *SL = S-64, *SU = S-W*64;
    byte* Z = P.z+at*64; const byte *ZL = Z-64, *ZU = Z-W*64;
    Ways* K = P.c+at; const uint hl = x>0, hu = (y>0) || !P.first;
    // The components of the same size before: the last (A), and the first if that is another one (O)
    const Part *A = i && same( i, i-1 ) ? part+i-1 : 0, *O = A && (i>1) && same( i, 0 ) ? part : 0;
    // At this place: the first component (Y; if there is none of this size, the last), and the
    // second, or whichever was last (C; if that is another one).  Then what this one is of them.
    if( i==1 && P.y ) halve( x, y, P.y+at*64 );
    const int *Y = O ? O->v+at*64 : i && part[1].y && same( i, 1 ) ? part[1].y+at*64 : A ? A->v+at*64 : 0, *C = A && Y!=A->v+at*64 ? A->v+at*64 : 0;
    int fy=0, fc=0, sy[64], sc[64]; Sums fa, ft; memset( ft, 0, sizeof(ft) );
    if( Y ) {
      const Sums *l = P.f+at-1, *a = P.f+at-W;
      for( j=0; j<5; j++ ) fa[j] = (l[0][j]+a[0][j])*3+a[-1][j]+a[1][j]+(P.g[j]>>8);
      steps( Y, B.q, sy ); if( C ) steps( C, B.q, sc );
      factors( fa, ft, C!=0, fy, fc );
    }
    // What the neighbours were missed by; and the other components
    uint nb[64], np[64], ot[64]; int sum[64];
    CoefModel::neighbours( E, E-W*64, r, B.q, nb, np );
    if( A ) {
      cross( A->e+at*64, ot );
      if( O ) for( k=0; k<64; k++ ) ot[k] += uint((O->e+at*64)[k])*2;
    } else if( i ) {                                         // all of the first at this place
      const Comp& T = F->c[0]; const Part& L = part[0]; const uint nx = T.h>B.h ? T.h/B.h : 1, ny = T.v>B.v ? T.v/B.v : 1; uint a,b;
      memset( sum, 0, sizeof(sum) );
      for( b=0; b<ny; b++ ) for( a=0; a<nx; a++ ) {
        const uint xx = x*T.h/B.h+a, yy = y*T.v/B.v+b; if( (xx>=T.bw) || (yy+1>=L.rows) ) continue;
        const int* e = L.e+((yy+1)*size_t(L.w)+xx+1)*64; for( k=0; k<64; k++ ) sum[k] += e[k];
      }
      cross( sum, ot );
    } else memset( ot, 0, sizeof(ot) );
    int gh[2][8], gv[2][8];
    edges( VL, VU, gh, gv );
    const uint nw = Y ? 9 : 8;                               // ways to tell the DC, before the last
    uint in = 0, run = 0, some = 0; About H; H.c0 = c0;      // in this block: misses, steps that were 0 last, and others
    for( n=1; n<=n_coef; n++ ) {
      z = n<n_coef ? n : 0; k = zz_nat[z]; u = k&7; h = k>>3;
      const uint q = B.q[k] ? B.q[k] : 1;
      const int m0 = lim_m( CoefModel::widen( r[k] ) ), m16 = lim_v( sqword(m0)*q>>3 );
      int f[16], way[NWAY], off[NWAY], base = m16, m1, mc, mo, lsp = 0, by = 0, bc = 0, both = 0; short fs[16]; uint sp = 0;
      f[0] = m16;
      if( k ) {
        f[1] = DL[k]; f[2] = DU[k]; f[3] = gh[0][h]; f[4] = gv[0][u]; f[5] = gh[1][h]; f[6] = gv[1][u];
        f[7] = u ? D[k-1] : 0; f[8] = h ? D[k-8] : 0; f[9] = u>1 ? D[k-2] : 0; f[10] = h>1 ? D[k-16] : 0; f[11] = u && h ? D[k-9] : 0;
        if( Y ) {
          by = lim_v( sqword(Y[k])*fy>>16 ); bc = C ? lim_v( sqword(C[k])*fc>>16 ) : 0; both = lim_v( sqword(by)+bc );
          f[12] = A ? (A->d+at*64)[k] : VL[k]; f[13] = Y[k]; f[14] = C ? both : Y[u<7 ? k+1 : k]; f[15] = by;
        } else { f[12] = VL[k]; f[13] = VU[k]; f[14] = DU[int(k)-64]; f[15] = DU[k+64]; }
      } else {
        // The prediction, and with what the neighbours were more; what continues the
        // edges, as they are or by their slopes; a plane through the neighbours' DCs; and
        // these with what the components before change by
        const int g0 = hl ? gh[0][0] : hu ? gv[0][0] : m16, s0 = shr( hl ? gh[1][0] : hu ? gv[1][0] : 0, 1 );
        const int g1 = hu ? gv[0][0] : g0,                  s1 = hu ? shr( gv[1][0], 1 ) : s0;
        way[0] = m16; way[1] = m16+shr( DL[0]+DU[0], hl && hu ); way[2] = g0; way[3] = g1; way[4] = g0+s0; way[5] = g1+s1;
        way[6] = shr( way[4]+way[5], 1 ); way[7] = hl && hu ? VL[0]+VU[0]-VD[0] : hl ? VL[0] : hu ? VU[0] : m16; way[9] = 0;
        if( Y ) {
          #define FROM(d) lim_v( V[-int(d)]+(sqword(Y[0]-Y[-int(d)])*fy>>16)+(C ? sqword(C[0]-C[-int(d)])*fc>>16 : 0) )
          const int a = hl ? FROM( 64 ) : m16, b = hu ? FROM( W*64 ) : a;
          #undef FROM
          way[8] = shr( (hl ? a : b)+b, 1 );
        }
        const int* near[4] = { K[-1], K[-int(W)], K[-int(W)-1], K[-int(W)+1] };
        for( j=0; j<NWAY; j++ ) {
          int s=0,c=0; uint b;
          for( b=0; b<4; b++ ) if( near[b][NWAY] ) { s += near[b][j]; c++; }
          off[j] = shr( P.late[j], 4 ); if( c ) off[j] = (off[j]+s/c)>>1;
        }
        base = blend( way, off, nw );
        for( j=0; j<8; j++ ) f[j] = way[j]-base;                  // these are large, and much alike
        f[8] = D[1]; f[9] = D[8]; f[10] = A ? (A->d+at*64)[0] : 0; f[11] = Y ? way[8]-base : 0; f[12] = Y ? Y[0]-(Y-W*64)[0] : 0; f[13] = O ? (O->d+at*64)[0] : 0;
        f[14] = DU[-64]-DU[0]; f[15] = DU[64]-DU[0];
      }
      Least::lim( f, fs );
      Least& L = ls[i*64+k];
      int yh = L.predict( fs );                              // where it may be: this more than m16
      if( k==0 ) {
        way[nw] = lim_v( sqword(base)+yh ); yh = blend( way, off, nw+1 )-m16;
        // How much the edges do not fit
        uint s=0; for( j=1; j<8; j++ ) s += uint( absi(gh[0][j])+absi(gv[0][j]) );
        lsp = log2_16( s/7+uint(absi( gh[0][0]-gv[0][0] ))/2+q*2 ); sp = uint(lsp)>>15; sp = sp<4 ? 0 : least_of( sp-4, 31 );
      }
      m1 = lim_m( m0+CoefModel::quotient( sqword(yh)*8, sqword(q) ) );
      // How far off to expect it
      uint a = nb[k]; if( u ) a += uint(E[k-1])*2; if( h ) a += uint(E[k-8])*2;
      if( Y && k ) ot[k] += uint(absi(by)+absi(bc))*2+(C ? uint(absi(C[k])) : uint(absi(Y[k]))/2);
      const int la = log2_16( a+q*4 ), lg = log2_16( in+q*2 ), lo = log2_16( ot[k]+q*4 ), lp = log2_16( uint(absi(Y && k ? both : m16))+q*2 );
      #define LOG(l) least_of( uint(l)>>16, 15 )
      H.k = k; H.q = q; H.band = band_of( k ); H.ba = LOG(la); H.bg = LOG(lg); H.bo = LOG(lo); H.bp = LOG(lp);
      #undef LOG
      if( k ) {
        const uint w = ((c0*16+H.band)*16+H.ba)*16, kk = (c0*64+k)*128; uint nr = (ZL[z]+ZU[z]+1u)/2; nr = nr<4 ? nr : nr<6 ? 4 : nr<9 ? 5 : nr<15 ? 6 : 7;
        wi[0] =      w+H.bg; H.loc[0] = m0; H.wl[0] = (la+lg)>>1;
        wi[1] = NW  +w+H.bo; H.loc[1] = Y ? lim_m( CoefModel::quotient( sqword(both)*8, sqword(q) ) ) : m0; H.wl[1] = (la+lo)>>1;
        wi[2] = NW*2+w+H.bg; H.loc[2] = m1; H.wl[2] = (la+lg)>>1;
        mc = m0; mo = m1;
        ctx[1] = kk+least_of( some, 7 )*16+H.bg;
        #define SIZE(x,m) size_of( uint(absi(x))*8, (x)<0, q, m )
        #define SMALL(x,m) size_of( uint(absi(x))/2, (x)<0, q, m )
        ctx[4] = kk+(Y ? SMALL( Y[k], 7 )*8+(C ? SMALL( C[k], 3 ) : least_of( some, 7 )) : least_of( uint(lg)>>15, 31 ));
        ctx[5] = kk+(Y ? SIZE( both, 7 )*8+SMALL( Y[k], 3 ) : (u ? near3( S[k-1] ) : 0)*16+(h ? near3( S[k-8] ) : 0)*4+(u && h ? near3( S[k-9] ) : 0));
        #undef SIZE
        #undef SMALL
        ctx[6] = (c0*64+z)*128+least_of( run, 15 )*8+nr;
        ctx[7] = kk+nr*16+near3( SL[k] )*4+near3( SU[k] );
      } else {
        wi[0] =      8192+(c0*32+sp)*16+H.bg;    H.wl[0] = lsp;
        wi[1] = NW  +8192+c0;                    H.wl[1] = lsp;
        wi[2] = NW*2+(c0*256+H.ba)*16+H.bg;      H.wl[2] = (la+lg)>>1;
        for( j=0; j<NX; j++ ) H.loc[j] = m1;
        mc = m1; mo = lim_m( m0+sqword(way[2]-m16)*8/int(q) );
        // Where some of the ways are, in steps from this; and the neighbours
        uint s[4]; const int c[4] = { way[2], way[3], way[0], way[7] }, d[4] = { VL[0], VU[0], VD[0], VU[64] };
        for( j=0; j<4; j++ ) { const int e = shr( int( sqword(c[j]-m16-yh)*8/int(q) )+QF1/2, QF ); s[j] = uint( e<-7 ? 0 : e>7 ? 14 : e+7 ); }
        const uint m = least_of( nbits( uint(absi(SL[0])+absi(SU[0])) ), 7 );
        ctx[4] = c0*8192+(s[0]*16+s[1])*8+least_of( sp>>1, 7 );
        ctx[5] = c0*8192+(s[2]*16+s[3])*8+m;
        ctx[6] = c0*8192+m*32+sp;
        for( ctx[7]=0,j=0; j<4; j++ ) { const int e = d[j]-m16-yh; ctx[7] = ctx[7]*3+(e<-int(q)*8 ? 1 : e>int(q)*8 ? 2 : 0); }
        ctx[7] = c0*8192+ctx[7]*16+H.ba;
      }
      for( j=0; j<NX; j++ ) H.wl[j] += wd[wi[j]].l;
      const int v = coef( p[k], mc, mo, H );
      p[k] = short(v);
      // What it was
      const int val = lim_v( sqword(v)*q*16 ), res = lim_v( val-m16 ), st = v-shr( mc+QF1/2, QF );
      const sqword e = sqword(absi( v*QF1-m1 )-QF1/2)*q>>3;
      V[k] = val; D[k] = res; E[k] = e<0 ? 0 : e>E_MAX ? int(E_MAX) : int(e); S[k] = (signed char)( st<-100 ? -100 : st>100 ? 100 : st );
      in = in-in/4+uint(E[k]); if( st ) { run = 0; some++; } else run++;
      if( Y && k && (v|sy[k]|(C ? sc[k] : 0)) ) {            // (else the factors stay)
        const sqword s = lim_v( sqword(v)*16 ), a = sy[k];
        ft[0] += a*s; ft[1] += a*a; if( C ) { const sqword c = sc[k]; ft[2] += c*s; ft[3] += c*c; ft[4] += a*c; }
        factors( fa, ft, C!=0, fy, fc );
      }
      if( k ) {
        if( !f_still ) L.add( fs, res, 1, 7, 256 );
        gh[0][h] -= shr( val*dc_tab[0][u], 10 ); gh[1][h] += shr( val*(dc_tab[1][u]-dc_tab[0][u]), 10 );
        gv[0][u] -= shr( val*dc_tab[0][h], 10 ); gv[1][u] += shr( val*(dc_tab[1][h]-dc_tab[0][h]), 10 );
      } else if( !f_still ) {
        L.add( fs, val-base, 8, 6, 0 );
        for( j=0; j<NWAY; j++ ) { const int c = int( least_of( uint(absi( val-way[j] )), E_MAX ) ); K[0][j] = c; P.late[j] += c-shr( P.late[j], 4 ); }
        K[0][NWAY] = 1;
      }
    }
    if( f_still ) return;                                    // (skip() is next)
    if( Y ) for( j=0; j<5; j++ ) { P.f[at][j] = ft[j]; P.g[j] += ft[j]-(P.g[j]>>4); }
    for( z=64,n=0; z--; ) { Z[z] = byte(n); if( S[zz_nat[z]] ) n++; }
  }
  // The same block, if it is not coded by this: all it has to tell is what it is.  With
  // f_less it is more than expected by that, as with a prediction of 0.
  void skip( uint i, uint x, uint y, const short* p, uint f_less ) {
    const Comp& B = F->c[i]; Part& P = part[i]; uint k,z,n; if( P.row+1==P.rows ) next_band( P );
    const size_t at = (y+1)*size_t(P.w)+x+1, o = at*64;
    for( k=0; k<64; k++ ) P.v[o+k] = lim_v( sqword(p[k])*(B.q[k] ? B.q[k] : 1)*16 );
    memset( P.d+o, 0, 64*sizeof(int) ); memset( P.e+o, 0, 64*sizeof(int) ); memset( P.s+o, 0, 64 ); memset( P.z+o, 0, 64 );
    memset( P.c+at, 0, sizeof(Ways) ); memset( P.f+at, 0, sizeof(Sums) );
    if( i==1 && P.y ) halve( x, y, P.y+o );
    if( f_less==0 ) return;
    for( n=0,z=63; z; z-- ) {
      k = zz_nat[z]; P.d[o+k] = P.v[o+k]; P.e[o+k] = absi( P.v[o+k] ); P.s[o+k] = (signed char)( p[k]<-100 ? -100 : p[k]>100 ? 100 : p[k] );
      P.z[o+z] = byte(n); if( p[k] ) n++;
    }
    P.z[o] = byte(n);
  }
};
