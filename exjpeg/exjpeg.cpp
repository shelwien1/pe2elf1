// exjpeg - lossless conversion of decoded-JPEG BMPs back to JPEG + difference metainfo
//   exjpeg c [options] input.bmp output.jpg [output.dif]
//   exjpeg d [options] output.jpg [output.dif] restored.bmp
#define __USE_MINGW_ANSI_STDIO 1 // old Windows libraries don't know %zu
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif
#ifdef __AVX2__
#include <immintrin.h>
#endif

// All of the code is local to this file. (Without that the static arrays inside of inline functions would be
// stored in Windows executables, instead of just getting reserved.)
namespace {

// the order matters: later files use the earlier ones
// clang-format off
#include "common.inc"
#include "tables.inc"
#include "model.inc"
#include "jpegfile.inc"
#include "solver.inc"
#include "analyze.inc"
#include "bmp.inc"
#include "coder.inc"
#include "olsdef.inc"
#include "ols.inc"
#include "residual.inc"
#include "meta.inc"
#include "search.inc"
// clang-format on

const char g_name[] = "exjpeg";
const int g_error = 1;
static int cpus() {
#ifdef _WIN32
  SYSTEM_INFO s;
  GetSystemInfo(&s);
  return int(s.dwNumberOfProcessors);
#else
  return int(sysconf(_SC_NPROCESSORS_ONLN));
#endif
}
int g_threads = iclamp(cpus(), 1, 16);
int g_verbose = 0;
static int o_effort = 1;
static bool o_force = false;

static bool is_file(const char *name, struct stat &s) { return !stat(name, &s) && (s.st_mode & S_IFMT) == S_IFREG; }

static void load(const char *name, Bytes &b) {
  FILE *f = fopen(name, "rb");
  if(!f)
    fail("cannot open ", name);
  struct stat s;
  b.reserve(is_file(name, s) ? size_t(s.st_size) + 1 : 1 << 16); // (one more: no second allocation to find the end)
  for(size_t k; (k = fread(b.p + b.n, 1, b.cap - b.n, f)) > 0;)
    if((b.n += k) == b.cap)
      b.reserve(b.cap * 2);
  bool e = ferror(f) != 0;
  fclose(f);
  if(e)
    fail("cannot read ", name);
}
static void discard(const char *name) {
  struct stat s;
  if(name && is_file(name, s)) // (not a device)
    remove(name);
}
// other: is of no use if this file can't be written
static void save(const char *name, const byte *p, size_t n, const char *other = nullptr) {
  FILE *f = fopen(name, "wb");
  if(!f) {
    discard(other);
    fail("cannot create ", name);
  }
  bool ok = fwrite(p, 1, n, f) == n;
  ok &= fclose(f) == 0;
  if(!ok) {
    discard(name);
    discard(other);
    fail("cannot write ", name);
  }
}
static bool same_file(const char *a, const char *b) {
#ifdef _WIN32
  char x[_MAX_PATH], y[_MAX_PATH];
  return _fullpath(x, a, _MAX_PATH) && _fullpath(y, b, _MAX_PATH) && !_stricmp(x, y);
#else
  struct stat s, t;
  return is_file(a, s) && is_file(b, t) && s.st_dev == t.st_dev && s.st_ino == t.st_ino;
#endif
}
// a failed write would destroy the input
static void check_output(const char *out, const char *in) {
  if(out && in && same_file(out, in))
    fail("the output would overwrite the input: ", out);
}
// both or none of them
static void save_both(const char *jpg, const Bytes &j, const char *dif, const Bytes &d) {
  struct stat s;
  const bool old = !stat(dif, &s);
  if(!old || is_file(dif, s)) { // can it be created?
    FILE *f = fopen(dif, "ab");
    if(!f)
      fail("cannot create ", dif);
    fclose(f);
  }
  if(same_file(jpg, dif)) {
    if(!old)
      discard(dif);
    fail("both output files are the same: ", dif);
  }
  save(jpg, j.p, j.n, old ? nullptr : dif);
  save(dif, d.p, d.n, jpg);
}

// .dif file: header (magic, CRC32 of the JPEG), then the metainfo
static const byte DIF_MAGIC[4] = {'E', 'X', 'J', 'D'};
enum { DIF_HEADER = 8 };

// metainfo: version, CRC32 of the BMP, coded fields and residual; it's appended to o
static void pack_meta(const Params &JP, const Coefs *JK, Bmp B, Meta M, byte *samples, const View &pred, u32 crc, Bytes &o) {
  // with and without prediction; the latter wins when there is (almost) nothing to correct
  const size_t start = o.n;
  size_t first = 0;
  for(int v = 1; v <= META_VERSION; v++) {
    const size_t at = o.n;
    byte h[5] = {byte(v)};
    Bmp::p32(h + 1, crc);
    o.add(h, 5);
    Coder C(o);
    MetaCodec K(C);
    Params P = JP;
    K.fields(P, B, M);
    K.extra(B);
    K.residual(v, samples, pred, JP, JK, B.W, B.H, M.ox, M.oy);
    C.flush();
    if(v == 1)
      first = o.n - at;
    else if(o.n - at < first) {
      o.n -= first;
      memmove(o.p + start, o.p + at, o.n - start);
    } else
      o.n = at;
    bool same = true;
    for(int y = 0; y < B.H && same; y++)
      same = !memcmp(samples + size_t(y) * B.W * JP.nc, pred.row(y), size_t(B.W) * JP.nc);
    if(same)
      break;
  }
}

struct Restored {
  JpegImage J;
  Bmp B;
  Meta M;
  Buf<byte> full, px; // decoded JPEG, samples of the BMP
  View pred;          // the part of full which belongs to px
  Bytes file;
  size_t meta = 0;
  int version = 0;
  u32 crc = 0;
};

// dif: n bytes of a .dif file, or nullptr
static void restore(const byte *jpg, size_t jn, const byte *dif, size_t n, Restored &R) {
  JpegImage &J = R.J;
  Bmp &B = R.B;
  Meta &M = R.M;
  read_jpeg(jpg, jn, J);
  const byte *m = J.meta.p;
  R.meta = J.meta.n;
  if(dif) {
    if(n < 13 || memcmp(dif, DIF_MAGIC, 4))
      fail("not an exjpeg .dif file");
    if(Bmp::g32(dif + 4) != crc32(jpg, jn))
      fail("the .dif file belongs to a different JPEG");
    m = dif + DIF_HEADER;
    R.meta = n - DIF_HEADER;
  } else if(!R.meta)
    fail("no exjpeg metainfo inside of the JPEG (separate .dif file?)");
  if(R.meta < 6 || m[0] < 1 || m[0] > META_VERSION)
    fail("unsupported metainfo version");
  R.version = m[0];
  R.crc = Bmp::g32(m + 1);
  Coder C(m, R.meta, 5);
  MetaCodec K(C);
  K.fields(J.P, B, M);
  R.file.reserve(B.total());
  R.file.n = B.total();
  B.f = R.file.p;
  K.extra(B);
  const int nc = J.P.nc;
  predict(J.P, J.K, R.full);
  R.pred = {&R.full[(size_t(M.oy) * J.P.W + M.ox) * nc], size_t(J.P.W) * nc};
  R.px.resize(size_t(B.W) * B.H * nc);
  K.residual(R.version, R.px.p, R.pred, J.P, J.K, B.W, B.H, M.ox, M.oy);
  B.put(R.px.p, nc);
  if(crc32(R.file.p, R.file.n) != R.crc)
    fail("checksum mismatch, the files are damaged");
}

// one line about the decoder; ql, qc as in QualityText
static void print_model(const Params &P, int ql, int qc, int ox, int oy) {
  const bool ycc = P.nc == 3 && P.color != COL_RGB;
  printf("  %s, quality %s", col_name[P.color], QualityText(P, ql, qc).s);
  if(ql == 0 || (ycc && qc == 0))
    printf(" (~ = custom table, nearest standard quality)");
  printf(", idct %s", idct_name[P.idct]);
  if(ycc)
    printf(", chroma %dx%d%s%s", P.hs, P.vs, P.hs * P.vs > 1 ? " " : "", P.hs * P.vs > 1 ? ups_name[P.ups] : "");
  if(ox | oy)
    printf(", grid offset %d,%d", ox, oy);
  printf("\n");
}

// differences between the BMP and the decoded JPEG
struct Diff {
  size_t n = 0, ch[3] = {0, 0, 0}, size[3] = {0, 0, 0};
  int most = 0;
  explicit Diff(const Restored &R) {
    const int nc = R.J.P.nc, S = R.B.W * nc;
    for(int y = 0; y < R.B.H; y++)
      for(int i = 0; i < S; i++)
        if(int d = abs(R.px[size_t(y) * S + i] - R.pred.row(y)[i])) {
          n++;
          ch[i % nc]++;
          size[min(d, 3) - 1]++;
          most = max(most, d);
        }
  }
};

static void print_info(const Restored &R, const Diff &D, size_t jpg, bool sep) {
  const Params &P = R.J.P;
  const Bmp &B = R.B;
  const bool rgb = P.color == COL_RGB;
  const char *const cn[3] = {rgb ? "R" : "Y", rgb ? "G" : "Cb", rgb ? "B" : "Cr"};
  printf("  bmp: %dx%d, %d bits%s, %s, header %zu bytes", B.W, B.H, B.bpp, R.M.gray3 ? " (gray, R=G=B)" : "", B.topdown ? "top-down" : "bottom-up", B.pre);
  if(B.padded())
    printf(", nonzero row padding");
  if(B.bpp == 32) {
    if(B.flat_alpha())
      printf(", alpha %d", B.row(0)[3]);
    else
      printf(", alpha channel");
  }
  if(B.suf)
    printf(", %zu bytes after the image", B.suf);
  printf(", crc32 %08x\n", R.crc);
  printf("  jpeg: %dx%d, %d component%s, %.3f bits per pixel\n", P.W, P.H, P.nc, P.nc > 1 ? "s" : "", jpg * 8.0 / (double(P.W) * P.H));
  printf("  metainfo: %zu bytes, version %d (%s prediction), %s\n", R.meta, R.version, R.version > 1 ? "with" : "without", sep ? "separate file" : "inside of the JPEG");
  for(int c = 0; c < P.nc; c++) {
    const Coefs &K = R.J.K[c];
    size_t nz = 0;
    int mx = 0;
    for(size_t i = 0; i < K.d.n; i++)
      if(int v = K.d[i])
        nz++, mx = max(mx, abs(v));
    printf("  %-2s: %dx%d blocks, %zu of %zu coefficients nonzero (%.2f%%), max %d\n", cn[c], K.bw, K.bh, nz, K.d.n, 100.0 * nz / K.d.n, mx);
  }
  // quantization tables side by side, equal ones only once
  int t[3], nt = 0, w = 1;
  char name[3][16] = {};
  for(int c = 0; c < P.nc; c++) {
    int k = 0;
    while(k < nt && memcmp(P.q[t[k]], P.q[c], sizeof P.q[c]))
      k++;
    if(k == nt)
      t[nt++] = c;
    else
      strcat(name[k], ",");
    strcat(name[k], cn[c]);
    for(int v : P.q[c])
      w = max(w, snprintf(nullptr, 0, "%d", v));
  }
  printf("  quantization:");
  for(int k = 0; k < nt; k++) {
    const int c = rgb ? 0 : t[k], q = std_quality(P.q[t[k]], c);
    printf("%s %s %s %d", k ? ";" : "", name[k], q ? "quality" : "custom, nearest to quality", q ? q : near_quality(P.q[t[k]], c));
  }
  printf("\n");
  for(int y = 0; y < 8; y++) {
    printf("   ");
    for(int k = 0; k < nt; k++) {
      if(k)
        printf("   ");
      for(int x = 0; x < 8; x++)
        printf(" %*d", w, P.q[t[k]][y * 8 + x]);
    }
    printf("\n");
  }
  if(D.n) {
    printf("  differences:");
    if(P.nc == 3)
      printf(" R %zu, G %zu, B %zu;", D.ch[0], D.ch[1], D.ch[2]);
    printf(" by size: 1: %zu, 2: %zu, 3+: %zu, max %d\n", D.size[0], D.size[1], D.size[2], D.most);
  }
}

static int cmd_d(const char *in, const char *dif, const char *out) {
  check_output(out, in);
  check_output(out, dif);
  Bytes j, d;
  load(in, j);
  if(dif)
    load(dif, d);
  Restored R;
  restore(j.p, j.n, d.p, d.n, R);
  save(out, R.file.p, R.file.n);
  const Params &P = R.J.P;
  const Diff D(R);
  printf("%s: %zu -> %zu bytes", in, j.n + d.n, R.file.n);
  if(dif)
    printf(" (jpeg %zu, dif %zu)\n", j.n, d.n);
  else
    printf(" (metainfo %zu)\n", R.meta);
  print_model(P, std_quality(P.q[0], 0), std_quality(P.q[P.nc > 1], 1), R.M.ox, R.M.oy);
  printf("  %zu of %zu samples corrected, checksum ok\n", D.n, R.px.n);
  if(g_verbose) {
    print_info(R, D, j.n, dif != nullptr);
    printf("  time: %.3f s\n", now() - g_start);
  }
  return 0;
}

static int cmd_c(const char *in, const char *out, const char *dif) {
  check_output(out, in);
  check_output(dif, in);
  Bytes f, jpg, m;
  load(in, f);
  Bmp B;
  B.parse(f.p, f.n);
  Meta M;
  M.gray3 = B.gray();
  const int nc = M.gray3 ? 1 : B.nc;
  Buf<byte> s(size_t(B.W) * B.H * nc);
  B.get(s.p, nc);
  const Analyzer &A = *Search(B.W, B.H, nc, s.p, o_effort).run().a;
  const size_t total = s.n;
  M.ox = A.ox;
  M.oy = A.oy;
  byte h[DIF_HEADER] = {};
  m.add(h, DIF_HEADER);
  pack_meta(A.P, A.K, B, M, s.p, {&A.pred[(size_t(A.oy) * A.P.W + A.ox) * nc], size_t(A.P.W) * nc}, crc32(f.p, f.n), m);
  jpg.reserve(f.n); // (usually enough)
  write_jpeg(A.P, A.K, m.p + DIF_HEADER, dif ? 0 : m.n - DIF_HEADER, jpg);
  if(dif) {
    memcpy(m.p, DIF_MAGIC, 4);
    Bmp::p32(m.p + 4, crc32(jpg.p, jpg.n));
  }
  const size_t size = jpg.n + (dif ? m.n : 0);
  // (camera pictures reach 1.4, decoded JPEGs which are mostly wrong have more than 6)
  if(A.evidence < 3.0 && (A.bad > total / 2 || size >= f.n) && !o_force) {
    fprintf(stderr, "exjpeg: %s does not look like a decoded JPEG (use -f to convert it anyway)\n", in);
    return 2;
  }
  Restored R;
  restore(jpg.p, jpg.n, dif ? m.p : nullptr, m.n, R);
  if(R.file.n != f.n || memcmp(R.file.p, f.p, f.n))
    fail("internal error: verification failed, nothing written");
  dif ? save_both(out, jpg, dif, m) : save(out, jpg.p, jpg.n);
  printf("%s: %zu -> %zu%s", in, f.n, size, dif ? "" : " bytes");
  if(dif)
    printf(" bytes (jpeg %zu, dif %zu)", jpg.n, m.n);
  else
    printf(" (metainfo %zu)", m.n - DIF_HEADER);
  printf("\n");
  print_model(A.P, A.quality[0], A.quality[1], A.ox, A.oy);
  printf("  %zu of %zu samples differ from the decoded JPEG\n", A.bad, total);
  return 0;
}

static int usage() {
  fputs("exjpeg - lossless conversion of BMPs decoded from JPEG back to JPEG\n\n"
        "  exjpeg c [options] input.bmp output.jpg [output.dif]\n"
        "  exjpeg d [options] output.jpg [output.dif] restored.bmp\n\n"
        "Without output.dif the metainfo is stored inside of the JPEG (APP15 marker).\n\n"
        "  -e<0..3>  search effort (default 1)\n"
        "  -f        convert even if the image does not look like a decoded JPEG\n"
        "  -t<n>     number of threads\n"
        "  -v        show details: of the analysis (c), of the image (d)\n",
        stderr);
  return 1;
}

} // namespace

static int run(int argc, char **argv) {
  if(argc < 2 || strlen(argv[1]) != 1 || !strchr("cd", argv[1][0]))
    return usage();
  List<const char *, 4> a;
  bool opt = true;
  for(int i = 2; i < argc; i++) {
    const char *s = argv[i];
    if(opt && !strcmp(s, "--")) {
      opt = false;
      continue;
    }
    if(!opt || s[0] != '-' || !s[1]) {
      if(a.n == 3)
        return usage();
      a.add(s);
      continue;
    }
    if(s[1] == 'v' && !s[2])
      g_verbose++;
    else if(s[1] == 'f' && !s[2])
      o_force = true;
    else if(s[1] == 'e' && s[2] >= '0' && s[2] <= '3' && !s[3])
      o_effort = s[2] - '0';
    else if(s[1] == 't' && atoi(s + 2) > 0)
      g_threads = min(int(MAX_THREADS), atoi(s + 2));
    else {
      fprintf(stderr, "exjpeg: unknown option %s\n", s);
      return usage();
    }
  }
  if(a.n < 2)
    return usage();
  if(argv[1][0] == 'c')
    return cmd_c(a[0], a[1], a.n > 2 ? a[2] : nullptr);
  return cmd_d(a[0], a.n > 2 ? a[1] : nullptr, a[a.n - 1]);
}

int main(int argc, char **argv) {
  struct Args {
    int n;
    char **v;
    int rc;
    static void go(void *p) {
      Args &A = *(Args *)p;
      A.rc = run(A.n, A.v);
    }
  } A{argc, argv, 0};
  Thread t; // the main thread of a Windows program may have a stack of only 1 MB
  if(t.start(Args::go, &A))
    t.join();
  else
    Args::go(&A);
  return A.rc;
}
