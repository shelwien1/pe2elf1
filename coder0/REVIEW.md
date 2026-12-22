# coder0 — code review (2026-12)

Scope: everything in `coder0/`: the coder, the components, the switches, the `.idx` knobs, the build, test and tuning scripts, the gradient tests, and the docs. `273ee45` fixes errors, `df84949` removes redundancies, and the commit with this report makes two late corrections: a check that came after the output file was opened, and a library that had made the executable 2.8 times as large since `273ee45`. The starting point is `3a5bf7c` (round 2o).

## 1. Result

- **Compression is unchanged.** One error fix changes the default stream and saves 5 bytes over the ten test files. Everything after it is byte-identical.

| build | book1 | wcc386 | book1wcc | corpus | holdout | check set |
|---|---:|---:|---:|---:|---:|---:|
| 2o (`3a5bf7c`) | 275,074 | 256,165 | 533,176 | 1,064,415 | 839,111 | 923,925 |
| after the review | 275,074 | 256,165 | 533,176 | 1,064,415 | 839,107 | 923,924 |

- **Files packed by an earlier build need that build to unpack.** The stream has no version field, so the new build cannot detect an old file: it decodes it to garbage.
- **The program is about 30% smaller.** Speed is the same: 5.12 s for book1 in 2o, 5.13 s now (median of 6 alternating runs).

| | delivered 068 | 2o | now |
|---|---:|---:|---:|
| source lines (coder and components) | 1,969 | 4,313 | 3,017 |
| `-D` switches | 0 | 119 | 26 |
| `#if` lines in coder0.cpp | 6 | 200 | 64 |
| knobs in IDX/ | 236 | 763 | 620 |
| live knobs in the default tuning build | — | 740 | 285 |
| mixer cell, bytes | — | 64 | 40 |

## 2. Errors fixed

### 2.1 Wrong output or lost data

| # | where | error | now |
|---|---|---|---|
| 1 | sh_SSE.inc | Input logits are clipped at ±LIM (11.85), but `Predict` clipped them at ±ZMAX (11.09) first and then tested the clipped value. Between the two limits the slope passed back to C0, C1 and M0 was not 0, although the output did not depend on them. Wrong since 2f, when LIM went above ZMAX. | One clip at ±LIM. This is the change to the stream. |
| 2 | coder0.cpp | Input and output the same file: the input was destroyed. | Refused. Links are followed, except on Windows, where full paths are compared. |
| 3 | coder0.cpp | A full disk or any other write error ended with exit code 0. | Exit 5 and a message. |
| 4 | coder0.cpp | A truncated stream decoded to wrong data with exit code 0. | Exit 4 and a message. |
| 5 | coder0.cpp | Any mode other than `d` compressed, so a typo could overwrite a file. | Only modes that start with `c` or `d`. |
| 6 | coder0.cpp | A pipe or a directory as input ran forever; input over 4 GB did not fit the 32-bit length. | Refused. Decoding from a pipe works. |
| 7 | tier builds (`NTIER > 1`) | S0's ln K was never updated: RKF took it over in 2e, but its filter runs only without tiers. | It is back on its ParamUpdater there (−14 B on an 80 KB sample). |
| 8 | step couplers | A row shift larger than the context gave a table of 0 rows: XRMB 12 and ZRMB 17 aborted, YRMB 9 did not decode. | Table size rounded up. |

Exit codes are now 0 ok, 1 usage, 2 input, 3 output, 4 bad stream, 5 write error. Whatever can be refused is refused before the output file is touched. That includes a tuning build whose S0 context mask does not suit the S0 filter: it used to leave a 4-byte output.

### 2.2 Build, tests and scripts

| # | where | error | now |
|---|---|---|---|
| 9 | switches | 13 of 109 tested switch combinations did not compile. | The kept ones all build. Invalid combinations stop with a message that names the switch. |
| 10 | gradtest_mix.cpp | Crashed with the Kalman updaters on, so nothing had checked the chain since 2c. | Rewritten; covers both kinds of updater. It is what found error 1. |
| 11 | gt.sh | The file it builds, gradtest.cpp, did not exist. | Written: the counter's traces, gradients and curvatures against a double-precision reference. |
| 12 | g.bat, gc.bat | Without gc.sh's math flags, so Windows and Linux builds could not decode each other's files. | Same flags. |
| 13 | gc.sh tune | After a failed compile, MOD/ stayed in its tuning state and the next shipping build used it. | Restored on exit. |
| 14 | tm.sh | A crash counted as 0 bytes, the best possible result. | Reported; exit 1. |
| 15 | idx2inc.pl | `-` lines stayed live in shipping builds; a missing input file was not an error. | Fixed. |
| 16 | import-all.bat | Imported an old export instead of the current one. | Path fixed. |
| 17 | R2-RESULTS.md §0 | Four 2n values were raw patterns, 1 below the real value (kMin, NWm, mwStep, M1_m). | Corrected. |

As a precaution, the counters' divisors that come from knobs now have a floor, as the mixer's already did. Setting those knobs to 0 showed no failure before the change either.

## 3. Redundancies removed

- **Variants that lost: 93 switches.** All were added in the 068r2 rounds and measured worse than the default. Their numbers stay in R2-RESULTS.md, their code in `273ee45`. sh_rowkf.inc and sh_c0row.inc went with them.
- **Duplicate code.** The mixer's error, gradient and blend code existed in several copies, one per update path; now there is one. The three couplers are one template with a small description each, and `main()` calls them without `#if`. C1's filter is a plain 2×2 step instead of a 4×4 one with half of it switched off.
- **Files by purpose.** The tiers are in sh_tiers.inc and the diagnostics in sh_diag.inc.
- **Knobs.** 143 were read only by removed variants or by nothing. Knobs of a tier compile only with that tier, so a tuning pass over all live knobs has 285 to try instead of 740.
- **Comments.** The round notes in coder0.cpp are now one table. References to files and options that no longer exist are gone from the current parts.

Switches that stay (in one table at the top of coder0.cpp):

| group | switches |
|---|---|
| components, on | SSEJ, SSE_SINGLE, MIXG, EKF, CEKF, RKF, SRF |
| step couplers, on | ZRMC, YRMC, XRMC and their row sizes ZRMB, YRMB, XRMB |
| row filters the couplers replaced, off | CRF, MRF |
| tiers (a different model), off | GTIER, NXT, XTSPEC, NYT, YTSPEC, TMC, CALIB, CSH, MIXSH, MIXAGE |
| table bound | SSE_NB_MAX |
| diagnostics | TRACE_P, CDIAG, MDIAG, GRAD_TEST |

One cleanup was wrong and was undone: the 0.05 floor on the counters' retention looked unreachable. It binds in the byte-context tier T1 (uMax 0.956), and removing it cost 37 B on the check set in that build.

## 4. Checks

| check | result |
|---|---|
| default build, ten files | same streams as `273ee45`; round trip OK |
| tuning build, ten files | same streams as the shipping build |
| 33 switch configurations, 80 KB sample | same streams as `273ee45`; round trip OK |
| published tier builds A and B with their own constants, 80 KB sample | streams of `7e81239` reproduced |
| gradtest, gradtest_mix (book1, wcc386; Kalman and Newton updaters) | pass |
| ASan + UBSan: default, all tiers, both row filters (12 KB sample) | clean |
| gcc, clang, and the flag sets of g.bat and gc.bat on Linux | same stream |
| command line: empty, 1-byte and truncated files, links, pipes, full disk | as in §2.1 |
| gcc and clang `-Wall -Wextra` | 2 unused parameters in generated code; clang also reports one unused function |

Not tested: the .bat files themselves. There is no Windows here, so only their compiler flags were checked, with gcc 13 (`-std=gnu++23` in place of g.bat's `gnu++26`) and clang.

## 5. Left open

1. **Delivered files that nothing uses.** Not deleted, because they are not from these rounds:
   - config0.hpp: an older copy of the bundle declarations;
   - sh_SSE2.inc: the 2-D SSE. Its knob file (sh_model-S2.idx) and its design notes are not in the repository;
   - IDX/auto_opt2.pl: an optimizer script set up for ppmd;
   - IDX/export.!!!: an old export. 167 of its 236 knobs differ from the current .idx.
2. **65 of the 285 live knobs are not read by the default build:** 34 in M0, 21 in C1, 10 in S0. They belong to EKF 0, CEKF 0, RKF 0, MRF and CRF. A tuning pass should skip them; the .idx comments say which they are.
3. **Missing documents.** The older comments, scripts and log.txt cite SSE-DESIGN.md, coder0_optimizer_improvements_v3.md and coder0_counter_scope.md, which are not in the repository.
4. **g.bat and gc.bat build the tuning version** when run without arguments. It gives the same streams as the shipping build.
5. **No version or checksum in the stream.** Adding either changes the format, so it was left alone.
