// -------------------------------------------------------------
// coder0i -- coder0's default model in integer arithmetic.
//
//   p = SSE[node]( mix2[c2, c1>>6, node]( C0[c2, c1, node], C1[c1, node] ) )
//
// bit by bit, with a binary range coder.  The model, its online optimizers and
// their knobs are those of ../coder0 (commit 0b315b0, all switches at their
// defaults); every number is fixed point, so the stream depends neither on the
// compiler, its flags and the C library nor on the machine.  No float or double
// is used anywhere.  ../coder0/INT-PORT-PLAN.md has the formats and why.
//
// Stream: byte 0 = VERSION (+ the mixer stage's code, 0 by default), bytes 1-4 =
// the length, low byte first, then the range coder's bits.  Any change of the coded
// stream needs a new VERSION.
//
// Builds: gc.sh, g.bat (shipping: knobs folded), "gc.sh tune" (-DTUNE: knobs
// patchable by IDX/opt.pl).  Both write the same stream.
// -------------------------------------------------------------

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <bit>
#include <new>
#include <sys/stat.h>

#ifndef INLINE
 #define INLINE   __attribute__((always_inline))
 #define NOINLINE __attribute__((noinline))
#endif

#if defined(__GNUC__)
 #define prefetch(p) __builtin_prefetch( p )
#else
 #define prefetch(p) ((void)0)
#endif

static_assert( (-3 >> 1) == -2 && sizeof(int) == 4, "two's complement and 32-bit int expected" );

typedef unsigned char      byte;
typedef unsigned short     word;
typedef unsigned int       uint;
typedef uint32_t           u32;

// The stage between the counters and S0: mix2, or one of two others (mixstage.inc)
#ifndef USE_MIXN
#define USE_MIXN 0
#endif
#ifndef USE_SSE2
#define USE_SSE2 0
#endif

#if USE_SSE2 && USE_MIXN
#error "USE_MIXN and USE_SSE2 name two stages for one place"
#elif USE_SSE2 != 0 && USE_SSE2 != 1
#error "USE_SSE2 is 0 or 1"
#endif

static const byte VERSION = 1;             // of the stream; 1..15

static const int SCALElog = 15;            // probabilities of the range coder
static const int SCALE    = 1<<SCALElog;

#include "fixmath.inc"
#include "constfloat.inc"
#include "rangecoder.inc"
#include "counter.inc"

// --- Knobs, contexts and parameter bundles --------------------------------
#include "sh_mapping.inc"
#include "MOD/sh_model-C0_p.inc"
#include "MOD/sh_model-C1_p.inc"
#include "MOD/sh_model-S0_p.inc"
#include "MOD/sh_model-M0_p.inc"
#if USE_SSE2
#include "MOD/sh_model-S2_p.inc"
#endif

#ifdef TUNE
 #define KCONST const                      // computed at start-up from the patched knobs
 enum { NB_MAX = 16 };                     // bound on the knots of a row of S0
#else
 #define KCONST constexpr                  // folded; fails to compile otherwise
 enum { NB_MAX = S0_NB < 2 ? 2 : S0_NB > 16 ? 16 : S0_NB };
#endif
#if USE_SSE2
enum { NBA_MAX = 8, NB2_MAX = std::clamp( S2_NBa, 2, 8 )*std::clamp( S2_NBb, 2, 8 ) };   // of an axis and of a row of SSE2: folded in both builds
#endif
#include "bundles.inc"

// --- Components and their tables ------------------------------------------
#include "mix2.inc"
#include "sse.inc"
#if USE_MIXN
#include "mixn.inc"
#endif
#if USE_SSE2
#include "sse2.inc"
#endif

typedef Counter<CP_C0> C0_Cell;
typedef Counter<CP_C1> C1_Cell;
typedef Knot           SSE_Cell;
#if USE_MIXN
typedef MixN<CP_M0, USE_MIXN> Mix2_Cell;
#else
typedef Mix2           Mix2_Cell;
#endif
[[maybe_unused]] static inline unsigned long long tbl_n( unsigned long long n ) { return n; }   // the tuning build's element counts
#include "MOD/sh_model-C0_h.inc"
#include "MOD/sh_model-C1_h.inc"
#include "MOD/sh_model-S0_h.inc"
#include "MOD/sh_model-M0_h.inc"
#if USE_SSE2
#include "MOD/sh_model-S2_h.inc"
#endif
#include "coupler.inc"
#include "mixstage.inc"

static_assert( C0_Cx_Volume == 65536*255 && C1_Cx_Volume == 256*255 && M0_Cx_Volume == 1024*255 && S0_Cx_Volume == 255,
               "the contexts are fixed: the couplers and the S0 filter depend on them" );

static Rangecoder rc;
static C0_T C0;                            // C0.C0_tbl[ C0_MakeCx(..) ]
static C1_T C1;
static S0_T S0;                            // a row of NB knots at S0.S0_tbl[ S0_MakeCx(..)*NB ]
static S0Group SG[64];                     // by node/4
static StepCoupler<C0Steps> ZC0;
static StepCoupler<C1Steps> ZC1;

// The cells of C0, C1 and M0 start as zero pages (.bss, or calloc in the tuning
// build) and are set up at their first use, when age is 0: a text touches a few
// percent of C0's 1.6 GB.
static bool model_init() {
  C0.C0_Init(); C1.C1_Init(); S0.S0_Init();
  for( uint i=0; i<uint( S0_Cx_Volume ); i++ ) for( int j=0; j<CP_S0::NB; j++ )
    S0.S0_tbl[ i*CP_S0::NB + j ].Init( Fx<16>::raw( CP_S0::SEEDS.a[j] ), Fx<16>::raw( CP_S0::SEEDS.b[j] ) );
  for( S0Group& g : SG ) g.Init();
  return ZC0.Init( C0_Cx_Volume ) && ZC1.Init( C1_Cx_Volume ) && MixStage::Init();
}

// The order of a context's 255 nodes in memory: the 15 of the first nibble, then
// each second nibble's 15 together, so that a byte touches two short runs.
struct NodeOrder {
  byte slot[256];
  constexpr NodeOrder() : slot{} {
    for( uint n=1; n<16; n++ ) slot[n] = byte( n-1 );
    for( uint h=0; h<16; h++ ) for( uint n=1; n<16; n++ ) {
      const uint l = std::bit_width( n ) - 1;                    // node n of the subtree under 16+h
      slot[ ((16+h) << l) + n - (1u << l) ] = byte( 15 + h*15 + n-1 );
    }
  }
};
static constexpr NodeOrder ORDER;

// code one bit in the context (c2, c1, node); encoding, bit is given
static INLINE inline uint code_bit( const uint c2, const uint c1, const uint node, uint bit ) {
  const uint b0 = C0_MakeCx( c2, c1, 1 ), i0 = b0 + ORDER.slot[node], i1 = C1_MakeCx( c2, c1, node );
  C0_Cell&   x0 = C0.C0_tbl[i0];
  C1_Cell&   x1 = C1.C1_tbl[i1];
  SSE_Cell*  sr = &S0.S0_tbl[ S0_MakeCx( c1, node )*CP_S0::NB ];
  S0Group&   sg = SG[ node >> 2 ];

  if( x0.age==0 ) x0.Init( CP_C0::SEEDN0, CP_C0::SEEDN1 );
  if( x1.age==0 ) x1.Init( CP_C1::SEEDN0, CP_C1::SEEDN1 );
  if( node < 128 ) {                       // the next bit's two cells of C0
    for( uint k=0; k<2; k++ ) {
      const uint in = b0 + ORDER.slot[ node*2 + k ];
      prefetch( &C0.C0_tbl[in] ); prefetch( (const char*)&C0.C0_tbl[in] + 64 );
      prefetch( ZC0.C + in*C0Steps::NP );
    }
  }

  const auto z0 = ZC0.Pull( c2, c1, node, i0, x0 );
  const auto z1 = ZC1.Pull( c2, c1, node, i1, x1 );
  MixStage xm( c2, c1, node );
  const C0_Cell::Pred   p0 = x0.Predict();
  const C1_Cell::Pred   p1 = x1.Predict();
  const SSE::Pred       ps = SSE::Predict( sr, &sg.lnK[ (node & 3)*CP_S0::NB ], xm.Predict( p0.z, p1.z ) );

  const uint p = uint( ps.p.v >> (30-SCALElog) );
  bit = rc.Code( p < 1 ? 1 : p > uint( SCALE-1 ) ? SCALE-1 : p, bit );

  // The error of the coded probability in the final logit, e = p - [bit==0],
  // goes back through the stages; each blends it with the error of its own
  // output (the E2E knobs).
  const Fx<30> e = ps.p - (bit ? Fx<30>::zero() : Fx<30>::one()), h = mul<30>( ps.p, Fx<30>::one() - ps.p );
  const Fx<24> em = mul<24>( e, ps.dz );
  x0.Update( bit, p0, p0.p, Whole{}, clip( mul<24>( em, xm.d0() ), 16 ) );
  x1.Update( bit, p1, p1.p, Whole{}, clip( mul<24>( em, xm.d1() ), 16 ) );
  xm.Update( bit, em, clip( mul<28>( mul<28>( h, ps.dz ), ps.dz ), 4 ) );
  SSE::Update( sr, sg, node & 3, bit, ps, to<24>( e ), h );
  ZC0.Push( z0, x0 ); ZC1.Push( z1, x1 );
  return bit;
}

// --- Files ----------------------------------------------------------------
static bool flen( FILE* f, u64& len ) {
#ifdef _WIN32
  if( _fseeki64( f, 0, SEEK_END ) ) return false;
  const long long n = _ftelli64( f );
#else
  if( fseeko( f, 0, SEEK_END ) ) return false;
  const long long n = ftello( f );
#endif
  if( n<0 || fseek( f, 0, SEEK_SET ) ) return false;
  len = n;
  return true;
}

// do two paths name one file?
static bool same_file( const char* a, const char* b ) {
#ifdef _WIN32
  char x[4096], y[4096];   // no inode numbers: the full paths, so links are not seen through
  return _fullpath( x, a, sizeof(x) ) && _fullpath( y, b, sizeof(y) ) && _stricmp( x, y )==0;
#else
  struct stat x, y;
  return stat( a, &x )==0 && stat( b, &y )==0 && x.st_dev==y.st_dev && x.st_ino==y.st_ino;
#endif
}

static int fail( int code, const char* what, const char* name ) {
  fprintf( stderr, "coder0i: %s: %s\n", name, what );
  return code;
}

int main( int argc, char** argv ) {
  const char mode = argc>=4 ? argv[1][0] : 0;
  if( mode!='c' && mode!='d' ) {
    printf(
      "Counter-mix compressor - SSE( mix2( C0, C1 ) ) of adaptive counter tables, integer arithmetic\n"
      "\n"
      "Usage: %s <mode> <input> <output>\n"
      "\n"
      "Arguments:\n"
      "  <mode>    'c' for compress, 'd' for decompress\n"
      "  <input>   Input file path\n"
      "  <output>  Output file path\n"
      "\n", argv[0]
    );
    return 1;
  }

  // everything that can be refused is, before the output file is opened (and truncated)
  const bool dec = mode=='d';
  FILE* f = fopen( argv[2],"rb" ); if( f==0 ) return fail( 2, "cannot open the input", argv[2] );
  byte head[5];
  u64 len = 0;
  if( !dec ) {
    if( !flen( f, len ) || len>0xFFFFFFFFu ) return fail( 2, "the input must be a seekable file under 4 GB", argv[2] );
    head[0] = VERSION + MixStage::CODE; for( int i=0; i<4; i++ ) head[1+i] = byte( len >> 8*i );
  } else {
    if( fread( head, 1,sizeof(head), f ) != sizeof(head) ) return fail( 4, "no header: not a coder0i file", argv[2] );
    if( head[0] != VERSION + MixStage::CODE ) return fail( 4, "not a coder0i file, or one of another version", argv[2] );
    for( int i=0; i<4; i++ ) len |= u64( head[1+i] ) << 8*i;
  }
  if( same_file( argv[2], argv[3] ) ) return fail( 3, "the output is the input file", argv[3] );
  if( !model_init() ) return fail( 6, "out of memory", argv[0] );
  FILE* g = fopen( argv[3],"wb" ); if( g==0 ) return fail( 3, "cannot open the output", argv[3] );

  if( !dec ) fwrite( head, 1,sizeof(head), g );
  rc.Start( dec ? f : g, dec );

  uint c1 = 0, c2 = 0;
  for( u64 pos=0; pos<len; pos++ ) {
    int c = 0;
    if( !dec ) { c = getc( f ); if( c==EOF ) return fail( 2, "read error", argv[2] ); }
    uint node = 1;
    for( int i=7; i>=0; i-- ) node += node + code_bit( c2, c1, node, (c>>i)&1 );
    if( dec ) {
      putc( byte( node ), g );
      // the encoder leaves out at most 12 bytes of 1 bits (64 pending ones and low)
      if( rc.past>16 ) return fail( 4, "the input is truncated: the output is wrong from there on", argv[2] );
    }
    c2 = c1; c1 = byte( node );
  }
  if( !dec ) rc.FinishEncode();
  C0.C0_Quit(); C1.C1_Quit(); S0.S0_Quit(); MixStage::Quit();

  // a full disk shows here at the latest: the last buffer is written by fclose
  const bool werr = ferror( g )!=0;
  if( fclose( g )!=0 || werr ) return fail( 5, "write error", argv[3] );
  fclose( f );
  return 0;
}
