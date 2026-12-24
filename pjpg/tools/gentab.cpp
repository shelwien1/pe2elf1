// gentab: writes tables.inc, the constant tables of pjpg that need exp, log
// or cos. It uses floating point and libm; the codec does not, it only reads
// the committed tables.inc. Run by `mk.sh tables`; test/tabcheck.cpp checks
// the tables against ../komla-jpeg's own.
//
//   c++ -O1 -o gentab tools/gentab.cpp -lm && ./gentab > tables.inc

#include <math.h>
#include <stdio.h>

static long rnd(long double v) { return (long)roundl(v); }
static long clampl(long v, long lo, long hi) { return v < lo ? lo : v > hi ? hi : v; }

static void row(const char* type, const char* name, const long* v, int n, int per) {
  printf("static const %s %s[%d] = {", type, name, n);
  for (int i = 0; i < n; i++) printf("%s%ld,", i % per ? "" : "\n  ", v[i]);
  printf("\n};\n");
}

int main() {
  static long t[8192];
  printf("// pjpg: constant tables, written by tools/gentab.cpp. Do not edit.\n\n");

  // the 12-bit squash of cm.inc: x in -2047..2047 (stretch units of 1/256)
  for (int i = -2047; i <= 2047; i++) {
    long double v = 4096.0L / (1.0L + expl(-(long double)i / 256.0L));
    t[i + 2047] = clampl((long)(v + 0.5L), 1, 4095);
  }
  printf("// cm.inc: squash, 12 bits, at -2047..2047\n");
  row("u16", "pj_sq12", t, 4095, 16);

  // the 16-bit squash of the value model: index d + 2048, d in -2048..2047
  for (int i = 0; i < 4096; i++) {
    long double d = ((long double)i - 2048.0L) / 256.0L;
    t[i] = clampl(rnd(65536.0L / (1.0L + expl(-d))), 1, 65535);
  }
  printf("// value model: squash, 16 bits, at (d + 2048), d in -2048..2047\n");
  row("u16", "pj_sq16", t, 4096, 16);

  // its stretch: index p16 >> 4
  for (int i = 0; i < 4096; i++) {
    long double p = ((long double)i + 0.5L) / 4096.0L;
    t[i] = clampl(rnd(256.0L * logl(p / (1.0L - p))), -2047, 2047);
  }
  printf("// value model: stretch of a 16-bit probability, at p >> 4\n");
  row("i16", "pj_st16", t, 4096, 16);

  // Laplace tail exp(-i/256), 16 bits
  for (int i = 0; i < 4096; i++) t[i] = rnd(expl(-(long double)i / 256.0L) * 65536.0L);
  printf("// parametric inputs: exp(-i/256) * 65536\n");
  row("u32", "pj_lap", t, 4096, 12);

  // DCT basis B[x][u] = C(u)/2 * cos((2x+1) u pi/16) * 2^13
  for (int x = 0; x < 8; x++)
    for (int u = 0; u < 8; u++) {
      long double cu = u == 0 ? sqrtl(0.5L) : 1.0L;
      int m = ((2 * x + 1) * u) % 32;
      long double c = cosl((long double)m * 3.14159265358979323846264338327950288L / 16.0L);
      if (m == 8 || m == 24) c = 0;
      t[x * 8 + u] = rnd(cu / 2.0L * c * 8192.0L);
    }
  printf("// DCT basis: [x][u] = C(u)/2 cos((2x+1) u pi/16) 2^13\n");
  row("i32", "pj_dctb", t, 64, 8);
  {
    long tt[64];
    for (int k = 0; k < 64; k++) tt[k] = t[(k & 7) * 8 + (k >> 3)];
    printf("// the same transposed: [u][x] (the AVX2 inverse transform's)\n");
    row("i32", "pj_dctbt", tt, 64, 8);
  }

  // the directional prediction (jpred.inc, j_dir_pred()): the bounds of
  // the sectors of the double angle, at (j + 1/2) 5.625 degrees, j 0..15,
  // their cosines and sines 2^14
  for (int j = 0; j < 16; j++) {
    long double b = ((long double)j + 0.5L) * 5.625L * 3.14159265358979323846264338327950288L / 180.0L;
    t[2 * j] = rnd(cosl(b) * 16384.0L), t[2 * j + 1] = rnd(sinl(b) * 16384.0L);
  }
  printf("// directional prediction: sector bounds' cos, sin 2^14\n");
  row("i32", "pj_dirb", t, 32, 8);
  // for each angle of propagation k 2.8125 degrees (k 0..48) and pixel y x
  // (k 64 + y 8 + x): the reference cells i0 and i1 (0..23 the row above
  // at x -8..15, 24..32 the column to the left at y -1..7) and the weight
  // of i1 in 1/256: i0 | i1 << 8 | w << 16, the pixel along the angle
  // through y x where it crosses the row above or the column to the left
  for (int k = 0; k <= 48; k++) {
    double th = k * 2.8125 * 3.14159265358979323846 / 180.0;
    double dx = cos(th), dy = sin(th);
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        double tt = dy > 1e-9 ? (y + 1) / dy : 1e9, tl = dx > 1e-9 ? (x + 1) / dx : 1e9;
        long i0, i1, f;
        if (tt <= tl) {
          double xr = x - dx * tt;
          xr = xr < -8 ? -8 : xr > 15 ? 15 : xr;
          long j = (long)floor(xr);
          f = rnd((long double)(xr - j) * 256.0L), i0 = j + 8, i1 = j + 1 > 15 ? 23 : j + 9;
        } else {
          double yr = y - dy * tl;
          yr = yr < -1 ? -1 : yr > 7 ? 7 : yr;
          long j = (long)floor(yr);
          f = rnd((long double)(yr - j) * 256.0L), i0 = 25 + j, i1 = j + 1 > 7 ? 32 : 26 + j;
        }
        if (f == 256) i0 = i1, f = 0;
        if (!f) i1 = i0;
        t[k * 64 + y * 8 + x] = i0 | i1 << 8 | f << 16;
      }
  }
  printf("// directional prediction: [angle][pixel] i0 | i1 << 8 | w << 16\n");
  row("u32", "pj_dirx", t, 49 * 64, 8);

  // cost of a 12-bit probability in 1/65536 bits: -log2(p/4096), p in 1..4095
  t[0] = 0;
  for (int i = 1; i < 4096; i++) t[i] = rnd(-log2l((long double)i / 4096.0L) * 65536.0L);
  printf("// statistics: -log2(p / 4096) * 65536\n");
  row("u32", "pj_cost12", t, 4096, 12);
  return 0;
}
