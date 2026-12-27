// What a program does that makes one JPEG of another: decode, turn, scale,
// encode.  For jpegdiff, which has to do the same thing to predict its result.
//
// The arithmetic is libjpeg's, and Pillow's or ImageMagick's for scaling, done
// with nothing but integers, so that all builds of jpegdiff come to the same
// values.

enum {
  PIX_NONE, PIX_COEF, PIX_PIXEL, PIX_FREE, // Pipe.mode

  FLT_AREA=0, FLT_BOX, FLT_TRIANGLE, FLT_HAMMING, FLT_CATROM, FLT_LANCZOS3, FLT_MITCHELL, FLT_LANCZOS2,
  FLT_GAUSS, FLT_CUBIC75, FLT_CUBIC100, FLT_LINEAR, FLT_CUBIC, FLT_CUBIC_CV, FLT_LANCZOSSH, FLT_POINT, FLT_ALL,

  DCT_ISLOW=0, DCT_IFAST, DCT_EXACT,       // Pipe.dct

  TH_IM=1, TH_GAP,                         // Pipe.thumb

  FXB = 14, FX = 1<<FXB,                   // units of Pipe.box in a pixel
  SHARP28 = 263402443,                     // how much narrower LanczosSharp is (28 bits)
  PF = 6, PF1 = 1<<PF,                     // fraction bits of a prediction

  KN = 15, KH = KN/2,                      // points of Map.k, and those on each side
  KSB = 6, KS_MAX = 32<<KSB,               // fraction bits of Map.dist, and its limit
  MPB = 16, MOB = 6,                       // fraction bits of Map.pitch and Map.from
  MWB = 14, MFB = 4,                       // and of weights and the pixels made

  TIB = 20, TI_MAX = 1<<(TIB-3),           // fraction bits of Pipe.tilt, and its limit
  TIW = 14, TIP = 8, TIN = 6,              // and of the weights and places for that; points
  WVB = 4, WV_MAX = 64<<WVB,               // fraction bits of Warp.v, and its limit
  WSB = 3, WFB = 10,                       // Warp.step is a multiple of 1<<WSB; fraction bits of places between two points
  TNB = 6, TNW = 12, TN_MAX = 511<<TNB,    // fraction bits of Tint.v, and of weights; the limit of the former
};

// The names are for -v.
static const char* const flt_name[FLT_ALL] = {
  "area", "box", "triangle", "hamming", "catrom", "lanczos3", "mitchell", "lanczos2",
  "gauss", "cubic75", "cubic100", "linear*", "cubic*", "cubic75*", "lanczos-sharp", "point"        // *: not widened
};
// As jpgfp has them: transpose if 4, then mirror x if 1, y if 2.
static const char* const turn_name[8] = { "-","fliph","flipv","rot180","transpose","rot90","rot270","transverse" };

// PIX_FREE: how to make each column and row of the result (0: columns, 1: rows)
// when no known scaler does it, as in cameras, which may leave out pixels here and
// there.  Where it is in the turned image, and a filter, the same everywhere.
struct Map {
  uint n[2];              // the size of the result
  uint line[2];           // at[i]==i
  int  pitch[2];          // at[i]*pitch+from is where the middle of a pixel is
  int  from[2];           // (the middle of the first pixel is at 0)
  int* at[2];
  uint even[2];           // at[i] is about (i*num+phase*256)>>16, what differs is coded; or else the steps are
  uint num[2],phase[2];
  uint same;              // the filter of rows is that of columns
  uint own;               // there is another filter for chroma
  uint dist[2][2];        // [chroma][columns or rows]: the filter is given at so many pixels from each other
  int  k[2][2][KN];       // and linear in between; any scale

  void init( void ) { bzero( *this ); }
  void done( void ) { free(at[0]); free(at[1]); init(); }
  void size( uint w, uint h ) {
    uint i; done(); n[0] = w; n[1] = h;
    for( i=0; i<2; i++ ) { at[i] = (int*)calloc( n[i]+1, sizeof(int) ); if( at[i]==0 ) out_of_memory(); }
  }
  void copy( const Map& M ) {
    if( this==&M ) return;
    size( M.n[0], M.n[1] ); int *x = at[0], *y = at[1];
    memcpy( x, M.at[0], n[0]*sizeof(int) ); memcpy( y, M.at[1], n[1]*sizeof(int) );
    *this = M; at[0] = x; at[1] = y;
  }
  int evenly( uint a, uint i ) const { return int( (sqword(num[a])*i+phase[a]*256)>>16 ); }
  sqword where( uint a, uint i ) const { return (sqword(from[a])*(FX>>MOB))+((sqword(pitch[a])*at[a][i])>>(MPB-FXB)); }
};

// How B is bent: at points of it that are step pixels apart, from 0,0 on, how far to
// the right and down what should be there is in what comes of A without this, in
// 1/(1<<WVB) pixels of B.  Linear in between.
struct Warp {
  uint step,nx,ny;        // points in a row and rows of them
  int* v;                 // all to the right, then all down
  void init( void ) { bzero( *this ); }
  void done( void ) { free(v); init(); }
  uint n( void ) const { return nx*ny; }
  void size( uint w, uint h, uint _step ) {
    done(); step=_step; nx = (w+step-1)/step+1; ny = (h+step-1)/step+1;
    v = (int*)calloc( size_t(n())*2, sizeof(int) ); if( v==0 ) out_of_memory();
  }
  void copy( const Warp& W ) { if( this==&W ) return; done(); *this = W; v = (int*)malloc( size_t(n())*2*sizeof(int) ); if( v==0 ) out_of_memory(); memcpy( v, W.v, size_t(n())*2*sizeof(int) ); }
};

static sqword shr64( sqword a, uint n ) { return a>=0 ? a>>n : -((-a-1)>>n)-1; }

#define F16(x) int((x)*65536+0.5)

// How RGB becomes CMYK: without black, as Pillow does it; with as much of it as there can
// be, as ImageMagick does; with as much and all of the other inks, too, as GraphicsMagick
// does; or it is grey, and that is the black.
enum { BL_NONE, BL_MOST, BL_TWICE, BL_GREY, BL_ALL };

// How colours were changed, when that is not one of the ways that are known: by a colour
// profile, or by hand.  What B has for some colours of A, at the points of a grid that has
// (1<<lev)+1 each way; between them it is linear, in the simplex of points around a colour,
// as in colour engines.  A's colours are RGB, grey, or CMYK as it comes out of libjpeg.
//
// Points are made from few to many: one that is new is in the middle between two others.
// Only what A has colours for needs to be known, and the less exactly the fewer they are.
struct Tint {
  struct Point { uint at,d; byte t,four; };                  // the two are at-d and at+d, t tells how far; four: so are at-3*d and at+3*d
  uint ni,no,lev;         // what goes in and what comes out
  uint base;              // CMYK of RGB: what it is about, BL_*
  uint fine;              // how exact it is
  uint size,step[4];      // points; from one to the next each way
  short* v;               // 4 for each point
  uint* u;                // how many pixels there are near it, as far as others depend on it; 0: none
  Point* pt;              // all of them, few to many
  struct In { uint at,key; } in[4][256];                     // for a value: the point before it; how far it is from that, which way that is, step

  static uint most( uint ni ) { return ni==1 ? 8 : ni==3 ? 5 : 4; }
  void init( void ) { v=0; u=0; pt=0; size=0; }
  void done( void ) { free(v); free(u); free(pt); init(); }
  void make( uint _ni, uint _no, uint _lev ) {
    uint i,x; done(); ni=_ni; no=_no; lev=_lev; base = fine = 0;
    for( size=1,i=0; i<4; i++ ) { step[i] = i<ni ? size : 0; if( i<ni ) size *= (1u<<lev)+1; }
    v = (short*)calloc( size_t(size)*4, sizeof(short) ); u = (uint*)calloc( size, sizeof(uint) ); pt = (Point*)malloc( size*sizeof(Point) );
    if( !v || !u || !pt ) out_of_memory();
    for( i=0; i<4; i++ ) for( x=0; x<256; x++ ) {
      uint q = (x<<lev)/255, r = (((x<<lev)%255<<TNW)+127)/255; if( x==255 ) { q--; r = 1<<TNW; }
      in[i][x].at = q*step[i]; in[i][x].key = (r<<16)|(i<<14)|step[i];
    }
  }
  static void order( uint& a, uint& b ) { const uint x = a>b ? a : b, y = a>b ? b : a; a = x; b = y; }
  // The points around a colour, and how much each counts; returns how many
  template<uint N> inline void around( const byte* const* s, size_t x, uint* at, uint* w ) const {
    uint k[4],i,a=0;
    for( i=0; i<N; i++ ) { const In& z = in[i][s[i][x]]; a += z.at; k[i] = z.key; }
    if( N==3 ) { order( k[0], k[1] ); order( k[1], k[2] ); order( k[0], k[1] ); }
    if( N==4 ) { order( k[0], k[1] ); order( k[2], k[3] ); order( k[0], k[2] ); order( k[1], k[3] ); order( k[1], k[2] ); }
    at[0] = a; w[0] = (1<<TNW)-(k[0]>>16);
    for( i=0; i<N; i++ ) { a += k[i]&0x3FFF; at[i+1] = a; w[i+1] = (k[i]>>16)-(i+1<N ? k[i+1]>>16 : 0); }
  }
  // n colours, with f fraction bits: 4 for each of them
  template<uint N> void line_of( const byte* const* s, uint n, int* o, uint f ) const {
#if HAVE_AVX2
    uint x,at[5],w[5]; const uint sh = TNW+TNB-f; const __m128i half = _mm_set1_epi32( 1<<(sh-1) ), zero = _mm_setzero_si128(), hi = _mm_set1_epi16( short(255<<f) );
    #define PAIR(i,j) _mm_madd_epi16( _mm_unpacklo_epi16( _mm_loadl_epi64( (const __m128i*)(v+size_t(at[i])*4) ), _mm_loadl_epi64( (const __m128i*)(v+size_t(at[j])*4) ) ), _mm_set1_epi32( int(w[i]|(w[j]<<16)) ) )
    for( x=0; x<n; x++,o+=4 ) {
      around<N>( s, x, at, w );
      __m128i a = PAIR( 0, 1 );
      if( N==3 ) a = _mm_add_epi32( a, PAIR( 2, 3 ) );
      if( N==4 ) { w[0] = 0; a = _mm_add_epi32( a, _mm_add_epi32( PAIR( 2, 3 ), PAIR( 4, 0 ) ) ); }
      a = _mm_sra_epi32( _mm_add_epi32( a, half ), _mm_cvtsi32_si128( int(sh) ) );
      a = _mm_min_epi16( _mm_max_epi16( _mm_packs_epi32( a, a ), zero ), hi );
      _mm_storeu_si128( (__m128i*)o, _mm_unpacklo_epi16( a, zero ) );
    }
    #undef PAIR
#else
    uint x,c,i,at[5],w[5]; const uint sh = TNW+TNB-f; const int half = 1<<(sh-1), hi = 255<<f;
    for( x=0; x<n; x++,o+=4 ) {
      around<N>( s, x, at, w );
      for( c=0; c<4; c++ ) { int a = half; for( i=0; i<=N; i++ ) a += int(w[i])*v[size_t(at[i])*4+c]; a = shr( a, sh ); o[c] = a<0 ? 0 : a>hi ? hi : a; }
    }
#endif
  }
  void line( const byte* const* s, uint n, int* o, uint f ) const { if( ni==1 ) line_of<1>( s, n, o, f ); else if( ni==3 ) line_of<3>( s, n, o, f ); else line_of<4>( s, n, o, f ); }
  // How often each point counts
  template<uint N> void count_of( const byte* const* s, uint n, qword* c ) const {
    uint x,i,at[5],w[5]; for( x=0; x<n; x++ ) { around<N>( s, x, at, w ); for( i=0; i<=N; i++ ) c[at[i]] += w[i]; }
  }
  void count( const byte* const* s, uint n, qword* c ) const { if( ni==1 ) count_of<1>( s, n, c ); else if( ni==3 ) count_of<3>( s, n, c ); else count_of<4>( s, n, c ); }

  // With that: what is needed
  void settle( qword* c ) {
    uint i,j,k,t,n=0; uint x[4]; const uint top = 1u<<lev;
    uint* first = (uint*)calloc( lev+2, sizeof(uint) ); if( first==0 ) out_of_memory();
    for( uint pass=0; pass<2; pass++ ) {
      memset( x, 0, sizeof(x) );
      for( i=0; i<size; i++ ) {
        for( k=top,j=0; j<ni; j++ ) k |= x[j];
        for( t=0; ((k>>t)&1)==0; t++ );
        if( pass==0 ) first[lev-t]++;
        else {
          Point& p = pt[first[lev-t]++]; p.at = i; p.t = byte(t); p.d = 0; p.four = t<lev;
          if( t<lev ) for( j=0; j<ni; j++ ) if( (x[j]>>t)&1 ) { p.d += step[j]<<t; if( (x[j]<(3u<<t)) || (x[j]+(3u<<t)>top) ) p.four = 0; }
        }
        for( j=0; (j<ni) && (++x[j]>top); j++ ) x[j] = 0;
      }
      if( pass==0 ) for( j=0; j<=lev; j++ ) { k = first[j]; first[j] = n; n += k; }
    }
    free(first);
    for( i=0; i<size; i++ ) c[i] = (c[i]+(1<<TNW)-1)>>TNW;
    for( i=size; i-->0; ) { const Point& p = pt[i]; if( p.d && c[p.at] ) { const qword h = (c[p.at]+1)/2; c[p.at-p.d] += h; c[p.at+p.d] += h; } }
    for( i=0; i<size; i++ ) u[i] = c[i]>0x7FFFFFFF ? 0x7FFFFFFF : uint(c[i]);
    for( i=0; i<size; i++ ) { Point& p = pt[i]; if( p.four && ((u[p.at-3*p.d]==0) || (u[p.at+3*p.d]==0)) ) p.four = 0; }
  }
  // The last bit that is told of what is at point i, of 1/(1<<TNB)
  uint unit( uint i ) const { const uint n = nbits( u[i] ); return fine>n ? (fine-n)/2 : 0; }
  template<class T> static T between( const T* d, const Point& p, uint c ) {                          // (for int: >>, as doubles are not used by the decoder)
    const T a = d[(p.at-p.d)*4+c]+d[(p.at+p.d)*4+c]; if( p.four==0 ) return a/2;
    return (a*9-(d[(p.at-3*p.d)*4+c]+d[(p.at+3*p.d)*4+c]))/16;
  }

  static int part( int a, int b ) { return int( (sqword(a)*b+(255<<(TNB-1)))/(255<<TNB) ); }
  static void ycc( int* p ) {
    const sqword r = p[0], g = p[1], b = p[2]; const int half = 128<<TNB;
    p[0] = int( shr64( F16(0.29900)*r+F16(0.58700)*g+F16(0.11400)*b+32768, 16 ) );
    p[1] = int( shr64( F16(0.50000)*b-F16(0.16874)*r-F16(0.33126)*g+32768, 16 ) )+half;
    p[2] = int( shr64( F16(0.50000)*r-F16(0.41869)*g-F16(0.08131)*b+32768, 16 ) )+half;
  }
  // What a point would have by the usual conversion
  void usual( uint i, uint f_ycck, int* o ) const {
    uint j; int x[4],m; const int all = 255<<TNB;
    for( j=0; j<ni; j++ ) x[j] = int( ((i/step[j]%((1u<<lev)+1))*uint(all))>>lev );
    if( ni==1 ) x[1] = x[2] = x[0];
    if( ni<4 ) x[3] = all;
    if( (ni==4) && (no<4) ) for( j=0; j<3; j++ ) x[j] = part( x[j], x[3] );
    if( (ni<4) && (no==4) && (base!=BL_NONE) ) {
      m = x[0]>x[1] ? x[0] : x[1]; if( x[2]>m ) m = x[2];
      if( base==BL_GREY ) { int y[3] = { x[0],x[1],x[2] }; ycc( y ); m = y[0]; }
      x[3] = m; for( j=0; (base!=BL_TWICE) && (j<3); j++ ) x[j] = (base==BL_GREY) || (m==0) ? all : int( sqword(x[j])*all/m );
    }
    if( (no==4) && f_ycck ) for( j=0; j<3; j++ ) x[j] = all-x[j];
    if( (no<4) || f_ycck ) ycc( x );
    for( j=0; j<4; j++ ) o[j] = j<no ? x[j] : 0;
  }
};

struct Pipe {
  uint mode;
  uint turn;
  uint shrink;            // decode at 1/(1<<this) scale
  uint simple;            // no smooth upsampling of chroma
  uint planar;            // the components as they are, not via RGB
  uint filter;
  uint fine;              // the scaler: 1 does not round to 8 bits in between, 2 nor does and does
                          // columns first, 3 rounds and does columns first
  uint thumb;             // TH_IM: ImageMagick's -thumbnail, which gets to twice the size in simple ways
                          // first; TH_GAP: Pillow's thumbnail(), which averages NxN pixels to do so
  uint bgr;               // red and blue are swapped
  uint neg;               // CMYK: 1 the scaler has 255-x, as in Pillow and ImageMagick: half goes the other way.
                          // If it is to be RGB: 0 that is done before it is scaled, 1 and 2 after it, 1 as above.
                          // CMYK of RGB: 0 that is done after it is scaled, 1 and 2 before it
  uint black;             // CMYK of RGB: BL_*
  uint clip;              // the box was cut out first: the scaler does not see what is around it
  uint cosited;           // chroma: every other pixel, not an average
  uint dct;               // of the encoder
  int  tilt[2];           // the turned image is not quite upright, as with scans: what should be at x,y is
                          // tilt[0]*(y'-h/2) to the right and tilt[1]*(x-w/2) down; y' is with the latter.
                          // This is put right before anything else.
  int  box[4];            // x0,y0,x1,y1 (FX a pixel): what part of the turned image goes
  int  dst[4];            // to what part of the result (pixels); the rest is black
  const Map* map;         // PIX_FREE
  const Warp* warp;       // or 0.  This is done to the turned image too, with the tilt.
  uint warp_id;           // tells one from another; 0 if there is none
  const Tint* tint;       // or 0.  This is done to A's colours, and what comes of it is B's components.
  uint tint_id;
  uint early;             // before they are turned and scaled, and it is rounded; or else it is the last thing
};

enum { SLACK = 32 };                    // pixels that may be read beyond the last
template <class T> struct PlaneOf {
  T* p; uint w,h;
  void init( void ) { p=0; w=0; h=0; }
  void done( void ) { free(p); init(); }
  void alloc( uint _w, uint _h ) {
    w=_w; h=_h; p = (T*)malloc( (size_t(w)*h+SLACK)*sizeof(T) );
    if( p==0 ) out_of_memory();
    memset( p+size_t(w)*h, 0, SLACK*sizeof(T) );
  }
  T* row( uint y ) const { return p+size_t(w)*y; }
};
typedef PlaneOf<byte> Plane;

static byte clip8( int x ) { return byte( x<0 ? 0 : x>255 ? 255 : x ); }
template<class T> static inline T descale( T x, uint n ) { return (x+(1<<(n-1)))>>n; }
#if !F_AVX2
static int  clip15( int x ) { return x<-16384 ? -16384 : x>16383 ? 16383 : x; }     // so that nonsense does not overflow
#endif

//=============================================================================
// DCT.
//=============================================================================

#define ONE28 (sqword(1)<<28)

template<class T> static inline void idct1( const T* s, int d, T* o ) {
  T t0,t1,t2,t3,t10,t11,t12,t13,z1,z2,z3,z4,z5;
  z2 = s[2*d]; z3 = s[6*d];
  z1 = (z2+z3)*4433; t2 = z1-z3*15137; t3 = z1+z2*6270;
  t0 = (s[0]+s[4*d])*8192; t1 = (s[0]-s[4*d])*8192;
  t10 = t0+t3; t13 = t0-t3; t11 = t1+t2; t12 = t1-t2;
  t0 = s[7*d]; t1 = s[5*d]; t2 = s[3*d]; t3 = s[d];
  z1 = t0+t3; z2 = t1+t2; z3 = t0+t2; z4 = t1+t3; z5 = (z3+z4)*9633;
  t0 *= 2446; t1 *= 16819; t2 *= 25172; t3 *= 12299;
  z1 *= -7373; z2 *= -20995; z3 = z3*-16069+z5; z4 = z4*-3196+z5;
  t0 += z1+z3; t1 += z2+z4; t2 += z2+z3; t3 += z1+z4;
  o[0] = t10+t3; o[7] = t10-t3; o[1] = t11+t2; o[6] = t11-t2;
  o[2] = t12+t1; o[5] = t12-t1; o[3] = t13+t0; o[4] = t13-t0;
}
template<class T> static inline void idct1_4( const T* s, int d, T* o ) {
  T t0 = s[0]*16384, t2 = s[2*d]*15137-s[6*d]*6270, a = t0+t2, b = t0-t2;
  T z1 = s[7*d], z2 = s[5*d], z3 = s[3*d], z4 = s[d];
  t0 = z1*-1730+z2*11893-z3*17799+z4*8697;
  t2 = z1*-4176-z2*4926+z3*7373+z4*20995;
  o[0] = a+t2; o[3] = a-t2; o[1] = b+t0; o[2] = b-t0;
}
template<class T> static inline void idct1_2( const T* s, int d, T* o ) {
  T a = s[0]*32768, t = s[7*d]*-5906+s[5*d]*6967-s[3*d]*10426+s[d]*29692;
  o[0] = a+t; o[1] = a-t;
}

#if F_AVX2

// The bytes that r[0..7] are rounded down to, r[i] having those of column i
static inline void store_block( const V8* r, byte* o, uint stride, uint n ) {
  const I8 m = _mm256_broadcastsi128_si256( _mm_setr_epi8( 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15 ) );
  I8 a = _mm256_packus_epi16( _mm256_packs_epi32( I8(r[0]), I8(r[1]) ), _mm256_packs_epi32( I8(r[2]), I8(r[3]) ) );
  I8 b = _mm256_packus_epi16( _mm256_packs_epi32( I8(r[4]), I8(r[5]) ), _mm256_packs_epi32( I8(r[6]), I8(r[7]) ) );
  a = _mm256_shuffle_epi8( a, m ); b = _mm256_shuffle_epi8( b, m );
  const I8 c = _mm256_unpacklo_epi32( a, b ), d = _mm256_unpackhi_epi32( a, b );
  if( n==8 ) {
    const __m128i p = _mm256_castsi256_si128( c ), q = _mm256_castsi256_si128( d ), u = _mm256_extracti128_si256( c, 1 ), v = _mm256_extracti128_si256( d, 1 );
    _mm_storel_epi64( (__m128i*)o, p );            _mm_storeh_pi( (__m64*)(o+stride), _mm_castsi128_ps( p ) );
    _mm_storel_epi64( (__m128i*)(o+stride*2), q ); _mm_storeh_pi( (__m64*)(o+stride*3), _mm_castsi128_ps( q ) );
    _mm_storel_epi64( (__m128i*)(o+stride*4), u ); _mm_storeh_pi( (__m64*)(o+stride*5), _mm_castsi128_ps( u ) );
    _mm_storel_epi64( (__m128i*)(o+stride*6), v ); _mm_storeh_pi( (__m64*)(o+stride*7), _mm_castsi128_ps( v ) );
  } else {                                                   // 4 rows at most
    byte z[32]; uint y; _mm_storeu_si128( (__m128i*)z, _mm256_castsi256_si128( c ) ); _mm_storeu_si128( (__m128i*)(z+16), _mm256_castsi256_si128( d ) );
    for( y=0; y<n; y++ ) memcpy( o+y*stride, z+y*8, n );
  }
}

static void idct( const short* b, const word* q, uint n, byte* o, uint stride ) {
  V8 s[8],r[8]; uint i; I8 x = _mm256_setzero_si256(); const I8 lo = _mm256_set1_epi32( -4096 ), hi = _mm256_set1_epi32( 4096 );
  for( i=0; i<8; i++ ) {
    const I8 v = _mm256_mullo_epi32( _mm256_cvtepi16_epi32( _mm_loadu_si128( (const __m128i*)(b+i*8) ) ), _mm256_cvtepu16_epi32( _mm_loadu_si128( (const __m128i*)(q+i*8) ) ) );
    s[i] = V8( _mm256_max_epi32( lo, _mm256_min_epi32( hi, v ) ) );
    x = _mm256_or_si256( x, i ? I8(s[i]) : _mm256_blend_epi32( I8(s[i]), _mm256_setzero_si256(), 1 ) );
  }
  if( (n==1) || _mm256_testz_si256( x, x ) ) {
    const byte c = clip8( descale( s[0][0], 3 )+128 );
    for( i=0; i<n; i++ ) memset( o+i*stride, c, n );
    return;
  }
  const uint d1 = n==8 ? 11 : n==4 ? 12 : 13;
  if( n==8 ) idct1( s, 1, r ); else if( n==4 ) idct1_4( s, 1, r ); else idct1_2( s, 1, r );
  for( i=0; i<8; i++ ) s[i] = i<n ? V8( _mm256_max_epi32( _mm256_set1_epi32( -16384 ), _mm256_min_epi32( _mm256_set1_epi32( 16383 ), I8(descale( r[i], d1 )) ) ) ) : V8( _mm256_setzero_si256() );
  transpose8( (I8*)s );
  if( n==8 ) idct1( s, 1, r ); else if( n==4 ) idct1_4( s, 1, r ); else idct1_2( s, 1, r );
  for( i=0; i<8; i++ ) r[i] = i<n ? descale( r[i], d1+7 )+128 : r[0];
  store_block( r, o, stride, n );
}

#else

// A block to nxn pixels, n = 8,4,2,1.
static void idct( const short* b, const word* q, uint n, byte* o, uint stride ) {
  int s[64], t[64], r[8]; uint i,j,x; int v;
  for( i=0,x=0; i<64; i++ ) {
    v = b[i]*int(q[i]); s[i] = v<-4096 ? -4096 : v>4096 ? 4096 : v;
    if( i ) x |= uint(s[i]);
  }
  if( (x==0) || (n==1) ) {
    byte c = clip8( descale( s[0], 3 )+128 );
    for( i=0; i<n; i++ ) memset( o+i*stride, c, n );
    return;
  }
  if( n==8 ) {
    for( i=0; i<8; i++ ) { idct1( s+i, 8, r ); for( j=0; j<8; j++ ) t[j*8+i] = clip15( descale( r[j], 11 ) ); }
    for( j=0; j<8; j++,o+=stride ) { idct1( t+j*8, 1, r ); for( i=0; i<8; i++ ) o[i] = clip8( descale( r[i], 18 )+128 ); }
  } else if( n==4 ) {
    for( i=0; i<8; i++ ) if( i!=4 ) { idct1_4( s+i, 8, r ); for( j=0; j<4; j++ ) t[j*8+i] = clip15( descale( r[j], 12 ) ); }
    for( j=0; j<4; j++,o+=stride ) { idct1_4( t+j*8, 1, r ); for( i=0; i<4; i++ ) o[i] = clip8( descale( r[i], 19 )+128 ); }
  } else {
    for( i=0; i<8; i++ ) { idct1_2( s+i, 8, r ); for( j=0; j<2; j++ ) t[j*8+i] = clip15( descale( r[j], 13 ) ); }
    for( j=0; j<2; j++,o+=stride ) { idct1_2( t+j*8, 1, r ); for( i=0; i<2; i++ ) o[i] = clip8( descale( r[i], 20 )+128 ); }
  }
}

#endif

template<class T> static inline void fdct1( T* s, int d, uint pass ) {
  T t0 = s[0]+s[7*d], t7 = s[0]-s[7*d], t1 = s[d]+s[6*d], t6 = s[d]-s[6*d];
  T t2 = s[2*d]+s[5*d], t5 = s[2*d]-s[5*d], t3 = s[3*d]+s[4*d], t4 = s[3*d]-s[4*d];
  T t10 = t0+t3, t13 = t0-t3, t11 = t1+t2, t12 = t1-t2, z1,z2,z3,z4,z5;
  uint n = pass ? 15 : 11;
  if( pass ) { s[0] = descale( t10+t11, 2 ); s[4*d] = descale( t10-t11, 2 ); }
  else       { s[0] = (t10+t11)*4;           s[4*d] = (t10-t11)*4; }
  z1 = (t12+t13)*4433;
  s[2*d] = descale( z1+t13*6270, n ); s[6*d] = descale( z1-t12*15137, n );
  z1 = t4+t7; z2 = t5+t6; z3 = t4+t6; z4 = t5+t7; z5 = (z3+z4)*9633;
  t4 *= 2446; t5 *= 16819; t6 *= 25172; t7 *= 12299;
  z1 *= -7373; z2 *= -20995; z3 = z3*-16069+z5; z4 = z4*-3196+z5;
  s[7*d] = descale( t4+z1+z3, n ); s[5*d] = descale( t5+z2+z4, n );
  s[3*d] = descale( t6+z2+z3, n ); s[d]   = descale( t7+z1+z4, n );
}

// libjpeg's "ifast", which ImageMagick uses.  It leaves factors to the quantiser.
static const word aan_scale[8] = { 16384,22725,21407,19266,16384,12873,8867,4520 };
template<class T> static inline void fdct1_fast( T* s, int d ) {
  T t0 = s[0]+s[7*d], t7 = s[0]-s[7*d], t1 = s[d]+s[6*d], t6 = s[d]-s[6*d];
  T t2 = s[2*d]+s[5*d], t5 = s[2*d]-s[5*d], t3 = s[3*d]+s[4*d], t4 = s[3*d]-s[4*d];
  T t10 = t0+t3, t13 = t0-t3, t11 = t1+t2, t12 = t1-t2, z1,z2,z3,z4,z5,z11,z13;
  s[0] = t10+t11; s[4*d] = t10-t11;
  z1 = (((t12+t13)*181)>>8);
  s[2*d] = t13+z1; s[6*d] = t13-z1;
  t10 = t4+t5; t11 = t5+t6; t12 = t6+t7;
  z5 = (((t10-t12)*98)>>8);
  z2 = ((t10*139)>>8)+z5; z4 = ((t12*334)>>8)+z5; z3 = ((t11*181)>>8);
  z11 = t7+z3; z13 = t7-z3;
  s[5*d] = z13+z2; s[3*d] = z13-z2; s[d] = z11+z4; s[7*d] = z11-z4;
}

static sqword cospi( sqword x );
static sqword exact_cos[8][8];            // 28 fraction bits
static void init_exact( void ) {
  int u,x;
  for( u=0; u<8; u++ ) for( x=0; x<8; x++ )
    exact_cos[u][x] = u ? cospi( (sqword(1)<<24)*((2*x+1)*u) )/2 : 94906266;       // /sqrt(8)
}

// 8x8 pixels to coefficients, as many quantiser steps of 1/PF1.  To round that
// gives what libjpeg does.
struct Fdct {
  uint type; int div[64];
  double inv[64];         // F_AVX2: 1/div
  void init( uint _type, const word* q ) {
    uint i;
    type = _type;
    if( (type==DCT_EXACT) && (exact_cos[0][0]==0) ) init_exact();
    for( i=0; i<64; i++ ) {
      div[i] = q[i] ? q[i] : 1;
      if( type==DCT_ISLOW ) div[i] *= 8;
      if( type==DCT_IFAST ) {
        static const uint one = 1<<13;
        uint k = (uint(aan_scale[i&7])*aan_scale[i>>3]+one)>>14;   // as jcdctmgr.c has them
        div[i] = int( (sqword(div[i])*k+1024)>>11 );
        if( div[i]<1 ) div[i] = 1;
      }
      inv[i] = 1.0/div[i];
    }
  }
#if F_AVX2
  // t*k/div, towards 0.  That is not nearer to the next whole number than 1/div (or
  // k/div), which is far more than what can be wrong here, and than what is added so
  // that whole numbers do not come out as less.
  void divide( const I8* t, double k, double least, int* o ) const {
    uint i; const __m128i* x4 = (const __m128i*)t; const D4 kk = _mm256_set1_pd( k ), e = _mm256_set1_pd( least ), m = _mm256_set1_pd( -0.0 );
    for( i=0; i<64; i+=4 ) {
      const D4 x = _mm256_cvtepi32_pd( _mm_loadu_si128( x4+i/4 ) );
      const D4 y = _mm256_mul_pd( _mm256_mul_pd( x, kk ), _mm256_loadu_pd( inv+i ) );
      _mm_storeu_si128( (__m128i*)(o+i), _mm256_cvttpd_epi32( _mm256_add_pd( y, _mm256_or_pd( e, _mm256_and_pd( x, m ) ) ) ) );
    }
  }
  // The sums of cosT[k]*t[k], where t are 4 lines of 8 numbers
  static inline void lines( I8& a, I8& b, const I8* c, const int* t ) {
    uint k; a = b = _mm256_setzero_si256();
    for( k=0; k<8; k++ ) { const I8 v = _mm256_set1_epi32( t[k] ); a = _mm256_add_epi64( a, _mm256_mul_epi32( v, c[k*2] ) ); b = _mm256_add_epi64( b, _mm256_mul_epi32( v, c[k*2+1] ) ); }
  }
  // DCT_EXACT of t, with f fraction bits
  void exact( const int* t, uint f, int* o ) const {
    I8 c[16],h[16],r[8]; uint j,k;
    for( k=0; k<8; k++ ) { c[k*2] = _mm256_setr_epi64x( exact_cos[0][k], exact_cos[1][k], exact_cos[2][k], exact_cos[3][k] ); c[k*2+1] = _mm256_setr_epi64x( exact_cos[4][k], exact_cos[5][k], exact_cos[6][k], exact_cos[7][k] ); }
    for( j=0; j<8; j++ ) { lines( h[j*2], h[j*2+1], c, t+j*8 ); h[j*2] = div64<12>( h[j*2] ); h[j*2+1] = div64<12>( h[j*2+1] ); }
    // Each product is divided on its own.  2^62 makes it positive, for the shift.
    const I8 big = _mm256_set1_epi64x( sqword(1)<<62 ), all = _mm256_set1_epi64x( sqword(8)<<(62-28) );
    for( j=0; j<8; j++ ) {
      I8 s[2]; uint i;
      for( i=0; i<2; i++ ) {
        I8 a = _mm256_setzero_si256();
        for( k=0; k<8; k++ ) {
          const I8 x = _mm256_mul_epi32( _mm256_set1_epi32( int(exact_cos[j][k]) ), h[k*2+i] );
          a = _mm256_add_epi64( a, _mm256_srli_epi64( _mm256_add_epi64( _mm256_add_epi64( x, big ), _mm256_srli_epi64( _mm256_srai_epi32( x, 31 ), 64-28 ) ), 28 ) );
        }
        s[i] = _mm256_sub_epi64( a, all );
      }
      r[j] = pack64( s[0], s[1] );
    }
    divide( r, double(PF1)/(65536<<f), 1.0/(sqword(1)<<32), o );
  }
  void run( const byte* s, uint stride, int* o ) const {
    V8 t[8]; uint j;
    if( type==DCT_EXACT ) { int a[64]; for( j=0; j<8; j++ ) st( a+j*8, _mm256_sub_epi32( ld_bytes( s+j*stride ), _mm256_set1_epi32( 128 ) ) ); exact( a, 0, o ); return; }
    for( j=0; j<8; j++ ) t[j] = V8( ld_bytes( s+j*stride ) )-128;
    transpose8( (I8*)t );
    if( type==DCT_ISLOW ) { fdct1( t, 1, 0 ); transpose8( (I8*)t ); fdct1( t, 1, 1 ); }
    else                  { fdct1_fast( t, 1 ); transpose8( (I8*)t ); fdct1_fast( t, 1 ); }
    divide( (const I8*)t, PF1, 1.0/(1<<22), o );
  }
  void run_fine( const int* s, uint stride, int* o ) const {
    int t[64]; uint j;
    for( j=0; j<8; j++ ) st( t+j*8, _mm256_sub_epi32( ld( s+j*stride ), _mm256_set1_epi32( 128<<MFB ) ) );
    exact( t, MFB, o );
  }
#else
  void run( const byte* s, uint stride, int* o ) const {
    int t[64]; uint i,j,k;
    for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) t[j*8+i] = s[j*stride+i]-128;
    if( type==DCT_ISLOW ) {
      for( j=0; j<8; j++ ) fdct1( t+j*8, 1, 0 );
      for( i=0; i<8; i++ ) fdct1( t+i, 8, 1 );
    } else if( type==DCT_IFAST ) {
      for( j=0; j<8; j++ ) fdct1_fast( t+j*8, 1 );
      for( i=0; i<8; i++ ) fdct1_fast( t+i, 8 );
    } else {
      sqword h[64],a;
      for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) { for( a=0,k=0; k<8; k++ ) a += exact_cos[i][k]*t[j*8+k]; h[j*8+i] = a/4096; }
      for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) {
        for( a=0,k=0; k<8; k++ ) a += exact_cos[j][k]*h[k*8+i]/ONE28;                                                    // 16 bits
        o[j*8+i] = int( a*PF1/(sqword(div[j*8+i])<<16) );
      }
      return;
    }
    for( i=0; i<64; i++ ) o[i] = t[i]*PF1/div[i];
  }
  // Of pixels with MFB fraction bits; DCT_EXACT only.
  void run_fine( const int* s, uint stride, int* o ) const {
    uint i,j,k; sqword h[64],a;
    for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) { for( a=0,k=0; k<8; k++ ) a += exact_cos[i][k]*(s[j*stride+k]-(128<<MFB)); h[j*8+i] = a/4096; }
    for( j=0; j<8; j++ ) for( i=0; i<8; i++ ) {
      for( a=0,k=0; k<8; k++ ) a += exact_cos[j][k]*h[k*8+i]/ONE28;
      o[j*8+i] = int( a*PF1/(sqword(div[j*8+i])<<(16+MFB)) );
    }
  }
#endif
};

//=============================================================================
// Decoding.
//=============================================================================

static uint cdiv( uint a, uint b ) { return (a+b-1)/b; }

// Component c, at n/8 scale.
static void decode_plane( const Frame& F, uint c, uint n, Plane& P ) {
  const Comp& C = F.c[c]; uint x,y,w,h;
  Plane Q;
  w = cdiv( F.w*C.h*n, F.maxh*8 ); h = cdiv( F.h*C.v*n, F.maxv*8 );
  Q.alloc( C.w8*n, C.h8*n );
  for( y=0; y<C.h8; y++ ) for( x=0; x<C.w8; x++ )
    idct( C.p+(size_t(y)*C.bw+x)*64, C.q, n, Q.row(y*n)+x*n, Q.w );
  P.alloc( w, h );
  for( y=0; y<h; y++ ) memcpy( P.row(y), Q.row(y), w );
  Q.done();
}

// Up to wxh, as jdsample.c does.  rx or ry 0: by a ratio that is not a whole number,
// which libjpeg does not do.
static void upsample( Plane& P, uint rx, uint ry, uint w, uint h, uint simple ) {
  uint x,y,n = P.w; Plane Q; const byte *a,*b; byte* o; int t,l,r;
  if( (rx==1) && (ry==1) ) return;
  if( (rx==0) || (ry==0) ) {
    Q.alloc( w, h );
    for( y=0; y<h; y++ ) for( x=0,o=Q.row(y),a=P.row(uint(qword(y)*P.h/h)); x<w; x++ ) o[x] = a[qword(x)*n/w];
    P.done(); P = Q;
    return;
  }
  Q.alloc( n*rx, h );
  for( y=0; y<h; y++ ) {
    uint sy = y/ry; if( sy>=P.h ) sy = P.h-1;
    a = P.row( sy ); o = Q.row( y );
    if( simple || (rx>2) || (ry>2) || ((rx==2) && (n<=2)) ) {
      for( x=0; x<Q.w; x++ ) o[x] = a[x/rx];
      continue;
    }
    b = ry==1 ? a : P.row( y&1 ? (sy+1<P.h ? sy+1 : sy) : (sy ? sy-1 : 0) );
    if( rx==1 ) { for( x=0; x<n; x++ ) o[x] = byte( (a[x]*3+b[x]+(y&1 ? 2 : 1))>>2 ); continue; }
    if( ry==1 ) {
      o[0] = a[0]; o[1] = byte( (a[0]*3+a[1]+2)>>2 );
      for( x=1; x<n-1; x++ ) { o[x*2] = byte( (a[x]*3+a[x-1]+1)>>2 ); o[x*2+1] = byte( (a[x]*3+a[x+1]+2)>>2 ); }
      o[x*2] = byte( (a[x]*3+a[x-1]+1)>>2 ); o[x*2+1] = a[x];
      continue;
    }
    t = a[0]*3+b[0]; r = a[1]*3+b[1];
    o[0] = byte( (t*4+8)>>4 ); o[1] = byte( (t*3+r+7)>>4 );
    for( l=t,t=r,x=1; x<n-1; x++,l=t,t=r ) {
      r = a[x+1]*3+b[x+1];
      o[x*2] = byte( (t*3+l+8)>>4 ); o[x*2+1] = byte( (t*3+r+7)>>4 );
    }
    o[x*2] = byte( (t*3+l+8)>>4 ); o[x*2+1] = byte( (t*4+7)>>4 );
  }
  P.done(); P.alloc( w, h );
  for( y=0; y<h; y++ ) for( x=0,o=P.row(y),a=Q.row(y); x<w; x++ ) o[x] = a[x<Q.w ? x : Q.w-1];
  Q.done();
}


static void to_rgb( Plane* P ) {
  size_t i,n = size_t(P[0].w)*P[0].h; int r[256],b[256],gr[256],gb[256],x,y,c,d;
  for( i=0; i<256; i++ ) {
    x = int(i)-128;
    r[i] = shr( F16(1.40200)*x+32768, 16 ); b[i] = shr( F16(1.77200)*x+32768, 16 );
    gr[i] = -F16(0.71414)*x+32768; gb[i] = -F16(0.34414)*x;
  }
  i = 0;
#if F_AVX2
  for( ; i+8<=n; i+=8 ) {
    const V8 y = V8( ld_bytes( P[0].p+i ) ), c = V8( ld_bytes( P[1].p+i ) )-128, d = V8( ld_bytes( P[2].p+i ) )-128;
    store_bytes( P[0].p+i, I8( y+((F16(1.40200)*d+32768)>>16) ) );
    store_bytes( P[1].p+i, I8( y+((-F16(0.34414)*c-F16(0.71414)*d+32768)>>16) ) );
    store_bytes( P[2].p+i, I8( y+((F16(1.77200)*c+32768)>>16) ) );
  }
#endif
  for( ; i<n; i++ ) {
    y = P[0].p[i]; c = P[1].p[i]; d = P[2].p[i];
    P[0].p[i] = clip8( y+r[d] ); P[1].p[i] = clip8( y+shr( gb[c]+gr[d], 16 ) ); P[2].p[i] = clip8( y+b[c] );
  }
}
static void to_ycc( Plane* P, uint f_bgr ) {
  size_t i=0,n = size_t(P[0].w)*P[0].h; int r,g,b;
#if F_AVX2
  const byte *R = P[f_bgr ? 2 : 0].p, *G = P[1].p, *B = P[f_bgr ? 0 : 2].p; const int half = (128<<16)+32767;
  for( ; i+8<=n; i+=8 ) {
    const V8 r = V8( ld_bytes( R+i ) ), g = V8( ld_bytes( G+i ) ), b = V8( ld_bytes( B+i ) );
    store_bytes( P[0].p+i, I8( (F16(0.29900)*r+F16(0.58700)*g+F16(0.11400)*b+32768)>>16 ) );
    store_bytes( P[1].p+i, I8( ((b<<15)-F16(0.16874)*r-F16(0.33126)*g+half)>>16 ) );
    store_bytes( P[2].p+i, I8( ((r<<15)-F16(0.41869)*g-F16(0.08131)*b+half)>>16 ) );
  }
#endif
  for( ; i<n; i++ ) {
    r = P[f_bgr ? 2 : 0].p[i]; g = P[1].p[i]; b = P[f_bgr ? 0 : 2].p[i];
    P[0].p[i] = byte( (F16(0.29900)*r+F16(0.58700)*g+F16(0.11400)*b+32768)>>16 );
    P[1].p[i] = byte( (-F16(0.16874)*r-F16(0.33126)*g+32768*b+(128<<16)+32767)>>16 );
    P[2].p[i] = byte( (32768*r-F16(0.41869)*g-F16(0.08131)*b+(128<<16)+32767)>>16 );
  }
}

static void turn_plane( Plane& P, uint g ) {
  uint x,y; Plane Q; const byte* s; byte* o;
  if( g==0 ) return;
  if( g&4 ) Q.alloc( P.h, P.w ); else Q.alloc( P.w, P.h );
  for( y=0; y<Q.h; y++ ) {
    uint yy = g&2 ? Q.h-1-y : y;
    o = Q.row(y);
    if( g&4 ) { for( x=0; x<Q.w; x++ ) o[x] = P.p[size_t(g&1 ? Q.w-1-x : x)*P.w+yy]; }
    else {
      s = P.row(yy);
      if( g&1 ) for( x=0; x<Q.w; x++ ) o[x] = s[Q.w-1-x]; else memcpy( o, s, Q.w );
    }
  }
  P.done(); P = Q;
}

//=============================================================================
// Scaling.
//=============================================================================

// sin(pi x) and what is made of it; x and results have 28 fraction bits.
static sqword mul28( sqword a, sqword b ) { return (a*b)/ONE28; }
static sqword sinpi( sqword x ) {
  static const sqword PI28 = 843314857;
  sqword n = (x+(x<0 ? -ONE28/2 : ONE28/2))/ONE28, t,r,z;
  t = mul28( x-n*ONE28, PI28 ); z = mul28( t, t ); r = t;
  #define TERM(i) t = -mul28( t, z )/(i*(i+1)); r += t;      // (a loop would really divide)
  TERM(2) TERM(4) TERM(6) TERM(8) TERM(10) TERM(12) TERM(14)
  #undef TERM
  return n&1 ? -r : r;
}
static sqword sinc( sqword x ) { return (x>-256) && (x<256) ? ONE28 : sinpi(x)*ONE28/mul28( x, 843314857 ); }
static sqword cospi( sqword x ) { return sinpi( x+ONE28/2 ); }

// The cubic of a = -A/100.
static sqword cubic( sqword x, int A ) {
  if( x>=2*ONE28 ) return 0;
  sqword x2 = mul28( x, x ), x3 = mul28( x2, x );
  if( x<ONE28 ) return ((200-A)*x3-(300-A)*x2)/100+ONE28;
  return (-A*x3+5*A*x2-8*A*x+4*A*ONE28)/100;
}

// The filter at x>=0.
static sqword filter_at( uint f, sqword x ) {
  sqword x2,x3;
  switch( f ) {
  case FLT_BOX: case FLT_POINT: return x<=ONE28/2 ? ONE28 : 0;
  case FLT_TRIANGLE: case FLT_LINEAR: return x<ONE28 ? ONE28-x : 0;
  case FLT_HAMMING:
    if( x>=ONE28 ) return 0;
    return mul28( sinc(x), (54*ONE28+46*cospi(x))/100 );
  case FLT_CATROM: case FLT_CUBIC: return cubic( x, 50 );
  case FLT_CUBIC75: case FLT_CUBIC_CV: return cubic( x, 75 );
  case FLT_CUBIC100: return cubic( x, 100 );
  case FLT_LANCZOSSH: case FLT_LANCZOS3: return x<3*ONE28 ? mul28( sinc(x), sinc(x/3) ) : 0;
  case FLT_LANCZOS2: return x<2*ONE28 ? mul28( sinc(x), sinc(x/2) ) : 0;
  case FLT_MITCHELL:
    if( x>=2*ONE28 ) return 0;
    x2 = mul28( x, x ); x3 = mul28( x2, x );
    if( x<ONE28 ) return (21*x3-36*x2+16*ONE28)/18;
    return (-7*x3+36*x2-60*x+32*ONE28)/18;
  case FLT_GAUSS:           // a cubic B-spline, which is about that
    if( x>=2*ONE28 ) return 0;
    x2 = mul28( x, x ); x3 = mul28( x2, x );
    if( x<ONE28 ) return (3*x3-6*x2+4*ONE28)/6;
    x = 2*ONE28-x;
    return mul28( mul28( x, x ), x )/6;
  }
  return 0;
}
static uint filter_width( uint f ) {      // in halves
  static const byte w[FLT_ALL] = { 1,1,2,2,4,6,4,4,4,4,4,2,4,4,6,1 };
  return w[f];
}

#if F_AVX2
// Weights of less than 28 bits as two parts of 16, for each 16 of them: first w&4095, then w>>12
static short* halves( const int* w, uint n, uint wide ) {
  uint i,j; const uint m = (wide+15)&~15u; short* h = (short*)calloc( size_t(n)*m*2+1, sizeof(short) ); if( h==0 ) out_of_memory();
  for( i=0; i<n; i++ ) for( j=0; j<wide; j++ ) {
    const int x = w[size_t(i)*wide+j]; short* o = h+size_t(i)*m*2+(j&~15u)*2+(j&15);
    o[0] = short( x&4095 ); o[16] = short( x>>12 );
  }
  return h;
}
#endif

// The pixels that Pillow's BOX takes.  One that is half in it goes by what is left of it
// when doubles are rounded, so this is done as there: volatile, so that each step is.
struct PillowBox {
  volatile double c,ss; int a,b;
  void init( int x0, int x1, uint n, uint size, uint u, uint i ) {
    volatile float f0 = float( double(x0)/u ), f1 = float( double(x1)/u ), fl = f1-f0;
    volatile double s = double(fl)/n, w = s<1 ? 1.0 : s, sup = w*0.5, t;
    ss = 1.0/w; c = (i+0.5)*s; c = f0+c;
    t = c-sup; t = t+0.5; a = t<0 ? 0 : t<size ? int(t) : int(size);
    t = c+sup; t = t+0.5; b = t<0 ? 0 : t<size ? int(t) : int(size);
  }
  uint in( int x ) const { volatile double t = x-c; t = t+0.5; t = t*ss; return (t>-0.5) && (t<=0.5); }
};

// The weights that make n pixels of the part x0..x1 (1/FX) of a line of size: wide
// for each, a multiple of 8, with zeros after those that count.
struct Weights {
  uint n; int *first,*cnt; int* w; uint wide;
  short* h;                 // F_AVX2: w as 2*wide numbers for each, w&4095 and w>>12
  struct Key { uint f; int x0,x1; uint n,size,u,f_low; } K; uint used;

  // n pixels of x0..x1, where a pixel is u and there are size of them.  f_low, for
  // FLT_POINT: the lower one if it is between two.  2, for FLT_BOX: as Pillow does it.
  static const Weights& get( uint f, int x0, int x1, uint n, uint size, uint u=FX, uint f_low=0 ) {
    enum { MOST = 16 }; static Weights S[MOST]; static uint at;
    uint i,j=0; const Key k = { f,x0,x1,n,size,u,f_low };
    for( i=0; i<MOST; i++ ) {
      if( S[i].used && (memcmp( &S[i].K, &k, sizeof(k) )==0) ) { S[i].used = ++at; return S[i]; }
      if( S[i].used<S[j].used ) j = i;
    }
    if( S[j].used ) S[j].done();
    S[j].make( f, x0, x1, n, size, u, f_low ); S[j].K = k; S[j].used = ++at;
    return S[j];
  }

  void done( void ) { free(first); free(cnt); free(w); free(h); }
  void make( uint f, int x0, int x1, uint _n, uint size, uint u, uint f_low ) {
    uint i; int j,a,b; sqword len = x1-x0, c, num, den, sup, t, sum, all, lo, hi; PillowBox PB;
    n = _n; h = 0;
    den = 2*u*sqword(n);                                    // of the centre c
    uint f_fix = ((f>=FLT_LINEAR) && (f<=FLT_CUBIC_CV)) || (f==FLT_POINT) || (len<=sqword(u)*n);     // the filter is not widened
    sup = f_fix ? sqword(filter_width(f))*den/2 : sqword(filter_width(f))*len;   // in 1/den
    if( f==FLT_LANCZOSSH ) sup = sup/1024*(SHARP28/1024)/256;
    const uint most = uint( sup*2/den )+3; wide = up8( most );
    first = (int*)malloc( n*sizeof(int) ); cnt = (int*)malloc( n*sizeof(int) ); w = (int*)calloc( size_t(n)*wide, sizeof(int) );
    if( !first || !cnt || !w ) out_of_memory();
    for( i=0; i<n; i++ ) {
      int* o = w+size_t(i)*wide;
      c = 2*sqword(n)*x0+(2*sqword(i)+1)*len;
      if( (f==FLT_AREA) && !f_fix ) {                         // how much of a pixel is in it
        lo = c-len; hi = c+len;
        if( lo<0 ) lo = 0;
        if( hi>den*size ) hi = den*size;
        a = int(lo/den); b = int((hi+den-1)/den);
      } else {
        a = c-sup+den/2<0 ? 0 : int((c-sup+den/2)/den); b = c+sup+den/2<0 ? 0 : int((c+sup+den/2)/den);
        if( b>int(size) ) b = int(size);
        if( f_low==2 ) { PB.init( x0, x1, n, size, u, i ); a = PB.a; b = PB.b; }
      }
      if( (f==FLT_POINT) || (b<=a) ) {
        a = c<1 ? 0 : int((c-f_low)/den); if( a>=int(size) ) a = int(size)-1;
        b = a+1;
      }
      if( b-a>int(most) ) b = a+int(most);
      first[i] = a; cnt[i] = b-a; sum = all = 0;
      for( j=a; j<b; j++ ) {
        if( b-a==1 ) t = ONE28;                               // (it may be far away)
        else if( f_low==2 ) t = PB.in( j ) ? ONE28 : 0;
        else if( (f==FLT_AREA) && !f_fix ) {
          num = (j+1)*den<hi ? (j+1)*den : hi; num -= j*den>lo ? j*den : lo;
          t = num*ONE28/den;
        } else {
          num = 2*u*sqword(n)*j+u*sqword(n)-c; if( num<0 ) num = -num;
          t = f_fix ? num*ONE28/den : num*ONE28/(2*len);
          if( f==FLT_LANCZOSSH ) t = t*ONE28/SHARP28;
          t = filter_at( f==FLT_AREA ? uint(FLT_TRIANGLE) : f, t );
        }
        o[j-a] = int(t); sum += t; all += t<0 ? -t : t;
      }
      if( sum*7<=all*4 ) {                                   // only the tail of it is in the image; 255*all has to fit, too
        bzero( o, b-a ); o[0] = 1<<22; continue; }
      for( j=0; j<b-a; j++ ) { num = (sqword(o[j])<<23)/sum; o[j] = int( num>=0 ? (num+1)/2 : (num-1)/2 ); }
    }
#if F_AVX2
    h = halves( w, n, wide );
#endif
  }
};

// The weights for axis a of a Map, of what is subsampled by r in the result and has
// num/den of the pixels of the image in the source, of which there are size.
struct MapWeights {
  uint n; int *first,*cnt; int* w; uint wide; short* h;
  void done( void ) { free(first); free(cnt); free(w); free(h); }
  void make( const Map& M, uint a, uint chroma, int skip, uint _n, uint r, uint num, uint den, uint size ) {
    uint i,j,q; int x,x0,x1,k,f; sqword c,z,s,sum,sa; const int* K = M.k[chroma && M.own][a];
    const sqword d = chroma && !M.own ? cmax( sqword(M.dist[0][a])*num/den, 1 ) : M.dist[chroma && M.own][a];
    const sqword sup = (KH+1)*d*(FX>>KSB);                  // it is 0 from here on
    n = _n; uint most = uint( sup*2/FX )+2; if( most>size ) most = size;
    wide = up8( most );
    first = (int*)malloc( n*sizeof(int) ); cnt = (int*)malloc( n*sizeof(int) ); w = (int*)malloc( size_t(n)*wide*sizeof(int) );
    if( !first || !cnt || !w ) out_of_memory();
    for( i=0; i<n; i++ ) {
      int* o = w+size_t(i)*wide;
      for( c=0,j=0; j<r; j++ ) {                             // the pixels that this one covers
        sqword p = sqword(i)*r+j-skip; q = p<0 ? 0 : p>=sqword(M.n[a]) ? M.n[a]-1 : uint(p);
        c += M.where( a, q );
      }
      c = (c*2/int(r)+FX)*num/den-FX;                        // of 1/(2*FX)
      c = shr64( c, 1 );
      if( c<-FX ) c = -FX; if( c>sqword(size)*FX ) c = sqword(size)*FX;
      x0 = int( shr64( c-sup, FXB ) )+1; x1 = int( shr64( c+sup, FXB ) )+1;       // before this
      f = x0<0 ? 0 : x0; if( f>int(size)-1 ) f = int(size)-1;
      j = uint( x1>int(size) ? int(size) : x1<=f ? f+1 : x1 )-uint(f); if( j>most ) j = most;
      first[i] = f; cnt[i] = int(j); memset( o, 0, wide*sizeof(int) );
      for( sum=sa=0,x=x0; x<x1; x++ ) {
        s = (sqword(x)*FX-c+sup)*4096*(1<<KSB)/(d*FX);        // from the 0 before the first of K, 12 fraction bits
        k = int( s>>12 ); z = s&4095;
        z = (k>0 && k<=KN ? K[k-1]*(4096-z) : 0)+(k<KN ? K[k]*z : 0);
        q = uint( x<f ? 0 : x-f ); if( q>=j ) q = j-1;       // beyond the edge it goes on as at the edge
        z /= 16; o[q] += int(z); sum += z; sa += z<0 ? -z : z;
      }
      if( sum*4<sa || sum<=0 ) { memset( o, 0, j*sizeof(int) ); x = int( (c+FX/2)>>FXB )-f; o[x<0 ? 0 : x>=int(j) ? int(j)-1 : x] = 1<<MWB; continue; }
      for( q=0; q<j; q++ ) { z = (sqword(o[q])<<(MWB+1))/sum; o[q] = int( z>=0 ? (z+1)/2 : (z-1)/2 ); }
    }
#if F_AVX2
    h = halves( w, n, wide );
#else
    h = 0;
#endif
  }
  static sqword cmax( sqword a, sqword b ) { return a>b ? a : b; }
};

// Pillow's reduce(): the mean of fx*fy pixels, of the part b (in pixels) of S.
static void reduce( const Plane& S, Plane& D, const int* b, uint fx, uint fy ) {
  uint x,y,i,j,n,m,w = uint(b[2]-b[0]), h = uint(b[3]-b[1]); uint* a;
  D.alloc( cdiv( w, fx ), cdiv( h, fy ) );
  a = (uint*)malloc( w*sizeof(uint) ); if( a==0 ) out_of_memory();
  for( y=0; y<D.h; y++ ) {
    m = h-y*fy<fy ? h-y*fy : fy;
    memset( a, 0, w*sizeof(uint) );
    for( j=0; j<m; j++ ) { const byte* s = S.row( uint(b[1])+y*fy+j )+b[0]; for( x=0; x<w; x++ ) a[x] += s[x]; }
    for( x=0; x<D.w; x++ ) {
      n = w-x*fx<fx ? w-x*fx : fx; uint s = 0;
      for( i=0; i<n; i++ ) s += a[x*fx+i];
      n *= m; D.row(y)[x] = byte( ((s+n/2)*qword((1<<24)/n))>>24 );
    }
  }
  free(a);
}

#if F_AVX2

// Sums of 8 ints for each of a..d
static inline __m128i sums4( I8 a, I8 b, I8 c, I8 d ) {
  const I8 s = _mm256_hadd_epi32( _mm256_hadd_epi32( a, b ), _mm256_hadd_epi32( c, d ) );
  return _mm_add_epi32( _mm256_castsi256_si128( s ), _mm256_extracti128_si256( s, 1 ) );
}
static inline I8 sum_bytes( const byte* p, const short* w, int n ) {
  int j; I8 a = _mm256_setzero_si256(), b = a;
  for( j=0; j<n; j+=16 ) {
    const I8 v = _mm256_cvtepu8_epi16( _mm_loadu_si128( (const __m128i*)(p+j) ) );
    a = _mm256_add_epi32( a, _mm256_madd_epi16( v, ld( w+j*2 ) ) ); b = _mm256_add_epi32( b, _mm256_madd_epi16( v, ld( w+j*2+16 ) ) );
  }
  return _mm256_add_epi32( a, _mm256_slli_epi32( b, 12 ) );
}
// n pixels, each the sum of X.cnt[x] from s+X.first[x] on, times X.w, shifted by sh
// and not less than lo or more than hi.
template<class W> static void across( const byte* s, int* o, uint n, const W& X, uint sh, int lo, int hi ) {
  uint x; const __m128i half = _mm_set1_epi32( 1<<(sh-1) ), l = _mm_set1_epi32( lo ), h = _mm_set1_epi32( hi ), m = _mm_cvtsi32_si128( int(sh) );
  const uint wide = (X.wide+15)&~15u;
  #define ONE(k) sum_bytes( s+X.first[x+k], X.h+size_t(x+k)*wide*2, X.cnt[x+k] )
  for( x=0; x+4<=n; x+=4 ) {
    const __m128i z = _mm_sra_epi32( _mm_add_epi32( sums4( ONE(0), ONE(1), ONE(2), ONE(3) ), half ), m );
    _mm_storeu_si128( (__m128i*)(o+x), _mm_max_epi32( l, _mm_min_epi32( h, z ) ) );
  }
  for( ; x<n; x++ ) {
    const I8 a = ONE(0); const int v = shr( _mm_cvtsi128_si32( sums4( a, a, a, a ) )+(1<<(sh-1)), sh );
    o[x] = v<lo ? lo : v>hi ? hi : v;
  }
  #undef ONE
}
static inline I8 ld_int( const word* p ) { return _mm256_cvtepu16_epi32( _mm_loadu_si128( (const __m128i*)p ) ); }
static inline I8 ld_int( const int* p )  { return ld( p ); }
// The same with 64 bits for the sums
template<class T> static void across64( const T* s, int* o, uint n, const Weights& X, uint sh, int lo, int hi ) {
  uint x; int j;
  for( x=0; x<n; x++ ) {
    const T* p = s+X.first[x]; const int* v = X.w+size_t(x)*X.wide; I8 z = _mm256_setzero_si256();
    for( j=0; j<X.cnt[x]; j+=8 ) {
      const I8 a = ld_int( p+j ), b = ld( v+j );
      z = _mm256_add_epi64( z, _mm256_add_epi64( _mm256_mul_epi32( a, b ), _mm256_mul_epi32( _mm256_srli_epi64( a, 32 ), _mm256_srli_epi64( b, 32 ) ) ) );
    }
    const sqword q = (sum_64( z )+(sqword(1)<<(sh-1)))>>sh;
    o[x] = q<lo ? lo : q>hi ? hi : int(q);
  }
}
static inline I8 ld_pixels( const byte* p ) { return ld_bytes( p ); }
static inline I8 ld_pixels( const int* p )  { return ld( p ); }
// Each the sum of m lines, stride apart, times w; up to 7 more than n are written.
template<class T> static void down( const T* s, size_t stride, int* o, uint n, const int* w, int m, uint sh, int lo, int hi ) {
  uint x; int j; const I8 half = _mm256_set1_epi32( 1<<(sh-1) ), l = _mm256_set1_epi32( lo ), h = _mm256_set1_epi32( hi ); const __m128i c = _mm_cvtsi32_si128( int(sh) );
  #define OUT(k,v) st( o+x+k, _mm256_max_epi32( l, _mm256_min_epi32( h, _mm256_sra_epi32( v, c ) ) ) )
  for( x=0; x+24<n; x+=32 ) {
    I8 z0 = half, z1 = half, z2 = half, z3 = half; const T* p = s+x;
    for( j=0; j<m; j++,p+=stride ) {
      const I8 k = _mm256_set1_epi32( w[j] );
      z0 = _mm256_add_epi32( z0, _mm256_mullo_epi32( k, ld_pixels( p ) ) );    z1 = _mm256_add_epi32( z1, _mm256_mullo_epi32( k, ld_pixels( p+8 ) ) );
      z2 = _mm256_add_epi32( z2, _mm256_mullo_epi32( k, ld_pixels( p+16 ) ) ); z3 = _mm256_add_epi32( z3, _mm256_mullo_epi32( k, ld_pixels( p+24 ) ) );
    }
    OUT(0,z0); OUT(8,z1); OUT(16,z2); OUT(24,z3);
  }
  for( ; x<n; x+=8 ) {
    I8 z = half; const T* p = s+x;
    for( j=0; j<m; j++,p+=stride ) z = _mm256_add_epi32( z, _mm256_mullo_epi32( _mm256_set1_epi32( w[j] ), ld_pixels( p ) ) );
    OUT(0,z);
  }
  #undef OUT
}
// With 64 bits for the sums, which are divided by at least 1<<16; lo is 0
static void down64( const int* s, size_t stride, int* o, uint n, const int* w, int m, uint sh, int hi ) {
  uint x; int j; const I8 half = _mm256_set1_epi64x( sqword(1)<<(sh-1) ), h = _mm256_set1_epi32( hi ), zero = _mm256_setzero_si256(); const __m128i c = _mm_cvtsi32_si128( int(sh) );
  for( x=0; x<n; x+=8 ) {
    I8 a = half, b = half; const int* p = s+x;
    for( j=0; j<m; j++,p+=stride ) {
      const I8 k = _mm256_set1_epi32( w[j] ), v = ld( p );
      a = _mm256_add_epi64( a, _mm256_mul_epi32( k, v ) ); b = _mm256_add_epi64( b, _mm256_mul_epi32( k, _mm256_srli_epi64( v, 32 ) ) );
    }
    a = _mm256_srl_epi64( _mm256_andnot_si256( _mm256_cmpgt_epi64( zero, a ), a ), c ); b = _mm256_srl_epi64( _mm256_andnot_si256( _mm256_cmpgt_epi64( zero, b ), b ), c );
    st( o+x, _mm256_min_epi32( h, _mm256_or_si256( a, _mm256_slli_epi64( b, 32 ) ) ) );
  }
}
template<class T> static void store_line( T* o, const int* s, uint n ) { uint x; for( x=0; x<n; x++ ) o[x] = T(s[x]); }

#endif

// Part b (1/FX) of S to d (x0,y0,x1,y1) of D, of which only the rows y0..y1 are
// made.  Pixels are of 8 bits, or of 16 with 8 fraction bits.
template <class TS, class TD> static void resize( const PlaneOf<TS>& S, PlaneOf<TD>& D, uint f, uint fine, const int* b, const int* d, int y0, int y1, uint ux=FX, uint uy=FX ) {
  int x,y,j,a,e; int* t; const TS* s; int dw = d[2]-d[0], dh = d[3]-d[1];
  const uint sb = sizeof(TS)==1 ? 0 : 8, db = sizeof(TD)==1 ? 0 : 8;       // fraction bits
  const uint mb = (fine==1) || (fine==2) ? 8 : 0, s1 = 22+sb-mb, s2 = 22+mb-db;              // of the middle, and shifts
  const int  top = sizeof(TD)==1 ? 255 : 65535;
  if( y0<d[1] ) y0 = d[1];
  if( y1>d[3] ) y1 = d[3];
  if( (y0>=y1) || (dw<=0) ) return;
  if( (sizeof(TS)==sizeof(TD)) && (ux==FX) && (uy==FX) && ((b[0]|b[1])%FX==0) && (b[2]-b[0]==dw*FX) && (b[3]-b[1]==dh*FX) && (b[0]>=0) && (b[1]>=0)
   && (b[2]<=int(S.w)*FX) && (b[3]<=int(S.h)*FX) ) {
    for( y=y0; y<y1; y++ ) memcpy( (void*)(D.row(uint(y))+d[0]), S.row(uint(b[1]/FX+y-d[1]))+b[0]/FX, size_t(dw)*sizeof(TS) );
    return;
  }
  const uint f_as = (f==FLT_BOX) && ((fine==0) || (fine==3)) ? 2 : 0;
  const Weights &X = Weights::get( f, b[0], b[2], uint(dw), S.w, ux, f_as ), &Y = Weights::get( f, b[1], b[3], uint(dh), S.h, uy, f_as );
#if F_AVX2
  // 32 bits are enough for the sums of bytes, see Weights.make
  const int none = 0x7FFFFFFF; const uint sw = up8( S.w ), tw = up8( uint(dw) );
  if( fine>=2 ) {
    int *q = (int*)malloc( (size_t(sw)+SLACK+tw)*sizeof(int) ), *l = q+sw+SLACK; if( q==0 ) out_of_memory();
    memset( q, 0, (size_t(sw)+SLACK)*sizeof(int) );
    for( y=y0; y<y1; y++ ) {
      const int *w = Y.w+size_t(y-d[1])*Y.wide, m = Y.cnt[y-d[1]]; s = S.row(uint(Y.first[y-d[1]]));
      const int lo = fine==3 ? 0 : -none, hi = fine==3 ? top : none;
      if( sizeof(TS)==1 ) down( (const byte*)s, S.w, q, S.w, w, m, s1, lo, hi );
      else for( x=0; x<int(S.w); x++ ) { sqword z = sqword(1)<<(s1-1); for( j=0; j<m; j++ ) z += sqword(s[size_t(j)*S.w+uint(x)])*w[j]; z >>= s1; q[x] = z<lo ? lo : z>hi ? hi : int(z); }
      across64( q, l, uint(dw), X, s2, 0, top );
      store_line( D.row(uint(y))+d[0], l, uint(dw) );
    }
    free(q);
    return;
  }
  for( a=int(S.h),e=0,y=y0-d[1]; y<y1-d[1]; y++ ) {
    if( Y.first[y]<a ) a = Y.first[y];
    if( Y.first[y]+Y.cnt[y]>e ) e = Y.first[y]+Y.cnt[y];
  }
  t = (int*)calloc( size_t(e-a+1)*tw, sizeof(int) ); if( t==0 ) out_of_memory();
  int* l = t+size_t(e-a)*tw;
  for( y=a; y<e; y++ ) {
    int* o = t+size_t(y-a)*tw;
    if( sizeof(TS)==1 ) across( (const byte*)S.row(uint(y)), o, uint(dw), X, s1, fine ? -none : 0, fine ? none : 255 );
    else across64( (const word*)S.row(uint(y)), o, uint(dw), X, s1, -none, none );
  }
  for( y=y0; y<y1; y++ ) {
    const int *w = Y.w+size_t(y-d[1])*Y.wide, m = Y.cnt[y-d[1]], *p = t+size_t(Y.first[y-d[1]]-a)*tw;
    if( (fine==0) && (sizeof(TS)==1) && (sizeof(TD)==1) ) down( p, tw, l, uint(dw), w, m, s2, 0, top );
    else down64( p, tw, l, uint(dw), w, m, s2, top );
    store_line( D.row(uint(y))+d[0], l, uint(dw) );
  }
  free(t);
#else
  sqword* c = (sqword*)malloc( (size_t(dw)+S.w)*sizeof(sqword) );
  if( c==0 ) out_of_memory();
  if( fine>=2 ) {
    int* q = (int*)malloc( S.w*sizeof(int) ); if( q==0 ) out_of_memory();
                                            // columns first
    for( y=y0; y<y1; y++ ) {
      const int* w = Y.w+size_t(y-d[1])*Y.wide; TD* o = D.row(uint(y))+d[0];
      if( sizeof(TS)==1 ) {
        for( x=0; x<int(S.w); x++ ) q[x] = 1<<(s1-1);
        for( j=0; j<Y.cnt[y-d[1]]; j++ ) {
          s = S.row(uint(Y.first[y-d[1]]+j)); int k = w[j];
          for( x=0; x<int(S.w); x++ ) q[x] += int(s[x])*k;
        }
        for( x=0; x<int(S.w); x++ ) q[x] >>= s1;             // (rounds down)
      } else {
        for( x=0; x<int(S.w); x++ ) c[x] = sqword(1)<<(s1-1);
        for( j=0; j<Y.cnt[y-d[1]]; j++ ) {
          s = S.row(uint(Y.first[y-d[1]]+j)); sqword k = w[j];
          for( x=0; x<int(S.w); x++ ) c[x] += s[x]*k;
        }
        for( x=0; x<int(S.w); x++ ) q[x] = int(c[x]>>s1);
      }
      if( fine==3 ) for( x=0; x<int(S.w); x++ ) q[x] = q[x]<0 ? 0 : q[x]>top ? top : q[x];
      for( x=0; x<dw; x++ ) {
        const int* v = X.w+size_t(x)*X.wide; const int* p = q+X.first[x]; sqword z = sqword(1)<<(s2-1);
        for( j=0; j<X.cnt[x]; j++ ) z += sqword(p[j])*v[j];
        z = z<0 ? 0 : z>>s2; o[x] = TD( z>top ? top : z );
      }
    }
    free(c); free(q);
    return;
  }
  for( a=int(S.h),e=0,y=y0-d[1]; y<y1-d[1]; y++ ) {
    if( Y.first[y]<a ) a = Y.first[y];
    if( Y.first[y]+Y.cnt[y]>e ) e = Y.first[y]+Y.cnt[y];
  }
  t = (int*)malloc( size_t(e-a)*size_t(dw)*sizeof(int) );
  if( t==0 ) out_of_memory();
  for( y=a; y<e; y++ ) {
    int* o = t+size_t(y-a)*size_t(dw);
    s = S.row(uint(y));
    for( x=0; x<dw; x++ ) {
      const int* w = X.w+size_t(x)*X.wide; const TS* p = s+X.first[x]; int n = X.cnt[x];
      if( sizeof(TS)==1 ) {
        int v = 1<<(s1-1);
        for( j=0; j<n; j++ ) v += int(p[j])*w[j];
        v = shr( v, s1 ); o[x] = fine ? v : clip8(v);
      } else {
        sqword v = sqword(1)<<(s1-1);
        for( j=0; j<n; j++ ) v += sqword(p[j])*w[j];
        o[x] = v<0 ? -int((-v-1)>>s1)-1 : int(v>>s1);
      }
    }
  }
  for( y=y0; y<y1; y++ ) {
    const int* w = Y.w+size_t(y-d[1])*Y.wide; TD* o = D.row(uint(y))+d[0];
    for( x=0; x<dw; x++ ) c[x] = sqword(1)<<(s2-1);
    for( j=0; j<Y.cnt[y-d[1]]; j++ ) {
      const int* p = t+size_t(Y.first[y-d[1]]+j-a)*size_t(dw); sqword k = w[j];
      for( x=0; x<dw; x++ ) c[x] += p[x]*k;
    }
    for( x=0; x<dw; x++ ) { sqword z = c[x]<0 ? 0 : c[x]>>s2; o[x] = TD( z>top ? top : z ); }
  }
  free(c); free(t);
#endif
}

// The weights for a place between two pixels, 8 for each of which TIN are not 0
typedef short Between[1<<TIP][8];
static const Between& between( void ) {
  static Between wt; static uint f_made; int i,j;
  if( f_made ) return wt;
  for( i=0; i<(1<<TIP); i++ ) {
    sqword v[TIN],s=0; int m=0;
    for( j=0; j<TIN; j++ ) { sqword z = sqword(j-(TIN/2-1))*ONE28-sqword(i)*(ONE28>>TIP); v[j] = filter_at( FLT_LANCZOS3, z<0 ? -z : z ); s += v[j]; }
    for( j=0; j<TIN; j++ ) { wt[i][j] = short( v[j]*(1<<TIW)/s ); m += wt[i][j]; }
    wt[i][i<(1<<(TIP-1)) ? TIN/2-1 : TIN/2] += short( (1<<TIW)-m );
  }
  f_made = 1;
  return wt;
}
// How far a tilt of t moves line z of n in the other direction, in 1/(1<<TIP) pixels; a/b:
// the size of one there and here
static sqword leans( int t, int z, int n, uint a, uint b ) { return shr64( sqword(t)*(2*z+1-n)*int(a)/int(b)+(1<<(TIB-TIP)), TIB+1-TIP ); }

// S put upright, see Pipe.tilt.  A pixel of it is ux x uy of the image.  First each row
// goes to the side, then each column up or down, by any part of a pixel.
static void untilt( const Plane& S, Plane& D, const int* tilt, uint ux, uint uy ) {
  const Between& wt = between(); const int w = int(S.w), h = int(S.h); int i,j,k,x,y,x1;
  D.alloc( S.w, S.h );
  const size_t W = S.w; short* m = (short*)malloc( W*S.h*sizeof(short) ); if( m==0 ) out_of_memory();     // with TIW-8 fraction bits
  int *at = (int*)malloc( W*2*sizeof(int) ), *l = at+W; short* v = (short*)malloc( W*TIN*sizeof(short) ); if( !at || !v ) out_of_memory();
  for( y=0; y<h; y++ ) {
    const int p = int( leans( tilt[0], y, h, uy, ux ) ), o = shr( p, TIP )-(TIN/2-1); const short* q = wt[p&((1<<TIP)-1)]; const byte* s = S.row(uint(y)); short* d = m+W*uint(y);
    const byte* a[TIN];
    // The part that is there as it is, and with what is beyond the edges the rest
    const int b0 = o<0 ? (-o<w ? -o : w) : 0; int b1 = w-o-(TIN-1); if( b1>w ) b1 = w; if( b1<b0 ) b1 = b0;
    for( j=0; j<TIN; j++ ) a[j] = s+o+j;
    for( x=b0; x<b1; x++ ) d[x] = short( (a[0][x]*q[0]+a[1][x]*q[1]+a[2][x]*q[2]+a[3][x]*q[3]+a[4][x]*q[4]+a[5][x]*q[5]+128)>>8 );
    for( x=0; x<w; x++ ) {
      if( x==b0 ) x = b1;
      if( x>=w ) break;
      for( k=128,j=0; j<TIN; j++ ) { i = x+o+j; k += s[i<0 ? 0 : i>=w ? w-1 : i]*q[j]; }
      d[x] = short( k>>8 );
    }
  }
  for( x=0; x<w; x++ ) {
    const int p = int( leans( tilt[1], x, w, ux, uy ) ); at[x] = shr( p, TIP )-(TIN/2-1);
    for( j=0; j<TIN; j++ ) v[W*uint(j)+uint(x)] = wt[p&((1<<TIP)-1)][j];
  }
  for( y=0; y<h; y++ ) {
    byte* d = D.row(uint(y));
    for( x=0; x<w; x=x1 ) {                                  // those that are from the same rows
      const short *a[TIN],*q[TIN];
      for( x1=x+1; (x1<w) && (at[x1]==at[x]); x1++ );
      for( j=0; j<TIN; j++ ) { i = y+at[x]+j; a[j] = m+W*uint( i<0 ? 0 : i>=h ? h-1 : i ); q[j] = v+W*uint(j); }
      for( i=x; i<x1; i++ ) l[i] = (a[0][i]*q[0][i]+a[1][i]*q[1][i]+a[2][i]*q[2][i]+a[3][i]*q[3][i]+a[4][i]*q[4][i]+a[5][i]*q[5][i]+(1<<(TIW*2-9)))>>(TIW*2-8);
    }
    for( x=0; x<w; x++ ) d[x] = byte( l[x]<0 ? 0 : l[x]>255 ? 255 : l[x] );
  }
  free(m); free(at); free(v);
}

// S bent as W tells, and put upright.  Part b of S (1/FX) is part d of B (pixels).
static void bend( const Plane& S, Plane& D, const Warp& W, const sqword* b, const int* d, const int* tilt, uint ux, uint uy ) {
  enum { ONE = 1<<WFB, MOST = 1<<19 }; const Between& wt = between(); const int w = int(S.w), h = int(S.h); int i,k,x,y; uint a;
  const uint nx = W.nx; const size_t np = W.n();
  D.alloc( S.w, S.h );
  // In 1/(1<<TIP) pixels of S: what W has at its points, and between two rows of these
  int *v = (int*)malloc( (np*2+nx*2+size_t(S.w)*3)*sizeof(int) ), *l[2], *at,*part,*lean; if( v==0 ) out_of_memory();
  l[0] = v+np*2; l[1] = l[0]+nx; at = l[1]+nx; part = at+w; lean = part+w;
  for( a=0; a<2; a++ ) for( size_t j=0; j<np; j++ ) {
    const sqword z = W.v[a*np+j]*(b[a+2]-b[a])*(1<<TIP)/(sqword(d[a+2]-d[a])*(FX<<WVB));
    v[a*np+j] = int( z<-MOST ? -MOST : z>MOST ? sqword(MOST) : z );
  }
  // Between which points pixel i of S is: the number of the first, and how far from it
  #define PLACE(i,a,n,o) { const sqword most = sqword((n)-1)*W.step*ONE-1; \
    sqword z = (sqword(2*(i)+1)*FX-2*b[a])*(d[a+2]-d[a])*(ONE/2)/(b[a+2]-b[a])+sqword(d[a])*ONE; \
    z = z<0 ? 0 : z>most ? most : z; o = int( z/(sqword(W.step)*ONE) ); k = int( z%(sqword(W.step)*ONE)/W.step ); }
  for( x=0; x<w; x++ ) { PLACE( x, 0, nx, at[x] ) part[x] = k; lean[x] = int( leans( tilt[1], x, w, ux, uy ) ); }
  const sqword slant = sqword(tilt[0])*int(uy)/int(ux);      // as pixels of S are
  for( y=0; y<h; y++ ) {
    byte* o = D.row(uint(y)); int j; PLACE( y, 1, W.ny, j )
    for( a=0; a<2; a++ ) { const int* p = v+a*np+size_t(j)*nx; for( i=0; i<int(nx); i++ ) l[a][i] = shr( p[i]*(ONE-k)+p[i+int(nx)]*k+ONE/2, WFB ); }
    const int side = int( leans( tilt[0], y, h, uy, ux ) );
    for( x=0; x<w; x++ ) {
      const int q = at[x], f = part[x], e = shr( l[1][q]*ONE+(l[1][q+1]-l[1][q])*f+ONE/2, WFB )+lean[x];
      const int c = shr( l[0][q]*ONE+(l[0][q+1]-l[0][q])*f+ONE/2, WFB )+side+int( shr64( e*slant, TIB ) );
      const int X = x+shr( c, TIP )-(TIN/2-1), Y = y+shr( e, TIP )-(TIN/2-1); const short *wx = wt[c&((1<<TIP)-1)], *wy = wt[e&((1<<TIP)-1)];
      const byte* s; int stride = w; byte edge[TIN*8];
      if( (X>=0) && (Y>=0) && (X+TIN<=w) && (Y+TIN<=h) ) s = S.row(uint(Y))+X;
      else {                                                 // beyond the edge it goes on as at the edge
        for( j=0; j<TIN; j++ ) for( i=0; i<TIN; i++ ) { const int xx = X+i, yy = Y+j; edge[j*8+i] = S.p[size_t(yy<0 ? 0 : yy>=h ? h-1 : yy)*w+uint(xx<0 ? 0 : xx>=w ? w-1 : xx)]; }
        s = edge; stride = 8;
      }
#if F_AVX2
      #define ROW(j) _mm_loadl_epi64( (const __m128i*)(s+(j)*stride) )
      #define TWO(j) _mm256_madd_epi16( _mm256_cvtepu8_epi16( _mm_unpacklo_epi8( ROW(j), ROW(j+1) ) ), _mm256_set1_epi32( int(uint(word(wy[j]))|(uint(word(wy[j+1]))<<16)) ) )
      const I8 z = _mm256_srai_epi32( _mm256_add_epi32( _mm256_add_epi32( _mm256_add_epi32( TWO(0), TWO(2) ), TWO(4) ), _mm256_set1_epi32( 128 ) ), 8 );
      __m128i u = _mm_madd_epi16( _mm_packs_epi32( _mm256_castsi256_si128( z ), _mm256_extracti128_si256( z, 1 ) ), _mm_loadu_si128( (const __m128i*)wx ) );
      u = _mm_add_epi32( u, _mm_shuffle_epi32( u, 0x4E ) ); u = _mm_add_epi32( u, _mm_shuffle_epi32( u, 0xB1 ) );
      const int r = _mm_cvtsi128_si32( u );
      #undef TWO
      #undef ROW
#else
      int r = 0;
      for( i=0; i<TIN; i++ ) { int t = 128; for( j=0; j<TIN; j++ ) t += s[j*stride+i]*wy[j]; r += shr( t, 8 )*wx[i]; }
#endif
      o[x] = clip8( shr( r+(1<<(TIW*2-9)), TIW*2-8 ) );
    }
  }
  #undef PLACE
  free(v);
}

// Of the pixels in part b of S to 1/n of a pixel, without averaging.
static void sample( const Plane& S, Plane& D, const int* b ) {
  uint x,y; const Weights &X = Weights::get( FLT_POINT, b[0], b[2], D.w, S.w, FX, 1 ), &Y = Weights::get( FLT_POINT, b[1], b[3], D.h, S.h, FX, 1 );
  for( y=0; y<D.h; y++ ) { const byte* p = S.row(uint(Y.first[y])); byte* o = D.row(y); for( x=0; x<D.w; x++ ) o[x] = p[X.first[x]]; }
}

//=============================================================================
// All of it: the coefficients of B, as made of A.
//=============================================================================

// Decoded, turned images of A.  Whoever tries many Pipes needs them again.
struct Sources {
  enum { N = 10 };
  const Frame* A; uint f_four,f_down;   // it is to be CMYK, of CMYK; it is to be RGB or grey, of that;
  uint f_up,nb;                         // it is to be CMYK, of RGB or grey: 1, or 2 if YCCK; how many components it is to have
  struct Src { uint key,ok,used; int tilt[2]; Plane p[4]; } s[N]; uint t;
  // and what was scaled of them, if f_keep
  struct Out { Pipe M; uint c,y0,y1,used; Plane p; } o[N]; uint f_keep;
  // Those that are bent: of which, and by what
  struct Bent { struct Key { uint k,id; int tilt[2],dst[4]; sqword b[4]; } K; uint ok; Plane p[4]; } bent;

  static uint four( const Frame& A, const Frame& B ) { return (A.nc==4) && (B.nc==4); }
  static uint down( const Frame& A, const Frame& B ) { return (A.nc==4) && (B.nc<4); }
  static uint up( const Frame& A, const Frame& B ) { return ((A.nc==1) || (A.nc==3)) && (B.nc==4) ? 1+B.f_ycck : 0; }
  // What Pipe.neg can be at most
  static uint negs( const Frame& A, const Frame& B ) { return four( A, B ) ? 1 : down( A, B ) || up( A, B ) ? 2 : 0; }
  void init( const Frame* _A, const Frame* B, uint _keep=0 ) { bzero( *this ); A=_A; f_four = four( *A, *B ); f_down = down( *A, *B ); f_up = up( *A, *B ); nb = B->nc; f_keep=_keep; }
  void done( void ) {
    uint i,j;
    for( i=0; i<N; i++ ) { for( j=0; j<4; j++ ) s[i].p[j].done(); o[i].p.done(); }
    for( j=0; j<4; j++ ) bent.p[j].done();
    const Sources t = *this; bzero( *this ); A=t.A; f_four=t.f_four; f_down=t.f_down; f_up=t.f_up; nb=t.nb; f_keep=t.f_keep;
  }

  // The place for a scaled plane; f_new if it is not there yet.
  Plane* out( const Pipe& _M, uint c, uint y0, uint y1, uint& f_new ) {
    uint i,j; Pipe M = _M;
    M.cosited = 0; M.dct = 0;
    for( i=0,j=0; i<N; i++ ) {
      if( o[i].p.p && (o[i].c==c) && (o[i].y0==y0) && (o[i].y1==y1) && (memcmp( &o[i].M, &M, sizeof(M) )==0) ) break;
      if( o[i].used<o[j].used ) j = i;
    }
    f_new = i==N;
    if( f_new ) { i = j; o[i].p.done(); o[i].M = M; o[i].c = c; o[i].y0 = y0; o[i].y1 = y1; }
    o[i].used = ++t;
    return &o[i].p;
  }
  static uint ratio( uint a, uint b ) { return a%b ? 0 : a/b; }
  // What gives A's colours, as a Tint is about them.  (Not the same as any other: what out()
  // keeps of those is what became of them.)
  Pipe raw( const Pipe& _M ) const {
    Pipe M = _M; M.tint = 0; M.tint_id = 0; M.early = 1; M.planar = (A->nc==1) && (f_up==0); M.neg = f_down ? 2 : 0; M.black = M.bgr = M.cosited = M.dct = 0;
    return M;
  }

  // Of the components with a bit in comps at least.  Not planar: RGB, or CMYK as it comes
  // out of libjpeg, or 255- that if M.neg; all of them of the size of the image.  If f_down:
  // planar is YCC made of the RGB, of that size too, as if A were that; CMYK is as above, if
  // the scaler is to have it.  If f_up: planar is what B has, made of the RGB, of that size
  // too; not planar is RGB, or if M.neg what it is made to, as above.  With a Tint that is
  // early: what B has, all of that size.
  const Plane* get( const Pipe& M, uint comps ) {
    const uint f_tint = M.tint && M.early;
    uint i,j,n,z,w,h,ns, f_simple = M.simple; const uint f_neg = !f_tint && (f_four || ((f_down || f_up) && !M.planar)) ? M.neg : 0;
    const uint f_made = f_up && !f_tint && (M.planar || f_neg);
    ns = count( M );
    if( f_tint ) comps = (1u<<ns)-1;
    else if( f_down || f_up ) comps = 15;
    else if( M.planar || (ns<3) ) { f_simple = 0; comps &= (1u<<ns)-1; }
    else if( ns==3 ) comps = 7;
    else { comps &= 15; if( A->f_ycck && (comps&7) ) comps |= 7; }
    uint k = (M.turn | (M.shrink<<3) | (f_simple<<5) | (M.planar<<6) | (f_neg<<7) | ((f_made ? M.black : 0)<<11) | ((f_tint ? M.tint_id : 0)<<14))+1;                // (0 is for none)
    const uint f_own = !f_tint && !f_down && !f_up && (M.planar || (ns<3)), nd = f_down ? 4 : f_up ? A->nc : ns;                       // each of its own size; to decode
    if( M.warp ) {
      Bent::Key t; Pipe T = M; T.warp = 0; T.warp_id = 0; T.tilt[0] = T.tilt[1] = 0; const uint v = M.turn&4;
      memset( &t, 0, sizeof(t) ); t.k = k; t.id = M.warp_id; memcpy( t.tilt, M.tilt, sizeof(t.tilt) ); memcpy( t.dst, M.dst, sizeof(t.dst) ); part_of( M, t.b );
      if( memcmp( &t, &bent.K, sizeof(t) ) ) { for( j=0; j<4; j++ ) bent.p[j].done(); bent.K = t; bent.ok = 0; }
      if( (bent.ok&comps)==comps ) return bent.p;
      const Plane* U = get( T, comps );
      for( i=0; i<ns; i++ ) if( ((comps&~bent.ok)>>i)&1 ) {
        const Comp& C = A->c[i]; const uint a = f_own ? C.v*A->maxh : 1, b = f_own ? C.h*A->maxv : 1; sqword q[4];
        for( j=0; j<4; j++ ) q[j] = f_own ? (((j&1)!=0)==(v!=0) ? t.b[j]*C.h/A->maxh : t.b[j]*C.v/A->maxv) : t.b[j];
        if( q[2]<=q[0] ) q[2] = q[0]+1; if( q[3]<=q[1] ) q[3] = q[1]+1;
        bend( U[i], bent.p[i], *M.warp, q, M.dst, M.tilt, v ? b : a, v ? a : b );
      }
      bent.ok |= comps;
      return bent.p;
    }
    const uint f_tilt = M.tilt[0] || M.tilt[1]; const Plane* U = 0;
    if( f_tilt ) { k |= 1<<10; Pipe T = M; T.tilt[0] = T.tilt[1] = 0; U = get( T, comps ); }      // (which is the last used now)
    else if( f_tint ) U = get( raw( M ), 15 );
    for( i=0,j=0; i<N; i++ ) { if( (s[i].key==k) && (memcmp( s[i].tilt, M.tilt, sizeof(M.tilt) )==0) ) break; if( s[i].used<s[j].used ) j = i; }
    if( i==N ) {
      if( f_tilt ) for( i=0; i<N; i++ ) if( s[i].key==k ) j = i;           // only one of these: they are large
      i = j; for( j=0; j<4; j++ ) s[i].p[j].done();
      s[i].key = k; s[i].ok = 0; memcpy( s[i].tilt, M.tilt, sizeof(M.tilt) );
    }
    Src& S = s[i];
    S.used = ++t;
    if( (S.ok&comps)==comps ) return S.p;
    if( f_tilt ) {
      const uint v = M.turn&4;
      for( i=0; i<ns; i++ ) if( ((comps&~S.ok)>>i)&1 ) {
        const Comp& C = A->c[i]; const uint a = f_own ? C.v*A->maxh : 1, b = f_own ? C.h*A->maxv : 1;   // as width and height of a pixel in A
        untilt( U[i], S.p[i], M.tilt, v ? b : a, v ? a : b );
      }
      S.ok |= comps;
      return S.p;
    }
    if( f_tint ) {
      const Tint& T = *M.tint; const byte* p[4]; w = U[0].w; h = U[0].h; int* o = (int*)malloc( size_t(w)*4*sizeof(int) ); if( o==0 ) out_of_memory();
      for( i=0; i<ns; i++ ) S.p[i].alloc( w, h );
      for( j=0; j<h; j++ ) {
        for( i=0; i<T.ni; i++ ) p[i] = U[i].row(j);
        T.line( p, w, o, 0 );
        for( i=0; i<ns; i++ ) { byte* q = S.p[i].row(j); const int* a = o+i; for( z=0; z<w; z++ ) q[z] = byte(a[z*4]); }
      }
      free(o); S.ok = comps;
      return S.p;
    }
    n = 8>>M.shrink; w = cdiv( A->w*n, 8 ); h = cdiv( A->h*n, 8 );
    for( i=0; i<nd; i++ ) {
      const Comp& C = A->c[i];
      if( (((comps&~S.ok)>>i)&1)==0 ) continue;
      if( f_own ) decode_plane( *A, i, n, S.p[i] );
      else {
        for( z=n; (z<8) && ((A->maxh*n)%(C.h*z*2)==0) && ((A->maxv*n)%(C.v*z*2)==0); z*=2 );
        decode_plane( *A, i, z, S.p[i] );
        upsample( S.p[i], ratio( A->maxh*n, C.h*z ), ratio( A->maxv*n, C.v*z ), w, h, M.simple || (n==1) );
      }
    }
    if( f_down ) {
      if( A->f_ycck ) { to_rgb( S.p ); for( i=0; i<3; i++ ) invert( S.p[i], 0, h ); }
      if( f_neg==0 ) { on_black( S.p, S.p[3] ); S.p[3].done(); if( M.planar ) to_ycc( S.p, 0 ); }
      if( f_neg==1 ) for( i=0; i<4; i++ ) invert( S.p[i], 0, h );
      for( i=0; i<ns; i++ ) turn_plane( S.p[i], M.turn );
      S.ok = comps;
      return S.p;
    }
    if( f_up ) {
      if( nd==3 ) to_rgb( S.p ); else for( i=1; i<3; i++ ) { S.p[i].alloc( w, h ); memcpy( S.p[i].p, S.p[0].p, size_t(w)*h ); }
      if( f_made ) {
        S.p[3].alloc( w, h ); to_black( S.p, M.black );
        if( M.planar && (f_up==2) ) { for( i=0; i<3; i++ ) invert( S.p[i], 0, h ); to_ycc( S.p, 0 ); }
        if( f_neg==1 ) for( i=0; i<4; i++ ) invert( S.p[i], 0, h );
      }
      for( i=0; i<ns; i++ ) turn_plane( S.p[i], M.turn );
      S.ok = comps;
      return S.p;
    }
    const uint f_rgb = !M.planar && ((ns==3) || ((ns==4) && A->f_ycck));
    if( f_rgb && (comps&~S.ok&7) ) to_rgb( S.p );            // (which is 255-CMY)
    for( i=0; i<ns; i++ ) if( ((comps&~S.ok)>>i)&1 ) {
      if( f_four && (f_neg!=(f_rgb && (i<3))) ) invert( S.p[i], 0, S.p[i].h );
      turn_plane( S.p[i], M.turn );
    }
    S.ok |= comps;
    return S.p;
  }
  // Which part of the source goes to M.dst: the box, or about where the Map has the first and the last
  static void part_of( const Pipe& M, sqword* b ) {
    uint i; const sqword most = sqword(1)<<31;
    for( i=0; i<4; i++ ) b[i] = M.box[i];
    if( (M.mode==PIX_FREE) && M.map ) for( i=0; i<2; i++ ) {
      const uint n = M.map->n[i]; const sqword p0 = M.map->where( i, 0 )+FX/2, p1 = M.map->where( i, n-1 )+FX/2, k = n>1 ? (p1-p0)/int(n-1) : FX;
      b[i] = p0-k/2; b[i+2] = p1+k/2;
    }
    for( i=0; i<4; i++ ) b[i] = b[i]<-most ? -most : b[i]>most ? most : b[i];
    for( i=0; i<2; i++ ) if( b[i+2]<b[i]+FX ) b[i+2] = b[i]+FX;
  }
  uint count( const Pipe& M ) const { return M.tint && M.early ? nb : f_up ? M.planar || M.neg ? 4 : 3 : f_down ? (M.planar==0) && M.neg ? 4 : 3 : (M.planar==0) && (A->nc>=3) ? 3+f_four : A->nc; }
  // Component i of what get() gives if planar, as Comp.h and v
  uint part_h( const Pipe& M, uint i ) const { return f_down || f_up || M.tint ? A->maxh : A->c[i].h; }
  uint part_v( const Pipe& M, uint i ) const { return f_down || f_up || M.tint ? A->maxv : A->c[i].v; }
  // RGB to CMYK, as it comes out of libjpeg: 255 is no ink.  P[3] is to be there.
  static void to_black( Plane* P, uint how ) {
    size_t i,n = size_t(P[0].w)*P[0].h; uint m,x; byte *r = P[0].p, *g = P[1].p, *b = P[2].p, *k = P[3].p;
    if( how==BL_NONE ) { memset( k, 255, n ); return; }
    if( how==BL_GREY ) {
      for( i=0; i<n; i++ ) { k[i] = byte( (F16(0.29900)*r[i]+F16(0.58700)*g[i]+F16(0.11400)*b[i]+32768)>>16 ); r[i] = g[i] = b[i] = 255; }
      return;
    }
    if( how==BL_TWICE ) { for( i=0; i<n; i++ ) { m = r[i]>g[i] ? r[i] : g[i]; if( b[i]>m ) m = b[i]; k[i] = byte(m); } return; }
    // What x is of the most, m.  A step at a time, so that every build rounds it as
    // ImageMagick does: half may go either way
    static byte of[256][256]; static uint f_of = 0;
    if( f_of==0 ) {
      for( m=0; m<256; m++ ) for( x=0; x<256; x++ ) {
        if( x>=m ) { of[m][x] = 255; continue; }
        volatile double c = x*257, l = m*257, u; c = c/65535; c = 1-c; l = l/65535; l = 1-l; u = 1-l; u = 1/u; c = c-l; c = u*c; c = 65535*c; c = c+0.5;
        const uint q = uint(c)+128; of[m][x] = byte( 255-((q-(q>>8))>>8) );
      }
      f_of = 1;
    }
    for( i=0; i<n; i++ ) {
      m = r[i]>g[i] ? r[i] : g[i]; if( b[i]>m ) m = b[i];
      const byte* t = of[m]; r[i] = t[r[i]]; g[i] = t[g[i]]; b[i] = t[b[i]]; k[i] = byte(m);
    }
  }
  // CMY, as it comes out of libjpeg, to RGB: what the black lets through.  As Pillow rounds it.
  static void on_black( Plane* P, const Plane& K ) {
    size_t i,n = size_t(K.w)*K.h; uint c; const byte* k = K.p;
    for( c=0; c<3; c++ ) { byte* p = P[c].p; for( i=0; i<n; i++ ) { const uint t = uint(p[i])*k[i]+128; p[i] = byte( (t+(t>>8))>>8 ); } }
  }
  static void invert( Plane& P, uint y0, uint y1 ) { size_t i=0,n = size_t(P.w)*(y1-y0); byte* p = P.row(y0); for( ; i<n; i++ ) p[i] = byte( 255-p[i] ); }
};

struct Predictor {
  const Frame *A,*B; Sources* S;
  int*   p[4];            // the result in quantiser steps, PF fraction bits; as Comp.p
  uint   ok[4];           // there is one for the component
  uint   at,band;         // but only of band MCU rows, from this one

  void init( const Frame* _A, const Frame* _B, uint _band, Sources* _S ) {
    uint i; A=_A; B=_B; S=_S; at=0; band = _band<B->mcuy ? _band : B->mcuy;
    for( i=0; i<4; i++ ) { p[i]=0; ok[i]=0; }
    for( i=0; i<B->nc; i++ ) {
      p[i] = (int*)calloc( size_t(B->c[i].bw)*B->c[i].v*band, 64*sizeof(int) );
      if( p[i]==0 ) out_of_memory();
    }
  }
  void done( void ) { uint i; for( i=0; i<4; i++ ) { free(p[i]); p[i]=0; } }

  // The size of the source image: what the numbers in Pipe.box are about.
  static void source_size( const Frame& A, const Pipe& M, uint& w, uint& h ) {
    uint a = cdiv( A.w, 1u<<M.shrink ), b = cdiv( A.h, 1u<<M.shrink );
    w = M.turn&4 ? b : a; h = M.turn&4 ? a : b;
  }

  // Is there any sense to it?  (It may come from a damaged file.)
  static uint valid( const Frame& A, const Frame& B, const Pipe& M ) {
    uint i,w,h; int n;
    if( (M.mode>PIX_FREE) || (M.turn>7) || (M.shrink>3) || (M.filter>=FLT_ALL) || (M.fine>3) || (M.thumb>TH_GAP) || (M.bgr>1) || (M.neg>Sources::negs( A, B )) || (M.black>=(Sources::up( A, B ) ? BL_ALL : 1)) || (M.clip>1) || (M.cosited>2) || (M.dct>DCT_EXACT) || ((M.mode==PIX_COEF) && M.warp) ) return 0;
    if( M.mode==PIX_NONE ) return 1;
    if( M.tint && ((A.nc==2) || (B.nc==2) || (M.mode==PIX_COEF) || ((M.mode==PIX_FREE) && !M.early) || (M.planar!=M.early) || M.neg || M.bgr || (M.early>1)) ) return 0;
    for( i=0; i<2; i++ ) if( (M.tilt[i]>TI_MAX) || (M.tilt[i]<-TI_MAX) || ((M.mode==PIX_COEF) && M.tilt[i]) ) return 0;
    source_size( A, M, w, h );
    for( i=0; i<4; i++ ) {
      n = int( (i&1 ? h : w)*FX );
      if( (M.box[i]<-n/8-4*FX) || (M.box[i]>n+n/8+4*FX) || (M.dst[i]<0) || (uint(M.dst[i])>(i&1 ? B.h : B.w)) ) return 0;
    }
    return (M.box[2]>M.box[0]) && (M.box[3]>M.box[1]) && (M.dst[2]>M.dst[0]) && (M.dst[3]>M.dst[1]);
  }

  // Of the Map, too?
  static uint valid_map( const Frame& B, const Pipe& M ) {
    uint i,j; const Map* m = M.map;
    if( (m==0) || (m->n[0]!=uint(M.dst[2]-M.dst[0])) || (m->n[1]!=uint(M.dst[3]-M.dst[1])) || (m->own>1) ) return 0;
    for( i=0; i<B.nc; i++ ) if( (B.maxh%B.c[i].h) || (B.maxv%B.c[i].v) ) return 0;
    for( i=0; i<=m->own; i++ ) for( j=0; j<2; j++ ) if( (m->dist[i][j]==0) || (m->dist[i][j]>KS_MAX) ) return 0;
    for( j=0; j<2; j++ ) if( (m->from[j]>(1<<24)) || (m->from[j]<-(1<<24)) || (m->pitch[j]<0) || (m->pitch[j]>(1<<24)) ) return 0;
    return 1;
  }
  static uint valid_warp( const Frame& B, const Warp& W ) {
    uint i; if( (W.step==0) || (W.step&((1<<WSB)-1)) || (W.step>65536) || (W.nx!=cdiv( B.w, W.step )+1) || (W.ny!=cdiv( B.h, W.step )+1) ) return 0;
    for( i=0; i<W.n()*2; i++ ) if( (W.v[i]<-WV_MAX) || (W.v[i]>WV_MAX) ) return 0;
    return 1;
  }

  // The band from MCU row m0 on, of the components with a bit in comps.
  void run( const Pipe& M, uint m0, uint comps ) {
    uint i,m1 = m0+band<B->mcuy ? m0+band : B->mcuy;
    at = m0;
    for( i=0; i<4; i++ ) if( (comps>>i)&1 ) ok[i] = 0;
    if( M.mode==PIX_COEF ) { for( i=0; (i<A->nc) && (i<B->nc); i++ ) if( (comps>>i)&1 ) ok[i] = coef( M, i, m0, m1 ); }
    if( M.mode==PIX_PIXEL ) pixel( M, m0, m1, comps );
    if( M.mode==PIX_FREE ) freely( M, m0, m1, comps );
  }

  // As jpegtran does: only whole MCUs are mirrored, the rest stays at its side.
  int* block( uint i, uint x, uint y ) { return p[i]+(size_t(y-at*B->c[i].v)*B->c[i].bw+x)*64; }

  static int limit( sqword c ) { return c<-32768*PF1 ? -32768*PF1 : c>32767*PF1 ? 32767*PF1 : int(c); }

  uint coef( const Pipe& M, uint i, uint m0, uint m1 ) {
    const Comp &a = A->c[i], &b = B->c[i]; uint g = M.turn, x,y,k,u,v;
    uint ah = g&4 ? a.v : a.h, av = g&4 ? a.h : a.v, amh = g&4 ? A->maxv : A->maxh, amv = g&4 ? A->maxh : A->maxv;
    uint aw = g&4 ? A->h : A->w, al = g&4 ? A->w : A->h, bw = g&4 ? a.bh : a.bw, bh = g&4 ? a.bw : a.bh;
    if( (ah*B->maxh!=b.h*amh) || (av*B->maxv!=b.v*amv) ) return 0;
    int ox = M.box[0]/FX, oy = M.box[1]/FX;
    if( (ox<0) || (oy<0) || (uint(ox)%(8*amh)) || (uint(oy)%(8*amv)) ) return 0;
    ox = ox/int(8*amh)*int(ah); oy = oy/int(8*amv)*int(av);
    uint fw = aw/(8*amh)*ah, fh = al/(8*amv)*av;             // whole MCUs, in blocks
    int sg[64], qq[64], qb[64]; double qr[64]; (void)qr;
    for( k=0; k<64; k++ ) {
      u = k&7; v = k>>3;
      sg[k] = ((g&1) && (u&1)) != ((g&2) && (v&1)) ? -PF1 : PF1;
      qq[k] = a.q[g&4 ? u*8+v : k]; qb[k] = b.q[k] ? b.q[k] : 1;
      qr[k] = double(qq[k]*sg[k])*(1+1.0/(sqword(1)<<40))/qb[k];         // (enough for a whole one to stay that)
    }
    for( y=m0*b.v; y<m1*b.v; y++ ) for( x=0; x<b.bw; x++ ) {
      int* o = block( i, x, y );
      uint xx = x+uint(ox), yy = y+uint(oy), mx = (g&1) && (xx<fw), my = (g&2) && (yy<fh);
      if( mx ) xx = fw-1-xx;
      if( my ) yy = fh-1-yy;
      if( xx>=bw ) xx = bw-1;
      if( yy>=bh ) yy = bh-1;
      const short* s = a.p + (g&4 ? size_t(xx)*a.bw+yy : size_t(yy)*a.bw+xx)*64;
#if F_AVX2
      if( ((g&4)==0) && (mx || !(g&1)) && (my || !(g&2)) ) {
        // The product has 38 bits, so not whole quotients are at least 2^-16 from that
        for( k=0; k<64; k+=4 ) {
          const D4 c = _mm256_mul_pd( _mm256_cvtepi32_pd( _mm_cvtepi16_epi32( _mm_loadl_epi64( (const __m128i*)(s+k) ) ) ), _mm256_loadu_pd( qr+k ) );
          const __m128i v = _mm256_cvttpd_epi32( _mm256_max_pd( _mm256_set1_pd( -32768*PF1 ), _mm256_min_pd( _mm256_set1_pd( 32767*PF1 ), c ) ) );
          _mm_storeu_si128( (__m128i*)(o+k), v );
        }
        continue;
      }
#endif
      for( k=0; k<64; k++ ) {
        sqword c = s[g&4 ? (k&7)*8+(k>>3) : k];
        c = qq[k]==qb[k] ? c*sg[k] : c*qq[k]*sg[k]/qb[k];
        if( !mx && (g&1) && (k&1) ) c = -c;
        if( !my && (g&2) && (k&8) ) c = -c;
        o[k] = limit( c );
      }
    }
    return 1;
  }

  static int gap( int from, int to ) { int n = from/FX/to/2; return n<1 ? 1 : n; }

  // Scale to a plane of wxh, of which the rows y0..y1 are needed; the size is
  // 1/rx, 1/ry of the image's, and that of s 1/sx, 1/sy.
  void scale( const Pipe& M, const Plane& S, Plane& D, uint black, uint y0, uint y1, uint rn, uint rd, uint cn, uint cd, uint sn, uint sd, uint tn, uint td ) {
    int b[4],d[4]; Plane s = S, Cut;
    b[0] = int(sqword(M.box[0])*sn/sd); b[2] = int(sqword(M.box[2])*sn/sd);
    b[1] = int(sqword(M.box[1])*tn/td); b[3] = int(sqword(M.box[3])*tn/td);
    d[0] = int(uint(M.dst[0])*rn/rd); d[2] = int(cdiv( uint(M.dst[2])*rn, rd ));
    d[1] = int(uint(M.dst[1])*cn/cd); d[3] = int(cdiv( uint(M.dst[3])*cn, cd ));
    if( (d[0]!=0) || (d[1]!=0) || (d[2]!=int(D.w)) || (d[3]!=int(D.h)) ) memset( D.row(y0), int(black), size_t(y1-y0)*D.w );
    Cut.init();
    if( M.clip ) {
      int c[4],i; const int w[2] = { int(s.w), int(s.h) };
      for( i=0; i<4; i++ ) { c[i] = i<2 ? shr( b[i], FXB ) : shr( b[i]+FX-1, FXB ); if( c[i]<0 ) c[i] = 0; if( c[i]>w[i&1] ) c[i] = w[i&1]; }
      if( (c[2]>c[0]) && (c[3]>c[1]) ) {
        Cut.alloc( uint(c[2]-c[0]), uint(c[3]-c[1]) );
        for( i=0; i<int(Cut.h); i++ ) memcpy( Cut.row(uint(i)), S.row(uint(i+c[1]))+c[0], Cut.w );
        for( i=0; i<4; i++ ) b[i] -= c[i&1]*FX;
        s = Cut;
      }
    }
    scale_part( M, s, D, b, d, int(y0), int(y1) );
    Cut.done();
  }
  void scale_part( const Pipe& M, const Plane& s, Plane& D, const int* b, const int* d, int y0, int y1 ) {
    if( M.thumb==TH_GAP ) {
      int c[4],t[4],i,j; const int f[2] = { gap( b[2]-b[0], d[2]-d[0] ), gap( b[3]-b[1], d[3]-d[1] ) }; Plane T;
      if( (f[0]>1) || (f[1]>1) ) {
        for( i=0; i<2; i++ ) {                               // that much, and what the filter needs at the sides
          sqword n = d[i+2]-d[i], u = sqword(filter_width(M.filter)-1)*(b[i+2]-b[i]);       // of 1/(2*n*FX)
          sqword lo = 2*n*b[i]-u, hi = 2*n*b[i+2]+u, z = 2*n*FX;
          c[i] = lo<=0 ? 0 : int( lo/z ); c[i+2] = int( (hi+z-1)/z );
          j = int(i ? s.h : s.w); if( c[i+2]>j ) c[i+2] = j; if( c[i+2]<1 ) c[i+2] = 1;
          if( c[i]>=c[i+2] ) c[i] = c[i+2]-1;
          t[i] = b[i]-c[i]*FX; t[i+2] = b[i+2]-c[i]*FX;
        }
        T.init(); reduce( s, T, c, uint(f[0]), uint(f[1]) );
        resize( T, D, M.filter, M.fine, t, d, y0, y1, uint(FX*f[0]), uint(FX*f[1]) );
        T.done();
        return;
      }
    } else if( M.thumb ) {
      Plane T; PlaneOf<word> U; int t[4],u[4]; uint nx = uint(d[2]-d[0]), ny = uint(d[3]-d[1]);
      int fx = (b[2]-b[0])/int(nx*FX), fy = (b[3]-b[1])/int(ny*FX);
      T.init(); U.init(); memcpy( t, b, sizeof(t) );
      if( (fx>4) && (fy>4) ) {
        T.alloc( nx*4, ny*4 ); sample( s, T, b );
        t[0] = t[1] = 0; t[2] = int(T.w*FX); t[3] = int(T.h*FX);
      }
      const Plane& R = T.p ? T : s;
      if( (fx>2) && (fy>2) ) {
        U.alloc( nx*2, ny*2 );
        u[0] = u[1] = 0; u[2] = int(U.w); u[3] = int(U.h);
        resize( R, U, FLT_BOX, 1, t, u, 0, u[3] );
        u[2] *= FX; u[3] *= FX;
        resize( U, D, FLT_LANCZOSSH, 1, u, d, y0, y1 );
      } else resize( R, D, FLT_LANCZOSSH, 1, t, d, y0, y1 );
      T.done(); U.done();
      return;
    }
    resize( s, D, M.filter, M.fine, b, d, y0, y1 );
  }

  // A's colours where B's pixels are, rows y0..y1: what a Tint gets that is the last thing.
  // P is where they are, in D if nobody keeps them.
  void colours( const Pipe& _M, uint y0, uint y1, Plane** P, Plane* D ) {
    const Pipe M = S->raw( _M ); const Plane* src = S->get( M, 15 ); uint i,f_new;
    for( i=0; i<A->nc; i++ ) {
      D[i].init(); f_new = 1; P[i] = S->f_keep ? S->out( M, i, y0, y1, f_new ) : D+i;
      if( f_new ) { P[i]->alloc( B->w, B->h ); scale( M, src[i], *P[i], 0, y0, y1, 1,1,1,1,1,1,1,1 ); }
    }
  }
  // Which colours there are for the Tint M has: all that A has in that part of it, or B
  void census( const Pipe& M, Tint& T ) {
    uint i,y,n; int k[4]; const byte* p[4]; Plane D[4],*P[4]; qword* c = (qword*)calloc( T.size, sizeof(qword) ); if( c==0 ) out_of_memory();
    if( M.early ) {
      sqword b[4]; Pipe N = S->raw( M ); const uint f_all = N.warp || N.tilt[0] || N.tilt[1]; Sources::part_of( M, b );
      N.warp = 0; N.warp_id = 0; N.tilt[0] = N.tilt[1] = 0; const Plane* U = S->get( N, 15 ); const int s[2] = { int(U[0].w), int(U[0].h) };
      for( i=0; i<4; i++ ) {                                 // what the scaler may see
        const sqword e = (b[(i&1)+2]-b[i&1])/8+16*FX; sqword z = i<2 ? b[i]-e : b[i]+e; z = z/FX;
        k[i] = f_all ? (i<2 ? 0 : s[i&1]) : z<0 ? 0 : z>s[i&1] ? s[i&1] : int(z);
      }
      for( y=uint(k[1]); int(y)<k[3]; y++ ) { for( i=0; i<T.ni; i++ ) p[i] = U[i].row(y)+k[0]; if( k[2]>k[0] ) T.count( p, uint(k[2]-k[0]), c ); }
    } else for( y=uint(M.dst[1]); y<uint(M.dst[3]); y+=n ) {
      n = 256; if( y+n>uint(M.dst[3]) ) n = uint(M.dst[3])-y;
      colours( M, y, y+n, P, D );
      for( uint j=y; j<y+n; j++ ) { for( i=0; i<T.ni; i++ ) p[i] = P[i]->row(j)+M.dst[0]; T.count( p, uint(M.dst[2]-M.dst[0]), c ); }
      for( i=0; i<A->nc; i++ ) D[i].done();
    }
    T.settle( c ); free(c);
  }
  // With such a Tint: pixels have MFB fraction bits
  void tinted( const Pipe& M, uint m0, uint m1, uint comps ) {
    const Tint& T = *M.tint; Plane D[4],*P[4]; const byte* p[4]; uint i,j,k,l,x,y,n; const uint w = B->w, y0 = m0*B->maxv*8; uint y1 = m1*B->maxv*8; if( y1>B->h ) y1 = B->h;
    colours( M, y0, y1, P, D ); Fdct F; const uint wide = B->mcux*B->maxh*8;
    int* o = (int*)malloc( size_t(w)*(y1-y0)*4*sizeof(int) ); int* a = (int*)malloc( (size_t(wide)+2)*sizeof(int) ); int* t = (int*)malloc( size_t(wide)*8*sizeof(int) ); if( !o || !a || !t ) out_of_memory();
    int black[4]; for( i=0; i<4; i++ ) black[i] = i<B->nc ? int(outside( M, i, B->nc ))<<MFB : 0;
    for( y=y0; y<y1; y++ ) {
      int* q = o+size_t(y-y0)*w*4; const uint f_in = (y>=uint(M.dst[1])) && (y<uint(M.dst[3])), a0 = f_in ? uint(M.dst[0]) : w, a1 = f_in ? uint(M.dst[2]) : w;
      if( f_in ) { for( i=0; i<T.ni; i++ ) p[i] = P[i]->row(y)+a0; T.line( p, a1-a0, q+a0*4, MFB ); }
      for( x=0; x<a0; x++ ) memcpy( q+x*4, black, sizeof(black) ); for( x=a1; x<w; x++ ) memcpy( q+x*4, black, sizeof(black) );
    }
    for( i=0; i<B->nc; i++ ) {
      if( ((comps>>i)&1)==0 ) continue;
      const Comp& b = B->c[i]; const uint rx = B->maxh/b.h, ry = B->maxv/b.v, all = rx*ry; if( (rx*b.h!=B->maxh) || (ry*b.v!=B->maxv) ) continue;
      const uint rows = all>1 ? cdiv( B->h, B->maxv )*b.v : B->h, bw = b.bw*8;
      F.init( DCT_EXACT, b.q );
      for( y=m0*b.v; y<m1*b.v; y++ ) {
        for( j=0; j<8; j++ ) {
          uint yy = y*8+j; int* e = t+size_t(j)*wide; if( yy>=rows ) yy = rows-1;
          for( k=0; k<ry; k++ ) {
            uint z = yy*ry+k; if( z>=B->h ) z = B->h-1; const int* s = o+size_t(z-y0)*w*4+i; n = bw*rx<w ? bw*rx : w;
            if( k==0 ) { for( x=0; x<n; x++ ) a[x] = s[x*4]; for( ; x<bw*rx; x++ ) a[x] = s[(w-1)*4]; }
            else       { for( x=0; x<n; x++ ) a[x] += s[x*4]; for( ; x<bw*rx; x++ ) a[x] += s[(w-1)*4]; }
          }
          if( all==1 ) for( x=0; x<bw; x++ ) e[x] = a[x];
          else if( (rx==2) && M.cosited ) for( a[bw*2]=a[bw*2-1],x=0; x<bw; x++ ) e[x] = M.cosited==1 ? (a[x*2]+int(ry/2))/int(ry) : (a[x ? x*2-1 : 0]+a[x*2]*2+a[x*2+1]+int(ry*2))/int(ry*4);
          else for( x=0; x<bw; x++ ) { for( l=0,k=0; k<rx; k++ ) l += uint(a[x*rx+k]); e[x] = int((l+all/2)/all); }
        }
        for( x=0; x<b.bw; x++ ) F.run_fine( t+x*8, wide, block( i, x, y ) );
      }
      ok[i] = 1;
    }
    free(o); free(a); free(t); for( i=0; i<A->nc; i++ ) D[i].done();
  }

  void pixel( const Pipe& M, uint m0, uint m1, uint comps ) {
    uint i,w,h,y0,y1,nc; Plane D[4];
    if( M.tint && !M.early ) { tinted( M, m0, m1, comps ); return; }
    // (one of YCC is of all of RGB, which A may have as they are)
    const Plane* src = S->get( M, S->f_four && B->f_ycck && !M.planar && (comps&7) ? comps|7 : comps ); uint ns = S->count( M );
    Plane *P[4], X; uint k, f_new = 1; const uint f_neg = M.tint ? 0 : S->f_four || (S->f_down && !M.planar) ? M.neg : S->f_up && !M.planar ? M.neg==1 : 0;
    const uint f_make = S->f_up && (ns==3) && !M.tint;                  // CMYK, when it is scaled
    nc = f_make || (B->nc<ns) ? B->nc : ns;
    X.init();
    if( M.planar || (ns<3) ) {
      uint t = M.turn&4;
      for( i=0; i<nc; i++ ) {
        if( ((comps>>i)&1)==0 ) continue;
        const Comp &b = B->c[i]; const uint ah = S->part_h( M, i ), av = S->part_v( M, i );
        w = cdiv( B->w*b.h, B->maxh ); h = cdiv( B->h*b.v, B->maxv );
        y0 = m0*b.v*8; y1 = m1*b.v*8; if( y0>=h ) y0 = h-1; if( y1>h ) y1 = h;
        P[0] = S->f_keep ? S->out( M, i, y0, y1, f_new ) : &X;
        if( f_new ) {
          P[0]->alloc( w, h );
          scale( M, src[i], *P[0], outside( M, i, nc ), y0, y1, b.h, B->maxh, b.v, B->maxv,
                 t ? av : ah, t ? A->maxv : A->maxh, t ? ah : av, t ? A->maxh : A->maxv );
          if( f_neg ) Sources::invert( *P[0], y0, y1 );
        }
        blocks( M, *P[0], i, m0, m1, 1, 1 );
        X.done();
      }
      return;
    }
    y0 = m0*B->maxv*8; y1 = m1*B->maxv*8; if( y1>B->h ) y1 = B->h;
    // What is to be YCC is made at once, with K if that is to be in it
    const uint f_k = S->f_down && (ns==4), f_ycc = S->f_up ? B->f_ycck : (ns==3) || f_k || B->f_ycck, black = f_k && (f_neg==1) ? 255 : 0; uint need = comps&((1u<<ns)-1), anew = 0;
    if( f_k || f_make ) need = 15; else if( f_ycc && ((ns==3) || (need&7)) ) need |= 7;
    for( i=0; i<4; i++ ) { D[i].init(); P[i] = D+i; }
    for( i=0; i<ns+f_make; i++ ) if( (need>>i)&1 ) {
      k = 1; if( S->f_keep ) P[i] = S->out( M, i, y0, y1, k );
      if( k ) anew |= f_k || f_make ? 15 : f_ycc && (i<3) ? 7 : 1u<<i;
    }
    for( i=0; i<ns; i++ ) if( (anew>>i)&1 ) {
      P[i]->done(); P[i]->alloc( B->w, B->h ); scale( M, src[i], *P[i], black, y0, y1, 1,1,1,1,1,1,1,1 );
      if( f_k ? f_neg==1 : (S->f_four || (S->f_up && !f_make)) && (f_neg!=(f_ycc && (i<3))) ) Sources::invert( *P[i], y0, y1 );
    }
    if( f_make && anew ) {
      Plane V[4]; P[3]->done(); P[3]->alloc( B->w, B->h );
      for( i=0; i<4; i++ ) { V[i] = *P[i]; V[i].p = P[i]->row(y0); V[i].h = y1-y0; }
      Sources::to_black( V, M.black );
      if( f_ycc ) for( i=0; i<3; i++ ) Sources::invert( V[i], 0, y1-y0 );
    }
    if( f_ycc && (anew&7) ) {
      Plane V[4];
      for( i=0; i<3+f_k; i++ ) { V[i] = *P[i]; V[i].p = P[i]->row(y0); V[i].h = y1-y0; }
      if( f_k ) Sources::on_black( V, V[3] );
      to_ycc( V, M.bgr );
    }
    for( i=0; i<nc; i++ ) {
      if( ((comps>>i)&1)==0 ) continue;
      const Comp& b = B->c[i]; uint rx = B->maxh/b.h, ry = B->maxv/b.v;
      if( rx*b.h!=B->maxh || ry*b.v!=B->maxv ) continue;
      blocks( M, *P[i], i, m0, m1, rx, ry );
    }
    for( i=0; i<4; i++ ) D[i].done();
  }

  // Is it a difference of colours, which is 128 if there is none?
  uint middle( uint i, uint nc ) const { return (i==1 || i==2) && (nc>=3) && ((B->nc<4) || B->f_ycck); }

  // What is around M.dst, in the planes that B has: black
  uint outside( const Pipe& M, uint i, uint nc ) const {
    if( middle( i, nc ) ) return 128;
    if( S->f_up==0 ) return 0;
    return i==3 ? (M.black==BL_NONE ? 255 : 0) : ((M.black==BL_NONE) || (M.black==BL_TWICE))==(S->f_up==2) ? 255 : 0;
  }

  // By a Map.  Its pixels are not rounded to 8 bits.
  void freely( const Pipe& M, uint m0, uint m1, uint comps ) {
    uint i,j,w,h,y0,y1,nc,rx,ry,t = M.turn&4; int x,y,a,e; MapWeights X,Y; Fdct T; int *m,*o; const int* q;
    const Plane* src = S->get( M, comps ); uint ns = S->count( M );
    nc = B->nc<ns ? B->nc : ns;
    T.init( DCT_EXACT, B->c[0].q );
    for( i=0; i<nc; i++ ) {
      if( ((comps>>i)&1)==0 ) continue;
      const Comp &b = B->c[i]; const uint ch = S->part_h( M, i ), cv = S->part_v( M, i ); const Plane& s = src[i];
      rx = B->maxh/b.h; ry = B->maxv/b.v; w = cdiv( B->w, rx ); h = cdiv( B->h, ry );
      y0 = m0*b.v*8; y1 = m1*b.v*8; if( y0>=h ) y0 = h-1; if( y1>h ) y1 = h;
      X.make( *M.map, 0, i>0, M.dst[0], w, rx, t ? cv : ch, t ? A->maxv : A->maxh, s.w );
      Y.make( *M.map, 1, i>0, M.dst[1], h, ry, t ? ch : cv, t ? A->maxh : A->maxv, s.h );
      for( a=int(s.h),e=0,j=y0; j<y1; j++ ) { if( Y.first[j]<a ) a = Y.first[j]; if( Y.first[j]+Y.cnt[j]>e ) e = Y.first[j]+Y.cnt[j]; }
      const uint W = b.bw*8, H = (m1-m0)*b.v*8, mw = up8( w );         // (W>=mw)
      m = (int*)malloc( size_t(e-a)*mw*sizeof(int) ); o = (int*)calloc( size_t(W)*H, sizeof(int) );
      if( !m || !o ) out_of_memory();
#if F_AVX2
      for( y=a; y<e; y++ ) across( s.row(uint(y)), m+size_t(y-a)*mw, w, X, MWB-MFB, -0x7FFFFFFF, 0x7FFFFFFF );
#else
      int n;
      for( y=a; y<e; y++ ) for( x=0; x<int(w); x++ ) {
        const byte* p = s.row(uint(y))+X.first[x]; q = X.w+size_t(x)*X.wide; const int k = X.cnt[x];
        int v = 1<<(MWB-MFB-1);
        for( n=0; n<k; n++ ) v += int(p[n])*q[n];
        m[size_t(y-a)*mw+uint(x)] = shr( v, MWB-MFB );
      }
#endif
      const int black = int(outside( M, i, nc ))<<MFB;
      const int c0 = int(uint(M.dst[0])/rx), c1 = int(cdiv( uint(M.dst[2]), rx )), r0 = int(uint(M.dst[1])/ry), r1 = int(cdiv( uint(M.dst[3]), ry ));
      for( j=y0; j<y1; j++ ) {
        int* v = o+size_t(j-m0*b.v*8)*W; q = Y.w+size_t(j)*Y.wide;
        if( (int(j)<r0) || (int(j)>=r1) ) for( x=0; x<int(w); x++ ) v[x] = black;
        else {
#if F_AVX2
          down( m+size_t(Y.first[j]-a)*mw, mw, v, w, q, Y.cnt[j], MWB, 0, 255<<MFB );
#else
          for( x=0; x<int(w); x++ ) v[x] = 1<<(MWB-1);
          for( n=0; n<Y.cnt[j]; n++ ) { const int* p = m+size_t(Y.first[j]+n-a)*mw; const int k = q[n]; for( x=0; x<int(w); x++ ) v[x] += p[x]*k; }
          for( x=0; x<int(w); x++ ) { v[x] = shr( v[x], MWB ); v[x] = v[x]<0 ? 0 : v[x]>(255<<MFB) ? 255<<MFB : v[x]; }
#endif
          for( x=0; x<c0; x++ ) v[x] = black;
          for( x=c1; x<int(w); x++ ) v[x] = black;
        }
        for( x=int(w); x<int(W); x++ ) v[x] = v[w-1];
      }
      for( j=y1; j<m1*b.v*8; j++ ) memcpy( o+size_t(j-m0*b.v*8)*W, o+size_t(y1-1-m0*b.v*8)*W, W*sizeof(int) );
      T.init( DCT_EXACT, b.q );
      for( j=m0*b.v; j<m1*b.v; j++ ) for( x=0; x<int(b.bw); x++ ) T.run_fine( o+size_t(j-m0*b.v)*8*W+x*8, W, block( i, uint(x), j ) );
      free(m); free(o); X.done(); Y.done(); ok[i] = 1;
    }
  }

  // Average rx*ry pixels, extend the edges and transform, as libjpeg does.
  void blocks( const Pipe& M, const Plane& D, uint i, uint m0, uint m1, uint rx, uint ry ) {
    const Comp& b = B->c[i]; uint x,y,k,j,n,cosited = M.cosited; byte* t; int* a; Fdct T;
    uint w = b.bw*8, rows = cdiv( D.h, ry );
    if( (rx>1) || (ry>1) ) rows = cdiv( D.h, B->maxv )*b.v;
    t = (byte*)malloc( size_t(w)*8 ); a = (int*)malloc( (size_t(w)*rx+2)*sizeof(int) );
    if( !t || !a ) out_of_memory();
    T.init( M.dct, b.q );
    for( y=m0*b.v; y<m1*b.v; y++ ) {
      for( j=0; j<8; j++ ) {
        uint yy = y*8+j; byte* o = t+j*w;
        if( yy>=rows ) yy = rows-1;
        n = w*rx;
        for( k=0; k<ry; k++ ) {
          uint z = yy*ry+k; const byte* s = D.row( z<D.h ? z : D.h-1 );
          if( k==0 ) for( x=0; x<n; x++ ) a[x] = s[x<D.w ? x : D.w-1];
          else       for( x=0; x<n; x++ ) a[x] += s[x<D.w ? x : D.w-1];
        }
        if( (rx==1) && (ry==1) ) for( x=0; x<w; x++ ) o[x] = byte(a[x]);
        else if( (rx==2) && cosited ) for( x=0; x<w; x++ ) {
          if( cosited==1 ) o[x] = byte( (uint(a[x*2])+ry/2)/ry );
          else o[x] = byte( (uint(a[x ? x*2-1 : 0])+uint(a[x*2])*2+uint(a[x*2+1])+ry*2)/(ry*4) );
        }
        else if( (rx==2) && (ry==1) ) for( x=0; x<w; x++ ) o[x] = byte( (uint(a[x*2])+uint(a[x*2+1])+(x&1))>>1 );
        else if( (rx==2) && (ry==2) ) for( x=0; x<w; x++ ) o[x] = byte( (uint(a[x*2])+uint(a[x*2+1])+1+(x&1))>>2 );
        else for( x=0; x<w; x++ ) {
          for( n=0,k=0; k<rx; k++ ) n += uint(a[x*rx+k]);
          o[x] = byte( (n+rx*ry/2)/(rx*ry) );
        }
      }
      for( x=0; x<b.bw; x++ ) T.run( t+x*8, w, block( i, x, y ) );
    }
    free(a); free(t); ok[i] = 1;
  }
};
