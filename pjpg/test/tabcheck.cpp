// tabcheck: the tables in ../tables.inc against ../../komla-jpeg's own
// (squash, stretch, Laplace tail, DCT basis) and against cm.inc's original
// libm construction of the 12-bit squash. Test build only.
//   clang++ -std=c++20 -O1 -fwrapv -nostdinc++ -I../komla-jpeg test/tabcheck.cpp -nostdlib++ -lm
#define KJ_NO_MAIN
#include "../../komla-jpeg/komla-jpeg.cpp"
namespace pjt {
typedef unsigned short u16; typedef short i16; typedef unsigned u32; typedef int i32;
#include "../tables.inc"
}
int main() {
  int bad = 0;
  const kj::Tables& t = kj::tables();
  for (int i = 0; i < 4096; i++) bad += t.squash_[i] != pjt::pj_sq16[i];
  for (int i = 0; i < 4096; i++) bad += t.stretch_[i] != pjt::pj_st16[i];
  for (int i = 0; i < 4096; i++) bad += (unsigned)round(kj::exp(-(double)i / 256.0) * 65536.0) != pjt::pj_lap[i];
  auto b = kj::basis();
  for (int x = 0; x < 8; x++)
    for (int u = 0; u < 8; u++) bad += b[x][u] != pjt::pj_dctb[x * 8 + u] || b[x][u] != pjt::pj_dctbt[u * 8 + x];
  for (int i = -2047; i <= 2047; i++) {
    double v = 4096 / (1.0 + ::exp(-i / 256.0));
    int p = (int)(v + 0.5);
    p = p < 1 ? 1 : p > 4095 ? 4095 : p;
    bad += p != pjt::pj_sq12[i + 2047];
  }
  printf("tabcheck: %d differences\n", bad);
  return bad != 0;
}
