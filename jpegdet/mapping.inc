// The runtime of IDX (IDX/IDX-FORMAT.md): what the code that IDX/idx2inc.pl makes of
// an .idx needs.  pjpg's mapping.inc, without its allocator.
//
// A map is given a description and after it a pattern of 0 and 1.  With pdesc and
// pmask the description starts with "!MAP!", so that IDX/tune.py and IDX/opt.pl find
// the pattern in the executable and can change it there.  mdesc and mmask (frozen, a
// line with "!") have none of that.  In the shipping build (Const 1) there are no maps,
// but only numbers and small tables.

#ifndef __max
#define __max(a,b) ((a)>(b) ? (a) : (b))
#define __min(a,b) ((a)<(b) ? (a) : (b))
#endif

// Thresholds: how many of the pattern's 1s are below x.  And as a number its bits.
struct mapping {
  int  left,Size,MSize; int* pmap; volatile int value;
  void Init( int L, const char* S ) {
    int i,j; S += strlen(S)+1; left = L-1; MSize = int(strlen(S)); value = 0;
    pmap = (int*)malloc( (MSize+1)*sizeof(int) ); if( pmap==0 ) out_of_memory();
    for( i=0,j=0; i<MSize; i++ ) { pmap[i] = j; j += S[i]&1; value = value*2+(S[i]&1); }
    pmap[i] = j; Size = j+1; value += L;
  }
  int map( int x ) const { x -= left; return pmap[x<0 ? 0 : x>MSize ? MSize : x]; }
  void inc( int& y, int r ) const { y = y*Size+map( r ); }
};

// The bits of x that are 1 in the pattern, in order
struct masking {
  int Size,SMSize,bits; int* pmap;
  void Init( const char* S ) {
    int i,j; uint mask=0; S += strlen(S)+1; const int n = int(strlen(S));
    for( bits=0,i=0; i<n; i++ ) { mask = mask*2+(S[i]&1); bits += S[i]&1; }
    SMSize = 1<<n; Size = 1<<bits; pmap = (int*)malloc( SMSize*sizeof(int) ); if( pmap==0 ) out_of_memory();
    for( i=0; i<SMSize; i++ ) { int v=0; for( j=n; j-->0; ) if( (mask>>j)&1 ) v = v*2+((i>>j)&1); pmap[i] = v; }
  }
  void inc( int& y, int r ) const { y = (y<<bits)+pmap[r&(SMSize-1)]; }
};

static mapping mapping_make( int L, const char* S ) { mapping m; m.Init( L, S ); return m; }
static masking masking_make( const char* S ) { masking m; m.Init( S ); return m; }

// (the pattern is a literal of its own: \x would take its first digits)
#define pdesc(Desc,Ofs,Map) mapping Desc = mapping_make( Ofs, "!MAP!" #Desc "!" #Ofs "\x00" Map )
#define pmask(Desc,Map)     masking Desc = masking_make( "!MAP!" #Desc "!0\x00" Map )
#define mdesc(Desc,Ofs,Map) mapping Desc = mapping_make( Ofs, #Desc "!" #Ofs "\x00" Map )
#define mmask(Desc,Map)     masking Desc = masking_make( #Desc "!0\x00" Map )

// Sizes are products that a search may make very large: those stay at the limit, and
// are refused when there is to be a table.
constexpr long long TC_VOLMAX = (long long)1<<60;
constexpr long long tc_vmul( long long a, long long b ) { return (a<=0) || (b<=0) || (a>TC_VOLMAX/b) ? TC_VOLMAX : a*b; }
constexpr int tc_clamp( int v, int lo, int hi ) { return v<lo ? lo : v>hi ? hi : v; }
static inline qword tbl_n( qword n ) { if( n>(1u<<26) ) { fprintf( stderr, "jpegdiff: a table is too large\n" ); exit(2); } return n; }
static inline void* tc_map( qword n ) { void* p = calloc( size_t(n), 1 ); if( p==0 ) out_of_memory(); return p; }
static inline void  tc_unmap( void* p, qword ) { free( p ); }
