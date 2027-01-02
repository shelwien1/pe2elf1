// exjpeg - common types and helpers

typedef uint8_t byte;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef std::vector<byte> Bytes;

extern const char g_name[]; // of the program
extern const int g_error;   // its exit code for errors

// All errors are final, and this also works without exceptions. Other threads may still be running, so no destructors
[[noreturn]] inline void fail(const char *what, const char *arg = "") {
  fflush(stdout);
  fprintf(stderr, "%s: %s%s\n", g_name, what, arg);
  _Exit(g_error);
}
[[noreturn]] inline void no_memory() { fail("out of memory"); }

inline int iclamp(int x, int a, int b) { return x < a ? a : x > b ? b : x; }
inline int cdiv(int a, int b) { return (a + b - 1) / b; }

extern int g_threads, g_verbose;

// run f(i) for i in [0,n), dynamic scheduling; results must not depend on order
template <class F> void parfor(int n, F f) {
  int nt = std::min(g_threads, n);
  if(nt <= 1) {
    for(int i = 0; i < n; i++)
      f(i);
    return;
  }
  std::atomic<int> next(0);
  std::vector<std::thread> th;
  auto work = [&] {
    for(int i; (i = next++) < n;)
      f(i);
  };
  for(int t = 1; t < nt; t++)
    th.emplace_back(work);
  work();
  for(auto &t : th)
    t.join();
}

inline u32 crc32(const byte *p, size_t n, u32 crc = 0) {
  static const std::vector<u32> T = [] {
    std::vector<u32> t(256);
    for(u32 i = 0; i < 256; i++) {
      u32 c = i;
      for(int k = 0; k < 8; k++)
        c = (c >> 1) ^ (c & 1 ? 0xEDB88320u : 0);
      t[i] = c;
    }
    return t;
  }();
  crc = ~crc;
  while(n--)
    crc = (crc >> 8) ^ T[(crc ^ *p++) & 255];
  return ~crc;
}
