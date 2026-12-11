// pjpg: a lossless JPEG recompressor -- its command line and file drivers.
// All the rest is pjpg.inc.
//
//   pjpg c [-v] IN OUT    compress
//   pjpg d [-v] IN OUT    decompress
//   pjpg t [-v] IN        compress, decompress in memory, compare
//   pjpg a OUT IN         as c (the argument order IDX/opt.pl uses)
#include "pjpg.inc"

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

// what the -v statistics say: the bits of each stage
template <class C>
static void report(C& c, FILE* f) {
  u64 tot = 0;
  for (int s = 0; s < STG_N; s++) tot += c.tc_bits[s];
  fprintf(f, "  parts: %" PRIu64 " JPEG (%" PRIu64 " bytes, %" PRIu64 " nested, %" PRIu64 " cut; %" PRIu64
          " texts), %" PRIu64 " raw bytes, %" PRIu64 " candidates rejected\n",
          c.st_jpeg, c.st_jpeg_bytes, c.st_nested, c.st_cut, c.st_text, c.st_raw_bytes, c.st_rejected);
  for (int s = 0; s < STG_N; s++)
    if (c.tc_bits[s])
      fprintf(f, "  %-18s %12" PRIu64 " bytes  %10" PRIu64 " symbols\n", kStage[s], (c.tc_bits[s] >> 16) / 8,
              c.tc_syms[s]);
  fprintf(f, "  %-18s %12" PRIu64 " bytes\n", "total", (tot >> 16) / 8);
}

// Runs coroutine type C over the bytes in, appending what it writes to out.
// 0, or 1 after an error (its note printed)
template <class C>
static int run(const char* name, const Buf<u8>& in, Buf<u8>& out, bool verbose, u64* depth) {
  C* c = coro_new<C>();
  PjArgs a;
  a.Init();
  a.name = name;
  a.verbose = verbose;
  a.size = in.size();  // (decompressing, unused)
  c->Init(&a);
  const uint kIo = 1 << 16, kFeed = 1 << 20;
  u8* ob = (u8*)mem_alloc(kIo);
  size_t pos = 0;
  c->addout(ob, kIo);
  uint r = drive(
      *c,
      [&]() {
        size_t l = Min(in.size() - pos, (size_t)kFeed);
        if (!l) c->f_quit = 1;
        c->addinp((u8*)in.p + pos, (uint)l);
        pos += l;
      },
      [&](bool more) {
        uint l = c->getoutsize();
        out.append(c->outbeg, l);
        if (more) c->addout(ob, kIo);
      },
      [&](uint code) {
        if (code == kYieldStats && verbose)
          report(*c, stderr);
        else if (code == kYieldFail)
          fputs(c->note, stderr);
      });
  if (depth) *depth = c->depth;
  c->Quit();
  coro_free(c);
  mem_free(ob);
  return r == kYieldEnd ? 0 : 1;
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
      "  pjpg c [-v] IN OUT    compress\n"
      "  pjpg d [-v] IN OUT    decompress\n"
      "  pjpg t [-v] IN        compress, decompress in memory, compare\n",
      stderr);
  return 2;
}

static int main1(int argc, char** argv) {
  if (argc < 3) return usage();
  char mode = argv[1][0];
  if (argv[1][1]) return usage();
  int i = 2;
  bool verbose = false;
  if (i < argc && !strcmp(argv[i], "-v")) verbose = true, i++;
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
  u64 t0 = now_ms(), depth = 0;
  int st;
  if (mode == 'd')
    st = run<Decompressor>(fin, in, out, verbose, &depth);
  else
    st = run<Compressor>(fin, in, out, verbose, &depth);
  u64 t1 = now_ms();
  if (st) return 1;
  if (mode != 'd' && out.size() > in.size() + kStoredExtra) pj_store(in.p, in.size(), out);  // (coro.inc)
  if (verbose) fprintf(stderr, "  coroutine: %" PRIu64 " bytes of stack copied out at a yield, at most\n", depth);
  if (mode == 't') {
    if (run<Decompressor>("(memory)", out, back, false, nullptr)) return 1;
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
