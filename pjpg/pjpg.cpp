// pjpg: a lossless JPEG recompressor -- its command line and file drivers.
// All the rest is pjpg.inc.
//
//   pjpg c [-v] [-s] [-t N] IN OUT    compress
//   pjpg d [-v] [-t N] IN OUT         decompress
//   pjpg t [-v] [-s] [-t N] IN        compress, decompress in memory, compare
//   pjpg a OUT IN                as c (the argument order IDX/opt.pl uses)
//
// An input of 8 MB or more is cut into segments (pj_segments(), coro.inc),
// each an archive of its own made in a thread of N (default: one per CPU, 8
// at most); the cuts are the input's alone, so the archive is the same
// whatever N is. -s makes one archive of it all, in one thread: each segment
// starts afresh, so an image after a cut loses the one before it as context
// (a burst's photograph, a sequence's frame).
#include "pjpg.inc"
#ifndef _WIN32
#include <pthread.h>
#endif

namespace pj {

typedef PjCoro<0, LvDefault> Compressor;
typedef PjCoro<1, LvDefault> Decompressor;

static u64 now_ms() {
#ifdef _WIN32
  return (u64)GetTickCount64();
#else
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (u64)t.tv_sec * 1000 + (u64)t.tv_nsec / 1000000;
#endif
}

static bool read_file(const char* fn, Buf<u8>& b) {
  FILE* f = fopen(fn, "rb");
  if (!f) return false;
  b.clear();
  static u8 tmp[1 << 16];
  size_t n;
  while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) b.append(tmp, n);
  bool ok = !ferror(f);
  fclose(f);
  return ok;
}

// the -v statistics: a run's, or summed over a segmented archive's
struct Stats {
  u64 jpeg, jpeg_bytes, nested, cut, gaps, gap_bytes, text, raw_bytes, rejected, depth;
  u64 bits[STG_N], syms[STG_N];
  bool any;  // (a run said them: not a stored archive's)
  void Init() { memset(this, 0, sizeof *this); }
  template <class C>
  void add(const C& c) {
    jpeg += c.st_jpeg, jpeg_bytes += c.st_jpeg_bytes, nested += c.st_nested, cut += c.st_cut, text += c.st_text;
    gaps += c.st_gaps, gap_bytes += c.st_gap_bytes;
    raw_bytes += c.st_raw_bytes, rejected += c.st_rejected;
    for (int s = 0; s < STG_N; s++) bits[s] += c.tc_bits[s], syms[s] += c.tc_syms[s];
    any = true;
  }
  void add(const Stats& o) {
    jpeg += o.jpeg, jpeg_bytes += o.jpeg_bytes, nested += o.nested, cut += o.cut, text += o.text;
    gaps += o.gaps, gap_bytes += o.gap_bytes;
    raw_bytes += o.raw_bytes, rejected += o.rejected, depth = Max(depth, o.depth);
    for (int s = 0; s < STG_N; s++) bits[s] += o.bits[s], syms[s] += o.syms[s];
    any |= o.any;
  }
  void report(FILE* f) const {
    u64 tot = 0;
    for (int s = 0; s < STG_N; s++) tot += bits[s];
    if (any) {
      fprintf(f, "  parts: %" PRIu64 " JPEG (%" PRIu64 " bytes, %" PRIu64 " nested, %" PRIu64 " cut, %" PRIu64
              " gaps of %" PRIu64 " bytes; %" PRIu64 " texts), %" PRIu64 " raw bytes, %" PRIu64 " candidates rejected\n",
              jpeg, jpeg_bytes, nested, cut, gaps, gap_bytes, text, raw_bytes, rejected);
      for (int s = 0; s < STG_N; s++)
        if (bits[s])
          fprintf(f, "  %-18s %12" PRIu64 " bytes  %10" PRIu64 " symbols\n", kStage[s], (bits[s] >> 16) / 8, syms[s]);
      fprintf(f, "  %-18s %12" PRIu64 " bytes\n", "total", (tot >> 16) / 8);
    }
    fprintf(f, "  coroutine: %" PRIu64 " bytes of stack copied out at a yield, at most\n", depth);
  }
};

// Runs coroutine type C over the n bytes at in, appending what it writes to
// out; its statistics into st. 0, or 1 after an error (its note printed)
template <class C>
static int run(const char* name, const u8* in, size_t n, Buf<u8>& out, bool verbose, Stats* st) {
  C* c = coro_new<C>();
  PjArgs a;
  a.Init();
  a.name = name;
  a.verbose = verbose;
  a.size = n;  // (decompressing, unused)
  c->Init(&a);
  const uint kIo = 1 << 16, kFeed = 1 << 20;
  u8* ob = (u8*)mem_alloc(kIo);
  size_t pos = 0;
  c->addout(ob, kIo);
  uint r = drive(
      *c,
      [&]() {
        size_t l = Min(n - pos, (size_t)kFeed);
        if (!l) c->f_quit = 1;
        c->addinp((u8*)in + pos, (uint)l);
        pos += l;
      },
      [&](bool more) {
        uint l = c->getoutsize();
        out.append(c->outbeg, l);
        if (more) c->addout(ob, kIo);
      },
      [&](uint code) {
        if (code == kYieldStats && verbose && st)
          st->add(*c);
        else if (code == kYieldFail)
          fputs(c->note, stderr);
      });
  if (st) st->depth = Max(st->depth, (u64)c->depth);
  c->Quit();
  coro_free(c);
  mem_free(ob);
  return r == kYieldEnd ? 0 : 1;
}

// A segment's job: its input, its archive (compressing) or the other way
// round, done by a thread of a Pool
struct Job {
  const u8* p;
  size_t n;
  u64 want;  // (decompressing: the output's length the table says)
  Buf<u8> out;
  Stats st;
  int rc;
  char name[96];
};
struct Pool {
  Job* jobs;
  size_t njobs;
  size_t next;  // (the next job a thread takes, __atomic)
  bool dec, verbose;
  void work() {
    for (;;) {
      const size_t i = __atomic_fetch_add(&next, (size_t)1, __ATOMIC_RELAXED);
      if (i >= njobs) return;
      Job& j = jobs[i];
      if (dec) {
        j.rc = run<Decompressor>(j.name, j.p, j.n, j.out, verbose, &j.st);
        if (!j.rc && j.out.size() != j.want) {
          fprintf(stderr, "pjpg: %s: %zu bytes, not the %" PRIu64 " the table says\n", j.name, j.out.size(), j.want);
          j.rc = 1;
        }
      } else {
        j.rc = run<Compressor>(j.name, j.p, j.n, j.out, verbose, &j.st);
        if (!j.rc && j.out.size() > j.n + kStoredExtra) pj_store(j.p, j.n, j.out);  // (coro.inc)
      }
    }
  }
};
#ifdef _WIN32
static DWORD WINAPI pool_thread(LPVOID a) {
  ((Pool*)a)->work();
  return 0;
}
#else
static void* pool_thread(void* a) {
  ((Pool*)a)->work();
  return nullptr;
}
#endif
// Does the jobs in threads, nthr at most (this one among them); a thread
// that cannot be made leaves its share to the others
static void pool_run(Pool& pl, int nthr) {
  const size_t kStack = (size_t)8 << 20;  // (as the main thread's: Makefile)
  const int nt = (int)Min((size_t)Max(nthr, 1), pl.njobs) - 1;
  pl.next = 0;
#ifdef _WIN32
  HANDLE h[64];
  int k = 0;
  for (; k < Min(nt, 64); k++) {
    h[k] = CreateThread(nullptr, kStack, pool_thread, &pl, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h[k]) break;
  }
  pl.work();
  for (int i = 0; i < k; i++) WaitForSingleObject(h[i], INFINITE), CloseHandle(h[i]);
#else
  pthread_t t[64];
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, kStack);
  int k = 0;
  for (; k < Min(nt, 64); k++)
    if (pthread_create(&t[k], &at, pool_thread, &pl)) break;
  pthread_attr_destroy(&at);
  pl.work();
  for (int i = 0; i < k; i++) pthread_join(t[i], nullptr);
#endif
}

static int ncpu() {
#ifdef _WIN32
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  return (int)si.dwNumberOfProcessors;
#else
  long n = sysconf(_SC_NPROCESSORS_ONLN);
  return n > 0 ? (int)Min(n, 64L) : 1;
#endif
}

static void put_le(Buf<u8>& b, u64 v, int n) {
  u8 t[8];
  for (int k = 0; k < n; k++) t[k] = (u8)(v >> 8 * k);
  b.append(t, n);
}
static u64 get_le(const u8* p, int n) {
  u64 v = 0;
  for (int k = 0; k < n; k++) v |= (u64)p[k] << 8 * k;
  return v;
}

// compressing the input whole, or in segments (kLevelSegs, coro.inc; whole:
// never, -s)
static int compress(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, bool whole, Stats& st) {
  Buf<u64> cuts;
  cuts.Init();
  if (!whole) pj_segments(in.p, in.size(), cuts);
  const size_t nj = cuts.size() + 1;
  Job* jobs = (Job*)mem_alloc(nj * sizeof(Job));
  for (size_t i = 0; i < nj; i++) {
    Job& j = jobs[i];
    const size_t a = i ? (size_t)cuts[i - 1] : 0, b = i < cuts.size() ? (size_t)cuts[i] : in.size();
    j.p = in.p + a, j.n = b - a, j.want = 0, j.rc = 0;
    j.out.Init(), j.st.Init();
    if (nj > 1) snprintf(j.name, sizeof j.name, "%.60s (segment %zu)", fn, i + 1);
    else snprintf(j.name, sizeof j.name, "%.90s", fn);
  }
  cuts.Quit();
  Pool pl = {jobs, nj, 0, false, verbose};
  pool_run(pl, nthr);
  int rc = 0;
  for (size_t i = 0; i < nj; i++) rc |= jobs[i].rc, st.add(jobs[i].st);
  if (!rc) {
    if (nj == 1)
      out.append(jobs[0].out.p, jobs[0].out.size());
    else {
      const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelSegs};
      out.append(head, 6);
      put_le(out, nj, 4);
      for (size_t i = 0; i < nj; i++) put_le(out, jobs[i].n, 8), put_le(out, jobs[i].out.size(), 8);
      for (size_t i = 0; i < nj; i++) out.append(jobs[i].out.p, jobs[i].out.size());
    }
    if (out.size() > in.size() + kStoredExtra) pj_store(in.p, in.size(), out);
  }
  for (size_t i = 0; i < nj; i++) jobs[i].out.Quit();
  mem_free(jobs);
  return rc;
}

// decompressing an archive, segmented or not
static int decompress(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, Stats& st) {
  const size_t n = in.size();
  if (n < 6 || memcmp(in.p, kMagic, 4) || in.p[4] < 14 || in.p[4] > kVersion || in.p[5] != kLevelSegs)
    return run<Decompressor>(fn, in.p, n, out, verbose, &st);
  // the table: each segment's input and archive lengths
  if (n < 10) {
    fprintf(stderr, "pjpg: %s: the compressed stream is cut short\n", fn);
    return 1;
  }
  const u64 nj = get_le(in.p + 6, 4);
  if (nj < 2 || nj > (n - 10) / 16) {
    fprintf(stderr, "pjpg: %s: corrupt stream: a table of %" PRIu64 " segments\n", fn, nj);
    return 1;
  }
  Job* jobs = (Job*)mem_alloc((size_t)nj * sizeof(Job));
  size_t at = 10 + 16 * (size_t)nj;
  u64 total = 0;
  int rc = 0;
  for (size_t i = 0; i < nj; i++) {
    Job& j = jobs[i];
    const u64 w = get_le(in.p + 10 + 16 * i, 8), l = get_le(in.p + 18 + 16 * i, 8);
    j.out.Init(), j.st.Init(), j.rc = 0;
    snprintf(j.name, sizeof j.name, "%.60s (segment %zu)", fn, i + 1);
    if (rc || l > n - at || w > ((u64)1 << 56) - total) {
      rc = 1, j.p = nullptr, j.n = 0;
      continue;
    }
    j.p = in.p + at, j.n = (size_t)l, j.want = w;
    at += (size_t)l, total += w;
  }
  if (rc || at != n) {
    fprintf(stderr, "pjpg: %s: corrupt stream: a table of segments that does not fit the archive\n", fn);
    mem_free(jobs);
    return 1;
  }
  Pool pl = {jobs, (size_t)nj, 0, true, verbose};
  pool_run(pl, nthr);
  for (size_t i = 0; i < nj; i++) rc |= jobs[i].rc, st.add(jobs[i].st);
  if (!rc)
    for (size_t i = 0; i < nj; i++) out.append(jobs[i].out.p, jobs[i].out.size());
  for (size_t i = 0; i < nj; i++) jobs[i].out.Quit();
  mem_free(jobs);
  return rc;
}

static bool write_file(const char* fn, const Buf<u8>& b) {
  FILE* f = fopen(fn, "wb");
  if (!f) return false;
  bool ok = !b.size() || fwrite(b.p, 1, b.size(), f) == b.size();  // (an empty Buf has no p)
  return fclose(f) == 0 && ok;
}

static int usage() {
  fputs(
      "pjpg - lossless JPEG recompressor\n"
      "  pjpg c [-v] [-s] [-t N] IN OUT    compress\n"
      "  pjpg d [-v] [-t N] IN OUT         decompress\n"
      "  pjpg t [-v] [-s] [-t N] IN        compress, decompress in memory, compare\n"
      "  -t N: the threads a segmented archive (an input of 8 MB or more) takes\n"
      "        (default: one per CPU, 8 at most; the archive is the same for any N);\n"
      "        -t 1 also codes a colour image's chroma after its luma, not beside it\n"
      "  -s:   no segments: one archive, in one run (a burst of photographs\n"
      "        then keeps each one's context: smaller, slower)\n",
      stderr);
  return 2;
}

static int main1(int argc, char** argv) {
  if (argc < 3) return usage();
  char mode = argv[1][0];
  if (argv[1][1]) return usage();
  int i = 2, nthr = Min(ncpu(), 8);
  bool verbose = false, whole = false;
  for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
    if (!strcmp(argv[i], "-v"))
      verbose = true;
    else if (!strcmp(argv[i], "-s"))
      whole = true;
    else if (argv[i][1] == 't') {
      const char* v = argv[i][2] ? argv[i] + 2 : i + 1 < argc ? argv[++i] : "";
      char* e;
      long t = strtol(v, &e, 10);
      if (!*v || *e || t < 1 || t > 64) return usage();
      nthr = (int)t;
    } else
      return usage();
  }
  pj_split_thr = nthr > 1;  // (a split part's chroma in a thread: jmodel.inc)
  tc_shared(nthr > 1);      // (cmbase.inc)
  const char *fin = nullptr, *fout = nullptr;
  if (mode == 'a') {
    if (argc - i != 2) return usage();
    fout = argv[i], fin = argv[i + 1], mode = 'c';
  } else if (mode == 'c' || mode == 'd') {
    if (argc - i != 2) return usage();
    fin = argv[i], fout = argv[i + 1];
  } else if (mode == 't') {
    if (argc - i != 1) return usage();
    fin = argv[i];
  } else
    return usage();
  Buf<u8> in, out, back;
  in.Init(), out.Init(), back.Init();
  if (!read_file(fin, in)) {
    fprintf(stderr, "pjpg: cannot read %s\n", fin);
    return 2;
  }
  Stats st;
  st.Init();
  u64 t0 = now_ms();
  int rc = mode == 'd' ? decompress(fin, in, out, verbose, nthr, st) : compress(fin, in, out, verbose, nthr, whole, st);
  u64 t1 = now_ms();
  if (rc) return 1;
  if (verbose) st.report(stderr);
  if (mode == 't') {
    Stats sb;
    sb.Init();
    if (decompress("(memory)", out, back, false, nthr, sb)) return 1;
    u64 t2 = now_ms();
    bool same = back.size() == in.size() && (!in.size() || !memcmp(back.p, in.p, in.size()));
    fprintf(stderr, "%s: %zu -> %zu, c %" PRIu64 " ms, d %" PRIu64 " ms, %s\n", fin, in.size(), out.size(), t1 - t0,
            t2 - t1, same ? "ok" : "MISMATCH");
    return same ? 0 : 1;
  }
  if (!write_file(fout, out)) {
    fprintf(stderr, "pjpg: cannot write %s\n", fout);
    return 2;
  }
  fprintf(stderr, "%s: %zu -> %zu, %" PRIu64 " ms\n", fin, in.size(), out.size(), t1 - t0);
  return 0;
}

}  // namespace pj

int main(int argc, char** argv) { return pj::main1(argc, argv); }
