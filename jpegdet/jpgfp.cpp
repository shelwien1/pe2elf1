// jpgfp -- fingerprints of JPEG images, for finding the ones that show the same
// thing: the copies, recompressed versions and thumbnails among what jpegdet
// got out of a stream.
//
//   jpgfp h <file.jpg | @list> ...       ->  a line for each file
//   jpgfp m <lines> [<file.jpg | @list> ...]
//                                        ->  which of them match each other, or
//                                            which of them match these files
//
// A line is
//
//   fingerprint  coefficient-hash.turn  WxH  name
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
// The fingerprint is 24 hashes of what the image looks like, of 8 hex digits
// each.  Any one of them that is the same, at the same place, in two files says
// that they show the same thing, so an index of the 24 columns is all it takes
// to look a file up.  Two unrelated photographs have an equal one about once in
// 3 million pairs, or in half a million if either can be turned.
//
// They are of the image as it is.  What they would be for a rotated or mirrored
// one follows from them, though, and "m" finds those too (see there).
//
// There are three kinds, 8 of each, which differ in the part they look at:
//
//   W  all of the image
//   S  the square in the middle: also a thumbnail with the sides cut off
//   P  the 16:9 strip in the middle: also one with black bars above and below,
//      or with the top and bottom cut off
//
// How a hash is made:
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
#include <math.h>
#include <new>
#ifdef _WIN32
#include <io.h>       // _findfirst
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
    if( (n==4) && f_same && P.saw_Adobe_marker ) return P.Adobe_transform==2 ? CS_YCCK : CS_CMYK;
    // a camera's raw data: its colours are next to each other
    if( (n==2) || (n==4) ) return f_same ? CS_MEAN : CS_FIRST;
    return CS_FIRST;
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

  // The averages of FP_GRID equal parts of [from,to) of a line, as weights: part
  // i is wt[k] of pixel at[k], for k from ofs[i].
  struct Part { uint at; sqword wt; };
  static sqword parts( Vec<Part>& v, uint* ofs, sqword from, sqword to, sqword unit, uint n ) {
    sqword len = (to-from)/FP_GRID, a, b, e;
    uint i; Part p;
    v.n = 0;
    for( i=0; i<FP_GRID; i++ ) {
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
    ofs[FP_GRID] = uint(v.n);
    return len;
  }

  Vec<Part> X,Y;

  // Box b of plane L times mul/256, added to g.
  void grid( const Plane& L, const Box& b, int mul, sqword g[FP_GRID][FP_GRID] ) {
    uint ox[FP_GRID+1], oy[FP_GRID+1], i,j,k,l;
    sqword lx,ly,t[FP_GRID];
    lx = parts( X, ox, b.x0, b.x1, L.ux, L.w );
    ly = parts( Y, oy, b.y0, b.y1, L.uy, L.h );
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
  uint make( pjpg& P, FP& F ) {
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
    }
    free( A.p ); free( B.p );
    return ok;
  }
};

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

// The fingerprint of a file.  Returns 0 if it cannot have one, and says why.
static uint file_fp( const char* name, FP& F ) {
  FILE* f;
  const char* why = 0;

  f = fopen( name, "rb" );
  if( f==0 ) { fprintf( stderr, "jpgfp: cannot read %s\n", name ); return 0; }
  P.dnl_hint = 0; P.jl_cs = 0;
  parse1( f );
  // The height came after the data, or a JPEG-LS scan can be read two ways: see
  // jpegdet's probe().
  if( P.f_dnl && P.dnl_lines && (P.n_frame==1) ) { P.dnl_hint = P.dnl_lines; parse1( f ); }
  if( P.jl_low && P.n_scan_bad ) {
    P.jl_cs = 1; parse1( f );
    if( P.n_scan_bad ) { P.jl_cs = 0; parse1( f ); }
  }
  fclose( f );

  memset( &F, 0, sizeof(F) );
  F.f_bad = P.n_scan_bad || !P.eoi_reached || P.fatal_for_decoding() || (P.n_scan_dec!=P.n_scan);
  if( !P.saw_SOF )                              why = "no image in it";
  else if( P.sof_hier || P.sof_diff || P.f_hier_seen ) why = "hierarchical, not supported";
  else if( !P.cf_on || (P.n_scan_dec==0) )      why = "no scan that can be decoded";
  else if( !HS.make( P, F ) )                   why = P.cf_fail ? "out of memory" : "a component is missing, or out of memory";
  if( why ) { fprintf( stderr, "jpgfp: %s: %s\n", name, why ); return 0; }
  F.w = P.cf_f.w; F.h = P.cf_f.h;
  F.coef = P.cf_hash( F.turn );
  return 1;
}

// The hashes of a kind have dots between them, and the kinds dashes.
static void put_line( FILE* g, const FP& F, const char* name ) {
  uint i;
  for( i=0; i<FP_ALL; i++ ) {
    if( i ) putc( i%FP_HASH ? '.' : '-', g );
    if( F.hs[i]==FP_VOID ) fputs( "xxxxxxxx", g ); else fprintf( g, "%08X", F.hs[i] );
  }
  fprintf( g, " %08X%08X.%u %ux%u%s %s\n", uint(F.coef>>32), uint(F.coef), F.turn, F.w, F.h, F.f_bad ? "!" : "", name );
}

static uint get_line( const char* s, FP& F, const char*& name ) {
  uint i,hi,lo; int n;
  memset( &F, 0, sizeof(F) );
  for( i=0; i<FP_ALL; i++ ) {
    if( i && (*s++!=(i%FP_HASH ? '.' : '-')) ) return 0;
    if( strncmp( s, "xxxxxxxx", 8 )==0 ) F.hs[i] = FP_VOID;
    else if( (strspn( s, "0123456789ABCDEFabcdef" )!=8) || (sscanf( s, "%8X", &F.hs[i] )!=1) || (F.hs[i]>>(3*FP_DIG)) ) return 0;
    s += 8;
  }
  n = 0;
  if( (sscanf( s, " %8X%8X.%1u %ux%u%n", &hi, &lo, &F.turn, &F.w, &F.h, &n )!=5) || (n==0) || (F.turn>7) ) return 0;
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
  FP F;
  if( file_fp( name, F ) ) put_line( stdout, F, name ); else n_fail++;
}

static int cmd_h( int argc, char** argv ) {
  int i;
  for( i=0; i<argc; i++ ) if( !each_file( argv[i], hash_file, 0 ) ) n_fail++;
  if( fflush( stdout ) || ferror( stdout ) ) { fprintf( stderr, "jpgfp: write error\n" ); return 2; }
  return n_fail ? 1 : 0;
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
};

static Vec<Item> it;
static uint opt_min = FP_MATCH, opt_equal, opt_upright;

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

static void add_item( const FP& F, const char* name, uint f_query ) {
  Item  t,b;
  uint  i,g,x,y;
  t.F = F; t.f_query = byte(f_query); t.next = t.last = ~0u; t.g = 0;
  t.name = (char*)malloc( strlen(name)+1 );
  if( t.name==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
  strcpy( t.name, name );
  for( i=0; i<FP_ALL; i++ ) t.sg[i] = HS.signs( i, F.hs[i] );
  for( b=t,g=1; g<8; g++ ) {
    for( i=0,x=0,y=0; (i<FP_ALL) && (x==y); i++ ) { x = turned( t, i, g ); y = b.F.hs[i]; }
    if( x<y ) for( b.g=byte(g),i=0; i<FP_ALL; i++ ) b.F.hs[i] = turned( t, i, g );
  }
  for( i=0; i<FP_ALL; i++ ) b.sg[i] = HS.signs( i, b.F.hs[i] );
  it.add( b );
}

static void query_file( const char* name, void* ) {
  FP F;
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

struct Pair {
  uint a,b;
  byte n;               // percent; SAME for the same coefficients
  byte g;               // turn a by this to get b
  byte m;               // equal hashes
};
enum { SAME = 101 };
static Vec<Pair> pr;
static uint f_queries;

// Items a turned by g and b match, for n percent and m equal hashes.
static void add_pair( uint a, uint b, uint g, uint n, uint m ) {
  const Item& A = it.p[a]; const Item& B = it.p[b];
  Pair q;
  uint f_b1st;
  // With files to look for, only what those match, and they come first.  Else
  // the bigger one does, or the one that was listed first.
  if( f_queries && (A.f_query==B.f_query) ) return;
  g = turn_mul[ turn_inv[B.g] ][ turn_mul[g][A.g] ];         // for them as they are
  if( (A.F.coef==B.F.coef) && !A.F.f_bad && !B.F.f_bad ) { n = SAME; g = turn_mul[ turn_inv[B.F.turn] ][ A.F.turn ]; }
  if( g && opt_upright ) return;
  if( f_queries ) f_b1st = B.f_query;
  else {
    qword sa = qword(A.F.w)*A.F.h, sb = qword(B.F.w)*B.F.h;
    f_b1st = (sb>sa) || ((sb==sa) && (b<a));
  }
  q.a = f_b1st ? b : a; q.b = f_b1st ? a : b; q.n = byte(n); q.m = byte(m);
  q.g = f_b1st ? turn_inv[g] : byte(g);
  pr.add( q );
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
          if( !f_queries ) { add_pair( ia, ib, g, z, e ); continue; }
          for( uint a=ia; a!=~0u; a=it.p[a].next ) for( uint b=ib; b!=~0u; b=it.p[b].next ) add_pair( a, b, g, z, e );
        }
      }
    }
  }
}

static int cmd_m( const char* list, int argc, char** argv ) {
  FILE* f;
  Vec<char> v;
  FP   F;
  Key* key;
  uint* ord;
  const char* name;
  uint i,j,k,n,m,x,y,line;

  init_turns();
  it.init(); pr.init(); v.init();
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

  n = uint(it.n);
  ord = (uint*)malloc( (size_t(n)+1)*sizeof(uint) );
  key = (Key*)malloc( (size_t(n)+1)*2*sizeof(Key) );
  if( (ord==0) || (key==0) ) { fprintf( stderr, "jpgfp: out of memory\n" ); return 2; }

  // Any number of files can have the very same fingerprint.  They are chained,
  // and only the first goes on to be compared.
  for( i=0; i<n; i++ ) ord[i] = i;
  qsort( ord, n, sizeof(uint), by_print );
  for( i=0,m=0; i<n; i=j ) {
    const Item& A = it.p[ord[i]];
    uint e = equal( A, A, 0 ), f_void = is_void( A.F );
    for( j=i+1; (j<n) && (cmp_fp( A.F, it.p[ord[j]].F )==0); j++ ) it.p[ord[j-1]].next = ord[j];
    // Without queries it is enough to say what each has in common with one.
    if( f_queries ) {
      it.p[ord[i]].last = ord[j-1];
      for( y=j; (y>i) && it.p[ord[y-1]].f_query; y-- ) for( x=i; x<y-1; x++ ) add_pair( ord[x], ord[y-1], 0, 100, e );
    } else {
      for( k=i,x=i; x<j; x++ ) {
        const FP &X=it.p[ord[x]].F, &K=it.p[ord[k]].F;
        if( qword(X.w)*X.h > qword(K.w)*K.h ) k = x;
      }
      for( x=i; x<j; x++ ) if( x!=k ) add_pair( ord[k], ord[x], 0, 100, e );
      ord[i] = ord[k];
    }
    if( !f_void ) ord[m++] = ord[i];
  }
  match( ord, m, key );

  // Two can match in more than one way.
  qsort( pr.p, pr.n, sizeof(Pair), by_pair );
  for( i=0,n=0; i<pr.n; i++ ) if( (n==0) || (pr.p[i].a!=pr.p[n-1].a) || (pr.p[i].b!=pr.p[n-1].b) ) pr.p[n++] = pr.p[i];
  qsort( pr.p, n, sizeof(Pair), by_match );
  for( i=0; i<n; i++ ) {
    const Pair &p=pr.p[i];
    const Item &A=it.p[p.a], &B=it.p[p.b];
    if( p.n==SAME ) printf( "same" ); else printf( "%3u%%", p.n );
    printf( "\t%u\t%s\t%ux%u\t%ux%u\t%s\t%s\n", p.m, turn_name[p.g], A.F.w, A.F.h, B.F.w, B.F.h, A.name, B.name );
  }
  if( fflush( stdout ) || ferror( stdout ) ) { fprintf( stderr, "jpgfp: write error\n" ); return 2; }
  return n_fail ? 1 : 0;
}

static void usage( void ) {
  fprintf( stderr,
    "usage: jpgfp h <file.jpg | @list> ...                  fingerprint files\n"
    "       jpgfp [-t N | -e N] [-u] m <lines> [<file.jpg | @list> ...]\n"
    "                                                       find what matches\n"
    "\n"
    "\"h\" writes a line for the first image of each file:\n"
    "  fingerprint  coefficient-hash.turn  WxH[! if damaged]  name\n"
    "The fingerprint is %u hashes; files with any one of them the same, at the same\n"
    "place, show the same thing.  xxxxxxxx is for nothing to go by.  The coefficient\n"
    "hash is the same for the same DCT coefficients, however they are coded, and if\n"
    "the image was turned without loss; then the digit after it is another.\n"
    "\n"
    "\"m\" reads such lines and writes the pairs that match, or those of the files\n"
    "given and the lines, one a line, with tabs:\n"
    "  how much of the fingerprint matches, \"same\" for equal coefficient hashes\n"
    "  how many of its hashes are equal\n"
    "  how the first is to be turned to get the second: - (not at all), rot90,\n"
    "         rot180, rot270 (clockwise), fliph, flipv, transpose, transverse\n"
    "  WxH, WxH, name, name     the bigger one, or the file given, is first\n"
    "Of lines with equal fingerprints only the biggest is matched with the others.\n"
    "\n"
    "  @list  is a file with a name on each line, @- standard input; so is - for\n"
    "         <lines>\n"
    "  -t N   the percentage that makes a match (default %u)\n"
    "  -e N   go by equal hashes instead: a match has at least N of the %u\n"
    "  -u     only images that are the same way up\n", uint(FP_ALL), uint(FP_MATCH), uint(FP_ALL) );
}

int main( int argc, char** argv ) {
  int a = 1;
  while( (a<argc) && (argv[a][0]=='-') && argv[a][1] ) {
    if( strcmp( argv[a], "-u" )==0 ) { opt_upright = 1; a++; continue; }
    uint n = a+1<argc ? uint(strtoul( argv[a+1], 0, 10 )) : 0;
    if( (n<1) || (n>100) ) { usage(); return 2; }
    if( strcmp( argv[a], "-t" )==0 ) opt_min = n;
    else if( strcmp( argv[a], "-e" )==0 ) opt_equal = n;
    else { usage(); return 2; }
    a += 2;
  }
  if( argc-a<2 || strlen(argv[a])!=1 ) { usage(); return 2; }
  HS.init();
  switch( argv[a][0] ) {
  case 'h': return cmd_h( argc-a-1, argv+a+1 );
  case 'm': return cmd_m( argv[a+1], argc-a-2, argv+a+2 );
  }
  usage();
  return 2;
}
