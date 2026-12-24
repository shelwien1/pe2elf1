// common.inc - every system header and the basic types, as at the top of
// coder0.cpp: the codec is one translation unit and the .inc files carry no
// #include <...> of their own.
#define _FILE_OFFSET_BITS 64

#include <cassert>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__SSE3__)||defined(__x86_64__)||defined(_M_X64)
#include <xmmintrin.h>
#include <pmmintrin.h>
#include <immintrin.h>
#endif

typedef uint16_t word;
typedef uint32_t uint;
typedef uint8_t byte;
typedef uint64_t qword;

#ifdef __GNUC__
#define INLINE __attribute__((always_inline)) inline
#define NOINLINE __attribute__((noinline))
#define ALIGN(n) __attribute__((aligned(n)))
#else
#define INLINE __forceinline
#define NOINLINE __declspec(noinline)
#define ALIGN(n) __declspec(align(n))
#endif

[[noreturn]] static void die(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "gstt2: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

// chunks of c bytes in n (no uint overflow for any c >= 1)
static INLINE uint NChunks(uint n, uint c) { return uint((qword(n)+c-1)/c); }

static int ilog2up(qword n) {   // smallest p with 2^p >= n
  int p = 0;
  while( (qword(1)<<p)<n ) p++;
  return p;
}

// 64-byte aligned vector storage for the SIMD buffers
template <typename T> struct AVec {
  T* p = 0;
  size_t n = 0;
  AVec() {}
  explicit AVec(size_t k) { resize(k); }
  ~AVec() { release(); }
  void release() {
#if defined(_WIN32)
    _aligned_free(p);
#else
    free(p);
#endif
    p = 0;
  }
  AVec(const AVec&) = delete;
  AVec(AVec&& o) noexcept : p(o.p), n(o.n) { o.p = 0; o.n = 0; }
  AVec& operator=(const AVec&) = delete;
  void resize(size_t k, bool clear = true) {    // clear = false: the caller zeroes it
    release();
    n = k;
    size_t bytes = (k*sizeof(T)+63)/64*64;
#if defined(_WIN32)
    p = (T*)_aligned_malloc(bytes ? bytes : 64, 64);
#else
    p = (T*)aligned_alloc(64, bytes ? bytes : 64);
#endif
    if( clear ) memset((void*)p, 0, bytes ? bytes : 64);
  }
  void zero() { memset((void*)p, 0, n*sizeof(T)); }
  T& operator[](size_t i) { return p[i]; }
  const T& operator[](size_t i) const { return p[i]; }
  T* data() { return p; }
};

// splitmix64, for the initialization and the shuffles
struct Rng {
  qword s;
  explicit Rng(qword seed) : s(seed) {}
  qword next() {
    qword z = (s += 0x9E3779B97F4A7C15ull);
    z = (z^(z>>30))*0xBF58476D1CE4E5B9ull;
    z = (z^(z>>27))*0x94D049BB133111EBull;
    return z^(z>>31);
  }
  double uni() { return (next()>>11)*(1.0/9007199254740992.0); }
  double normal() {
    double u = uni(), v = uni();
    if( u<1e-300 ) u = 1e-300;
    return sqrt(-2*log(u))*cos(6.283185307179586*v);
  }
  uint below(uint n) { return uint((next()>>32)*n>>32); }
};

static double wall() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------------------
// Byte buffers: little-endian words and LEB128 varints.
// ---------------------------------------------------------------------------
struct Wr {
  std::vector<byte> b;
  void u8(uint x) { b.push_back(byte(x)); }
  void u16(uint x) { u8(x); u8(x>>8); }
  void u32(uint x) { u16(x); u16(x>>16); }
  void var(qword x) { while( x>=128 ) { u8(byte(x|128)); x >>= 7; } u8(byte(x)); }
  void svar(long long x) { var(x<0 ? (qword(-x)<<1)-1 : qword(x)<<1); }
  void put(const void* p, size_t n) { b.insert(b.end(), (const byte*)p, (const byte*)p+n); }
  void put(const std::vector<byte>& v) { b.insert(b.end(), v.begin(), v.end()); }
};

struct Rd {
  const byte* p;
  const byte* e;
  Rd(const byte* a, const byte* z) : p(a), e(z) {}
  void need(size_t n) { if( size_t(e-p)<n ) die("truncated input"); }
  uint u8() { need(1); return *p++; }
  uint u16() { uint x = u8(); return x|(u8()<<8); }
  uint u32() { uint x = u16(); return x|(u16()<<16); }
  qword var() {
    qword x = 0;
    for( int s = 0; s<64; s += 7 ) { uint c = u8(); x |= qword(c&127)<<s; if( c<128 ) return x; }
    die("bad varint");
  }
  long long svar() { qword x = var(); return (x&1) ? -(long long)((x+1)>>1) : (long long)(x>>1); }
  const byte* take(size_t n) { need(n); const byte* r = p; p += n; return r; }
};

static uint Checksum(const byte* d, size_t n) {   // FNV-1a
  uint h = 2166136261u;
  for( size_t i = 0; i<n; i++ ) h = (h^d[i])*16777619u;
  return h;
}
