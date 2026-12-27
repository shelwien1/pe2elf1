# gstt2: an encoder planned anew from the decoder

**Aim.** Encode much faster without changing what the decoder does. The
archive format, the bank (`bank.inc` and `bank_cl.inc`), the integer
network (`net.inc`) and the range coder (`ac.inc`) stay as they are, so
every archive the new encoder writes decodes with any gstt2 of this
format. Everything else is the encoder's own choice and is re-planned
here: segmentation, the bank's configuration, network training, coding
and verification.

**Status.** This is a plan. Most numbers below are measured, and each says
where it comes from. Estimates are marked *estimate*. There is no GPU in
the container where this was written, so nothing for the GPU here is
measured, except numbers taken from the logs of the RTX 3090 runs.

## 1. What the decoder fixes

### Container

`"GST4"`, then the files (name, size, FNV-1a checksum), then the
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
| network | h64 e32, trained, kept if model + data is smaller | enwik8 −6.5%, book1 −2.1%, wcc386 −7.5%, f05_200.bmp not kept |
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

The reason is the step's shape. `net_fwdbwd` runs 64 work-groups of 64
items: 128 warps, on a GPU that holds 82 × 48 = 3,936. Each warp goes
through 32 dependent time steps with 10 barriers each, about 7 µs a time
step, and that is latency, not work. A window of 1,312 lanes is 21
such steps, one after another, and the segments also follow each other.

**book1 on this container's host** (4 vCPUs, new defaults, 104.7 s): search
26.6 s, bank pass 2.9, training 73.9, coding 1.2. wcc386 (96.6 s): 45.1,
1.9, 48.4, 1.1. f05_200.bmp (75.8 s): 41.4, 1.4, 32.3 (stopped at 65%),
0.6.

So on a GPU the training is the encoder. On the host the search is a
quarter to a half of the time as well.

## 4. Design

### 4.1 Segments

Keep `seg.inc`'s method: its time is negligible. One change, for the
decoder's sake and not the encoder's: when a cut gains little, prefer
segments of at least 1,312 × 2 KB = 2.7 MB, because a smaller segment
leaves an RTX 3090 partly idle while it decodes (enwik8's 571 KB segment
runs 279 lanes).

### 4.2 The configuration (contexts, rates)

Currently each candidate is one bank run over the sample, the first
quarter of every lane. A segment's search runs about 100 of them: 2 to 4
candidate sets, about 34 runs to bring a text set of 12 down to 8, and a
round of about 48 single changes plus 12 swaps. That is some 25 times the
segment's bytes of bank work. At 1,312 lanes the 3090 is already full with
one configuration, so running several configurations in one launch would
not raise the bank's throughput beyond the short epochs at a sample's
start. The lever is less bank work:

- **Screen on a small sample, confirm on the large one.** Rank a round's
  changes on 1/16 of each lane, then score the best 4 on the quarter
  sample. All candidates see the same bytes, so the comparison is paired
  and needs few bytes.
- **Start from an 8-context set** for each class (text, binary, records),
  chosen offline from a corpus. This removes the reduction phase, the
  largest part at the cap (f05_200.bmp's candidate sets have 18 to 22
  contexts).
- **Reuse across a file's segments.** Segment k starts from segment
  k − 1's choice and runs only swaps of its weakest contexts. enwik8's 24
  segments are all text.
- Target: enwik8's search from 45 s to ≤ 10 s on the 3090; book1's from
  26.6 s to ≤ 8 s on this host.

### 4.3 One bank pass, recorded

- Run the chosen configuration once over the whole segment, on the device
  or the host, and record the bank's `p` (16 bits) for every coded bit.
  The trainer takes `st = st[p >> 4]` from it, and the bank-alone cost is
  Σ −log2 p.
- Memory: 2 bytes a coded bit, at most 16 bytes per input byte (6 to 8
  coded bits a byte on text and code, fewer on images). A 4 MiB segment
  needs at most 64 MiB.
- The device is checked as now: the host runs the first 64 bytes of every
  lane and the records must agree to the bit.
- The half-lanes trial (images) runs on the search's sample instead of
  whole-segment passes.

### 4.4 The networks

This is the stage that decides the encoder's speed.

**(a) Train many segments at once.** The segment becomes a grid dimension
of every trainer kernel.

- Each segment keeps its own weights, Adam state, steps and schedule
  position. Per-segment scalars (rate, fade-in, penalty, quantizer on) come
  from a small buffer instead of kernel arguments.
- A segment that finishes leaves the batch, and the next one in the queue
  takes its place.
- Each segment's arithmetic and sums keep their order, so the models are
  the ones the current trainer makes on the same device, and the archives
  must come out byte-identical. That is the test of this step.
- Memory per segment: about 10 MB of activations and partial sums, plus its
  record.
- *Estimate*: with 24 segments a launch is 3,072 warps, within the 3,936
  the GPU holds. If a step then takes 1.5 to 3 times as long as one
  segment's step, training is 8 to 16 times faster. This is the first
  thing to measure (section 8).

**(b) A step kernel built for it.** Per time step the forward pass is a
small matrix product: [lanes × (e+h)] × [(e+h) × 3h].

- **The input side is a lookup.** x = E[symbol] takes at most 257 values,
  and the weights do not change within a step. So the gates' input part is
  a table, W·E[s] for every symbol, 257 × 3h floats, made once a step. The
  forward pass reads one row a byte instead of doing 6,144 multiply-adds
  (30% of it). Backward, the input matrices' gradient is
  Σ_s (Σ of dz over the steps with symbol s) ⊗ E[s], and the embedding's
  gradient comes from the same per-symbol sums. This is exact algebra;
  only the float summation order changes.
- **The state side on chip.** Wzh, Wrh, Wch, O and G are 14,400 weights:
  57.6 KB as floats, more than the 48 KiB that NVIDIA's OpenCL gives a
  work-group (the 3090's listing: "local 48 KiB per work-group"). As half
  (`vload_half`, a storage format in OpenCL 1.2's core) they are 28.8 KB.
  Once quantization starts every weight is q·s with |q| ≤ 2047, which half
  holds exactly (11-bit significand), so the products use the decoder's own
  weights. Before that (the first 40%), half rounds the latent weights to
  11 significant bits. That is probably harmless for training, but it has
  to be checked.
- **Several lanes a work-group.** Each local weight read serves them all
  (the current `GSTT2_CL_LB` goes in this direction; on a GPU it is 1).
- **Fewer launches.** `quant` merges into `update`, which writes the
  quantized copy, and `stats` merges into `step`. `wgrad`'s per-lane
  partial sums are replaced by per-work-group sums in local memory and one
  reduction a step. Today `EP` alone, 64 × 257 × 32 floats = 2.1 MB, is
  read and cleared every step. That makes 3 launches a step instead of 5
  to 7.
- *Estimate*: at half of FP32 peak the trainer would make about 140 MB/s
  per epoch pass, against 4.8 MB/s now (2,048 bytes in 423 µs). For enwik8
  that is about 55 s of training at 80 epochs, if enough segments are in
  flight to fill the GPU (section 8).

**(c) Fewer passes over the data.**

- **Warm starts.** A segment starts from a trained network: the previous
  segment's of the same file, or one trained jointly on lanes from all of
  them. There is no fade-in, quantization starts at once, and it takes fewer
  epochs. Then one representative trains in full and the rest fine-tune as
  one batch. Measured on the host: section 5.
- **Larger steps.** More lanes a step with a larger rate. Measured on the
  host: section 5.
- The early stop at 65%, when the network cannot win, stays.

**(d) Keep or drop exactly.** After training, coding from the record
(section 4.5) gives the exact sizes of both choices. The trainer's float
evaluation pass and the second coding pass both go.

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
- **A frozen core.** With the recurrent part fixed, the output side is
  convex: given the states, the logit st·(1+G·h'+gb) + V·y + vb is linear
  in G, gb, V and vb. That is a logistic regression, which Newton's method
  solves in a few passes after one forward pass for the states. Measured
  (section 5): the previous megabyte's core frozen and the rest trained for
  20 epochs costs +3.3% against 80 epochs from scratch. Training all of it
  from the same start costs +0.10%. Against that run, the frozen core's
  data is 0.65% larger and its model 6,001 bytes larger, because the size
  penalty cannot prune a frozen core and its grid was set anew. So it is
  not the main path.
- **Fewer bytes a pass:** a subset of lanes or windows. A pass costs in
  proportion to its bytes. Not measured.
- Learning online in the decoder, as nncp and cmix's LSTM do, would remove
  the encoder's training altogether. The decoder's speed rules it out.

### 4.5 Coding from the record

- For each lane: the integer network steps once per byte (net.inc's code,
  identical to the decoder's), then the range coder codes each coded bit
  with the final probability. Bank-alone streams code the record's `p`
  directly.
- Host threads take the lanes: net.inc's AVX2 path on the user's i9 (no
  AVX-512), its AVX-512 path where there is one. Alternatively a device
  kernel runs only the network and the coder, without the bank.
- *Estimate*: about 2.1·10^12 multiply-adds for enwik8, a few seconds on 8
  cores. Today the coding pass with the bank takes 7.6 s on the 3090.

### 4.6 Verification

`-k` decodes on the host, as now (book1 1.4 s, enwik8 about 170 s at
0.6 MB/s). Alternatively the device decodes (enwik8 about 3.3 s at
31 MB/s) and the host spot-checks.

### 4.7 Order of work and memory

1. Host: read, segment and cluster all files.
2. Device: search and the recorded bank pass, segment by segment, into a
   queue.
3. Device: the trainer takes queued segments in batches (section 4.4).
4. Host threads: code each segment as its network finishes, and write the
   archive in segment order.

The device interleaves steps 2 and 3. The records of queued segments are
the main memory use: at most 16 bytes per input byte, so about 1.6 GB for
all of enwik8. The batch is limited to fit. Failure handling (relaunch and
`.resume`) stays per segment. With warm starts, the network a segment
starts from becomes part of the resume state.

### 4.8 The host alone

The same stages apply. A single file is one or a few segments, so (a)
does not help there; (c) and the search's changes do. For one small file,
a warm start needs a network from elsewhere: a built-in one per class
(text, x86, binary), stored canonically over 257 symbols and 256 tree
nodes and mapped onto the segment's alphabet. The decoder never sees it,
because the archive stores the final weights. Measured: section 5.

## 5. Measured on the host for this plan

Setup:

- Two consecutive 1 MB pieces of enwik8: A is bytes 0 to 1 M, B is bytes
  1 M to 2 M.
- Default options with `-m 0 -a net`: 488 lanes of 2,049 bytes, 8
  contexts. The host trainer, on this container's 4 vCPUs.
- Sizes are the coded segment: lane streams plus model.
- A scratch build (not committed) saved A's trained weights canonically
  (257 symbols × e, 256 tree nodes) and loaded them as B's start.
- In a warm start, the bank's input and the full size penalty are in from
  the first step, quantization starts at once, and the rate warms up over
  20 steps instead of 200.

| B: start, epochs | coded | against 80 from scratch | training |
|---|---|---|---|
| bank alone | 243,447 | +5.38% | |
| scratch, 80 (the default) | 231,007 | | 98.4 s |
| scratch, 20 | 233,811 | +1.21% | 25.2 s |
| from A, 20 | 231,234 | +0.10% | 24.6 s |
| from A, 10 | 231,985 | +0.42% | 11.8 s |
| from A, 20, rate 0.006 | 231,374 | +0.16% | 20.9 s |
| scratch, 80, 256 lanes a step at rate 0.024 | 231,979 | +0.42% | 70.8 s |
| from A, 20, E Z R C frozen (model 11,897 B) | 238,707 | +3.33% | 27.9 s |
| from A, 20, E Z R C O frozen (model 12,289 B) | 239,379 | +3.62% | 24.6 s |

book1 (bank alone 198,157), with A's network as the start, that is a
network from another file:

| book1: start, epochs | coded | against 80 from scratch |
|---|---|---|
| scratch, 80 | 194,047 | |
| scratch, 20 | 196,839 | +1.44% |
| from A, 20 | 196,087 | +1.05% |

What this shows:

- **Within a file, a warm start does in 20 epochs what 80 do from
  scratch** (+0.10%): a quarter of the training. 10 epochs cost +0.42%.
- **From another file it helps little** (book1: +1.05% instead of +1.44%).
  The full size penalty from the first step pruned the foreign network to
  1,359 bytes of model. A built-in start per class (4.8) needs its own
  schedule, and it was measured only this once.
- **256 lanes a step at twice the rate cost +0.42%** (book1 at the same
  rate: +1.2%). On a GPU that means a quarter as many steps, one after
  another. Whether it is faster there depends on the scaling measurement
  in section 8.

## 6. Exactness and tests

- **The current decoder is the oracle.** Every archive is decoded by the
  current gstt2 on the host (`-k`) and compared. The corpus is book1,
  wcc386, f05_200.bmp, enwik8, and enwik8's first 3.5 MB for quick runs.
- **M1 and M2 must be byte-identical** to the current encoder's archives on
  the same device: same choices and same weights mean the same streams.
  That checks the record path and the batched trainer completely.
- **The device's record against the host's bank:** the first 64 bytes of
  every lane, as now. `tools/clbank.cpp` gains a comparison of the record.
- **Changes to the trainer's arithmetic (M3 on)** cannot be compared bit
  for bit. They are judged on size (±0.1% on enwik8's segments, book1 and
  wcc386) and on the loss curves.
- **Timing:** `-v`'s stage times and `GSTT2_CL_PROF`'s kernel times on the
  3090; on the host here. Intel's OpenCL CPU runtime checks correctness
  only.

## 7. Milestones

| | work | check | target |
|---|---|---|---|
| M0 | baseline: the tables of section 3 | | |
| M1 | recorded bank pass, coding from the record, exact keep/drop | archives byte-identical | coding 7.6 s → ~2 s and no second pass (*estimate*) |
| M2 | segments batched in the trainer | byte-identical to M1 on the 3090 | enwik8 training 1,704 s → ≤ 400 s |
| M3 | trainer kernel: input-side tables, half weights on chip, 3 launches a step | size within ±0.1% | ≤ 150 s |
| M4 | warm starts (section 5: 20 epochs for 80 at +0.10%), the schedule, larger steps if they hold | size within +0.2% | ≤ 60 s |
| M5 | the search (section 4.2) | size within +0.1% | enwik8 45 s → ≤ 10 s; book1 (host) 26.6 → ≤ 8 s |
| M6 | the host path (section 4.8) | | book1 105 s → ≤ 40 s here |

The overall target is enwik8 on the 3090 in ≤ 300 s after M3 (from 1,808)
and ≤ 120 s after M5, within +0.3% of 21,231,041 bytes.

## 8. Risks and open questions

- **No synchronization between work-groups inside a launch.** OpenCL gives
  work-groups no forward-progress guarantee, so a spin-wait on another
  work-group can hang. Every optimizer step stays a launch boundary, and
  persistent kernels are ruled out.
- **48 KiB of local memory.** h = 64 fits as half; h ≥ 96 does not. The
  present global-memory kernel stays as the fallback.
- **One segment cannot fill a GPU.** A step is 64 lanes of one segment, so
  a single 4 MB segment keeps 64 lanes in flight. Small inputs depend on
  larger steps (4.4 c) or on the host path.
- **Warm starts make segments depend on each other.** Resume and the
  device-failure restart must keep that order deterministic.
- **Training was never the same across devices.** It stays so; the
  archives decode anywhere.

**To measure on the 3090 first.** These replace the estimates of 4.4 (a)
and (b) with no new code.

- `-g 256` against `-g 64` on book1: how a launch's time grows with four
  times the work-groups (`fwdbwd`, `wgrad` and `wgemm` µs in `-v`'s list).
- The same with `GSTT2_CL_LB=4`: four lanes sharing each weight read.
