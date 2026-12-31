# pjpg v99: deduplication, existing and potential

Companion to `pjpg_review.md` (lossless JPEGs) and `pjpg_review_dct.md` (ordinary JPEGs).

Source: `shelwien1/pe2elf1`, branch `claude/confident-mayer-svzez5`, commit `87469b6`, directory `pjpg/`. File:line references are to that commit.

**[tested]** means I measured it. **[read]** means it comes from reading the source only. Sizes are in bytes. Unless a table says otherwise they are for `-s` (no segments), one thread.

## 1. Summary

pjpg has no general deduplication. It remembers one earlier image, 4 MB of earlier raw bytes, and the blocks already coded in the current plane. An image copied inside those limits costs about 10 bytes, and repeated raw bytes about 0.6 % of their size. A copy outside them is coded again in full.

| Finding | Result |
|---|---|
| **Fault: an EXIF thumbnail turns the image copy off** | Coding a photo's own thumbnail destroys the kept coefficients. The same photo twice then costs 4.6 KB extra instead of 10 bytes, and a burst of four shots gains 0.8 % from being together instead of 15.2 %. Fix: save the kept image before the thumbnail and restore it after. |
| **Fault: an unrelated image of the same size is taken as context** | In 4 of 6 pairs of different synthetic screenshots, this made the pair 9 to 12 % larger than ignoring the earlier image. |
| Only the last image is remembered | A B A costs A twice. A store of earlier images, or a byte-level pre-pass, removes this. |
| A small edit costs far more than the edit | The same screenshot again with a dialog added costs 9.6 KB, and 1.4 KB with a "same block" flag. |
| Nothing crosses a segment (inputs of 8 MB or more) | A 2.2 MB photo six times: 4,840,054 by default, 1,585,178 with a byte pre-pass. |
| Real files | A 24.9 MB tar of 193 camera files, 14 of them repeats: 5.6 to 6.0 % smaller. |

The thumbnail fix, the image store and the block flag were built into a copy of pjpg, and every round trip was exact. The byte pre-pass is a separate program. All of these change the archive format. Only the context choice (4.2) does not, because the encoder alone makes it.

## 2. What exists

| What is reused | How | Range and limits | Where |
|---|---|---|---|
| Whole image, exact | One flag, `kCtlSame` (version 65), then the coefficients are copied. Compared as coefficients, so progressive, arithmetic and re-optimised copies match. | The one kept image, unmoved, same quantization tables, not cut | `jmodel.inc:4547-4563` |
| Turned, flipped or cropped copy | The kept blocks are turned or cut first, then as above (version 55) | Whole iMCUs only | `kt_apply()` `jmodel.inc:4011`, `kc_apply()` |
| Similar image as context | Same place, moved as a whole or by tiles, through a tone curve, or scaled (versions 8, 9, 49, 50, 55 to 60, 64) | The one kept image | `tmp_open()` `jmodel.inc:3067`, `tmp_pick()` `:3636` |
| Which image is kept | Kept only if a related image follows | Next image starts within 1 MB; 64 to 2^20 blocks | `next_form()` `coro.inc:4723`, `try_jpeg()` `:4186-4265` |
| Lossless image, exact or similar | The kept image's samples as context (version 11). There is no copy flag, so an exact copy still costs about 400 bytes. | The one kept image, 2^24 samples | `ll_tmp_pick()` `jmodel.inc:6773` |
| Repeated blocks within a plane | Match model, whole-block flag, and offsets for drawn text (versions 86 to 91) | Current plane only; starts empty for each plane | `mt_open()` `jmodel.inc:1751`, `mt_bflag()` `:2777` |
| Raw bytes | Match model that predicts the next byte. It is not a copy, so every byte still costs something. | The last 4 MB | `model.inc:113`, `:445` |
| Known data | 8 ICC profiles, standard quantization and Huffman tables, taught headers | Built in | `iccdict.inc` |
| ICC grids | Copied from an earlier grid of the same shape (version 61) | 32 grids | `coro.inc:451`, `:1989` |
| Copies inside text | base64, hex, ASCII85 and C arrays are decoded first, so they match a binary copy | As for images | `nf_text()` |

Two limits apply to everything above:

- **Segments.** Inputs of 8 MB or more are cut into pieces of 4 MB or n/16, whichever is larger. Each piece is an independent archive (`pj_segments()`, `coro.inc:776`). `-s` turns this off.
- **Search is forward only.** The encoder decides whether to keep an image by looking at what follows it, not by looking for an earlier match.

`PLAN.md`, the README and the docs do not mention matching over a longer range.

## 3. Where it stops [tested]

"Extra" is the archive size minus that of the unique content.

A is a 95,820-byte photo with an EXIF thumbnail (64,733 compressed). An is A without metadata. B and B2 are Kodak images at quality 75. C is a 181,762-byte photo with a thumbnail. L and L2 are SOF3 images.

| Input | v99 | Extra | Why |
|---|---|---|---|
| An An | 61,845 | 10 | works |
| B, B rotated 90 | 74,485 | 59 | works |
| B, crop of B | 74,441 | 15 | works |
| A A | 69,380 | 4,647 | thumbnail |
| C C | 195,914 | 14,152 | thumbnail |
| A, A as progressive | 67,121 | 2,388 | thumbnail |
| A B A | 186,370 | 47,187 | one image kept |
| B B2 B B2 | 269,368 | 131,727 | one image kept |
| A B C A B C | 631,281 | 310,769 | one image kept |
| L L2 L | 886,730 | 320,098 | one image kept |
| L L | 322,424 | 398 | no copy flag for lossless |
| A, 1.2 MB random, A | 1,313,045 | 46,766 | next image over 1 MB away |
| A cut short, twice | 62,988 | 30,482 | cut images are never kept |
| Random 2 MB, twice | | 12,314 | 0.6 % per repeated byte |
| Random 4.3 MB, twice | 8,507,728 | 4,207,718 | beyond the 4 MB ring |

## 4. Two faults in what exists

### 4.1 A thumbnail destroys the kept image [tested]

A nested thumbnail is coded after its photo and takes the photo's pixels as context. To get them, `tmp_open()` calls `kp_pixels()` (`jmodel.inc:4234`, called at `:3116` and `:3129`). That function frees the kept coefficients and sets `kp_mode = 2`.

The next photo then finds pixels only. `kCtlSame` needs `kp_mode == 1`, so the exact copy is off. So is the block-level and tile-motion context.

`PLAN.md` measured the copy feature on A10, which has no thumbnail, so the test did not show this. Most camera files have one.

| Input | v99 | With the fix |
|---|---|---|
| A A | 69,380 | 66,702 |
| C C | 195,914 | 184,634 |
| A An | 67,110 | 64,721 |
| 4 burst shots, no thumbnails (683,505 separately) | 579,315 | 579,315 |
| 4 burst shots, with thumbnails (688,315 separately) | 682,493 | **582,252** |

What remains in A A and C C is the second thumbnail, whose own predecessor is no longer kept. The image store (5.1) removes that too.

The burst is synthetic: four shifted crops of one photo with added noise, 1600x1200, quality 90. I had no real burst to test.

**Fix:** copy the kept image before nested images are coded and restore it afterwards, in `code_nested()` (`coro.inc:4280`) and `dec_nested()` (`:5515`). It took about 15 lines plus the save and restore functions. It holds 2 bytes per coefficient more while the thumbnail is coded.

### 4.2 An unrelated image of the same size is used as context [tested]

`tmp_pick()` decides whether the kept image helps by comparing estimated costs. The estimate for "do not use it" leaves out the block match model, which makes drawn images much cheaper **[read]**. So it can choose the kept image when that is the worse choice.

I took the top and bottom halves of synthetic screenshots and charts, saved them as two JPEGs, and forced the choice both ways:

| Pair | v99's choice | Kept image not used | Loss |
|---|---|---|---|
| Chart, quality 80 source | 14,102 | 12,712 | 10.9 % |
| Chart, quality 95 source | 11,616 | 10,336 | 12.4 % |
| Web page, quality 75 source | 52,426 | 47,967 | 9.3 % |
| Web page, quality 90 source | 49,724 | 45,325 | 9.7 % |
| Terminal, two versions | 62,716 | 62,716 | none |

The first four are also larger than the two halves compressed separately.

The context is still worth having for related screenshots. The same pages scrolled by 37 or 160 pixels are 8 to 34 % smaller with it. A fix therefore has to choose better, not switch it off. Coding the luma plane both ways for planes that take the match model would settle it, at the cost of encoder time. I did not write that.

## 5. Potential features

### 5.1 A store of earlier images [tested]

Keep the coefficients of every coded image up to a memory limit. For each new image the encoder looks for an exact match by hash. If there is none, it takes the nearest of the last 64 images of the same dimensions, by luma DC difference. It codes the index, and the chosen image becomes the kept image. The rest of the existing code then runs as it is.

| Input | v99 | Store (includes the 4.1 fix) | Unique content |
|---|---|---|---|
| A A | 69,380 | 64,749 | 64,733 |
| C C | 195,914 | 181,730 | 181,762 |
| A B A | 186,370 | 139,220 | 139,183 |
| B B2 B B2 | 269,368 | 137,653 | 137,641 |
| A B C A B C | 631,281 | 320,574 | 320,512 |
| Bursts of two scenes, alternating | 1,373,008 | 833,899 | |
| Newton's cradle, looping Motion JPEG | 44,354 | 39,917 | |
| L L2 L (lossless store, exact copies only) | 886,730 | 566,636 | 566,632 |

- **It handles what a byte match cannot:** copies with different entropy coding, changed metadata, or merely similar content.
- **Files that hold their own thumbnail twice** also gain. Some Fuji files do: `FinePixS2Pro.jpg` went from 22,284 to 19,384.
- **The nearest-DC choice is not always best.** The single burst with thumbnails came out 962 bytes larger than with the fix alone.
- **Regressions:** of 47 single files, the worst grew by 1 byte. The total fell by 11,604 bytes.
- **Memory is the main cost, in the decoder too.** It is 2 bytes per coefficient, about 36 MB for a 12-megapixel 4:2:0 photo. On the real tar, peak memory rose from 463 to 839 MB with a 512 MB limit. With a 64 MB limit nearly all the gain was lost, because the copies were far apart.

For exact copies the decoder could avoid the store by parsing the earlier image again from the output it has already written. That would leave only hashes and positions in memory. Untested.

### 5.2 A "same block" flag against the kept image [tested]

When an image is an edited copy, each unchanged block is still coded value by value in the kept block's context. A flag per block, predicted from the neighbours' flags, replaces that.

| Input | v99 | With the flag (and store) | First image alone |
|---|---|---|---|
| Web page (q75), then with a dialog added | 33,770 | 25,589 | 24,147 |
| Web page (q90), then with a dialog added | 32,112 | 24,232 | 22,808 |
| Terminal, then with a dialog added | 21,999 | 16,207 | 15,161 |
| Chart, then with a dialog added | 9,078 | 6,565 | 5,518 |
| An, then with a 96x64 patch wiped | 64,935 | 62,059 | 61,835 |
| B, then with a 64x64 patch wiped | 78,817 | 74,595 | 74,426 |
| B, then with a caption, same tables | 80,965 | 77,305 | 74,426 |
| 12 frames, still scene with a moving patch | 120,460 | 95,123 | |
| An, An rotated 180 (partial iMCUs at the edges) | 64,029 | 61,950 | 61,835 |

- **It must be switched per image.** `PLAN.md` rejected a copy flag for video because a repeated block there costs only 1.1 bits in context. My clips agree: always on, two of three grew by 0.4 to 0.6 %. With the flag used only when at least 70 % of the blocks are equal, all three stay within 2 bytes of the result without it.
- **It must also run on planes that take the block match model.** Without that, the web page with a dialog only fell to 33,732.

### 5.3 A byte-level pre-pass over the whole input [tested]

Find long repeats in the raw input before segmenting, replace each with a reference, and compress what is left. The reference applies at any distance, to any data and across segments. The decoder needs only the output already written.

I tested it as a separate program with a minimum match of 32 KB. The sizes count 8 bytes per reference; written as plain variable-length numbers they take 8 to 12. Restoring the input from the references was exact for the four cases I checked (the real tar twice, the six photos, and random data). These use default settings, so segments are on for inputs of 8 MB or more:

| Input | v99 | v99 with `-s` | With the pre-pass |
|---|---|---|---|
| 2.2 MB photo, six times (13.4 MB) | 4,840,054 | 1,700,396 | 1,585,178 |
| Two large images, three times (14.7 MB) | 10,576,363 | 10,514,920 | 3,525,443 |
| Random 4.3 MB, twice | 8,600,010 | 8,507,728 | 4,300,018 |
| 3 MB random, 8 MB other, same 3 MB | 14,000,010 | | 11,000,018 |

It is also fast. The search took 4 to 6 ms per MB. The six-photo file took 6.5 s of CPU time instead of 35.7.

**A match inside a JPEG is dangerous.** Removing part of an image leaves the rest undecodable, so it is coded as raw bytes:

| Input | v99 | Minimum 4 KB | Minimum 32 KB |
|---|---|---|---|
| An, then with a patch wiped | 64,935 | **130,225** | 64,935 |
| A, then A damaged | 127,283 | 64,754 | 96,496 |
| Real tar, default settings | 15,463,727 | 15,093,675 | 14,602,385 |

A length limit alone is not a safe rule. A better one is to replace only whole images, raw data outside images, and images that will not decode anyway. I did not write that rule.

It finds nothing in a copy whose Huffman data was rewritten, such as `jpegtran -copy none` output.

### 5.4 The two together [tested]

| Input | v99 | Pre-pass (32 KB) | Store and flag | Both |
|---|---|---|---|---|
| A A | 69,380 | 64,741 | 64,749 | 64,741 |
| A An | 67,110 | 67,110 | 64,721 | 64,721 |
| A B C A B C | 631,281 | 320,520 | 320,574 | 320,521 |
| L L2 L | 886,730 | 566,640 | 566,636 | 566,640 |
| A cut short, twice | 62,988 | 32,514 | 34,007 | 32,514 |
| An, then with a patch wiped | 64,935 | 64,935 | 62,059 | 62,059 |
| Real tar | 15,363,120 | 14,602,385 (default settings) | 14,446,755 | 14,460,410 |

They overlap on plain copies. Only the pre-pass handles raw data and crosses segments. Only the store and flag handle recoded, edited and similar images.

### 5.5 Not tested

| Idea | Why it might help |
|---|---|
| Copy flag for lossless images | Saves about 400 bytes per copy, and the time to code it |
| Turned and cropped copies found in the store | B B2, then B rotated, still costs 211,650, because the store compares only equal dimensions |
| Block match across images | A logo or the same text at another place in a later image. The tables now start empty for each plane. |
| Segment cuts placed with duplicates in mind | Keeps a pair in one segment, without a pre-pass |
| Larger ring for raw bytes | Simple, but still 0.6 % per repeated byte. The pre-pass is better on both counts. |
| Choosing the stored image by thumbnail or by trial | The nearest-DC choice lost 962 bytes on one burst |

## 6. How common duplicates are

- In 424 camera JPEGs (914.7 MB, metadata-extractor and exif-samples collections), 15 files are exact copies under other names. They total 2.16 MB, or 0.2 %. No other files share scan data.
- The 24.9 MB tar holds the 193 of those files under 450 KB, with 14 repeats (1.42 MB). It favours deduplication, because the repeats are all small files.
- On that tar, exact copies alone account for 95 % of the store's gain. The thumbnail fix alone gives 0.05 %, because the collection has no bursts.

These are test collections. A photo folder with bursts, a backup, a mail archive or a set of screenshots will differ, and I had none to measure.

## 7. What was not checked

- **Times** are single runs on a noisy machine. Only the large differences are reliable.
- The prototype is not thread-safe. It was run with `-s -t 1` only.
- Not tried: `-r RAW` together with any of this, mutated archives of the new formats, and the screenshot results on real screenshots.
- The pre-pass was not built into pjpg. References across segments would have to be resolved after the segments are decoded, or in input order.

## 8. Suggested order

1. **Thumbnail fix (4.1).** It is small, and it makes the existing burst and copy features work on ordinary camera files.
2. **Byte pre-pass (5.3)** in the driver, with a rule that never splits a decodable image. It gives most of the gain on plain copies, costs little memory, and is the only one that helps large inputs with segments on.
3. **"Same block" flag (5.2)**, with the 70 % rule. It needs no extra memory, and helps screenshots and edited copies most.
4. **Better choice of context for drawn images (4.2).**
5. **Image store (5.1)**, for recoded copies and alternating scenes. It comes last because the decoder has to pay for the memory.
