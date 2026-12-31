# coder0i

`coder0`'s default model in integer arithmetic: the same contexts, components, online
optimizers and knobs, `p = SSE[node]( mix2[c2, c1>>6, node]( C0[c2, c1, node], C1[c1, node] ) )`,
with every number in fixed point. The stream depends neither on the compiler, its options
and the C library nor on the CPU. `../coder0` stays as the float reference (state
`0b315b0`, all switches at their defaults); `../coder0/INT-PORT-PLAN.md` has the
derivation of the formats.

    ./gc.sh ; ./coder0i c book1 book1.i ; ./coder0i d book1.i book1.out

## Result

Bytes; every file round-trips. Ten files, float = `coder0` built by its `gc.sh`.

| file | float | integer | |
|---|---:|---:|---:|
| book1 | 275,074 | 275,055 | -19 |
| wcc386 | 256,165 | 256,113 | -52 |
| book1wcc | 533,176 | 533,101 | -75 |
| make | 103,077 | 103,090 | +13 |
| topics | 167,529 | 167,488 | -41 |
| bash | 568,501 | 568,438 | -63 |
| perl5db | 95,684 | 95,641 | -43 |
| tar | 174,039 | 174,000 | -39 |
| vimv7 | 194,748 | 194,694 | -54 |
| gpg | 459,453 | 459,366 | -87 |
| **total** | **2,827,446** | **2,826,986** | **-460** (-0.016 %) |

book1wcc = book1 + wcc386; the rest are the holdout files of `../coder0/R2-RESULTS.md`
(topics.py, bash, make, vim's version7.txt, perl5db.pl, tar, gpg). The integer sizes
include the version byte.

Time and memory on book1 (Xeon 2.1 GHz, g++ 13, `-march=haswell`, user + system):

| | float | integer |
|---|---:|---:|
| time, best of 4 | 5.8 s | 6.6 s |
| time on its first 150 KB | 1.95 s | 1.30 s |
| memory touched | 1,555 MB | 33 MB (gpg: 629 MB) |

## Stream

byte 0: version (`VERSION`, now 1), plus the code of the mixer stage in the high 4 bits
(0 by default, see below); bytes 1-4: length, low byte first; then the range coder's
bits. A stream of another version or stage is refused (exit code 4), and so is a file of
`coder0`, unless its first byte (of its length) happens to be 1. **Every change of the
coded stream needs a new `VERSION`**: a knob, a table, a rounding. Reference md5 sums, to
see whether a change was one:

| file | md5 of the stream |
|---|---|
| book1 | `cfb35e61...` |
| wcc386 | `1dfa25ab...` |
| book1wcc | `098365ec...` |

## Files

| file | |
|---|---|
| `coder0i.cpp` | the coding loop, tables, files |
| `fixmath.inc` | `Fx<F>`, `Sx<F>`: numbers with the format in the type; multiplication, division, squash, stretch, exp |
| `constfloat.inc` | `CFloat`: mantissa and exponent in two integers, for constants only |
| `counter.inc`, `mix2.inc`, `sse.inc`, `coupler.inc`, `mixn.inc`, `sse2.inc` | the components; each states the bounds that keep its products under 2^63 |
| `mixstage.inc` | the stage between the counters and S0: mix2, or one of the two others by a macro |
| `config.hpp`, `config_mix2.hpp`, `bundles.inc` | knobs to fixed-point constants |
| `rangecoder.inc` | `coder0`'s range coder without its endian-dependent union |
| `logistic_s.inc` | squash and stretch tables, written by `stgen.cpp`; committed, no build runs it |
| `exptab.inc` | 2^x and log2 tables, written by `gentab.pl` with big-number arithmetic; committed |
| `IDX/`, `MOD/`, `sh_mapping.inc` | the knobs and their tools (`../coder0/IDX/IDX-FORMAT.md`) |

Rules of the code:

- No `float` or `double` in the coder: only in `fixtest.cpp` and the table generator
  `stgen.cpp`.
- The formats are in the types; `mul<R>`, `to<R>` round to nearest. Decays of the traces
  use `mul0`, which rounds toward 0: rounded to nearest, a value of one unit never decays.
- State is stored through `Sx`, which saturates. Temporaries are 64 bits and are clipped
  where a bound does not follow from the inputs. A Kalman filter is limited on the
  observation's side (`limit_info`, `limit_q`): a clip of its gain or of P*J alone would
  cost the covariance its positive definiteness.
- A cast to 32 bits goes through `narrow()`; `-DCHECKED` makes it, the divisions and
  `exp` stop where their input is out of range. UBSan does not look at casts.
- Quotients fit 32 bits, so that x86 can use `div r32`.
- The shipping build folds all knobs (`constexpr`, it does not compile otherwise); the
  tuning build runs the same integer code at start-up.
- Needs C++20: two's complement, arithmetic right shift; g++ or clang++.

## Differences from coder0

- Default configuration only: no tiers, no row filters except S0's, no switches.
  67 knobs that this configuration does not read are gone from `IDX/`.
- The contexts are frozen; it does not compile with others.
- The SSE's knots have no second-order traces (`ww`): they were worth 0 bytes there.
  C0 and C1 keep them (dropping them cost the prototype 391 bytes).
- The step limits and the couplers' damping are functions of the age: table lookups, exact
  below 64, then 32 steps per octave.
- The downdate of the S0 filter's covariance uses 15-bit mantissas (+35 bytes in 2.1 MB,
  6 to 8 % less time).
- C0, C1 and M0 cells are set up at their first use, so a run touches only the memory it
  needs. C0's 255 nodes are stored nibble by nibble.

## Other mixer stages

`mixn.inc` and `sse2.inc` are the ports of `../coder0/sh_mixN.inc` and `sh_SSE2.inc`, with
what `sh_mix2.inc` and `sh_SSE.inc` gained since the 068 delivery. Neither is used by the
default build; a macro puts one in mix2's place (`mixstage.inc`):

    CXXEXTRA=-DUSE_MIXN=3 OUT=mixn3 ./gc.sh
    CXXEXTRA=-DUSE_SSE2=1 OUT=sse2 ./gc.sh

- `USE_MIXN=N`: `MixN<CP_M0, N>`, a softmax of N-1 weight logits with one Kalman filter for
  them, the bias and the log gain. Its knobs are mix2's. N = 2 writes mix2's stream. N = 3
  adds a counter of order 0 as an input, N = 4 also one of c2 alone: there to test it.
  Stage code: N for N > 2.
- `USE_SSE2=1`: a row of 5 x 5 counters per (c2, node), bilinear in their logits; one
  Kalman filter for the ln K of a row. Its knobs are in `IDX/sh_model-S2.idx`: cloned from
  S0's, 34 of them fitted in one pass on four pieces of 180 KB of book1 and wcc386. The
  grid (2 to 8 knots each way) is fixed when it is built. Stage code: 1.

| bytes | mix2, N = 2 | N = 3 | N = 4 | SSE2 |
|---|---:|---:|---:|---:|
| book1 | 275,055 | 274,978 | 274,989 | 276,923 |
| wcc386 | 256,113 | 255,357 | 250,989 | 256,338 |
| book1wcc | 533,101 | 532,156 | 527,773 | 534,860 |
| make | 103,090 | 102,801 | 101,349 | 103,527 |
| topics | 167,488 | 166,617 | 166,473 | 165,757 |
| bash | 568,438 | 566,281 | 556,256 | 566,424 |
| perl5db | 95,641 | 95,367 | 95,259 | 96,803 |
| tar | 174,000 | 173,434 | 170,546 | 174,369 |
| vimv7 | 194,694 | 193,452 | 193,175 | 196,291 |
| gpg | 459,366 | 457,581 | 449,641 | 458,393 |
| **total** | **2,826,986** | **2,818,024** | **2,786,450** | **2,829,685** |
| | | -0.32 % | -1.44 % | +0.10 % |
| time, 300 KB of wcc386 | 3.06 s; 3.27 s | 4.17 s | 4.75 s | 6.07 s |

SSE2's context, grid and `GSKIP` were chosen on wcc386, make, topics and book1; on the five
files that had no part in it (bash, gpg, vimv7, tar, perl5db) it is 141 bytes larger than mix2.

What the changes since 068 are worth in SSE2, on wcc386 + make + topics (526 KB) with the
knobs before the fit: the final error without a second factor of the knot's share -3,694;
the filter of ln K against a fixed K -7,576; the knots' own error taken from the
interpolated output +559, and -3,105 with the knobs fitted with it on. `MixN`'s prior
between the weights (none, or that of equal independent logits) makes 0.03 %.

Not ported: `SSE2P`, the other class of `sh_SSE2.inc`, there as a reference (control points
in the probability domain). A trial port was 3.2 % larger than mix2 at the best of 12
settings, on the pieces of the fit; SSE2 before its fit 1.5 %.

## Tests

| script | checks |
|---|---|
| `t1.sh [exe] [files]` | round trip; shipping build = tuning build |
| `tp.sh [files]` | one stream from g++, clang++, ARM64, ARM32, big-endian PowerPC64 and Windows builds (those installed); no overflow and no lost bits (UBSan, `CHECKED`), also with random knobs, in the coder and in `stress.cpp`: the components with inputs at the limits they state, and positive definite covariances after each |
| `tb.sh [files]` | the other mixer stages: round trip, shipping = tuning build, `MixN` of 2 inputs = mix2; sizes and times side by side. `DEFS=-DUSE_SSE2=1 ./tp.sh` tests one of them as above |
| `ft.sh` | fixed-point functions and all derived constants against long double; the derivatives of `MixN` and `SSE2` against differences |

## Tuning

`./gc.sh tune` builds `coder0it`; `IDX/opt.pl`, `optv.pl`, `setp.pl` and `import-all.sh`
work as in `coder0`. `export.!!!` of `coder0` can be imported: the knobs have the same
names and scales.

The knobs are `coder0`'s, unchanged. A refit of the eight S0 knobs next to what the port
changed (`G2_v` 9 -> 0, `CXW` 890 -> 945 were its only moves) gave -125 bytes on the ten
files but +13 on the four that no fit has seen; not taken.
