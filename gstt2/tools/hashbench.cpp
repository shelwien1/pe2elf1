// hashbench dev [lanes]: the device time of bm_code's hashes a byte, with the
// bank's multiplying hashes and with crc32c in their place (no device has an
// instruction for it: a table of 4 x 256 in local or constant memory, or bit
// by bit). Each work-item, a lane, hashes 8 contexts from 3 fields, their
// second halves, and the final map's third context for 8 bits, a byte a round.
// build: g++ -std=c++17 -O2 -march=native -w tools/hashbench.cpp -o hashbench -ldl
#define main gstt2_main
#include "../gstt2.cpp"
#undef main
#include <nmmintrin.h>

static const char kSrc[] = R"(
#define K 8
inline uint mix(uint h, uint v) { h = (h^v)*0x9E3779B1u; return h^(h>>15); }
inline uint fin(uint h) { h *= 0x2D0A4C75u; return h^(h>>13); }
inline uint h2(uint h, uint c) { h = (h+c)*0x9E3779B1u; return fin(h^(h>>15)); }
inline uint ah2(uint a, uint c) { return (a*0x9E3779B1u+c*0x2F0F3D35u)>>16; }
#if V==1 || V==3
#define TQ __local
#else
#define TQ __constant
#endif
inline uint crc(TQ const uint* T, uint h, uint v) {
#if V==4
  uint x = h^v;
  for( int i = 0; i<32; i++ ) x = (x>>1)^(0x82F63B78u&(0u-(x&1)));
  return x;
#else
  const uint x = h^v;
  return T[768+(x&255)]^T[512+((x>>8)&255)]^T[256+((x>>16)&255)]^T[x>>24];
#endif
}
__kernel void hb(__global uint* out, __constant const uint* CT, uint iters) {
#if V==1 || V==3
  __local uint T[1024];
  for( int i = get_local_id(0); i<1024; i += get_local_size(0) ) T[i] = CT[i];
  barrier(CLK_LOCAL_MEM_FENCE);
#else
  __constant const uint* T = CT;
#endif
  const uint g = get_global_id(0);
  uint s = g*0x12345u+1, sd[K], m[K];
  for( int k = 0; k<K; k++ ) { sd[k] = 0x2F0F3D35u*(k+1); m[k] = 0xFFFFFFFFu>>(k*3); }
  for( uint it = 0; it<iters; it++ ) {
    const uint a = s, b = s>>8|s<<24, c = s>>16|s<<16, c0 = 16|(s&15), c21 = s&0xFFFF;
    uint acc = 0;
    for( int k = 0; k<K; k++ ) {
#if V==0
      const uint x = fin(mix(mix(mix(sd[k], a&m[k]), b&m[k]), c&m[k]));
      acc += x^h2(x, c0);
#elif V==3
      const uint x = crc(T, crc(T, crc(T, sd[k], a&m[k]), b&m[k]), c&m[k])*0x2D0A4C75u;
      acc += x^(crc(T, x, c0)*0x2D0A4C75u);
#else
      const uint x = crc(T, crc(T, crc(T, crc(T, sd[k], a&m[k]), b&m[k]), c&m[k]), 0);
      acc += x^crc(T, x, c0);
#endif
    }
    for( uint i = 0; i<8; i++ ) {
      const uint cb = (256|s)>>(8-i);
#if V==0
      acc += ah2(c21, cb);
#elif V==3
      acc += (crc(T, c21, cb)*0x9E3779B1u)>>16;
#else
      acc += crc(T, c21, cb)>>16;
#endif
    }
    s = (s^acc)*0x01000193u;
  }
  out[g] = s;
}
)";

int main(int ac, char** av) {
  if( ac<2 ) { printf("hashbench dev [lanes]\n"); return 1; }
  const int want = ac>2 ? atoi(av[2]) : 9184;
  if( want<1 || want>(1<<20) ) { printf("lanes: 1 to 1048576\n"); return 1; }
  const uint lanes = (uint(want)+31)/32*32, iters = 4096;    // whole work-groups
  uint tab[1024];
  for( uint i = 0; i<256; i++ ) { uint x = i; for( int j = 0; j<8; j++ ) x = (x>>1)^(0x82F63B78u&(0u-(x&1))); tab[i] = x; }
  for( uint t = 1; t<4; t++ ) for( uint i = 0; i<256; i++ ) tab[t*256+i] = (tab[(t-1)*256+i]>>8)^tab[tab[(t-1)*256+i]&255];
  for( uint x : {0u, 1u, 0x12345678u, 0xFFFFFFFFu} ) if( (tab[768+(x&255)]^tab[512+((x>>8)&255)]^tab[256+((x>>16)&255)]^tab[x>>24])!=_mm_crc32_u32(0, x) ) { printf("table wrong\n"); return 1; }
  OclDev dev;
  if( !dev.Open(atoi(av[1]), 0) ) return 1;
  cl_mem out = dev.Buf(CL_MEM_READ_WRITE, lanes*4), ct = dev.Buf(CL_MEM_READ_ONLY, sizeof(tab));
  dev.Write(ct, tab, sizeof(tab));
  static const char* name[] = {"multiplying (now)", "crc32c, local table", "crc32c, constant table", "crc32c + multiply, local table", "crc32c, bit by bit"};
  double t0 = 0;
  for( int v = 0; v<5; v++ ) {
    cl_program p = dev.Program(kSrc, "-DV="+std::to_string(v));
    cl_kernel k = dev.Kernel(p, "hb", 32);
    if( !k ) return 1;
    double best = 1e9;
    for( int r = 0; r<4; r++ ) {
      const uint n = r ? iters : 64;
      const double t = wall();
      if( !dev.Run(k, "hb", lanes, 32, {out, ct, n}) || !dev.Finish() ) return 1;
      if( r ) best = std::min(best, (wall()-t)/n);
    }
    if( !v ) t0 = best;
    printf("%-32s %8.3f us a byte (%u lanes)  x%.2f\n", name[v], best*1e6, lanes, best/t0);
  }
  return 0;
}
