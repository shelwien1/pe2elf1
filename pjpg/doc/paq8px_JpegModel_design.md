# paq8px JpegModel: model design

Source: `hxim/paq8px` master @ `397df34` (2026-12-16, `PROGVERSION "218"`), `src/model/JpegModel.cpp` (1797 lines) and `JpegModel.hpp`. Line numbers below refer to that commit.

Scope: the JPEG-specific modelling. Not covered: the arithmetic coder, and the internals of the general components (Mixer, StateMap, APM, the NormalModel and MatchModel that share the outer mixer). Those are described only as far as they define what JpegModel feeds into them.

Key functions:

| function | line | role |
|---|---|---|
| `decodeBlockPixels` | 217 | Q14 integer IDCT of a full or partial block → pixel features |
| `extrapolateDct` | 300 | `advPred[3]` / `alAdv[3]` extrapolation |
| `inBlockNeighbours` | 324 | `lcp[]` / `alLcp[]` |
| `alignPredictors` | 354 | re-targets the predictions to the nonzero coefficient after a zero run |
| `updatePredictions` | 388 | all per-coefficient predictions, run once per completed symbol |
| `computeHVss` | 581 | subsampling class |
| `update` | 627 | parser, shadow Huffman decoder, per-bit keys |
| `mix` | 1292 | contexts, maps, inner mixer, APM network, outer mixer contexts |

---

## 0. Notation

| symbol | meaning |
|---|---|
| `zz` | zigzag index of the coefficient the decoder is at, `mcuPos & 63` |
| `u, v` (`zu, zv`) | horizontal / vertical frequency of `zz` (`zzu[]`, `zzv[]`); `zPos[u+8v]` is the inverse |
| `blk` | block index inside the MCU, `mcuPos >> 6` (0..9) |
| `comp` | **scan** component index of `blk` (`color[blk]`, 0..3) |
| `role` | SOF component index of `comp` (`scanRole[]`): 0 luma, 1 Cb, 2 Cr, 3 other |
| `isLuma` | `role == 0` |
| `Q(k)` | quantizer of the current block at zigzag `k` (`qTable[q+k] + 1`; the table stores Q−1) |
| `c(k)` | decoded quantized coefficient (`cBuf2`); DC stored absolute |
| `A[i]` | `advPred[i]`; `A¹[i]`, `A²[i]`, `A³[i]` = `advPred1/2/3[i]` |
| `R[i]` | `runPred[i]` |
| `L[i]` | `lcp[i]` |
| `PC`, `PC2`, `PRS` | `prevCoef`, `prevCoef2`, `prevCoefRs` |
| `cbN`, `cbW` | `coefficientBuffer` token at the same `zz` in the north / west block of the same component |
| `slog(x)` | `sign(x) · ilog(abs(x)+1)`, where `ilog(x) ≈ round(16·log2 x)` (table, 16 units per octave, 8-bit result) |
| `x / d` | C++ integer division, which truncates toward zero, so bucket 0 is `2d−1` wide |

---

## 1. What is modelled

The model predicts the **original Huffman-coded bits** of the scan, bit by bit. Nothing is re-encoded. A shadow Huffman decoder consumes each bit once it is known (`update()` for bit *k* first appends bit *k−1*). The decoded coefficients then serve as context for the remaining bits.

* Supported: SOF0/SOF1 Huffman DCT, 8-bit samples, ≤4 components, ≤10 blocks/MCU, DRI/RSTn. If there is no DHT (MJPEG-style), the K.3 standard tables are loaded. Nested images in APPn (thumbnails) are handled up to 3 levels (`images[3]`, `idx`).
* Not decoded: SOF2/progressive and arithmetic coding (no SOF0/1 position saved → `JASSERT(sof != 0)`), and SOF3/lossless (explicitly disabled).
* **Only the first scan.** Any marker inside the scan data other than RSTn (or stuffing) ends the image. It must be EOI, or `JASSERT` stops decoding, so later scans of a multi-scan sequential file go to the general models.
* Each bit is classified by `update()` (`JpegResult`):
  * `EntropyCoded`: `mix()` adds this model's inputs to the `mEntropyCoded` mixer.
  * `Special`: byte after `FF`, restart padding, or rest-of-byte after decoding stopped. One fixed input (§8).
  * `NoJpeg`: general models.
* **Statistics reset:** when the width in MCUs of a top-level image differs from the previous image's, the bit-history table `t`, the stationary maps `sMap` and all 15 APMs are cleared. `sm`, `smx`, `MJPEGMap` and the mixer weights survive. Consecutive same-width images (MJPEG frames) keep all statistics.

---

## 2. Geometry decomposition (built at the first data bit, L855–1041)

**MCU layout.** For each scan component *i* (SOS order), matched to SOF component *j*:

* `n = H·V` blocks (`n = 1` when `Ns == 1`, A.2.2)
* `color[blk] = i`, `qMap[blk] = Tq_j`, `hufSel[0/1][blk] = Td/Ta`
* `scanRole[i] = min(j, 3)`
* `samplingFactors[i] = HV`

`mcuSize` = 64·(number of blocks). `mcuPos = blk·64 + zz` ∈ [0, mcuSize).

**Width** in MCUs:

* interleaved: `ceil(W / (8·Hmax_scan))`
* `Ns == 1`: the component's own width in blocks, `ceil(ceil(W·Hmax_scan/Hmax_frame)/8)`

`column`, `row` index the current MCU.

**Back-references** into the coefficient ring buffers, in coefficients, per block slot `blk`:

| array | value | meaning |
|---|---|---|
| `ls[blk]` | `(blocks − i_max)·64`, where `blocks` = blocks per MCU and `i_max` = largest `i < blocks` with `color[(blk+i) % blocks] == color[blk]` (0 if none) | distance to the **previous block of the same component** (DC DPCM predecessor); one MCU (`mcuSize`) when the component has 1 block |
| `blockW[blk]` | `x == 0 ? mcuSize − 64(w−1) : 64` | west neighbour of the same component |
| `blockN[blk]` | `y == 0 ? mcuSize·width − 64·w(h−1) : 64·w` | north neighbour of the same component |

Here `(x, y)` is the block's position inside its component's `w×h` group.

**Image border:**

```
westOk  = !(column == 0 && blockW[blk] > 64·blk)     // west block lies in the previous MCU column
northOk = !(row    == 0 && blockN[blk] > 64·blk)     // north block lies in the previous MCU row
nbAvail = westOk | northOk << 1
firstCol = column == 0 && blockW[blk] > mcuPos
```

**Subsampling class** `HVss` (`computeHVss`, from SOF):

| condition | HVss |
|---|---|
| gray (`Nf ≤ 1`), or all components equal (4:4:4) | 2 |
| some component with H/2 **and** some with V/2 (4:2:0) | 4 |
| H/2 only (4:2:2) | 2 |
| anything else (incl. 4:4:0) | 1 |

`HVss` scales several context divisors (§6.1): finer buckets for 4:2:0.

---

## 3. Bit-level decomposition of the scan

### 3.1 Symbol structure

Every coefficient group is one symbol: `[Huffman code, huffSize bits][extra bits, s bits]`.

* **DC:** code → `s` = SSSS (0..11). Extra bits → difference `d`. `dc = pred[comp] += d`. `pred[]` is zeroed at RSTn.
* **AC:** code → `RS = r<<4 | s`. `r` zeros, then one coefficient from `s` extra bits.
  * `00` = EOB.
  * `F0` = ZRL: 15 zeros, then a "value" with `s = 0`, i.e. the 16th zero.
* **Extra bits:** raw field `x` (s bits). `v = x` if the top bit is 1, else `v = x − (2^s − 1)`. So the **first extra bit is the sign** (1 = positive) and the rest are magnitude bits, MSB first.

Every bit therefore falls into one of three **phases**:

| phase | bits | condition |
|---|---|---|
| 0 | Huffman code | `rs < 0` |
| 1 | sign (first extra bit) | `rs ≥ 0 && e == 0` |
| 2 | magnitude bits | `rs ≥ 0 && e ≥ 1` |

`e = huffBits − huffSize`. While the code is incomplete `huffSize = 0`, so `e` is the code depth so far; after that, `e` is the number of extra bits already coded.

### 3.2 Per-bit keys (computed in `update()`, L1214–1287)

| key | definition | notes |
|---|---|---|
| `hc` | `(huffCode·4 + isDC·2 + isLuma) \| 1 << (huffBits+2)` | full bit path of the symbol so far (**code and extra bits**), with a leading-1 length marker, plus the DC/AC and luma flags. Base of all 42 bit-history contexts (`n = 64·hc`). |
| `h` | `hc >> 2` | the same path without the flags. Base of all 86 stationary maps. |
| `symKey` | phase 0: `hc`; phases 1–2: `0x80000000 \| rs<<8 \| e<<4 \| sign<<2 \| isDC<<1 \| isLuma` | compressed symbol state: once the symbol is known, the code is replaced by `rs`, and the magnitude bits by their **count** `e`. Only the sign survives (`sign` = first extra bit, valid when `e ≥ 1`). Used by `smx`, the APMs and 2 outer mixer sets. |
| `coef` | `zz \| comp << 6` (0..255) | position + scan component |
| `alZz` | `zz + min(63−zz, r)` during the extra bits of an AC symbol, else `zz` | zigzag index of the coefficient the **current bit belongs to** |
| `posInSym` | phase 0: `min(15, huffBits)`; phase 1: 16; phase 2: `17 + min(6, e−1)` | 0..23 |
| `predCat` | `min(15, (abs(alAdv[1]) + 15) >> 4)` | ≈ `ceil(log2(abs(p)+1))`, the JPEG size category SSSS of the neighbour prediction (see §9 for its exactness) |
| `symClass`, `predBits` | §8 | exported to the SSE stage only |

### 3.3 3-bit slot grouping

Bit-history contexts, stationary maps and `MJPEGMap` are re-keyed only once every 3 bits. The 3-bit groups are **aligned to the start of each symbol**:

```
if (++hbCount > 2 || huffBits == 0) hbCount = 0;   // lookup when hbCount == 0
```

A group can straddle the code/extra-bit boundary (e.g. a 4-bit code with 3 extra bits gives groups {c0 c1 c2}, {c3 x0 x1}, {x2}).

* A `BH<9>` slot is 2 checksum bytes + 7 bit-history states for the subtree `{"", 0, 00, 01, 1, 10, 11}`. Inside a group, `cp[i] += 1 + 3·b` (2nd bit) and `cp[i] += 1 + b` (3rd bit).
* The stationary map elements use the same 7-node tree (`InputBits = 3`).

The context **values** (`A`, `L`, `PC`, …) are fixed per symbol, set when the previous symbol completed. The path part (`hc`/`h`) is re-read at each lookup.

---

## 4. Stored representations of decoded data

Two parallel ring buffers, one entry per coefficient, block-contiguous in zigzag order and in MCU order:

* `cBuf2` holds the plain value: DC **absolute**, AC quantized value.
* `coefficientBuffer` holds an 8-bit token.

Both are sized to ≥ one MCU row + 1 MCU, because `blockN` reaches back one MCU row.

**`coefficientBuffer` token:**

| entry | token | high nibble | low nibble |
|---|---|---|---|
| DC | `(dc + 1023) >> 3` | DC level /128 | DC level /8 mod 16 |
| zero inside a run of `r` (k = positions left until the nonzero, r..1) | `k << 4 \| s` | distance to the next nonzero | its size `s` |
| nonzero (`s ≥ 1`) | `s << 4 \| 0b1100 \| top2(x)` | `s` | `11` + sign bit + first magnitude bit (`s = 1`: sign, 0) |
| 16th zero of ZRL | `0x0C` | 0 | `1100` |
| first position after EOB | `0` | 0 | 0 (EOB marker) |
| later positions after EOB (index p) | `((63−p) << 4) & 0xFF` | `(63−p) mod 16` | 0 |

Bits 2–3 = `11` occur only for nonzero coefficients (and the ZRL zero), because `s ≤ 10`. `cb >> 4` therefore reads as "size of this coefficient, or distance to the next nonzero".

**Activity sums.** These are sums of `s`, i.e. extra-bit counts:

| var | definition |
|---|---|
| `sSum` | current block so far: DC `s`, plus `s` of every AC symbol |
| `sSum1` | completed luma blocks of this MCU |
| `sSum3` | last completed luma block |
| `sSum2` | `sSum1`, or at block 0 of an MCU, `sSum3` (the last luma block of the previous MCU) |

They are updated when a DC symbol completes: if the previous block was luma, `sSum1 += (sSum3 = sSum)`.

**`rs1`** is the last completed symbol. For AC it is `RS`. For DC it is `s`, in the same variable, so at a DC position `rs1` is usually the previous block's EOB (0).

---

## 5. Predictions (`updatePredictions`, run after every completed symbol, for the new `zz`)

### 5.1 Log encodings

| encoding | formula | purpose |
|---|---|---|
| `slog(x)` | `sign·ilog(abs(x)+1)` | all `advPred*`, `alAdv`, `extrapolateDct` outputs |
| `nlog(x)` | `sign·(ilog(abs(x)+1) + 17·[x≠0])` | `lcp`/`alLcp`: ±1 maps to ±33, so after `/22` it stays apart from 0 |
| `PC` | `slog(11·prev1) + (cnt1 << 20)` | ×11 adds ≈55 units, so ±1 maps to ±57. The block count rides in bit 20+ and survives the divisions. |
| `PC2` | `slog(11·prev2)` | luma reference for Cr/other |
| missing | `65535` | `lcp` outside the block. Any `/d` gives a unique large bucket. |

Appendix A lists, for every divisor, the smallest raw magnitude that leaves bucket 0.

### 5.2 Boundary extrapolation from the north and west blocks

At `zz == 0` (block start), the north block N and west block W of the **same component** (read via `blockN`, `blockW`, using the current block's quant table) are projected onto the shared edges:

```
w(f) = (f == 0) ? 185 : 16·(16+f)

sumU[u] = Σ_k (−1)^{v_k} · w(v_k) · Q(k) · c_N(k)      // one entry per horizontal frequency u = u_k
sumV[v] = Σ_k (−1)^{u_k} · w(u_k) · Q(k) · c_W(k)      // one entry per vertical frequency v = v_k
```

After every symbol, the current block's newly known coefficient is removed, **without** the sign factor:

```
sumU[u_{zz−1}] −= w(v_{zz−1}) · Q(zz−1) · c(zz−1)
sumV[v_{zz−1}] −= w(u_{zz−1}) · Q(zz−1) · c(zz−1)
```

(Zeros of a run contribute nothing, so one subtraction per symbol is exact.)

**Reading of the constants (interpretation).** Continue each DCT basis half a pixel past its block edge. At the current block's top edge (`y = −½`), `cos((2y+1)vπ/16) = 1` for every `v`. At the north block's bottom edge (`y = 7½`), it is `cos(vπ) = (−1)^v`.

Continuity of the two continuations along the shared edge, column by column in `u`, gives:

```
Σ_v C(v)·F_cur(u,v) = Σ_v C(v)·(−1)^v·F_N(u,v)
```

with `C(0) = 1/√2`, `C(v>0) = 1`.

* `185/256 ≈ 0.72 ≈ 1/√2` is the DC-row weight.
* `16(16+v)/256 = 1 + v/16` is the AC weight with an empirical tilt toward higher `v`.

`sumU[u]` is the edge mismatch for column `u` still unexplained by the current block's decoded coefficients. All of it is attributed to the coefficient being predicted, and undecoded coefficients are assumed 0. `sumV` is the same along the west edge.

**`advPred[0..2]`** for target position `zz2` (`zz2 = zz` for the prediction itself):

```
D    = Q(zz2) · 185 · (16+v) · (16+u) / 128               (integer)
p_i  = ( i·sumU[u] + (2−i)·sumV[v] ) / D                  i = 0: west only (2·sumV)
                                                          i = 1: both (sumU + sumV)
                                                          i = 2: north only (2·sumU)
if (zz2 == 0 && dcRelative)  p_i −= c(blockStart − ls[blk])   // see 5.3
advPred[i] = slog(p_i)
```

Gain relative to the true coefficient, if continuity held exactly:

* DC: exactly 1 for all three.
* North-only, `v > 0`: `22.1/(16+u)` (1.38 at `u = 0`, 0.96 at `u = 7`).
* North-only, `v = 0`: `16/(16+u)`.
* West-only: symmetric.

Every use goes through log buckets conditioned on `coef`/frequency, so these per-frequency gains are absorbed.

### 5.3 DC: prediction in the coded (difference) domain

```
mcuIndex     = column + row·width
restartAhead = blk == 0 && resetLen > 0 && mcuIndex − resetPos == resetLen   // RSTn follows, not parsed yet
noReset      = resetPos != mcuIndex && !restartAhead
dcRelative   = noReset || (ls[blk] == 64 && blk != 0)
```

* When `dcRelative`, every DC prediction (`advPred[0..3]`, `alAdv[3]`, the DC part of `PC`) has the DPCM predecessor's absolute DC subtracted, so it predicts the **coded difference**.
* In the first MCU of a restart interval, the first block of each component codes an absolute DC (`pred[]` was zeroed), and the prediction stays absolute.
* `resetLen` comes from DRI and is re-measured at every RSTn. Without DRI, the first interval is unknown (stated in the source).

### 5.4 Look-ahead: `advPred1/2/3`, `runPred`

The same formula is evaluated at `zz2 = zz + st`, for `st = 1..9` while `zz2 < 64`, for each `i ∈ {0, 1, 2}`:

* `advPred1/2/3[i]` = the values at `st = 1, 2, 3` (0 if past position 63). These are predictions for the next coefficients and inform the run length `r` of the coming RS symbol.
* `runPred[i]` = `2·st + [p > 0]` for the first `st` with `|p(st)| > |p(0)| + 2` (≈ ⅛ octave above the current prediction), provided `|p(0)| < 210`.
* `runPred[i+3]` is the same with threshold `+21` (≈ 1.3 octaves).
* 0 = no such position within 9. Range {0, 2..19}.

Meaning: the zigzag distance (and sign) of the next coefficient the neighbours expect to be clearly larger than the current one. This predicts `r`, and the sign of the coefficient after the run.

### 5.5 `extrapolateDct` → `advPred[3]`

A second extrapolation that also uses the unexplained residual of **higher** frequencies:

```
fromN = (2+u)·sumU[u] − 2·Σ_{i>u} sumU[i]
fromW = (2+v)·sumV[v] − 2·Σ_{j>v} sumV[j]
ex    = avail==3 ? fromN + fromW : avail==2 ? 2·fromN : avail==1 ? 2·fromW : 0
ex    = ex·4 / (u+v+16) / (Q(zz2)·185)
```

* DC gain is 1. The AC gain grows with frequency, roughly with `(2+u)`, `(2+v)`.
* `advPred[3] = slog(ex)` (DC-corrected as in 5.3) is computed with `avail = 3` **always**, so at the top/left border it reads whatever the ring buffer holds at the neighbour offset.
* `alAdv[3]` uses the real `nbAvail`, with 0 when no neighbour exists.

### 5.6 Border substitution, `ama`

After computing `advPred[0..2]` and `runPred[0..2]`:

```
!westOk : advPred[1] = advPred[2]; advPred[0] = 0;  runPred[1] = runPred[2]; runPred[0] = 0
!northOk: advPred[1] = advPred[0]; advPred[2] = 0;  runPred[1] = runPred[0]; runPred[2] = 0
```

`runPred[3..5]`, `advPred1/2/3` and `advPred[3]` are not substituted.

`ama` (3 bits) = mask of `advPred[i] == 0` **after** substitution: "this extrapolation is empty". `nbAvail` also enters the neighbour-based APM keys, so border predictions get their own APM entries.

### 5.7 In-block neighbours: `lcp[0..6]`, `lma`

For the target `(u, v)`. Each neighbour is dequantized, requantized to the target's step, and log-encoded:

```
L = nlog( Q(k)·c(k) / Q(zz2) )
```

| idx | neighbour | exists when |
|---|---|---|
| 0 | (u−1, v) | u ≥ 1 |
| 1 | (u, v−1) | v ≥ 1 |
| 2 | (u−2, v) | u ≥ 2 |
| 3 | (u, v−2) | v ≥ 2 |
| 4 | (u−1, v−1) | u ≥ 1 and v ≥ 1 |
| 5 | (0, v) | u ≥ 1 and v ≥ 1 |
| 6 | (u, 0) | u ≥ 1 and v ≥ 1 |

* All seven precede `(u,v)` in zigzag order.
* A neighbour at index `≥ zz` lies inside the pending zero run, so it is 0 (it is not read from the buffer).
* Missing neighbours are `65535`.
* `lma` (7 bits) = mask of the missing ones.

### 5.8 Same coefficient in other components of this MCU

Over the blocks `i < blk` already decoded in this MCU, at the same `zz`, value `ex = c_i(zz)`. For DC it is converted to the coded difference when that predecessor block was DC-relative.

| quantity | averaged over blocks with | encoding |
|---|---|---|
| `prev1` → `PC` | `color[i] == color[blk] − 1` (previous scan component: Y for Cb, Cb for Cr) | `slog(11·avg) + (cnt1 << 20)` |
| `prev2` → `PC2` | `color[blk] > 1 && color[i] == color[0]` (luma, only for Cr and later) | `slog(11·avg)` |
| `PRS` | same blocks as `prev1`: high and low nibbles of their tokens averaged **separately**, `(r̄<<4) \| s̄` | without such blocks: the token 64 entries back, i.e. the same `zz` in the immediately preceding block (any component) |

For luma, `cnt1 = 0`, so `PC` = `slog(0)` = 0 and `PC2` = 0.

`PC` is not rescaled between quant tables: raw quantized values.

### 5.9 Run alignment: `alAdv[]`, `alLcp[]`, `alZz`

The arrays above describe the coefficient at `mcuPos`. During the extra bits of an AC symbol with `r > 0, s > 0`, the bits describe the coefficient `r` positions later. As soon as the Huffman code yields such an `rs`, `alignPredictors(r)` recomputes, for `zz2 = zz + r`:

* `alAdv[0..2]` (same formula as 5.2; `zz2 > 0`, so no DC correction) and the border substitution
* `alAdv[3] = slog(extrapolateDct(zz2, nbAvail))`
* `alLcp[] = inBlockNeighbours(zz, zz2)` (run positions read as 0)

Otherwise `alAdv = advPred` (with `alAdv[3]` using `nbAvail`) and `alLcp = lcp`.

* **Consumers:** APM keys, outer mixer contexts 3/4/8/11–13, `predCat`.
* **Not consumers:** bit-history contexts and stationary maps keep using the unaligned arrays.

### 5.10 Size-category machinery

* `predMag = |alAdv[1]|` (16·log2 units). `predCat` is the predicted SSSS.
* Outer mixer context 8 (`catCtx`):
  * during the code: `min(15, predCat)`
  * after: `16 + (clamp(predCat − s, −3, 3) + 3)·4 + min(3, e)`, i.e. how far the prediction is from the decoded size, by extra-bit index.

### 5.11 Pixel-domain features (partial IDCT)

After **every** completed symbol, `decodeBlockPixels(blk, …, known)` runs a Q14 fixed-point separable IDCT on the known coefficients, with the rest 0. `known` is `zz` after the symbol, or 64 at block end. It produces:

* `px[64]` (clamped, +128)
* `mean`
* `gradX`/`gradY`: mean |horizontal|/|vertical| neighbour differences, over 56 pairs each
* left-column and top-row averages

`valid` is set only for complete blocks. `decodedBlocks[]` is indexed by **MCU slot**, and the `curPx*` globals hold the last call's results.

| feature | definition | what it actually reflects |
|---|---|---|
| `pxLogMean` | `slog(curPxMean − 128)` | AC bits: current partial block. DC bits: last completed block (previous in MCU order). |
| `pxLuma` | `isLuma ? curPxMean >> 4 : 0` | as above, luma only |
| `texRatio` | `((gradX+1)<<4)/(gradY+1)` | horizontal/vertical texture ratio ×16 |
| `westPx`, `northPx` | `px[3·8+7]` (right edge, row 3) and `px[7·8+3]` (bottom edge, col 3) of slot `blk−1` if valid, else 128 | the **previous block in MCU order**, which may be another component (in 4:4:4, the co-located Y block for Cb) |
| `edgeJumpX/Y` | `abs(leftEdgeAvg − westPx) >> 4`, `abs(topEdgeAvg − northPx) >> 4` | edge continuity proxies |
| `prevBlockPx` | `decodedBlocks[blk].px[zv·8+zu]` if valid, else 128 | non-128 only during the **DC bits**: after the DC symbol the slot holds the partial current block (`valid = false`). Then it is the previous MCU's block in this slot, top-left pixel. |
| `pxHere`, `pxLeft`, `pxUp` | `px` of slot `blk` at `(x=zu, y=zv)`, `(zu−1, zv)`, `(zu, zv−1)` (clamped at 0) | pixel grid indexed by the coefficient's **frequency** coordinates. AC bits: current partial block. DC bits: previous MCU's block in this slot. |

---

## 6. Context models

```
           per-symbol predictions (§5)      per-bit keys hc / h / symKey / coef / alZz
                       │                                   │
   ┌───────────────────┼───────────────────────────┬───────┴──────────┐
   ▼                   ▼                           ▼                  ▼
 42 bit-history     86 stationary maps          MJPEGMap            smx
 contexts (BH<9>)   (n0/n1 counts)              (position key)      (symKey×coef)
   │  │                │  │                        │                  │
   │  └─1 each─┐       │  └─3 each─┐               └─2─┐              │
   │           ▼       │           ▼                   ▼              │
   │        inner mixer m1: 303 inputs, 7 context sets ─► pr0         │
   │                                                    │             │
   │                         APM network (15 APMs) ◄────┘             │
   │                                │ 14 Δ-inputs + s0/2 + (pr0−2048)/8
   ▼ 2 each            ▼ 1 each (st)│                                 ▼ 1
 ─────────────── outer mixer (shared with NormalModel/MatchModel): 187 JPEG inputs, 13 JPEG context sets
```

### 6.1 Bit-history contexts (`N = 42`, `cxt[]`)

* **Storage:** `BH<9> t(shared->mem)` slots; 16-bit checksum, 8-way search, move-to-front.
* **Mapping:** `StateMap sm(N contexts × 256 states, limit 1023)` maps state to `p`.
* **Inputs per context:**
  * Never-seen state (`s == 0`): `0, 0` to the outer mixer, `0` to m1, and `coldCount++`.
  * Otherwise: outer gets `(p−2048)>>3` and `st = stretch(p) >> (1 + [s ≤ 2])`; m1 gets `st`. One-bit states get half weight.
* **Training:** in the next `update()`, `StateTable::update(cp[i], y)`, on every bit after a prediction.

Every hash starts with `n + seed`, `n = 64·hc`, so **all 42 contexts include the full in-symbol bit path, the DC/AC flag and the luma flag**. Columns list the remaining components. The tag column is the source's tuning note.

Abbreviations:

* `/H(a)` = `/(a/HVss)`; `/S(a,b)` = `/(HVss>2 ? a : b)`
* `pk` = `HVss>1 ? (zv<<8|zu) : zv`
* `Ld` = `L[zu<zv]` (vertical neighbour when `v > u`)
* `Lx2` = `L[zu·zv>1 ? 5 : 2]`, `Lx3` = `L[zu·zv>1 ? 6 : 3]`
* `PCc(a,b)` = `PC/a + ((PC2/b) << 20)`

| # | seed | components besides `hc` | tag |
|---|---|---|---|
| 1 | 1 | — (`hc` alone: order-0 within the code tree) | |
| 2 | 2 | coef, `A[2]/12 + (R[2]<<8)`, `sSum2>>6`, `PC/H(72)` | |
| 3 | 3 | coef, `A[0]/12 + (R[0]<<8)`, `sSum2>>6`, `PC/H(72)` | |
| 4 | 7 | rs1, `A[1]/11`, `R[4]` | |
| 5 | 8 | `A[2]/14`, `R[2]`, `A[0]/14`, `R[0]` | |
| 6 | 9 | `cbN>>4`, `A[3]/17`, `R[1]`, `R[5]` | weak |
| 7 | 10 | `cbW>>4`, `A[3]/17`, `R[1]`, `R[3]` | |
| 8 | 11 | `L[0]/H(22)`, `L[1]/H(22)`, `A[1]/7`, `R[1]` | |
| 9 | 12 | `L[0]/H(22)`, `L[1]/H(22)`, zz, `L[4]/H(30)` | |
| 10 | 13 | `zu/2`, `L[0]/13`, `L[2]/S(10,30)`, `PCc(H(40),28)` | |
| 11 | 14 | `zv/2`, `L[1]/13`, `L[3]/S(10,30)`, `PCc(H(40),28)` | |
| 12 | 15 | rs1, `PC/42`, `PC2/34`, `L[0]/S(12,60)`, `L[2]/14`, `L[1]/S(12,60)`, `L[3]/14` | strong |
| 13 | 16 | zz, `column>>1` | strong |
| 14 | 17 | `column>>3`, `min(5+2·isLuma, zu+zv)`, `L[0]/10`, `L[2]/S(20,40)`, `L[1]/10`, `L[3]/S(20,40)` | strong |
| 15 | 18 | `sSum>>3`, zz, pxLogMean | |
| 16 | 19 | rs1, zz, `R[1]` | |
| 17 | 20 | coef, `sSum2>>5`, `A[3]/30`, chroma: `hash(n + PC/22, PC2/50)`, luma: `sSum/(zz+1)` | |
| 18 | 21 | `L[0]/40`, `L[1]/40`, `A[1]/28`, chroma: `PCc(40,40)`, luma: `L[4]/22`; `min(7,zu+zv)`, `sSum/(2(zu+zv)+1)` | very strong |
| 19 | 22 | pk, `cbN` (full token), `A[2]/28`, `R[2]`, `L[1]/14`, `A[0]/28`, `R[0]`, `L[4]/14` | strong |
| 20 | 23 | pk, `cbW` (full token), `A[0]/28`, `R[0]`, `L[1]/14`, `A[0]/28`, `R[0]`, `L[4]/14` | strong |
| 21 | 24 | `A[0]/7`, `R[0]` | |
| 22 | 25 | pk, `L[1]/14`, `A[2]/16`, `R[5]` | strong |
| 23 | 26 | pk, `L[0]/14`, `A[0]/16`, `R[3]` | strong |
| 24 | 27 | `L[0]/14`, `L[1]/14`, pxLogMean | weak |
| 25 | 28 | coef, `PC/10`, `PC2/20` | |
| 26 | 29 | coef, `sSum>>2`, PRS | |
| 27 | 30 | coef, `A[2]/17`, `Ld/24`, `L[2]/20`, `L[3]/24` | very strong, also MJPEG |
| 28 | 31 | coef, `A[3]/11`, `Ld/50`, `Lx2/S(10,50)`, `Lx3/S(10,50)` | |
| 29 | 34 | hc, `A[2]/13`, `PCc(40,40)`, PRS | |
| 30 | 36 | PC2, PRS | weak except MJPEG |
| 31 | 37 | hc, `R[0]/13`, `PC/11`, `zu+zv<4` | |
| 32 | 39 | hc, `A[2]/12`, `R[2]`, `sSum2>>6`, `PC/12` | "weak?" |
| 33 | 42 | hc, `L[0]/12`, `L[1]/12`, zz, `L[4]/10` | strong for MJPEG |
| 34 | 43 | hc, `zu/2`, `PCc(40,28)` | |
| 35 | 44 | hc, `zv/2`, `PCc(40,28)` | |
| 36 | 45 | hc, `column>>3`, `min(5+2·isLuma, zu+zv)`, `PCc(40,28)` | |
| 37 | 6 | coef, `A[0]/11`, `Ld/k`, `Lx2/k`, `Lx3/k`, with `k` = 10 / 25 / 50 for HVss 4 / 2 / 1 | "art" |
| 38 | 24 | hc, `pxLogMean/24`, zz | |
| 39 | 47 | coef, edgeJumpX, edgeJumpY, firstCol | |
| 40 | 32 | hc, `min(31,texRatio)`, zu, zv | |
| 41 | 48 | coef, `prevBlockPx>>4`, `A[1]/14` | |
| 42 | 35 | coef, `pxHere>>4`, `(pxHere−pxLeft)>>3`, `(pxHere−pxUp)>>3` | |

Which contexts use which feature:

| feature | contexts |
|---|---|
| `A` (any `advPred`) | 2–8, 17–23, 27–29, 32, 37, 41 |
| `R` | 2–8, 16, 19–23, 31, 32 |
| `L` | 8–12, 14, 18–20, 22–24, 27, 28, 33, 37 |
| `PC` / `PC2` / `PRS` | 2, 3, 10–12, 17, 18, 25, 26, 29–32, 34–36 |
| `cbN` / `cbW` | 6, 7, 19, 20 |
| `column` | 13, 14, 36 |
| `sSum*` | 2, 3, 15, 17, 18, 26, 32 |
| pixel features | 15, 24, 38–42 |
| `rs1` | 4, 12, 16 |

`hc` is passed explicitly a second time in 1, 29, 31–36, 38 and 40. That is redundant with `n`.

### 6.2 Stationary maps (`nSM = 86`, `StationaryMapForJpegModel`)

**Storage.** One 2^27-byte (128 MiB) table is shared by all 86 contexts. It is organised as 8-element groups of 256 bytes, each element with a 24-bit checksum, LRU ranking with the top element protected, and elements cleared on replacement. An element is a 3-bit tree of 7 counters, each a 16-bit `n0` and a 16-bit `n1`. Both counts are halved when either reaches 2^15, so the counts are near-stationary rather than decaying.

**Prediction:**

```
p1 = (2·n1 + 1)·4096 / (2·(n0+n1) + 2)
st = stretch(p1)·86 >> 8
```

**Inputs:**

* to m1: `st`, `(p1−2048)·86 >> 9`, and `st` again only if the context is deterministic (`n0+n1 ≥ 2` and one count 0, else 0)
* to the outer mixer: `st`

Every key starts with `h = hc >> 2`, i.e. the in-symbol path **without** the DC/AC and luma flags. `pxL` = `pxLuma`.

| # | key besides `h` | tag |
|---|---|---|
| | **neighbour extrapolation × position** | |
| 1 | coef, `A[0]/11`, pxL | |
| 2 | coef, `A[2]/11`, pxL | |
| 3 | coef, `A¹[0]/11`, pxL | |
| 4 | coef, `A¹[1]/11`, pxL | |
| 5 | coef, `A¹[2]/11`, pxL | |
| 6 | coef, `A²[0]/11`, pxL | strong |
| 7 | coef, `A²[2]/11`, pxL | |
| 8 | coef, `A¹[2]/11`, `A²[2]/11` | |
| 9 | `A[2]/11`, `A¹[2]/11` | |
| | **in-block neighbours × position** | |
| 10–16 | coef, `L[k]/7`, pxL, for k = 0..6 | |
| | **pairs of in-block neighbours** | |
| 17 | `L[0]/14`, `L[1]/14` | |
| 18 | `L[2]/14`, `L[3]/14` | |
| 19 | `L[3]/14`, `L[4]/14` | |
| 20 | coef, `L[0]/10` | |
| 21 | coef, `L[2]/10`, `L[3]/10` | |
| 22 | coef, `L[5]/14`, `L[6]/14` | strong |
| 23 | `L[0]/14`, `L[2]/14` | |
| 24 | `L[1]/14`, `L[3]/14` | strong |
| 25 | `L[4]/14`, `L[5]/14` | |
| | **run prediction × position** | |
| 26 | coef, `R[0]` | |
| 27 | coef, `R[2]` | |
| 28 | coef, `R[1]`, `R[4]` | |
| | **extrapolation × run prediction** | |
| 29 | `A[3]/17`, `R[1]`, `R[5]` | |
| 30 | `A[1]/16`, `R[3]` | |
| 31 | `A[0]/16`, `R[1]` | strong |
| 32 | `A[2]/17`, `R[0]`, `R[4]` | strong |
| 33 | `A¹[2]/17`, `R[0]`, `R[2]` | strong |
| 34 | `A[0]/17`, `R[1]`, `R[3]` | |
| 35 | `A[2]/16`, `R[2]` | |
| 36 | `A²[2]/17`, `R[0]`, `R[2]` | |
| | **extrapolation × in-block neighbour** | |
| 37 | `A[1]/12`, `L[0]/12`, pxL | strong |
| 38 | `A[0]/12`, `L[1]/12`, pxL | strong |
| 39 | `A[2]/12`, `L[0]/12`, pxL | |
| 40 | `A[2]/12`, `L[1]/12`, pxL | strong |
| 41 | `A[1]/12`, `L[2]/12`, pxL | |
| 42 | `A[0]/12`, `L[3]/12`, pxL | |
| | **extrapolation × other components** | |
| 43–46 | `A[i]/16`, `PC/42`, for i = 0..3 | strong |
| 47 | coef, `A¹[0]/16`, `PC/42` | |
| 48 | coef, `A³[1]/16`, `PC/42` | strong |
| 49 | coef, `A[3]/13`, `PC/11` | |
| 50 | `A[0]/16`, `A[2]/16`, `PC/42` | |
| | **previously decoded values × position** | |
| 51 | coef, rs1, pxHere | |
| 52 | coef, PC (unbucketed) | |
| 53 | coef, PRS | |
| 54 | coef, `PC/42` | |
| 55 | PRS, `PC/42` | |
| | **last symbol** | |
| 56 | rs1, zz | |
| 57 | rs (−1 until decoded at the lookup bit), rs1 | |
| 58–60 | rs1, `R[i]`, for i = 0..2 | |
| 61 | rs1, `PC/22` | strong |
| 62 | rs1, PRS | |
| 63 | `A[0]/7`, rs1 | |
| 64 | `A[2]/7`, rs1 | |
| 65 | `A[3]/7`, rs1 | |
| 66 | `A¹[2]/7`, rs1 | |
| | **activity sums** | |
| 67 | coef, `sSum>>2` | |
| 68 | coef, `sSum1>>2` | |
| 69 | coef, `min(63, sSum)` | |
| 70 | `sSum>>3`, `sSum2>>3` | |
| 71 | `sSum1>>2`, `PC/42` | |
| 72 | `sSum>>2`, rs1 | |
| | **neighbour blocks** | |
| 73 | `cbN`, `cbW` (full tokens) | |
| 74 | pxLeft, `cbN>>4`, `A[3]/17` | |
| 75 | pxUp, `cbW>>4`, `A[3]/17` | |
| 76 | pxLeft, `cbN>>4`, `A[2]/17` | |
| 77 | pxUp, `cbW>>4`, `A[0]/17` | |
| | **frequency and raster position** | |
| 78 | coef | |
| 79 | coef, `column>>3` | |
| | **masks of missing predictions** | |
| 80 | ama, coef, `pxHere>>4` | |
| 81 | lma, `A[1]/12`, `L[0]/12` | |
| | **pixel domain ("need to be tuned")** | |
| 82 | coef, `curPxMean>>4` | |
| 83 | `prevBlockPx>>4`, `min(7, zu+zv)` | |
| 84 | edgeJumpX, edgeJumpY, `R[1]` | |
| 85 | coef, `min(15, gradX>>3)`, `min(15, gradY>>3)` | |
| 86 | coef, `pxHere>>4`, `(pxHere−pxLeft)>>3`, `(pxHere−pxUp)>>3` | |

### 6.3 `MJPEGMap`

`IndirectMap(2^21 contexts, 3 input bits, scale 128, limit 127)`, keyed `hash(mcuPos, column, row, hc>>2)` and set on the 3-bit grid.

* **Contents:** bit-history states per tree node, mapped by a StateMap.
* **Inputs:** 2, to m1 only.
* **Purpose:** an **absolute-position** model. The same coefficient path at the same image position recurs in the next frame of a motion-JPEG stream, or in duplicated images.

### 6.4 `smx`

`StateMap(65536)`, direct probability keyed `finalize64(hash(symKey, coef), 16)`, limit 1023. One input, `stretch(p)`, goes to the outer mixer.

---

## 7. Mixing network

### 7.1 Inner mixer `m1`

**Inputs (303):**

* bias 128
* 42 bit-history `st`
* 86×3 stationary-map inputs
* 2 `MJPEGMap` inputs

Scale factors (960, 320, 128).

**Context sets (7, 11298 contexts):**

| set | size | context |
|---|---|---|
| 1 | 1024 | `column` (if `width > 1024`: `min(1023, column / (width/1024))`) |
| 2 | 2 | firstCol |
| 3 | 1024 | `coef \| min(3, huffBits) << 8` |
| 4 | 1024 | `((hc & 0x1FE) << 1) \| min(3, ilog2(zu+zv))`: DC flag + low 7 path bits (with length marker) + frequency octave |
| 5 | 8192 | `finalize64(hash(hc), 13)`: full path |
| 6 | 8 | ama |
| 7 | 24 | posInSym |

Output: `pr0 = m1->p()`.

### 7.2 APM network (15 APMs, all limit 1023)

**Bucket function** for APM keys. It uses the **aligned** predictions (`alAdv`, `alLcp`), except in `apm0`:

```
b(v) = |v| / (HVss > 2 ? 12 : 24)
signBit = (rs ≥ 0 && e == 0)
key(v)  = signBit ? 3·b(v) + 1 + sign(v) : b(v)
```

The sign of a prediction is used only on the sign bit:

* code bits depend on the size alone
* on magnitude bits the actual sign is already in `symKey`

**Miss history:**

```
miss = (miss << 1) | ((pr0_prev >> 11) != y)
```

Updated before `pr0` is recomputed, so it records whether the previous inner prediction rounded to the wrong bit. 4 bits are used.

**Δ-input:** each refining APM adds `Δ = clamp(2·(stretch(pr_k) − s_parent), ±2047)` to the outer mixer, i.e. the **change** the APM made in the stretched domain, not its probability. The changes correlate less with each other than the probabilities do.

| APM | input | key (hash bits) | steps | outer input |
|---|---|---|---|---|
| apm0 | pr0 | `key(A[0]), key(A¹[0]), miss&15` (16) | 17 | — (feeds apm1) |
| apm1 | apm0 out | `symKey, coef, miss&15` (17) | 17 | Δ vs s0 |
| apm2 | pr1 | `symKey, key(alAdv[1]), nbAvail` (14) | 16 | Δ vs s1 |
| apm3 | pr2 | `symKey, key(alAdv[0]), nbAvail` (14) | 17 | Δ vs s2 |
| apm4 | pr1 | `symKey, key(alAdv[2]), nbAvail` (14) | 16 | Δ vs s1 |
| apm5 | pr4 | `symKey, key(alAdv[3]), nbAvail` (14) | 19 | Δ vs s4 |
| apm6 | pr1 | `symKey, key(alLcp[0])` (14) | 16 | Δ vs s1 |
| apm7 | pr6 | `symKey, key(alLcp[1])` (14) | 17 | Δ vs s6 |
| apm8 | pr7 | `symKey, key(alLcp[2])` (14) | 16 | Δ vs s7 |
| apm9 | pr8 | `symKey, key(alLcp[3])` (14) | 19 | Δ vs s8 |
| apm10 | pr9 | `symKey, key(alLcp[4])` (14) | 18 | Δ vs s9 |
| apm11 | pr0 | `symKey, key(alLcp[0]), key(alLcp[1])` (15) | 16 | Δ vs s0 |
| apm12 | pr0 | `symKey, key(alAdv[0]), key(alAdv[1]), nbAvail` (15) | 16 | Δ vs **s11** |
| apm13 | pr0 | `symKey, key(alAdv[1]), key(alAdv[2]), nbAvail` (15) | 16 | Δ vs s0 |
| apm14 | pr0 | `symKey, key(alAdv[2]), key(alAdv[3]), nbAvail` (15) | 16 | Δ vs **s13** |

Topology:

* **Root:** `apm0 → apm1` (`pr1`).
* **Chains on `pr1`:**
  * extrapolations: both → west (2, 3)
  * north → second-order `advPred[3]`-style (4, 5)
  * five in-block neighbours (6–10)
* **Paired APMs on `pr0`** (11/12, 13/14): the second of each pair reports its Δ against the first's output, so the two inputs overlap less.

### 7.3 Outer mixer: JPEG part

**Inputs (`MIXERINPUTS = 2·42 + 86 + 17 = 187`):**

* 84 bit-history inputs
* 86 stationary-map `st`
* `smx`
* `s0 >> 1`, `(pr0 − 2048) >> 3`
* 14 APM Δ

The mixer is shared with NormalModel and MatchModel, plus a bias (`mEntropyCoded`, scale 1024/160/128).

**Context sets (13, 23032 contexts):**

| set | size | context | tag |
|---|---|---|---|
| 1 | 8192 | `finalize64(hash(symKey, coef), 13)` | strong on large files |
| 2 | 8192 | `finalize64(hash(symKey, min(3, (zu+zv)/3)), 13)` | strong on large files |
| 3 | 1024 | `predCat<<6 \| min(15, abs(alAdv[0])/16)<<2 \| min(3, huffBits)` | |
| 4 | 4096 | `min(15,abs(alLcp[2])/16)<<8 \| min(15,abs(alLcp[1])/16)<<4 \| min(15,abs(alLcp[0])/16)` (missing → 15) | strong for MJPEG |
| 5 | 512 | `min(7,R[1])<<6 \| min(7,R[0])<<3 \| min(3,R[2])<<1 \| [comp==0]` | |
| 6 | 24 | `popcount(lma)·3 + phase` | mostly small files |
| 7 | 48 | `posInSym·2 + isLuma` | strong, smaller files |
| 8 | 64 | catCtx (§5.10) | medium |
| 9 | 192 | `zz·3 + phase` | medium |
| 10 | 48 | `min(15, coldCount)·3 + phase`: number of the 42 contexts never seen at this node | strong, esp. small files |
| 11 | 192 | `alZz·3 + phase` | strong |
| 12 | 192 | `min(7, u(alZz)+v(alZz))·24 + posInSym` | |
| 13 | 256 | `alZz·4 + min(3, comp)` | weak |

`R[i] = 2·st + sign` ≤ 19. In set 5:

* `R[0]`, `R[1]` are clamped at 7: distance 1–3 with sign; farther distances merge into 7.
* `R[2]` is clamped at 3: none / distance 1 and negative / everything else.

---

## 8. Non-coefficient bits and exported state

### 8.1 `Special` bits

These bits use the `mSpecial` mixer: one JPEG input plus a 768-entry context.

| case | input | context |
|---|---|---|
| byte after `FF` (stuffing `00` or a marker code) | 0 | `c0` |
| restart padding: `resetLen > 0`, interval complete, `mcuPos == 0`, `huffCode` all ones | 2047 (strong 1) | `256 + c0` |
| rest of the byte after decoding stopped (`bail()` while the byte began in scan data) | 0 | `512 + c0` |

The `FF` byte itself is ordinary coded data or padding: stuffed `FF` values are predicted as Huffman bits, and the `FF` of a RSTn continues the all-ones padding.

### 8.2 `shared->State.JPEG.state`

The state is 0 outside entropy-coded bits. Otherwise:

```
1 + ( predBits << 10 | symClass << 2 | isLuma << 1 | [zu+zv < 5] )        // 1..4096
```

`symClass` (8 bits):

* code bits: `((1<<e | code bits) << 1) & 0xFF`, a code-path prefix with a length marker; codes ≥ 7 bits lose the marker and alias
* extra bits: `1 | s<<1 | min(e,3)<<5 | positive<<7`

`predBits` (2 bits): what the neighbour prediction says about **this** bit.

* **code bits:** `min(3, predCat)`
* **sign bit:** `[alAdv[1] > 0] << 1 | [predCat ≥ s]`
* **magnitude bits:** let `x` = extra bits so far (including the sign), `mid = (2x+1) << (s−e−1)` = the smallest coded value whose next bit is 1. Then:

  ```
  d = positive ? predMag − ilog(mid+1)          // v coded directly
               : ilog(2^s − mid) − predMag      // negative v coded as v + 2^s − 1
  predBits = [d ≥ 0] << 1 | [|d| ≥ 8]           // predicted bit, confident by ≥ ½ octave
  ```

  This is a binary search of the magnitude against the predicted magnitude.

Consumers (outside this file):

* the final SSE stage uses a JPEG APM keyed directly by this state, averaged with two `APMPost`
* `NormalModel` treats state 0 as "not in JPEG data" for its hashing

---

## 9. Observations on the current code

1. **`predCat` is one category too low just at and above powers of two.** Against the real `ilog` table, over |p| ≤ 2047 it equals `bit_length(|p|)` except for |p| ∈ {32}, {64–65}, {128–132}, {256–266}, {512–533}, {1024–1068}, where it is 1 too low. The source comment says "one too high".
2. **`sSum3`/`sSum2` are only updated when an MCU has more than one block.** The update happens in the `blk ≠ 0` branch. For grayscale or `Ns == 1` scans, `sSum2` stays constant: 0 from start-up, or whatever an earlier multi-block image left. Contexts 2, 3, 17, 32 and map 70 lose that component.
3. **Context 20 (seed 23) repeats `A[0]/28, R[0]`.** It mirrors context 19, which has both `A[2]/R[2]` and `A[0]/R[0]`; the repeated pair adds nothing.
4. **Seed reuse is vestigial.** The header comment says contexts on seeds 24 and 32 are shared on purpose. With the current set, seed 24 has a 3-argument and a 4-argument context, seed 32 has one active context, and seeds 6 and 35 reuse commented-out seeds. The hash is a linear form over the arguments, so contexts with different argument lists do not share slots.
5. **The pixel features change meaning between DC and AC bits** (§5.11):
   * `prevBlockPx` is non-128 only on DC bits.
   * `curPx*`, `pxHere/Left/Up` and the edge jumps describe the previous block on DC bits, and the current partial block on AC bits.
   * `westPx/northPx` come from the previous block in MCU order, not from the geometric neighbours of the same component.
6. **`pxHere/pxLeft/pxUp` treat `(u, v)` as pixel coordinates.**
7. **EOB tail tokens are truncated to uint8:** `(63−p) << 4` keeps only `(63−p) mod 16`.
8. **`lcp` requantization `⌊Q_k·c_k / Q_cur⌋` can map a nonzero neighbour to 0** when `Q_cur > Q_k·|c_k|`. It then also loses the +17 nonzero offset.
9. **For components with a previous component (`cnt1 ≥ 1`), `PC` is positive** because of `cnt1 << 20`. Its buckets `PC/d` are then floor divisions with phase `(cnt1·2^20) mod d`. For luma (`cnt1 = 0`) they truncate symmetrically around 0. The same `/d` therefore buckets luma and chroma differently.
10. **`R[0]/13` in context 31 is two-valued:** 1 iff `runPred ≥ 13`, i.e. the next larger coefficient is ≥ 6–7 positions away.
11. **`advPred[3]` reads a nonexistent neighbour at the top/left border.** Contexts and maps use it with `avail = 3` forced; only `alAdv[3]` respects `nbAvail`.
12. **Ring-buffer reads for out-of-image neighbours** (`sumU/sumV` at `zz == 0`, `cbN`, `cbW`) return stale data. `advPred[0..2]` and `runPred[0..2]` are substituted (§5.6); `cbN`, `cbW`, `advPred1..3` and `runPred[3..5]` are not.

---

## Appendix A: bucket thresholds per divisor

`ilog` has 16 units per octave, so a divisor `d` means buckets of `d/16` octave. Integer division truncates toward zero, so bucket 0 is twice as wide.

The table gives the smallest raw |x| that leaves bucket 0, computed with paq8px's actual `ilog` table:

* `slog` is used by `A*`, `alAdv`
* `nlog` (+17) by `L`, `alLcp`
* `slog(11·x)` by `PC` with `cnt1 = 0` and by `PC2`

| d | octaves | `slog(x)` | `nlog(x)` | `slog(11x)` | used e.g. as |
|---|---|---|---|---|---|
| 5 | 0.31 | 1 | 1 | 1 | `L/H(22)` @HVss 4 |
| 7 | 0.44 | 1 | 1 | 1 | `A/7`, `L[k]/7` |
| 10 | 0.62 | 1 | 1 | 1 | `L/10`, `PC/10` |
| 11 | 0.69 | 1 | 1 | 1 | `A/11`, `L/H(22)` @2 |
| 12 | 0.75 | 1 | 1 | 1 | `A/12`, `L/12`, APM @HVss 4 |
| 13 | 0.81 | 1 | 1 | 1 | `A[2]/13`, `L/13` |
| 14 | 0.88 | 1 | 1 | 1 | `A/14`, `L/14` |
| 15 | 0.94 | 1 | 1 | 1 | `L[4]/H(30)` @HVss 2 |
| 16 | 1.00 | 1 | 1 | 1 | `A/16` |
| 17 | 1.06 | 2 | 1 | 1 | `A/17` |
| 18 | 1.12 | 2 | 1 | 1 | `PC/H(72)` @HVss 4 |
| 20 | 1.25 | 2 | 1 | 1 | `L[2]/20`, `PC2/20` |
| 22 | 1.38 | 2 | 1 | 1 | `L/H(22)` @1, `PC/22` |
| 24 | 1.50 | 2 | 1 | 1 | `L/24`, APM @HVss ≤ 2 |
| 25 | 1.56 | 2 | 1 | 1 | ctx 37 @HVss 2 |
| 28 | 1.75 | 3 | 1 | 1 | `A/28`, `PC2/28` |
| 30 | 1.88 | 3 | 1 | 1 | `A[3]/30`, `L/30` |
| 34 | 2.12 | 4 | 2 | 1 | `PC2/34` |
| 36 | 2.25 | 4 | 2 | 1 | `PC/H(72)` @2 |
| 40 | 2.50 | 5 | 2 | 1 | `L/40`, `PC/40` |
| 42 | 2.62 | 6 | 2 | 1 | `PC/42` |
| 50 | 3.12 | 8 | 4 | 1 | `L/50`, `PC2/50` |
| 60 | 3.75 | 13 | 6 | 2 | `L/S(12,60)` |
| 72 | 4.50 | 22 | 10 | 2 | `PC/H(72)` @1 |

Reference values: `ilog(2) = 16`, `ilog(3) = 25`, `ilog(4) = 32`, `ilog(8) = 48`, `ilog(16) = 64`, `ilog(32) = ilog(33) = 80`, `ilog(65535) = 255`.
