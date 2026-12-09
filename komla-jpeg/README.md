# komla-jpeg (C++)

Lossless JPEG recompression: a C++17 port of the single-file Rust `komla-jpeg` console tool, which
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
| `tools/train.cpp` | trainer of the priors (see Priors) |
| `PORTING.md` | the Rust → C++ translation rules the code follows |
| `tests/compare.sh` | compares the C++ tool with the Rust tool on a set of files |
| `tests/damage.py` | damaged-container test (bit flips and truncations must fail cleanly) |
| `tests/hybrid/` | the Rust tool with selected modules routed to the C++ code (see below) |

## Build

Needs a 64-bit C++17 compiler (Clang or GCC; MSVC is not supported: the code uses `__int128`,
GCC/Clang attributes and builtins) and Python 3 for `priors.inc`. It uses no C++ library: it is
compiled with `-fno-exceptions -fno-rtti -nostdinc++` (C headers only) and linked without
libstdc++/libc++, so the program needs just the C library, libm and the compiler's runtime
(libgcc or compiler-rt: `__int128` division, CPU detection). Any C library with C99 headers
should do, e.g. VS2019's UCRT with Clang (not tested here). The code is also valid C++20.

```bash
make
```

builds `./komla-jpeg` with `clang++ -O3`. Other targets:

| | |
|---|---|
| `make CXX=g++` | GCC build: identical output, 1.1–2x slower than Clang (see below) |
| `make komla-jpeg.exe` | Windows x86-64 cross build with MinGW-w64: compiled by Clang, linked by `x86_64-w64-mingw32-gcc` (no C++ library); `WINCC=x86_64-w64-mingw32-g++` compiles with MinGW's GCC instead |
| `make komla-jpeg-san` | `-O1` build with ASan, UBSan and bounds-checked containers (`KJ_BOUNDS`); `CXX=g++` uses GCC's sanitizer runtime |
| `make komla-jpeg-train` | the priors trainer (see Priors) |

The flags `-fwrapv -ffp-contract=off -fno-strict-aliasing` are required: Rust's release-build
integer wrapping and its unfused floating point are part of the format.

On x86-64 the code needs only SSE2 and dispatches to AVX2/BMI2 versions of the hot loops at run
time, like the Rust tool. `KOMLA_JPEG_NOAVX2=1` forces the SSE2 paths (same output). Other
architectures use the portable code (not tested).

The code has no platform-specific parts: file names go through `argv` and `fopen`, so on Windows
they are limited to the ANSI code page.

## Memory

The models' tables live in one static array of 66 MiB (`MODEL_MEM`; with the other tables the
program's .bss is 69.5 MB): one model is in use at a time, and each starts the array afresh. The
largest are the maximum model (68.3 MB at 2^15 or more blocks per stripe) and the byte model of
stored input (67.5 MB); the strong model takes 3.7 MB, and its stripe and row tables, also taken
from the array, add 0.1–4 MB (at most about 30 MB at the 65,535-pixel width limit); the fast
model 0.55 MB. What depends on the input's size (the file, the coefficients, the output) is
allocated: one to a few hundred blocks per file.

Errors (Rust's `Err`) unwind with `longjmp` to the call that handles them, which frees every
block allocated since it started: the containers' heap keeps its blocks on a list in allocation
order.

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
* The Windows build (`make komla-jpeg.exe`) under Wine 9.0: 99/99 identical `c` outputs and `d`
  round trips.
* Damaged containers: every byte flipped (0x01, 0x10, 0x80) and every truncation, for 7 small
  files in strong and fast mode (58,398 cases) and one in maximum mode (3,667 cases): the
  ASan/UBSan build (GCC's sanitizers) fails or succeeds exactly when the Rust tool does, with the
  same output, and there are no sanitizer reports.
* Images at the width limit (65,500 pixels; 4:2:0, progressive 4:2:0, 4:4:4, CMYK): identical
  in all three modes (the largest MCU rows the stripe coders' scratch memory has to hold).
* The hybrid build with every module routed to C++ (`KJ_CPP=all`): identical output.

One known difference: where damaged input asks for an absurdly large allocation, the C++ tool
panics (`panic: memory allocation failed`, abort) where Rust's allocator aborts with its own
message; the exit is abnormal in both, and no output file is written.

## Priors

`priors/fast_priors.bin` and `priors/strong_priors.bin` (upstream's, unchanged) hold the initial
distributions of the fast and strong models, and the strong model's interior prediction weights.
Every stripe starts from them; without them (flat distributions) the output is 4–8% larger. They
are byte streams that the models' `load` functions parse:

* fast: every table entry as its n−1 cumulative frequencies (u16, of 2^15) and an update count
  (u8; 0: untrained, the initial distribution), every bit as P(0) (u16) and a count (u8);
* strong: per table an update count (u8), a bitmap of the stored entries, then n−1 u16 per stored
  entry (u16 per bit); at the end the 980 prediction weights (i16, 2^-12).

`make komla-jpeg-train` builds a trainer (C++ only: upstream's `komla jtrain` is not in the Rust
tool, so the procedure is this port's own):

```bash
./komla-jpeg-train [-a A] [-m N] fast_priors.bin strong_priors.bin <jpeg>...
./komla-jpeg-train -e fast_priors.bin strong_priors.bin <jpeg>...
```

Training starts from flat distributions and zero weights and makes two passes, each encoding
every file in the fast and strong modes with counts on every table entry (`KJ_TRAIN` hooks in
`komla-jpeg.cpp`): pass 1 fits the prediction weights (ridge least squares per class and position)
and counts, pass 2 counts again with the priors of pass 1, since the contexts depend on the
prediction. Each distribution is its counts with A (default 2) pseudo-counts in the shape of its
initial distribution; entries with fewer than N (default 1) counts stay untrained. `-e`
compresses files with given priors and with the built-in ones, checks the round trip, and prints
the sizes.

Results, sizes relative to the built-in priors (training and test JPEGs made from the 24 Kodak
images with PIL: q50–q95, 4:2:0/4:2:2/4:4:4, progressive, grey, 2x upscaled; the held-out set
is 12 other Kodak images, the A10 set is A10.jpg in 12 variants and 3 large images):

| priors | Kodak held-out fast / strong | A10 set fast / strong |
|---|---|---|
| none (flat) | +7.19% / +7.97% | +4.35% / +4.62% |
| trained on 12 Kodak images × 3 encodings, 2.9 MB (2.4 s) | −0.24% / −0.29% | +0.06% / +0.33% |
| trained on 24 Kodak images × 8 encodings, 21 MB | (training set) | −0.37% / −0.05% |

To use trained priors, copy them over `priors/*.bin` and rebuild. That makes another format:
the output no longer matches the Rust tool's, and files compressed with one set of priors cannot
be decompressed with another.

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
