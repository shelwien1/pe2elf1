# coder0 r2 — component ideas measured on book1 / wcc386 / book1wcc

Model kept: `S0[node]( M0[c2, c1>>6, node]( C0[c2,c1,node], C1[c1,node] ) )`, same range coder.
Source: `coder0_component_improvements_r2.md` (the "doc"), 068-SSE_mix.
All sizes in bytes. Δ is against the baseline sum. Build: gc.sh (gcc 13.3, `-ffp-contract=off`, LTO, haswell).

**Since the review (REVIEW.md):**
- **Removed variants.** The variants marked "dropped" or "off" below are gone from the code, except the ones listed as kept in REVIEW.md §3. Their code is in commit 273ee45.
- **Switch values.** `-DCRF=4`, `-DCEKF=2`, `-DCSH=3`, `-DCALIB=2` and `-DMIXAGE=6` still work: any nonzero value means on. `-DECM=0` and `-DMIXSH_B=1` are no longer needed.
- **Streams.** A fix to the SSE stage's chained slope changed the default stream. The corpus sizes are the same; the holdout is 839,107 (−4) and the check set 923,924 (−1).

## 0. Round 2o — S0 refit with the holdout (default build)

Default build since 2o. Same code as 2m. S0's counter-step and row-filter knobs were refit on the same five files as 2n's M0 fit (§0n): book1, wcc386, topics.py, bash and make. The result is judged on 2n's check set: vimv7, perl5db, tar and gpg.

- **Fitted:** 16 knobs.
  - the row filter's RK0, RKQ, RKS and RGR;
  - the lnK step: kMin, kMax;
  - the mw step and box: NWm, mwStep, M1_m, M2_m, mwXlo, mwXhi;
  - E2E, E2Euv, uStep and vStep.
- **Fit:** 2 optv passes took the five files from 1,370,459 to 1,370,348 (−111). 10 knobs moved.

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2n |
|---|---:|---:|---:|---:|---:|---:|
| 2n | 275,077 | 256,181 | 533,177 | 1,064,435 | −1.88% | — |
| **2o** | **275,074** | **256,165** | **533,176** | **1,064,415** | **−1.89%** | **−20** |

| build | topics.py | bash | make | holdout (in the fit) | vimv7 | perl5db | tar | gpg | check set |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 2l | 167,772 | 570,680 | 103,584 | 842,036 | 195,034 | 95,922 | 174,777 | 461,274 | 927,007 |
| 2n | 167,531 | 568,578 | 103,092 | 839,201 | 194,752 | 95,688 | 174,044 | 459,465 | 923,949 |
| **2o** | **167,531** | **568,503** | **103,077** | **839,111** | **194,748** | **95,684** | **174,039** | **459,454** | **923,925** |

The fit split into three parts (Δ vs 2n):

| knobs changed | corpus | holdout | check set |
|---|---:|---:|---:|
| all 10: **default** | **−20** | **−90** | **−24** |
| mw: M1_m, NWm, mwStep, mwXlo | −21 | −63 | −9 |
| row filter: RGR, RK0, RKQ | −1 | −15 | −15 |
| kMin, uStep, E2E | 0 | −47 | 0 |

| knob | 2n | 2o |
|---|---:|---:|
| kMin | 475,153 | 3,207,276 |
| NWm | 169,774 | 180,383 |
| mwStep | 228,472 | 199,913 |
| M1_m | 262,144 | 360,448 |
| mwXlo | 71 | 36 |
| uStep | 84,139 | 89,397 |
| E2E | 190 | 114 |
| RK0 | 2,693 | 2,525 |
| RKQ | 1 | 3 |
| RGR | 204 | 216 |

- **Adopted:** it gains on every check file: vimv7 −4, perl5db −4, tar −5, gpg −11. Unlike 2n's per-cell M0 part, nothing trades text for binaries.
- **S0's knobs were already at their optimum.** The objective is flat around them.
  - E2E went 190 → 54 → 114 over the two passes, for 12 and then 9 B.
  - kMin moved 6.7× for 9 B.
  - The largest single gain was 54 B (M1_m), out of 1,370,459.
- **Checks:** round trip OK on the corpus, the holdout and the check set; tuning build = shipping build. Cost as 2m.
- **Since 2l:** corpus −2,111 (1,066,526 → 1,064,415), holdout −2,925, check set −3,082.

## 0n. Round 2n — M0's coupler fitted with the holdout (default before 2o)

Default build from 2n to 2o. Same code as 2m (§0m). M0's coupler constants were fitted on the tuning pair plus the holdout, then checked on four new files.

In 2m, M0's fit on the tuning pair alone lost on the holdout, so M0 stayed at round values (§0m.2). For this round:
- **Fit set:** book1, wcc386, topics.py, bash and make.
- **Fitted:** M0's 13 knobs, the coupler's and the per-cell filter's. 2 optv passes took the five files from 1,370,546 to 1,370,252 (−294).
- **Check set**, used for nothing else: vim 9.1's `doc/version7.txt` (675 KB of text), Perl 5.38's `perl5db.pl` (318 KB of code), and the Ubuntu 24.04 binaries `tar` 1.35 (440 KB) and `gpg` 2.4.4 (1.1 MB).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2m |
|---|---:|---:|---:|---:|---:|---:|
| 2m | 275,073 | 256,229 | 533,247 | 1,064,549 | −1.87% | — |
| all 13 knobs fitted | 275,169 | 256,150 | 533,198 | 1,064,517 | −1.88% | −32 |
| **the coupler's 3 changed knobs: default** | **275,077** | **256,181** | **533,177** | **1,064,435** | **−1.88%** | **−114 (−0.01%)** |

| build | holdout (in the fit) | Δ | check set | Δ |
|---|---:|---:|---:|---:|
| 2l | 842,036 | — | 927,007 | — |
| 2m | 839,244 | — | 924,059 | — |
| all 13 knobs fitted | 838,933 | −311 | 923,825 | −234 |
| the per-cell filter's 6 changed knobs only | 839,029 | −215 | 923,906 | −153 |
| **the coupler's 3 changed knobs: default** | **839,201** | **−43** | **923,949** | **−110** |

Check set per file:

| build | vimv7 | perl5db | tar | gpg | sum |
|---|---:|---:|---:|---:|---:|
| 2l | 195,034 | 95,922 | 174,777 | 461,274 | 927,007 |
| 2m | 194,758 | 95,683 | 174,079 | 459,539 | 924,059 |
| all 13 knobs fitted | 194,841 | 95,753 | 173,942 | 459,289 | 923,825 |
| the per-cell filter's 6 only | 194,853 | 95,749 | 173,952 | 459,352 | 923,906 |
| **default** | **194,752** | **95,688** | **174,044** | **459,465** | **923,949** |

- **2m holds on the check set:** −2,948 against 2l (−0.32%). Every file gains: vimv7 −276, perl5db −239, tar −698, gpg −1,735.
- **The fit splits in two.**
  - The coupler's part gains on every set: corpus −114, check set −110. Text is flat (book1 +4, vimv7 −6, perl5db +5) and binaries gain.
  - The per-cell filter's part raises the process noise on W (q ×4) and γ (×3.4), plus small changes to E0B, EKS and EKGP. It gains on binaries (tar −127, gpg −187) and loses on every text file: book1 +92, topics.py +85, vimv7 +95, perl5db +66. The fit set is weighted to binaries by bash's 1.4 MB.
  - So only the coupler's part is adopted. The full fit would give −234 on the check set and −32 on the corpus, at the cost of text.
- **The new constants** (IDX M0_ZRRW 84, M0_ZRRB 128, M0_ZRRG 72, M0_ZRAG 6, replacing 2m's 128, 128, 128, 8): ρ_W 0.33, ρ_b 0.5, ρ_γ 0.28, and c 6/256 = 0.023, so w = 0.5 at age 43. The pair-only fit of 2m had moved b and γ instead (ρ_b 0.36, ρ_γ 0.27, c 3/256).
- **Checks:** round trip OK on the corpus and the check set; tuning build = shipping build. Cost as 2m.

## 0m. Round 2m — couplers on C0, C1 and M0 (default before 2n)

Default build from 2m to 2n. C1 and M0 leave their Kalman row filters (2h, 2g) for their per-cell Kalman filters (2d, 2c). Each cell's steps are coupled across a row, as C0's Newton steps have been since 2k (§0k).

The model is unchanged, and so is each cell's predictor. What changed is that the optimizer has its own context. A row of the coupler holds the sums of its cells' steps, and a cell takes its row's steps damped by its own age (`StepCoupler`, sh_coupler.inc, §0l.3).
- C1's and C0's constants were refit.
- M0's coupler stays at round values: its fit on the tuning pair loses on the holdout (2n refits it with the holdout, §0n).
- S0 keeps its group filter (2j), because a coupler loses there (§0m.2).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2l |
|---|---:|---:|---:|---:|---:|---:|
| 2l default (2k's streams) | 275,352 | 257,047 | 534,127 | 1,066,526 | −1.69% | — |
| couplers, unfitted (§0l.3) | 275,125 | 256,266 | 533,343 | 1,064,734 | −1.86% | −1,792 |
| couplers, M0, C1 and C0 all fitted | 275,043 | 256,138 | 533,118 | 1,064,299 | −1.90% | −2,227 |
| **couplers, C1 and C0 fitted: default** | **275,073** | **256,229** | **533,247** | **1,064,549** | **−1.87%** | **−1,977 (−0.19%)** |

Holdout (the files of §0f):

| build | topics.py | bash | make | sum | Δ vs 2l |
|---|---:|---:|---:|---:|---:|
| 2l | 167,772 | 570,680 | 103,584 | 842,036 | — |
| couplers, unfitted | 167,548 | 568,621 | 103,123 | 839,292 | −2,744 |
| couplers, all fitted | 167,488 | 568,831 | 103,103 | 839,422 | −2,614 |
| **couplers, C1 and C0 fitted: default** | **167,535** | **568,610** | **103,099** | **839,244** | **−2,792 (−0.33%)** |

- **Checks.**
  - Round trip is OK on all three files, and the tuning build gives the same streams as the shipping build.
  - The 2l build comes back with `-DMRF=1 -DXRMC=0 -DCRF=4 -DYRMC=0` and the knobs `C1_EP0M=61740 C1_EQK=30383 C1_EQM=428 C1_EKSC=1096 C1_E2E=252 C0_ZRRK=447 C0_ZRAG=9`. That gives 2l's three sizes, and its book1wcc stream byte for byte.
- **Cost** (cachegrind on the 300 KB sample, tuning build; time and memory on book1wcc, shipping build):

| | 2l | 2m | Δ |
|---|---:|---:|---:|
| instructions per coded bit | 7,932 | 6,238 | −21% |
| D1 misses | 92.8 M | 80.2 M | −14% |
| LL misses | 26.86 M | 26.46 M | −1.5% |
| user time, median of 7 alternating runs | 10.08 s | 8.45 s | −16% |
| peak RSS | 1,691 MB | 1,668 MB | −23 MB |

### 0m.1 The change

| component | 2l | 2m |
|---|---|---|
| C0 [c2, c1, node] | Newton steps, coupled over rows of 64 (c2's low 6 bits) | the same, refit |
| C1 [c1, node] | Kalman filter per row of 4 (c1&3), CRF 4 | per-cell Kalman filter, steps coupled over rows of 16 (c1's low 4 bits), YRMC |
| M0 [c2, c1>>6, node] | Kalman filter per row of 4 (c1>>6), MRF 1 | per-cell Kalman filter, steps coupled over rows of 64 (c2's low 6 bits), XRMC |
| S0 [node] | Kalman filter per group of 4 rows (SRF 1) | the same |

Constants (ρ and c ×256 in the IDX; the receiving cell takes ρ·d·w, with w = 1/(1 + age·c)):

| constant | 2l | 2m |
|---|---:|---:|
| C0 ρ_mw, ρ_K | 0.14, 1.75 | 0.14, 0.66 |
| C0 c (age at w = 0.5) | 0.035 (28) | 0.023 (43) |
| C1 ρ_mw, ρ_K | — | 0.19, 0.63 |
| C1 c (age at w = 0.5) | — | 0.008 (128) |
| C1 filter P0_mw, q_mw, q_K, κ (EP0M, EQM, EQK, EKSC) | 61,740, 428, 30,383, 1,096 | 69,457, 535, 18,991, 1,165 |
| C1 E2E | 252 | 237 |
| M0 ρ_W, ρ_b, ρ_γ | — | 0.5, 0.5, 0.5 |
| M0 c (age at w = 0.5) | — | 0.031 (32) |

The C1 and C0 constants come from 2 optv passes over 12 knobs on the tuning pair, with M0's coupler at the values above: 531,391 → 531,302.

### 0m.2 Screens

Δ is on all three files against the unfitted combined build (1,064,734), unless noted.

S0 on a coupler (WRMC; S0's knots, one slot per knot and row of nodes):

| S0 | rows of nodes | ρ_mw, ρ_K, c (×256) | Δ |
|---|---|---|---:|
| zero-ρ control | — | 0, 0, 0 | 0 |
| SRF on, mw coupled | 4 (cxt>>2) | 64, —, 8 | +43 |
| SRF on, mw coupled | 2 (cxt>>1) | 16, —, 8 | +2 |
| SRF on, mw coupled | 4 | 16, —, 64 | +10 |
| SRF on, mw coupled | 4 | 32, —, 0 | +55 |
| SRF on, mw coupled | 16 (cxt>>4) / by depth / all | 64, —, 8 | +199 / +206 / +290 |
| SRF off (RKF 1 alone) | — | — | +277 |
| SRF off, mw and K coupled | 4 / by depth | 64, 64, 8 | +229 / +453 |
| SRF off, K coupled | 4 / 8 | 128, —, 8 | +158 / +172 |
| SRF off, K coupled | 4 | 255, —, 32 | +183 |

Row sizes (unfitted constants of the combined build):

| change | Δ |
|---|---:|
| C1 rows of 8 (c1>>3) / 32 (c1>>5) / 64 (c1>>6), instead of 16 | +47 / +81 / +184 |
| M0 rows of 32 (c2's low 5 bits) / 128 (c2's low 7 bits), instead of 64 | +90 / +971 |
| M0 rows over c2's low 4 / 6 bits and c1's top 2 bits (XRMK 1, XRMB 6 / 8) | +345 / +1,341 |

C1's and M0's per-cell Kalman constants: with their row filters off, both fall back to the per-cell filter, whose constants were refit together with the row filters in 2g and 2h. Putting back the values from before:

| constants | Δ |
|---|---:|
| M0's E0*, EQB, EQG, EKS, EKBP, EKGP from 2f | +112 |
| the same plus W0 and GBOX from 2f | +151 |
| C1's EP0M, EP0K, EQK, EKSC from 2g | +8 |
| the same plus R0_u, vStep, G4_v, AGBuv from 2g | +1 |
| M0's and C1's first sets together / all four sets | +116 / +149 |

The fits, on the tuning pair, split by component (Δ against the unfitted combined build):

| fitted | corpus Δ | holdout Δ |
|---|---:|---:|
| M0: coupler and per-cell filter, 13 knobs (ρ_b 0.36, ρ_γ 0.27, c 3/256; P0, q, κ, pseudo-observations) | −244 | +172 (bash +210) |
| C1 and C0, 12 knobs: **default** | −185 | −48 |
| C1 only | −142 | −25 |
| M0 and C1 | −388 | +201 |
| all three | −435 | +130 |
| C1, C0 and M0's coupler | −422 | +90 |
| C1, C0 and M0's per-cell filter | −199 | +39 |

M0's coupler around ρ 0.5, c 8/256, on top of the C1 and C0 fit (Δ against the default):

| M0 coupler | corpus Δ | holdout Δ |
|---|---:|---:|
| ρ 0.625 | +295 | +170 |
| ρ 0.75 | +807 | +533 |
| c 16/256 | +251 | +196 |
| c 4/256 | −60 | +86 |

### 0m.3 Reading

- **On C1 and M0, the coupler wins by row size.** On the same rows of 4, the Kalman row filter beats the coupler (§0l.3). But the coupler costs O(1) per coded bit whatever the row size, so its rows can hold 16 (C1) or 64 (M0) cells. The larger rows win, at 21% fewer instructions.
- **S0 keeps its Kalman filter.** S0 has only 255 × NB cells, and they all age quickly, so a row's prior matters little there. Its group filter, with a full covariance over 4 rows, is cheap at that size and better than any coupler tried.
- **M0's fit does not carry over.** The tuning pair wants weaker coupling on b and γ and less age damping (ρ_b 0.36, ρ_γ 0.27, c 3/256). The holdout loses with that (bash +210), and ρ 0.5, c 8/256 is a local optimum on the holdout in every direction tried. M0 stays at those values.
- **C0's K coupling eases** from ρ_K 1.75 to 0.66 once C1 and M0 also pool their steps. Its fit also gains on the holdout: the C1-and-C0 fit is −48 against −25 for C1 alone.
- **Binaries gain most,** as in 2g, 2h and 2k:
  - corpus vs 2l: wcc386 −818, book1 −279;
  - holdout vs 2l: bash −2,070, make −485, topics.py −237.

### 0m.4 Switches in 2m

| macro / knob | default | meaning |
|---|---|---|
| XRMC, XRMB, XRMK | 1, 6, 0 (were 0, 2, 1) | M0's steps coupled across rows of node, c1>>6, c2>>6 (§0l.4) |
| YRMC, YRMB | 1, 4 (were 0, 2) | C1's steps coupled across rows of node, c1>>4 |
| MRF | 0 (was 1) | M0's Kalman row filter (2g); needs `-DXRMC=0` |
| CRF | 0 (was 4) | C1's Kalman row filter (2h); needs `-DYRMC=0` |
| M0_ZRRW, M0_ZRRB, M0_ZRRG, M0_ZRAG (IDX) | 128, 128, 128, 8 | XRMC: ρ (/256) for W, b, γ; age damping c (/256) |
| C1_ZRRM, C1_ZRRK, C1_ZRAG (IDX) | 48, 160, 2 | YRMC: ρ (/256) for mw, ln K; age damping c (/256) |
| WRMC | 0 (new) | S0's knots' (mw logit, ln K) steps coupled across nodes, one slot per knot and row |
| WRMK, WRMB | 0, 2 (new) | WRMC rows: nodes with the same cxt >> WRMB (0), the node's depth (1), all nodes (2) |
| S0_ZRRM, S0_ZRRK, S0_ZRAG (IDX) | 0 (new) | WRMC: ρ (/256) for mw, ln K; age damping c (/256). K coupling acts only with SRF 0 (SRF owns K) |

## 0l. Round 2l — the row filters on one template (default before 2m; 2k's streams)

The default streams are still 2k's (§0k). 2l changes only the code: the five Kalman row filters now share one template, sh_rowfilter.inc. Every switch configuration gives the same bytes as before.

Also measured: the optimizer decoupled from the component. These screens are 2k's step coupler as a template on C1 and M0, and C0's optimizer state by row (§0l.3). In 2l they stay off; 2m makes the C1 and M0 couplers the default (§0m).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 |
|---|---:|---:|---:|---:|---:|
| 2k default | 275,352 | 257,047 | 534,127 | 1,066,526 | −1.69% |
| **2l default (refactored)** | **275,352** | **257,047** | **534,127** | **1,066,526** | **−1.69%** |

### 0l.1 The template

`PackedKF<MMAX>` stores the covariance P as a packed upper triangle (M ≤ MMAX at run time) and provides the matrix steps:

| step | functions | what it does |
|---|---|---|
| priors | PriorExch, PriorToeplitz, AddToeplitz, ScaleAll | exchangeable across members, P0_k((1−ρ_k)I + ρ_k 11ᵀ) per entry type; Toeplitz v·r^\|i−j\| along a block |
| noise | NoiseMin; NoiseScale with CapScale | P_ii = min(P_ii + q, P0); or P_ii += q, then row and column i scaled by √(P0/P_ii) where P_ii > P0 |
| gain | Gain, Quad, Column | q = PJ and P(J∘E) for a sparse J; s = JᵀPJ |
| downdate | Downdate | P −= h·k·qqᵀ, diagonal floored at 1e-12 |
| downdate | DowndateSqrt | M0's one-pass rank-ν form, with pseudo-observations |

`RowFilter<T>` holds θ and P for R members × NE entries, from traits T:
- `Init` sets the exchangeable prior and θ0. `Fresh`/`Touch` initialize lazily on zero pages. `NoiseMin` adds the event member's noise.
- `Step` computes the gain and k = 1/(1 + h·s), with or without s clamped at 0, then writes θ and downdates P.
- The θ write is either the default boxed write or the caller's lambda. C0 uses a lambda that boxes a member only once it has moved.

| filter | file | members | entries per member | gain | s ≥ 0 | θ write |
|---|---|---|---|---|---|---|
| M0 (MRF) | sh_mixrow.inc | 4 cells | W, b, γ | scalar e·k·q | no | own (γ under MIXG); pseudo-observations, DowndateSqrt |
| C1 (CRF) | sh_c1row.inc | 4 cells (CRFR) | mw logit, ln K | per entry, k·P(J∘E) | yes | default |
| S0 group (SRF) | sh_s0grp.inc | 4 rows (2, 8) | ln K of the NB knots | scalar | yes | default; NoiseScale |
| S0 row (RKF) | sh_rowkf.inc | 1 row | ln K and/or mw of its knots | per entry | yes | own; uses PackedKF only (Toeplitz prior, blocks, forgetting) |
| C0 (ZRF, off) | sh_c0row.inc | 4 cells | mw logit, ln K | per entry | yes | lambda: boxed once moved |

- **C1's θ now lives in its row record**, as M0's and the S0 group's already did. The cell's (x, y) are synced from the record before predict. This removed the per-update pointer setup and the record's index array.
- **Size:** the five filter files went from 531 lines to 423, plus the 195-line template.

### 0l.2 Checks and cost

**Streams.** Each of 22 switch configurations was built from the pre-refactor tree and from the new one, and each build compressed book1wcc. All 22 pairs are md5-identical. The configurations:
- default;
- MRF 2; M0 without the b, γ pseudo-observations (M0_EKBP 0, with and without M0_EKGP 0);
- CRF 1, 2, 3; CRFR 8;
- SRF 0, 2, 3, 4; S0_RKQ 4000;
- with SRF 0: RKF 2, RKF 3, RKF 3 with RKFB 1, S0_RKR/RKQ 96/2000, S0_RKL 8;
- ZRF 1 to 4 (with ZRMC 0).

**Default build.** It gives 2k's three streams byte for byte. Round trip is OK, and the tuning build gives the same streams as the shipping build.

**Float order** is kept per filter. Two rewrites change the order without changing a bit:
- a sum started from 0.0f instead of written out directly, which differs only in the sign of zero;
- the diagonal floor applied after a rank-1 downdate instead of inside it, which is exact because each entry is written once.

**Cost** (cachegrind, 300 KB sample, tuning build):

| | 2k | 2l | Δ |
|---|---:|---:|---:|
| instructions per coded bit | 7,853 | 7,932 | +1.0% |
| data reads and writes | 6,172 M | 6,061 M | −1.8% |
| D1 misses | 105.4 M | 92.8 M | −12% |
| LL misses | 26.86 M | 26.86 M | 0 |

- The first form of the template cost +12% instructions, mostly in index arithmetic. It called ix(i, j) per element, reloaded P values the compiler could not prove unaliased, and left calls out of line.
- The fixes: incremental indices, `__restrict`, forced inlining, a one-pass gain for filters of up to 12 entries, uniform downdate rows with the floor afterwards, and a contiguous θ write.
- User time (shipping build, book1wcc, 11 alternating runs): median 10.35 s against 2k's 10.04 s, +3%. That is within this host's spread of ±0.3 s from run to run.

### 0l.3 Decoupled optimizers (screens)

The question: can a component keep its context, parameters, predict function and step rule, while a separate optimizer with its own context does what the row filters did? None of the row filters changes the predictor, since each cell still predicts from its own θ. But the Kalman versions replace each cell's optimizer with a joint one per row, whose state grows as R².

The decoupled form tested here is `StepCoupler<NP>` (sh_coupler.inc, 2k's ZRMC as a template). It keeps per-row sums of ρ·d and a per-cell copy, and its cost per bit is the same whatever the row size. C0 runs on it, with 2k's streams.

These screens run on top of 2k (the C0 rows on top of 2j). Nothing is fitted. The holdout is §0f's.

| change | corpus Δ | holdout Δ |
|---|---:|---:|
| **C0 optimizer state by row (ZOPT), ZRMC 0, vs 2j** | | |
| shared curvature R (1) | +1,391 | — |
| shared momentum D (2) | +2,013 | — |
| L2 pull toward the row's running mean (4) | +716 | — |
| new cells start at the row's mean (8) | −17 | — |
| coupled steps (2k, for reference) | −308 | −247 |
| **C1, vs 2k** | | |
| Kalman row filter off (CRF 0) | +341 | — |
| coupler (YRMC), rows of 4 (c1>>2) | +55 | — |
| coupler, rows of 16 (c1>>4) | −55 | −413 |
| **M0, vs 2k** | | |
| Kalman row filter off (MRF 0) | +1,467 | — |
| coupler (XRMC), 2g's rows (4 cells over c1>>6) | +428 | — |
| coupler, rows of 16 / 64 / 256 over c2's low bits | −967 / −1,697 / −1,129 | −801 / −2,177 / — |
| coupler, rows of 64, ρ 0.5 | −1,847 | −2,625 |
| **Combined, vs 2k:** couplers on C0, C1 and M0; C1's and M0's Kalman filters off | **−1,792** | **−2,744** |

- **The combined build** gives 275,125 / 256,266 / 533,343 = 1,064,734, −1.86% vs 068. It was reproduced on the 2l tree.
  - Flags: `-DMRF=0 -DXRMC=1 -DXRMK=0 -DXRMB=6 -DCRF=0 -DYRMC=1 -DYRMB=4`.
  - Knobs: `M0_ZRRW=128 M0_ZRRB=128 M0_ZRRG=128 M0_ZRAG=8 C1_ZRRM=64 C1_ZRRK=255 C1_ZRAG=8`.
  - Round trip is OK. It costs 6,141 instructions per bit against 7,853 (−22%): the coupler costs O(1) per bit, the Kalman filters O(M²).
- **What works:** carrying parameter steps across contexts, damped by the receiving cell's age. **What does not:** sharing optimizer statistics such as curvature or momentum.
- **On the same rows, the Kalman filter beats the coupler.** The coupler wins by its cost: its rows can be 16 to 64 cells instead of 4. M0's best rows group c2 by its top 2 bits, not c1.
- **Not yet done:** S0 (2e, 2j) on the coupler, and any fits.

### 0l.4 Switches added in 2l

| macro / knob | default | meaning |
|---|---|---|
| XRMC | 0 | M0's (W, b, γ) steps coupled across a row (StepCoupler); needs MRF 0 |
| XRMB, XRMK | 2, 1 | XRMC rows: node and ((c1>>6)·256 + c2) >> XRMB (XRMK 0), or (c2·4 + (c1>>6)) >> XRMB (XRMK 1) |
| M0_ZRRW, M0_ZRRB, M0_ZRRG, M0_ZRAG (IDX) | 0 | XRMC: ρ (/256) for W, b, γ; age damping c (/256) |
| YRMC | 0 | C1's (mw logit, ln K) steps coupled across a row; needs CRF 0 |
| YRMB | 2 | YRMC rows: node and c1 >> YRMB |
| C1_ZRRM, C1_ZRRK, C1_ZRAG (IDX) | 0 | YRMC: ρ (/256) for mw, ln K; age damping c (/256) |
| ZOPT | 0 | C0's optimizer state by row (rows of ZRMB), a bit mask: shared R (1), shared D (2), pull toward the row's mean (4), new cells start at the row's mean (8) |
| C0_ZOL, C0_ZOK, C0_ZOE (IDX) | 0 | ZOPT: the pull's λ for mw and K (/1024, times the age weight); the EMA rate of the row's mean (/65536) |

## 0k. Round 2k — C0 rows: Newton steps coupled across a row (default streams before 2m)

Default streams from 2k to 2l; 2l moved the code onto the template (§0l), same bytes. C0 learns each cell's mw logit x and ln K y with a Newton step (§0d: on C0, its per-cell Kalman filter loses). Now a cell's step d on x or y also moves the other cells of its row by ρ·d/(1 + a·c). Here a is the age of the cell that receives the step, and a row is the C0 cells of one node and one c1 whose c2 agree in bits 7 and 6. That makes 64 cells. A young cell takes its row's experience, and an old cell keeps its own. Prediction and the rest of the model are unchanged: only C0's learning is coupled. Everything else is as in 2j (§0j).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2j |
|---|---:|---:|---:|---:|---:|---:|
| 2j default | 275,342 | 257,229 | 534,263 | 1,066,834 | −1.66% | — |
| C0 mw/K on a Kalman filter per row of 4 cells (ZRF 1), ρ 0.5 | 275,613 | 257,153 | 534,441 | 1,067,207 | −1.63% | +373 |
| steps coupled, rows of 16 (c2's low 4 bits), fitted | 275,337 | 257,124 | 534,164 | 1,066,625 | −1.68% | −209 |
| **steps coupled, rows of 64 (c2's low 6 bits), fitted: default** | **275,352** | **257,047** | **534,127** | **1,066,526** | **−1.69%** | **−308 (−0.03%)** |

- **Holdout** (the files of §0f): −247 (−0.03%): topics.py −13, bash −194, make −40.
- **The row filter of 2g/2h/2j does not carry over to C0.** On C0 the Kalman filter starts behind the Newton step: the per-cell filter (ρ 0) is +519. A row filter over 4 cells wins back part of that: ρ 0.5 gives +373 and a 14-knob fit is still +92 on the tuning pair. So it stays off (ZRF), and the coupling moved to the Newton step.
- **Checks.**
  - Round trip OK on all three files, and the tuning and shipping builds give identical streams.
  - `-DZRMC=0` gives 2j's three streams byte for byte (md5).
  - The lazy form gives what writing every sibling gives: rows of 16, the same constants, 1,066,627 against 1,066,625. The only difference is when the box clamp applies.
  - `-DZRF=1 -DZRMC=0` still builds and runs (1,067,205 at ρ 0.5/0.66).
- **Cost.**
  - Time: +89 instructions per coded bit, from 7,765 to 7,853 (+1.1%; cachegrind on the 300 KB sample, tuning build). User time on book1wcc is unchanged within noise (shipping build).
  - Memory: peak RSS +110 MB on book1wcc (1,581 → 1,691 MB). That is a 134 MB array of the cells' copies of their row's sums, zero pages until used, plus 2.1 MB of row sums.

Holdout sizes:

| build | topics.py | bash | make | sum | Δ vs 2j |
|---|---:|---:|---:|---:|---:|
| 2j | 167,785 | 570,874 | 103,624 | 842,283 | — |
| rows of 64 (c2's low 6 bits), fitted: default | 167,772 | 570,680 | 103,584 | 842,036 | −247 |
| rows of 32 (c2's low 5 bits), fitted | 167,756 | 570,691 | 103,585 | 842,032 | −251 |
| rows of 16 (c2's low 4 bits), 2-pass fit of the 16-row sibling form | 167,763 | 570,679 | 103,586 | 842,028 | −255 |
| rows of 256 (all of c2), lazy, 2k constants unfitted | 167,787 | 570,796 | 103,588 | 842,171 | −112 |
| a shared row offset over all of c2 (ZRMC 2), fitted | 167,831 | 570,870 | 103,619 | 842,320 | +37 |

### 0k.1 The coupling

Per coded bit, C0's cell takes its Newton step on x (mw logit) and y (ln K) as before, giving steps d_x and d_y (after the box clamp). Then each other cell j of its row moves by:

  x_j += ρ_x · d_x · w_j,   y_j += ρ_y · d_y · w_j,   w_j = 1/(1 + a_j · c),

each clamped to its box, where a_j is cell j's age.

Read as a prior: the row carries a common part, and a cell's own evidence takes over as it ages. This is shrinkage toward the row with weight 1/(1 + c·n), learned online by the same step that learns the cell.

Layout (lazy, exact):
- A cell's age changes only at its own update. So each row keeps the running sums S = Σ ρ·d of its cells' steps, and each cell keeps its copy s of S from its last update.
- Before it predicts, a cell takes w·(S − s).
- After its update, S += ρ·d and s = S, so its own step is not counted twice.
- The cost is one row record (8 bytes, 2.1 MB for all rows) and one copy (8 bytes per cell) per coded bit, whatever the row size. Writing the 15 siblings of a 16-cell row directly cost +15–25% user time, even with prefetch.

Fitted constants (2 optv passes over the three knobs, tuning pair):

| quantity | value |
|---|---:|
| ρ_x for mw (C0_ZRRM/256) | 0.14 |
| ρ_y for ln K (C0_ZRRK/256) | 1.75 |
| c, age damping (C0_ZRAG/256) | 0.035 |

The receiving cell's w is 1 at age 0, 0.5 at age 28 and 0.1 at age 256. ρ_y above 1 means that a young cell takes more of a sibling's K step than the sibling did.

### 0k.2 Screens

Δ is on all three files against 2j's 1,066,834.

Kalman row filter on C0 (ZRF; C0 mw/K on the filter, CEKF 3):

| row of 4 cells | ρ (mw, K) | Δ |
|---|---|---:|
| per-cell filter (CEKF 3 alone) | — | +519 |
| c2's low 2 bits (ZRF 1) | 0, 0 | +518 |
| c2's low 2 bits | 0.5, 0.5 | +373 |
| c2's top 2 bits (ZRF 2) | 0.5, 0.5 | +491 |
| the node's low 2 bits (ZRF 3) | 0.5, 0.5 | +415 |
| c1's low 2 bits (ZRF 4) | 0.5, 0.5 | +550 |

A 14-knob fit (the filter's P0, q, κ, E2E and C0's mw/K boxes, 2 passes) takes ZRF 1 to +92 and ZRF 3 to +99 on the tuning pair. ρ_K fits to 0.66 and 0.94, and ρ_mw stays at 0.5.

Newton steps coupled (ρ_x, ρ_y, c ×256):

| row | form | constants | Δ |
|---|---|---|---:|
| c2's low 2 bits (4 cells) | siblings written | 32, 32, 0 | −78 |
| the node's low 2 bits (4) | siblings written | 32, 32, 0 | −53 |
| c2's low 4 bits (16) | siblings written | 32, 0, 0 | −136 |
| c2's low 2 bits | siblings written, fitted | 144, 318, 16 | −134 |
| c2's low 4 bits | siblings written, fitted | 64, 255, 8 | −209 |
| c2's low 4 bits | shared offset (ZRMC 2) | 64, 255, 0 | +190 |
| c2's low 4 / 5 / 6 / 8 bits | shared offset | 64, 255, 8 | −113 / −160 / −183 / −272 |
| c2 and c1's low 2 / 4 bits; node only | shared offset | 64, 255, 8 | +27 / +595 / +1,004 |
| c2's low 4 / 6 / 8 bits | lazy (ZRMC 1) | 64, 255, 8 | −207 / −227 / −291 |
| c2's low 5 bits | lazy, fitted | 46, 255, 9 | −255 |
| **c2's low 6 bits** | **lazy, fitted: default** | **36, 447, 9** | **−308** |
| c2's low 6 bits, K only / mw only | lazy | 0, 447, 9 / 36, 0, 9 | −176 / −136 |

The shared offset gives a cell x_own + w·offset and splits each step between the two parts. It agrees with the sibling form only at c = 0, and there both lose. With c > 0, an aging cell loses what its row taught it, and it does worse on the holdout (+37 over all of c2).

### 0k.3 Reading

- **C0's own learning stays a Newton step; the row informs it.** C0 has 16.7 M cells, and most see few events. A per-cell Kalman filter on C0 starts behind (§0d). Its row coupling helps, but not enough to catch up. Pooling the steps keeps the step that works and adds what the row filter was for.
- **The age damping is what makes it work.** Without it, every form loses (+190). With it, a new cell starts from its row's experience and then goes its own way. The fitted half-weight age is 28 events.
- **K pools harder than mw:** ρ_K 1.75 against ρ_mw 0.14, and K alone gives more (−176 against −136). The two add up (−312 against −308 together).
- **c2's bits 7 and 6 make the row.** c2 grouped by its top two bits means control and digits and punctuation, letters, and two binary halves. Rows over all of c2 win more on the corpus (−291) and less on the holdout (−112). Rows of 16–64 hold on both. Coupling across c1's bits or across the node loses.
- **Binaries gain,** as with C1 and M0 (§0h, §0g):
  - corpus: wcc386 −182, book1 +10;
  - holdout: bash −194, make −40, topics.py −13.

### 0k.4 Switches added in 2k

| macro / knob | default | meaning |
|---|---|---|
| ZRMC | 1 | C0's mw/ln K Newton steps coupled across a row: lazy sibling form (1), shared row offset (2); 0: off (2j) |
| ZRMB | 6 | a row is one node and one c1, with c2 >> ZRMB; above 8, c1's low bits are dropped too |
| C0_ZRRM (IDX) | 36 | ρ (/256) for the mw logit |
| C0_ZRRK (IDX) | 447 | ρ (/256) for ln K |
| C0_ZRAG (IDX) | 9 | age damping c (/256): a cell takes ρ·d/(1 + age·c) |
| ZRF | 0 | dropped: C0 mw/ln K on one Kalman filter per row of 4 cells: c2's low 2 bits (1), c2's top 2 bits (2), the node's low 2 bits (3), c1's low 2 bits (4), in sh_c0row.inc. Needs `-DZRMC=0`. Uses C0_ZRRM/C0_ZRRK as the prior's correlations, and its records are 805 MB of zero pages |

## 0j. Round 2j — S0 row groups: Kalman filter (default before 2k)

Default build from 2j to 2k. S0's row filter of 2e (§0e) learned the ln K of one row's 7 knots, a row being one bit-tree node. Now one Kalman filter covers a group of four rows: the four nodes 4m…4m+3, which differ only in the last two coded bits. The covariance spans all 28 knots of the group, and a knot's ln K is correlated a priori across the group's rows. Each cell still predicts from its own K: the group couples only the learning. mw stays on its Newton step (§0i). Everything else is as in 2h (§0h).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2h |
|---|---:|---:|---:|---:|---:|---:|
| 2h default | 275,373 | 257,307 | 534,346 | 1,067,026 | −1.64% | — |
| groups of 4 rows, ρ 0.75, 2h constants | 275,337 | 257,246 | 534,255 | 1,066,838 | −1.66% | −188 |
| **+ refit of ρ, P0 and κ: default** | **275,342** | **257,229** | **534,263** | **1,066,834** | **−1.66%** | **−192 (−0.02%)** |

- **Holdout** (the files of §0f): −343 (−0.04%), on all three files: topics.py −56, bash −178, make −109.
- **Refits not taken.**
  - The filter's refit also moved S0's initial K and its K box (kMin to the top of its knob): −64 more on the corpus, +19 on the holdout.
  - One optv pass over S0's other 42 live knobs: −170 more on the corpus, +76 on the holdout. Each of its two groups alone lost on the holdout too (+23, +35).
  - Neither went in.
- **Checks.**
  - Round trip OK on all three files, and the tuning and shipping builds give identical streams.
  - `-DSRF=0` with the 2h constants gives 1,067,026.
  - ρ = 0 gives 1,067,026 in two groupings (SRF 1 and 3): the group filter is 2e's row filter, byte for byte.
- **Cost.**
  - Time: +1,375 instructions per coded bit, from 6,390 to 7,765 (+21.5%; cachegrind on the 300 KB sample, tuning build). User time on book1wcc is +12% (shipping build, noisy machine).
  - Memory: 2.2 MB allocated (256 records of 8.6 KB, sized for 16 knots). 64 are used, of which about 110 KB is touched.

Holdout sizes:

| build | topics.py | bash | make | sum | Δ vs 2h |
|---|---:|---:|---:|---:|---:|
| 2h | 167,841 | 571,052 | 103,733 | 842,626 | — |
| groups, refit ρ, P0, κ: default | 167,785 | 570,874 | 103,624 | 842,283 | −343 |
| + initial K and K box | 167,803 | 570,877 | 103,622 | 842,302 | −324 |
| + pass over S0's live knobs (not taken) | 167,773 | 570,974 | 103,612 | 842,359 | −267 |

### 0j.1 The filter

2e's filter (§0e.1) on a larger state. The group of node n holds the rows of the nodes 4m + i, i = 0…3, with m = n>>2; nodes 1, 2 and 3 form a group of three. Its state is ln K of the 4 × 7 knots, with a 28×28 P.

The prior is P0 · ((1 − ρ)·I₄ + ρ·11ᵀ) ⊗ I₇. Knot i of one row is correlated with knot i of the other rows, and the knots within a row are not (2e: ρ 0 along a row). Per coded bit, with the event in row a:

1. Noise q is added on row a's 7 diagonal entries, each capped at P0.
2. J sits on row a's two bracketing knots, as in 2e. With g = PJ and s = JᵀPJ: θ += κ·e·g / (1 + h·s), for all 28 knots, in the ln K box.
3. P −= h·g·gᵀ / (1 + h·s).

Equivalently, θ_{a,i} = μ_i + δ_{a,i}: a part μ_i ~ N(0, ρP0) shared by the group, and a row part δ ~ N(0, (1 − ρ)P0). Every event of the group informs μ, and only row a's events inform δ_a.

Layout:
- One record per group holds the group's ln K (θ) and the packed upper triangle of P (406 floats). The update writes θ there only.
- A row's cells get their ln K from the record just before the row predicts. Only Predict reads an S0 cell's K, so that is exact, and it spares an update the 28 cells' cache lines.
- The gain vector reads P's two columns with an incremental index.
- Those two changes cut the first version's added instructions by 45%, with the same output.

Fitted constants (2h → 2j):

| quantity | 2h (per row) | 2j (per group) |
|---|---:|---:|
| ρ across rows | — | 0.80 |
| P0 for ln K (RK0) | 0.066 | 0.041 |
| κ (RKS) | 2.04 | 2.30 |
| q (RKQ) | 9.3e-10 (floor) | 9.3e-10 (floor) |

### 0j.2 Screens

Δ is on all three files against 2h's 1,067,026, with 2h constants.

| group of rows | rows | ρ | Δ |
|---|---:|---:|---:|
| the node's low 2 bits (SRF 1) | 4 | 0 | 0 |
| the prefix's top 2 bits (SRF 3) | 4 | 0 | 0 |
| the node's low 2 bits | 4 | 0.25 | −124 |
| the node's low 2 bits | 4 | 0.5 | −179 |
| the node's low 2 bits | 4 | 0.75 | −188 |
| the node's low bit (SRF 2) | 2 | 0.5 | −93 |
| the prefix's top 2 bits, bits 7 and 6 of the byte (SRF 3) | 4 | 0.5 | −71 |
| the node's low 3 bits (SRF 4) | 8 | 0.5 | −182 |
| the node's low 3 bits | 8 | 0.75 | −227 |

Cost by group size, before the record layout: user time +20% for 4 rows, +58% for 8. The 8-row group (−227 unfitted) is not worth it.

### 0j.3 Reading

- **Coupling S0's rows pays where coupling its knots did not.** Along a row, a smoothness prior only added bias (§0e.3). Across rows, the same knot of nodes that share all but the last two coded bits carries over: ρ fits to 0.80, and the prior per knot narrows (P0 0.066 → 0.041) as the shared part takes the common level.
- **Both text and binaries gain,** unlike C1 and M0 (§0h, §0g), whose gains were on binaries:
  - corpus: book1 −31, wcc386 −78;
  - holdout: topics.py −56, bash −178, make −109.
  - Deep nodes see few events (a depth-7 node about 1/128 of the bytes, unevenly), and every file has them.
- **The last two bits group best.** Siblings alone (2 rows) give half the gain. Grouping by the prefix's top bits (case and letter for text) gives less. Groups of 8 add a little at about three times the cost.
- **S0 overfits the tuning pair.** Every refit of S0's Newton-step knobs this round, here and in 2i, gained on book1 + wcc386 and lost on the holdout. Only the filter's own three constants went in.

### 0j.4 Switches added in 2j

| macro / knob | default | meaning |
|---|---|---|
| SRF | 1 | S0 ln K on one Kalman filter per group of rows: the node's low 2 bits (1), its low bit (2), the prefix's top 2 bits (3), the node's low 3 bits (4); 0: one filter per row (2e) |
| S0_RGR (IDX) | 204 | ρ (/256) of a knot's ln K across the group's rows |

SRF needs RKF 1. RK0, RKQ and RKS keep their 2e meaning and act on the group filter.

## 0i. Round 2i — S0 mw on the row filter: measured, dropped

The default build was unchanged: it stayed 2h (§0h), stream for stream. The S0 row filter of 2e (§0e) learns the knots' ln K. This round put the knots' mw logit into it as well, and fitted it. It loses, and so does every coupling of mw across a row. The code stays in, off.

| build | book1 | wcc386 | book1wcc | sum | Δ vs 2h | holdout | Δ vs 2h |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2h default (mw on its Newton step) | 275,373 | 257,307 | 534,346 | 1,067,026 | — | 842,626 | — |
| control: S0 mw Newton step refitted (15 knobs, M1_m a bit wider) | 275,367 | 257,294 | 534,333 | 1,066,994 | −32 | 842,672 | +46 |
| mw on the row filter, block form, fitted (12 knobs) | 275,378 | 257,358 | 534,404 | 1,067,140 | +114 | 843,006 | +380 |

- **Control.** The Newton step was already at its optimum. Refitting its 15 knobs moved the corpus by −32 and the holdout by +46, so the moves fit noise. M1_m sat at its bound (momentum 0.969). Widened by a bit, it moved to 0.965 for −3.
- **Filter.** Its own fit took it from +508 to +56 on the tuning pair. On all three files it is +114, and on the holdout +380.
- **Checks.** Both switches round-trip. The default build gives 2h's streams byte for byte. RKF 1 keeps the 2e rounding.

### 0i.1 Why mw gains nothing from a row filter

Diagnostic run (`-DRKDIAG`, book1wcc, block form with κ ×3). The columns are per event entry, averaged:

| state | h·J² | \|J\| | P at the event | prior P0 |
|---|---:|---:|---:|---:|
| ln K | 0.089 | 1.39 | 0.0080 | 0.066 |
| mw logit | 8.5e-5 | 0.069 | 1.30 | 1.75 |

- **Per event, mw carries 1/1000 of K's information.** mw only shrinks q0 toward mwP0 within [0.001, 0.125], so J is small. A knot sees about 10,300 events in book1wcc, about 0.9 units of information in all, against the prior's 0.57. P stays near its prior.
- **So the filter is plain SGD at rate κ·P0.**
  - Process noise changes nothing, from q = 0 to 4e-5.
  - P0 and κ trade one for the other.
  - The off-diagonal terms that carried 2e's gain for K (a shared event split between the two bracketing knots by their uncertainty) never build up.
- **The Newton step does SGD better.** It normalizes by an EMA of the curvature (2,200 events), carries momentum (32 events), and clips each step at 0.027. The fitted filter, by contrast, needed tighter mw boxes (mwMax 0.125 → 0.098, the top of the logit box −12%) to contain its unclipped steps. Their effective rates are of one order: roughly 3.5 for the Newton step (NW·32 / (2,200·h·J²)), and κ·P0 = 9.4 for the fitted filter.
- **The prior-dominated limit of a row filter is a correlated step: Δx_i += C_ik·Δx_k.** Applied to the Newton step (RKMC), every correlation shape loses (§0i.2). A knot's mw is its own, as 2e found for K's smoothness prior (§0e.3).

### 0i.2 Screens

Δ is on all three files against 2h's 1,067,026. Unfitted: P0 1.75, q 4e-7, κ_mw = κ_K = 2.04, mw error blended with S0's E2E (0.74).

| variant | Δ |
|---|---:|
| joint filter (14×14 P), mw error blended | +5,171 |
| joint, mw error = the final error | +3,212 |
| joint, P0 0.25, q 4e-8 | +8,811 |
| block form (two 7×7 filters, RKFB 1) | +1,651 |
| block, mw error = the final error | +1,673 |
| block, q ×10 / ×100 | +1,622 / +1,630 |
| block, κ_mw ×3 | +953 |
| block, κ_mw ×6 / ×12 / ×24 | +1,070 / +1,428 / +2,960 |
| block, κ_mw ×3, P0 ×4 | +964 |
| block, κ_mw ×3, q 3.7e-9 / 4e-8 / 0 | +952 / +952 / +950 |
| block, fitted (P0 6.1, q 1.4e-6, κ_mw 1.54, mw boxes, ln K's P0 and κ) | +114 |

The coupling of the Newton mw steps (RKMC): after the two bracketing knots j and j+1 update, every other knot of the row moves by the correlation times their steps.

| kernel | ρ | Δ |
|---|---:|---:|
| ρ^\|i−k\| (RKMC 1) | 0.125 | +186 |
| ρ^\|i−k\| | 0.375 | +1,303 |
| ρ for all (RKMC 2) | 0.0625 | +279 |
| ρ for all | 0.1875 | +617 |
| −ρ within the bracketing pair only (RKMC 3) | 0.0625 | −7 |
| −ρ within the pair only | 0.1875 | +122 |

### 0i.3 Switches added in 2i (all off)

| macro / knob | default | meaning |
|---|---|---|
| RKF 3 | (1) | ln K and mw on the row filter; mw's error is (1−E2E)·own + E2E·final |
| RKFB | 0 | RKF 3: two filters, ln K and mw (block-diagonal P) |
| S0_RMS (IDX) | 2.04 | κ (/256) for the mw entries |
| RKMC | 0 | the mw Newton steps move the row: ρ^\|i−k\| (1), ρ (2), −ρ within the pair (3) |
| S0_RMR (IDX) | 0 | its ρ (/256) |
| RKDIAG | off | print the filter's mean h·J², \|J\|, P and \|e\| per state |

S0's M1_m is one bit wider (19 bits), with the same value.

## 0h. Round 2h — C1 rows: Kalman filter (default before 2j)

Default from 2h to 2j; since 2j S0's ln K couples across rows (§0j). C1's mw logit and ln K were learned by a per-cell Kalman filter since 2d (§0d). They are now learned by one Kalman filter per row of four C1 cells, with a covariance over all of them. A row is the four cells [c1, node] that differ only in c1&3. Each cell still predicts from its own θ: the row couples only the learning. Everything else is as in 2g (§0g).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2g |
|---|---:|---:|---:|---:|---:|---:|
| 2g default | 275,377 | 257,493 | 534,521 | 1,067,391 | −1.61% | — |
| row filter over c1&3, ρ 0.5, 2g constants | 275,381 | 257,364 | 534,397 | 1,067,142 | −1.63% | −249 |
| + C1 filter refit (ρ, P0, q, κ) | 275,377 | 257,330 | 534,375 | 1,067,082 | −1.64% | −309 |
| **+ refit pass: default** | **275,373** | **257,307** | **534,346** | **1,067,026** | **−1.64%** | **−365 (−0.03%)** |

- **Control.** The per-cell filter was already at its optimum: one optv pass over its six knobs on 2g gained −1. With ρ = 0 the row filter is that per-cell filter, byte for byte.
- **Holdout** (the files of §0f): −351 (−0.04%). Binaries gain, and text is flat, here as on the corpus.
- **Checks.**
  - Round trip OK on all three files, and the tuning and shipping builds give identical streams.
  - `-DCRF=0` with the 2g constants gives 1,067,391.
  - ρ = 0 gives 1,067,391 in two groupings (CRF 1 and 3).
- **Cost.**
  - Time: +550 instructions per coded bit, from 5,840 to 6,390 (+9.4%; cachegrind on a 300 KB sample, tuning build). User time on book1wcc is +15–20% on a noisy machine.
  - Memory: +2.4 MB, 16,384 rows × 144 B.

Holdout sizes:

| build | topics.py | bash | make | sum | Δ vs 2g |
|---|---:|---:|---:|---:|---:|
| 2g | 167,859 | 571,279 | 103,839 | 842,977 | — |
| row filter + C1 filter refit | 167,853 | 571,126 | 103,755 | 842,734 | −243 |
| + refit pass | 167,841 | 571,052 | 103,733 | 842,626 | −351 |

### 0h.1 The filter

The 2d filter (§0d.1) on a larger state. The row of cell (c1, node) holds the cells (c1 & ~3 | i, node), i = 0…3. Its state is θ = (x, y) × 4, with x the mw logit and y = ln K, and an 8×8 P.

The prior is exchangeable within each parameter type k: P0 = diag(P0_x, P0_y) ⊗ C_k, with C_k = (1 − ρ_k)·I + ρ_k·11ᵀ. Per event of cell a, with event weight g and h = g·pK(1 − pK):

1. Noise q·g is added on a's two diagonal entries, capped at P0.
2. J sits on a's two entries, as in 2d: J_x = ∂z/∂p_mix·(mwP0 − q0)·span·σ′(x), and J_y = z while |stP| ≥ stP_min. With u = P·J, v = P·(e∘J) and s = JᵀPJ: θ += κ·g·v / (1 + h·s), for all four cells, in their boxes.
3. P −= h·u·uᵀ / (1 + h·s).

There are no pseudo-observations, as in 2d. Equivalently, θ_a = μ + δ_a with a shared part μ ~ N(0, ρP0) and a cell part δ_a ~ N(0, (1 − ρ)P0), as in §0g.1.

Layout: one 144 B record per row holds the packed upper triangle of P (36 floats). The cells' θ stay in the C1 table, and their own 2×2 P slots go unused. Counter::C_Update calls the row filter in place of the per-cell step.

Fitted constants (2g → 2h):

| quantity | 2g (per cell) | 2h (row) |
|---|---:|---:|
| ρ for x, y | — | 0.56, 0.70 |
| P0 for x, y | 1.23, 0.050 | 0.94, 0.053 |
| q for y | 5.3e-5 | 2.8e-5 |
| κ | 3.81 | 4.28 |

The refit pass afterwards ran over 137 live knobs (one optv pass, OPT_SCAN 2, two groups: M0, S0a and the rest of C1; C0 and S0b). It changed 17 knobs: 4 in C1, 4 in C0 and 9 in S0. On the tuning pair it went from 532,707 to 532,680 (the groups alone: −6 and −31), and on the three files by −56.

### 0h.2 Screens

Δ is on all three files against 2g's 1,067,391, with 2g constants.

| row over | cells per row | ρ for x, y | Δ |
|---|---:|---|---:|
| c1>>6 (CRF 1) | 4 | 0.5, 0.5 | +25 |
| c1 bits 5..6 (case, letter; CRF 2) | 4 | 0.5, 0.5 | −14 |
| the node's low 2 bits (CRF 3) | 4 | 0.5, 0.5 | −163 |
| the node's low 2 bits | 4 | 0.75, 0.75 | −135 |
| c1&3 (CRF 4) | 4 | 0.5, 0.5 | −249 |
| c1&3 | 4 | 0.75, 0.75 | −272 |
| c1&3 | 4 | x 0.5 only | −68 |
| c1&3 | 4 | y 0.5 only | −220 |
| c1&7 (CRFR 8) | 8 | 0.5, 0.5 | −276 |
| c1&7 | 8 | 0.75, 0.75 | −252 |
| c1&15 (CRFR 16) | 16 | 0.25, 0.25 | −268 |
| c1&15 | 16 | 0.5, 0.5 | −311 |

Cost by row size (instructions per bit over 2g, same sample): 4 cells +550, 8 cells +1,250, 16 cells +3,050. After its refit, the 4-cell row (−309) matches the untuned 16-cell row.

### 0h.3 Reading

- **Coupling across c1&3 pays on binaries:** wcc386 −186, bash −227, make −106. Text is flat: book1 −4, topics.py −18.
  - In x86 code, byte values that differ in their two low bits are often one family: opcode pairs and quads with direction and width bits (00–03 add, 88–8B mov), and ModR/M bytes whose low bits name a register. Their next bytes look alike.
  - A binary spreads its contexts over all 256 values of c1, so many C1 cells are young. A row lends a young cell its siblings' evidence until its own takes over.
  - Text concentrates on a few c1 values, whose cells are mature. Rows over c1>>6 and over the case bits join unlike classes, and lose or stay flat.
- **ln K shares more than mw (ρ 0.70 vs 0.56).** y alone at ρ 0.5 gives −220 and x alone −68. How fast a context adapts carries over between neighbours more than where its blend sits.
- **With the row, each cell needs less of its own.** The fitted prior width of x falls from 1.23 to 0.94 and the noise on y halves, while κ rises 12%.
- **Smaller than M0's gain (§0g, −1,508).** C1 has 65,280 cells against M0's 261k, so fewer of them are sparse.

### 0h.4 Switches added in 2h

| macro / knob | default | meaning |
|---|---|---|
| CRF | 4 | C1 row filter: rows over c1>>6 (1), c1 bits 5..6 (2), the node's low 2 bits (3), c1&(CRFR−1) (4); 0: the per-cell filter of 2d |
| CRFR | 4 | CRF 4: cells per row (4, 8, 16) |
| C1_CRRM, C1_CRRK (IDX) | 144, 180 | ρ (/256) for mw, ln K |

With CRF on, C1's EP0M, EP0K, EQM, EQK, EKSC and E2E act on the row filter. Their 2g values are in the IDX comment.

## 0g. Round 2g — M0 rows: Kalman filter (default before 2h)

Default from 2g to 2h; since 2h C1 learns on its own row filter (§0h). The mixer cells' (W, b, γ) are learned by one Kalman filter per row of four M0 cells, with a covariance over all of them. A row is the four cells that differ only in c1>>6. Each cell still predicts from its own θ: the row couples only the learning. Everything else is as in 2f (§0f).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2f |
|---|---:|---:|---:|---:|---:|---:|
| 2f default | 275,340 | 258,284 | 535,275 | 1,068,899 | −1.47% | — |
| row filter, ρ 0.5, 2f constants | 275,385 | 257,620 | 534,681 | 1,067,686 | −1.58% | −1,213 |
| + M0 refit (the filter's knobs and ρ) | 275,423 | 257,518 | 534,588 | 1,067,529 | −1.60% | −1,370 |
| **+ C0 C1 S0 refit pass: default** | **275,377** | **257,493** | **534,521** | **1,067,391** | **−1.61%** | **−1,508 (−0.14%)** |

- **Control.** The per-cell filter was already at its optimum: 2f's pass over M0's live knobs gained −2 (§0f.1). With ρ = 0 the row filter is that per-cell filter.
- **Holdout** (the files of §0f): −2,063 (−0.24%). Binaries gain, and text is flat, here as on the corpus.
- **Checks.**
  - Round trip OK on all three files, and the tuning and shipping builds give identical streams.
  - `-DMRF=0` with the 2f constants gives 1,068,899.
  - ρ = 0 gives 1,068,899 in both groupings with the update in sequence. The one-pass form below gives 1,068,898, a rounding difference.
- **Cost.**
  - Time: about +1,300 instructions per coded bit, on top of 2f's 4,400 (cachegrind on a 256 KB sample): +30% instructions, and +15–25% wall time on book1wcc on a noisy machine.
  - Memory: +25 MB, 65,280 rows × 384 B. The 17 MB M0 table stays allocated but is not read.

Holdout sizes:

| build | topics.py | bash | make | sum | Δ vs 2f |
|---|---:|---:|---:|---:|---:|
| 2f | 167,849 | 572,851 | 104,340 | 845,040 | — |
| row filter, ρ 0.5 | 167,876 | 571,740 | 103,984 | 843,600 | −1,440 |
| + M0 refit | 167,882 | 571,365 | 103,909 | 843,156 | −1,884 |
| + C0 C1 S0 refit | 167,859 | 571,279 | 103,839 | 842,977 | −2,063 |

### 0g.1 The filter

A cell is z = e^γ·(σ(W)·s1 + (1−σ(W))·s2) + b, learned by the 2c Kalman filter (§0c.1). The row of cell (c2, c1>>6 = a, node) holds the four cells a = 0…3. Its state is θ = (W, b, γ) × 4, with a 12×12 P.

The prior is exchangeable within each parameter type k: P0 = diag(P0_W, P0_b, P0_γ) ⊗ C_k, with C_k = (1 − ρ_k)·I + ρ_k·11ᵀ. Per event of cell a:

1. Noise q is added on a's own diagonal, capped at P0.
2. With J on a's three entries, g = PJ and s = JᵀPJ: θ += κ·e·g / (1 + h·s), for all four cells, in the boxes.
3. P −= h·g·gᵀ / (1 + h·s).
4. The pseudo-observations b_a = 0 and γ_a = 0 are applied as scalar updates of the row.

This is the 2c filter's math with a larger state. Steps 3 and 4 run as one pass over P: each pseudo-observation reads its column of the updated P as P·e_i minus the pending rank-1 terms.

Equivalently, θ_a = μ + δ_a, with a shared part μ ~ N(0, ρP0) and a cell part δ_a ~ N(0, (1−ρ)P0), integrated exactly. Every event of the row informs μ, but only the cell's own events inform δ_a. No shared parameter enters the prediction.

Layout: one 384 B record per row holds the packed upper triangle of P (78 floats) and the four cells' θ and age. The next bit's two candidate rows are prefetched.

Fitted constants (2f → 2g):

| quantity | 2f | 2g |
|---|---:|---:|
| ρ for W, b, γ | — | 0.28, 0.66, 0.53 |
| P0 for W, b, γ | 0.30, 0.31, 0.077 | 0.28, 0.33, 0.068 |
| κ | 2.13 | 2.26 |
| q for b, γ | 8.4e-9, 3.6e-7 | 2.8e-9, 2.7e-7 |
| precision of the pseudo-observations b = 0, γ = 0 | 0.046, 0.073 | 0.033, 0.042 |
| γ box | ±1.14 | ±2.28 |

The refit pass of C0, C1 and S0 afterwards (131 knobs, one optv pass, OPT_SCAN 0, four groups) changed 34 knobs. On the tuning pair it went from 532,941 to 532,870 (the groups' gains summed to −102).

### 0g.2 Screens

Δ is on all three files against 2f's 1,068,899, with 2f constants.

| row over | ρ for W, b, γ | Δ |
|---|---|---:|
| c1>>6 | 0.25 for all | −887 |
| c1>>6 | 0.5 for all | −1,213 |
| c1>>6 | 0.75 for all | −1,011 |
| c1>>6 | 0.9 for all | −201 |
| c1>>6 | W 0.5 only | −75 |
| c1>>6 | b 0.5 only | −862 |
| c1>>6 | γ 0.5 only | −315 |
| c2 bits 5..6 (case, letter; MRF 2) | 0.25 for all | −246 |
| c2 bits 5..6 | 0.5 for all | −53 |

Speed variants, all with the same output:
- 12×12 P with 16-float rows, vectorized: slower.
- Packed P with the cells left in the M0 table: +2,000 instructions per bit.
- Cells in the row record, update in one pass: the default.

### 0g.3 Reading

- **Coupling across c1>>6 pays on binaries:** wcc386 −791, bash −1,572, make −501.
  - Those files use all four c1 classes, and M0 has 261k cells, many of them young. A row lends a young cell its siblings' evidence until its own takes over.
  - Text uses two classes (letters and the rest) whose mixer optima differ, and stays flat: book1 +37, topics.py +10.
- **b shares most (ρ 0.66), W least (0.28).** The offset of the C0/C1 blend carries across c1 classes; the weight between the two models depends more on c1.
- **Unlike S0 (§0e.2), M0 profits from a prior across cells.** S0's 1,785 knots each see plenty of events, so coupling them only adds bias. M0's cells are 146× as many and sparse.
- **Grouping by c2's case bits pays less.** The four members are rarely all active, and 'E' and 'e' differ as much as they share.

### 0g.4 Switches added in 2g

| macro / knob | default | meaning |
|---|---|---|
| MRF | 1 | M0 row filter: rows over c1>>6 (1), over c2 bits 5..6 (2) |
| M0_MRRW, M0_MRRB, M0_MRRG (IDX) | 72, 168, 136 | ρ (/256) for W, b, γ |

## 0f. Round 2f — full refit (default before 2g)

Default from 2f to 2g. Same code as 2e (§0e); only constants changed. The live knobs of C0, C1, S0 and M0 were refitted with optv over three passes.

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2e |
|---|---:|---:|---:|---:|---:|---:|
| 2e default | 275,496 | 258,745 | 535,947 | 1,070,188 | −1.35% | — |
| pass 1 | 275,430 | 258,436 | 535,573 | 1,069,439 | −1.42% | −749 |
| pass 2 | 275,343 | 258,339 | 535,367 | 1,069,049 | −1.46% | −1,139 |
| **pass 3: default** | **275,340** | **258,284** | **535,275** | **1,068,899** | **−1.47%** | **−1,289 (−0.12%)** |

- **Holdout.** The tuning corpus is book1+wcc386, and book1wcc is their concatenation, so the table above has no holdout. Three files outside the corpus serve as one: Python 3.12's `pydoc_data/topics.py` (805 KB of text), and the x86-64 ELF binaries `bash` 5.2.21 (1.4 MB) and `make` 4.3 (260 KB) from Ubuntu 24.04. Every pass gains on them as well, −1,520 (−0.18%) in all, a larger share than on the corpus.
- **Checks.** Round trip OK on all three files, and the tuning and shipping builds give identical streams.
- **Cost.** Speed is unchanged from 2e (book1wcc 5.4–5.7 s for both).

Holdout sizes:

| build | topics.py | bash | make | sum | Δ vs 2e |
|---|---:|---:|---:|---:|---:|
| 2d | 168,177 | 574,076 | 104,574 | 846,827 | +267 |
| 2e | 168,073 | 573,961 | 104,526 | 846,560 | — |
| pass 1 | 168,039 | 573,238 | 104,422 | 845,699 | −861 |
| pass 2 | 167,888 | 573,137 | 104,385 | 845,410 | −1,150 |
| pass 3 | 167,849 | 572,851 | 104,340 | 845,040 | −1,520 |

### 0f.1 Method

**Live knobs.** Each of the 291 Number knobs of C0, C1, S0 and M0 was moved once to ×1.5 and once to ×⅔, and wcc386 was compressed after each move. 144 knobs never changed the output, and they keep their values:
- the Newton updaters that the Kalman filters replaced (C1's mw and K, S0's K, M0's old updater);
- the filter constants of bundles without a filter;
- boxes that never bind.

Of the 147 live knobs, five are left out: S0's NB and UPD (structure), RKL (it diverges), RKR (0) and RKQ (already at its floor).

**Passes.** Each pass is one optv pass (OPT_MINREL 1/16) on book1+wcc386. Groups of knobs ran in parallel from the same state, and their results were then combined.

| pass | knobs | OPT_SCAN | tuning pair | groups' gains added up | combined |
|---|---|---:|---:|---:|---:|
| 1 | 142 (C0, C1, S0, M0 as groups) | 1 | 534,241 → 533,866 | −380 (C0 −27, C1 −133, S0 −218, M0 −2) | −375 |
| 2 | 131 (M0 dropped; four groups) | 0 | 533,866 → 533,682 | −204 | −184 |
| 3 | 131, after widening 11 knobs | 1 | 533,682 → 533,624 | −96 | −58 |

The gains add up in passes 1 and 2, less so in pass 3. A fourth pass would bring roughly −60 more.

**Widened knobs.** Eleven knobs got one more bit before pass 3; their values did not change:
- M1_u and M1_v in C0, C1 and S0. At 18 bits the momentum 1 − M1/2²³ could not go below 0.969.
- wr1b in C0, C1 and S0.
- C0 G4_v and S0 AGAu.

Five of them sat at the top of their range after pass 2: S0 M1_u, C1 M1_v, C0 wr1b, C0 G4_v and S0 AGAu. Two then moved past the old limit: S0 M1_u (262,143 → 327,678, momentum 0.961) and S0 AGAu (16.0 → 17.0).

### 0f.2 Filter constants after the refit

| constant | 2e | 2f |
|---|---:|---:|
| S0 row filter P0 for ln K | 0.019 | 0.042 |
| S0 row filter κ | 3.28 | 2.04 |
| C1 P0 for mw, ln K | 3.75, 0.021 | 1.23, 0.050 |
| C1 q for ln K | 4.7e-5 | 5.3e-5 |
| C1 κ | 3.4 | 3.8 |
| C1 E2E, E2Euv | 0.93, 0.79 | 0.98, 0.84 |

With the counters refitted around it, the row filter settles at a wider prior and a gain closer to the Bayes value.

## 0e. Round 2e — S0 rows: Kalman filter (default before 2f)

Default from 2e to 2f; its constants were refitted in 2f (§0f). The ln K of an S0 row's knots are learned by one Kalman filter per row, with a covariance over all the row's knots. Everything else is as in 2d (§0d).

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2d |
|---|---:|---:|---:|---:|---:|---:|
| 2d default | 275,565 | 258,895 | 536,149 | 1,070,609 | −1.32% | — |
| control: the old S0 K updater refitted | 275,518 | 258,872 | 536,123 | 1,070,513 | −1.32% | −96 |
| **S0 ln K on the row filter: default** | **275,496** | **258,745** | **535,947** | **1,070,188** | **−1.35%** | **−421 (−0.04%)** |

- **Control.** The control refits the Newton K updater that the filter replaces: 12 knobs (NWk, RKinc, kStep, kMin, kMax, M1_k, M2_k, G2_k, G3_k, G4_k, AGAk, K), with the same optv budget (2 passes, OPT_SCAN 2). It gets −96, so the filter's own share is −325.
- **Checks.** Round trip OK on all three files, and the tuning and shipping builds give identical streams. `-DRKF=0` with the 2d constants gives 1,070,609.
- **Cost.**
  - Time: book1wcc takes 5.1–5.3 s instead of 4.5–4.9 s (about +7%). Per coded bit that is one rank-1 update of a 7×7 P, mirrored from its upper triangle.
  - Memory: +1 MB, 255 rows × 4 KB (P is sized for the 16-knot bound).

### 0e.1 The filter

An S0 row is NB = 7 knots over st(p_in). The output interpolates the two bracketing knots j and j+1:
- z = (1−wt)·z_j + wt·z_{j+1};
- z_i = K_i·st(p_mix,i).

The state is θ = (ln K_0 … ln K_6) of the row, with covariance P (7×7). J = dz/dθ has two nonzero entries: (1−wt)·z_j and wt·z_{j+1}.

Per coded bit, with e the final error (S0 is the last stage) and h = pf(1−pf):

1. P += q·ρ^|i−k|, with the diagonal capped at P0. Both steps are skipped when q is 0.
2. With s = JᵀPJ and g = PJ: θ += κ·e·g / (1 + h·s), over every knot of the row, clamped to the ln K box.
3. P −= h·g·gᵀ / (1 + h·s).

The prior is P0·ρ^|i−k|. The cells' own K Newton steps are off for S0. Their mw, u and v keep their Newton steps.

Two knots that share an observation end up negatively correlated in P. Each event then splits its evidence between j and j+1 by their uncertainty, not by the interpolation shares alone. The cross terms also carry it along the row.

Fitted constants:

| quantity | value |
|---|---|
| P0 for ln K (RK0) | 0.0192 (σ 0.14) |
| q (RKQ) | 9.3e-10, the knob's floor (0: +10) |
| ρ (RKR) | 0 (8/256: −6) |
| κ (RKS) | 3.28 |
| S0 kMax (box top of K) | −12.5% (12270 → 10736) |
| S0 E2E (now used by mw only) | 1.18 → 0.74 |

### 0e.2 Screens

Δ is on all three files against 1,070,609. The unfitted constants were P0 0.008, q 2.0e-8, κ 5.0.

| filter state | ρ | Δ |
|---|---:|---:|
| ln K | 0.5 | −40 |
| ln K | 0 | −187 |
| ln K | 0.9 | +303 |
| mw logit | 0.5 | +907 |
| mw logit | 0 | +1,030 |
| ln K and mw (14×14 P; 9.8–11.8 s) | 0.5 / 0 | +977 / +977 |

Fitting went in two steps, both on book1+wcc386 (2d: 534,460):
1. P0, q and κ: 534,288, which is 1,070,302 on all three files (−307).
2. Then P0, κ, S0 K, E2E, kMin and kMax: 534,241, which is 1,070,188 on all three files (−421).

Exponential forgetting (RKL: P /= 1 − RKL/2²⁰ per event), on top of step 1:
- RKL 16: +42.
- RKL 64: +120,247.
- RKL 256: +358,608.

The filter diverges with forgetting. P stays at the cap, so the steps stay prior-sized, and dz/d ln K = z grows with K.

### 0e.3 Reading

- **The gain comes from the joint update of the two bracketing knots, not from smoothness.** A smoothness prior (ρ > 0) only hurts. Every knot of a node's row sees plenty of events, so coupling the knots adds bias and no information.
- **S0's K is close to stationary.** q goes to its floor, so P shrinks as 1/n, like recursive least squares. The counters needed process noise or κ instead (§0d.3). κ = 3.3 still scales the steps above the Bayes gain.
- **mw stays on its Newton step.** Moving it into the filter loses, as with the counters (§0d.2).

### 0e.4 Switches added in 2e

| macro / knob | default | meaning |
|---|---|---|
| RKF | 1 | S0 row filter: ln K (1), mw logit (2) |
| S0_RK0, S0_RKQ (IDX) | see 0.1 | P0 (/65536) and q (/2³⁰) for ln K |
| S0_RM0, S0_RMQ (IDX) | 1.75, 4.0e-7 | P0 and q for the mw logit (RKF 2) |
| S0_RKR (IDX) | 0 | ρ (/256) of the prior and the process noise |
| S0_RKS (IDX) | 3.28 | κ (/256) |
| S0_RKL (IDX) | 0 | forgetting of P (/2²⁰) |

## 0d. Round 2d — counters: Kalman filter (default before 2e)

Default from 2d to 2e. C1's mw and ln K are learned by a per-cell 2×2 Kalman filter; everything else is as in 2c (§0c). The C0 and S0 counters stay on their Newton updaters, because the filter lost there.

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2c |
|---|---:|---:|---:|---:|---:|---:|
| 2c default | 275,578 | 258,949 | 536,325 | 1,070,852 | −1.29% | — |
| **C1 mw, ln K on the filter: default** | **275,565** | **258,895** | **536,149** | **1,070,609** | **−1.32%** | **−243 (−0.02%)** |

- **Control.** The 2c updater with C1_E2E at the filter's fitted value (0.93 instead of 1.0) gives 1,070,947 (+95). So the −243 comes from the filter, not from the E2E change.
- **Checks.** Round trip OK on all three files, and the tuning and shipping builds give identical streams. `-DCEKF=0` with the 2c constants gives 1,070,852.
- **Cost.** Speed is unchanged (book1wcc 4.6–4.9 s each way). Memory is unchanged: P sits in slots the Newton step no longer uses, and the cell stays 96 B.

### 0d.1 The filter

Each cell holds θ = (u, v, x, y):
- u, v: the rotated log decay rates;
- x: the mw logit;
- y: ln K.

The Jacobian J = dz/dθ:
- u, v: through the RTRL traces (the same g_u, g_v the Newton step uses);
- x: K·st′(p_mix)·(mwP0 − q0)·span·σ(1−σ);
- y: z.

Per event of weight g:

1. P += g·diag(q), with the diagonal capped at P0.
2. θ += κ·g·P·∇ / (1 + g·h·JᵀPJ). ∇ is the descent gradient with each axis's own E2E blend (E2Euv for u, v; E2E for x, y), and h = pK(1−pK).
3. P −= g·h·P·J·JᵀP / (1 + g·h·JᵀPJ). The boxes clamp, then DIAMP runs as before.

Where P is stored:
- Full filter (10 floats): in the second-order traces rt.ww and the D, R of u, v and mw.
- mw/K-only filter (3 floats): in the D, R of mw and the D of K, while u and v keep their Newton step and traces.

Switches: `CEKF` is the bundle mask (C0 1, C1 2, S0 4) and `CEKFP` the parameter mask (u,v 1; mw 2; K 4). The defaults are CEKF 2, CEKFP 6.

Fitted constants for the C1 default:

| quantity | value |
|---|---|
| P0 for mw, ln K | 3.75, 0.021 |
| q for mw, ln K | 4.0e-7, 4.7e-5 |
| κ (gain scale) | 3.4 |
| E2E | 0.93 |

### 0d.2 Per bundle

Each filter was fitted with optv on its constants plus that bundle's E2E/E2Euv (2–3 passes, OPT_SCAN 2–3). Δ is on book1+wcc386 against 534,527:

| bundle | filter on (u, v, mw, ln K) | filter on (mw, ln K) |
|---|---:|---:|
| C0 | +575 | +166 |
| C1 | −18 | −67 (all three files: −243) |
| S0 | +245 | +292 |

**Before fitting** (all three files, vs 1,070,852):
- Hand-set constants: C0 +4,775 (+1,655 at best after a scale/gain scan), C1 +3,065, S0 +9,371.
- Unfitted C0 parameter subsets: u,v +1,122; mw +365; K +614; mw+K +782.

**Options on the partly fitted filter** (vs that filter, S0 and C1):
- Exponential forgetting of P (CEFG, 1e-4 and 1e-3): +17…+421.
- Empirical Fisher h = e_o² (CEKH): −3…+54.

### 0d.3 Reading

- **The counters' Newton updaters were not leaning on one crutch the filter could replace,** unlike the mixer's boxes. They have momentum, a curvature EMA of about 5,000 events, hybrid curvature, a young-cell schedule with step multipliers up to 17×, a ray trust region and DIAMP.
- **The filter's 1/n schedule is wrong for the counters.** The fitted gain scale κ is 3–5 in every bundle (mixer: 2.1), and process noise does not replace it. Counter parameters keep tracking non-stationary statistics.
- **For u and v, J is a recurrent sensitivity.** It measures how the current counts depend on the whole decay history. Treating each event as an independent observation overstates the information, and P shrinks too fast.
- **C1 is the one bundle where the filter pays,** and only for mw and ln K, where J is exact. C1 has 65k cells with many events each.

### 0d.4 Switches added in 2d

| macro / knob | default | meaning |
|---|---|---|
| CEKF | 2 | counter Kalman filter, bundle mask: C0 1, C1 2, S0 4 |
| CEKFP | 6 | parameters in the filter: u,v 1; mw 2; K 4 |
| CEKFX | 0 | covariance in its own 40 B (screening only; for C0 it needs `-mcmodel=medium` and +670 MB) |
| CEFG, CEKH | 0 | forgetting of P; empirical Fisher |
| CDIAG | off | counter statistics: J² and step size by cell age |
| EP0U EP0V EP0M EP0K, EQU EQV EQM EQK, EKSC (IDX, every counter bundle) | see 0.1 | P0 (/65536), q (/2³⁰), κ (/256) |

C0 and S0 hold the filter constants of their full-filter runs. The E2E/E2Euv values of those runs are not imported, since the Newton step uses them.

## 0c. Round 2c — mixer: Kalman-filter updater (default before 2d)

Default build in 2c. Model, inputs, contexts and coder are unchanged from 2b. The change is how each mixer cell `M0[c2, c1>>6, node]` learns its weight logit W, bias b and log gain γ.

| build | book1 | wcc386 | book1wcc | sum | Δ vs 068 | Δ vs 2b |
|---|---:|---:|---:|---:|---:|---:|
| 2b default | 276,150 | 261,894 | 539,608 | 1,077,652 | −0.67% | — |
| EKF, hand-set constants | 275,998 | 259,713 | 537,143 | 1,072,854 | −1.11% | −4,798 |
| + M0 refit (3 passes), S0 refit (1 pass) | 275,726 | 258,950 | 536,419 | 1,071,095 | −1.27% | −6,557 |
| **+ C0 C1 S0 refit pass: default** | **275,578** | **258,949** | **536,325** | **1,070,852** | **−1.29%** | **−6,800 (−0.63%)** |

- Per file vs 2b: book1 −0.21%, wcc386 −1.12%, book1wcc −0.61%.
- The EKF gain is not a refit effect. 2b's M0 had already been through two full refits, and the EKF with hand-set constants is already −4,798.
- The last refit pass gained −243 (C0 −80, C1 −48, S0 −35 on book1+wcc386; M0 −4 was left out).
- Round trip OK on all three files. The tuning and shipping builds give identical streams. `-DEKF=0 -DECM=0` with the 2b constants reproduces 1,077,652.
- Speed: no measurable change. book1wcc compresses in 4.75–6.0 s on both builds and decompresses in 4.5–5.6 s; run-to-run noise on this machine is about ±10%. Peak memory goes from 1,546 to 1,552 MB.

### 0c.1 The change

**2b.** W, b and γ are each a ParamUpdater, a diagonal Newton step NW·D/(R+inc):
- D is a gradient momentum over about 32 events; R is a curvature EMA over about 900 to 6,300 events.
- The step is clipped, with the young-cell schedule A1.
- The boxes (±1.02 for W, ±1.71 for b, ±0.25 for γ) act as regularisers, and BPRI adds an L2 pull on b.

**2c (`-DEKF`, default).** Each cell holds θ = (W, b, γ) and a 3×3 covariance P (6 floats). With J = dz/dθ = (G·(s1−s2)·w(1−w), 1, G·zw), every event does:

1. P += diag(q_W, q_b, q_γ), with the diagonal capped at the prior P0.
2. h = (1−λ)·p(1−p) + λ·p_f(1−p_f)·(dz_f/dz)², with λ = M0_E2E. This is the Fisher information of the blended E2E objective in the cell's logit (ECM).
3. θ += κ·P·J·e / (1 + h·JᵀPJ), where e is the same E2E-blended descent error as in 2b.
4. P −= h·P·J·JᵀP / (1 + h·JᵀPJ).
5. Pseudo-observations b = 0 and γ = 0 (scalar Kalman updates at a fixed precision per event) replace BPRI.
6. The boxes stay as a clamp. The refit widened them to ±2.69 (W), ±3.42 (b) and ±1.14 (γ).

This is online Bayesian logistic regression (an extended Kalman filter) in the existing parametrisation:
- The learning rate falls as 1/n per cell, down to a random-walk floor.
- The curvature is a full 3×3 matrix.
- There is no momentum, no step clip and no age schedule.

Fitted constants (IDX M0):

| quantity | value |
|---|---|
| P0 for W, b, γ | 0.30, 0.31, 0.077 |
| q for W, b, γ | 3.8e-7, ≈0, 3.4e-7 |
| κ (gain scale) | 2.125 |
| pseudo-observation precision, b and γ | 0.041, 0.073 |
| E2E | 0.715 |
| W0 | 0.37 |

### 0c.2 Ablations

Each row knocks one piece out of the build before the last refit pass (1,071,095).

| knock-out | Δ |
|---|---:|
| κ = 1 (exact Bayesian gain) | +2,466 |
| 2b boxes (±1.02, ±1.71, ±0.25) | +1,027 |
| no b = 0 pseudo-observation | +553 |
| diagonal P (`-DEKD`) | +441 |
| no γ = 0 pseudo-observation | +284 |
| h = own p(1−p) only (ECM off) | +193 |
| no process noise | +125 |

### 0c.3 Measured and dropped (code kept, off)

On the 2b updater, Δ vs 1,077,652 (noise floor about ±80):

| switch | what | Δ |
|---|---|---:|
| E2EW E2EB E2EG | separate E2E for W, b, γ (0.5–1.0) | +11…+256 |
| ECM 1 / 2 on ParamUpdaters | E2E-consistent Gauss-Newton curvature: R shift / replacement | −74…+534 |
| MIXL MLA | blend of log-linear and linear pooling, α 0.05–0.5 | −52…+537 |
| MGT MGS MGB | input-confidence gate W + v·MGS·(\|s1\|−\|s2\|) | −9…+302 |
| BXM BXK BXY BXT | box widened or narrowed with cell age | −77…+111 |
| M0_Wclip ×1.5–2 / M0_GBOX ×1.5–2 | wider boxes | −36…−27 / +308…+909 |

On the EKF, Δ vs 1,072,854 (hand-set):

| switch | what | Δ |
|---|---|---:|
| EKL | free weights z = a1·s1 + a2·s2 + b in place of (W, γ) | +7,110…+14,343 |
| EKM | Bayesian moderation z/√(1 + c·JᵀPJ), c = 0.1 and π/8 | +90 / +453 |
| EFG | exponential forgetting of P, 3e-4–3e-3 | +128…+1,002 |
| EKH | tempered likelihood 0.25–0.7 | +26…+642 |
| EKWP | W → W0 pseudo-observation, 0.01 | +815 |
| MIXL 0.1 | pool blend | +8 |

Diagnostic (`-DMDIAG`, 2b):
- The gain sat at its upper box for 28% (book1) and 27% (wcc386) of events.
- W sat at a box for 22% (book1) and 11% (wcc386) of events.
- Widening the 2b gain box lost, and widening it only for old cells was flat.

### 0c.4 Reading

- 2b's boxes were doing the regularisation its updater lacked: they capped young cells' overshoot. The Kalman covariance does that per cell and per direction:
  - a young cell's P is the prior;
  - an old cell's P is 1/(n × information), so its step shrinks as 1/n;
  - a direction with no information keeps its uncertainty (for W, that is s1 ≈ s2, where J_W ≈ 0).
- So the refit widened the boxes 2.0–4.5×, and putting the 2b boxes back costs 1 kB. This corrects 2b's reading (§0b.3) that the boxes cannot be replaced: a prior toward the seed could not replace them, but the covariance can.
- κ ≈ 2 > 1: the posterior shrinks faster than the data allow. κ doubles every step at every age. Process noise does not do the same job: q ×4 or ×¼ moves at most 16 B. A plausible reading is that the cell's target moves with the counters it mixes, which also adapt, and a random walk on θ models that poorly.
- The full covariance is worth 441 B. Most of the gain comes from the per-cell 1/n schedule from the prior P0.
- The parametrisation matters. The same filter on free weights (a1, a2, b) loses 7 kB. (W, γ) separates the blend ratio from the scale, and the two inputs are strongly correlated.
- Next candidates for the same treatment: the S0 cells, whose interpolated pair is 2 parameters per row, and the counters' K and mw.

### 0c.5 Switches added in 2c

These are in coder0.cpp; with a switch off, the stream is identical to 2b's.

| macro / knob | default | meaning |
|---|---|---|
| EKF | 1 | Kalman updater for Mix2 (plain path); the ParamUpdaters keep only val |
| ECM ECP ECL | 1, 7, −1 | h = Fisher information of the blended objective; with EKF 0, an R shift on W 1, b 2, γ 4 |
| EKD EKM EFG EKH | 0, 0, 0, 1 | diagonal P, moderation, forgetting, tempered likelihood |
| EKL ELA ELQ ALO AHI | 0 | free-weight parametrisation |
| E2EW E2EB E2EG | −1 | per-parameter E2E (−1 = M0_E2E) |
| MIXL MLA, MGT MGS MGB | 0 | pool blend; confidence gate |
| BXM BXK BXY BXT | 0 | age-scheduled boxes |
| MDIAG | off | print mixer cell statistics |
| M0 E0W E0B E0G, EQW EQB EQG, EKS, EKBP EKWP EKGP (IDX) | see 0c.1 | P0 (/1024, γ /4096), q (/2³⁰), κ (/256), pseudo-observation precisions (/4096); also in the B0/B1 clones |

With EKF on, M0's W/b/γ ParamUpdater knobs (M1*…NAG*), AGAw, AGAb, AGB and BPRI are not read. `-DEKF=0 -DECM=0` with the 2b IDX (commit 8fe6ec1) plus the EKF knob lines gives 1,077,652.

## 0b. Round 2b — components only (default before 2c)

Default build in 2b. No tiers, no shared cells, no new context. All changes are inside `Counter`, `Mix2`, `SSE` and `ParamUpdater`. A and B (§1–§7) add tiers, which counts as a model change; they are at commit 7e81239.

| build | book1 | wcc386 | book1wcc | sum | Δ |
|---|---:|---:|---:|---:|---:|
| baseline (068) | 276,878 | 264,911 | 543,080 | 1,084,869 | — |
| + sse_single, mixer log gain, S0 NB 9 → 7, S0_E2E 1 → 0.95 | 276,646 | 263,558 | 541,556 | 1,081,760 | −0.29% |
| + mixer-bias prior, SSEJ (optimizer round) | 276,616 | 263,059 | 541,015 | 1,080,690 | −0.39% |
| + refit of the b updater (10 knobs) | 276,590 | 263,016 | 540,985 | 1,080,591 | −0.39% |
| + refit of C0 C1 S0 M0, pass 1 (247 knobs) | 276,352 | 262,206 | 540,057 | 1,078,615 | −0.58% |
| **+ refit pass 2 (two of four knob groups kept): default** | **276,150** | **261,894** | **539,608** | **1,077,652** | **−0.67%** |

- Per file: book1 −0.26%, wcc386 −1.14%, book1wcc −0.64%.
- Speed and memory are those of 068: book1wcc compresses in 4.6–4.8 s (068: 4.7–4.8 s) and decompresses in 4.8–4.9 s (068: 4.7 s), at ~1.7 GB.
- Round trip verified on all three files (decoded md5 = original). The tuning build and the shipping build give byte-identical streams (book1, wcc386).
- Of the −0.67%, the component changes give −0.39% and the refit −0.27% (−2,939 B). The four parallel optv groups of pass 2 each gained, but merged together they lost (+306); groups 2 and 3 alone gave −963, so only they were kept.

### 0b.1 What each change is

| change | component | what it does | Δ alone on 068 |
|---|---|---|---:|
| sse_single | SSE update | the end-to-end error of a bracketing cell is scaled once by its interpolation weight, not twice | −438 |
| MIXG | Mix2 | per-cell log gain γ on the blend: `z = e^γ·(w·s1 + (1−w)·s2) + b`, \|γ\| ≤ 0.3, own Newton updater | −523 |
| S0_E2E 0.95, S0_NB 7 | S0 constants | | −83, −707 |
| all four | | | −3,109 |
| **BPRI** | Mix2 b updater | L2 pull toward 0, `D += λ·b`, `R += λ` per event, λ = 90/1024; box 0.59 → 1.95 | −898 (with box 400/256) |
| **SSEJ** | SSE update | the cells' own error is the interpolated output's, not the cell's own prediction | −85 |
| BPRI + SSEJ | | | −1,070 |

- The prior's gain survives a refit of the b updater: the same 10 knobs, refit with and without it, give 539,606 against 540,120 on book1+wcc386 (−514).
- With the pull, b no longer converges to a calibration constant. It becomes a leaky integral of the recent error: its fixed point is mean error / λ. The hard box can then widen; widening it without the pull loses (068 tuning: +0.85% at 2.0).

### 0b.2 Optimizer changes measured and dropped

Δ against 1,081,760 (second row of the table). Noise: six builds with negligible perturbations (λ = 1e-7, etc.) gave −17…+35. Treat |Δ| < ~80 as zero.

| change | Δ |
|---|---:|
| anti-windup (D scaled by 0 when the box clamp binds): ln K / mw / u,v at own boxes / u,v at the DIAMP clamp | +23 / +4 / +103 / +103 |
| anti-windup, mixer: W / b / γ / all; b on top of the b prior | +6 / −188 / +290 / −218; +3 |
| R from the descent gradient (gd², i.e. the E2E-blended error) instead of the own error: ln K / mw / u,v / mixer | +1,616 / +280 / +1,601 / +82 |
| L2 prior toward the seed: ln K / mw / u / v (C0, C1) | +54…+57 / +660…+2,754 / +278…+1,764 / +101…+348 |
| L2 prior: mixer W toward W0 / γ toward 0 / S0 K, mw, v | +536…+3,352 / −45…−93 / −21…+1,919 |
| initial curvature R0 > 0: ln K / mw / W / b | +24…+102 / +667 / +188 / +155 |
| exact u/v Hessian (doc §4.9): GN part (dz0±dz1)² and z01 from the first-order traces / + cross trace m (2 floats per cell) | +583 / +663 |
| the same with G2_u reopened to 1.0 (control: reopened alone +2,010) | +2,820 |
| R role split (doc §5): weight λ_v of v's clipped residual 0.5 / 2 / 4 | +228 / +385 / +1,175 |
| SSE fractional event: curvature weighted g² instead of g | +169 |
| per-event gradient clip at k × RMS, u/v, k = 2 / 3 / 5 | +9,917 / +7,795 / +5,592 |
| per-parameter step multipliers (delta-bar-delta), mixer W / b / both | +87 / +732 / +555 |
| iterate averaging (predict from an EMA of the parameter), mixer W / b | +241…+292 / +1,417…+1,882 |
| joint (W, b) Newton step with a cross-curvature EMA, as UV2X2 does for u/v | +767…+3,332 |
| soft box for b (pull only beyond the old box) instead of the pull toward 0 | −487…+1,442 |
| second, leaky bias beside b (two time scales) | +331…+2,404 |
| own error of C0 / C1 / both taken from the mixer output (joint loss) | +393 / +177 / +749 |
| NW ×0.7 / ×1.25 (C0 K, mw, u, v; M0 W, b) | −33…+298 |

Value of per-cell adaptation (that parameter's NW set to 0, all else as is):

| frozen | C0 ln K | C0 mw | C0 u | C0 v | C0 u+v | C1 ln K | S0 ln K | M0 b |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Δ | +347 | +3,024 | +4,486 | +2,460 | +9,303 | +692 | +1,220 | +5,531 |

### 0b.3 Reading

- The ParamUpdater curvature estimator is a hybrid, as the doc says (§5): own-error empirical Fisher for rates and b, exact Hessian for K, mw and W, a clipped residual for v. On these files it is a local optimum. Every principled replacement tried here loses: exact u/v Hessian, E2E-consistent Fisher, role-split λ, g² weighting, joint (W, b) solve.
- Step size is flat. NW ±30% moves at most 0.03%, and per-file optima barely differ. So online adaptation of step sizes (delta-bar-delta, global or per cell) has nothing to gain.
- Everything that adds freedom or lengthens steps loses: wider boxes, exact Hessians (smaller R), dual biases, reopened clips. The only gain is shrinkage of the mixer bias. The boxes work as the regulariser; a prior toward the seed does not replace them.
- C0's K adaptation is worth only 347 B: K sits at kMax most of the time. The rates (u, v: 9.3 KB), the mixer bias (5.5 KB) and mw (3.0 KB) carry the adaptation.

### 0b.4 Switches added in 2b

All are off by default except SSEJ, and off reproduces the previous stream bit for bit. The 068 stream is reproduced with `-DMIXG=0 -DSSE_SINGLE=0 -DSSEJ=0`, the 068 IDX values and M0_BPRI = 0. That was checked before the refits.

| macro / knob | default | meaning |
|---|---|---|
| SSEJ | 1 | SSE cells: own error = the interpolated output's |
| M0_BPRI (IDX) | 90 | L2 pull of the mixer bias toward 0, /1024 per event |
| AWK AWM AWUV AWDI AWMIX, AWF | 0, 0.0 | anti-windup by parameter (bundle masks C0 1, C1 2, S0 4) |
| RGK RGM RGUV RGMIX | 0 | R's Fisher part from the descent gradient |
| PRB PRK PRM PRU PRV, PRW PRBB PRG | 0 | L2 priors toward the seed (counters, mixer) |
| R0MASK R0K R0M, R0W R0BB | 0 | initial curvature sums |
| UVHX UVHB | 0 | exact u/v Hessian (2: with the cross trace) |
| LVB LVL | 0, 1.0 | weight of v's clipped curvature residual |
| SQW, GCLB GCLU GCLV | 0 | g² curvature weight; gradient clip at k × RMS |
| SMD SMB SML SMDN | 0 | mixer step multipliers (delta-bar-delta) |
| PAV PAVA | 0 | mixer iterate averaging |
| MX2 XWB XHB XMB MXDET | 0 | joint (W, b) Newton step |
| SBL SBW, B2T B2L B2N, CJ | 0 | soft box for b; second leaky bias; joint own error for C0/C1 |
| GTIER NXT CALIB MIXSH MIXSH_B MIXAGE CSH | 0 | the A tiers (constants: commit 7e81239) |

## 1. Round 2 result: tiers (A, B; commit 7e81239)

| build | book1 | wcc386 | book1wcc | sum | Δ | c / d time, book1wcc |
|---|---:|---:|---:|---:|---:|---:|
| baseline (068 as delivered) | 276,878 | 264,911 | 543,080 | 1,084,869 | — | 4.6–5.1 s / 4.7–5.0 s |
| **A**, structure only, constants untouched | 276,540 | 259,384 | 537,300 | 1,073,224 | −1.07% | |
| **A**, two optv.pl refit passes (round-2 default) | 276,138 | 258,365 | 535,703 | 1,070,206 | **−1.35%** | 11.0 s / 10.3–10.6 s |
| **B** = A + byte-context SSE tiers, T1/B1 refit (option) | 275,790 | 251,415 | 528,229 | 1,055,434 | −2.71% | 18.6–20.4 s / 18.9–19.2 s |

- **A** adds no context to any component. It pools what a component already sees, or exposes a cell's own state.
- **B** gives the SSE stage the top bits of c2/c1 as extra pooled tiers. The doc labels that a model change (§3.6), so it is an option, not the default.
- Per file, A: book1 −0.27%, wcc386 −2.47%, book1wcc −1.36%. B: −0.39%, −5.09%, −2.73%.
- Round trip verified for A and B on all three files (decoded md5 = original). The tuning build (`gc.sh tune`) and the shipping build give byte-identical streams for both (book1, wcc386).
- Cost: A is about 2.2× slower than the baseline, B about 4×; both directions alike. Memory per process: baseline and A ~1.7 GB, B ~2.4 GB. Times are wall clock, one process alone on a shared 4-core VM; repeated runs of the same binary vary by up to 30%, so per-item timing is not resolvable here. The extra SSE tiers (two counter cells each per bit) are most of the cost.

## 2. Doc items on the real files

Single change against the baseline, constants untouched.

| item (doc §) | doc Δ (stand-in data) | here |
|---|---:|---:|
| glob50, global SSE tier, fixed ½ (3.1) | −0.94% | −0.53% |
| globmix, learned per node (3.1) | −1.00% | −0.58% |
| glob25 / glob75 | −0.76% / −0.74% | −0.23% / −0.39% |
| nb7 (3.2) | −0.09% | −0.07% |
| surp1_c0, surprise retention A=1 (4.1) | −0.22% | **+0.15%** |
| surp05_c0 | −0.14% | +0.05% |
| s0e2e95 (3.8) | −0.02% | −0.01% |
| mixsh_cxt, W node tier (6.1) | −0.11% | −0.05% (−0.05% with b) |
| sse_single (3.4) | −0.07% | −0.04% |
| missbound, all tables (4.2) | −0.04% | **+0.08%** (C0 +0.04, C1 +0.03, S0 +0.02) |
| calib_det / one / age / agedet (4.3) | −0.66 / −0.60 / −0.48 / −0.48% | −0.15 / −0.08 / −0.11 / −0.09% |
| sse_avg50 / sse_fmix (3.5) | −0.44% / −0.51% | −0.36% / −0.45% |
| glob50 + mixsh_b + sse_single + nb7 + s0e2e95 | | −0.72% |
| … + calib_det | | −0.74% |
| … + sse_fmix instead | | −0.64% (fmix fights the global tier) |

- The doc's direction holds for the pooling items, at about half the size.
- **Surprise-scaled retention loses in every form**, for C0, C1 and S0: A∈{0.5,1,2}, hit count only (+0.01%), miss count only (+0.14%), surprisal (+0.30%), p_o² (+0.11%).
- **missbound loses** in every table.

## 3. New findings

### 3.1 Tiers train on the full error, not their blend share
- The doc's glob scheme gives each tier its share `w_k·e_f`, the exact joint gradient.
- Giving each tier the full `e_f` (each tier trains as if it were the final prediction) is better by 0.18% at four tiers.
- Knob `B0_FULL` interpolates between the two. The refit moved it to 144/256.

### 3.2 Richer contexts help as tiers, not as a split (doc §3.6, "untested")
Same stack as the last rows of §2 (glob50 replaced by the tiers below).

| SSE tiers beside S0[node] | fixed blend | learned, share | learned, full error |
|---|---:|---:|---:|
| + global | −0.74% | | −0.71% |
| + global + (c2>>6, c1>>6, node) | −1.46% | −1.51% | −1.59% |
| + global + (c2>>6,c1>>6,node) + (c2>>4,c1>>4,node) | −1.59% | −1.77% | −1.95% |
| … + (c2>>2, c1>>2, node) | | | −2.08% |
| … + (c1, node) instead | | −1.71% | −2.00% |
| + global + (c1, node) | −0.54% | | |
| + bit-depth tier | +0.05% | | −0.05% |

- An order-1 (c1, node) tier hurts with a fixed or share-trained blend and helps a little (−0.06%) only with full-error training; the (c2>>2, c1>>2) tier is better in the same slot.

The byte-context tiers are track B (§6). Almost all of their gain is on wcc386.

### 3.3 Mixer: per-cell log gain — −0.14%
- `z = exp(γ)·(w·s1 + (1−w)·s2) + b`, γ per M0 cell, |γ| ≤ 0.3, Newton updater of its own (Config_G).
- Box 0.15: −0.12%. 0.3: −0.14%. 0.5: −0.08%. 0.7: +0.06%. 1.0: +0.40%.
- The box is the regulariser; step size and Newton constants move it by at most 0.02%.
- The same gain in the node tier: 0.

### 3.4 Mixer: second additive tier — −0.03%
W and b get a second additive tier at (c2>>6, c1>>6, node), a subset of M0's own context. Other contexts:
- (c1>>6, node): +0.03%
- (c2>>6, node): −0.02%
- global: +0.05%
- C0 age bucket, alone or × node or × det (MIXAGE 1–3): +0.01…+0.02%

### 3.5 C0: additive shared tier of ln K and the mw logit — −0.03%
- Per (c1, node), both parts trained on the same gradient, boxes ±1 (ln K) and ±2 (mw logit).
- The same tier per node: +0.01…+0.02%, worse than no tier.
- u/v in the same tier: 0.
- The doc's copy-in/out sharing lost +1.38%; the additive hybrid wins, which fits finding 1 of the doc.

### 3.6 Knots per tier
- With pooled tiers around it, S0 wants fewer knots: NB 3 / 4 / **5** / 7 / 9 = −0.95 / −0.94 / **−1.04** / −1.00 / −0.95% (on A).
- G0 9 ≈ 13 > 16.
- T0 (depth) 13 > 9.
- The refit moved G0 from 13 to 11.

### 3.7 Measured and dropped
- Additive pseudo-counts in q0, `(n0+a)/(n+2a)`: +0.04…+0.40% in C0, ±0…+0.18% in C1/S0.
- C1 output curve (det rows): +0.03% on A.
- Unit or clamped slope in the E2E chain: 0.
- Blend cell per node: +0.05%, per depth: +0.005%, against one global blend cell (A). B wants per node: −0.04%.

## 4. A — what the round-2 default build was

```
z0'  = Q0[det0](z0)                         C0 output curve, det0 = C0 cell coded one symbol only
W    = W_cell + W_node + W_mid               mid = (c2>>6, c1>>6, node); same for b
z_m  = exp(γ_cell)·(w·z0' + (1−w)·z1) + b    w = sq(W)
z_k  = SSE_k(z_m)    k ∈ {S0[node], G0, T0[depth]}
z    = MixN_B0(z_0, z_1, z_2)               one blend cell, softmax weights
C0:  ln K = cell + sh(c1,node), mw_x = cell + sh(c1,node)
```

Ablation on A before refit (Δ when the item is removed; sum 1,073,495):

| removed | Δ |
|---|---:|
| mixer node tier (MIXSH) | +3,121 |
| mixer log gain (MIXG) | +2,168 |
| global SSE tier (GTIER) | +1,609 |
| C0 output curve (CALIB) | +1,074 |
| depth tier (NXT) | +592 |
| C0 shared K/mw tier (CSH) | +475 |
| sse_single | +292 |
| S0_E2E 0.95 → 1 | +285 |
| (second mixer tier, added after: −271) | |

## 5. Refit

- optv.pl, steps from ¼ to 1/16 of each value, one pass, on book1 + wcc386 (opt.lst).
- Pass 1: S0, G0, T0, Q0, B0, M0 (361 knobs) → −2,559 on the sum.
- Pass 2: M0, C0, C1 (174 knobs) → −459.
- book1wcc is not in opt.lst as a file; it improved by more than the tuned pair (−1,597 vs −1,421).
- Largest moves:
  - M0 Wclip 1.02 → 0.58 and Bclip 0.59 → 0.30. W and b are now sums of three tiers, so each part's box narrows.
  - M0 NWw ×0.25.
  - M0 W0 0.41 → 0.10.
  - G0 LIM, B0 FULL 256 → 144.

## 6. B

Tiers on top of A, keyed by the top bits of c2 and c1 and the node: (c2>>6, c1>>6), (c2>>4, c1>>4), (c2>>2, c1>>2). Each is an SSE row of `T1` cells (NB 6 after refit, one constants bundle for all three), blended with S0, G0, T0 by `B1` (a copy of B0, so the default stream never depends on T1/B1).

| B variant (constants of A, T1 = clone of S0) | sum | Δ |
|---|---:|---:|
| 3 tiers, one blend cell | 1,059,548 | −2.33% |
| 3 tiers, blend cell per node | 1,059,149 | −2.37% |
| 2 tiers (c2>>6,c1>>6), (c2>>4,c1>>4), per node | 1,060,080 | −2.28% |
| 3 tiers per node, T1 + B1 refit (97 knobs, one optv pass) | **1,055,434** | **−2.71%** |

- The refit ran as four parallel optv.pl runs over disjoint knob groups (24 each), merged. The four gains add to −2,262 on book1+wcc386; the merged result gives −1,820 on the pair and −1,895 on book1wcc.
- The refit set B1_FULL to 1 (clamped): with six tiers every tier trains on the full final error, against 0.56 in A.
- Largest T1 moves: initial cell mass T0 31.7 → 2.0, LIM 7.1 → 9.8, NB 7 → 6, wr to its pattern maximum.
- B gains almost entirely on wcc386 (−5.1%); book1 −0.4%.
- Not done: a second refit pass for B, and C0/C1/M0 refit under B (their constants are A's).

## 7. Code

- New: IDX bundles `G0`, `Q0`, `T0`, `T1` (cloned from S0), `B0`, `B1` (cloned from M0). Each is tuned on its own.
- Round-2 default build = A (commit 7e81239; since 2b the tier switches default to 0, §0b.4). Switches, all with 0 = the previous stream where an item is off:

| macro | default | meaning |
|---|---|---|
| GTIER | 1 | global SSE tier G0 |
| NXT / XTSPEC | 1 / {{0,0,2}} | T0 tiers; {c2 bits, c1 bits, node: 0 none, 1 node, 2 depth} |
| NYT / YTSPEC | 0 | T1 byte-context tiers (B: 3, {{2,2,1},{4,4,1},{6,6,1}}) |
| TMC | 0 | blend context: 0 one cell, 1 node, 2 depth |
| CALIB | 2 | C0 output curve rows: 1 one, 2 det, 3 age, 4 age×det |
| MIXSH, MIXSH_B | 1, 1 | mixer node tier for W, b |
| MIXAGE | 6 | second mixer tier: 6 = (c2>>6, c1>>6, node); 1–3 age variants |
| MIXG | 1 | mixer log gain: 1 cell, 2 node tier |
| CSH, CSHC | 3, 1 | C0 shared tier: 1 K, 2 mw, 4 u/v; context 0 node, 1 (c1,node) |
| SSE_SINGLE | 1 | one interpolation factor on the SSE cells' E2E error |
| MISSB, SURPF, SLOPE, CALIB1 | 0 | measured and off |

- Knobs added and frozen ('!') at 0: SURPA, SURPB, PC0, PC1 in every counter bundle.
- B build: `CXXEXTRA='-DNYT=3 -DYTSPEC={{2,2,1},{4,4,1},{6,6,1}} -DTMC=1' ./gc.sh`.
- Memory per process: A ~1.7 GB (as before, C0 dominates); B ~2.4 GB.
