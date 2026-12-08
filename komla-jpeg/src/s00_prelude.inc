// komla-jpeg (C++ port): common prelude. Everything else lives in namespace kj.
// Build: C++20, GCC or Clang, x86-64 (SSE2 baseline, AVX2/BMI2 dispatched at run time) or any
// other 64-bit target (scalar paths). Compile with -fwrapv -ffp-contract=off (see README).

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <array>
#include <vector>
#include <span>
#include <string>
#include <optional>
#include <tuple>
#include <utility>
#include <algorithm>
#include <bit>
#include <functional>
#include <memory>
#include <limits>
#include <type_traits>
#include <variant>

#if defined(__x86_64__) || defined(_M_X64)
#define KJ_X86 1
#include <immintrin.h>
#endif

#define KJ_INLINE inline __attribute__((always_inline))
#define KJ_NOINLINE __attribute__((noinline))
#define KJ_FLATTEN __attribute__((flatten))
// what Rust's #[target_feature(enable = "avx2,bmi1,bmi2,lzcnt,popcnt")] enables
#define KJ_AVX2 __attribute__((target("avx2,bmi,bmi2,lzcnt,popcnt")))

namespace kj {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using usize = std::size_t;
using isize = std::ptrdiff_t;
using f32 = float;
using f64 = double;
__extension__ typedef unsigned __int128 u128;

static_assert(sizeof(usize) == 8, "64-bit targets only (Rust usize arithmetic is ported as 64-bit)");

template <class T> using Vec = std::vector<T>;
template <class T> using Slice = std::span<const T>;  // &[T]
template <class T> using SliceMut = std::span<T>;     // &mut [T]
template <class T, usize N> using Arr = std::array<T, N>;
template <class T> using Option = std::optional<T>;
using String = std::string;

// Err(String): thrown, caught where the Rust code inspects a Result.
struct Error {
    String msg;
};
[[noreturn]] inline void fail(String m) { throw Error{std::move(m)}; }

// Rust panics (assert!, unwrap on None, unreachable!, ...): the Rust build aborts (panic = "abort").
[[noreturn]] inline void panic(const char* what) {
    std::fprintf(stderr, "panic: %s\n", what);
    std::fflush(stderr);
    std::abort();
}
#define KJ_ASSERT(c) \
    do { \
        if (!(c)) ::kj::panic("assertion failed: " #c); \
    } while (0)

// Rust's leading_zeros / trailing_zeros / count_ones (defined for 0: the bit width).
KJ_INLINE u32 lz32(u32 x) { return (u32)std::countl_zero(x); }
KJ_INLINE u32 lz64(u64 x) { return (u32)std::countl_zero(x); }
KJ_INLINE u32 lz16(u16 x) { return (u32)std::countl_zero(x); }
KJ_INLINE u32 tz32(u32 x) { return (u32)std::countr_zero(x); }
KJ_INLINE u32 tz64(u64 x) { return (u32)std::countr_zero(x); }
KJ_INLINE u32 pop32(u32 x) { return (u32)std::popcount(x); }
KJ_INLINE u32 pop64(u64 x) { return (u32)std::popcount(x); }

// Rust's x.unsigned_abs()
KJ_INLINE u32 uabs32(i32 x) { return x < 0 ? 0u - (u32)x : (u32)x; }
KJ_INLINE u64 uabs64(i64 x) { return x < 0 ? 0ull - (u64)x : (u64)x; }
KJ_INLINE u16 uabs16(i16 x) { return x < 0 ? (u16)(0u - (u32)(i32)x) : (u16)x; }

// Rust's saturating_sub on unsigned types
template <class T> KJ_INLINE T sat_sub(T a, T b) { return a > b ? (T)(a - b) : (T)0; }

// Rust's `f64 as iN` (saturating, NaN -> 0)
template <class T> KJ_INLINE T f2i(f64 x) {
    if (x != x) return 0;
    if (x <= (f64)std::numeric_limits<T>::min()) return std::numeric_limits<T>::min();
    if (x >= (f64)std::numeric_limits<T>::max()) return std::numeric_limits<T>::max();
    return (T)x;
}

// std::hint::select_unpredictable
template <class T> KJ_INLINE T select_unpredictable(bool c, T a, T b) { return c ? a : b; }

template <class T> KJ_INLINE void prefetch_ro(const T* p) {
#if defined(__GNUC__)
    __builtin_prefetch((const void*)p, 0, 3);
#else
    (void)p;
#endif
}

// include_bytes!("fast_priors.bin") / include_bytes!("strong_priors.bin")
#include "priors.inc"
inline const Slice<u8> F_PRIORS{kj_fast_priors_bin, sizeof kj_fast_priors_bin};
inline const Slice<u8> S_PRIORS{kj_strong_priors_bin, sizeof kj_strong_priors_bin};

}  // namespace kj
