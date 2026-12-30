// clnvptx.h - clang compiles gstt2's bk_code source (as GSTT2_CL_EXT writes it)
// to PTX for NVIDIA's OpenCL, without libclc, with this ahead of it:
//   clang -target nvptx64-nvidia-nvcl -Xclang -target-cpu -Xclang sm_86
//     -Xclang -cl-ext=+cl_khr_int64_base_atomics
//     -x cl -cl-std=CL1.2 -O3 -S -include clnvptx.h bk_code-....cl
// (the .cl defines cl_khr_int64_base_atomics when the device has it, as
// the driver's other kernels have it; -cl-ext lets its #pragma pass)
// clang's own opencl-c-base.h has the types, as_type() and the constants;
// these are the functions the kernel calls, in NVPTX builtins.
#pragma once

#define CLX static inline __attribute__((overloadable, always_inline))

CLX size_t get_local_id(uint d) { return d==0 ? __nvvm_read_ptx_sreg_tid_x() : d==1 ? __nvvm_read_ptx_sreg_tid_y() : __nvvm_read_ptx_sreg_tid_z(); }
CLX size_t get_group_id(uint d) { return d==0 ? __nvvm_read_ptx_sreg_ctaid_x() : d==1 ? __nvvm_read_ptx_sreg_ctaid_y() : __nvvm_read_ptx_sreg_ctaid_z(); }
CLX size_t get_local_size(uint d) { return d==0 ? __nvvm_read_ptx_sreg_ntid_x() : d==1 ? __nvvm_read_ptx_sreg_ntid_y() : __nvvm_read_ptx_sreg_ntid_z(); }
CLX size_t get_global_id(uint d) { return get_group_id(d)*get_local_size(d)+get_local_id(d); }
CLX void barrier(uint flags) { __nvvm_bar_sync(0); }

// OpenCL 1.2's atomics: relaxed, the old value back
#define CLX_ATOMIC(T, AS) \
  CLX T atomic_add(volatile AS T* p, T v) { return __atomic_fetch_add(p, v, __ATOMIC_RELAXED); } \
  CLX T atomic_inc(volatile AS T* p) { return __atomic_fetch_add(p, (T)1, __ATOMIC_RELAXED); } \
  CLX T atomic_max(volatile AS T* p, T v) { return __atomic_fetch_max(p, v, __ATOMIC_RELAXED); } \
  CLX T atomic_or(volatile AS T* p, T v) { return __atomic_fetch_or(p, v, __ATOMIC_RELAXED); } \
  CLX T atomic_cmpxchg(volatile AS T* p, T c, T v) { __atomic_compare_exchange_n(p, &c, v, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return c; }
CLX_ATOMIC(int, __global) CLX_ATOMIC(uint, __global) CLX_ATOMIC(int, __local) CLX_ATOMIC(uint, __local)
CLX long atom_add(volatile __global long* p, long v) { return __atomic_fetch_add(p, v, __ATOMIC_RELAXED); }
CLX ulong atom_add(volatile __global ulong* p, ulong v) { return __atomic_fetch_add(p, v, __ATOMIC_RELAXED); }

// integer functions
#define CLX_INT(T, U) \
  CLX T min(T a, T b) { return a<b ? a : b; } \
  CLX T max(T a, T b) { return a>b ? a : b; } \
  CLX T clamp(T x, T a, T b) { return min(max(x, a), b); } \
  CLX U abs(T x) { return x<0 ? (U)0-(U)x : (U)x; }
CLX_INT(char, uchar) CLX_INT(uchar, uchar) CLX_INT(short, ushort) CLX_INT(ushort, ushort)
CLX_INT(int, uint) CLX_INT(uint, uint) CLX_INT(long, ulong) CLX_INT(ulong, ulong)
CLX uint clz(uint x) { return x ? (uint)__builtin_clz(x) : 32u; }   // (LLVM: one clz.b32)
CLX int clz(int x) { return (int)clz((uint)x); }
CLX ulong clz(ulong x) { return x ? (ulong)__builtin_clzl(x) : 64ul; }
CLX uint mul_hi(uint a, uint b) { return __nvvm_mulhi_ui(a, b); }
CLX int mul_hi(int a, int b) { return __nvvm_mulhi_i(a, b); }
CLX float log2(float x) { return __nvvm_lg2_approx_f(x); }   // (the search's costs only, not the coder)
