# komla-jpeg: compression algorithms

What `komla-jpeg.cpp` does to a file. Names in `code` are identifiers in the source; the section
names (`format`, `huff`, ...) are its `// ===== name =====` markers and the prefixes of its
`.inc` files, listed at the end. The
constants are the ones in the code.

## 1. Overview

A JPEG file stores quantized DCT coefficients with Huffman codes. komla-jpeg removes the Huffman
layer, codes the coefficients with adaptive models that look at the neighbouring blocks and the
other colour components, and keeps the few bits that the coefficients do not determine, so that
the decoder can run the JPEG's own Huffman encoder again and get the same bytes. Nothing is
decoded to pixels and re-encoded: the quantized coefficients are kept exactly, and the restored
file is checked against a CRC-32 of the original.

Compression:

1. `parse` splits the file into marker segments (the *header blob*), the entropy-coded scan
   data, and the bytes after the end-of-image marker (the *trailer*).
2. The scans are Huffman-decoded into coefficient planes; what a different encoder could have
   written differently is recorded as *side information*.
3. Every scan is regenerated from the coefficients and the side information and compared with
   the input. A difference, or anything the parser does not support, stores the file with a
   byte model instead, so `c` accepts any file.
4. The image is cut into *stripes* of whole MCU rows. Each stripe's coefficients are coded with
   the model of the chosen level, every stripe from the same initial state.
5. Header blob, trailer and side information are coded, and the container is written.

Decompression decodes the stripes, Huffman-encodes the scans with the stored choices, puts the
header bytes around them and checks length and CRC.

The three levels share steps 1–3 and differ in the rest:

| | `-1` fast | `-2` strong (default) | `-3` maximum |
|---|---|---|---|
| container mode | 3 | 5 | 2 |
| a coefficient is | one symbol of an adaptive distribution, plus raw bits | the same | a chain of binary decisions (zero, exponent, mantissa, sign) |
| probability from | one context | the mean of 2–3 contexts; linear prediction; other components | 16 hashed contexts and 4 other inputs, two layers of mixers, 3 APMs; online least squares |
| entropy coder | two interleaved rANS states | the same | binary range coder |
| initial statistics | priors (347 kB) | priors (1.4 MB) | none |
| blocks per stripe | 2^15 | 2^16 | 2^17 |
| header bytes | order-1/0 bit model or light CM; thumbnails as nested JPEGs | the same | byte CM model |
| model memory | 0.55 MB | 3.7 MB + row tables | 68 MB |

Output sizes of this build (bytes, and percent of the original):

| file | original | `-1` | `-2` | `-3` |
|---|---|---|---|---|
| A10.jpg, 1152x864, 4:4:4 | 842,468 | 659,096 (78.2%) | 635,573 (75.4%) | 625,807 (74.3%) |
| big_420.jpg, 4096x3072, 4:2:0 | 1,410,319 | 928,400 (65.8%) | 860,013 (61.0%) | 819,382 (58.1%) |
| a10_prog_420.jpg, progressive | 168,524 | 135,626 (80.5%) | 129,885 (77.1%) | 130,327 (77.3%) |

`-3` takes about 20 times the time of `-2`, and `-2` about twice that of `-1` (README, Speed).
`-3` has no priors; on the small third file it is not smaller than `-2`.

## 2. The JPEG layer (`format`, `huff`)

### 2.1 Accepted input

Baseline, extended sequential and progressive Huffman JPEGs (SOF0, SOF1, SOF2) with 8-bit
samples, 1 to 4 components, sampling factors 1 to 4, at most 10 blocks per MCU of an interleaved
scan, one frame, restart markers in order, an EOI marker, at most 2^22 blocks over all components
(`MAX_BLOCKS`) and less than 4 GiB. Everything else is stored: arithmetic coding, lossless and
hierarchical processes, 12-bit samples, DNL, truncated files, damaged Huffman data.

### 2.2 Header blob, scans, trailer

The header blob is the input without the entropy-coded data: every marker segment verbatim (APPn
with Exif, ICC and XMP, DQT, DHT, SOF, DRI, the SOS headers, COM) up to and including EOI. A
scan's data runs from the end of its SOS segment to the next marker that is not a restart
marker or a stuffed `FF 00`. The trailer is whatever follows EOI: cameras append previews and
depth maps there.

### 2.3 Coefficients

`decode_scans` (`ScanDec` for one scan, fed MCU rows) decodes with a 9-bit lookup table per
Huffman table (`LOOK_BITS`) and applies the progressive scans (spectral selection, successive
approximation, end-of-band runs, refinement) to the same planes: per component `pw` x `ph`
blocks of 64 `i16` in natural order, `pw` and `ph` including the padding of interleaved MCUs. The
models code these final coefficients, not the individual scans. `coverage` tells them which
components have DC or AC coded by any scan and over which block extent; the rest is not coded
and stays zero.

### 2.4 Side information

A Huffman-coded scan is not a function of its coefficients alone. Three things are free:

* **Padding bits.** At every flush (before each restart marker and at the end of the scan) the
  last byte is filled up. libjpeg fills with ones; some encoders do not.
* **Garbage.** Bytes between the final flush and the next marker.
* **End-of-band runs** of progressive AC scans. Blocks that have nothing to code in a band are
  counted in a run (EOBRUN), which the encoder may end at any block. libjpeg ends it only when
  it must: at 0x7FFF blocks, before a block that emits a symbol, at a restart, and in refinement
  scans when more than 937 correction bits are buffered. At every end-of-band event after which
  the run could continue (the next block of the interval emits no symbol, the run is below
  0x7FFF) there is one binary choice: does the run end here.

`decode_scans` records them in a `ScanSide` per scan: the padding bits of each flush, the
garbage bytes, and for each end-of-band event whether the run ended there.

### 2.5 Regeneration

`m_encode_scan` (`format`) is the reference Huffman encoder: it follows libjpeg's rules and asks
a `SideCoder` at each free choice. The compressor accepts a file only if this reproduces every
scan byte for byte; otherwise it is stored ("scan data cannot be reproduced exactly from its
coefficients"), e.g. if a block ends with zero-run symbols before its end-of-block symbol, which
this encoder, like libjpeg, never writes.

The fast and strong modes use the encoder of `huff`, which writes the same bytes faster: it walks
the nonzero coefficients of a block through a 64-bit mask in zigzag order instead of testing all
64, writes each code together with its value bits (`Codes`: code and length in one word), and
moves whole 32-bit words to the output when they hold no 0xFF byte. It works by MCU rows
(`SeqScan`, `ProgScan`), so the decoder turns each MCU row into scan bytes as soon as its
coefficients are decoded and keeps only a ring of two MCU rows per component.

### 2.6 Coding the side information

* **`-3`**: the choices are coded in the order the scan encoder asks for them, with the binary
  range coder and a few adaptive contexts shared by all scans; a context's probability is the
  Krichevsky–Trofimov estimate (2·n1 + 1)/(2·(n0 + n1) + 2). Padding: one flag "all ones", else
  the bits raw. End of band: one bit, in the context of whether libjpeg's rule would end the
  run. Garbage: one flag, then a 32-bit length and the bytes raw.
* **`-1`, `-2`**: per scan a `Side` in plain varints, readable before any coefficient: the
  length of the scan data; the padding values (none if all were ones); the garbage; the numbers
  of the end-of-band events decided against libjpeg's rule (`eob_flips`, as differences); and for
  a sequential scan the encoder's state at every stripe boundary (`SeqState`: byte offset,
  pending bits, the DC predictors), so that a stripe's part of a scan can be written without
  the stripes before it.

For a JPEG written by libjpeg the side information is a few bytes per scan.

## 3. Containers (`mod`)

Multi-byte integers are little-endian, `varint` is LEB128.

```
"KMLA" | 'J' | version | mode | varint original length | CRC-32 of the original file
```

| mode | content |
|---|---|
| 0 `MODE_RAW` | the original bytes |
| 1 `MODE_CM` | the original bytes coded with the byte model `BModel` (`-3` fallback) |
| 2 `MODE_JPEG` | maximum model |
| 3 `MODE_FAST` | fast model |
| 4 `MODE_BYTES` | the original bytes coded with `encode_bytes` (`-1`/`-2` fallback) |
| 5 `MODE_STRONG` | strong model |

Version is 1; a `-1`/`-2` container written with `-z` (section 10) has version 2.

```
mode 2:    varint blob length | varint coded length | header blob (BModel)
           varint trailer length | varint coded length | kind | trailer
           varint side length | side information (range coder)
           varint stripe count | varint length of every stripe but the last | stripes

mode 3, 5: varint blob length | varint coded length | header blob (encode_blob)
           varint trailer length | kind | varint coded length | trailer
           varint side length | side information (per scan, section 2.6)
           varint stripe count | per stripe: varint rANS length, varint raw length | stripe data
```

**Stripes** are bands of whole MCU rows of equal height (the last may be shorter). Their number
is ceil(blocks / target), but no more than the number of MCU rows and no more than 64 (`-3`) or
256 (`-1`, `-2`); the target is 2^17 blocks at `-3` (`STRIPE_BLOCKS`), 2^15 at `-1`
(`FAST_STRIPE_BLOCKS`) and 2^16 at `-2` (`STRONG_STRIPE_BLOCKS`: its larger model needs more data
to adapt). A stripe has its own model and its own coder streams, so stripes do not depend on
each other; this tool codes them one after another.

**Trailer.** If the bytes after EOI are a JPEG themselves, they are compressed as a complete
nested container when that is smaller (kind 1 in mode 2, kind 2 in modes 3 and 5); otherwise with
the byte model (kind 0: `BModel` in mode 2, `encode_bytes` in modes 3 and 5). Containers nest at
most 16 deep in modes 3 and 5 (`MAX_DEPTH`). Mode 2 has no limit: a file of N concatenated JPEGs
becomes a container N deep, and each level codes the rest of the file with `BModel` once more to
compare the sizes, so the time grows with N squared.

**Header blob in modes 3 and 5** (`encode_blob`). JPEG pictures inside the blob (thumbnails in
Exif and Photoshop segments, often the same one twice) are searched for at `FF D8 FF` (up to 16
candidates); one that parses and gets smaller is coded as a nested container, a repeated one as
the index of the earlier copy. The remaining bytes are coded with `encode_bytes` or with the
light context-mixing model `Lite`, whichever is smaller.

**Fallback.** If analysis fails at any point, or a value cannot be represented by the model (a
DC difference of 2^15 or more, which only damaged data produces), the file is stored in mode 1
or 4, or in mode 0 if that is not larger.

## 4. Entropy coders

### 4.1 Interleaved rANS (`root`: `RansEnc`, `RansDec`) — levels 1 and 2

Range ANS with 15-bit probabilities (`PROB_BITS`), 32-bit states kept at or above 2^16
(`RANS_L`), renormalized by 16-bit words.

* **Two states.** Symbol i uses state i mod 2, so the decoder has two dependency chains that the
  CPU runs side by side.
* **Encoder.** The model runs forward and the coder only buffers each symbol's interval, as
  `start | (freq − 1) << 16` in one word. Once 2^18 symbols (`CHUNK`) are buffered, the chunk
  ends at the next block and is encoded backwards: if x ≥ freq·2^17 the low 16 bits of x are
  written out, then x = (x / freq)·2^15 + x mod freq + start. The division is a multiplication
  by ceil(2^64 / freq) from a table (`reciprocals`). A chunk is its number of blocks, the two
  final states and the words, in the order the decoder reads them.
* **Decoder.** slot = x mod 2^15; the symbol is the interval that holds the slot;
  x = freq·(x >> 15) + slot − start; if x < 2^16, x = x·2^16 + the next word (done without a
  branch).
* **Symbol search without division or table.** A distribution is 16 `u16` cumulative
  frequencies (section 4.2); the symbol is the number of them at or below the slot, minus one:
  one vector comparison and a bit scan (SSE2 in two halves, AVX2 in one).
* **Binary decisions** go through the same states with P(0) as a 15-bit number.
* **Raw bits.** Signs and low mantissa bits that are close to random are written to a second
  byte stream, 1 to 24 bits at a time, most significant first, without a model.

A stripe is the pair (rANS bytes, raw bytes). An encoder that meets a value it cannot represent
sets `bad`, and the file is stored; a decoder that reads more than 8 bytes past either stream
reports a corrupt file.

### 4.2 Adaptive distributions and bits (`root`: `Cdf`, `Bit`)

`Cdf` holds up to 15 symbols as cumulative frequencies out of 2^15: `c[0] = 0`, symbol s covers
`c[s]..c[s+1]`, entries past the alphabet are 2^15. Every symbol keeps a frequency of at least 1.

* Initial state from weights w: `c[j] = floor(acc·(2^15 − n) / total) + j` with
  acc = Σ (w_i + 1) over i < j.
* Update after symbol s: every entry moves towards a target by `(target − c[j]) >> shift`. The
  target of entries up to s is j, of the others 2^15 − (n − j): the distribution moves towards
  "always s" while each symbol keeps one unit. All 16 entries are updated by one or two vector
  operations.
* The shift grows with the number of updates the distribution has had, so a new context learns
  fast and an old one is stable. Fast model: floor(log2(n + 2)) + 1, from 3 to 8, the count
  stopping at 126. Strong model: 3, then one more from 6, 14, 50, 120 and 180 updates on
  (`S_SHIFT`), with the step rounded away from zero so that the targets are reached.

A binary probability is P(0) as a `u16` in [1, 2^15 − 1], starting at 2^14, updated by
`p += (target − p) >> shift`. Fixed-rate bits use shift 6 (fast) or 4 (strong); *counted* bits
(`CountedBits`) use floor(log2(n + 2)) + 1 between 4 and 8 with their own update count.

### 4.3 Binary range coder (`coder`) — level 3, the byte models, the side information of mode 2

An LZMA-style coder: 32-bit range, 64-bit low with carry propagation through a cached byte and a
count of pending 0xFF bytes, renormalization by bytes while the range is below 2^24. A decision
takes P(1) as 16 bits: `bound = (range >> 16)·p1`; a 1 keeps the part below the bound, a 0 the
rest. The models clamp probabilities to [16, 65520]. Raw bits are decisions with p = 1/2.

## 5. What the three coefficient models have in common

### 5.1 Order inside a block

JPEG codes a block in zigzag order. The models use an order chosen for prediction (u: horizontal
frequency, v: vertical frequency):

1. the number of nonzero coefficients among the 49 *interior* ones (u ≥ 1 and v ≥ 1);
2. the interior coefficients in zigzag order, until that many nonzero ones are coded;
3. the first row (u = 1..7, v = 0), then the first column (u = 0, v = 1..7): each *edge*'s
   nonzero count, then its coefficients;
4. DC.

The edges and DC come last because they are what pixel continuity predicts. For a horizontal
frequency u, the block's top pixel row is Σ_v X(u, v)·C_v(0) and the bottom row of the block
above is Σ_v A(u, v)·C_v(7), where C_v(x) is the DCT basis function v at sample x. Asking that
the two agree and solving for the one unknown X(u, 0), once the interior coefficients X(u, v ≥ 1)
are known, gives a prediction with sign for every coefficient of the first row; the block to the
left gives the first column in the same way. DC follows from both neighbours once all AC
coefficients are known.

At the border of the image or of the stripe a missing neighbour gives no prediction (in the
magnitude contexts the other neighbour, or zeros, stand in for it). Nothing is predicted across
a stripe boundary.

### 5.2 Magnitude classes (levels 1 and 2)

A coefficient is a *token* plus low bits. The token includes the top mantissa bit: each octave is
split in two.

| token | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| magnitudes | 0 | 1 | 2 | 3 | 4–5 | 6–7 | 8–11 | 12–15 | 16–23 | 24–31 | 32–47 | 48–63 | 64–95 | 96–127 | ≥ 128 |
| low bits | – | 0 | 0 | 0 | 1 | 1 | 2 | 2 | 3 | 3 | 4 | 4 | 5 | 5 | escape |

Token 14 is followed by the bit length e (8 to 15) as one of 8 symbols and e − 1 low bits. `TMAG`
gives each token a typical magnitude; the magnitude estimates inside a block use it, so they do
not wait for the raw bits.

### 5.3 Block order and classes

Levels 1 and 2 code a stripe by MCU rows, inside an MCU row component after component, so a
chroma block is coded after the luma blocks at the same place. Level 3 codes all of a stripe's
first component, then the second, and so on. Statistics are kept in two classes: the first
component ("luma") and the others ("chroma").

## 6. Fast model (`fast`, level 1)

One `FModel` per stripe: 11 tables of distributions and bits, each indexed by a small context
computed from the block's neighbours. Per symbol the decoder does one table lookup, one vector
search and one vector update.

**Interior count** (0..49): two symbols, n >> 3 of 7 and n & 7 of 8 (the second also in the
context of the first). Context: class, the bucket (`NZB`, 16) of the mean of the counts above and
to the left, and for chroma the bucket (4) of the mean count of the luma blocks at the same
place.

**Interior coefficients.** Each position has a magnitude estimate

```
est = 2·(|above| + |left|) + |above-left| + |above-right|       (the same coefficient there)
    + Σ TMAG[token]·weight over coefficients of this block coded before it
```

where a coded coefficient adds to the positions to its right and below (weight 2), diagonally
below-right, two to the right, two below, and to the next one on its anti-diagonal (weight 1)
(`FWD`).

* zero flag: a counted bit in the context (class, bucket of the nonzero coefficients left to code
  (`REMB`, 12), position (49), bucket of the estimate (`EQ`, 14 steps of about 1.45x));
* nonzero: token − 1 of 14 symbols in the context (class, remaining-count bucket (`REM8`, 8),
  anti-diagonal zone (`IZE`, 8), estimate bucket);
* sign and low bits raw.

The loop stops when the count is used up, so the zeros after the last nonzero coefficient cost
nothing.

**Edges** (first row, then first column). Count 0..7 as one symbol in the context (class, edge,
bucket of the interior count, mean count of that edge in the neighbours). Then for each position
while nonzero ones remain:

* prediction p from continuity (section 5.1), with each side's profile extrapolated linearly by
  half a sample to the boundary (`EDGE_FAR`, `EDGE_NEAR`), rounded to quantization steps;
* zero flag: counted bit in the context (class, edge, position, remaining count up to 4, bit
  length of |p| (8), bucket of 2·|the interior coefficient next to it| + |the next one inwards| +
  the previous edge coefficient (`AQ`, 6), bucket of the same coefficient above and to the left
  (`BEQ`, 4));
* token − 1 in the context (class, edge, position zone (4), token of |p|, and the last two
  buckets);
* if p ≠ 0: one bit "the sign differs from p's" (context: token of |p|, difference of the coded
  and the predicted token clamped to ±3, sign of p), and the top mantissa bit by where |p| falls
  in the token's range; the lower bits raw. If p = 0: sign and low bits raw.

**DC.** From each neighbour, the DC that makes the block's mean edge column (row) continue the
neighbour's last column (row), with 3/4 of the linear extrapolation (`DC_G`). Prediction: the
mean of the two (or the one there is, or 0). The difference is coded as a token of 15 symbols in
the context (class, bit length of the two predictions' disagreement, bucket of the block's AC
count, bucket of the neighbours' DC tokens), sign and low bits raw.

Per block the model keeps four bytes for its right and lower neighbours (`FInfo`: the three
counts and the DC token).

## 7. Strong model (`strong`, level 2)

The fast model's structure and coder, with more prediction and more context. One `SModel` per
stripe.

### 7.1 Averaged distributions

A symbol is coded with the mean of two or three distributions chosen by different contexts;
afterwards each of them is updated with the symbol on its own. A specific context and a general
one complement each other: the general one has seen data where the specific one has not. The
forms:

| | mean | used for |
|---|---|---|
| `sym2` | (a + b)/2 | interior count (high part), DC |
| `sym2w` | a + (b − a)·w | interior count (low part), edge counts |
| `mean3b` | a/4 + 5b/8 + c/8 | interior magnitudes |
| `mean_mix` | (a + b + (c − b)·w)/2 | edge magnitudes |
| `bit2` | (p + q)/2 or p/4 + 3q/4 | zero flags of the edges, mantissa bits |

The weights w are adapted (`Walk`, one per group of contexts, starting at 1/2): a symbol with
frequency f and t in the two distributions and p in the mean costs about (t − f)/p less per unit
of weight, so w moves by that gradient, scaled by 2^-8 (`PAIR_SHIFT`) or 2^-7 (`EMAG_SHIFT`), with
p rounded up to a power of two. Means are rounded up so that every symbol keeps a frequency.

### 7.2 Interior coefficients

Count and zero flags as in the fast model, the count with a second context (the larger and the
smaller of the neighbours' counts), the chroma count by the count of the earlier chroma
component's block or of the luma blocks at the same place. The zero flag is skipped when all
remaining positions must be nonzero.

For a nonzero coefficient the model first predicts its **value**, as a linear combination of 10
inputs (`NLSW`), all in dequantized units:

1. the frequency-u profile of the block above at its last pixel row, Σ_g A(u, g)·C_g(7);
2. the gradient of that profile at the last rows, Σ_g A(u, g)·(C_g(7) − C_g(6));
3. and 4. the sums of this block's coefficients already coded in column u, over even and over
   odd rows;
5. to 8. the same four for row v and the block to the left;
9. and 10. for chroma, the same coefficient in the earlier chroma component and in the luma
   reference (section 7.5), scaled by the recent ratio of magnitudes.

The weights (2 classes x 49 positions x 10, with the quantization table folded in) come from
the priors and follow the image while coding: after each coded coefficient whose error is at
least half a step, each weight moves by a fixed step in the direction sign(error)·sign(input)
(sign-sign LMS; the step is 1/64 of the position's mean |weight|, at least one unit).

The prediction p (in 1/16 steps) is used three times:

* **magnitude**: the token is coded with `mean3b` of three contexts: (class, remaining count,
  zone, bucket of estimate + |p|), (class, position, that bucket, bucket of the block's count),
  (class, position, remaining count, for chroma the other component's scaled coefficient);
* **sign**: one bit "differs from the sign of p", by the zone, the magnitude of p (9 buckets),
  the token (6 buckets), and for chroma by whether the sign predicted from the other components
  agrees (`Cross::agree`);
* **mantissa**: the top two bits below the token are coded with probabilities, by where |p|
  falls in the token's range; only the bits below them are raw.

### 7.3 Edges

As in the fast model, with:

* the gradient weight of the extrapolation chosen among 9 candidates, 0 to 1 in eighths (`EGS`):
  each (class, edge, position, activity) keeps a decaying sum of every candidate's error and
  uses the best one; predictions are kept in 1/16 steps;
* the count from two contexts with an adapted weight: one with the sum of the predicted
  magnitudes (for chroma also the other components' edge counts), one with the count of the
  continued block's edge, the nonzero coefficients in the adjacent interior row or column and
  the number of positions predicted nonzero;
* the magnitude from three contexts with an adapted weight, among them the recent error of the
  extrapolation and the same coefficient of the continued block;
* the sign context extended by the recent error, by whether the extrapolations without and with
  the full gradient agree in sign, and by the signs of the same coefficient in the continued
  block and of the adjacent interior coefficient; a prediction below half a step still predicts
  the sign; where continuity predicts nothing, the other component's sign does (`csign`);
* all mantissa bits coded with probabilities.

### 7.4 DC

* Each side's extrapolation with its own gradient weight (9 candidates by recent error, per
  class, AC activity and the neighbour's relative activity).
* The two sides combined with weights in quarters, chosen by recent error per context; the
  context includes which side this block's own first row and first column continued better.
* A median predictor from the neighbours' DC (clamp(A + L − AL) between A and L), mixed in by
  quarters, again by recent error.
* The difference from the rounded prediction as a token with `sym2` of two contexts
  (disagreement of the sides, AC count, the neighbours' DC tokens, the error level of the better
  side; and the AC activity with the token of the disagreement).
* The sign by the rounding: the prediction is known to 1/16 step, and the remainder says on
  which side the true value more likely lies. The top two mantissa bits with probabilities.

### 7.5 Other components

For a chroma block the **luma reference** is the luma at its place and resolution: the 1, 2 or 4
luma blocks covering it are reduced to one block in the DCT domain (`luma_down`: 2:1 as the DCT
of pairwise sample means, by fixed tables `DOWN`), dequantized, and requantized to half steps of
the chroma table. A later chroma component also has, as a second reference, the block at the
same place of the nearest earlier chroma component with the same block grid.

* **Magnitudes.** The reference's coefficient, times the recent ratio of the component's AC
  magnitudes to its reference's (`rho`, a decaying sum over about 8 blocks), is added to the
  magnitude estimate and is an input of the value prediction.
* **Signs.** Whether chroma follows luma with the same or the opposite sign depends on the
  colours at that place, so the model counts: the agreement score is twice (signs agreed − signs
  disagreed) over the block's coefficients coded so far, plus the scores of the blocks above and
  to the left, or a decaying sum over earlier blocks if that is zero. The predicted sign is the
  reference's sign times the sign of the score; the size of the score is the confidence in the
  context.

## 8. Maximum model (`model`, level 3)

A context-mixing model in the PAQ tradition: every value becomes a few binary decisions, and
each decision's probability is mixed from many predictions by small online-trained networks.
There are no priors; everything is learned inside the stripe.

### 8.1 Binarisation (`value`)

* zero? (skipped if the count says the value is nonzero)
* exponent e = floor(log2 |v|) in unary: "e > k?" for k = 0, 1, ... up to 14 decisions;
* the e mantissa bits from the top;
* the sign.

The decisions are numbered into 16 *slots* (zero, sign, 8 for the exponent, 6 for mantissa
bits). A context selects a block of 16 counters (64 bytes) and the slot selects the counter, so
all decisions of a value touch one or two cache lines per context.

### 8.2 The probability of a decision (`bit`)

Twenty inputs, each a logit (`stretch`, in units of 1/256):

* **16 context tables.** A hash of a context picks a counter block. A counter holds a 22-bit
  probability and a 10-bit hit count; it moves by (bit − p)/(n + 1.5), n stopping at 255: exact
  averaging at first, then a slow exponential window. The tables have 2^10 to 2^16 blocks,
  limited by the stripe's size, and no collision detection.
* **A distance counter** (`dyn`): indexed by the part (interior, edge, DC), the slot, a small
  context and the signed distance (24 buckets) between the prediction and the threshold that
  the decision tests. It learns how predictions translate into decisions, whatever the other
  contexts.
* **Two parametric inputs**: the probability of the decision if the value followed a logistic
  or a Laplace distribution centred on the prediction, with the predictor's recent mean error as
  scale; each is the mass of the "yes" interval divided by the mass of what is still possible.
* a constant.

They are combined by:

1. four gated logistic mixers, each with its own selector (by part and class; by zigzag
   position; by a quantity of the part, such as the remaining count with the neighbourhood
   magnitude; by the logistic input), every selector crossed with the slot. A mixer is a weight
   vector per selector value; it outputs the logit Σ w·x and learns by w += rate·x·(bit − p).
   The rate is higher for the first 4,000 blocks of a stripe.
2. a final mixer over the four outputs and a constant;
3. three adaptive probability maps (APM: 33 buckets over the logit, interpolated, each bucket an
   adaptive probability) in different contexts;
4. p = (final + APM1 + APM2 + APM3)/4.

### 8.3 Counts (`count`)

The interior count (6 bits) and the edge counts (3 bits) are coded as binary trees with five
context tables of 64-counter blocks, a mixer and an APM. Among the contexts of the interior
count is the number of coefficients that the least-squares predictors expect to be nonzero from
the neighbours alone.

### 8.4 Predictors

**Online least squares** (`ols`). A linear predictor per target, fitted to the stripe so far:
normal equations with exponential forgetting (window 4,096 samples), a ridge term, and a
Cholesky solve every 32 samples.

* 98 interior fits (class x position), up to 44 inputs: the column u of the block above and the
  row v of the block to the left (8 coefficients each), this block's coefficients already coded
  in that column and row and on the neighbouring diagonals, the same coefficient in the blocks
  above-left and above-right, for chroma the same coefficient of the luma at its place (below)
  and of the second component, and a constant.
* 28 edge fits (class x edge x position): the continued block's coefficients of that frequency,
  the other neighbour's edge, this block's seven coefficients of that frequency, the corner
  blocks, the same two chroma inputs, a constant.
* 2 DC fits (class), 10 inputs: five of the predictions below, the four neighbours' DC and a
  constant.

**Edges** have seven predictions: boundary continuity with and without linear extrapolation,
the same coefficient in each neighbour, the predictions from luma and from the second component
(below), and the least-squares fit. Each keeps a decaying mean of its error per (component, edge, position); the
*blend* weights them by 1/(error² + 16). The blend and its expected error are contexts; the
parametric inputs are centred on the least-squares prediction, with the blend's expected error
as scale.

**DC**: from each neighbour, the DC that makes the boundary pixels meet (the block's AC-only
inverse DCT against the neighbour's stored border pixels), once plain and once with both sides
extrapolated by half a pixel; the median predictor of the neighbours' DC; the least-squares
combination; blended the same way. The difference from the rounded blend is coded, with the
rounding remainder as its prediction.

**Chroma from luma.** The luma pixels of the stripe are reconstructed, averaged to the chroma
resolution and transformed back, giving a luma block per chroma block. A chroma coefficient is
predicted as α times the luma coefficient, with α = Σ c·l / Σ l² over the blocks above and to
the left plus a share of a decaying sum over all earlier blocks. The third component is
predicted from the second in the same way.

### 8.5 Contexts

Interior coefficients, for example, use: position with the remaining count and the weighted
magnitude of the same coefficient in the four neighbours; the coefficients to the left, above and
diagonally in this block; the bucket and the rounded value of the least-squares prediction with
its confidence; the block's count and the nonzero ones coded so far; the magnitude sum so far;
the current zero run; the clipped values in the neighbours; for luma how many nonzero
coefficients the neighbours have from this position on; for chroma the predictions from luma
and from the second component; the neighbours' activity. Edges and DC have their own sixteen, built on the
individual predictions, the blend and its confidence.

## 9. Byte models (`bytecm`, `strong`)

All three code a byte as 8 binary decisions along the bit tree.

**`BModel`** (level 3: header blob, trailer, stored files). Orders 0 to 6 and a word context
(the hash of the letters and digits since the last other byte, case folded), each hashed into a
table of 16-counter blocks addressed by nibble; a match model that follows the most recent
earlier occurrence of the last 6 bytes and predicts its next byte, with a confidence that grows
with the match length; two mixers of the 10 inputs (selected by the bits of the byte so far; by
match length and bit position) and a final mixer; two APMs (by the previous byte; by a hash of
the previous two). The counters, mixers and APMs are those of the maximum model.

**`Lite`** (levels 1 and 2: header blob). Orders 0 to 4 in tables that stay in cache, the match
model, one mixer, one APM.

**`encode_bytes`** (levels 1 and 2: header blob, trailer, stored files). The mean of an order-1
and an order-0 probability per decision, coded with rANS; one leading byte tells whether that was
smaller than the bytes themselves.

## 10. Priors and `-z`

A stripe is too short to learn the 48,000 distributions and bit probabilities of the fast model,
or the 300,000 of the strong one, from nothing. Both therefore start every stripe from
*priors*: the state of every table (cumulative frequencies or P(0), with an update count that
sets how fast the entry still adapts) as trained over a set of JPEGs, and for the strong model
the 980 weights of the interior value prediction. They are `priors/fast_priors.bin` and
`priors/strong_priors.bin`, embedded in the program; the README describes their format and the
trainer.

Without priors a table starts from the constants in the code: flat distributions for the counts,
weights 2^(14 − t) for magnitude tokens, {64, 32, 16, 8, 4, 2, 1, 1} for edge counts, 1/2 for
bits, zero prediction weights. `c -z` codes that way (version 2 containers); the output is about
4% larger for large photos and more for small ones (README, Priors).

The maximum model has no priors.

## 11. Exactness

Encoder and decoder must compute the same model state at every step, on every machine.

* The models use integer arithmetic with defined wrapping (`-fwrapv`). The vector code (SSE2,
  AVX2) and the portable code compute the same integers.
* Floating point occurs only in the least-squares fits and in building the logistic tables: `+`,
  `−`, `×`, `÷` and `sqrt` in a fixed order, without contraction (`-ffp-contract=off`), and own
  `exp` and `ln` (`detmath`) instead of the C library's, whose last bits differ between
  platforms.
* The compressor regenerates every scan before it writes anything, the container carries the
  original's length and CRC-32, and `c -t` decodes the result and compares it before writing.

## Where it is

A section is a part of `komla-jpeg.cpp` (its constants, tables and small functions) and the
`.inc` files with its prefix, which `komla-jpeg.cpp` includes: a struct `X` is in
`<section>_X.inc`, a function of 40 lines or more in `<section>_<name>.inc`, a member function
of that size in `<section>_<Struct>_<name>.inc`.

| section | content | main files |
|---|---|---|
| `root` | CRC-32; rANS coder, `Cdf`, bits; tokens and the context bucket tables of levels 1 and 2 | `root_RansEnc.inc`, `root_RansDec.inc`, `root_Cdf.inc`, `root_CountedBits.inc` |
| `coder` | binary range coder | `coder_Encoder.inc`, `coder_Decoder.inc` |
| `detmath` | `exp`, `ln` | |
| `primitives` | logistic tables, counters, `CtxTable`, `Mixer`, `Apm` | `primitives_CtxTable.inc`, `primitives_Mixer.inc`, `primitives_Apm.inc` |
| `ols` | online least squares | `ols_Ols.inc` |
| `format` | JPEG parser, Huffman decoder, reference scan encoder, `SideCoder` | `format_parse.inc`, `format_ScanDec.inc`, `format_m_encode_scan.inc`, `format_SideCoder.inc` |
| `huff` | fast scan encoder, `Side`, `Choices` | `huff_SeqScan.inc`, `huff_ProgScan.inc`, `huff_Choices.inc` |
| `bytecm` | `BModel`, `Lite` | `bytecm_BModel.inc`, `bytecm_Lite.inc`, `bytecm_Match.inc` |
| `fast` | fast model and its stripe coder | `fast_FModel.inc`, `fast_FModel_block.inc`, `fast_f_code_stripe.inc` |
| `strong` | strong model and its stripe coder, `encode_bytes` | `strong_SModel.inc`, `strong_SModel_block.inc`, `strong_s_code_stripe.inc` |
| `model` | maximum model | `model_MModel.inc`, `model_MModel_code_block.inc` |
| `mod` | containers, stripes, nesting, restore | `mod_analyze_image.inc`, `mod_rebuild_image.inc`, `mod_analyze_fast.inc`, `mod_encode_blob.inc`, `mod_restore.inc` |
| `cli` | command line | `cli_run.inc` |
