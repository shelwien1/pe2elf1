// clcuda.h - nvcc compiles gstt2's bk_code source (as GSTT2_CL_EXT writes it)
// as CUDA with this ahead of it:
//   nvcc -arch=sm_86 -ptx -x cu -include clcuda.h bk_code-....cl
// The PTX goes beside the source; gstt2 then loads it in place of the
// driver's.  Only what the kernel uses: OpenCL's address spaces, types,
// work-item functions and atomics, in CUDA's words.
#pragma once

typedef unsigned char uchar;
typedef unsigned short ushort;
typedef unsigned int uint;
typedef unsigned long long cl_ulong64;
#define ulong cl_ulong64                          // (glibc has a ulong of its own)

#define __kernel extern "C" __global__
#define __global
#define __constant
#define __local
#define __private
#define LMEM __shared__                           // the kernels' local arrays
#define restrict __restrict__
#define inline __device__ inline                  // the helpers run on the device
#define WGSIZE(n) __launch_bounds__(n)            // (nvcc on Windows takes no __attribute__)
#define ALIGNED(n) __align__(n)
#define ASM asm
#define CLK_LOCAL_MEM_FENCE 1
#define CLK_GLOBAL_MEM_FENCE 2
#define cl_khr_int64_base_atomics 1
#define VEC2(t, a, b) make_##t##2(a, b)
#define VEC4(t, a, b, c, d) make_##t##4(a, b, c, d)
#define GADDR(p) ((ulong)__cvta_generic_to_global(p))   // for ld.global in inline PTX
#define BSWAP(x) __byte_perm(x, 0, 0x0123)

static __device__ __forceinline__ size_t get_local_id(uint d) { return d==0 ? threadIdx.x : d==1 ? threadIdx.y : threadIdx.z; }
static __device__ __forceinline__ size_t get_group_id(uint d) { return d==0 ? blockIdx.x : d==1 ? blockIdx.y : blockIdx.z; }
static __device__ __forceinline__ size_t get_local_size(uint d) { return d==0 ? blockDim.x : d==1 ? blockDim.y : blockDim.z; }
static __device__ __forceinline__ size_t get_global_id(uint d) { return get_group_id(d)*get_local_size(d)+get_local_id(d); }
#define barrier(f) __syncthreads()

// OpenCL 1.2's atomics: relaxed, the old value back, as CUDA's
static __device__ __forceinline__ int atomic_add(volatile int* p, int v) { return atomicAdd((int*)p, v); }
static __device__ __forceinline__ uint atomic_add(volatile uint* p, uint v) { return atomicAdd((uint*)p, v); }
static __device__ __forceinline__ int atomic_inc(volatile int* p) { return atomicAdd((int*)p, 1); }
static __device__ __forceinline__ uint atomic_inc(volatile uint* p) { return atomicAdd((uint*)p, 1u); }
static __device__ __forceinline__ int atomic_max(volatile int* p, int v) { return atomicMax((int*)p, v); }
static __device__ __forceinline__ uint atomic_max(volatile uint* p, uint v) { return atomicMax((uint*)p, v); }
static __device__ __forceinline__ int atomic_or(volatile int* p, int v) { return atomicOr((int*)p, v); }
static __device__ __forceinline__ uint atomic_or(volatile uint* p, uint v) { return atomicOr((uint*)p, v); }
static __device__ __forceinline__ int atomic_cmpxchg(volatile int* p, int c, int v) { return atomicCAS((int*)p, c, v); }
static __device__ __forceinline__ uint atomic_cmpxchg(volatile uint* p, uint c, uint v) { return atomicCAS((uint*)p, c, v); }
static __device__ __forceinline__ long long atom_add(volatile long long* p, long long v) { return (long long)atomicAdd((unsigned long long*)p, (unsigned long long)v); }

// OpenCL's integer functions where CUDA's differ: abs of an int is a uint,
// clz of 0 is 32, clamp is min(max())
static __device__ __forceinline__ uint cl_abs(int x) { return x<0 ? 0u-(uint)x : (uint)x; }
#define abs(x) cl_abs(x)
static __device__ __forceinline__ uint clz(uint x) { return (uint)__clz((int)x); }
static __device__ __forceinline__ int clz(int x) { return __clz(x); }
static __device__ __forceinline__ ulong clz(ulong x) { return (ulong)__clzll((long long)x); }   // (64 for 0)
static __device__ __forceinline__ uint mul_hi(uint a, uint b) { return __umulhi(a, b); }
static __device__ __forceinline__ int mul_hi(int a, int b) { return __mulhi(a, b); }
template<class T> static __device__ __forceinline__ T clamp(T x, T a, T b) { return min(max(x, a), b); }
#define log2(x) log2f(x)                          // (the search's costs only, not the coder)
template<class T, class F> static __device__ __forceinline__ T cl_as(F f) { static_assert(sizeof(T)==sizeof(F), "as_type"); union { F f; T t; } u; u.f = f; return u.t; }
#define as_uint(x) cl_as<uint>(x)
#define as_uint2(x) cl_as<uint2>(x)
#define as_uint4(x) cl_as<uint4>(x)
#define as_uchar4(x) cl_as<uchar4>(x)

// OpenCL's long has 64 bits, nvcc's on Windows 32 (after everything above)
#define long long long
