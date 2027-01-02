// jpgfp -- fingerprints of JPEG images, for finding the ones that show the same
// thing: the copies, recompressed versions and thumbnails among what jpegdet
// got out of a stream.
//
//   jpgfp h <file.jpg | @list> ...       ->  a line for each file
//   jpgfp m <lines> [<file.jpg | @list> ...]
//                                        ->  which of them match each other, or
//                                            which of them match these files
//   jpgfp s <file.jpg | @list> ...       ->  the files, sorted by what can be made
//                                            of what, or a script for jpegdiff
//
// A line is
//
//   fingerprint  coefficient-hash.turn  WxH  name
//
// where the fingerprint is 24 hashes and up to 40 points.
//
// The coefficient hash is of the quantised DCT coefficients and the quantisation
// tables.  It is the same for files that hold the same data and so decode to the
// same pixels, however that data is coded: Huffman or arithmetic, sequential or
// progressive, with or without restarts, with whatever metadata.  It is also the
// same for one that jpegtran has rotated or mirrored, if it could do that to all
// of the image: of the hashes for the 8 ways to turn it this is the smallest.
// Which of them it was is the digit after it, so that both are equal only for
// two that are the same way up.
//
// The 24 hashes are of what the image looks like, of 8 hex digits each.  Any one
// of them that is the same, at the same place, in two files says that they show
// the same thing, so an index of the 24 columns is all it takes to look a file up.
// Two unrelated photographs have an equal one about once in 3 million pairs, or in
// half a million if either can be turned.
//
// The points are places in the image that stand out, with two hashes each of what
// it looks like around them (fppoint.inc).  The 24 are of all of the image or its
// middle, and become other ones when more than a few percent are cut off.  Of the
// points those that are left stay the same, and where they are tells which part of
// the image it is.  Lines without points, from before there were any, still work.
//
// Hashes and points are of the image as it is.  What they would be for a rotated
// or mirrored one follows from them, though, and "m" finds those too (see there).
//
// There are three kinds of the 24, 8 of each, which differ in the part they look
// at:
//
//   W  all of the image
//   S  the square in the middle: also a thumbnail with the sides cut off
//   P  the 16:9 strip in the middle: also one with black bars above and below,
//      or with the top and bottom cut off
//
// How one of the 24 is made:
//
//  1. The image, in grey, comes from the coefficients, at 1/8 scale if it is big
//     and up to 1/1 if it is small.  The grey is (R+2G+B)/4, which is as good as
//     any and the same with R and B swapped, as they are in old Photoshop's
//     thumbnails.  Black bars at two opposite sides are left out.
//  2. The part is averaged down to 32x32, whatever its shape, and the DCT of that
//     is taken.  Of it the 90 lowest frequencies are used, without the DC.  A
//     160x120 thumbnail has all of them.
//  3. They are weighted by frequency, which makes them about equally large in
//     the average photograph.
//  4. A hash has 10 digits of 3 bits.  Each looks at 4 of the 90, always the
//     same ones, and says which is the largest and what sign it has.  This is a
//     winner-take-all hash, the kind of minhash that fits values rather than
//     sets.  Brightness and contrast do not matter to it, and noise only when it
//     is a close call.
//  5. Hashes come in pairs.  The second looks at the same coefficients as the
//     first, with the horizontal and vertical frequencies swapped.
//
// A hash of which too many digits had only noise to go by is xxxxxxxx.  An image
// of one colour, or of stripes, has nothing else.
//
// It is all in integers, so that every build gets the same fingerprints.  Any
// change to a constant here makes other ones, and lines made before useless.

#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <stdarg.h>   // for pjpg0::pf()
#include <ctype.h>
#include <math.h>
#include <new>
#include <sys/stat.h>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>  // file_id()
#undef near
#undef far
#include <io.h>       // _findfirst
#include <fcntl.h>
#endif

#include "common.inc"
#include "coro3b.inc"
#include "cinfo.inc"
#include "jstd.inc"

#define PJPG_COEFS    // have the entropy decoder keep what it reads (coefs.inc)
#include "pjpg0j.inc"
#include "pjpg1.inc"

enum {
  FP_KINDS = 3,         // W, S, P
  FP_HASH  = 8,         // hashes of a kind
  FP_DIG   = 10,        // digits in a hash
  FP_ALL   = FP_KINDS*FP_HASH,
  FP_PICK  = 4,         // coefficients a digit looks at
  FP_GRID  = 32,
  FP_FREQ  = 12,        // frequencies u+v up to this
  FP_COEF  = 90,        // which are this many
  FP_WEAK  = 3,         // more digits than this without a signal make a hash void
  FP_SIGNAL = 3,        // which is a coefficient of this size, noise being about 1
  FP_MATCH = 60,        // percent of a kind's digits that match in a match
  FP_POINTS = 40,       // points of an image, at most
  FP_PLACE = 4096,      // where they are is in this part of the longer side
  FP_SIZE0 = 192,       // and their size is 16*log2 of the part of it, plus this
  FP_NEAR  = 17,        // of 20 digits: points that may be the same
  FP_LOOSE = 10,        // and if they are at the same place
  FP_PLACED = 25,       // the score for points that makes a match, see place()
  FP_SHARE = 30,        // and the percent of the digits of those points that match
  PXS      = 6,         // fraction bits of a pixel
  GRS      = 6,         // and more of a grid cell
};

#define FP_VOID 0xFFFFFFFFu

// A malloc'd array that grows.
template <typename T> struct Vec {
  T*     p;
  size_t n, cap;
  void init( void ) { p=0; n=0; cap=0; }
  void done( void ) { free(p); init(); }
  T* add( const T& x ) {
    if( n==cap ) {
      size_t c = cap ? cap*2 : 64;
      T* q = (T*)realloc( p, c*sizeof(T) );
      if( q==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
      p = q; cap = c;
    }
    p[n] = x;
    return &p[n++];
  }
};

struct FP {
  uint  hs[FP_ALL];     // or FP_VOID
  uint  f_bad;          // damaged or cut short
  uint  w,h;
  qword coef;
  uint  turn;           // which way to turn it, for that coef
};

struct Point {
  word  x,y;            // in FP_PLACE of the longer side
  byte  s;
  uint  h[2];           // two hashes, the second with u and v swapped
};

struct FPP : FP {
  uint  np;
  Point pt[FP_POINTS];
};

//=============================================================================
// From the coefficients to the fingerprint.
//=============================================================================

// A plane of the image, scaled down, with PXS fraction bits at 8 bits per sample.
// A pixel of it is ux x uy units and all of the image tx x ty, which can be less
// than all of the last pixel.  A unit is 1/UNIT of a pixel of the image; so many
// that a sample of any component, half of a border, 1/16 and 1/32 are whole.
enum { UNIT = 12*2*16*FP_GRID };

struct Plane {
  int*  p;
  uint  w,h;
  sqword ux,uy,tx,ty;
};

struct Box { sqword x0,x1,y0,y1; };

struct Hasher {
  int cos_g[FP_FREQ+1][FP_GRID];           // the DCT of the grid
  int cos_b[9][8][8];                      // the inverse one of 1, 2, 4, 8 coefficients
  int wt[FP_COEF];
  sqword sig[FP_COEF];                     // the least that is a signal, weighted
  byte fu[FP_COEF], fv[FP_COEF];           // which frequency coefficient i is
  byte pick[FP_ALL*FP_DIG][FP_PICK];
  byte odd[FP_ALL*FP_DIG][FP_PICK];        // is fu odd 1, is fv 2

  static int rnd( double x ) { return int(floor(x+0.5)); }

  void init( void ) {
    const double pi = 3.14159265358979323846;
    byte  pool[FP_COEF], turned[FP_COEF];
    uint  u,v,x,n,i,j,k,left;
    qword s;

    for( u=0; u<=FP_FREQ; u++ ) for( x=0; x<FP_GRID; x++ )
      cos_g[u][x] = rnd( 16384*cos( pi*(2*x+1)*u/(2*FP_GRID) ) );
    for( n=1; n<=8; n*=2 ) for( u=0; u<n; u++ ) for( x=0; x<n; x++ )
      cos_b[n][u][x] = rnd( 4096*cos( pi*(2*x+1)*u/(2*n) )*sqrt( (u?2.0:1.0)/8 ) );
    for( i=0,u=0; u<=FP_FREQ; u++ ) for( v=0; u+v<=FP_FREQ; v++ ) if( u+v ) {
      fu[i] = byte(u); fv[i] = byte(v);
      // the first row and column of the DCT have sqrt(1/2) of the others' scale
      wt[i] = rnd( 256*sqrt( double(u*u+v*v)*((u&&v)?2:1) ) );
      sig[i++] = sqword(FP_SIGNAL)*rnd( 256*sqrt( double(u*u+v*v)*2 ) ) << (16+PXS+GRS);
    }

    for( i=0; i<FP_COEF; i++ ) for( j=0; j<FP_COEF; j++ ) if( (fu[i]==fv[j]) && (fv[i]==fu[j]) ) turned[i] = byte(j);

    // Each coefficient is looked at as often as any other: they are dealt out
    // from a shuffled pack, and then from the next one.  That is for the even
    // hashes.  The odd ones look at the same with u and v swapped.
    for( i=0,left=0,s=0; i<FP_ALL*FP_DIG; i++ ) for( j=0; j<FP_PICK; ) {
      if( (i/FP_DIG)&1 ) { pick[i][j] = turned[pick[i-FP_DIG][j]]; j++; continue; }
      if( left==0 ) for( ; left<FP_COEF; left++ ) pool[left] = byte(left);
      k = uint( pjpg::cf_mix( s++ ) % left );
      for( x=0; x<j; x++ ) if( pick[i][x]==pool[k] ) break;
      if( x<j ) { if( left<=j ) left = 0; continue; }     // has it already
      pick[i][j++] = pool[k];
      pool[k] = pool[--left];
    }
    for( i=0; i<FP_ALL*FP_DIG; i++ ) for( j=0; j<FP_PICK; j++ ) odd[i][j] = byte( (fu[pick[i][j]]&1) + (fv[pick[i][j]]&1)*2 );
  }

  // Which digits of hash n change their sign when the image is mirrored: bit 0 of
  // a digit is set for those that do left to right, and bit 1 top to bottom.
  uint signs( uint n, uint h ) const {
    uint q,r = 0;
    if( h==FP_VOID ) return 0;
    for( q=0; q<FP_DIG; q++ ) r = r*8 + odd[n*FP_DIG+q][ (h>>((FP_DIG-1-q)*3+1))&3 ];
    return r;
  }

  // Not clipped to what a pixel can be, as at 1/8 that would do nothing, and all
  // scales should be alike.  Damaged ones go further than this, though.
  static int pixel( sqword v ) {
    const int m = 512<<PXS;
    return v<-m ? -m : v>m ? m : int(v);
  }

  // Component c of the image, scaled down.
  static uint shrink( pjpg& P, uint c, const Hasher& H, Plane& L ) {
    jpeg_component_info& ci = P.cf_f.ci[c];
    uint step,x,y,i,j,u,v,r;
    int  sh = P.cf_f.prec-8;

    // A component that no scan has can be declared any way.
    if( (ci.h_samp_factor<1) || (ci.v_samp_factor<1) || (ci.width_in_blocks==0) || (ci.height_in_blocks==0) ) return 0;
    if( P.cf_f.ll ) {
      uint m = P.cf_f.w<P.cf_f.h ? P.cf_f.w : P.cf_f.h;
      step = m/128; if( step<1 ) step = 1;
      L.w = (ci.width_in_blocks+step-1)/step;
      L.h = (ci.height_in_blocks+step-1)/step;
    } else {
      r = P.cf_r; step = 8/r;
      L.w = ci.width_in_blocks*r;
      L.h = ci.height_in_blocks*r;
    }
    L.p = (int*)malloc( size_t(L.w)*L.h*sizeof(int) );
    if( L.p==0 ) return 0;
    L.ux = sqword(step)*P.cf_f.maxh*(UNIT/ci.h_samp_factor);
    L.uy = sqword(step)*P.cf_f.maxv*(UNIT/ci.v_samp_factor);
    L.tx = sqword(P.cf_f.w)*UNIT;
    L.ty = sqword(P.cf_f.h)*UNIT;

    if( P.cf_f.ll ) {
      for( y=0; y<L.h; y++ ) for( x=0; x<L.w; x++ ) {
        sqword s = 0; uint n = 0;
        for( j=y*step; (j<(y+1)*step) && (j<ci.height_in_blocks); j++ )
          for( i=x*step; (i<(x+1)*step) && (i<ci.width_in_blocks); i++,n++ ) s += P.cf_pl[c][ size_t(j)*P.cf_pw[c] + i ];
        s <<= PXS;
        s = sh<0 ? s<<-sh : s>>sh;
        L.p[ size_t(y)*L.w + x ] = pixel( s/n );
      }
      return 1;
    }

    const int (*t)[8] = H.cos_b[r];
    for( y=0; y<ci.height_in_blocks; y++ ) for( x=0; x<ci.width_in_blocks; x++ ) {
      const int* b = P.cf_lo[c] + (size_t(y)*ci.width_in_blocks+x)*r*r;
      int* o = L.p + size_t(y)*r*L.w + x*r;
      sqword a[8][8];
      for( v=0; v<r; v++ ) for( i=0; i<r; i++ )
        for( a[v][i]=0,u=0; u<r; u++ ) a[v][i] += sqword(b[v*r+u])*P.cf_q[c][v*8+u]*t[u][i];
      for( j=0; j<r; j++ ) for( i=0; i<r; i++ ) {
        sqword s = 0;
        for( v=0; v<r; v++ ) s += a[v][i]*t[v][j];
        s >>= 24-PXS+sh;
        o[ size_t(j)*L.w + i ] = pixel( s + (128<<PXS) );
      }
    }
    return 1;
  }

  enum { CS_FIRST, CS_RGB, CS_CMYK, CS_YCCK, CS_MEAN };

  // What the components are, by libjpeg's rules.
  static uint colours( pjpg& P ) {
    uint n = P.cf_f.nc, f_same = 1, c;
    for( c=1; (c<n) && (c<4); c++ )
      f_same &= (P.cf_f.ci[c].h_samp_factor==P.cf_f.ci[0].h_samp_factor) &&
                (P.cf_f.ci[c].v_samp_factor==P.cf_f.ci[0].v_samp_factor);
    if( n==3 ) {
      if( P.cf_f.ll ) return f_same && !P.saw_JFIF_marker ? CS_RGB : CS_FIRST;
      if( P.saw_JFIF_marker || !f_same ) return CS_FIRST;
      if( P.saw_Adobe_marker ) return P.Adobe_transform ? CS_FIRST : CS_RGB;
      return (P.cf_f.ci[0].component_id=='R') && (P.cf_f.ci[1].component_id=='G') &&
             (P.cf_f.ci[2].component_id=='B') ? CS_RGB : CS_FIRST;
    }
    if( (n==4) && P.saw_Adobe_marker ) return P.Adobe_transform ? CS_YCCK : CS_CMYK;
    // a camera's raw data: its colours are next to each other
    if( (n==2) || (n==4) ) return f_same ? CS_MEAN : CS_FIRST;
    return CS_FIRST;
  }

  // As many pixels as A has: components of CMYK may be subsampled, too.
  static uint like( Plane& L, const Plane& A ) {
    uint x,y,i,j; int* p;
    if( (L.w==A.w) && (L.h==A.h) && (L.ux==A.ux) && (L.uy==A.uy) ) return 1;
    p = (int*)malloc( size_t(A.w)*A.h*sizeof(int) ); if( p==0 ) return 0;
    for( y=0; y<A.h; y++ ) {
      j = uint( (y*A.uy+A.uy/2)/L.uy ); if( j>=L.h ) j = L.h-1;
      for( x=0; x<A.w; x++ ) { i = uint( (x*A.ux+A.ux/2)/L.ux ); p[ size_t(y)*A.w+x ] = L.p[ size_t(j)*L.w + (i<L.w ? i : L.w-1) ]; }
    }
    free( L.p ); L.p = p; L.w = A.w; L.h = A.h; L.ux = A.ux; L.uy = A.uy;
    return 1;
  }

  // The grey image: plane A, plus Cb of plane B, if there is one, at 69/256.
  // That is what (R+2G+B)/4 is, but for 1/150 of Cr.  0 out of memory.
  uint planes( pjpg& P, Plane& A, Plane& B ) {
    Plane T[4];
    uint  cs,n,c,ok;
    size_t i,m;

    cs = colours( P );
    memset( T, 0, sizeof(T) );
    memset( &B, 0, sizeof(B) );
    n = cs==CS_FIRST ? 1 : P.cf_f.nc;
    for( ok=1,c=0; c<n; c++ ) if( ok ) ok = shrink( P, c, *this, T[c] );
    A = T[0];
    if( ok && (cs==CS_FIRST) && (P.cf_f.nc==3) ) ok = shrink( P, 1, *this, B );
    if( ok && n>1 ) for( c=1; c<n; c++ ) if( ok ) ok = like( T[c], A );
    if( ok && n>1 ) for( m=size_t(A.w)*A.h,i=0; i<m; i++ ) {
      int& o = A.p[i];
      #define S(c) (T[c].p[i])
      switch( cs ) {
      case CS_RGB:  o = (S(0)+2*S(1)+S(2)) >> 2; break;
      // Adobe's CMYK is stored inverted, as the light each ink lets through.
      case CS_CMYK: o = pixel( sqword((S(0)+2*S(1)+S(2))>>2)*S(3) / (255<<PXS) ); break;
      case CS_YCCK: o += ((S(1)-(128<<PXS))*69) >> 8;
                    o = pixel( sqword((255<<PXS)-o)*S(3) / (255<<PXS) ); break;
      case CS_MEAN: for( c=1; c<n; c++ ) o += S(c);
                    o /= int(n); break;
      }
      #undef S
    }
    for( c=1; c<4; c++ ) free( T[c].p );
    return ok;
  }

  // Leave out of [from,to) black bars at both ends of the lines or, with f_col,
  // columns.
  static void trim( const Plane& L, uint f_col, sqword& from, sqword& to ) {
    // without what is only there to make up whole blocks
    uint   w = uint((L.tx+L.ux-1)/L.ux), h = uint((L.ty+L.uy-1)/L.uy);
    if( w>L.w ) w = L.w;
    if( h>L.h ) h = L.h;
    uint   n = f_col ? w : h, m = f_col ? h : w, a,x,k,dark,pass[2],lo,hi;
    sqword unit = f_col ? L.ux : L.uy, s;
    for( k=0; k<2; k++ ) for( pass[k]=0; pass[k]<n; pass[k]++ ) {
      a = k ? n-1-pass[k] : pass[k];
      for( x=0,dark=0,s=0; x<m; x++ ) {
        int v = f_col ? L.p[ size_t(x)*L.w + a ] : L.p[ size_t(a)*L.w + x ];
        s += v; dark += v<=(48<<PXS);
      }
      if( (s>sqword(m)*(20<<PXS)) || (dark*32<m*31) ) break;
    }
    // Two of them, about as wide, with an image left.
    lo = pass[0]<pass[1] ? pass[0] : pass[1]; hi = pass[0]+pass[1]-lo;
    if( (lo<2) || (hi-lo > (hi/4>2 ? hi/4 : 2)) || (lo+hi>=n*4/5) ) return;
    from = pass[0]*unit;
    if( (n-pass[1])*unit<to ) to = (n-pass[1])*unit;
  }

  // The averages of some equal parts, cells of them, of [from,to) of a line, as weights: part
  // i is wt[k] of pixel at[k], for k from ofs[i].
  struct Part { uint at; sqword wt; };
  static sqword parts( Vec<Part>& v, uint* ofs, sqword from, sqword to, sqword unit, uint n, uint cells ) {
    sqword len = (to-from)/cells, a, b, e;
    uint i; Part p;
    v.n = 0;
    for( i=0; i<cells; i++ ) {
      ofs[i] = uint(v.n);
      for( a=from+len*i, b=a+len; a<b; a=e ) {
        p.at = uint(a/unit);
        e = sqword(p.at+1)*unit;
        if( e>b ) e = b;
        p.wt = e-a;
        if( p.at>=n ) p.at = n-1;
        v.add( p );
      }
    }
    ofs[cells] = uint(v.n);
    return len;
  }

  Vec<Part> X,Y;

  // Box b of plane L times mul/256, added to g.
  void grid( const Plane& L, const Box& b, int mul, sqword g[FP_GRID][FP_GRID] ) {
    uint ox[FP_GRID+1], oy[FP_GRID+1], i,j,k,l;
    sqword lx,ly,t[FP_GRID];
    lx = parts( X, ox, b.x0, b.x1, L.ux, L.w, FP_GRID );
    ly = parts( Y, oy, b.y0, b.y1, L.uy, L.h, FP_GRID );
    for( j=0; j<FP_GRID; j++ ) {
      memset( t, 0, sizeof(t) );
      for( l=oy[j]; l<oy[j+1]; l++ ) {
        const int* p = L.p + size_t(Y.p[l].at)*L.w;
        for( i=0; i<FP_GRID; i++ ) {
          sqword s = 0;
          for( k=ox[i]; k<ox[i+1]; k++ ) s += p[X.p[k].at]*X.p[k].wt;
          t[i] += s*(1<<GRS)/lx*Y.p[l].wt;
        }
      }
      for( i=0; i<FP_GRID; i++ ) g[j][i] += t[i]/ly*mul/256;
    }
  }

  // The FP_HASH hashes of one kind from its grid.
  void hashes( const sqword g[FP_GRID][FP_GRID], uint kind, uint* h ) const {
    sqword t[FP_FREQ+1][FP_GRID], c[FP_COEF], m, s;
    uint  i,j,k,n,q,weak;
    for( k=0; k<=FP_FREQ; k++ ) for( i=0; i<FP_GRID; i++ )
      for( t[k][i]=0,j=0; j<FP_GRID; j++ ) t[k][i] += g[j][i]*cos_g[k][j];
    for( n=0; n<FP_COEF; n++ ) {
      for( c[n]=0,i=0; i<FP_GRID; i++ ) c[n] += t[fv[n]][i]*cos_g[fu[n]][i];
      c[n] = (c[n]>>16)*wt[n];
    }
    for( n=0; n<FP_HASH; n++ ) {
      for( h[n]=0,weak=0,q=0; q<FP_DIG; q++ ) {
        const byte* a = pick[(kind*FP_HASH+n)*FP_DIG+q];
        for( k=0,m=-1,i=0; i<FP_PICK; i++ ) {
          s = c[a[i]]; if( s<0 ) s = -s;
          if( s>m ) { m = s; k = i; }
        }
        h[n] = h[n]*8 + k*2 + (c[a[k]]<0);
        weak += m<sig[a[k]];
      }
      if( weak>FP_WEAK ) h[n] = FP_VOID;
    }
  }

  // The fingerprint of what P has just parsed.  0 out of memory.
  uint make( pjpg& P, FPP& F );
};

#include "fppoint.inc"

static Points PT;

uint Hasher::make( pjpg& P, FPP& F ) {
  sqword g[FP_GRID][FP_GRID], w,h,lo,sh;
  Plane A,B;
  Box   b,k;
  uint  i,ok;

  if( P.cf_fail ) return 0;
  ok = planes( P, A, B );
  if( ok ) {
    b.x0 = b.y0 = 0; b.x1 = A.tx; b.y1 = A.ty;
    trim( A, 1, b.x0, b.x1 );
    trim( A, 0, b.y0, b.y1 );
    w = b.x1-b.x0; h = b.y1-b.y0;
    lo = w>h ? w : h; sh = w>h ? h : w;
    for( i=0; i<FP_KINDS; i++ ) {
      sqword l = lo, s = sh;
      if( i==1 ) l = s;
      if( i==2 ) { if( lo/16*9<=sh ) s = lo/16*9; else l = sh/9*16; }
      sqword kw = w>=h ? l : s, kh = w>=h ? s : l;
      k.x0 = b.x0+(w-kw)/2; k.x1 = k.x0+kw;
      k.y0 = b.y0+(h-kh)/2; k.y1 = k.y0+kh;
      memset( g, 0, sizeof(g) );
      grid( A, k, 256, g );
      if( B.p ) grid( B, k, 69, g );
      hashes( g, i, F.hs+i*FP_HASH );
    }
    PT.find( A, B, b, F );
  }
  free( A.p ); free( B.p );
  return ok;
}

//=============================================================================
// Files
//=============================================================================

static pjpg   P;
static Hasher HS;
static byte   inpbuf[1<<16];
static byte   outbuf[16];          // pjpg never writes, but the pin must be valid

static void parse1( FILE* f ) {
  uint r,l;
  rewind( f );
  P.coro_init();
  P.level          = 0;
  P.sub            = 0;
  P.f_segs         = 0;
  P.f_entropy      = 1;
  P.f_quiet        = 1;
  P.f_stop_at_eoi  = 1;            // the main image is the first, and all of it
  P.f_bail_on_err  = 1;
  P.f_stop_at_soi2 = 1;
  P.f_stray_soi    = 1;
  P.f_check_scans  = 0;
  P.addout( outbuf, uint(sizeof(outbuf)) );
  P.stream_base = 0;
  P.addinp( inpbuf, 0 );
  while( (r=P.coro_call( &P ))==1 ) {
    l = uint( fread( inpbuf, 1, sizeof(inpbuf), f ) );
    if( l==0 ) P.f_quit = 1;
    P.feed( inpbuf, l );
  }
}

// The fingerprint of a file.  Returns 0 if it has one, or else why not.
static const char* make_fp( FILE* f, FPP& F ) {
  const char* why = 0;

  P.dnl_hint = 0; P.jl_cs = 0;
  parse1( f );
  // The height came after the data, or a JPEG-LS scan can be read two ways: see
  // jpegdet's probe().
  if( P.f_dnl && P.dnl_lines && (P.n_frame==1) ) { P.dnl_hint = P.dnl_lines; parse1( f ); }
  if( P.jl_low && P.n_scan_bad ) {
    P.jl_cs = 1; parse1( f );
    if( P.n_scan_bad ) { P.jl_cs = 0; parse1( f ); }
  }

  memset( &F, 0, sizeof(F) );
  F.f_bad = P.n_scan_bad || P.n_rst_bad || !P.eoi_reached || P.fatal_for_decoding() || (P.n_scan_dec!=P.n_scan);
  if( !P.saw_SOF )                              why = "no image in it";
  else if( P.sof_hier || P.sof_diff || P.f_hier_seen ) why = "hierarchical, not supported";
  else if( !P.cf_on || (P.n_scan_dec==0) )      why = "no scan that can be decoded";
  else if( !HS.make( P, F ) )                   why = P.cf_fail ? "out of memory" : "a component is missing, or out of memory";
  if( why ) return why;
  F.w = P.cf_f.w; F.h = P.cf_f.h;
  F.coef = P.cf_hash( F.turn );
  return 0;
}

// The same file can be there many times.  What the first of them has is kept, and a
// file with as many bytes as one of these is compared with it before anything else:
// first by a sum, as there can be many with that size, and then all of it.
struct Seen {
  FPP    F;
  char*  name;
  const char* why;           // it has no fingerprint
  qword  bytes,sum;
  uint   f_sum;              // 1 if there is that sum
  uint   next;               // another one, with the same bits of bytes; ~0u if none
  uint   f_item;             // for s
};
static Vec<Seen> seen;
static uint seen_at[1<<16];  // number+1 of the last

// To the end and back.  ~0 if it is no file that this can be done with.
static qword file_size( FILE* f ) {
  sqword n;
#ifdef _WIN32
  n = _fseeki64( f, 0, SEEK_END ) ? -1 : _ftelli64( f );
#else
  n = fseeko( f, 0, SEEK_END ) ? -1 : sqword(ftello( f ));
#endif
  rewind( f );
  return qword(n);
}

static qword sum_of( FILE* f ) {
  static qword a[1<<13]; size_t i,n; qword s=0;
  while( (n=fread( a, 1, sizeof(a), f ))>0 ) {
    if( n<sizeof(a) ) memset( (byte*)a+n, 0, sizeof(a)-n );
    for( i=0; i<(n+7)/8; i++ ) { s = (s^a[i])*0x9E3779B97F4A7C15ull; s ^= s>>32; }
  }
  rewind( f );
  return s;
}

// Is f the same as t?  sum: of f, if f_sum.
static uint is_same( FILE* f, Seen& t, qword& sum, uint& f_sum ) {
  static byte a[1<<16], b[1<<16]; size_t n,m; FILE* g;
  if( f_sum && t.f_sum && (t.sum!=sum) ) return 0;
  if( (g=fopen( t.name, "rb" ))==0 ) return 0;
  if( f_sum==0 ) { sum = sum_of( f ); f_sum = 1; }
  if( t.f_sum==0 ) { t.sum = sum_of( g ); t.f_sum = 1; }
  if( t.sum!=sum ) { fclose( g ); return 0; }
  do { n = fread( a, 1, sizeof(a), f ); m = fread( b, 1, sizeof(b), g ); } while( n && (n==m) && (memcmp( a, b, n )==0) );
  m |= n | uint(ferror( f )) | uint(ferror( g ));
  fclose( g ); rewind( f );
  return m==0;
}

// Which one of these a file is; ~0u if it cannot be read.  f_again: there was one before.
static uint look( const char* name, uint& f_again ) {
  uint i; Seen t; FILE* f = fopen( name, "rb" );
  f_again = 0;
  if( f==0 ) { fprintf( stderr, "jpgfp: cannot read %s\n", name ); return ~0u; }
  t.bytes = file_size( f ); t.f_sum = 0; t.sum = 0;
  uint& last = seen_at[ (t.bytes^(t.bytes>>16))&0xFFFF ];
  if( t.bytes && (t.bytes!=~qword(0)) ) for( i=last-1; i!=~0u; i=seen.p[i].next )
    if( (seen.p[i].bytes==t.bytes) && is_same( f, seen.p[i], t.sum, t.f_sum ) ) { fclose( f ); f_again = 1; return i; }
  t.why = make_fp( f, t.F );
  fclose( f );
  t.name = (char*)malloc( strlen(name)+1 );
  if( t.name==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
  strcpy( t.name, name );
  t.f_item = 0; t.next = last-1; last = uint(seen.n)+1;
  seen.add( t );
  return last-1;
}

// The fingerprint of a file.  Returns 0 if it cannot have one, and says why.
static uint file_fp( const char* name, FPP& F ) {
  uint f_again; const uint i = look( name, f_again );
  if( i==~0u ) return 0;
  const Seen& Q = seen.p[i]; F = Q.F;
  if( Q.why ) fprintf( stderr, "jpgfp: %s: %s\n", name, Q.why );
  return Q.why==0;
}

// The hashes of a kind have dots between them, and the kinds dashes.  The points
// come after another dash, as one number each: x, y, size, and the hashes.
static void put_line( FILE* g, const FPP& F, const char* name ) {
  uint i;
  for( i=0; i<FP_ALL; i++ ) {
    if( i ) putc( i%FP_HASH ? '.' : '-', g );
    if( F.hs[i]==FP_VOID ) fputs( "xxxxxxxx", g ); else fprintf( g, "%08X", F.hs[i] );
  }
  for( i=0; i<F.np; i++ ) fprintf( g, "%c%03X%03X%02X%08X%08X", i ? '.' : '-', F.pt[i].x, F.pt[i].y, F.pt[i].s, F.pt[i].h[0], F.pt[i].h[1] );
  fprintf( g, " %08X%08X.%u %ux%u%s %s\n", uint(F.coef>>32), uint(F.coef), F.turn, F.w, F.h, F.f_bad ? "!" : "", name );
}

static uint get_line( const char* s, FPP& F, const char*& name ) {
  uint i,hi,lo,x,y,z; int n;
  memset( &F, 0, sizeof(F) );
  for( i=0; i<FP_ALL; i++ ) {
    if( i && (*s++!=(i%FP_HASH ? '.' : '-')) ) return 0;
    if( strncmp( s, "xxxxxxxx", 8 )==0 ) F.hs[i] = FP_VOID;
    else if( (strspn( s, "0123456789ABCDEFabcdef" )!=8) || (sscanf( s, "%8X", &F.hs[i] )!=1) || (F.hs[i]>>(3*FP_DIG)) ) return 0;
    s += 8;
  }
  for( F.np=0; *s==(F.np ? '.' : '-'); F.np++,s+=24 ) {
    if( (F.np==FP_POINTS) || (strspn( ++s, "0123456789ABCDEFabcdef" )!=24) ) return 0;
    Point& p = F.pt[F.np];
    sscanf( s, "%3X%3X%2X%8X%8X", &x, &y, &z, &p.h[0], &p.h[1] ); p.x = word(x); p.y = word(y); p.s = byte(z);
    if( (p.h[0]|p.h[1])>>(3*FP_DIG) ) return 0;
  }
  n = 0;
  if( (sscanf( s, " %8X%8X.%1u %ux%u%n", &hi, &lo, &F.turn, &F.w, &F.h, &n )!=5) || (n==0) || (F.turn>7) ) return 0;
  if( (F.w==0) || (F.h==0) ) return 0;
  F.coef = (qword(hi)<<32) | lo;
  s += n;
  if( *s=='!' ) { F.f_bad = 1; s++; }
  if( *s++!=' ' ) return 0;
  name = s;
  return 1;
}

// A line of f without its end, however long.  0 at the end of the file.
static uint read_line( FILE* f, Vec<char>& v ) {
  int c;
  v.n = 0;
  while( (c=getc(f))!=EOF ) { if( c=='\n' ) break; v.add( char(c) ); }
  if( (c==EOF) && (v.n==0) ) return 0;
  if( v.n && (v.p[v.n-1]=='\r') ) v.n--;
  v.add( 0 );
  return 1;
}

typedef void (*file_fn)( const char* name, void* arg );

// An argument: a file, the files named in @list, or where the shell leaves it to
// us a pattern.
static uint each_file( const char* a, file_fn fn, void* arg ) {
  if( a[0]=='@' ) {
    FILE* f = strcmp( a, "@-" ) ? fopen( a+1, "rb" ) : stdin;
    Vec<char> v;
    if( f==0 ) { fprintf( stderr, "jpgfp: cannot read %s\n", a+1 ); return 0; }
    v.init();
    while( read_line( f, v ) ) if( v.p[0] ) fn( v.p, arg );
    v.done();
    if( f!=stdin ) fclose( f );
    return 1;
  }
#ifdef _WIN32
  if( strpbrk( a, "*?" ) ) {
    struct _finddata_t d;
    char  path[1024];
    size_t n = strlen(a);
    intptr_t h = _findfirst( a, &d );
    if( h==-1 ) { fprintf( stderr, "jpgfp: no files match %s\n", a ); return 0; }
    while( n && (a[n-1]!='\\') && (a[n-1]!='/') && (a[n-1]!=':') ) n--;
    do {
      if( d.attrib & _A_SUBDIR ) continue;
      if( snprintf( path, sizeof(path), "%.*s%s", int(n), a, d.name )<int(sizeof(path)) ) fn( path, arg );
    } while( _findnext( h, &d )==0 );
    _findclose( h );
    return 1;
  }
#endif
  fn( a, arg );
  return 1;
}

//=============================================================================
// h: hash
//=============================================================================

static uint n_fail;

static void hash_file( const char* name, void* ) {
  FPP F;
  if( file_fp( name, F ) ) put_line( stdout, F, name ); else n_fail++;
}

static int finish( void ) {
  if( fflush( stdout ) || ferror( stdout ) ) { fprintf( stderr, "jpgfp: write error\n" ); return 2; }
  return n_fail ? 1 : 0;
}

static int cmd_h( int argc, char** argv ) {
  int i;
  for( i=0; i<argc; i++ ) if( !each_file( argv[i], hash_file, 0 ) ) n_fail++;
  return finish();
}

//=============================================================================
// m: match
//
// Any one hash the same is a match by itself, but the digits say more than that.
// Two images match when at least opt_min percent of the digits do, of all the
// hashes of one kind.  Unrelated ones have about 1 in 7 the same by chance, the
// same image at another quality nearly all, a thumbnail most.  This finds more
// than equal hashes would, and has fewer false ones.
//
// With opt_equal it does go by equal hashes, and takes that many.
//
// One of the two can be turned or mirrored.  Its fingerprint tells what that of
// the image turned any other way would be:
//
//  - Mirrored, the odd frequencies in that direction change their sign, and so
//    do the digits that found one of those the largest.
//  - Transposed, u and v are swapped, and the hashes of a pair change places,
//    as one looks at what the other does with these swapped.
//
// To not have to compare all with all, one half of some hash has to be the same,
// 5 digits.  Those that belong together practically always have that.  What is
// looked up is the smallest of the 4 that a half can be when mirrored, in one
// table for both hashes of a pair, so that all 8 ways are in the same place.
//=============================================================================

struct Item {
  FP     F;                  // turned, by g, so that all 8 ways have the same
  uint   sg[FP_ALL];         // Hasher::signs() of F.hs
  char*  name;
  byte   g;
  byte   f_query;            // a file named on the command line
  uint   next;               // another one with the same fingerprint
  uint   last;               // and the last of them; the files named come after others
  uint   head;               // and the first
  uint   pt,np;              // its points, in pts[]: as they are, not turned by g
  qword  bytes;              // for s: the size of the file, 0 if it is damaged
  qword  id[2];              //   and which one it is
};

struct Spot { Point p; uint sg[2]; };                        // and Points::signs()
static Vec<Spot> pts;

static Vec<Item> it;
static uint opt_min, opt_equal, opt_upright, opt_placed = FP_PLACED;

// Ways to turn an image, numbered as in coefs.inc, with jpegtran's names.
static const char* const turn_name[8] = { "-", "fliph", "flipv", "rot180", "transpose", "rot90", "rot270", "transverse" };
static byte turn_mul[8][8];  // [a][b] is a after b
static byte turn_inv[8];

static void init_turns( void ) {
  int  to[8][2], g,a,b,x,y;
  for( g=0; g<8; g++ ) {     // where they put (1,2)
    x = g&4 ? 2 : 1; y = 3-x;
    to[g][0] = g&1 ? -x : x; to[g][1] = g&2 ? -y : y;
  }
  for( a=0; a<8; a++ ) for( b=0; b<8; b++ ) {
    x = to[b][a&4 ? 1 : 0]; y = to[b][a&4 ? 0 : 1];
    if( a&1 ) x = -x;
    if( a&2 ) y = -y;
    for( g=0; g<8; g++ ) if( (to[g][0]==x) && (to[g][1]==y) ) turn_mul[a][b] = byte(g);
    if( turn_mul[a][b]==0 ) turn_inv[a] = byte(b);
  }
}

// A hash with the signs changed that sg has for mirroring by f.
static uint mirror( uint h, uint sg, uint f ) {
  if( f&1 ) h ^= sg & 0x09249249;
  if( f&2 ) h ^= (sg>>1) & 0x09249249;
  return h;
}

// Hash n of the image turned by g.
static uint turned( const Item& A, uint n, uint g ) {
  if( g&4 ) { n ^= 1; g = (g&4) | (g&1)<<1 | (g>>1&1); }    // the signs are of before it
  return A.F.hs[n]==FP_VOID ? FP_VOID : mirror( A.F.hs[n], A.sg[n], g );
}

static void add_item( const FPP& F, const char* name, uint f_query ) {
  Item  t,b; Spot s;
  uint  i,g,x,y;
  t.F = F; t.f_query = byte(f_query); t.next = t.last = ~0u; t.g = 0; t.bytes = t.id[0] = t.id[1] = 0;
  t.name = (char*)malloc( strlen(name)+1 );
  if( t.name==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
  strcpy( t.name, name );
  t.pt = uint(pts.n); t.np = F.np; t.head = uint(it.n);
  for( i=0; i<F.np; i++ ) {
    s.p = F.pt[i]; for( x=0; x<2; x++ ) s.sg[x] = PT.signs( x, s.p.h[x] );
    for( pts.add( s ), x=uint(pts.n)-1; (x>t.pt) && (pts.p[x-1].p.x>s.p.x); x-- ) pts.p[x] = pts.p[x-1];     // by x
    pts.p[x] = s;
  }
  for( i=0; i<FP_ALL; i++ ) t.sg[i] = HS.signs( i, F.hs[i] );
  for( b=t,g=1; g<8; g++ ) {
    for( i=0,x=0,y=0; (i<FP_ALL) && (x==y); i++ ) { x = turned( t, i, g ); y = b.F.hs[i]; }
    if( x<y ) for( b.g=byte(g),i=0; i<FP_ALL; i++ ) b.F.hs[i] = turned( t, i, g );
  }
  for( i=0; i<FP_ALL; i++ ) b.sg[i] = HS.signs( i, b.F.hs[i] );
  it.add( b );
}

static void query_file( const char* name, void* ) {
  FPP F;
  if( file_fp( name, F ) ) add_item( F, name, 1 ); else n_fail++;
}

static uint digits( uint a, uint b ) {      // how many are the same
  a ^= b; a |= (a>>1) | (a>>2);
  a = ~a & 0x09249249;
  a = (a & 0x01041041) + ((a>>3) & 0x01041041);
  return (a*0x01041041u>>24) & 63;          // sums of 5 fields of 6 bits
}

// The percentage for kind i of A turned by g and B, by at least half of its hashes.
static uint score1( const Item& A, const Item& B, uint g, uint i ) {
  uint j,a,b, n=0, m=0;
  for( j=i*FP_HASH; j<(i+1)*FP_HASH; j++ ) {
    a = turned( A, j, g ); b = B.F.hs[j];
    if( (a!=FP_VOID) && (b!=FP_VOID) ) { n += digits( a, b ); m++; }
  }
  return m<FP_HASH/2 ? 0 : n*100/(m*FP_DIG);
}

static uint equal( const Item& A, const Item& B, uint g ) {
  uint i,n = 0;
  for( i=0; i<FP_ALL; i++ ) n += (B.F.hs[i]!=FP_VOID) && (turned( A, i, g )==B.F.hs[i]);
  return n;
}

static uint is_void( const FP& A ) {
  uint i;
  for( i=0; i<FP_ALL; i++ ) if( A.hs[i]!=FP_VOID ) return 0;
  return 1;
}

struct Rect { word x0,y0,x1,y1; };                           // in FP_PLACE of the longer side
struct Pair {
  uint a,b;
  byte n;               // percent; SAME for the same coefficients
  byte g;               // turn a by this to get b
  byte m;               // equal hashes
  byte f_hash;          // was it found by its hashes, not only by its points
  byte f_part;          // is it known which part of each the other one shows
  Rect ra,rb;           // that part
};
enum { SAME = 101 };
static Vec<Pair> pr;
static uint f_queries;

static qword area( const FP& F ) { return qword(F.w)*F.h; }

// Without files to look for, the bigger one comes first, or the one listed first.
// For s, of two with the same size it is the one with more data.
static uint is_first( uint a, uint b ) {
  const Item &A=it.p[a], &B=it.p[b]; const qword sa=area(A.F), sb=area(B.F);
  return sa!=sb ? sa>sb : A.bytes!=B.bytes ? A.bytes>B.bytes : a<b;
}

// An image in FP_PLACE of its longer side
static void extent( const FP& F, double& w, double& h ) {
  const double l = F.w>F.h ? F.w : F.h;
  w = F.w*double(FP_PLACE)/l; h = F.h*double(FP_PLACE)/l;
}

// Rectangle r in an image of w x h turned by g.
static Rect turn_rect( Rect r, double w, double h, uint g ) {
  Rect q = r; const word W = word( (g&4 ? h : w)+0.5 ), H = word( (g&4 ? w : h)+0.5 );
  if( g&4 ) { q.x0 = r.y0; q.y0 = r.x0; q.x1 = r.y1; q.y1 = r.x1; }
  r = q;
  if( g&1 ) { r.x0 = q.x1<W ? word(W-q.x1) : word(0); r.x1 = word(W-q.x0); }
  if( g&2 ) { r.y0 = q.y1<H ? word(H-q.y1) : word(0); r.y1 = word(H-q.y0); }
  return r;
}

// Items a turned by g and b match, for n percent and m equal hashes, by part r[0]
// of a and r[1] of b if that is known.
static void add_pair( uint a, uint b, uint g, uint n, uint m, const Rect* r=0 ) {
  const Item& A = it.p[a]; const Item& B = it.p[b];
  Pair q;
  uint f_b1st;
  // With files to look for, only what those match, and they come first.
  if( f_queries && (A.f_query==B.f_query) ) return;
  g = turn_mul[ turn_inv[B.g] ][ turn_mul[g][A.g] ];         // for them as they are
  if( (A.F.coef==B.F.coef) && !A.F.f_bad && !B.F.f_bad ) { n = SAME; g = turn_mul[ turn_inv[B.F.turn] ][ A.F.turn ]; r = 0; }
  if( g && opt_upright ) return;
  if( f_queries ) f_b1st = B.f_query;
  else f_b1st = is_first( b, a );
  q.a = f_b1st ? b : a; q.b = f_b1st ? a : b; q.n = byte(n); q.m = byte(m);
  q.g = f_b1st ? turn_inv[g] : byte(g);
  q.f_hash = r==0; q.f_part = r!=0; if( r ) { q.ra = r[f_b1st]; q.rb = r[!f_b1st]; } else memset( &q.ra, 0, sizeof(q.ra)*2 );
  pr.add( q );
}

// The same for all that have the same fingerprints as a and b.  Without files to
// look for only the bigger one of the two is said to match all of the others.
static void add_all( uint a, uint b, uint g, uint n, uint m, const Rect* r=0 ) {
  uint x,y,i; Rect q[2]; double w,h;
  const uint fa = !f_queries && is_first( a, b ), fb = !f_queries && !fa;
  for( x=fa ? a : it.p[a].head; x!=~0u; x=fa ? ~0u : it.p[x].next )
    for( y=fb ? b : it.p[b].head; y!=~0u; y=fb ? ~0u : it.p[y].next ) {
      if( r==0 ) { add_pair( x, y, g, n, m ); continue; }
      for( i=0; i<2; i++ ) {                                 // which can be turned in another way
        const Item &A=it.p[i ? b : a], &B=it.p[i ? y : x];
        extent( A.F, w, h ); q[i] = turn_rect( r[i], w, h, turn_mul[ turn_inv[B.g] ][ A.g ] );
      }
      add_pair( x, y, g, n, m, q );
    }
}

static int by_pair( const void* x, const void* y ) {         // and the best way first
  const Pair *a=(const Pair*)x, *b=(const Pair*)y;
  if( a->a!=b->a ) return a->a<b->a ? -1 : 1;
  if( a->b!=b->b ) return a->b<b->b ? -1 : 1;
  if( a->n!=b->n ) return a->n>b->n ? -1 : 1;
  if( a->m!=b->m ) return a->m>b->m ? -1 : 1;
  return a->g<b->g ? -1 : a->g>b->g;
}

static int by_match( const void* x, const void* y ) {
  const Pair *a=(const Pair*)x, *b=(const Pair*)y;
  if( a->a!=b->a ) return a->a<b->a ? -1 : 1;
  if( a->n!=b->n ) return a->n>b->n ? -1 : 1;
  return a->b<b->b ? -1 : a->b>b->b;
}

static int cmp_fp( const FP& A, const FP& B ) {
  uint i;
  for( i=0; i<FP_ALL; i++ ) if( A.hs[i]!=B.hs[i] ) return A.hs[i]<B.hs[i] ? -1 : 1;
  // void ones have nothing but the coefficients to go by
  return !is_void(A) || (A.coef==B.coef) ? 0 : A.coef<B.coef ? -1 : 1;
}

static int by_print( const void* x, const void* y ) {
  uint a=*(const uint*)x, b=*(const uint*)y;
  int  c = cmp_fp( it.p[a].F, it.p[b].F );
  return c ? c : a<b ? -1 : a>b;
}

struct Key { uint k,i; };    // item i>>1, and which hash of the pair
static int by_key( const void* x, const void* y ) {
  const Key *a=(const Key*)x, *b=(const Key*)y;
  if( a->k!=b->k ) return a->k<b->k ? -1 : 1;
  return a->i<b->i ? -1 : a->i>b->i;
}

// Have A turned by g and B part of a hash in common, before place number at but
// in the same kind?  Then they were compared there.  Another kind says nothing, as
// it can be the one that does not match.
static uint met_before( const Item& A, const Item& B, uint g, const uint* part, uint parts, uint at ) {
  uint k,e;
  for( k=at/(FP_HASH*parts)*FP_HASH; k*parts<at; k++ ) for( e=0; e<parts; e++ )
    if( ((k>>1)*parts+e)*2+(k&1) < at )
      if( (B.F.hs[k]!=FP_VOID) && (A.F.hs[g&4 ? k^1 : k]!=FP_VOID) && (((turned( A, k, g )^B.F.hs[k]) & part[e])==0) ) return 1;
  return 0;
}

// The items to compare are ord[0..m), and key has room for 2*m.
static void match( const uint* ord, uint m, Key* key ) {
  static const uint half[2] = { 0x3FFF8000, 0x00007FFF }, whole[1] = { 0x3FFFFFFF };
  const uint* part = opt_equal ? whole : half;
  uint  parts = opt_equal ? 1 : 2, i,j,k,h,p,q,n,g,f,x,y,z,e;

  for( p=0; p<FP_ALL; p+=2 ) for( q=0; q<parts; q++ ) {
    for( n=0,i=0; i<m; i++ ) for( k=0; k<2; k++ ) {
      const Item& A = it.p[ord[i]];
      if( (h=A.F.hs[p+k])==FP_VOID ) continue;
      key[n].k = ~0u; key[n].i = ord[i]*2+k;
      for( f=0; f<4; f++ ) { z = mirror( h, A.sg[p+k], f ) & part[q]; if( z<key[n].k ) key[n].k = z; }
      n++;
    }
    qsort( key, n, sizeof(Key), by_key );
    for( i=0; i<n; i=j ) {
      for( j=i+1; (j<n) && (key[j].k==key[i].k); j++ );
      for( x=i; x<j; x++ ) for( y=x+1; y<j; y++ ) {
        const uint  ia = key[x].i>>1, ib = key[y].i>>1;
        if( ia==ib ) continue;
        const Item &A=it.p[ia], &B=it.p[ib];
        if( f_queries && !it.p[A.last].f_query && !it.p[B.last].f_query ) continue;
        k = p + (key[y].i&1);
        for( f=0; f<4; f++ ) {
          g = ((key[x].i^key[y].i)&1)*4 + f;
          if( (turned( A, k, g )^B.F.hs[k]) & part[q] ) continue;
          z = score1( A, B, g, p/FP_HASH );
          if( !opt_equal && (z<opt_min) ) continue;
          if( met_before( A, B, g, part, parts, (p/2*parts+q)*2+(k&1) ) ) continue;
          for( h=0; h<FP_KINDS; h++ ) { e = score1( A, B, g, h ); if( e>z ) z = e; }
          e = equal( A, B, g );
          if( e<opt_equal ) continue;
          add_all( ia, ib, g, z, e );
        }
      }
    }
  }
}

//-----------------------------------------------------------------------------
// By points
//
// Two images also match when enough of their points do, and are at the places
// where they would be if one image was a part of the other one, or both of
// something.  This finds what was cropped, or has something put around or on it.
//
//  1. Any two points may be the same if FP_NEAR of the digits of their hashes are.
//     Some 7 digits in a row have to be, so that they can be looked up.  What is
//     looked up is as above the smallest that they can be when mirrored.
//  2. The sizes and positions of the two say how one image would have to be scaled
//     and moved to be on the other.  Then other points have to be where they are in
//     the other image, too.  Those that are make the scale and position more exact.
//  3. A point that is where it should be, with n of 20 digits the same, scores n-9.
//     Unrelated ones that happen to be there have 10 to 12, real ones 16 to 20.
//     Images match with a score of opt_placed, if at least FP_SHARE percent of the
//     digits of the points in the part that they have in common are the same.
//     Without the latter all photographs with the same logo or road sign would.
//-----------------------------------------------------------------------------

// Two points that look the same, of items a<b, a's turned by g.
struct Hit { uint a,b; byte p,q,g,d; };
static Vec<Hit> hits;
enum { MOST_HITS = 8, MOST_KEYS = 4096 };

static uint turned_at( const Spot& s, uint n, uint g ) {     // see turned()
  if( g&4 ) { n ^= 1; g = (g&1)<<1 | (g>>1&1); }
  return mirror( s.p.h[n], s.sg[n], g );
}

static int by_hit( const void* x, const void* y ) {          // the best first
  const Hit *a=(const Hit*)x, *b=(const Hit*)y;
  if( a->a!=b->a ) return a->a<b->a ? -1 : 1;
  if( a->b!=b->b ) return a->b<b->b ? -1 : 1;
  if( a->d!=b->d ) return a->d>b->d ? -1 : 1;
  if( a->g!=b->g ) return a->g<b->g ? -1 : 1;
  if( a->p!=b->p ) return a->p<b->p ? -1 : 1;
  return a->q<b->q ? -1 : a->q>b->q;
}

// Sort the hits, and keep the best few of each two items.
static void sort_hits( void ) {
  size_t i,n; uint m;
  if( hits.n ) qsort( hits.p, hits.n, sizeof(Hit), by_hit );
  for( i=0,n=0,m=0; i<hits.n; i++ ) {
    const Hit& h = hits.p[i];
    if( n && (hits.p[n-1].a==h.a) && (hits.p[n-1].b==h.b) ) { if( (m==MOST_HITS) || (by_hit( &h, hits.p+n-1 )==0) ) continue; m++; } else m = 1;
    hits.p[n++] = h;
  }
  hits.n = n;
}

// How A, turned by g, is on B: x of A is at x*sx+tx.
struct Place {
  double sx,sy,tx,ty;
  uint   m,same,score;       // points found, their digits that are the same, and what that is worth
  uint   na,nb;              // how many should have been found, of A and of B
  double cx,cy,xx,yy,vx,vy;  // the middle of those of A, how far they are from it, and how exact it all is

  // How far off a place at x or y of A can be, in B.
  double off_x( double x ) const { return sqrt( vx*(1.0/m+(x-cx)*(x-cx)/xx) ); }
  double off_y( double y ) const { return sqrt( vy*(1.0/m+(y-cy)*(y-cy)/yy) ); }
};

struct Placer {              // for A turned by g and B
  double wa,ha,wb,hb;        // their sizes
  const Spot *a,*b;
  uint   na,nb,g;

  void init( const Item& A, const Item& B, uint _g ) {
    g = _g; a = pts.p+A.pt; na = A.np; b = pts.p+B.pt; nb = B.np;
    extent( B.F, wb, hb );
    if( g&4 ) extent( A.F, ha, wa ); else extent( A.F, wa, ha );
  }
  double ax( const Point& p ) const { const double x = g&4 ? p.y : p.x; return g&1 ? wa-x : x; }
  double ay( const Point& p ) const { const double y = g&4 ? p.x : p.y; return g&2 ? ha-y : y; }

  // Is x,y inside of w,h, with what is around a point of size s?
  static uint inside( double x, double y, double s, double w, double h ) {
    s = pow( 2.0, (s-FP_SIZE0)/16 )*FP_PLACE*2;
    return (x>s) && (y>s) && (x<w-s) && (y<h-s);
  }

  struct Found { uint m; byte a[FP_POINTS],b[FP_POINTS]; };

  // The points of A that are also where they should be in B.  At first, when that
  // is only known by the sizes of two, x,y in B, the others can be further off.
  void look( Place& T, Found& R, uint f_first, double qx, double qy ) const {
    const double s = sqrt( T.sx*T.sy ), ls = 16*log2(s), near = 0.015*FP_PLACE*(s>1 ? s : 1);
    uint i,j,k,d,most; byte used[FP_POINTS];
    memset( used, 0, nb ); T.same = T.score = R.m = 0;
    for( i=0; i<na; i++ ) {
      const Point& p = a[i].p; const double x = ax(p)*T.sx+T.tx, y = ay(p)*T.sy+T.ty;
      const double ex = f_first ? near*1.5+0.12*fabs(x-qx) : near, ey = f_first ? near*1.5+0.12*fabs(y-qy) : near;
      if( (x+ex<0) || (y+ey<0) || (x-ex>wb) || (y-ey>hb) ) continue;
      for( j=0,k=nb; k>1; k-=k/2 ) if( b[j+k/2-1].p.x<=x-ex ) j += k/2;
      for( k=~0u,most=FP_LOOSE-1; (j<nb) && (b[j].p.x<x+ex); j++ ) {
        const Point& q = b[j].p;
        if( (q.x<=x-ex) || (fabs(q.y-y)>=ey) || (fabs(double(q.s)-p.s-ls)>6) || used[j] ) continue;
        d = digits( turned_at( a[i], 0, g ), q.h[0] )+digits( turned_at( a[i], 1, g ), q.h[1] );
        if( d>most ) { most = d; k = j; }
      }
      if( k==~0u ) continue;
      used[k] = 1; T.same += most; T.score += most-(FP_LOOSE-1); R.a[R.m] = byte(i); R.b[R.m++] = byte(k);
    }
    T.m = R.m;
  }

  // Point p of A being q of B.
  uint begin( uint p, uint q, Place& T, Found& R ) const {
    T.sx = T.sy = pow( 2.0, (double(b[q].p.s)-a[p].p.s)/16 );
    if( (T.sx>8) || (T.sx<0.125) ) return 0;
    T.tx = b[q].p.x-T.sx*ax( a[p].p ); T.ty = b[q].p.y-T.sy*ay( a[p].p );
    look( T, R, 1, b[q].p.x, b[q].p.y );
    return T.m>=3;                                           // less is never enough
  }

  // The scale and position that fit those best.  Both directions are scaled the
  // same, unless the points are far apart and say otherwise.
  uint fit( Place& T, const Found& R ) const {
    const double reg = 0.02*FP_PLACE*FP_PLACE; const uint m = R.m; uint i;
    double cx=0,cy=0,dx=0,dy=0,xx=0,yy=0,xb=0,yb=0,s0;
    for( i=0; i<m; i++ ) { const Point &A=a[R.a[i]].p, &B=b[R.b[i]].p; cx += ax(A); cy += ay(A); dx += B.x; dy += B.y; }
    cx /= m; cy /= m; dx /= m; dy /= m;
    for( i=0; i<m; i++ ) {
      const Point &A=a[R.a[i]].p, &B=b[R.b[i]].p; const double x = ax(A)-cx, y = ay(A)-cy;
      xx += x*x; yy += y*y; xb += x*(B.x-dx); yb += y*(B.y-dy);
    }
    if( xx+yy<1 ) return 0;
    s0 = (xb+yb)/(xx+yy); T.sx = (xb+reg*s0)/(xx+reg); T.sy = (yb+reg*s0)/(yy+reg);
    if( (T.sx<=0) || (T.sy<=0) ) return 0;
    T.tx = dx-T.sx*cx; T.ty = dy-T.sy*cy;
    for( T.vx=T.vy=0,i=0; i<m; i++ ) {
      const Point &A=a[R.a[i]].p, &B=b[R.b[i]].p; const double x = ax(A)*T.sx+T.tx-B.x, y = ay(A)*T.sy+T.ty-B.y;
      T.vx += x*x/(m-2); T.vy += y*y/(m-2);
    }
    T.cx = cx; T.cy = cy; T.xx = xx+reg; T.yy = yy+reg;
    return 1;
  }

  // The same, as exact as it gets; the score.
  uint place( uint p, uint q, Place& T ) const {
    Found R; uint r;
    T.score = 0;
    if( !begin( p, q, T, R ) ) return T.score = 0;
    for( r=0; r<3; r++ ) {
      if( !fit( T, R ) ) return T.score = 0;
      look( T, R, 0, 0, 0 );
      if( T.m<3 ) return T.score = 0;
    }
    return fit( T, R ) ? T.score : T.score = 0;
  }

  // How many there should be of each.
  void count( Place& T ) const {
    const double ls = 16*log2( sqrt( T.sx*T.sy ) ); uint i;
    for( T.na=0,i=0; i<na; i++ ) T.na += inside( ax(a[i].p)*T.sx+T.tx, ay(a[i].p)*T.sy+T.ty, a[i].p.s+ls, wb, hb );
    for( T.nb=0,i=0; i<nb; i++ ) T.nb += inside( (b[i].p.x-T.tx)/T.sx, (b[i].p.y-T.ty)/T.sy, b[i].p.s-ls, wa, ha );
    if( T.na<T.m ) T.na = T.m;
    if( T.nb<T.m ) T.nb = T.m;
  }
};

// x0..x1 as a part of 0..w, or all if it can be: they may be off by e0 and e1.
static void part( double x0, double x1, double w, double e0, double e1, word& a, word& b ) {
  const double e = w*0.015; e0 = e0*3>e ? e0*3 : e; e1 = e1*3>e ? e1*3 : e;
  a = word( x0<e0 ? 0 : x0 ); b = word( x1>w-e1 ? w+0.5 : x1 );
}

// Items a<b, by n hits.
static void place_pair( const Hit* h, uint n ) {
  const Item &A=it.p[h->a], &B=it.p[h->b]; Placer S;
  Place T,R; uint i,g=~0u,best=0; Rect r[2]; double x0,y0,x1,y1;
  for( R.score=0,i=0; i<n; i++ ) {
    if( h[i].g!=g ) { g = h[i].g; S.init( A, B, g ); }
    if( S.place( h[i].p, h[i].q, T )>R.score ) { S.count( T ); R = T; best = g; }
  }
  if( R.score<opt_placed ) return;
  g = best; i = R.na<R.nb ? R.na : R.nb;
  if( R.same*100<i*2*FP_DIG*FP_SHARE ) return;
  S.init( A, B, g );
  // The part of B that A is on, and the part of A that B is on.
  x0 = R.tx; x1 = R.tx+R.sx*S.wa; y0 = R.ty; y1 = R.ty+R.sy*S.ha;
  x0 = x0<0 ? 0 : x0; y0 = y0<0 ? 0 : y0; x1 = x1>S.wb ? S.wb : x1; y1 = y1>S.hb ? S.hb : y1;
  if( (x1<=x0) || (y1<=y0) ) return;
  const double u0=(x0-R.tx)/R.sx, u1=(x1-R.tx)/R.sx, v0=(y0-R.ty)/R.sy, v1=(y1-R.ty)/R.sy;
  const double ex0=R.off_x(u0), ex1=R.off_x(u1), ey0=R.off_y(v0), ey1=R.off_y(v1);
  part( x0, x1, S.wb, ex0, ex1, r[1].x0, r[1].x1 ); part( y0, y1, S.hb, ey0, ey1, r[1].y0, r[1].y1 );
  part( u0, u1, S.wa, ex0/R.sx, ex1/R.sx, r[0].x0, r[0].x1 ); part( v0, v1, S.ha, ey0/R.sy, ey1/R.sy, r[0].y0, r[0].y1 );
  r[0] = turn_rect( r[0], S.wa, S.ha, turn_inv[g] );
  g = turn_mul[ B.g ][ turn_mul[g][ turn_inv[A.g] ] ];
  add_all( h->a, h->b, g, R.same*100/(i*2*FP_DIG), equal( A, B, g ), r );
}

// Hash n of point pt of an item, and the other one, both mirrored so that the part
// that is looked up is the smallest.  Two of them then are so for the way to turn
// one that makes that part the same.
struct Look { uint k, h[2], item, i; };                      // i is pt*2+n
static int by_look( const void* x, const void* y ) {
  const Look *a=(const Look*)x, *b=(const Look*)y;
  if( a->k!=b->k ) return a->k<b->k ? -1 : 1;
  if( a->item!=b->item ) return a->item<b->item ? -1 : 1;
  return a->i<b->i ? -1 : a->i>b->i;
}

// The items to compare are ord[0..m).
static void match_points( const uint* ord, uint m ) {
  static const uint seven[2] = { 0x3FFFFE00, 0x001FFFFF };
  size_t i,j,n,x,y,most = 1<<22; uint f,g,k,p,s,z,f_best; Placer S; Placer::Found R; Place T;
  hits.init();
  for( n=0,i=0; i<m; i++ ) n += it.p[ord[i]].np*2;
  Look* key = (Look*)malloc( (n+1)*sizeof(Look) );
  if( key==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
  for( s=0; s<2; s++ ) {
    for( n=0,i=0; i<m; i++ ) for( p=0; p<it.p[ord[i]].np; p++ ) for( k=0; k<2; k++ ) {
      const Spot& a = pts.p[it.p[ord[i]].pt+p]; Look& l = key[n++];
      l.k = ~0u; l.item = ord[i]; l.i = p*2+k; f_best = 0;
      for( f=0; f<4; f++ ) { z = mirror( a.p.h[k], a.sg[k], f ) & seven[s]; if( z<l.k ) { l.k = z; f_best = f; } }
      l.h[0] = mirror( a.p.h[k], a.sg[k], f_best ); l.h[1] = mirror( a.p.h[k^1], a.sg[k^1], f_best );
    }
    qsort( key, n, sizeof(Look), by_look );
    for( i=0; i<n; i=j ) {
      for( j=i+1; (j<n) && (key[j].k==key[i].k); j++ );
      if( j-i>MOST_KEYS ) continue;                          // what so many have says nothing
      for( x=i; x<j; x++ ) for( y=x+1; y<j; y++ ) {
        const Look &a=key[x], &b=key[y];
        if( digits( a.h[0], b.h[0] )+digits( a.h[1], b.h[1] )<FP_NEAR ) continue;
        if( a.item==b.item ) continue;
        const Item &A=it.p[a.item], &B=it.p[b.item];
        if( f_queries && !it.p[A.last].f_query && !it.p[B.last].f_query ) continue;
        const Spot &sa=pts.p[A.pt+(a.i>>1)], &sb=pts.p[B.pt+(b.i>>1)];
        for( f=0; f<4; f++ ) {
          g = ((a.i^b.i)&1)*4 + f;
          if( opt_upright && g ) continue;
          z = digits( turned_at( sa, 0, g ), sb.p.h[0] ) + digits( turned_at( sa, 1, g ), sb.p.h[1] );
          if( z<FP_NEAR ) continue;
          S.init( A, B, g ); if( !S.begin( a.i>>1, b.i>>1, T, R ) ) continue;
          Hit h; h.a = a.item; h.b = b.item; h.p = byte( a.i>>1 ); h.q = byte( b.i>>1 ); h.g = byte(g); h.d = byte(z);
          hits.add( h );
          if( hits.n>=most ) { sort_hits(); if( hits.n>most/2 ) most *= 2; }
        }
      }
    }
  }
  free( key );
  sort_hits();
  for( i=0; i<hits.n; i=j ) {
    for( j=i+1; (j<hits.n) && (hits.p[j].a==hits.p[i].a) && (hits.p[j].b==hits.p[i].b); j++ );
    place_pair( hits.p+i, uint(j-i) );
  }
  hits.done();
}

static uint is_all( const FP& F, const Rect& r ) {
  double w,h; extent( F, w, h );
  return !r.x0 && !r.y0 && (r.x1>=int(w)) && (r.y1>=int(h));
}

static void put_part( const FP& F, const Rect& r ) {         // in pixels
  const uint l = F.w>F.h ? F.w : F.h, m = FP_PLACE;
  #define PX(a,n) ( ((a)*qword(l)+m/2)/m<(n) ? uint(((a)*qword(l)+m/2)/m) : (n) )
  const uint x = PX( r.x0, F.w ), y = PX( r.y0, F.h );
  if( is_all( F, r ) ) printf( "\t-" ); else printf( "\t%ux%u+%u+%u", PX( r.x1, F.w )-x, PX( r.y1, F.h )-y, x, y );
  #undef PX
}

// All pairs of items that match, each once, the best way.
static void find_pairs( void ) {
  Key* key;
  uint *ord,*ord_p;
  uint i,j,k,n,m,m_p,x,y;

  n = uint(it.n);
  ord = (uint*)malloc( (size_t(n)+1)*sizeof(uint) );
  ord_p = (uint*)malloc( (size_t(n)+1)*sizeof(uint) );
  key = (Key*)malloc( (size_t(n)+1)*2*sizeof(Key) );
  if( (ord==0) || (ord_p==0) || (key==0) ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }

  // Any number of files can have the very same fingerprint.  They are chained,
  // and only the first goes on to be compared.
  for( i=0; i<n; i++ ) ord[i] = i;
  qsort( ord, n, sizeof(uint), by_print );
  for( i=0,m=0,m_p=0; i<n; i=j ) {
    const Item& A = it.p[ord[i]];
    uint e = equal( A, A, 0 ), f_void = is_void( A.F );
    for( j=i+1; (j<n) && (cmp_fp( A.F, it.p[ord[j]].F )==0); j++ ) it.p[ord[j-1]].next = ord[j];
    for( x=i; x<j; x++ ) it.p[ord[x]].head = ord[i];
    // Without queries it is enough to say what each has in common with one.
    if( f_queries ) {
      it.p[ord[i]].last = ord[j-1];
      for( y=j; (y>i) && it.p[ord[y-1]].f_query; y-- ) for( x=i; x<y-1; x++ ) add_pair( ord[x], ord[y-1], 0, 100, e );
    } else {
      for( k=i,x=i; x<j; x++ ) if( is_first( ord[x], ord[k] ) ) k = x;
      for( x=i; x<j; x++ ) if( x!=k ) add_pair( ord[k], ord[x], 0, 100, e );
      ord[i] = ord[k];
    }
    if( !f_void ) ord[m++] = ord[i];
    if( it.p[ord[i]].np ) ord_p[m_p++] = ord[i];
  }
  match( ord, m, key );
  if( opt_placed && !opt_equal ) match_points( ord_p, m_p );
  free( ord ); free( ord_p ); free( key );

  // Two can match in more than one way.
  if( pr.n ) qsort( pr.p, pr.n, sizeof(Pair), by_pair );
  for( i=0,n=0; i<pr.n; i++ ) {
    Pair &p=pr.p[i], *q=pr.p+n-1;
    if( (n==0) || (p.a!=q->a) || (p.b!=q->b) ) { pr.p[n++] = p; continue; }
    if( p.f_part && !q->f_part && (p.g==q->g) && (q->n!=SAME) ) { q->f_part = 1; q->ra = p.ra; q->rb = p.rb; }
    q->f_hash |= p.f_hash;
  }
  pr.n = n;
}

static void init_match( void ) { init_turns(); it.init(); pr.init(); pts.init(); }

static int cmd_m( const char* list, int argc, char** argv ) {
  FILE* f;
  Vec<char> v;
  FPP  F;
  const char* name;
  uint i,line;

  init_match(); v.init();
  if( opt_min==0 ) opt_min = FP_MATCH;
  f = strcmp( list, "-" ) ? fopen( list, "rb" ) : stdin;
  if( f==0 ) { fprintf( stderr, "jpgfp: cannot read %s\n", list ); return 2; }
  for( line=1; read_line( f, v ); line++ ) {
    if( v.p[0]==0 ) continue;
    if( get_line( v.p, F, name ) ) add_item( F, name, 0 );
    else { fprintf( stderr, "jpgfp: %s, line %u: not a fingerprint\n", list, line ); n_fail++; }
  }
  if( f!=stdin ) fclose( f );
  for( i=0; i<uint(argc); i++ ) if( !each_file( argv[i], query_file, 0 ) ) n_fail++;
  f_queries = argc>0;

  find_pairs();
  if( pr.n ) qsort( pr.p, pr.n, sizeof(Pair), by_match );
  for( i=0; i<pr.n; i++ ) {
    const Pair &p=pr.p[i];
    const Item &A=it.p[p.a], &B=it.p[p.b];
    if( p.n==SAME ) printf( "same" ); else printf( "%3u%%", p.n );
    printf( "\t%u\t%s\t%ux%u\t%ux%u\t%s\t%s", p.m, turn_name[p.g], A.F.w, A.F.h, B.F.w, B.F.h, A.name, B.name );
    if( p.f_part && !(is_all( A.F, p.ra ) && is_all( B.F, p.rb )) ) { put_part( A.F, p.ra ); put_part( B.F, p.rb ); }
    putchar( '\n' );
  }
  return finish();
}

#include "fpsort.inc"

static void usage( void ) {
  fprintf( stderr,
    "usage: jpgfp h <file.jpg | @list> ...                  fingerprint files\n"
    "       jpgfp m [-t N | -e N] [-p N] [-u] <lines> [<file.jpg | @list> ...]\n"
    "                                                       find what matches\n"
    "       jpgfp s [-t N | -e N] [-p N] [-u] [-bat | -bash [-j]] <file.jpg | @list> ...\n"
    "                                                       sort by what matches\n"
    "\n"
    "\"h\" writes a line for the first image of each file:\n"
    "  fingerprint  coefficient-hash.turn  WxH[! if damaged]  name\n"
    "The fingerprint is %u hashes and up to %u points.  Files with any one of the\n"
    "hashes the same, at the same place, show the same thing.  xxxxxxxx is for nothing\n"
    "to go by.  The points find what the hashes do not: a part of the image, or the\n"
    "image with something put on or around it.  The coefficient hash is the same for\n"
    "the same DCT coefficients, however they are coded, and if the image was turned\n"
    "without loss; then the digit after it is another.\n"
    "\n"
    "\"m\" reads such lines and writes the pairs that match, or those of the files\n"
    "given and the lines, one a line, with tabs:\n"
    "  how much of the fingerprint matches, of the hashes or of the points in the\n"
    "         part that both show; \"same\" for equal coefficient hashes\n"
    "  how many of the hashes are equal\n"
    "  how the first is to be turned to get the second: - (not at all), rot90,\n"
    "         rot180, rot270 (clockwise), fliph, flipv, transpose, transverse\n"
    "  WxH, WxH, name, name     the bigger one, or the file given, is first\n"
    "  WxH+X+Y, WxH+X+Y         only if they do not show all of each other: about\n"
    "         which part of the first and of the second does, - for all of it\n"
    "Of lines with equal fingerprints only the biggest is listed with all that it\n"
    "matches, and each of the others with the biggest of what it matches.\n"
    "\n"
    "\"s\" writes the names of the files in groups, with an empty line after each: first\n"
    "the one that shows most, then those that can be made of it by jpegdiff.  Groups of\n"
    "one are last.  Here a match of hashes needs %u percent, and one by points has to\n"
    "be of all or nearly all that the smaller one shows.\n"
    "  -bat   write a .bat instead.  \"x.bat c\" makes a .dif of all but the first of\n"
    "         each group, and deletes them; \"x.bat d\" makes them again, and deletes\n"
    "         the .dif.  It needs jpegdiff, and to be run where jpgfp was.\n"
    "  -bash  the same for bash\n"
    "  -j     the .dif files in it are to be JPEG files (jpegdiff's -j)\n"
    "\n"
    "  @list  is a file with a name on each line, @- standard input; so is - for\n"
    "         <lines>\n"
    "  -t N   the percentage of a kind of hashes that makes a match (default %u,\n"
    "         for \"s\" %u)\n"
    "  -e N   go by equal hashes only: a match has at least N of the %u\n"
    "  -p N   the score that makes a match by points (default %u); less finds smaller\n"
    "         parts, and more that do not belong together; 0 is not to use points\n"
    "  -u     only images that are the same way up\n", uint(FP_ALL), uint(FP_POINTS), uint(FP_MADE), uint(FP_MATCH), uint(FP_MADE), uint(FP_ALL), uint(FP_PLACED) );
}

int main( int argc, char** argv ) {
  int a; uint n; char c;
  if( (argc<3) || (strlen(argv[1])!=1) || (strchr( "hms", argv[1][0] )==0) ) { usage(); return 2; }
  c = argv[1][0];
  for( a=2; (a<argc) && (argv[a][0]=='-') && argv[a][1]; a++ ) {
    const char* o = argv[a];
    if( strcmp( o, "--" )==0 ) { a++; break; }
    if( c=='h' ) { usage(); return 2; }
    if( strcmp( o, "-u" )==0 ) { opt_upright = 1; continue; }
    if( (c=='s') && (strcmp( o, "-bat" )==0) ) { opt_script = BAT; continue; }
    if( (c=='s') && (strcmp( o, "-bash" )==0) ) { opt_script = BASH; continue; }
    if( (c=='s') && (strcmp( o, "-j" )==0) ) { opt_j = 1; continue; }
    // the others have a number
    if( (++a>=argc) || !isdigit( byte(argv[a][0]) ) ) { usage(); return 2; }
    n = uint(strtoul( argv[a], 0, 10 ));
    if( strcmp( o, "-p" )==0 ) { opt_placed = n; continue; }
    if( (n<1) || (n>100) ) { usage(); return 2; }
    if( strcmp( o, "-t" )==0 ) opt_min = n;
    else if( strcmp( o, "-e" )==0 ) opt_equal = n;
    else { usage(); return 2; }
  }
  if( (a>=argc) || (opt_j && !opt_script) ) { usage(); return 2; }
  HS.init(); PT.init();
  if( c=='h' ) return cmd_h( argc-a, argv+a );
  if( c=='m' ) return cmd_m( argv[a], argc-a-1, argv+a+1 );
  return cmd_s( argc-a, argv+a );
}
