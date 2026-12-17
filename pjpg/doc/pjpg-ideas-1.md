# Ideas from PJA and paq8px's JpegModel for pjpg

Sources: the PJA model notes (`YadeWira/PJA` @ `7699959`, stream v7) and the paq8px JpegModel notes (`hxim/paq8px` @ `397df34`, v218). Each idea was checked against pjpg at `fe290a29` (archive version 65): `jmodel.inc`, `famvars.inc` and `IDX/l3v`, `IDX/l3`. pjpg's own measurements against paq8px come from `COMPARE.md`, and its record of what was already tried from `PLAN.md` §16. Ideas pjpg already has, or has tried and rejected, are listed separately in §H, so the main list holds only what is new or a real variant.

## Where the bits are

According to `COMPARE.md`, paq8px is the only tool that beats pjpg, and only on baseline images at high quality (q90–95, 4:4:4 or gray, smooth content under fine noise). Over 82 baseline files, pjpg's luma AC is 1.5 % larger than paq8px's: 5,689,540 against 5,605,353 bytes, the difference being 84,187. Its DC and chroma leads make up for this overall.

Measured from the luma side:
- **Edges.** pjpg's edges (counts and values) take 2,472,364 bytes. paq8px's symbols ending on an edge coefficient take 2,393,171.
- **Interior.** pjpg's 7×7 interior (count and values) takes 3,217,175 bytes. paq8px's interior symbols take 3,088,616.
- paq8px's EOBs (123,565 bytes) cannot be split between the two. Counted with the interior, nearly all of the gap is in the edges. Counted with the edges, it is in the interior.

On retina_m4, one of the files paq8px wins, pjpg's per-slot costs over all planes are:

| Part | Slot | Bytes |
|---|---|---|
| Edges | exponents | 10,620 |
| | signs | 8,447 |
| | mantissas | 5,726 |
| | zero flags | 5,196 |
| Counts | edge counts | 14,334 |
| | 7×7 count | 8,060 |
| Interior | zero flags | 7,648 |
| | signs | 4,912 |
| | exponents | 4,189 |
| | mantissas | 1,541 |

The edges (values and counts) are 63 % of that file's AC bits, and the 7×7 count another 11 %. The bits go on *where* the small values are (0, ±1) and on edge signs. The ideas are ranked by how directly they target those.

**Room in the model.**
- A value family's mixers take 24 inputs, and 20 are used (16 counter tables, the distance or sign counter, a bias, `pin`, `pin2`; `JV_NIN = 24`). Up to four more counter tables fit without widening the AVX2 path.
- The stock count families (`nz`, `ne`) are at their maximum of 10 counters, so a new context there must join an existing index or replace a weak one. In `ne`, index `e` is just `act`, and `m` is one row.
- Every new variable needs:
  - an `H_*_VARS` entry in `famvars.inc` and its computation in `code_block()`;
  - an `.idx` factor started at the identity pattern, for `IDX/ftune.py` to prune;
  - an archive version bump;
  - a new trained start (`./mk.sh prior`), because it changes what the mixers' inputs mean.

---

## Summary

| # | Idea | Source | Targets | Priority |
|---|---|---|---|---|
| 1 | Edge counts: nonzeros on the adjacent interior row or column | PJA `ecX` (`r1`) | edge counts (largest item on retina_m4) | high |
| 2 | Edge counts: the side neighbour's count on the same edge; Cb's for Cr; luma's at chroma resolution | PJA `ec2`, `cntY`, `cntP` | edge counts | high |
| 3 | Interior zero flags: this position's rank among the remaining positions by predicted magnitude, against `left` | paq8px `runPred`, the converse of pjpg's tested count idea | interior zero flags, the sparse/noisy case | high |
| 4 | Edge signs: per-block memory of whether the predictions' signs held | PJA `agr` | edge signs | high |
| 5 | Edge 1 values and fit see edge 0's coefficient at the same frequency | new: pjpg's order makes it free | edge 1 exponents and zero flags | high |
| 6 | Previous value on the same edge | PJA `prevB` | edge exponents and zero flags | medium |
| 7 | Rescaled in-block neighbours, plus the second-order ones `(u−2, v)`, `(u, v−2)` | paq8px `lcp` | interior zero flags and exponents | medium |
| 8 | Nonzeros already coded in this block's row `v` and column `u` | PJA `rcN`, `ccN` | interior exponents and zero flags | medium |
| 9 | Density `left/rem` as a variable and a mixer selector | PJA `ratio` | interior zero flags | medium |
| 10 | North-only and west-only boundary projections as contexts | paq8px `advPred[0]`, `[2]` | interior values | medium |
| 11 | Mixer selectors by density, by the decision's distance class, by sampling | paq8px outer mixer sets (+0.94 % in its ablation) | all values | medium |
| 12 | Block orientation × the position's side of the diagonal | paq8px `texRatio`, in the coefficient domain | interior zero flags | medium |
| 13 | A neighbour block's distance to its next nonzero at or after this position | paq8px `cbN`/`cbW` tokens | interior zero flags | low |
| 14 | Learnt-scale continuity predictions in the edge blend | PJA's 5/8 factor | edge values | low |
| 15 | Per-slot mixer learning rates | PJA (lr 4 zero flags, 10 edge exponents) | all values | low |
| 16 | A "deterministic" input from count-based statistics | paq8px stationary maps (+0.24 % in its ablation) | all values | low |
| 17 | "Surprise so far" (block error ratio) as a context | paq8px APM `miss` history | all values | low |
| 18 | Sampling class (gray, 4:4:4, 4:2:2, 4:2:0) in chroma contexts | paq8px `HVss` | chroma | low |
| 19 | DC: trimmed mean of the boundary estimates | PJA §8.1 | DC | low |
| 20 | DC: neighbours' DCs against the prediction; other component's DC residual | PJA `gl`/`ga`, `dX`/`dS` | DC | low |
| 21 | Lossless: T.87's 365 quantized-gradient contexts, sign-folded | PJA §10 | lossless residuals | low |

---

## A. Edge counts (14,334 bytes on retina_m4, the largest single item)

### 1. Adjacent interior row or column count

- **Source.** PJA's edge-count input `ecX`, with `r1` = interior nonzeros on the row or column next to the edge.
- **pjpg now.** `ne` reads:
  - `nz` (the whole 7×7 count) and `nzt` (edge 0's count);
  - `nbc` (the across neighbour's count on this edge) and `hn`;
  - `npred`, `spred` (the blend's strength) and `act`.

  Nothing there counts the interior next to the edge.
- **Proposal.** `r1` = nonzeros among `cur(i, 1)`, i = 1..7, for edge 0 (the interior row `v = 1`), and among `cur(1, i)` for edge 1. It ranges 0..7 and is known when the counts are coded. Possibly also `r2` (row or column 2), or `r1` weighted by `|value|`.
- **Why.** An edge's energy continues into the first interior row or column. `npred` reaches it only through the continuity predictions, which need the across neighbour. `r1` exists in the top row and left column too, where `hn = 0`.
- **Where.** Join `ne`'s index `e` (now only `act`) or `d`, as `edge × r1 × nz`.

### 2. More neighbours' counts on the same edge

- **Source.** PJA's `ec2` (the same edge's count in the block *along* the edge) and `ecX` with `cntY`, `cntP` for chroma.
- **pjpg now.** `nbc` is the across neighbour's count only. For edge 0 that is A's count; L's edge-0 count (L's first row) is unused. For chroma, `ne` has version 51's luma `act` at chroma resolution, but neither Cb's count on this edge (for Cr) nor a luma count. Note that `nz` already uses Cb's `nz77` for Cr.
- **Proposal.**
  - `sbc` = the side neighbour's count on this edge (L for edge 0, A for edge 1). Both counts are in the neighbours' coefficients already.
  - Chroma: `xcc` = Cb's count on this edge for Cr, or #{luma coefficients on this edge at chroma resolution ≥ 1 chroma step} (`j_l32(lc) ≥ 32`), as `nz`'s version-51 `lnz` does for the 7×7.
- **Where.** Index `w` (now `nbc` alone) → `nbc × sbc`. For chroma, a variable that is 0 for luma, after the `l`/`x` convention.

---

## B. Interior zero flags (the "where are the ±1s" problem)

### 3. Rank among the remaining positions against `left`

- **Source.** paq8px's `runPred`: the zigzag distance to the next coefficient that the neighbours predict clearly larger than the current one, which tells its model where the next nonzero lies. The second hypothesis in `COMPARE.md` went the other way, telling the *count* about the positions' chances (`PLAN.md` §16: −0.013 %, not taken). This idea tells the *positions* about the count.
- **pjpg now.**
  - The `nz` count already runs all 49 interior fits at block start, with the block's own source zeroed, to make `npr` and `spr`. The 49 predictions `pr[j]` are then thrown away.
  - A position's zero flag knows `left`, `j`, `nzd`, `run` and its own `pls`, but not how its prediction ranks against the positions still to come.
- **Proposal.** Keep `pr[49]` from the count's loop.
  - At position `j`, let `rk` = #{j' > j : pr[j'] > pr[j]} (ties by zigzag order).
  - Variable `rkl = clip(rk − left + 1, −4, 4)`. When `rk < left`, this position is among the `left` strongest predicted still to come.
  - A mass form for comparison: `shr = mb(left · pr[j] · 16 / Σ_{j' ≥ j} max(pr[j'], 1))`.
  - And paq8px's own form: `nxt` = zigzag distance to the next `j'` with `pr[j'] ≥ max(pr[j], 8) + 4`, capped at 15.
- **Why.** `left` says how many nonzeros remain, and the fit says this position's magnitude, but no variable says whether *this* is one of the likely ones. That is the decision paq8px wins through run-length prediction, and the case `COMPARE.md` names: noisy luma, values 0 and ±1.
- **Cost.** One sort of 49 values per block, then O(1) per position with a precomputed rank, adjusted as positions are passed.
- **Where.** A table `j × rkl × left`, one of the four spare inputs, and `rkl` as a mixer selector.

### 9. Density `left/rem`

- **Source.** PJA's `ratio = ⌊16·rem/left⌋` (PJA's `rem` is pjpg's `left` and its `left` pjpg's `rem`), used in its exponent mixer's selector `(step, kb, ratio/2)`.
- **pjpg now.** `j` and `left` appear jointly in seven of the sixteen tables (`x0`, `x1`, `x4`, `x7`, `x12`, `x14`, `x15`), so the density is reachable, but only with coarse buckets of each. It is never in a mixer selector: `m2` is `left × wavg`, not the density.
- **Proposal.** `dens = min(16·left/rem, 16)`, paired with `pls` or `wavg` in one table, and as `m2`'s selector in place of `left` (or a fifth mixer by `dens × slot`).

### 7. Rescaled and second-order in-block neighbours

- **Source.** paq8px's `lcp`: neighbours `(u−1, v)`, `(u, v−1)`, `(u−2, v)`, `(u, v−2)`, `(u−1, v−1)`, each requantized to the *target's* step and log-coded. Its stationary maps on pairs of them are among its "strong" contexts.
- **pjpg now.**
  - `c1`, `c8`, `c9`, `s1`, `s8`, `s9` and `cc` are the *raw* quantized values of `(u−1, v)`, `(u, v−1)` and `(u−1, v−1)`. A lower frequency's step is smaller, so they overstate in this position's units, by an amount that changes with every quantization table and image.
  - `(u−2, v)` and `(u, v−2)` are not used. The fit has them linearly, but no context does.
- **Proposal.**
  - Rescale: `c1' = round(cur(u−1, v)·q(u−1, v)/q(u, v))`, likewise the others, keeping the existing bucketing.
  - Add `c2 = mb(abs(cur(u−2, v))')` and `c16 = mb(abs(cur(u, v−2))')` (natural index `n − 2` and `n − 16`), defined for u ≥ 3 and v ≥ 3 respectively.
  - (paq8px's `(0, v)` and `(u, 0)` are the edges, not yet coded in pjpg's order. `COMPARE.md` hypothesis 5 rejected changing the order.)

### 8. Row and column counts so far

- **Source.** PJA's `xRow[kb][rcN][ccN]`: interior nonzeros already coded in this block on row `u` and on column `v`, each clipped to 3.
- **pjpg now.** Only the immediate neighbours (`c1`, `c8`), the total coded (`nzd`) and the run since the last nonzero.
- **Proposal.** `rcn`, `ccn` = nonzeros already coded at `(u', v)` and at `(u, v')`, each 0..3. They are cheap to keep in two 8-entry arrays per block.

### 12. Orientation

- **Source.** paq8px's `texRatio` (horizontal against vertical pixel gradients). Its own ablation found pixel features worth little (+0.04 %), so this takes the idea in the coefficient domain instead.
- **pjpg now.** No variable says whether the neighbourhood's detail is horizontal or vertical. A position `(u, v)` with u > v carries horizontal detail.
- **Proposal.**
  - Measure the energy in the upper triangle (u > v) against the lower (v > u), over A's and L's coefficients plus this block's interior coded so far.
  - Bucket the dominance into 3–5 classes, signed by which side of the diagonal the current position is on: `ori ∈ {against, neutral, with}` × strength.
  - Pair it with `j` and `left`.

### 13. Neighbour's distance to its next nonzero

- **Source.** paq8px's `cbN`/`cbW` tokens. For a zero, the high nibble holds the distance to the neighbour block's next nonzero in zigzag order.
- **pjpg now.** `lta`/`ltl` count A's and L's nonzeros at zigzag ≥ k. Tuning dropped both from `ac`, and only `ah` keeps them.
- **Proposal.** `nda`, `ndl` = the zigzag distance from k to A's and L's next nonzero at ≥ k (0 if nonzero at k, 15 if none), from the stored `mask` by `ctz(mask >> k)`. Low priority, given that `lta`/`ltl` were pruned.

---

## C. Edge values (exponents 10,620, signs 8,447, zero flags 5,196 bytes on retina_m4)

### 4. Sign agreement memory

- **Source.** PJA's `agr`: per edge, whether the last signed prediction agreed with the coded sign (0 none yet, 1 agreed, 2 disagreed), in its edge sign context `eSgn[ep][agr][sg][s1][s2][…]`.
- **pjpg now.** A value's sign is predicted from `pls`: the counter `G[db(pls)][close]`, the parametric masses at ±m, and the 16 tables. Nothing tells it whether `pls`'s sign has been right on this block's earlier coefficients. `j_loc_scale()` tracks magnitude errors (`bsa`/`bsx`), not signs.
- **Proposal.**
  - Per block, `sgh` = the last two outcomes of (sign(value) == sign(pls)), over values whose `pls` was at least ½ step, on both edges in coding order (and optionally the interior's last ones). Make it a field of the `G` index: `G[db(spred8)][close][sgh]`.
  - Store per block the counts of agreements and disagreements, so a block can start from A's and L's record. A sign flip in a neighbour's coefficients is a mispredicted edge the next block may share.
- **Why.** Edge signs cost 0.86 bit each in PJA and are pjpg's second-largest edge item. Continuity predictions fail in clusters: a texture or an edge in the wrong place flips several signs at once.

### 5. Edge 1 sees edge 0

- **Source.** New, prompted by PJA interleaving its edges `(0,1), (1,0), (0,2), …` so that each edge coefficient sees the other edge's coefficient one frequency down. pjpg codes all of edge 0 first, so edge 1 can see *all* of it.
- **pjpg now.**
  - Edge 1's values use `act` (which includes edge 0's magnitudes) and edge 0's count (`nzt`), but not edge 0's coefficient at the same frequency.
  - The edge-1 fit's inputs are L's row `i`, A's column 0, this block's interior row `i`, AL, AR, chroma, kept, and the constant. Edge 0 of this block is not among them.
- **Proposal.**
  - For edge 1, coefficient `i`: `tr = cur(i, 0)`, the transposed partner, as an `ed` variable (`s8` and `mb`, 0 on edge 0).
  - Add `cur(i, 0)` as an input of the edge-1 fits (`j_edge_feats`, which would need `T`'s source 4 to be set for edge-0 values: `j_ls_set()` is not called on edges now).
- **Why.** `F(i, 0)` and `F(0, i)` are the block's first-order horizontal and vertical detail at the same frequency. Diagonal structure couples them, and their magnitudes correlate.

### 6. Previous value on the same edge

- **Source.** PJA's `prevB` (bit length of the previous coefficient on the same edge), in `eexpo3[pbq][prevB]`.
- **pjpg now.** `ed` has `inner` (the adjacent interior coefficient), `vn` (across), `act` and `left`, but no predecessor on the edge.
- **Proposal.** `pe = mb(abs(cur at i − 1 on this edge))`, 15 (none) at i = 1, and `spe = s8()` of it. Pair it with `pbl` (PJA pairs it with its prediction) and `ei`.

### 14. Learnt-scale continuity predictions

- **Source.** PJA measured its continuity prediction overshooting: correlation 0.75, best linear factor 0.61–0.65. It buckets `5/8·pred`.
- **pjpg now.** `p1` and `p2` enter the blend unscaled. An overshooting member gets a large error and little weight. The fit `pls` spans them linearly (its inputs include A's column and this block's interior column), so the *best* linear use is reachable, but only through one of seven members.
- **Proposal.**
  - Per (class, edge, i), keep a running slope `α = Σ v·p2 / Σ p2²` (a 1-input fit), and add `α·p2` (and `α'·p1`) as blend members with their own errors.
  - Cheap. Its value depends on whether `pls` already wins the blend where `p2` overshoots.

---

## D. Interior predictions

### 10. North-only and west-only projections as contexts

- **Source.** paq8px's `advPred[0..2]`: the coefficient's boundary-continuity projection from the west only, from both, and from the north only. Its contexts and stationary maps use them separately and in pairs (`A[0]/16 × A[2]/16`). `extrapolateDct` adds the unexplained residual of the *higher* columns or rows.
- **pjpg now.** The interior fit's inputs contain everything the projections are linear in (A's column `u`, L's row `v`, the block's own column and row), so `pls` subsumes their mean. But only `pls` (and `sa`, `sl`: the neighbours' raw values at `n`) reaches the contexts. Disagreement between the north and the west, the sign of an edge in the image, is not visible. `extrapolateDct`'s other columns (A's columns i > u) are in neither the fit nor the contexts.
- **Proposal.**
  - `pn8`, `pw8` = the north-only and west-only projections for `(u, v)`, in 1/8 steps. They are as in `j_edge_pred()`'s `p2` (half-pixel extrapolated), applied to column `u` of A against this block's coded column `u`, and to row `v` of L.
  - Contexts `pb(pn8) × pb(pw8)`, or `pb(pls) × db(pn8 − pw8)`.
  - Optionally A's `Σ_{i>u}` column residuals as two fit inputs.

---

## E. Mixing structure (general; from paq8px's ablations)

paq8px's ablation in `COMPARE.md` found:
- no single context matters;
- collapsing its 13 outer mixer weight sets to one costs +0.94 %;
- zeroing its stationary maps costs +0.24 %;
- zeroing its APM refinements costs +0.46 %.

pjpg already tested APM refinements as inputs (+0.019 %), a novelty-selected mixer (+0.01 %), counter-confidence scaling (worse) and rates by row (no gain; §H). The variants below have not been tried.

### 11. More, or different, mixer selectors

- **pjpg now.** Four first-layer mixers per family:
  - `ac`: `m0 = cls`, `m1 = j`, `m2 = left × wavg`;
  - `ed`: `m0` = one row, `m1 = ei × cls`, `m2 = pbl`;
  - `dc`: `m0`, `m1` = one row, `m2 = spread`;
  - in each, `W3` by `pin`'s 16 classes.

  Each mixer is also split by slot.
- **Proposal.** Selectors that paq8px finds strong and pjpg lacks:
  - the decision's distance class `db(d)` (paq8px's `catCtx`: whether the prediction reaches this size category; `W3`'s `pin` is related but folds the scale in);
  - density (#9) or `rkl` (#3) for `ac`;
  - `edge × i` or `pbl × conf` for `ed` (`ed`'s `m0` and `dc`'s `m0`/`m1` are single rows, so free to repurpose).

  Swapping the single-row selectors costs no time. A fifth mixer costs about 1/4 more mixing.

### 15. Per-slot learning rates

- **Source.** PJA tuned lr 4 for zero flags, 10 for edge exponents and 6 elsewhere.
- **pjpg now.** One rate (`lr`, `lrp`) per family for all 16 slots, plus a boost over the first 4000 blocks.
- **Proposal.** IDX Numbers `lrz`, `lre`, `lrm`, `lrs` (zero, exponent, mantissa, sign) for `ac`, `ed` and `dc`, tuned by `ftune.py`. It changes no context, so the cost is the retraining.

### 16. A deterministic input

- **Source.** paq8px's stationary maps give the mixer, besides `stretch(p)`, the same value again *only when the context has been deterministic* (n0 + n1 ≥ 2 and one count 0), and 0 otherwise.
- **pjpg now.** `jv_cnt` holds a probability and a count (to `lim`), with no record of whether every outcome so far was the same.
- **Proposal.** Spend a bit of the 10-bit count (a "never contradicted" flag, capping the count at 511) for the four or so strongest tables. Feed `stretch(p)` again through the spare lanes when the flag is set and the count ≥ 2. This differs from the counter-confidence test, which *scaled* inputs by count.

### 17. Surprise as context

- **Source.** paq8px's APMs are keyed by `miss` (whether the last four predictions rounded the wrong way).
- **pjpg now.** The block's error ratio `bsa/bsx` (version 41) only scales the parametric width. In the tuned `ac`, the fit's error class `lsc` is in no table (pruned from `x2`, `x4`, `x15`).
- **Proposal.** `sur = clip(round(4·log2(bsa/bsx)), −4, 4)` as a variable for one table and/or the `a0` APM. A block whose values have missed so far is noisier than its neighbours suggested.

### 18. Sampling class in chroma contexts

- **Source.** paq8px's `HVss` (4:2:0 / 4:4:4 or gray / other) scales its context divisors.
- **pjpg now.** Chroma contexts know `cls` only. A 4:2:0 chroma block covers 16×16 pixels and a 4:4:4 one 8×8. Their AC statistics differ, and the chroma-from-luma relation differs with them.
- **Proposal.** `sub = (sx, sy)` class 0..3 in `m0` (`cls × sub`) of `ac`, `ed` and `dc`. `COMPARE.md`'s losses are concentrated in 4:4:4 and gray.

---

## F. DC (low priority: pjpg's DC is 25 % smaller than paq8px's)

### 19. Trimmed mean of the boundary estimates

- **Source.** PJA averages the middle 10 of its 16 per-pixel boundary estimates (the middle 6 of 8). That is robust like a median but uses more of the estimates.
- **pjpg now.** The means (predictions 0 to 3), the medians of the 16 plain and gradient estimates (predictions 6 and 7, version 51) and their interquartile range.
- **Proposal.** `dp[8]`, `dp[9]` = trimmed means (drop 3 at each end of 16, 1 of 8) of the plain and gradient estimates, as blend members and DC fit inputs. The sort is already done for the medians.

### 20. DC sign and residual contexts

- **Source.** PJA's DC sign is keyed by `gl`, `ga`: which side of the prediction L's and A's DCs fall on. Its DC contexts also take `dX`, `dS`: the other component's DC residual size and sign at this block (Cb's for Cr, the luma's for chroma).
- **pjpg now.** `d4` is the MED of the neighbours' DCs against `pred_dc`, not L's and A's separately. Chroma's DC contexts have `xlact` but no residual of the co-located luma or Cb DC; version 51 puts their DC *differences* into the fit only.
- **Proposal.**
  - `gla = 3·S3(DC_L − pred_dc) + S3(DC_A − pred_dc)`.
  - `xdr` = `mb(abs(dcres))` and sign of Cb's block (for Cr) or of the co-located luma blocks' mean (chroma).
  - Both in `dc` tables, `gla` for the sign.

---

## G. Lossless images

### 21. T.87 gradient contexts

- **Source.** PJA's lossless model uses JPEG-LS's context `(Q(d − b)·9 + Q(b − c))·9 + Q(c − a)`: 365 classes with the sign folded into the residual.
- **pjpg now.** `ls` has activity (`act`), direction (`gdir`), the residuals around (`ctxr`, `sra`, `srl`, `aal`) and five predictions against the blend. Bias correction uses an 8-bit texture pattern. There is no quantized-gradient triple, and the residual's sign is not folded by context.
- **Proposal.** `qg` = the 365-class index (with T.87's thresholds scaled to `lsh`) as a variable, hashed into one table. Possibly code `r·sgn(qg)` so that the sign statistics merge. pjpg's lossless model is already far beyond PJA's, so this is a small refinement.

---

## H. Already in pjpg, or tried

| Idea in the sources | pjpg |
|---|---|
| Lakhani boundary continuity for the edges (PJA §6, paq8px `advPred`) | `p1` (plain) and `p2` (half-pixel), blended with five more by their errors; the edge fit |
| Mantissa bits steered by where the prediction falls (PJA `c5`, paq8px `predBits`) | the distance counter `Z[z][db(abs(pred8) − threshold)][slot]` on every decision |
| Chroma signs from the co-located luma and Cb signs (PJA's largest late gain) | the signed `xpx`, `xpc`, `xpr`; the fit with `lc` and `cc` as inputs; `G[db(pls)]` |
| DC from per-pixel boundary estimates, robust statistics | means, medians, IQR spread, a 16-input fit, `j_blend4` |
| Previous component's same coefficient (paq8px `PC`, PJA `cl`/`cc`) | `pc8`, `pr8`, version 51's `l32` |
| Block activity (paq8px `sSum`), run since the last nonzero (PJA `gap`) | `act`, `aa`, `al`; `run` |
| AL and AR counts for the 7×7 count (PJA `c4`) | `nal`, `nar` |
| Implied zero flags at `rem == left` | both edges and the interior |
| Absolute-position map for Motion JPEG (paq8px `MJPEGMap`) | kept frames with motion, tone curves and resampling |
| The count told the values' distribution (`COMPARE.md` hypothesis 1) | tried: −0.013 %, not taken |
| APM refinements as mixer inputs (paq8px Δ-inputs) | tried: +0.019 %, not taken |
| Counter confidence: unseen contexts weighted 0, once-seen half (paq8px) | tried as count-scaled inputs: worse |
| "Cold count" / novelty mixer selector (paq8px set 10) | tried: +0.01 %, not repeated |
| Mixer rates falling with a row's updates (paq8px) | tried, by row: within ±0.01 %, not taken |
| A second interior fit at another forgetting rate | tried: −0.02 %, not worth the time |
| The edges coded before the interior, as paq8px's zigzag order has them (`lcp[5]`, `lcp[6]`) | rejected: it would cost the continuity predictions |
| Column (raster position) contexts, pixel-domain features | paq8px's own ablation: +0.02 % and +0.04 %: not worth it |
| Bands with fresh models (PJA) | a parallelism trade that costs compression |
