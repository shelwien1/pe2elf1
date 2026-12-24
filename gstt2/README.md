# gstt2: a general-purpose CM + residual-network compressor

gstt2 follows on from `gstt` (branch `claude/optimistic-meitner-fkjbz8`). The
command line is the same. The model and the threading are new:

- A **lockstep context-mixing bank** codes the data. Every lane advances one
  byte per step, and the shared tables are updated between steps. The
  result does not depend on the thread count.
- A small **residual GRU** corrects the bank's bit predictions. It is
  trained per segment and stored with it as integers.

There is no text or format preprocessing: no dictionary, no capitalization or
record transforms. Format-specific preprocessing is expected to be done by an
external tool before gstt2. The only input-specific parts are the x86 branch
transform (kept from gstt, `-x 0` turns it off) and the choice of contexts,
which the encoder makes from data and stores.

## Results

Default options, 4 threads, on the 4-vCPU Xeon (Sapphire Rapids) of this
container. Every archive was made with `-k`, then decompressed and compared
with the input.

| file | size | gstt2 | network | compress | decompress | gstt | gstt compress / decompress |
|---|---|---|---|---|---|---|---|
| book1 | 768,771 | **191,936** | 6,038 B | 92 s | **1.59 s** | 199,298 | 509 s / 1.95 s |
| wcc386 | 536,624 | **203,371** | 11,425 B | 70 s | **1.59 s** | 216,888 | 488 s / 1.98 s |
| f05_200.bmp | 505,286 | **24,338** | not kept | 53 s | **0.95 s** | 45,323 | 369 s / 1.02 s |

The gstt figures are from the same machine. Decompression times are medians
of repeated runs, interleaved with gstt's; compression was timed once each.
This VM varies by about ±10% from minute to minute.

- **f05_200.bmp.** ppmd gives 44,765 and the target was 40,000. On this file
  the bank alone wins. The 216-byte records are found from the data, and the
  search picks record contexts on its own. There is no image model.
- **Threads.** Single-threaded, book1 decodes in 3.1 s against gstt's 4.9 s.
  On 4 threads, gstt2 takes 6.3 CPU-seconds against gstt's 7.5.
- **Compression time** on book1 breaks down as:
  - context search 16 s;
  - bank pass 1.3 s;
  - network training 72 s (80 epochs; `-e 40` halves it for about +1.4 KB);
  - coding 1.5 s (the bank alone is coded too only if the network's code is
    not already below the bank's cost);
  - verification with `-k` 1.7 s.

  On f05_200.bmp, training stops at 65% because the network cannot beat the
  bank.
- **Contexts.** The search charges every context for decoding time. It keeps
  11 contexts on book1, 17 on wcc386 and 16 on f05_200.bmp. Half that tax
  keeps 13 / 19 / 19 contexts: about 0.2% smaller on book1 and
  f05_200.bmp, the same size on wcc386, but 10–17% slower to decode.
- **Decoder memory** is 0.55–0.8 GB, almost all of it context tables: up to
  2^20 slots per context, capped at 1 GiB. Tables limited to 2^18 slots, as
  the search uses, cost 0.35% on book1 and are no faster.

## Build

```
./gc.sh            # clang++ -O3 -march=native, Linux
gc.bat             # Windows (clang + VC2019 headers), as gstt's
```

One translation unit: `gstt2.cpp` includes the `.inc` files. The decoder is
integer-only. Archives decode the same on AVX-512, AVX2 and plain x86-64
builds, and on any compiler; this was checked with `-march=x86-64` and
`-march=x86-64-v3` builds.

OpenCL is optional. `gc.sh` uses the Khronos headers when they are installed
(`opencl-headers`). The OpenCL library is loaded at run time, so a build
without a runtime still works on the host.

## Usage

```
gstt2 c|d [options] input output     compress, decompress a file
gstt2 a [options] archive files...   compress several files
gstt2 x [options] archive directory  extract them
gstt2 l [-v]                         list the OpenCL devices
```

| option | meaning |
|---|---|
| `-d N` | train the network on OpenCL device N, as `gstt2 l` lists them |
| `-v` | statistics and the training curve; `-v -v` adds the chosen contexts and the model by tensor group |
| `-q` | quiet |
| `-k` | verify each segment by decoding it |
| `-t N` | threads (default: all) |
| `-a bank\|net\|auto` | no network; always keep the network; keep it if smaller (default). Segments under 64 KB never get one |
| `-e N` | training epochs (80) |
| `-H h,e[,T]` | state and embedding size (multiples of 16) and BPTT window (64,32,32) |
| `-B X` | learning rate (0.012) |
| `-W X` | decay of the weight average (0.998; 0 turns it off) |
| `-L X` | weight of the model size in the loss (1) |
| `-m N` | rounds of the context search (1; 0: only the candidate sets) |
| `-c N` | bytes per lane (default: 64 lanes of at least 4 KB) |
| `-x N` | x86 branch transform: 2 when the segment looks like x86 code (default), 1 always, 0 never |
| `-s N` | seed |
| `-n` | no segmentation |
| `-M N` | model size assumed by the segmenter (12000) |
| `-S N` | largest segment (4 MiB) |

Options may also come after the file names. An archive stores the files'
names without their directories, so `a` refuses two files of the same name.

## Design

### Segments

Segmentation and clustering are as in gstt (`seg.inc`):

- Large files are cut where the byte statistics change.
- Small pieces, and whole small files, are merged when sharing a model is
  cheaper.
- Each segment is coded on its own: raw, or bank (+ network).

### The bank (`bank.inc`)

A segment is cut into lanes, by default 64 lanes of at least 4 KB. All lanes
advance together, one byte per step. A step has two phases:

1. **Predict.** Every lane codes its byte from the models as the previous
   step left them. Nothing shared is written in this phase, so the lanes can
   run on any thread in any order. Threads take 4 lanes at a time from an
   atomic counter.
2. **Update.** One job per model table applies all the lanes' bytes in lane
   order. Jobs share no state, so they run in any order. They are claimed
   from an atomic counter, heaviest first.

The archive therefore does not depend on the thread count, the vector width
or the order the threads run in.

Models:

- **Contexts.** 6 to 32 per segment, out of a pool of 64 descriptions
  (`kPool`). There are orders 1 to 8, sparse bytes with masks,
  word/column/word-length hashes, the bytes that followed the order-1 and
  order-2 contexts last time, record-relative contexts and lane-private
  ("P") contexts.
- **Slots.** Each context has a 64-byte slot per nibble. The slot holds the
  nibble's 15 bit-tree nodes (probability, count, last two bits), a check
  byte, and the last symbol with its run length.
- **Mixing.** An adaptive map turns each node into a probability; the counts
  are kept, so a count of 1 or 2 means what it has meant in this file. A run
  model per context and three match models feed the mixer too.
- **Two-layer mixer.** Five or six weight sets, selected by:
  - the partial byte;
  - order 1 and order 2;
  - the confidence of contexts 2–6;
  - the lane;
  - the byte one record back, when there are records.

  A set selected by match length gained nothing and was dropped.
- **APMs.** Three of them: order 0, order 1, and hashed order 2.
- **Encoder's choice.** The encoder picks the contexts and the mixer's rate
  on a sample, the first quarter of every lane:
  - First it tries the candidate sets: text, binary, record and image.
  - Then, in each round (`-m`), it tries every single change: adding a pool
    context, removing any context but o1 and o2, or changing the rate. It
    applies the best change, then every other removal that gained on its
    own.
  - Each context is charged for decoding time: 0.1% of the sample per unit,
    where a unit is one context plus a quarter of the mixer width it adds.
    A context stays only if it pays for its speed.

  The numbers of the chosen contexts are stored in the segment header.

All arithmetic is integer. A binary arithmetic coder per lane codes only the
bits that the segment's alphabet leaves open.

### The network (`net.inc`, `train.inc`)

The network is a GRU over the bytes, h = 64 and e = 32 by default. It sees
the bank's stretched probability `st` of every coded bit and corrects it:

```
x = E[previous byte];  z, r = σ(W[x;h]+b);  c = tanh(Wc[x; r⊙h]+bc);  h' = h + z(c−h)
y = O h'  (the byte's code);  g = G·h' + gb  (trust in the bank)
bit logit = st·(1+g) + V[node]·y + vb[node]
```

The bank never sees the network. The encoder runs the bank once, keeps every
`st`, and trains the network on them, so the network learns only what the
bank misses. The `auto` mode keeps the network only when model + data comes
out smaller than the bank alone.

Training:

- **Quantization-aware.** The weights train on their integer grid: rounding
  with straight-through gradients and a learned step per tensor group. The
  groups are E, Z, R, C (each with its input, state and bias parts), O, V and
  G.
- **Activations in float**, clamped like the decoder's. Rounding them as
  well trained worse: 194.5K against 193.3K on book1.
- **Loss** = data bits + λ · model bits. The model bits are the code length
  under a zero flag and a geometric magnitude per group. Weight decay
  (AdamW, 0.05) applies to every group but G.
- **Schedule:**
  - the bank's input fades in;
  - the quantizer starts at 40%;
  - the size penalty ramps from 40% to 60%;
  - the weights are averaged (EMA) over the last 20%, and the encoder keeps
    the last or the averaged weights, whichever is smaller.
- **Early stop.** The encoder stops training once the size penalty is in
  full force (65%) if model + data is still above the bank alone. f05_200.bmp
  stops there and saves about 40% of its training time.
- **Threads.** Truncated BPTT over 32 steps, with the lanes as the batch, 16
  lanes per SIMD vector. A team of threads takes one lane group each and
  meets at spin barriers once per window. Gradients are summed in group
  order, then Adam runs by tensor group. The model is the same for any
  thread count.

Inference (decoder and encoder) is integer only:

- weights `|q| ≤ 2047` times a fixed-point multiplier (2^-24);
- pre-activations at 1/32 in [−8, 8), sigmoid and tanh from tables;
- the state at 1/128, y at 1/32, g and logits at 1/256 nat.

The products use an interleaved int16 layout with AVX-512 VNNI `vpdpwssd`
where available. Eight lanes are stepped together, with the activations
vectorized. There is a scalar fallback, and every path gives the same
integers.

### Threads: what changed from gstt

gstt decodes with a GRU step per byte (h96, softmax over the alphabet), mixed
with shared adaptive models. gstt2 decodes mostly with the CM bank; its
network is a small residual (h64, 8 binary nodes per byte, no softmax).

**Decoding.** The lockstep bank does less work per byte than gstt:
single-threaded, book1 takes 3.1 s against 4.9 s. With threads, the cost is in
the cache lines that one core writes in one phase and another core reads in
the next. The first version spent about twice its single-threaded CPU time
on 4 threads. What brought it down:

- An update job reads one 64-byte record per lane: the two slots, the map
  and run entries of each bit, the byte. Before, it read about four lines
  per lane.
- The jobs prefetch, with write intent, everything they will update: slots,
  map and run entries, the next lane's mixer rows, APM entries.
- The lane phase prefetches the next half-byte's mixer rows: the ones fixed
  by order 1, order 2, the lane and the record.
- Lanes are handed out 4 at a time, jobs one at a time, so a slow core does
  not hold up the barrier.
- The context tables are zeroed by all threads in parallel; at up to 1 GiB
  this was a visible part of decoding.
- The tables are read through a global object. The function-local static
  used before tested its initialization guard in the innermost loops, 3.5%
  of all instructions.

Together with the speed tax in the context search, book1 now decodes in
1.6 s on 4 threads, down from 2.0 s.

**Training.** gstt ran 300 epochs at h96, with 4 barriers per step inside a
team. gstt2 trains a residual network, which converges in 80 epochs at h64.
A team of threads takes one lane group each, with 3 barriers per window.
Training stops early when the network cannot beat the bank.

### OpenCL (`-d N`; `ocl.inc`, `net_cl.inc`)

With `-d N` the whole training loop runs on the device. The latent weights,
the Adam moments, the weight average and the quantizer steps stay in device
buffers from the first window to the last. A window takes five to seven
launches with only scalar arguments, and nothing is read back but the loss,
once per epoch:

| kernel | work |
|---|---|
| `net_quant` | weights onto their grids, plus transposed copies for the forward products |
| `net_stats` | the code-length model of each group (once quantizing) |
| `net_fwdbwd` | forward and backward through the window. A work-group of H × LB items holds LB lanes, one row each; activations go to global memory |
| `net_wgemm` | gradients of the matrices: a 16 × 16 tiled product over the window's (step, lane) pairs |
| `net_wgrad` | gradients of the embedding, output nodes, biases and G, from per-lane partial sums |
| `net_update` | the rate term, AdamW and the weight average, per weight |
| `net_step` | the step gradients summed per group, and their Adam update |

gstt ran only the forward/backward pass and the gradients on the device. It
did quantization and Adam on the host and moved the weights both ways every
window.

- **Determinism.** Sums run in a fixed order, so a device gives the same model
  on every run. That model is not bit-identical to the host's: the summation
  order and `exp` differ. The model is stored as integers either way, so
  archives made with `-d` decode on the host. This was checked with Intel's
  CPU runtime and with PoCL.
- **Quality.** Training on a device costs nothing measurable. book1 with
  `-d` on Intel's CPU runtime came to 193,471 B (40 epochs), against
  193,465 B on the host.
- **Work-group size.** LB is 4 on a CPU device, where 4 lanes share each
  weight read. On a GPU it is 1, one work-group per lane, to spread over the
  compute units. `GSTT2_CL_LB` overrides it.
- **Failures.** If the device fails at any point, gstt2 prints the error and
  trains on the host from the start.
- **`gstt2 l -v`** builds the trainer's kernels on each device and prints
  their work-group limits and their local and private memory.

On this container's CPU (there is no GPU here) the host trainer is faster.
It is written for the CPU's 16-lane vectors and has no per-step barriers.
Measured with 64 lanes:

| training | host (AVX-512, 4 threads) | `-d` Intel CPU runtime 2026.3 | `-d` PoCL 5.0 |
|---|---|---|---|
| book1, 40 epochs | 33 s | 88 s | |
| first 100 KB of book1, 4 epochs | 1.5 s | 2.2 s | 9.7 s |

The OpenCL path is meant for GPUs. The early stop works there too: the loss
is read back once per epoch only while the check is due.

## Archive format

There is no version field: a build reads archives of its own format. The
decoder refuses a segment whose context tables would exceed 1 GiB, the
encoder's own limit.

```
"GST2"  var nfiles  { var namelen, name, var size, u32 checksum }  var nsegs
segment: var nruns { var file, var off, var rest }   u8 mode (0 raw, 1 bank; +16 x86)
  raw:  the bytes
  bank: var csize, u8 flags (1: network), u8 lr, u8 lr2, u8 tb, var R,
        u8 K, K × u8 context numbers,
        var lo, var span, var hlen, hlen bytes of one coded stream:
          the alphabet mask, then each lane length - lo,
        [the network: u8 e/16, u8 h/16, 15 × signed var (each tensor's
         fixed-point multiplier), var len, len bytes: the coded integer
         weights],
        the lanes' streams back to back
```

## Files

| file | contents |
|---|---|
| `gstt2.cpp` | command line, segments, context search, archive |
| `bank.inc` | the lockstep CM bank |
| `net.inc` | the integer network (decoder and encoder) |
| `train.inc` | the network's trainer on the host |
| `net_cl.inc` | the trainer on an OpenCL device |
| `ocl.inc` | OpenCL loader, device list, buffers and launches |
| `tabs.inc` | integer tables (stretch, squash, rates), the dot products |
| `ac.inc` | binary arithmetic coder |
| `seg.inc` | segmentation and clustering |
| `x86.inc` | x86 branch transform |
| `pool.inc` | thread pool and spin barrier |
| `common.inc` | basics |
| `tools/banktest.cpp` | the bank alone on a file, for experiments with contexts |
