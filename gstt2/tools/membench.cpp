// membench device [G]: rates of the access patterns that the bank's updates
// could use, on NVIDIA (inline PTX loads and stores of 16 bytes) or any other
// device (plain vectors).  A pattern: n work-items, each at a slot of 64
// bytes; the slots of a window of 2^wb are visited by a work-items at random
// or in ascending order, then the next window's
#include "../common.inc"
#include "../progress.inc"
#include "../ocl.inc"
#include <map>
static const char* kSrc = R"CLSRC(
inline uint rnd(uint x) { x ^= x>>16; x *= 0x85EBCA6Bu; x ^= x>>13; x *= 0xC2B2AE35u; return x^(x>>16); }
#ifdef WIDE
inline uint4 ld4(__global const uint* p) { uint a, b, c, d; ASM volatile("ld.global.v4.u32 {%0, %1, %2, %3}, [%4];" : "=r"(a), "=r"(b), "=r"(c), "=r"(d) : "l"((ulong)p)); return (uint4)(a, b, c, d); }
inline void st4(__global uint* p, uint4 v) { ASM volatile("st.global.v4.u32 [%0], {%1, %2, %3, %4};" : : "l"((ulong)p), "r"(v.x), "r"(v.y), "r"(v.z), "r"(v.w)); }
#else
inline uint4 ld4(__global const uint* p) { return *(__global const uint4*)p; }
inline void st4(__global uint* p, uint4 v) { *(__global uint4*)p = v; }
#endif
// the slot of item i: window w = i/a (of nw, in turn), in it at random or ascending
inline size_t at(uint i, uint a, uint wb, uint nw, uint sorted) {
  const uint w = i/a, j = i-w*a;
  const uint s = sorted ? (uint)(((ulong)j<<wb)/a) : rnd(i*2654435761u+w)&((1u<<wb)-1);
  return (((size_t)(w%nw)<<wb)+s)*16;
}
#define SUM(v) (v.x^v.y^v.z^v.w)
__kernel __attribute__((reqd_work_group_size(128, 1, 1)))
void go(__global uint* A, uint a, uint wb, uint nw, uint sorted, __global uint* R) {
  const uint gi = (uint)get_global_id(0), i = gi/SHARE, l = gi%SHARE;   // SHARE work-items an access
  __global uint* Z = A+at(i, a, wb, nw, sorted);
  const uint r = rnd(i), n1 = 2|(r&1), n2 = 4|(r&3), n3 = 8|(r&7);
  uint x = 0;
#if OP==0     // read 128
  Z = A+(at(i, a, wb, nw, sorted)&~(size_t)31);
  { const uint4 p = ld4(Z), q = ld4(Z+4), s = ld4(Z+8), t = ld4(Z+12), u = ld4(Z+16), v = ld4(Z+20), y = ld4(Z+24), z = ld4(Z+28); x = SUM(p)^SUM(q)^SUM(s)^SUM(t)^SUM(u)^SUM(v)^SUM(y)^SUM(z); }
#elif OP==1   // read 64
  { const uint4 p = ld4(Z), q = ld4(Z+4), s = ld4(Z+8), t = ld4(Z+12); x = SUM(p)^SUM(q)^SUM(s)^SUM(t); }
#elif OP==2   // read 32
  { const uint4 p = ld4(Z), q = ld4(Z+4); x = SUM(p)^SUM(q); }
#elif OP==3   // read 5 words
  x = Z[0]^Z[1]^Z[n1]^Z[n2]^Z[n3];
#elif OP==4   // write 64
  { const uint4 v = (uint4)(i, r, i+1, r+1); st4(Z, v); st4(Z+4, v); st4(Z+8, v); st4(Z+12, v); }
#elif OP==5   // write 32
  { const uint4 v = (uint4)(i, r, i+1, r+1); st4(Z, v); st4(Z+4, v); }
#elif OP==6   // write 5 words
  Z[0] = i; Z[1] = r; Z[n1] = i; Z[n2] = r; Z[n3] = i;
#elif OP==7   // read and write 64
  { const uint4 p = ld4(Z), q = ld4(Z+4), s = ld4(Z+8), t = ld4(Z+12); st4(Z, p+1); st4(Z+4, q+1); st4(Z+8, s+1); st4(Z+12, t+1); }
#elif OP==8   // read and write 5 words
  { const uint a0 = Z[0], a1 = Z[1], a2 = Z[n1], a3 = Z[n2], a4 = Z[n3]; Z[0] = a0+1; Z[1] = a1+1; Z[n1] = a2+1; Z[n2] = a3+1; Z[n3] = a4+1; }
#elif OP==9   // read 64, write 5 words
  { const uint4 p = ld4(Z), q = ld4(Z+4), s = ld4(Z+8), t = ld4(Z+12); x = SUM(p)^SUM(q)^SUM(s)^SUM(t); Z[0] = x+1; Z[1] = x; Z[n1] = x+2; Z[n2] = x+3; Z[n3] = x+4; }
#elif OP==10  // read and write 32
  { const uint4 p = ld4(Z), q = ld4(Z+4); st4(Z, p+1); st4(Z+4, q+1); }
#elif OP==11  // read 16, write 64 (its values from elsewhere)
  { const uint4 p = ld4(Z); const uint4 v = p+i; st4(Z, v); st4(Z+4, v); st4(Z+8, v); st4(Z+12, v); }
#elif OP==12  // atomic adds of 64 bits, 4
  atom_add((__global long*)Z, 1L); atom_add((__global long*)(Z+(n1&~1)), 1L); atom_add((__global long*)(Z+(n2&~1)), 1L); atom_add((__global long*)(Z+(n3&~1)), 1L);
#elif OP==13  // atomic add of 32 bits, 1
  atomic_add(Z, 1u);
#elif OP==14  // 4 work-items write 64, 16 each
  st4(Z+l*4, (uint4)(i, r, i+1, r+1));
#elif OP==15  // 2 write 32
  st4(Z+l*4, (uint4)(i, r, i+1, r+1));
#elif OP==16  // 4 read and write 64
  { const uint4 p = ld4(Z+l*4); st4(Z+l*4, p+1); }
#elif OP==17  // 2 read and write 32
  { const uint4 p = ld4(Z+l*4); st4(Z+l*4, p+1); }
#elif OP==18  // 8 read 128
  { const uint4 p = ld4(A+(at(i, a, wb, nw, sorted)&~(size_t)31)+l*4); x = SUM(p); }
#elif OP==19  // 4 read 64
  { const uint4 p = ld4(Z+l*4); x = SUM(p); }
#elif OP==20  // write 16
  st4(Z, (uint4)(i, r, i+1, r+1));
#elif OP==21  // write 4
  Z[0] = i;
#elif OP==22  // read 8 bytes at two neighbours' starts
  { const uint d = Z[0]^Z[1]; Z = A+(at(i, a, wb, nw, sorted)^16); x = d^Z[0]^Z[1]; }
#elif OP==23  // read 16 of the first 32 bytes, then, by its value, 4 of the others
  { const uint4 p = ld4(Z); x = p.x^Z[8|((p.y^r)&7)]; }
#elif OP==24  // 16 write 64, a word each
  Z[l] = i;
#endif
  if( x==0x12345678u ) R[0] = x;
}
// n loads in a row, each at a place that the one before chose
__kernel void chase(__global uint* A, uint m, uint n) {
  uint x = (uint)get_global_id(0);
  for( uint i = 0; i<n; i++ ) x += A[(size_t)(rnd(x+i)&m)*16];
  if( x==0x12345678u ) A[1] = 1;
}
)CLSRC";
int main(int ac, char** av) {
  OclDev D;
  if( !D.Open(ac>1 ? atoi(av[1]) : 0, 0) ) return 1;
  // the largest buffer that the device gives, whatever it says
  size_t g = 0;
  cl_mem A = 0;
  enum { N = 25 };
  static const char* const nm[N] = {"read 128", "read 64", "read 32", "read 5 words", "write 64", "write 32", "write 5 words", "read+write 64", "read+write 5 w", "read 64, write 5 w", "read+write 32", "read 16, write 64", "4 atomics of 64 b", "1 atomic of 32 b",
    "4: write 64", "2: write 32", "4: r+w 64", "2: r+w 32", "8: read 128", "4: read 64", "write 16", "write 4", "read 8 of 2 places", "read 16, then 4", "16: write 64"};
  static const int share[N] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 4, 2, 4, 2, 8, 4, 1, 1, 1, 1, 16};
  std::string wide = " -DASM=asm -DWIDE";
  if( !D.Program(kSrc, "-cl-std=CL1.2 -DOP=0 -DSHARE=1"+wide, true, "membench") ) wide = "";
  cl_kernel ks[N], kc = 0;
  for( int o = 0; o<N; o++ ) {
    cl_program p = D.Program(kSrc, "-cl-std=CL1.2 -DOP="+std::to_string(o)+" -DSHARE="+std::to_string(share[o])+wide, false, "membench");
    ks[o] = D.Kernel(p, "go", 128);
    if( !o ) { kc = D.Kernel(p, "chase", 0); }
  }
  if( !D.ok ) return 1;
  cl_mem R = D.Buf(CL_MEM_READ_WRITE, 64);
  for( int s = 8; s>=1; s = s>4 ? s-2 : s-1 ) {
    cl_int e = CL_SUCCESS;
    A = p_clCreateBuffer(D.ctx, CL_MEM_READ_WRITE, size_t(s)<<30, 0, &e);
    if( e!=CL_SUCCESS ) { printf("a buffer of %d GB: %s\n", s, OclErr(e)); A = 0; continue; }
    const cl_uint z = 0;
    // (touch its end: the device may allocate at first use)
    e = p_clEnqueueWriteBuffer(D.q, A, CL_TRUE, (size_t(s)<<30)-4, 4, &z, 0, 0, 0);
    if( e!=CL_SUCCESS ) { printf("a buffer of %d GB: write: %s\n", s, OclErr(e)); p_clReleaseMemObject(A); A = 0; continue; }
    g = size_t(s)<<30;
    printf("a buffer of %d GB works (the device says %.2f GB at most)\n", s, D.maxbuf/1073741824.0);
    break;
  }
  if( !A ) return 1;
  const size_t n = (D.type&CL_DEVICE_TYPE_GPU) ? size_t(1)<<22 : size_t(1)<<18;
  struct Pat { const char* nm; uint a, wb, nw, sorted; };
  const uint top = uint(g>>30);
  std::vector<Pat> ps = {
    {"random in 256 KB", uint(n), 12, 1, 0}, {"random in 4 MB", uint(n), 16, 1, 0}, {"random in 16 MB", uint(n), 18, 1, 0},
    {"random in 512 MB", uint(n), 23, 1, 0}, {"random in all", uint(n), 24, 1, 0},
    {"21K in each 64 MB, random", 20992, 20, top*16, 0}, {"21K in each 64 MB, ascending", 20992, 20, top*16, 1},
    {"42K in each 64 MB, random", 41984, 20, top*16, 0},
    {"84K in each 64 MB, ascending", 83968, 20, top*16, 1},
    {"656 in each 2 MB, random", 656, 15, top*512, 0},
    {"all of it, in order", 1u<<20, 20, top*16, 1}};
  ps[4].wb = 24; while( (size_t(64)<<(ps[4].wb+1))<=g ) ps[4].wb++;
  printf("%zu accesses each; G accesses (slots) a second (n: by n work-items together)\n", n);
  for( size_t k = 0; k<ps.size(); k++ ) printf("  %c: %s\n", int('A'+k), ps[k].nm);
  printf("%-20s", "");
  for( size_t k = 0; k<ps.size(); k++ ) printf(" %7c", int('A'+k));
  printf("\n");
  for( int o = 0; o<N; o++ ) {
    printf("%-20s", nm[o]);
    for( auto& p : ps ) {
      double best = 1e9;
      for( int i = 0; i<4; i++ ) {
        D.Finish();
        const double t = wall();
        D.Run(ks[o], "go", n*share[o], 128, {A, p.a, p.wb, p.nw, p.sorted, R});
        D.Finish();
        if( i ) best = std::min(best, wall()-t);
      }
      printf(" %7.3f", n/best/1e9);
      if( !D.ok ) return 1;
    }
    printf("\n");
    fflush(stdout);
  }
  // latency: a warp an SM, 8, 32, over ranges
  printf("latency, ns a load (the loads in a row of each work-item):\n%-22s", "warps an SM");
  const int lg[6] = {8, 11, 15, 18, 23, 24};
  for( int l : lg ) printf(" %9.1f MB", (64.0*(1u<<l))/1048576);
  printf("\n");
  for( int w : {1, 4, 8, 16, 32} ) {
    printf("%-22d", w);
    for( int l : lg ) {
      const uint m = (1u<<l)-1, steps = 2000;
      double best = 1e9;
      for( int i = 0; i<3; i++ ) {
        D.Finish();
        const double t = wall();
        D.Run(kc, "chase", size_t(D.cu)*32*w, 32, {A, m, steps});
        D.Finish();
        if( i ) best = std::min(best, wall()-t);
      }
      printf(" %12.1f", best*1e9/steps);
    }
    printf("\n");
    fflush(stdout);
  }
  return 0;
}
