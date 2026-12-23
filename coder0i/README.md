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

byte 0: version (`VERSION`, now 1); bytes 1-4: length, low byte first; then the range
coder's bits. A stream of another version is refused (exit code 4), and so is a file of
`coder0`, unless its first byte (of its length) happens to be 1. **Every change of the coded stream needs a new `VERSION`**: a knob, a table, a
rounding. Reference md5 sums, to see whether a change was one:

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

- No `float` or `double` outside `fixtest.cpp`.
- The formats are in the types; `mul<R>`, `to<R>` round to nearest. Decays of the traces
  use `mul0`, which rounds toward 0: rounded to nearest, a value of one unit never decays.
- State is stored through `Sx`, which saturates. Temporaries are 64 bits and are clipped
  where a bound does not follow from the inputs.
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

## Tests

| script | checks |
|---|---|
| `t1.sh [exe] [files]` | round trip; shipping build = tuning build |
| `tp.sh [files]` | one stream from g++, clang++, ARM64, ARM32, big-endian PowerPC64 and Windows builds (those installed); no overflow under UBSan, also with random knobs |
| `tb.sh [files]` | the other mixer stages: round trip, shipping = tuning build, `MixN` of 2 inputs = mix2; sizes and times side by side. `DEFS=-DUSE_SSE2=1 ./tp.sh` tests one of them as above |
| `ft.sh` | fixed-point functions and all derived constants against long double; the derivatives of `MixN` and `SSE2` against differences |

## Tuning

`./gc.sh tune` builds `coder0it`; `IDX/opt.pl`, `optv.pl`, `setp.pl` and `import-all.sh`
work as in `coder0`. `export.!!!` of `coder0` can be imported: the knobs have the same
names and scales.

The knobs are `coder0`'s, unchanged. A refit of the eight S0 knobs next to what the port
changed (`G2_v` 9 -> 0, `CXW` 890 -> 945 were its only moves) gave -125 bytes on the ten
files but +13 on the four that no fit has seen; not taken.
