// exjpeg - lossless conversion of decoded-JPEG BMPs back to JPEG + difference metainfo
//   exjpeg c [options] input.bmp output.jpg [output.dif]
//   exjpeg d [options] output.jpg [output.dif] restored.bmp
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#ifdef __AVX2__
#include <immintrin.h>
#endif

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

int g_threads = int(std::min(16u, std::max(1u, std::thread::hardware_concurrency())));
int g_verbose = 0;
static int o_effort = 1;
static bool o_force = false;

static Bytes load(const char *name) {
  FILE *f = fopen(name, "rb");
  if(!f)
    fail(std::string("cannot open ") + name);
  Bytes b;
  b.resize(1 << 16);
  size_t n = 0, k;
  while((k = fread(&b[n], 1, b.size() - n, f)) > 0)
    if((n += k) == b.size())
      b.resize(n * 2);
  bool e = ferror(f) != 0;
  fclose(f);
  if(e)
    fail(std::string("cannot read ") + name);
  b.resize(n);
  return b;
}
static void save(const char *name, const Bytes &b) {
  FILE *f = fopen(name, "wb");
  if(!f)
    fail(std::string("cannot create ") + name);
  bool ok = fwrite(b.data(), 1, b.size(), f) == b.size();
  ok &= fclose(f) == 0;
  if(!ok) {
    remove(name);
    fail(std::string("cannot write ") + name);
  }
}
static void p32(Bytes &b, u32 v) {
  for(int i = 0; i < 4; i++)
    b.push_back(byte(v >> (i * 8)));
}

static const byte DIF_MAGIC[4] = {'E', 'X', 'J', 'D'};

// metainfo payload: version, CRC32 of the BMP, coded fields and residual
static Bytes pack_meta(const JpegImage &J, Bmp B, Meta M, const std::vector<byte> &samples, const std::vector<byte> &pred, u32 crc) {
  // with and without prediction; the latter wins when there is (almost) nothing to correct
  Bytes best;
  for(int v = 1; v <= META_VERSION; v++) {
    Bytes o;
    o.push_back(byte(v));
    p32(o, crc);
    Coder C(o);
    MetaCodec K(C);
    Params P = J.P;
    K.fields(P, B, M);
    std::vector<byte> s = samples;
    K.residual(v, s, pred, J.P, J.K, B.W, B.H, M.ox, M.oy);
    C.flush();
    if(v == 1 || o.size() < best.size())
      best.swap(o);
    if(samples == pred)
      break;
  }
  return best;
}

static std::vector<byte> crop(const Params &P, const std::vector<byte> &a, int ox, int oy, int W, int H) {
  std::vector<byte> r(size_t(W) * H * P.nc);
  for(int y = 0; y < H; y++)
    memcpy(&r[size_t(y) * W * P.nc], &a[(size_t(y + oy) * P.W + ox) * P.nc], size_t(W) * P.nc);
  return r;
}

struct Restored {
  JpegImage J;
  Bmp B;
  Meta M;
  std::vector<byte> pred;
  Bytes file;
  size_t meta = 0;
  int version = 0;
  u32 crc = 0;
};

static Restored restore(const Bytes &jpg, const Bytes *dif) {
  Restored R;
  R.J = read_jpeg(jpg);
  JpegImage &J = R.J;
  Bmp &B = R.B;
  Meta &M = R.M;
  Bytes m;
  if(dif) {
    if(dif->size() < 13 || memcmp(dif->data(), DIF_MAGIC, 4))
      fail("not an exjpeg .dif file");
    if(Bmp::g32(&(*dif)[4]) != crc32(jpg.data(), jpg.size()))
      fail("the .dif file belongs to a different JPEG");
    m.assign(dif->begin() + 8, dif->end());
  } else {
    m = J.meta;
    if(m.empty())
      fail("no exjpeg metainfo inside of the JPEG (separate .dif file?)");
  }
  if(m.size() < 6 || m[0] < 1 || m[0] > META_VERSION)
    fail("unsupported metainfo version");
  R.meta = m.size();
  R.version = m[0];
  R.crc = Bmp::g32(&m[1]);
  Coder C(m, 5);
  MetaCodec K(C);
  K.fields(J.P, B, M);
  std::vector<byte> full;
  predict(J.P, J.K, full);
  R.pred = crop(J.P, full, M.ox, M.oy, B.W, B.H);
  std::vector<byte> s;
  K.residual(m[0], s, R.pred, J.P, J.K, B.W, B.H, M.ox, M.oy);
  if(M.gray3) {
    B.px.resize(s.size() * 3);
    for(size_t i = 0; i < s.size(); i++)
      B.px[i * 3] = B.px[i * 3 + 1] = B.px[i * 3 + 2] = s[i];
  } else
    B.px.swap(s);
  R.file = B.build();
  if(crc32(R.file.data(), R.file.size()) != R.crc)
    fail("checksum mismatch, the files are damaged");
  return R;
}

// one line about the decoder; ql, qc as in quality_text
static void print_model(const Params &P, int ql, int qc, int ox, int oy) {
  const bool ycc = P.nc == 3 && P.color != COL_RGB;
  printf("  %s, quality %s", col_name[P.color], quality_text(P, ql, qc).c_str());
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
  int max = 0;
  explicit Diff(const Restored &R) {
    const int nc = R.J.P.nc, st = R.M.gray3 ? 3 : 1;
    for(size_t i = 0; i < R.pred.size(); i++)
      if(int d = abs(R.B.px[i * st] - R.pred[i])) {
        n++;
        ch[i % nc]++;
        size[std::min(d, 3) - 1]++;
        max = std::max(max, d);
      }
  }
};

static void print_info(const Restored &R, const Diff &D, size_t jpg, bool sep) {
  const Params &P = R.J.P;
  const Bmp &B = R.B;
  const bool rgb = P.color == COL_RGB;
  const char *const cn[3] = {rgb ? "R" : "Y", rgb ? "G" : "Cb", rgb ? "B" : "Cr"};
  printf("  bmp: %dx%d, %d bits%s, %s, header %zu bytes", B.W, B.H, B.bpp, R.M.gray3 ? " (gray, R=G=B)" : "", B.topdown ? "top-down" : "bottom-up", B.prefix.size());
  if(!B.pad.empty())
    printf(", nonzero row padding");
  if(!B.alpha.empty()) {
    bool same = true;
    for(byte a : B.alpha)
      same &= a == B.alpha[0];
    if(same)
      printf(", alpha %d", B.alpha[0]);
    else
      printf(", alpha channel");
  }
  if(!B.suffix.empty())
    printf(", %zu bytes after the image", B.suffix.size());
  printf(", crc32 %08x\n", R.crc);
  printf("  jpeg: %dx%d, %d component%s, %.3f bits per pixel\n", P.W, P.H, P.nc, P.nc > 1 ? "s" : "", jpg * 8.0 / (double(P.W) * P.H));
  printf("  metainfo: %zu bytes, version %d (%s prediction), %s\n", R.meta, R.version, R.version > 1 ? "with" : "without", sep ? "separate file" : "inside of the JPEG");
  for(int c = 0; c < P.nc; c++) {
    const Coefs &K = R.J.K[c];
    size_t nz = 0;
    int mx = 0;
    for(s16 v : K.d)
      if(v)
        nz++, mx = std::max(mx, abs(v));
    printf("  %-2s: %dx%d blocks, %zu of %zu coefficients nonzero (%.2f%%), max %d\n", cn[c], K.bw, K.bh, nz, K.d.size(), 100.0 * nz / K.d.size(), mx);
  }
  // quantization tables side by side, equal ones only once
  int t[3], nt = 0, w = 1;
  std::string name[3];
  for(int c = 0; c < P.nc; c++) {
    int k = 0;
    while(k < nt && memcmp(P.q[t[k]], P.q[c], sizeof P.q[c]))
      k++;
    if(k == nt)
      t[nt++] = c;
    else
      name[k] += ",";
    name[k] += cn[c];
    for(int v : P.q[c])
      w = std::max(w, int(std::to_string(v).size()));
  }
  printf("  quantization:");
  for(int k = 0; k < nt; k++) {
    const int c = rgb ? 0 : t[k], q = std_quality(P.q[t[k]], c);
    printf("%s %s %s %d", k ? ";" : "", name[k].c_str(), q ? "quality" : "custom, nearest to quality", q ? q : near_quality(P.q[t[k]], c));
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
    printf(" by size: 1: %zu, 2: %zu, 3+: %zu, max %d\n", D.size[0], D.size[1], D.size[2], D.max);
  }
}

static int cmd_d(const char *in, const char *dif, const char *out) {
  auto t0 = std::chrono::steady_clock::now();
  Bytes j = load(in), d;
  if(dif)
    d = load(dif);
  Restored R = restore(j, dif ? &d : nullptr);
  save(out, R.file);
  const Params &P = R.J.P;
  const Diff D(R);
  printf("%s: %zu -> %zu bytes", in, j.size() + d.size(), R.file.size());
  if(dif)
    printf(" (jpeg %zu, dif %zu)\n", j.size(), d.size());
  else
    printf(" (metainfo %zu)\n", R.meta);
  print_model(P, std_quality(P.q[0], 0), std_quality(P.q[P.nc > 1], 1), R.M.ox, R.M.oy);
  printf("  %zu of %zu samples corrected, checksum ok\n", D.n, R.pred.size());
  if(g_verbose) {
    print_info(R, D, j.size(), dif != nullptr);
    printf("  time: %.3f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  }
  return 0;
}

static int cmd_c(const char *in, const char *out, const char *dif) {
  Bytes f = load(in);
  Bmp B;
  B.parse(f);
  Meta M;
  std::vector<byte> s = B.px;
  int nc = B.nc;
  if(nc == 3) {
    bool g = true;
    for(size_t i = 0; i < s.size() && g; i += 3)
      g = s[i] == s[i + 1] && s[i] == s[i + 2];
    if(g) {
      M.gray3 = true;
      nc = 1;
      for(size_t i = 0; i < s.size() / 3; i++)
        s[i] = s[i * 3];
      s.resize(s.size() / 3);
    }
  }
  Found F = Search(B.W, B.H, nc, s.data(), o_effort).run();
  const Analyzer &A = *F.a;
  size_t total = s.size();
  M.ox = A.ox;
  M.oy = A.oy;
  JpegImage J;
  J.P = A.P;
  for(int c = 0; c < nc; c++)
    J.K[c] = A.K[c];
  Bytes m = pack_meta(J, B, M, s, crop(A.P, A.pred, A.ox, A.oy, B.W, B.H), crc32(f.data(), f.size())), jpg, d;
  if(dif) {
    jpg = write_jpeg(J, Bytes());
    d.assign(DIF_MAGIC, DIF_MAGIC + 4);
    p32(d, crc32(jpg.data(), jpg.size()));
    d.insert(d.end(), m.begin(), m.end());
  } else
    jpg = write_jpeg(J, m);
  // (camera pictures reach 1.4, decoded JPEGs which are mostly wrong have more than 6)
  if(A.evidence < 3.0 && (A.bad > total / 2 || jpg.size() + d.size() >= f.size()) && !o_force) {
    fprintf(stderr, "exjpeg: %s does not look like a decoded JPEG (use -f to convert it anyway)\n", in);
    return 2;
  }
  if(restore(jpg, dif ? &d : nullptr).file != f)
    fail("internal error: verification failed, nothing written");
  save(out, jpg);
  if(dif)
    save(dif, d);
  printf("%s: %zu -> %zu%s", in, f.size(), jpg.size() + d.size(), dif ? "" : " bytes");
  if(dif)
    printf(" bytes (jpeg %zu, dif %zu)", jpg.size(), d.size());
  else
    printf(" (metainfo %zu)", m.size());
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

int main(int argc, char **argv) {
  if(argc < 2 || strlen(argv[1]) != 1 || !strchr("cd", argv[1][0]))
    return usage();
  std::vector<const char *> a;
  bool opt = true;
  for(int i = 2; i < argc; i++) {
    const char *s = argv[i];
    if(opt && !strcmp(s, "--")) {
      opt = false;
      continue;
    }
    if(!opt || s[0] != '-' || !s[1]) {
      a.push_back(s);
      continue;
    }
    if(s[1] == 'v' && !s[2])
      g_verbose++;
    else if(s[1] == 'f' && !s[2])
      o_force = true;
    else if(s[1] == 'e' && s[2] >= '0' && s[2] <= '3' && !s[3])
      o_effort = s[2] - '0';
    else if(s[1] == 't' && atoi(s + 2) > 0)
      g_threads = std::min(256, atoi(s + 2));
    else {
      fprintf(stderr, "exjpeg: unknown option %s\n", s);
      return usage();
    }
  }
  if(a.size() < 2 || a.size() > 3)
    return usage();
  try {
    if(argv[1][0] == 'c')
      return cmd_c(a[0], a[1], a.size() > 2 ? a[2] : nullptr);
    return cmd_d(a[0], a.size() > 2 ? a[1] : nullptr, a.back());
  } catch(std::bad_alloc &) {
    fputs("exjpeg: out of memory\n", stderr);
  } catch(std::exception &e) {
    fprintf(stderr, "exjpeg: %s\n", e.what());
  }
  return 1;
}
