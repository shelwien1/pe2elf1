# komla-jpeg (C++)

Lossless JPEG recompression: a C++20 port of the single-file Rust `komla-jpeg` console tool, which
is derived from Komla ([paatai/Compress](https://github.com/paatai/Compress) at commit 40ca780, MIT,
see `LICENSE`). It writes and reads the same `.komla` containers, and its output is byte-identical
to the Rust tool's in every mode.

```
komla-jpeg c [-s|-f|-m] [-t] <input> <output>
komla-jpeg d <input> <output>

  -s, --strong   Komla strong (default)      -f, --fast   Komla fast
  -m, --maximum  Komla maximum               -t           decode the result and compare before writing
```

Input that is not a JPEG the models can code is stored (with a general-purpose byte coder), so `c`
accepts any file and `d` always restores it exactly.

## Files

| | |
|---|---|
| `komla-jpeg.cpp` | the whole program, one file, sections in the Rust file's order |
| `priors/*.bin` | the fast and strong model priors, embedded at build time |
| `tools/gen_priors.py` | turns the priors into `priors.inc` (C arrays), which the build generates |
| `PORTING.md` | the Rust → C++ translation rules the code follows |
| `tests/compare.sh` | compares the C++ tool with the Rust tool on a set of files |
| `tests/damage.py` | damaged-container test (bit flips and truncations must fail cleanly) |
| `tests/hybrid/` | the Rust tool with selected modules routed to the C++ code (see below) |

## Build

Needs a 64-bit C++20 compiler (Clang or GCC; MSVC is not supported: the code uses `__int128`,
GCC/Clang attributes and builtins) and Python 3 for `priors.inc`.

```bash
make
```

builds `./komla-jpeg` with `clang++ -O3`. Other targets:

| | |
|---|---|
| `make CXX=g++` | GCC build: identical output, 1.1–2x slower than Clang (see below) |
| `make komla-jpeg.exe` | Windows x86-64 cross build with MinGW-w64: compiled by Clang, linked by `x86_64-w64-mingw32-g++`; `WINCC=x86_64-w64-mingw32-g++` compiles with MinGW's GCC instead |
| `make komla-jpeg-san` | `-O1` build with ASan, UBSan and bounds-checked std containers |

The flags `-fwrapv -ffp-contract=off -fno-strict-aliasing` are required: Rust's release-build
integer wrapping and its unfused floating point are part of the format.

On x86-64 the code needs only SSE2 and dispatches to AVX2/BMI2 versions of the hot loops at run
time, like the Rust tool. `KOMLA_JPEG_NOAVX2=1` forces the SSE2 paths (same output). Other
architectures use the portable code (not tested).

On Windows the tool takes its arguments from the UTF-16 command line and opens files by their
UTF-16 names, so any file name works; messages are written as UTF-8.

The Clang + MinGW link prints `duplicate section ... has different size` warnings for the type
names of `std::exception` (Clang and GCC lay them out differently); they are harmless.

## Speed

Minimum CPU seconds over several runs, Linux x86-64 with AVX2 (4 cores, other jobs running, so
±5%); Rust built with its crate's release profile.

| file | mode | Rust c / d | C++ Clang 18 -O3 c / d | C++ GCC 13 -O3 c / d |
|---|---|---|---|---|
| big_420.jpg, 4096x3072, 1.4 MB | strong | 0.239 / 0.214 | 0.241 / 0.217 | 0.336 / 0.305 |
| | fast | 0.123 / 0.094 | 0.123 / 0.091 | 0.170 / 0.190 |
| | maximum | 5.88 / 5.97 | 4.81 / 4.84 | 5.21 / 5.33 |
| A10.jpg, 1152x864 4:4:4, 842 kB | strong | 0.105 / 0.096 | 0.115 / 0.109 | 0.145 / 0.128 |
| | fast | 0.061 / 0.046 | 0.065 / 0.047 | 0.077 / 0.075 |

Clang matches rustc, which also uses LLVM. GCC executes more instructions on the
arithmetic-coder loops, mispredicts more branches, and does not inline the generic coder into the
AVX2 entry points (`KJ_FLATTEN` is applied only for Clang: GCC's `flatten` made it slower).

## Tests

```bash
EXTRA=1 tests/compare.sh <rust komla-jpeg> ./komla-jpeg <files>...
```

For every file and mode (`MODES`, default `s f m`) the C++ `c` output must equal the Rust output
byte for byte, each tool must decode the other's container to the original, and with `EXTRA=1`
also `c -t` and the SSE2 paths (`KOMLA_JPEG_NOAVX2=1`) are checked.

```bash
tests/damage.py ./komla-jpeg <small jpeg>...
```

flips bits and truncates containers: `d` must fail without leaving an output file, or restore
the original exactly.

What was checked for this port, on 33 files (A10.jpg and variants made from it: progressive,
4:2:0/4:2:2/4:4:4, grey, CMYK, restart intervals, odd sizes, optimised tables, truncated and
doubled files; three large images up to 6000x4000; small fixtures; damaged and non-JPEG inputs),
in all three modes:

* `compare.sh` with `EXTRA=1`: 99/99 file/mode pairs identical, for the Clang and the GCC build.
* The Windows build (`make komla-jpeg.exe`, and the MinGW GCC build) under Wine 9.0: 99/99
  identical `c` outputs and `d` round trips, plus Unicode file names, `-t`, the SSE2 paths and
  error exits.
* Damaged containers: every byte flipped (0x01, 0x10, 0x80) and every truncation, for 7 small
  files in strong and fast mode (58,398 cases) and one in maximum mode (3,667 cases): the
  ASan/UBSan build fails or succeeds exactly when the Rust tool does, with the same output, and
  there are no sanitizer reports.

One known difference: where damaged input asks for an absurdly large allocation, the C++ tool
terminates with an uncaught `std::bad_alloc` (abort) rather than with Rust's allocation-failure
abort; the exit is abnormal in both, and no output file is written.

## Hybrid build (Rust calling the C++ code)

`tests/hybrid` builds the Rust tool with hooks that send selected codec entry points to the C++
code over a C ABI (`ffi.cpp` includes `komla-jpeg.cpp` with `KJ_NO_MAIN`). It was used to port
module by module, and is the quickest way to find which module a difference comes from.

```bash
make priors.inc
cd tests/hybrid && ./setup.sh <rust komla-jpeg crate dir> && cargo build --release
KJ_CPP=bytecm,lite,fast target/release/komla-jpeg-hybrid c -f in.jpg out.komla
```

`KJ_CPP` takes a comma-separated list of `bytecm`, `lite`, `bytes`, `fast`, `strong`, `max`, or
`all`; unset, the program is the plain Rust tool. `setup.sh` copies the crate's `main.rs` and
priors and patches the hooks in (`patch.py`, `hy.rs`).
