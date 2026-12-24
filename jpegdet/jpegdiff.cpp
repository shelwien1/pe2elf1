// jpegdiff -- keeps JPEG files as what is different between them and another one
// that shows the same thing.
//
//   jpegdiff c [-n] [-v] file1.jpg file2.jpg ... file1to2.dif
//                                            makes the difference
//   jpegdiff d [-n] file1.jpg file1to2.dif file2restored.jpg ...
//                                            makes file2 of it again
//
// There can be more than one file2, all in one .dif.  Each is made of file1 or of
// one before it, whichever takes less.  That is why a bigger one should be before
// those that could be made of it, and why the second of two equal ones takes
// nothing.  "d" needs only file1, and makes all of them.
//
// file2 always comes back bit by bit, whatever the two files are.  How small the
// difference is depends on how well file1 says what is in file2:
//
//   the same coefficients, coded in some other way           20-70 bytes
//     (progressive, arithmetic, restarts, other tables)
//   jpegtran's rotations, mirrorings and crops               20-110
//   made of file1 by a program whose way of doing it is      20-600, mostly
//     known here: compressed again at another quality,       under 100
//     turned, cropped, scaled, black bars added
//   thumbnails and previews of cameras and editors           5-45% of file2
//   nothing in common                                        80-90% of file2
//
// How it works:
//
//  1. Both files are decoded to coefficients (jpgio.inc).  What is left of file2
//     without them, its headers and how it was coded, is little, and coded with
//     what is typical and file1's headers at hand.
//  2. What was done to file1 to get file2 is found by trying (jpgfind.inc): how
//     it is turned, what part of it was taken, how it was scaled and by what
//     filter, which IDCT size, upsampling, colour conversion, rounding, DCT.
//     Only "c" does this.  What it finds goes to the .dif, "-v" shows it.
//     When none of the known ways gives file2 exactly, it is measured (jpgfit.inc)
//     where in file1 each column and row was taken from, and by what filter.  That
//     covers cameras that make a preview of what file1 was made of, by leaving out
//     pixels here and there, and sharpening, blurring, or scaling in two steps.
//  3. That is done to file1 (jpgpix.inc), up to the DCT with file2's
//     quantisation, but without rounding the result.
//  4. The coefficients of file2 are coded, given those values as a prediction
//     (jpgcm.inc).  Each has a distribution around its prediction, whose width is
//     learned as it goes for each frequency and neighbourhood.  When the
//     prediction is exact nothing is left to code but that it is.  When it is
//     not, a regression corrects it by how it was wrong before ("fitted").
//  5. If the file made of all that still differs from file2, as when that is
//     damaged or has something after its end, the changes are added.
//
// What is not a JPEG file, or a lossless one, is coded as bytes, with file1's
// bytes to copy from.
//
// "c" tries whether the .dif gives file2 before it writes it.  When it says nothing
// and returns 0 file2 can be deleted.
//
// A .dif has a CRC32 of file2, so "d" says so if file1 is not the one it was made
// with, or the .dif is damaged.  All that "d" depends on is done with integers:
// a .dif made by one build can be used by any other.  There is no promise that
// another version of this program can read it, as every change to what is
// predicted changes the format.
//
// A preview that was not made of file1 but of what file1 was made of too cannot be
// had exactly: what file1's quantisation lost has to be added.
//
// Not found: text or logos on it, colour profile conversion, CMYK to RGB or back,
// anything that is not the same all over the image.
//
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <math.h>
#include "common.inc"
#include "jstd.inc"

static void out_of_memory( void ) { fprintf( stderr, "jpegdiff: out of memory\n" ); exit(2); }

// A malloc'd array that grows.
template <typename T> struct Vec {
  T*     p;
  size_t n, cap;
  void init( void ) { p=0; n=0; cap=0; }
  void done( void ) { free(p); init(); }
  void grow( size_t c ) {
    if( c<cap*2 ) c = cap*2;
    if( c<64 ) c = 64;
    T* q = (T*)realloc( p, c*sizeof(T) );
    if( q==0 ) out_of_memory();
    p = q; cap = c;
  }
  T* add( const T& x ) { T y = x; if( n==cap ) grow( n+1 ); p[n] = y; return &p[n++]; }
};

#include "jpgio.inc"
#include "jpgpix.inc"
#include "jpgcm.inc"

static uint opt_v = 0;                  // say what was found
static uint opt_n = 0;                  // write over nothing

// What headers are like, as Jfile.H has them, to start with: libjpeg's (sequential
// first, as most are, and progressive), ImageMagick's, ffmpeg's, two of cameras for thumbnails, and Photoshop's.
static const byte head_dict[] = {
  255,216,255,224,0,16,74,70,73,70,0,1,1,0,0,1,0,1,0,0,255,219,1,32,241,255,219,1,65,0,
  255,192,0,17,8,1,224,2,128,3,1,34,0,2,17,1,3,17,1,255,196,1,32,255,196,1,48,255,196,1,
  65,255,196,1,81,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,216,255,224,0,16,74,
  70,73,70,0,1,1,1,1,44,1,44,0,0,255,219,1,32,15,255,219,1,65,0,255,194,0,17,8,1,105,2,
  128,3,1,17,0,2,17,1,3,17,1,255,196,1,96,255,196,1,97,255,218,0,12,3,1,0,2,16,3,16,0,0,
  1,255,196,1,112,255,218,0,8,1,1,0,1,5,2,255,196,1,113,255,218,0,8,1,3,1,1,63,1,255,
  196,1,113,255,218,0,8,1,2,1,1,63,1,255,196,1,112,255,218,0,8,1,1,0,6,63,2,255,196,1,
  112,255,218,0,8,1,1,0,1,63,33,255,218,0,12,3,1,0,2,0,3,0,0,0,16,255,196,1,113,255,218,
  0,8,1,3,1,1,63,16,255,196,1,113,255,218,0,8,1,2,1,1,63,16,255,196,1,112,255,218,0,8,1,
  1,0,1,63,16,255,217,255,224,0,16,74,70,73,70,0,1,1,1,0,72,0,72,0,0,255,219,1,32,0,255,
  219,1,65,0,255,192,0,17,8,1,224,2,128,3,1,17,0,2,17,1,3,17,1,255,196,1,96,255,196,1,
  112,255,196,1,97,255,196,1,113,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,254,0,
  16,76,97,118,99,54,48,46,51,49,46,49,48,50,0,255,219,2,0,9,9,9,9,9,9,12,11,11,12,16,
  14,15,14,16,22,18,20,20,18,22,30,24,24,27,24,24,30,39,32,31,34,34,31,32,39,42,39,42,
  46,42,39,42,49,52,58,58,52,49,65,73,79,73,65,90,102,102,90,130,139,130,184,184,253,1,
  9,9,9,9,9,9,12,11,11,12,17,14,16,14,17,23,19,20,20,19,23,31,25,25,28,25,25,31,41,33,
  32,35,35,32,33,41,43,40,44,48,44,40,43,52,54,61,61,54,52,68,77,83,77,68,96,109,109,96,
  139,149,139,198,198,255,255,192,0,17,8,0,120,0,160,3,1,33,0,2,17,1,3,17,1,255,196,4,
  32,65,48,81,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,219,2,0,9,6,6,8,6,5,9,8,7,
  8,10,9,9,11,13,22,15,13,12,12,13,28,19,21,16,22,33,29,35,34,33,28,32,31,36,41,52,44,
  36,39,49,39,30,31,45,61,45,49,54,55,58,58,58,34,42,63,68,62,56,66,51,55,57,54,1,9,9,9,
  12,10,12,20,12,12,20,15,10,10,10,15,26,26,10,10,26,26,79,26,26,26,26,26,79,79,79,79,
  79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,
  79,79,79,79,79,255,192,0,17,8,0,120,0,160,3,1,33,0,2,17,1,3,17,1,255,196,4,32,48,65,
  81,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,224,0,16,74,70,73,70,0,1,2,0,0,72,
  0,72,0,0,255,237,0,12,65,100,111,98,101,95,67,77,0,1,255,238,0,14,65,100,111,98,101,0,
  100,128,0,0,0,1,255,219,2,0,12,8,8,8,9,8,12,9,9,12,17,11,10,11,17,21,15,12,12,15,21,
  24,19,19,21,19,19,24,17,12,12,12,12,12,12,17,12,12,12,12,12,12,12,12,12,12,12,12,12,
  12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,1,13,11,11,13,14,13,16,14,14,16,20,14,14,
  14,20,20,14,14,14,14,20,17,12,12,12,12,12,17,17,12,12,12,12,12,12,17,12,12,12,12,12,
  12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,255,192,0,17,8,0,
  86,0,160,3,1,34,0,2,17,1,3,17,1,255,221,0,4,0,10,255,196,255,221,0,4,0,10,255,196,4,0,
  0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0,3,0,1,2,4,5,6,7,8,9,10,11,1,0,1,5,1,1,1,1,1,1,0,0,0,0,
  0,0,0,1,0,2,3,4,5,6,7,8,9,10,11,16,0,1,4,1,3,2,4,2,5,7,6,8,5,3,12,51,1,0,2,17,3,4,33,
  18,49,5,65,81,97,19,34,113,129,50,6,20,145,161,177,66,35,36,21,82,193,98,51,52,114,
  130,209,67,7,37,146,83,240,225,241,99,115,53,22,162,178,131,38,68,147,84,100,69,194,
  163,116,54,23,210,85,226,101,242,179,132,195,211,117,227,243,70,39,148,164,133,180,
  149,196,212,228,244,165,181,197,213,229,245,86,102,118,134,150,166,182,198,214,230,
  246,55,71,87,103,119,135,151,167,183,199,215,231,247,17,0,2,2,1,2,4,4,3,4,5,6,7,7,6,5,
  53,1,0,2,17,3,33,49,18,4,65,81,97,113,34,19,
};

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
// The difference file.
//=============================================================================

//  byte       MAGIC
//  4 bytes    CRC32 of file2
//  what it takes to make it
//
// or for more than one
//
//  byte       MAGIC_N
//  4 bytes    CRC32 of all of them, one after the other
//  number     how many there are.  These are 7 bits to a byte, the lowest first,
//             with the high bit set when there are more.
//  for each
//    number     what it is made of: 0 is file1, 1 the first in here and so on
//    number     how many bytes it takes to make it
//    these bytes
//
// What it takes to make one is coded by CO, all of it:
//    nseg     segments of file2 that were understood; 0: there are just its bytes
//    H        its header stream (jpgio.inc)
//    scans    what is unusual about how each is coded
//    Params   how it is predicted from file1
//    the coefficients, given the prediction
//    a list of what is different still between the file made of these and file2

enum { MAGIC = 0xD1, MAGIC_N = 0xD2 };

struct Crc {
  uint t[256];
  void init( void ) { uint i,j,c; for( i=0; i<256; i++ ) { for( c=i,j=0; j<8; j++ ) c = c&1 ? (c>>1)^0xEDB88320u : c>>1; t[i] = c; } }
  uint of( const byte* p, size_t n, uint c=0 ) const { size_t i; c = ~c; for( i=0; i<n; i++ ) c = (c>>8)^t[(c^p[i])&255]; return ~c; }
};
static Crc CRC;

// A file that others are made of, and what can be had from it
struct Source {
  const byte* b; size_t n;
  Jfile J; uint f_jpg;
  Bytes text;                           // all but its image data
  void init( const byte* _b, size_t _n ) {
    b=_b; n=_n; J.init(); text.init();
    f_jpg = n<=0x7FFFFFFF ? J.parse( b, uint(n) ) : 0;
    if( f_jpg ) { text.put( J.H.p, J.H.n ); text.put( b+J.end, n-J.end ); } else J.F.f_ok = 0;
  }
  void done( void ) { J.done(); text.done(); }
};

static void code_scan( Scan& S ) {
  if( code_num( !S.def() )==0 ) { S.pad = 1; S.eobmax = 14; S.stop = ~0u; S.rst = 0; return; }
  S.pad = code_num( S.pad ); S.eobmax = code_num( S.eobmax ); S.stop = code_num( ~S.stop ); S.stop = ~S.stop; S.rst = code_num( S.rst );
}

static uint rd32( const byte* p ) { return uint(p[0])|(uint(p[1])<<8)|(uint(p[2])<<16)|(uint(p[3])<<24); }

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

static void encode_jpeg( Source& A, Jfile& J, const byte* b, size_t n, const Params& _P, Bytes& o ) {
  static ByteModel BM; Params P = _P; Sources SA; Bytes f; Vec<Patch> L; size_t i; uint k;
  CO.enc( &o ); NUM.init();
  code_num( J.nseg ); code_int( int(J.H.n)-81 );             // Pillow's have 81
  BM.init( head_dict, sizeof(head_dict), A.text.p, A.text.n, J.H.n );
  for( i=0; i<J.H.n; i++ ) BM.code( J.H.p[i] );
  for( k=0; k<J.scans.n; k++ ) code_scan( J.scans.p[k] );
  if( code_params( P, A.J.F, J.F )==0 ) { fprintf( stderr, "jpegdiff: internal error\n" ); exit(3); }
  SA.init( &A.J.F );
  code_coefs( SA, J.F, P, 0, ~0u );
  SA.done();
  f.init(); L.init();
  if( J.rebuild( f )==0 ) f.n = 0;
  if( (f.n!=n) || memcmp( f.p, b, n ) ) find_patch( f.p, f.n, b, n, 8, L );
  code_patch( BM, f.p, f.n, b, L, 0 );
  BM.done(); f.done(); L.done();
  CO.flush();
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

//=============================================================================

static byte* read_file( const char* name, size_t& n ) {
  FILE* f = fopen( name, "rb" ); byte *p,*q; size_t c=1<<16, k;
  if( f==0 ) { fprintf( stderr, "jpegdiff: cannot open %s\n", name ); exit(2); }
  p = (byte*)malloc(c); if( p==0 ) out_of_memory();
  for( n=0; (k=fread( p+n, 1, c-n, f ))>0; ) {
    n += k; if( n<c ) continue;
    c *= 2; q = (byte*)realloc( p, c ); if( q==0 ) out_of_memory(); p = q;
  }
  if( ferror(f) ) { fprintf( stderr, "jpegdiff: cannot read %s\n", name ); exit(2); }
  fclose(f);
  return p;
}

static uint same( const byte* a, size_t n, const byte* b, size_t m ) { return (n==m) && ((n==0) || (memcmp( a, b, n )==0)); }

// With opt_n a file that is there may only have the same in it already.
static uint may_write( const char* name, const Bytes& o ) {
  FILE* f; byte* p; size_t n; uint r;
  if( (opt_n==0) || ((f=fopen( name, "rb" ))==0) ) return 1;
  fclose( f ); p = read_file( name, n );
  r = same( p, n, o.p, o.n ); free( p );
  if( r==0 ) fprintf( stderr, "jpegdiff: %s is there already, and has something else in it\n", name );
  return r;
}

static void write_file( const char* name, const Bytes& o ) {
  FILE* f = fopen( name, "wb" );
  if( f && ((o.n==0) || (fwrite( o.p, 1, o.n, f )==o.n)) && (fclose(f)==0) ) return;
  fprintf( stderr, "jpegdiff: cannot write %s\n", name );
  exit(2);
}

// Is a piece of b somewhere in a, as it is?
static uint f_inside( const byte* a, size_t n, const byte* b, size_t m ) {
  size_t i,at,k = m/2<32 ? m/2 : 32; uint j; const byte *p,*e;
  if( (k<8) || (n<k) ) return 0;
  for( j=1; j<4; j++ ) {
    at = (m-k)/4*j;
    for( p=a,e=a+n-k+1; (p<e) && ((p=(const byte*)memchr( p, b[at], size_t(e-p) ))!=0); p++ ) {
      for( i=1; (i<k) && (p[i]==b[at+i]); i++ );
      if( i==k ) return 1;
    }
  }
  return 0;
}

struct File { const char* name; byte* p; size_t n; };

static void put_num( Bytes& o, size_t v ) { for( ; v>127; v>>=7 ) o.put( uint(v&127)|128 ); o.put( uint(v) ); }
static uint get_num( const byte*& d, const byte* e, size_t& v ) {
  uint i;
  for( v=0,i=0; (d<e) && (i<35); i+=7 ) { v |= size_t(*d&127)<<i; if( *d++<128 ) return 1; }
  return 0;
}

// What it takes to make B, parsed as J if f_jpg, of A.
static void make_of( Source& A, const File& B, Jfile& J, uint f_jpg, Bytes& o ) {
  static Finder D; Bytes q;
  o.init();
  if( f_jpg ) {
    D.init( A.J.F, J.F ); D.run(); Params P = D.P; D.done();
    encode_jpeg( A, J, B.p, B.n, P, o );
    if( f_inside( A.b, A.n, B.p, B.n )==0 ) return;
  }
  q.init(); encode_bytes( A, B.p, B.n, q );
  if( f_jpg && (o.n<=q.n) ) { q.done(); return; }
  if( opt_v ) printf( "  as bytes\n" );
  o.done(); o = q;
}

// The files that are in d, of f1.  0 if it is damaged or not of f1.
static uint restore( Source& A, const byte* d, size_t m, Vec<Bytes>& R ) {
  const byte *e = d+m; Source S; Bytes o; size_t i,n=1,from,size; uint c=0,ok=1,want; const uint f_many = d[0]==MAGIC_N;
  R.init();
  want = rd32( d+1 ); d += 5;
  if( f_many && (get_num( d, e, n )==0) ) return 0;
  for( i=0; ok && (i<n); i++ ) {
    from = 0; size = size_t(e-d); o.init();
    if( f_many && ((get_num( d, e, from )==0) || (get_num( d, e, size )==0) || (from>i) || (size>size_t(e-d))) ) return 0;
    if( from ) { S.init( R.p[from-1].p, R.p[from-1].n ); ok = decode( S, d, size, o ); S.done(); } else ok = decode( A, d, size, o );
    d += size;
    c = CRC.of( o.p, o.n, c );
    R.add( o );
  }
  return ok && (c==want) && (d==e);
}

// Other sources than file1 for number k: of the files before it that are not smaller
// the closest in size, and of several with the same size the first.  px is that, 0
// for what is no JPEG file.
enum { OTHERS = 3 };                    // so many are tried
enum { ENOUGH = 64 };                   // unless it takes no more bytes than this
static uint others( const Vec<qword>& px, uint k, uint* at ) {
  uint i,j,n=0;
  for( i=0; i<k; i++ ) {
    if( (px.p[i]<px.p[k]) || (px.p[k]==0) ) continue;
    for( j=0; (j<n) && (px.p[at[j]]!=px.p[i]); j++ );
    if( j<n ) continue;
    if( n<OTHERS ) n++; else if( px.p[at[n-1]]<px.p[i] ) continue;
    for( j=n-1; (j>0) && (px.p[at[j-1]]>px.p[i]); j-- ) at[j] = at[j-1];
    at[j] = i;
  }
  return n;
}

// The same for files with the same coefficients
static uint coefs_of( const Frame& F ) {
  uint i,c=F.w*65537+F.h;
  for( i=0; i<F.nc; i++ ) c = CRC.of( (const byte*)F.c[i].p, size_t(F.c[i].bw)*F.c[i].bh*64*sizeof(short), c );
  return c;
}

static int cmd_c( File* F, uint n, const char* name ) {
  static Source A,S; static Jfile J; Bytes o,best,q; Vec<Bytes> R; Vec<qword> px; Vec<uint> co; uint i,j,k,m,c,f_jpg,from,at[OTHERS]; size_t all=0;
  // With the name of the .dif left out it is a file2 that would be written to.
  FILE* f = fopen( name, "rb" );
  if( f ) { i = uint( getc(f) ); j = uint( getc(f) ); fclose(f); if( (i==255) && (j==216) ) { fprintf( stderr, "jpegdiff: %s is a JPEG file, the .dif has to be the last name\n", name ); return 2; } }
  for( i=0; i<=n; i++ ) {
    F[i].p = read_file( F[i].name, F[i].n );
    if( i && (F[i].n>0x7FFFFFFF) ) { fprintf( stderr, "jpegdiff: %s is too large\n", F[i].name ); return 2; }
  }
  A.init( F[0].p, F[0].n );
  if( opt_v && A.f_jpg ) printf( "%s: %ux%u\n", F[0].name, A.J.F.w, A.J.F.h );
  o.init(); px.init(); co.init();
  o.put( n==1 ? uint(MAGIC) : uint(MAGIC_N) );
  for( c=0,i=1; i<=n; i++ ) c = CRC.of( F[i].p, F[i].n, c );
  for( i=0; i<4; i++ ) o.put( c>>(i*8) );
  if( n>1 ) put_num( o, n );
  for( k=0; k<n; k++ ) {
    const File& B = F[k+1];
    J.init(); f_jpg = J.parse( B.p, uint(B.n) );
    px.add( f_jpg ? qword(J.F.w)*J.F.h : 0 ); co.add( f_jpg ? coefs_of( J.F ) : 0 );
    if( opt_v && f_jpg ) printf( "%s: %ux%u, %u bytes, %u of headers\n", B.name, J.F.w, J.F.h, uint(B.n), uint(J.H.n) );
    if( opt_v && !f_jpg ) printf( "%s: %u bytes\n", B.name, uint(B.n) );
    // Equal to one before it, or the same but for the headers?
    for( i=k; i && !same( B.p, B.n, F[i].p, F[i].n ); i-- );
    for( from=f_jpg ? k : 0; from && ((px.p[from-1]!=px.p[k]) || (co.p[from-1]!=co.p[k])); from-- );
    if( i || from ) {
      if( i ) from = i;
      if( opt_v ) printf( " of %s:\n", F[from].name );
      S.init( F[from].p, F[from].n ); make_of( S, B, J, f_jpg, best ); S.done();
    } else {
      make_of( A, B, J, f_jpg, best );
      m = others( px, k, at );
      for( i=0; (i<m) && (best.n>ENOUGH); i++ ) {
        const File& X = F[at[i]+1];
        if( opt_v ) printf( " %u bytes; of %s:\n", uint(best.n), X.name );
        S.init( X.p, X.n ); make_of( S, B, J, f_jpg, q ); S.done();
        if( q.n<best.n ) { Bytes t=best; best=q; q=t; from = at[i]+1; }
        q.done();
      }
    }
    J.done();
    if( n>1 ) { put_num( o, from ); put_num( o, best.n ); }
    o.put( best.p, best.n );
    if( opt_v && (n>1) ) printf( " %u bytes, made of %s\n", uint(best.n), F[from].name );
    best.done(); all += B.n;
  }
  j = restore( A, o.p, o.n, R ) && (R.n==n);
  for( i=0; j && (i<n); i++ ) j = same( R.p[i].p, R.p[i].n, F[i+1].p, F[i+1].n );
  if( j==0 ) { fprintf( stderr, "jpegdiff: internal error, %s is not written: it would not give the files again\n", name ); return 3; }
  if( may_write( name, o )==0 ) return 2;
  write_file( name, o );
  if( opt_v ) printf( "%s: %.0f -> %.0f bytes\n", name, double(all), double(o.n) );
  return 0;
}

static int cmd_d( const char* name1, const char* name, char** out, uint n ) {
  static Source A; byte *a,*d; size_t na,m,k=1; Vec<Bytes> R; uint i;
  a = read_file( name1, na ); d = read_file( name, m );
  if( (m<5) || ((d[0]!=MAGIC) && (d[0]!=MAGIC_N)) ) { fprintf( stderr, "jpegdiff: %s is not a file made by jpegdiff\n", name ); return 1; }
  if( d[0]==MAGIC_N ) { const byte* p = d+5; if( get_num( p, d+m, k )==0 ) k = 0; }
  if( k && (k!=n) ) { fprintf( stderr, "jpegdiff: %s has %.0f files, there %s %u name%s for them\n", name, double(k), n==1 ? "is" : "are", n, n==1 ? "" : "s" ); return 2; }
  A.init( a, na );
  if( (k==0) || !restore( A, d, m, R ) ) {
    fprintf( stderr, "jpegdiff: %s is damaged, or not made with %s\n", name, name1 );
    return 1;
  }
  for( i=0; i<n; i++ ) if( may_write( out[i], R.p[i] )==0 ) return 2;
  for( i=0; i<n; i++ ) write_file( out[i], R.p[i] );
  return 0;
}

static void usage( void ) {
  fprintf( stderr,
    "jpegdiff c [-n] [-v] file1.jpg file2.jpg ... file1to2.dif       makes the difference\n"
    "jpegdiff d [-n] file1.jpg file1to2.dif file2restored.jpg ...    makes file2 of it again\n"
    "\n"
    "There can be more than one file2 in a .dif, best with the biggest first.  \"d\"\n"
    "needs as many names, in the same order.\n"
    "\n"
    "-n  if a file to be written is there already leave it as it is, and return 2 if\n"
    "    there is something else in it\n"
    "-v  say how file2 is made of file1 (-v -v: and what else was tried)\n" );
}

int main( int argc, char** argv ) {
  int a; uint i,n=0,f_opt=1; char** f; File* F;
  if( (argc<2) || (strlen(argv[1])!=1) || ((argv[1][0]!='c') && (argv[1][0]!='d')) ) { usage(); return 2; }
  f = (char**)malloc( size_t(argc)*sizeof(char*) ); F = (File*)malloc( size_t(argc)*sizeof(File) );
  if( (f==0) || (F==0) ) out_of_memory();
  for( a=2; a<argc; a++ ) {
    if( f_opt && (argv[a][0]=='-') && argv[a][1] ) {
      if( strcmp( argv[a], "-v" )==0 ) opt_v++;
      else if( strcmp( argv[a], "-vv" )==0 ) opt_v = 2;
      else if( strcmp( argv[a], "-n" )==0 ) opt_n = 1;
      else if( strcmp( argv[a], "--" )==0 ) f_opt = 0;
      else { usage(); return 2; }
    } else f[n++] = argv[a];
  }
  if( n<3 ) { usage(); return 2; }
  init_tables(); CRC.init();
  if( argv[1][0]=='d' ) return cmd_d( f[0], f[1], f+2, n-2 );
  for( i=0; i<n-1; i++ ) F[i].name = f[i];
  return cmd_c( F, n-2, f[n-1] );
}
