# pjpg v99 source review: ordinary (DCT) JPEGs

Companion to `pjpg_review.md`, which covers lossless JPEGs (SOF3, JPEG-LS). This report covers baseline, progressive and arithmetic-coded DCT images.

Source: `shelwien1/pe2elf1`, branch `claude/confident-mayer-svzez5`, commit `87469b6`, directory `pjpg/`. File:line references are to that commit.

**[tested]** means I reproduced or measured it. **[read]** means it comes from reading the source only.

## 1. Summary

| Area | Result |
|---|---|
| Compression | A small network trained offline, used beside the existing mixers, takes **3.6 %** off the 36 held-out Kodak files of `COMPARE.md` (2,162,830 → 2,084,791) and 4.2 % off Kodak at quality 75. Archives of more than 1 MB shrink by 0.4 to 2.3 %. The files are recoded exactly. `PLAN.md` has no record of this being tried. |
| Its cost | +53 % instructions and twice the time in an unoptimised 16-bit integer prototype, and 1.8 M weights. |
| Bugs | No codec bug found in about 900 real or unusual files and 4,000 mutated ones. The data-loss bug with `-r` applies to DCT images too, and a failed internal check would fail the whole input. |
| Redundant code | About 210 lines of unreachable MCU decoders; two calculations done twice for each block. |
| SIMD | Bit-exact prototypes cut instructions by 9 %, with no time gain that can be shown; the best of them saves about 1.5 to 2 %. The coder seems to wait on latency. |

## 2. What was checked

| Test | Result |
|---|---|
| 245 real camera JPEGs (metadata-extractor and exif-samples collections, up to 1.2 MB) | all exact, 63,660,339 → 42,789,138 bytes (67.2 %) |
| 27 Lepton test images | all exact, 25,225,225 → 18,127,376 bytes (71.9 %) |
| 629 valid files in unusual formats (libjpeg-turbo: 7 scan scripts, 13 samplings, arithmetic, 12-bit, restart intervals, 1x1 to 400x300 pixels) | all exact, none with gaps, raw image data or growth |
| 4,026 mutated inputs (from 25 seeds, six of them lossless) and 8,759 mutated archives under ASan/UBSan | no failures, no reports |
| 1,285 mutated inputs: clang AVX2, clang plain, GCC AVX2 | identical archives |
| 6 images with random, shuffled or XORed scan data | cut at the damage, the rest coded as bytes, all smaller than the input |

In the 245 camera files the parts of the archive are:

| Part | Share |
|---|---|
| 7x7 values | 43.2 % |
| Edge values | 33.7 % |
| DC values | 6.8 % |
| Edge counts | 6.6 % |
| 7x7 counts | 5.0 % |
| Headers | 2.8 % |
| Raw bytes | 2.0 % |

**Not run:** Windows, MinGW and 32-bit builds. `coro.inc` and `bm.inc` were read in part.

## 3. Bugs

| # | Where | Problem | Evidence |
|---|---|---|---|
| 1 | `pjpg.cpp:516-523` | `c -r x.pj a.jpg x.pj` writes RAW, then overwrites it with the archive, and returns 0. The image cannot be restored. Refuse equal files among IN, OUT and RAW. | tested |
| 2 | `gc.bat:16` | `mod` regenerates `ac ed dc` only. `ah`, `eh` and `dh` also code DCT planes (the second context set), so their `MOD/l3` files go stale after an IDX edit on Windows. | read |
| 3 | `coro.inc:3850`, `3888`, `3923`, `3949`, `5049` | When an image that verified once does not verify again (3850 to 3949, damaged ones) or does not code (5049, any), the compressor raises "internal: ..." and the whole input fails, with no archive. Fuzzing never reached it. Since `pj_store()` exists, a failed segment could be stored instead. | read |
| 4 | segments and chroma thread | `-t N` runs up to 2N threads: each segment job starts its own chroma thread. | tested |
| 5 | `jmodel.inc:2881-2882` | `sx = hs[0] / hs[c]` truncates. With 3:2 sampling, or chroma finer than luma, chroma takes its context from the wrong luma block. Size only: both cases recode exactly. libjpeg-turbo refuses 3:2 ("Fractional sampling not implemented yet") but decodes chroma finer than luma. | round trip tested, context read |
| 6 | `pjpg.cpp:320`, `err.inc:66`, `pjpg.cpp:421` | A stale literal 14 for `kVersionMin`; "h264p:" as the program name in an error; OUT written in place rather than through a temporary file. | read |

**Known limit, for completeness.** The writer always numbers restart markers in sequence. The same image takes 65,681 bytes with correct markers and 94,122 with every marker RST0 [tested]. `PLAN.md` (row "Restart markers out of sequence") measured and rejected coding the numbers.

## 4. Redundant code

**Unreachable** [tested by removal, archives identical]: `dec_mcu_*` and `ar_mcu_*` in `entropy.inc` (208 lines), because `f_capture` is always 1; the nonzero map `nzmap` that only they read, still allocated for every progressive image; all `pf()` output. Section 4 of `pjpg_review.md` lists the unused symbols and fields.

**Done twice for each block, or slowly:**

| Where | What |
|---|---|
| `jmodel.inc` ~5100 and the interior stage | The neighbour half of each of the 49 interior fits is made for the count, then again for the value |
| `jmodel.inc:5019-5047` | Luma at chroma resolution and its FDCT, for Cb and again for Cr |
| `jmodel.inc:5756` | The zigzag nonzero mask by a scalar loop, although `w_masks()` (`jwrite.inc:76`) makes it in vectors |

## 5. Speed

### 5.1 Where the time goes

No kernel takes more than about 10 %. The ranges are from two runs on different photographs:

| Part | Share of compression samples |
|---|---|
| Mixer dot products | 8-10 % |
| Counter gather and stretch | 7-8 % |
| Parametric inputs, binarisation | 7 % |
| Least squares | 7 % |
| `jpred.inc` | 4-5 % |
| Mixer training | 4-5 % |

### 5.2 Bit-exact prototypes [tested]

1. Neighbour half of the interior fits once, laid out as 64-bit lanes instead of gathered.
2. `select()` and `pre()`: hashes and directory lookups in vectors.
3. The three APMs read and updated in one vector.
4. The zigzag mask by `movemask`, luma downsampling in AVX2.

| | 1 alone | 1 to 4 |
|---|---|---|
| Instructions, 96 KB photograph | -3.2 % | -9.0 % |
| CPU time, compress | -1.5 % | -0.3 % |
| CPU time, decompress | -1.8 % | -0.8 % |

The times are medians over 160 paired runs on four photographs. Single pairs scatter by about ±10 %, so 1 % is at the limit of what can be seen here. Prototype 2 repeats an experiment `PLAN.md` already rejected (line 1639: -4.2 % instructions, +2.3 % time). **Prototype 1 probably helps a little; the others show no gain.**

`PLAN.md` line 1647 also tried the gathers of `j_ls_x()` as single loads, 1.6 % slower. A variant with permutations is still open.

### 5.3 Divisions

A 96 KB photograph still executes 954,133 64-bit and 2,680,537 32-bit divisions when compressed, after the version that halved them (`PLAN.md` line 1645). About 610,000 of the 64-bit ones are in `j_blend4()` (`jpred.inc:74-75`), where two of the three quotients share the denominator `ws`: one reciprocal and a correction step would serve both. On this Xeon the gain would be small. On Intel before Ice Lake, where a 64-bit `idiv` takes roughly 40-95 cycles (published tables), it should be visible.

### 5.4 Threads

`PLAN.md` line 1643 measured an image split in two bands at +0.07 to +0.09 % bytes on large photographs, expected about twice the speed on 4 CPUs, and did not take it. If the network of section 6 is adopted, that trade looks better: the network doubles the time, and on such files it gains 0.4 to 2.3 % where the split loses about 0.1 %.

## 6. Compression

### 6.1 Starting point

`PLAN.md` records more than 200 experiments, and the recent accepted changes are mostly worth 0.005 to 0.1 % each. Contexts, counters, mixer rates, APMs and extra fits are exhausted. My own attempt in that direction, least-squares fits local to a tile, gave -0.037 % on 8 photographs.

Everything in the model is either learnt online from the image or tuned as a table. What is missing is a function learnt offline that sees **all** the neighbouring coefficients at once: v99's fits are linear in 19 to 44 inputs, and its contexts see a few quantised features.

### 6.2 The network

It adds a correction to each binary decision's final probability:

```
logit(p) = a[slot] * stretch(p_v99) + net(block, position, slot) + b[slot] * pin + c[slot] * pin2
```

v99's own state learns exactly as before. The network runs once per block for each stage, plus a cheap update for each coded value:

| Stage | Inputs | Layers | Output |
|---|---|---|---|
| Interior | blocks A, L, AL, AR (above, left, above left, above right; values and magnitudes, as signed `log2(1+abs(v))`), the 49 fits' predictions from the neighbours. All stages: `log2 q`, which neighbours exist, and for chroma luma at chroma resolution and, for Cr, Cb | 678 → 256 → 128 | 7x7 count's nodes; each decision of each value |
| Edges | A, L, this block's interior, the 14 places' eight predictions, blends and errors | 689 → 256 → 128 | both edge counts; each decision of each value |
| DC | the DC predictions, the neighbours' DCs, this block's AC, A's and L's AC | 472 → 128 → 64 | the DC's decisions |

Values already coded in the block enter by adding two rows of weights (value and magnitude) to the 128 sums for each nonzero value, so the network sees the block's prefix at almost no cost. About half of the inputs are zero (270 to 420 of the 680 in luma are not), so the first layer adds only the rows of nonzero inputs.

**Training.** v99 was changed to write out every decision with its probability. The loss is the code length after the correction. Data: 212 camera files and 685 rescaled re-encodings of camera photographs (quality 40 to 97, three samplings); 1.0 M luma and 0.7 M chroma blocks. Luma took 48 minutes and chroma about 30 on two cores. **No picture of the Kodak, Lepton or scikit-image sets was in the training set**; an image-hash comparison of every training and test picture found no match. Camera files were held out in groups by model name, and near-duplicates of them were removed.

A learnt scale (two weights for each slot, updated online at rate 0.001) follows each image. I chose that rate on 9 of the Kodak files and 11 held-out re-encodings; rates from 0.0003 to 0.003 differ by 0.04 % there. Without the scale `hq.jpg`, an 18 MB archive, loses the whole gain.

### 6.3 Results [tested in the coder]

Whole archives, each decompressed and compared unless marked:

| Set | Files | v99 | With network | Change |
|---|---|---|---|---|
| Kodak, even numbers, q50 progressive, q75, q90 4:4:4 (`COMPARE.md`'s kjt) | 36 | 2,162,830 | 2,084,791 | **-3.61 %** |
| Kodak, all, q75 4:2:0 | 24 | 1,164,140 | 1,115,608 | **-4.17 %** |
| scikit-image and scikit-learn photographs, q75, q90, q95 | 51 | 3,715,727 | 3,625,604 | -2.43 % |
| Held-out camera files | 16 | 2,481,686 | 2,448,288 | -1.35 % |
| Lepton phone and SLR photographs | 13 | 12,794,500 | 12,609,680 | -1.44 % |
| `hq.jpg`, quality about 98 (size only) | 1 | 18,181,606 | 18,102,580 | -0.43 % |

Kodak by quality: q50 -4.47 %, q75 -4.16 %, q90 -3.08 %.

One file of these sets grew, by 17 bytes: an all-black camera picture whose archive is 1.8 KB. Every Kodak file shrank, by 0.97 % at least.

**The gain falls with image size and quality.** By archive size: phone photographs of 33 to 86 KB gain 3.7 to 5.5 %, of 99 to 182 KB 2.0 to 2.4 %, of 1.6 to 1.9 MB 1.7 to 2.3 %, and SLR photographs of 2 to 4 MB 0.5 to 1.3 %. Probably a large image gives v99's online learning enough data to find much of the same structure.

By stage, on the 36 Kodak files (computed from the dumps before integration, without the learnt scale):

| | 7x7 values | Edge values | DC | 7x7 count | Edge counts |
|---|---|---|---|---|---|
| Luma | -2.7 % | -3.8 % | -5.1 % | -4.4 % | -3.6 % |
| Chroma | -6.5 % | -6.9 % | -3.8 % | -4.5 % | -4.2 % |

**Against published results** on Kodak at quality 75 (JPEG input 1.368 bits a pixel):

| | Bits a pixel | Saved |
|---|---|---|
| v99 | 0.987 | 27.8 % |
| Guo et al., CVPR 2022, 32.3 M weights | 0.965 | 29.5 % |
| v99 with this network, 1.8 M weights | 0.946 | 30.8 % |

The published row is from the ablation table of [arXiv 2203.16357](https://arxiv.org/pdf/2203.16357). Its input size works out at 1.369 bits a pixel, so the test files are practically the same. Against `COMPARE.md`'s 2,347,426 bytes for paq8px v218 on the 36 kjt files, v99 is 7.9 % smaller and v99 with the network 11.2 %.

### 6.4 Cost and exactness

| | Weights | Kodak q75 | kjt | Phones | Added time, compress / decompress |
|---|---|---|---|---|---|
| Large (256, 128) | 1.79 M | -4.17 % | -3.61 % | -1.44 % | +99 to 103 % / +88 to 105 % |
| Small (128, 64) | 0.96 M | -3.34 % | -2.91 % | -1.19 % | +69 to 74 % / +55 to 75 % |

- **Integers suffice.** With 16-bit weights and sums (`vpmulhrsw`, `vpaddsw`) the archives are the same size as with floats to 0.001 %. Rounding the weights to 8 bits cost 0.005 % at most in a separate test. The prototype still uses floats for the input features and the last sum. A release has to replace those with tables, as archives must be identical everywhere.
- **Where the added time goes.** For a 100 KB image the large network adds 53 % instructions. The matrix rows are 38 % of the addition; most of the rest is scalar feature code and `logf`/`expf`, neither of them optimised. The small network saves only about 30 points of the added 100 for that reason, so optimise the feature code before shrinking the network.
- **Memory.** Peak 54.8 MB against 49.9 MB. With 8-bit weights the binary would grow by about 1.8 MB from 3.5 MB.
- **A way to hide the cost.** The parts of the first layer that read the row above (A, AL, AR) can be summed ahead by another thread. When compressing, the coefficients are all known, so most of the network can run beside the coder; the fits' predictions it reads would have to be made ahead too.

### 6.5 Limits and next steps

- The prototype turns the network off for planes that use version 83's histograms (images saved twice), the match model, or a previous image as context. Histograms alone switched it off for 7 of the 51 scikit-image files and one camera file, and for the luma or a chroma plane of two more. Training on dumps from such planes would extend it.
- Luma was still improving at the end of training (Kodak: -2.50 % at a quarter, -3.07 % at half, -3.36 % at the end; held-out cameras -1.84, -2.20, -2.35 %). Chroma was not on the held-out cameras: -1.88 % at half, -1.69 % at the end, so it began to overfit. More photographs should help both. So should training on high-quality, multi-megapixel files, which were cut from my set to save time and are where the gain is smallest.
- Not tried: the network's output as an input of the four first mixers (`x[22]` and `x[23]` are free), then retraining on the result; one projection of each block shared by its uses as A, L, AL and AR, which would cut the first layer's work.
- The 24-image Kodak test includes 12 pictures that v99's own trained start was learnt on. The 36-file set has none.

### 6.6 Not worth it

| Idea | Result |
|---|---|
| Least-squares interior fits local to a tile, blended with the running fit | -0.037 % |
| Contexts, counters, mixer rates, APM inputs, bit histories, larger tables | recorded in `PLAN.md`, each 0.05 % or less, or a loss |

## 7. Suggested order

1. Refuse equal IN, OUT and RAW (bug 1), and fix `gc.bat` (bug 2).
2. The network, luma first, since that is 85 % of the bits:
   1. fixed-point features and final sum, with plain C++ equivalents of the vector code;
   2. retraining on your own photograph sets, with a held-out set of large camera files;
   3. a new archive version.
3. The feature code of the network (6.4), then the shared denominators (5.3) and speed prototype 1 (5.2). The last two pay back only a small part of the network's time.
4. Reconsider the two-band split (5.4) for large images.
5. Store a segment whose compression fails (bug 3), and remove the dead decoders.
