// common.inc - every system header and the basic types, as at the top of
// coder0.cpp: the codec is one translation unit and the .inc files carry no
// #include <...> of their own.
#define _FILE_OFFSET_BITS 64

#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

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

// the progress line (progress.inc): ended before a message that exits
static void (*g_line_stop)() = 0;
static std::function<void()> g_on_die;          // before die exits: e.g. remove what a decoding wrote

// the end of the process: with threads at work (a decoding, multi.inc) at
// once, or they would run on while exit() takes down what they use.  (On
// Windows without the DLLs' own ends: a driver's may wait for a thread that
// is gone by then)
static std::atomic<bool> g_working{false};
#if defined(_WIN32)
extern "C" {
__declspec(dllimport) void* __stdcall GetCurrentProcess();
__declspec(dllimport) int __stdcall TerminateProcess(void*, unsigned int);
}
#endif
[[noreturn]] static void Leave(int code) {
  fflush(stdout);
  fflush(stderr);
  if( g_working ) {
#if defined(_WIN32)
    TerminateProcess(GetCurrentProcess(), (unsigned int)code);
#endif
    std::_Exit(code);
  }
  exit(code);
}
[[noreturn]] static void die(const char* fmt, ...) {
  if( g_line_stop ) g_line_stop();
  if( g_on_die ) { const std::function<void()> f = std::move(g_on_die); g_on_die = nullptr; f(); }
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "gstt2: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  Leave(1);
}

// chunks of c bytes in n (no uint overflow for any c >= 1)
static INLINE uint NChunks(uint n, uint c) { return uint((qword(n)+c-1)/c); }
// the bytes coded by the first T steps of every lane of c bytes (the last
// lane is the shorter): the progress line's units
static qword StepBytes(uint n, uint c, uint T) {
  const uint nl = NChunks(n, c);
  return nl ? qword(T)*(nl-1)+std::min(T, n-(nl-1)*c) : 0;
}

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
    if( !p ) die("out of memory (%zu MB more needed)", bytes>>20);
    if( clear ) memset((void*)p, 0, bytes ? bytes : 64);
  }
  T& operator[](size_t i) { return p[i]; }
  const T& operator[](size_t i) const { return p[i]; }
};

// splitmix64, for the initial weights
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
    for( int s = 0; s<63; s += 7 ) { uint c = u8(); x |= qword(c&127)<<s; if( c<128 ) return x; }
    const uint c = u8();                         // bit 63, the last one
    if( c>1 ) die("bad varint");
    return x|qword(c)<<63;
  }
  long long svar() { qword x = var(); return (x&1) ? -(long long)((x+1)>>1) : (long long)(x>>1); }
  const byte* take(size_t n) { need(n); const byte* r = p; p += n; return r; }
};

// FNV-1a: of n bytes, or of n more after h
static uint ChecksumAdd(uint h, const byte* d, size_t n) {
  for( size_t i = 0; i<n; i++ ) h = (h^d[i])*16777619u;
  return h;
}
static uint Checksum(const byte* d, size_t n) { return ChecksumAdd(2166136261u, d, n); }
static qword Hash64(const std::string& s) {        // FNV-1a, 64 bits
  qword h = 14695981039346656037ull;
  for( unsigned char c : s ) h = (h^c)*1099511628211ull;
  return h;
}
// false (errno) if it neither was there nor could be made
static bool MakeDir(const char* path) {
#if defined(_WIN32)
  if( _mkdir(path)==0 ) return true;
#else
  if( mkdir(path, 0777)==0 ) return true;
#endif
  return errno==EEXIST;
}
// a path in full, for messages
static std::string FullPath(const std::string& p) {
#if defined(_WIN32)
  char b[4096];
  return _fullpath(b, p.c_str(), sizeof(b)) ? std::string(b) : p;
#else
  char* b = realpath(p.c_str(), 0);
  const std::string r = b ? std::string(b) : p;
  free(b);
  return r;
#endif
}
