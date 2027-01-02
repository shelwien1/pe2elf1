// decode a JPEG with every decoder model and report which one reproduces a reference PPM/PGM exactly
#define __USE_MINGW_ANSI_STDIO 1 // old Windows libraries don't know %zu
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
#endif

// the order matters: later files use the earlier ones
// clang-format off
#include "../common.inc"
#include "../model.inc"
#include "../jpegfile.inc"
// clang-format on

const char g_name[] = "modelcheck";
const int g_error = 2; // (1: no model is exact)
int g_threads = 4, g_verbose = 0;
static void rd(const char *n, Bytes &b) {
  FILE *f = fopen(n, "rb");
  if(!f)
    fail("cannot open ", n);
  static byte t[65536];
  size_t k;
  while((k = fread(t, 1, 65536, f)) > 0)
    b.add(t, k);
  fclose(f);
  b.add("", 1); // (the end of the text for sscanf)
  b.n--;
}
int main(int ac, char **av) {
  if(ac != 3) {
    puts("modelcheck x.jpg x.ppm");
    return 2;
  }
  Bytes f, r;
  rd(av[1], f);
  rd(av[2], r);
  JpegImage J;
  read_jpeg(f.p, f.n, J);
  int w, h, mx, p = 0;
  char t;
  if(sscanf((char *)r.p, "P%c %d %d %d%n", &t, &w, &h, &mx, &p) < 4)
    fail("not a PPM or PGM file");
  p++;
  int nc = t == '6' ? 3 : 1;
  size_t N = size_t(w) * h * nc;
  if(w != J.P.W || h != J.P.H || r.n - p != N)
    fail("the sizes of both images differ");
  Params P = J.P;
  size_t best = ~size_t(0);
  char bn[64] = "", exact[4096] = "";
  Buf<byte> o;
  for(int id = 0; id < IDCT_N; id++)
    for(int u = 0; u < UPS_N; u++)
      for(int c = 0; c < COL_N; c++) {
        if((P.nc == 1) != (c == COL_GRAY))
          continue;
        if(P.nc == 3 && J.adobe_rgb != (c == COL_RGB))
          continue;
        if((id == IDCT_THOR) != (u == UPS_THOR || P.hs * P.vs == 1) && (id == IDCT_THOR || u == UPS_THOR))
          continue;
        if(P.hs * P.vs == 1 && u)
          continue;
        if(c > COL_RGB && (id == IDCT_FF) != (c >= COL_FFS))
          continue;
        P.idct = id;
        P.ups = u;
        P.color = c;
        if(!valid_model(P))
          continue;
        predict(P, J.K, o);
        size_t d = 0;
        for(size_t i = 0; i < N; i++) {
          int a = P.nc == nc ? o[i] : o[i / 3];
          d += a != r[p + i];
        }
        char nm[64];
        snprintf(nm, sizeof nm, " %s/%s/%s", idct_name[id], P.hs * P.vs > 1 ? ups_name[u] : "444", col_name[c]);
        if(!d && strlen(exact) + strlen(nm) < sizeof exact)
          strcat(exact, nm);
        if(d < best)
          best = d, memcpy(bn, nm, sizeof bn);
      }
  printf("%dx%d sub %dx%d  ", w, h, P.hs, P.vs);
  if(!best)
    printf("EXACT:%s\n", exact);
  else
    printf("best%s  %zu/%zu differ\n", bn, best, N);
  return best != 0;
}
