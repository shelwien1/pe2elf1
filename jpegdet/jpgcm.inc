// The coder of jpegdiff: binary arithmetic coding with context mixing, for bytes,
// numbers, and the coefficients of a frame given a prediction.  All integers.
//
// Everything is written once for both directions: a function that codes something
// takes the value to encode, and returns the value, which it knows when decoding
// from the coder only.

enum {
  ST_ONE = 256, ST_MAX = 2838,          // logit: ln(p/(1-p)) in 1/ST_ONE, within +-ST_MAX
  TL_ONE = 64,  TL_MAX = 24*TL_ONE,     // argument of a distribution's tail
};

static word  sq_tab[ST_MAX*2+1];        // logit to probability, of 65536
static short st_tab[65536];
static uint  tl_tab[TL_MAX+1];          // the tail of the distribution, of 1<<30
static uint  ex_tab[256];               // 2^(-i/256), of 65536
static uint  co_tab[4097];              // -log2(i/4096) bits, of 65536
static uint  gr_tab[4097];              // ln(1/p)/(1-p) for p=i/4096, of 4096
enum { N_MAX = 1000 };
static uint  re_tab[N_MAX+1];           // 1/(i*2+3), of 1<<32, rounded up

static uint squash( int x ) { return sq_tab[(x<-ST_MAX ? -ST_MAX : x>ST_MAX ? ST_MAX : x)+ST_MAX]; }
static int  stretch( uint p ) { return st_tab[p]; }

static qword fix_exp( qword num, uint den, uint bits ) {     // e^(num/den), for less than 1
  qword one = qword(1)<<bits, t = one, r = one; uint i;
  for( i=1; i<20; i++ ) { t = t*num/den/i; r += t; }
  return r;
}

static void init_tables( void ) {
  int x; uint i,p; qword e,k; qword t[TL_MAX+1];
  // e^x, 16 fraction bits
  k = fix_exp( 1, ST_ONE, 28 );
  for( e=65536,x=0; x<=ST_MAX; x++,e=e*k>>28 ) {
    p = uint( e*65536/(e+65536) ); if( p>65535 ) p = 65535;
    sq_tab[ST_MAX+x] = word(p); sq_tab[ST_MAX-x] = word( 65536-p );
  }
  for( i=0,x=-ST_MAX; i<65536; i++ ) {
    while( (x<ST_MAX) && (absi( int(sq_tab[x+1+ST_MAX])-int(i) )<=absi( int(sq_tab[x+ST_MAX])-int(i) )) ) x++;
    st_tab[i] = short(x);
  }
  // 1/(1+e^x), and what is less likely three times as wide
  k = fix_exp( 1, TL_ONE, 28 );
  for( e=65536,i=0; i<=TL_MAX; i++ ) {
    if( i<=11*TL_ONE ) { t[i] = (qword(1)<<46)/(e+65536); e = e*k>>28; }
    else t[i] = (t[i-1]<<28)/k;
  }
  for( i=0; i<=TL_MAX; i++ ) tl_tab[i] = uint( (t[i]*13+t[i/3]*3)/16 )+1;
  // 2^(1/256) = e^(ln2/256)
  k = fix_exp( 45426, 256*65536, 32 );                       // 2^(1/256), of 2^32
  for( e=qword(1)<<30,i=0; i<256; i++ ) { ex_tab[i] = uint( e>>14 ); e = (e<<32)/k; }
  // log2 by squaring
  co_tab[0] = 16<<16;
  for( i=1; i<=4096; i++ ) {
    uint r=0,b; qword m = qword(i)<<20; int n = 12;          // m/2^32
    while( m<(qword(1)<<32) ) { m <<= 1; n--; }
    m >>= 1;                                                 // 1..2, of 2^31
    for( b=0; b<16; b++ ) { m = m*m>>31; r <<= 1; if( m>=(qword(1)<<32) ) { m >>= 1; r |= 1; } }
    co_tab[i] = uint( (12-n)*65536-int(r) );
  }
  for( i=0; i<=N_MAX; i++ ) re_tab[i] = uint( (qword(1)<<32)/(i*2+3) )+1;
  gr_tab[0] = 16*4096; gr_tab[4096] = 4096;
  for( i=1; i<4096; i++ ) gr_tab[i] = uint( qword(co_tab[i])*45426/(65536-i*16)/16 );
}

//=============================================================================
// Arithmetic coder.
//=============================================================================

enum { CO_ENC, CO_DEC, CO_COST };

struct Coder {
  uint   how;
  uint   x1,x2,x;
  Bytes* o; const byte *p,*e; uint more;
  qword  cost;                          // of 1<<16 a bit

  void enc( Bytes* _o ) { how=CO_ENC; o=_o; x1=0; x2=~0u; cost=0; }
  void dec( const byte* _p, const byte* _e ) { uint i; how=CO_DEC; p=_p; e=_e; more=0; x1=0; x2=~0u; for( x=0,i=0; i<4; i++ ) x = (x<<8)|in(); }
  void count( void ) { how=CO_COST; cost=0; }
  uint in( void ) { if( p<e ) return *p++; more++; return 0; }
  uint over( void ) const { return (how==CO_DEC) && (more>64); }       // the data ended long ago

  // A bit that is 1 with probability p1/65536.
  uint bit( uint p1, uint b ) {
    uint m;
    if( p1<1 ) p1 = 1;
    if( p1>65535 ) p1 = 65535;
    if( how==CO_COST ) {
      uint c = b ? p1 : 65536-p1;
      cost += c<4096 ? co_tab[c]+(4u<<16) : c<64512 ? co_tab[c>>4] : ((65536-c)*94548)>>16;
      return b;
    }
    m = x1 + uint( (qword(x2-x1)*p1)>>16 );
    if( how==CO_DEC ) b = x<=m;
    if( b ) x2 = m; else x1 = m+1;
    while( ((x1^x2)>>24)==0 ) {
      if( how==CO_ENC ) o->put( x2>>24 ); else x = (x<<8)|in();
      x1 <<= 8; x2 = (x2<<8)|255;
    }
    return b;
  }
  // As few bytes as tell, but one at least; the decoder reads zeroes after them.
  void flush( void ) {
    uint n; if( how!=CO_ENC ) return;
    for( n=1; n<4; n++ ) { uint s = 32-n*8, t = ((x1+((1u<<s)-1))>>s)<<s; if( (t>=x1) && (t<=x2) ) { x1 = t; break; } }
    while( x1 ) { o->put( x1>>24 ); x1 <<= 8; }
    if( o->n==0 ) o->put( 0 );
  }
};

static Coder CO;

//=============================================================================
// Parts of models.
//=============================================================================

// An adaptive probability.
struct Prob {
  word p,n;
  void init( uint _p=32768 ) { p=word(_p); n=0; }
  void update( uint b, uint limit ) {                      // limit<=N_MAX
    int d = (int(b ? 65535 : 0)-int(p))*2;
    p = word( int(p) + int( (sqword(d)*re_tab[n])>>32 )+(d<0) );       // d/int(n*2+3), as d has 17 bits
    if( n<limit ) n++;
  }
};

static void clear( Prob* p, long long n ) { for( long long i=0; i<n; i++ ) p[i].init(); }

// What there is to choose from, and numbers (IDX/hd.idx)
#include "MOD/hd_h.inc"
#include "MOD/hd_p.inc"
static HD_T HDT;                         // the tables of these

// How much of a probability's logit counts after it was seen n times, of 32768: all from
// the cn'th on.  For either model of coefficients, bytes, and steps.
static short cf_tab[5][N_MAX+1];
static void init_conf( uint i, int cn ) { int n; for( n=0; n<=N_MAX; n++ ) cf_tab[i][n] = short( n<cn ? n*32768/cn : 32767 ); }
static int  logit_of( const Prob& P, uint i ) { return (stretch( P.p )*cf_tab[i][P.n]+16384)>>15; }

static uint code_prob( Prob& P, uint b, uint limit=HD_N_ln ) { b = CO.bit( P.p, b ); P.update( b, limit ); return b; }

// Any number: its length in bits, and them.
struct Number {
  Prob len[33], top[33];
  void init( void ) { uint i; for( i=0; i<33; i++ ) { len[i].init(); top[i].init(); } }
  uint code( uint v ) {
    uint n = nbits(v), i, r;
    for( i=0; i<32; i++ ) if( code_prob( len[i], n==i ) ) break;
    n = i; if( n<2 ) return n;
    r = 2+code_prob( top[n], (v>>(n-2))&1 );
    for( i=n-2; i-->0; ) r = r*2+CO.bit( 32768, (v>>i)&1 );
    return r;
  }
};

// Mixes logits.  Weights are of 65536, from the sets given; the result is the
// average of theirs.
template <uint N, uint SETS> struct Mixer {
  enum { NW = (N+3)&~3 };               // from one set of weights to the next
  int  x[N]; uint n, set[SETS]; int out[SETS];
  int* w; uint* cnt; uint total;
  void init( uint _total, const int* w0 ) {
    uint i,j; total=_total;
    w = (int*)calloc( size_t(total)*NW, sizeof(int) ); cnt = (uint*)calloc( total, sizeof(uint) );
    if( !w || !cnt ) out_of_memory();
    for( i=0; i<total; i++ ) for( j=0; j<N; j++ ) w[i*NW+j] = w0[j];
  }
  void done( void ) { free(w); free(cnt); }
  void start( void ) { n=0; }
  void add( int s ) { x[n++] = s; }
  int  mix( void ) {
    uint i,j; int r=0;
    for( j=0; j<SETS; j++ ) {
      const int* v = w+size_t(set[j])*NW; sqword s=0;
      for( i=0; i<n; i++ ) s += sqword(v[i])*x[i];
      s /= 65536; out[j] = int( s<-ST_MAX ? -ST_MAX : s>ST_MAX ? ST_MAX : s );
      r += out[j];
    }
    return r/int(SETS);
  }
  void update( uint b, uint rate0, uint rate1, uint d=16 ) {          // from the first to the second, half of the way after d
    uint i,j;
    for( j=0; j<SETS; j++ ) {
      int* v = w+size_t(set[j])*NW; int e = int(b<<16)-int(squash(out[j]));
      uint& c = cnt[set[j]]; int r = int( rate1+rate0*d/(c+d) );
      if( c<65535 ) c++;
      for( i=0; i<n; i++ ) v[i] += int( sqword(x[i])*e*r/(1<<22) );
    }
  }
#if F_AVX2
  // The same for logits in X, NW of them, of 64 bits
  int mix( const I8* X ) {
    uint i,j; int r=0;
    for( j=0; j<SETS; j++ ) {
      const int* v = w+size_t(set[j])*NW; I8 z = _mm256_setzero_si256();
      for( i=0; i<NW; i+=4 ) z = _mm256_add_epi64( z, _mm256_mul_epi32( _mm256_cvtepi32_epi64( _mm_loadu_si128( (const __m128i*)(v+i) ) ), X[i/4] ) );
      const sqword s = sum_64( z )/65536; out[j] = int( s<-ST_MAX ? -ST_MAX : s>ST_MAX ? ST_MAX : s );
      r += out[j];
    }
    return r/int(SETS);
  }
  void update( const I8* X, uint b, uint rate0, uint rate1, uint d=16 ) {       // rates less than 10000, so that all of e*r fits
    uint i,j; const I8 low = _mm256_setr_epi32( 0,2,4,6,0,2,4,6 );
    for( j=0; j<SETS; j++ ) {
      int* v = w+size_t(set[j])*NW; int e = int(b<<16)-int(squash(out[j]));
      uint& c = cnt[set[j]]; int r = int( rate1+rate0*d/(c+d) );
      if( c<65535 ) c++;
      const I8 er = _mm256_set1_epi32( e*r );
      for( i=0; i<NW; i+=4 ) {
        __m128i* o = (__m128i*)(v+i); const I8 p = _mm256_mul_epi32( X[i/4], er );
        const I8 q = _mm256_srli_epi64( _mm256_add_epi64( p, _mm256_srli_epi64( _mm256_srai_epi32( p, 31 ), 64-22 ) ), 22 );
        _mm_storeu_si128( o, _mm_add_epi32( _mm_loadu_si128( o ), _mm256_castsi256_si128( _mm256_permutevar8x32_epi32( q, low ) ) ) );
      }
    }
  }
#endif
};

// Steps of Map.at: there are only a few different ones, and often a pattern to them.
struct StepModel {
  enum { N = 5, TOP = 24, SIZE = 8192 };
  Prob t[N][SIZE]; Mixer<N,1> M; uint h; Number big;
  void init( void ) {
    uint i,j; static const int w0[N] = { HD_N_s0,HD_N_s1,HD_N_s2,HD_N_s3,HD_N_s4 };
    for( i=0; i<N; i++ ) for( j=0; j<SIZE; j++ ) t[i][j].init();
    M.init( HD_STEP_SETS, w0 ); h = 0; big.init(); init_conf( 3, HD_N_cs );
  }
  void done( void ) { M.done(); }
  uint code( uint v, uint at ) {         // at: where in a pattern that may repeat, 0..15
    uint j,k,b; Prob* q[N];
    const uint c[N] = { 0, h&15, h&255, h&0xFFF, at+16*(h&3) };
    for( j=0; j<TOP; j++ ) {
      M.start(); M.set[0] = HD_step_set( ((h&3)!=0)+((h&12)!=0)+((h&48)!=0)+((h&192)!=0)+((h&768)!=0), int(j) );
      for( k=0; k<N; k++ ) {
        q[k] = &t[k][((c[k]*32+j)*0x9E3779B1u)>>19];
        M.add( logit_of( *q[k], 3 ) );
      }
      b = CO.bit( squash( M.mix() ), v>j ); M.update( b, HD_N_sa, HD_N_sb, HD_N_sd );
      for( k=0; k<N; k++ ) q[k]->update( b, HD_N_ls );
      if( b==0 ) break;
    }
    if( j==TOP ) j += big.code( v-TOP );
    h = h*4+(j<3 ? j : 3);
    return j;
  }
};

// Tint.v: how many units a point is off what those that it is between lead to expect.  That
// was so of points around it (near), of these two (up), and in the components before (same).
struct TintModel {
  enum { N = 5, TOP = 20 };
  Prob* t[N]; Mixer<N,1> M; Number big;
  void init( void ) {
    static const int w0[N] = { HD_N_t0,HD_N_t1,HD_N_t2,HD_N_t3,HD_N_t4 }; HDT.HD_Init();
    t[0] = HDT.HD_TINT0; t[1] = HDT.HD_TINT1; t[2] = HDT.HD_TINT2; t[3] = HDT.HD_TINT3; t[4] = HDT.HD_TINT4;
    clear( t[0], HD_u0_Volume ); clear( t[1], HD_u1_Volume ); clear( t[2], HD_u2_Volume ); clear( t[3], HD_u3_Volume ); clear( t[4], HD_u4_Volume ); clear( HDT.HD_TINTS, HD_us_Volume );
    M.init( HD_TINT_SETS, w0 ); big.init(); init_conf( 4, HD_N_ct );
  }
  void done( void ) { M.done(); HDT.HD_Quit(); }
  static int q( uint x ) { if( x<4 ) return int(x); const uint n = nbits( x ), l = n*2-6+((x>>(n-2))&1); return int( l<15 ? l : 15 ); }     // half octaves, from 4 on
  static int way( int x ) { return x>0 ? 1 : x<0 ? 2 : 0; }
  // near, up and same are of half units; pixels: of those there are near it, log; to: which way
  // these were, less than 0 or more
  int code( int v, uint c, uint lev, uint near, uint up, uint same, uint pixels, const int* to ) {
    uint j,k,b,x[N]; Prob* p[N]; const uint a = uint(absi(v)); const int n = q(near), u = q(up), s = q(same), l = int(lev), f = int( pixels/2 );
    for( j=0; j<TOP; j++ ) {
      HD_tint_ctx( l, n, u, s, int(c), f, int(j), x ); M.start(); M.set[0] = HD_tint_set( l, n, u, s, int(j) );
      for( k=0; k<N; k++ ) { p[k] = t[k]+x[k]; M.add( logit_of( *p[k], 4 ) ); }
      b = CO.bit( squash( M.mix() ), a>j ); M.update( b, HD_N_ta, HD_N_tb, HD_N_td );
      for( k=0; k<N; k++ ) p[k]->update( b, HD_N_lt );
      if( b==0 ) break;
    }
    if( j==TOP ) j += big.code( a-TOP )&0xFFFF;
    if( j==0 ) return 0;
    return code_prob( HDT.HD_TINTS[HD_tint_sign( int(c), way( to[0] ), way( to[1] ), way( to[2] ) )], v<0, HD_N_lt ) ? -int(j) : int(j);
  }
};

//=============================================================================
// Bytes, given others that may be like them: headers, mostly.
//=============================================================================

struct ByteModel {
  enum { ORD = 4, NM = 3, NIN = ORD+NM };

  // Something that said the same as the last bytes, and what followed it there.
  // It is kept after a miss: a header may differ in one value.
  struct Match {
    enum { MISS = 8 };
    const byte* d; size_t n;            // where to look
    uint* hash; size_t nh; uint hb,least;
    size_t p; uint len,miss;            // next position or n; bytes since the last miss, misses
    Prob  c[16*4];
    void init( const byte* _d, size_t _n, size_t most ) {
      uint i; d=_d; n=_n; p=0; len=0; miss=0;
      for( hb=12; (hb<22) && ((most>>hb)!=0); hb++ );
      least = hb<17 ? 3 : 5; nh = least;
      hash = (uint*)calloc( size_t(1)<<hb, sizeof(uint) ); if( hash==0 ) out_of_memory();
      for( i=0; i<16*4; i++ ) c[i].init( uint(tc_clamp( HD_N_pa+int(i>>2)*HD_N_pb-int(i&3)*HD_N_pc, 1000, 65000 )) );
    }
    void done( void ) { free(hash); }
    uint key( const byte* e ) const {
      uint i,h=0; for( i=1; i<=least; i++ ) h = (h+e[-int(i)]+1)*0x2F0B4C47u;
      return h>>(32-hb);
    }
    // The bytes up to e are known, c the last.
    void next( const byte* s, const byte* e ) {
      size_t q; uint l;
      for( ; nh<n; nh++ ) hash[key(d+nh)] = uint(nh);
      if( p<n ) { if( d[p]==e[-1] ) len++; else { len=0; miss++; } p++; }
      if( (len>=16) || (size_t(e-s)<least) ) return;
      q = hash[key(e)]; if( q==0 ) return;
      for( l=0; (l<32) && (l<q) && (l<size_t(e-s)) && (d[q-1-l]==e[-1-int(l)]); l++ );
      if( (l>=least) && ((l>len) || (p>=n)) ) { p=q; len=l; miss=0; }
    }
    Prob& prob( void ) { uint l = nbits(len); return c[(len<8 ? len : l<11 ? l+4 : 15)*4+(miss<3 ? miss : 3)]; }
    int  expected( void ) const { return p<n ? d[p] : -1; }
  };

  Bytes h;                              // what was coded
  Prob* t; uint tb;                     // orders 0..3
  Match m[NM]; Mixer<NIN,1> M;           // of the two, and what was coded

  // len bytes are to come; what may be like them is in a, most likely as from a_first on, and b.
  void init( const byte* a, size_t na, size_t a_first, const byte* b, size_t nb, size_t len ) {
    size_t i; static const int w0[NIN] = { HD_N_w0,HD_N_w1,HD_N_w2,HD_N_w3,HD_N_w4,HD_N_w5,HD_N_w6 };
    h.init();
    for( tb=12; (tb<22) && ((len>>(tb-4))!=0); tb++ );
    t = (Prob*)malloc( (size_t(ORD)<<tb)*sizeof(Prob) ); if( t==0 ) out_of_memory();
    for( i=0; i<(size_t(ORD)<<tb); i++ ) t[i].init();
    m[0].init( a, na, na ); m[0].p = a_first; m[1].init( b, nb, nb ); m[2].init( 0, 0, len );
    M.init( HD_BYTE_SETS, w0 ); init_conf( 2, HD_N_cb );
  }
  void done( void ) { uint i; h.done(); free(t); for( i=0; i<NM; i++ ) m[i].done(); M.done(); }

  uint code( uint c ) {
    uint i,j,b,c0; int k[NM]; uint ctx[ORD]; Prob* q[ORD]; int e[NM]; Prob* mp[NM]; uint x[3];
    for( i=0; i<3; i++ ) x[i] = h.n>i ? h.p[h.n-1-i] : 0;
    ctx[0] = 0; ctx[1] = x[0]+1; ctx[2] = ctx[1]+(x[1]+1)*257; ctx[3] = ctx[2]+(x[2]+1)*66049;
    for( j=0; j<NM; j++ ) { e[j] = m[j].expected(); mp[j] = &m[j].prob(); }
    for( c0=1,i=8; i-->0; c0=c0*2+b ) {
      b = (c>>i)&1;
      M.start();
      for( j=0; j<ORD; j++ ) {
        q[j] = t + (size_t(j)<<tb) + (((ctx[j]*0x2F0B4C47u+c0)*0x9E3779B1u)>>(32-tb));
        M.add( logit_of( *q[j], 2 ) );
      }
      for( j=0; j<NM; j++ ) {
        if( (e[j]>=0) && ((uint(e[j])|256)>>(i+1)==c0) ) {
          int s = stretch( mp[j]->p );
          M.add( (e[j]>>i)&1 ? s : -s ); k[j] = 1+(m[j].len>=16);
        } else { M.add( 0 ); e[j] = -1; k[j] = 0; }
      }
      M.set[0] = HD_byte_set( k[0], k[1], k[2], int(7-i), q[ORD-1]->n<7 ? q[ORD-1]->n : 7 );
      int s = M.mix();
      b = CO.bit( squash(s), b );
      M.update( b, HD_N_ra, HD_N_rb, HD_N_rd );
      for( j=0; j<ORD; j++ ) q[j]->update( b, HD_N_lb );
      for( j=0; j<NM; j++ ) if( e[j]>=0 ) mp[j]->update( ((uint(e[j])>>i)&1)==b, HD_N_lm );
    }
    h.put( c0 );
    m[2].d = h.p; m[2].n = h.n;
    if( m[2].p==h.n-1 ) m[2].p = h.n;
    for( j=0; j<NM; j++ ) m[j].next( h.p, h.p+h.n );
    return c0&255;
  }
};

//=============================================================================
// Coefficients.
//=============================================================================

// How far a coefficient is from its prediction is taken to have a distribution
// of a known shape, whose width is learned, in several contexts: from what the
// neighbours missed by, and so on.  Each of them gives a probability for every
// decision, and those are mixed.  This needs a few numbers only, and so works
// for the few hundred blocks of a thumbnail.
//
// The distance to the prediction is in 1/128 of a quantiser step (QF); widths and
// errors are of the coefficients themselves, which is what neighbours share.

enum {
  QF = 7, QF1 = 1<<QF,
  NSC = 6, NCT = 4,                     // widths, and plain adaptive probabilities
  CM_IN = NSC+NCT+1,
  LW_MIN = -8*256*256, LW_MAX = 24*256*256,
  LW_BASE = 3*65536, LW_STEP = 65536/4, LW_DEF = 20,
};

struct Width {
  int l;                                // log2, 16 fraction bits, of 1/QF1: what it is more than expected there
  uint n;                               // how much is known about it: Fisher's information, of 4096
};

static void clear( Width* p, long long n ) { memset( p, 0, size_t(n)*sizeof(Width) ); }

// log2(x), of 65536; x>0
static int log2_16( uint x ) {
  const uint n = nbits(x)-1, m = n>=12 ? (x>>(n-12))&4095 : (x<<(12-n))&4095;
  return int( (n<<16)+65536-co_tab[(4096+m)>>1] );
}

// log2 in halves: 0 1 2 3 4 4 5 5 6 6 6 6 7..
static INLINE int fine( uint x ) { const uint n = nbits(x); return n<2 ? int(x) : int( n*2-2+((x>>(n-2))&1) ); }

// Which rows of the tables are used, and how many there are, and numbers (IDX/cm1.idx)
#include "MOD/cm1_h.inc"
#include "MOD/cm1_p.inc"

struct CoefModel {
  const Frame* F;
  uint  f_fit;                          // fit the prediction to the data on the way
  uint  f_still;                        // nothing is learned from what is coded: to see what it would take
  C1_T  T;                              // widths and adaptive probabilities
  Prob  eq[4][16];                      // all of a block is as predicted
  byte* was[4];                         // it was in the last one of the column
  Mixer<CM_IN,2> M;
  int   lw0[4];                         // the widths to start with
  int   lq[4][64];                      // log2 of the quantisers, 8 fraction bits, a half more
  // For a component: what was missed by, in this row of blocks and the one above
  int*  err[4][2]; int* dif[4][2];      // beyond the rounding; signed
  int*  act[4];                         // the sum for each block, of a band
  int*  keep[4];                        // as dif, of the band
  uint  band;
  enum { NFIT = 3 };
  struct Fit {                          // for each component and frequency
    struct { sqword xx,xe; } s[NFIT];   // sums of products
    sqword ee,n;
  } fit[4][64];
  int  fx[NFIT], fs[NFIT];              // what the prediction is made of now, and how much of each went into it
  // For differ(): blocks that wait until the prediction of all in the group is known
  struct Group {
    struct Item { short *p,*d[2]; uint x,y,n_coef,full; } *b;
    int   *m;                           // the prediction
    qword *s,*t;                        // for sorting
    uint  n;
    sqword sum[4][64]; uint cnt[4][64]; // how much the coefficients were off by
  } G;
  // For the decision at hand
  Width* w[NSC]; int est[8]; uint pr[NSC]; Prob* ct[NCT];        // est: what the widths are expected to be

  void init( const Frame* _F, uint _band, uint _fit, const int* lw ) {
    uint i,j; int w0[CM_IN];
    F=_F; band=_band; f_fit=_fit; f_still=0;
    T.C1_Init(); C1_fill( T ); init_conf( 0, C1_N_cn );
    for( i=0; i<4; i++ ) lw0[i] = lw[i];
    for( i=0; i<F->nc; i++ ) for( j=0; j<64; j++ ) lq[i][j] = (log2_16( F->c[i].q[j] ? F->c[i].q[j] : 1 )>>8)+128;
    for( i=0; i<4; i++ ) for( j=0; j<16; j++ ) eq[i][j].init( C1_N_ei );
    for( i=0; i<CM_IN; i++ ) w0[i] = i<NSC ? C1_N_wa : i<NSC+NCT ? C1_N_wc : 0;
    M.init( C1_M_ALL, w0 );
    for( i=0; i<F->nc; i++ ) {
      size_t n = (size_t(F->c[i].bw)+2)*64;
      for( j=0; j<2; j++ ) {
        err[i][j] = (int*)calloc( n, sizeof(int) ); dif[i][j] = (int*)calloc( n, sizeof(int) );
        if( !err[i][j] || !dif[i][j] ) out_of_memory();
      }
      was[i] = (byte*)calloc( F->c[i].bw+1, 1 );
      act[i] = (int*)calloc( size_t(F->c[i].bw)*F->c[i].v*band, sizeof(int) );
      keep[i] = f_fit ? (int*)calloc( size_t(F->c[i].bw)*F->c[i].v*band, 64*sizeof(int) ) : 0;     // (not all blocks have to be there)
      if( (act[i]==0) || (was[i]==0) || (f_fit && !keep[i]) ) out_of_memory();
    }
    memset( fit, 0, sizeof(fit) );
    memset( &G, 0, sizeof(G) );
  }
  void done( void ) {
    uint i,j;
    T.C1_Quit(); M.done(); free(G.b); free(G.m); free(G.s); free(G.t);
    for( i=0; i<F->nc; i++ ) { for( j=0; j<2; j++ ) { free(err[i][j]); free(dif[i][j]); } free(act[i]); free(keep[i]); free(was[i]); }
  }

  // What the widths are usually, from their component's.
  void expect( uint cc, uint k, int f_nb, int f_in, int f_pr ) {
    // (a value in the lower half of an octave: that of the octave less a quarter of a step)
    #define OF(t,f) (f)<4 ? t[0]*4 : (f)>=32 ? t[15]*4 : t[(f)/2-1]*4+((f)&1 ? t[(f)/2-((f)>=30)]-t[(f)/2-1] : t[(f)/2-2]-t[(f)/2-1])
    const int l = lw0[cc], a = OF(C1_NB,f_nb), b = OF(C1_IN,f_in), c = OF(C1_PR,f_pr);
    #undef OF
    #define E(x) l+(x)*(65536/16)/3
    est[0] = E( k==0 ? C1_N_e0*4 : 0 ); est[1] = E( a*C1_N_e1/16 ); est[2] = E( b*C1_N_e2/16 ); est[3] = E( c*C1_N_e3/16 );
    est[4] = E( (a*C1_N_e4+b*C1_N_e5+c*C1_N_e6)/16 ); est[5] = E( a*C1_N_e7/16 );
    #undef E
  }
  static int in_range( int l ) { return l<LW_MIN ? LW_MIN : l>LW_MAX ? LW_MAX : l; }
  int  width( uint j ) const { return in_range( est[j]+w[j]->l ); }

  static uint tail( int x, uint q, int l ) {                 // x: 1/QF1 of a step, >=0
    int sh; qword y;
    if( x<=0 ) return tl_tab[0];
    l = shr( l, 8 ); sh = 10+shr( l, 8 );
    y = (qword(uint(x))*q*ex_tab[l&255])>>sh;
    return tl_tab[y<TL_MAX ? uint(y) : uint(TL_MAX)];
  }

#if F_AVX2

  // As the plain ones below.  pr is in P, with 2 more after it.
  typedef uint Both __attribute__(( may_alias, aligned(2) ));                  // p and n of a Prob
  uint decide( const I8 P, uint b, uint c_limit ) {
    int p[8]; int s; I8 X[3]; Both *const c0 = (Both*)ct[0], *const c1 = (Both*)ct[1], *const c2 = (Both*)ct[2], *const c3 = (Both*)ct[3];
    st( p, P );
    const __m128i a = _mm_setr_epi16( st_tab[p[0]], st_tab[p[1]], st_tab[p[2]], st_tab[p[3]], st_tab[p[4]], st_tab[p[5]], 0, 0 );
    const __m128i c = _mm_setr_epi32( int(*c0), int(*c1), int(*c2), int(*c3) ), n = _mm_srli_epi32( c, 16 );
    // and 256
    const short* const cf = cf_tab[0]; __m128i d = _mm_setr_epi16( st_tab[ct[0]->p], st_tab[ct[1]->p], st_tab[ct[2]->p], st_tab[ct[3]->p], 256, 0, 0, 0 );
    d = _mm_mulhrs_epi16( d, _mm_setr_epi16( cf[ct[0]->n], cf[ct[1]->n], cf[ct[2]->n], cf[ct[3]->n], 32767, 0, 0, 0 ) );
    X[0] = _mm256_cvtepi16_epi64( a ); X[1] = _mm256_cvtepi16_epi64( _mm_unpacklo_epi32( _mm_srli_si128( a, 8 ), d ) ); X[2] = _mm256_cvtepi16_epi64( _mm_srli_si128( d, 4 ) );
    s = M.mix( X );
    b = CO.bit( squash(s), b ); if( f_still ) return b;
    M.update( X, b, C1_N_ra, C1_N_rb, C1_N_rd );
    // Prob.update: 24 bits are enough for the quotient, and what is added keeps whole ones whole
    const __m128i q = _mm_sub_epi32( _mm_set1_epi32( b ? 65535 : 0 ), _mm_and_si128( c, _mm_set1_epi32( 65535 ) ) );
    const __m128 f = _mm_div_ps( _mm_cvtepi32_ps( _mm_slli_epi32( q, 1 ) ), _mm_cvtepi32_ps( _mm_add_epi32( _mm_slli_epi32( n, 1 ), _mm_set1_epi32( 3 ) ) ) );
    const __m128i m = _mm_cvttps_epi32( _mm_mul_ps( f, _mm_set1_ps( 1+1.0f/(1<<20) ) ) );
    const __m128i o = _mm_sub_epi32( _mm_add_epi32( c, m ), _mm_slli_epi32( _mm_cmplt_epi32( n, _mm_set1_epi32( int(c_limit) ) ), 16 ) );
    *c0 = uint(_mm_cvtsi128_si32( o )); *c1 = uint(_mm_extract_epi32( o, 1 )); *c2 = uint(_mm_extract_epi32( o, 2 )); *c3 = uint(_mm_extract_epi32( o, 3 ));
    return b;
  }
  static inline I8 limited( I8 l ) { return _mm256_max_epi32( _mm256_set1_epi32( LW_MIN ), _mm256_min_epi32( _mm256_set1_epi32( LW_MAX ), l ) ); }
  void learn( const I8 P, uint b ) {
    if( f_still ) return;
    int p[8]; st( p, P ); __m128i* v[NSC]; uint j; for( j=0; j<NSC; j++ ) v[j] = (__m128i*)w[j];
    #define G(j) int(gr_tab[p[j]>>4])
    const I8 g = _mm256_setr_epi32( G(0), G(1), G(2), G(3), G(4), G(5), 0, 0 ), one = _mm256_set1_epi32( 65536 );
    #undef G
    const I8 I = _mm256_srli_epi32( _mm256_mullo_epi32( _mm256_srli_epi32( _mm256_mullo_epi32( P, g ), 12 ), _mm256_srli_epi32( _mm256_mullo_epi32( _mm256_sub_epi32( one, P ), g ), 12 ) ), 20 );
    const I8 d = _mm256_sub_epi32( b ? one : _mm256_setzero_si256(), P );
    #define TWO(i,j) _mm_unpacklo_epi64( _mm_loadl_epi64( v[i] ), _mm_loadl_epi64( v[j] ) )
    const I8 x = _mm256_inserti128_si256( _mm256_castsi128_si256( TWO(0,1) ), TWO(2,3), 1 ), y = _mm256_castsi128_si256( TWO(4,5) );
    #undef TWO
    const I8 l0 = ld( est ); I8 l = limited( _mm256_add_epi32( pack64( x, y ), l0 ) ), n = pack64( _mm256_srli_epi64( x, 32 ), _mm256_srli_epi64( y, 32 ) );
    // (d*g>>4)*wg/(256*k), towards 0.  k has 16 bits, so a quotient that is not whole is
    // at least 2^-24 from that; what is added is less (it has 24 bits), and more than what
    // gets lost.
    const I8 k = _mm256_add_epi32( _mm256_add_epi32( _mm256_srli_epi32( n, 4 ), _mm256_srli_epi32( I, 4 ) ), _mm256_set1_epi32( C1_N_wp ) );
    const D4 c = _mm256_set1_pd( C1_N_wg/256.0*(1+1.0/(sqword(1)<<49)) ), s = _mm256_set1_pd( 1.0/16 );
    #define PART(h,z) const __m128i h = _mm256_cvttpd_epi32( _mm256_div_pd( _mm256_mul_pd( c, _mm256_floor_pd( _mm256_mul_pd( s, \
      _mm256_mul_pd( _mm256_cvtepi32_pd( z(d) ), _mm256_cvtepi32_pd( z(g) ) ) ) ) ), _mm256_cvtepi32_pd( z(k) ) ) )
    #define HIGH(x) _mm256_extracti128_si256( x, 1 )
    PART( e0, _mm256_castsi256_si128 ); PART( e1, HIGH );
    #undef PART
    #undef HIGH
    l = _mm256_add_epi32( l, _mm256_inserti128_si256( _mm256_castsi128_si256( e0 ), e1, 1 ) );
    l = _mm256_sub_epi32( limited( l ), l0 );
    n = _mm256_min_epi32( _mm256_add_epi32( n, I ), _mm256_set1_epi32( C1_N_wm*4096 ) );
    const I8 lo = _mm256_unpacklo_epi32( l, n ), hi = _mm256_unpackhi_epi32( l, n );         // 0 1 4 5, 2 3
    const __m128i a = _mm256_castsi256_si128( lo ), h = _mm256_castsi256_si128( hi ), f = _mm256_extracti128_si256( lo, 1 );
    _mm_storel_epi64( v[0], a ); _mm_storel_epi64( v[1], _mm_unpackhi_epi64( a, a ) );
    _mm_storel_epi64( v[2], h ); _mm_storel_epi64( v[3], _mm_unpackhi_epi64( h, h ) );
    _mm_storel_epi64( v[4], f ); _mm_storel_epi64( v[5], _mm_unpackhi_epi64( f, f ) );
  }
  // (a<<16)/b, 1..65535, for 0<a<=b<2^31.  Not whole ones are at least 1/b from that.
  static inline I8 ratio( I8 a, I8 b ) {
    const D4 k = _mm256_set1_pd( 65536*(1+1.0/(sqword(1)<<49)) );
    const __m128i lo = _mm256_cvttpd_epi32( _mm256_div_pd( _mm256_mul_pd( k, _mm256_cvtepi32_pd( _mm256_castsi256_si128( a ) ) ), _mm256_cvtepi32_pd( _mm256_castsi256_si128( b ) ) ) );
    const __m128i hi = _mm256_cvttpd_epi32( _mm256_div_pd( _mm256_mul_pd( k, _mm256_cvtepi32_pd( _mm256_extracti128_si256( a, 1 ) ) ), _mm256_cvtepi32_pd( _mm256_extracti128_si256( b, 1 ) ) ) );
    return lim16( _mm256_inserti128_si256( _mm256_castsi128_si256( lo ), hi, 1 ) );
  }
  static inline I8 lim16( I8 x ) { return _mm256_max_epi32( _mm256_set1_epi32( 1 ), _mm256_min_epi32( _mm256_set1_epi32( 65535 ), x ) ); }
  // tail() for each of the widths, of which ex and sh are known
  static inline uint tail1( qword xq, uint ex, uint sh ) { const qword y = (xq*ex)>>sh; return tl_tab[y<TL_MAX ? uint(y) : uint(TL_MAX)]; }
  static inline I8 tails( int x, uint q, const uint* ex, const uint* sh ) {
    const qword a = x>0 ? qword(uint(x))*q : 0;
    #define T(j) int(tail1( a, ex[j], sh[j] ))
    return _mm256_setr_epi32( T(0), T(1), T(2), T(3), T(4), T(5), 1, 1 );
    #undef T
  }

#else

  // One decision: probabilities pr[] (of 65536) of the widths, and ct[].
  uint decide( uint b, uint c_limit ) {
    uint j; int s;
    M.start();
    for( j=0; j<NSC; j++ ) M.add( stretch( pr[j] ) );
    for( j=0; j<NCT; j++ ) M.add( logit_of( *ct[j], 0 ) );
    M.add( 256 );
    s = M.mix();
    b = CO.bit( squash(s), b ); if( f_still ) return b;
    M.update( b, C1_N_ra, C1_N_rb, C1_N_rd );
    for( j=0; j<NCT; j++ ) ct[j]->update( b, c_limit );
    return b;
  }
  // Towards what would have made b likelier: the gradient by the log of the width,
  // over the sum of the information that there was.
  void learn( uint b ) {
    uint j; if( f_still ) return;
    for( j=0; j<NSC; j++ ) {
      Width& W = *w[j]; uint g = gr_tab[pr[j]>>4];           // the probability is about e^(-x/width)
      int d = int(b<<16)-int(pr[j]);
      uint I = uint( ((qword(pr[j])*g>>12)*(qword(65536-pr[j])*g>>12))>>20 );
      const sqword l = width( j ) + (sqword(d)*g>>4)*C1_N_wg/int(256*(W.n/16+I/16+C1_N_wp));
      W.l = int( l<LW_MIN ? LW_MIN : l>LW_MAX ? LW_MAX : l )-est[j];
      W.n += I; if( W.n>uint(C1_N_wm)*4096 ) W.n = uint(C1_N_wm)*4096;
    }
  }

#endif
  static uint lim16( qword p ) { return p<1 ? 1 : p>65535 ? 65535 : uint(p); }

  static uint band_of( uint k ) {                            // of a natural index: 0..15
    static const byte t[15] = { 0,1,2,3,4,5,6,7,8,9,10,11,11,12,12 };
    return t[(k&7)+(k>>3)];
  }

  // The coefficient that is near m (1/QF1 steps).
  // nb and so on: see IDX/cm1.idx
  int coef( int v, int m, uint i, uint k, uint q, int nb, int in, int a_pr, int lu, int run ) {
    uint j,b,up,bd = band_of(k), d,lo,hi,mid; const int ci = i<2 ? int(i) : 2; int R,x,u,s;
#if F_AVX2
    I8 T1,T2,P; uint ex[NSC],sh[NSC];
    #define DECIDE(...) decide( P, __VA_ARGS__ )
    #define LEARN(b)    learn( P, b )
#else
    uint T1[NSC],T2[NSC];
    #define DECIDE(...) decide( __VA_ARGS__ )
    #define LEARN(b)    learn( b )
#endif
    R = shr( m+QF1/2, QF ); x = m-R*QF1;                     // -QF1/2..QF1/2-1
    #define ABOUT ci,k,bd,nb,in,a_pr,lu,run
    C1_widths( T, w, ABOUT ); expect( i>0, k, nb, in, a_pr );
#if F_AVX2
    #define SHIFTS for( j=0,u=0; j<NSC; j++ ) { const int l = width( j )>>8; ex[j] = ex_tab[l&255]; sh[j] = uint( 10+(l>>8) ); u += l; }
    SHIFTS
    T1 = tails( QF1/2-x, q, ex, sh ); T2 = tails( QF1/2+x, q, ex, sh );
    P = lim16( _mm256_srli_epi32( _mm256_add_epi32( T1, T2 ), 14 ) );
#else
    for( j=0,u=0; j<NSC; j++ ) {
      const int l = width( j );
      T1[j] = tail( QF1/2-x, q, l ); T2[j] = tail( QF1/2+x, q, l );
      pr[j] = lim16( (qword(T1[j])+T2[j])>>14 );
      u += l>>8;
    }
#endif
    // The width in steps, for contexts
    u = u/int(NSC)-lq[i][k]; s = u<-1024 ? 0 : (u+1024)/128;
    const int r = absi(R)<3 ? absi(R) : 3;
    C1_zero( T, ct, M.set, ABOUT, s, fine( uint( QF1/2-absi(x) ) ), r );
    b = DECIDE( v!=R, C1_N_lz );
    LEARN( b );
    if( b==0 ) return R;
    // Which side
#if F_AVX2
    P = ratio( T1, _mm256_add_epi32( T1, T2 ) );
#else
    for( j=0; j<NSC; j++ ) pr[j] = lim16( (qword(T1[j])<<16)/(qword(T1[j])+T2[j]) );
#endif
    const uint sg = R>0 ? 1 : R<0 ? 2 : 0;
    C1_side( T, ct, M.set, ABOUT, s, r, (x+QF1/2)>>2, sg );
    up = DECIDE( v>R, C1_N_ls );
    if( !up ) { memcpy( &T1, &T2, sizeof(T1) ); x = -x; }
#if F_AVX2                                                  // learn() has changed them
    SHIFTS
#endif
    // How far: more than d?
    d = v==R ? 1 : uint( absi(v-R) );
    for( lo=1,mid=0;; mid++ ) {
      hi = lo<4 ? lo+1 : lo+(1u<<(nbits(lo)-2));             // 1 2 3 4 5.. 8 10 12.. 
#if F_AVX2
      T2 = tails( int(hi)*QF1-QF1/2-x, q, ex, sh ); P = ratio( T2, T1 );
#else
      for( j=0; j<NSC; j++ ) {
        T2[j] = tail( int(hi)*QF1-QF1/2-x, q, width( j ) );
        pr[j] = lim16( (qword(T2[j])<<16)/T1[j] );
      }
#endif
      C1_far( T, ct, M.set, ABOUT, s, r, mid, sg, up );
      b = DECIDE( d>=hi, C1_N_lf );
      LEARN( b );
      if( b==0 ) break;
      memcpy( &T1, &T2, sizeof(T1) ); lo = hi;
#if F_AVX2
      SHIFTS
#endif
      if( lo>=(1u<<17) ) break;                              // of no sound file
    }
    // Where between lo and hi, by the first of the widths
    if( hi-lo>1 ) {
      uint t1,t2,t3; const int l = width( 0 ); memcpy( &t1, &T1, 4 ); memcpy( &t2, &T2, 4 );
      do {
        mid = (lo+hi)/2;
        t3 = tail( int(mid)*QF1-QF1/2-x, q, l );
        b = t1>t2 ? lim16( (qword(t3-t2)<<16)/(t1-t2) ) : 32768;
        if( CO.bit( b, d>=mid ) ) { lo = mid; t1 = t3; } else { hi = mid; t2 = t3; }
      } while( hi-lo>1 );
    }
    #undef ABOUT
    #undef SHIFTS
    #undef DECIDE
    #undef LEARN
    return up ? R+int(lo) : R-int(lo);
  }

  // The middle of what was cut off to this
  static int widen( int r ) { return r*2+(r>0)-(r<0); }

  // o[k] = twice s[k] and the four next to it
  #if F_AVX2
  static inline void cross( const I8* s, uint* o ) {
    const I8 zero = _mm256_setzero_si256(), to_r = _mm256_setr_epi32( 7,0,1,2,3,4,5,6 ), to_l = _mm256_setr_epi32( 1,2,3,4,5,6,7,0 ); uint y;
    for( y=0; y<8; y++ ) {
      const I8 a = _mm256_blend_epi32( _mm256_permutevar8x32_epi32( s[y], to_r ), zero, 1 ), b = _mm256_blend_epi32( _mm256_permutevar8x32_epi32( s[y], to_l ), zero, 128 );
      const I8 c = _mm256_add_epi32( y ? s[y-1] : zero, y<7 ? s[y+1] : zero );
      st( o+y*8, _mm256_add_epi32( _mm256_add_epi32( _mm256_add_epi32( a, b ), c ), _mm256_slli_epi32( s[y], 1 ) ) );
    }
  }
  #else
  static void cross( const uint* s, uint* o ) {
    uint k,v;
    for( k=0; k<64; k++ ) {
      v = s[k]*2;
      if( k&7 )     v += s[k-1];
      if( k>>3 )    v += s[k-8];
      if( (k&7)<7 ) v += s[k+1];
      if( k<56 )    v += s[k+8];
      o[k] = v;
    }
  }
  #endif
  // What the coefficients in the blocks around are off by (all of that but this
  // block's own); and what the prediction is like around each.
  static void neighbours( const int* E, const int* U, const int* r, const word* q, uint* nb, uint* np ) {
    uint k;
    #if F_AVX2
      I8 s[8],p[8];
      for( k=0; k<8; k++ ) {
        s[k] = _mm256_add_epi32( ld( E-64+k*8 ), ld( U+k*8 ) );
        p[k] = _mm256_mullo_epi32( _mm256_abs_epi32( ld( r+k*8 ) ), _mm256_cvtepu16_epi32( _mm_loadu_si128( (const __m128i*)(q+k*8) ) ) );
      }
      cross( s, nb ); cross( p, np );
      for( k=0; k<64; k+=8 ) st( nb+k, _mm256_add_epi32( ld( nb+k ), _mm256_add_epi32( ld( U-64+k ), ld( U+64+k ) ) ) );
    #else
      uint s[64],p[64];
      for( k=0; k<64; k++ ) { s[k] = uint( E[int(k)-64]+U[k] ); p[k] = uint(absi(r[k]))*q[k]; }
      cross( s, nb ); cross( p, np );
      for( k=0; k<64; k++ ) nb[k] += uint( U[int(k)-64]+U[k+64] );
    #endif
    for( k=0; k<64; k++ ) if( q[k]==0 ) np[k] += uint(absi(r[k]))*2;           // (it is taken for 1 then)
  }

  // Block x,y (y of the band) of component i: its coefficients and prediction.
  void block( uint i, uint x, uint y, short* p, const int* r, uint n_coef ) {
    const Comp& C = F->c[i]; uint k,z,bw = C.bw, in = 0, tot = 0, lu = 0; int v,m,e,run=0;
    int *E = err[i][0]+(size_t(x)+1)*64, *U = err[i][1]+(size_t(x)+1)*64;
    int *D = dif[i][0]+(size_t(x)+1)*64, *V = dif[i][1]+(size_t(x)+1)*64;
    // What the component before was off by here, if it has the same size (that of K has not)
    const uint like = i && (F->c[i].h==F->c[i-1].h) && (F->c[i].v==F->c[i-1].v);
    const int* O = like && f_fit ? keep[i-1]+(size_t(y)*bw+x)*64 : 0;
    if( i ) {                                                // what the first component was like here
      const Comp& Y = F->c[0]; uint yx = x*Y.h/C.h, yy = y*Y.v/C.v, n;
      lu = uint(act[0][size_t(yy)*Y.bw+yx]);
      n = (yy+1<Y.v*band) && (Y.v>C.v) ? yy+1 : yy;
      lu += uint(act[0][size_t(n)*Y.bw+(yx+1<Y.bw ? yx+1 : yx)]);
      if( like && (i>1) ) lu += 2*uint(act[i-1][size_t(y)*bw+x]);
      lu = uint( fine( lu/2 ) );
    } else lu = uint( fine( uint(U[0]+U[1]+U[8]+E[-64]+E[-63]+E[-56])*4 ) );
    Prob* later = 0; uint same = 1; short w[64];
    if( !f_fit ) {                                           // may be exact
      uint near = QF1;
#if F_AVX2
      if( n_coef==64 ) {
        V8 a = V8( _mm256_set1_epi32( QF1 ) ); I8 d = _mm256_setzero_si256(); int c[8];
        for( k=0; k<64; k+=8 ) {
          const V8 x = V8( ld( r+k ) ), y = x*2+V8( _mm256_sign_epi32( _mm256_set1_epi32( 1 ), I8(x) ) ), u = (y+QF1/2)>>int(QF);
          a = V8( _mm256_min_epi32( I8(a), I8( QF1/2-V8( _mm256_abs_epi32( I8( y-(u<<int(QF)) ) ) ) ) ) );
          const __m128i s = _mm_packs_epi32( _mm256_castsi256_si128( I8(u) ), _mm256_extracti128_si256( I8(u), 1 ) );
          _mm_storeu_si128( (__m128i*)(w+k), s ); d = _mm256_or_si256( d, _mm256_xor_si256( I8(u), _mm256_cvtepi16_epi32( _mm_loadu_si128( (const __m128i*)(p+k) ) ) ) );
        }
        st( c, I8(a) ); for( k=0; k<8; k++ ) if( uint(c[k])<near ) near = uint(c[k]);
        same = uint(_mm256_testz_si256( d, d ));
      } else
#endif
      for( z=0; z<n_coef; z++ ) {
        k = zz_nat[z]; m = widen( r[k] );
        v = shr( m+QF1/2, QF ); w[k] = short(v); m = QF1/2-absi( m-v*QF1 );
        if( uint(m)<near ) near = uint(m);
        same &= p[k]==v;
      }
      byte* e = was[i]+x+1; Prob& Q = eq[e[-1]+2*e[0]][nbits(near)];
      // With a coefficient halfway between two values, and no rule to which of them it
      // gets, this would tell once more what the coefficients do.  It is left out then,
      // and learned from them.
      if( (near<=1) && (int(Q.p)<C1_N_er) ) later = &Q;
      else {
        if( f_still ) same = CO.bit( Q.p, same ); else same = code_prob( Q, same, C1_N_el );
        e[0] = byte(same);
        if( same ) {
          for( z=0; z<n_coef; z++ ) { k = zz_nat[z]; p[k] = w[k]; }
          for( z=0; z<64; z++ ) E[z] = 0;
          act[i][size_t(y)*bw+x] = 0;
          return;
        }
      }
    }
    same = 1;
    uint nb[64], np[64];                                     // how much there is around it, and in the prediction
    neighbours( E, U, r, C.q, nb, np );
    for( z=0; z<n_coef; z++ ) {
      k = zz_nat[z];
      uint q = C.q[k] ? C.q[k] : 1;
      uint a = nb[k];
      if( k&7 )  a += uint(E[int(k)-1]*C1_N_no);             // (these are before it)
      if( k>>3 ) a += uint(E[int(k)-8]*C1_N_no);
      m = widen( r[k] );
      if( f_fit ) m = predict( i, k, m, D, V, O );
      v = coef( p[k], m, i, k, q, fine( a/4 ), fine( in ), fine( np[k]/16 ), int(lu), run );
      p[k] = short(v); if( later ) same &= p[k]==w[k];
      e = v*QF1-m; run = (e<=-QF1/2) || (e>QF1/2) ? 0 : run+1;
      if( f_fit ) { if( !f_still ) adapt( i, k, v*QF1 ); D[k] = e; }
      e = absi(e)-QF1/2; if( e<0 ) e = 0;
      const sqword g = sqword(e)*q/16; e = g>65535 ? 65535 : int(g);
      E[k] = e; in = in-(in>>C1_N_id)+uint(e); tot += uint(e);
    }
    for( ; z<64; z++ ) E[zz_nat[z]] = D[zz_nat[z]] = 0;
    if( later && !f_still ) { later->update( same, C1_N_el ); was[i][x+1] = byte(same); }
    if( f_fit ) memcpy( keep[i]+(size_t(y)*bw+x)*64, D, 64*sizeof(int) );
    act[i][size_t(y)*bw+x] = int(tot/16);
  }

  // The same block, if it is not coded by this: it has nothing to tell.
  void skip( uint i, uint x, uint y ) {
    const uint bw = F->c[i].bw; const size_t n = 64*sizeof(int);
    memset( err[i][0]+(size_t(x)+1)*64, 0, n ); memset( dif[i][0]+(size_t(x)+1)*64, 0, n );
    if( f_fit ) memset( keep[i]+(size_t(y)*bw+x)*64, 0, n );
    act[i][size_t(y)*bw+x] = 0; was[i][x+1] = 1;
  }

  // Instead of coding: d is what p is more than the prediction, rounded.  It is made of
  // p, or p of it with f_make.  For a JPEG file to have d it is taken from what there
  // is, 2048 values for the DC and 2047 for the others, round again.
  //
  // There are two kinds of d.  In the first all is in its place.  The second is sorted,
  // for a program that knows nothing of the prediction: often d is not 0 only where it
  // was rounded the other way, and that is likely if it was close.  The likeliest go
  // to the AC coefficients of the lowest frequencies, in all blocks of a group, and so
  // on, the least likely to the DC; negated where the other way is down.
  //
  // A group is what can be predicted before any of it is known: a row of blocks, or
  // one block with f_fit.  Returns which d are good, 1+2; both have to be there, or
  // the one that p is made of.
  static int wrap( int v, uint k ) { return k ? int( uint(v+2047*64+1023)%2047 )-1023 : ((v+1024)&2047)-1024; }
  static int near_to( int m ) { const int R = shr( m+QF1/2, QF ); return R<-1023 ? -1023 : R>1023 ? 1023 : R; }
  static int beyond( int m ) { return m-shr( m+QF1/2, QF )*QF1; }                // -QF1/2..QF1/2-1
  uint differ( uint i, uint x, uint y, short* p, const int* r, uint n_coef, short* d0, short* d1, uint f_make ) {
    uint j,z,k; int* m;
    if( G.b==0 ) {
      for( j=0,k=1; j<F->nc; j++ ) if( !f_fit && (F->c[j].bw>k) ) k = F->c[j].bw;
      G.b = (Group::Item*)malloc( k*sizeof(*G.b) ); G.m = (int*)malloc( size_t(k)*64*sizeof(int) );
      G.s = (qword*)malloc( size_t(k)*64*sizeof(qword) ); G.t = (qword*)malloc( size_t(k)*64*sizeof(qword) );
      if( !G.b || !G.m || !G.s || !G.t ) out_of_memory();
      for( j=0; j<4; j++ ) for( z=0; z<64; z++ ) { G.sum[j][z] = QF1/3; G.cnt[j][z] = 1; }
    }
    Group::Item& B = G.b[G.n]; m = G.m+size_t(G.n)*64; G.n++;
    B.p = p; B.d[0] = d0; B.d[1] = d1; B.x = x; B.y = y; B.n_coef = n_coef;
    for( z=0; z<n_coef; z++ ) { k = zz_nat[z]; m[k] = widen( r[k] ); }
    return f_fit ? differ( i, f_make ) : 3;
  }
  // A block that is not like A: d is what it is
  static uint as_is( short* p, uint n_coef, short* d, uint f_make ) {
    uint z,k,ok=1;
    for( z=0; z<n_coef; z++ ) { k = zz_nat[z]; const short v = short( wrap( (f_make ? d : p)[k], k ) ); ok &= f_make || (v==p[k]); (f_make ? p : d)[k] = v; }
    return ok ? 3 : 0;
  }
  uint differ( uint i, uint f_make ) {                       // the group is complete
    typedef Group::Item Item;
    uint a,b,h,k,l,n,z,id,ok=3; int v,e; int inv[64], f0[64][NFIT], f1[64][NFIT]; int* m = G.m; const qword* s;
    int *D=0,*V=0; const int* O=0; const uint bw = F->c[i].bw;
    if( G.n==0 ) return ok;
    if( f_fit ) {
      const uint like = i && (F->c[i].h==F->c[i-1].h) && (F->c[i].v==F->c[i-1].v);
      D = dif[i][0]+(size_t(G.b->x)+1)*64; V = dif[i][1]+(size_t(G.b->x)+1)*64;
      if( like ) O = keep[i-1]+(size_t(G.b->y)*bw+G.b->x)*64;
      for( z=0; z<G.b->n_coef; z++ ) { k = zz_nat[z]; m[k] = predict( i, k, m[k], D, V, O ); memcpy( f0[k], fx, sizeof(fx) ); memcpy( f1[k], fs, sizeof(fs) ); }
    }
    for( n=0,b=0; b<G.n; b++ ) {
      const Item& B = G.b[b]; m = G.m+size_t(b)*64;
      for( l=0; l<2; l++ ) {
        short* d = B.d[l]; if( d==0 ) continue;
        if( l && (B.n_coef==64) ) { G.b[n++].full = b; continue; }
        for( z=0; z<B.n_coef; z++ ) {
          k = zz_nat[z]; v = near_to( m[k] );
          if( f_make ) B.p[k] = short( wrap( v+d[k], k ) );
          else { d[k] = short( wrap( B.p[k]-v, k ) ); if( wrap( B.p[k], k )!=B.p[k] ) ok = 0; }
        }
      }
    }
    if( n ) {                                                // to be sorted
      for( k=0; k<64; k++ ) inv[k] = int( (1<<22)/(G.sum[i][k]*16/G.cnt[i][k]+100) );
      for( a=0,h=0; h<n; h++ ) for( b=G.b[h].full,m=G.m+size_t(b)*64,z=0; z<64; z++,a++ ) {
        k = zz_nat[z]; G.s[a] = (qword( uint( (QF1+1-2*absi( beyond( m[k] ) ))*inv[k] ) )<<32)+b*64+z;
      }
      s = sorted( G.s, G.t, n*64 );
      for( a=0,z=0; z<64; z++ ) for( h=0; h<n; h++,a++ ) {
        id = uint(s[a]); b = id>>6; k = zz_nat[id&63];
        const int x = G.m[id-(id&63)+k]; short& p = G.b[b].p[k]; short& d = G.b[G.b[h].full].d[1][zz_nat[(z+1)&63]];
        const uint down = beyond( x )<0; v = near_to( x );
        if( f_make ) p = short( wrap( down ? v-d : v+d, k ) );
        else { e = wrap( p-v, k ); if( down ) e = -e; d = short(e); if( (e<-1023) || (e>1023) ) ok &= 1; }
      }
    }
    for( b=0; b<G.n; b++ ) for( m=G.m+size_t(b)*64,z=0; z<G.b[b].n_coef; z++ ) {
      k = zz_nat[z]; e = G.b[b].p[k]*QF1-m[k];
      G.sum[i][k] += absi(e); G.cnt[i][k]++;
      if( f_fit ) { memcpy( fx, f0[k], sizeof(fx) ); memcpy( fs, f1[k], sizeof(fs) ); adapt( i, k, G.b[b].p[k]*QF1 ); D[k] = e; }
    }
    if( f_fit ) { for( z=G.b->n_coef; z<64; z++ ) D[zz_nat[z]] = 0; memcpy( keep[i]+(size_t(G.b->y)*bw+G.b->x)*64, D, 64*sizeof(int) ); }
    G.n = 0;
    return ok;
  }
  // s in order, there or in t
  static const qword* sorted( qword* s, qword* t, uint n ) {
    uint i,l; const qword *a,*b;
    for( l=1; l<n; l*=2 ) {
      for( i=0; i<n; i+=l*2 ) {
        a = s+i; b = i+l<n ? a+l : s+n; const qword *const ae = b, *const be = i+l*2<n ? a+l*2 : s+n; qword* o = t+i;
        while( (a<ae) && (b<be) ) { const uint f = *b<*a; *o++ = f ? *b : *a; b += f; a += !f; }
        while( a<ae ) *o++ = *a++;
        while( b<be ) *o++ = *b++;
      }
      qword* x = s; s = t; t = x;
    }
    return s;
  }

  // The prediction, corrected by what has been so far.  Each of the things that may
  // tell something gets its part of what those before it left over: linear regression,
  // but one at a time, and only as far as it is not likely to be chance.
  static int lim20( int x ) { return x<-(1<<20) ? -(1<<20) : x>(1<<20) ? 1<<20 : x; }
  static uint nbits64( qword x ) { return x>>32 ? 32+nbits(uint(x>>32)) : nbits(uint(x)); }

  enum { FB_MAX = 512*4096 };
  static int lim_fb( sqword x ) { return x<-FB_MAX ? -FB_MAX : x>FB_MAX ? FB_MAX : int(x); }
  // a*b/4096 if both have the same sign, of any size
  static sqword times( sqword a, sqword b ) { return sqword( ((unsigned __int128)(qword(a<0 ? -a : a))*qword(b<0 ? -b : b))>>12 ); }

#if F_AVX2
  // Fast math may not look behind this.  What is exact here would not be if sums were
  // made in another order.  (Everywhere else there is room enough for what it does.)
  static inline D4 as_is( D4 x ) { __asm__( "" : "+x"( x ) ); return x; }
  static inline D4 from64( I8 x ) {                          // |x|<2^51
    const I8 m = _mm256_set1_epi64x( 0x4338000000000000 );
    return as_is( _mm256_sub_pd( as_is( _mm256_castsi256_pd( _mm256_add_epi64( x, m ) ) ), _mm256_castsi256_pd( m ) ) );
  }
  // a/b towards 0, for whole numbers of up to 53 bits (a: and any number of zeros),
  // b>0.  The remainder is exact, as there is no rounding before it is taken.
  static inline D4 quotient( D4 a, D4 b ) {
    const D4 m = _mm256_set1_pd( -0.0 ), one = _mm256_set1_pd( 1 ), c = as_is( _mm256_andnot_pd( m, a ) );
    D4 q = as_is( _mm256_floor_pd( _mm256_div_pd( c, b ) ) ); const D4 r = as_is( _mm256_fnmadd_pd( q, b, c ) );
    q = _mm256_sub_pd( q, _mm256_and_pd( _mm256_cmp_pd( r, _mm256_setzero_pd(), _CMP_LT_OQ ), one ) );
    q = _mm256_add_pd( q, _mm256_and_pd( _mm256_cmp_pd( r, b, _CMP_GE_OQ ), one ) );
    return _mm256_or_pd( q, _mm256_and_pd( m, a ) );
  }
  // The same for |a|<2^53; b too, or else the result is 0
  static inline sqword quotient( sqword a, sqword b ) {
    const sqword c = a<0 ? -a : a; if( c<b ) return 0;
    sqword q = sqword( double(c)/double(b) ); const sqword r = c-q*b;
    if( r<0 ) q--; else if( r>=b ) q++;
    return a<0 ? -q : q;
  }
#else
  static sqword quotient( sqword a, sqword b ) { return a/b; }
#endif

  int predict( uint i, uint k, int m, const int* D, const int* V, const int* O ) {
    Fit& f = fit[i][k]; uint j,n; sqword e; int s; int fb[NFIT+1];
    static const int L0 = C1_N_fa*QF1*QF1, L1 = C1_N_fb*QF1*QF1;
    fx[0] = m;
    fx[1] = (D[int(k)-64]+V[k])/2;
    fx[2] = O ? O[k] : 0;
    n = nbits64( qword(f.ee) ); n = n>30 ? n-30 : 0;
    // How much of each there is in what was to be predicted; e: what was left per coefficient
#if F_AVX2
    const I8 a = ld( &f.s[0] ), b = ld( &f.s[2] ), x = _mm256_unpacklo_epi64( a, b ), y = _mm256_unpackhi_epi64( a, b );       // xx: 0 2 1, ee; xe: 0 2 1, n
    const D4 p = from64( _mm256_add_epi64( _mm256_blend_epi32( y, x, 0xC0 ), _mm256_setr_epi64x( L0, 0, k ? 0 : L1/2, 0 ) ) );
    const D4 c = quotient( _mm256_mul_pd( p, _mm256_setr_pd( 4096,4096,4096,1 ) ), from64( _mm256_add_epi64( _mm256_blend_epi32( x, y, 0xC0 ), _mm256_setr_epi64x( L0, L1, L1, 1 ) ) ) );
    e = _mm_cvttsd_si64( _mm_unpackhi_pd( _mm256_extractf128_pd( c, 1 ), _mm256_extractf128_pd( c, 1 ) ) )*C1_N_fe;
    const __m128i q = _mm256_cvttpd_epi32( _mm256_max_pd( _mm256_set1_pd( -FB_MAX ), _mm256_min_pd( _mm256_set1_pd( FB_MAX ), c ) ) );
    _mm_storeu_si128( (__m128i*)fb, _mm_shuffle_epi32( q, _MM_SHUFFLE(3,1,2,0) ) );
#else
    e = f.ee/(f.n+1)*C1_N_fe;
    for( j=0; j<NFIT; j++ ) fb[j] = lim_fb( (f.s[j].xe+(j==0 ? L0 : (j==1) && (k==0) ? L1/2 : 0))*4096/(f.s[j].xx+(j ? L1 : L0)) );
#endif
    for( j=1; j<NFIT; j++ ) if( (j>1) || k ) {               // what it explained, against that
      const sqword g = times( fb[j], f.s[j].xe );
      fb[j] = g>e ? fb[j]-int( quotient( fb[j]*(e>>n), (g>>n)+1 ) ) : 0;
    }
    for( s=0,j=0; j<NFIT; j++ ) { fx[j] = lim20( fx[j] ); fs[j] = int( sqword(fx[j])*fb[j]/4096 ); s += fs[j]; }
    return lim20( s );
  }
  void adapt( uint i, uint k, int v ) {
    enum { MOST = 46, MOST_XE = 50 };                        // bits of the sums
    Fit& f = fit[i][k]; uint j; int e = lim20( v );
    for( j=0; j<NFIT; j++ ) {
      sqword &xx = f.s[j].xx, &xe = f.s[j].xe;
      xx += sqword(fx[j])*fx[j]; xe += sqword(fx[j])*e;
      if( (xx>(sqword(1)<<MOST)) || (xe>(sqword(1)<<MOST_XE)) || (xe<-(sqword(1)<<MOST_XE)) ) { xx /= 2; xe /= 2; }
      e = lim20( e-fs[j] );
    }
    f.ee += sqword(e)*e; f.n++;
    if( (f.ee>(sqword(1)<<MOST)) || (f.n>=(1<<C1_N_fn)) ) { f.ee /= 2; f.n /= 2; }
  }
  void next_row( uint i ) {
    int* p;
    p = err[i][0]; err[i][0] = err[i][1]; err[i][1] = p;
    p = dif[i][0]; dif[i][0] = dif[i][1]; dif[i][1] = p;
  }
};
