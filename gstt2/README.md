# gstt2: a general-purpose CM + residual-network compressor

gstt2 follows on from `gstt` (branch `claude/optimistic-meitner-fkjbz8`). The
command line is the same. The model and the threading are new:

- A **context-mixing bank** codes the data in up to 1024 lanes. Each lane
  codes 8 bytes (an *epoch*) with the shared models frozen. The updates are
  then applied in an order-independent way. The result does not depend on
  the thread count or the device. An OpenCL GPU runs the same bank (encoder
  and decoder) to the bit, from the same archives.
- A small **residual GRU** corrects the bank's bit predictions. It is
  trained per segment and stored with it as integers.

There is no text or format preprocessing: no dictionary, no capitalization or
record transforms. Format-specific preprocessing is expected to be done by an
external tool before gstt2. The only input-specific parts are the x86 branch
transform (kept from gstt, `-x 0` turns it off) and the choice of contexts,
which the encoder makes from data and stores.

## Results

Default options, 4 threads, on the 4-vCPU Xeon (Sapphire Rapids) of this
container, which has no GPU. Every archive was made with `-k`, then
decompressed and compared with the input.

| file | size | gstt2 | network | lanes | compress | decompress, 4 / 1 threads | earlier gstt2 | gstt |
|---|---|---|---|---|---|---|---|---|
| book1 | 768,771 | **192,805** | 5,800 B | 256 | 75 s | 1.18–1.33 s / 3.7–4.1 s | 191,936 | 199,298 |
| wcc386 | 536,624 | **207,236** | 11,683 B | 256 | 69 s | 1.34–1.55 s / 4.6–5.1 s | 203,371 | 216,888 |
| f05_200.bmp | 505,286 | **25,474** | not kept | 123 | 39 s | 0.65–0.75 s / 1.6–1.7 s | 24,338 | 45,323 |

"Earlier gstt2" is the lockstep bank with 64 lanes ("GST2" archives). On
this machine it compressed in 92 / 70 / 53 s and decompressed in about
1.6 / 1.6 / 0.95 s. Decompression times are ranges over three runs. This
VM varies by about ±10% from minute to minute.

- **The GPU.** The bank was rebuilt so that a GPU can decode: 256 lanes
  instead of 64, and 8 bytes per lane between model updates instead of 1.
  That costs 0.45% on book1, 1.9% on wcc386 and 4.7% on f05_200.bmp
  against the earlier gstt2. The decoding speed on an RTX 3090 is
  *estimated* below at 20–26 MB/s for book1, more for larger files. It
  could not be measured here: there is no GPU in this container. `gstt2 d -d 0 -v` prints it, measured as the
  device's time for the bank's kernels. Setting up the device and building
  the kernels is counted apart.
- **Fewer lanes compress better and decode more slowly on a GPU.** The
  encoder halves the lanes while that gains 3% or more (f05_200.bmp: 246 to
  123), down to 96. `-c` sets the lane length by hand. From the bank alone:
  128 lanes instead of 256 gain about 0.45% on book1 and 1.3% on wcc386.
- **More epochs.** `-e 160 -m 0` gives 191,740 on book1 (80 epochs: 192,580
  with `-m 0`).
- **f05_200.bmp.** ppmd gives 44,765 and the target was 40,000. On this file
  the bank alone wins. The 216-byte records are found from the data, and the
  search picks record contexts on its own. There is no image model.
- **Compression time** on book1 breaks down as:
  - context search 14 s;
  - bank pass 2 s (it includes trying half the lanes);
  - network training 57 s (80 epochs);
  - coding 1.1 s;
  - verification with `-k` 1.1 s.

  On f05_200.bmp, training stops at 65% because the network cannot beat the
  bank.
- **Decoder memory** is up to about 1.2 GB, almost all of it context tables:
  up to 2^19 slots per context (2^20 above 1 MB), capped at 1 GiB. A device
  needs twice that.

## Build

```
./gc.sh            # clang++ -O3 -march=native, Linux
gc.bat             # Windows (clang + VC2019 headers), as gstt's
```

One translation unit: `gstt2.cpp` includes the `.inc` files. The decoder is
integer-only. Archives decode the same on AVX-512, AVX2 and plain x86-64
builds, on any compiler, and on an OpenCL device. This was checked with
`-march=x86-64` and `-march=x86-64-v3` builds, and with Intel's CPU runtime
and PoCL as devices.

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
| `-d N` | use OpenCL device N, as `gstt2 l` lists them: the bank (context search, bank pass, coding, decoding) and the network's training. Without it, or if it fails, the host does the work. Archives are the same format either way, and either side decodes them |
| `-v` | statistics and the training curve; `-v -v` adds the chosen contexts and the model by tensor group |
| `-q` | quiet: no progress line, no closing line |
| `-k` | verify each segment by decoding it |
| `-t N` | threads (default: all) |
| `-a bank\|net\|auto` | no network; always keep the network; keep it if smaller (default). Segments under 64 KB never get one |
| `-e N` | training epochs (80) |
| `-H h,e[,T]` | state and embedding size (multiples of 16) and BPTT window (64,32,32) |
| `-B X` | learning rate (0.012) |
| `-W X` | decay of the weight average (0.998; 0 turns it off) |
| `-L X` | weight of the model size in the loss (1) |
| `-m N` | rounds of the context search (1; 0: only the candidate sets) |
| `-c N` | bytes per lane (default: 256 lanes; up to 1024 of 4 KB in larger segments; half as many while that gains 3% (images), but at least 96) |
| `-b N` | epoch length: the bytes a lane codes between updates of the models (1, 2, 4, 8 or 16; default 8). Longer epochs are faster on a device and compress less |
| `-g N` | lanes per training step, rounded up to 16 (64) |
| `-x N` | x86 branch transform: 2 when the segment looks like x86 code (default), 1 always, 0 never |
| `-s N` | seed |
| `-n` | no segmentation |
| `-M N` | model size assumed by the segmenter (12000) |
| `-S N` | largest segment (4 MiB) |

Options may also come after the file names. An archive stores the files'
names without their directories, so `a` refuses two files of the same name.

**Progress.** While it runs, gstt2 keeps a line on stderr, as gstt does:
the segment (if there are several), the step, how far it is, the speed
where the step is bytes, the time so far, and the step's remaining time
(for `d` and `x`, the whole archive's):

```
  segment 1/3, context search, round 1:  42.1%  811.4 KB/s  elapsed 0:07  remaining 0:06
  training:  63.7%  epoch 6/8  elapsed 0:26  remaining 0:03
  decoding:  90.6%  679.5 KB/s  elapsed 0:01  remaining 0:00
```

The steps are the context search (its candidate sets, then each round),
the bank pass, training, coding, verifying (`-k`), and decoding or
extracting. The line appears after one second, only when stderr is a
terminal, and `-q` turns it off. Messages (`-v`, OpenCL warnings) take it
away before they print.

A thread of its own prints the line twice a second. The work only adds to
counters: on the host, once per epoch. On a device it does not wait for
anything. Every 16th epoch's `bk_upd` launch (every 8th step's `update` in
training) gets an event callback. When the device has run that launch, the
callback stores how far the step is, so the line shows the device's
progress, not what the host has queued. There is no extra `clFinish` or
read, and nothing on the queue waits for the line. Without a progress line,
no events are made at all. The device's
speed on the line is its speed between marks, kernel builds and transfers
included; the `MB/s` of the closing line is the bank's time on the device.

## Design

### Segments

Segmentation and clustering are as in gstt (`seg.inc`):

- Large files are cut where the byte statistics change.
- Small pieces, and whole small files, are merged when sharing a model is
  cheaper.
- Each segment is coded on its own: raw, or bank (+ network).

### The bank (`bank.inc`, `bank_cl.inc`)

A segment is cut into lanes: 256 by default, up to 1024 of 4 KB in larger
segments. All lanes advance together, one epoch of B = 8 bytes at a time.
The first epochs are shorter (1, 2, 4 bytes) while the models learn fastest.
An epoch has two phases:

1. **Code.** Every lane codes its bytes from the models as the previous
   epoch left them. Nothing shared is written, so the lanes can run on any
   thread or work-group in any order. What a lane learns goes into records.
2. **Update.** The records are applied, and every rule is
   order-independent:
   - counts are summed and applied once;
   - a weight row's gradients are summed over the epoch and applied as one
     step, with the rate scaled by 1/sqrt(the row's uses);
   - a contested slot goes to the record with the highest number (found
     before new, then the latest).

So the archive does not depend on the thread count, the vector width, the
order the threads run in, or whether the host or a device does the work.
Lanes of a match model point only at bytes from before the epoch, or at
the lane's own bytes.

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
  model per context and two match models (from 4 and 8 bytes) feed the mixer
  too.
- **Two-layer mixer.** Four or five weight sets, selected by:
  - the partial byte;
  - order 1;
  - the confidence of contexts 2–6;
  - order 2;
  - the byte one record back, when there are records.

  The second layer, selected by the partial byte, mixes their outputs.
- **APMs.** Three of them: order 0, order 1, and hashed order 2.
- **Encoder's choice.** The encoder picks the contexts and the mixer's rate
  on a sample, the first quarter of every lane (at least 512 bytes):
  - First it tries the candidate sets: text, binary, record and image.
  - Then, in each round (`-m`), it tries every single change: adding a pool
    context (up to 22, which fit the device's faster kernel), removing any
    context but o1 and o2, or changing the rate. It applies the best change,
    then every other removal that gained on its own.
  - Each context is charged for decoding time: 0.1% of the sample per unit,
    where a unit is one context plus a quarter of the mixer width it adds.
    A context stays only if it pays for its speed.

  The numbers of the chosen contexts are stored in the segment header.
  With `-d`, each candidate's cost is computed on the device, one after
  another; on the host, one per thread.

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
- **Threads.** Truncated BPTT over 32 steps. A training step takes 64 of
  the lanes (`-g`), 16 per SIMD vector: all 256 at once trained worse
  (book1: +2.4 KB). A team of threads takes one lane group each and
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

### The bank on a GPU (`bank_cl.inc`)

The bank on a device takes two launches per epoch, with nothing read back:

| kernel | work |
|---|---|
| `bk_code` | one work-group of W = 128 items per lane (`GSTT2_CL_W` overrides it). It runs the lane's epoch: fields and context hashes, match lookups, slot loads, node inputs, the first layer, the second layer and the final maps, the network's step when there is one, the arithmetic coder, then the records and the gradients (as atomics) |
| `bk_upd` | one item per slot record, map entry, weight, APM entry and counter. It applies the epoch's records as the host's update jobs do |

How the kernel was fitted to a GPU, with no GPU here to time it:

- **Bit-exact.** `tools/clbank.cpp` runs the host bank and the device bank
  on the same input and compares cost, every coded bit's st, the code and
  the decoded bytes. They were identical on Intel's CPU runtime at
  W = 1, 7, 64, 128 and 256, on PoCL at W = 1, 8 and 16, and under
  oclgrind at W = 16 (race checker) and 32 (memory checker). After the
  register work: Intel at W = 16, 32, 64 and 128, PoCL at 128, and
  oclgrind's race checker at W = 64 on input with matches (it finds the
  race that a first version of the change had). PoCL 5.0's
  default work-group method crashes in `bk_code` from W = 32 up. With
  `POCL_WORK_GROUP_METHOD=cbs`, W = 32 and 128 are identical too. A CPU
  device does not run the bank unless `GSTT2_CL_W` is set. The cases covered: with and without a network,
  h/e = 32/16, 64/32 and 96/48, up to 27 contexts, records, B = 2, 4, 8
  and 16, and 32 to 1000 lanes.
- **Instruction counts.** A warp-level simulator ran the kernel's NVIDIA IR
  on buffers captured from a real decode (wcc386 after the x86 transform,
  64 lanes, epoch 70). It counted the instructions each warp executes
  between barriers. Changes made from its counts:
  - the GRU's state is 8-bit, multiplied by 16-bit weights with `dp2a`
    (sm_61 and later) on NVIDIA;
  - node inputs come from table lookups;
  - weight rows are computed once and reused by the gradient stage.

  The critical path per byte dropped from about 3,750 to 2,920 instructions
  (all warps: 10,900 to 7,700).
- **Measured on an RTX 3090** (82 SMs), the version before the register
  work below. Decoding book1 took 0.125 s on the device (6.1 MB/s):
  `bk_code` 424 × 207 µs, `bk_upd` 424 × 47 µs, the rest gaps. The wall
  time was 0.32 s: opening the device took 0.09–0.13 s, and the process's
  start and exit most of the rest. No setting of the bank removes that
  fixed cost; it matters less as files grow.
- **Registers.** That `bk_code` used 253 registers a work-item (ptxas 12.9
  for sm_86 on clang's PTX gives 253, and the driver's limit of 256
  work-items a group agrees). An SM then holds two work-groups: 164 lanes
  at once on a 3090, and book1's 256 lanes in two rounds. Changes:
  - a work-item's constants (its contexts, products and their addresses)
    are computed again each half byte instead of held through the epoch.
    By the warp counter below, that costs 25% more instructions on a
    lane's critical path (3,615 against 2,890 a byte on its wcc386
    capture). `GSTT2_CL_OPT=-DHOLD` holds them again (226 registers, which
    the cap turns into 268 B of spills): one to time against the default;
  - the match model's state is in local memory, kept by one work-item;
  - the network's last products are unrolled by two, not four.

  That makes 130 registers with no spills (KP = 80: 137). NVIDIA builds
  also get `-cl-nv-maxrregcount=128`. ptxas then fits both variants into
  128 with no spills, so an SM holds four work-groups and 256 lanes run
  at once on a GPU of 64 SMs or more. The gain is not measured yet: at
  most 2× in `bk_code`, from one round instead of two. To check on a
  device: `gstt2 l -v` should show `bk_code` with work-groups up to 512
  (at most 128 registers) and private 0 B (no spills).
- **Where the time goes.** With `GSTT2_CL_PROF=1`, an NVIDIA build reads
  the SM clock in work-item 0 at each barrier. At the end of a run it
  prints the clocks a lane spends on a byte in each phase: the byte's
  fields and matches, the slot loads, the node inputs, the first layer,
  the second layer with the network's output, the coder's bits, and the
  updates.
- `-b 16` halves the epochs. It costs 0.37% on book1 and 0.9% on wcc386
  and f05_200.bmp (bank alone).
- **Safety net.**
  - Encoding: the host codes the first 64 bytes of every lane and compares
    them with the device's streams. If they differ, gstt2 warns and the host
    codes the segment.
  - Decoding: if a file's checksum fails after the device decoded it, the
    host decodes the archive again.
  - `-k` always verifies on the host.
- **Fallback.** The device is used only with at least 32 lanes, enough
  memory, and an encoder output that fits. Otherwise the host runs the bank.

### The network's trainer on a GPU (`net_cl.inc`)

The whole training loop runs on the device. The latent weights, Adam's
moments, the weight average and the quantizer steps stay in device buffers.
A training step takes five to seven launches with scalar arguments only.
Nothing is read back except the loss, once per epoch:

| kernel | work |
|---|---|
| `net_quant` | weights onto their grids, with copies of the matrices laid out for the forward and the backward products |
| `net_stats` | the code-length model of each group (once quantizing) |
| `net_fwdbwd` | forward and backward through the window for one step's lanes. A work-group of H × LB items holds LB lanes, one row each. Weights are loaded four at a time and the products unrolled, so many loads are in flight on a GPU |
| `net_wgrad` | gradients of the embedding, output nodes, biases and G, from per-lane partial sums |
| `net_wgemm` | gradients of the matrices: a 16 × 16 tiled product over the step's (step, lane) pairs, 64 pairs a pass |
| `net_update` | the rate term, AdamW and the weight average, per weight |
| `net_step` | the step gradients summed per group, and their Adam update |

- **Determinism.** Sums run in a fixed order, so a device gives the same
  model on every run. That model is not bit-identical to the host's: the
  summation order and `exp` differ. The model is stored as integers either
  way, so archives made with `-d` decode on the host.
- **Failures.** If the device fails at any point, gstt2 prints the error and
  trains on the host from the start.
- **`gstt2 l -v`** builds the bank's and the trainer's kernels on each
  device and prints their work-group limits and their local and private
  memory. On NVIDIA it also prints the bank kernels' register use and
  spills from the compiler's log (`-cl-nv-verbose`). The log can be empty
  when the driver takes the kernels from its cache. The work-group limit
  tells as much: 65536 registers an SM over the limit.
- **Overrides**, for experiments: `GSTT2_CL_W` sets the bank's work-items per
  lane (64, 128 or 256; it also lets a CPU device run the bank, and with
  fewer than 32 lanes). `GSTT2_CL_LB` sets the trainer's lanes per
  work-group (1 on a GPU, up to 4 on a CPU). `GSTT2_CL_BV` turns on the
  GPU's blocked loads on another device. `GSTT2_CL_REGS` sets NVIDIA's
  register cap for the bank (128 at W = 128 and 256, none at W = 64 and
  below; 0: none). `-v` and `gstt2 l -v` print the options the bank's
  build took (the cap, `-DDP2A=…` when dp2a built, `-DPROF=…`). `GSTT2_CL_OPT` adds build options to the bank's kernels
  (`-cl-opt-disable` let oclgrind run them). `GSTT2_CL_PROF=1`: the bank's
  phase clocks, above. `-v` also prints the time to close the device and
  the time from `main`'s start.

## Archive format

There is no version field: a build reads archives of its own format.
Archives of the earlier gstt2 ("GST2", the lockstep bank) are refused with a
message. The decoder refuses a segment whose context tables would exceed
1 GiB, the encoder's own limit.

```
"GST3"  var nfiles  { var namelen, name, var size, u32 checksum }  var nsegs
segment: var nruns { var file, var off, var rest }   u8 mode (0 raw, 1 bank; +16 x86)
  raw:  the bytes
  bank: var csize, u8 flags (1: network), u8 lr, u8 lr2, u8 tb, u8 B, var R,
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
| `bank.inc` | the CM bank on the host |
| `bank_cl.inc` | the CM bank on an OpenCL device, bit-exact with `bank.inc` |
| `net.inc` | the integer network (decoder and encoder) |
| `train.inc` | the network's trainer on the host |
| `net_cl.inc` | the trainer on an OpenCL device |
| `ocl.inc` | OpenCL loader, device list, buffers and launches |
| `tabs.inc` | integer tables (stretch, squash, rates), the rules the host and the device share, the dot products |
| `ac.inc` | binary arithmetic coder |
| `seg.inc` | segmentation and clustering |
| `x86.inc` | x86 branch transform |
| `pool.inc` | thread pool and spin barrier |
| `progress.inc` | the progress line |
| `common.inc` | basics |
| `tools/banktest.cpp` | the bank alone on a file, for experiments with contexts |
| `tools/clbank.cpp` | the device's bank against the host's: cost, st, code, decoding |
