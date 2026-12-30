# gstt2: an encoder planned anew from the decoder

**Aim.** Encode much faster, into archives no larger than the current
encoder's, without changing what the decoder does. The archive format, the
bank (`bank.inc` and `bank_cl.inc`), the integer network (`net.inc`) and
the range coder (`ac.inc`) stay as they are, so every archive the new
encoder writes decodes with any gstt2 of this format. Everything else is
the encoder's own choice and is re-planned here: segmentation, the bank's
configuration, how the networks are trained, coding and verification.

**Status.** This is a plan. Numbers are measured unless marked *estimate*,
and each says where it comes from. There is no GPU in the container where
this was written: GPU numbers come from the logs of the RTX 3090 runs, or
are estimates.

- **M1 is done.** The bank pass records p; coding reads the record on the
  host's threads. book1, wcc386 and f05_200.bmp, bank alone and with the
  network, came out identical to the encoder before, on the host and on
  Intel's OpenCL device (W = 64, short training runs). Coding: book1 1.2 s
  → 0.1 s here; wcc386 on Intel's OpenCL 7.3 s → 0.1 s.
- **M2 is done.** The fine-tune schedule (`-E`), built-in starts for text
  (Project Gutenberg novels) and x86 code (SQLite for i386), both public
  domain, starts from a file (`-w`, written by `-N`), and the archive's
  first segment of 1 MiB or more for a class without one. A given start
  stays the start of every segment of its class, which M3's batching
  needs: it also compressed better than segment 1's network as the start
  of segments 2 and 3. Results and the choice of the corpora are in the
  README (*Starts*): book1 −0.47% in 63% of the time, wcc386 −0.19% in
  71%, enwik8's first 3.5 MB in 3 segments −0.03% (−0.11% against the
  encoder before M2), training 218 s → 167 s.
- **M3 on the 3090** (enwik8, default options): 21,431,395
  bytes in 517 s (decoded in 5.4 s). The encoder before the plan gave
  21,004,761 in 1,867 s and 21,050,150 with `-e 40` in 999 s, but that
  build had `-l 0 -C 0` as its defaults (its log: 13 contexts and 963
  lanes of 4 KB in segment 1, against 8 and 1,312 of 3 KB now), which
  compress 1.75% better. Measured with these settings it gave 21,231,041
  in 1,808 s at `-S 5373952` (24 segments, 80 epochs from scratch);
  scaled to the default `-S` by the earlier defaults' ratio
  (21,004,761 / 20,865,678), about 21,373,000: M2 and M3 together are
  about +0.27%. On segment 1 alone (3,946,208 bytes), on the host: from
  the built-in start 841,990, 40 epochs from scratch 842,424, and 80 from
  scratch on the 3090 840,597. A start gains little on a segment of 4 MB.
  On the 3090 a batch of 15 cost about 7.5 times one segment: each lane
  read all the weights at every step. `net_fwdbwd` now computes a row
  for LB lanes (README, *Lanes a work-group*), with the archives as before.
  On Intel's OpenCL, M3's kernels one segment at a time gave M2's
  archives, and batches of 4 those of one segment at a time, which
  decode. A CPU device gains nothing from batches, so it takes one at a
  time by default.

**In short.**

- On the 3090, training is 94% of the encoder's time, and it reaches 1.7%
  of the GPU's FP32 peak (section 3).
- **Fewer epochs.** Every network starts from a trained one instead of
  from random weights, with the size penalty ramped in. Measured on the
  host: 40 epochs from such a start beat 80 from scratch by 0.24% on
  enwik8's second megabyte, and by 0.32% on book1, whose start was trained
  on another file (section 5).
- **A busy GPU.** All of a file's segments train in the same launches,
  then a step kernel keeps its weights on chip (4.4 b, c).
- **The bank once.** One recorded bank pass per segment after the search;
  coding reads the record (4.3, 4.5).

## 1. What the decoder fixes

### Container

`"GST5"`, then the files (name, size, FNV-1a checksum), then the
segments. A segment is a list of runs (file, offset, rest) and a mode byte:
0 raw, 1 bank, +16 for the x86 transform, which is undone after decoding.

### A bank segment

| field | the decoder accepts |
|---|---|
| `csize` (lane length) | 1 .. n, at most 2,048 lanes |
| flags: network bit, `gt` (4 bits), `gn` (2 bits) | gt ≤ 9, gn ≤ 3, (128 << gt << gn) ≤ 65536 |
| `lr`, `lr2` | 0 .. 255 |
| `tb` (log2 slots, at most) | 1 .. 20; all tables ≤ 1 GiB |
| `B` (epoch bytes) | 1, 2, 4, 8, 16 |
| `R` (record length) | ≤ 2^20 |
| K, the contexts | 6 .. 32 numbers < 64 (`kPool`) |
| header stream | the alphabet mask, each lane's stream length − lo |
| network | e/16, h/16 (e ≤ 64, h ≤ 256), 15 multipliers \|M\| ≤ 2^32, weights \|q\| ≤ 2047 in `NetWCoder`'s code |
| lane streams | back to back, without their trailing 0xFF bytes |

### The probabilities

- **The bank.** For coded bit j of lane b, the bank's 16-bit probability
  `p` is a function of the configuration and of the bytes before it in
  lockstep order. That means every lane's bytes before the current epoch,
  plus the lane's own bytes in the epoch (epochs of 1, 2, 4, then B bytes;
  `bk_epoch`). Updates do not depend on order.
- **The network** (when present). Its state depends only on the lane's own
  earlier bytes. The coded probability is
  `sq[Final(st[p>>4], g, V[node]·y + vb[node])]`, all integer.
- **The coder** codes only the bits that the alphabet leaves open
  (`tree.id[c0] ≥ 0`). The forced bits are not coded, though the bank
  still learns from them.

### What follows for any encoder

1. **The bank does not depend on the network.** One bank pass that records
   `p` for every coded bit gives both the bank-alone streams and the
   streams with any network, and their exact sizes, without running the
   bank again. The current encoder runs the bank over every whole segment
   two or three times after the search (the bank pass, coding with the
   network, then coding without it when that could win), plus the host's
   64-byte check of every lane.
2. **The network's loss depends only on the bytes and the record.** Each
   segment's network is its own problem, so the segments' trainings are
   independent work.
3. **Exactness is needed only at the end.** Training runs in float and only
   approximates the decoder. Coding uses the decoder's own integer network,
   so whatever weights the encoder picks, its streams are exact by
   construction.

## 2. What the encoder chooses

| choice | current encoder | effect |
|---|---|---|
| segments | order-0 entropy splits and merges (`seg.inc`), M = 12,000, cap `-S` 4 MiB | one network and one configuration each |
| x86 transform | detector per segment | |
| lanes | up to 1,312 of 2 KB or more (`-l`), halved while that gains 3% | decoding speed: an RTX 3090 runs 16 lanes an SM at once |
| B, `gt`/`gn` | 8; 5,2 | decoding speed against size |
| contexts, `lr` | search on a sample, at most 8 (`-C`) | size; decoding speed (one pass of 32 work-items up to 8) |
| `R`, `tb` | `FindRecord`; 19 or 20, fitted to 1 GiB | |
| network | h64 e32, trained from scratch, kept if model + data is smaller | enwik8 −6.5%, book1 −2.2%, wcc386 −7.6%, f05_200.bmp not kept |
| weights | quantization-aware training, learned step per group | |

## 3. Where the time goes now

**enwik8 on the RTX 3090** (log logM_c: `-S 5373952 -l 1312 -C 8`, 24
segments, 21,231,041 bytes):

| stage | s | share |
|---|---|---|
| context search | 45.3 | 2.5% |
| bank pass | 8.8 | 0.5% |
| network training | 1,703.7 | 94.3% |
| coding | 7.6 | 0.4% |
| total | 1,807.6 | |

The training is 4,026,080 steps. A step is 64 lanes × a window of 32 bytes,
and its kernels take, in µs: `fwdbwd` 228.6, `wgrad` 80.8, `wgemm` 66.4,
`update` 10.4, `quant` 8.8, `step` 10.8 and `stats` 6.2 (the last two from
40% of training on). That is about 405 µs of kernels a step, 1,630 s in
all, and 423 µs a step with everything else.
A segment trains in 52 to 131 s, then evaluates in 0.7 to 1.2 s. The bank
alone would code 22,656,786 bytes in all; with the networks, 21,190,292.

**The arithmetic.**

- The forward pass is about 20.8 K multiply-adds a byte: 3·h·(e+h) =
  18,432 for the gates, 2,048 for O, about 7 coded bits × 32 for V, and
  64 for G.
- The backward pass is about twice that, so a byte costs about 125 kFLOP an
  epoch.
- enwik8 × 80 epochs is about 1.0 PFLOP: 28 s at the 3090's 35.6 TFLOPS
  FP32 peak. The trainer reaches about 0.6 TFLOPS, 1.7% of peak.
- This container's host trainer, on 4 vCPUs, reaches 0.10 to 0.14 TFLOPS
  (enwik8's second megabyte, 80 epochs, in 72 to 98 s). The 3090 trains
  only 4 to 6 times as fast.

The reason is the step's shape. `net_fwdbwd` runs 64 work-groups of 64
items: 128 warps, on a GPU that holds 82 × 48 = 3,936. Each warp goes
through 32 dependent time steps with 10 barriers each, about 7 µs a time
step, and that is latency, not work. One window position over 1,312 lanes
takes 21 such steps, one after another, and the segments also follow each
other.

**book1 on this container's host** (4 vCPUs, new defaults, 104.7 s): search
26.6 s, bank pass 2.9, training 73.9, coding 1.2. wcc386 (96.6 s): 45.1,
1.9, 48.4, 1.1. f05_200.bmp (75.8 s): 41.4, 1.4, 32.3 (stopped at 65%),
0.6.

So on a GPU the training is the encoder. On the host the search is a
quarter to a half of the time as well.

## 4. Design

Training time is bytes × epochs × FLOP a byte ÷ the FLOP rate reached.
Section 4.4 cuts the epochs (a), raises the rate (b, c) and trims the FLOP
(c). The other sections take the rest of the time from the search, the
bank and coding.

### 4.1 Segments

Keep `seg.inc`'s method: its time is negligible. One change, for the
decoder's sake and not the encoder's: when a cut gains little, prefer
segments of at least 1,312 × 2 KB = 2.7 MB, because a smaller segment
leaves an RTX 3090 partly idle while it decodes (enwik8's 571 KB segment
runs 279 lanes).

### 4.2 The configuration (contexts, rates)

Currently each candidate is one bank run over the sample, the first
quarter of every lane. A segment's search runs:

- 2 to 4 candidate sets;
- at `-C`'s cap, removals one at a time down to the cap: 34 runs from the
  text set's 12 contexts, 115 from the binary set's 18, 189 from 22;
- a round of about 48 single changes, plus 12 swaps at the cap.

For text that is about 100 runs, some 25 times the segment's bytes of bank
work. At 1,312 lanes the 3090 is already full with one configuration, so
running several configurations in one launch would not raise the bank's
throughput, except over the short epochs at a sample's start. The lever is
less bank work:

- **Screen on a small sample, confirm on the large one.** Rank a round's
  changes on 1/16 of each lane, then score the best 4 on the quarter
  sample. All candidates see the same bytes, so the comparison is paired
  and needs few bytes.
- **Start from an 8-context set** for each class (text, binary, records),
  chosen offline from a corpus. This removes the removals, the largest part
  at the cap (f05_200.bmp's candidate sets have 18 to 22 contexts).
- **Reuse across a file's segments.** Segment k starts from segment
  k − 1's choice and runs only swaps of its weakest contexts. enwik8's 24
  segments are all text.
- Target: enwik8's search from 45 s to ≤ 10 s on the 3090; book1's from
  26.6 s to ≤ 8 s on this host.

### 4.3 One bank pass, recorded

- The bank pass already writes, for every coded bit, the `st` that the
  trainer reads (`Bank::dump`: n × 8 slots of 2 bytes, 64 MiB for a 4 MiB
  segment). Write `p` (16 bits) there instead. The trainer takes
  `st[p >> 4]`, the bank alone codes `p`, and with a network the coded
  probability is `sq[Final(st[p >> 4], g, Node)]`. The pass also gives the
  bank-alone cost Σ −log2 p.
- Then the two coding passes that run the bank again (with the network,
  and without it when that could still win) go: section 4.5.
- The device is checked as now: the host runs the first 64 bytes of every
  lane, and the records must agree to the bit.
- The half-lanes trial (images) runs on the search's sample instead of
  whole-segment passes.

### 4.4 The networks

This is the stage that decides the encoder's speed.

**(a) Start from a trained network.** All measured on the host (section 5).

The schedule of a fine-tune:

- Load the start, stored canonically (257 symbols × e, 256 tree nodes) and
  mapped onto the segment's alphabet.
- The bank's input and the quantizer are on from the first step. The rate
  warms up over 20 steps, then follows the cosine as now. The weight
  average over the last 20% stays.
- The size penalty ramps from 0 to full over the first half. With the
  full penalty from the first step, a start from another file was pruned
  to 1,359 bytes of model and kept little of its gain: book1 at 20 epochs
  came out +1.05% instead of +0.19%.
- 40 epochs: −0.24% on enwik8's 1–2 MB (start: its 0–1 MB) and −0.32% on
  book1 (start: enwik8's 0–1 MB), against 80 from scratch. 20 epochs:
  +0.01% and +0.19%.

What a start has to be:

- **Trained in full, on plenty of data.** Starts trained less well gave
  enwik8's 1–2 MB, at 20 epochs:
  - +0.29% from 20 epochs of 0–1 MB;
  - +0.25% from its own first 256 KB (80 epochs; book1 from its first
    192 KB: +0.88%);
  - +0.27% from 0–1 MB without the size penalty (`-L 0`).
- **Not necessarily adjacent.** enwik8's 2.5–3.5 MB from 0–1 MB, at 20
  epochs with the full penalty at once: +0.06%.

Where the start comes from:

- **A file of several segments.** One start for all its segments, so
  that they stay independent and fine-tune together (b). A chain, each
  segment from the one before, would make each wait for the last. The
  start is the class's built-in one; in a class without one, the first
  segment's network, trained in full from scratch. (Measured: on enwik8's
  first 3.5 MB the built-in start served segments 2 and 3 better than
  segment 1's network fine-tuned from it.)
- **A single segment** (book1, wcc386). A built-in start for text and x86
  code, trained offline and stored in the executable, 37 KB each packed
  to 8 bits (README, *Starts*). The decoder never sees it, because the
  archive holds the final weights.
- Classes without a start, and inputs where the network loses (images),
  train as now. The early stop applies to fine-tunes as well, at 55% with
  this schedule.

**(b) Train many segments at once.** The segment becomes a grid dimension
of every trainer kernel.

- Each segment keeps its own weights, Adam moments, step count and
  schedule position. Per-segment scalars (rate, penalty, quantizer on)
  come in one struct argument instead of scalar arguments.
- A segment that finishes leaves the batch, and the next one in the queue
  takes its place. *Not in M3*: a batch trains until its last segment
  ends, so a batch holds segments that train as long (fine-tunes, or from
  scratch) with as many lanes a step, and the segments left are split
  evenly over the batches. Refilling a slot follows if the 3090 shows
  slots idle.
- Each segment's arithmetic and sums keep their order, so the batch makes
  the models that the same device makes one segment at a time, and the
  archives come out byte-identical. That is the test of this step.
- Memory per segment: about 10 MB of activations and partial sums, plus its
  record.
- How many run at once: `fwdbwd`'s work-groups are 64 items (2 warps), and
  an SM of compute capability 8.6 holds at most 16 work-groups and 48
  warps. So the 3090 runs at most 82 × 16 = 1,312 of them at once: 20
  segments of 64 lanes, if registers allow. With 2 lanes a work-group (128
  items), 12 an SM: 30 segments.
- *Estimate*: if a step of 20 segments takes 1.5 to 3 times as long as a
  step of one, training is 7 to 13 times faster. This is the first thing to
  measure (section 8).

**(c) A step kernel built for it.** Per time step the forward pass is a
small matrix product: [lanes × (e+h)] × [(e+h) × 3h].

- **The input side is a lookup.** x = E[symbol] takes at most 257 values,
  and the weights do not change within a step. So the gates' input part is
  a table, W·E[s] for every symbol, 257 × 3h floats, made once a step. The
  forward pass reads one row a byte instead of doing 6,144 multiply-adds
  (30% of it). Backward, the input matrices' gradient is
  Σ_s (Σ of dz over the steps with symbol s) ⊗ E[s], and the embedding's
  gradient comes from the same per-symbol sums. This is exact algebra;
  only the float summation order changes. The host trainer gains from it
  too.
- **The state side on chip.** Wzh, Wrh, Wch, O and G are 14,400 weights:
  57.6 KB as floats, more than the 48 KiB that NVIDIA's OpenCL gives a
  work-group (the 3090's listing: "local 48 KiB per work-group"). As half
  (`vload_half`, a storage format in OpenCL 1.2's core) they are 28.8 KB.
  - Once quantization is on, a weight is q·s with |q| ≤ 2047. Half holds q
    exactly (11 significant bits), and the group's step s multiplies each
    sum once, so the products are those of the decoder's integers.
  - Before that (the first 40% from scratch; never in a fine-tune) the half
    copy rounds the latent weights to 11 significant bits. The latent
    weights and Adam's moments stay float in global memory.
- **Local memory sets the occupancy.** An SM has 100 KB of shared memory,
  so it holds 2 or 3 such work-groups (weights plus activations), and
  each has to carry many lanes. At one row a work-item, 48 warps an SM are
  82 × 48 × 32 / 64 ≈ 2,000 lanes in flight: some 30 segments' steps of 64
  lanes. Several outputs a work-item (next) need fewer warps. With fewer
  lanes, larger steps or the present kernel serve.
- **Several outputs a work-item.** Each work-item computes 2 to 4 rows or
  lanes, so that each local load feeds several multiply-adds. With one row
  each, local-memory bandwidth caps the kernel near a quarter of peak
  (*estimate*).
- **Fewer launches.** `quant` merges into `update`, which writes the
  quantized copy, and `stats` merges into `step`. `wgrad`'s per-lane
  partial sums become per-work-group sums in local memory and one
  reduction a step. Today `EP` alone, 64 × 257 × 32 floats = 2.1 MB, is
  read and cleared every step. That makes 3 launches a step instead of 5
  to 7.
- *Estimate*: at half of FP32 peak the trainer would make about 140 MB/s
  per epoch pass, against 4.8 MB/s now (2,048 bytes in 423 µs), if enough
  lanes are in flight.

**(d) Keep or drop exactly.** After training, coding from the record
(section 4.5) gives the exact sizes of the last weights, of their average
and of the bank alone, and the smallest is kept. The trainer's float
evaluation passes and the second coding pass go.

**(e) Other ways to find the weights.** The decoder fixes the architecture
and the integer grid, not the method: any search that ends in integer
weights will do. The objective is data bits + model bits over about 37 K
integers (h64 e32, a full alphabet).

- **Forward-only methods** (evolution strategies, CMA-ES, annealing,
  coordinate descent on the integers) evaluate the exact integer cost and
  run perfectly in parallel. But they must recover 37 K directions from
  function values, where backpropagation gives the whole gradient for
  about 3 forward passes. They suit the few low-dimensional choices: the 7
  quantizer steps, λ, the schedule, h and e.
- **Other gradient optimizers** (L-BFGS, K-FAC, Shampoo) keep the cost of
  a pass and may need fewer passes. Not measured.
- **A frozen core.** With E, Z, R, C and O fixed, the output side is
  convex: given the states, the logit st·(1+g) + V·y + vb, with
  g = G·h' + gb, is linear in G, gb, V and vb. That is a logistic
  regression, which Newton's method solves in a few passes after one
  forward pass for the states. Measured (section 5): the start's E, Z, R,
  C and O frozen and the rest trained for 20 epochs costs +3.62% against 80
  epochs from scratch; with O trained too, +3.33%. Training all of it from
  the same start costs +0.10%. Most of the loss is model bits: the size
  penalty cannot prune a frozen core. So it is not the main path.
- **Fewer bytes a pass:** a subset of lanes or windows. A pass costs in
  proportion to its bytes. Not measured.
- Learning online in the decoder, as nncp and cmix's LSTM do, would remove
  the encoder's training altogether. The decoder's speed rules it out.

### 4.5 Coding from the record

- For each lane, the integer network steps once per byte (net.inc's code,
  the decoder's own), and the range coder codes each coded bit with the
  final probability. Bank-alone streams code the record's `p` directly.
- **On the device.** The decoder's kernel already runs the integer network
  and the coder, at 31 MB/s on enwik8 with the bank. Without the bank, from
  the record, it is at least as fast: about 3 s for enwik8 (*estimate*),
  against the 7.6 s coding pass now.
- **On the host.** Measured on this container, one thread with AVX-512:
  the network adds 0.4 to 0.7 s to book1's decoding (2.77 to 2.99 s bank
  alone, 3.40 to 3.45 s with it), about 0.7 µs a byte; for wcc386, 0.3 s.
  For enwik8 that is about 70 thread-seconds: about 9 s on 8 threads
  (*estimate*; the user's i9 has AVX2 only).

### 4.6 Verification

`-k` decodes on the host, as now (book1 1.4 s, enwik8 about 170 s at
0.6 MB/s). Alternatively the device decodes (enwik8 about 3.3 s at
31 MB/s) and the host spot-checks.

### 4.7 Order of work and memory

1. Host: read, segment and cluster all files.
2. Device: search and the recorded bank pass, segment by segment, into a
   queue.
3. Device: the fine-tunes of all segments of text and x86 code in
   batches from the built-in starts (4.4 a, b); in another class, its
   first segment from scratch, then the rest from it.
4. Device, or host threads: code each segment as its network finishes;
   write the archive in segment order.

The device interleaves steps 2 and 3 (*not in M3*: a batch's bank passes,
then its training, then its coding, one after another). The records of
queued segments are the main memory use: 16 bytes per input byte, so
about 1.6 GB for all of enwik8. The batch is limited to fit (M3: 128 MiB
of input, 2 GB of records). Failure handling (relaunch and
`.resume`) stays per segment, and a file's start network becomes part of
the resume state.

### 4.8 The host alone

The same stages apply. A single file is one or a few segments, so (b) does
not help there. The levers are the epochs (a, with built-in starts), the
input-side table (c) and the search (4.2). The host trainer already
reaches a fair share of these vCPUs' peak (section 3).

Measured since, enwik8 on an i9-12900KF with 16 threads (`-e 40 -S
5373952`): 2,436 s, of which the search took 1,475 and the training 890.
The candidates of a stage ran as separate banks and recomputed the contexts
they shared, and 9 to 15 of them ran one thread each and left the others
idle; in the training, the short segments' threads ran out of work and 15%
of the threads' time was lost. Now a stage's
candidates share their contexts and all networks share a queue of jobs
(README, the bank and *Threads*): 807 s, the search 136, the training 625.
The same run on the RTX 3090 took 312 s, the training 217. The device's
training step (`net_fwdbwd`) took 1.3 ms on average, half of them 1.36 to
1.42, though the segments ended one by one and the last 40% of the steps
had 8 to 15 networks of 24 (from the mean, those were about 13% faster). A
step of all 24 is 384 work-groups, under one wave of the device: its time
is the latency of 32 steps forward and back, and the batch takes as long
as its longest segment. Networks moved to the host would shorten it by a
few percent, the longest ones only.

## 5. Measured on the host for this plan

Setup:

- Pieces of enwik8: A is bytes 0 to 1 M, B is 1 M to 2 M, C is 2.5 M to
  3.5 M.
- Default options with `-m 0 -a net`: 488 lanes of 2,049 bytes (book1:
  375), 8 contexts. The host trainer, on this container's 4 vCPUs.
  Training times vary by about 20% between runs; epochs are the measure of
  work.
- Sizes are the coded segment: lane streams plus model.
- A scratch build (not committed) saved a trained network canonically and
  loaded it as another run's start. Its schedule overrides:
  - "full": the bank's input, the quantizer and the full size penalty from
    the first step; the rate warms up over 20 steps instead of 200;
  - "ramp": the same, with the penalty ramping from 0 to full over the
    first half.
- Unless the row says otherwise, the start is A trained from scratch for
  80 epochs (222,156 B).

| B | coded | against 80 from scratch | training |
|---|---|---|---|
| bank alone | 243,447 | +5.39% | |
| scratch, 80 (the default) | 231,007 | | 98.4 s |
| scratch, 40 | 232,587 | +0.68% | 37.8 s |
| scratch, 20 | 233,811 | +1.21% | 25.2 s |
| scratch, 80, no fade-in of the bank's input | 231,023 | +0.01% | 72.4 s |
| scratch, 40, no fade-in | 232,690 | +0.73% | 36.4 s |
| scratch, 80, 256 lanes a step at rate 0.024 | 231,979 | +0.42% | 70.8 s |
| from A, full, 10 | 231,985 | +0.42% | 11.8 s |
| from A, full, 20 | 231,234 | +0.10% | 24.6 s |
| from A, full, 20, rate 0.006 | 231,374 | +0.16% | 20.9 s |
| from A, full, 40 | 230,517 | −0.21% | 44.6 s |
| from A, full, 80 | 229,655 | −0.59% | 91.8 s |
| from A, ramp, 20 | 231,040 | +0.01% | 19.7 s |
| from A, ramp, 40 | 230,460 | −0.24% | 36.0 s |
| from A trained 20 epochs, ramp, 20 | 231,686 | +0.29% | 21.3 s |
| from A trained with `-L 0`, ramp, 20 | 231,630 | +0.27% | 22.0 s |
| from B's first 256 KB (80 epochs, 17.5 s), ramp, 20 | 231,580 | +0.25% | 20.9 s |
| the same start trained with `-L 0`, ramp, 20 | 231,933 | +0.40% | 25.9 s |
| from A, full, 20, E Z R C frozen (model 11,897 B) | 238,707 | +3.33% | 27.9 s |
| from A, full, 20, E Z R C O frozen (model 12,289 B) | 239,379 | +3.62% | 24.6 s |

| C | coded | against 80 from scratch | training |
|---|---|---|---|
| bank alone | 250,244 | +4.94% | |
| scratch, 80 | 238,457 | | 83.9 s |
| from A, full, 20 | 238,610 | +0.06% | 26.4 s |

| book1 | coded | against 80 from scratch | training |
|---|---|---|---|
| bank alone | 198,157 | +2.12% | |
| scratch, 80 | 194,047 | | 69.7 s |
| scratch, 20 | 196,839 | +1.44% | 16.3 s |
| from A, full, 20 (model 1,359 B) | 196,087 | +1.05% | 18.2 s |
| from A, ramp, 20 | 194,417 | +0.19% | 13.3 s |
| from A, ramp, 40 | 193,435 | −0.32% | 27.3 s |
| from A trained with `-L 0`, ramp, 40 | 193,719 | −0.17% | 32.4 s |
| from book1's first 192 KB (80 epochs, 17.4 s), ramp, 20 | 195,746 | +0.88% | 15.9 s |
| the same start trained with `-L 0`, ramp, 20 | 195,552 | +0.78% | 14.0 s |

What this shows:

- **A good start halves the epochs and still gains.** 40 epochs from a
  start beat 80 from scratch: −0.24% (B), −0.32% (book1, a start from
  another file). At equal epochs a start gains 1.2% at 20, 0.9% at 40 and
  0.6% at 80 (B).
- **The penalty has to ramp in** when the start comes from another file:
  book1 +1.05% with the full penalty at once, +0.19% with the ramp. Within
  a file the ramp also helps a little (B at 20: +0.10% to +0.01%).
- **A start's quality matters more than its closeness.** A start trained
  on a megabyte of other text beats one trained on the file's own first
  quarter (B: +0.01% against +0.25%; book1: +0.19% against +0.88%).
  Starts trained for fewer epochs, or without the size penalty, are worse.
- **The fade-in of the bank's input does nothing measurable** from
  scratch (80 epochs: +0.01%).
- **256 lanes a step at twice the rate cost +0.42%** (book1 at the same
  rate: +1.2%). On a GPU that means a quarter as many steps, one after
  another. Whether it is faster there depends on the scaling measurement
  in section 8.

## 6. Exactness and tests

- **The current decoder is the oracle.** Every archive is decoded by the
  current gstt2 on the host (`-k`) and compared. The corpus is book1,
  wcc386, f05_200.bmp, enwik8, and enwik8's first 3.5 MB for quick runs.
- **M1 and M3 must be byte-identical** to the encoder before them, on the
  same device: same choices and same weights mean the same streams. M1
  keeps the present keep/drop rule for that test (the trainer's estimate
  first); exact keep/drop (4.4 d) follows as a change of its own. That
  checks the record path and the batched trainer completely.
- **The device's record against the host's bank:** the first 64 bytes of
  every lane, as now. `tools/clbank.cpp` gains a comparison of the record.
- **Changes to what is trained (M2, M4 on)** cannot be compared bit for
  bit. They are judged on size, which must not exceed the current
  encoder's on enwik8 (same options), book1 and wcc386, and on the loss
  curves.
- **Built-in starts** are trained on data outside the test corpus (book1
  and wcc386 are not in their training sets).
- **Timing:** `-v`'s stage times and `GSTT2_CL_PROF`'s kernel times on the
  3090; on the host here. Intel's OpenCL CPU runtime checks correctness
  only.

## 7. Milestones

| | work | check | target |
|---|---|---|---|
| M0 | baseline: the tables of section 3, and enwik8 at the default `-S` on the 3090 | | |
| M1 | recorded bank pass, coding from the record | byte-identical | coding 7.6 s → about 3 s (*estimate*). Done: identical; host coding 1.2 s → 0.1 s on book1 |
| M2 | starts: the fine-tune schedule, a start per file, built-in starts for text and x86 | size not above the current encoder's | 40 epochs instead of 80 for all but a file's first segment: enwik8's training 1,704 s → about 900 s; book1's 74 s → about 30 s here. Done: 40 epochs for every segment of text and x86 code; book1 −0.47%, 92 s → 58 s in all |
| M3 | segments batched in the trainer | byte-identical to M2 on the 3090 | enwik8's training ≤ 160 s |
| M4 | trainer kernel: input-side tables, half weights on chip, 3 launches a step | size not above M3's | ≤ 60 s |
| M5 | the search (section 4.2) | size not above M4's | enwik8's 45 s → ≤ 10 s; book1's 26.6 → ≤ 8 s here |
| M6 | exact keep/drop, the host path | | book1 105 s → ≤ 45 s here |

The overall target is enwik8 on the 3090 in ≤ 250 s after M3 (from 1,808),
≤ 120 s after M4 and ≤ 90 s after M5, no larger than 21,231,041 bytes at
the same options. The host measurements suggest 0.2 to 0.3% smaller.

## 8. Risks and open questions

- **Starts are measured on 1 MB pieces of text and on book1.** They must
  hold on all of enwik8's segments, on x86 code (wcc386, with a start
  trained on other binaries) and on f05_200.bmp, where the network is not
  kept. A class without a good start trains from scratch, as now.
- **No synchronization between work-groups inside a launch.** OpenCL gives
  work-groups no forward-progress guarantee, so a spin-wait on another
  work-group can hang. Every optimizer step stays a launch boundary, and
  persistent kernels are ruled out.
- **Local memory.** h = 64 fits as half in 48 KiB; h ≥ 96 does not. 100 KB
  an SM limits the on-chip kernel to 2 or 3 work-groups an SM. The present
  global-memory kernel stays as the fallback.
- **One segment cannot fill a GPU.** A step is 64 lanes of one segment.
  That is the case for a file's start network, which trains before its
  other segments can, and for small inputs. Built-in starts shorten it;
  larger steps (4.4 c, section 5) or the host serve small inputs.
- **Training was never the same across devices.** It stays so; the
  archives decode anywhere.
- **Tensor cores.** NVIDIA's OpenCL does not expose them. Inline PTX or
  the `GSTT2_CL_EXT` route could reach them; the 3090's FP16 tensor rate
  with FP32 sums is twice its FP32 rate. Not planned before M4 is measured.

**To measure on the 3090 first.** These replace the estimates of 4.4 (b)
and (c) with no new code.

- `-g 256` against `-g 64` on book1: how a launch's time grows with four
  times the work-groups (`fwdbwd`, `wgrad` and `wgemm` µs in `-v`'s list).
- The same with `GSTT2_CL_LB=4`: four lanes sharing each weight read.

## 9. Encoding speed on a V100 (December 2026)

The ideas of `gstt2-encoding-speed.md`, those that keep the archive
byte-identical, measured on a V100 SXM2 16 GB (80 compute units, 4 host
threads). Every run below is enwik8 with `-d 0 -l 1312 -C 8 -b 8 -m 1 -e
80 -E 40 -H 64,32,32` and gives the same 21,448,554 bytes.

| build | change | wall | search | training | `fwdbwd` a launch |
|---|---|---|---|---|---|
| before | | 543 s | 171.5 s | | |
| 45dfd0d | coding with the network on the device; the check of the device's bank pass in a thread | 487.8 s | 181.8 s | | |
| 105f03a | the search's candidates on the device, from each context's stream (README, PART 4) | 426.0 s | 115.4 s | | |
| b5b2380 | its kernels built for the batch's candidates, tasks of 512 bits | 399.1 s | 90.9 s | 277.0 s | 2,439 µs |
| d1bbdbd | the activations stored evict-first (no gain; now opt-in) | 385.5 s | 82.5 s | 277.1 s | 2,403 µs |
| cc64452 | `net_fwdbwd4`, 4 work-items a row, at 8 lanes (registers: dropped) | 655.6 s | 82.9 s | 546.7 s | 5,634 µs |
| 31e0c20, d485cf9 | `fwdbwd` with 8 lanes in 2 groups; `FindRecord` by sample | 299.7 s | 64.2 s | 209.5 s | 1,624 µs |
| 22898c0 | `wgemm` by row, `wgrad` by `MSK` (set in `fwdbwd`); 8 in 2 the default | 333.7 s | 64.1 s | 243.4 s | 2,072 µs |
| f16e4e0 | `wgemm`'s tiles float4, `MSK` from `net_mask`; unrolled by 8 | 276.65 s | 64.1 s | 186.6 s | 1,509 µs |

- **Where 276.65 s go** (f16e4e0): the search 64.1 s (its kernels
  `cs_rows`, `cs_mid` and `cs_apl` about 51 s, the streams' passes about
  12 s), the bank pass 13.8 s, training 186.6 s (84,000 steps: `fwdbwd`
  126.8, `wgemm` 26.0, `wgrad` 12.3, `net_mask` 3.0), coding 2.6 s.
- **22898c0's regression.** Its `fwdbwd` set the rows' bits itself (local
  atomics, then the stores): 186 registers instead of 168, so 2 work-groups
  a compute unit instead of 3, and 30% slower in every phase. And `vload4`
  from wgemm's float rows compiled to scalar loads, with 2-way bank
  conflicts: 470 µs against 435. A kernel of its own for the bits (36 µs),
  and float4 tiles (309 µs), fixed both.
- **`FindRecord`** took 0.4 to 0.6 s a segment, all segments on the
  host one after another before their batch: counted by distance with a
  stride. Counted by sample over contiguous bytes, the same integers come
  10 times as fast (0.62 s → 0.05 s for 3.4 MB).
- **`fwdbwd`** was latency-bound, about one warp a scheduler. Its clocks by
  phase (`GSTT2_CL_FBPROF=1`, 6 segments, 2 lanes): 32K a step, 25K of them
  in the products, rounds of loads of 500 to 1,100 clocks. More lanes a
  work-group cut the weights' loads but cost registers (8 lanes in one
  group spill); more work-groups hide latency but load more. Groups of
  lanes in a work-group do both: a warp's load of a weight serves 2 groups,
  a work-item holds 4 lanes. Splitting each row's float4 sums over 4
  work-items (shuffles to add them in VSUM's order) halved the clocks a
  step, but the full unroll's registers left too few work-groups on chip.
- **`wgemm`** held 3 work-groups a compute unit (24.6 KB of local
  memory), so 290 ran in two rounds, each bound by scalar local loads (24
  to 32 fmas). By row with 32 pairs a block: 13.8 KB, a float4 load for 4
  pairs (float4 arrays: `vload4` from floats gave scalar loads). On 29
  segments 309 µs a launch, from 435.
- **`wgrad`** read and cleared every lane's partial sums, 244 MB a launch
  from DRAM for 29 segments, most of them +0. Now only the rows a window
  wrote (`net_mask`): 146 + 36 µs a launch, from 218.
- **Not done:** sampling the search's candidates (it would change the
  choices); `cs_rows`, bound by local loads (its forward part reads
  column, input and weight for each pair); `fwdbwd`'s phases with few
  active work-items (the nodes' p and the partial sums' read-modify-writes
  from DRAM, about a third of a step), whose loads could be issued at the
  step's start, as the nodes follow from the byte.

## 10. Compression in GST5 (December 2026)

The format ideas of `gstt2-compression-ideas.md` that fit the decoder's
speed budget (at least 80% of GST4's on the V100), all integer and the same
to the bit on the host, `bk_code`, `bm_code`, the search's kernels and
`gstt2dec`:

- **A lane-local match model** (third match): the lane's own table of
  4,096 entries by the hash of the last 4 bytes, read and written at every
  byte, so it finds the lane's repeats within the epoch. Its input is the
  bias pair's upper half, so the mixer keeps its width. The tables sit
  after the two shared ones in `MHT`.
- **RMSProp for the first layer's rows**: a row's V (u64, 2^-32) moves
  5/256 of the way to the epoch's mean square gradient (`bk_rsq` clamps a
  gradient's part so that a row sums below 2^(50-2s)), and the row steps at
  0.012·lr/18 over sqrt(V+0.001), through `isq`. V is stored after the
  gradients in `GR`. `bk_upd` steps a row a work-item; `cs_rows` and
  `cs_upd` sum a candidate's squares in local memory, in two halves of 25
  bits, so the order of the atomics does not matter. (A cap on the sum in
  `bk_rv` itself, never reached, changed `cs_rows`' result under PoCL: the
  clamp moved to `bk_rsq`.)
- **Longer start epochs**: the epoch doubles at t = 128, 256, 512 instead
  of 32, 64, 128.

Bank alone (`banktest`, the encoder's contexts, rate and lanes for each
file), GST5 against GST4: enwik8's first 3.4 MB −1.07%, x86 −0.73%, samba
−0.55%, xml −1.35%, dickens −0.39%, mr −0.38%, osdb −0.32%, nci −1.29%.

On the V100 (8f31ec5, the same options as section 9): enwik8 codes to
21,273,284 bytes (−0.82% against 21,448,554) in 295.8 s (276.65 s
before: 94%); the search took 81.0 s (64.1), training 186.9 s. Decoding,
warm, 3 runs each: 5.54 s, 18.6 MB/s on the device, against GST4's 5.01 s,
20.6 MB/s (90%). The short archive of section 9 (`-m 0 -e 4 -E 2`):
21,675,942 bytes against 21,888,778 (−0.97%), 18.8 MB/s against 21.1.
A launch of `bm_code` (7 segments) takes 2,050 µs against 1,948, `bk_upd`
432 µs against 366 (the rows' mean squares), `bk_apl` the same; the longer
start epochs make 1,280 ramp launches of each instead of 320.

**crc32c in place of the hashes** (`bk_mix`, `bk_fin`, `bk_h2`, `bk_ah2`,
`bk_mhash`), tried on the host's bank: crc32c alone, or crc32c to combine
and one multiplication to finish. On the 8 files above the sizes moved by
−0.02% and +0.03% in all (−0.15% to +0.07% a file). That is not noise: the
present hashes with other constants move a file by 0.03% at most. By hash,
crc32c alone: for the contexts (`bk_mix`, `bk_fin`, `bk_h2`) x86 −0.153%,
nci −0.137%, osdb −0.043%, the others −0.005% to +0.020% (enwik8's sample
+0.005%), −0.048% in all; for the final map (`bk_ah2`) 0.00% to +0.06%,
all of the loss on text; for the matches ±0.006%. Xorshift32 for the
contexts, linear over GF(2) like crc32c but cheap on a GPU: osdb −0.072%,
nci +0.278%, −0.014% in all. The host's decoding was 0 to 5% faster. GPUs have no instruction for it:
`tools/hashbench` (bm_code's hashes for a byte: 8 contexts and their second
halves, the final map's context for 8 bits) on the V100 gives 0.26 µs a
byte for all lanes now, 2.5 µs with a table of 4 x 256 in local memory, 1.5
µs with crc32c and a multiplication, 47 to 107 µs from constant memory
(the lanes' different addresses serialize), 13 µs bit by bit. A byte of
`bm_code` takes about 256 µs, so the local table would cost about 1%
and 4 KB of local memory a work-group. Not done: enwik8 gains nothing; for
the contexts alone it stays an option for x86 code and nci. Stronger
multiplying hashes (murmur3's finisher for `bk_fin`, `bk_h2`, `bk_ah2` and
`bk_mhash`; a second multiplication in `bk_mix`; an xor-shift more in each)
moved the 8 files' total by 0.000% to −0.009%, as the present hashes with
other constants did (−0.009%): more randomness gains nothing. What crc32c
gains on x86 and nci comes from something else, not looked into.

Not done: 4 places for a slot (−0.01% to −0.25% more in the lab, two more
loads a lookup in the decoder), a new slot that learns from all its
lookups (−0.03% to −0.21%; `bk_upd` would need a second pass to match
records by hash), the context `w+W+V` (no gain over the search's choices),
rANS instead of the range coder (+0.59%, no faster), the network as a
difference from its start (larger), entropy-coded lane lengths (about
0.01% of enwik8).
