// jdtune -- codes again what a jpegdiff made by "mk.sh dump" wrote, by the models as
// they are in this executable, and says how many bytes that takes.  IDX/tune.py changes
// its parameters between runs: this way to try one takes a second, and not the search
// for a prediction.
//
//   jdtune [-v] [-p] [-b BLOCKS] FAMILY LIST [PART PARTS]
//
//   FAMILY  cm1, cm2, hd: only what that one codes counts
//   LIST    a text file: a weight and the name of a dump (without .cf, .hd, .pm) in each line
//   PARTS   to do only each PARTS'th of them, from PART on
//   -b      about how many blocks of each at most (0: all); name@N in the list: of this one
//   -v      what each takes      -p  a decoder too: is what it gets the same?

#define main jpegdiff_main
#include "../jpegdiff.cpp"
#undef main

#ifndef __linux__
#error "this is for Linux"
#endif
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#if HAVE_AVX2 && !defined(JDTUNE_PLAIN)
#pragma GCC target("avx2,fma,bmi,bmi2,lzcnt")
using namespace avx2;
#else
using namespace plain;
#endif

struct Dump {
  const byte *p,*e; size_t n;
  uint open_( const char* name ) {
    struct stat st; const int f = open( name, O_RDONLY ); p = 0; if( f<0 ) return 0;
    fstat( f, &st ); n = size_t(st.st_size); p = n ? (const byte*)mmap( 0, n, PROT_READ, MAP_PRIVATE|MAP_POPULATE, f, 0 ) : 0; close( f ); e = p+n;
    return p!=0 && p!=MAP_FAILED;
  }
  void done( void ) { munmap( (void*)p, n ); }
  uint get( void ) { uint x; if( e-p<4 ) die(); memcpy( &x, p, 4 ); p += 4; return x; }
  static void die( void ) { fprintf( stderr, "jdtune: a dump is damaged\n" ); exit(1); }
};

struct Block { const byte *c,*r; byte what,ok; };

// As code_coefs() does it.  f_own: what is not like A; else the rest
static double coefs( Dump& D, uint how, uint f_own, uint f_check, uint most ) {
  static CoefModel C; static CoefModel2 C2; const byte* start = D.p; Frame B; Block* bl[4]; uint i,m,b,x,y; int lw[4], zero[64]; double bits=0; Bytes o; short* back=0; size_t n_all=0,k;
  bzero( zero ); bzero( B ); if( D.get()!=0x3143444A ) D.die();
  const uint fit = D.get(); lw[0] = LW_BASE+int(D.get())*LW_STEP; lw[1] = LW_BASE+int(D.get())*LW_STEP; for( i=0; i<2; i++ ) if( lw[i]>LW_MAX ) lw[i] = LW_MAX;
  const uint has_own = D.get(); B.nc = D.get(); B.w = D.get(); B.h = D.get(); B.mcux = D.get(); B.mcuy = D.get(); D.get();
  const uint f_new = f_own || (fit>1);
  if( (how==1) ? f_new : !f_new || (f_own && !has_own) ) { D.p = start; return 0; }
  for( i=0; i<B.nc; i++ ) {
    Comp& c = B.c[i]; c.h = D.get(); c.v = D.get(); memcpy( c.q, D.p, 128 ); D.p += 128; c.bw = c.w8 = c.h*B.mcux; c.bh = c.h8 = c.v*B.mcuy;
    if( c.h>B.maxh ) B.maxh = c.h; if( c.v>B.maxv ) B.maxv = c.v;
  }
  const byte* own = has_own ? D.p : 0; if( own ) D.p += B.mcux*B.mcuy;
  for( i=0; i<B.nc; i++ ) {
    const size_t n = size_t(B.c[i].bw)*B.c[i].bh; bl[i] = (Block*)calloc( n, sizeof(Block) ); n_all += n;
    for( k=0; k<n; k++ ) {
      Block& b = bl[i][k]; if( D.p>=D.e ) D.die();
      b.what = *D.p++; if( b.what==0 ) continue;
      b.ok = *D.p++; b.c = D.p; D.p += 128; b.r = D.p; if( b.ok ) D.p += 256;
    }
  }
  // Those that the second model learns from
  byte* shown = 0; const uint band = B.mcuy<BAND ? B.mcuy : uint(BAND); uint rows = B.mcuy;
  if( most ) { for( x=0,i=0; i<B.nc; i++ ) x += B.c[i].h*B.c[i].v; x = most/(x*B.mcux)+1; if( x<rows ) rows = x; }
  if( f_own ) {
    shown = widened( own, B.mcux, B.mcuy, 4 ); for( x=0,i=0; i<B.nc; i++ ) x += B.c[i].h*B.c[i].v;
    for( x=12000/x,k=0; x && (k<size_t(B.mcux)*B.mcuy); k++ ) if( own[k]==0 ) { shown[k] = 1; x--; }
  }
  o.init(); if( f_check ) back = (short*)malloc( n_all*128 );
  for( uint pass=0; pass<=f_check; pass++ ) {                // 1: decode what was encoded
    if( f_check==0 ) CO.count(); else if( pass==0 ) CO.enc( &o ); else { CO.flush(); CO.dec( o.p, o.p+o.n ); }
    if( f_new ) C2.init( &B, band ); else C.init( &B, band, fit, lw );
    for( n_all=0,m=0; m<rows; m+=b ) {
      b = rows-m<band ? rows-m : band;
      for( i=0; i<B.nc; i++ ) for( y=0; y<b*B.c[i].v; y++ ) {
        for( x=0; x<B.c[i].bw; x++ ) {
          const uint j = y+m*B.c[i].v; const Block& q = bl[i][size_t(j)*B.c[i].bw+x]; short p[64]; int r[64]; if( q.what==0 ) continue;
          const uint mcu = j/B.c[i].v*B.mcux+x/B.c[i].h, mine = own ? own[mcu] : 0, n = q.what>1 ? 64 : 1; const uint was = CO.how; const qword cost = CO.cost;
          memcpy( p, q.c, 128 ); if( q.ok && !f_own ) memcpy( r, q.r, 256 );
          const int* const s = q.ok && !f_own ? r : zero;
          if( pass && (f_own ? mine : !mine) ) memset( p, 0, 128 );
          if( f_own ) {
            if( !mine ) CO.how = CO_COST;
            if( shown[mcu] ) C2.block( i, x, y, p, zero, n ); else C2.skip( i, x, y, p, 1 );
            if( !mine ) { CO.how = was; CO.cost = cost; }
          } else if( mine ) { if( f_new ) C2.skip( i, x, y, p, 0 ); else C.skip( i, x, y ); }
          else if( f_new ) C2.block( i, x, y, p, s, n ); else C.block( i, x, y, p, s, n );
          if( pass && memcmp( p, q.c, n*2 ) ) { fprintf( stderr, "jdtune: component %u, block %u,%u is not decoded as it was\n", i, x, j ); exit(1); }
        }
        if( f_new ) C2.next_row( i ); else C.next_row( i );
      }
    }
    if( pass==0 ) bits = f_check ? 0 : double(CO.cost)/65536;
    if( f_new ) C2.done(); else C.done();
  }
  if( f_check ) bits = double(o.n)*8;
  for( i=0; i<B.nc; i++ ) free( bl[i] ); free( shown ); free( back ); o.done(); D.p = start;
  return bits/8;
}

static double header( Dump& D ) {
  static ByteModel M; uint i; if( D.get()!=0x3148444A ) D.die();
  const uint na = D.get(), n = D.get(); const byte *a = D.p, *b = a+na; if( size_t(D.e-a)<size_t(na)+n ) D.die();
  CO.count(); M.init( head_dict, sizeof(head_dict), HEAD_FIRST, a, na, n ); for( i=0; i<n; i++ ) M.code( b[i] ); M.done();
  return double(CO.cost)/65536/8;
}

static double params( Dump& D ) {
  Frame A,B; Params P; Map m; Warp w; Tint t; byte* own=0;
  #define GET(x,n) { if( size_t(D.e-D.p)<size_t(n) ) D.die(); memcpy( x, D.p, n ); D.p += (n); }
  m.init(); w.init(); t.init(); GET( &A, sizeof(A) ) GET( &B, sizeof(B) ) GET( &P, sizeof(P) )
  if( P.own ) { const size_t n = size_t(B.mcux)*B.mcuy; own = (byte*)malloc( n ); GET( own, n ) P.own = own; }
  if( P.M.mode==PIX_FREE ) {
    Map t; GET( &t, sizeof(t) ) m.size( t.n[0], t.n[1] ); int *a = m.at[0], *b = m.at[1]; m = t; m.at[0] = a; m.at[1] = b;
    GET( a, m.n[0]*4 ) GET( b, m.n[1]*4 ) P.M.map = &m;
  }
  if( P.M.warp ) { Warp t; GET( &t, sizeof(t) ) w.size( B.w, B.h, t.step ); GET( w.v, size_t(w.n())*8 ) P.M.warp = &w; }
  if( P.M.tint ) {
    GET( &t, sizeof(t) ) const size_t n = t.size; t.v = (short*)malloc( n*8 ); t.u = (uint*)malloc( n*4 ); t.pt = (Tint::Point*)malloc( n*sizeof(t.pt[0]) );
    GET( t.v, n*8 ) GET( t.u, n*4 ) GET( t.pt, n*sizeof(t.pt[0]) ) P.M.tint = &t;
  }
  #undef GET
  CO.count(); NUM.init(); if( code_params( P, A, B )==0 ) { fprintf( stderr, "jdtune: these parameters cannot be\n" ); exit(1); }
  m.done(); w.done(); t.done(); free( own );
  return double(CO.cost)/65536/8;
}

int main( int argc, char** argv ) {
  uint f_v=0,f_check=0,most=0,k=0,part=0,parts=1; char s[1100]; double w,c,sum=0; Dump D;
  for( ; argc>1 && argv[1][0]=='-'; argc--,argv++ ) if( argv[1][1]=='v' ) f_v = 1; else if( argv[1][1]=='p' ) f_check = 1; else if( argc>2 ) { most = uint(atoi(argv[2])); argc--; argv++; }
  if( argc<3 ) { fprintf( stderr, "jdtune [-v] [-p] [-b blocks] cm1|cm2|hd list [part parts]\n" ); return 2; }
  if( argc>4 ) { part = uint(atoi(argv[3])); parts = uint(atoi(argv[4])); }
  FILE* f = fopen( argv[2], "r" ); if( f==0 ) { fprintf( stderr, "jdtune: cannot open %s\n", argv[2] ); return 2; }
  choose_code( 0 ); CRC.init(); const uint fam = !strcmp( argv[1], "cm1" ) ? 1 : !strcmp( argv[1], "cm2" ) ? 2 : 0;
  while( fscanf( f, "%lf %1000s", &w, s )==2 ) {
    if( (k++)%parts!=part ) continue;
    char* const at = strrchr( s, '@' ); const uint few = at ? uint(atoi(at+1)) : most; if( at ) *at = 0;
    const size_t l = strlen( s ); double t[2] = { 0,0 };
    for( uint i=0; i<(fam ? 1u : 2u); i++ ) {
      strcpy( s+l, fam ? ".cf" : i ? ".pm" : ".hd" ); if( !D.open_( s ) ) { fprintf( stderr, "jdtune: cannot read %s\n", s ); return 2; }
      if( fam ) { t[0] = coefs( D, fam, 0, f_check, few ); if( fam==2 ) t[0] += coefs( D, 2, 1, f_check, few ); }
      else t[i] = i ? params( D ) : header( D );
      munmap( (void*)(D.e-D.n), D.n );
    }
    c = t[0]+t[1]; s[l] = 0; if( f_v && c ) { if( fam ) printf( "%10.1f %s\n", c, s ); else printf( "%10.1f %10.1f %s\n", t[0], t[1], s ); }
    sum += c*w;
  }
  printf( "%.4f\n", sum );
  return 0;
}
