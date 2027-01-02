# 20 ideas for smaller pjpg archives

Checked against pjpg at `e31e0df` (archive version 157) and against every row of `PLAN.md` §16. Where a row comes near an idea, the idea names it and says what is new. The first list is `pjpg-ideas-1.md`; its ideas and those of `PLAN.md` §15 are not repeated. Left out on purpose: neural networks (a separate project), deflate recompression, and anything about unusual containers. The subject is ordinary JPEG photographs.

"Measured" means a prototype in a scratch copy, built for this document. "Guess" means no number exists yet. The prototypes use floating point and start their new inputs untrained, so a finished integer version should save about as much or slightly more.

## Summary

1 to 6 are measured or follow from a measured one; the rest are grouped by the part of the model they change. Negative is smaller.

| # | Idea | Size | Decoding time | Basis |
|---|---|---|---|---|
| 1 | Each image coded in the best of 8 orientations | −0.28 % web, −0.11 % others | none (compressing 3 to 8 times slower) | measured |
| 2 | Interior fits' samples weighted by the error expected | −0.03 to −0.05 % | +2.5 % in the prototype, less as integers | measured |
| 3 | Luma predicted from similar decoded patches, by a flag per image | −0.04 to −0.18 % | far too much by plain search | measured |
| 4 | The same, offsets found by the compressor and sent | a part of 3 | small | guess |
| 5 | The same for chroma, at the luma's offsets | −0.03 to −0.04 % at most | small with 3 or 4 | measured with its own search |
| 6 | Chroma fits see how the luma just changed | −0.00 to −0.02 % | 2 to 4 inputs a chroma fit | measured |
| 7 | Two chroma-from-luma scales in a block | −0.02 to −0.05 % | small | guess |
| 8 | Chroma contexts from the luma to the right and below | −0.01 to −0.03 % | none to small | guess |
| 9 | Interior coded place by place in dense planes | −0.05 to −0.2 % on those images | 0 to +3 % | guess, from edges |
| 10 | Mixer weights as a shared row plus a context's difference | −0.02 to −0.06 % | small | guess |
| 11 | APM cells that learn fast first | −0.01 to −0.03 % | small | guess |
| 12 | Counters interpolated between two neighbouring contexts | −0.03 to −0.1 % | +3 to +6 % | guess |
| 13 | Final mixer with a second-order step | −0.01 to −0.04 % | small | guess |
| 14 | AC values bounded by the pixel range | −0.01 to −0.05 %, more with blown highlights | small | guess |
| 15 | The encoder's own bit costs as a context | −0.05 to −0.2 % on trellis-coded files | small | guess |
| 16 | Several trained starts, grouped by what codes best | −0.05 to −0.15 % | none | guess, bounds known |
| 17 | A run restarts from its most similar earlier state | −0.1 to −0.3 % with `-s` | none | guess |
| 18 | Images of a run coded in order of similarity | −0.1 to −0.3 % with `-s` | none | guess |
| 19 | A start learnt from the user's own collection | −0.2 to −0.5 % there | none | guess |
| 20 | Contexts for the period of resampled images | −0.1 % or more on those | small | guess |

**What to do first:** 1, then 2. Idea 1 is the only large measured gain that costs no decoding time; it costs compressing time. Then the cheap probes of 9, 14 and 16, which could each end an idea in an hour.

## Where the bits are

Bytes by part (`pjpg c -v -s -t 1`, version 157):

| File | Archive | 7x7 counts | Edge counts | 7x7 values | Edge values | DC |
|---|---|---|---|---|---|---|
| A10.jpg | 606,689 | 22,378 | 17,536 | 336,230 | 204,003 | 26,134 |
| mma.jpg | 1,191,956 | 144,018 | 110,475 | 501,318 | 285,121 | 150,430 |
| web photograph, 222 KB | 147,179 | 11,444 | 19,240 | 46,196 | 53,479 | 16,748 |
| web photograph, 392 KB | 311,447 | 12,253 | 18 | 162,255 | 122,548 | 14,293 |
| web photograph, 146 KB | 84,937 | 5,720 | 6,878 | 37,397 | 28,339 | 6,563 |

Values (7x7 and edges) take 66 to 91 % of these files. The contexts and mixers have been tuned many times, and new tweaks there now give about 0.01 %. What is left is mostly information the model does not use yet: other parts of the image (3 to 5), the direction it is read in (1), other images (16 to 19), and the encoder's habits (15, 20).

## How the numbers were made

| Set | Files | Version 157 |
|---|---|---|
| `va`: validation images | 19 | 600,811 |
| `kj`: Kodak at quality 90 4:4:4, 75 4:2:0 and 50 progressive | 36 | 2,121,018 |
| `hq`: large and high-quality photographs, with A10 | 23 | 4,823,166 |
| `tw`: photographs from web sites | 135 | 15,094,498 |

Percentages are against these sizes. The prototype with everything off is itself 0.003 to 0.013 % larger, so gains are understated by that much. Times are one thread's, compressing, which for this model is close to decompressing.

An idea is taken by the usual rule: about 0.015 % of size must pay for each 1 % of decoding time. Each one changes the format, so it needs a new version number (the next is 159) and a start relearnt with `pjpg p`.

---

## A. Measured

### 1. Each image coded in the best of 8 orientations

- **Mechanism.** The model reads an image from the top left. It predicts from above and from the left, so which side it starts from matters. The compressor tries the eight turns and mirrorings, codes the best one, and stores 3 bits. The decompressor turns the coefficients back when it writes the scan: a transposition of each block and sign changes of its odd rows or columns, with no loss.
- **Why it works.** Light, blur, noise and edges are not symmetrical. A sky above a forest teaches the model in one order and not in the other. On average the stored orientation is the best (the others are 0.04 to 0.6 % larger), but for a single image it often is not.
- **Measured** with `jpegtran` on the images cropped to whole MCUs, each coded separately:

  | Choice among | `tw` | `hq` | `kj` |
  |---|---|---|---|
  | stored and transposed | −0.112 % | 0.000 % | −0.010 % |
  | stored and the three mirrorings without transposing | −0.185 % | −0.090 % | −0.098 % |
  | all eight | **−0.277 %** | **−0.108 %** | **−0.107 %** |
  | all eight, only if 0.1 % smaller | −0.267 % | −0.097 % | −0.091 % |

  In `tw` the median file saves 0.13 %, the best 6.4 % (a small one), and ten files make half of the gain. In `kj` three quarters of it is one photograph, kodim08.
- **Choosing without coding everything.** Each orientation tried on the middle quarter of the image only, about twice the model's work in all:

  | Choice | `tw` | `hq` | `kj` |
  |---|---|---|---|
  | the best on the quarter | −0.213 % | −0.018 % | −0.071 % |
  | its best two and the stored one, then coded in full | −0.248 % | −0.075 % | −0.095 % |

- **What was tried before.** Version 19 codes an image transposed where EXIF says it was held sideways (`exif_side()`). Its row also has a trial of stored against transposed on 56 photographs: −0.01 %, as in `hq` and `kj` here. It measured the mirrorings only as a rule for all images, where they lose, not as a choice for each. It also found that no statistic of the coefficients tells which way is better, so the choice needs real coding.
- **Cost.** Decoding: none beyond reading the planes in another order. Compressing: 3 to 5 times the model's work with the quarter and two full trials, 8 times with all eight in full, and both spread well over threads. That makes it a candidate for a slower option, or for images under some size by default.
- **Care.** The kept image (a burst, a preview) has to be held in the orientation of the image that uses it: eight layouts instead of two. Partial blocks at the right and bottom edge come first after a mirroring; the measurement cropped them away. Images with an EXIF orientation must not be turned twice.
- **Nearest row.** "Images stored on their side".

### 2. Interior fits' samples weighted by the error expected

- **Mechanism.** Each of the 49 interior least-squares fits takes every sample with weight 1. Give a sample the weight sqrt(mean error / error expected here), held between 1/4 and 2, and limit a sample whose error was over twice the expected one.
- **Why it works.** One block of noise or of a hard edge moves a fit as much as hundreds of quiet blocks. The expected error is already known (`JLocErr`).
- **Measured.**

  | Variant | `va` | `kj` | `hq` | `tw` |
  |---|---|---|---|---|
  | power 1/2, errors limited at 2x | **−0.026 %** | **−0.047 %** | **−0.054 %** | **−0.036 %** |
  | power 1/2, no limit | −0.014 % | −0.036 % | −0.039 % | |
  | power 1, no limit | −0.007 % | −0.027 % | −0.046 % | |
  | the limit alone | +0.023 % | 0.000 % | +0.021 % | |

- **Cost.** A10 1.094 to 1.121 s (+2.5 %) in the prototype, which divides and takes roots in floating point. With a shift or an 8-entry table for the weight it should be under 1 %. At +2.5 % it would only just pay.
- **Do not extend it to the edges.** The same weighting of the edge fits is larger by 0.001 to 0.045 %.
- **Nearest row.** "Interior and edge fits split by the neighbours' nonzero count" (not taken: the halves learn too slowly; weights keep one fit).

### 3. Luma predicted from similar decoded patches, by a flag per image

- **Mechanism.** Before a luma block is coded, its surroundings are known: three pixel rows above and four columns to the left. Search the decoded area within ±32 pixels for the 8 places whose surroundings look most alike, average the 8 blocks found there, and transform the average. Its coefficients are one more input of the fits.
- **Why it works.** Fences, tiles, cloth, roofs, leaves and text repeat at distances the fits cannot see. Blocks at a fixed distance do not help (see "Measured now and left out"); blocks that look alike do.
- **Measured**, as a decompressor would do it, with each file restored exactly:

  | Variant | `va` | `kj` | `hq` | `tw` |
  |---|---|---|---|---|
  | ±16 pixels | −0.023 % | −0.139 % | −0.090 % | −0.084 % |
  | ±32 pixels | −0.041 % | −0.176 % | −0.119 % | −0.126 % |
  | ±64 pixels | −0.058 % | −0.193 % | −0.130 % | |
  | ±32 pixels with idea 2 | −0.067 % | −0.222 % | −0.175 % | −0.166 % |

  A quarter of the web photographs save over 0.14 %, the best 5.4 %, the median 0.05 %. A10 saves 26 bytes.
- **Cost.** The reason it is not first. With a plain search A10 goes from 1.09 to 1.45 s and a small Kodak image from 0.15 to 0.36 s; at ±16 pixels, 1.17 and 0.21 s. That is several times too much for the gain.
- **What would make it pay.**
  - A flag per image. Kept only for images that save 0.2 % or more, it stays on 26 of 135 files (16 % of the bytes) and keeps 72 % of the gain. All others decode as fast as now.
  - A cheaper search: start at the offsets that the blocks above and to the left found, and try a few around them. Or search only where the surroundings have texture.
- **Care.** A second input, the same prediction times its confidence, made small gray images up to 6 % larger. With the plain input alone no web photograph grew by more than 0.014 %.
- **Nearest rows.** The match model and the block copies (versions 86 to 89) look for exact repeats in drawn images; this finds rough ones in photographs.

---

## B. The same information, cheaper or used further

### 4. Offsets found by the compressor and sent

- **Mechanism.** As idea 3, but the compressor picks one offset per block or per 2x2 blocks, or none, and sends it. The decompressor only reads the pixels there.
- **Why it could work.** It removes the search from decoding. The compressor can also choose by the true block instead of its surroundings, which finds better matches.
- **Against it.** Offsets cost bits. A luma block of a web photograph takes about 10 to 30 bytes, and idea 3 saves about 0.5 % of that on a good image: about one bit a block. An offset of its own costs more. Only regions that share an offset (tiles, fences, windows) can pay, with the offset coded as "the same as above or left" nearly always.
- **Test.** In the prototype, count for the files that gain in idea 3 how many distinct offsets a 2x2 or 4x4 group needs before the gain is lost. The offset coder of version 89 can be reused.
- **Expected.** A third to a half of idea 3 on regular patterns, nothing on leaves and cloth.

### 5. Similar patches for chroma

- **Mechanism.** The same prediction as an input of the chroma fits. The luma block at the same place is fully known, so the match can be judged by the luma itself and not only by its surroundings.
- **Measured** with a search of its own (luma at chroma resolution around and inside the block, chroma around it): −0.029 % on `va`, −0.044 % on `kj`, −0.025 % on `hq`.
- **Proposal.** Take the offsets that the luma found in idea 3 or 4, divided by the sampling factors, and search nothing. The figures above are then the upper bound.
- **Limit.** The luma, Cb and Cr threads run beside each other, so the luma's offsets have to be handed over row by row, as its coefficients are.
- **Left out of it.** The same prediction as an input of the DC fit gives nothing (0.000 to −0.005 %).

### 6. Chroma fits see how the luma just changed

- **Mechanism.** A chroma fit has the luma at the same place and the chroma of the blocks around. It lacks the luma of those blocks. With it, the fit can say: "the luma changed this much from the block above, so the chroma changes by a share of that". For Cr, the same with Cb.
- **Measured.** The luma's two inputs: +0.002, −0.009, −0.003 % (`va`, `kj`, `hq`). Cb's two for Cr: −0.005, −0.007, −0.006 %. Both: −0.004, −0.020, −0.010 %.
- **Cost.** 2 to 4 more inputs in each chroma fit. Chroma has its own threads, so with several threads the total time does not change; with one it does.
- **Verdict.** Worth a place only with Cb's two inputs, or if a trained start for the new weights doubles the gain.

### 7. Two chroma-from-luma scales in a block

- **Mechanism.** pjpg predicts chroma from luma with one scale per block, learnt from the blocks around. Learn two: one for pixels brighter than the local mean and one for the darker ones (as VVC's multi-model mode does), or one for low and one for high frequencies.
- **Why it could work.** A block with a red roof against a blue sky has two relations between luma and chroma. At sharp edges one scale is wrong on both sides.
- **Test.** The frequency version first: two sums in `JPlane::cfl` instead of one, split at u + v = 4. It needs no pixel work. Then the brightness version: the luma pixels at chroma resolution (`px`) are already made in `code_block()`; split them at their mean, scale each half, transform once.
- **Expected.** −0.02 to −0.05 % overall. Version 121's better single scale gave −0.05 to −0.14 %, and this refines it.
- **Cost.** The frequency version is almost free. The brightness version costs one more small transform per chroma block.
- **Nearest row.** "A chroma block's scales from four blocks, and fits' inputs by them".

### 8. Chroma contexts from the luma to the right and below

- **Mechanism.** The luma plane is complete before chroma starts. Chroma's contexts use the luma block at the same place, but not those to the right and below, which tell whether an edge enters the block from the side not yet coded.
- **Test.** The counts' contexts first: the nonzero counts of the luma to the right and below, in place of or beside one weak index of `nz` and `ne` for chroma. Then the luma's gradient across the right and bottom border, as an input of the chroma edge fits.
- **Expected.** −0.01 to −0.03 %. Chroma counts are a small part, and the co-located luma already says most of it.
- **Cost.** Two loads a block. With threads, chroma has to wait for one luma row more.
- **Nearest row.** "The DC from the blocks to the right and below", which needed another coding order for luma; here the order already allows it.

---

## C. Coding the same predictions better

### 9. Interior coded place by place in dense planes

- **Mechanism.** The 7x7 block sends its count of nonzero values first and then the values until the count is used up. In a dense plane the count says little that the fits do not know. Drop it there, and let each place decide zero or not.
- **Why it could work.** Version 130 did this to the edges: large photographs became 0.2 to 1.0 % smaller, but those with many trailing zeros 9 to 16 % slower. Version 135 kept it for planes with few such zeros, where the time is the same. The 7x7 count is 3.7 % of A10 and 3.9 % of the dense web photograph above.
- **Against it.** The count is also a context for every value after it. Without it the values cost more; the question is which is larger.
- **Test.** First offline: dump the count's cost and the values' costs with the count's contexts replaced by the neighbours' count. If the values lose more than the count costs, stop there. An end-of-block flag per row could be a middle way.
- **Expected.** −0.05 to −0.2 % on dense planes, by a flag per plane as `ep_pick()` sets for the edges. Nothing on sparse ones.
- **Cost.** More zero decisions, no count: 0 to +3 % on planes chosen like the edges'.

### 10. Mixer weights as a shared row plus a context's difference

- **Mechanism.** Each mixer picks a row of weights by its context. A rare context's row stays near its start for a long time. Instead, the weights are the sum of a row that every context shares and of the context's own difference; both learn, the shared one at each decision.
- **Why it could work.** What is special about an image (its noise, its encoder) shifts all rows in the same way. Today each row has to find it out alone. Small images should gain most.
- **Test.** One family (`ac`) and its mixer with the most rows. Set the shared row to 0 and the differences to the trained start, so that the start codes as now.
- **Expected.** −0.02 to −0.06 %, most of it on images under 200 KB.
- **Cost.** One more vector addition in the prediction and one in the update, per mixer: 2 to 4 % if all four take it, so try one or two.
- **Nearest rows.** "The mixers' rows by how much of an image is coded" and "more first mixers" (nothing in either). They added rows, which learn more slowly; this makes them learn together.

### 11. APM cells that learn fast first

- **Mechanism.** The three APMs move each cell by a fixed shift (`arz` to `arm`, about 1/128). Give each cell a small count, so that it moves by 1/(n + 1.5) at first and by the fixed rate later. The counters already do this.
- **Why it could work.** The cells' values are trained, but an image that differs from the training set needs hundreds of visits per cell to say so.
- **Test.** Two or three low bits of a cell's 16 can hold the count, for a little precision. Every trained cell starts with the same low count, so that it can still move fast; cells the training never reached start at 0.
- **Expected.** −0.01 to −0.03 %, mostly on small images.
- **Cost.** A table look-up for the rate in the update.
- **Nearest row.** "A trained start for the counts' APMs" (nothing there, because those APMs have little weight; the value families' have more).

### 12. Counters interpolated between two neighbouring contexts

- **Mechanism.** A context holds a prediction cut into buckets. A value near a bucket's border is as close to the neighbour's statistics as to its own. Read both counters, weight them by the distance, update the nearer one (or both).
- **Why it could work.** The APMs do this already, and it is why they help. In the counter tables the cut loses precision for each table that holds a prediction.
- **Test.** The one or two densest tables of `ac` whose index holds the fit's prediction at a fine step. With the finer information the bucket count can fall, which wins back some cache.
- **Expected.** −0.03 to −0.1 %.
- **Cost.** One more row read per decision and table: +3 to +6 %. By the usual rule it needs −0.05 % or more, so one table is the likely limit.
- **Nearest rows.** "Value counters first reached: a coarse table's probability" (not taken) and the parametric inputs, which carry the same fine prediction by a formula. They may already hold most of this gain.

### 13. Final mixer with a second-order step

- **Mechanism.** The final mixer joins four outputs that are nearly equal, so its gradient steps mostly move all weights together and hardly tell them apart. Keep a 5x5 matrix of its inputs' products (or only its diagonal) and scale the step by its inverse, as an online Newton step.
- **Why it could work.** With nearly equal inputs, plain gradient steps are slow in exactly the direction that matters: which mixer is better.
- **Test.** Floating point first, one matrix per slot class. If that gives under 0.03 %, drop it. The diagonal form is a division by a running mean and easy in integers.
- **Expected.** −0.01 to −0.04 %. Learnt blends of the same outputs have given little before.
- **Cost.** The diagonal: two vector operations per decision. The full matrix: too slow except with a rare update.
- **Nearest rows.** "A learnt final blend", "a second final mixer", "steps by the inputs' norm" (not taken: one factor for all inputs, which does not help here).

### 14. AC values bounded by the pixel range

- **Mechanism.** Pixels are 0 to 255. Version 141 uses this for the DC after the AC is known. It also limits the AC: in a blown highlight or a black border, the blocks above and to the left are at the limit, so most AC values there would push pixels out of range.
- **Test.** First count: the share of blocks whose predicted DC is within a few steps of 0 or 255, and the bits they take. If it is under 1 % of the bits, stop.
  - Then a context bit, "the prediction is at the limit", in one mixer's row selector.
  - Then the real bound: the sign that pushes past the limit is less likely, given how far the block so far reaches.
- **Expected.** −0.01 to −0.05 % on average, 0.5 % on photographs with large white areas. The encoder rounds, so pixels go past the range by some steps, and the bound is soft.
- **Cost.** One comparison per block for the context bit. The bound per value needs the block's extreme pixels so far, which is expensive; only for blocks near the limit.
- **Nearest rows.** "Version 141" (the DC alone) and "Brightness as a context" (nothing there: it used the level in general, not the limit).

### 15. The encoder's own bit costs as a context

- **Mechanism.** mozjpeg and some phone encoders choose coefficients by their cost in the JPEG's own Huffman code (trellis quantization). They drop a lone ±1 after a long run of zeros, because it costs many bits, and keep the same value after a short run. pjpg knows the file's Huffman tables before the first block. For each place, work out what a ±1 would have cost there, and use it as a context for the zero decision.
- **Why it could work.** In such files the chance of a ±1 depends on the run in zigzag order, which pjpg's contexts hold only roughly because it codes the interior, then the edges.
- **Test.** Find the trellis-coded files of the web set by their tables (version 96 names mozjpeg's) and measure, per place, how the rate of ±1 falls with the run before it compared with the fits' prediction. No dependence, no idea.
- **Expected.** −0.05 to −0.2 % on those files, nothing on others. A per-image flag, or the share of lone ±1 values as the switch.
- **Cost.** A table of 16 run classes per image and one look-up per zero decision.
- **Limit.** The run before an interior place includes edge places that are coded later. Only the part already known can be used.

---

## D. What other images can teach

### 16. Several trained starts, grouped by what codes best

- **Mechanism.** Train 2 to 4 starts. Each training image belongs to the start that codes it in the fewest bytes, each start is relearnt from its own images, and this repeats until few images move. The compressor tries the first rows with each start and stores the number of the best.
- **What is new.** Starts chosen by quality were measured twice: −0.01 % and −0.04 %. What a start carries is not the quality, as the first of those rows says. Here the groups come from the coding itself: perhaps by noise, sharpening or encoder.
- **Test.** Two groups, mixers and fits only (small tables), 4 rounds of `pjpg p` each, on the 135 held-out web photographs with the better start chosen exactly.
- **Expected.** −0.05 to −0.15 % on images under 300 KB, less above. If two groups give under 0.05 %, stop.
- **Cost.** No decoding time. About 1.5 MB of program per start (3 MB with its counters), and a short trial in the compressor.
- **Nearest rows.** "A trained start for each quality" and "A trained start for each quality, its counters too".

### 17. A run restarts from its most similar earlier state

- **Mechanism.** With `-s` the model either goes on from the image before or restarts from the trained start (version 154). Add a third choice: save the small tables, mixers and fits after some images, and restart from the saved state of the image most like this one.
- **Why it could work.** An album mixes cameras and scenes. A web photograph after 4 unrelated ones is 1.19 % larger than alone, so the wrong state costs much. The right one should save something.
- **Test.** An oracle first: for each of 24 images of one album, code it after each of the others, and compare the best with the trained start and with the image before.
- **Expected.** −0.1 to −0.3 % with `-s` on mixed albums, nothing on single files.
- **Cost.** Memory: about 1 MB per saved state if only the small tables are kept, so 8 states. No decoding time beyond a copy per image.
- **Nearest rows.** "Version 154" and "A run's state started again at an unrelated image".

### 18. Images of a run coded in order of similarity

- **Mechanism.** The archive codes images in file order. Let the compressor sort them (same quantization tables, same size, same camera, near thumbnails) and store the order. The decompressor writes each to its place.
- **Why it could work.** It gives versions 8, 57 and 110 (an earlier image as context) and the learnt state more neighbours that fit.
- **Limit.** `STREAMING.md` promises output written from front to back with bounded memory. So sort only inside a window (a segment), and write with seeks where the output is a file, or hold the window in memory.
- **Test.** No format change is needed for a first number: sort the files of a few archives by quantization table and camera, join them, and compare the sizes with the unsorted join.
- **Expected.** −0.1 to −0.3 % on mixed folders, nothing on a camera's own folder, which is already sorted.
- **Cost.** Decoding time the same; memory for one window.

### 19. A start learnt from the user's own collection

- **Mechanism.** `pjpg p` learns a start and writes `prior.inc`, which is then compiled in. Let `c` and `d` also load a start from a file (`-p FILE`) and store its hash in the archive, so that `d` refuses the wrong one.
- **Why it could work.** One camera, one editor and one export setting give images with the same noise and the same steps. The general start was learnt from web images of many sources.
- **Test.** Nothing new to build: learn with `pjpg p` on half of a collection, compile, code the other half. This gives the exact gain.
- **Expected.** −0.2 to −0.5 % on a collection of one camera, more on small images (the start as a whole was worth 1.6 to 1.9 % on Kodak).
- **Cost.** No decoding time. The file (about 4 MB) must be kept with the archives. For a backup of 100 GB that is nothing; for a file sent to somebody it is useless, so it stays an option.

### 20. Contexts for the period of resampled images

- **Mechanism.** An image enlarged by a ratio p/q has blocks whose sharpness repeats with a fixed period, because each output pixel falls at a fixed phase between two source pixels. Find the period from the blocks' high-frequency energy (an autocorrelation by rows and columns in the compressor), store it, and use the block's phase as a context for the counts and as a row selector of one mixer.
- **Why it could work.** Web sites enlarge and reduce most of their images. Enlarged ones are the clear case: they lack high frequencies in a pattern that the blocks above and to the left do not show.
- **Test.** Make a few with known ratios (3/2, 4/3, 1.25) at quality 85 and look at the autocorrelation; then run the detector over the 135 web photographs and count the hits. Under 3 % of the files, stop.
- **Expected.** −0.1 % or more on those files, nothing on others.
- **Cost.** One table look-up per block.

---

## Measured now and left out

Percentages are for `va`, `kj`, `hq`, unless named. None of these should be tried again in this form.

| Idea | Result |
|---|---|
| Fit inputs from the blocks two above and two to the left | +0.008, +0.014, +0.008 % |
| APMs one after another instead of side by side (`PLAN.md` §15 point 16, #4) | averaged chain of two +0.004, +0.005, +0.004 %; of three +0.007, +0.009, +0.006 %; pure chain +0.03 to +0.04 % |
| A learning rate steered by the recent cost inside an image (§15 point 16, #5) | +0.011, +0.032, +0.027 % |
| A learning rate for each group of mixer inputs | no group gains on all sets; the best −0.037, +0.025, +0.013 % |
| The error's scale learnt by gradient from 5 to 7 features | interior −0.006, −0.004, +0.007 %; edges +0.005 to +0.023 %; DC 0 |
| The error's size from a second least-squares fit over magnitudes | interior −0.022, −0.019, −0.027 %, but it doubles the interior fits' work; edges nothing |
| The edge fits' samples weighted as in idea 2 | +0.029, +0.001, +0.045 % |
| Another filter from luma to chroma resolution (cosited, both ways, or wider), by a flag per image | fixed: −0.006 to +0.10 %; the best of four for each of 158 files −0.006 % |
| Similar patches as an input of the DC fit | 0.000, −0.005, −0.001 % |

## Already in `PLAN.md` as not taken

Listed so that they are not proposed again:

- **Fits:** a second fit at another forgetting; fits split by nonzero count; fits of a tile's own; planar and multi-angle predictions (−0.06 to −0.09 % for 6.2 % more instructions).
- **Counters:** fast second counters, bit histories, confidence inputs, limits per image, rows started from a coarser table, prefix counters for photographs.
- **Mixers and the output:** more first mixers, a second final mixer, a learnt final blend, a blend in the stretch domain, rates per image, rows by how much is coded, eight tables instead of sixteen (version 158, taken back).
- **Order and symbols:** edges before the interior, sign order, zero flags for an edge's tail, interior order by chance, DC from the blocks to the right and below (−0.09 to −0.15 %, another coding order).
- **Contexts:** brightness, two value sets mixed, a place's lattice as mixer context, chroma DC inside the RGB range, the first save's lattice by its parameters (0.03 % of web images' bytes at most).
