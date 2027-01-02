// decode a JPEG with every decoder model and report which one reproduces a reference PPM/PGM exactly
#include <algorithm>
#include <array>
#include <atomic>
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

// the order matters: later files use the earlier ones
// clang-format off
#include "../common.inc"
#include "../model.inc"
#include "../jpegfile.inc"
// clang-format on

int g_threads = 4, g_verbose = 0;
static Bytes rd(const char *n) {
  FILE *f = fopen(n, "rb");
  if(!f)
    fail(std::string("open ") + n);
  Bytes b;
  byte t[65536];
  size_t k;
  while((k = fread(t, 1, 65536, f)) > 0)
    b.insert(b.end(), t, t + k);
  fclose(f);
  return b;
}
int main(int ac, char **av) {
  try {
    if(ac != 3) {
      puts("modelcheck x.jpg x.ppm");
      return 2;
    }
    JpegImage J = read_jpeg(rd(av[1]));
    Bytes r = rd(av[2]);
    int w, h, mx, p = 0;
    char t;
    if(sscanf((char *)r.data(), "P%c %d %d %d%n", &t, &w, &h, &mx, &p) < 4)
      fail("ppm");
    p++;
    int nc = t == '6' ? 3 : 1;
    size_t N = size_t(w) * h * nc;
    if(w != J.P.W || h != J.P.H || r.size() - p != N)
      fail("size");
    Params P = J.P;
    size_t best = ~size_t(0);
    std::string bn, exact;
    std::vector<byte> o;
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
          std::string nm = std::string(idct_name[id]) + "/" + (P.hs * P.vs > 1 ? ups_name[u] : "444") + "/" + col_name[c];
          if(!d)
            exact += " " + nm;
          if(d < best)
            best = d, bn = nm;
        }
    printf("%dx%d sub %dx%d  ", w, h, P.hs, P.vs);
    if(!best)
      printf("EXACT:%s\n", exact.c_str());
    else
      printf("best %s  %zu/%zu differ\n", bn.c_str(), best, N);
    return best != 0;
  } catch(std::exception &e) {
    printf("error: %s\n", e.what());
    return 2;
  }
}
