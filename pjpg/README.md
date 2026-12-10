# pjpg

A lossless JPEG recompressor. `pjpg c` takes any file, recodes the JPEG images it finds in it
with a context-mixing model of their DCT coefficients, and codes every other byte with a
byte model; `pjpg d` restores the file bit for bit.

It is assembled from three code bases (`PLAN.md` has the details):

- the JPEG marker parser and coroutine I/O of jpegdet (`pjpg0.inc`, `tag_*.inc`,
  `entropy.inc`, `Lib3/`), extended to keep the coefficients and to write scans again
  (`jwrite.inc`);
- the range coder, model families and IDX tools of ttf-2 (`rc.inc`, `cm.inc`, `fam.inc`,
  `IDX/`);
- the coefficient model of komla-jpeg's strongest mode (`-3`): block order, least-squares
  predictors, contexts and value binarisation (`jfam.inc`, `jpred.inc`, `ols.inc`,
  `jmodel.inc`).

The codec uses integer arithmetic only (tables that need `exp` or `cos` are constants in
`tables.inc`, written by `tools/gentab.cpp`), so every build on every platform writes the same
archives. It is C++20 without exceptions, RTTI or the C++ library.

## Results

(Measured after the final tuning; see the section below once filled in.)

## Building

```
make                  # ./pjpg: Clang if present, AVX2 (x86-64-v3)
make PARCH=           # the plain C++ paths, for any target: same archives, slower
make CXX=g++          # GCC: same archives
make pjpg.exe         # Windows x86-64 with MinGW-w64: same archives
gc.bat                # Windows, with clang
```

`pjpg0j.inc` and `MOD/` are generated, and kept in the tree, so a build needs only a compiler.
`./mk.sh` regenerates them (it needs perl) and has the development targets:

| Target | Does |
|---|---|
| `./mk.sh release` | regenerate everything, build `./pjpg` |
| `./mk.sh mod` | regenerate `MOD/l3` after editing `IDX/` |
| `./mk.sh fsm` | regenerate `pjpg0j.inc` after editing `pjpg0.inc` or a `tag_*.inc` |
| `./mk.sh check FILE...` | the tuning, release and plain builds must write the same archives, which must decode |
| `./mk.sh tuning` | `./pjpg-tune`, every IDX parameter patchable (`IDX/opt.pl`) |
| `./mk.sh dump DIR FILE...` | what each family codes, per file (`-DH264P_DUMP`) |
| `./mk.sh famtune` | `./famtune`, which codes a family's dumps again under patched parameters (`IDX/ftune.py`) |
| `./mk.sh ref` | `./pjpg-ref`, the least-squares fits in floating point, for comparison |
| `./mk.sh tables` | rewrite `tables.inc` (only when a table's definition changes) |

## Use

```
pjpg c [-v] IN OUT    compress
pjpg d [-v] IN OUT    decompress
pjpg t [-v] IN        compress, decompress in memory, compare
```

`-v` prints what each part of the model costs. Decompression writes its output only when the
archive decodes completely and its CRC matches.

## What is recoded

Baseline, extended and progressive Huffman-coded images with 8-bit samples, 1 to 4
components, any sampling up to 10 blocks per MCU, with or without restart markers. pjpg
regenerates each image's scans from the coefficients and the side information it keeps
(padding bits, end-of-band runs, bytes after the last scan) and recodes the image only if the
regeneration equals the original. Anything else (arithmetic coding, lossless or 12-bit
images, damaged or truncated images, images it cannot reproduce) goes through the byte model
as raw bytes, as does everything around the images.

## Archive format

```
"PJPG" 0x01 0x03                       magic, format version 1, level 3
range-coded:
  parts, each:  kind                   0 end, 1 raw bytes, 2 JPEG image
    raw:        length - 1, bytes      up to 65536 bytes, byte model
    JPEG:       length of the headers, the headers (byte model, by segment class;
                standard Huffman and quantization tables, and libjpeg's optimal
                Huffman tables, named instead), the coefficients (block by block:
                the count of nonzero interior coefficients, the interior, the two
                edges with their counts, the DC), per scan the side information of
                the scan writer (end-of-band decisions, then padding bits and tail)
  CRC-32 of the input
```

One model state and one coder run through the whole archive; every value the model codes is
a function of what it coded before, so the decoder repeats the encoder's steps.

## Tests

| Script | Checks |
|---|---|
| `make test CORPUS=DIR` or `test/rt.sh PJPG FILE...` | round trip; with `REF=OTHER`, the same archive from a second build |
| `./mk.sh check FILE...` | tuning, release and plain builds write the same archives |
| `test/damage.py archive PJPG FILE...` | every byte of the archive damaged (three bit flips) and cut: decoding fails without output, or restores the input |
| `test/damage.py input PJPG FILE...` | damaged JPEGs (flips, cuts, insertions) round-trip |
| `make san` | `./pjpg-san` (GCC, ASan and UBSan) for the two above; run with `ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0:intercept_memcpy=0` (the coroutines copy their stacks) |
| `make nofp` | `./pjpg-nofp`, built with GCC's `-mgeneral-regs-only`, which refuses any floating-point or vector code; it must write the same archives |
| `test/mkcorpus.py SRC.jpg DIR` | a corpus of variants of one photograph (Pillow), and the cases around images |
| `test/tabcheck.cpp` | `tables.inc` against its definition |

## Files

`PLAN.md` section 2 lists every file; section 16 lists where the implementation departs from
the plan.
