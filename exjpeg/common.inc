// exjpeg - common types and helpers, only the C library is used

typedef uint8_t byte;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef uint64_t u64;

#ifdef __MINGW_PRINTF_FORMAT
#define PRINTF __MINGW_PRINTF_FORMAT
#else
#define PRINTF printf
#endif

enum { MAX_SIZE = 65536 + 64, MAX_BLOCKS = 8192 }; // limits of width and height: samples with padding, 8x8 blocks

extern const char g_name[]; // of the program
extern const int g_error;   // its exit code for errors

// All errors are final. Other threads may still be running, so nothing is cleaned up
[[noreturn]] inline void fail(const char *what, const char *arg = "") {
  fflush(stdout);
  fprintf(stderr, "%s: %s%s\n", g_name, what, arg);
  _Exit(g_error);
}
[[noreturn]] inline void no_memory() { fail("out of memory"); }

template <class T> inline T min(T a, T b) { return b < a ? b : a; }
template <class T> inline T max(T a, T b) { return a < b ? b : a; }
template <class T> inline void swap(T &a, T &b) {
  T t = a;
  a = b;
  b = t;
}
inline int iclamp(int x, int a, int b) { return x < a ? a : x > b ? b : x; }
inline int cdiv(int a, int b) { return (a + b - 1) / b; }

// Shell sort; less has to be a complete order, so that the result doesn't depend on the method
template <class T, class F> void sort(T *a, int n, F less) {
  static const int gap[] = {90927, 40412, 17961, 7983, 3548, 1577, 701, 301, 132, 57, 23, 10, 4, 1};
  for(int g : gap)
    for(int i = g; i < n; i++) {
      const T v = a[i];
      int j = i;
      for(; j >= g && less(v, a[j - g]); j -= g)
        a[j] = a[j - g];
      a[j] = v;
    }
}

// only the m smallest ones, the rest gets lost
template <class T, class F> void sort_best(T *a, int n, int m, F less) {
  if(m > 64)
    return sort(a, n, less);
  for(int i = 0; i < n; i++) {
    if(i >= m && !less(a[i], a[m - 1]))
      continue;
    const T v = a[i];
    int j = min(i, m - 1);
    for(; j > 0 && less(v, a[j - 1]); j--)
      a[j] = a[j - 1];
    a[j] = v;
  }
}

// ---- memory -----------------------------------------------------------------------------------
// Everything with a reasonable maximum size is in static arrays or on the stack. Only data which grows
// with the area of the image (up to 65500x65500 pixels) is allocated, by the following three types.

// array; the memory is not initialized, and it's only replaced when a larger one is needed
template <class T> struct Buf {
  T *p = nullptr;
  size_t n = 0, cap = 0;
  Buf() {}
  explicit Buf(size_t k) { resize(k); }
  ~Buf() { free(p); }
  Buf(const Buf &) = delete;
  Buf &operator=(const Buf &) = delete;
  void resize(size_t k) { // the contents are lost if it grows
    if(k > cap) {
      free(p);
      if(k > SIZE_MAX / sizeof(T) || !(p = (T *)malloc(k * sizeof(T))))
        no_memory();
      cap = k;
    }
    n = k;
  }
  void zero() {
    if(n)
      memset(p, 0, n * sizeof(T));
  }
  void copy(const Buf &b) {
    resize(b.n);
    if(n)
      memcpy(p, b.p, n * sizeof(T));
  }
  void swap(Buf &b) {
    ::swap(p, b.p);
    ::swap(n, b.n);
    ::swap(cap, b.cap);
  }
  T &operator[](size_t i) { return p[i]; }
  const T &operator[](size_t i) const { return p[i]; }
};

// growing output
struct Bytes : Buf<byte> {
  bool dry = false; // only count them
  void reserve(size_t k) {
    if(k <= cap)
      return;
    byte *q = (byte *)realloc(p, k);
    if(!q)
      no_memory();
    p = q;
    cap = k;
  }
  void push(int v) {
    if(!dry) {
      if(n == cap)
        reserve(max<size_t>(cap * 2, 1 << 16));
      p[n] = byte(v);
    }
    n++;
  }
  void add(const void *s, size_t k) {
    if(!dry && k) {
      if(n + k > cap)
        reserve(max(cap * 2, n + k));
      memcpy(p + n, s, k);
    }
    n += k;
  }
};

// several arrays in one allocation: add() all of them, then get()
class Block {
  struct {
    void *ptr;
    size_t at;
  } e[24];
  int n = 0;
  size_t size = 0;
  byte *m = nullptr;

public:
  Block() {}
  ~Block() { free(m); }
  Block(const Block &) = delete;
  Block &operator=(const Block &) = delete;
  template <class T> void add(T *&p, size_t k) {
    if(n == 24)
      fail("internal error: too many arrays");
    e[n].ptr = &p;
    e[n++].at = size;
    size += (k * sizeof(T) + 63) & ~size_t(63);
  }
  void get() {
    if(!(m = (byte *)malloc(size)))
      no_memory();
    for(int i = 0; i < n; i++) {
      void *q = m + e[i].at;
      memcpy(e[i].ptr, &q, sizeof q);
    }
  }
};

// list with a fixed maximum length
template <class T, int N> struct List {
  T a[N];
  int n = 0;
  void add(const T &v) {
    if(n == N)
      fail("internal error: list too long");
    a[n++] = v;
  }
  T &operator[](int i) { return a[i]; }
  const T &operator[](int i) const { return a[i]; }
  T *begin() { return a; }
  T *end() { return a + n; }
  const T *begin() const { return a; }
  const T *end() const { return a + n; }
};

// ---- threads ------------------------------------------------------------------------------------

// Windows has its own ones, everything else uses pthreads
struct Thread {
  enum { STACK = 4 << 20 }; // Solver::kbest needs about 1 MB
  void (*f)(void *);
  void *arg;
#ifdef _WIN32
  HANDLE h;
  static unsigned __stdcall entry(void *p) {
    ((Thread *)p)->f(((Thread *)p)->arg);
    return 0;
  }
  bool start(void (*fn)(void *), void *a) {
    f = fn;
    arg = a;
    h = HANDLE(_beginthreadex(nullptr, STACK, entry, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
    return h != nullptr;
  }
  void join() {
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
  }
#else
  pthread_t h;
  static void *entry(void *p) {
    ((Thread *)p)->f(((Thread *)p)->arg);
    return nullptr;
  }
  bool start(void (*fn)(void *), void *a) {
    f = fn;
    arg = a;
    pthread_attr_t t;
    pthread_attr_init(&t);
    pthread_attr_setstacksize(&t, STACK);
    const bool ok = !pthread_create(&h, &t, entry, this);
    pthread_attr_destroy(&t);
    return ok;
  }
  void join() { pthread_join(h, nullptr); }
#endif
};

enum { MAX_THREADS = 256 };
extern int g_threads, g_verbose;

inline void add_to(size_t &s, size_t v) { __atomic_fetch_add(&s, v, __ATOMIC_RELAXED); } // sums from several threads

// run f(i) for i in [0,n), dynamic scheduling; results must not depend on order
template <class F> void parfor(int n, F f) {
  struct Job {
    F &f;
    int n, next;
    static void run(void *p) {
      Job &J = *(Job *)p;
      for(int i; (i = __atomic_fetch_add(&J.next, 1, __ATOMIC_RELAXED)) < J.n;)
        J.f(i);
    }
  } J{f, n, 0};
  const int nt = min(min(g_threads, int(MAX_THREADS)), n);
  Thread th[MAX_THREADS];
  int k = 0;
  while(k < nt - 1 && th[k].start(Job::run, &J)) // (works with less of them too)
    k++;
  Job::run(&J);
  while(k)
    th[--k].join();
}

inline double now() { // seconds
#ifdef _WIN32
  LARGE_INTEGER t, f;
  QueryPerformanceCounter(&t);
  QueryPerformanceFrequency(&f);
  return double(t.QuadPart) / double(f.QuadPart);
#else
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
#endif
}

static const struct CrcTab {
  u32 t[256];
  CrcTab() {
    for(u32 i = 0; i < 256; i++) {
      u32 c = i;
      for(int k = 0; k < 8; k++)
        c = (c >> 1) ^ (c & 1 ? 0xEDB88320u : 0);
      t[i] = c;
    }
  }
} crc_tab;
inline u32 crc32(const byte *p, size_t n, u32 crc = 0) {
  crc = ~crc;
  while(n--)
    crc = (crc >> 8) ^ crc_tab.t[(crc ^ *p++) & 255];
  return ~crc;
}
