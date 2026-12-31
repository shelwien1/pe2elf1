// gstt2dec - decoder for gstt2's archives (format GST5): one thread, no
// OpenCL, this file alone.
//
//   c++ -std=c++17 -O3 -march=native gstt2dec.cpp -o gstt2dec
//
//   gstt2dec d archive output       an archive of one file (gstt2 c)
//   gstt2dec x archive directory    every file of an archive (gstt2 a)
//
// The model's arithmetic is integer: every compiler and CPU decodes the same.
// AVX2 is used if the compiler may (-march), plain C++ otherwise.
//
// The archive.  var: LEB128, 7 bits a byte, the lowest first; svar: a var,
// 2x or -2x-1; words are little-endian.
//   "GST5"
//   var files; of each: var length and bytes of its name (none for c),
//     var size, u32 FNV-1a of its bytes
//   var segments; of each:
//     var runs; of each: var file, var offset, var bytes of the file after it
//     u8 mode: 0 stored, 1 modelled; +16: x86 branch targets are absolute
//     the segment's bytes (its runs one after another), or if modelled
//       var cs: the bytes of a lane (the last lane may be shorter)
//       u8 network | gt<<1 | gn<<5 | wide<<7, u8 lr, u8 lr2, u8 tb, u8 B, var R
//       u8 K, K x u8: the contexts, by their number in kPool
//       var lo, var span, var bytes of a range coder's stream: the alphabet
//         (256 adaptive bits), the lanes' compressed lengths-lo (raw bits)
//       with a network: u8 e/16, u8 h/16, 15 x svar multipliers, var bytes
//         of a range coder's stream: the weights
//       the lanes' streams, one after another
// The runs cover every file, each byte once, and nothing follows the last
// segment.  gn without gt has no effect.  The alphabet has a symbol; with one
// alone nothing is coded: the lanes' streams are there, but not used.  R = 1
// excludes contexts with r1,-1, the byte to be decoded.
//
// Decoding.  The lanes of a segment advance together, an epoch of up to B
// bytes at a time.  In an epoch every bit is predicted from the models as the
// last epoch left them: K contexts and three match models -> a mixer of two
// layers -> three final maps, then the network's correction.  After it the
// models learn from all of its bits at once, by rules that do not depend on
// the bits' order.  gstt2's README.md has the reasons.
// wide: the sums of an epoch are kept in their integers.  Without it (older
// archives) those of a segment with extreme data wrap around, and the decoder
// has to do the same.
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <type_traits>
#include <vector>
#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/mman.h>
#endif
#if defined(__AVX2__)
#include <immintrin.h>
#endif
#if defined(__GNUC__) || defined(__clang__)       // (clang for Windows is no __GNUC__)
#define INLINE __attribute__((always_inline)) inline
#define PREFETCH(p) __builtin_prefetch(p)
#else
#include <intrin.h>
#define INLINE __forceinline
#if defined(_M_X64)
#define PREFETCH(p) _mm_prefetch((const char*)(p), _MM_HINT_T0)
#else
#define PREFETCH(p) (void)(p)
#endif
#endif

typedef uint8_t byte;
typedef uint16_t word;
typedef uint32_t uint;
typedef uint64_t qword;
typedef int64_t i64;

[[noreturn]] static void die(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "\ngstt2dec: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

static INLINE uint Log2(uint x) {                // floor, x > 0
#if defined(__GNUC__) || defined(__clang__)
  return 31-uint(__builtin_clz(x));
#else
  unsigned long r; _BitScanReverse(&r, x); return r;
#endif
}
static INLINE uint Log2(qword x) { return x>>32 ? 32+Log2(uint(x>>32)) : Log2(uint(x)); }
static int Log2Up(qword n) { int p = 0; while( (qword(1)<<p)<n ) p++; return p; }
static INLINE int Clip(int x, int l) { return x<-l ? -l : x>l ? l : x; }

// zeroed memory, aligned to 64 bytes; a large one in pages of 2 MB, where
// Linux gives them for the asking (8% of the time)
template <class T> struct Buf {
  T* p = 0;
  void* m = 0;
  Buf() {}
  Buf(const Buf&) = delete;
  ~Buf() { free(m); }
  void Zero(size_t n) {
    free(m);
    const size_t k = n*sizeof(T), al = k>>22 ? 1u<<21 : 64;
    m = calloc(k+al, 1);
    if( !m ) die("out of memory (%zu MB more needed)", k>>20);
    p = (T*)((char*)m+(al-(uintptr_t(m)&(al-1))));
#if defined(__linux__)
    if( al>64 ) madvise((void*)p, k, MADV_HUGEPAGE);
#endif
  }
  T& operator[](size_t i) { return p[i]; }
};

// ---------------------------------------------------------------------------
// Input, the range decoder, adaptive bits
// ---------------------------------------------------------------------------
struct Rd {
  const byte *p, *e;
  const byte* Take(qword n) { if( qword(e-p)<n ) die("truncated input"); const byte* r = p; p += n; return r; }
  uint U8() { return *Take(1); }
  uint U32() { const byte* q = Take(4); return q[0]|q[1]<<8|q[2]<<16|uint(q[3])<<24; }
  qword Var() {
    qword x = 0;
    for( int s = 0; s<63; s += 7 ) { const uint c = U8(); x |= qword(c&127)<<s; if( c<128 ) return x; }
    const uint c = U8();                         // bit 63, the last one
    if( c>1 ) die("bad varint");
    return x|qword(c)<<63;
  }
  i64 SVar() { const qword x = Var(); return x&1 ? -i64((x+1)>>1) : i64(x>>1); }
};

// 32-bit range, probabilities of 16 bits; 0xFF past the stream's end
struct Decoder {
  const byte *p = 0, *e = 0;
  uint range = ~0u, code = 0;
  INLINE uint Get() { return p<e ? *p++ : 255; }
  INLINE void Renorm() { while( range<(1u<<24) ) { range <<= 8; code = code<<8|Get(); } }
  void Start(const byte* a, size_t n) { p = a; e = a+n; range = ~0u; for( int k = 0; k<4; k++ ) code = code<<8|Get(); }
  INLINE uint Bit(uint p1) {                     // p1: of a 1, in 1/65536
    const uint r = uint((qword(range)*p1)>>16);
    const bool bit = code<r;
    if( bit ) range = r; else { code -= r; range -= r; }
    Renorm();
    return bit;
  }
  uint Raw(int n) {                              // n equally likely bits, eight at a time
    uint v = 0;
    while( n>0 ) {
      const int k = std::min(n, 8);
      n -= k;
      range >>= k;
      const uint x = std::min(code/range, (1u<<k)-1);
      code -= range*x;
      Renorm();
      v = v<<k|x;
    }
    return v;
  }
};
struct ABit {                                    // of the headers and the weights
  uint p = 32768, n = 0;
  uint Get(Decoder& d) {
    const uint bit = d.Bit(p);
    const int r = n<255 ? int(131072/(2*n+3)) : 256;
    p = uint(std::min(65535-31, std::max(32, int(p)+int((i64(bit ? 65536-int(p) : -int(p))*r)>>16))));
    if( n<255 ) n++;
    return bit;
  }
};

// ---------------------------------------------------------------------------
// Tables.  The doubles are far enough from the next integer (8e-5 at least)
// for any IEEE exp, tanh and sqrt
// ---------------------------------------------------------------------------
enum { LIM = 2047, FLIM = 3071 };                // logits, 1/256 nat: of an input, of a result
struct Tabs {
  word sq[2*FLIM+2];                             // 65536/(1+e^-x), index x+FLIM
  short st[4096];                                // its inverse, of 12 bits
  word pq[4096];                                 // that in 40 steps
  word nq[1024];                                 // a node's low 10 bits: its row of the map | confidence<<12 | used<<15
  uint isq[1024];                                // 65536/sqrt(n)
  uint rate[5120];                               // 65536/(n+1/2)
  int sig[512], tanh[512];                       // the network's: 256/(1+e^-x), 128*tanh(x), of x+256 in 1/32
  Tabs() {
    for( int k = 0; k<=FLIM; k++ ) {
      const uint v = std::min(65535u, uint(65536/(1+exp(-k/256.0))));
      sq[FLIM+k] = word(v); sq[FLIM-k] = word(std::max(1u, 65536-v));
    }
    sq[2*FLIM+1] = 65535;
    for( int p = 0, x = -LIM; p<4096; p++ ) {
      while( x<LIM && sq[FLIM+x+1]<=p*16+8 ) x++;
      st[p] = short(x);
      pq[p] = word(std::min(39, (x+2048)*40/4096));
    }
    for( uint v = 0; v<1024; v++ ) {             // uses u (0..7, then two steps an octave), the last two bits
      const uint u = v>>2, z = u ? Log2(u) : 0, q = u<8 ? u : std::min(15u, 2*z+2+((u>>(z-1))&1));
      nq[v] = word(((v&3)*16+q)*40|(u==0 ? 0 : u<3 ? 1 : u<8 ? 2 : 3)<<12|(u ? 1 : 0)<<15);
    }
    isq[0] = 0;
    for( uint n = 1; n<1024; n++ ) isq[n] = uint(65536/sqrt(double(n)));
    for( uint n = 0; n<5120; n++ ) rate[n] = 131072/(2*n+1);
    for( int i = 0; i<512; i++ ) {
      const double x = (i-256)/32.0;
      sig[i] = int(floor(256/(1+exp(-x))+0.5));
      tanh[i] = std::min(127, int(floor(128*::tanh(x)+0.5)));
    }
  }
};
static const Tabs T;

// ---------------------------------------------------------------------------
// How a probability learns from its n uses in the epoch, e of them ones
// ---------------------------------------------------------------------------
// of full scale one, seen u times before: the mean over all uses
static INLINE uint Mean(uint p, uint u, uint n, uint e, int one) {
  if( n>4095 ) { const uint s = Log2(n)-11; n >>= s; e >>= s; }
  const i64 q = i64(p)+(((i64(e)*one-i64(n)*p)*T.rate[u+n])>>16);
  return q<0 ? 0 : q>one ? uint(one) : uint(q);
}
// a slot's node: probability 20 bits, uses 8 (+2), the last two bits.  acc: e<<16 | n
static INLINE uint Node(uint v, uint acc) {
  const uint n = acc&0xFFFF, e = acc>>16, u = (v>>2)&1023;
  const uint l = n==1 ? ((v<<1)&2)|e : e==n ? 3 : e==0 ? 0 : 2*e>=n ? 1 : 2;
  return Mean(v>>12, u, n, e, (1<<20)-1)<<12|std::min(u+n, 255u)<<2|l;
}
// an entry of a map: probability 22 bits, uses 10
static INLINE uint MapUpd(uint v, uint n, uint e) {
  return Mean(v>>10, v&1023, n, e, (1<<22)-1)<<10|std::min((v&1023)+n, 1023u);
}

static INLINE uint Mix(uint h, uint v) { h = (h^v)*0x9E3779B1u; return h^(h>>15); }
static INLINE uint Fin(uint h) { h *= 0x2D0A4C75u; return h^(h>>13); }

// ---------------------------------------------------------------------------
// Contexts
// ---------------------------------------------------------------------------
// oN: the last N bytes; bN[:m]: the byte N back [and mask m, hex]; rA,B[:m]:
// the byte A records and B bytes back; p: position in the record; w W V:
// hashes of the current word and the two before it; c: column in the line; l:
// length of the word; i1 i2: the two bytes that followed the last uses of the
// order-1/2 context; P: the lane
static const char* const kPool[] = {
  "o1", "o2", "o3", "o4", "o5", "o6", "o7", "o8",
  "w", "w+W", "w+V", "W+V", "c", "c+o1", "c+l", "o2+l",
  "b2", "b3", "b4", "b2+b3", "b1+b3", "b2+b4", "b3+b4", "b1+b4",
  "b2+b3+b4", "b1+b2+b4", "b4+b8", "b1+b5", "i1", "i2", "i1+o1", "i2+o1",
  "i1+o2", "b1:f0+b2:f0+b3:f0", "b1:e0+b2:e0+b3:e0+b4:e0", "p", "p+o1", "p+o2", "r1,0", "r1,0+o1",
  "r1,0+r2,0", "r1,0+r1,-1+r1,1", "r1,-1:e0+r1,0+r1,1:7+b1:1f", "r1,0+r2,0+b1:f", "r1,0+r2,0+r3,0", "r1,0+b2", "r1,0+r1,1", "r1,0+r1,-1",
  "P", "P+o1", "P+o2", "P+o3", "P+o4", "P+b2", "P+b3", "P+i1",
  "P+r1,0", "P+p", "P+w", "P+b2+b3", "P+b4", "P+r1,0+o1", "w+b1", "P+c",
};
enum { POOL = sizeof(kPool)/sizeof(kPool[0]) };
// A lane's fields, which the contexts mask and hash.  B1: the last four
// bytes, the last one lowest; B5: the four before them; W0 W1 W2: the words;
// CL: column | word length<<8; I: i1 | i2<<16; R: the bytes r1,0 | r1,-1<<8 |
// r1,1<<16 | r2,0<<24; RP: r3,0 | the position in the record<<8; LANE: +1
enum { F_B1, F_B5, F_W0, F_W1, F_W2, F_CL, F_I, F_R, F_RP, F_LANE, F_N };

enum { MAPN = 2560, RUNN = 512 };
struct Ctx {
  uint seed, f[3] = {}, m[3] = {};               // up to three masked fields, hashed in order
  int sh;                                        // 32-log2(slots)
  // Slots of 16 words: check<<16 | the last symbol<<8 | its run; the 15 nodes
  // of the tree of 4 bits.  A byte has two, one for each half; a slot is in
  // its place or in the one beside it
  Buf<uint> tab;
  uint map[MAPN], run[RUNN];                     // node -> probability; run -> that its symbol goes on
  short ms[MAPN+2*RUNN];                         // their logits; a run's by the bit it expects
  // their uses in the epoch, the ones<<32: a node's entry may have one for
  // every bit, up to 2048*16*8.  (Not wide: they wrap as they did in 16 bits)
  qword ac[MAPN+RUNN];
  struct Use { uint at, h; };                    // a lookup: the slot | found<<31, the hash
  std::vector<Use> use;                          // two a byte

  void Put(uint fi, uint ma) {
    int j = 0;
    while( m[j] && f[j]!=fi ) j++;
    f[j] = fi; m[j] |= ma;
  }
  // from its description; tb: log2 of the slots at most (no more than its values can use)
  void Init(int pool, int tb, uint R, uint lanes, size_t uses) {
    seed = 0x2F0F3D35u*uint(pool+1);
    for( const char* s = kPool[pool]; *s; ) {
      const char t = *s++;
      int a = 0, b = 0;
      uint k = 255;
      char* q = (char*)s;
      if( *s>='0' && *s<='9' ) a = int(strtol(s, &q, 10));
      if( *q==',' ) b = int(strtol(q+1, &q, 10));
      if( *q==':' ) k = uint(strtoul(q+1, &q, 16));
      s = *q=='+' ? q+1 : q;
      switch( t ) {
        case 'o': Put(F_B1, a>=4 ? ~0u : (1u<<8*a)-1); if( a>4 ) Put(F_B5, a==8 ? ~0u : (1u<<8*(a-4))-1); break;
        case 'b': Put(a<=4 ? F_B1 : F_B5, k<<8*((a-1)&3)); break;
        case 'r': if( a==3 ) Put(F_RP, k); else Put(F_R, k<<(a==2 ? 24 : b==0 ? 0 : b<0 ? 8 : 16)); break;
        case 'w': Put(F_W0, ~0u); break;
        case 'W': Put(F_W1, ~0u); break;
        case 'V': Put(F_W2, ~0u); break;
        case 'c': Put(F_CL, 255); break;
        case 'l': Put(F_CL, 15<<8); break;
        case 'p': Put(F_RP, ~255u); break;
        case 'i': Put(F_I, a==1 ? 0xFFFFu : 0xFFFF0000u); break;
        case 'P': Put(F_LANE, ~0u); break;
      }
    }
    int b = Bits(R, lanes);
    b = std::min(tb, b);
    sh = 32-b;
    tab.Zero(size_t(16)<<b);
    memset(ms, 0, sizeof(ms));
    memset(ac, 0, sizeof(ac));
    for( int j = 0; j<MAPN; j++ ) { map[j] = uint(T.sq[FLIM+j%40*4096/40+51-2048])<<16; if( j/40%16 ) SetMap(j); }
    for( int j = 0; j<RUNN; j++ ) { run[j] = 5u<<29; if( j>=8 ) SetRun(j); }
    use.assign(uses, Use());
  }
  int Bits(uint R, uint lanes) const {
    int b = 5;
    for( int j = 0; j<3; j++ ) if( m[j] ) switch( f[j] ) {
      case F_W0: case F_W1: case F_W2: b += 32; break;
      case F_LANE: b += Log2Up(lanes); break;
      case F_RP: b += (m[j]&255 ? 8 : 0)+(m[j]>>8 ? Log2Up(qword(R)+1) : 0); break;
      default: for( uint x = m[j]; x; x &= x-1 ) b++;
    }
    return b;
  }
  void SetMap(int j) { ms[j] = T.st[map[j]>>20]; }
  void SetRun(int j) { const short v = T.st[run[j]>>20]; ms[MAPN+j*2] = short(-v); ms[MAPN+j*2+1] = v; }

  INLINE uint Hash(const uint* F) const { return Fin(Mix(Mix(Mix(seed, F[f[0]]&m[0]), F[f[1]]&m[1]), F[f[2]]&m[2])); }
  static INLINE uint Tag(uint h) { return h&0xFFFF ? h&0xFFFF : 1; }
  static INLINE uint Uses(const uint* s) { return s[0] ? (s[1]>>2)&1023 : 0; }
  INLINE void Ahead(uint h) const { const uint* s = tab.p+size_t(h>>sh&~1u)*16; PREFETCH(s); PREFETCH(s+16); }
  // the slot of hash h, or an empty one and the less used of its two places
  INLINE const uint* Find(uint h, uint& at) const {
    alignas(64) static const uint none[16] = {};
    const uint tag = Tag(h), ix = h>>sh;
    const uint *s = tab.p+size_t(ix)*16, *q = tab.p+size_t(ix^1)*16;
    if( s[0]>>16==tag ) { at = ix|1u<<31; return s; }
    if( q[0]>>16==tag ) { at = (ix^1)|1u<<31; return q; }
    at = Uses(q)<Uses(s) ? ix^1 : ix;
    return none;
  }

  // The epoch's n lookups, in order, for the bytes Y.  Each slot learns
  // once, from all of its uses; one that no lookup found goes to the last
  // that would have it
  struct Ent { uint ix, last, use; };            // last: the lookup+1 | found<<30; use: its last one in uses
  void Learn(const byte* Y, uint n, bool wide) {
    static std::vector<uint> hash, uses;         // uses: the one before<<4 | the four bits
    static std::vector<Ent> en;
    const int b = Log2Up(n)+1;
    const uint mask = (1u<<b)-1;
    hash.assign(size_t(1)<<b, 0);
    if( en.size()<n ) { en.resize(n); uses.resize(n+1); }
    uint ne = 0, nu = 0;
    for( uint i = 0; i<n; i++ ) {
      const uint at = use[i].at, ix = at<<1>>1;
      uint p = (ix*0x9E3779B1u)>>(32-b);
      while( hash[p] && en[hash[p]-1].ix!=ix ) p = (p+1)&mask;
      if( !hash[p] ) { en[ne] = {ix, 0, 0}; hash[p] = ++ne; }
      Ent& e = en[hash[p]-1];
      e.last = std::max(e.last, (at>>31)<<30|(i+1));
      if( at>>31 ) { uses[++nu] = e.use<<4|(i&1 ? Y[i>>1]&15 : Y[i>>1]>>4); e.use = nu; }
    }
    for( uint j = 0; j<ne; j++ ) {
      if( j+8<ne ) PREFETCH(tab.p+size_t(en[j+8].ix)*16);
      const Ent& e = en[j];
      uint* s = tab.p+size_t(e.ix)*16;
      const uint i = (e.last&~(1u<<30))-1, y = Y[i>>1];
      auto one = [&](uint v) { v |= 16; for( uint k = 4; k>0; k-- ) s[v>>k] = Node(s[v>>k], 1+(((v>>(k-1))&1)<<16)); };
      if( !e.use ) {
        s[0] = Tag(use[i].h)<<16|(i&1 ? 0 : y<<8|1);
        for( int k = 1; k<16; k++ ) s[k] = 1u<<31;
        one(i&1 ? y&15 : y>>4);
        continue;
      }
      if( uses[e.use]<16 ) one(uses[e.use]);
      else {
        uint a[16] = {};
        for( uint u = e.use; u; u = uses[u]>>4 ) for( uint k = 4, v = 16|(uses[u]&15); k>0; k-- ) a[v>>k] += 1+(((v>>(k-1))&1)<<16);
        for( int k = 1; k<16; k++ ) if( a[k] ) s[k] = Node(s[k], a[k]);
      }
      if( !(i&1) ) {                             // the last symbol and its run
        const uint r = s[0]&0xFFFF;
        s[0] = (s[0]&0xFFFF0000u)|(r&255 && r>>8==y ? std::min(r&255, 254u)+1+(r&0xFF00) : y<<8|1);
      }
    }
    ac[MAPN] = 0;                                // no run
    auto upd = [wide](uint& v, qword& a) {
      uint n = uint(a), e = uint(a>>32);
      if( !wide ) { e = n+(e<<16); n = e&0xFFFF; e >>= 16; }
      v = MapUpd(v, n, e); a = 0;
    };
    for( int j = 0; j<MAPN; j++ ) if( ac[j] ) { upd(map[j], ac[j]); SetMap(j); }
    for( int j = 0; j<RUNN; j++ ) if( ac[MAPN+j] ) { upd(run[j], ac[MAPN+j]); SetRun(j); }
  }
};

// ---------------------------------------------------------------------------
// The alphabet's bit tree: node c0 (the byte's bits so far after a leading 1)
// is coded if both its subtrees hold a symbol
// ---------------------------------------------------------------------------
struct Tree {
  short id[256];                                 // its number, or -1
  byte force[256];                               // the bit if it is not coded
  byte sym[256];                                 // a byte's number in the alphabet
  int nn = 0, A = 0;
  explicit Tree(const byte* mask) {
    uint s[512];
    for( int i = 0; i<256; i++ ) { sym[i] = byte(A); A += mask[i]; s[256+i] = mask[i]; }
    for( int k = 255; k>0; k-- ) s[k] = s[2*k]+s[2*k+1];
    for( int k = 1; k<256; k++ ) { id[k] = s[2*k] && s[2*k+1] ? short(nn++) : short(-1); force[k] = s[2*k+1]>0; }
  }
};

// ---------------------------------------------------------------------------
// Products of 16-bit integers, n a multiple of 16.  The mixer's sums may wrap
// ---------------------------------------------------------------------------
static INLINE int Dot(const short* a, const short* b, int n) {
#if defined(__AVX2__)
  __m256i s = _mm256_setzero_si256();
  for( int j = 0; j<n; j += 16 ) s = _mm256_add_epi32(s, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(a+j)), _mm256_loadu_si256((const __m256i*)(b+j))));
  __m128i q = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  q = _mm_add_epi32(q, _mm_shuffle_epi32(q, 0x4E));
  return _mm_cvtsi128_si32(_mm_add_epi32(q, _mm_shuffle_epi32(q, 0xB1)));
#else
  uint r = 0;
  for( int j = 0; j<n; j++ ) r += uint(a[j]*b[j]);
  return int(r);
#endif
}
// o = W v, W of R rows and C columns.  W is in blocks of 16 rows, by pairs of
// columns: the 16 rows' two weights side by side
static void MatVec(const short* w, int R, int C, const short* v, int* o) {
  for( int r = 0; r<R; r += 16, w += 16*C, o += 16 ) {
#if defined(__AVX2__)
    __m256i a = _mm256_setzero_si256(), b = a;
    for( int j = 0; j<C; j += 2 ) {
      int p;
      memcpy(&p, v+j, 4);
      const __m256i x = _mm256_set1_epi32(p);
      a = _mm256_add_epi32(a, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(w+j*16)), x));
      b = _mm256_add_epi32(b, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(w+j*16+16)), x));
    }
    _mm256_storeu_si256((__m256i*)o, a);
    _mm256_storeu_si256((__m256i*)(o+8), b);
#else
    int a[16] = {};
    for( int j = 0; j<C; j += 2 ) for( int k = 0; k<16; k++ ) a[k] += w[j*16+2*k]*v[j]+w[j*16+2*k+1]*v[j+1];
    memcpy(o, a, sizeof(a));
#endif
  }
}

// ---------------------------------------------------------------------------
// The network: a GRU over the bytes that corrects the bank's predictions
//   x = E[last symbol],  z = sig(ZX x + ZH h + zb),  r = sig(RX x + RH h + rb)
//   c = tanh(CX x + CH (r*h) + cb),  h += z*(c-h)
//   y = O h,  g = G h + gb,  a bit's logit = st*(1+g) + V[node] y + vb[node]
// st: the logit of the bank's p.  Weights are integers up to 2047, each
// matrix with a multiplier in 2^-24; z and r are in 1/256, h and c in 1/128,
// y and the sums before sig and tanh in 1/32, g and the logits in 1/256
// ---------------------------------------------------------------------------
enum { N_E, N_ZX, N_RX, N_CX, N_ZH, N_RH, N_CH, N_O, N_V, N_G, N_ZB, N_RB, N_CB, N_VB, N_GB, N_N };
enum { MAXH = 256, MAXE = 64, NF = 24 };
static const i64 NHALF = i64(1)<<(NF-1);
struct NetLane { alignas(32) short h[MAXH]; alignas(32) short y[MAXE]; int g; };
struct Net {
  int e = 0, h = 0;
  i64 M[N_N];
  bool narrow = true;                            // the gates' multipliers fit 32 bits
  std::vector<short> w[N_N];
  std::vector<i64> kb[3], kv;                    // the biases of the gates and the nodes, scaled, with the rounding

  static int Weight(Decoder& d, ABit& zero, ABit& sign, ABit* un, ABit* esc) {
    if( zero.Get(d) ) return 0;
    const bool neg = sign.Get(d);
    int x = 1;
    while( x<24 && un[x].Get(d) ) x++;           // unary up to 24, then Elias-gamma
    if( x==24 ) {
      int b = 0;
      while( b<12 && esc[b].Get(d) ) b++;
      x = int(d.Raw(b)|1u<<b)+23;
    }
    return neg ? -x : x;
  }
  void Read(Rd& r, const Tree& tr) {
    e = int(r.U8())*16; h = int(r.U8())*16;
    if( e<16 || e>MAXE || h<16 || h>MAXH ) die("corrupt model");
    const int A = tr.A, nn = tr.nn;
    const int dim[N_N][2] = {{A+1, e}, {h, e}, {h, e}, {h, e}, {h, h}, {h, h}, {h, h}, {e, h}, {nn, e}, {1, h}, {h, 1}, {h, 1}, {h, 1}, {nn, 1}, {1, 1}};
    for( i64& m : M ) { m = r.SVar(); if( m<-(i64(1)<<32) || m>i64(1)<<32 ) die("corrupt model"); }
    for( int k = N_ZX; k<=N_CH; k++ ) narrow = narrow && M[k]==int(M[k]);
    const qword len = r.Var();
    Decoder d;
    d.Start(r.Take(len), size_t(len));
    for( int k = 0; k<N_N; k++ ) {
      const int R = dim[k][0], C = dim[k][1];
      ABit zero, sign, un[24], esc[16];
      w[k].resize(size_t(R)*C);
      for( short& x : w[k] ) { const int v = Weight(d, zero, sign, un, esc); if( abs(v)>2047 ) die("corrupt model"); x = short(v); }
      if( k<N_ZX || k>N_O ) continue;
      const std::vector<short> q = w[k];         // to MatVec's order
      size_t p = 0;
      for( int a = 0; a<R; a += 16 ) for( int j = 0; j<C; j += 2 ) for( int i = 0; i<16; i++ ) { w[k][p++] = q[size_t(a+i)*C+j]; w[k][p++] = q[size_t(a+i)*C+j+1]; }
    }
    for( int k = 0; k<3; k++ ) for( short b : w[N_ZB+k] ) kb[k].push_back(M[N_ZB+k]*b+NHALF+(i64(256)<<NF));
    for( short b : w[N_VB] ) kv.push_back(M[N_VB]*b+NHALF);
  }

  // o = floor((M[k] a + M[k+3] b + bias)/2^24 + 1/2) in -256..255, + 256
  void Gate(int k, const int* a, const int* b, int* o) const {
    const i64 ma = M[N_ZX+k], mb = M[N_ZH+k], top = (i64(512)<<NF)-1;
    const i64* c = kb[k].data();
    int i = 0;
#if defined(__AVX2__)
    const __m256i A = _mm256_set1_epi64x(ma), B = _mm256_set1_epi64x(mb), L = _mm256_set1_epi64x(top), z = _mm256_setzero_si256();
    if( narrow ) for( ; i<h; i += 8 ) {
      const __m256i x = _mm256_loadu_si256((const __m256i*)(a+i)), y = _mm256_loadu_si256((const __m256i*)(b+i));
      const __m256i c0 = _mm256_loadu_si256((const __m256i*)(c+i)), c1 = _mm256_loadu_si256((const __m256i*)(c+i+4));
      // the even and the odd rows
      __m256i s = _mm256_add_epi64(_mm256_mul_epi32(A, x), _mm256_mul_epi32(B, y));
      __m256i t = _mm256_add_epi64(_mm256_mul_epi32(A, _mm256_srli_epi64(x, 32)), _mm256_mul_epi32(B, _mm256_srli_epi64(y, 32)));
      s = _mm256_add_epi64(s, _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(c0, c1), 0xD8));
      t = _mm256_add_epi64(t, _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(c0, c1), 0xD8));
      s = _mm256_andnot_si256(_mm256_cmpgt_epi64(z, s), _mm256_blendv_epi8(s, L, _mm256_cmpgt_epi64(s, L)));
      t = _mm256_andnot_si256(_mm256_cmpgt_epi64(z, t), _mm256_blendv_epi8(t, L, _mm256_cmpgt_epi64(t, L)));
      _mm256_storeu_si256((__m256i*)(o+i), _mm256_blend_epi32(_mm256_srli_epi64(s, NF), _mm256_slli_epi64(t, 32-NF), 0xAA));
    }
#endif
    for( ; i<h; i++ ) o[i] = int(std::min(top, std::max(i64(0), ma*a[i]+mb*b[i]+c[i]))>>NF);
  }
  void Out(NetLane& s) const {
    alignas(32) int a[MAXE];
    MatVec(w[N_O].data(), e, h, s.h, a);
    for( int k = 0; k<e; k++ ) s.y[k] = short(std::min(i64(255), std::max(i64(-256), (M[N_O]*a[k]+NHALF)>>NF)));
    s.g = int(std::min(i64(1023), std::max(i64(-255), (M[N_G]*Dot(w[N_G].data(), s.h, h)+M[N_GB]*w[N_GB][0]+NHALF)>>NF)));
  }
  // the states of n lanes after a symbol each: matrix by matrix, which stays in the cache
  enum { MAXN = 8 };
  void Step(NetLane* const* s, const int* sym, int n) const {
    alignas(32) int a[MAXH], b[MAXH], z[MAXN][MAXH], c[MAXN][MAXH];
    alignas(32) short rh[MAXN][MAXH];
    for( int k = 0; k<3; k++ ) for( int l = 0; l<n; l++ ) {
      MatVec(w[N_ZX+k].data(), h, e, &w[N_E][size_t(sym[l])*e], a);
      MatVec(w[N_ZH+k].data(), h, h, k<2 ? s[l]->h : rh[l], b);
      Gate(k, a, b, a);
      if( k==0 ) for( int i = 0; i<h; i++ ) z[l][i] = T.sig[a[i]];
      else if( k==1 ) for( int i = 0; i<h; i++ ) rh[l][i] = short((T.sig[a[i]]*s[l]->h[i]+128)>>8);
      else for( int i = 0; i<h; i++ ) c[l][i] = T.tanh[a[i]];
    }
    for( int l = 0; l<n; l++ ) {
      short* p = s[l]->h;
      for( int i = 0; i<h; i++ ) p[i] = short(((256-z[l][i])*p[i]+z[l][i]*c[l][i]+128)>>8);
    }
    for( int l = 0; l<n; l++ ) Out(*s[l]);
  }
  // the final p of node nd's bit, from the bank's
  INLINE uint P(const NetLane& s, int nd, uint p) const {
    const i64 z = ((M[N_V]*Dot(&w[N_V][size_t(nd)*e], s.y, e)+kv[nd])>>NF)+((T.st[p>>4]*(256+s.g))>>8);
    return T.sq[FLIM+int(std::min(i64(FLIM), std::max(i64(-FLIM), z)))];
  }
};

// ---------------------------------------------------------------------------
// The bank
// ---------------------------------------------------------------------------
enum { MAXC = 32, MAXB = 16, MAXLANES = 2048, NM = 3, MHB = 18, LMB = 12, MATN = 36*8, APR = 33 };
// (uses and ones share 32 bits where a byte of the epoch is one use at most)
static_assert(MAXLANES*MAXB<65536, "the packed counts need more than 16 bits");
static const uint kMatch[NM] = {4, 8, 4};        // the bytes a match starts from
// (matches 0 and 1 look up tables of all lanes' bytes before the epoch, by
// the last 4 and 8 bytes; match 2 the lane's own table, LMB bits a lane, by
// the last 4, updated at every byte)

struct Cfg {
  uint cs = 0, R = 0;                            // bytes of a lane, of a record (0: none)
  int gt = 0, gn = 0;                            // of the bits with an error under 128<<gt, the mixer's first layer
  int lr = 0, lr2 = 0;                           //   learns from 1 in 2^gn (0: none); the layers' rates, 1/1000
  int tb = 0, B = 0;                             // log2 of a table's slots, at most; bytes of an epoch, at most
  bool wide = false;                             // the maps' counts do not wrap at 16 bits, the mixer's sums and weights at 32
  std::vector<byte> ctx;
};

struct Lane {
  uint F[F_N] = {};
  uint ls = 0;                                   // where the line starts
  uint mlen[NM] = {}, mt[NM] = {}, mb[NM] = {};  // a match: its length, the step and the lane's start it points to
  uint cand[NM] = {};                            // where one may start, once the next byte agrees
  uint i20 = 0;                                  // Bank::After of two zeros
  uint* i2 = 0;                                  // Bank::After of the last two bytes
  word i1[256] = {};
  Decoder dec;
  NetLane net;
};

struct Bank {
  const Cfg& c;
  const Tree& tree;
  const Net* const net;                          // or none
  byte* const d;                                 // the segment
  const uint n, cs, R;
  const int nl, K, ng, S;                        // lanes, contexts, groups of 8 pairs of inputs, weight sets
  std::vector<Lane> L;
  std::vector<Ctx> cx;
  std::vector<uint> i2t;                         // by lane, a hash table: two bytes<<16 | the two that followed them last
  int i2b = 0;                                   // log2 of a lane's part
  // matches: by length and bit, that the byte expected goes on; the last places of a hash
  uint mctr[NM][MATN], mac[NM][MATN];
  std::vector<uint> mht[NM], mh[NM], lmt;
  // The first layer: weight rows of ng*16, in groups of 16: first the eight
  // for the pairs' low halves.  The products use the weights' top halves, v,
  // in the pairs' order.  g: the epoch's gradients
  Buf<int> w, g;
  Buf<short> v;
  std::vector<qword> rv;                         // by row: RMSProp's V (StepRow)
  int s1 = 0, s2 = 0, lim = 0;                   // wide: a gradient's shift (s2: the third set's), the weights' limit
  alignas(32) int w2[256][8], g2[256][8];        // the second layer, by the partial byte
  alignas(32) short v2[256][8];
  // the uses of rows: a partial byte's, order 1, order 2, the record's byte, the confidence's
  uint C0[512], H[3][256], cf[1024];
  // three final maps, one after another; ev: the entries used*2 + the bit
  enum { AP1 = 256*APR, AP2 = AP1+65536*APR, APN = AP2+65536*APR };
  std::vector<word> apm;
  std::vector<uint> apc, ev, apt;
  std::vector<byte> Y;                           // the epoch's bytes
  uint nr = 0;                                   // how many

  // where the weight sets start, selected by: the partial byte; order 1; the
  // confidence of contexts 2-6; order 2; the byte a record back
  enum { S1 = 256, S2 = S1+2048, S3 = S2+1024, S4 = S3+2048, S5 = S4+2048 };

  uint Len(int b) const { return std::min(cs, n-uint(b)*cs); }

  Bank(const Cfg& cc, const Tree& t, const Net* nt, byte* out, uint size, int lanes) : c(cc), tree(t), net(nt), d(out), n(size), cs(cc.cs), R(cc.R),
      nl(lanes), K(int(cc.ctx.size())), ng((K+9)/8), S(cc.R ? 5 : 4), L(size_t(lanes)), cx(cc.ctx.size()) {
    const size_t r = size_t(nl)*c.B;
    // (a gradient is below 2^19: 4096 fit an int; a row of the third set may
    // get one for every bit of the epoch, others one for every byte)
    if( c.wide ) {
      while( (size_t(4096)<<s1)<r ) s1++;
      while( (size_t(4096)<<s2)<r*8 ) s2++;
      lim = (1<<30)-1;
    }
    bool i2 = false;
    for( int k = 0; k<K; k++ ) {
      cx[k].Init(c.ctx[k], c.tb, R, uint(nl), r*2);
      for( int j = 0; j<3; j++ ) i2 = i2 || (cx[k].f[j]==F_I && cx[k].m[j]>>16);
    }
    if( i2 ) { i2b = std::min(16, Log2Up(qword(cs)*2)); i2t.assign(size_t(nl)<<i2b, 0); }
    for( int b = 0; b<nl; b++ ) L[b].F[F_LANE] = uint(b)+1;
    for( int m = 0; m<NM; m++ ) { std::fill(mctr[m], mctr[m]+MATN, 3u<<30); mht[m].assign(m<2 ? size_t(1)<<MHB : 0, 0); mh[m].resize(r); }
    lmt.assign(size_t(nl)<<LMB, 0);
    memset(mac, 0, sizeof(mac));
    const int W = ng*16, rows = S==5 ? S5 : S4;
    w.Zero(size_t(rows)*W); g.Zero(size_t(rows)*W); v.Zero(size_t(rows)*W); rv.assign(size_t(rows), 0);
    for( int k = 0; k<2*K+NM+1; k++ ) {          // the bias (2K+2) starts at 0
      if( k==2*K+2 ) continue;
      const int x = int((5ll<<27)/(2*K));
      for( int q = 0; q<rows; q++ ) { w[size_t(q)*W+(k&~15)+(k&1)*8+(k&15)/2] = x; v[size_t(q)*W+k] = short(x>>16); }
    }
    memset(w2, 0, sizeof(w2)); memset(g2, 0, sizeof(g2)); memset(v2, 0, sizeof(v2));
    for( int q = 0; q<256; q++ ) for( int s = 0; s<S; s++ ) { w2[q][s] = (1<<28)/S; v2[q][s] = short(((1<<28)/S)>>16); }
    apm.resize(APN); apc.assign(APN, 0); ev.resize(r*24); apt.resize(r*24+1);
    for( size_t j = 0; j<APN; j++ ) apm[j] = T.sq[FLIM+Clip((int(j%APR)-16)*128, LIM)];
    memset(C0, 0, sizeof(C0)); memset(H, 0, sizeof(H)); memset(cf, 0, sizeof(cf));
    Y.resize(r);
  }

  // --- what the bytes alone decide ---
  INLINE uint After1(uint key) const { return i2b==16 ? key : (key*0x9E3779B1u)>>(32-i2b); }
  INLINE uint* After(int b, uint key) {
    if( !key ) return &L[b].i20;
    uint* t = &i2t[size_t(b)<<i2b];
    uint p = After1(key);
    while( t[p] && t[p]>>16!=key ) p = (p+1)&((1u<<i2b)-1);
    return t+p;
  }
  // lane b's fields for its byte at step t (position i)
  INLINE void Fields(int b, uint i, uint t) {
    Lane& l = L[b];
    uint* F = l.F;
    if( t ) {
      const uint ch = d[i-1], lc = ch>='A' && ch<='Z' ? ch+32 : ch;
      F[F_B5] = F[F_B5]<<8|F[F_B1]>>24;
      F[F_B1] = F[F_B1]<<8|ch;
      uint wl = F[F_CL]>>8;
      if( (lc>='a' && lc<='z') || ch>=128 ) { F[F_W0] = (F[F_W0]+lc+1)*0x6F4F2A45u; if( wl<15 ) wl++; }
      else { if( F[F_W0] ) { F[F_W2] = F[F_W1]; F[F_W1] = F[F_W0]; } F[F_W0] = wl = 0; }
      if( ch==10 ) l.ls = t;
      F[F_CL] = std::min(t-l.ls, 255u)|wl<<8;
      const uint b2 = (F[F_B1]>>8)&255;
      if( t>1 ) l.i1[b2] = word(l.i1[b2]<<8|ch);
      F[F_I] = l.i1[ch];
      if( i2b ) {
        if( t>2 ) *l.i2 = (F[F_B1]>>8)<<16|((*l.i2<<8|ch)&0xFFFF);
        l.i2 = After(b, F[F_B1]&0xFFFF);
        F[F_I] |= *l.i2<<16;
      }
    }
    if( R ) {
      auto by = [&](uint j) -> uint { return t>=j ? d[i-j] : 0; };
      F[F_R] = by(R)|by(R-1)<<8|by(R+1)<<16|by(2*R)<<24;
      F[F_RP] = by(3*R)|(i%R)<<8;
    }
  }
  // Its matches, in an epoch from t0.  They point at bytes the lane knows:
  // any lane's before the epoch, its own before t.  r: the byte's record
  INLINE void Match(int b, uint i, uint t, uint t0, uint r) {
    Lane& l = L[b];
    for( int m = 0; m<NM; m++ ) {
      uint& len = l.mlen[m];
      if( t ) {
        if( len ) { if( d[l.mb[m]+l.mt[m]]==d[i-1] ) { l.mt[m]++; if( len<400 ) len++; } else len = 0; }
        if( !len && l.cand[m] ) {                // looked up a byte ago
          const uint q = l.cand[m]-1, qt = q/uint(nl), qp = q%uint(nl)*cs+qt;      // where that byte would be
          uint z = 0;
          while( z<16 && z<=qt && z<t && d[qp-z]==d[i-1-z] ) z++;
          if( z>=kMatch[m] ) { len = z; l.mt[m] = qt+1; l.mb[m] = qp-qt; }
        }
        if( len && (l.mt[m]>=cs || l.mb[m]+l.mt[m]>=n || (l.mt[m]>=t0 && (l.mb[m]!=i-t || l.mt[m]>=t))) ) len = 0;
      }
      mh[m][r] = ~0u;
      l.cand[m] = 0;
      if( t>=kMatch[m] ) {
        uint x = Mix(uint(m), l.F[F_B1]);
        if( m==1 ) x = Mix(x, l.F[F_B5]);
        if( m==2 ) {                             // the lane's own table, at once
          uint& p = lmt[(size_t(b)<<LMB)+(((x^(x>>15))*0x9E3779B1u)>>(32-LMB))];
          if( !len && p ) l.cand[m] = p*uint(nl)+uint(b)+1;
          p = t;
          continue;
        }
        x = ((x^(x>>15))*0x9E3779B1u)>>(32-MHB);
        mh[m][r] = x;
        if( !len ) l.cand[m] = mht[m][x];
      }
    }
  }

  // --- the mixer ---
  // o: the sets' outputs and the bias; returns the second layer's.  x: the
  // inputs, NG groups of 8 pairs; row: the sets' rows
  template <int NG, int SS> INLINE int Mix2(const short* x, const uint* row, const short* u2, short* o) const {
#if defined(__AVX2__)
    __m256i a[SS];
    for( int s = 0; s<SS; s++ ) {
      const short* q = v.p+size_t(row[s])*(NG*16);
      a[s] = _mm256_madd_epi16(_mm256_load_si256((const __m256i*)x), _mm256_load_si256((const __m256i*)q));
      for( int k = 1; k<NG; k++ ) a[s] = _mm256_add_epi32(a[s], _mm256_madd_epi16(_mm256_load_si256((const __m256i*)x+k), _mm256_load_si256((const __m256i*)q+k)));
    }
    const __m256i z = _mm256_setzero_si256();
    const __m256i p = _mm256_hadd_epi32(_mm256_hadd_epi32(a[0], a[1]), _mm256_hadd_epi32(a[2], a[3])), q = _mm256_hadd_epi32(_mm256_hadd_epi32(SS==5 ? a[SS-1] : z, z), z);
    const __m128i lim = _mm_set1_epi16(LIM), lo = _mm_set1_epi16(-LIM);
    // (packs clips to 16 bits first, which changes nothing)
    __m128i r = _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(_mm256_castsi256_si128(p), _mm256_extracti128_si256(p, 1)), 12),
                                _mm_srai_epi32(_mm_add_epi32(_mm256_castsi256_si128(q), _mm256_extracti128_si256(q, 1)), 12));
    r = _mm_insert_epi16(_mm_max_epi16(_mm_min_epi16(r, lim), lo), 77, SS);
    _mm_store_si128((__m128i*)o, r);
    r = _mm_madd_epi16(r, _mm_load_si128((const __m128i*)u2));
    r = _mm_add_epi32(r, _mm_shuffle_epi32(r, 0x4E));
    return _mm_cvtsi128_si32(_mm_add_epi32(r, _mm_shuffle_epi32(r, 0xB1)));
#else
    for( int k = 0; k<8; k++ ) o[k] = 0;
    for( int s = 0; s<SS; s++ ) o[s] = short(Clip(Dot(x, v.p+size_t(row[s])*(NG*16), NG*16)>>12, LIM));
    o[SS] = 77;
    int a = 0;
    for( int k = 0; k<8; k++ ) a += o[k]*u2[k];
    return a;
#endif
  }
  // a row's gradient: inputs times error e, (x*(e>>1)+64)>>7, or s bits less
  template <int NG> static INLINE void Grad(const short* x, int* q, int e, int s) {
    e >>= 1;
#if defined(__AVX2__)
    const __m256i lo = _mm256_set1_epi32(e&0xFFFF), hi = _mm256_set1_epi32(int(uint(e)<<16)), r = _mm256_set1_epi32(64<<s), c = _mm256_set1_epi32(7+s);
    for( int k = 0; k<NG; k++ ) {
      const __m256i y = _mm256_load_si256((const __m256i*)x+k);
      __m256i *a = (__m256i*)q+2*k, *b = a+1;
      _mm256_store_si256(a, _mm256_add_epi32(_mm256_load_si256(a), _mm256_srav_epi32(_mm256_add_epi32(_mm256_madd_epi16(y, lo), r), c)));
      _mm256_store_si256(b, _mm256_add_epi32(_mm256_load_si256(b), _mm256_srav_epi32(_mm256_add_epi32(_mm256_madd_epi16(y, hi), r), c)));
    }
#else
    for( int k = 0; k<NG*16; k += 16 ) for( int j = 0; j<8; j++ ) { q[k+j] = int(uint(q[k+j])+uint((x[k+2*j]*e+(64<<s))>>(7+s))); q[k+8+j] = int(uint(q[k+8+j])+uint((x[k+2*j+1]*e+(64<<s))>>(7+s))); }
#endif
  }
  // a row steps by its gradient, once an epoch: rate lr/1000 over the square root of its u uses
  static INLINE i64 Rate(uint u, int lr) { const uint sh = u<1024 ? 0 : (Log2(u)-8)/2; return i64(((T.isq[u>>(2*sh)]>>sh)*uint(lr)*64/125)<<3); }
  static INLINE void Step(int* w, int* g, int k, i64 r, int s, int lim) {
    if( lim ) {
      for( int j = 0; j<k; j++ ) w[j] = int(std::min<i64>(lim, std::max<i64>(-lim, w[j]+((g[j]*r+(32768>>s))>>(16-s)))));
      memset(g, 0, k*sizeof(int));
      return;
    }
    int j = 0;
#if defined(__AVX2__)
    const __m256i q = _mm256_set1_epi64x(r), h = _mm256_set1_epi64x(32768);
    for( ; j<k; j += 8 ) {
      const __m256i x = _mm256_load_si256((const __m256i*)(g+j));
      const __m256i a = _mm256_srli_epi64(_mm256_add_epi64(_mm256_mul_epi32(x, q), h), 16), b = _mm256_slli_epi64(_mm256_add_epi64(_mm256_mul_epi32(_mm256_srli_epi64(x, 32), q), h), 16);
      _mm256_store_si256((__m256i*)(w+j), _mm256_add_epi32(_mm256_load_si256((const __m256i*)(w+j)), _mm256_blend_epi32(a, b, 0xAA)));
    }
#endif
    for( ; j<k; j++ ) w[j] = int(uint(w[j])+uint((g[j]*r+32768)>>16));
    memset(g, 0, k*sizeof(int));
  }
  // a row of the first layer steps by RMSProp instead: rv[q], the running
  // mean (5/256 an epoch) of its gradients' mean square in 2^-32, a gradient
  // a sum at 2^(s-16), its part clamped (bk_rsq); rate 0.012*lr/18 over
  // sqrt(V+0.001)
  void StepRow(uint q, uint u) {
    if( !u ) return;
    const int W = ng*16, s = q>=S2 && q<S3 ? s2 : s1;
    int* const p = &w[size_t(q)*W];
    int* const gr = &g[size_t(q)*W];
    short* const t = &v[size_t(q)*W];
    qword sq = 0;
    for( int j = 0; j<W; j++ ) { const qword a = std::min((gr[j]<0 ? 0u-uint(gr[j]) : uint(gr[j]))>>6, (1u<<(22-s))-1); sq += a*a; }
    qword& V = rv[q];
    const qword m = (sq<<(2*s+12))/uint(2*K+4);
    V = qword(i64(V)+(i64(m-V)>>8)*5);
    const qword x = V+4294967;
    const uint sh = Log2(x)/2-4;
    const qword r = (qword(T.isq[x>>(2*sh)])*uint(c.lr)*178957)>>sh;
    Step(p, gr, W, i64(std::min<qword>(r, 0x7FFFFFFF)), s, lim);
    for( int k = 0; k<W; k += 16 ) for( int j = 0; j<8; j++ ) { t[k+2*j] = short(p[k+j]>>16); t[k+2*j+1] = short(p[k+8+j]>>16); }
  }

  // --- an epoch: eb bytes of every lane from step t0 ---
  enum { LC = 8 };                               // lanes together: a lane's cache misses wait beside the others'
  template <int NG, int SS> void Code(uint t0, uint eb) {
    struct One {                                 // a lane's byte
      Lane* l;
      uint r, i, c0, c1, c2, rc, cf, pos;
      const uint* s[MAXC];                       // the slots of its half
      uint ru[MAXC], w[MAXC], re[MAXC];          // the last symbol and its run; its four bits after a leading 1, 0: not expected; the run's entries
      word e[MAXC], g[MAXC];                     // the entries used
      uint* me[NM]; uint mx[NM];                 // the matches' entries, the bits they expect
      uint ah[3];                                // the final maps' rows
      alignas(32) int X[NG*8];                   // the inputs: a context's map | run<<16, the matches', the bias
    } o[LC];
    const Tabs& T = ::T;
    const int K = this->K, lim = c.gt ? 128<<c.gt : 0;
    for( One& x : o ) memset(x.X, 0, sizeof(x.X));
    auto rows = [this](One& x) {
      x.ah[0] = x.c0*APR; x.ah[1] = AP1+(x.c1<<8|x.c0)*APR; x.ah[2] = AP2+(((x.c1<<8|x.c2)*0x9E3779B1u+x.c0*0x2F0F3D35u)>>16)*APR;
      for( int k = 1; k<3; k++ ) { const word* q = &apm[x.ah[k]]; PREFETCH(q); PREFETCH(q+32); }
    };
    uint r = 0;
    for( uint t = t0; t<t0+eb; t++ ) for( int b0 = 0; b0<nl; b0 += LC ) {
      int nb = 0;
      for( int b = b0; b<std::min(nl, b0+LC) && t<Len(b); b++ ) {
        One& x = o[nb++];
        x.l = &L[b]; x.r = r++; x.i = uint(b)*cs+t; x.c0 = 1; x.pos = t*uint(nl)+uint(b)+1;
        Fields(b, x.i, t);
        Match(b, x.i, t, t0, x.r);
        const uint* F = x.l->F;
        x.c1 = F[F_B1]&255; x.c2 = (F[F_B1]>>8)&255; x.rc = F[F_R]&255;
        rows(x);
        for( Ctx& q : cx ) { const uint h = q.Hash(F); q.use[x.r*2].h = h; q.Ahead(h); }
      }
      for( uint hf = 0; hf<2; hf++ ) {
        for( int j = 0; j<nb; j++ ) {
          One& x = o[j];
          for( int k = 0; k<K; k++ ) {
            Ctx::Use& q = cx[k].use[x.r*2+hf];
            x.s[k] = cx[k].Find(q.h, q.at);
            if( !hf ) x.ru[k] = x.s[k][0]&0xFFFF;
            const uint sy = x.ru[k]>>8, rn = std::min(x.ru[k]&255, 63u);
            x.w[k] = rn && (!hf || sy>>4==(x.c0&15)) ? 16|(hf ? sy&15 : sy>>4) : 0;
            x.re[k] = (rn*8+hf*4)*2;
          }
        }
        for( uint h = 0; h<4; h++ ) {
          const uint bt = hf*4+h;
          for( int j = 0; j<nb; j++ ) {
            One& x = o[j];
            const uint nd = hf ? (x.c0&((1u<<h)-1))|1u<<h : x.c0;
            uint f = 0;
            for( int k = 0; k<K; k++ ) {
              const uint a = x.s[k][nd], e = uint(T.nq[a&1023])+T.pq[a>>20];
              const uint g = x.w[k]>>(4-h)==nd ? x.re[k]+h*2+((x.w[k]>>(3-h))&1) : 0;
              x.e[k] = word(e); x.g[k] = word(g);
              x.X[k] = int(uint(word(cx[k].ms[e&4095]))|uint(word(cx[k].ms[MAPN+g]))<<16);
              if( k>0 && k<6 ) f = f*4+((e>>12)&3);
            }
            x.cf = f;
            uint mx = 0, m2 = 77;
            for( int m = 0; m<NM; m++ ) {
              x.me[m] = 0;
              if( !x.l->mlen[m] ) continue;
              const uint sy = d[x.l->mb[m]+x.l->mt[m]], len = x.l->mlen[m];
              if( (sy|256)>>(8-bt)!=x.c0 ) continue;
              const uint z = len<16 ? 0 : Log2(len), q = (len<16 ? len : 4*z+((len>>(z-2))&3))*8+bt;
              const int st = T.st[mctr[m][q]>>20];
              x.me[m] = &mac[m][q]; x.mx[m] = (sy>>(7-bt))&1;
              if( m<2 ) mx |= uint(word(x.mx[m] ? st : -st))<<(16*m);
              else m2 |= uint(word(x.mx[m] ? st : -st))<<16;
            }
            x.X[K] = int(mx); x.X[K+1] = int(m2);
          }
          for( int j = 0; j<nb; j++ ) {
            One& x = o[j];
            const short* const X = (const short*)x.X;
            const uint row[5] = {x.c0, S1+x.c1*8+bt, S2+x.cf, S3+x.c2*8+bt, S4+x.rc*8+bt};
            alignas(16) short y[8];
            const int o2 = Clip(Mix2<NG, SS>(X, row, v2[x.c0], y)>>12, FLIM);
            const uint oc = uint(Clip(o2, LIM)+2048), f = oc&127;
            uint z = 0;
            for( uint a : x.ah ) { const word* q = &apm[a+(oc>>7)]; z += (q[0]*(128-f)+q[1]*f)>>7; }
            uint p = std::min(65535u-3, std::max(4u, (T.sq[FLIM+o2]*2u+z)/5)), bit;
            const int id = tree.id[x.c0];
            if( id<0 ) bit = tree.force[x.c0];
            else bit = x.l->dec.Bit(net ? net->P(x.l->net, id, p) : p);
            // what the bit teaches.  Those that the alphabet forces do too
            uint* e = &ev[size_t(x.r*8+bt)*3];
            for( uint a : x.ah ) *e++ = (a+((oc+64)>>7))*2+bit;
            cf[x.cf]++;
            const int one = int(bit<<16), e2 = (one-int(T.sq[FLIM+o2]))>>1;
            for( int k = 0; k<8; k++ ) g2[x.c0][k] = int(uint(g2[x.c0][k])+uint((y[k]*e2+(64<<s1))>>(7+s1)));
            const int gn = c.gn && !((x.pos*0x9E3779B1u+bt*0x85EBCA6Bu)>>(32-c.gn)) ? c.gn : -1;
            for( int s = 0; s<SS; s++ ) {
              int er = one-int(T.sq[FLIM+y[s]]);
              if( abs(er)<lim ) { if( gn<0 ) continue; er *= 1<<gn; }
              Grad<NG>(X, &g[size_t(row[s])*(NG*16)], er, s==2 ? s2 : s1);
            }
            for( int k = 0; k<K; k++ ) {
              qword* const ac = cx[k].ac;
              ac[x.e[k]&4095] += (x.e[k]>>15)*(1+(qword(bit)<<32)); // (a node without a use taught nothing)
              ac[MAPN+(x.g[k]>>1)] += 1+(qword(bit==(x.g[k]&1u))<<32);
            }
            for( int m = 0; m<NM; m++ ) if( x.me[m] ) *x.me[m] += 1+(uint(bit==x.mx[m])<<16);
            x.c0 = x.c0*2+bit;
            if( bt<7 ) rows(x);
          }
        }
        if( !hf ) for( int j = 0; j<nb; j++ ) for( Ctx& q : cx ) {
          Ctx::Use* const u = &q.use[o[j].r*2];
          const uint h = (u->h+o[j].c0)*0x9E3779B1u;
          q.Ahead(u[1].h = Fin(h^(h>>15)));
        }
      }
      NetLane* sl[LC];
      int sy[LC];
      for( int j = 0; j<nb; j++ ) {
        const One& x = o[j];
        const byte y = byte(x.c0);
        d[x.i] = Y[x.r] = y;
        C0[256+y]++; H[0][x.c1]++; H[1][x.c2]++; H[2][x.rc]++;
        sl[j] = &x.l->net; sy[j] = tree.sym[y];
        if( i2b ) PREFETCH(&i2t[(size_t(x.l-&L[0])<<i2b)+After1((x.c1<<8|y)&0xFFFF)]);
      }
      if( net ) net->Step(sl, sy, nb);
    }
    nr = r;
  }
  void Learn(uint t0, uint eb) {
    for( Ctx& x : cx ) x.Learn(Y.data(), nr*2, c.wide);
    for( int m = 0; m<NM; m++ ) {
      for( int j = 0; j<MATN; j++ ) if( mac[m][j] ) { mctr[m][j] = MapUpd(mctr[m][j], mac[m][j]&0xFFFF, mac[m][j]>>16); mac[m][j] = 0; }
      const uint* h = mh[m].data();
      for( uint t = t0; t<t0+eb; t++ ) for( int b = 0; b<nl && t<Len(b); b++, h++ ) if( *h!=~0u ) mht[m][*h] = std::max(mht[m][*h], t*uint(nl)+uint(b)+1);
    }
    // the final maps: by 1/64 a use at most
    uint nt = 0;
    for( uint k = 0; k<nr*24; k++ ) {
      const uint e = ev[k]>>1, a = apc[e];
      if( k+24<nr*24 ) PREFETCH(&apc[ev[k+24]>>1]);
      apt[nt] = e; nt += !a;
      apc[e] = a+1+((ev[k]&1)<<16);
    }
    for( uint k = 0; k<nt; k++ ) {
      if( k+16<nt ) PREFETCH(&apm[apt[k+16]]);
      const uint e = apt[k];
      apm[e] = word(Mean(apm[e], 64, apc[e]&0xFFFF, apc[e]>>16, 65535)); apc[e] = 0;
    }
    // the mixer
    for( int k = 255; k>0; k-- ) C0[k] = C0[2*k]+C0[2*k+1];
    for( uint k = 1; k<256; k++ ) if( C0[k] ) {
      StepRow(k, C0[k]);
      Step(w2[k], g2[k], 8, Rate(C0[k], c.lr2), s1, lim);
      for( int s = 0; s<8; s++ ) v2[k][s] = short(w2[k][s]>>16);
    }
    for( uint k = 0; k<1024; k++ ) StepRow(S2+k, cf[k]);
    for( uint k = 0; k<2048; k++ ) {
      StepRow(S1+k, H[0][k>>3]);
      StepRow(S3+k, H[1][k>>3]);
      if( S==5 ) StepRow(S4+k, H[2][k>>3]);
    }
    memset(C0, 0, sizeof(C0)); memset(H, 0, sizeof(H)); memset(cf, 0, sizeof(cf));
  }

  // len: of the lanes' streams; shown(bytes): the progress
  template <class F> void Decode(const byte* code, const std::vector<uint>& len, F shown) {
    for( int b = 0; b<nl; b++ ) {
      L[b].dec.Start(code, len[b]);
      code += len[b];
      memset(&L[b].net, 0, sizeof(NetLane));
      if( net ) net->Out(L[b].net);
    }
    for( uint t = 0, e; t<cs; t += e ) {
      // an epoch is 1 byte at first and doubles while the models learn fastest
      for( e = 1; e<uint(c.B) && e*128<=t; ) e *= 2;
      e = std::min(e, cs-t);
      auto run = [&](auto g) { if( S==5 ) Code<g(), 5>(t, e); else Code<g(), 4>(t, e); };
      switch( ng ) {
        case 1: run(std::integral_constant<int, 1>()); break;
        case 2: run(std::integral_constant<int, 2>()); break;
        case 3: run(std::integral_constant<int, 3>()); break;
        case 4: run(std::integral_constant<int, 4>()); break;
        default: run(std::integral_constant<int, 5>());
      }
      Learn(t, e);
      shown(nr);
    }
  }
};

// ---------------------------------------------------------------------------
// Segments
// ---------------------------------------------------------------------------
// a modelled segment of n bytes
template <class F> static void DecodeSegment(Rd& r, byte* out, uint n, F shown) {
  auto bad = [] { die("corrupt segment header"); };
  Cfg c;
  const qword cs = r.Var();
  if( !cs || cs>n ) bad();
  c.cs = uint(cs);
  const uint flags = r.U8();
  c.gt = (flags>>1)&15; c.gn = (flags>>5)&3; c.wide = flags>>7;
  c.lr = int(r.U8()); c.lr2 = int(r.U8()); c.tb = int(r.U8()); c.B = int(r.U8());
  const qword R = r.Var();
  const uint K = r.U8();
  if( c.gt>9 || (c.gt && c.gt+c.gn>9) || c.tb<1 || c.tb>20 || c.B<1 || c.B>MAXB || (c.B&(c.B-1)) || R>(1u<<20) || K<6 || K>MAXC ) bad();
  c.R = uint(R);
  for( uint k = 0; k<K; k++ ) {
    const byte x = byte(r.U8());
    if( x>=POOL || std::find(c.ctx.begin(), c.ctx.end(), x)!=c.ctx.end() ) bad();
    if( R==1 && strstr(kPool[x], "r1,-1") ) bad();
    c.ctx.push_back(x);
  }
  const qword nl = (qword(n)+c.cs-1)/c.cs;
  if( nl>MAXLANES ) bad();
  const qword lo = r.Var(), span = r.Var(), hl = r.Var();
  const byte* hp = r.Take(hl);
  if( span>=(1u<<30) || lo>=(1u<<30) ) bad();
  Decoder hd;
  hd.Start(hp, size_t(hl));
  byte mask[256];
  ABit m[2][3];
  for( int i = 0, prev = 0; i<256; i++ ) mask[i] = byte(prev = int(m[prev][i<32 ? 0 : i<128 ? 1 : 2].Get(hd)));
  std::vector<uint> len(size_t(nl), 0);
  qword tot = 0;
  for( uint& l : len ) { l = uint(lo)+hd.Raw(Log2Up(span+1)); if( l>lo+span ) bad(); tot += l; }
  const Tree tr(mask);
  if( !tr.A ) bad();
  Net net;
  if( flags&1 ) net.Read(r, tr);
  const byte* code = r.Take(tot);
  if( !tr.nn ) {                                 // one symbol: nothing coded
    int s = 0;
    while( s<255 && !mask[s] ) s++;
    memset(out, s, n);
    shown(n);
    return;
  }
  std::unique_ptr<Bank>(new Bank(c, tr, flags&1 ? &net : 0, out, n, int(nl)))->Decode(code, len, shown);
}

// x86 branches (E8/E9 rel32, 0F 8x rel32) back from targets to offsets,
// modulo 2^25, if their top byte is 00 or FF.  The 4 bytes are always skipped
static void X86Back(byte* d, uint n) {
  for( uint i = 0; i<n; ) {
    uint k = 0;
    if( n-i>=5 && (d[i]==0xE8 || d[i]==0xE9) ) k = 1;
    else if( n-i>=6 && d[i]==0x0F && (d[i+1]&0xF0)==0x80 ) k = 2;
    if( !k ) { i++; continue; }
    byte* p = d+i+k;
    i += k+4;
    if( p[3]!=0 && p[3]!=0xFF ) continue;
    uint v = (p[0]|p[1]<<8|p[2]<<16|uint(p[3])<<24)-i;
    v = uint(int(v<<7)>>7);
    for( int j = 0; j<4; j++ ) p[j] = byte(v>>(8*j));
  }
}

// ---------------------------------------------------------------------------
// The archive
// ---------------------------------------------------------------------------
static std::vector<byte> ReadFile(const char* path) {
  FILE* f = fopen(path, "rb");
  if( !f ) die("cannot open %s", path);
  std::vector<byte> d, b(1<<16);
  for( size_t k; (k = fread(b.data(), 1, b.size(), f))>0; ) d.insert(d.end(), b.begin(), b.begin()+k);
  if( ferror(f) ) die("cannot read %s", path);
  fclose(f);
  return d;
}
static void WriteFile(const std::string& path, const std::vector<byte>& d) {
  FILE* f = fopen(path.c_str(), "wb");
  if( !f ) die("cannot create %s", path.c_str());
  const bool ok = d.empty() || fwrite(d.data(), 1, d.size(), f)==d.size();
  if( fclose(f)!=0 || !ok ) die("cannot write %s", path.c_str());
}
// the same for all names of one file: here a and A may be one
static std::string FileKey(std::string s) {
#if defined(_WIN32) || defined(__APPLE__)
  for( char& c : s ) if( c>='A' && c<='Z' ) c += 32;
#endif
  return s;
}

int main(int argc, char** argv) {
  const char cmd = argc==4 && argv[1][0] && !argv[1][1] ? argv[1][0] : 0;
  if( cmd!='d' && cmd!='x' ) {
    fprintf(stderr, "gstt2dec: decodes gstt2's archives, on one thread\n"
                    "  gstt2dec d archive output       an archive of one file\n"
                    "  gstt2dec x archive directory    every file of an archive\n");
    return 1;
  }
  std::set_new_handler([] { die("out of memory"); });
  typedef std::chrono::steady_clock clk;
  const clk::time_point start = clk::now();
  auto secs = [&] { return std::chrono::duration<double>(clk::now()-start).count(); };
  const std::vector<byte> a = ReadFile(argv[2]);
  Rd r = {a.data(), a.data()+a.size()};
  const byte* mg = r.Take(4);
  if( memcmp(mg, "GST5", 4) ) die("%s is not a gstt2 archive%s", argv[2], memcmp(mg, "GST", 3) ? "" : " of this version");
  struct File { std::string name; std::vector<byte> d; size_t size, at; uint sum; };
  const qword nf = r.Var();
  if( nf>(1u<<20) ) die("corrupt archive");
  if( cmd=='d' && nf!=1 ) die("%s holds %u files: use x", argv[2], uint(nf));
  std::vector<File> files;
  files.resize(size_t(nf));
  qword all = 0, done = 0;
  for( File& f : files ) {
    const qword l = r.Var();
    const byte* p = r.Take(l);
    f.name.assign((const char*)p, size_t(l));
    const qword sz = r.Var();
    if( sz>0xFFFFFFFFu ) die("corrupt archive");
    f.size = size_t(sz);                         // (memory when it gets its first bytes)
    f.at = 0;
    f.sum = r.U32();
    all += sz;
  }
#if defined(_WIN32)
  const bool tty = _isatty(2)!=0;
#else
  const bool tty = isatty(2)!=0;
#endif
  double last = 0;
  auto shown = [&](uint k) {
    done += k;
    const double s = secs();
    if( tty && s>last+0.2 ) { last = s; fprintf(stderr, "\r%3d%%  %.3f MB/s ", int(done*100/std::max<qword>(all, 1)), done/1e6/s); }
  };
  struct Run { File* f; size_t off, len; };
  std::vector<Run> runs, tiles;
  std::vector<byte> d;
  for( qword s = r.Var(); s>0; s-- ) {
    runs.clear();
    qword n = 0;
    for( qword k = r.Var(); k>0; k-- ) {
      const qword f = r.Var(), off = r.Var(), rest = r.Var();
      if( f>=nf || off>files[size_t(f)].size || rest>files[size_t(f)].size-off ) die("corrupt segment table");
      runs.push_back({&files[size_t(f)], size_t(off), size_t(files[size_t(f)].size-off-rest)});
      n += runs.back().len;
    }
    if( n>0xFFFFFFFFu ) die("corrupt segment table");
    const uint mode = r.U8();
    if( mode&~17u ) die("unknown segment mode %u", mode);
    d.resize(size_t(n));
    if( mode&1 ) DecodeSegment(r, d.data(), uint(n), shown);
    else { const byte* p = r.Take(n); std::copy(p, p+n, d.begin()); shown(uint(n)); }
    if( mode&16 ) X86Back(d.data(), uint(n));
    const byte* p = d.data();
    for( const Run& q : runs ) if( q.len ) {
      q.f->d.resize(q.f->size);
      std::copy(p, p+q.len, q.f->d.begin()+q.off);
      p += q.len;
      tiles.push_back(q);
    }
  }
  std::sort(tiles.begin(), tiles.end(), [](const Run& x, const Run& y) { return x.off<y.off; });
  for( const Run& q : tiles ) { if( q.off!=q.f->at ) die("corrupt segment table"); q.f->at += q.len; }
  for( const File& f : files ) if( f.at!=f.size ) die("corrupt segment table");
  if( r.p!=r.e ) die("corrupt archive: %zu bytes after the last segment", size_t(r.e-r.p));
  for( size_t i = 0; i<files.size(); i++ ) {
    uint h = 2166136261u;
    for( byte x : files[i].d ) h = (h^x)*16777619u;
    if( h!=files[i].sum ) die("checksum mismatch in file %zu", i);
  }
  if( cmd=='x' ) {
#if defined(_WIN32)
    _mkdir(argv[3]);
#else
    mkdir(argv[3], 0777);
#endif
  }
  std::set<std::string> taken;
  for( size_t i = 0; i<files.size(); i++ ) {
    std::string nm = files[i].name;              // no directories, no drives
    nm.erase(0, nm.find_last_of("/\\")+1);
    if( nm.empty() || nm=="." || nm==".." || nm.find(':')!=std::string::npos ) nm = "file"+std::to_string(i);
    const std::string was = nm;
    while( !taken.insert(FileKey(nm)).second ) nm += "-"+std::to_string(i);
    if( nm!=was ) fprintf(stderr, "gstt2dec: file %zu is another %s: it becomes %s\n", i, was.c_str(), nm.c_str());
    WriteFile(cmd=='d' ? std::string(argv[3]) : std::string(argv[3])+"/"+nm, files[i].d);
  }
  const double t = secs();
  fprintf(stderr, "%s%zu -> %llu bytes, %.2fs (%.3f MB/s)\n", tty ? "\r" : "", a.size(), (unsigned long long)all, t, all/1e6/std::max(t, 1e-9));
  return 0;
}
