# komla-jpeg (C++)

Lossless JPEG recompression: a C++17 port of the single-file Rust `komla-jpeg` console tool, which
is derived from Komla ([paatai/Compress](https://github.com/paatai/Compress) at commit 40ca780, MIT,
see `LICENSE`). It writes and reads the same `.komla` containers, and its output is byte-identical
to the Rust tool's at every level (`-z`, this port's own option, aside).

```
komla-jpeg c [-1|-2|-3] [-t] [-z] <input> <output>
komla-jpeg d <input> <output>

  -1  Komla fast       -2  Komla strong (default)       -3  Komla maximum
  -t  decode the result and compare before writing
  -z  start -1/-2 from constant statistics, not the built-in priors (this tool only)
```

The levels are the Rust tool's modes `-f`, `-s` and `-m` (`--fast`, `--strong`, `--maximum`),
which this tool does not accept.

`-z` codes `-1` and `-2` without the priors (see Priors): every stripe's model starts from the
constant initial statistics in the code (flat or geometric distributions, zero prediction
weights), as the trainer does. Output is about 4% larger (3.9% at `-1`, 4.1% at `-2` over the
test files; 3.5–4.7% on the two photos of the Speed table). The container then has version 2, which `d` reads and the Rust tool
rejects (`unsupported Komla JPEG version 2`). `-3` uses no priors, so `-z` does not change it.

Input that is not a JPEG the models can code is stored (with a general-purpose byte coder), so `c`
accepts any file and `d` always restores it exactly.

## Files

| | |
|---|---|
| `komla-jpeg.cpp` | the program, one translation unit, sections in the Rust file's order: constants, tables, small functions |
| `<section>_*.inc` | its structs (`strong_SModel.inc`) and its functions of 40 lines or more (`mod_restore.inc`, `strong_SModel_block.inc`), one per file, included by `komla-jpeg.cpp` |
| `priors/*.bin` | the fast and strong model priors, embedded at build time |
| `tools/gen_priors.py` | turns the priors into `priors.inc` (C arrays), which the build generates |
| `tools/train.cpp` | trainer of the priors (see Priors) |
| `ALGORITHMS.md` | the compression algorithms: JPEG layer, containers, entropy coders, the three models |
| `PORTING.md` | the Rust → C++ translation rules the code follows |
| `tests/compare.sh` | compares the C++ tool with the Rust tool on a set of files |
| `tests/damage.py` | damaged-container test (bit flips and truncations must fail cleanly) |
| `tests/hybrid/` | the Rust tool with selected modules routed to the C++ code (see below) |

## Build

Needs a 64-bit C++17 compiler (Clang or GCC; MSVC is not supported: the code uses `__int128`,
GCC/Clang attributes and builtins) and Python 3 for `priors.inc`. It uses no C++ library: it is
compiled with `-fno-exceptions -fno-rtti -nostdinc++` (C headers only) and linked without
libstdc++/libc++, so the program needs just the C library, libm and the compiler's runtime
(libgcc or compiler-rt: `__int128` division). Any C library with C99 headers
should do, e.g. VS2019's UCRT with Clang (not tested here). The code is also valid C++20.

```bash
make
```

builds `./komla-jpeg` with `clang++ -O3` for the build target in `ARCH`. Other targets:

| | |
|---|---|
| `make CXX=g++` | GCC build: identical output, up to 1.7x slower than Clang (see Speed) |
| `make komla-jpeg.exe` | Windows x86-64 cross build with MinGW-w64: compiled by Clang, linked by `x86_64-w64-mingw32-gcc` (no C++ library); `WINCC=x86_64-w64-mingw32-g++` compiles with MinGW's GCC instead |
| `make komla-jpeg-san` | `-O1` build with ASan, UBSan and bounds-checked containers (`KJ_BOUNDS`); `CXX=g++` uses GCC's sanitizer runtime |
| `make komla-jpeg-train` | the priors trainer (see Priors) |

The flags `-fwrapv -ffp-contract=off -fno-strict-aliasing` are required: Rust's release-build
integer wrapping and its unfused floating point are part of the format.

The hot loops have SSE2 and AVX2/BMI2 versions on x86-64; the build target chooses, at compile
time (the Rust tool chooses at run time). The Makefile's default on an x86-64 host is
`ARCH="-march=x86-64-v3 -mprefer-vector-width=128"`: AVX2, BMI1/2, LZCNT (Intel Haswell, AMD Zen
and later). The binary does not check the CPU, and stops with an illegal instruction on one without
them; for those, `make ARCH=-march=x86-64` builds the SSE2 versions (any x86-64; same output,
`-2` 1.2–1.4x slower, `-1` and `-3` up to 1.1x; see Speed). `-mprefer-vector-width=128` keeps the compiler's
own vectorization at 128 bits (the explicit AVX2 code is 256-bit): with 256 bits, `-3` is 10-15%
slower. Other architectures use the portable code (not tested), with `ARCH` empty unless given.

The code has no platform-specific parts: file names go through `argv` and `fopen`, so on Windows
they are limited to the ANSI code page.

## Memory

The models' tables live in one static array of 66 MiB (`MODEL_MEM`; with the other tables the
program's .bss is 69.5 MB): one model is in use at a time, and each starts the array afresh. The
largest are the maximum model (68.3 MB at 2^15 or more blocks per stripe) and the byte model of
stored input (67.5 MB); the strong model takes 3.7 MB, and its stripe and row tables, also taken
from the array, add 0.1–4 MB (at most about 30 MB at the 65,535-pixel width limit); the fast
model 0.55 MB. What depends on the input's size (the file, the coefficients, the output) is
allocated: one to a few hundred blocks per file. A file of 100,000 tiny scans (1.1 MB), whose
per-scan tables are allocated as in Rust, peaks at 585 MB (Rust: 510 MB) to compress and 546 MB
(486 MB) to restore.

Errors (Rust's `Err`) unwind with `longjmp` to the call that handles them, which frees every
block allocated since it started: the containers' heap keeps its blocks on a list in allocation
order.

Stack: a `-3` container of a file of concatenated JPEGs nests one level per image, without a
limit, as in the Rust tool. A level takes 1.0 kB of stack to compress (Rust: 1.07 kB) and 0.6 kB
to restore (Rust: 1.14 kB); with a 1 MB stack `d` restores a container 1,713 levels deep (GCC
build: 1,542), the Rust tool one of 868.

## Speed

Minimum CPU seconds over several runs, Linux x86-64 with AVX2 (4 cores, other jobs running, so
±10%); Rust built with its crate's release profile, the C++ builds with the Makefile's defaults
(`-O3`, x86-64-v3), the last column with `ARCH=-march=x86-64` (SSE2).

| file | level | Rust c / d | C++ Clang 18 c / d | C++ GCC 13 c / d | Clang, SSE2 c / d |
|---|---|---|---|---|---|
| big_420.jpg, 4096x3072, 1.4 MB | -2 | 0.225 / 0.203 | 0.247 / 0.218 | 0.296 / 0.283 | 0.371 / 0.308 |
| | -1 | 0.118 / 0.087 | 0.108 / 0.080 | 0.131 / 0.096 | 0.117 / 0.093 |
| | -3 | 6.21 / 5.83 | 4.89 / 4.82 | 4.95 / 5.02 | 5.14 / 5.05 |
| A10.jpg, 1152x864 4:4:4, 842 kB | -2 | 0.104 / 0.097 | 0.116 / 0.101 | 0.133 / 0.126 | 0.144 / 0.123 |
| | -1 | 0.057 / 0.042 | 0.053 / 0.039 | 0.059 / 0.047 | 0.055 / 0.046 |

Clang is within the noise of rustc (which also uses LLVM) at -1 and -2, and faster at -3. GCC
executes more instructions on the arithmetic-coder loops, mispredicts more branches, and does not
inline the generic coder into the stripe coders' entry points (`KJ_FLATTEN` is applied only for
Clang: GCC's `flatten` made it slower).

## Tests

```bash
EXTRA=1 tests/compare.sh <rust komla-jpeg> ./komla-jpeg <files>...
```

For every file and level (`LEVELS`, default `1 2 3`) the C++ `c` output must equal the Rust output
byte for byte, each tool must decode the other's container to the original, and with `EXTRA=1`
also `c -t` is checked. The SSE2 paths are checked by running it on an `ARCH=-march=x86-64` build.

```bash
tests/damage.py ./komla-jpeg <small jpeg>...
```

flips bits and truncates containers: `d` must fail without leaving an output file, or restore
the original exactly.

What was checked for this port, on 33 files (A10.jpg and variants made from it: progressive,
4:2:0/4:2:2/4:4:4, grey, CMYK, restart intervals, odd sizes, optimised tables, truncated and
doubled files; three large images up to 6000x4000; small fixtures; damaged and non-JPEG inputs),
at all three levels:

* `compare.sh` with `EXTRA=1`: 99/99 file/level pairs identical, for the Clang build (x86-64-v3
  and x86-64 targets) and the GCC build.
* The Windows build (`make komla-jpeg.exe`) under Wine 9.0: 99/99 identical `c` outputs and `d`
  round trips.
* Damaged containers: every byte flipped (0x01, 0x10, 0x80) and every truncation, for 7 small
  files at `-1` and `-2` (58,398 cases), two at `-3` (12,342 cases) and a file of three
  concatenated JPEGs at `-3` (8,483 cases): the
  ASan/UBSan build (GCC's sanitizers) fails or succeeds exactly when the Rust tool does, with the
  same output, and there are no sanitizer reports.
* `-z` containers of the same 7 files at `-1` and `-2` (`FLAGS=-z LEVELS=12 tests/damage.py`
  with the ASan/UBSan build): 51,744 damaged copies, 51,342 rejected without output, 402
  restored exactly, none wrong; no sanitizer reports. Their round trips (`c -z -t`, then `d`)
  pass on all test files, and every build writes the same bytes.
* Images at the width limit (65,500 pixels; 4:2:0, progressive 4:2:0, 4:4:4, CMYK): identical
  at all three levels (the largest MCU rows the stripe coders' scratch memory has to hold).
* The hybrid build with every module routed to C++ (`KJ_CPP=all`): identical output.
* Files of concatenated JPEGs, whose `-3` containers nest one level per image: 30, 90 and 1,500
  images give the Rust tool's containers and are restored; a container 2,999 levels deep is
  restored to the same bytes. The stack per level is in "Memory".
* Differential fuzzing against the Rust tool (exit status, messages and bytes of `c` at every
  level and of `d`) with the Clang (x86-64-v3 and x86-64), GCC, portable and ASan/UBSan builds:
  about 19,000 synthetic JPEGs (random sampling factors, scan scripts, Huffman tables, restart
  intervals, coefficient ranges, trailers), about 9,000 malformed ones, 2,200 concatenations
  of JPEGs, malformed JPEGs and garbage, and about 60,000 damaged containers. No difference
  but the first two below, and no sanitizer reports but ASan's own out-of-memory in the first.
* Console write errors (stdout or stderr on a full device or a closed pipe, a closed stdout):
  the same exit status as the Rust tool's (an abort, or 0 for a closed descriptor).

Known differences:
* Where damaged input asks for an absurdly large allocation, the C++ tool panics (`panic: memory
  allocation failed`, abort) where Rust's allocator aborts with its own message; the exit is
  abnormal in both, and no output file is written.
* Version 2 is a `-z` container to the C++ tool. A Rust container whose version byte is damaged
  into 2 is rejected by the Rust tool; the C++ tool decodes it without the priors, which fails the
  checksum, except for stored files (no models), which it restores. A nested container with
  version 2 inside a version 1 one is rejected by both alike.
* Stack depth: a `-3` container nested deeper than the stack allows ends either tool with a
  stack overflow, at a depth that depends on the build; the C++ tool gets about twice as deep as
  the Rust tool when restoring, and a little deeper when compressing (see "Memory").

## Priors

`priors/fast_priors.bin` and `priors/strong_priors.bin` (upstream's, unchanged) hold the initial
distributions of the fast and strong models, and the strong model's interior prediction weights.
Every stripe starts from them; without them (`c -z`, flat distributions) the output is 4–8% larger. They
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
`komla-jpeg.cpp` and the tables' `.inc` files): pass 1 fits the prediction weights (ridge least squares per class and position)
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

(It is the Rust tool, so it takes the Rust options, `-f`, `-s`, `-m`.)

`KJ_CPP` takes a comma-separated list of `bytecm`, `lite`, `bytes`, `fast`, `strong`, `max`, or
`all`; unset, the program is the plain Rust tool. `setup.sh` copies the crate's `main.rs` and
priors and patches the hooks in (`patch.py`, `hy.rs`).
