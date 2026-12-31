# pjpg v99 source review

Source: `shelwien1/pe2elf1`, branch `claude/confident-mayer-svzez5`, commit `87469b6`, directory `pjpg/`. All file:line references are to that commit.

Evidence labels: **[tested]** means I reproduced or measured it. **[read]** means it comes from reading the source only.

"Lossless JPEGs" is taken to mean JPEG images coded losslessly: SOF3 (lossless Huffman) and JPEG-LS, i.e. pjpg's `ls` family and `code_ll_group()`. Ordinary DCT JPEGs are covered in `pjpg_review_dct.md`.

## 1. Summary

| Area | Result |
|---|---|
| Bugs | One data-loss bug: `c -r RAW IN OUT` with RAW = OUT destroys the RAW data and returns 0. One build-script bug, one size regression on damaged lossless images, several minor ones. No codec bug found: every round trip was exact. |
| Redundant code | About 210 lines of unreachable MCU decoders, a coefficient map they alone read, the text output and thumbnail sub-parser of jpegdet, and 33 unused libjpeg fields. Removing the decoders and the text gives identical archives. |
| SIMD | The profile is flat. Four bit-exact prototypes together cut instructions by 9.0 %, but no time gain could be shown for them; the first alone saves about 1.5 to 2 %. The coder seems limited by latency, so SIMD alone promises little. |
| Divisions | About 1 M 64-bit and 2.7 M 32-bit divisions are executed for a 96 KB photograph. This is probably the best remaining target on CPUs older than Ice Lake. |
| Lossless compression | Four additions together give **-1.82 %** on 16 held-out images (2,833,752 → 2,782,301), none larger; without three DICOM test images that hold few values or many repeats, -0.87 %. The two main parts are least-squares fits local to a tile and a match model for samples. A value map gives far more on images with few values. |

## 2. What was checked

**Read in full or for the most part:** `jfam`, `jmodel` (block coder, lossless coder, planes), `ols`, `jpred`, `cm`, `fam`, `famcfg`, `famvars`, `rc`, `rcio`, `err`, `mem`, `thr`, `cmbase`, `entropy`, `cinfo`, `tags`, `pjpg0`, `pjpg1`, `pjpg.cpp`, build scripts.
**Read in part only:** `coro.inc`, `bm.inc`, `model.inc`, `jwrite.inc`, `jls.inc`, `jstd.inc`, the search for the previous image's offset, `IDX/`.
**Not run:** Windows, MinGW and 32-bit builds, `mk.sh check`.

| Test | Result |
|---|---|
| Round trip of 27 Lepton test images | all exact, 25,225,225 → 18,127,376 bytes (71.9 %) |
| ASan/UBSan, `t` on 4,026 mutated inputs (25 seeds) | 0 failures, 0 reports |
| ASan/UBSan, `d` on 8,759 mutated archives | 0 crashes, 0 reports |
| clang AVX2, clang without AVX2 and GCC AVX2 on 1,285 mutated inputs | identical archives; the build without AVX2 restored all of them |
| `tables.inc`, `qtab.inc`, `MOD/` and coroutine tables regenerated | identical to the committed files |
| Slowest input found (6,740 bytes, mutated progressive 4:4:4) | 0.6 s to compress in the release build |

Timings are from a 2-CPU Xeon VM where single runs scatter by ±10 %; those that matter are medians of paired runs in CPU time. Instruction counts are from callgrind.

## 3. Bugs

### 3.1 RAW and OUT the same file: silent data loss [tested]

`pjpg.cpp`, `main1()`, lines 516-523. RAW is written first, then OUT. The paths are never compared.

```
$ pjpg c -r x.pj a.jpg x.pj      # rc = 0
a.jpg: 95820 -> 64649 + RAW 310, 311 ms
```

`x.pj` then holds only the archive, and the 310 RAW bytes are gone. No later command can restore the file. RAW = IN also overwrites the input without a warning; in that case the archive and RAW still restore it.

**Fix:** refuse if any two of IN, OUT and RAW are the same file (`st_dev`/`st_ino`, or the file index on Windows), so that links and `./x.pj` are caught too.

### 3.2 `gc.bat mod` skips four families [read]

`gc.bat:16` loops over `ac ed dc`. `PJ_VFAMS` (`famvars.inc:12`) is `ac ed dc ls ah eh dh`. After an edit to the IDX of `ls`, `ah`, `eh` or `dh`, the Windows script leaves the old `MOD/l3` files in place, so that build would code differently from a Linux build of the same tree.

### 3.3 A damaged lossless image can cost more than plain bytes [tested]

`coro.inc`, `try_jpeg()` (4161) and `damaged()` (3810). An image that decodes only up to some point becomes a cut part, and nothing compares its cost with the byte model's.

Example: the corrupted `M0054341_01_00005.cr2` from rawpy's test data. Its second SOF3 stream alone:

| Coding | Bytes |
|---|---|
| Stream | 3,167,938 |
| As the cut lossless part pjpg chooses | 3,834,691 |
| As plain bytes | 2,903,348 |

Only the store fallback for a whole archive or segment limits the loss, and it does not help when the image sits among others.

**Fix:** for a cut or gapped lossless part, estimate the order-0 cost of the residuals and compare it with the length of its data. Take the bytes when the estimate is higher.

### 3.4 `-t N` can run 2N threads [tested]

Each segment job starts its own chroma thread. `-t 2` on a 12 MB segmented input ran 4 threads. The usage text says "the threads a segmented archive takes", so CPU and memory use exceed what was asked for. Either count chroma threads against N, or turn them off while all N jobs are busy.

### 3.5 Lower severity

| # | Where | Problem |
|---|---|---|
| a | `jmodel.inc:2881-2882` | `sx = hs[0] / hs[c]` truncates. With luma 3 and chroma 2 (3:2), or chroma finer than luma, a chroma block takes its luma context from the wrong place in the image. Round trips are exact [tested]; the wrong context is [read]. It costs size only, and such files are rare: libjpeg-turbo itself refuses 3:2 ("Fractional sampling not implemented yet"), though it decodes chroma finer than luma. Mapping block positions as `bx * hs[0] / hs[c]` fixes it. |
| b | `pjpg.cpp:320` | `p[4] < 14` should be `kVersionMin` (99). Harmless today, because each segment is refused afterwards. |
| c | `err.inc:66` | Without a trap, the error message starts with "h264p:" rather than "pjpg:". |
| d | `jmodel.inc`, `code_ll_group()` | Error-buffer pointers of the form `ec + (X - 3*co)*LL_NE` are formed before the buffer's start. They are not dereferenced there, but forming them is formally undefined. |
| e | `pjpg.cpp:421`, `write_file()` | OUT is written in place. A full disk or a kill leaves a truncated file, and an older good OUT is lost. Write a temporary file and rename it. |
| f | `c` mode | The archive is not decoded after it is made; only `t` does that. A `c -y` option (compress, decode, compare, then write) would suit archival use. |

## 4. Redundant code

### 4.1 Unreachable [tested by removal]

I removed the decoders, the `pf()` texts and the map's allocation. The archives were identical on the progressive, arithmetic and truncated images and on all fuzz seeds, and the stripped binary went from 3,549,912 to 3,533,512 bytes.

| What | Where | Why it is dead |
|---|---|---|
| `dec_mcu_seq`, `dec_mcu_dc_first`, `_dc_refine`, `_ac_first`, `_ac_refine`, `dec_mcu_ll`, and the five `ar_mcu_*` (208 lines) | `entropy.inc` 287-399, 641-731, 2508-2517 | `parser_reset(p, 1)` sets `f_capture = 1` (`coro.inc:918`), so `decode_scan()` always takes the `cap_*` versions |
| `pf()` calls and their texts | all parser files | `f_quiet = 1` always (`coro.inc:911`) |
| `nzmap`, `nz_alloc()`, `nz_load()`, `nz_store()` | `entropy.inc` 226-264, call at 2003 | Only the dead decoders read the map, yet it is still allocated for every progressive image, 8 bytes a block. Nothing touches it, so peak memory did not change when I removed it |

By reading, these are off as well:

- the thumbnail sub-parser: `sub`, `sub_begin()`, `sub_flush()`, `sub_end()`, `thumbs[]`, `f_thumb_spans`
- the `f_check_scans` branch (`pjpg1.inc:422`)

### 4.2 Unused symbols

| File | Symbols |
|---|---|
| `cinfo.inc` | `jround_up`, `jmax`, `jmin` (54-58), `JHUFF_TREE` (82) |
| `Lib3/common.inc` | `flen` (87), `log2i` (96) |
| `jfam.inc` | `q_nzb` (47), `JV_NX` (112) |
| `jstd.inc` | `jstd_qtab16` (61) |
| `mem.inc` | `abs64` (25), `Buf::pop_back` (160) |
| `ols.inc` | `j_ls8` (486) |
| `rcio.inc` | `tell_note` (110), `source` (181) |
| `err.inc` | `kRestart` (29) |
| `jmodel.inc` | `zrow` (6080); the same pointer is made again as `aru` (6114) |

**libjpeg leftovers in `cinfo.inc`.** These fields are declared and never referenced:

- Per component: `DCT_h_scaled_size`, `DCT_v_scaled_size`, `downsampled_width`, `downsampled_height`, `component_needed`, `MCU_sample_width`, `last_col_width`, `last_row_height`, `quant_table`, `dct_table`
- Per image: `jpeg_color_space`, `out_color_space`, `do_block_smoothing`, `output_width`, `output_height`, `out_color_components`, `output_components`, `actual_number_of_colors`, `input_iMCU_row`, `output_scan_number`, `output_iMCU_row`, `coef_bits`, `CCIR601_sampling`, `min_DCT_h_scaled_size`, `min_DCT_v_scaled_size`, `total_iMCU_rows`, `sample_range_limit0`, `sample_range_limit`, `unread_marker`, `has_multiple_scans`, `inheaders`, `discarded_bytes`, `bytes_read`

`quant_table` alone is 136 of the 232 bytes of each of the 256 `jpeg_component_info` entries, about 35 KB of a 388 KB parser. The constructor of its type is the only reason `parser_new()` needs placement new.

### 4.3 Duplicates

- `pool_run()` and `pool_thread()` (`pjpg.cpp` 191-240) repeat what `Thread` in `thr.inc` does, with a second set of `_WIN32` branches.
- There are six families of min/max/clamp helpers (`Min`, `q_min`, `jmin`, `__min`, `tc_clamp`, `q_clamp`) and two magnitude classes (`tc_qlog`, `q_mb`).
- The two AVX2 branches of `jols_merge` are nearly the same code.
- `jols::solve()` keeps the multi-sweep path (348 on) after the `JOLS_NS == 1` return. That path, the interval sizes other than 16 and the `LL_*`/`PJ_*` experiment macros are dead in the release build.

### 4.4 Work done twice at run time

| Where | What | Status |
|---|---|---|
| Count stage (`jmodel.inc` ~5100) and interior stage | The neighbour half of each of the 49 interior fits is computed in both. In the count stage `predict()` also stores the inputs into the 49 fits, where nothing uses them. | Prototype 1 below removes it |
| `jmodel.inc` 5019-5047 | `lc`, luma at chroma resolution with its FDCT, is made for Cb and again for Cr. Caching it takes about 256 bytes a chroma block. | not tried |
| `jmodel.inc:5756` | A scalar loop builds the nonzero mask although `w_masks()` (`jwrite.inc:76`) does this | Prototype 4 |
| `jmodel.inc:6241`, `6254` | `X % per` and the related divisions for every sample; a counter that wraps does the same | not tried |

## 5. Speed

### 5.1 Profile

Share of compression samples, from two runs on different sets of images:

| DCT photographs | % | Lossless images | % |
|---|---|---|---|
| Mixer dot products | 8-10 | `ols.inc` | 9-11 |
| Counter gather and stretch | 7-8 | Parametric inputs | 9-11 |
| Parametric inputs, binarisation | 7 | Blend of predictions (~6400-6435) | ~9 |
| `ols.inc` | 7 | Mixer dot products | 9 |
| `jpred.inc` | 4-5 | Counter gather and stretch | 6-8 |
| Mixer training | 4-5 | Mixer training | 5-8 |
| APM read | 2 | JPEG writer | 3 |
| Counter update | 2 | | |
| Rest of `jfam.inc` (`select`, hashing, quantisers) | 14 | | |

The remainder of the DCT profile is spread over `code_block()`. No single kernel is worth more than about 10 %.

### 5.2 Bit-exact prototypes [tested]

All give the same archives as the original on every file I timed, on JPEG-LS, progressive and arithmetic files, and on the fuzz seeds.

1. **Neighbour half of the interior fits, once** (`ols.inc:182`, `jmodel.inc` ~5100). Neighbour inputs are laid out as transposed 64-bit lanes instead of being gathered, and the sums are kept from the count stage for the interior stage.
2. **`select()` and `pre()` in vectors** (`jfam.inc:616`, `589`). The hashes of the 16 contexts and the lookups in the packed-row directory. `PLAN.md` line 1639 records the same experiment as not taken: -4.2 % instructions, +2.3 % time.
3. **Three APMs in one vector** (`jfam.inc:244-262`). Read and update with `pmaddwd`, with a bias of -32768 for the unsigned values.
4. **Nonzero mask and luma downsampling.** `movemask` for the zigzag mask at 5756, and AVX2 for the averaging at 5037 where luma is once or twice as fine each way. In v99 that loop divides by `sx` and `sy` for every pixel.

| | Original | 1 | 1-4 |
|---|---|---|---|
| Instructions, 96 KB photograph, compress | 1,879.5 M | 1,819.1 M (-3.2 %) | 1,710.6 M (-9.0 %) |
| Instructions, SOF3 page scan, compress | 637.8 M | | 605.1 M (-5.1 %) |
| CPU time, compress | | -1.5 % | -0.3 % |
| CPU time, decompress | | -1.8 % | -0.8 % |

The times are medians over 160 paired runs on four photographs. Half of the single pairs scatter by more than about ±10 %, so differences of 1 % are at the limit of what can be seen here. Prototype 1 probably helps a little; 2 to 4 show no gain. The instruction counts are exact and reproduce to the digit. The gap between the two suggests that the coder waits on the chain counter → mixer → APM → range coder for each decision, not on arithmetic throughput.

### 5.3 Divisions [counts tested, gain not]

Division instructions executed when compressing:

| Input | 64-bit | 32-bit |
|---|---|---|
| 95,820-byte photograph | 954,133 | 2,680,537 |
| 116,352-sample lossless image | 601,355 (5.2 a sample) | 1,597,840 (13.7 a sample) |

The largest sites in the photograph:

| Site | Count | Kind |
|---|---|---|
| `jfam.inc:794`, `stretch_ratio` | 933,718 | 32-bit |
| `jpred.inc:74-75`, `j_blend4` | 610,384, and 152,527 more in 32 bits | 64-bit |
| `jmodel.inc`, no line given by the compiler | 361,736 | 32-bit |
| `ols.inc`, `solve` fast path | 355,000 | 32-bit |
| `jfam.inc:863` | 172,000 | 32-bit |
| `jpred.inc:135`, `j_loc_scale` | 171,000 | 32-bit |
| `ols.inc:321`, `solve` | 169,000 | 64-bit |
| `jmodel.inc:5558-5571`, DC | ~57,000 | 64-bit |

These remain after the version that halved the divisions (`PLAN.md` line 1645). In lossless images the 64-bit ones are at `jmodel.inc` 6410, 6423, 6424, 6429 and `ols.inc:321`; `stretch_ratio` takes 7.7 of the 13.7 32-bit ones a sample.

A 64-bit `idiv` takes roughly 40-95 cycles on Intel before Ice Lake (published tables, not measured here) and under 20 since. On such a CPU the 64-bit divisions could be 4-12 % of the run, which is a rough estimate. Options:

- **Blends sharing a denominator** (`wp/ws`, `we/ws`): one division for `2^k / ws` and two multiplications. A correction step keeps it exact; without one it changes the format.
- **`stretch_ratio`**: `ln(p/(1-p))` is `lg(num) - lg(den - num)`, i.e. two reads of a log table and no division. This changes the format slightly.
- **`solve`**: keep a reciprocal of each diagonal element, refreshed when its exponent changes.
- **`6410`** (`2^40 / emin`): `emin` is at most 2^19, so a table on its top bits with one Newton step will do.

### 5.4 Other places for SIMD [not tried]

| Where | Change | Format |
|---|---|---|
| `jfam.inc:673-676`, `721` | Replace two gathers and 16 scalar stores a decision: load slots 0-3 of the 16 rows with 4x4 transposes at the start of a value, and write back once | same |
| `jmodel.inc:6405-6420` | `ll_weight()` and the weighted sums run as 14 scalar iterations a sample in gray images and 17 in RGB ones. The weight is a sixth power: the cube fits 32 bits, so one `vpmuludq` squares it in 4 lanes of 64 bits, and the sums take 4 lanes too | same |
| `ols.inc:182` | The dot products of the fast and slow fits in one pass over shared inputs | same |
| Edge fits | The layout of prototype 1 for the 14 edge fits | same |
| `jfam.inc:761-784` | The four `cdf()` evaluations of a parametric input together, their table reads as one gather | same |
| `jpred.inc:657-659` | The gathers of `j_ls_x()` replaced by permutations; each fit's indices are fixed. (`PLAN.md` line 1647 tried single loads instead: 1.6 % slower) | same |
| Mixers (`jfam.inc:151-222`) | 16-bit weights and `pmaddwd` in place of 32-bit weights and `vpmulld`, which is two µops on Intel | changes |
| `jfam.inc`, `bit()` | Hand-written AVX-512: 16 counters in one register, one gather and one scatter | same |

`PLAN.md` already rejects AVX-512 through compiler flags; hand-written code is a different case. The counter limits (`ac` 452, `ed` 464, `dc` 1008, `ls` 640, `ah` 255) are too many for a permute-based reciprocal table, so the gather at `jfam.inc:641` has to stay.

## 6. Compression of lossless JPEGs

### 6.1 Setup

- **Tuning set:** the seven images named in 6.2. **Held-out set:** the 16 images of the table in 6.7, 2,833,752 bytes with v99. Results are on the held-out set unless stated. Eight more images only helped to train the start of 6.5. With all four additions, none of the 40 files I ran grew.
- **Content:** photographs and textures (scikit-image, scikit-learn), Canon 5D II raw crops, CT, MR, ultrasound and radiography from pydicom. I encoded most of them to SOF3 from their samples. Four of the 16 held-out ones are lossless streams as they came.
- All prototypes round-trip exactly on every one of these files.
- The set is small. Treat the total as an indication and rerun on your own 478 files before deciding.

**Reference:** on the 12 held-out SOF3 images JPEG XL (effort 9) takes 2,600,992 bytes and v99 takes 2,559,490. JPEG XL is much smaller on three DICOM test images: the ultrasound image, which holds 67 values (53,763 against 155,935), `mlut_18`, which holds 526 of 4,096 values and repeats itself (4,793 against 24,183), and `vlut_04`, which uses all 256 values but repeats itself (3,676 against 8,435). That points to what is missing (6.3, 6.4).

### 6.2 Least-squares fits local to a tile

v99's two online fits run in raster order, so their weights at a sample reflect the end of the previous row and everything to the left, not the texture just above. The prototype adds a fit from nearby data in both directions:

- For each colour and each tile of 8 samples across, keep the sums of the 23 inputs' products (matrix and right-hand side), multiplied by 0.8 at each new row.
- For a sample, add the sums of the tile to the left (including this row), its own tile and the tile to the right (rows above).
- Solve once a tile by Cholesky, with a ridge of 64 that shrinks the weights towards those of the current fast fit rather than towards 0.
- The prediction takes the place of a weak one in the blend, `dp[9]` = (LN + RN) / 2.

**Results.** Held-out -0.59 %. Best: `JPGLosslessP14SV1` -3.64 %, flower -1.13 %, china -0.92 %, MR -0.87 %. Worse: moon +0.31 %, `mlut_18` +0.69 %, `vlut_04` +2.00 %. On the tuning set: CT -7.90 %, astronaut -2.66 %, motorcycle -2.43 %, camera -0.87 %, `RG1` -0.41 %, grass -0.28 %, raw crop (cfa14a) -0.06 %.

**Parameters** are not critical: tiles of 4 to 16, decay 0.7 to 0.9 and ridge 16 to 512 give nearly the same sizes.

**Cost** in unoptimised scalar double code: +43 to +49 % (1.14 → 1.69 s on motorcycle). A release version has to be in integers to keep decoding identical everywhere. The update is 299 multiply-adds a sample and suits `pmaddwd`; the solve is about 250 multiplications a sample.

**Next steps, not tried:** its own slot in the blend instead of replacing `dp[9]`, which should remove the losses on images with few values; two decays at once; tile sums also for JPEG-LS near-lossless.

### 6.3 Match model for samples

The lossless coder has no model of repeats, although `jv_fam` already has an input for one that DCT values use. The prototype:

- hashes W, N, NW, NE, WW, NN and the colour to the last position with that neighbourhood;
- gives the sample found there as the expected value, with the confidence from the match length and recent success.

| Image | Change |
|---|---|
| `mlut_18` | -44.2 % |
| `vlut_04` | -23.6 % |
| ultrasound (ALOKA) | -4.8 % |
| `JPGLosslessP14SV1` | -2.3 % |
| `eCT` (not held out) | -2.2 % |
| `US1` (not held out) | -1.5 % |
| `JLSL_RGB_ILV0` | -1.0 % |
| photographs | 0 to -0.3 % |
| largest increase, any file | 9 bytes (0.005 % at most) |

It takes 16 to 19 % more time (1.14 → 1.37 s on motorcycle). This is the best ratio of gain to work, since practically nothing is lost. Screenshots and synthetic images should gain as the two table images do, but I had none to test.

### 6.4 Value map

Some images use few of their range's values. `PLAN.md` rejects a map as too rare in its 478 files, although it finds one image that would go from 80,448 to about 29,315. Medical data has enough such images to look at it again. Estimates from images re-encoded with ranks in place of values, without the cost of the table:

| Image | v99 | Mapped |
|---|---|---|
| `gdcm-US-ALOKA-16` (67 values, steps of 1024 and 3 strays) | 155,935 | 52,686 |
| `mlut_18` | 24,183 | 11,380 |
| `eCT` | 32,480 | 26,233 |
| CT `693_UNCR` (2,449 of 4,493 values) | 84,608 | 75,528 |
| Canon raw crop `cfa14a` (5,261 of 15,638 values) | 722,519 | 722,537 |

The table can be one bit a value of the range, coded adaptively. The share of the range in use does not tell when to map: the CT image gains 10.7 % at 55 %, the raw crop nothing at 34 %, since its gaps lie among a few bright values. The compressor should estimate the cost both ways, the table included, and take the smaller. The match model gets part of this gain (`mlut_18`), but only -4.7 % on the ultrasound image, where the map gives -66 %.

### 6.5 Trained start for `ls`

`prior.inc` has `jp_ls = nullptr` (13239) and `ja_ls = nullptr` (33526), so lossless images start untrained while DCT ones start from the trained tables. The tools support it (`PJ_VLL` in `IDX/prior.py` and `mk.sh`); the training set simply holds no lossless image. Four rounds on 18 lossless files (15 images, none held out) gave -0.08 % overall and up to -0.76 % on small images; one file grew by 0.04 %. It adds no work per sample.

### 6.6 More mantissa bits modelled

`jv_full<H_ls_v>::m` is 2 (`famvars.inc`). With 3, -0.03 %; with 4, -0.05 % (camera raw -0.08 %). Two medical images grow, by 0.05 and 0.18 % with 4. It is a one-line change and takes about 3 % more time.

### 6.7 All together

6.2 + 6.3 + 6.5 + 6.6, without the value map:

| Image | Change | Image | Change |
|---|---|---|---|
| `mlut_18` | -52.4 % | coins | -0.94 % |
| `vlut_04` | -33.4 % | `RG3` | -0.60 % |
| ultrasound (ALOKA) | -8.36 % | `JPEG-LL` | -0.54 % |
| `JPGLosslessP14SV1` | -7.05 % | page | -0.48 % |
| `JLSL_RGB_ILV0` | -1.51 % | `emri` | -0.47 % |
| flower | -1.27 % | gravel | -0.43 % |
| china | -1.04 % | raw crop (cfa14b) | -0.12 % |
| `MR2` | -0.97 % | moon | -0.05 % |
| **Total** | **2,833,752 → 2,782,301 (-1.82 %)** | | |

The three DICOM test images (`mlut_18`, `vlut_04`, ultrasound) make up more than half of the saving. The other 13 gain 0.87 % together: photographs 0.4 to 1.3 % but for moon (0.05 %), the camera raw crop 0.1 %.

### 6.8 Not worth proposing again

`PLAN.md` already records these as tried: a colour transform for lossless RGB, bias correction of the edge centres, mixer rates by row, warm-up on another image, larger tables, bit histories, fast second counters, count-scaled inputs, a novelty selector and APM outputs as mixer inputs.

### 6.9 Ordinary DCT JPEGs

The tile-local idea applied to the 49 interior fits, blended half and half with the running fit, gives 4,513,108 → 4,511,438 on 8 photographs (-0.037 %). That does not pay for its time. A network trained offline does far better on these images (3.6 % on Kodak): see `pjpg_review_dct.md`, section 6. I have not tried one on lossless images.

## 7. Suggested order

1. Refuse equal IN, OUT and RAW paths (3.1), fix `gc.bat` (3.2). Minutes each.
2. Match model for samples (6.3) and a trained start for `ls` (6.5). Both use parts that exist.
3. Value map (6.4), since it is cheap and large where it applies.
4. Tile-local fits in fixed point (6.2). The most work, and the only one that helps photographs noticeably.
5. The 64-bit divisions (5.3) if older Intel CPUs matter, and speed prototype 1 (5.2).
6. Cost check for damaged lossless images (3.3) and removal of the dead parser code (4.1).

Items 2 to 4 change the archive format, so they belong in one version step.
