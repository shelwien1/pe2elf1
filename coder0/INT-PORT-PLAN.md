# coder0: plan for an integer port

Goal: the same model and the same range coder with no floating point at run
time, so that every compiler, flag set and CPU writes and reads the same stream.

Every number below was measured, on a float emulator with adjustable precision
or on an all-integer prototype of the default configuration. Neither is in the
repository.

**Status: done, in `../coder0i`** (phases 0 to 8; its README.md has the results). Where the
port differs from this plan: divisions stay, as 32-bit quotients, because on current CPUs
the hardware divider beats a table reciprocal by 19 %; only the age schedules became
tables. The knobs were not refit: a trial on the ones the port touched gained nothing on
unseen files. ARM64, ARM32, big-endian PowerPC64 and Windows were tested under emulation.

## 1. Result of the feasibility test

| | float (HEAD) | integer prototype |
|---|---:|---:|
| book1 / wcc386 / book1wcc | 275,074 / 256,165 / 533,176 | 275,054 / 256,113 / 533,226 |
| all ten test files | 2,827,446 | 2,827,086 (-0.013 %) |
| different streams from different builds (80 KB sample) | 7 from 9 builds | 1 from 8 builds |
| book1, CPU time, best of 3 | 5.3 s | 8.4 s (1.6x) |
| memory | 1.6 GB | the same (32-bit fields for 32-bit fields) |

- All ten files round-trip. No knob was refitted.
- The 8 integer builds: gcc and clang, -O0 to -O3 -ffast-math, x87, UBSan, and
  `-mgeneral-regs-only`. The last one cannot use FP or SIMD registers at all, so
  it proves that no float is left, set-up of the constants included.
- The 9 float builds agree only where `gc.sh`'s math flags are given. FMA
  contraction, plain -ffast-math, clang's defaults and x87 each give another
  stream of the same size.

## 2. Number formats: fixed point in the loop, fake floats only at start-up

| variant | size | speed |
|---|---|---|
| fake floats (separate mantissa and exponent) everywhere | -0.013 % (book1 + wcc386) | about 16x slower than float |
| **fixed point, int32 state, int64 products** | -0.013 % (ten files) | 1.6x slower |
| 16-bit state (half the memory) | +0.12 % (four files, emulated) | not measured |

Fake floats would only be needed for the counter's trace chain, whose terms run
from 2^-36 to 2^30. Section 4 removes that range, so nothing in the loop needs
an exponent. A small fake-float class stays for turning the IDX integers into
Q-format constants at start-up, where speed does not matter.

Precision needed (all arithmetic at M mantissa bits, book1 + wcc386):

| M | 24 | 20 | 18 | 16 | 14 | 12 | 10 |
|---|---:|---:|---:|---:|---:|---:|---:|
| round to nearest | 0 | -1 | -3 | +39 | +458 | +1,300 | +4,853 |
| truncate | | +32 | | +1,689 | +6,461 | | |

So 16 bits are enough if results are rounded, and truncation is not acceptable.

### State

"Needed" = fraction bits at which the cost is at most 8 bytes on a 300 KB sample,
one variable at a time; "max" = largest value seen on book1, wcc386 and gpg.

| variable | max | needed | format |
|---|---:|---:|---|
| n0, n1 | 4,083 | 8 | Q16 |
| traces w | 2.3e6 | 8 | Q16, saturated at 2^15 |
| traces ww | 6e9 | 0 | Q8, saturated at 2^23 |
| R_uv | 1,115 | 8 | Q16 |
| u, v | 7.8 | 12 | Q24 |
| D of u, v | 144 | 12 to 16 | Q20, capped at min(G3, 2^8) |
| R of u / of v | 80 / 2,047 | 8 | Q20 / Q16, capped at G4 |
| mw logit; its D; its R | 9.6; 3; 84 | 12; 20; 16 | Q24; Q24; Q20 |
| ln K; its D; its R | 3.3; 24; 17,020 | 12; 16; 12 | Q24; Q24; Q14 |
| C1's Kalman Pxx, Pxy, Pyy | 1.1 | 16 to 20 | Q24, Q20, Q24 |
| mixer W, b, gamma; its P | 3.4; 0.32 | 12; 18 | Q24; Q30 |
| coupler sums and copies | 8.2 | 12 | Q24 |
| S0 filter ln K; its P | 0.98; 0.039 | 16; 20 | Q24; Q30 |

### Temporaries (int64)

Probabilities, rates, event weights, Kalman gains: Q30. Logits, errors, gradients, K, G: Q24.
1/(P(1-P)): Q14. Curvatures: Q20. The u/v determinant: Q40.

## 3. Functions

| function | method |
|---|---|
| `st`, `sq` | `stgen.cpp`'s tables, index rounded to nearest, one multiply for nats to table units (1575.716 per nat) |
| `exp` (wr, K, G) | 2^x: 257-entry Q30 table, linear interpolation, shift |
| `log` | only at start-up: 257-entry log2 table |
| `1/x` | 64-bit integer division, later tables (phase 6) |
| `sqrt` | integer square root, only where the S0 filter's variance cap binds |

On stgen.cpp:
- Its tables cost nothing: -67 bytes on book1 + wcc386 against the present
  Schraudolph functions; exact math gives -83.
- Its output was identical in 8 builds, but it computes in double. So
  `logistic_s.inc` gets committed as data, and the build never regenerates it.
- Its sign is the opposite of coder0's: `st = log2((1-p)/p)`.
- Make both tables `static const`. They take 128 KB. Interpolated tables of
  10 KB give about the same size, if the cache footprint matters.

## 4. The counter's trace chain

As written, `n1/n^2`, `2 n1/n^3`, `w^2` and `st''(P)` overflow or vanish in fixed
point. Normalise the traces first (i = count, j = rate, q1 = 1 - q0):

    om_ij  = w_ij  * wr_j   / n        |om|  < 4
    oo_ij  = ww_ij * wr_j^2 / n        |oo|  < 20
    dq_j   = q1*om_0j - q0*om_1j                                   = dq0/du_j
    ddq_j  = 2*(q0*om_1j^2 - q1*om_0j^2 + (q0-q1)*om_0j*om_1j) + q1*oo_0j - q0*oo_1j
    t1 = st'(P)*(1-mw)*dq_j            dz = K*t1
    d2z = K*(2P-1)*t1^2 + K*st'(P)*(1-mw)*ddq_j + dz

It is the same mathematics: in float it gives the same sizes. The bounds are those
seen on wcc386; d2z reached 145, the other terms stayed below 20, and 16 fraction
bits are enough for each.

## 5. Rules that the prototype taught

1. **Decays round toward zero**, everything else to nearest. With nearest, a trace
   of -1 LSB times 0.9 is -1 LSB again and never dies; `st'(P)` then multiplies
   the ghost by up to 2^15.
2. **Every cap of the float code is ported per component** (G3, G4). One shared
   value cost 0.07 % on bash and gpg but only 0.01 % on text.
3. **Every product has a proven bound.** Clamp t1, dz and the mw gradient to +-64
   before squaring them, and shift the determinant by 28, not 20, before the UVDET
   comparison. That comparison had overflowed silently; only UBSan showed it.
4. No `__int128`, no unsigned wrap-around by intent, no float literal in the loop.
5. Test on binaries as well as text, and on constant and random data.

## 6. Phases

Each phase ends with its test passing and a commit.

| # | work | accepted when |
|---|---|---|
| 0 | New directory `coder0i/`: default configuration only, same IDX files and tuning scripts. coder0 stays as the reference | builds |
| 1 | `fixmath.inc` (mul-shift, rounding, saturation, division), tables, `st sq exp log`; the fake-float class that derives the bundle constants (constexpr, so that the shipping build still folds them) | each function against double: maximum error as stated in its comment; constants equal those of a double build with exact log (the float build uses Schraudolph's, up to 0.06 off) |
| 2 | Counter: Predict, trace chain, u/v solve, mw and K updaters, C1's Kalman filter | rest of the coder still in fake floats; ten files within 0.02 % of float |
| 3 | Mixer with its Kalman filter, couplers | as above |
| 4 | SSE, S0 group filter, coding loop; all fake floats out of the loop | -0.01 % on the ten files; all round-trip |
| 5 | Portability: fixed little-endian length header, range coder's `low`/`Carry` union replaced by shifts (it assumes little-endian), stream version byte | 8 builds, one stream; UBSan clean on text, binary, constant and random data; a 32-bit and an ARM64 build if a machine is available |
| 6 | Speed (section 7) | stream unchanged by every step |
| 7 | Tuning build and refit: G3/G4 now interact with saturation, the tables changed `st` | tuning and shipping builds agree; gain on holdout as well as on the tuning pair |
| 8 | `gc.sh`, `g.bat`, `gc.bat` without math flags; reference md5s; documentation | a Windows build reproduces the md5s |

Phases 1 to 4 exist in the prototype as about 210 lines plus tables; the work there
is to turn it into clean code with stated bounds. Phases 5, 7 and 8 are untested.

## 7. Speed

The prototype has had no optimisation. In order of expected return:

1. Divisions: 32 per coded bit, all 64-bit, and one more in the decoder. The age
   schedules (8 in the counters, 3 in the couplers) become table lookups; most
   others have divisors that fit 32 bits.
2. S0 group filter: 406 multiply-subtracts per bit, the triangle of a 28x28
   matrix. int32 to int64 products vectorise with AVX2 `vpmuldq`; integer SIMD is
   exact, so it cannot change the stream.
3. ww of the S0 cells: dropping it changed nothing on book1 and wcc386. In C0 and
   C1 it is worth 0.07 %, so it stays there.

## 8. Not covered

- The other switches (tiers, CRF, MRF, MIXSH, CSH, CALIB, EKF 0). None is on by
  default. Each would need its own formats.
- Compatibility: the integer coder cannot read streams of the float coder.
- 16-bit state, at +0.12 %, only if halving 1.6 GB is worth more than that.

## 9. Decisions needed

1. A separate `coder0i/` (proposed) or replacing the float code in `coder0/`.
   Separate keeps the float version for research, at the price of two code bases.
2. A version byte in the stream (proposed): 1 byte per file, and a wrong version is
   refused instead of decoded to garbage.
3. stgen's 128 KB tables (proposed) or the 10 KB interpolated ones.
