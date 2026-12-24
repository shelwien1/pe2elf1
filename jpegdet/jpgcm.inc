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
  // As few bytes as tell; the decoder reads zeroes after them.
  void flush( void ) {
    uint n; if( how!=CO_ENC ) return;
    for( n=1; n<4; n++ ) { uint s = 32-n*8, t = ((x1+((1u<<s)-1))>>s)<<s; if( (t>=x1) && (t<=x2) ) { x1 = t; break; } }
    while( x1 ) { o->put( x1>>24 ); x1 <<= 8; }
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
  void update( uint b, uint limit ) {
    int d = int(b ? 65535 : 0)-int(p);
    p = word( int(p) + d*2/int(n*2+3) );
    if( n<limit ) n++;
  }
};

static uint code_prob( Prob& P, uint b, uint limit=30 ) { b = CO.bit( P.p, b ); P.update( b, limit ); return b; }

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
  int  x[N]; uint n, set[SETS]; int out[SETS];
  int* w; uint* cnt; uint total;
  void init( uint _total, const int* w0 ) {
    uint i,j; total=_total;
    w = (int*)malloc( size_t(total)*N*sizeof(int) ); cnt = (uint*)calloc( total, sizeof(uint) );
    if( !w || !cnt ) out_of_memory();
    for( i=0; i<total; i++ ) for( j=0; j<N; j++ ) w[i*N+j] = w0[j];
  }
  void done( void ) { free(w); free(cnt); }
  void start( void ) { n=0; }
  void add( int s ) { x[n++] = s; }
  int  mix( void ) {
    uint i,j; int r=0;
    for( j=0; j<SETS; j++ ) {
      const int* v = w+size_t(set[j])*N; sqword s=0;
      for( i=0; i<n; i++ ) s += sqword(v[i])*x[i];
      s /= 65536; out[j] = int( s<-ST_MAX ? -ST_MAX : s>ST_MAX ? ST_MAX : s );
      r += out[j];
    }
    return r/int(SETS);
  }
  void update( uint b, uint rate0, uint rate1 ) {          // from the first to the second
    uint i,j;
    for( j=0; j<SETS; j++ ) {
      int* v = w+size_t(set[j])*N; int e = int(b<<16)-int(squash(out[j]));
      uint& c = cnt[set[j]]; int r = int( rate1+rate0*16/(c+16) );
      if( c<65535 ) c++;
      for( i=0; i<n; i++ ) v[i] += int( sqword(x[i])*e*r/(1<<22) );
    }
  }
};

// Steps of Map.at: there are only a few different ones, and often a pattern to them.
struct StepModel {
  enum { N = 5, TOP = 24, SIZE = 8192 };
  Prob t[N][SIZE]; Mixer<N,1> M; uint h; Number big;
  void init( void ) {
    uint i,j; static const int w0[N] = { 14000,14000,14000,14000,10000 };
    for( i=0; i<N; i++ ) for( j=0; j<SIZE; j++ ) t[i][j].init();
    M.init( 1, w0 ); M.set[0] = 0; h = 0; big.init();
  }
  void done( void ) { M.done(); }
  uint code( uint v, uint at ) {         // at: where in a pattern that may repeat, 0..15
    uint j,k,b; Prob* q[N];
    const uint c[N] = { 0, h&15, h&255, h&0xFFF, at+16*(h&3) };
    for( j=0; j<TOP; j++ ) {
      M.start();
      for( k=0; k<N; k++ ) {
        q[k] = &t[k][((c[k]*32+j)*0x9E3779B1u)>>19];
        M.add( stretch( q[k]->p )*int(q[k]->n<4 ? q[k]->n : 4)/4 );
      }
      b = CO.bit( squash( M.mix() ), v>j ); M.update( b, 40, 6 );
      for( k=0; k<N; k++ ) q[k]->update( b, 60 );
      if( b==0 ) break;
    }
    if( j==TOP ) j += big.code( v-TOP );
    h = h*4+(j<3 ? j : 3);
    return j;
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
      for( i=0; i<16*4; i++ ) c[i].init( 40000+(i>>2)*1600-(i&3)*4000 );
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

  // len bytes are to come; what may be like them is in a, where they start like it does, and b.
  void init( const byte* a, size_t na, const byte* b, size_t nb, size_t len ) {
    size_t i; static const int w0[NIN] = { 4000,12000,16000,16000,40000,40000,30000 };
    h.init();
    for( tb=12; (tb<22) && ((len>>(tb-4))!=0); tb++ );
    t = (Prob*)malloc( (size_t(ORD)<<tb)*sizeof(Prob) ); if( t==0 ) out_of_memory();
    for( i=0; i<(size_t(ORD)<<tb); i++ ) t[i].init();
    m[0].init( a, na, na ); m[1].init( b, nb, nb ); m[2].init( 0, 0, len );
    M.init( 27, w0 );
  }
  void done( void ) { uint i; h.done(); free(t); for( i=0; i<NM; i++ ) m[i].done(); M.done(); }

  uint code( uint c ) {
    uint i,j,b,c0,k; uint ctx[ORD]; Prob* q[ORD]; int e[NM]; Prob* mp[NM]; uint x[3];
    for( i=0; i<3; i++ ) x[i] = h.n>i ? h.p[h.n-1-i] : 0;
    ctx[0] = 0; ctx[1] = x[0]+1; ctx[2] = ctx[1]+(x[1]+1)*257; ctx[3] = ctx[2]+(x[2]+1)*66049;
    for( j=0; j<NM; j++ ) { e[j] = m[j].expected(); mp[j] = &m[j].prob(); }
    for( c0=1,i=8; i-->0; c0=c0*2+b ) {
      b = (c>>i)&1;
      M.start(); k = 0;
      for( j=0; j<ORD; j++ ) {
        q[j] = t + (size_t(j)<<tb) + (((ctx[j]*0x2F0B4C47u+c0)*0x9E3779B1u)>>(32-tb));
        M.add( stretch( q[j]->p )*int(q[j]->n<4 ? q[j]->n : 4)/4 );
      }
      for( j=0; j<NM; j++ ) {
        if( (e[j]>=0) && ((uint(e[j])|256)>>(i+1)==c0) ) {
          int s = stretch( mp[j]->p );
          M.add( (e[j]>>i)&1 ? s : -s ); k = k*3+1+(m[j].len>=16);
        } else { M.add( 0 ); e[j] = -1; k *= 3; }
      }
      M.set[0] = k;
      int s = M.mix();
      b = CO.bit( squash(s), b );
      M.update( b, 40, 6 );
      for( j=0; j<ORD; j++ ) q[j]->update( b, 60 );
      for( j=0; j<NM; j++ ) if( e[j]>=0 ) mp[j]->update( ((uint(e[j])>>i)&1)==b, 250 );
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
  int l;                                // log2, 16 fraction bits, of 1/QF1
  uint n;                               // how much is known about it: Fisher's information, of 4096
};

struct CoefModel {
  const Frame* F;
  uint  f_fit;                          // fit the prediction to the data on the way
  Width *w; uint nw;
  Prob  *t; uint nt;
  Prob  eq[4][16];                      // all of a block is as predicted
  byte* was[4];                         // it was in the last one of the column
  Mixer<CM_IN,2> M;
  int   lw0[4];                         // the widths to start with
  // For a component: what was missed by, in this row of blocks and the one above
  int*  err[4][2]; int* dif[4][2];      // beyond the rounding; signed
  int*  act[4];                         // the sum for each block, of a band
  int*  keep[4];                        // as dif, of the band
  uint  band;
  enum { NFIT = 3 };
  struct Fit {                          // for each component and frequency
    struct { sqword xx,xe; } s[NFIT];   // sums of products
    sqword ee; uint n;
  } fit[4][64];
  int  fx[NFIT], fb[NFIT]; uint nfx;    // what the prediction is made of now, and how much of each (1<<12)
  // For the decision at hand
  uint  sc[NSC]; uint pr[NSC]; Prob* ct[NCT];

  static const uint TW1 = 2*16*16*16;       // for a kind

  void init( const Frame* _F, uint _band, uint _fit, const int* lw ) {
    uint i,j; int w0[CM_IN];
    F=_F; band=_band; f_fit=_fit;
    nw = NSC*2*16*16*16; w = (Width*)malloc( nw*sizeof(Width) );
    nt = 1<<16; t = (Prob*)malloc( NCT*size_t(nt)*sizeof(Prob) );
    if( !w || !t ) out_of_memory();
    for( i=0; i<4; i++ ) lw0[i] = lw[i];
    for( i=0; i<nw; i++ ) { w[i].l = lw[(i/(TW1/2))&1]+start( i/TW1, i%(TW1/2) ); w[i].n = 0; }
    for( i=0; i<NCT*nt; i++ ) t[i].init();
    for( i=0; i<4; i++ ) for( j=0; j<16; j++ ) eq[i][j].init( i*16000+8000 );
    for( i=0; i<CM_IN; i++ ) w0[i] = i<NSC ? 65536/NSC : 0;
    M.init( 2048, w0 );
    for( i=0; i<F->nc; i++ ) {
      size_t n = (size_t(F->c[i].bw)+2)*64;
      for( j=0; j<2; j++ ) {
        err[i][j] = (int*)calloc( n, sizeof(int) ); dif[i][j] = (int*)calloc( n, sizeof(int) );
        if( !err[i][j] || !dif[i][j] ) out_of_memory();
      }
      was[i] = (byte*)calloc( F->c[i].bw+1, 1 );
      act[i] = (int*)calloc( size_t(F->c[i].bw)*F->c[i].v*band, sizeof(int) );
      keep[i] = f_fit ? (int*)malloc( size_t(F->c[i].bw)*F->c[i].v*band*64*sizeof(int) ) : 0;
      if( (act[i]==0) || (was[i]==0) || (f_fit && !keep[i]) ) out_of_memory();
    }
    memset( fit, 0, sizeof(fit) );
  }
  void done( void ) {
    uint i,j;
    free(w); free(t); M.done();
    for( i=0; i<F->nc; i++ ) { for( j=0; j<2; j++ ) { free(err[i][j]); free(dif[i][j]); } free(act[i]); free(keep[i]); free(was[i]); }
  }

  // What the width for a context is usually, from its component's.
  static int start( uint s, uint c ) {
    static const signed char nb[16] = { -9,-6,-1,3,6,12,19,26,34,43,48,54,60,66,72,78 },      // of 1/12
                             in[16] = { -12,-7,-2,2,7,12,19,25,31,37,43,49,55,61,67,73 },
                             pr[16] = { -6,-6,-7,-7,-6,-3,0,4,9,16,24,32,40,48,56,64 };
    int l=0;
    switch( s ) {
    case 0: l = c==0 ? 12 : 0; break;
    case 1: l = nb[c&15]; break;
    case 2: l = in[c&15]; break;
    case 3: l = pr[c&15]; break;
    case 4: l = (nb[c>>8]*8+in[(c>>4)&15]*8+pr[c&15]*3)/16; break;
    case 5: l = nb[(c>>4)&15]*14/16; break;
    }
    return l*65536/12;
  }

  static uint tail( int x, uint q, int l ) {                 // x: 1/QF1 of a step, >=0
    int sh; qword y;
    if( x<=0 ) return tl_tab[0];
    l = shr( l, 8 ); sh = 10+shr( l, 8 );
    y = (qword(uint(x))*q*ex_tab[l&255])>>sh;
    return tl_tab[y<TL_MAX ? uint(y) : uint(TL_MAX)];
  }

  // One decision: probabilities pr[] (of 65536) of the widths, and ct[].
  uint decide( uint b, uint s0, uint s1, uint c_limit ) {
    uint j; int s;
    M.start();
    for( j=0; j<NSC; j++ ) M.add( stretch( pr[j] ) );
    for( j=0; j<NCT; j++ ) M.add( stretch( ct[j]->p )*int(ct[j]->n<8 ? ct[j]->n : 8)/8 );
    M.add( 256 );
    M.set[0] = s0; M.set[1] = 1024+s1;
    s = M.mix();
    b = CO.bit( squash(s), b );
    M.update( b, 1000, 60 );
    for( j=0; j<NCT; j++ ) ct[j]->update( b, c_limit );
    return b;
  }
  // Towards what would have made b likelier: the gradient by the log of the width,
  // over the sum of the information that there was.
  void learn( uint b ) {
    uint j;
    for( j=0; j<NSC; j++ ) {
      Width& W = w[sc[j]]; uint g = gr_tab[pr[j]>>4];        // the probability is about e^(-x/width)
      int d = int(b<<16)-int(pr[j]);
      uint I = uint( ((qword(pr[j])*g>>12)*(qword(65536-pr[j])*g>>12))>>20 );
      sqword l = W.l + (sqword(d)*g>>4)*369/int(256*(W.n/16+I/16+751));
      W.l = int( l<LW_MIN ? LW_MIN : l>LW_MAX ? LW_MAX : l );
      W.n += I; if( W.n>60*4096 ) W.n = 60*4096;
    }
  }
  static uint lim16( qword p ) { return p<1 ? 1 : p>65535 ? 65535 : uint(p); }

  static uint band_of( uint k ) {                            // of a natural index: 0..15
    static const byte t[15] = { 0,1,2,3,4,5,6,7,8,9,10,11,11,12,12 };
    return t[(k&7)+(k>>3)];
  }

  // The coefficient that is near m (1/QF1 steps).
  int coef( int v, int m, uint cc, uint k, uint q, uint a_nb, uint a_in, uint a_pr, uint a_lu ) {
    uint j,b,up,bd = band_of(k), d,lo,hi,mid,s,dq; int R,x,u; uint T1[NSC],T2[NSC],T3[NSC];
    R = shr( m+QF1/2, QF ); x = m-R*QF1;                     // -QF1/2..QF1/2-1
    sc[0] = k;
    sc[1] = TW1  +bd*16+a_nb;
    sc[2] = TW1*2+bd*16+a_in;
    sc[3] = TW1*3+bd*16+a_pr;
    sc[4] = TW1*4+(a_nb*16+a_in)*16+a_pr;
    sc[5] = TW1*5+(a_lu*16+a_nb)*16+(bd>>1);
    for( j=0; j<NSC; j++ ) sc[j] += cc*(TW1/2);
    for( j=0,u=0; j<NSC; j++ ) {
      Width& W = w[sc[j]];
      T1[j] = tail( QF1/2-x, q, W.l ); T2[j] = tail( QF1/2+x, q, W.l );
      pr[j] = lim16( (qword(T1[j])+T2[j])>>14 );
      u += W.l>>8;
    }
    // The width in steps, for contexts
    u = u/int(NSC)-int(nbits(q))*256; s = uint( u<-1024 ? 0 : u>=2816 ? 15 : (u+1024)/256 );
    d = uint( QF1/2-absi(x) ); dq = d<2 ? d : 1+nbits(d);    // to where it rounds the other way: 0..8
    ct[0] = t+(cc*64+k)*4+uint( absi(R)<3 ? absi(R) : 3 );
    ct[1] = t+nt+(cc*16+dq)*16+s;
    ct[2] = t+nt*2+((cc*16+a_nb)*16+a_in)*2+(R!=0);
    ct[3] = t+nt*3+((cc*16+a_pr)*16+a_nb)*16+bd;
    b = decide( v!=R, (cc*16+bd), s*16+dq, 120 );
    learn( b );
    if( b==0 ) return R;
    // Which side
    for( j=0; j<NSC; j++ ) pr[j] = lim16( (qword(T1[j])<<16)/(qword(T1[j])+T2[j]) );
    mid = 16384+(R>0 ? 1 : R<0 ? 2 : 0)*2048;
    ct[0] = t+mid+cc*64+k;
    ct[1] = t+nt+mid+((x+QF1/2)>>3)*16+s;
    ct[2] = t+nt*2+mid+cc*16+bd;
    ct[3] = t+nt*3+mid+a_nb;
    up = decide( v>R, 64+(cc*3+(R>0 ? 1 : R<0 ? 2 : 0)), 256+((uint(x+QF1/2)>>3)*16+s), 120 );
    if( !up ) memcpy( T1, T2, sizeof(T1) );
    if( !up ) x = -x;
    // How far: more than d?
    d = v==R ? 1 : uint( absi(v-R) );
    for( lo=1,s=0;; s++ ) {
      hi = lo<4 ? lo+1 : lo+(1u<<(nbits(lo)-2));             // 1 2 3 4 5.. 8 10 12.. 
      for( j=0; j<NSC; j++ ) {
        T2[j] = tail( int(hi)*QF1-QF1/2-x, q, w[sc[j]].l );
        pr[j] = lim16( (qword(T2[j])<<16)/T1[j] );
      }
      uint z = s<15 ? s : 15;
      ct[0] = t+32768+(z*2+cc)*64+k;
      ct[1] = t+nt+32768+(z*16+a_nb)*16+a_in;
      ct[2] = t+nt*2+32768+(z*16+a_pr)*2+cc;
      ct[3] = t+nt*3+32768+(z*3+(R>0 ? 1 : R<0 ? 2 : 0))*2+up;
      b = decide( d>=hi, 96+z*2+cc, 512+(z*16+a_nb), 60 );
      learn( b );
      if( b==0 ) break;
      memcpy( T1, T2, sizeof(T1) ); lo = hi;
      if( lo>=(1u<<17) ) break;                              // of no sound file
    }
    // Where between lo and hi
    while( hi-lo>1 ) {
      mid = (lo+hi)/2;
      for( j=0,b=0; j<1; j++ ) {
        T3[j] = tail( int(mid)*QF1-QF1/2-x, q, w[sc[j]].l );
        b = T1[j]>T2[j] ? lim16( (qword(T3[j]-T2[j])<<16)/(T1[j]-T2[j]) ) : 32768;
      }
      if( CO.bit( b, d>=mid ) ) { lo = mid; T1[0] = T3[0]; } else { hi = mid; T2[0] = T3[0]; }
    }
    return up ? R+int(lo) : R-int(lo);
  }

  // The middle of what was cut off to this
  static int widen( int r ) { return r*2+(r>0)-(r<0); }

  static uint bucket( uint x ) { uint n = nbits(x); return n<15 ? n : 15; }

  // Block x,y (y of the band) of component i: its coefficients and prediction.
  void block( uint i, uint x, uint y, short* p, const int* r, uint n_coef ) {
    const Comp& C = F->c[i]; uint k,z,cc = i>0, bw = C.bw, in = 0, tot = 0, lu = 0, a_nb,a_pr; int v,m,e;
    int *E = err[i][0]+(size_t(x)+1)*64, *U = err[i][1]+(size_t(x)+1)*64;
    int *D = dif[i][0]+(size_t(x)+1)*64, *V = dif[i][1]+(size_t(x)+1)*64;
    // What the component of the same size before was off by here
    const int* O = i && (F->c[i].h==F->c[i-1].h) && (F->c[i].v==F->c[i-1].v) ? keep[i-1]+(size_t(y)*bw+x)*64 : 0;
    if( cc ) {                                               // what the first component was like here
      const Comp& Y = F->c[0]; uint yx = x*Y.h/C.h, yy = y*Y.v/C.v, n;
      lu = uint(act[0][size_t(yy)*Y.bw+yx]);
      n = (yy+1<Y.v*band) && (Y.v>C.v) ? yy+1 : yy;
      lu += uint(act[0][size_t(n)*Y.bw+(yx+1<Y.bw ? yx+1 : yx)]);
      if( i>1 ) lu += 2*uint(act[i-1][size_t(y)*bw+x]);
      lu = bucket( lu/8 );
    } else lu = bucket( uint(U[0]+U[1]+U[8]+E[-64]+E[-63]+E[-56]) );
    if( !f_fit ) {                                           // may be exact
      uint near = QF1, same = 1; short w[64];
      for( z=0; z<n_coef; z++ ) {
        k = zz_nat[z]; m = widen( r[k] );
        v = shr( m+QF1/2, QF ); w[k] = short(v); m = QF1/2-absi( m-v*QF1 );
        if( uint(m)<near ) near = uint(m);
        same &= p[k]==v;
      }
      byte* e = was[i]+x+1;
      same = code_prob( eq[e[-1]+2*e[0]][nbits(near)], same, 1000 );
      e[0] = byte(same);
      if( same ) {
        for( z=0; z<n_coef; z++ ) { k = zz_nat[z]; p[k] = w[k]; }
        for( z=0; z<64; z++ ) E[z] = 0;
        act[i][size_t(y)*bw+x] = 0;
        return;
      }
    }
    for( z=0; z<n_coef; z++ ) {
      k = zz_nat[z];
      uint q = C.q[k] ? C.q[k] : 1;
      a_nb = uint( E[int(k)-64]*2+U[k]*2+U[int(k)-64]+U[k+64] );
      if( k&7 )     a_nb += uint( E[int(k)-1]*2+U[k-1]+E[int(k)-65] );
      if( k>>3 )    a_nb += uint( E[int(k)-8]*2+U[k-8]+E[int(k)-72] );
      if( (k&7)<7 ) a_nb += uint( U[k+1]+E[int(k)-63] );
      if( k<56 )    a_nb += uint( U[k+8]+E[int(k)-56] );
      // What the prediction is like around it
      a_pr = uint(absi(r[k]))*2*q;
      if( k&7 )     a_pr += uint(absi(r[k-1]))*C.q[k-1];
      if( k>>3 )    a_pr += uint(absi(r[k-8]))*C.q[k-8];
      if( (k&7)<7 ) a_pr += uint(absi(r[k+1]))*C.q[k+1];
      if( k<56 )    a_pr += uint(absi(r[k+8]))*C.q[k+8];
      m = widen( r[k] );
      if( f_fit ) m = predict( i, k, m, D, V, O );
      v = coef( p[k], m, cc, k, q, bucket( a_nb/16 ), bucket( in/4 ), bucket( a_pr/64 ), lu );
      p[k] = short(v);
      e = v*QF1-m;
      if( f_fit ) { adapt( i, k, v*QF1 ); D[k] = e; }
      e = absi(e)-QF1/2; if( e<0 ) e = 0;
      e = int( sqword(e)*q/16 ); if( e>65535 ) e = 65535;
      E[k] = e; in = in-in/4+uint(e); tot += uint(e);
    }
    for( ; z<64; z++ ) E[zz_nat[z]] = D[zz_nat[z]] = 0;
    if( f_fit ) memcpy( keep[i]+(size_t(y)*bw+x)*64, D, 64*sizeof(int) );
    act[i][size_t(y)*bw+x] = int(tot/16);
  }

  // The prediction, corrected by what has been so far.  Each of the things that may
  // tell something gets its part of what those before it left over: linear regression,
  // but one at a time, and only as far as it is not likely to be chance.
  static int lim20( int x ) { return x<-(1<<20) ? -(1<<20) : x>(1<<20) ? 1<<20 : x; }
  static uint nbits64( qword x ) { return x>>32 ? 32+nbits(uint(x>>32)) : nbits(uint(x)); }

  int predict( uint i, uint k, int m, const int* D, const int* V, const int* O ) {
    Fit& f = fit[i][k]; uint j,n; sqword l,a; int s;
    fx[0] = m;
    fx[1] = (D[int(k)-64]+V[k])/2;
    fx[2] = O ? O[k] : 0;
    nfx = NFIT;
    n = nbits64( qword(f.ee) ); n = n>30 ? n-30 : 0;
    for( s=0,j=0; j<nfx; j++ ) {
      fx[j] = lim20( fx[j] );
      if( j==0 ) {
        l = sqword(64)*QF1*QF1; fb[0] = int( (f.s[0].xe+l)*4096/(f.s[0].xx+l) );
      } else {
        l = sqword(1000)*QF1*QF1; a = f.s[j].xe; if( (j==1) && (k==0) ) a += l/2;
        a = a*4096/(f.s[j].xx+l);
        // What it explained, against what was left per coefficient
        sqword g = a*f.s[j].xe/4096, e = f.ee/(f.n+1)*4;
        if( (j>1) || k ) a = g>e ? a-a*(e>>n)/((g>>n)+1) : 0;
        fb[j] = int(a);
      }
      s += int( sqword(fx[j])*fb[j]/4096 );
    }
    return lim20( s );
  }
  void adapt( uint i, uint k, int v ) {
    Fit& f = fit[i][k]; uint j; int e = lim20( v );
    for( j=0; j<nfx; j++ ) {
      f.s[j].xx += sqword(fx[j])*fx[j]; f.s[j].xe += sqword(fx[j])*e;
      if( f.s[j].xx>(sqword(1)<<46) ) { f.s[j].xx /= 2; f.s[j].xe /= 2; }
      e = lim20( e-int( sqword(fx[j])*fb[j]/4096 ) );
    }
    f.ee += sqword(e)*e; f.n++;
    if( (f.ee>(sqword(1)<<46)) || (f.n>=(1u<<14)) ) { f.ee /= 2; f.n /= 2; }
  }
  void next_row( uint i ) {
    int* p;
    p = err[i][0]; err[i][0] = err[i][1]; err[i][1] = p;
    p = dif[i][0]; dif[i][0] = dif[i][1]; dif[i][1] = p;
  }
};
