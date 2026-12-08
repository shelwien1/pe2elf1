# Rust → C++ translation rules for komla-jpeg

Source: `main.rs` (single-file Rust, 10,021 lines). Target: `komla-jpeg.cpp`, C++17, Clang 18 /
GCC 13, one file whose sections follow the Rust file's, everything inside `namespace kj { ... }`.
The port was written section by section under these rules; they remain the rules for any change,
so that the C++ code can be compared with the Rust line by line.
The C++ output must be **bit-exact** with the Rust program (compressed files byte-identical, decode
identical). Fidelity beats elegance: port statement by statement, keep names, keep order of
operations, keep integer widths. Do not "improve" or simplify algorithms.

Build flags (assume them): `-std=c++17 -O3 -fwrapv -ffp-contract=off -fno-strict-aliasing`.
`-fwrapv` makes signed overflow wrap like Rust release builds. `-ffp-contract=off` forbids FMA
contraction (rustc never contracts).

## Prelude (the first section of `komla-jpeg.cpp`, C++ only)
Type aliases `u8 u16 u32 u64 i8 i16 i32 i64 usize isize f32 f64 u128`, `Vec<T>` = `std::vector`,
`Slice<T>` = `Span<const T>` (`&[T]`), `SliceMut<T>` = `Span<T>` (`&mut [T]`; `Span` is the
prelude's pointer and length with the `std::span` methods used: `subspan`, `first`, `last`, ...),
`Arr<T,N>` = `std::array`, `Option<T>` = `std::optional`, `String` = `std::string`.
Helpers: `fail(msg)` (throw Err), `panic(msg)`, `KJ_ASSERT(c)`, `lz32/lz64/lz16`, `tz32/tz64`,
`pop32/pop64` (GCC/Clang builtins), `bit_cast<T>(x)` (memcpy), `uabs32/uabs64/uabs16`, `sat_sub`,
`f2i<T>(f64)`, `select_unpredictable`,
`prefetch_ro`, macros `KJ_INLINE` (= `#[inline(always)]`), `KJ_NOINLINE`, `KJ_FLATTEN`, `KJ_AVX2`
(= `#[target_feature(enable = "avx2,bmi1,bmi2,lzcnt,popcnt")]`), `KJ_X86` (defined on x86-64;
`#[cfg(target_arch = "x86_64")]` → `#if KJ_X86`, `#[cfg(not(...))]` → `#else`/`#if !KJ_X86`).
`F_PRIORS` and `S_PRIORS` (`Slice<u8>`) are defined in the prelude over the arrays of the
generated `priors.inc`. All standard `#include`s are in the prelude (the cli section adds
`<errno.h>` and `<chrono>`). C library functions and types come from the C headers (`<stdio.h>`,
`<string.h>`, `<stdlib.h>`, `<math.h>`, `<stdint.h>`, `<stddef.h>`) and are written without
`std::` (`fopen`, `memcpy`, `round`, `FILE`, `size_t`, ...); `std::` is for the C++ library. No
`<bit>` (`std::countl_zero`, `std::bit_cast`, ...: use the helpers below) and no platform
headers.

## Language and library level
C++17 with the GCC/Clang extensions used (`__int128`, `__builtin_*`, `__attribute__`). Of the
standard library only C++17 parts: no `<bit>`, `<span>`, `<ranges>`, `<concepts>`, no
`requires`, concepts, defaulted `operator==`, designated initializers or other C++20 features
(the code must build with older standard libraries, e.g. VS2019's with Clang).

## Names
* Keep every Rust name exactly (types, functions, fields, constants, locals where practical).
* C++ keywords / clashes get a trailing underscore: `new` → `new_`, `default` → `default_`,
  `union` → `union_`, `and/or/not/xor` → `and_/or_/not_/xor_`, `delete`, `register`, `class`,
  `template`, `this`, `auto`, `int`, `char`, `short`, `long`, `float`, `double`, `signed`,
  `unsigned`, `operator`, `export`, `extern`, `static`, `switch`, `case`, `try`, `catch`, `throw`,
  `virtual`, `volatile`, `inline`, `friend`, `goto`, `private`, `public`, `protected`, `mutable`,
  `typename`, `using`, `explicit`, `sizeof`, `typedef`, `do`, `bool`... (only if used as names).
* `Type::new(args)` → `static Type new_(args)`. `Default::default()` / `T::default()` → `T{}` or a
  default constructor; give every struct field a default member initializer that matches the Rust
  `Default`/`new` where one exists.
* Tuple struct `struct Codes([u32; 256]);` → `struct Codes { Arr<u32,256> _0; };`, `.0` → `._0`.
* Trait methods with a default body are written into each implementing type (or as a CRTP/free
  helper) — whatever keeps the call sites `x.method(...)`.
* Methods keep their Rust names and are member functions: `self.foo(a)` → `foo(a)` / `this->foo(a)`.
  `&self` → `const` member function where possible; `self` by value (consuming) → plain member
  function (may move out of members, e.g. `finish()`).
* Free functions defined inside other functions (`fn times(..)` inside `crc32_combine`) → lambdas or
  `static` helpers placed just before.

## Types and values
| Rust | C++ |
|---|---|
| `u8..u64, i8..i64, usize, isize, f32, f64, bool` | same-named aliases, `bool` |
| `u128` | `u128` |
| `[T; N]` | `Arr<T, N>` (value semantics like Rust arrays; returning by value is fine) |
| `&[T; N]` / `&mut [T; N]` | `const Arr<T,N>&` / `Arr<T,N>&` |
| `Vec<T>` | `Vec<T>`; `vec![x; n]` → `Vec<T>(n, x)`; `Vec::new()` → `{}` |
| `&[T]` | `Slice<T>` (pass by value); `&mut [T]` → `SliceMut<T>` |
| `&mut [&mut [i16]]` (planes) | `SliceMut<SliceMut<i16>>`; `&[&mut [i16]]` → `Slice<SliceMut<i16>>` |
| `Box<[T; N]>` / `Box<T>` | `std::unique_ptr<...>` or `Vec<T>` |
| `String` / `&str` | `String` / `const String&` or `const char*` |
| `(A, B)` | `std::pair<A,B>` or `std::tuple<...>` (structured bindings for `let (a, b) = ...`) |
| `Option<T>` | `Option<T>`; `Option<&T>` → `const T*` (nullptr = None) |
| `Result<T, String>` | return `T` and `throw` on Err: see Errors |
| `Result<(), String>` | `void`, throws |
| enums with data | `std::variant` or a tagged struct (local to its section) |
| `PhantomData<L>` | drop it (the type parameter stays a template parameter) |
| `#[repr(C, align(32))] struct FCdf([u16; 16])` | `struct alignas(32) FCdf { Arr<u16,16> _0; };` |

Struct fields that are references (`&'a [u8]`, `&'a Frame`) become `Slice<u8>` / `const Frame*`
(or `const Frame&` members when the struct is never reassigned). Lifetimes disappear.

## Integer semantics (the main source of mismatches — read twice)
1. **Narrow types promote in C++.** In Rust, `a + b` on `u8`/`u16`/`i8`/`i16` is computed at that
   width (wrapping in release). In C++ both operands become `int` first. Whenever the result of an
   operation on narrow types is compared, shifted, divided, used as an index, widened, or fed to
   another operation where the wrap matters, cast it back immediately: `(u16)(a - b)`,
   `(i16)(x + y)`, `(u8)(c + 1)`. `!x` on `u8`/`u16` → `(u8)~x` / `(u16)~x`. `wrapping_add`,
   `wrapping_sub`, `wrapping_mul` on narrow types → do the op then cast to the narrow type.
   `u16 * u16` in C++ is `int * int` (signed; fine with -fwrapv but cast to `u32` first when Rust
   does `as u32`).
2. **Literal types.** Rust infers a literal's type from context (`1 << n` where the other side is
   `u64` is a `u64` shift). In C++ an unsuffixed literal is `int`. Write `(u64)1 << n`, `1ull << n`,
   `(u32)1 << n`, `1u << n` to match the Rust type whenever the shift could reach bit 31 or the
   context is 64-bit or unsigned. Same for `!0`, `-1` etc.: use the Rust type explicitly.
3. **Mixed signed/unsigned.** Rust never mixes types implicitly; keep every C++ operand in the same
   type that Rust has, with an explicit cast at every Rust `as`. Never let C++ convert `int` to
   `size_t` (or `i32` to `u32`) implicitly in a comparison or arithmetic — write the cast.
4. **`as` casts**: integer→integer = truncate / sign-extend exactly as C++ casts do
   (`x as i16 as i32` → `(i32)(i16)x`). `f64 as i32/u32/i64/...` saturates in Rust: use
   `f2i<T>(x)` unless the value is obviously in range. `bool as u32` → `(u32)b`.
   `u32 as f64` → `(f64)x`. `x as usize` from a signed value → `(usize)(isize)x` semantics
   (sign-extend then reinterpret) — i.e. `(usize)x` in C++ does the same for `i32`/`i64`.
5. **Shifts**: `>>` on signed types is arithmetic in both. Shift amounts ≥ width are UB in C++;
   Rust code here should never do it, but if a shift amount can equal the width, port it
   faithfully and add a comment. Rust `<<` on `i32` with a negative left operand: GCC and Clang
   define it as in C++20 (two's complement), also in C++17 mode.
6. **Methods**: `leading_zeros` → `lz32/lz64/lz16` (defined for 0), `trailing_zeros` → `tz32/tz64`,
   `count_ones` → `pop32/pop64`, `unsigned_abs` → `uabs32/uabs64/uabs16`, `abs` → `x < 0 ? -x : x`
   in the same type (`i32::abs(i32::MIN)` wraps with -fwrapv), `saturating_sub` (unsigned) →
   `sat_sub`, `saturating_add` → explicit clamp, `min/max/clamp` → `std::min/std::max/std::clamp`
   with both arguments of the same type (write `std::min<u32>(a, b)` if needed), `pow` →
   loop or exact integer expression, `rem_euclid` → explicit, `from_le_bytes` → shifts/OR,
   `to_le_bytes` → shifts, `is_power_of_two`, `next_power_of_two` → explicit.
   `checked_sub(..).and_then(..)` etc. → explicit `if`.
7. **Division by zero / overflow panics** exist in Rust only for division by zero and for
   `i32::MIN / -1`; assume the Rust code never hits them.
8. `usize` arithmetic that "underflows" wraps in Rust release builds exactly like `size_t`.

## Floating point
`f64` ops in the same order (no algebraic rewrites, no `fma`). `x.round()` → `round(x)`
(half away from zero, same as Rust). `x.sqrt()` → `sqrt`. `x.floor()` → `floor`.
`x.abs()` → `fabs`. These are the C `double` functions: for an `f32` argument use `roundf`,
`sqrtf`, ... `exp`/`ln` in the Rust file are its own deterministic functions (`kj::exp`,
`kj::ln` in detmath): call those, never the C library's `exp`/`log`. Inside namespace `kj` an
unqualified `exp(x)` resolves to `kj::exp`, which hides the C function; outside it, write
`kj::exp`.

## Errors and panics
* `Err(e)` / `return Err(x.into())` → `fail(x)` (throws `kj::Error{String}`).
* `expr?` on a `Result` → just `expr` (the exception propagates).
* `match r { Ok(v) => A, Err(e) => B }`, `if let Ok(..)`, `.is_ok()`, `.ok()`, `.unwrap_or(..)`,
  `.map_err(..)` on a Result → `try { ... } catch (const Error& e) { ... }`. Keep the catch as
  narrow as the Rust match (only the call that produced the Result).
* `?` on an `Option` inside an Option-returning fn → `if (!x) return std::nullopt;`.
* `format!("text {}", v)` → build the string with `std::to_string` / `snprintf`; keep the text.
* `assert!`, `.unwrap()` / `.expect()` on None/Err, `unreachable!`, explicit `panic!` → `KJ_ASSERT`
  / `panic(...)`. `debug_assert!` → drop (or a comment).
* Index out of bounds is a panic in Rust; in C++ indexing is unchecked. Do not add checks the Rust
  code does not have, except where Rust's implicit bounds check visibly decides behaviour on
  damaged input (comment those).

## Generics, traits, closures
* Generic fn / struct over a trait (`fn f<I: FIo>(io: &mut I)`, `struct FEnc<L: FLanes = FBase>`)
  → template (`template <class I> ... f(I& io, ...)`, `template <class L = FBase> struct FEnc`).
* Trait implemented by unit structs used as type parameters (`FLanes` for `FBase`/`FAvx2`) →
  structs with `static` member functions; `L::find(...)`.
* Associated consts (`const DEC: bool;`) → `static constexpr bool DEC = ...;`.
* Trait objects (`&dyn Input`, `&mut dyn Sink`) → abstract base class with virtual methods.
* `impl FnMut(..)` / `impl Fn(..)` parameters → template parameter `F&& f` (call as `f(...)`);
  closures → lambdas capturing by reference `[&]` unless Rust uses `move` semantics that matter.
* `progress: &mut dyn FnMut(f32)` → `const std::function<void(f32)>& progress`.
* `#[inline(always)]` → `KJ_INLINE`; `#[inline]` → `inline`; `#[inline(never)]` → `KJ_NOINLINE`.
* `#[target_feature(enable = "avx2...")] unsafe fn` → `KJ_AVX2` function. AVX2 intrinsics may only
  appear in `KJ_AVX2` functions. Generic code instantiated for AVX2 lanes (e.g.
  `f_encode_with::<FAvx2>` called from `f_encode_avx2`) must be inlined into the `KJ_AVX2` entry
  function for speed: mark that entry function `KJ_AVX2 KJ_FLATTEN` (+ `KJ_NOINLINE`).
* Intrinsics: same names in `<immintrin.h>`. `core::arch::asm!("/* {0} */", inout(xmm_reg) v, ...)`
  (an optimisation barrier) → `__asm__("" : "+x"(v));`.
* `std::hint::select_unpredictable(c, a, b)` → `select_unpredictable(c, a, b)` (types must match).
* `get_unchecked(i)` / `get_unchecked_mut(i)` → `[i]`.
* `OnceLock` lazy tables → function-local `static` (thread-safe init), returning a reference.
* `const` / `static` items: `const X: u32 = 5;` → `constexpr u32 X = 5;`. Tables built by a Rust
  `const { ... }` block → `constexpr Arr<...> X = [] { ...; return t; }();` (a constexpr
  lambda with loops; C++17 rules: initialize every variable, no `std::array::fill`, no std
  algorithms, no `std::pair` assignment). If a table cannot be `constexpr` (needs floating functions, heap), compute it
  once at run time in a function-local static.
* `impl Trait for T` blocks that only exist for generics may be merged into the struct definition.

## Iterators and slices
Turn iterator chains into plain loops in the same order (the order of side effects and of
floating-point sums matters). `iter().zip()`, `enumerate()`, `chunks_exact(n)`, `windows`,
`rev()`, `step_by`, `take_while(..).count()`, `fold`, `sum`, `any`, `all`, `position`, `max_by_key`
(first or last maximum? Rust's `max_by_key` returns the LAST maximal element, `min_by_key` the
FIRST minimal one) — port exactly. `slice[a..b]` → `s.subspan(a, b - a)`; `&s[a..]` →
`s.subspan(a)`; `s.split_at(k)` → two subspans; `split_at_mut` likewise. `v.extend_from_slice(s)`
→ `v.insert(v.end(), s.begin(), s.end())`. `v.push(x)` → `push_back`. `v.truncate(n)` →
`resize(n)` only if `n < size`. `to_vec()` → `Vec<T>(s.begin(), s.end())`. `copy_from_slice` →
`std::copy` / `memcpy`. `fill` → `std::fill`. `v.len()` → `size()`. `is_empty()` → `empty()`.
`binary_search`, `sort`, `sort_by_key` (stable!) → `std::stable_sort` where Rust's sort is stable
(`sort`, `sort_by`, `sort_by_key` are stable; `sort_unstable*` are not — use `std::sort` only for
those, and only if ties cannot change the result).

## Layout of `komla-jpeg.cpp`
* Sections in the Rust file's order: `prelude` (C++ only), `root` (root items incl. `NATURAL`, CRC,
  `has_avx2`, shared fast/strong tables), `coder`, `detmath`, `primitives`, `ols`, `format`,
  `huff`, `bytecm`, `fast`, `strong`, `model`, `mod` (containers), `cli`.
* Each starts with `// ===== <section> =====` and the Rust section's leading comment block, and
  wraps its content in `namespace kj { ... }`.
* C++ needs declarations before use: order types and functions so that the file compiles
  top-to-bottom (forward-declare, or define member functions out of class after the types they
  need). Items of earlier sections are visible; items of later sections are not.
* `NATURAL` (Rust: in the format section) is defined in `root` because the shared `INTERIOR` table
  needs it; `format` does not define it again.
* Keep the Rust doc comments (as `//` comments) on items; they are the documentation.
* `#[cfg(test)]` modules are not ported.
* `main` is under `#ifndef KJ_NO_MAIN`, so that the file can be `#include`d by
  `tests/hybrid/ffi.cpp`.
* Code under `#ifdef KJ_TRAIN` is C++ only (not in the Rust file): the counters and least-squares
  sums of the priors trainer `tools/train.cpp`. Normal builds do not define it, and the `KJ_ST`
  hooks in the table methods are then empty.

## Checking a change
`make` must stay free of warnings with Clang and with `make CXX=g++` (`-Wall -Wextra`;
`-Wsign-compare` warnings in particular usually mean a missing cast). Then compare with the Rust
tool on a set of files: `EXTRA=1 tests/compare.sh <rust komla-jpeg> ./komla-jpeg <files>`, which
also covers `-t` and the SSE2 paths. To localise a difference, build the hybrid (README.md) and
route one module at a time to C++ with `KJ_CPP`.
