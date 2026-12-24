// The part of jpegdiff where its time goes: everything but files and options.
//
// It is compiled twice, each in a namespace of its own: for any x86-64 as it is, and
// with F_AVX2 for what there is since Haswell.  Both come to the same values for all
// that a .dif depends on.

#include "jpgsimd.inc"
#include "jpgpix.inc"
#include "jpgcm.inc"

//=============================================================================
// The prediction's parameters, and the coefficients.
//=============================================================================

struct Params {
  Pipe M;
  uint f_fit;
  uint f_pad;                           // blocks beyond the edge are as libjpeg makes them
  uint lw[2];                           // widths to start with: LW_BASE+this*LW_STEP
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

// 0 if there is no such thing.  The Map is that of M.map, whatever is in it when decoding.
static uint code_params( Params& P, const Frame& A, const Frame& B, Map* map=0 ) {
  Pipe& M = P.M; Pipe D; uint i,x,f;
  M.mode = code_num( M.mode );
  P.f_pad = code_num( P.f_pad );
  for( i=0; i<2; i++ ) P.lw[i] = uint( LW_DEF+code_int( int(P.lw[i])-LW_DEF ) )&63;
  if( M.mode==PIX_NONE ) return 1;
  M.turn = code_num( M.turn );
  P.f_fit = code_num( P.f_fit );
  if( M.mode==PIX_PIXEL ) {
    x = M.shrink|(M.simple<<2)|(M.planar<<3)|(M.fine<<4)|(M.thumb<<6)|(M.cosited<<8)|(M.dct<<10)|(M.bgr<<12)|(M.clip<<13);
    x = code_num( x );
    M.shrink = x&3; M.simple = (x>>2)&1; M.planar = (x>>3)&1; M.fine = (x>>4)&3; M.thumb = (x>>6)&3; M.cosited = (x>>8)&3; M.dct = (x>>10)&3; M.bgr = (x>>12)&1; M.clip = (x>>13)&1;
    M.filter = code_num( M.filter );
  }
  if( M.mode==PIX_FREE ) { M.shrink = code_num( M.shrink )&3; M.planar = 1; }
  if( (M.mode>PIX_FREE) || (M.turn>7) || (A.f_ok==0) ) return 0;
  D = M; default_box( A, B, D );
  f = (memcmp( D.box, M.box, sizeof(D.box) )!=0)+2*(memcmp( D.dst, M.dst, sizeof(D.dst) )!=0);
  f = code_num( f );
  if( f&1 ) {                                                // whole pixels, often
    for( x=0; (x<FXB) && (((M.box[0]|M.box[1]|M.box[2]|M.box[3])>>x&1)==0); x++ );
    x = FXB-code_num( FXB-x ); if( x>FXB ) x = 0;
    for( i=0; i<4; i++ ) M.box[i] = D.box[i]+int( uint(code_int( shr( M.box[i]-D.box[i], x ) ))<<x );
  } else memcpy( M.box, D.box, sizeof(M.box) );
  for( i=0; i<4; i++ ) M.dst[i] = f&2 ? D.dst[i]+code_int( M.dst[i]-D.dst[i] ) : D.dst[i];
  if( Predictor::valid( A, B, M )==0 ) return 0;
  if( M.mode!=PIX_FREE ) return 1;
  if( CO.how==CO_DEC ) { map->size( uint(M.dst[2]-M.dst[0]), uint(M.dst[3]-M.dst[1]) ); M.map = map; }
  else map = (Map*)M.map;                                    // (what is coded is what is there)
  return code_map( *map, B.nc>1, A, M ) && Predictor::valid_map( B, M );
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

// The coefficients of B: encodes, decodes or counts, as CO does.  Of the MCU rows
// from m0 on, up to n.
static void code_coefs( Sources& A, Frame& B, const Params& P, uint m0, uint n, uint comps=15 ) {
  static CoefModel C; Predictor R; uint i,j,m,x,y,b,band; int lw[4]; int zero[64]; Comp* c;
  if( n>B.mcuy-m0 ) n = B.mcuy-m0;
  band = n<BAND ? n : uint(BAND);
  bzero( zero );
  R.init( A.A, &B, band, &A );
  for( i=0; i<2; i++ ) lw[i] = LW_BASE+int(P.lw[i])*LW_STEP;
  for( i=0; i<2; i++ ) if( lw[i]>LW_MAX ) lw[i] = LW_MAX;
  C.init( &B, band, P.f_fit, lw );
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
            if( s ) { if( CO.how==CO_DEC ) c->p[(size_t(j)*c->bw+x)*64] = s[0]; continue; }
          }
          C.block( i, x, y, c->p+(size_t(j)*c->bw+x)*64, R.ok[i] ? R.block( i, x, j ) : zero, c->cov[size_t(j)*c->bw+x]&2 ? 64 : 1 );
        }
        C.next_row( i );
      }
    }
  }
  C.done(); R.done();
}

#include "jpgfit.inc"
#include "jpgfind.inc"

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
  BM.init( head_dict, sizeof(head_dict), A.b, A.n, l );
  code_patch( BM, A.b, A.n, b, L, 0 );
  BM.done(); L.done();
  CO.flush();
}

static void code_scan( Scan& S ) {
  if( code_num( !S.def() )==0 ) { S.pad = 1; S.eobmax = 14; S.stop = ~0u; S.rst = 0; return; }
  S.pad = code_num( S.pad ); S.eobmax = code_num( S.eobmax ); S.stop = code_num( ~S.stop ); S.stop = ~S.stop; S.rst = code_num( S.rst );
}

// 0 if it cannot be.
static uint encode_jpeg( Source& A, Jfile& J, const byte* b, size_t n, const Params& _P, Bytes& o ) {
  static ByteModel BM; Params P = _P; Sources SA; Bytes f; Vec<Patch> L; size_t i; uint k;
  CO.enc( &o ); NUM.init();
  code_num( J.nseg ); code_int( int(J.H.n)-81 );             // Pillow's have 81
  BM.init( head_dict, sizeof(head_dict), A.text.p, A.text.n, J.H.n );
  for( i=0; i<J.H.n; i++ ) BM.code( J.H.p[i] );
  for( k=0; k<J.scans.n; k++ ) code_scan( J.scans.p[k] );
  if( code_params( P, A.J.F, J.F )==0 ) { BM.done(); return 0; }
  SA.init( &A.J.F );
  code_coefs( SA, J.F, P, 0, ~0u );
  SA.done();
  f.init(); L.init();
  if( J.rebuild( f )==0 ) f.n = 0;
  if( (f.n!=n) || memcmp( f.p, b, n ) ) find_patch( f.p, f.n, b, n, 8, L );
  code_patch( BM, f.p, f.n, b, L, 0 );
  BM.done(); f.done(); L.done();
  CO.flush();
  return 1;
}

// 0 if it cannot be.
static uint decode( Source& A, const byte* d, size_t n, Bytes& o ) {
  static ByteModel BM; static Jfile J; static Map map; Params P; Sources SA; Bytes f; Vec<Patch> L; uint i,k,l,ok=0;
  CO.dec( d, d+n ); NUM.init();
  J.init(); f.init(); L.init();
  J.nseg = code_num( 0 );
  if( J.nseg==0 ) {
    l = code_num( 0 );
    BM.init( head_dict, sizeof(head_dict), A.b, A.n, l );
    ok = code_patch( BM, A.b, A.n, 0, L, &o );
    BM.done();
    return ok;
  }
  l = uint( 81+code_int( 0 ) ); if( l>0x7FFFFFFF ) return 0;
  BM.init( head_dict, sizeof(head_dict), A.text.p, A.text.n, l );
  for( i=0; i<l; i++ ) { if( CO.over() ) goto Fail; J.H.put( BM.code( 0 ) ); }
  if( J.survey()==0 ) goto Fail;
  for( k=0; k<J.scans.n; k++ ) { code_scan( J.scans.p[k] ); J.F.cover( J.scans.p[k] ); }
  memset( &P, 0, sizeof(P) );
  map.init(); if( code_params( P, A.J.F, J.F, &map )==0 ) { map.done(); goto Fail; }
  SA.init( &A.J.F );
  code_coefs( SA, J.F, P, 0, ~0u );
  SA.done(); map.done();
  if( J.rebuild( f )==0 ) f.n = 0;
  ok = code_patch( BM, f.p, f.n, 0, L, &o );
  if( ok && (o.n==0) ) o.put( f.p, f.n );                    // nothing was changed
Fail:
  BM.done(); f.done(); J.done();
  return ok;
}

// file2, parsed as J, of A.  0 if it cannot be.
static uint make_jpeg( Source& A, Jfile& J, const byte* b, size_t n, Bytes& o ) {
  static Finder D;
  D.init( A.J.F, J.F ); D.run(); const Params P = D.P; D.done();
  return encode_jpeg( A, J, b, n, P, o );
}

static const Code code = { init_tables, make_jpeg, encode_bytes, decode };
