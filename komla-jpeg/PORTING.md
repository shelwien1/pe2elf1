# Rust → C++ translation rules for komla-jpeg

Source: `main.rs` (single-file Rust, 10,021 lines). Target: `komla-jpeg.cpp`, C++17, Clang 18 /
GCC 13, one translation unit whose sections follow the Rust file's (the structs and the large
functions in `.inc` files, see Layout), everything inside `namespace kj { ... }`.
The port was written section by section under these rules; they remain the rules for any change,
so that the C++ code can be compared with the Rust line by line.
The C++ output must be **bit-exact** with the Rust program (compressed files byte-identical, decode
identical). Fidelity beats elegance: port statement by statement, keep names, keep order of
operations, keep integer widths. Do not "improve" or simplify algorithms.

Build flags (assume them): `-std=c++17 -O3 -fwrapv -ffp-contract=off -fno-strict-aliasing
-fno-exceptions -fno-rtti -nostdinc++`, linked with `-nostdlib++ -lm`. `-fwrapv` makes signed
overflow wrap like Rust release builds. `-ffp-contract=off` forbids FMA contraction (rustc never
contracts). The last three flags keep the C++ library out: no exceptions, no RTTI, no C++ header.

## Prelude (the first section of `komla-jpeg.cpp`, C++ only)
The prelude replaces the C++ library with the subset of Rust's that the code uses, all in
namespace `kj`:
* Type aliases `u8 u16 u32 u64 i8 i16 i32 i64 usize isize f32 f64 u128`.
* `Vec<T>`: Rust's `Vec` with the `std::vector` method names used (`push_back`, `resize`,
  `reserve`, `insert`, `erase`, `assign`, `truncate`, `set_len`, ...). Its elements are moved
  by `memcpy` when it grows (every type here is trivially relocatable, as all Rust types are).
  Blocks come from the tracked heap (see Errors), 16-byte aligned as `malloc`'s (the 32-byte
  aligned distributions live in model memory, see Memory).
* `Span<T>` (pointer and length: `subspan`, ...), `Slice<T>` = `Span<const T>`
  (`&[T]`), `SliceMut<T>` = `Span<T>` (`&mut [T]`). A span converts from a `Vec`, an `Arr`, an
  `ArrVec` or a C array.
* `Arr<T,N>` (Rust's array, an aggregate with member `el`), `ArrVec<T,N>` (an array with a
  length: a `Vec` with a fixed capacity, for bounded lists).
* `Option<T>` (`None`, `has_value`, `*`, `->`, `value_or`, `take`, `emplace`), `Result<T,E>`
  (`is_ok`, `ok`, `err`), `Pair<A,B>` (`first`, `second`), `Tuple<...>` (3 to 6 elements,
  `_0` .. `_5`), `get<I>(t)`, structured bindings on both.
* `String` (bytes with a terminating 0, `c_str()`), `to_string(integer)`, `operator+`.
* `FnRef<R(A...)>`: a non-owning reference to a callable (`&mut dyn FnMut`); the callable must
  outlive it.
* `move`, `forward`, `swap`, `exchange`, `min`, `max`, `clamp`, `copy`, `fill`, `fill_n`,
  `equal`, `find`, `Lim<T>` (numeric limits), `KJ_PLACE(p) T(...)` (placement new).
* `fail(msg)`, `attempt(f)`, `error_msg()` (Rust's `Err`, see Errors), `panic(msg)`,
  `KJ_ASSERT(c)`, `KJ_BOUND(c)` (Rust's bounds checks, in `KJ_BOUNDS` builds only).
* Model memory: `ModelScope`, `ModelMark`, `model_vec<T>(n, v)` (see Memory).
* `lz32/lz64`, `tz32/tz64`, `pop64` (GCC/Clang builtins), `bit_cast<T>(x)` (memcpy),
  `uabs32/uabs64/uabs16`, `sat_sub`, `f2i<T>(f64)`, `select_unpredictable`.
* Macros `KJ_INLINE` (= `#[inline(always)]`), `KJ_NOINLINE`, `KJ_FLATTEN`, `KJ_X86` (defined on
  x86-64; `#[cfg(target_arch = "x86_64")]` → `#if KJ_X86`, `#[cfg(not(...))]` → `#else`/`#if
  !KJ_X86`), `KJ_AVX2` (1 where the build target has AVX2, BMI1/2, LZCNT and POPCNT, else 0).
* `F_PRIORS` and `S_PRIORS` (`Slice<u8>`) over the arrays of the generated `priors.inc`.

Headers: only C headers (`<stdint.h>`, `<stddef.h>`, `<string.h>`, `<stdlib.h>`, `<stdio.h>`,
`<math.h>`, `<float.h>`, `<setjmp.h>`, in the prelude; `<errno.h>`, `<time.h>` and
`<signal.h>` in cli) and `<immintrin.h>`. C functions and types are written without `std::`
(`fopen`, `memcpy`, `round`, `FILE`, `size_t`, ...). No C++ header, no `std::` anywhere, no
platform headers.

## Language level
C++17 with the GCC/Clang extensions used (`__int128`, `__builtin_*`, `__attribute__`). No
exceptions (`throw`, `try`, `catch`), no RTTI (`dynamic_cast`, `typeid`), no virtual functions,
no `new`/`delete` (only `KJ_PLACE`), no static objects with constructors or destructors (a
function-local `static` of such a type needs the C++ runtime's guard functions). No `requires`,
concepts, defaulted `operator==`, designated initializers or other C++20 features. The code is
also valid C++20.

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
| `Vec<T>` | `Vec<T>`; `vec![x; n]` → `Vec<T>(n, x)` (never braces: `Vec<u8>{x}` is not a one-element vector); `Vec::new()` → `{}`; a list with a small bound → `ArrVec<T,N>`; a model's table → `model_vec` (see Memory) |
| `&[T]` | `Slice<T>` (pass by value); `&mut [T]` → `SliceMut<T>` |
| `&mut [&mut [i16]]` (planes) | `SliceMut<SliceMut<i16>>`; `&[&mut [i16]]` → `Slice<SliceMut<i16>>` |
| `Box<[T; N]>` / `Box<T>` | the value itself (`Option<Arr<T,N>>`) or a `Vec<T>` |
| `String` / `&str` | `String` / `const String&` or `const char*` |
| `(A, B)` | `Pair<A,B>` or `Tuple<...>` (structured bindings for `let (a, b) = ...`) |
| `Option<T>` | `Option<T>`; `Option<&T>` → `const T*` (nullptr = None) |
| `Result<T, String>` | return `T` and `fail` on Err: see Errors |
| `Result<(), String>` | `void`, fails |
| `Result<T, E>` matched on the spot | `Result<T, E>` (`is_ok`, `ok`, `err`) |
| enums with data | a tagged struct, or one `Option` per variant (local to its section) |
| `PhantomData<L>` | drop it (the type parameter stays a template parameter) |
| `#[repr(C, align(32))] struct FCdf([u16; 16])` | `struct alignas(32) Cdf { Arr<u16,16> _0; };` (a template here, see Generics) |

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
6. **Methods**: `leading_zeros` → `lz32/lz64` (defined for 0), `trailing_zeros` → `tz32/tz64`,
   `count_ones` → `pop64`, `unsigned_abs` → `uabs32/uabs64/uabs16`, `abs` → `x < 0 ? -x : x`
   in the same type (`i32::abs(i32::MIN)` wraps with -fwrapv), `saturating_sub` (unsigned) →
   `sat_sub`, `saturating_add` → explicit clamp, `min/max/clamp` → the prelude's `min/max/clamp`
   with both arguments of the same type (write `min<u32>(a, b)` if needed), `pow` →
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
* `Err(e)` / `return Err(x.into())` → `fail(x)`: it `longjmp`s to the innermost `attempt`, with the
  message in `error_msg()`. Without one, it prints `error: <msg>` and exits with status 1 (as the
  Rust `main` does on Err).
* `println!` / `eprintln!` → `cli_print(stdout|stderr, line, label)`: a write error panics as
  Rust's does, except EBADF (a closed descriptor), which Rust ignores; `main` ignores SIGPIPE as
  the Rust runtime does, so a closed pipe is the error EPIPE.
* `expr?` on a `Result` → just `expr` (the failure propagates).
* `match r { Ok(v) => A, Err(e) => B }`, `if let Ok(..)`, `.is_ok()`, `.ok()`, `.unwrap_or(..)`,
  `.map_err(..)` on a Result → `if (attempt([&] { v = ...; })) A else B` (`attempt(f)` runs `f`
  and returns false if it failed). Keep the attempt as narrow as the Rust match (only the call
  that produced the Result).
* A failure frees what was allocated since its `attempt` started, like Rust dropping the values
  on the way: every `Vec` and `String` block is on a list in allocation order (the tracked heap),
  and `fail` frees the blocks newer than the attempt's mark; it also restores the model memory
  (`ModelScope`, `model_vec`). No destructor runs. So inside an attempt, store memory allocated
  there into an outer object only once nothing after it can fail (assign the result at the end,
  or to an `Option` declared outside). An outer object modified in place is fine only if the
  attempt then returns normally: a grown block keeps the age of the block it replaces, but the
  first block of an outer container that was empty, and the blocks of elements it gained, are
  newer than the mark, so a failure frees them while the object still points at them.
* `?` on an `Option` inside an Option-returning fn → `if (!x) return None;`.
* `format!("text {}", v)` → build the string with `to_string` / `snprintf`; keep the text.
* `assert!`, `.unwrap()` / `.expect()` on None/Err, `unreachable!`, explicit `panic!` → `KJ_ASSERT`
  / `panic(...)`. `debug_assert!` → drop (or a comment).
* Index out of bounds is a panic in Rust; in C++ indexing is unchecked. Do not add checks the Rust
  code does not have, except where Rust's implicit bounds check visibly decides behaviour on
  damaged input (comment those).

## Generics, traits, closures
* Generic fn / struct over a trait (`fn f<I: FIo>(io: &mut I)`, `struct FEnc<L: FLanes = FBase>`)
  → template (`template <class I> ... f(I& io, ...)`, `template <class L> struct ...`).
* Trait implemented by unit structs used as type parameters (`FLanes` for `FBase`/`FAvx2`) →
  structs with `static` member functions; `L::find(...)`.
* Associated consts (`const DEC: bool;`) → `static constexpr bool DEC = ...;`.
* Trait objects (`&dyn Input`, `&mut dyn Sink`) → one concrete struct covering the
  implementations (no virtual functions: `Input` is a slice, optionally a window into another
  `Input`).
* `impl FnMut(..)` / `impl Fn(..)` parameters → template parameter `F&& f` (call as `f(...)`);
  closures → lambdas capturing by reference `[&]` unless Rust uses `move` semantics that matter.
* `progress: &mut dyn FnMut(f32)` → `const FnRef<void(f32)>& progress` (pass a named lambda; a
  temporary would end before the `FnRef`).
* `#[inline(always)]` → `KJ_INLINE`; `#[inline]` → `inline`; `#[inline(never)]` → `KJ_NOINLINE`;
  `#[cold]` → nothing (GCC's `cold` on the decoders' `next_chunk` made decoding 1.6x slower).
* No run-time CPU dispatch: the build target decides. `#[target_feature(enable = "avx2...")]
  unsafe fn` → a plain function under `#if KJ_AVX2`; Rust's `if has_avx2() { x_avx2(..) } else {
  x_sse2(..) }` → one function using the version the target has (`FTarget`/`STarget`, the lane
  types `FAvx2`/`SAvx2` where `KJ_AVX2`, else `FBase`/`SBase`). Generic code instantiated for the
  lanes (e.g. `f_encode_with<FTarget>` called from `f_encode_stripe`) must be inlined into that
  entry function for speed: mark it `KJ_FLATTEN KJ_NOINLINE`.
* Intrinsics: same names in `<immintrin.h>`. `core::arch::asm!("/* {0} */", inout(xmm_reg) v, ...)`
  (an optimisation barrier) → `__asm__("" : "+x"(v));`.
* `std::hint::select_unpredictable(c, a, b)` → `select_unpredictable(c, a, b)` (types must match).
* `get_unchecked(i)` / `get_unchecked_mut(i)` → `[i]`.
* `OnceLock` lazy tables → a global table and a flag, filled by a `KJ_NOINLINE` function on
  first use (`tables()`, `reciprocals()`); the program has one thread.
* `const` / `static` items: `const X: u32 = 5;` → `constexpr u32 X = 5;`. Tables built by a Rust
  `const { ... }` block → `constexpr Arr<...> X = [] { ...; return t; }();` (a constexpr
  lambda with loops; C++17 rules: initialize every variable). If a table cannot be `constexpr`
  (needs floating functions), compute it once at run time as above. A global of a type with a
  constructor needs a guard or a static initializer: give such tables no member initializers.
* `impl Trait for T` blocks that only exist for generics may be merged into the struct definition.
* Code that Rust writes out more than once is one definition here, marked `(C++: Rust repeats
  ...)`. Fast and strong models: `Cdf<R>` (FCdf, SCdf), `adapt_bit<R>`, `RansEnc`/`RansDec`
  (FEnc/FDec, SEnc/SDec), `CdfTable` and `CountedBits` (the common part of FTable/STable and
  FCountedBits/SCountedBits), `cdf_find`, `update_shifts`, `luma_hint`, `token_range`; `R` is the
  model's rates of adaptation (`FRate`, `SRate`). Elsewhere: `BitCoder` (`code_raw`),
  `encode_with`/`decode_with` (bytecm), `mcu_units`, `put_restart`, `put_end`, `split_rows`,
  `ScanEnc::all`, `jpeg_info`. A Rust change to one copy goes into the shared code; if the copies
  then differ, split it again.

## Iterators and slices
Turn iterator chains into plain loops in the same order (the order of side effects and of
floating-point sums matters). `iter().zip()`, `enumerate()`, `chunks_exact(n)`, `windows`,
`rev()`, `step_by`, `take_while(..).count()`, `fold`, `sum`, `any`, `all`, `position`, `max_by_key`
(first or last maximum? Rust's `max_by_key` returns the LAST maximal element, `min_by_key` the
FIRST minimal one) — port exactly. `slice[a..b]` → `s.subspan(a, b - a)`; `&s[a..]` →
`s.subspan(a)`; `s.split_at(k)` → two subspans; `split_at_mut` likewise. `v.extend_from_slice(s)`
→ `v.append(s.data(), s.size())` or `v.insert(v.end(), s.begin(), s.end())`. `v.push(x)` →
`push_back`. `v.truncate(n)` → `truncate(n)`. `to_vec()` → `Vec<T>(s.begin(), s.end())`.
`copy_from_slice` → `copy` / `memcpy`. `fill` → `fill` / `fill_n`. `v.len()` → `size()`.
`is_empty()` → `empty()`. There is no sort: the Rust code sorts nothing that needs one (a sort,
if ever needed, must be stable where Rust's is: `sort`, `sort_by`, `sort_by_key`).

## Memory
* The models' tables are not vectors but views into one static array, `g_model_mem`
  (`MODEL_MEM` = 66 MiB, in .bss): one model is in use at a time, so each starts the array afresh.
  A coder opens a `ModelScope` before it builds its model; `model_vec<T>(n, v)` (Rust's
  `vec![v; n]`) returns a `SliceMut<T>` of model memory. Using model memory outside a scope, a
  second scope inside one, or more than `MODEL_MEM` is a panic. The comment at `MODEL_MEM` lists
  the measured peaks; a change to a model's tables must keep its peak below it.
* The stripe coders also take their per-stripe tables from model memory, and under a
  `ModelMark` (which releases what was taken after it at its end) the scratch of each MCU row.
* What depends on the input's size (file buffers, coefficients, containers' sections) stays in
  `Vec`s; small bounded lists (components, MCU blocks) are `ArrVec`s or `Arr`s. A list that
  exists once per scan stays a `Vec` (on the heap at its length, as in Rust) even where it is
  bounded: a file can hold 100,000s of scans, and their Huffman tables at their bound took six
  times Rust's memory.
* Stack: a `-3` container nests once per image of a file of concatenated JPEGs, and neither tool
  limits the depth (`MAX_DEPTH` is for `-1` and `-2`): `analyze` → `encode_trailer` → `compress`
  → `prepare`, and `rebuild` → `decode_trailer` → `decompress` → `finish`. These functions must
  need no more stack per level than Rust's, or a file the Rust tool handles overflows the stack
  here. The inline lists make that a matter of care: a `Layout` is about 0.9 kB (its `Frame` has
  the components inline, each with its quantization table), where Rust's is a few pointers.
  Hence three functions that are C++ only, `KJ_NOINLINE` and hold what does not recurse:
  `analyze_image` and `rebuild_image` (all of `analyze` and `rebuild` but the trailer; the
  stripes, which need the frame, are cut before the trailer is coded, and not after it as in
  Rust) and `compress_prepared` (`compress` after `prepare`); and `prepare` builds its
  `Prepared` in place. A large local in a function on these two paths belongs in such a helper.
  README.md, "Memory", has the measured stack per level.

## Layout of `komla-jpeg.cpp`
* Sections in the Rust file's order: `prelude` (C++ only), `root` (root items incl. `NATURAL`, CRC,
  shared fast/strong tables), `coder`, `detmath`, `primitives`, `ols`, `format`,
  `huff`, `bytecm`, `fast`, `strong`, `model`, `mod` (containers), `cli`.
* Each starts with `// ===== <section> =====` and the Rust section's leading comment block, and
  wraps its content in `namespace kj { ... }`.
* `komla-jpeg.cpp` itself holds each section's constants, tables, aliases and small functions.
  The rest is in `.inc` files next to it (no subdirectories), named after the section, each
  included at the place its item has in the section:
  * a struct: `<section>_<Name>.inc`, with the specializations of a template in the same file
    (the strong section defines `SSimdOps` once per build target: `strong_SSimdOps_x86.inc`
    and `strong_SSimdOps_scalar.inc`);
  * a function of 40 lines or more: `<section>_<name>.inc`;
  * a member function of 40 lines or more, or a nested struct: `<section>_<Struct>_<name>.inc`,
    included in the struct's body and written without the body's indentation.

  An `.inc` file starts with a comment line that names its item, holds the item with its doc
  comment, and is not compiled on its own. An `#if` around an item stays in `komla-jpeg.cpp`,
  around the `#include`. A new struct, or a function that reaches 40 lines, gets its file; the
  Makefile depends on `*_*.inc` (`priors.inc` is the generated one).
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
* `c -z` is C++ only: `g_no_priors` makes the fast and strong models skip their priors (as empty
  priors do), and their containers, nested ones included, carry `VERSION_FLAT` (2), which
  `decompress_with` reads into `g_no_priors` and `restore` requires of every nested container.
  Without `-z` nothing changes: version 1 is written and required, as in Rust. Each of these
  lines is marked `(C++ only)`.

## Checking a change
`make` must stay free of warnings with Clang and with `make CXX=g++` (`-Wall -Wextra`;
`-Wsign-compare` warnings in particular usually mean a missing cast), and link without the C++
library (`nm` shows no `std::` or `__cxa_` symbol). Then compare with the Rust
tool on a set of files: `EXTRA=1 tests/compare.sh <rust komla-jpeg> ./komla-jpeg <files>`, which
also covers `-t`; for the SSE2 paths, again on a `make ARCH=-march=x86-64` build. To localise a difference, build the hybrid (README.md) and
route one module at a time to C++ with `KJ_CPP`.
