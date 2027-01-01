// The part of jpegdiff where its time goes: everything but files and options.
//
// It is compiled twice, each in a namespace of its own: for any x86-64 as it is, and
// with F_AVX2 for what there is since Haswell.  Both come to the same values for all
// that a .dif depends on.

#include "jpgsimd.inc"
#include "jpgpix.inc"
#include "jpgcm.inc"
#include "jpgcm2.inc"

//=============================================================================
// The prediction's parameters, and the coefficients.
//=============================================================================

struct Params {
  Pipe M;
  uint f_fit;                           // 1: fit the prediction to the data on the way; 2: CoefModel2
  uint f_pad;                           // blocks beyond the edge are as libjpeg makes them
  uint lw[2];                           // widths to start with: LW_BASE+this*LW_STEP
  const byte* own;                      // for each MCU: 1 if there is nothing like it in A; 0 pointer: there is for all
};
// What a Params only points to, for the decoder
struct Parts {
  Map map; Warp warp; Tint tint; byte* own;
  void init( void ) { map.init(); warp.init(); tint.init(); own = 0; }
  void done( void ) { map.done(); warp.done(); tint.done(); free(own); init(); }
};

static Number NUM;                      // small numbers in the header

static uint code_num( uint v ) { return NUM.code( v ); }
static int  code_int( int v ) { uint u = code_num( v<0 ? uint(-v)*2-1 : uint(v)*2 ) & 0x3FFFFFFF; return u&1 ? -int((u+1)/2) : int(u/2); }

static void default_box( const Frame& A, const Frame& B, Pipe& M ) {
  uint w,h;
  Predictor::source_size( A, M, w, h );
  M.box[0] = M.box[1] = 0; M.box[2] = int(w*FX); M.box[3] = int(h*FX);
  if( M.mode==PIX_COEF ) { M.box[2] = int(B.w*FX); M.box[3] = int(B.h*FX); }
  M.dst[0] = M.dst[1] = 0; M.dst[2] = int(B.w); M.dst[3] = int(B.h);
}

// m.at[a]; size pixels are there.
static uint code_steps( Map& m, uint a, uint size ) {
  static StepModel S; uint j,k,ok=1; int e, v=0, u=0; int n[256];
  if( m.even[a] ) {
    const uint d = m.pitch[a]>0 ? uint( (qword(size)<<32)/m.n[a]/uint(m.pitch[a]) ) : 0;
    m.num[a] = (d+uint(code_int( int(m.num[a]-d) )))&0xFFFFFFF; m.phase[a] = code_num( m.phase[a] )&255;
  } else {                                                   // the usual step
    bzero( n );
    for( j=1; j<m.n[a]; j++ ) n[uint(m.at[a][j]-m.at[a][j-1])&255]++;
    for( j=1; j<256; j++ ) if( n[j]>n[u] ) u = int(j);
    u = int( code_num( uint(u) )&255 );
  }
  S.init(); m.at[a][0] = 0;
  for( j=1; j<m.n[a]; j++ ) {
    const int p = m.even[a] ? m.evenly( a, j ) : v+u;        // to be expected
    e = m.at[a][j]-p;
    k = S.code( e<=0 ? uint(-e)*2 : uint(e)*2-1, m.even[a] ? uint( (qword(m.num[a])*j+m.phase[a]*256)>>12 )&15 : j&15 )&0xFFFF; e = k&1 ? int(k/2)+1 : -int(k/2);
    v = p+e; if( (v<0) || (v>(1<<24)) ) { ok = 0; break; }
    m.at[a][j] = v;
  }
  S.done();
  return ok;
}

// 0 if there is no such thing.
static uint code_map( Map& m, uint chroma, const Frame& A, const Pipe& M ) {
  uint i,j,k,x,sz[2]; int v; static Number K;
  Predictor::source_size( A, M, sz[0], sz[1] );
  x = code_num( m.line[0]|(m.line[1]<<1)|(m.own<<2)|(m.same<<3)|(m.even[0]<<4)|(m.even[1]<<5) );
  m.line[0] = x&1; m.line[1] = (x>>1)&1; m.own = (x>>2)&1&chroma; m.same = (x>>3)&1; m.even[0] = (x>>4)&1; m.even[1] = (x>>5)&1;
  K.init();
  for( i=0; i<2; i++ ) {
    const int d = m.line[i] ? int( (qword(sz[i])<<MPB)/m.n[i] ) : 0;
    m.pitch[i] = int( uint(d)+uint(code_int( m.pitch[i]-d )) ); m.from[i] = code_int( m.from[i] );
    if( m.line[i] ) { for( j=0; j<m.n[i]; j++ ) m.at[i][j] = int(j); continue; }
    if( code_steps( m, i, sz[i] )==0 ) return 0;
  }
  for( i=0; i<=m.own; i++ ) for( j=0; j<2; j++ ) {
    if( j && m.same ) { m.dist[i][1] = m.dist[i][0]; memcpy( m.k[i][1], m.k[i][0], sizeof(m.k[i][1]) ); continue; }
    m.dist[i][j] = code_num( m.dist[i][j] );
    for( k=0; k<KN; k++ ) {
      v = m.k[i][j][k]; x = K.code( v<0 ? uint(-v)*2-1 : uint(v)*2 ); if( x>8192 ) return 0;
      m.k[i][j][k] = x&1 ? -int((x+1)/2) : int(x/2);
    }
  }
  return 1;
}

// Displacements change little from one point to the next.  0 if there is no such thing.
static uint code_warp( Warp& W, const Frame& B ) {
  enum { TOP = 12 }; static Number big; uint a,i,j,k; int e,p; sqword v;
  W.step = code_num( (W.step>>WSB)-1 ); if( W.step>=(65536>>WSB) ) return 0;
  W.step = (W.step+1)<<WSB;
  if( CO.how==CO_DEC ) W.size( B.w, B.h, W.step );
  const uint nx = W.nx, ny = W.ny; int* r = (int*)calloc( nx+1, sizeof(int) ); if( r==0 ) out_of_memory();            // what the row above was more than expected
  big.init(); HDT.HD_Init(); clear( HDT.HD_WARP, HD_wx_Volume*TOP );
  for( a=0; a<2; a++ ) {
    int* q = W.v+size_t(a)*W.n(); memset( r, 0, (nx+1)*sizeof(int) );
    for( j=0; j<ny; j++ ) for( i=0; i<nx; i++,q++ ) {
      const int l = i ? q[-1] : 0, u = j ? q[-int(nx)] : 0, d = i && j ? q[-int(nx)-1] : 0, lo = l<u ? l : u, hi = l<u ? u : l;
      p = i==0 ? u : j==0 ? l : d>=hi ? lo : d<=lo ? hi : l+u-d;
      k = i ? r[i-1] : r[0]; Prob* const t = HDT.HD_WARP+HD_warp_set( int(k)+r[i], int(a), i==0 || j==0 )*TOP;
      e = int(q[0])-p; const uint m = uint(absi( e ));
      for( k=0; k<TOP; k++ ) if( code_prob( t[k], m>k, HD_N_lw )==0 ) break;
      if( k==TOP ) k += big.code( m-TOP );
      if( k>(WV_MAX*2) ) { free(r); HDT.HD_Quit(); return 0; }
      e = int(k); if( k && CO.bit( 32768, q[0]<p ) ) e = -e;
      v = p+e; if( (v<-WV_MAX) || (v>WV_MAX) ) { free(r); HDT.HD_Quit(); return 0; }
      q[0] = int(v); r[i] = int(k);
    }
  }
  free(r); HDT.HD_Quit();
  return 1;
}

// What a Tint has at its points, given which are needed.  With d, 4 for each, that is what it
// should be; T.v is what comes of it then, as dead: how much of a unit is not worth it.
static uint code_points( Tint& T, uint f_ycck, const double* d=0, double dead=0.5 ) {
  static TintModel K; uint i,j,c,ok=1; int o[4];
  int* D = (int*)malloc( size_t(T.size)*4*sizeof(int) ); int* a = (int*)calloc( size_t(T.size)*4, sizeof(int) ); if( !D || !a ) out_of_memory();         // how far from the usual; how far from what was expected
  K.init();
  for( i=0; ok && (i<T.size); i++ ) {
    const Tint::Point& p = T.pt[i]; const size_t at = size_t(p.at)*4; const uint e = T.unit( p.at ), f_need = T.u[p.at]>0; uint near[4],same=0; int way[4],was=0;
    T.usual( p.at, f_ycck, o ); memset( near, 0, sizeof(near) ); memset( way, 0, sizeof(way) );
    if( f_need ) for( j=0; j<T.ni; j++ ) {                   // the points of this kind that are before it
      const uint n = 2u<<p.t, x = p.at/T.step[j]%((1u<<T.lev)+1), z = p.d ? n : 1u<<T.lev; if( x<z ) continue;
      for( c=0; c<T.no; c++ ) { const int v = a[at-size_t(z*T.step[j])*4+c]; near[c] += uint(absi( v )); way[c] += v; }
    }
    for( c=0; c<T.no; c++ ) {
      const int x = o[c]+(p.d ? Tint::between( D, p, c ) : 0); int k = 0;
      if( f_need ) {
        if( CO.how!=CO_DEC ) {
          if( d ) { const double r = (d[at+c]-x)/(1<<e); k = int( fabs( r )+dead ); if( r<0 ) k = -k; }
          else k = shr( T.v[at+c]-x, e );
        }
        const int u0 = p.d ? a[at-size_t(p.d)*4+c] : 0, u1 = p.d ? a[at+size_t(p.d)*4+c] : 0, to[3] = { way[c], u0+u1, was };
        k = K.code( k, c, T.lev-p.t, (near[c]*2)>>e, uint(absi( u0 )+absi( u1 ))>>e, (same*2)>>e, nbits( T.u[p.at] ), to );
      }
      sqword y = x+sqword(k)*(1<<e); if( (y>TN_MAX) || (y<-TN_MAX) ) { if( f_need && !d ) { ok = 0; break; } y = y<0 ? -TN_MAX : TN_MAX; }
      if( f_need ) { was = a[at+c] = k*(1<<e); same += uint(absi( was )); }
      T.v[at+c] = short(y); D[at+c] = int(y)-o[c];
    }
  }
  K.done(); free(D); free(a);
  return ok;
}
// 0 if there is no such thing.
static uint code_tint( Tint& T, const Frame& A, const Frame& B, const Pipe& M ) {
  const uint lev = code_num( T.lev ), base = Sources::up( A, B ) ? code_num( T.base ) : 0, fine = code_num( T.fine );
  if( CO.how==CO_DEC ) {
    if( (lev>Tint::most( A.nc )) || (base>=BL_ALL) || (fine>31) ) return 0;
    Sources S; Predictor R; S.init( &A, &B ); R.init( &A, &B, 1, &S );
    T.make( A.nc, B.nc, lev ); T.base = base; T.fine = fine; R.census( M, T );
    R.done(); S.done();
  }
  return code_points( T, B.f_ycck );
}

// Which MCUs are not like A: often those around one are the same.
static void code_own( byte* v, uint w, uint h ) {
  uint x,y; HDT.HD_Init(); clear( HDT.HD_OWN, HD_ow_Volume );
  for( y=0; y<h; y++ ) for( x=0; x<w; x++,v++ ) {            // 2: beyond the edge
    const uint c = HD_own_set( x ? v[-1] : 2, y ? v[-int(w)] : 2, x && y ? v[-int(w)-1] : 2, y && (x+1<w) ? v[1-int(w)] : 2 );
    v[0] = byte( code_prob( HDT.HD_OWN[c], v[0], HD_N_lo ) );
  }
  HDT.HD_Quit();
}

// 0 if there is no such thing.  What P points to is put in S when decoding.
static uint code_params( Params& P, const Frame& A, const Frame& B, Parts* S=0 ) {
  Pipe& M = P.M; Pipe D; uint i,x,f,f_tilt=0,f_warp=M.warp!=0,f_tint=M.tint ? 1+M.early : 0; Map* map; Warp* warp;
  M.mode = code_num( M.mode );
  P.f_pad = code_num( P.f_pad );
  for( i=0; i<2; i++ ) P.lw[i] = uint( LW_DEF+code_int( int(P.lw[i])-LW_DEF ) )&63;
  P.f_fit = code_num( P.f_fit ); if( P.f_fit>2 ) return 0;
  if( M.mode==PIX_NONE ) return 1;
  x = M.turn|(uint(P.own!=0)<<3); x = code_num( x ); M.turn = x&7;
  if( x>>4 ) return 0;
  if( x&8 ) {
    if( CO.how==CO_DEC ) { S->own = (byte*)calloc( B.mcux, B.mcuy ); if( S->own==0 ) out_of_memory(); P.own = S->own; }
    code_own( (byte*)P.own, B.mcux, B.mcuy );                // (else it stays as it is)
  }
  if( M.mode==PIX_PIXEL ) {
    x = M.shrink|(M.simple<<2)|(M.planar<<3)|(M.fine<<4)|(M.thumb<<6)|(M.cosited<<8)|(M.dct<<10)|(M.bgr<<12)|(M.clip<<13)|(uint(M.tilt[0] || M.tilt[1])<<14)|(f_warp<<15)|(f_tint<<16);
    x = code_num( x ); f_tint = x>>16; if( f_tint>2 ) return 0;
    M.shrink = x&3; M.simple = (x>>2)&1; M.planar = (x>>3)&1; M.fine = (x>>4)&3; M.thumb = (x>>6)&3; M.cosited = (x>>8)&3; M.dct = (x>>10)&3; M.bgr = (x>>12)&1; M.clip = (x>>13)&1; f_tilt = (x>>14)&1; f_warp = (x>>15)&1;
    M.filter = code_num( M.filter );
  }
  M.neg = (M.mode==PIX_PIXEL) && Sources::negs( A, B ) ? code_num( M.neg ) : 0;
  M.black = ((M.mode==PIX_PIXEL) || (M.mode==PIX_FREE)) && Sources::up( A, B ) ? code_num( M.black ) : 0;
  if( M.mode==PIX_FREE ) { x = code_num( M.shrink|(uint(M.tilt[0] || M.tilt[1])<<2)|(f_warp<<3)|(uint(f_tint!=0)<<4) ); M.shrink = x&3; f_tilt = (x>>2)&1; f_warp = (x>>3)&1; f_tint = x&16 ? 2 : 0; M.planar = 1; }
  for( i=0; i<2; i++ ) M.tilt[i] = f_tilt ? code_int( M.tilt[i] ) : 0;
  if( (M.mode>PIX_FREE) || (M.turn>7) || (A.f_ok==0) ) return 0;
  D = M; default_box( A, B, D );
  f = (memcmp( D.box, M.box, sizeof(D.box) )!=0)+2*(memcmp( D.dst, M.dst, sizeof(D.dst) )!=0);
  f = code_num( f );
  if( f&1 ) {                                                // whole pixels, often
    for( x=0; (x<FXB) && (((M.box[0]|M.box[1]|M.box[2]|M.box[3])>>x&1)==0); x++ );
    x = FXB-code_num( FXB-x ); if( x>FXB ) x = 0;
    for( i=0; i<4; i++ ) M.box[i] = int( uint(D.box[i])+(uint(code_int( shr( M.box[i]-D.box[i], x ) ))<<x) );
  } else memcpy( M.box, D.box, sizeof(M.box) );
  for( i=0; i<4; i++ ) M.dst[i] = f&2 ? D.dst[i]+code_int( M.dst[i]-D.dst[i] ) : D.dst[i];
  if( CO.how==CO_DEC ) { M.tint = f_tint ? &S->tint : 0; M.tint_id = f_tint>0; M.early = f_tint>1; }
  if( Predictor::valid( A, B, M )==0 ) return 0;
  if( f_warp && (M.mode!=PIX_COEF) ) {
    if( CO.how==CO_DEC ) { M.warp = &S->warp; M.warp_id = 1; }
    warp = (Warp*)M.warp;                                    // (what is coded is what is there)
    if( (code_warp( *warp, B )==0) || (Predictor::valid_warp( B, *warp )==0) ) return 0;
  }
  if( M.mode!=PIX_FREE ) return f_tint==0 || code_tint( *(Tint*)M.tint, A, B, M );
  if( CO.how==CO_DEC ) { map = &S->map; map->size( uint(M.dst[2]-M.dst[0]), uint(M.dst[3]-M.dst[1]) ); M.map = map; }
  else map = (Map*)M.map;                                    // (what is coded is what is there)
  return code_map( *map, B.nc>1, A, M ) && Predictor::valid_map( B, M ) && (f_tint==0 || code_tint( *(Tint*)M.tint, A, B, M ));
}

// Where blocks are needed for whole MCUs only libjpeg repeats the DC of the block
// before, in the order of the file.  This is where that is; 0 if x,y is no such block.
static const short* pad_source( const Comp& C, uint x, uint y ) {
  if( (x<C.w8) && (y<C.h8) ) return 0;
  if( y>=C.h8 ) { y--; x = x-x%C.h+C.h-1; } else x--;
  return C.p+(size_t(y)*C.bw+x)*64;
}
static uint pad_regular( const Frame& B ) {
  uint i,x,y,k; const short *s,*p;
  for( i=0; i<B.nc; i++ ) {
    const Comp& C = B.c[i];
    for( y=0; y<C.bh; y++ ) for( x=y<C.h8 ? C.w8 : 0; x<C.bw; x++ ) {
      if( C.cov[size_t(y)*C.bw+x]==0 ) continue;
      s = pad_source( C, x, y ); p = C.p+(size_t(y)*C.bw+x)*64;
      if( p[0]!=s[0] ) return 0;
      for( k=1; k<64; k++ ) if( p[k] ) return 0;
    }
  }
  return 1;
}

enum { BAND = 16 };                     // MCU rows at a time

// What each MCU takes, in bits, by either model
struct Costs {
  float *a,*b; uint n;
  void init( uint _n ) { n=_n; a = (float*)calloc( size_t(n)*2, sizeof(float) ); b = a+n; if( a==0 ) out_of_memory(); }
  void done( void ) { free(a); }
};

// Which are at most n from one that is set
static byte* widened( const byte* v, uint w, uint h, uint n ) {
  byte* o = (byte*)calloc( w, h ); uint x,y,c; if( o==0 ) out_of_memory();
  for( y=0; y<h; y++ ) {
    byte* q = o+size_t(y)*w;
    for( c=0,x=0; x<w; x++ ) { if( v[size_t(y)*w+x] ) c = n+1; q[x] = c>0; c -= c>0; }
    for( c=0,x=w; x-->0; )   { if( v[size_t(y)*w+x] ) c = n+1; q[x] |= c>0; c -= c>0; }
  }
  uint* a = (uint*)calloc( w, sizeof(uint) ); if( a==0 ) out_of_memory();
  #define ROW { byte* q = o+size_t(y)*w; for( x=0; x<w; x++ ) { if( q[x]&1 ) a[x] = n+1; if( a[x] ) { q[x] |= 2; a[x]--; } } }
  for( y=0; y<h; y++ ) ROW
  memset( a, 0, w*sizeof(uint) );
  for( y=h; y-->0; ) ROW
  #undef ROW
  free(a);
  return o;
}

// The coefficients of B: encodes, decodes or counts, as CO does.  Of the MCU rows
// from m0 on, up to n.  With D they are not coded, but D has their differences to what
// is predicted, D1 the same sorted, see differ(); to decode only one of these is there.
// Returns which are good.
//
// What is not like A (P.own) has a model of its own, for which there is no prediction.
// To learn it also gets some thousand other blocks, and those that are near to what it is
// for.  The first model does not get to see any of the second.  With E what each MCU
// would take by either is found out; the second does not know of all, that is 0 then.
// goes_on: 1 if the models have learned from the call before this, 2 if they are for the next.
static uint code_coefs( Sources& A, Frame& B, const Params& P, uint m0, uint n, uint comps=15, Frame* D=0, Frame* D1=0, Costs* E=0, uint goes_on=0 ) {
  static CoefModel C; static CoefModel2 C2,O; Predictor R; uint i,j,m,x,y,b,band,ok=3; const uint f_new = (P.f_fit>1) && !D && !D1; int lw[4]; int zero[64]; Comp* c;
  if( n>B.mcuy-m0 ) n = B.mcuy-m0;
  band = n<BAND ? n : uint(BAND);
  bzero( zero );
  R.init( A.A, &B, band, &A );
  for( i=0; i<2; i++ ) lw[i] = LW_BASE+int(P.lw[i])*LW_STEP;
  for( i=0; i<2; i++ ) if( lw[i]>LW_MAX ) lw[i] = LW_MAX;
  if( goes_on&1 ) ; else if( f_new ) C2.init( &B, band ); else C.init( &B, band, P.f_fit, lw );
  enum { OWN_FIRST = 12000, OWN_NEAR = 4 };
  const uint f_own = P.own && !D && !D1; byte* shown = 0;    // the MCUs that it learns from
  if( f_own ) {
    if( (goes_on&1)==0 ) O.init( &B, band ); shown = widened( P.own, B.mcux, B.mcuy, OWN_NEAR );
    for( x=0,i=0; i<B.nc; i++ ) x += B.c[i].h*B.c[i].v;
    for( x=OWN_FIRST/x,j=m0*B.mcux; x && (j<(m0+n)*B.mcux); j++ ) if( P.own[j]==0 ) { shown[j] = 1; x--; }
  }
  for( m=m0; m<m0+n; m+=b ) {
    if( (CO.how==CO_DEC) && CO.over() ) break;               // damaged
    b = m0+n-m<band ? m0+n-m : band;
    R.run( P.M, m, comps );
    for( i=0; i<B.nc; i++ ) {
      if( ((comps>>i)&1)==0 ) continue;
      c = &B.c[i];
      for( y=0; y<b*c->v; y++ ) {
        for( x=0; x<c->bw; x++ ) {
          j = y+m*c->v;
          if( c->cov[size_t(j)*c->bw+x]==0 ) continue;
          if( P.f_pad ) {
            const short* s = pad_source( *c, x, j );
            if( s ) { if( (CO.how==CO_DEC) && !D && !D1 ) c->p[(size_t(j)*c->bw+x)*64] = s[0]; continue; }
          }
          const size_t at = (size_t(j)*c->bw+x)*64; const int* r = R.ok[i] ? R.block( i, x, j ) : zero; const uint k = c->cov[at/64]&2 ? 64 : 1;
          const uint mcu = j/c->v*B.mcux+x/c->h, own = P.own ? P.own[mcu] : 0; short* p = c->p+at;
          if( (D || D1) && own ) {
            if( D ) ok &= C.as_is( p, k, D->c[i].p+at, CO.how==CO_DEC );
            if( D1 ) ok &= C.as_is( p, k, D1->c[i].p+at, CO.how==CO_DEC );
            C.skip( i, x, y );
          } else if( D || D1 ) ok &= C.differ( i, x, y, p, r, k, D ? D->c[i].p+at : 0, D1 ? D1->c[i].p+at : 0, CO.how==CO_DEC );
          else if( !f_own ) { if( f_new ) C2.block( i, x, y, p, r, k ); else C.block( i, x, y, p, r, k ); }
          else {                                             // only what the block is coded by counts
            const uint how = CO.how; qword cost = CO.cost;
            if( E || !own ) {
              C.f_still = C2.f_still = own; if( f_new ) C2.block( i, x, y, p, r, k ); else C.block( i, x, y, p, r, k );
              if( E ) E->a[mcu] += float( double(CO.cost-cost)/65536 );
              if( own ) CO.cost = cost; else cost = CO.cost;
            }
            if( !own ) CO.how = CO_COST;
            if( shown[mcu] ) {
              O.block( i, x, y, p, zero, k );
              if( E ) E->b[mcu] += float( double(CO.cost-cost)/65536 );
            } else O.skip( i, x, y, p, 1 );
            if( own ) { if( f_new ) C2.skip( i, x, y, p, 0 ); else C.skip( i, x, y ); }      // (now p is known)
            else { CO.how = how; CO.cost = cost; }
          }
        }
        if( D || D1 ) {
          ok &= C.differ( i, CO.how==CO_DEC ); j = y+m*c->v; // only now there is what the padding is made of
          if( P.f_pad && (CO.how==CO_DEC) ) for( x=0; x<c->bw; x++ ) if( c->cov[size_t(j)*c->bw+x] ) {
            const short* s = pad_source( *c, x, j ); if( s ) c->p[(size_t(j)*c->bw+x)*64] = s[0];
          }
        }
        if( f_new ) C2.next_row( i ); else C.next_row( i );
        if( f_own ) O.next_row( i );
      }
    }
  }
  if( (goes_on&2)==0 ) { if( f_new ) C2.done(); else C.done(); if( f_own ) O.done(); }
  free( shown );
  R.done();
  return ok;
}

#include "jpgfit.inc"
#include "jpgwarp.inc"
#include "jpgtint.inc"
#include "jpgfind.inc"

#ifdef JPEGDIFF_DUMP
// For IDX/jdtune.cpp: what the models get to code, so that it can be coded again with
// other parameters and without looking for the prediction.  $JPEGDIFF_DUMP names the
// files (.cf, .hd), $JPEGDIFF_BLOCKS how many blocks of an image: rows in its middle.
static FILE* dump_file( const char* ext ) {
  char s[1024]; const char* d = getenv( "JPEGDIFF_DUMP" ); if( d==0 ) return 0;
  snprintf( s, sizeof(s), "%s%s", d, ext ); FILE* f = fopen( s, "wb" ); if( f==0 ) { fprintf( stderr, "jpegdiff: cannot write %s\n", s ); exit(2); }
  return f;
}
static void dump_coefs( Sources& A, const Frame& B, const Params& P ) {
  FILE* f = dump_file( ".cf" ); Predictor R; uint i,x,y,m,n,h[8]; const char* e = getenv( "JPEGDIFF_BLOCKS" ); if( f==0 ) return;
  for( m=0,i=0; i<B.nc; i++ ) m += B.c[i].h*B.c[i].v;
  n = (e ? uint(atoi(e)) : 8000u)/(m*B.mcux)+1; if( n>B.mcuy ) n = B.mcuy;
  m = (B.mcuy-n)/2;
  const uint g[] = { 0x3143444A, P.f_fit, P.lw[0], P.lw[1], P.own!=0, B.nc, B.w, n<B.mcuy ? n*B.maxv*8 : B.h, B.mcux, n, B.mcuy }; fwrite( g, 4, DIM(g), f );
  for( i=0; i<B.nc; i++ ) { const Comp& c = B.c[i]; h[0] = c.h; h[1] = c.v; fwrite( h, 4, 2, f ); fwrite( c.q, 2, 64, f ); }
  if( P.own ) fwrite( P.own+size_t(m)*B.mcux, 1, size_t(n)*B.mcux, f );
  R.init( A.A, &B, n, &A ); R.run( P.M, m, 15 );
  for( i=0; i<B.nc; i++ ) for( y=0; y<n*B.c[i].v; y++ ) for( x=0; x<B.c[i].bw; x++ ) {
    const Comp& c = B.c[i]; const uint j = y+m*c.v; const size_t at = size_t(j)*c.bw+x; const uint v = c.cov[at];
    const byte what = v==0 || (P.f_pad && pad_source( c, x, j )) ? 0 : v&2 ? 2 : 1; fwrite( &what, 1, 1, f ); if( what==0 ) continue;
    const byte ok = R.ok[i]!=0; fwrite( &ok, 1, 1, f ); fwrite( c.p+at*64, 2, 64, f ); if( ok ) fwrite( R.block( i, x, j ), 4, 64, f );
  }
  R.done(); fclose( f );
}
static void dump_params( const Frame& A, const Frame& B, const Params& P ) {      // (as it is in memory)
  FILE* f = dump_file( ".pm" ); if( f==0 ) return; const Map* m = P.M.map; const Warp* w = P.M.warp;
  fwrite( &A, sizeof(A), 1, f ); fwrite( &B, sizeof(B), 1, f ); fwrite( &P, sizeof(P), 1, f );
  if( P.own ) fwrite( P.own, 1, size_t(B.mcux)*B.mcuy, f );
  if( P.M.mode==PIX_FREE ) { fwrite( m, sizeof(*m), 1, f ); fwrite( m->at[0], 4, m->n[0], f ); fwrite( m->at[1], 4, m->n[1], f ); }
  if( w ) { fwrite( w, sizeof(*w), 1, f ); fwrite( w->v, 4, size_t(w->n())*2, f ); }
  if( const Tint* t = P.M.tint ) { fwrite( t, sizeof(*t), 1, f ); fwrite( t->v, 2, size_t(t->size)*4, f ); fwrite( t->u, 4, t->size, f ); fwrite( t->pt, sizeof(t->pt[0]), t->size, f ); }
  fclose( f );
}
static void dump_header( const Bytes& a, const Bytes& b ) {
  FILE* f = dump_file( ".hd" ); if( f==0 ) return;
  const uint g[] = { 0x3148444A, uint(a.n), uint(b.n) }; fwrite( g, 4, 3, f ); fwrite( a.p, 1, a.n, f ); fwrite( b.p, 1, b.n, f ); fclose( f );
}
#endif

//=============================================================================
// What it takes to make a file, as in the .dif.
//=============================================================================

// It is coded by CO, all of it:
//    nseg     segments of file2 that were understood; 0: there are just its bytes
//    H        its header stream (jpgio.inc)
//    scans    what is unusual about how each is coded
//    Params   how it is predicted from file1
//    the coefficients, given the prediction
//    a list of what is different still between the file made of these and file2
//
// Or the coefficients are not in there, but what they are more than predicted is in
// a JPEG file: of the same size and sampling, baseline, with all quantisers 1.

// What was made (a) and what it should be (b).  Runs that are equal, bytes to
// leave out and bytes to put in.
struct Patch { size_t same,skip,put; };

static void find_patch( const byte* a, size_t n, const byte* b, size_t m, uint K, Vec<Patch>& L ) {
  enum { HB = 20 };
  size_t i=0,j=0,x,y; uint* h; Patch P; size_t nh=0;
  h = (uint*)calloc( size_t(1)<<HB, sizeof(uint) ); if( h==0 ) out_of_memory();
  #define PKEY(p) (((rd32(p)*0x9E3779B1u)^(rd32((p)+4)*0x85EBCA6Bu))>>(32-HB))
  while( (i<n) || (j<m) ) {
    for( x=i,y=j; (i<n) && (j<m) && (a[i]==b[j]); i++,j++ );
    P.same = i-x; P.skip = P.put = 0;
    if( (i<n) || (j<m) ) {
      // The next place that has K bytes (8 or more) in common: close by at the same distance, or anywhere ahead
      size_t bi=n, bj=m;
      for( x=0; (x<64) && (i+x+K<=n) && (j+x+K<=m); x++ ) if( memcmp( a+i+x, b+j+x, K )==0 ) { bi=i+x; bj=j+x; break; }
      if( bj==m ) for( y=j; y+K<=m; y++ ) {
        for( ; (nh+K<=n) && (nh<i+(y-j)+(1<<16)); nh++ ) { uint k = PKEY(a+nh); if( (h[k]==0) || (h[k]<=i) ) h[k] = uint(nh+1); }
        x = h[PKEY(b+y)];
        if( (x>i) && (memcmp( a+x-1, b+y, K )==0) ) { bi=x-1; bj=y; break; }
      }
      P.skip = bi-i; P.put = bj-j; i = bi; j = bj;
    }
    L.add( P );
  }
  #undef PKEY
  free(h);
}

// b (n) as a (na) with those changes.  When decoding b is made of it; 0 if it cannot be.
static uint code_patch( ByteModel& BM, const byte* a, size_t na, const byte* b, Vec<Patch>& L, Bytes* o ) {
  Patch Q; size_t j=0; uint i,k,m = code_num( uint(L.n) );
  for( i=0; i<m; i++ ) {
    if( o ) Q.same = Q.skip = Q.put = 0; else Q = L.p[i];
    Q.same = code_num( uint(Q.same) ); Q.skip = code_num( uint(Q.skip) ); Q.put = code_num( uint(Q.put) );
    if( o ) {
      if( CO.over() || (Q.same>na-j) || (Q.skip>na-j-Q.same) ) return 0;
      o->put( a+j, Q.same ); j += Q.same+Q.skip;
      for( k=0; k<Q.put; k++ ) { if( CO.over() ) return 0; o->put( BM.code( 0 ) ); }
    } else for( j+=Q.same,k=0; k<Q.put; k++ ) BM.code( b[j++] );
  }
  return 1;
}

// All of b as bytes.
static void encode_bytes( const Source& A, const byte* b, size_t n, Bytes& o ) {
  static ByteModel BM; Vec<Patch> L; size_t i,l;
  L.init(); if( n ) find_patch( A.b, A.n, b, n, 32, L );
  for( l=0,i=0; i<L.n; i++ ) l += L.p[i].put;
  CO.enc( &o ); NUM.init();
  code_num( 0 ); code_num( uint(l) );
  BM.init( head_dict, sizeof(head_dict), HEAD_FIRST, A.b, A.n, l );
  code_patch( BM, A.b, A.n, b, L, 0 );
  BM.done(); L.done();
  CO.flush();
}

// Such a file, but for its SOI, of what is in F.  0 if that is not all in it.
static uint put_image( Frame& F, Bytes& o ) {
  static Tables T; Scan S; uint i,j,k,n; uint freq[8][257]; byte bits[16], vals[256]; const Comp* c;
  for( n=0,i=0; i<F.nc; i++ ) n += F.c[i].h*F.c[i].v;
  const uint all = (F.nc==1) || (n<=10) ? F.nc : 1;          // components in a scan
  if( all<F.nc || F.nc==1 ) for( i=0; i<F.nc; i++ ) for( c=&F.c[i],j=0; j<c->bh; j++ ) for( k=j<c->h8 ? c->w8*64 : 0; k<c->bw*64; k++ )
    if( c->p[size_t(j)*c->bw*64+k] ) return 0;               // these blocks are not in it
  o.put( 0xFF ); o.put( 0xDB ); o.put( 0 ); o.put( 67 ); o.put( 0 ); for( i=0; i<64; i++ ) o.put( 1 );
  o.put( 0xFF ); o.put( 0xC0 ); o.put( 0 ); o.put( 8+F.nc*3 ); o.put( 8 ); o.put( F.h>>8 ); o.put( F.h ); o.put( F.w>>8 ); o.put( F.w ); o.put( F.nc );
  for( i=0; i<F.nc; i++ ) { o.put( i+1 ); o.put( F.c[i].h*16+F.c[i].v ); o.put( 0 ); }
  F.f_prog = F.f_arith = 0; T.init();
  for( i=0; i<F.nc; i+=all ) {
    bzero( S ); S.nc = all; S.se = 63; S.pad = 1; S.eobmax = 14; S.stop = ~0u;
    for( j=0; j<all; j++ ) { S.c[j] = i+j; S.td[j] = S.ta[j] = i+j>0; }
    count_scan( F, T, S, freq );
    for( j=0; j<8; j++ ) {
      for( n=0,k=0; k<256; k++ ) n |= freq[j][k];
      if( n==0 ) continue;
      n = huff_optimal( freq[j], bits, vals ); if( (j<4 ? T.dc : T.ac)[j&3].set( bits, vals, n )==0 ) return 0;
      o.put( 0xFF ); o.put( 0xC4 ); o.put( (19+n)>>8 ); o.put( 19+n ); o.put( (j>>2)*16+(j&3) ); o.put( bits, 16 ); o.put( vals, n );
    }
    o.put( 0xFF ); o.put( 0xDA ); o.put( 0 ); o.put( 6+all*2 ); o.put( all );
    for( j=0; j<all; j++ ) { o.put( i+j+1 ); o.put( S.td[j]*17 ); }
    o.put( 0 ); o.put( 63 ); o.put( 0 );
    if( encode_scan( F, T, S, o )==0 ) return 0;
  }
  o.put( 0xFF ); o.put( 0xD9 );
  return 1;
}
// D as F, with coefficients of its own
static void frame_like( const Frame& F, Frame& D ) { uint i; D = F; for( i=0; i<4; i++ ) { D.c[i].p = 0; D.c[i].cov = 0; } D.setup(); }
static uint is_zero( const Frame& F ) {
  uint i; size_t j,n;
  for( i=0; i<F.nc; i++ ) for( n=size_t(F.c[i].bw)*F.c[i].bh*64,j=0; j<n; j++ ) if( F.c[i].p[j] ) return 0;
  return 1;
}

static void code_scan( Scan& S ) {
  if( code_num( !S.def() )==0 ) { S.pad = 1; S.eobmax = 14; S.stop = ~0u; S.rst = 0; return; }
  S.pad = code_num( S.pad ); S.eobmax = code_num( S.eobmax ); S.stop = code_num( ~S.stop ); S.stop = ~S.stop; S.rst = code_num( S.rst );
}

// How many bytes it takes to code these differences, by how often each value is there
// at a frequency.  Huffman codes say little: they take 2 bits for a block of zeros.
static double entropy( const Frame& F ) {
  static uint h[64*2048]; uint i,k; size_t j; double s=0;
  for( i=0; i<F.nc; i++ ) {
    const size_t n = size_t(F.c[i].bw)*F.c[i].bh; const short* p = F.c[i].p;
    memset( h, 0, sizeof(h) );
    for( j=0; j<n; j++,p+=64 ) for( k=0; k<64; k++ ) h[k*2048+(uint(p[k]+1024)&2047)]++;
    for( k=0; k<64*2048; k++ ) if( h[k] ) s += h[k]*log( double(n)/h[k] );
  }
  return s/log(2.0)/8;
}
// The coefficients as differences, in an image.  Returns IN_..., 0 if they cannot be.
// size: about what they take.
static uint encode_image( Sources& SA, Frame& F, const Params& P, Bytes& img, double& size ) {
  Frame D[2]; Bytes o; uint ok,r=0; size = 0;
  frame_like( F, D[0] ); frame_like( F, D[1] ); o.init();
  ok = code_coefs( SA, F, P, 0, ~0u, 15, &D[0], &D[1] );
  if( (ok&1) && is_zero( D[0] ) ) r = IN_NONE;
  else {
    if( (ok&1) && put_image( D[0], img ) ) { r = IN_IMAGE; size = entropy( D[0] ); }
    // If the prediction is bad there is little to gain from the order, and what the
    // image shows without it is worth more.
    if( (ok&2) && ((r==0) || (entropy( D[1] )<size*0.96)) && put_image( D[1], o ) ) { img.done(); img = o; o.init(); r = IN_SORTED; size = entropy( D[1] ); }
  }
  if( r!=IN_IMAGE && (r!=IN_SORTED) ) img.n = 0;
  D[0].done(); D[1].done(); o.done();
  return r;
}

// Returns IN_..., 0 if it cannot be.  With img the coefficients are there, if that is
// needed, and size is about what all takes.
static uint encode_jpeg( Source& A, Jfile& J, const byte* b, size_t n, const Params& _P, Bytes& o, Bytes* img=0, double* size=0 ) {
  static ByteModel BM; Params P = _P; Sources SA; Bytes f; Vec<Patch> L; size_t i; uint k,r=IN_ALL;
  CO.enc( &o ); NUM.init();
  code_num( J.nseg ); code_int( int(J.H.n)-81 );             // Pillow's have 81
  BM.init( head_dict, sizeof(head_dict), HEAD_FIRST, A.text.p, A.text.n, J.H.n );
  for( i=0; i<J.H.n; i++ ) BM.code( J.H.p[i] );
  for( k=0; k<J.scans.n; k++ ) code_scan( J.scans.p[k] );
  if( code_params( P, A.J.F, J.F )==0 ) { BM.done(); return 0; }
  SA.init( &A.J.F, &J.F );
#ifdef JPEGDIFF_DUMP
  if( getenv( "JPEGDIFF_BLOCKS" )==0 || atoi( getenv( "JPEGDIFF_BLOCKS" ) ) ) dump_coefs( SA, J.F, P );
  dump_params( A.J.F, J.F, P ); dump_header( A.text, J.H );
#endif
  if( img ) r = encode_image( SA, J.F, P, *img, *size ); else code_coefs( SA, J.F, P, 0, ~0u );
  SA.done();
  if( r==0 ) { BM.done(); return 0; }
  f.init(); L.init();
  if( J.rebuild( f )==0 ) f.n = 0;
  if( (f.n!=n) || memcmp( f.p, b, n ) ) find_patch( f.p, f.n, b, n, 8, L );
  code_patch( BM, f.p, f.n, b, L, 0 );
  BM.done(); f.done(); L.done();
  CO.flush();
  if( img ) *size += double(o.n);
  return r;
}

// in: IN_..., with what is in the image if there is one.  0 if it cannot be.
static uint decode( Source& A, const byte* d, size_t n, uint in, const byte* img, size_t n_img, Bytes& o ) {
  static ByteModel BM; static Jfile J,I; static Parts parts; Params P; Sources SA; Bytes f; Vec<Patch> L; uint i,k,l,ok=0; Frame D;
  CO.dec( d, d+n ); NUM.init();
  J.init(); f.init(); L.init();
  J.nseg = code_num( 0 );
  if( J.nseg==0 ) {
    l = code_num( 0 );
    BM.init( head_dict, sizeof(head_dict), HEAD_FIRST, A.b, A.n, l );
    ok = code_patch( BM, A.b, A.n, 0, L, &o );
    BM.done();
    return ok;
  }
  A.need();
  l = uint( 81+code_int( 0 ) ); if( l>0x7FFFFFFF ) return 0;
  BM.init( head_dict, sizeof(head_dict), HEAD_FIRST, A.text.p, A.text.n, l );
  for( i=0; i<l; i++ ) { if( CO.over() ) goto Fail; J.H.put( BM.code( 0 ) ); }
  if( J.survey()==0 ) goto Fail;
  for( k=0; k<J.scans.n; k++ ) { code_scan( J.scans.p[k] ); J.F.cover( J.scans.p[k] ); }
  memset( &P, 0, sizeof(P) );
  parts.init(); if( code_params( P, A.J.F, J.F, &parts )==0 ) { parts.done(); goto Fail; }
  SA.init( &A.J.F, &J.F );
  if( in==IN_ALL ) ok = code_coefs( SA, J.F, P, 0, ~0u );
  else if( in==IN_NONE ) { frame_like( J.F, D ); ok = code_coefs( SA, J.F, P, 0, ~0u, 15, &D ); D.done(); }
  else {
    I.init(); ok = I.parse( img, uint(n_img) );
    if( ok ) ok = (I.F.w==J.F.w) && (I.F.h==J.F.h) && (I.F.nc==J.F.nc);
    for( i=0; ok && (i<I.F.nc); i++ ) ok = (I.F.c[i].h==J.F.c[i].h) && (I.F.c[i].v==J.F.c[i].v);
    if( ok ) code_coefs( SA, J.F, P, 0, ~0u, 15, in==IN_IMAGE ? &I.F : 0, in==IN_SORTED ? &I.F : 0 );
    I.done();
  }
  SA.done(); parts.done(); if( ok==0 ) goto Fail;
  if( J.rebuild( f )==0 ) f.n = 0;
  ok = code_patch( BM, f.p, f.n, 0, L, &o );
  if( ok && (o.n==0) ) o.put( f.p, f.n );                    // nothing was changed
Fail:
  BM.done(); f.done(); J.done();
  return ok;
}

// file2, parsed as J, of A.  Returns one of IN_...
static uint make_jpeg( Source& A, Jfile& J, const byte* b, size_t n, Bytes& o, Bytes* img ) {
  enum { FEW = 32 }; static Finder D; uint r; double s,s1;
  A.need();
  D.init( A.J.F, J.F ); D.f_new = img==0; D.run(); const Params P = D.P; D.done();
  if( img && (P.M.mode==PIX_NONE) ) return IN_FILE;          // (which has nothing to forget)
  r = img ? encode_jpeg( A, J, b, n, P, o, img, &s ) : 0;
  if( r && P.own ) {                                         // that was chosen for a coder that can tell what is not from A
    Params Q = P; Bytes o1,i1; uint r1; Q.own = 0; o1.init(); i1.init();
    r1 = encode_jpeg( A, J, b, n, Q, o1, &i1, &s1 );
    if( r1 && (s1<s) ) { Bytes t; r = r1; t = o; o = o1; o1 = t; t = *img; *img = i1; i1 = t; }
    o1.done(); i1.done();
  }
  if( ((r==IN_IMAGE) || (r==IN_SORTED)) && (s-double(o.n)<FEW) ) {      // not worth an image, which would be all zeros but for a few
    Bytes t; t.init(); const uint r1 = encode_jpeg( A, J, b, n, P, t );
    if( r1 && (t.n<o.n+FEW) ) { r = r1; img->n = 0; Bytes u = o; o = t; t = u; }
    t.done();
  }
  if( r==0 ) { o.n = 0; r = encode_jpeg( A, J, b, n, P, o ); }
  D.forget();
  return r;
}

static const Code code = { init_tables, make_jpeg, encode_bytes, decode };
