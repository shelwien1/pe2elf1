// pjpg: a lossless JPEG recompressor -- its command line and file drivers.
// All the rest is pjpg.inc.
//
//   pjpg c [-v] [-s] [-t N] [-r RAW] IN OUT    compress
//   pjpg d [-v] [-t N] [-r RAW] IN OUT         decompress
//   pjpg t [-v] [-s] [-t N] [-r RAW] IN        compress, decompress in memory, compare
//   pjpg a OUT IN                as c (the argument order IDX/opt.pl uses)
//
// -r RAW (version 79): the bytes no model of pjpg's own understands are
// written to RAW as they are, in the input's order, not coded (for a
// stronger general compressor to take), and read back from it; the archive
// holds RAW's length and CRC-32 (kLevelRaw, coro.inc). t keeps RAW in
// memory, writing nothing.
//
// An input of 8 MB or more is cut into segments (pj_cuts(), index.inc),
// each an archive of its own made in a thread of N (default: one per CPU, 8
// at most); the cuts are the input's alone, so the archive is the same
// whatever N is. -s makes one archive of it all, in one thread: each segment
// starts afresh, so an image after a cut loses the one before it as context
// (a burst's photograph, a sequence's frame).
#include "pjpg.inc"
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#define PSAPI_VERSION 2  // (GetProcessMemoryInfo() kernel32's: no psapi.lib)
#include <psapi.h>
#else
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

// "-", standard input as an input's name (a file of that name: ./-)
static bool std_name(const char* fn) { return fn[0] == '-' && !fn[1]; }
// an input's name in a message
static const char* shown(const char* fn) { return std_name(fn) ? "(stdin)" : fn; }

// A file's (or standard input's) bytes into b: a plain file of kMapMin bytes
// or more, in a 64-bit build, mapped (no copy of it in memory: its pages the
// file's, read as they are needed and let go when memory is short; b.cap 0,
// b never grown nor let go; standard input sent from one too, unless some of
// it is read already), else read into memory taken for its length at once
// (not doubled as it is read, as a pipe's is, whose length is not known: an
// input of 6 GB took 8, and 12 as it was moved)
const u64 kMapMin = (u64)16 << 20;
static bool map_file(const char* fn, Buf<u8>& b) {
  if (sizeof(size_t) < 8) return false;
  const bool in0 = std_name(fn);
  void* p = nullptr;
  u64 n = 0;
#ifdef _WIN32
  HANDLE h = in0 ? GetStdHandle(STD_INPUT_HANDLE)
                 : CreateFileA(fn, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (!h || h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz, at, zero;
  zero.QuadPart = 0;
  if (GetFileType(h) == FILE_TYPE_DISK && GetFileSizeEx(h, &sz) && (u64)sz.QuadPart >= kMapMin &&
      SetFilePointerEx(h, zero, &at, FILE_CURRENT) && !at.QuadPart) {
    n = (u64)sz.QuadPart;
    HANDLE m = CreateFileMappingA(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (m) p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0), CloseHandle(m);
  }
  if (!in0) CloseHandle(h);
#else
  const int fd = in0 ? 0 : open(fn, O_RDONLY);
  if (fd < 0) return false;
  struct stat st;
  if (!fstat(fd, &st) && S_ISREG(st.st_mode) && (u64)st.st_size >= kMapMin && !lseek(fd, 0, SEEK_CUR)) {
    n = (u64)st.st_size;
    p = mmap(nullptr, (size_t)n, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) p = nullptr;
  }
  if (!in0) close(fd);
#endif
  if (!p) return false;
  b.p = (u8*)p, b.n = (size_t)n, b.cap = 0;
  return true;
}
static bool read_file(const char* fn, Buf<u8>& b) {
  if (map_file(fn, b)) return true;
  const bool in0 = std_name(fn);
  FILE* f = in0 ? stdin : fopen(fn, "rb");
  if (!f) return false;
#ifdef _WIN32
  if (in0) _setmode(_fileno(f), _O_BINARY);
#endif
  b.clear();
  u64 len = 0;
#ifdef _WIN32
  struct _stati64 st;
  if (!_fstati64(_fileno(f), &st) && (st.st_mode & _S_IFREG)) len = (u64)st.st_size;
#else
  struct stat st;
  if (!fstat(fileno(f), &st) && S_ISREG(st.st_mode)) len = (u64)st.st_size;
#endif
  if (len && len < SIZE_MAX) b.reserve((size_t)len), b.n = fread(b.p, 1, (size_t)len, f);
  static u8 tmp[1 << 16];  // (and what more there is: a file that grew, one of no length, a pipe)
  size_t n;
  while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) b.append(tmp, n);
  bool ok = !ferror(f);
  if (!in0) fclose(f);
  b.fit();
  return ok;
}
// a Buf of the n bytes at p, not its own (never grown nor let go)
static void view(Buf<u8>& b, const u8* p, size_t n) { b.p = (u8*)p, b.n = n, b.cap = 0; }

// An output's bytes after those of its Buf, in pieces taken whole rather
// than copied into it (the segments' archives or outputs; the input, where
// it is stored): each its own, let go with the Tail, or of bytes that
// outlast it (the input of the run, main1()'s, keep; or of hold's)
struct Chunk {
  const u8* p;
  size_t n;
  bool own;
};
struct Tail {
  Buf<Chunk> c;
  u64 n;
  const u8* keep;
  size_t keep_n;
  // (the blocks pieces not their own are in, but for the input: tables put
  // after what is compressed, let go by flat(), or with the run)
  Buf<void*> hold;
  void Init() { c.Init(), n = 0, keep = nullptr, keep_n = 0, hold.Init(); }
  bool kept(const u8* p, size_t k) const { return keep && p >= keep && p + k <= keep + keep_n; }
  void add(const u8* p, size_t k, bool own) {
    if (k) {
      const Chunk x = {p, k, own};
      c.push_back(x), n += k;
    } else if (own)
      mem_free((void*)p);
  }
  // k bytes of s from a on, left where they are
  void add(const PjSrc& s, size_t a, size_t k) {
    s.each(a, k, [&](const u8* p, size_t l) { add(p, l, false); });
  }
  // b's bytes, b left empty (a view's, cap 0, not its own: view())
  void take(Buf<u8>& b) {
    if (b.n || b.cap) add(b.p, b.n, b.cap != 0);
    b.Init();
  }
  void drop() {
    for (Chunk& x : c)
      if (x.own) mem_free((void*)x.p);
    c.clear(), n = 0;
  }
  // the pieces after b's bytes, in b (where the whole is read: -y, t)
  void flat(Buf<u8>& b) {
    if (n) {
      b.reserve(b.size() + (size_t)n);
      for (Chunk& x : c) {
        b.append(x.p, x.n);
        if (x.own) mem_free((void*)x.p);
      }
      c.clear(), n = 0;
    }
    for (void* h : hold) mem_free(h);
    hold.clear();
  }
};
static u64 tail_n(const Tail* t) { return t ? t->n : 0; }
static u32 crc_par(const PjSrc& s);  // (outf.inc)
// s stored (kStoredExtra, coro.inc) in out and t: its bytes left where they
// are
static void store(const PjSrc& s, Buf<u8>& out, Tail* t) {
  t->drop();
  const u32 v = crc_par(s);
  const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelStored};
  out.clear();
  out.append(head, 6);
  u8* e = (u8*)mem_alloc(4);
  for (int k = 0; k < 4; k++) e[k] = (u8)(v >> 8 * k);
  t->add(s, 0, s.n), t->add(e, 4, true);
}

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
  // stride bytes apart from p) and their units' sum, the most shown of them
  const char* what;
  const u8* p;
  size_t n, stride;
  u64 total, t0, best;
  // the archive's bytes and the whole input's (or output's), 0 not known:
  // the ratio where both are, else the counters' so far, compressing for
  // the input's bytes that a frame's table takes too (its copies: total
  // less than us)
  u64 cs, us;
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
// mapped input's (map_file(): the file's, let go when memory is short), on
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
    for (size_t i = 0; i < s.n; i++) d += ((const PjProg*)(s.p + i * s.stride))->done();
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
    const u64 q = show_ratio(s), m = mem_used();
    int k = q && q < 100000 ? snprintf(x, sizeof x, ", ratio %u.%02u%%", (unsigned)(q / 100), (unsigned)(q % 100)) : 0;
    if (m) snprintf(x + k, sizeof x - (size_t)k, ", RAM %" PRIu64 " MB", (m + (1 << 19)) >> 20);
    // (in 79 columns, so that \r goes back to its start: without "pjpg: ",
    // then without the size, where it is longer)
    for (int j = 0; j < 3; j++) {
      k = snprintf(b, sizeof b, "\r%s%s%s: %u.%u%%%s, %s%s", j ? "" : "pjpg: ", s.what, j < 2 ? z : "", (unsigned)(pm / 100),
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
// what it shows: n counters, stride bytes apart from p, of total units
// (n 0: none, while what they were is let go)
static void show_runs(const void* p, size_t n, size_t stride, u64 total) {
  if (!show_.on) return;
  show_.g.lock();
  show_.p = (const u8*)p, show_.n = n, show_.stride = stride, show_.total = total;
  show_.g.unlock();
}
// the line's next phase, as show_begin()'s (its time and share from 0)
static void show_what(const char* what, u64 cs, u64 us) {
  if (!show_.on) return;
  show_.g.lock();
  show_.what = what, show_.t0 = now_ms(), show_.best = 0, show_.cs = cs, show_.us = us;
  show_.g.unlock();
}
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

// Runs coroutine type C over the n bytes at in, appending what it writes to
// out, or putting it where ro says, where that is given (outf.inc: its place
// in the output's file, decompressing; pieces that wait, compressing); its
// statistics into st. 0, or 1 after an error (its note printed;
// with defer, not where memory ran short: it is to be run again)
// (-r: raw, RAW's bytes appended to raw_out, compressing; decompressing,
// the run's share of them, raw_n at raw_in)
// (version 111: a segment's run, x its place and the other segments' parts
// it takes; decompressing, with g, the output published as it grows, its
// length in *prog, under g's lock. Compressing, in null: the input's bytes
// are x's)
template <class C>
static int run(const char* name, const u8* in, size_t n, Buf<u8>& out, bool verbose, Stats* st, bool raw = false,
               Buf<u8>* raw_out = nullptr, const u8* raw_in = nullptr, size_t raw_n = 0, bool defer = false,
               const PjArgs* x = nullptr, Gate* g = nullptr, u64* prog = nullptr, RunOut* ro = nullptr) {
  // (an error outside the coroutine, whose traps are its own: no memory for
  // it or its buffer, here, or for the output's bytes, below: the run fails,
  // not the program)
  C* volatile vc = nullptr;
  ErrTrap et;
  if (setjmp(et.jb)) {
    if (vc) coro_free((C*)vc);  // (what its Init() took, if anything, lost)
    if (!(defer && mem_short_) && !(x && x->scan)) say("pjpg: %s: %s\n", name, et.why);
    return 1;
  }
  err_push(et);
  C* const c = coro_new<C>();
  vc = c;
  PjArgs a;
  a.Init();
  if (x) a = *x;
  a.name = name;
  a.verbose = verbose;
  a.size = n;  // (decompressing, unused)
  a.raw = raw, a.raw_out = raw_out, a.raw_in = raw_in, a.raw_n = raw_n;
  struct Own {  // (its output so far, in out: PjArgs::own_read)
    const Buf<u8>* b;
    size_t at;
    static int read(void* ctx, u64 at, size_t k, u8* to) {
      const Own& o = *(const Own*)ctx;
      if (at + k > o.b->size() - o.at) return 1;
      memcpy(to, o.b->p + o.at + (size_t)at, k);
      return 0;
    }
  } own = {&out, out.size()};
  a.own_read = ro ? RunOut::own_read : Own::read, a.own_ctx = ro ? (void*)ro : (void*)&own;
  Buf<u8> vco;  // (version 117, compressing: PjCoro::vc_out())
  vco.Init();
  a.vco = &vco;
  c->Init(&a);
  const uint kIo = 1 << 16, kFeed = 1 << 20;
  u8* ob = (u8*)mem_alloc(kIo);
  Buf<u8> ib;  // (compressing, an input in pieces: as much of it as is given at a time, gathered)
  ib.Init();
  if (C::ENC && !a.whole->flat()) ib.reserve(Min(n, (size_t)kFeed));
  err_pop(et);
  size_t pos = 0;
  bool lost = false;  // (no memory for the output: the run goes on to its end, its bytes dropped, and fails)
  c->addout(ob, kIo);
  uint r = drive(
      *c,
      [&]() {
        size_t l = Min(n - pos, (size_t)kFeed);
        if (!l) c->f_quit = 1;
        c->addinp((u8*)(C::ENC ? a.whole->view((size_t)a.base + pos, l, ib) : in + pos), (uint)l);
        pos += l;
      },
      [&](bool more) {
        uint l = c->getoutsize();
        if (ro && !lost && !ro->put(c->outbeg, l)) lost = mem_short_ = true;
        if (g) g->lock();
        if (ro) {
        } else if (!lost && out.try_room(out.size() + l))
          out.append(c->outbeg, l);
        else
          lost = mem_short_ = true;
        if (g) *prog = ro ? ro->n : out.size(), g->wake(), g->unlock();
        if (more) c->addout(ob, kIo);
      },
      [&](uint code) {
        if (code == kYieldStats && verbose && st)
          st->add(*c);
        else if (code == kYieldFail && !(defer && mem_short_) && !a.scan)
          say("%s", c->note);
      });
  if (st) st->depth = Max(st->depth, (u64)c->depth);
  // (version 117) compressing, the trials' choices after the archive's
  // first six bytes, kLevelVc in its level byte (PjCoro::vc_out())
  const size_t h = own.at + 6, k = vco.size();
  if (C::ENC && ro) {
    if (r == kYieldEnd && !lost && k && ro->sp->hn == 6) ro->sp->v.swap(vco), ro->sp->head[5] |= kLevelVc, ro->sp->n += k, ro->n += k;
  } else if (C::ENC && r == kYieldEnd && !lost && k && !out.try_room(out.size() + k)) lost = mem_short_ = true;
  if (C::ENC && r == kYieldEnd && !lost && k && out.size() >= h) {
    out.resize(out.size() + k);
    memmove(out.p + h + k, out.p + h, out.size() - h - k);
    memcpy(out.p + h, vco.p, k);
    out.p[h - 1] |= kLevelVc;
  }
  vco.Quit();
  if (a.prog) {
    const u64 o = ro ? ro->n : out.size() - own.at;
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
struct Job {
  const u8* p;  // (decompressing: its archive; compressing, its input Pool::whole's n bytes from base on)
  size_t n;
  u64 want;  // (decompressing: the output's length the table says)
  // (version 111) where its input (compressing) or output (decompressing)
  // starts in the whole one; compressing, its images the segments after it
  // may take (Pool::scan) and how many of all segments' come before its;
  // decompressing, its output's length so far and whether it is done (1),
  // failed (2) or ran short of memory beside others (3), under Pool::g
  u64 base;
  Buf<PjRef> refs;
  size_t ext_n;
  // (Pool::scan) its images as the index's walk gives them, imn of them at
  // im (index.inc); with Pool::apart, those that may be others (PjLate)
  const PjIm* im;
  size_t imn;
  Buf<PjLate> late;
  u64 prog;
  int done;
  Buf<u8> out;
  RunOut ro;       // (into the output's file: its place there; compressing, sp)
  Buf<u8> raw;     // (-r, compressing) its RAW bytes
  // (compressing into the output's file: OutArc) its archive and its RAW
  // bytes until they are written; whether they are ready to be (under
  // Pool::fg)
  Spool sp, rsp;
  bool ready;
  const u8* rp;    // (-r, decompressing) its share of RAW, rn bytes
  size_t rn;
  Stats st;
  int rc;
  bool again;  // (memory ran short, beside other jobs: to be run again alone)
  int taken;   // (taken by a thread, __atomic: Pool::ord)
  PjProg pg;   // (its run's progress, the progress line's)
  // (compressing) stored, its bytes left in the input: out the 6 bytes of
  // kLevelStored's head and the 4 of its CRC
  bool sref;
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
  // decompressing, bytes that outlast the run (Tail::kept()): a stored
  // segment's output left there, not copied
  const Tail* kt;
  // decompressing, where the whole output's place in its file is (null: the
  // jobs' outputs in memory, Job::out)
  OutPlace* to;
  // compressing, the output's file (null: the archives in memory, Job::out),
  // and, under fg: whether a thread is writing to it, the jobs written and
  // those ready, both from the first on, and whether one of those was not
  // stored (go: while there is none the archive may still be the input
  // stored, and nothing is written)
  OutArc* oa;
  Gate fg;
  bool busy, go;
  size_t wn, rn;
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
      if (w.sref) {
        oa->put(w.out.p, 6), oa->put(*whole, (size_t)w.base, w.n), oa->put(w.out.p + 6, 4);
      } else {
        w.sp.write(*oa->f, oa->at, nullptr, nullptr), oa->at += w.an;
        if (rawm) w.rsp.write(*oa->rf, oa->rat, &oa->cr, &oa->rcrc), oa->rat += w.rawn;
      }
      fg.lock();
      busy = false, wn++;
    }
    fg.unlock();
  }
  bool kept(const u8* p, size_t n) const { return kt && kt->kept(p, n); }
  // job j, afresh; beside others (shared), one that runs short of memory is
  // marked to be run again alone: an image's planes not to be had then (the
  // image coded as bytes, a 32-bit build's address space taken by the
  // others), or a decompressor's run failed, would otherwise make the
  // archive or its decompression depend on -t
  void job(Job& j, bool beside) {
    mem_short_ = false;
    if (g) g->lock();
    j.out.clear(), j.raw.clear(), j.st.Init(), j.prog = 0, j.done = 0, j.sref = false;
    if (to) j.ro.Init(to, j.base, j.want);
    if (oa && !scan) j.sp.drop(), j.rsp.drop(), j.ro.Init(&j.sp), j.lost = false;
    // (its output's room taken at once, not doubled as it grows: an
    // archive's as long as its input and a little more, an output's as the
    // table says, but no more than 16 times its archive and a megabyte; or
    // not, where there is no memory for it)
    if (to || oa) {
    } else if (dec)
      j.out.try_reserve((size_t)Min<u64>(j.want, (u64)j.n * 16 + ((u64)1 << 20)));
    else if (!scan)
      j.out.try_reserve(j.n + j.n / 32 + ((size_t)1 << 16));
    if (g) g->unlock();
    PjArgs x;
    x.Init();
    x.base = j.base, x.whole = whole;
    if (dec && !rawm && j.n >= 10 && (to || kept(j.p, j.n)) && !memcmp(j.p, kMagic, 4) && j.p[4] >= kVersionMin &&
        j.p[4] <= kVersion && j.p[5] == kLevelStored) {
      // (a stored segment's output its archive's bytes, where they are, or
      // put in the file)
      Crc32 c;
      c.Init();
      j.rc = 0;
      const u8* e = j.p + j.n - 4;
      u32 v = 0;
      for (const u8* q = j.p + 6; q < e;) {
        const size_t k = Min((size_t)(e - q), (size_t)1 << 20);
        v = c.upd(v, q, k);
        if (to) {
          j.ro.put(q, k);
          if (g) g->lock(), j.prog = j.ro.n, g->wake(), g->unlock();
        }
        q += k;
      }
      if (v != ((u32)e[0] | (u32)e[1] << 8 | (u32)e[2] << 16 | (u32)e[3] << 24)) {
        say("pjpg: %s: corrupt stream: CRC mismatch\n", j.name);
        j.rc = 1;
      } else if (j.n - 10 != j.want) {
        say("pjpg: %s: %zu bytes, not the %" PRIu64 " the table says\n", j.name, j.n - 10, j.want);
        j.rc = 1;
      } else {
        if (!to) {
          j.out.Quit();
          view(j.out, j.p + 6, j.n - 10);
        }
        if (g) g->lock(), j.prog = j.n - 10, g->unlock();
        j.pg.at(j.n, j.n, j.n - 10);
      }
    } else if (dec) {
      x.whole = nullptr, x.seg_read = g ? seg_read : nullptr, x.seg_ctx = this, x.prog = &j.pg;
      j.rc = run<Decompressor>(j.name, j.p, j.n, j.out, verbose, &j.st, rawm, nullptr, j.rp, j.rn, beside, &x, g, &j.prog,
                             to ? &j.ro : nullptr);
      const u64 len = to ? j.ro.n : j.out.size();
      if (!j.rc && len != j.want) {
        say("pjpg: %s: %" PRIu64 " bytes, not the %" PRIu64 " the table says\n", j.name, len, j.want);
        j.rc = 1;
      }
    } else if (scan) {
      x.scan = true, x.scan_out = &j.refs, x.im = j.im, x.imn = j.imn, x.late = apart ? &j.late : nullptr;
      j.refs.clear(), j.late.clear();
      j.rc = run<Compressor>(j.name, nullptr, j.n, j.out, false, nullptr, false, nullptr, nullptr, 0, beside, &x);
      if (j.rc) j.refs.clear(), j.late.clear();  // (none, rather than the segment lost)
      if (j.rc && apart) j.late.push_back(PjLate{0, ~(u64)0});  // (parsed again with its segment)
      j.out.clear();
    } else {
      x.ext = ext, x.ext_n = j.ext_n, x.segb = segb, x.nsegb = njobs, x.prog = &j.pg;
      if (oa) x.raw_lim = kPiece, x.raw_full = Job::raw_full, x.raw_ctx = &j;
      j.rc = run<Compressor>(j.name, nullptr, j.n, j.out, verbose, &j.st, rawm, &j.raw, nullptr, 0, beside, &x, nullptr, nullptr,
                             oa ? &j.ro : nullptr);
      if (oa && rawm) {
        Job::raw_full(&j), j.raw.Quit();
        if (j.lost && !j.rc) {
          if (!beside) say("pjpg: %s: out of memory\n", j.name);
          j.rc = 1;
        }
      }
      j.an = oa ? j.sp.n : j.out.size(), j.rawn = oa ? j.rsp.n : j.raw.size();
      // (kStoredExtra, coro.inc; with -r never: RAW's bytes are there for
      // another compressor, whatever the archive's size); a segment whose
      // coding failed (an internal check, memory), stored as it is rather
      // than the input lost, but where it is to be run again alone
      bool st = false;
      if (j.rc && !rawm && !(beside && mem_short_)) {
        say("pjpg: %s: stored as it is instead\n", j.name);
        j.st.Init(), j.rc = 0, st = true;
      } else if (!j.rc && !rawm && j.an > j.n + kStoredExtra)
        st = true;
      if (st) {  // (its bytes left in the input: Job::sref)
        j.an = j.n + kStoredExtra;
        Crc32 c;
        c.Init();
        u32 v = 0;
        whole->each((size_t)j.base, j.n, [&](const u8* p, size_t k) { v = c.upd(v, p, k); });
        const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelStored};
        j.out.Quit();
        const u8 e[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
        j.out.append(head, 6), j.out.append(e, 4), j.sref = true;
        if (oa) j.sp.drop();
      }
      j.out.fit();
      if (st) j.pg.at(j.n, j.n + kStoredExtra, j.n);
    }
    j.again = beside && mem_short_;
    if (scan) j.rc = 0;
    if (oa && !scan && !j.rc && !j.again) {
      fg.lock();
      const bool wait = &j != jobs + wn;
      fg.unlock();
      if (!j.sref) j.sp.done(wait), j.rsp.done(wait);
      flush(&j);
    }
    if (g) g->lock(), j.done = j.rc ? (j.again ? 3 : 2) : 1, g->wake(), g->unlock();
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
      if (j.prog < off + k)
        r = j.done == 3 ? 2 : 1;
      else if (!pl.to)
        memcpy(to, j.out.p + off, k);
      pl.g->unlock();
      // (in the file: there, and written no more, but by a run again of
      // all of it, once no other job runs)
      if (!r && pl.to && !pl.to->get(at, to, k)) r = 1;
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
    // (but, compressing into the output's file more than may be held of the
    // archives that wait to be written, only the last 2 a thread so: those
    // before in order)
    size_t fix = 0;
    u64 sum = 0;
    for (size_t i = 0; i < pl.njobs; i++) sum += pl.jobs[i].n;
    if (pl.oa && !pl.scan && sum > kHold && pl.njobs > 2 * ((size_t)nt + 1)) fix = pl.njobs - 2 * ((size_t)nt + 1);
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
static u64 get_le(const u8* p, int n) {
  u64 v = 0;
  for (int k = 0; k < n; k++) v |= (u64)p[k] << 8 * k;
  return v;
}
// a number in 7-bit groups, the low first, the top bit of each byte set
// where another follows (kLevelDup's table); read back from p[q], before
// lim, false where it runs past lim or has more than 64 bits
static void put_vu(Buf<u8>& b, u64 v) {
  for (; v >= 128; v >>= 7) b.push_back((u8)(v | 128));
  b.push_back((u8)v);
}
static bool get_vu(const u8* p, size_t& q, size_t lim, u64& v) {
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
static void job_init(Job& j, size_t a, size_t b, size_t i, size_t nj, const char* fn) {
  j.p = nullptr, j.n = b - a, j.want = 0, j.rc = 0;
  j.out.Init(), j.st.Init(), j.raw.Init(), j.rp = nullptr, j.rn = 0, j.sref = false;
  j.ready = false, j.an = j.rawn = 0, j.lost = false;
  j.base = a, j.refs.Init(), j.ext_n = 0, j.im = nullptr, j.imn = 0, j.late.Init(), j.prog = 0, j.done = 0, j.pg.Init();
  if (nj > 1) snprintf(j.name, sizeof j.name, "%.60s (segment %zu)", fn, i + 1);
  else snprintf(j.name, sizeof j.name, "%.90s", fn);
}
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
// (compressor only) cuts (pj_cuts()'s) with finer ones (its at kSegFine)
// between them where no two images of one picture (seg_rel() or seg_crop(),
// among the latest kFineLook of a segment of cuts' alone) are on either side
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
  const size_t n = in.n;
  static constexpr size_t kFineLook = 64;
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
  for (size_t i = 0; i < np; i++) job_init(jobs[i], i ? (size_t)u[i - 1] : 0, i < u.size() ? (size_t)u[i] : n, i, np, fn);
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
  struct Im {
    const PjRef* r;
    size_t k;
  };
  Buf<Im> win;  // (the latest kFineLook images since the last of cuts)
  win.Init();
  i32 tu[8][256];
  i64 tx[8], ty[8];
  for (size_t c = 0; c < np; c++) {
    if (big[c]) win.clear();
    const Buf<PjRef>& rs = jobs[c].refs;
    // its bytes neither in an image nor 0 (a tar's padding, say)
    const u64 pe = jobs[c].base + jobs[c].n;
    u64 ob = 0, at = jobs[c].base;
    auto other = [&](u64 e) {
      if (at >= e) return;
      in.each((size_t)at, (size_t)(e - at), [&](const u8* p, size_t k) {
        for (size_t i = 0; i < k; i++) ob += p[i] != 0;
      });
      at = e;
    };
    for (size_t k = 0; k < rs.size(); k++) other(Min<u64>(rs[k].at, pe)), at = Max(at, Min<u64>(rs[k].at + rs[k].len, pe));
    other(pe);
    if (jobs[c].rc || rs.size() >= Compressor::kRefN || ob * 8 > (u64)jobs[c].n) sp[c]++, sp[c + 2]--;  // (cuts c and c + 1)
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
        tl[k] = b.at >= me && b.at + 2 < n && pa[(size_t)b.at] == 0xFF && pa[(size_t)b.at + 1] == 0xD8;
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
        const size_t ld = pj_lead(pa, (size_t)b.at);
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
  for (size_t c = 0; c < np; c++) jobs[c].refs.Quit(), jobs[c].out.Quit(), jobs[c].raw.Quit();
  mem_free(jobs), mem_free(sp), mem_free(big), u.Quit();
  cuts.swap(nc);
  nc.Quit();
}

// compressing the input whole, or in segments (kLevelSegs, coro.inc; whole:
// never, -s), ix the lists of it they are made from (freed); with raw (-r),
// RAW's bytes into it and the archive in kLevelRaw's frame (coro.inc). Into
// the output's file (oa, outf.inc), where that is given, a segment's archive
// as soon as those before it are there, the tables before them filled in at
// the end; else into out (or out and tl; RAW's into raw and rtl), as those
// below
static int compress1(const char* fn, const PjSrc& in, PjIndex& ix, Buf<u8>& out, bool verbose, int nthr, bool whole, Stats& st,
                     Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa) {
  Buf<u64> cuts;
  cuts.Init();
  Buf<PjRef> ext;
  Buf<size_t> en;
  ext.Init(), en.Init();
  if (!whole) pj_cuts(ix, in, cuts), seg_fine(fn, in, ix, cuts, nthr, ext, en);
  const size_t nj = cuts.size() + 1;
  Job* jobs = (Job*)mem_alloc(nj * sizeof(Job));
  for (size_t i = 0; i < nj; i++) job_init(jobs[i], i ? (size_t)cuts[i - 1] : 0, i < cuts.size() ? (size_t)cuts[i] : in.size(), i, nj, fn);
  cuts.Quit();
  Pool pl = {jobs, nj, 0, false, verbose, raw != nullptr};
  pl.whole = &in, pl.fg.open();
  // (version 111) first each segment's images (but the last's: no segment
  // after it), for the segments after it to take (idx_refs()); or
  // seg_fine()'s
  if (nj > 1 && en.size()) {
    for (size_t i = 0; i < nj; i++) jobs[i].ext_n = en[i];
    pl.ext = ext.p;
  } else if (nj > 1) {
    idx_refs(ix, in, jobs, nj - 1, nthr, fn);
    for (size_t i = 0; i < nj; i++) jobs[i].ext_n = ext.size(), ext.append(jobs[i].refs.p, jobs[i].refs.size()), jobs[i].refs.Quit();
    pl.ext = ext.p;
  }
  en.Quit(), ix.drop();
  Buf<u64> sb;
  sb.Init();
  for (size_t i = 0; i < nj; i++) sb.push_back(jobs[i].base);
  sb.push_back(in.size());
  pl.segb = sb.p;
  const u64 a0 = oa ? oa->at : 0;
  const size_t tn = (raw ? 22 + 8 * nj : 0) + (nj > 1 ? 10 + 16 * nj : 0);
  Buf<u8> tab;
  tab.Init();
  Crc32 cr;
  cr.Init();
  if (oa) {
    pl.oa = oa, pl.go = raw != nullptr;
    tab.fill(tn, 0), oa->put(tab.p, tn), tab.clear();
  }
  for (size_t i = 0; i < nj; i++) {
    const size_t r = jobs[i].n + jobs[i].n / 32 + ((size_t)1 << 16);
    jobs[i].sp.Init(oa ? &oa->h : nullptr, r), jobs[i].rsp.Init(oa ? &oa->h : nullptr, r);
  }
  show_runs(&jobs[0].pg, nj, sizeof(Job), in.size());
  pool_run(pl, nthr);
  show_runs(nullptr, 0, 0, 0);
  sb.Quit();
  ext.Quit();
  int rc = 0;
  for (size_t i = 0; i < nj; i++) rc |= jobs[i].rc, st.add(jobs[i].st);
  // (the archive's length: stored whole where that is shorter)
  u64 all = tn;
  for (size_t i = 0; i < nj; i++) all += jobs[i].an;
  const bool sto = !raw && all > in.size() + kStoredExtra;
  if (!rc && oa && !sto) pl.go = true, pl.flush(nullptr);
  if (!rc && !sto) {
    Buf<u8>& t = oa ? tab : out;
    if (raw) {  // (-r) RAW's length, CRC-32 and shares
      u32 c = 0;
      u64 tot = 0;
      if (oa) c = oa->rcrc;
      for (size_t i = 0; i < nj; i++) {
        if (!oa) c = cr.upd(c, jobs[i].raw.p, jobs[i].raw.size());
        tot += jobs[i].rawn;
      }
      const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelRaw};
      t.append(head, 6);
      put_le(t, tot, 8), put_le(t, c, 4), put_le(t, nj, 4);
      for (size_t i = 0; i < nj; i++) put_le(t, jobs[i].rawn, 8);
      for (size_t i = 0; i < nj && !oa; i++)
        if (rtl)
          rtl->take(jobs[i].raw);
        else
          raw->append(jobs[i].raw.p, jobs[i].raw.size());
    }
    if (nj > 1) {
      const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, kLevelSegs};
      t.append(head, 6);
      put_le(t, nj, 4);
      for (size_t i = 0; i < nj; i++) put_le(t, jobs[i].n, 8), put_le(t, jobs[i].an, 8);
    }
    if (oa) oa->f->put(a0, t.p, t.size());
    // (the segments' archives in tl, where there is one, rather than copied)
    for (size_t i = 0; i < nj && !oa; i++)
      if (jobs[i].sref) {
        u8* h = (u8*)mem_alloc(6);
        u8* e = (u8*)mem_alloc(4);
        memcpy(h, jobs[i].out.p, 6), memcpy(e, jobs[i].out.p + 6, 4);
        tl->add(h, 6, true), tl->add(in, (size_t)jobs[i].base, jobs[i].n), tl->add(e, 4, true);
      } else if (tl)
        tl->take(jobs[i].out);
      else
        out.append(jobs[i].out.p, jobs[i].out.size());
  } else if (!rc && oa)
    oa->store(in, a0);
  else if (!rc)
    store(in, out, tl);
  for (size_t i = 0; i < nj; i++) jobs[i].out.Quit(), jobs[i].raw.Quit(), jobs[i].sp.Quit(), jobs[i].rsp.Quit();
  tab.Quit(), pl.fg.close();
  mem_free(jobs);
  return rc;
}

// A frame about the archive of a changed input, compressing: its head hd
// (written to the output's file before the archive is made, at frame_at()'s
// place), then the archive, arc or in the file already; all of it in
// stored instead where that is shorter (never with raw, -r)
static u64 frame_at(const Buf<u8>& hd, OutArc* oa) {
  if (!oa) return 0;
  const u64 a = oa->at;
  oa->put(hd.p, hd.size());
  return a;
}
static void frame_end(const PjSrc& in, Buf<u8>& hd, const Buf<u8>& arc, Buf<u8>& out, bool raw, Tail* tl, OutArc* oa, u64 a) {
  if (oa) {
    if (!raw && oa->at - a > in.size() + kStoredExtra) oa->store(in, a);
    return;
  }
  out.clear();
  out.append(hd.p, hd.size()), out.append(arc.p, arc.size());
  if (!raw && out.size() + tail_n(tl) > in.size() + kStoredExtra) store(in, out, tl);
}
// such a head: the level, the number a, in's length and its CRC-32 (the
// index's, where it has it)
static void frame_head(Buf<u8>& hd, u8 level, u64 a, const PjSrc& in, const PjIndex& ix) {
  const u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, level};
  hd.append(head, 6);
  put_vu(hd, a), put_vu(hd, in.size()), put_le(hd, ix.has_crc ? ix.crc : crc_par(in), 4);
}

// compressing: the input's long repeats as copies (version 104, ix's cp),
// in kLevelDup's frame (coro.inc) before the archive of the rest, which
// compress1() makes
static int compress_dup(const char* fn, const PjSrc& in, PjIndex& ix, Buf<u8>& out, bool verbose, int nthr, bool whole,
                        Stats& st, Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa) {
  const Buf<PjCopy>& cp = ix.cp;
  Buf<u8> arc, hd;
  arc.Init(), hd.Init();
  u64 at = 0, nc = 0;
  for (const PjCopy& c : cp) nc += c.len;
  frame_head(hd, kLevelDup, cp.size(), in, ix);
  for (const PjCopy& c : cp) put_vu(hd, c.at - at), put_vu(hd, c.len), put_vu(hd, c.at - c.from), at = c.at + c.len;
  const u64 a0 = frame_at(hd, oa);
  const int rc = compress1(fn, ix.rest, ix, arc, verbose, nthr, whole, st, raw, tl, rtl, oa);
  if (!rc) {
    if (verbose) say("  copies: %zu of %" PRIu64 " bytes (version 104's long repeats)\n", cp.size(), nc);
    frame_end(in, hd, arc, out, raw, tl, oa, a0);
  }
  arc.Quit(), hd.Quit();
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
static bool sql_untable(const u8* p, size_t n, u64 want, Buf<PjSqlDb>& db, Buf<PjChain>& ch, Buf<u32>& pg) {
  size_t q = 0;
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

static int compress(const char* fn, const PjSrc& in, Buf<u8>& out, bool verbose, int nthr, bool whole, Stats& st,
                    Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa, int lv = 0);

// compressing: SQLite databases' chains (version 115, ix's ch), in
// kLevelSql's frame (coro.inc) before the archive of the input with their
// bytes after their cells' (pj_sql_rest()) and the table after it, which
// compress() makes, for the copies in it
static int compress_sql(const char* fn, const PjSrc& in, const PjIndex& ix, Buf<u8>& out, bool verbose, int nthr, bool whole,
                        Stats& st, Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa) {
  const Buf<PjSqlDb>& db = ix.db;
  const Buf<PjChain>& ch = ix.ch;
  const Buf<u32>& pg = ix.pg;
  PjSrc rest;
  Buf<u8> tab, arc, hd;
  rest.Init(), tab.Init(), arc.Init(), hd.Init();
  pj_sql_rest(in, db, ch, pg, rest);
  sql_table(db, ch, pg, tab);
  rest.add(tab.p, tab.size());
  frame_head(hd, kLevelSql, tab.size(), in, ix);
  const u64 a0 = frame_at(hd, oa);
  const int rc = compress(fn, rest, arc, verbose, nthr, whole, st, raw, tl, rtl, oa, 2);
  if (!rc) {
    if (verbose)
      say("  SQLite: %zu chains of %zu pages in %zu databases put after their cells (a table of %zu bytes)\n",
          ch.size(), pg.size(), db.size(), tab.size());
    frame_end(in, hd, arc, out, raw, tl, oa, a0);
  }
  if (tl) tl->hold.push_back(tab.p), tab.Init();  // (a segment stored may have its bytes: Tail::add())
  rest.Quit(), tab.Quit(), arc.Quit(), hd.Quit();
  return rc;
}

// (version 116) the table of Ogg pages' headers taken out (kLevelOgg's,
// coro.inc) of the input at p into t; and the input (want bytes) made from
// rest (m bytes) and the table (the tl bytes at t): false where they do not
// make one
static void ogg_table(const u8* p, const Buf<PjOggRun>& run, const Buf<u64>& hd, Buf<u8>& t) {
  put_vu(t, run.size());
  u64 end = 0;
  for (const PjOggRun& r : run) {
    put_vu(t, r.at - end), put_vu(t, r.n - 1);
    for (size_t i = r.k; i < r.k + r.n; i++) {
      const u8* h = p + hd[i];
      const u64 gp = get_le(h + 6, 8);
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
static bool ogg_back(const u8* rest, size_t m, const u8* t, size_t tl, u64 want, Buf<u8>& out) {
  size_t q = 0, r = 0;
  u64 nr;
  if (!get_vu(t, q, tl, nr) || nr < 1 || nr > tl) return false;
  PjOggCrc cr;
  cr.Init();
  out.clear();
  u8 h[27 + 255];
  for (u64 i = 0; i < nr; i++) {
    u64 gap, k1;
    if (!get_vu(t, q, tl, gap) || !get_vu(t, q, tl, k1) || k1 >= tl - q || gap > m - r) return false;
    // (the page before the first header, as it is in rest)
    out.append(rest + r, (size_t)gap), r += (size_t)gap;
    size_t hl, bl;
    if (!pj_ogg_page(rest, m, r, hl, bl)) return false;
    const u32 ser = pj_le32(rest + r + 14);
    u32 seq = pj_le32(rest + r + 18);
    out.append(rest + r, hl + bl), r += hl + bl;
    for (u64 k = 0; k <= k1; k++) {
      u64 f, gp = ~(u64)0, ns, f2;
      if (!get_vu(t, q, tl, f) || f > 255 || ((f & 1) && tl - q < 8)) return false;
      if (f & 1) gp = get_le(t + q, 8), q += 8;
      if (!get_vu(t, q, tl, ns) || ns > 255 || !get_vu(t, q, tl, f2) || f2 > ns || ns - f2 > tl - q) return false;
      seq++;
      memcpy(h, "OggS", 4), h[4] = 0, h[5] = (u8)(f | 1);
      for (int b = 0; b < 4; b++) h[14 + b] = (u8)(ser >> 8 * b), h[18 + b] = (u8)(seq >> 8 * b), h[22 + b] = 0;
      for (int b = 0; b < 8; b++) h[6 + b] = (u8)(gp >> 8 * b);
      h[26] = (u8)ns;
      memset(h + 27, 255, (size_t)f2), memcpy(h + 27 + f2, t + q, (size_t)(ns - f2)), q += (size_t)(ns - f2);
      bl = 0;
      for (size_t b = 0; b < ns; b++) bl += h[27 + b];
      if (bl > m - r) return false;
      const u32 c = cr.upd(cr.upd(0, h, 27 + (size_t)ns), rest + r, bl);
      for (int b = 0; b < 4; b++) h[22 + b] = (u8)(c >> 8 * b);
      out.append(h, 27 + (size_t)ns), out.append(rest + r, bl), r += bl;
      if (out.size() > want) return false;
    }
  }
  out.append(rest + r, m - r);
  return q == tl && out.size() == want;
}

// compressing: Ogg pages' headers inside packets that hold a JPEG image
// (version 116, ix's hd), in kLevelOgg's frame (coro.inc) before the archive
// of the input less them (pj_ogg_rest()) and the table after it, which
// compress() makes, for the SQLite chains and the copies in it. (in: in one
// piece)
static int compress_ogg(const char* fn, const PjSrc& in, const PjIndex& ix, Buf<u8>& out, bool verbose, int nthr, bool whole,
                        Stats& st, Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa) {
  const Buf<PjOggRun>& run = ix.run;
  const Buf<u64>& pg = ix.hd;
  PjSrc rest;
  Buf<u8> tab, arc, hd;
  rest.Init(), tab.Init(), arc.Init(), hd.Init();
  pj_ogg_rest(in.one(), in.size(), pg, rest);
  ogg_table(in.one(), run, pg, tab);
  rest.add(tab.p, tab.size());
  frame_head(hd, kLevelOgg, tab.size(), in, ix);
  const u64 a0 = frame_at(hd, oa);
  const int rc = compress(fn, rest, arc, verbose, nthr, whole, st, raw, tl, rtl, oa, 1);
  if (!rc) {
    if (verbose)
      say("  Ogg: %zu pages' headers in %zu runs taken out of packets holding a JPEG (a table of %zu bytes)\n",
          pg.size(), run.size(), tab.size());
    frame_end(in, hd, arc, out, raw, tl, oa, a0);
  }
  if (tl) tl->hold.push_back(tab.p), tab.Init();  // (as compress_sql())
  rest.Quit(), tab.Quit(), arc.Quit(), hd.Quit();
  return rc;
}

// compressing: the input's index (index.inc), and by what it found (lv:
// what is looked for, PjWalk) the frame it takes, or none
static int compress(const char* fn, const PjSrc& in, Buf<u8>& out, bool verbose, int nthr, bool whole, Stats& st,
                    Buf<u8>* raw, Tail* tl, Tail* rtl, OutArc* oa, int lv) {
  PjIndex ix;
  index_of(ix, in, lv, whole, nthr, fn);
  int rc;
  if (ix.run.size()) rc = compress_ogg(fn, in, ix, out, verbose, nthr, whole, st, raw, tl, rtl, oa);
  else if (ix.ch.size()) rc = compress_sql(fn, in, ix, out, verbose, nthr, whole, st, raw, tl, rtl, oa);
  else if (ix.cp.size()) rc = compress_dup(fn, in, ix, out, verbose, nthr, whole, st, raw, tl, rtl, oa);
  else rc = compress1(fn, in, ix, out, verbose, nthr, whole, st, raw, tl, rtl, oa);
  ix.Quit();
  return rc;
}

// decompressing an archive (the n bytes at p), segmented or not; with -r
// (rawm) each run's share of RAW, m of them (sh), from rp on. Its output to
// (outf.inc: in the output's file), where that is given, else into out (or
// out and tl), as those below
static int decompress1(const char* fn, const u8* p, size_t n, Buf<u8>& out, bool verbose, int nthr, Stats& st, bool rawm,
                       const u8* rp, const u64* sh, size_t m, Tail* tl, OutPlace* to) {
  if (n < 6 || memcmp(p, kMagic, 4) || p[4] < kVersionMin || p[4] > kVersion || p[5] != kLevelSegs) {
    // (a stored archive whose bytes outlast tl, or go to the file: the
    // input's left where they are, their CRC checked)
    if (!rawm && n >= 10 && !memcmp(p, kMagic, 4) && p[4] >= kVersionMin && p[4] <= kVersion && p[5] == kLevelStored &&
        (to || (tl && tl->kept(p, n)))) {
      if ((to ? put_par(*to, p + 6, n - 10) : crc_par(p + 6, n - 10)) != (u32)get_le(p + n - 4, 4)) {
        say("pjpg: %s: corrupt stream: CRC mismatch\n", fn);
        return 1;
      }
      if (!to) tl->add(p + 6, n - 10, false);
      return 0;
    }
    if (rawm && m != 1) {
      say("pjpg: %s: corrupt stream: %zu shares of RAW for one archive\n", fn, m);
      return 1;
    }
    PjProg pg;
    pg.Init();
    PjArgs x;
    x.Init();
    x.prog = &pg;
    RunOut ro;
    ro.Init(to, 0, ~(u64)0);
    show_runs(&pg, 1, 0, n);
    const int rc = run<Decompressor>(fn, p, n, out, verbose, &st, rawm, nullptr, rp, rawm ? (size_t)sh[0] : 0, false, &x,
                                     nullptr, nullptr, to ? &ro : nullptr);
    show_runs(nullptr, 0, 0, 0);
    if (to) to->n = ro.n, to->v ^= ro.v;
    return rc;
  }
  // the table: each segment's input and archive lengths
  if (n < 10) {
    say("pjpg: %s: the compressed stream is cut short\n", fn);
    return 1;
  }
  const u64 nj = get_le(p + 6, 4);
  if (nj < 2 || nj > (n - 10) / 16 || (rawm && nj != m)) {
    say("pjpg: %s: corrupt stream: a table of %" PRIu64 " segments\n", fn, nj);
    return 1;
  }
  Job* jobs = (Job*)mem_alloc((size_t)nj * sizeof(Job));
  size_t at = 10 + 16 * (size_t)nj;
  u64 total = 0;
  int rc = 0;
  for (size_t i = 0; i < nj; i++) {
    Job& j = jobs[i];
    const u64 w = get_le(p + 10 + 16 * i, 8), l = get_le(p + 18 + 16 * i, 8);
    j.out.Init(), j.st.Init(), j.raw.Init(), j.rc = 0, j.sref = false;
    j.base = total, j.refs.Init(), j.ext_n = 0, j.prog = 0, j.done = 0, j.pg.Init();
    j.rp = rp, j.rn = rawm ? (size_t)sh[i] : 0;
    if (rawm) rp += j.rn;  // (the shares' sum RAW's length: decompress())
    snprintf(j.name, sizeof j.name, "%.60s (segment %zu)", fn, i + 1);
    if (rc || l > n - at || w > ((u64)1 << 56) - total) {
      rc = 1, j.p = nullptr, j.n = 0;
      continue;
    }
    j.p = p + at, j.n = (size_t)l, j.want = w;
    at += (size_t)l, total += w;
  }
  if (rc || at != n) {
    say("pjpg: %s: corrupt stream: a table of segments that does not fit the archive\n", fn);
    mem_free(jobs);
    return 1;
  }
  show_size(total);
  Pool pl = {jobs, (size_t)nj, 0, true, verbose, rawm};
  pl.kt = tl, pl.to = to;
  if (to) to->f->f.sparse(true);  // (the segments end in any order)
  Gate g;  // (version 111: a segment's earlier images in the segments before it, Pool::seg_read())
  g.open();
  pl.g = &g;
  show_runs(&jobs[0].pg, (size_t)nj, sizeof(Job), (u64)(n - 10 - 16 * (size_t)nj));
  pool_run(pl, nthr);
  show_runs(nullptr, 0, 0, 0);
  g.close();
  for (size_t i = 0; i < nj; i++) rc |= jobs[i].rc, st.add(jobs[i].st);
  if (!rc && to)
    for (size_t i = 0; i < nj; i++) to->n += jobs[i].ro.n, to->v ^= jobs[i].ro.v;
  // (the segments' outputs in tl, where there is one, rather than copied)
  if (!rc && !to)
    for (size_t i = 0; i < nj; i++) {
      if (tl)
        tl->take(jobs[i].out);
      else
        out.append(jobs[i].out.p, jobs[i].out.size());
    }
  for (size_t i = 0; i < nj; i++) {
    if (!jobs[i].out.cap) jobs[i].out.Init();  // (a view: Pool::job())
    jobs[i].out.Quit();
  }
  mem_free(jobs);
  return rc;
}

// decompressing an archive; with raw (-r RAW, rawfn) RAW's bytes, which
// must be those its kLevelRaw frame says (coro.inc), checked before
static int decompress2(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, Stats& st,
                       const Buf<u8>* raw, const char* rawfn, Tail* tl, OutPlace* to) {
  const size_t n = in.size();
  const bool pj = n >= 6 && !memcmp(in.p, kMagic, 4) && in.p[4] >= kVersionMin && in.p[4] <= kVersion;
  if (!pj || in.p[5] != kLevelRaw) {
    if (pj && raw) {
      say("pjpg: %s: an archive made without -r: it takes no RAW file\n", fn);
      return 1;
    }
    return decompress1(fn, in.p, n, out, verbose, nthr, st, false, nullptr, nullptr, 0, tl, to);
  }
  if (!raw) {
    say("pjpg: %s: an archive made with -r: name its RAW file (pjpg d -r RAW IN OUT)\n", fn);
    return 1;
  }
  st.rawm = true;
  if (n < 22) {
    say("pjpg: %s: the compressed stream is cut short\n", fn);
    return 1;
  }
  const u64 tot = get_le(in.p + 6, 8), crc = get_le(in.p + 14, 4), m = get_le(in.p + 18, 4);
  u64 sum = 0;
  bool ok = m >= 1 && m <= (n - 22) / 8;
  for (u64 i = 0; ok && i < m; i++) {
    const u64 s = get_le(in.p + 22 + 8 * i, 8);
    ok = s <= tot - sum, sum += s;
  }
  if (!ok || sum != tot) {
    say("pjpg: %s: corrupt stream: RAW's shares do not add up to its length\n", fn);
    return 1;
  }
  if (raw->size() != tot) {
    say("pjpg: %s: %zu bytes, where %s says its RAW file has %" PRIu64 "\n", rawfn, raw->size(), fn, tot);
    return 1;
  }
  Crc32 cr;
  cr.Init();
  if (cr.upd(0, raw->p, raw->size()) != (u32)crc) {
    say("pjpg: %s: not the RAW file of %s (its CRC-32 differs)\n", rawfn, fn);
    return 1;
  }
  u64* sh = (u64*)mem_alloc((size_t)m * sizeof(u64));
  for (u64 i = 0; i < m; i++) sh[i] = get_le(in.p + 22 + 8 * i, 8);
  const size_t at = 22 + 8 * (size_t)m;
  const int rc = decompress1(fn, in.p + at, n - at, out, verbose, nthr, st, true, raw->p, sh, (size_t)m, tl, to);
  mem_free(sh);
  return rc;
}

// decompress_dup()'s output, with a Tail: the copies cp (of the output of
// want bytes, its CRC-32 crc) between the pieces of the rest of it, the
// bytes of rest and then of rt's pieces, put in tl as they are, the copies'
// bytes made, each from the pieces before it, all checked as they go;
// rest's and rt's blocks held by tl
static int dup_pieces(const char* fn, const Buf<PjCopy>& cp, u64 want, u32 crc, Buf<u8>& rest, Tail& rt, Tail* tl) {
  tl->drop();
  if (rest.cap) tl->hold.push_back(rest.p);
  for (Chunk& x : rt.c)
    if (x.own) tl->hold.push_back((void*)x.p);
  struct Piece {
    const u8* p;
    size_t n;
  };
  Buf<Piece> rp;  // (the rest's pieces)
  rp.Init();
  if (rest.size()) rp.push_back(Piece{rest.p, rest.size()});
  for (const Chunk& x : rt.c) rp.push_back(Piece{x.p, x.n});
  struct At {
    u64 at;
    const u8* p;
    size_t n;
  };
  Buf<At> ix;  // (the output's pieces, where each starts)
  ix.Init();
  u64 r = (u64)rest.size() + rt.n, done = 0;  // (r: the rest's bytes not yet out)
  size_t pi = 0, po = 0;
  Crc32 cr;
  cr.Init();
  u32 v = 0;
  auto put = [&](const u8* p, size_t k, bool own) {
    ix.push_back(At{done, p, k}), tl->add(p, k, own), v = cr.upd(v, p, k), done += k;
  };
  const char* bad = nullptr;
  for (const PjCopy& c : cp) {
    if (c.at > r || c.len < 1 || c.len > want - done - c.at || done + c.at > want) {
      bad = "copies that do not fit the rest of the input";
      break;
    }
    for (u64 g = c.at; g;) {  // (the gap before, from the rest's pieces)
      const size_t k = (size_t)Min<u64>(g, rp[pi].n - po);
      put(rp[pi].p + po, k, false), g -= k, r -= k;
      if ((po += k) == rp[pi].n) pi++, po = 0;
    }
    if ((u64)(size_t)c.len != c.len) {
      bad = "a copy longer than this machine's memory takes";
      break;
    }
    const size_t len = (size_t)c.len;
    if (c.from < 1 || c.from > done) {
      bad = "a copy of bytes before the output's start";
      break;
    }
    u8* b = (u8*)mem_alloc(len);
    const u64 at = done, dist = c.from;
    const size_t self = ix.size();
    ix.push_back(At{at, b, len});
    for (size_t k = 0; k < len;) {
      const u64 o = at + k - dist;  // (the next byte's source)
      size_t s;
      if (o >= at) {  // (in the copy itself: its bytes repeat every dist, those from 0 to k there)
        const size_t m = (size_t)(k / dist * dist);
        s = Min(len - k, m), memcpy(b + k, b + k - m, s);
      } else {
        size_t lo = 0, hi = self;  // (the last piece starting at o or before)
        while (hi - lo > 1) {
          const size_t mid = (lo + hi) / 2;
          if (ix[mid].at <= o) lo = mid;
          else hi = mid;
        }
        const At& a = ix[lo];
        s = (size_t)Min<u64>(len - k, a.at + a.n - o), memcpy(b + k, a.p + (o - a.at), s);
      }
      k += s;
    }
    ix.n--, done = at;  // (put() puts it back)
    put(b, len, true);
  }
  if (!bad) {
    for (; pi < rp.size(); pi++, po = 0) put(rp[pi].p + po, rp[pi].n - po, false);
    if (done != want) bad = "copies that do not fit the rest of the input";
    else if (v != crc) bad = "the output's CRC-32 is not the input's";
  }
  rp.Quit(), ix.Quit();
  if (bad) {
    say("pjpg: %s: corrupt stream: %s\n", fn, bad);
    tl->drop();
    return 1;
  }
  return 0;
}

// decompress_dup() into the output's file (to): the archive arc after the
// table decompressed, each piece of its output straight to its place there,
// then the copies cp put in between, in order, each read from the file (of
// want bytes, their CRC-32 crc, taken in parts as they are written)
static int dup_file(const char* fn, const Buf<PjCopy>& cp, u64 want, u32 crc, const Buf<u8>& arc, bool verbose, int nthr,
                    Stats& st, const Buf<u8>* raw, const char* rawfn, OutPlace& to) {
  Buf<u64> r, o;  // (OutPlace's: the gap before each copy, the bytes after the last)
  r.Init(), o.Init(), r.reserve(cp.size() + 2), o.reserve(cp.size() + 1);
  u64 rest = 0, at = 0;
  const char* bad = nullptr;
  for (const PjCopy& c : cp) {
    r.push_back(rest), o.push_back(at);
    if (c.at > want - at || c.len < 1 || c.len > want - at - c.at) {
      bad = "copies that do not fit the rest of the input";
      break;
    }
    rest += c.at, at += c.at;
    if (c.from < 1 || c.from > at) {
      bad = "a copy of bytes before the output's start";
      break;
    }
    at += c.len;
  }
  int rc = 0;
  CrcJoin cj;
  cj.Init();
  OutPlace pl;
  pl.Init(to.f);
  if (!bad) {
    r.push_back(rest), o.push_back(at), rest += want - at, r.push_back(rest);
    pl.r = r.p, pl.o = o.p, pl.m = o.size(), pl.cj = &cj, pl.want = want;
    to.f->f.sparse(true);  // (the copies' places after the rest's)
    Buf<u8> none;
    none.Init();
    rc = decompress2(fn, arc, none, verbose, nthr, st, raw, rawfn, nullptr, &pl);
    none.Quit();
    if (!rc && pl.n != rest) bad = "copies that do not fit the rest of the input";
  }
  if (!bad && !rc) {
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
          if (!to.f->f.read(a + k - d, b, l)) bad = "a copy's bytes cannot be read back";
        } else if (!k) {
          const size_t h = (size_t)Min<u64>(d, len);
          if (!to.f->f.read(a - d, b, h)) bad = "a copy's bytes cannot be read back";
          for (size_t q = h; q < l;) {
            const size_t w = Min(q, l - q);
            memcpy(b + q, b, w), q += w;
          }
        }
        if (bad) break;
        to.f->put(a + k, b, l), pl.v ^= cj.part(b, l, want - a - k - l), k += l;
      }
    }
    mem_free(b);
    if (!bad && cj.whole(pl.v, want) != crc) bad = "the output's CRC-32 is not the input's";
    to.n = want;
  }
  r.Quit(), o.Quit();
  if (bad) say("pjpg: %s: corrupt stream: %s\n", fn, bad), rc = 1;
  return rc;
}

// decompressing an archive: in kLevelDup's frame (version 104), the
// archive after its table decompressed (decompress2()) and its copies put
// in between
static int decompress_dup(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, Stats& st,
                          const Buf<u8>* raw, const char* rawfn, Tail* tl, OutPlace* to) {
  const size_t n = in.size();
  if (n < 6 || memcmp(in.p, kMagic, 4) || in.p[4] < 104 || in.p[4] > kVersion || in.p[5] != kLevelDup)
    return decompress2(fn, in, out, verbose, nthr, st, raw, rawfn, tl, to);
  // (the table: m copies, each three numbers of a byte or more)
  size_t q = 6;
  u64 m = 0, want = 0;
  Buf<PjCopy> cp;  // (here at: the gap before, from: the distance back)
  cp.Init();
  bool ok = get_vu(in.p, q, n, m) && get_vu(in.p, q, n, want) && q + 4 <= n && m >= 1 && m <= (n - q - 4) / 3;
  const u32 crc = ok ? (u32)get_le(in.p + q, 4) : 0;
  q += 4;
  if (ok) cp.reserve((size_t)m);
  for (u64 i = 0; ok && i < m; i++) {
    PjCopy c;
    ok = get_vu(in.p, q, n, c.at) && get_vu(in.p, q, n, c.len) && get_vu(in.p, q, n, c.from);
    cp.push_back(c);
  }
  if (!ok) {
    say("pjpg: %s: corrupt stream: a table of copies that does not fit the archive\n", fn);
    cp.Quit();
    return 1;
  }
  Buf<u8> arc, rest;  // (arc: the archive's rest, where it is)
  view(arc, in.p + q, n - q), rest.Init();
  // (with tl, the rest's bytes those of rest and then rt's pieces, and the
  // output made of pieces of them, not copied, and of the copies, in tl)
  Tail rt;
  rt.Init();
  if (tl) rt.keep = tl->keep, rt.keep_n = tl->keep_n;
  show_size(want);
  if (to) {
    const int r = dup_file(fn, cp, want, crc, arc, verbose, nthr, st, raw, rawfn, *to);
    cp.Quit();
    return r;
  }
  int rc = decompress2(fn, arc, rest, verbose, nthr, st, raw, rawfn, tl ? &rt : nullptr, nullptr);
  if (!rc && tl) {
    out.clear(), rc = dup_pieces(fn, cp, want, crc, rest, rt, tl);
    rest.Init(), rt.c.clear();  // (their blocks tl's now)
  } else if (!rc) {
    // (the output's length: the rest's and the copies', each checked to
    // fit before it is added)
    const u64 lim = (u64)1 << 56;
    u64 tot = rest.size(), g = 0;
    for (const PjCopy& c : cp) {
      if (c.at > rest.size() - g || c.len < 1 || c.len > lim - tot) {
        rc = 1;
        break;
      }
      g += c.at, tot += c.len;
    }
    if (rc || tot != want) {
      say("pjpg: %s: corrupt stream: copies that do not fit the rest of the input\n", fn);
      rc = 1;
    } else if ((u64)(size_t)tot != tot) {
      say("pjpg: %s: an output of %" PRIu64 " bytes, more than this machine's memory takes\n", fn, tot);
      rc = 1;
    }
    if (!rc) {
      out.clear();
      out.reserve((size_t)tot);  // (no reallocation: the copies read the output as it is written)
      size_t r = 0;
      for (const PjCopy& c : cp) {
        const size_t gap = (size_t)c.at, len = (size_t)c.len;
        const u64 dist = c.from;
        out.append(rest.p + r, gap), r += gap;
        const size_t at = out.size();
        if (dist < 1 || dist > at) {
          say("pjpg: %s: corrupt stream: a copy of bytes before the output's start\n", fn);
          rc = 1;
          break;
        }
        for (size_t k = 0; k < len;) {  // (in steps of the distance at most: an overlap repeats what is there)
          const size_t s = Min<size_t>(len - k, (size_t)dist);
          out.append(out.p + at + k - (size_t)dist, s), k += s;
        }
      }
      if (!rc) {
        out.append(rest.p + r, rest.size() - r);
        Crc32 cr;
        cr.Init();
        if (cr.upd(0, out.p, out.size()) != crc) {
          say("pjpg: %s: corrupt stream: the output's CRC-32 is not the input's\n", fn);
          rc = 1;
        }
      }
    }
  }
  rest.Quit(), cp.Quit(), rt.drop(), rt.c.Quit();
  return rc;
}

// decompressing an archive: in kLevelSql's frame (version 115), the
// archive after its lengths decompressed (decompress_dup()), and the input
// made from the rest of its output and the table at its end (pj_sql_back())
static int decompress_sql(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, Stats& st,
                          const Buf<u8>* raw, const char* rawfn, Tail* ot, OutPlace* to) {
  const size_t n = in.size();
  if (n < 6 || memcmp(in.p, kMagic, 4) || in.p[4] < 115 || in.p[4] > kVersion || in.p[5] != kLevelSql)
    return decompress_dup(fn, in, out, verbose, nthr, st, raw, rawfn, ot, to);
  size_t q = 6;
  u64 tl = 0, want = 0;
  if (!get_vu(in.p, q, n, tl) || !get_vu(in.p, q, n, want) || q + 4 > n || tl < 1) {
    say("pjpg: %s: corrupt stream: a frame of SQLite databases that does not fit the archive\n", fn);
    return 1;
  }
  const u32 crc = (u32)get_le(in.p + q, 4);
  q += 4;
  Buf<u8> arc, rest;  // (arc: the archive's rest, where it is)
  view(arc, in.p + q, n - q), rest.Init();
  show_size(want);
  int rc = decompress_dup(fn, arc, rest, verbose, nthr, st, raw, rawfn, nullptr, nullptr);
  if (!rc) {
    Buf<PjSqlDb> db;
    Buf<PjChain> ch;
    Buf<u32> pg;
    db.Init(), ch.Init(), pg.Init();
    // (the input's length at most the rest's and 4 bytes of each page of
    // a chain, all but its last holding 476 bytes at least, and 8 of each
    // chain, 4 bytes of the table at least)
    const size_t m = tl <= rest.size() ? rest.size() - (size_t)tl : 0;
    if (tl > rest.size() || want > m + m / 64 + 2 * tl + 64 ||
        !sql_untable(rest.p + m, (size_t)tl, want, db, ch, pg) || !pj_sql_back(rest.p, m, want, db, ch, pg, out)) {
      say("pjpg: %s: corrupt stream: SQLite databases' chains that do not fit the input\n", fn);
      rc = 1;
    } else {
      Crc32 cr;
      cr.Init();
      if (cr.upd(0, out.p, out.size()) != crc) {
        say("pjpg: %s: corrupt stream: the output's CRC-32 is not the input's\n", fn);
        rc = 1;
      }
    }
    db.Quit(), ch.Quit(), pg.Quit();
  }
  rest.Quit();
  return rc;
}

// decompressing an archive: in kLevelOgg's frame (version 116), the
// archive after its lengths decompressed (decompress_sql()), and the input
// made from the rest of its output and the table at its end (ogg_back())
static int decompress(const char* fn, const Buf<u8>& in, Buf<u8>& out, bool verbose, int nthr, Stats& st,
                      const Buf<u8>* raw, const char* rawfn, Tail* ot, OutPlace* to) {
  const size_t n = in.size();
  if (n < 6 || memcmp(in.p, kMagic, 4) || in.p[4] < 116 || in.p[4] > kVersion || in.p[5] != kLevelOgg)
    return decompress_sql(fn, in, out, verbose, nthr, st, raw, rawfn, ot, to);
  size_t q = 6;
  u64 tl = 0, want = 0;
  if (!get_vu(in.p, q, n, tl) || !get_vu(in.p, q, n, want) || q + 4 > n || tl < 1) {
    say("pjpg: %s: corrupt stream: a frame of Ogg pages' headers that does not fit the archive\n", fn);
    return 1;
  }
  const u32 crc = (u32)get_le(in.p + q, 4);
  q += 4;
  Buf<u8> arc, rest;  // (arc: the archive's rest, where it is)
  view(arc, in.p + q, n - q), rest.Init();
  show_size(want);
  int rc = decompress_sql(fn, arc, rest, verbose, nthr, st, raw, rawfn, nullptr, nullptr);
  if (!rc) {
    // (the input's length at most the rest's and 282 bytes for each header,
    // each taking 3 bytes of the table at least)
    const size_t m = tl <= rest.size() ? rest.size() - (size_t)tl : 0;
    if (tl > rest.size() || want > m + 94 * tl || !ogg_back(rest.p, m, rest.p + m, (size_t)tl, want, out)) {
      say("pjpg: %s: corrupt stream: Ogg pages' headers that do not fit the input\n", fn);
      rc = 1;
    } else {
      Crc32 cr;
      cr.Init();
      if (cr.upd(0, out.p, out.size()) != crc) {
        say("pjpg: %s: corrupt stream: the output's CRC-32 is not the input's\n", fn);
        rc = 1;
      }
    }
  }
  rest.Quit();
  return rc;
}

// (d) An archive after other bytes: a preview image put before it (cat,
// copy /b), which an image viewer shows, ignoring the bytes after its end,
// while pjpg d finds the archive, as an archive's own reader finds one after
// a self-extractor's code. A frame's table (Ogg's 0, SQLite's 1, copies' 2,
// RAW's 3, segments' 4) at p, n bytes to the input's end, its first four
// bytes not looked at: its kind, the place in *in where the archive inside
// it begins (a segmented one's first segment) and in *len its length; -1
// where no frame's table begins at p, its numbers do not fit the input or
// *in would be past stop (the table read no further). With anyv its version
// byte not looked at either
static int arc_frame(const u8* p, size_t n, size_t stop, bool anyv, size_t& in, size_t& len) {
  if (n < 6 || (!anyv && (p[4] < kVersionMin || p[4] > kVersion))) return -1;
  const u8 v = anyv ? kVersion : p[4], l = p[5];
  size_t q = 6;
  if ((l == kLevelOgg && v >= 116) || (l == kLevelSql && v >= 115) || (l == kLevelDup && v >= 104)) {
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
    const u64 tot = get_le(p + 6, 8), m = get_le(p + 18, 4);
    if (m < 1 || m > (n - 22) / 8 || 22 + 8 * m > stop) return -1;
    u64 sum = 0;
    for (u64 i = 0; i < m; i++) {
      const u64 x = get_le(p + 22 + 8 * i, 8);
      if (x > tot - sum) return -1;
      sum += x;
    }
    if (sum != tot) return -1;
    in = 22 + 8 * (size_t)m, len = n - in;
    return 3;
  }
  if (l == kLevelSegs) {
    if (n < 10) return -1;
    const u64 nj = get_le(p + 6, 4);
    if (nj < 2 || nj > (n - 10) / 16 || 10 + 16 * nj > stop) return -1;
    size_t at = 10 + 16 * (size_t)nj;
    in = at, len = 0;
    for (size_t i = 0; i < nj; i++) {
      const u64 x = get_le(p + 18 + 16 * i, 8);
      if (x > n - at) return -1;
      if (!i) len = (size_t)x;
      at += (size_t)x;
    }
    return at == n ? 4 : -1;
  }
  return -1;
}

// whether an archive begins at p, n bytes to the input's end, by what can be
// checked without decoding it: its first six bytes, a frame's table and the
// archive inside it (frames nest in decompress()'s order: of kind k or
// after), a segmented one's table to the input's end, a stored one's CRC-32
// (left: the bytes the search's CRCs may still read; none where one would
// read more)
static bool arc_at(const u8* p, size_t n, int k, u64& left) {
  if (n < 6 || memcmp(p, kMagic, 4) || p[4] < kVersionMin || p[4] > kVersion) return false;
  size_t in = 0, len = 0;
  const int f = arc_frame(p, n, n, false, in, len);
  if (f >= 0) return f >= k && arc_at(p + in, len, f + 1, left);
  const u8 v = p[4], l = p[5];
  if (l == kLevelStored) {
    if (n < 10 || n > left) return false;
    left -= n;
    Crc32 c;
    c.Init();
    return c.upd(0, p + 6, n - 10) == (u32)get_le(p + n - 4, 4);
  }
  // (a run's: its level byte less the bands' and trials' flags, coro.inc)
  const int fl = (v >= 101 ? kLevelBands : 0) | (v >= 117 ? kLevelVc : 0), lev = l & ~fl;
  return lev == Lv3::id || lev == (Lv3::id | kLevelRaw);
}

// where the archive begins in the n bytes at p, which do not begin with
// kMagic: the first place holding kMagic where arc_at() finds one; 0 where
// there is none, and where it is the archive inside a frame of the input
// whose own first six bytes have one damaged, so that it would give a part
// of the output alone (*bad that frame's place, else SIZE_MAX): a place
// before it holding kMagic and a version (its level byte damaged), or a
// frame's table whose archive it is, one of kMagic's bytes or the version
// differing. The CRCs of stored archives' heads found read 64 times the
// input at most: an input full of such heads, each one's bytes going on to
// its end, would take time by its length's square
static size_t arc_find(const u8* p, size_t n, size_t& bad) {
  bad = SIZE_MAX;
  u64 left = (u64)n * 64;
  for (size_t c = 1; c + 6 <= n; c++) {
    const u8* f = (const u8*)memchr(p + c, kMagic[0], n - 5 - c);
    if (!f) break;
    c = (size_t)(f - p);
    if (memcmp(f, kMagic, 4) || !arc_at(f, n - c, 0, left)) continue;
    for (size_t s = 0; s < c; s++) {
      const int d = (p[s] != kMagic[0]) + (p[s + 1] != kMagic[1]) + (p[s + 2] != kMagic[2]) + (p[s + 3] != kMagic[3]) +
                    (p[s + 4] < kVersionMin || p[s + 4] > kVersion);
      size_t in = 0, len = 0;
      if (!d || (d == 1 && arc_frame(p + s, n - s, c - s, true, in, len) >= 0 && s + in == c)) {
        bad = s;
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

// b's bytes and t's after them as file fn (OutFile, outf.inc)
static bool write_file(const char* fn, const Buf<u8>& b, const Tail& t) {
  OutFile f;
  f.Init();
  return f.make(fn) && f.finish(0, b, t);
}

// (c's -thumb) the picture of in's first images (thumb.inc) into out, r
// what it is: false where memory ran short (why said)
static bool thumb_run(const char* fn, const Buf<u8>& in, const ThumbOpt& o, Buf<u8>& out, ThumbInfo& r) {
  ErrTrap t;
  if (setjmp(t.jb)) {
    say("pjpg: %s: no thumbnail: %s\n", fn, t.why);
    return false;
  }
  err_push(t);
  thumb_make(in.p, in.size(), o, out, r);
  err_pop(t);
  return true;
}

static int usage() {
  fputs(
      "pjpg - lossless JPEG recompressor\n"
      "  pjpg c [-v] [-q] [-s] [-b] [-y] [-t N] [-r RAW]\n"
      "         [-thumb FILE[:WxH[,CxR]]] IN OUT                 compress\n"
      "  pjpg d [-v] [-q] [-t N] [-r RAW] IN OUT                 decompress\n"
      "        (IN may hold other bytes before the archive, such as a preview\n"
      "        image put in front of it: the archive is found after them)\n"
      "  pjpg t [-v] [-q] [-s] [-b] [-t N] [-r RAW] IN           compress, decompress in memory, compare\n"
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
      "  -y:   the archive decompressed in memory and compared with IN before\n"
      "        it is written (one that does not give IN back: IN stored as it\n"
      "        is instead, with a note; with -r, nothing written)\n"
      "  -r RAW: the bytes pjpg has no model of its own for (all but images,\n"
      "        their headers and ICC profiles) written to RAW as they are, not\n"
      "        coded, for another compressor; d reads them from RAW (t: kept in\n"
      "        memory, nothing written)\n"
      "  -thumb FILE[:WxH[,CxR]]: a JPEG thumbnail of IN's first image written to\n"
      "        FILE, W by H pixels at most (default 160x120), its shape kept; with\n"
      "        CxR a sheet of the first C times R images, C across and R down\n"
      "        (thumbnails inside images are not counted, and are used where they\n"
      "        have that size)\n",
      stderr);
  return 2;
}

static int main1(int argc, char** argv) {
  if (argc < 3) return usage();
  char mode = argv[1][0];
  if (argv[1][1]) return usage();
  int i = 2, nthr = Min(ncpu(), 8);
  bool verbose = false, whole = false, verify = false, quiet = false;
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
    else if (!strcmp(argv[i], "-b") && mode != 'd')
      pj_bands = true;
    else if (!strcmp(argv[i], "-s"))
      whole = true;
    else if (!strcmp(argv[i], "-y") && mode != 'd' && mode != 't')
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
  } else if (mode == 'c' || mode == 'd') {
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
  if (mode == 'd' && rawfn && std_name(rawfn) && std_name(fin)) {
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
  Buf<u8> in, out, back, raw;
  in.Init(), out.Init(), back.Init(), raw.Init();
  if (!read_file(fin, in)) {
    say("pjpg: cannot read %s\n", shown(fin));
    return 2;
  }
  if (rawfn && mode == 'd' && !read_file(rawfn, raw)) {
    say("pjpg: cannot read %s\n", shown(rawfn));
    return 2;
  }
  fin = shown(fin);  // (from here on in messages alone)
  if (rawfn && mode == 'd') rawfn = shown(rawfn);
  // (d: the archive after other bytes, arc_find(); in arc)
  Buf<u8> arc;
  view(arc, in.p, in.size());
  size_t skip = 0;
  if (mode == 'd' && (in.size() < 4 || memcmp(in.p, kMagic, 4))) {
    size_t bad = SIZE_MAX;
    skip = arc_find(in.p, in.size(), bad);
    if (bad != SIZE_MAX) {
      say("pjpg: %s: corrupt stream: the first bytes of the archive at byte %zu damaged\n", fin, bad);
      return 1;
    }
    view(arc, in.p + skip, in.size() - skip);
  }
  Stats st;
  st.Init();
  st.rawm = rawfn != nullptr;
  // (the output's bytes, and RAW's, after those in out and raw: the
  // segments' archives or outputs, the input stored, written as they are)
  Tail tl, rtl;
  tl.Init(), rtl.Init();
  tl.keep = in.p, tl.keep_n = in.size();
  PjSrc src;  // (c: the input)
  src.Init(), src.add(in.p, in.size());
  // (the progress line where stderr is a terminal)
#ifdef _WIN32
  const bool tty = _isatty(_fileno(stderr)) != 0;
#else
  const bool tty = isatty(2) != 0;
#endif
  const bool show = tty && !quiet;
  // (the output's file, and c's RAW, their bytes put in them as they are
  // made: but -y's archive, decompressed in memory first)
  static OutFile of, rf;
  OutPlace to;
  static OutArc oa;
  of.Init(), rf.Init(), to.Init(&of), oa.Init(&of, &rf);
  for (int k = 0; k < 2; k++) {
    const char* const f = k ? fout : mode == 'c' ? rawfn : nullptr;
    if (f && !(k ? of : rf).make(f)) {
      say("pjpg: cannot write %s\n", f);
      return 2;
    }
  }
  const bool stream = of.on && !verify && (!rawfn || rf.on);
  if (show) show_begin(mode == 'd' ? "decompressing" : "compressing", mode == 'd' ? arc.size() : 0, mode == 'd' ? 0 : in.size());
  u64 t0 = now_ms();
  int rc = mode == 'd' ? decompress(fin, arc, out, verbose, nthr, st, rawfn ? &raw : nullptr, rawfn, &tl, of.on ? &to : nullptr)
                       : compress(fin, src, out, verbose, nthr, whole, st, rawfn ? &raw : nullptr, stream ? nullptr : &tl,
                                  rawfn && !stream ? &rtl : nullptr, stream ? &oa : nullptr);
  u64 t1 = now_ms();
  if (rc || verbose) show_end();
  if (rc) return 1;
  if (verbose) st.report(stderr);
  if (mode == 't' || verify) tl.flat(out), rtl.flat(raw);  // (to be decompressed in memory)
  char rs[48] = "";  // (-r: RAW's bytes too)
  if (rawfn) snprintf(rs, sizeof rs, " + RAW %" PRIu64, (u64)raw.size() + rtl.n + oa.rat);
  if ((mode == 't' || verify) && show) {
    if (show_.on)
      show_what(mode == 't' ? "testing" : "verifying", out.size(), in.size());
    else
      show_begin(mode == 't' ? "testing" : "verifying", out.size(), in.size());
  }
  if (mode == 't') {
    Stats sb;
    sb.Init();
    const int rd = decompress("(memory)", out, back, false, nthr, sb, rawfn ? &raw : nullptr, "(RAW in memory)", nullptr, nullptr);
    show_end();
    if (rd) return 1;
    u64 t2 = now_ms();
    bool same = back.size() == in.size() && (!in.size() || !memcmp(back.p, in.p, in.size()));
    say("%s: %zu -> %zu%s, c %" PRIu64 " ms, d %" PRIu64 " ms, %s\n", fin, in.size(), out.size(), rs, t1 - t0,
        t2 - t1, same ? "ok" : "MISMATCH");
    return same ? 0 : 1;
  }
  char vs[64] = "";  // (-y: the time it took; d: the bytes before the archive)
  if (skip) snprintf(vs, sizeof vs, ", the archive after %zu bytes", skip);
  if (verify) {
    // the archive decompressed in memory and compared before it is written;
    // one that does not give the input back stored instead (store()),
    // but with -r, whose archive is never stored: nothing written then
    Stats sb;
    sb.Init();
    const bool ok = !decompress("(memory)", out, back, false, nthr, sb, rawfn ? &raw : nullptr, "(RAW in memory)", nullptr, nullptr) &&
                    back.size() == in.size() && (!in.size() || !memcmp(back.p, in.p, in.size()));
    back.Quit(), back.Init();
    show_end();
    if (!ok && rawfn) {
      say("pjpg: %s: the archive does not decompress to the input: nothing written\n", fin);
      return 1;
    }
    if (!ok) {
      say("pjpg: %s: the archive does not decompress to the input: stored as it is instead\n", fin);
      store(src, out, &tl);
    }
    snprintf(vs, sizeof vs, ok ? ", verified in %" PRIu64 " ms" : ", stored (%" PRIu64 " ms)", now_ms() - t1);
  }
  show_end();
  oa.h.Quit();
  if (rawfn && mode != 'd' && !rf.finish(oa.rat, raw, rtl)) {
    say("pjpg: cannot write %s\n", rawfn);
    return 2;
  }
  to.n += oa.at;  // (c's)
  if (!of.finish(to.n, out, tl)) {
    say("pjpg: cannot write %s\n", fout);
    return 2;
  }
  int rt = 0;  // (-thumb's: the archive is whole without it)
  say("%s: %zu -> %" PRIu64 "%s, %" PRIu64 " ms%s\n", fin, in.size(), (u64)out.size() + tl.n + to.n, mode == 'd' ? "" : rs,
      t1 - t0, vs);
  if (th.fn) {
    Buf<u8> pic;
    pic.Init();
    ThumbInfo r;
    Tail none;
    none.Init();
    t0 = now_ms();
    if (!thumb_run(fin, in, th, pic, r))
      rt = 1;
    else if (!r.n)
      say("pjpg: %s: no image for a thumbnail: %s not written\n", fin, th.fn);
    else if (!write_file(th.fn, pic, none)) {
      say("pjpg: cannot write %s\n", th.fn);
      rt = 2;
    } else {
      char hs[48] = "";
      if (r.held) snprintf(hs, sizeof hs, r.n == 1 ? " (its own thumbnail)" : " (%zu by their own thumbnails)", r.held);
      say("%s: %dx%d, %zu bytes, %zu image%s%s, %" PRIu64 " ms\n", th.fn, r.w, r.h, pic.size(), r.n, r.n == 1 ? "" : "s", hs,
          now_ms() - t0);
    }
  }
  return rt;
}

}  // namespace pj

int main(int argc, char** argv) { return pj::main1(argc, argv); }
