# coder0 r2 — component ideas measured on book1 / wcc386 / book1wcc

Model kept: `S0[node]( M0[c2, c1>>6, node]( C0[c2,c1,node], C1[c1,node] ) )`, same range coder.
Source: `coder0_component_improvements_r2.md` (the "doc"), 068-SSE_mix.
All sizes in bytes. Δ is against the baseline sum. Build: gc.sh (gcc 13.3, `-ffp-contract=off`, LTO, haswell).

## 1. Result

| build | book1 | wcc386 | book1wcc | sum | Δ | c / d time, book1wcc |
|---|---:|---:|---:|---:|---:|---:|
| baseline (068 as delivered) | 276,878 | 264,911 | 543,080 | 1,084,869 | — | 4.6–5.1 s / 4.7–5.0 s |
| **A**, structure only, constants untouched | 276,540 | 259,384 | 537,300 | 1,073,224 | −1.07% | |
| **A**, two optv.pl refit passes (default build) | 276,138 | 258,365 | 535,703 | 1,070,206 | **−1.35%** | 11.0 s / 10.3–10.6 s |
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

## 4. A — what the default build is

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
- Default build = A. Switches, all with 0 = the previous stream where an item is off:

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
