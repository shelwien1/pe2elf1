# PJA: model design of the JPEG recompressor

Source: [YadeWira/PJA](https://github.com/YadeWira/PJA) at `7699959` (2026-12-17), `PJA_VERSION = 0.9.17`.
Main files: `pas/pjav7c_loop.h` + `pas/pjav7c.c` (the coefficient model `pja a` writes, stream version 7),
`pas/pjamodel.pas` (tables, bands, raw-byte model, samples model, the older v5 model),
`pas/pjacoef.inc` (v5 full/fast coefficient loop), `pas/pjacodec.pas` (stream layout), `doc/CODEC.md` (author's notes).

The arithmetic coder is left out. The counter/mixer primitives are covered briefly in §2, because the
context definitions below only make sense with them. Everything else is about what gets coded, in what
order, from what prediction, under which context.

---

## 0. Notation

| symbol | meaning |
|---|---|
| `k` | zigzag index 0..63 (blocks are stored in zigzag order, the quantization table too) |
| `(u,v)` | natural position, `u` = vertical frequency (row of the 8×8 matrix), `v` = horizontal; `pos = 8u+v` |
| `C[k]`, `C(u,v)` | quantized coefficient (int16) as decoded from the JPEG |
| `q[k]` | quantizer (0 is treated as 1) |
| `F(u,v)` | dequantized coefficient `clamp(C·q, ±2^15)` |
| "row 0" / "column 0" | `u=0, v=1..7` / `v=0, u=1..7`: the two **edges** (14 coefficients) |
| interior | `u≥1 && v≥1`: 49 coefficients |
| `A, L, AL, AR` | blocks above, left, above-left, above-right in the same component. `A/AL/AR` exist only if inside the current band |
| `Y` | for a component `c>0`: the luma block "over" it, block `(by·sy, bx·sx)` of component 0, `sx=H0/Hc`, `sy=V0/Vc` (the top-left one of the luma blocks it covers) |
| `P` | "partner": component `c−1`, when `c≥2` and it has the same block-grid size (Cr→Cb in normal files) |
| `B[u][y]` | integer DCT basis `round(c(u)·cos((2y+1)uπ/16)·8192)`, `c(0)=√(1/8)`, `c(u)=1/2`; `B[0][y]=2896` |

Bucket functions used everywhere:

| function | definition |
|---|---|
| `BitLen(x)` | bits in `\|x\|`, 0 for 0 |
| `FL(x)` "FineLog" | half-octave log of `\|x\|`: `0,1,2,3` for `\|x\|≤3`, else `2e−2 + (second-highest bit)`, `e=BitLen`. So 4–5→4, 6–7→5, 8–11→6, 12–15→7, 16–23→8, 24–31→9, … |
| `NzB(n)` | count bucket: 0..4→n, 5–6→5, 7–8→6, 9–12→7, 13–18→8, 19–27→9, ≥28→10 (11 values) |
| `RemB(r)` | remaining-count bucket: 1..4→r−1, 5–6→4, 7–9→5, 10–14→6, 15–22→7, ≥23→8 (9 values) |
| `KB(k)` | zigzag bucket ≈ anti-diagonal: {0,1}→0, 2→1, 3→2, 4–5→3, 6–9→4, 10–14→5, 15–20→6, 21–27→7, 28–35→8, 36–44→9, 45–63→10 |
| `S3(x)` | 0 negative, 1 zero, 2 positive |
| `sgc(r)` | sign code of a stored residual: 0 zero (or absent), 1 positive, 2 negative |
| `clip(x,h)` | `min(x,h)` |

All prediction arithmetic is integer, "32-bit wrapping" (`W32`), so a ZPAQL decoder and every CPU give
identical predictions. The only floating point is a reciprocal used to speed up exact integer divisions
(corrected by one compare each way).

---

## 1. What a JPEG is decomposed into

### 1.1 Stream layout (one JPEG)

| part | content | model |
|---|---|---|
| header stream | raw length (32 direct bits), raw bytes, then 1 padding bit per scan | raw-byte model (§9); padding bits direct |
| bands 0..N−1 | quantized DCT coefficients of a horizontal slice | coefficient model (§3–§8), fresh per band |

- **Raw bytes** = everything that is not entropy-coded data: markers, DQT/DHT/SOF/SOS/DRI, APPn (EXIF etc.),
  trailing garbage. Frame, Huffman/arithmetic tables, scan list and scan cuts are re-parsed from these bytes
  on decode; nothing about them is stored separately.
- **Coefficients** = the final quantized coefficients of every block of every component, after all scans.
  Progressive/sequential, Huffman/arithmetic, 8/12-bit all give the same representation; the scan
  structure is rebuilt from the headers.
- **Padding bit**: one per scan, stored as a direct bit.
- **Re-encode rules, not stored**: libjpeg's choices are reproduced (RST sequence, progressive EOB runs cut
  at the longest EOBr the AC table can code, correction bits buffered up to libjpeg's 937). The compressor
  re-encodes and compares byte for byte; a file that does not reproduce is not modelled.
- **12-bit** JPEGs use the same model unchanged (dequantized values clamped to ±2^15 keep the predictions
  in 32 bits).
- **Stream version 6 wrapper** (container level, not the model): embedded JPEGs (EXIF thumbnails, MPO
  frames, Ultra HDR gain maps) cut out and compressed recursively as separate parts, identical parts as
  references; encoder quirks as flags (`ignoreRi` scans with a DRI but no RSTs, a non-libjpeg correction-bit
  limit `maxBe`, lossless predictor 5/6 that wraps); repair patches; or the whole file as bytes when the
  JPEG layer refuses it.

### 1.2 Bands

- Band count `N = clamp(totalBlocks / 65536, 1, min(16, MCU rows))`, a function of the image only.
  Bands split on MCU rows: band `b` covers MCU rows `[mcusy·b/N, mcusy·(b+1)/N)`.
- Each band is a separate arithmetic stream with **freshly initialised models** (decodable in parallel).
- The first block row of a band has no `A/AL/AR` neighbours: every "above" context, prediction and DC
  estimate is cut at the band boundary.

### 1.3 Coding order inside a band, and model classes

- Components one after another (not MCU-interleaved): all blocks of component 0 in the band's rows,
  then component 1, then 2, … Each in raster order over its block grid (padded to whole MCUs).
- Two model instances per band: **luma** (component 0) and **chroma** (shared by *all* components `c>0`,
  i.e. Cb and Cr train the same tables).
- What a component can see from earlier components of the same band:
  - `Y` (luma block over it): its interior nonzero count and DC residual whenever the sampling maps
    (`sx,sy ≥ 1`, in bounds; these are band-local arrays, zero outside the band); its coefficients only if
    additionally `V0 mod Vc = 0` (otherwise a chroma row would read luma rows of the previous band, which
    a parallel decoder may not have yet).
  - `P` (partner = previous component of the same grid size, `c≥2`): coefficients, DC residual.
  - In 4:2:0: Cb sees `Y`; Cr sees `Y` and `P = Cb`. In 4:4:4: same (Cb's `Y` is the co-located luma).
  - The cross-component tables have a bucket meaning "none", so luma and chroma index the same tables
    without branches; the luma model fills those slots with other in-block statistics instead (see `cl`,
    `cc`, `el`, `ec`).

---

## 2. Modelling primitives

### 2.1 Counter
State `(p, n)`: `p` 16-bit probability of 1 (init 32768), `n` hit count (init 0, saturates at 255).
Update toward target `65535` or `1`: `p += (target − p) · R[n] / 65536` (truncated), `R[n] = round(65536/(n+1.5))`.
So rate 2/3, 2/5, 2/7, … → ≈1/256 after 255 updates (frequency-count start, then fixed-rate EMA).

### 2.2 Coding modes for one binary decision

| mode | probability |
|---|---|
| `one(c)` | `c.p` |
| `avg2(a,b)` | `squash((st(a)+st(b))/2)`: two counters averaged in the logistic domain, no weights; both learn |
| `mix(c1..cn; sel; lr)` | logistic mixer: inputs `st(ci)` plus a constant 384; one 8-lane weight set per selector value; all ci learn |
| `direct` | p = 1/2, no model |

Mixer details (v7): stretch/squash are 12-bit tables, `squash(x) = 4096/(1+e^(−x/256))`, `x ∈ [−2048,2047]`.
`dot = Σ st_i·w_i` (w in 16.16), `p12 = squash(dot>>16)`, `err = ((bit<<12) − p12)·lr`,
`w_i += (st_i·err) >> 14`, `|w_i| ≤ 2^17`. Initial weights: each counter `4/(3(n+1))`, constant 0.
Learning rate `lr`: 4 for the interior and edge zero flags, 10 for the edge exponent, 6 elsewhere.

### 2.3 Value decomposition pattern ("Z-E-M-S")
Every signed value `x` is coded as:

1. **zero flag** `[x ≠ 0]` (sometimes implied, see counts below);
2. **exponent** `e = BitLen(|x|)` in unary from `i=1`: decision `[e > i]` for `i = 1,2,…`, stopping at the
   first 0 or at `i = MAX` (15 for AC, 17 for the DC residual);
3. **mantissa**: the `e−1` bits under the leading 1, MSB first;
4. **sign**.

Context arrays below are written `name[a][b]…[i]` where the last index of exponent tables is the unary
step `i` (rows of 16 counters).

---

## 3. Per-block decision order (stream version 7)

For each block, in this order (dependencies drive the order):

| step | what | depends on |
|---|---|---|
| 1 | interior nonzero count `n ∈ 0..49` | neighbours' counts, `Y`, `P` |
| 2 | interior coefficients in zigzag order until `n` nonzeros are coded | `A/L/AL/AR`, in-block, `Y`, `P` |
| 3 | 14 edge predictions | this block's interior + edge caches of `A` and `L` |
| 4 | nonzero count of row 0 (0..7), then of column 0 | step 3, neighbours' edge counts, `Y`, `P` |
| 5 | edge coefficients, row 0 and column 0 interleaved | step 3 predictions |
| 6 | DC (as a residual from a boundary prediction) | all 63 AC of this block + edge pixels of `A`, `L` |
| 7 | edge caches for the blocks right and below | the full block |

---

## 4. Step 1: interior nonzero count

`n` = number of nonzero coefficients among the 49 interior positions.

**Decomposition**: `e = BitLen(n) ∈ 0..6` in unary starting at 0 (decisions `[e > j]`, `j = 0..5`), then the
`e−1` bits under the leading 1.

**Context quantities**

| name | definition |
|---|---|
| `za`, `zb` | `NzB(n_A)`, `NzB(n_L)`; 0 when absent |
| `ctx` | `NzB(round((n_A+n_L)/2))`, or `NzB` of the one present, or 0 |
| `lz` | `NzB(n_Y)`; 11 when no luma mapping (luma itself, odd sampling) |
| `c4` | `12·c4a + c4b`: `c4a = NzB(round((n_AL+n_AR)/2))` / of the one present / 11; `c4b = NzB(n_P)` or 11 |

**Unary bits** (`j = 0..5`): `mix(nz2[za][zb][j], nz3[lz][ctx][j], nz4[c4][j]; sel = j; lr 6)`.

**Bits under the top** (bit position `b`): `avg2(nzm1[ctx][e][b], nzm2[lz][e][b])`. Indexed by bit
position only, not by the prefix.

`n` is stored per block (`nzc`) for later blocks and for chroma.

---

## 5. Step 2: interior coefficients

Positions visited in zigzag order restricted to the interior (`idx = 0..48`), stopping as soon as all `n`
nonzeros are coded (`rem = 0`): the tail is implicitly zero. If `rem` equals the number of positions left,
the remaining zero flags are implied 1.

### 5.1 Context quantities (per position `k`)

| name | definition | range |
|---|---|---|
| `nb` | neighbour magnitude: `S = 2\|A_k\| + 2\|L_k\| + \|AL_k\| + \|AR_k\|` over present blocks, `W` = their weights; `nb = floor((2S + floor(W/2)) / W)` (≈ "sum of two neighbours"); none if `W=0` | |
| `ib` | in-block: `\|C(u−1,v)\| + \|C(u,v−1)\|` if `u>1, v>1`; `2\|C(u−1,v)\|` if `v=1`; `2\|C(u,v−1)\|` if `u=1`; none at (1,1). Both are interior and earlier in zigzag | |
| `mbI` | `clip(FL(ib),18)`; 19 at (1,1) | 0..19 |
| `mbN` | `clip(FL(nb),18)`; 19 with no neighbour blocks | 0..19 |
| `mbS` | `clip(FL(nb+ib),18)`; with no neighbour blocks `clip(FL(2·ib),18)` | 0..18 |
| `kb` | `KB(k)` | 0..10 |
| `rem`, `rb` | nonzeros still to code (incl. this), `RemB(rem)` | 0..8 |
| `left` | `49 − idx`, positions left incl. this | |
| `ratio` | `floor(16·rem/left)` if `rem < left`, else 16 | 0..16 |
| `rcN`, `ccN` | interior nonzeros already coded in this block on row `u` / column `v`, clip 3 | 0..3 |
| `ssum` | Σ`\|C\|` of interior coefficients coded so far in this block | |
| `gap` | `idx − lastIdx` (interior index distance since the last nonzero, from 0) | |
| `cl` | with `Y` coefficients: `clip(FL(Y_k),11)`; otherwise (luma) `12 + clip(FL(ssum),15)` | 0..27 |
| `cc` | with `P`: `clip(FL(P_k),11)`; otherwise `12 + clip(gap,15)` | 0..27 |

`cl` and `cc` are the "cross-component slots": chroma fills them with the co-located luma/Cb coefficient
size, luma (and Cb's `cc`) re-uses them for the running magnitude sum and the run length since the last
nonzero.

### 5.2 Zero flag (only if `rem < left`)

`mix(sel = k [64 sets], lr 4)` of

1. `zero2[k][mbI][min(mbN,3)]`
2. `zero4[kb][mbS][rb]`
3. `zLum[k][cl][rb]`
4. `zCb[k][cc][rb]`

### 5.3 Exponent (`i = 1..14`)

`mix(sel = (i−1, kb, ratio/2) [15×11×9 sets], lr 6)` of

1. `expo3[kb][rb][i]`
2. `xPos[k][mbS][i]`
3. `xRow[kb][rcN][ccN][i]`
4. `xLum[kb][cl][i]`
5. `xCb[kb][cc][i]`

### 5.4 Mantissa (`e = bit length`)

- first bit under the top: `avg2(mant1[e][kb], mFirst[e][mbS][clip(cl,15)])`
- remaining bits `j = e−3..0`: `one(mRest[kb][e][j])`

### 5.5 Sign

`ls = S3(Y_k)` (1 if no `Y`), `cs = S3(P_k)` (1 if no `P`).
If `(ls,cs) ≠ (1,1)`: `one(iSign[k][ls][cs])`; else **direct**.
So luma interior signs are always direct bits; chroma signs are modelled only by the co-located luma/Cb
sign, and only where that coefficient is nonzero.

After the interior, its nonzero coefficients are dequantized into `F` (natural order) for steps 3 and 6.

---

## 6. Step 3: edge predictions

### 6.1 The boundary condition

Fix a horizontal frequency `v ≥ 1`. The vertical profile of the block at that frequency is
`g_v(y) = Σ_u B[u][y]·F(u,v)`. The current block's top edge extrapolated half a pixel up,
`(3g_v(0) − g_v(1))/2`, and the block above's bottom edge extrapolated half a pixel down,
`(3g'_v(7) − g'_v(6))/2`, both land on the shared boundary. Requiring them equal:

```
Σ_u W3[u]·F(u,v)  =  Σ_u E3[u]·F_A(u,v)
W3[u] = (3B[u][0] − B[u][1]) div 8 = [724, 1080, 1223, 1377, 1448, 1355, 1060, 584]
E3[u] = (3B[u][7] − B[u][6]) div 8 = (−1)^u · W3[u]
```

Horizontal basis functions are shared across a horizontal boundary, so the condition decouples per `v`.
On the left side only `F(0,v)` is unknown (the `u≥1` terms of column `v≥1` are interior, already coded), and
`W3[0] = 724`:

```
n_v      = eg_A[v] − Σ_{u≥1} W3[u]·F(u,v)          eg_A[v] = Σ_u E3[u]·F_A(u,v), cached from block A
C(0,v)  ≈ n_v / (724·q)
```

Column 0 is the transpose, from the left block: `n_u = eg_L[u] − Σ_{v≥1} W3[v]·F(u,v)`.
All 14 predictions depend only on this block's interior and the neighbours' caches, so they are all
computed right after step 2. A row-0 prediction exists only if `A` exists; column 0 needs `L`.
The author credits the idea to Lepton and Lakhani. (My note: for a linear ramp across the boundary the
half-pixel condition is exact.)

### 6.2 Integer forms

One truncated division gives the prediction in eighths, `t = floor(8|n| / (724q))`, then

| name | definition | meaning |
|---|---|---|
| `predF` | `sgn(n)·floor((t+4)/8)` | integer prediction (quanta) |
| `predQ` | `sgn(n)·floor((t+1)/2)` | prediction in quarter quanta |
| `pb` | `clip(FL(round(5·predF/8)), 20)`; 21 = no prediction | 5/8 of the prediction, half octaves |
| `pbq` | `clip(FL(round(predQ/2)), 24)`; 25 = no prediction | FL of 2× the prediction (half-quantum units) |

The 5/8 (and the half-quantum `pbq`) are there because the raw prediction overshoots: the author measured
correlation 0.75 with the true value and a best linear factor of 0.61–0.65. Coding the residual from the
prediction instead of the value was tried and lost (76.08% vs 74.72% in the first model): it gives up
coding whether the value itself is zero.

### 6.3 `pcn`: how strong the edge's predictions are

Per edge, over its 7 predictions: `pcn = #(|predQ| ≥ 6) + #(|predQ| ≥ 40)` (≥1.5 quanta, ≥10 quanta), so
0..14; 15 = no across-neighbour. Computed exactly without division (`2|n| ≥ (2·PTH−1)·181·q`).

---

## 7. Steps 4–5: edges

### 7.1 Edge nonzero counts (row 0 first, then column 0)

Each count `cnt ∈ 0..7` is a 3-bit binary tree, MSB first, node `t = 1..7`.
`mix(sel = (et, t, NzB(n)) [2×8×11 sets], lr 6)` of 5 counters:

| input | index | notes |
|---|---|---|
| `ec1` | `[et][nzB][x][t]` | `x` = count on the same edge of the block *across* (row 0: `A`; column 0: `L`), 8 = absent |
| `ec2` | `[et][x][y][t]` | `y` = same edge's count of the block *along* (row 0: `L`; column 0: `A`) |
| `ec3` | `[et][cbk][nzB][t]` | `cbk` = this block's row-0 count when coding column 0; 8 when coding row 0 |
| `ecX` | luma: `[et][r1][min(nzB,7)][t]`; with `Y`: `2048 + [et][cntY][cntP or 9+r1][t]` | `r1` = interior nonzeros on the row/column next to the edge (`u=1` row / `v=1` column); `cntY`, `cntP` = nonzeros on the same edge of `Y` / `P` |
| `ecp` | `[et][pcn][nzB][t]` | prediction strength §6.3 |

`nzB = NzB(n)` (interior count). The two counts are stored per block (`rcnt`, `ccnt`).

### 7.2 Edge coefficients

Positions interleaved by frequency: `ep = 0..13`, even → row 0 at `v = ep/2+1`, odd → column 0 at
`u = ep/2+1`, i.e. `(0,1),(1,0),(0,2),(2,0),…`. An edge is skipped as soon as its remaining count `erem` is 0.
If `erem` equals the positions left `eleft`, the zero flag is implied.

**Context quantities**

| name | definition | range |
|---|---|---|
| `pb`, `pbq`, `predF` | §6.2 | |
| `a`, `l` | `\|A_k\|`, `\|L_k\|` | |
| `mbN` | `BitLen(a+l)` both present; `BitLen(2(a+l))` one; 19 none (clip 18) | 0..19 |
| `prevB` | `clip(BitLen(previous coefficient on the same edge),7)`; 7 for the first position | 0..7 |
| `ib` | `clip(FL(C(1,v)),11)` for row 0, `clip(FL(C(u,1)),11)` for column 0 (adjacent interior coefficient) | 0..11 |
| `el` | with `Y`: `clip(FL(Y_k),11)`; luma: `13 + clip(FL(ssum),12)` | 0..25 |
| `ec` | with `P`: `clip(FL(P_k),11)`; else `12 + clip(FL(\|across neighbour C_k\|),11)` if both `A` and `L` exist, else 24 | 0..24 |
| `erem`, `eleft` | nonzeros left on this edge, positions left incl. this | 0..7, 1..7 |

**Zero flag** — `mix(sel = (ep, erem, eleft) [14×8×8 sets], lr 4)` of

1. `ez6[ep][erem][eleft][min(pb,3)]`
2. `ezero4[ep][mbN]`
3. `ezLum[ep][el][min(pb,3)]`

**Exponent** (`i = 1..14`) — `mix(sel = (i−1, ep, min(erem',3)) [15×14×4 sets], lr 10)` where `erem'` = nonzeros
left on the edge *after* this one, of 7 counters:

1. `eexpo5[ep][ib][i]`
2. `eexpo1[ep][pbq][i]`
3. `eexpo2[ep][mbN][i]`
4. `eexpo3[pbq][prevB][i]`
5. `eexpo4[ep][nzB][i]`
6. `exLum[ep][el][i]`
7. `exCb[ep][ec][i]`

**Mantissa against the prediction.** `P = min(|predF|, 65536)`, or none. With the leading 1 and the bits
already decided, the value lies in `[x, x + 2^(j+1) − 1]`. For bit `j` the context is where `P` falls:

| `c5` | condition |
|---|---|
| 0 | `P < x` (below the open interval) |
| 1 | `P` in the lower half `[x, x+2^j)` |
| 2 | `P` in the upper half `[x+2^j, x+2^(j+1))` |
| 3 | `P` above |
| 4 | no prediction |

- first bit (`j = e−2`): `avg2(emant1[e][pbq], eMant[ep][e][j][c5])`
- other bits: `one(eMant[ep][e][j][c5])`

So the prediction steers every mantissa bit, a binary search toward `|predF|`.

**Sign.** `sg = S3(predF)` (1 if none).
`s1, s2`: luma: sign of the coefficient in the block *along* the edge and in the block *across* it
(row 0: `L_k`, `A_k`; column 0: `A_k`, `L_k`); chroma: `S3(Y_k)` and `S3(P_k)` (1 if none).
`rel = clamp(FL(4|x|) − pbq + 4, 0, 8)` (4 if no prediction): coded magnitude against the prediction's in
half octaves (equal magnitudes give 6).
`agr` = per-edge memory: 0 none yet, 1 last signed prediction agreed with the coded sign, 2 disagreed.

`avg2(esr[et][sg][pbq/2][rel], eSgn[ep][agr][sg][s1][s2][min(pb,2)])`

After the sign, if `sg ≠ 1`, `agr` is updated. Coded edges are dequantized into `F`.

---

## 8. Step 6: DC

### 8.1 Prediction from 16 boundary estimates

With all 63 AC known, each boundary pixel gives one estimate of the DC.
Condition per row `y` of the left boundary (top boundary: per column, transposed):

```
5·P_L(y,7) − P_L(y,6)  =  5·P(y,0) − P(y,1)
```

i.e. each side's edge pixel, extrapolated a quarter pixel outward with its own gradient (×4), must agree.
In coefficient terms:

```
W5[v] = 5B[v][0] − B[v][1]       E5[v] = 5B[v][7] − B[v][6]
KER_LEFT [u,v][y] = round(B[u][y]·W5[v] / 2896)     KER_RIGHT [u,v][y] = round(B[u][y]·E5[v] / 2896)
KER_TOP  [u,v][x] = round(B[v][x]·W5[u] / 2896)     KER_BOTTOM[u,v][x] = round(B[v][x]·E5[u] / 2896)
```

The DC adds `KER_LEFT[0,0][y]·F00 = 4·2896·F00` to every left value, so

```
est_y = trunc( (px_L[y] − Σ_{(u,v)≠(0,0)} KER_LEFT[u,v][y]·F(u,v)) / 4 )   ≈ 2896·F00
px_L[y] = Σ_{all} KER_RIGHT[u,v][y]·F_L(u,v)      (cached when L was coded, DC included)
```

8 estimates from `L`, 8 from `A`. Then a trimmed mean:

| estimates | kept | `lo`, `hi` | divisor |
|---|---|---|---|
| 16 | middle 10 (drop 3 smallest, 3 largest) | 4th smallest, 4th largest | `10·2896·q0` |
| 8 | middle 6 (drop 1 each end) | 2nd smallest, 2nd largest | `6·2896·q0` |
| 0 | — | — | `pred = 0` |

`T` = sum of the kept estimates. In eighths: `t = floor(8|T| / (count·2896·q0))`,
`pred = sgn(T)·floor((t+4)/8)` (clamped to ±32767),
`frac = sgn(T)·(t − 8·floor((t+4)/8)) + 4` ∈ 0..8: `frac − 4` is the unrounded prediction minus `pred` in
eighths (4 when clamped or absent).
Spread: `dctx = clip(FL(round(4(hi−lo)/(2896·q0))), 26)` (spread in quarter quanta, half octaves); 27 = no
neighbours.

(Partial sorting by a pruned Batcher network / bitonic SIMD network; only the order statistics matter.)

On a linear ramp of slope `s` across the boundary, this quarter-pixel condition predicts a step of `s/2`,
not `s` (my derivation): a deliberate compromise between "boundary pixels equal" and full gradient
continuity. The half-pixel edge condition of §6.1 is exact for ramps.

### 8.2 Residual `r = C[0] − pred`, Z-E-M-S

**Context quantities**

| name | definition | range |
|---|---|---|
| `dctx` | spread bucket, §8.1 | 0..27 |
| `d3` | `0` if `dctx<4`, else `min((dctx−4)/3, 7)` | 0..7 |
| `frac` | §8.1 | 0..8 |
| `rb2` | `clip(sz_A + sz_L, 19)`, `sz = clip(FL(r),15)` stored per block | 0..19 |
| `nbs` | number of neighbours (`A`, `L`) present | 0..2 |
| `nsg` | `3·sgc(r_A) + sgc(r_L)` | 0..8 |
| `dX`, `dS` | other component's DC residual at this block (`P` for Cr, else `Y` for a chroma with luma mapping): `dX = 1 + sz`, `dS = sgc`; `0, 0` if none (luma) | 0..16, 0..2 |
| `gl`, `ga` | `S3(C_L[0] − pred)`, `S3(C_A[0] − pred)`: which side of the prediction the neighbours' DCs are; 1 if absent | 0..2 |

**Zero flag** — `mix(sel = dctx [28], lr 6)`:
`dcZero[dctx]`, `dzf[rb2][|frac−4|]`, `dz3[nzB][d3]`, `dz4[dctx][nbs]`, `dzX[dctx][dX]`.

**Exponent** (`i = 1..16`) — `mix(sel = i−1 [17], lr 6)`:
`dcExpo[dctx][i]`, `dx2[rb2][i]`, `dx3[nzB][d3][i]`, `dx4[dctx][nbs][i]`, `dxX[d3][dX][i]`.

**Mantissa**: first bit `one(dcMant1[e][dctx])`, rest `one(dcMant[e][j])`.

**Sign**: `avg2(dsf[dctx/2][frac][gl][ga], dsX[nsg][frac][dS])`.

Stored per block: `clip(FL(r),15) | sgc(r) << 4` (read by `rb2`, `nsg`, and by later components as `dX/dS`).

### 8.3 Step 7: what a block leaves behind

| state | content | used by |
|---|---|---|
| `nzc` | interior count `n` | step 1 of `A`/`L`/`AL`/`AR` successors; chroma's `lz` (whole component, per band) |
| `rcnt`, `ccnt` | row-0 / column-0 counts | step 4 of successors, `cbk` |
| `dcr` | DC residual size + sign | §8.2 of successors and of later components |
| right cache | `eg[u] = Σ_v E3[v]·F(u,v)`, `px[y] = Σ KER_RIGHT·F` | block to the right (column-0 predictions, left DC estimates) |
| bottom cache | `eg[v] = Σ_u E3[u]·F(u,v)`, `px[x] = Σ KER_BOTTOM·F` | block below (row-0 predictions, top DC estimates) |

Both caches are sums over the nonzero coefficients only (per-position kernels, SIMD in the C build), modulo 2^32.

---

## 9. Raw bytes (header stream)

- Length: 32 direct bits. In libpja, one extra bit says the abbreviated-JPEG tables given by the host were
  cut from right after the SOI.
- Each byte MSB first through a 255-node binary tree, three counters per bit:
  - order 0: `o0[node]`
  - order 1: `o1[c1][node]`
  - order 2: `o2[h(c2,c1)][node]`, `h = ((c2<<8 | c1) · 2654435761 mod 2^32) >> 18` (14 bits; 4M counters)
- Mixed by one mixer, `sel` = bit index (8 sets), `lr 6`, initial weights 1/4. The fourth input is
  `stretch(32768) = 0`, so in effect the mix has three inputs (my observation; the v7 coefficient mixers use
  a constant of 384, v5's 131).
- Tables reset to fresh after each use: no statistics carry over between files or between the header
  streams of a file's parts.
- Then one direct bit per scan: the padding bit.

---

## 10. Lossless JPEG (SOF3): the samples model

Lossless JPEG has no coefficients; its samples (after the point transform, on the MCU grid) go through the
JPEG-LS samples model (`CodeJlsBand`). The JPEG's own predictor `Ps` is irrelevant: the model sees samples.
`Compress` codes MED and the blend side by side and keeps the smaller (also against coding the file as bytes).

**Order**: bands of `total samples / 2^20` (≤16, ≤ rows), fresh models per band; without subsampling, row by
row with the components interleaved per row; with subsampling, each component's band rows in turn.

**Neighbours** `a = W`, `b = N`, `c = NW`, `d = NE`; missing `b` → `a` (or `2^(bits−1)` at a band's
first sample), missing `a`/`c`/`d` → `b`. Band boundaries cut "above".

**Gradient context** (T.87): `ctx = (Q(d−b)·9 + Q(b−c))·9 + Q(c−a)` with T.87's default thresholds, sign
folded into `sgn`: 365 contexts, separate per class `cls` (first component / others).

**Prediction**:
- MED: `MED(a,b,c)`.
- Blend (model byte 2): 8 predictors `MED, W, N, W+N−NW, (W+N)/2, (W+NE)/2, N+(NE−NW)/2, W+(NE−NW)/2`
  (clamped); each weighted `2^40/(1+e)^2`, `e` = sum of that predictor's absolute errors at `W, N, NW, NE`;
  weighted mean, rounded.
- Then LOCO-I bias: `px += sgn·C[cls][ctx]`, clamp; `A/B/C/N` updates per T.87 A.12–A.13 (halving at N=64).
- Residual `e = (x − px)·sgn`, wrapped into `[−range/2, range/2)`.

**Contexts** (`act = clip(FL(A/N),23)` context mean |residual|; `nbb = clip(FL(|e_W| + |e_N|),23)`;
`first = clip(FL(e of component 0 at this column),23)` for later components when not subsampled, else 24;
`bi = cls·24 + act`). These use the v5 mixer (constant 131, equal initial weights, lr 6):

| decision | inputs | selector |
|---|---|---|
| zero | `z1[bi]`, `z2[cls][ctx]`, `z3[cls][nbb][min(act,3)]`, `z4[first][act]` | `bi` |
| exponent `k = 1..17` | `x1[bi][k]`, `x2[cls][ctx][k]`, `x3[cls][nbb][k]`, `x4[first][k]` | `(cls, k)` |
| mantissa | first bit `m1[k][act]`, rest `mm[k][j]` | — |
| sign | `sg[bi][S3'(e_W) + 3·S3'(e_N)]` (0 zero, 1 neg, 2 pos) | — |

---

## 11. Appendix A: the v5 models (zpaq-std's frozen ZPAQL; still read by `pja x`)

Stream version 5 (full model) is what the zpaq-std plugin's ZPAQL decoders implement. Same predictions
(§6.1, §8.1 with differences below), different decision structure:

| element | v5 full | v7 |
|---|---|---|
| interior count | 6-bit binary tree, node-indexed: `mix(nz1[ctx][node], nz2[za][zb][node], nz3[lz][ctx][node])`, sel = bit | unary bit length + 2-counter low bits, adds `c4` |
| interior zero | 5 inputs: `zero5[k][lz][rb]`, `zero1[k][rb][mbN]`, `zero2[k][mbI][min(mbN,3)]`, `zero3[k][ratio16]`, `zero4[kb][mbS][rb]`; sel `k` | 4 inputs, §5.2 |
| interior exponent | `expo1[kb][mbN]`, `expo2[kb][mbI]`, `expo3[kb][rb]`, `expo4[mbS]`; sel `(i−1, kb)` | 5 inputs, sel adds `ratio` |
| interior mantissa | `mant1[e][kb]`, rest `mant[e][j]` (shared with edges) | §5.4 |
| interior sign | `one(sign[kb][S3(A_k)][S3(L_k)])`, luma and chroma | direct / co-located `Y`, `P` |
| edges | no counts: a zero flag at each of the 14 positions: `ezero5[ep][ib][min(pb,3)]`, `ezero1[ep][pb]`, `ezero2[ep][nzB]`, `ezero3[ep][prevB][pb]`, `ezero4[ep][mbN]`; sel `ep` | counts first, then flags with `erem/eleft` |
| edge exponent | `eexpo5[ep][ib]`, `eexpo1[ep][pb]`, `eexpo2[ep][mbN]`, `eexpo3[pb][prevB]`, `eexpo4[ep][nzB]`; sel `(i−1, ep)` | 7 inputs, `pbq` |
| edge mantissa | `emant1[e][pb]`, rest shared `mant` | interval-vs-prediction contexts |
| edge sign | `one(esign[et][sg][pb])` | `avg2` of two, §7.2 |
| edge prediction | integer `predF` only | also `predQ`, `pcn` |
| DC mean | middle half (8 of 16, 4 of 8) | middle 10 / middle 6 |
| DC spread | `max − min` in whole quanta, 24 buckets | 4th-smallest..4th-largest in quarter quanta, 28 |
| DC contexts | zero: `dcZero[ctx]`, `dz2[rb2]`, `dz3[nzB][ctx/3]`, `dz4[ctx][nbs]`; exponent the same 4; sign `one(dcSign[ctx])` | adds `frac`, `gl/ga`, other component |
| mixer | constant `stretch(0.625)=131`, equal initial weights, lr 6 everywhere | 384, 4/3 shares, per-decision lr, larger selectors |

**v5 fast model**: no mixer; each decision is one counter in a joint context (pairs chosen by per-image KT
code-length estimates), averaged (`avg2`) with one full-model counter for the four largest decisions:

| decision | luma | chroma |
|---|---|---|
| interior count | `nz2[za][zb][node]` | `nz3[lz][ctx][node]` |
| interior zero | `avg2(fz[k][rb][mbS], zero1[k][rb][mbN])` | `avg2(fz[k][rb][mbN], zero4[kb][mbS][rb])` |
| interior exponent | `avg2(fx[kb][rb][mbS][i], expo1[kb][mbN][i])` | same |
| edge zero | `avg2(fez[ep][nzB][prevB][pb], ezero5[ep][ib][min(pb,3)])` | same |
| edge exponent | `avg2(fex[ep][nzB][pb][prevB][i], eexpo5[ep][ib][i])` | `avg2(fex[ep][pb][nzB][i], eexpo5[ep][ib][i])` |
| DC zero / exponent | `one(fdz[rb2][ctx][nbs])` / `one(fdx[ctx][nbs][i])` | same |
| mantissas, signs | as the full model | |

---

## 12. Appendix B: v7 table inventory (per model instance)

| table | dims | decision |
|---|---|---|
| `nz2`, `nz3`, `nz4` | 11·11·64, 12·11·64, 12·12·8 | interior count unary (only 6–7 slots of each 64-row used) |
| `nzm1`, `nzm2` | 11·8·8, 12·8·8 | interior count low bits |
| `zero2`, `zero4`, `zLum`, `zCb` | 64·20·4, 11·20·9, 64·28·9, 64·28·9 | interior zero |
| `expo3`, `xPos`, `xRow`, `xLum`, `xCb` | 11·9·16, 64·20·16, 11·16·16, 11·28·16, 11·28·16 | interior exponent |
| `mant1`, `mFirst`, `mRest` | 16·11, 16·20·16, 11·256 | interior mantissa |
| `iSign` | 64·9 | chroma interior sign |
| `ec1`, `ec2`, `ec3`, `ecX`, `ecp` | 2·11·9·8, 2·9·9·8, 2·9·22·8, 2048+2·9·18·8, 2·16·11·8 | edge counts |
| `ez6`, `ezero4`, `ezLum` | 14·8·8·4, 14·20, 14·26·4 | edge zero |
| `eexpo1..5`, `exLum`, `exCb` | 14·26·16, 14·20·16, 26·8·16, 14·11·16, 14·12·16, 14·26·16, 14·26·16 | edge exponent |
| `emant1`, `eMant` | 16·26, 14·16·16·5 | edge mantissa |
| `esr`, `eSgn` | 2·3·26·9, 14·3^5 | edge sign |
| `dcZero`, `dzf`, `dz3`, `dz4`, `dzX` | 28, 20·5, 11·8, 28·3, 28·17 | DC zero |
| `dcExpo`, `dx2`, `dx3`, `dx4`, `dxX` | 28·16, 20·16, 11·8·16, 28·3·16, 8·17·16 | DC exponent |
| `dcMant1`, `dcMant` | 18·28, 18·16 | DC mantissa |
| `dsf`, `dsX` | 14·9·3·3, 9·9·3 | DC sign |

About 183 K counters (~730 KB at 4 bytes) and 3.5 K weight sets of 8 lanes (~110 KB) per instance as
allocated; two instances (luma, chroma) per band.

| mixer | inputs + const | selector | sets | lr |
|---|---|---|---|---|
| interior count | 3+1 | unary step | 6 | 6 |
| interior zero | 4+1 | `k` | 64 | 4 |
| interior exponent | 5+1 | `(i, kb, ratio/2)` | 1485 | 6 |
| edge count | 5+1 | `(et, node, nzB)` | 176 | 6 |
| edge zero | 3+1 | `(ep, erem, eleft)` | 896 | 4 |
| edge exponent | 7+1 | `(i, ep, min(erem',3))` | 840 | 10 |
| DC zero | 5+1 | `dctx` | 28 | 6 |
| DC exponent | 5+1 | `i` | 17 | 6 |

---

## 13. Notes

From `doc/CODEC.md` (author's measurements, 30 photos, at an intermediate v7 state): ideal cost by decision
kind, interior zero flags 1311 KB, interior exponents 1285 KB, interior signs 1060 KB (direct), interior
mantissas 788 KB, interior counts 442 KB, edge exponents 1019 KB, edge mantissas 861 KB, edge signs 632 KB
(0.86 bit each), edge counts 583 KB, edge zero flags 321 KB, DC 678 KB. Cross-component sign contexts
(chroma signs by `Y`/`P` sign) were the largest single later gain (−82 KB on those 30 photos). The author's
yardstick, the paq8px-based TCIJ, was 5.7–8.9% smaller than the v5 full model at about 30× the time.

My own observations from reading the code (not the author's):

- `min(pb,3)` in `ez6`/`ezLum` and `min(mbN,3)` in `zero2` fold "no prediction" / "no neighbour" (21 / 19)
  into the top bucket, so those cases share counters with "large".
- `nz2`/`nz3` keep v5's 64-wide node stride while v7 uses 6 slots per row: memory/cache only, no effect on
  the stream.
- All mantissa bits below the first are modelled by position only (no magnitude/neighbour context), except
  the edge mantissa's prediction-interval context, which is where the author found them worth modelling.
- Luma interior signs carry no context at all. Per the author's notes, v5's sign model (by the `A`/`L`
  signs) cost 0.998 bit per sign; richer contexts (neighbour signs, in-block signs, rank-1 votes
  `sgn F(u,v′)F(u′,v)F(u′,v′)`) were worth at most ~1% of the sign cost and were dropped for time.
