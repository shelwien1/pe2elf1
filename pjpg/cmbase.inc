// What the coder and the model families need around them: integer types,
// compiler hints, table allocation and the error of a corrupt stream. From
// oggcomp (balrogg-P-hash: oc_platform.inc, tc_base.inc), cut down to what
// pjpg uses.

// (the system headers it needs, <sys/mman.h> or <windows.h>, <cinttypes>,
// <cmath>, <cstdarg> and with AVX2 <immintrin.h>, come first, before Lib3's,
// whose setjmp and ALIGN macros must not reach them: pjpg.inc,
// IDX/famtune.cpp)

// AVX2 (x86-64-v3, what the build targets) for the template matching,
// motion compensation and the mixers; the plain C++ beside it, for other
// targets, gives the same results
#if defined(__AVX2__)
#define PJPG_AVX2 1
#endif

// (INLINE and NOINLINE as Lib3/common.inc has them, where it came first)
#if defined(__GNUC__) || defined(__clang__)
#ifndef INLINE
#define INLINE inline __attribute__((__always_inline__))
#endif
#ifndef NOINLINE
#define NOINLINE __attribute__((__noinline__))
#endif
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define CM_PREFETCH(p) __builtin_prefetch(p)
#define CM_PREFETCHW(p) __builtin_prefetch(p, 1)
#else
#ifndef INLINE
#define INLINE inline
#endif
#ifndef NOINLINE
#define NOINLINE
#endif
#define LIKELY(x) (x)
#define UNLIKELY(x) (x)
#define CM_PREFETCH(p)
#define CM_PREFETCHW(p)
#endif

#ifndef __min
#define __min(a, b) ((a) < (b) ? (a) : (b))
#define __max(a, b) ((a) > (b) ? (a) : (b))
#endif

namespace pjpg_fw {

typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t i16;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint64_t u64;
typedef int64_t i64;
typedef size_t sz;
typedef u8 byte;
typedef u16 word;  // idx2inc.pl's maps of variables with more than 256 values
typedef u32 uint;

// 0..3 as they are, then two buckets per octave: a magnitude class
static INLINE i32 tc_qlog(i64 x) {
  u64 u = (u64)(x < 0 ? -x : x);
  if (u < 4) return (i32)u;
#if defined(__GNUC__) || defined(__clang__)
  int n = 62 - __builtin_clzll(u);
#else
  int n = -1;
  for (u64 t = u; t > 1; t >>= 1) n++;
#endif
  return 2 + n * 2 + (i32)((u >> n) & 1);
}
static INLINE i32 tc_sq(i32 v) {
  i32 q = tc_qlog(v);
  return v < 0 ? -q : q;
}
constexpr int tc_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Tables are mapped, not allocated and filled: a table costs address space
// when it is made and memory only where the coder reaches it.
// (pop: one that the coder may reach nearly all of, mapped so that
// tc_populate() can make its pages at once, which costs less than a fault
// for each, and on Linux of 2 MB where the system has them, as fewer TLB
// entries cover it; tc_mapsize(n, pop) is the size mapped, which tc_unmap
// is given)
#if !defined(_WIN32) && defined(MADV_HUGEPAGE) && !defined(TC_NOHUGE)
#define TC_HUGE 1
#endif
static inline sz tc_mapsize(sz n, bool pop) {
#ifdef TC_HUGE
  const sz H = (sz)1 << 21;
  if (pop && n >= H) return (n + H - 1) & ~(H - 1);
#endif
  (void)pop;
  return n;
}
// (Shared, not private, where threads may code (tc_shared(), from the
// command line): a page that is read before it is written is then made
// at the read, where a private one would map the zero page, and the
// write after it copy that, which, with two threads coding (JModel's
// split parts, version 77), makes the system stop the other CPU too, to
// drop the zero page's mapping from it: a 1 MP colour photograph's coding
// took 0.5 s more of the system's time so, and its faults were twice as
// many. The system makes 2 MB pages of shared memory only where set to
// (shmem_enabled), so a table on them (tc_huge()) is so only there.)
#ifndef _WIN32
static int tc_mapf = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
static void tc_shared(bool on) {
  tc_mapf = (on ? MAP_SHARED : MAP_PRIVATE) | MAP_ANONYMOUS | MAP_NORESERVE;
}
#else
static void tc_shared(bool) {}
#endif
// (priv: private whatever tc_shared() set, for a table that nothing reads
// before its pages are all made (tc_populate(), fresh): no zero page to
// drop then, and 2 MB pages where the system has them)
static void* tc_map(sz n, const char* what = "a model table", bool pop = false, bool priv = false) {
  void* p;
#ifdef _WIN32
  (void)pop, (void)priv;
  p = VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
  const int mf = priv ? MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE : tc_mapf;
#ifdef TC_HUGE
  n = tc_mapsize(n, pop);
  if (pop && n >= ((sz)1 << 21)) {
    //  (n rounded up to 2 MB pages, the mapping aligned to them)
    const sz H = (sz)1 << 21, m = n;
    char* q = (char*)mmap(nullptr, m + H, PROT_READ | PROT_WRITE, mf, -1, 0);
    if (q != (char*)MAP_FAILED) {
      char* a = (char*)(((uintptr_t)q + H - 1) & ~(uintptr_t)(H - 1));
      if (a > q) munmap(q, a - q);
      if (a + m < q + m + H) munmap(a + m, q + m + H - (a + m));
      return a;
    }
  }
#endif
  p = mmap(nullptr, n, PROT_READ | PROT_WRITE, mf, -1, 0);
  if (p == MAP_FAILED) p = nullptr;
#endif
  if (!p && n >> 20) err_raise("cannot map %" PRIu64 " MB for %s", (u64)(n >> 20), what);
  if (!p) err_raise("cannot map %" PRIu64 " KB for %s", (u64)((n + 1023) >> 10), what);
  return p;
}
// A pop table's pages made at once, of 2 MB where the system has them
// (fresh: nothing written to it yet, so that a zero written to each page is
// harmless; else each page is written as it is)
static void tc_populate(void* p, sz n, bool fresh) {
#ifndef _WIN32
  char* a = (char*)p;
#ifdef TC_HUGE
  if (n >= ((sz)1 << 21)) madvise(a, n, MADV_HUGEPAGE);
#endif
  if (fresh)
    for (sz i = 0; i < n; i += 4096) a[i] = 0;
  else {
#ifdef MADV_POPULATE_WRITE
    if (!madvise(a, n, MADV_POPULATE_WRITE)) return;
#endif
    for (sz i = 0; i < n; i += 4096) {
      volatile char* v = a + i;
      *v = *v;
    }
  }
#else
  (void)p, (void)n, (void)fresh;
#endif
}
// The pages of n bytes at p made, writable, before they are read: a page
// of calloc()'s memory first read maps the zero page there, and the write
// after it copies it, the system stopping the other threads' CPUs to drop
// the old mapping from them (a TLB shootdown). A large plane the decoder
// takes afresh (zero, PjCoro::decode_head()), whose blocks are read before
// they are written (j_zero_bits()), made row by row; the match model's
// table (JMtTab) whole. Linux only (MADV_POPULATE_WRITE, 5.14 on:
// elsewhere, or refused, nothing; the bytes stay as they are). (huge: the
// whole 2 MB pages inside it made such, where the system has them: the
// match model's and the prefix counters' tables, read at random, megabytes
// each: mma.jpg decompressed with -t 1 about 3 % faster)
static void tc_made(void* p, sz n, bool huge = false) {
#ifdef TC_HUGE
  const uintptr_t H = (uintptr_t)1 << 21, ha = ((uintptr_t)p + H - 1) & ~(H - 1), he = ((uintptr_t)p + n) & ~(H - 1);
  if (huge && he > ha) (void)madvise((void*)ha, he - ha, MADV_HUGEPAGE);
#else
  (void)huge;
#endif
#if !defined(_WIN32) && defined(MADV_POPULATE_WRITE)
  const uintptr_t a = (uintptr_t)p & ~(uintptr_t)4095;
  if (n) (void)madvise((void*)a, (uintptr_t)p + n - a, MADV_POPULATE_WRITE);
#else
  (void)p, (void)n;
#endif
}
static inline void tc_unmap(void* p, sz n) {
  if (!p) return;
#ifdef _WIN32
  (void)n;
  VirtualFree(p, 0, MEM_RELEASE);
#else
  munmap(p, n);
#endif
}

// A Volume is a product of factor sizes; saturating, so that a check
// downstream sees at least what was asked for (IDX-FORMAT.md sec.6).
constexpr long long TC_VOLMAX = (long long)1 << 60;
constexpr long long tc_vmul(long long a, long long b) { return (a <= 0 || b <= 0 || a > TC_VOLMAX / b) ? TC_VOLMAX : a * b; }
static INLINE u64 tbl_n(u64 n) {
  if (!(n > 0 && n <= ((u64)1 << 40))) err_raise("a model table of %" PRIu64 " entries", n);
  return n;
}
// Rows of a table: the Volume when it fits in 2^h rows, else 2^h rows into
// which the contexts are hashed (tc_hrow).
constexpr int tc_hbits(int h) { return h < 1 ? 1 : h > 31 ? 31 : h; }
constexpr sz tc_rows(long long vol, int h) { return vol <= (1LL << tc_hbits(h)) ? (sz)vol : (sz)1 << tc_hbits(h); }
// A hashed table's row for a context: the index multiplied out, taken from
// the top. No tag and no check: contexts that land on the same row share it.
static INLINE u32 tc_hrow(u32 idx, int bits) { return (idx * 0x9E3779B1u) >> (32 - bits); }
#ifdef PJPG_AVX2
// a vector's 64-bit lanes 0 and 1 (_mm_cvtsi128_si64 and _mm_extract_epi64
// are x86-64's alone in GCC: on a 32-bit target, stored)
#if defined(__x86_64__) || defined(_M_X64)
static INLINE i64 h_lo64(__m128i v) { return _mm_cvtsi128_si64(v); }
static INLINE i64 h_hi64(__m128i v) { return _mm_extract_epi64(v, 1); }
#else
static INLINE i64 h_lo64(__m128i v) {
  i64 r;
  _mm_storel_epi64((__m128i*)&r, v);
  return r;
}
static INLINE i64 h_hi64(__m128i v) { return h_lo64(_mm_unpackhi_epi64(v, v)); }
#endif
#endif

}  // namespace pjpg_fw
