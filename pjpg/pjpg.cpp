// pjpg: a lossless JPEG recompressor -- its command line and file drivers.
// All the rest is pjpg.inc.
//
//   pjpg c [-v] [-s] [-t N] [-r RAW] IN OUT    compress
//   pjpg d [-v] [-t N] [-r RAW] IN OUT         decompress
//   pjpg t [-v] [-s] [-t N] [-r RAW] IN        compress, decompress, compare (nothing written)
//   pjpg a OUT IN                as c (the argument order IDX/opt.pl uses)
//
// -r RAW (version 79): the bytes no model of pjpg's own understands are
// written to RAW as they are, in the input's order, not coded (for a
// stronger general compressor to take), and read back from it; the archive
// holds RAW's length and CRC-32 (kLevelRaw, coro.inc).
//
// An input of 8 MB or more is cut into segments (pj_cuts(), index.inc),
// each an archive of its own made in a thread of N (default: one per CPU, 8
// at most); the cuts are the input's alone, so the archive is the same
// whatever N is. -s makes one archive of it all, in one thread: each segment
// starts afresh, so an image after a cut loses the one before it as context
// (a burst's photograph, a sequence's frame).
#include "pjpg.inc"
#include <sys/stat.h>
#ifdef _WIN32
#define PSAPI_VERSION 2  // (GetProcessMemoryInfo() kernel32's: no psapi.lib)
#include <psapi.h>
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

// "-", standard input as an input's name (a file of that name: ./-)
static bool std_name(const char* fn) { return fn[0] == '-' && !fn[1]; }
// an input's name in a message
static const char* shown(const char* fn) { return std_name(fn) ? "(stdin)" : fn; }

// the -v statistics: a run's, or summed over a segmented archive's
struct Stats {
  u64 jpeg, jpeg_bytes, nested, cut, gaps, gap_bytes, text, raw_bytes, rejected, depth;
  u64 flat;  // (of raw_bytes, those coded as they are: version 126)
  u64 rawf;  // (-r) the bytes RAW takes
  u64 bits[STG_N], syms[STG_N];
  bool any;  // (a run said them: not a stored archive's)
  bool rawm;  // -r
  void Init() { memset(this, 0, sizeof *this); }
  template <class C>
  void add(const C& c) {
    jpeg += c.st_jpeg, jpeg_bytes += c.st_jpeg_bytes, nested += c.st_nested, cut += c.st_cut, text += c.st_text;
    gaps += c.st_gaps, gap_bytes += c.st_gap_bytes;
    raw_bytes += c.st_raw_bytes, rejected += c.st_rejected, rawf += c.raw_at, flat += c.st_flat;
    for (int s = 0; s < STG_N; s++) bits[s] += c.tc_bits[s], syms[s] += c.tc_syms[s];
    any = true;
  }
  void add(const Stats& o) {
    jpeg += o.jpeg, jpeg_bytes += o.jpeg_bytes, nested += o.nested, cut += o.cut, text += o.text;
    gaps += o.gaps, gap_bytes += o.gap_bytes;
    raw_bytes += o.raw_bytes, rejected += o.rejected, depth = Max(depth, o.depth), rawf += o.rawf, flat += o.flat;
    for (int s = 0; s < STG_N; s++) bits[s] += o.bits[s], syms[s] += o.syms[s];
    any |= o.any;
  }
  void report(FILE* f) const {
    u64 tot = 0;
    for (int s = 0; s < STG_N; s++) tot += bits[s];
    if (any) {
      fprintf(f, "  parts: %" PRIu64 " JPEG (%" PRIu64 " bytes, %" PRIu64 " nested, %" PRIu64 " cut, %" PRIu64
              " gaps of %" PRIu64 " bytes; %" PRIu64 " texts), %" PRIu64 " raw bytes (%" PRIu64 " as they are), %" PRIu64
              " candidates rejected\n",
              jpeg, jpeg_bytes, nested, cut, gaps, gap_bytes, text, raw_bytes, flat, rejected);
      for (int s = 0; s < STG_N; s++)
        if (bits[s])
          fprintf(f, "  %-18s %12" PRIu64 " bytes  %10" PRIu64 " symbols\n", kStage[s], (bits[s] >> 16) / 8, syms[s]);
      fprintf(f, "  %-18s %12" PRIu64 " bytes\n", "total", (tot >> 16) / 8);
      if (rawm) fprintf(f, "  %-18s %12" PRIu64 " bytes (not coded: in the RAW file)\n", "RAW", rawf);
    }
    fprintf(f, "  coroutine: %" PRIu64 " bytes of stack copied out at a yield, at most\n", depth);
  }
};

// The progress line (stderr a terminal, not -q): how much of the coding is
// done, the archive's size in percent of the input's so far, the memory
// pjpg takes, by a thread of its own (beside -t's) that wakes four times a second
// and reads the runs' counters (PjProg, thr.inc: each run's, set by its
// threads as they code, once a row of blocks, without waiting for
// anything), shown once a run has taken a second, cleared at the end
struct Show {
  Gate g;
  Thread t;
  bool on, stop;  // (stop under g)
  // under g: what is being done (since t0), the counters (n of them,
  // stride bytes apart from p), the units done of the i-th one's
  // (done(ctx, i)) and those of all, the most shown of them
  const char* what;
  const u8* p;
  size_t n, stride;
  u64 (*done)(const void* ctx, size_t i);
  const void* ctx;
  u64 total, t0, best;
  // the archive's bytes and the whole input's (or output's), 0 not known:
  // the ratio where both are, else the counters' so far, compressing for
  // the input's bytes that a frame's table takes too (its copies: total
  // less than us)
  u64 cs, us;
  bool bare;  // (neither size nor ratio shown: p's, whose total is of every pass)
  int len;  // (the line's, to clear it: under g while on)
};
static Show show_;
// time as m:ss (h:mm:ss from an hour)
static void show_time(char* b, size_t n, u64 ms) {
  const u64 s = ms / 1000;
  if (s >= 3600)
    snprintf(b, n, "%" PRIu64 ":%02u:%02u", s / 3600, (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  else
    snprintf(b, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}
// the memory pjpg takes, in bytes (0 not known): its pages in memory but a
// mapped input's (InFile: the file's, let go when memory is short), on
// Windows its working set or, if less, the memory it asked for
static u64 mem_used() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX m;
  memset(&m, 0, sizeof m), m.cb = sizeof m;
  if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m)) return 0;
  // (Windows 7 leaves PagefileUsage 0, wine 9 PrivateUsage: the same number)
  const u64 c = Max((u64)m.PagefileUsage, (u64)m.PrivateUsage), w = m.WorkingSetSize;
  return c ? Min(c, w) : w;
#else
  // (VmRSS less RssFile, in KB; statm's third number has the shared tables
  // of cmbase.inc's tc_map() too)
  char b[4096];
  const int fd = open("/proc/self/status", O_RDONLY);
  if (fd < 0) return 0;
  const ssize_t k = read(fd, b, sizeof b - 1);
  close(fd);
  b[k > 0 ? k : 0] = 0;
  auto kb = [&](const char* name) {
    const char* p = strstr(b, name);
    return p ? (u64)strtoull(p + strlen(name), nullptr, 10) : (u64)0;
  };
  const u64 rss = kb("\nVmRSS:"), file = kb("\nRssFile:");
  return rss > file ? (rss - file) << 10 : 0;
#endif
}
// the archive's bytes in percent of the input's, in hundredths (0 not known)
static u64 show_ratio(const Show& s) {
  if (s.cs && s.us) return (s.cs * 10000 + s.us / 2) / s.us;
  u64 a = 0, u = 0;
  for (size_t i = 0; i < s.n; i++) ((const PjProg*)(s.p + i * s.stride))->sizes(a, u);
  if (!u) return 0;
  // (us the more for each byte of total: below 2^40 both, no overflow)
  u64 r = (a * 10000 + u / 2) / u, w = s.cs ? 0 : s.us, t = s.total;
  while (w >> 40) w >>= 1, t >>= 1;
  return w && r < ((u64)1 << 24) ? r * t / w : r;
}
static void* show_run(void*) {
  Show& s = show_;
  s.g.lock();
  while (!s.stop) {
    s.g.sleep_ms(250);
    if (s.stop || !s.n || !s.total) continue;
    const u64 t = now_ms() - s.t0;
    if (t < 1000) continue;
    u64 d = 0;
    for (size_t i = 0; i < s.n; i++) d += s.done(s.ctx, i);
    d = Min(d, s.total);
    if (d > s.best) s.best = d;  // (never back: a run made again, say)
    // (in ten-thousandths: no overflow below 2^50 units)
    const u64 pm = s.best * 10000 / s.total, mb = s.total * 10 >> 20;
    char a[24], r[40] = "", b[200], x[64] = "", z[40];
    snprintf(z, sizeof z, " %" PRIu64 ".%u MB", mb / 10, (unsigned)(mb % 10));
    show_time(a, sizeof a, t);
    // (the time left from the rate so far, in whole seconds up, from 3 s
    // and 2 % on)
    const u64 left = pm >= 200 && t >= 3000 && pm < 10000 ? (t * (10000 - pm) / pm + 999) / 1000 * 1000 : 0;
    if (left) {
      char e[24];
      show_time(e, sizeof e, left);
      snprintf(r, sizeof r, ", %s left", e);
    }
    const u64 q = s.bare ? 0 : show_ratio(s), m = mem_used();
    int k = q && q < 100000 ? snprintf(x, sizeof x, ", ratio %u.%02u%%", (unsigned)(q / 100), (unsigned)(q % 100)) : 0;
    if (m) snprintf(x + k, sizeof x - (size_t)k, ", RAM %" PRIu64 " MB", (m + (1 << 19)) >> 20);
    // (in 79 columns, so that \r goes back to its start: without "pjpg: ",
    // then without the size, where it is longer)
    for (int j = 0; j < 3; j++) {
      k = snprintf(b, sizeof b, "\r%s%s%s: %u.%u%%%s, %s%s", j ? "" : "pjpg: ", s.what, j < 2 && !s.bare ? z : "", (unsigned)(pm / 100),
                   (unsigned)(pm / 10 % 10), x, a, r);
      k = Min(k, (int)sizeof b - 1);
      if (k <= 80) break;
    }
    const int w = k - 1;  // (its length, less the \r)
    // (spaces over the longer line before it; under g, as say()'s
    // messages)
    fprintf(stderr, "%s%*s", b, s.len > w ? s.len - w : 0, "");
    fflush(stderr);
    s.len = Max(s.len, w);
  }
  s.g.unlock();
  return nullptr;
}
// the line begun (where it is to be shown), doing what, the archive's bytes
// cs and the input's us (0 not known yet)
static void show_begin(const char* what, u64 cs, u64 us) {
  memset(&show_, 0, sizeof show_);
  show_.what = what, show_.t0 = now_ms(), show_.cs = cs, show_.us = us;
  show_.g.open();
  show_.on = show_.t.start(show_run, nullptr, (size_t)256 << 10, false);
  if (!show_.on) show_.g.close();
}
// what it shows: n counters, stride bytes apart from p, of total units, the
// i-th one's done(ctx, i) so far (n 0: none, while what they were is let go)
static void show_runs(u64 (*done)(const void*, size_t), const void* ctx, const void* p, size_t n, size_t stride, u64 total) {
  if (!show_.on) return;
  show_.g.lock();
  show_.done = done, show_.ctx = ctx, show_.p = (const u8*)p, show_.n = n, show_.stride = stride, show_.total = total;
  show_.g.unlock();
}
// and what is being done, from here on
static void show_what(const char* what) {
  if (!show_.on) return;
  show_.g.lock();
  show_.what = what;
  show_.g.unlock();
}
static u64 show_one(const void* a, size_t i) { return ((const PjProg*)a)[i].done(); }
static void show_none() { show_runs(nullptr, nullptr, nullptr, 0, 0, 0); }
// decompressing, the output's length as the archive says (its outermost
// frame, the first that does)
static void show_size(u64 us) {
  if (!show_.on) return;
  show_.g.lock();
  if (!show_.us) show_.us = us;
  show_.g.unlock();
}
// the line ended, cleared
static void show_end() {
  if (!show_.on) return;
  show_.g.lock();
  show_.stop = true;
  show_.g.wake();
  show_.g.unlock();
  show_.t.join();
  show_.g.close();
  show_.on = false;
  if (show_.len) fprintf(stderr, "\r%*s\r", show_.len, ""), fflush(stderr);
  show_.len = 0;
}
// a message to stderr, the progress line cleared before it (and written
// again below it at its next turn)
static void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* fmt, ...) {
  const bool on = show_.on;  // (set before the coding threads begin, cleared after they end)
  if (on) show_.g.lock();
  if (show_.len) fprintf(stderr, "\r%*s\r", show_.len, ""), show_.len = 0;
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  if (on) show_.g.unlock();
}

#include "outf.inc"

const u64 kMapMin = PJPG_MAPMIN;
// An input: its bytes (s) in memory (b); or those of a file f, open till the
// end, mapped (map; no copy of them in memory: its pages the file's, read as
// they are needed and let go when memory is short) or, a large one in a
// 32-bit build, read by windows (io.inc)
struct InFile {
  const char* name;  // (in messages)
  PjSrc s;
  Buf<u8> b;
  PjFile f;
  bool open, own;  // (own: f is to be shut)
  void* map;
  u64 tm;  // (when f was last written to, as it was opened)
  void Init(const char* nm) { memset((void*)this, 0, sizeof *this), name = nm; }
  void Quit() {
    s.Quit(), b.Quit();
#ifdef _WIN32
    if (map) UnmapViewOfFile(map);
#else
    if (map) munmap(map, (size_t)f.n);
#endif
    if (open && own) f.f.shut();
    Init(name);
  }
  // f's length and time now
  static bool state(const IoFile& f, u64& n, u64& tm) {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION i;
    if (GetFileType(f.h) != FILE_TYPE_DISK || !GetFileInformationByHandle(f.h, &i)) return false;
    n = (u64)i.nFileSizeHigh << 32 | i.nFileSizeLow, tm = (u64)i.ftLastWriteTime.dwHighDateTime << 32 | i.ftLastWriteTime.dwLowDateTime;
#else
    struct stat st;
    if (fstat(f.fd, &st) || !S_ISREG(st.st_mode)) return false;
    n = (u64)st.st_size;
#ifdef __APPLE__
    tm = (u64)st.st_mtimespec.tv_sec * 1000000000 + (u64)st.st_mtimespec.tv_nsec;
#else
    tm = (u64)st.st_mtim.tv_sec * 1000000000 + (u64)st.st_mtim.tv_nsec;
#endif
#endif
    return true;
  }
  // whether the file was written to since
  bool changed() const {
    u64 n, t;
    return open && (!state(f.f, n, t) || n != f.n || t != tm);
  }
  // the n bytes of io, a plain file, mapped, or to be read by windows; false:
  // they are to be read into memory
  bool take(const IoFile& io, u64 n, bool mine) {
    static u32 ids;
    f.f = io, f.n = n, f.name = name;
    if (n < kMapMin || !state(io, f.n, tm) || f.n != n) return false;
    if (!PJPG_WIN || n <= PJPG_WINFROM) {
#ifdef _WIN32
      if (HANDLE m = CreateFileMappingA(io.h, nullptr, PAGE_READONLY, 0, 0, nullptr))
        map = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0), CloseHandle(m);
#else
      map = mmap(nullptr, (size_t)n, PROT_READ, MAP_PRIVATE, io.fd, 0);
      if (map == MAP_FAILED) map = nullptr;
#endif
    }
    if (map) s.add((const u8*)map, n);
#if PJPG_WIN
    else
      f.id = __atomic_add_fetch(&ids, 1u, __ATOMIC_RELAXED), s.add(f, 0, n);
#else
    (void)ids;
#endif
    open = s.n != 0, own = open && mine;
    return open;
  }
  // the n bytes of io, a file of no name, its own from here on; false where
  // they cannot be read
  bool from(const IoFile& io, u64 n) {
    if (n >= kMapMin && take(io, n, true)) return true;
    b.reserve((size_t)n), b.n = (size_t)n;
    const bool ok = (u64)(size_t)n == n && io.read(0, b.p, b.n);
    IoFile x = io;
    x.shut(), s.add(b.p, b.n);
    return ok;
  }
  // The file (or standard input, "-") fn: a plain file of kMapMin bytes or
  // more by take(), standard input sent from one too, unless some of it is
  // read already; else read into memory, taken for a file's length at once,
  // not doubled as it is read; past kMapMin of them, where their number is
  // not known before (a pipe's), into a file of no name (beside the file by,
  // where one can be made there: tmp_make()), then as a file's. False where
  // it cannot be read
  bool read(const char* fn, const char* by) {
    const bool in0 = std_name(fn);
#ifdef _WIN32
    if (in0) _setmode(0, _O_BINARY);
#endif
    FILE* o = in0 ? stdin : fopen(fn, "rb");
    if (!o) return false;
    IoFile io;
    u64 n = 0, t = 0;
#ifdef _WIN32
    io.h = (HANDLE)_get_osfhandle(_fileno(o));
    const bool at0 = !in0 || _lseeki64(0, 0, SEEK_CUR) == 0;
#else
    io.fd = fileno(o);
    const bool at0 = !in0 || lseek(0, 0, SEEK_CUR) == 0;
#endif
    const bool plain = state(io, n, t) && at0;
    if (plain && take(io, n, false)) return true;  // (o left open, with it)
    if (!plain) n = 0;
    b.clear();
    if (n && n < SIZE_MAX) b.reserve((size_t)n), b.n = fread(b.p, 1, (size_t)n, o);
    static u8 tmp[1 << 16];  // (and what more there is: a file that grew, one of no length, a pipe)
    size_t k;
    u64 at = 0;  // (the bytes in io, a file of no name; 0 none)
    bool try_f = !n;
    while ((k = fread(tmp, 1, sizeof tmp, o)) > 0) {
      if (!at) b.append(tmp, k);
      if (at && !io.write(at, tmp, k)) {  // (no room there: in memory after all)
        b.resize((size_t)at);
        if (!io.read(0, b.p, (size_t)at)) return false;
        io.shut(), at = 0, b.append(tmp, k);
      } else if (at)
        at += k;
      else if (try_f && b.size() >= kMapMin) {
        try_f = false;
        if (tmp_make(io, by)) {
          if (io.write(0, b.p, b.size())) at = b.size(), b.Quit(), b.Init();
          else io.shut();
        }
      }
    }
    bool ok = !ferror(o);
    if (!in0) fclose(o);
    if (ok && at) return take(io, at, true) || (say("pjpg: %s: no memory for it\n", name), false);
    b.fit(), s.add(b.p, b.size());
    return ok;
  }
};

// what a run reads: the n bytes of s from at on, or a run's archive that
// waits (sp)
struct RunIn {
  const PjSrc* s;
  u64 at, n;
  const Spool* sp;
  bool flat() const { return !sp && s->flat(); }
  // k of them from a on (in t, where not in memory in one piece)
  const u8* view(u64 a, size_t k, Buf<u8>& t) const {
    if (!sp) return s->view(at + a, k, t);
    if (t.cap < k) t.clear(), t.reserve(k);
    if (!sp->get(a, k, t.p)) in_die("a temporary file");
    return t.p;
  }
  static int get(void* ctx, u64 a, size_t k, u8* to) {  // (PjArgs::raw_get)
    const RunIn& r = *(const RunIn*)ctx;
    if (a > r.n || k > r.n - a) return 1;
    if (r.sp) return !r.sp->get(a, k, to);
    r.s->each(r.at + a, k, [&](const u8* p, size_t l) { memcpy(to, p, l), to += l; });
    return 0;
  }
};
// Runs coroutine type C over in, putting what it writes where ro says
// (outf.inc: its place in the output, decompressing; pieces that wait,
// compressing; null: nothing written, PjArgs::scan); its statistics into
// st. 0, or 1 after an error (its note printed; with defer, not where memory
// ran short: it is to be run again). x: a segment's place and the other
// segments' parts it takes (version 111), RAW (-r). Decompressing, with g,
// the output published as it grows, its length in *prog, under g's lock.
// (crc: where given, the CRC-32 of what it compressed)
template <class C>
static int run(const char* name, const PjArgs& x, const RunIn& in, RunOut* ro, bool verbose, Stats* st, bool defer,
               Gate* g = nullptr, u64* prog = nullptr, u32* crc = nullptr) {
  // (an error outside the coroutine, whose traps are its own: no memory for
  // it or its buffer, here, or for the output's bytes, below: the run fails,
  // not the program)
  C* volatile vc = nullptr;
  ErrTrap et;
  if (setjmp(et.jb)) {
    if (vc) coro_free((C*)vc);  // (what its Init() took, if anything, lost)
    if (!(defer && mem_short_) && !x.scan) say("pjpg: %s: %s\n", name, et.why);
    return 1;
  }
  err_push(et);
  C* const c = coro_new<C>();
  vc = c;
  PjArgs a = x;
  a.name = name;
  a.verbose = verbose;
  a.size = in.n;
  a.own_read = RunOut::own_read, a.own_ctx = ro;
  Buf<u8> vco, ib;  // (the trials' choices, PjCoro::vc_out(); an input in pieces: as much of it as is given at a time, gathered)
  vco.Init(), ib.Init();
  a.vco = &vco;
  // (the choices at an archive's end, not given the coroutine as its input)
  u64 end = in.n;
  if (!C::ENC && end > 6) {
    const u8* h = in.view(0, 6, ib);
    if (!memcmp(h, kMagic, 4) && h[4] == kVersion && (h[5] & kLevelVc)) {
      const size_t k = (size_t)C::vc_tail([&](u64 i) { return *in.view(in.n - 1 - i, 1, ib); }, end - 6);
      if (k) h = in.view(end -= k, k, ib);
      for (size_t i = k; i--;) vco.push_back(h[i]);
    }
  }
  c->Init(&a);
  const uint kIo = 1 << 16, kFeed = 1 << 20;
  u8* ob = (u8*)mem_alloc(kIo);
  if (!in.flat()) ib.reserve((size_t)Min<u64>(in.n, kFeed));
  err_pop(et);
  u64 pos = 0;
  bool lost = false;  // (no memory for the output: the run goes on to its end, its bytes dropped, and fails)
  c->addout(ob, kIo);
  uint r = drive(
      *c,
      [&]() {
        const size_t l = (size_t)Min<u64>(end - pos, kFeed);
        if (!l) c->f_quit = 1;
        c->addinp((u8*)in.view(pos, l, ib), (uint)l);
        pos += l;
      },
      [&](bool more) {
        uint l = c->getoutsize();
        if (ro && !lost && !ro->put(c->outbeg, l)) lost = mem_short_ = true;
        if (g) g->lock(), *prog = ro->n, g->wake(), g->unlock();
        if (more) c->addout(ob, kIo);
      },
      [&](uint code) {
        if (code == kYieldStats && (verbose || prior_train) && st)
          st->add(*c);
        else if (code == kYieldFail && !(defer && mem_short_) && !a.scan)
          say("%s", c->note);
      });
  if (st) st->depth = Max(st->depth, (u64)c->depth);
  if (crc) *crc = c->crc;
  // compressing, the trials' choices after the archive's stream, in reverse,
  // kLevelVc in its level byte (PjCoro::vc_out())
  if (const size_t k = vco.size())
    if (C::ENC && ro && r == kYieldEnd && !lost && ro->sp->hn == 6) {
      for (size_t i = 0; i < k / 2; i++) {
        const u8 t = vco[i];
        vco[i] = vco[k - 1 - i], vco[k - 1 - i] = t;
      }
      if (!ro->put(vco.p, k)) lost = mem_short_ = true;
      ro->sp->head[5] |= kLevelVc;
    }
  vco.Quit();
  if (a.prog) {
    const u64 o = ro ? ro->n : 0, n = in.n;
    a.prog->at(n, C::ENC ? o : n, C::ENC ? n : o);
  }
  c->Quit();
  coro_free(c);
  mem_free(ob), ib.Quit();
  if (lost && r == kYieldEnd && !defer) say("pjpg: %s: out of memory\n", name);
  return r == kYieldEnd && !lost ? 0 : 1;
}

// A segment's job: its input, its archive (compressing) or the other way
// round, done by a thread of a Pool
struct Pool;
struct Job {
  Pool* pl;
  // its input: compressing, Pool::whole's n bytes from base on;
  // decompressing, its archive, Pool::arc's n bytes from a on, that makes
  // want bytes, the table says, of the whole output from base on
  u64 a, n, want, base;
  // (version 111) compressing, its images the segments after it may take
  // (Pool::scan) and how many of all segments' come before its;
  // decompressing, its output's length so far and whether it is done (1),
  // failed (2) or ran short of memory beside others (3), under Pool::g
  Buf<PjRef> refs;
  size_t ext_n;
  // (Pool::scan) its images as the index's walk gives them, imn of them at
  // im (index.inc); with Pool::apart, those that may be others (PjLate)
  const PjIm* im;
  size_t imn;
  Buf<PjLate> late;
  u64 prog;
  int done;
  RunOut ro;    // (its output)
  Buf<u8> raw;  // (-r, compressing) its RAW bytes, on their way to rsp
  // (compressing: OutArc) its archive and its RAW bytes until they are
  // written; whether they are ready to be (under Pool::fg)
  Spool sp, rsp;
  bool ready;
  u64 ra, rn;  // (-r, decompressing) its share of RAW: rn bytes from ra on
  Stats st;
  int rc;
  bool again;  // (memory ran short, beside other jobs: to be run again alone)
  int taken;   // (taken by a thread, __atomic: Pool::ord)
  PjProg pg;   // (its run's progress, the progress line's)
  // (Pool::check) its check's, in bytes of its archive, those there are, and
  // the times it took to compress and to check, in ms
  PjProg pv;
  u64 pvn, tc, td;  // (pvn: __atomic)
  // (compressing) stored, its bytes left in the input: sh the 6 bytes of
  // kLevelStored's head and the 4 of its CRC
  bool sref;
  u8 sh[10];
  u32 crc;       // (its bytes' CRC-32)
  u64 an, rawn;  // (compressing) the lengths of its archive and RAW bytes
  char name[96];
  // (PjArgs::raw_full) raw's bytes to rsp
  static void raw_full(void* a) {
    Job& j = *(Job*)a;
    if (!j.rsp.put(j.raw.p, j.raw.size())) mem_short_ = j.lost = true;
    j.raw.clear();
  }
  bool lost;  // (no memory for them)
};
struct Pool {
  Job* jobs;
  size_t njobs;
  size_t next;  // (the next job a thread takes, __atomic)
  bool dec, verbose, rawm;  // (rawm: -r)
  bool shared;  // (more than one thread at the jobs)
  // compressing, whether each archive is decompressed and compared with the
  // input as soon as it is made (-y: one that differs stored instead, with
  // -r the run failed; t: said)
  int check;  // (0 not, 1 -y, 2 t)
  // (version 111) the whole input (compressing); the run that finds each
  // segment's images (scan) or, after it, all segments' (ext: Job::ext_n);
  // decompressing a segmented archive, g the lock the jobs' outputs are
  // read under by those after them (seg_read())
  const PjSrc* whole;
  bool scan, apart;  // (apart: before the segments are known, PjArgs::late)
  const PjRef* ext;
  // compressing, the segments' starts, njobs + 1 of them (the input's end
  // last), for PjCoro::ref_av()
  const u64* segb;
  Gate* g;
  // (with g) the jobs' threads that may work at once (cap) and those that
  // do (act, under g's lock): one waiting in seg_read() leaves its place to
  // a thread made for the next job not begun (ex, nex of them, live of those
  // not done: (cap + 1) / 2 at most at once, for the memory each job holds),
  // and a thread takes no further job while more than cap work
  static constexpr int kEx = 64;
  int cap, act, nex, live;
  Thread ex[kEx];
  // the order the jobs are taken in: the largest first where there are more
  // of them than threads (pool_run()), else that of their indices
  // (nullptr). Decompressing, a job in that order may wait for one after it
  // not yet taken: that one is given a thread of its own (exa's j), as the
  // jobs taken in their indices' order wait only for those already taken
  const size_t* ord;
  struct Ex {
    Pool* pl;
    size_t j;  // (its job first, if less than njobs)
  } exa[kEx];
  // decompressing, the archives (each in arc), RAW and where the whole
  // output goes
  const PjSrc *arc, *raw;
  OutPlace* to;
  // compressing, the output's file and, under fg: whether a thread is
  // writing to it, the jobs written and those ready, both from the first on,
  // and whether one of those was not stored (go: while there is none the
  // archive may still be the input stored, and nothing is written)
  OutArc* oa;
  Gate fg;
  bool busy, go;
  size_t wn, rn;
  bool differs;  // (t: one that does not give its input back, __atomic)
  // job j's archive ready (null: none more), and all that are written whose
  // turn has come, by this thread, unless another is at it: that one then
  // writes j's too
  void flush(Job* j) {
    fg.lock();
    if (j) j->ready = true;
    while (!busy) {
      while (rn < njobs && jobs[rn].ready) go |= !jobs[rn++].sref;
      if (!go || wn == rn) break;
      busy = true;
      fg.unlock();
      Job& w = jobs[wn];
      if (!oa->f) {
        oa->at += w.an, oa->rat += w.rawn;  // (t)
      } else if (w.sref) {
        oa->put(w.sh, 6), oa->put(*whole, w.base, w.n), oa->put(w.sh + 6, 4);
      } else {
        w.sp.write(*oa->f, oa->at, nullptr, nullptr), oa->at += w.an;
        if (rawm) w.rsp.write(*oa->rf, oa->rat, &oa->cr, &oa->rcrc), oa->rat += w.rawn;
      }
      fg.lock();
      busy = false, wn++;
    }
    fg.unlock();
  }
  // (Spool::turn) job a's archive so far, once all before it are written,
  // and its bytes of RAW, to their places in the output's files from here
  // on, while it is shorter than the input it is of (or it may be stored in
  // the end)
  static void turn(void* a) {
    Job& j = *(Job*)a;
    Pool& pl = *j.pl;
    const size_t i = (size_t)(&j - pl.jobs);
    if (!pl.oa->f) return;
    if (!pl.rawm) {
      u64 c = 0, u = 0;
      j.pg.sizes(c, u);
      if (j.sp.n >= u) return;
    }
    pl.fg.lock();
    if (pl.rn == i) pl.go = true;
    pl.fg.unlock();
    pl.flush(nullptr);
    pl.fg.lock();
    const bool mine = pl.wn == i && !pl.busy;
    pl.fg.unlock();
    if (!mine) return;
    // (nothing is written after them till it is ready)
    j.sp.place(pl.oa->f, pl.oa->at, nullptr, 0);
    if (pl.rawm) j.rsp.place(pl.oa->rf, pl.oa->rat, &pl.oa->cr, pl.oa->rcrc);
  }
  // job j, afresh; beside others (shared), one that runs short of memory is
  // marked to be run again alone: an image's planes not to be had then (the
  // image coded as bytes, a 32-bit build's address space taken by the
  // others), or a decompressor's run failed, would otherwise make the
  // archive or its decompression depend on -t
  void job(Job& j, bool beside) {
    mem_short_ = false;
    if (g) g->lock();
    j.raw.clear(), j.st.Init(), j.prog = 0, j.done = 0, j.sref = false, j.tc = j.td = 0;
    __atomic_store_n(&j.pvn, (u64)0, __ATOMIC_RELEASE);
    if (dec) j.ro.Init(to, j.base, j.want);
    else j.sp.drop(), j.rsp.drop(), j.ro.Init(&j.sp), j.lost = false;
    if (g) g->unlock();
    PjArgs x;
    x.Init();
    x.base = j.base, x.whole = whole, x.raw = rawm;
    if (dec)
      job_dec(j, beside, x);
    else if (scan) {
      x.scan = true, x.scan_out = &j.refs, x.im = j.im, x.imn = j.imn, x.late = apart ? &j.late : nullptr;
      j.refs.clear(), j.late.clear();
      j.rc = run<Compressor>(j.name, x, RunIn{whole, j.base, j.n, nullptr}, nullptr, false, nullptr, beside);
      if (j.rc) j.refs.clear(), j.late.clear();  // (none, rather than the segment lost)
      if (j.rc && apart) j.late.push_back(PjLate{0, ~(u64)0});  // (parsed again with its segment)
    } else
      job_enc(j, beside, x);
    j.again = beside && mem_short_;
    if (scan) j.rc = 0;
    if (!dec && !scan && !j.rc && !j.again) {
      fg.lock();
      const bool wait = &j != jobs + wn;
      fg.unlock();
      if (j.sref || !oa->f) j.sp.drop(), j.rsp.drop();
      else j.sp.done(wait), j.rsp.done(wait);
      flush(&j);
    }
    if (g) g->lock(), j.done = j.rc ? (j.again ? 3 : 2) : 1, g->wake(), g->unlock();
  }
  // decompressing
  void job_dec(Job& j, bool beside, PjArgs& x) {
    u8 h[6];
    if (!rawm && j.n >= 10 && arc->view(j.a, 6, h) && stored(*arc, j.a, j.n)) {
      // (a stored segment's output its archive's bytes, put where they go)
      Crc32 c;
      c.Init();
      j.rc = 0;
      u32 v = 0;
      arc->each(j.a + 6, j.n - 10, [&](const u8* q, size_t k) {
        while (k) {
          const size_t l = Min(k, (size_t)1 << 20);
          v = c.upd(v, q, l), j.ro.put(q, l), q += l, k -= l;
          if (g) g->lock(), j.prog = j.ro.n, g->wake(), g->unlock();
        }
      });
      if (v != pj_le32(arc->view(j.a + j.n - 4, 4, h))) {
        say("pjpg: %s: corrupt stream: CRC mismatch\n", j.name);
        j.rc = 1;
      }
      j.pg.at(j.n, j.n, j.n - 10);
    } else {
      RunIn rr = {raw, j.ra, j.rn, nullptr};
      x.whole = nullptr, x.seg_read = g ? seg_read : nullptr, x.seg_ctx = this, x.prog = &j.pg;
      x.raw_get = RunIn::get, x.raw_ctx = &rr, x.raw_n = j.rn;
      j.rc = run<Decompressor>(j.name, x, RunIn{arc, j.a, j.n, nullptr}, &j.ro, verbose, &j.st, beside, g, &j.prog);
    }
    if (!j.rc && j.ro.n != j.want) {
      say("pjpg: %s: %" PRIu64 " bytes, not the %" PRIu64 " the table says\n", j.name, j.ro.n, j.want);
      j.rc = 1;
    }
  }
  // whether the n bytes of s from a on are an archive that is stored
  static bool stored(const PjSrc& s, u64 a, u64 n) {
    u8 t[6];
    if (n < 10) return false;
    const u8* const h = s.view(a, 6, t);
    return !memcmp(h, kMagic, 4) && h[4] == kVersion && h[5] == kLevelStored;
  }
  // compressing
  void job_enc(Job& j, bool beside, PjArgs& x) {
    const u64 t0 = now_ms();
    x.ext = ext, x.ext_n = j.ext_n, x.segb = segb, x.nsegb = njobs, x.prog = &j.pg;
    x.raw_out = &j.raw, x.raw_lim = kPiece, x.raw_full = Job::raw_full, x.raw_ctx = &j;
    j.rc = run<Compressor>(j.name, x, RunIn{whole, j.base, j.n, nullptr}, &j.ro, verbose, &j.st, beside, nullptr, nullptr, &j.crc);
    if (rawm) {
      Job::raw_full(&j), j.raw.Quit();
      if (j.lost && !j.rc) {
        if (!beside) say("pjpg: %s: out of memory\n", j.name);
        j.rc = 1;
      }
    }
    j.an = j.sp.n, j.rawn = j.rsp.n;
    // (kStoredExtra, coro.inc; with -r never: RAW's bytes are there for
    // another compressor, whatever the archive's size); a segment whose
    // coding failed (an internal check, memory), stored as it is rather
    // than the input lost, but where it is to be run again alone
    const bool short0 = beside && mem_short_;
    bool st = false;
    if (j.rc && !rawm && !short0) {
      say("pjpg: %s: stored as it is instead\n", j.name);
      j.st.Init(), j.rc = 0, st = true;
    } else if (!j.rc && !rawm && j.an > j.n + kStoredExtra)
      st = true;
    const u64 t1 = now_ms();
    if (check && !st && !j.rc && !short0 && !check_run(j, beside) && !(beside && mem_short_)) {
      if (check == 2) {
        say("pjpg: %s: the archive does not decompress to the input\n", j.name);
        __atomic_store_n(&differs, true, __ATOMIC_RELAXED);
      } else if (rawm) {
        say("pjpg: %s: the archive does not decompress to the input: nothing written\n", j.name);
        j.rc = 1;
      } else {
        say("pjpg: %s: the archive does not decompress to the input: stored as it is instead\n", j.name);
        j.st.Init(), st = true;
      }
    }
    j.tc = t1 - t0, j.td = now_ms() - t1;
    if (st) {  // (its bytes left in the input: Job::sref)
      j.an = j.n + kStoredExtra, j.sref = true;
      Crc32 c;
      c.Init();
      j.crc = 0;
      whole->each(j.base, j.n, [&](const u8* p, size_t k) { j.crc = c.upd(j.crc, p, k); });
      const u8 h[10] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelStored, (u8)j.crc, (u8)(j.crc >> 8), (u8)(j.crc >> 16), (u8)(j.crc >> 24)};
      memcpy(j.sh, h, 10);
      __atomic_store_n(&j.pvn, ~(u64)0, __ATOMIC_RELEASE);
      j.pg.at(j.n, j.n + kStoredExtra, j.n);
    }
  }
  // (check) whether j's archive gives its input back: decompressed, what it
  // takes of earlier segments' output the input's
  bool check_run(Job& j, bool beside) {
    OutPlace vp;
    vp.Init(nullptr, whole);
    RunOut vo;
    vo.Init(&vp, j.base, j.n);
    RunIn rr = {nullptr, 0, j.rawn, &j.rsp};
    PjArgs y;
    y.Init();
    j.pv.Init(), __atomic_store_n(&j.pvn, Max(j.an, (u64)1), __ATOMIC_RELEASE);
    y.base = j.base, y.seg_read = whole_read, y.seg_ctx = (void*)whole, y.prog = &j.pv;
    y.raw = rawm, y.raw_get = RunIn::get, y.raw_ctx = &rr, y.raw_n = j.rawn;
    const int rc = run<Decompressor>(j.name, y, RunIn{nullptr, 0, j.an, &j.sp}, &vo, false, nullptr, beside);
    return !rc && vp.ok() && vo.n == j.n;
  }
  static int whole_read(void* ctx, u64 at, size_t n, u8* to) {
    const PjSrc& s = *(const PjSrc*)ctx;
    if (at > s.n || n > s.n - at) return 1;
    s.each(at, n, [&](const u8* p, size_t l) { memcpy(to, p, l), to += l; });
    return 0;
  }
  // (the progress line's) the i-th job's units done, of its input's bytes
  // (decompressing, its archive's), twice those with check
  static u64 done(const void* a, size_t i) {
    const Job& j = ((const Job*)a)[i];
    return j.pg.done();
  }
  static u64 done2(const void* a, size_t i) {
    const Job& j = ((const Job*)a)[i];
    const u64 d = j.pg.done(), m = __atomic_load_n(&j.pvn, __ATOMIC_ACQUIRE);
    return !~m ? 2 * d : m ? d + Min(j.n, (Min(j.pv.done(), m) << 12) / m * (j.n >> 12)) : d;
  }
  // (version 111) decompressing, the n bytes of the whole output from at on
  // into to, out of the jobs' that make them, once they have: 0, or 1 if
  // one failed or 2 if it ran short of memory beside others (PjArgs)
  static int seg_read(void* ctx, u64 at, size_t n, u8* to) {
    Pool& pl = *(Pool*)ctx;
    int r = 0;
    for (size_t i = 0; i < pl.njobs && n && !r; i++) {
      Job& j = pl.jobs[i];
      if (at >= j.base + j.want) continue;
      if (at < j.base) return 1;
      const u64 off = at - j.base;
      const size_t k = (size_t)Min<u64>(n, j.want - off);
      pl.g->lock();
      if (j.prog < off + k && !j.done) {
        pl.act--;
        if (pl.ord && !__atomic_exchange_n(&j.taken, 1, __ATOMIC_ACQ_REL)) {
          // (not yet taken: a thread of its own, else this job to be run
          // again alone, after it)
          if (pl.nex < kEx && (pl.exa[pl.nex] = {&pl, i}, pl.ex[pl.nex].start(ex_thread, &pl.exa[pl.nex], kStack, false))) {
            pl.nex++, pl.live++, pl.act++;
          } else {
            __atomic_store_n(&j.taken, 0, __ATOMIC_RELEASE);
            pl.act++;
            pl.g->unlock();
            return 2;
          }
        } else if (pl.act < pl.cap && pl.live < (pl.cap + 1) / 2 && pl.nex < kEx && __atomic_load_n(&pl.next, __ATOMIC_RELAXED) < pl.njobs &&
                   (pl.exa[pl.nex] = {&pl, ~(size_t)0}, pl.ex[pl.nex].start(ex_thread, &pl.exa[pl.nex], kStack, false)))
          pl.nex++, pl.live++, pl.act++;
        while (j.prog < off + k && !j.done) pl.g->sleep();
        pl.act++;
      }
      if (j.prog < off + k) r = j.done == 3 ? 2 : 1;
      pl.g->unlock();
      // (in the file: there, and written no more, but by a run again of
      // all of it, once no other job runs)
      if (!r && !pl.to->get(at, to, k)) r = 1;
      at += k, to += k, n -= k;
    }
    return r ? r : n ? 1 : 0;
  }
  void work() {
    for (;;) {
      if (g) {
        g->lock();
        const bool over = act > cap;
        if (over) act--;
        g->unlock();
        if (over) return;
      }
      const size_t i = __atomic_fetch_add(&next, (size_t)1, __ATOMIC_RELAXED);
      if (i >= njobs) break;
      const size_t k = ord ? ord[i] : i;
      if (ord && __atomic_exchange_n(&jobs[k].taken, 1, __ATOMIC_ACQ_REL)) {
        // (given a thread of its own; or not, where none could be made:
        // seg_read() lets it go again before it unlocks)
        if (!g) continue;
        g->lock();
        const bool gone = __atomic_exchange_n(&jobs[k].taken, 1, __ATOMIC_ACQ_REL);
        g->unlock();
        if (gone) continue;
      }
      job(jobs[k], shared);
    }
    if (g) g->lock(), act--, g->unlock();
  }
  static constexpr size_t kStack = (size_t)8 << 20;  // (as the main thread's: Makefile)
  static void* pool_thread(void* a) {
    ((Pool*)a)->work();
    return nullptr;
  }
  static void* ex_thread(void* a) {
    const Ex& e = *(const Ex*)a;
    Pool& pl = *e.pl;
    if (e.j < pl.njobs) pl.job(pl.jobs[e.j], pl.shared);
    pl.work();
    pl.g->lock(), pl.live--, pl.g->unlock();
    return nullptr;
  }
};
// the jobs that ran short of memory beside others, again, one at a time
static void pool_again(Pool& pl) {
  for (size_t i = 0; i < pl.njobs; i++)
    if (pl.jobs[i].again) {
      if (pl.verbose) say("pjpg: %s: memory ran short beside other segments: run again alone\n", pl.jobs[i].name);
      pl.job(pl.jobs[i], false);
    }
}
// Does the jobs in threads, nthr at most (this one among them); a thread
// that finds none of thr_free's left (thr.inc), or cannot be made, leaves
// its share to the others, and those that ran short of memory beside
// others are done again alone (pool_again())
static void pool_run(Pool& pl, int nthr) {
  const int nt = (int)Min((size_t)Max(nthr, 1), pl.njobs) - 1;
  pl.next = 0, pl.shared = nt > 0;
  for (size_t i = 0; i < pl.njobs; i++) pl.jobs[i].again = false, pl.jobs[i].taken = 0;
  // the largest first (by its input's length compressing, its archive's
  // decompressing), where there are more jobs than threads: the last to
  // end then a short one
  size_t* ord = nullptr;
  if (nt > 0 && pl.njobs > (size_t)nt + 1 && pl.njobs < ((size_t)1 << 24)) {
    u64* key = (u64*)mem_alloc(pl.njobs * sizeof(u64));
    const u64 top = ((u64)1 << 40) - 1;
    // (but, compressing more than may be held of the archives that wait to
    // be written, only the last 2 a thread so: those before in order)
    size_t fix = 0;
    u64 sum = 0;
    for (size_t i = 0; i < pl.njobs; i++) sum += pl.jobs[i].n;
    if (!pl.dec && !pl.scan && sum > kHold && pl.njobs > 2 * ((size_t)nt + 1)) fix = pl.njobs - 2 * ((size_t)nt + 1);
    for (size_t i = 0; i < pl.njobs; i++) key[i] = (i < fix ? 0 : top - Min<u64>(pl.jobs[i].n, top - 1)) << 24 | i;
    j_sort64(key, pl.njobs);
    ord = (size_t*)mem_alloc(pl.njobs * sizeof(size_t));
    for (size_t i = 0; i < pl.njobs; i++) ord[i] = (size_t)(key[i] & 0xffffff);
    mem_free(key);
  }
  pl.ord = ord;
  Thread t[64];  // (thr.inc)
  pl.cap = pl.act = Min(nt, 64) + 1, pl.nex = pl.live = 0;
  int k = 0;
  for (; k < Min(nt, 64); k++)
    if (!t[k].start(Pool::pool_thread, &pl, Pool::kStack)) break;
  if (pl.g) pl.g->lock(), pl.act -= Min(nt, 64) - k, pl.cap = pl.act, pl.g->unlock();
  pl.work();
  for (int i = 0; i < k; i++) t[i].join();
  // (those made for jobs after one that waited: those may make more, each
  // after the ones before it)
  for (int i = 0;; i++) {
    if (pl.g) pl.g->lock();
    const int n = pl.nex;
    if (pl.g) pl.g->unlock();
    if (i >= n) break;
    pl.ex[i].join();
  }
  pl.ord = nullptr, mem_free(ord);
  pool_again(pl);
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
// (p: a pointer, a PjAt or an ArcAt)
template <class P>
static u64 get_le(P& p, u64 at, int n) {
  u64 v = 0;
  for (int k = 0; k < n; k++) v |= (u64)p[at + (u64)k] << 8 * k;
  return v;
}
// the bytes of an archive in s from byte a of it on
struct ArcAt {
  PjAt p;
  u64 a;
  void Init(const PjSrc& s, u64 at) { p.Init(s), a = at; }
  u8 operator[](u64 i) { return p[a + i]; }
};
// whether they start as an archive of this version does
template <class P>
static bool arc_head(P& p, u64 n) {
  return n >= 6 && p[0] == kMagic[0] && p[1] == kMagic[1] && p[2] == kMagic[2] && p[3] == kMagic[3] && p[4] == kVersion;
}
// a number in 7-bit groups, the low first, the top bit of each byte set
// where another follows (kLevelDup's table); read back from p[q], before
// lim, false where it runs past lim or has more than 64 bits
static void put_vu(Buf<u8>& b, u64 v) {
  for (; v >= 128; v >>= 7) b.push_back((u8)(v | 128));
  b.push_back((u8)v);
}
template <class P>
static bool get_vu(P& p, u64& q, u64 lim, u64& v) {
  v = 0;
  for (int s = 0; s < 64; s += 7) {
    if (q >= lim) return false;
    const u8 c = p[q++];
    if (s == 63 && c > 1) return false;
    v |= (u64)(c & 127) << s;
    if (c < 128) return true;
  }
  return false;
}

// a compressing job of the input's bytes from a to b, segment i of nj
static void job_init(Job& j, u64 a, u64 b, size_t i, size_t nj, const char* fn) {
  memset((void*)&j, 0, sizeof j);
  j.base = a, j.n = b - a, j.sp.Init(nullptr, 0), j.rsp.Init(nullptr, 0);
  if (nj > 1) snprintf(j.name, sizeof j.name, "%.60s (segment %zu)", fn, i + 1);
  else snprintf(j.name, sizeof j.name, "%.90s", fn);
}
static void job_quit(Job& j) { j.refs.Quit(), j.late.Quit(), j.raw.Quit(), j.sp.Quit(), j.rsp.Quit(); }
#include "index.inc"

// (compressor only) whether two images PjCoro::ref_scan() found may be of
// one picture, as PjCoro::ref_find() might take one for the other: the same
// coefficients and steps, or thumbnails (both kRefSide pixels or more each
// way) under kRefSize apart (scene_diff(): a photograph's sizes and crops),
// b's as it is or turned back by one of the 7 transforms (tu, ty, tx: b's
// thumbnail so turned, thumb_turn()'s)
static bool seg_rel(const PjRef& a, const PjRef& b, const i32 (*tu)[256], const i64* tx, const i64* ty) {
  if (a.h == b.h) return true;
  const i64 s = Compressor::kRefSide;
  if (a.X < s || a.Y < s || b.X < s || b.Y < s) return false;
  for (int t = 0; t < 8; t++)
    if (Compressor::scene_diff(a.t, a.X, a.Y, tu[t], tx[t], ty[t]) < Compressor::kRefSize) return true;
  return false;
}
// how far thumbnail b (tu, tx, ty: turned back by each transform) is from
// a part of a's, as it is (turned where it does not fit so or is of the
// other orientation) or resized smaller, as PjCoro::ref_find() looks for
// one (kRefCropD and more: none)
static i64 seg_crop(const PjRef& a, const PjRef& b, const i32 (*tu)[256], const i64* tx, const i64* ty) {
  const i64 s = Compressor::kRefSide;
  if (a.X < s || a.Y < s || b.X < s || b.Y < s) return Compressor::kRefCropD;
  const bool c0 = tx[0] <= a.X && ty[0] <= a.Y && (b.X < b.Y) == (a.X < a.Y);
  i64 d = Compressor::kRefCropD;
  for (int t = 0; t < 8; t++) {
    if (tx[t] > a.X || ty[t] > a.Y || (t && (!(t & 1) || c0))) continue;
    i64 at[2], cs[2];
    d = Min(d, Compressor::crop_diff(tu[t], tx[t], ty[t], a.t, a.X, a.Y, at));
    if (!t) d = Min(d, Compressor::scrop_diff(tu[0], tx[0], ty[0], a.t, a.X, a.Y, at, cs));
  }
  return d;
}
// (compressor only) the cuts between two images of one picture (seg_rel(),
// seg_crop()): of the np pieces' images in order, jobs[c].refs piece c's,
// from the g[c]-th on, those of each image and an earlier one of the latest
// kFineLook, big[c] none before piece c (null: piece 0 alone): one added
// to si[k] at the first cut spanned, the one before image k, and taken from
// that after the last
static void seg_spans(const Job* jobs, size_t np, const bool* big, const size_t* g, i32* si) {
  static constexpr size_t kFineLook = 64;
  struct Im {
    const PjRef* r;
    size_t k;
  };
  Buf<Im> win;
  win.Init();
  i32 tu[8][256];
  i64 tx[8], ty[8];
  for (size_t c = 0; c < np; c++) {
    if (big && big[c]) win.clear();
    const Buf<PjRef>& rs = jobs[c].refs;
    for (size_t k = 0; k < rs.size(); k++) {
      const PjRef& b = rs[k];
      for (int t = 0; t < 8; t++) Compressor::thumb_turn(b.t, t, b.X, b.Y, tu[t], tx[t], ty[t]);
      // (and the image b is nearest a part of, if under kRefCropD: the
      // nearest alone, as any pair compared would be another photograph's
      // at times)
      size_t wc = win.size();
      i64 dc = Compressor::kRefCropD;
      for (size_t w = 0; w < win.size(); w++) {
        if (seg_rel(*win[w].r, b, tu, tx, ty)) si[win[w].k + 1]++, si[g[c] + k + 1]--;
        const i64 d = seg_crop(*win[w].r, b, tu, tx, ty);
        if (d < dc) dc = d, wc = w;
      }
      if (wc < win.size()) si[win[wc].k + 1]++, si[g[c] + k + 1]--;
      if (win.size() == kFineLook) memmove(win.data(), win.data() + 1, (kFineLook - 1) * sizeof(Im)), win.resize(kFineLook - 1);
      win.push_back(Im{&b, g[c] + k});
    }
  }
  win.Quit();
}
// (compressor only) cuts (pj_cuts()'s) with finer ones (its at kSegFine)
// between them where no two images of one picture (seg_spans(),
// in a segment of cuts' alone) are on either side
// of one, or moved to the nearest such place, so that a set of unrelated
// photographs too small for cuts at kSegMin is made in threads, each image
// after a finer cut losing only the statistics the images before it taught
// (24 photographs of 768 x 512, 2.6 MB: their archive 0.24 % longer,
// compressed and decompressed on four CPUs in 35 to 40 % of the time), while
// related images (copies of one photograph at other sizes and qualities, a
// burst), whose losses apart are much larger (to 16 %: the earlier image's
// statistics, and taking it as the kept part makes the decompressor wait,
// PjCoro::ref_av()), stay together. The pieces' images are found first
// (idx_refs(), the last piece's too); a piece whose images ran past kRefN,
// or whose scan failed, or more than 1/8 of whose bytes are neither in
// images nor 0 (text, say, that the bytes beside it would teach the byte
// model), keeps its cuts out.
// Where it looked for them, the segments' images (theirs in order, each
// segment's after the one before it's) into ext and how many of them come
// before each segment's into en (nj + 1 of them, nj the segments): the
// segments' scan then not run again
static void seg_fine(const char* fn, const PjSrc& in, const PjIndex& ix, Buf<u64>& cuts, int nthr, Buf<PjRef>& ext,
                     Buf<size_t>& en) {
  const u64 n = in.n;
  Buf<u64> fc, u;
  fc.Init(), u.Init();
  pj_cuts(ix, in, fc, kSegFine);
  // (the union of both, in order)
  for (size_t i = 0, k = 0; i < cuts.size() || k < fc.size();) {
    const u64 v = k >= fc.size() || (i < cuts.size() && cuts[i] <= fc[k]) ? cuts[i] : fc[k];
    if (i < cuts.size() && cuts[i] == v) i++;
    if (k < fc.size() && fc[k] == v) k++;
    u.push_back(v);
  }
  fc.Quit();
  if (u.size() == cuts.size()) {
    u.Quit();
    return;
  }
  const size_t np = u.size() + 1;
  Job* jobs = (Job*)mem_alloc(np * sizeof(Job));
  for (size_t i = 0; i < np; i++) job_init(jobs[i], i ? u[i - 1] : 0, i < u.size() ? u[i] : n, i, np, fn);
  idx_refs(ix, in, jobs, np, nthr, fn);
  // each finer cut kept unless spanned (sp[c] > 0: cut c, before piece c,
  // beside a piece that keeps its cuts out; si[k] > 0, summed: the cut
  // before image k, the pieces' images in order, between two related
  // images), else moved to the nearest place before an image in the pieces
  // either side of it that is not (where such cuts were dropped, 32
  // photographs each at three sizes one after the other, 6.2 MB, made two
  // segments, decompressed on four CPUs in 9.9 s, on one in 11.3)
  i32* sp = (i32*)mem_alloc((np + 2) * sizeof(i32));
  memset(sp, 0, (np + 2) * sizeof(i32));
  size_t* g = (size_t*)mem_alloc((np + 1) * sizeof(size_t));  // (piece c's first image)
  g[0] = 0;
  for (size_t c = 0; c < np; c++) g[c + 1] = g[c] + jobs[c].refs.size();
  const size_t ng = g[np];
  i32* si = (i32*)mem_alloc((ng + 2) * sizeof(i32));
  memset(si, 0, (ng + 2) * sizeof(i32));
  bool* big = (bool*)mem_alloc(np);  // (cut c, before piece c, one of cuts)
  big[0] = true;
  for (size_t c = 1, i = 0; c < np; c++) {
    while (i < cuts.size() && cuts[i] < u[c - 1]) i++;
    big[c] = i < cuts.size() && cuts[i] == u[c - 1];
  }
  seg_spans(jobs, np, big, g, si);
  for (size_t c = 0; c < np; c++) {
    const Buf<PjRef>& rs = jobs[c].refs;
    // its bytes neither in an image nor 0 (a tar's padding, say)
    const u64 pe = jobs[c].base + jobs[c].n;
    u64 ob = 0, at = jobs[c].base;
    auto other = [&](u64 e) {
      if (at >= e) return;
      in.each(at, e - at, [&](const u8* p, size_t k) {
        for (size_t i = 0; i < k; i++) ob += p[i] != 0;
      });
      at = e;
    };
    for (size_t k = 0; k < rs.size(); k++) other(Min<u64>(rs[k].at, pe)), at = Max(at, Min<u64>(rs[k].at + rs[k].len, pe));
    other(pe);
    if (jobs[c].rc || rs.size() >= Compressor::kRefN || ob * 8 > jobs[c].n) sp[c]++, sp[c + 2]--;  // (cuts c and c + 1)
  }
  PjAt pa;
  pa.Init(in);
  // (bl[k]: the cut before image k spanned; tl[k]: image k a JPEG's start
  // after every image before it ends, a place to cut)
  bool* bl = (bool*)mem_alloc(ng + 1);
  bool* tl = (bool*)mem_alloc(ng + 1);
  {
    i32 r = 0;
    u64 me = 0;
    for (size_t c = 0, k = 0; c < np; c++)
      for (size_t x = 0; x < jobs[c].refs.size(); x++, k++) {
        const PjRef& b = jobs[c].refs[x];
        r += si[k], bl[k] = r > 0;
        tl[k] = b.at >= me && b.at + 2 < n && pa[b.at] == 0xFF && pa[b.at + 1] == 0xD8;
        me = Max(me, b.at + b.len);
      }
    bl[ng] = false, tl[ng] = false;
  }
  // the cuts kept, and each segment's images
  Buf<u64> nc;
  nc.Init();
  ext.clear(), en.clear(), en.push_back(0);
  i32 run = 0;
  u64 last = 0;
  const u64 zf = pj_seg_len(n, kSegFine);
  for (size_t c = 0; c < np; c++) {
    run += sp[c];
    ext.append(jobs[c].refs.p, jobs[c].refs.size());
    if (!c || (!big[c] && run > 0)) continue;
    u64 v = u[c - 1];
    size_t vk = g[c];
    if (!big[c] && bl[g[c]]) {
      // (a moved cut no nearer than 1.5 z, z pj_cuts()'s length, to the
      // cut before it: related images' segments cost more, their kept
      // images' statistics learnt again; 96 small photographs in fours, each
      // one's at two sizes and two qualities, 1.7 MB: 747,558 bytes in one
      // segment, 763,146 in 6 (such cuts dropped), 777,845 in 12 (each
      // moved), 768,144 in 8, decompressed on four CPUs in 0.76, 0.74 and
      // 0.76 s)
      if (u[c - 1] - last < zf * 3 / 2) continue;
      const u64 e = c < u.size() ? u[c] : n;
      u64 bd = ~(u64)0;
      vk = ng + 1;
      for (size_t k = g[c - 1] + 1; k < g[c + 1]; k++) {
        if (bl[k] || !tl[k]) continue;
        const PjRef& b = k < g[c] ? jobs[c - 1].refs[k - g[c - 1]] : jobs[c].refs[k - g[c]];
        const u64 ld = pj_lead(pa, b.at);
        const u64 p = b.at - ld > last ? b.at - ld : b.at;
        if (p <= last || p >= e) continue;
        const u64 d = p > u[c - 1] ? p - u[c - 1] : u[c - 1] - p;
        if (d < bd) bd = d, v = p, vk = k;
      }
      if (vk > ng) continue;
    }
    nc.push_back(v), en.push_back(vk), last = v;
  }
  en.push_back(ext.size());
  mem_free(g), mem_free(si), mem_free(bl), mem_free(tl);
  for (size_t c = 0; c < np; c++) job_quit(jobs[c]);
  mem_free(jobs), mem_free(sp), mem_free(big), u.Quit();
  cuts.swap(nc);
  nc.Quit();
}

// how the input is compressed, and what that gave
struct Enc {
  const char* fn;  // (in messages)
  bool verbose, whole, raw;  // (whole: never in segments, -s; raw: -r)
  int nthr, check;           // (check: Pool's)
  OutArc* oa;                // (where it goes)
  Stats st;
  u64 td;        // (the time it took to check, ms)
  bool differs;  // (t: an archive that does not give its input back)
  void bad(const char* what) {  // (check: a frame)
    say("pjpg: %s: %s not put back as they were: %s\n", fn, what, check == 2 ? "MISMATCH" : raw ? "nothing written" : "stored as it is instead");
  }
};

// compressing the input whole, or in segments (kLevelSegs, coro.inc), ix the
// lists of it they are made from (freed); with -r the archive in kLevelRaw's
// frame (coro.inc). A segment's archive written as soon as those before it
// are, the tables before them filled in at the end
static int compress1(Enc& e, const PjSrc& in, PjIndex& ix) {
  Buf<u64> cuts;
  cuts.Init();
  Buf<PjRef> ext;
  Buf<size_t> en;
  ext.Init(), en.Init();
  if (!e.whole) pj_cuts(ix, in, cuts), seg_fine(e.fn, in, ix, cuts, e.nthr, ext, en);
  const size_t nj = cuts.size() + 1;
  Job* jobs = (Job*)mem_alloc(nj * sizeof(Job));
  for (size_t i = 0; i < nj; i++) job_init(jobs[i], i ? cuts[i - 1] : 0, i < cuts.size() ? cuts[i] : in.size(), i, nj, e.fn);
  cuts.Quit();
  Pool& pl = *(Pool*)mem_alloc(sizeof(Pool));
  memset((void*)&pl, 0, sizeof pl);
  pl.jobs = jobs, pl.njobs = nj, pl.verbose = e.verbose, pl.rawm = e.raw;
  pl.whole = &in, pl.fg.open();
  // (version 111) first each segment's images (but the last's: no segment
  // after it), for the segments after it to take (idx_refs()); or
  // seg_fine()'s
  if (nj > 1 && en.size()) {
    for (size_t i = 0; i < nj; i++) jobs[i].ext_n = en[i];
    pl.ext = ext.p;
  } else if (nj > 1) {
    idx_refs(ix, in, jobs, nj - 1, e.nthr, e.fn);
    for (size_t i = 0; i < nj; i++) jobs[i].ext_n = ext.size(), ext.append(jobs[i].refs.p, jobs[i].refs.size()), jobs[i].refs.Quit();
    pl.ext = ext.p;
  }
  en.Quit(), ix.drop();
  Buf<u64> sb;
  sb.Init();
  for (size_t i = 0; i < nj; i++) sb.push_back(jobs[i].base);
  sb.push_back(in.size());
  pl.segb = sb.p;
  OutArc& oa = *e.oa;
  const u64 a0 = oa.at;
  const size_t tn = (e.raw ? 22 + 8 * nj : 0) + (nj > 1 ? 10 + 16 * nj : 0);
  Buf<u8> t;  // (the tables)
  t.Init();
  pl.oa = &oa, pl.go = e.raw, pl.check = e.check;
  t.fill(tn, 0), oa.put(t.p, tn), t.clear();
  for (size_t i = 0; i < nj; i++) {
    const size_t m = (size_t)Min<u64>(jobs[i].n + jobs[i].n / 32 + ((u64)1 << 16), kPiece);
    jobs[i].pl = &pl;
    jobs[i].sp.Init(&oa.h, m, Pool::turn, &jobs[i]), jobs[i].rsp.Init(&oa.h, m, Pool::turn, &jobs[i]);
  }
  show_runs(e.check ? Pool::done2 : Pool::done, jobs, &jobs[0].pg, nj, sizeof(Job), e.check ? 2 * in.size() : in.size());
  const u64 t0 = now_ms();
  pool_run(pl, e.nthr);
  show_none();
  sb.Quit();
  ext.Quit();
  int rc = 0;
  u64 all = tn, tc = 0, td = 0;  // (the archive's length: stored whole where that is shorter)
  for (size_t i = 0; i < nj; i++) rc |= jobs[i].rc, e.st.add(jobs[i].st), all += jobs[i].an, tc += jobs[i].tc, td += jobs[i].td;
  e.td = tc + td ? (now_ms() - t0) * td / (tc + td) : 0;
  e.differs |= pl.differs;
  // (the input read twice, a frame's CRC-32 aside: the same both times?)
  if (!rc && ix.has_crc) {
    CrcJoin cj;
    cj.Init();
    u32 v = 0;
    u64 left = in.size();
    // (a CRC-32's share: its register's bits at the end, but for those that
    // came of the ones it began with)
    for (size_t i = 0; i < nj; i++) left -= jobs[i].n, v ^= cj.shift(~jobs[i].crc ^ cj.shift(~(u32)0, jobs[i].n), left);
    if (cj.whole(v, in.size()) != ix.crc) {
      say("pjpg: %s: it changed while it was read\n", e.fn);
      rc = 1;
    }
  }
  const bool sto = !e.raw && all > in.size() + kStoredExtra;
  if (!rc && !sto) {
    pl.go = true, pl.flush(nullptr);
    if (e.raw) {  // (-r) RAW's length, CRC-32 and shares
      u64 tot = 0;
      for (size_t i = 0; i < nj; i++) tot += jobs[i].rawn;
      const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelRaw};
      t.append(head, 6);
      put_le(t, tot, 8), put_le(t, oa.rcrc, 4), put_le(t, nj, 4);
      for (size_t i = 0; i < nj; i++) put_le(t, jobs[i].rawn, 8);
    }
    if (nj > 1) {
      const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelSegs};
      t.append(head, 6);
      put_le(t, nj, 4);
      for (size_t i = 0; i < nj; i++) put_le(t, jobs[i].n, 8), put_le(t, jobs[i].an, 8);
    }
    if (oa.f && t.size()) oa.f->put(a0, t.p, t.size());
  } else if (!rc)
    oa.store(in, a0);
  for (size_t i = 0; i < nj; i++) job_quit(jobs[i]);
  t.Quit(), pl.fg.close();
  mem_free(&pl), mem_free(jobs);
  return rc;
}

// A frame about the archive of a changed input, compressing: its head hd
// written to the output before the archive is made (its place there the
// result); all of it stored instead where that is shorter, or where it does
// not give the input back (ok false: check) (never with -r)
static u64 frame_at(Enc& e, const Buf<u8>& hd) {
  const u64 a = e.oa->at;
  e.oa->put(hd.p, hd.size());
  return a;
}
static int frame_end(Enc& e, const PjSrc& in, u64 a, bool ok, const char* what) {
  if (!ok) {
    e.bad(what);
    if (e.check == 2) e.differs = true;
    else if (e.raw) return 1;
  }
  if (!e.raw && (e.oa->at - a > in.size() + kStoredExtra || (!ok && e.check != 2))) e.oa->store(in, a);
  return 0;
}
// such a head: the level, the number a, in's length and its CRC-32 (the
// index's, where it has it)
static void frame_head(Buf<u8>& hd, u8 level, u64 a, const PjSrc& in, const PjIndex& ix) {
  const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, level};
  hd.append(head, 6);
  put_vu(hd, a), put_vu(hd, in.size()), put_le(hd, ix.has_crc ? ix.crc : crc_par(in), 4);
}

// kLevelDup's table (version 104), as it is decompressed: the copies (at:
// the gap before, from: the distance back), the whole output's length and
// CRC-32; where the gaps are (OutPlace's r and o: the gap before each copy,
// the bytes after the last), and the length of them all
struct Dup {
  Buf<PjCopy> cp;
  Buf<u64> r, o;
  u64 want, rest;
  u32 crc;
  CrcJoin cj;
  void Quit() { cp.Quit(), r.Quit(), o.Quit(); }
  // read from p, n bytes to its end, its first six passed over; q: where it
  // ends. What is wrong with it, null if nothing is
  template <class P>
  const char* get(P& p, u64 n, u64& q) {
    cp.Init(), r.Init(), o.Init(), cj.Init(), want = rest = 0;
    u64 m = 0;
    q = 6;
    bool ok = get_vu(p, q, n, m) && get_vu(p, q, n, want) && q + 4 <= n && m >= 1 && m <= (n - q - 4) / 3;
    if (ok) crc = (u32)get_le(p, q, 4), q += 4, cp.reserve((size_t)m), r.reserve((size_t)m + 2), o.reserve((size_t)m + 1);
    for (u64 i = 0; ok && i < m; i++) {
      PjCopy c;
      ok = get_vu(p, q, n, c.at) && get_vu(p, q, n, c.len) && get_vu(p, q, n, c.from);
      cp.push_back(c);
    }
    if (!ok) return "a table of copies that does not fit the archive";
    u64 at = 0;
    for (const PjCopy& c : cp) {
      r.push_back(rest), o.push_back(at);
      if (c.at > want - at || c.len < 1 || c.len > want - at - c.at) return "copies that do not fit the rest of the input";
      rest += c.at, at += c.at;
      if (c.from < 1 || c.from > at) return "a copy of bytes before the output's start";
      at += c.len;
    }
    r.push_back(rest), o.push_back(at), rest += want - at, r.push_back(rest);
    return nullptr;
  }
  // the place of the rest's bytes in to
  void place(OutPlace& pl, const OutPlace& to) {
    pl.Init(to.f, to.cmp), pl.r = r.p, pl.o = o.p, pl.m = o.size(), pl.cj = &cj, pl.want = want;
    pl.sparse(true);  // (the copies' places after the rest's)
  }
  // once the rest is in pl: the copies, in order, each read from there
  const char* copies(OutPlace& pl) {
    if (pl.n != rest) return "copies that do not fit the rest of the input";
    const char* bad = nullptr;
    const size_t kLen = (size_t)4 << 20;
    u8* b = (u8*)mem_alloc(kLen);
    for (size_t i = 0; !bad && i < cp.size(); i++) {
      const u64 len = cp[i].len, d = cp[i].from, a = o[i + 1] - len;
      // (in steps of the distance at most: an overlap repeats what is
      // there; a short distance's bytes repeated in b)
      const size_t s = d < kLen ? (size_t)(kLen / d * d) : kLen;
      for (u64 k = 0; k < len;) {
        const size_t l = (size_t)Min<u64>(len - k, s);
        if (d >= s) {
          if (!pl.get_at(a + k - d, b, l)) bad = "a copy's bytes cannot be read back";
        } else if (!k) {
          const size_t h = (size_t)Min<u64>(d, len);
          if (!pl.get_at(a - d, b, h)) bad = "a copy's bytes cannot be read back";
          for (size_t q = h; q < l;) {
            const size_t w = Min(q, l - q);
            memcpy(b + q, b, w), q += w;
          }
        }
        if (bad) break;
        pl.put_at(a + k, b, l), pl.v ^= cj.part(b, l, want - a - k - l), k += l;
      }
    }
    mem_free(b);
    if (!bad && cj.whole(pl.v, want) != crc) bad = "the output's CRC-32 is not the input's";
    return bad;
  }
};

// compressing: the input's long repeats as copies (version 104, ix's cp),
// in kLevelDup's frame (coro.inc) before the archive of the rest, which
// compress1() makes
static int compress_dup(Enc& e, const PjSrc& in, PjIndex& ix) {
  const Buf<PjCopy>& cp = ix.cp;
  Buf<u8> hd;
  hd.Init();
  u64 at = 0, nc = 0;
  for (const PjCopy& c : cp) nc += c.len;
  frame_head(hd, kLevelDup, cp.size(), in, ix);
  for (const PjCopy& c : cp) put_vu(hd, c.at - at), put_vu(hd, c.len), put_vu(hd, c.at - c.from), at = c.at + c.len;
  const u64 a0 = frame_at(e, hd);
  ix.has_crc = false;  // (the whole input's, not the rest's)
  int rc = compress1(e, ix.rest, ix);
  if (!rc) {
    if (e.verbose) say("  copies: %zu of %" PRIu64 " bytes (version 104's long repeats)\n", cp.size(), nc);
    bool ok = true;
    if (e.check) {
      Dup d;
      OutPlace to, pl;
      u64 q;
      to.Init(nullptr, &in), hd.append(cp.size(), 0);
      ok = !d.get(hd.p, hd.size() + 4, q) && q == hd.size() - cp.size() && d.want == in.size();
      if (ok) d.place(pl, to), put_par(pl, ix.rest), ok = !d.copies(pl) && pl.ok();
      d.Quit();
    }
    rc = frame_end(e, in, a0, ok, "copies");
  }
  hd.Quit();
  return rc;
}

// (version 115) the table of SQLite databases' chains (kLevelSql's,
// coro.inc) into t; read back from the n bytes at p (for an input of want
// bytes), checked as pj_sql_back() needs: false where it is not one
static void sql_table(const Buf<PjSqlDb>& db, const Buf<PjChain>& ch, const Buf<u32>& pg, Buf<u8>& t) {
  put_vu(t, db.size());
  u64 end = 0;
  for (const PjSqlDb& d : db) {
    int lg = 0;
    while ((512u << lg) < d.ps) lg++;
    put_vu(t, d.base - end), put_vu(t, (u64)lg), put_vu(t, d.ps - d.us), put_vu(t, d.np), put_vu(t, d.c1 - d.c0);
    u64 at = d.base, nx = 2;
    for (size_t c = d.c0; c < d.c1; c++) {
      const PjChain& e = ch[c];
      put_vu(t, c == d.c0 ? e.at - d.base : e.at - at - 4), put_vu(t, e.len - 1), at = e.at;
      for (size_t j = 0; j < e.n;) {
        const u64 a = pg[e.k + j];
        size_t l = 1;
        while (j + l < e.n && pg[e.k + j + l] == a + l) l++;
        put_vu(t, a >= nx ? 2 * (a - nx) : 2 * (nx - a) - 1), put_vu(t, l - 1);
        nx = a + l, j += l;
      }
    }
    end = d.base + d.np * d.ps;
  }
}
template <class P>
static bool sql_untable(P& p, u64 n, u64 want, Buf<PjSqlDb>& db, Buf<PjChain>& ch, Buf<u32>& pg) {
  u64 q = 0;
  u64 nd;
  if (!get_vu(p, q, n, nd) || nd < 1 || nd > n) return false;
  Buf<u8> own;  // (by page: a chain's)
  own.Init();
  u64 end = 0;
  bool ok = true;
  for (u64 i = 0; ok && i < nd; i++) {
    u64 gap, lg, rs, np, nc;
    ok = get_vu(p, q, n, gap) && get_vu(p, q, n, lg) && get_vu(p, q, n, rs) && get_vu(p, q, n, np) &&
         get_vu(p, q, n, nc) && gap <= want - end && lg <= 7 && rs <= (512u << lg) - 480 && np >= 2 &&
         np <= 0xFFFFFFFFu && np <= (want - end - gap) / (512u << lg) && nc >= 1 && nc <= n - q;
    if (!ok) break;
    const u32 ps = 512u << lg, us = ps - (u32)rs;
    const u64 base = end + gap, lim = base + np * ps;
    own.clear(), own.resize((size_t)np + 1);
    const size_t c0 = ch.size();
    u64 at = base, nx = 2;
    for (u64 c = 0; ok && c < nc; c++) {
      u64 da, l1;
      const u64 from = c == 0 ? base : at + 4;
      ok = get_vu(p, q, n, da) && get_vu(p, q, n, l1) && da < lim - from && l1 < (u64)(us - 4) * np;
      if (!ok) break;
      const u64 a = from + da, len = l1 + 1, m = (len + us - 5) / (us - 4);
      ok = (a - base) % ps + 4 <= us;
      ch.push_back(PjChain{a, len, pg.size(), (size_t)m});
      for (u64 j = 0; ok && j < m;) {
        u64 dv, r1;
        ok = get_vu(p, q, n, dv) && get_vu(p, q, n, r1) && r1 < m - j && (dv & 1 ? (dv + 1) / 2 <= nx : dv / 2 <= np);
        if (!ok) break;
        const u64 s = dv & 1 ? nx - (dv + 1) / 2 : nx + dv / 2;
        ok = s >= 2 && s <= np && r1 <= np - s;
        for (u64 k = 0; ok && k <= r1; k++) {
          const size_t z = (size_t)(s + k);
          ok = !own[z], own[z] = 1, pg.push_back((u32)z);
        }
        nx = s + r1 + 1, j += r1 + 1;
      }
      at = a;
    }
    // (each chain's place on a page that is none's)
    for (size_t c = c0; ok && c < ch.size(); c++) ok = !own[(size_t)((ch[c].at - base) / ps + 1)];
    if (ok) db.push_back(PjSqlDb{base, np, ps, us, c0, ch.size()});
    end = lim;
  }
  own.Quit();
  return ok && q == n;
}

// The input (want bytes, its CRC-32 crc) made from rest, whose last tl bytes
// are the table, into to (pj_sql_back()): false where they do not make one
// (why)
static bool sql_put(const PjSrc& rest, u64 tl, u64 want, u32 crc, OutPlace& to, const char*& why) {
  why = "SQLite databases' chains that do not fit the input";
  // (the input's length at most the rest's and 4 bytes of each page of a
  // chain, all but its last holding 476 bytes at least, and 8 of each chain,
  // 4 bytes of the table at least)
  if (tl > rest.size()) return false;
  const u64 m = rest.size() - tl;
  if (want > m + m / 64 + 2 * tl + 64) return false;
  Buf<PjSqlDb> db;
  Buf<PjChain> ch;
  Buf<u32> pg;
  ArcAt t;
  OutSeq out;
  db.Init(), ch.Init(), pg.Init(), t.Init(rest, m), out.Init(to);
  bool ok = sql_untable(t, tl, want, db, ch, pg) && pj_sql_back(rest, m, want, db, ch, pg, out);
  out.flush();
  if (ok && out.crc != crc) why = "the output's CRC-32 is not the input's", ok = false;
  out.Quit(), db.Quit(), ch.Quit(), pg.Quit();
  return ok;
}

static int compress(Enc& e, const PjSrc& in, int lv = 0);

// compressing: SQLite databases' chains (version 115, ix's ch), in
// kLevelSql's frame (coro.inc) before the archive of the input with their
// bytes after their cells' (pj_sql_rest()) and the table after it, which
// compress() makes, for the copies in it
static int compress_sql(Enc& e, const PjSrc& in, const PjIndex& ix) {
  const Buf<PjSqlDb>& db = ix.db;
  const Buf<PjChain>& ch = ix.ch;
  const Buf<u32>& pg = ix.pg;
  PjSrc rest;
  Buf<u8> tab, hd;
  rest.Init(), tab.Init(), hd.Init();
  pj_sql_rest(in, db, ch, pg, rest);
  sql_table(db, ch, pg, tab);
  rest.add(tab.p, tab.size());
  frame_head(hd, kLevelSql, tab.size(), in, ix);
  const u64 a0 = frame_at(e, hd);
  int rc = compress(e, rest, 2);
  if (!rc) {
    if (e.verbose)
      say("  SQLite: %zu chains of %zu pages in %zu databases put after their cells (a table of %zu bytes)\n",
          ch.size(), pg.size(), db.size(), tab.size());
    bool ok = true;
    if (e.check) {
      OutPlace to;
      const char* why;
      to.Init(nullptr, &in);
      ok = sql_put(rest, tab.size(), in.size(), (u32)get_le(hd.p, hd.size() - 4, 4), to, why) && to.ok();
    }
    rc = frame_end(e, in, a0, ok, "SQLite databases' chains");
  }
  rest.Quit(), tab.Quit(), hd.Quit();
  return rc;
}

// (version 116) the table of Ogg pages' headers taken out (kLevelOgg's,
// coro.inc) of the input p into t; and the input (want bytes) made from
// rest's first m bytes and the table, those after them, into out: false
// where they do not make one
template <class P>
static void ogg_table(P p, const Buf<PjOggRun>& run, const Buf<u64>& hd, Buf<u8>& t) {
  put_vu(t, run.size());
  u64 end = 0;
  u8 b[27 + 255];
  for (const PjOggRun& r : run) {
    put_vu(t, r.at - end), put_vu(t, r.n - 1);
    for (size_t i = r.k; i < r.k + r.n; i++) {
      const u8* h = pj_span(p, hd[i], 27 + (u64)p[hd[i] + 26], b);
      const u64 gp = get_le(h, 6, 8);
      const size_t ns = h[26];
      size_t f = 0, bl = 0;
      while (f < ns && h[27 + f] == 255) f++;
      put_vu(t, (u64)(h[5] >> 1) << 1 | (gp != ~(u64)0));
      if (gp != ~(u64)0) put_le(t, gp, 8);
      put_vu(t, ns), put_vu(t, f), t.append(h + 27 + f, ns - f);
      for (size_t k = 0; k < ns; k++) bl += h[27 + k];
      end = hd[i] + 27 + ns + bl;
    }
  }
}
static bool ogg_back(const PjSrc& rest, u64 m, u64 want, OutSeq& out) {
  u64 q = 0, r = 0, nr;
  const u64 tl = rest.size() - m;
  ArcAt t;
  PjAt p;
  t.Init(rest, m), p.Init(rest);
  if (!get_vu(t, q, tl, nr) || nr < 1 || nr > tl) return false;
  PjOggCrc cr;
  cr.Init();
  u8 h[27 + 255];
  for (u64 i = 0; i < nr; i++) {
    u64 gap, k1;
    if (!get_vu(t, q, tl, gap) || !get_vu(t, q, tl, k1) || k1 >= tl - q || gap > m - r) return false;
    // (the page before the first header, as it is in rest)
    out.put(rest, r, gap), r += gap;
    u64 hl, bl;
    if (!pj_ogg_page(p, m, r, hl, bl)) return false;
    const u32 ser = (u32)get_le(p, r + 14, 4);
    u32 seq = (u32)get_le(p, r + 18, 4);
    out.put(rest, r, hl + bl), r += hl + bl;
    for (u64 k = 0; k <= k1; k++) {
      u64 f, gp = ~(u64)0, ns, f2;
      if (!get_vu(t, q, tl, f) || f > 255 || ((f & 1) && tl - q < 8)) return false;
      if (f & 1) gp = get_le(t, q, 8), q += 8;
      if (!get_vu(t, q, tl, ns) || ns > 255 || !get_vu(t, q, tl, f2) || f2 > ns || ns - f2 > tl - q) return false;
      seq++;
      memcpy(h, "OggS", 4), h[4] = 0, h[5] = (u8)(f | 1);
      for (int b = 0; b < 4; b++) h[14 + b] = (u8)(ser >> 8 * b), h[18 + b] = (u8)(seq >> 8 * b), h[22 + b] = 0;
      for (int b = 0; b < 8; b++) h[6 + b] = (u8)(gp >> 8 * b);
      h[26] = (u8)ns;
      memset(h + 27, 255, (size_t)f2);
      for (u64 b = f2; b < ns; b++) h[27 + b] = t[q++];
      bl = 0;
      for (size_t b = 0; b < ns; b++) bl += h[27 + b];
      if (bl > m - r) return false;
      u32 c = cr.upd(0, h, 27 + (size_t)ns);
      rest.each(r, bl, [&](const u8* x, size_t l) { c = cr.upd(c, x, l); });
      for (int b = 0; b < 4; b++) h[22 + b] = (u8)(c >> 8 * b);
      out.put(h, 27 + (size_t)ns), out.put(rest, r, bl), r += bl;
      if (out.size() > want) return false;
    }
  }
  out.put(rest, r, m - r);
  return q == tl && out.size() == want;
}
// (as sql_put())
static bool ogg_put(const PjSrc& rest, u64 tl, u64 want, u32 crc, OutPlace& to, const char*& why) {
  why = "Ogg pages' headers that do not fit the input";
  // (the input's length at most the rest's and 282 bytes for each header,
  // each taking 3 bytes of the table at least)
  if (tl > rest.size() || want > rest.size() - tl + 94 * tl) return false;
  OutSeq out;
  out.Init(to);
  bool ok = ogg_back(rest, rest.size() - tl, want, out);
  out.flush();
  if (ok && out.crc != crc) why = "the output's CRC-32 is not the input's", ok = false;
  out.Quit();
  return ok;
}

// compressing: Ogg pages' headers inside packets that hold a JPEG image
// (version 116, ix's hd), in kLevelOgg's frame (coro.inc) before the archive
// of the input less them (pj_ogg_rest()) and the table after it, which
// compress() makes, for the SQLite chains and the copies in it
static int compress_ogg(Enc& e, const PjSrc& in, const PjIndex& ix) {
  const Buf<PjOggRun>& run = ix.run;
  const Buf<u64>& pg = ix.hd;
  PjSrc rest;
  Buf<u8> tab, hd;
  rest.Init(), tab.Init(), hd.Init();
  pj_ogg_rest(in, pg, rest);
  pj_on(in, [&](auto p, u64) { ogg_table(p, run, pg, tab); });
  rest.add(tab.p, tab.size());
  frame_head(hd, kLevelOgg, tab.size(), in, ix);
  const u64 a0 = frame_at(e, hd);
  int rc = compress(e, rest, 1);
  if (!rc) {
    if (e.verbose)
      say("  Ogg: %zu pages' headers in %zu runs taken out of packets holding a JPEG (a table of %zu bytes)\n",
          pg.size(), run.size(), tab.size());
    bool ok = true;
    if (e.check) {
      OutPlace to;
      const char* why;
      to.Init(nullptr, &in);
      ok = ogg_put(rest, tab.size(), in.size(), (u32)get_le(hd.p, hd.size() - 4, 4), to, why) && to.ok();
    }
    rc = frame_end(e, in, a0, ok, "Ogg pages' headers");
  }
  rest.Quit(), tab.Quit(), hd.Quit();
  return rc;
}

// compressing: the input's index (index.inc), and by what it found (lv:
// what is looked for, PjWalk) the frame it takes, or none
static int compress(Enc& e, const PjSrc& in, int lv) {
  PjIndex ix;
  index_of(ix, in, lv, e.whole, e.nthr, e.fn);
  int rc;
  if (ix.run.size()) rc = compress_ogg(e, in, ix);
  else if (ix.ch.size()) rc = compress_sql(e, in, ix);
  else if (ix.cp.size()) rc = compress_dup(e, in, ix);
  else rc = compress1(e, in, ix);
  ix.Quit();
  return rc;
}

// how an archive is decompressed, and what that gave
struct Dec {
  const char* fn;  // (in messages)
  bool verbose;
  int nthr;
  const PjSrc* raw;   // (-r) RAW's bytes; null: none given
  const char* rawfn;  // (in messages)
  const char* by;     // (where files of no name are made: tmp_make())
  Stats st;
  int bad(const char* what) {
    say("pjpg: %s: corrupt stream: %s\n", fn, what);
    return 1;
  }
};

// Decompressing: the archive in s from byte at of it on to its end, its
// output into to (outf.inc); 0, or 1 after an error (said).
// decompress1(): segmented or not; with -r, the lengths of the runs' shares
// of RAW in sh
static int decompress1(Dec& d, const PjSrc& s, u64 at, OutPlace& to, const Buf<u64>* sh) {
  const u64 n = s.n - at;
  ArcAt p;
  p.Init(s, at);
  if (!arc_head(p, n) || p[5] != kLevelSegs) {
    if (!sh && Pool::stored(s, at, n)) {
      PjSrc in;
      in.Init(), in.add(s, at + 6, n - 10);
      const u32 v = put_par(to, in);
      in.Quit();
      return v == (u32)get_le(p, n - 4, 4) ? 0 : d.bad("CRC mismatch");
    }
    if (sh && sh->size() != 1) {
      say("pjpg: %s: corrupt stream: %zu shares of RAW for one archive\n", d.fn, sh->size());
      return 1;
    }
    PjProg pg;
    pg.Init();
    RunIn rr = {d.raw, 0, sh ? (*sh)[0] : 0, nullptr};
    PjArgs x;
    x.Init();
    x.prog = &pg, x.raw = sh != nullptr, x.raw_get = RunIn::get, x.raw_ctx = &rr, x.raw_n = rr.n;
    RunOut ro;
    ro.Init(&to, 0, ~(u64)0);
    show_runs(show_one, &pg, &pg, 1, 0, n);
    const int rc = run<Decompressor>(d.fn, x, RunIn{&s, at, n, nullptr}, &ro, d.verbose, &d.st, false);
    show_none();
    to.n = ro.n, to.v ^= ro.v;
    return rc;
  }
  // the table: each segment's input and archive lengths
  if (n < 10) {
    say("pjpg: %s: the compressed stream is cut short\n", d.fn);
    return 1;
  }
  const u64 nj = get_le(p, 6, 4);
  if (nj < 2 || nj > (n - 10) / 16 || (sh && nj != sh->size())) {
    say("pjpg: %s: corrupt stream: a table of %" PRIu64 " segments\n", d.fn, nj);
    return 1;
  }
  Job* jobs = (Job*)mem_alloc((size_t)nj * sizeof(Job));
  u64 a = 10 + 16 * nj, total = 0, ra = 0;
  int rc = 0;
  for (size_t i = 0; i < nj; i++) {
    Job& j = jobs[i];
    const u64 w = get_le(p, 10 + 16 * (u64)i, 8), l = get_le(p, 18 + 16 * (u64)i, 8);
    rc |= l > n - a || w > ((u64)1 << 56) - total;
    if (rc) break;
    job_init(j, total, total, i, (size_t)nj, d.fn);
    j.a = at + a, j.n = l, j.want = w, a += l, total += w;
    // (the shares' sum RAW's length: decompress2())
    if (sh) j.ra = ra, j.rn = (*sh)[i], ra += j.rn;
  }
  if (rc || a != n) {
    mem_free(jobs);
    return d.bad("a table of segments that does not fit the archive");
  }
  show_size(total);
  Pool pl;
  memset((void*)&pl, 0, sizeof pl);
  pl.jobs = jobs, pl.njobs = (size_t)nj, pl.dec = true, pl.verbose = d.verbose, pl.rawm = sh != nullptr;
  pl.arc = &s, pl.raw = d.raw, pl.to = &to;
  to.sparse(true);  // (the segments end in any order)
  Gate g;  // (version 111: a segment's earlier images in the segments before it, Pool::seg_read())
  g.open();
  pl.g = &g;
  show_runs(Pool::done, jobs, &jobs[0].pg, (size_t)nj, sizeof(Job), n - 10 - 16 * nj);
  pool_run(pl, d.nthr);
  show_none();
  g.close();
  for (size_t i = 0; i < nj; i++) {
    rc |= jobs[i].rc, d.st.add(jobs[i].st);
    to.n += jobs[i].ro.n, to.v ^= jobs[i].ro.v;
    job_quit(jobs[i]);
  }
  mem_free(jobs);
  return rc;
}

// decompress2(): in kLevelRaw's frame (-r), RAW's bytes those it says
// (coro.inc), checked before
static int decompress2(Dec& d, const PjSrc& s, u64 at, OutPlace& to) {
  const u64 n = s.n - at;
  ArcAt p;
  p.Init(s, at);
  const bool pj = arc_head(p, n);
  if (!pj || p[5] != kLevelRaw) {
    if (pj && d.raw) {
      say("pjpg: %s: an archive made without -r: it takes no RAW file\n", d.fn);
      return 1;
    }
    return decompress1(d, s, at, to, nullptr);
  }
  if (!d.raw) {
    say("pjpg: %s: an archive made with -r: name its RAW file (pjpg d -r RAW IN OUT)\n", d.fn);
    return 1;
  }
  d.st.rawm = true;
  if (n < 22) {
    say("pjpg: %s: the compressed stream is cut short\n", d.fn);
    return 1;
  }
  const u64 tot = get_le(p, 6, 8), crc = get_le(p, 14, 4), m = get_le(p, 18, 4);
  u64 sum = 0;
  bool ok = m >= 1 && m <= (n - 22) / 8;
  Buf<u64> sh;
  sh.Init();
  for (u64 i = 0; ok && i < m; i++) {
    const u64 x = get_le(p, 22 + 8 * i, 8);
    ok = x <= tot - sum, sum += x, sh.push_back(x);
  }
  int rc = 1;
  if (!ok || sum != tot)
    d.bad("RAW's shares do not add up to its length");
  else if (d.raw->n != tot)
    say("pjpg: %s: %" PRIu64 " bytes, where %s says its RAW file has %" PRIu64 "\n", d.rawfn, d.raw->n, d.fn, tot);
  else if (crc_par(*d.raw) != (u32)crc)
    say("pjpg: %s: not the RAW file of %s (its CRC-32 differs)\n", d.rawfn, d.fn);
  else
    rc = decompress1(d, s, at + 22 + 8 * m, to, &sh);
  sh.Quit();
  return rc;
}

// decompress_dup(): in kLevelDup's frame (version 104), the output of the
// archive after its table each piece to its place, then the copies put in
// between
static int decompress_dup(Dec& d, const PjSrc& s, u64 at, OutPlace& to) {
  ArcAt p;
  p.Init(s, at);
  if (!arc_head(p, s.n - at) || p[5] != kLevelDup) return decompress2(d, s, at, to);
  Dup t;
  u64 q;
  int rc = 0;
  const char* bad = t.get(p, s.n - at, q);
  if (!bad) {
    show_size(t.want);
    OutPlace pl;
    t.place(pl, to);
    rc = decompress2(d, s, at + q, pl);
    if (!rc) bad = t.copies(pl);
    to.n = t.want;
  }
  t.Quit();
  return bad ? d.bad(bad) : rc;
}

// decompress_sql(): in kLevelSql's frame (version 115), and decompress():
// in kLevelOgg's (version 116): the archive after its lengths decompressed
// into a file of no name, and the input made from that and the table at its
// end (sql_put(), ogg_put())
template <class In, class Put>
static int decompress_rest(Dec& d, const PjSrc& s, u64 at, OutPlace& to, const char* none, In in, Put put) {
  ArcAt p;
  p.Init(s, at);
  const u64 n = s.n - at;
  u64 q = 6, tl = 0, want = 0;
  if (!get_vu(p, q, n, tl) || !get_vu(p, q, n, want) || q + 4 > n || tl < 1) return d.bad(none);
  const u32 crc = (u32)get_le(p, q, 4);
  show_size(want);
  OutFile f;
  if (!f.make_tmp("a temporary file", d.by)) {
    say("pjpg: %s: no temporary file can be made for it\n", d.fn);
    return 1;
  }
  OutPlace rt;
  rt.Init(&f);
  if (in(d, s, at + q + 4, rt)) {
    f.f.shut();
    return 1;
  }
  InFile rest;
  rest.Init(f.fn);
  if (!rest.from(f.f, rt.n)) in_die(f.fn);
  const char* why = nullptr;
  const bool ok = put(rest.s, tl, want, crc, to, why);
  rest.Quit();
  return ok ? 0 : d.bad(why);
}
static int decompress_sql(Dec& d, const PjSrc& s, u64 at, OutPlace& to) {
  ArcAt p;
  p.Init(s, at);
  if (!arc_head(p, s.n - at) || p[5] != kLevelSql) return decompress_dup(d, s, at, to);
  return decompress_rest(d, s, at, to, "a frame of SQLite databases that does not fit the archive", decompress_dup, sql_put);
}
static int decompress(Dec& d, const PjSrc& s, u64 at, OutPlace& to) {
  ArcAt p;
  p.Init(s, at);
  if (!arc_head(p, s.n - at) || p[5] != kLevelOgg) return decompress_sql(d, s, at, to);
  return decompress_rest(d, s, at, to, "a frame of Ogg pages' headers that does not fit the archive", decompress_sql, ogg_put);
}

// (d) An archive after other bytes: a preview image put before it (cat,
// copy /b), which an image viewer shows, ignoring the bytes after its end,
// while pjpg d finds the archive, as an archive's own reader finds one after
// a self-extractor's code. A frame's table (Ogg's 0, SQLite's 1, copies' 2,
// RAW's 3, segments' 4) at p, n bytes to the input's end, its first four
// bytes not looked at: its kind, the place in in where the archive inside
// it begins (a segmented one's first segment) and in len its length; -1
// where no frame's table begins at p, its numbers do not fit the input or
// in would be past stop (the table read no further). With anyv its version
// byte not looked at either
static int arc_frame(ArcAt p, u64 n, u64 stop, bool anyv, u64& in, u64& len) {
  if (n < 6 || (!anyv && p[4] != kVersion)) return -1;
  const u8 l = p[5];
  u64 q = 6;
  if (l == kLevelOgg || l == kLevelSql || l == kLevelDup) {
    u64 a = 0, b = 0;  // (the table's length, or the copies; the input's length)
    if (!get_vu(p, q, n, a) || !get_vu(p, q, n, b) || q + 4 > n || a < 1) return -1;
    q += 4;
    if (l == kLevelDup) {
      if (a > (n - q) / 3) return -1;
      for (u64 i = 0, x = 0; i < 3 * a; i++)
        if (q > stop || !get_vu(p, q, n, x)) return -1;
    }
    if (q > stop) return -1;
    in = q, len = n - q;
    return l == kLevelOgg ? 0 : l == kLevelSql ? 1 : 2;
  }
  if (l == kLevelRaw) {
    if (n < 22) return -1;
    const u64 tot = get_le(p, 6, 8), m = get_le(p, 18, 4);
    if (m < 1 || m > (n - 22) / 8 || 22 + 8 * m > stop) return -1;
    u64 sum = 0;
    for (u64 i = 0; i < m; i++) {
      const u64 x = get_le(p, 22 + 8 * i, 8);
      if (x > tot - sum) return -1;
      sum += x;
    }
    if (sum != tot) return -1;
    in = 22 + 8 * m, len = n - in;
    return 3;
  }
  if (l == kLevelSegs) {
    if (n < 10) return -1;
    const u64 nj = get_le(p, 6, 4);
    if (nj < 2 || nj > (n - 10) / 16 || 10 + 16 * nj > stop) return -1;
    u64 at = 10 + 16 * nj;
    in = at, len = 0;
    for (u64 i = 0; i < nj; i++) {
      const u64 x = get_le(p, 18 + 16 * i, 8);
      if (x > n - at) return -1;
      if (!i) len = x;
      at += x;
    }
    return at == n ? 4 : -1;
  }
  return -1;
}

// whether an archive begins in s at a, n bytes to its end, by what can be
// checked without decoding it: its first six bytes, a frame's table and the
// archive inside it (frames nest in decompress()'s order: of kind k or
// after), a segmented one's table to the input's end, a stored one's CRC-32
// (left: the bytes the search's CRCs may still read; none where one would
// read more)
static bool arc_at(const PjSrc& s, u64 a, u64 n, int k, u64& left) {
  ArcAt p;
  p.Init(s, a);
  if (!arc_head(p, n)) return false;
  u64 in = 0, len = 0;
  const int f = arc_frame(p, n, n, false, in, len);
  if (f >= 0) return f >= k && arc_at(s, a + in, len, f + 1, left);
  const u8 l = p[5];
  if (l == kLevelStored) {
    if (n < 10 || n > left) return false;
    left -= n;
    Crc32 c;
    c.Init();
    u32 x = 0;
    s.each(a + 6, n - 10, [&](const u8* q, size_t m) { x = c.upd(x, q, m); });
    return x == (u32)get_le(p, n - 4, 4);
  }
  // (a run's: its level byte less the bands' and trials' flags, coro.inc)
  const int lev = l & ~(kLevelBands | kLevelVc);
  return lev == Lv3::id || lev == (Lv3::id | kLevelRaw);
}

// where the archive begins in s (its n bytes at p), which does not begin
// with kMagic: the first place holding kMagic where arc_at() finds one; 0
// where there is none, and where it is the archive inside a frame of the
// input whose own first six bytes have one damaged, so that it would give a
// part of the output alone (bad that frame's place, else all ones): a place
// before it holding kMagic and a version (its level byte damaged), or a
// frame's table whose archive it is, one of kMagic's bytes or the version
// differing. The CRCs of stored archives' heads found read 64 times the
// input at most: an input full of such heads, each one's bytes going on to
// its end, would take time by its length's square
template <class P>
static u64 arc_find(const PjSrc& s, P p, u64 n, u64& bad) {
  bad = ~(u64)0;
  u64 left = n * 64;
  for (u64 c = 1; c + 6 <= n; c++) {
    if ((c = pj_next(p, c, n - 5, kMagic[0])) >= n - 5) break;
    if (p[c + 1] != kMagic[1] || p[c + 2] != kMagic[2] || p[c + 3] != kMagic[3] || !arc_at(s, c, n - c, 0, left)) continue;
    for (u64 t = 0; t < c; t++) {
      const int d = (p[t] != kMagic[0]) + (p[t + 1] != kMagic[1]) + (p[t + 2] != kMagic[2]) + (p[t + 3] != kMagic[3]) +
                    (p[t + 4] != kVersion);
      if (d > 1) continue;
      u64 in = 0, len = 0;
      ArcAt q;
      q.Init(s, t);
      if (!d || (arc_frame(q, n - t, c - t, true, in, len) >= 0 && t + in == c)) {
        bad = t;
        return 0;
      }
    }
    return c;
  }
  return 0;
}

// whether names x and y are of one file (IN, OUT and RAW must be three: RAW
// written and then the archive over it lost RAW's bytes): two that exist by
// their device and inode (on Windows, their volume and file index), so that
// links and other spellings are caught; two that do not yet, by their full
// paths (the directory's resolved, then the name; Windows' without regard to
// case); "-" is what standard input is sent from
#ifdef _WIN32
static bool file_id(const char* fn, BY_HANDLE_FILE_INFORMATION& fi) {
  if (std_name(fn)) return GetFileInformationByHandle(GetStdHandle(STD_INPUT_HANDLE), &fi) != 0;
  HANDLE h = CreateFileA(fn, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  const bool ok = GetFileInformationByHandle(h, &fi) != 0;
  CloseHandle(h);
  return ok;
}
static bool same_file(const char* x, const char* y) {
  BY_HANDLE_FILE_INFORMATION a, b;
  const bool ea = file_id(x, a), eb = file_id(y, b);
  if (ea && eb)
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh &&
           a.nFileIndexLow == b.nFileIndexLow;
  if (ea != eb || std_name(x) || std_name(y)) return false;
  char px[4096], py[4096];
  const DWORD nx = GetFullPathNameA(x, sizeof px, px, nullptr), ny = GetFullPathNameA(y, sizeof py, py, nullptr);
  return nx && ny && nx < sizeof px && ny < sizeof py && !lstrcmpiA(px, py);
}
#else
static bool full_path(const char* fn, char* out, size_t room) {
  const char* sl = strrchr(fn, '/');
  char dir[4096], res[PATH_MAX];
  const size_t dn = sl ? (sl == fn ? 1 : (size_t)(sl - fn)) : 1;
  if (dn >= sizeof dir) return false;
  if (sl)
    memcpy(dir, fn, dn), dir[dn] = 0;
  else
    dir[0] = '.', dir[1] = 0;
  if (!realpath(dir, res)) return false;
  return (size_t)snprintf(out, room, "%s/%s", res, sl ? sl + 1 : fn) < room;
}
static bool file_id(const char* fn, struct stat& st) { return !(std_name(fn) ? fstat(0, &st) : stat(fn, &st)); }
static bool same_file(const char* x, const char* y) {
  struct stat a, b;
  const bool ea = file_id(x, a), eb = file_id(y, b);
  if (ea && eb) return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
  if (ea != eb || std_name(x) || std_name(y)) return false;
  char px[PATH_MAX + 256], py[PATH_MAX + 256];
  return full_path(x, px, sizeof px) && full_path(y, py, sizeof py) && !strcmp(px, py);
}
#endif

// b's bytes as file fn (OutFile, outf.inc)
static bool write_file(const char* fn, const Buf<u8>& b) {
  OutFile f;
  f.Init();
  if (!f.make(fn)) return false;
  if (b.size()) f.put(0, b.p, b.size());
  return f.finish(b.size());
}

// (c's -thumb) the picture of in's first images (thumb.inc) into out, r
// what it is: false where memory ran short (why said)
static bool thumb_run(const char* fn, const PjSrc& in, const ThumbOpt& o, Buf<u8>& out, ThumbInfo& r) {
  ErrTrap t;
  if (setjmp(t.jb)) {
    say("pjpg: %s: no thumbnail: %s\n", fn, t.why);
    return false;
  }
  err_push(t);
  thumb_make(in, o, out, r);
  err_pop(t);
  return true;
}

#include "ptrain.inc"

static int usage() {
  fputs(
      "pjpg - lossless JPEG recompressor\n"
      "  pjpg c [-v] [-q] [-s] [-b] [-y] [-t N] [-r RAW]\n"
      "         [-thumb FILE[:WxH[,CxR]]] IN OUT                 compress\n"
      "  pjpg d [-v] [-q] [-t N] [-r RAW] IN OUT                 decompress\n"
      "        (IN may hold other bytes before the archive, such as a preview\n"
      "        image put in front of it: the archive is found after them)\n"
      "  pjpg t [-v] [-q] [-s] [-b] [-t N] [-r RAW] IN           compress, decompress, compare (nothing written)\n"
      "  pjpg p [-q] [-z] [-n ROUNDS] [-t N] [-r RAW] IN PRIORS.INC\n"
      "        learn the trained start (prior.inc, which pjpg is built with) from\n"
      "        the images of IN, an archive or any file that holds some (a tar), in\n"
      "        ROUNDS (default 16) rounds, each from the one before it, the first\n"
      "        from this pjpg's own start, or with -z from none (after a change of\n"
      "        the model's contexts); PRIORS.INC is written after each round.\n"
      "        A pjpg built with another start reads its own archives alone\n"
      "  IN - is standard input (OUT - is not supported: OUT is a file)\n"
      "  -t N: the threads pjpg runs at most (default: one per CPU, 8 at most;\n"
      "        the archive is the same for any N): the segments of an input of\n"
      "        8 MB or more (256 KB or more of unrelated images), a colour image's\n"
      "        chroma beside its luma, -b's halves\n"
      "  -q:   no progress line (shown, where stderr is a terminal, once a run\n"
      "        has taken a second)\n"
      "  -s:   no segments: one archive, in one run (a burst of photographs\n"
      "        then keeps each one's context: smaller, slower)\n"
      "  -b:   a large image (2^17 blocks or more: 5.6 MP at 4:2:0) coded in two\n"
      "        halves by two model states, beside each other (and each one's\n"
      "        chroma beside it): compressing and decompressing 1.3 to 2 times\n"
      "        as fast on four CPUs, the archive 0.07 to 0.6 % larger, the peak\n"
      "        memory 15 to 30 % more\n"
      "  -y:   each segment's archive decompressed and compared with IN before\n"
      "        it is written (one that does not give IN back: that part of IN\n"
      "        stored as it is instead, with a note; with -r, nothing written)\n"
      "  -r RAW: the bytes pjpg has no model of its own for (all but images,\n"
      "        their headers and ICC profiles) written to RAW as they are, not\n"
      "        coded, for another compressor; d reads them from RAW\n"
      "  -thumb FILE[:WxH[,CxR]]: a JPEG thumbnail of IN's first image written to\n"
      "        FILE, W by H pixels at most (default 160x120), its shape kept; with\n"
      "        CxR a sheet of the first C times R images, C across and R down\n"
      "        (thumbnails inside images are not counted, and are used where they\n"
      "        have that size)\n",
      stderr);
  return 2;
}

// (p) in's archive from byte skip on (arc; else in itself) decompressed into
// a file of no name, and prior.inc learnt from the images there (Trainer)
static int train(const char* fn, InFile& in, bool arc, u64 skip, InFile* raw, const char* by, int nthr, bool quiet, bool tty,
                 int rounds, bool plain, OutFile& of, const char* out) {
  InFile un;
  un.Init(fn);
  if (arc) {
    OutFile f;
    if (!f.make_tmp("a temporary file", by)) {
      say("pjpg: %s: no temporary file can be made for it\n", fn);
      return 2;
    }
    OutPlace to;
    to.Init(&f);
    Dec d = {fn, false, nthr, raw ? &raw->s : nullptr, raw ? raw->name : "", by, {}};
    d.st.Init(), d.st.rawm = raw != nullptr;
    if (tty && !quiet) show_begin("decompressing", in.s.n - skip, 0);
    const int rc = decompress(d, in.s, skip, to);
    show_end();
    if (rc) return 1;
    if (!un.from(f.f, to.n)) in_die(f.fn);
  } else if (raw) {
    say("pjpg: %s: not an archive: it takes no RAW file\n", fn);
    return 1;
  }
  Trainer& t = *(Trainer*)mem_alloc(sizeof(Trainer));
  t.Init(fn, arc ? &un.s : &in.s, nthr, quiet, plain);
  if (tty && !quiet) show_begin("reading", 0, 0), show_.bare = true;
  int rc = t.go(rounds, of, out);
  show_end();
  if (!rc && in.changed()) {
    say("pjpg: %s: it changed while it was read\n", fn);
    rc = 1;
  }
  t.Quit(), mem_free(&t), un.Quit();
  return rc;
}

static int main1(int argc, char** argv) {
  if (argc < 3) return usage();
  char mode = argv[1][0];
  if (argv[1][1]) return usage();
  int i = 2, nthr = Min(ncpu(), 8);
  bool verbose = false, whole = false, verify = false, quiet = false;
  int rounds = 16;              // (p: -n, and -z)
  bool plain = false;
  const char* rawfn = nullptr;  // (-r)
  ThumbOpt th = {};             // (-thumb)
  char thfn[4096];
  for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
    if (argv[i][1] == 'r') {
      rawfn = argv[i][2] ? argv[i] + 2 : i + 1 < argc ? argv[++i] : "";
      if (!*rawfn) return usage();
    } else if (!strcmp(argv[i], "-thumb") && (mode == 'c' || mode == 'a')) {
      if (++i >= argc || !thumb_opt(argv[i], th, thfn, sizeof thfn)) return usage();
    } else if (!strcmp(argv[i], "-v"))
      verbose = true;
    else if (!strcmp(argv[i], "-q"))
      quiet = true;
    else if (!strcmp(argv[i], "-z") && mode == 'p')
      plain = true;
    else if (argv[i][1] == 'n' && mode == 'p') {
      const char* v = argv[i][2] ? argv[i] + 2 : i + 1 < argc ? argv[++i] : "";
      char* e;
      const long k = strtol(v, &e, 10);
      if (!*v || *e || k < 0 || k > 9999) return usage();
      rounds = (int)k;
    } else if (!strcmp(argv[i], "-b") && mode != 'd' && mode != 'p')
      pj_bands = true;
    else if (!strcmp(argv[i], "-s") && mode != 'p')
      whole = true;
    else if (!strcmp(argv[i], "-y") && mode != 'd' && mode != 't' && mode != 'p')
      verify = true;
    else if (argv[i][1] == 't') {
      const char* v = argv[i][2] ? argv[i] + 2 : i + 1 < argc ? argv[++i] : "";
      char* e;
      long t = strtol(v, &e, 10);
      if (!*v || *e || t < 1 || t > 64) return usage();
      nthr = (int)t;
    } else
      return usage();
  }
  thr_free = nthr - 1;      // (the threads beside this one: thr.inc)
  tc_shared(nthr > 1);      // (cmbase.inc)
  const char *fin = nullptr, *fout = nullptr;
  if (mode == 'a') {
    if (argc - i != 2) return usage();
    fout = argv[i], fin = argv[i + 1], mode = 'c';
  } else if (mode == 'c' || mode == 'd' || mode == 'p') {
    if (argc - i != 2) return usage();
    fin = argv[i], fout = argv[i + 1];
  } else if (mode == 't') {
    if (argc - i != 1) return usage();
    fin = argv[i];
  } else
    return usage();
  // ("-": standard input, read once; not for what is written)
  const char* wr[3] = {fout, mode == 'c' ? rawfn : nullptr, th.fn};
  for (const char* x : wr)
    if (x && std_name(x)) {
      say("pjpg: writing to standard output (-) is not supported\n");
      return 2;
    }
  if ((mode == 'd' || mode == 'p') && rawfn && std_name(rawfn) && std_name(fin)) {
    say("pjpg: IN and RAW cannot both be standard input (-)\n");
    return 2;
  }
  if (mode != 't') {
    const char* nm[4] = {fin, fout, rawfn, th.fn};
    for (int a = 0; a < 4; a++)
      for (int b = a + 1; b < 4; b++)
        if (nm[a] && nm[b] && same_file(nm[a], nm[b])) {
          say("pjpg: %s and %s are the same file\n", shown(nm[a]), shown(nm[b]));
          return 2;
        }
  }
  // (the inputs, IN and d's RAW; the outputs, OUT and c's RAW, written as
  // the run goes: outf.inc. Files of no name are made beside OUT, where one
  // can be, else in the system's directory for them)
  static InFile in, raw;
  static OutFile of, rf;
  const char *const inn = shown(fin), *const by = fout && OutFile::plain(fout) ? fout : nullptr;
  in.Init(inn), raw.Init(rawfn ? shown(rawfn) : "");
  of.Init(), rf.Init();
  tmp_guard();
  if (!in.read(fin, by)) {
    say("pjpg: cannot read %s\n", inn);
    return 2;
  }
  if (rawfn && (mode == 'd' || mode == 'p') && !raw.read(rawfn, by)) {
    say("pjpg: cannot read %s\n", raw.name);
    return 2;
  }
  // (d: the archive after other bytes, arc_find(); p's IN may be none)
  const u64 n = in.s.n;
  u64 skip = 0;
  bool arc = true;
  if (mode == 'd' || mode == 'p') {
    u8 h[4];
    if (n < 4 || memcmp(in.s.view(0, 4, h), kMagic, 4)) {
      u64 bad = ~(u64)0;
      skip = pj_on(in.s, [&](auto p, u64) { return arc_find(in.s, p, n, bad); });
      if (~bad) {
        say("pjpg: %s: corrupt stream: the first bytes of the archive at byte %" PRIu64 " damaged\n", inn, bad);
        return 1;
      }
      arc = skip != 0;
    }
  }
  for (int k = 0; k < 2; k++) {
    const char* const f = mode == 't' ? nullptr : k ? fout : mode == 'c' ? rawfn : nullptr;
    if (f && !(k ? of : rf).make(f)) {
      say("pjpg: cannot write %s\n", f);
      return 2;
    }
  }
  // (the progress line where stderr is a terminal)
#ifdef _WIN32
  const bool tty = _isatty(_fileno(stderr)) != 0;
#else
  const bool tty = isatty(2) != 0;
#endif
  if (mode == 'p') return train(inn, in, arc, skip, rawfn ? &raw : nullptr, by, nthr, quiet, tty, rounds, plain, of, fout);
  if (tty && !quiet)
    show_begin(mode == 'd' ? "decompressing" : mode == 't' ? "testing" : "compressing", mode == 'd' ? n - skip : 0, mode == 'd' ? 0 : n);
  const u64 t0 = now_ms();
  u64 out = 0, tv = 0;  // (the output's length; the time taken by -y and t to check it)
  bool differs = false;
  int rc;
  char rs[48] = "", vs[64] = "";  // (-r: RAW's bytes too; -y: that time; d: the bytes before the archive)
  Stats st;
  static OutArc oa;
  oa.Init(mode == 't' ? nullptr : &of, mode == 't' || !rawfn ? nullptr : &rf, by);
  if (mode == 'd') {
    OutPlace to;
    to.Init(&of);
    Dec d = {inn, verbose, nthr, rawfn ? &raw.s : nullptr, raw.name, by, {}};
    d.st.Init(), d.st.rawm = rawfn != nullptr;
    rc = decompress(d, in.s, skip, to);
    out = to.n, st = d.st;
    if (skip) snprintf(vs, sizeof vs, ", the archive after %" PRIu64 " bytes", skip);
  } else {
    Enc e = {inn, verbose, whole, rawfn != nullptr, nthr, mode == 't' ? 2 : verify, &oa, {}, 0, false};
    e.st.Init(), e.st.rawm = e.raw;
    rc = compress(e, in.s);
    out = oa.at, st = e.st, tv = e.td, differs = e.differs;
    if (rawfn) snprintf(rs, sizeof rs, " + RAW %" PRIu64, oa.rat);
    if (verify) snprintf(vs, sizeof vs, ", verified in %" PRIu64 " ms", tv);
    if (!rc && in.changed()) {
      say("pjpg: %s: it changed while it was read\n", inn);
      rc = 1;
    }
  }
  const u64 tm = now_ms() - t0 - tv;
  oa.h.Quit();
  show_end();
  if (rc) return 1;
  if (verbose) st.report(stderr);
  if (mode == 't') {
    say("%s: %" PRIu64 " -> %" PRIu64 "%s, c %" PRIu64 " ms, d %" PRIu64 " ms, %s\n", inn, n, out, rs, tm, tv, differs ? "MISMATCH" : "ok");
    return differs;
  }
  if (rawfn && mode == 'c' && !rf.finish(oa.rat)) {
    say("pjpg: cannot write %s\n", rawfn);
    return 2;
  }
  if (!of.finish(out)) {
    say("pjpg: cannot write %s\n", fout);
    return 2;
  }
  int rt = 0;  // (-thumb's: the archive is whole without it)
  say("%s: %" PRIu64 " -> %" PRIu64 "%s, %" PRIu64 " ms%s\n", inn, n, out, rs, tm, vs);
  if (th.fn) {
    Buf<u8> pic;
    pic.Init();
    ThumbInfo r;
    const u64 t1 = now_ms();
    if (!thumb_run(inn, in.s, th, pic, r))
      rt = 1;
    else if (!r.n)
      say("pjpg: %s: no image for a thumbnail: %s not written\n", inn, th.fn);
    else if (!write_file(th.fn, pic)) {
      say("pjpg: cannot write %s\n", th.fn);
      rt = 2;
    } else {
      char hs[48] = "";
      if (r.held) snprintf(hs, sizeof hs, r.n == 1 ? " (its own thumbnail)" : " (%zu by their own thumbnails)", r.held);
      say("%s: %dx%d, %zu bytes, %zu image%s%s, %" PRIu64 " ms\n", th.fn, r.w, r.h, pic.size(), r.n, r.n == 1 ? "" : "s", hs,
          now_ms() - t1);
    }
  }
  return rt;
}

}  // namespace pj

int main(int argc, char** argv) { return pj::main1(argc, argv); }
