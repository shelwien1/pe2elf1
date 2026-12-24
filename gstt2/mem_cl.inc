// mem_cl.inc - gstt2 l -v: what a device's memory does with the bank's kinds
// of access.  A work-item makes one access at a random place of 64 bytes, over
// ranges from one place (everybody meets there) to more than its caches hold.

#if GSTT_OPENCL

static const char* kMemClSrc = R"CLSRC(
#pragma OPENCL EXTENSION cl_khr_global_int32_base_atomics : enable
inline uint rnd(uint x) { x ^= x>>16; x *= 0x85EBCA6Bu; x ^= x>>13; x *= 0xC2B2AE35u; return x^(x>>16); }
#define AT ((size_t)(rnd((uint)get_global_id(0))&m)*16)
__kernel void add(__global uint* A, uint m) { atomic_add(A+AT, 1u); }
__kernel void got(__global uint* A, uint m) { if( atomic_add(A+AT, 1u)==~0u ) A[1] = 1; }
__kernel void rd(__global uint* A, uint m) { const uint16 v = *(__global const uint16*)(A+AT); if( (v.s0^v.s4^v.s8^v.sc)==0x12345678u ) A[1] = 1; }
__kernel void rw(__global uint* A, uint m) { __global uint16* p = (__global uint16*)(A+AT); *p = *p+1u; }
__kernel void nop(__global uint* A, uint m) { if( get_global_id(0)>m ) A[1] = 1; }
#ifdef cl_khr_int64_base_atomics
#pragma OPENCL EXTENSION cl_khr_int64_base_atomics : enable
// a row of 16 sums for 32 work-items, as the bank's gradients
__kernel void row(__global uint* A, uint m) { const uint q = (uint)get_global_id(0); atom_add((__global long*)(A+(size_t)(rnd(q>>5)&m&~1u)*16)+(q&15), 1L); }
#endif
)CLSRC";

static void MemRates(OclDev* D, FILE* f) {
  cl_program pr = D->Program(kMemClSrc, "-cl-std=CL1.2", true);
  // up to 1 GB, as the bank's tables
  int top = 24;
  while( top>18 && ((qword(64)<<top)>D->maxbuf || (qword(64)<<top)>D->gmem/2) ) top--;
  cl_mem A = pr ? D->Buf(CL_MEM_READ_WRITE, size_t(64)<<top) : 0;
  if( !A || !D->ok ) return;
  const size_t n = (D->type&CL_DEVICE_TYPE_GPU) ? size_t(1)<<22 : size_t(1)<<17;
  const int lg[4] = {0, 12, 18, top};
  fprintf(f, "        memory: G accesses a second, at one place, in 256 KB, in 16 MB, in %d MB\n", (64<<(top-10))>>10);
  static const char* const kn[5][2] = {{"add", "atomic add"}, {"got", "atomic add, its result used"}, {"row", "64-bit atomic add, by rows of 16"}, {"rd", "64 bytes read"}, {"rw", "64 bytes read and written"}};
  for( auto& z : kn ) {
    cl_int e = CL_SUCCESS;
    cl_kernel k = p_clCreateKernel(pr, z[0], &e);
    if( e!=CL_SUCCESS ) continue;
    fprintf(f, "          %-34s", z[1]);
    for( int l : lg ) {
      double best = 1e9;
      for( int i = 0; i<4; i++ ) {               // the first one may move the buffer to the device
        D->Finish();
        const double t = wall();
        D->Run(k, z[0], n, 128, {A, uint((1u<<l)-1)});
        D->Finish();
        if( i ) best = std::min(best, wall()-t);
      }
      fprintf(f, " %8.3f", n/best/1e9);
    }
    fprintf(f, "\n");
    p_clReleaseKernel(k);
  }
  cl_int e = CL_SUCCESS;
  cl_kernel k = p_clCreateKernel(pr, "nop", &e);
  if( e==CL_SUCCESS ) {
    const int r = 300;
    D->Finish();
    const double t = wall();
    for( int i = 0; i<r; i++ ) D->Run(k, "nop", 1024, 128, {A, ~0u});
    D->Finish();
    fprintf(f, "          a launch with nothing to do: %.1f us (%d in a row)\n", (wall()-t)*1e6/r, r);
    p_clReleaseKernel(k);
  }
  p_clReleaseMemObject(A);
}
#else
static void MemRates(OclDev*, FILE*) {}
#endif
