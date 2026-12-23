# gstt: lossless compression with a per-segment GSTT network

`gstt` implements the compressor in `lossless_neural_compression.md` on top of
the coder0 framework. It uses coder0's one-translation-unit layout, its range
coder (`sh_v2f.inc`), its progress display and its alphabet restriction. There
is no PPMd in it.

For every segment of the input, gstt trains a small network and freezes it into
integers. It stores the network next to the data it codes, so the compressed
segment is model + coded data. The decoder runs integer inference only, and its
predictions match the encoder's bit for bit on any compiler. There are two kinds of
network:

- the document's window network of sums of separable bilinear terms
  (SBT/STT/GSTT, document section 4);
- a recurrent cell (`rnn`, `PLAN.md`), the default for segments of 128 KiB and up.

On book1wrt the recurrent mode gives **187,406 bytes** (decode-verified).

## Build

```
./gc.sh            # clang++ -O3 -march=native, Linux
gc.bat             # coder0's Windows build script (clang + VC2019 headers)
```

OpenCL support (`gstt l`, `-d N`) is compiled in when `<CL/cl.h>` is found at
build time (Debian/Ubuntu: `opencl-headers`). The OpenCL library is loaded at run
time (`libOpenCL.so.1` / `OpenCL.dll`), so the binary still runs, host-only, on a
machine without OpenCL. Without the headers the build is host-only.

The code uses GCC/clang vector types, 16 floats wide. An AVX-512 target is
fastest; an AVX2 target also works (`-march=haswell`). Archives move between
builds: clang AVX-512, clang AVX2 and g++ each decode the others' archives,
the adaptive stage included.

## Usage

```
gstt c|d [options] input output         compress, decompress a file
gstt a [options] archive files...       several files (segmentation + clustering)
gstt x [options] archive directory      extract them
gstt l                                  list the OpenCL devices
```

Options may also come after the file names.

Main options:

- `-a` chooses the architectures to try; the smallest result wins.
  - The default is `rnn` for segments of 128 KiB and up, and `4x4:q127`
    below that.
  - `-a 5x12:q127` is the best window network.
  - `-a 5x8 -m 0` runs the document's design as written: a {0,±1,±2} network
    with no adaptive stage.
- `-e` sets epochs (200 by default, as in the document; 300 for `rnn`).
- `-t` sets threads; the default is every hardware thread.
- `-d N` runs the recurrent network on OpenCL device N (numbered as `gstt l`
  lists them, across all platforms). Without `-d` everything runs on the host.
  Archives decode the same on either path (see "OpenCL" below).
- `-v` prints statistics: per-segment details, training progress, a time
  breakdown and, with `-d`, the device time and launches of each kernel and
  the bytes transferred. Without `-v` there is one progress line and a summary.
- `-k` verifies each coded segment by decoding it. `-q` is quiet.
- `-m 0` turns off the adaptive stage, leaving the document's pure static predictor.
- `rnn` only:
  - `-H h,e[,T]` sets the state size, the embedding size and the BPTT window
    (default 80,32,32; without `-H`, segments of 500 KB and more get h96).
  - `-B` sets the learning rate (0.012).
  - `-W` sets the decay of the weight average (0.998; 0 turns it off).
  - `-C` sets the lane-shared models: 2 tries them and keeps the smaller
    (default), 1 always uses them, 0 turns them off.
- `-x` sets the x86 branch transform: 2 applies it to segments that look like
  x86 code (default), 1 to every segment, 0 never.

Architecture strings look like `LxK[:gG][:dAxB..][:hAxB..][:b][:qQ]`. For example:

- `5x8`: 5 layers of 8 SBT terms, 16×16 matrices, weights in {0,±1,±2}.
- `5x16:q127`: 16 terms, linear integer weights.
- `3x2:d8x8x4:g4`: order 3, 4 groups.

## What is implemented, by document section

- **Input (4.1, G1, G2).** The previous 32 bytes are fed newest first, MSB
  first, as a 16×16 matrix (row = byte pair, column = bit). The position in the
  run is written on `p = ceil(log2 longest run)` bits, overwriting the oldest
  bits. Bits enter as −1/+1 rather than 0/1; G1 lists this as the alternative
  to test, and it measured 0.04–0.08 bpc better.
- **Layers (4.2, 4.3).** `Y = Σ_k L_k X R_k^T`, generalised to order N
  (n-mode products, non-square matrices, hidden sizes) and to G groups per mode
  (GSTT). Each layer has an optional bias. ReLU follows every layer except the
  last, whose 256 outputs are logits in 1/16 bit.
- **Softmax (4.1).** A base-2 softmax over the segment's alphabet (coder0's
  idea), from a 16-entry table. The frequencies (+1 floor) go to the range
  coder as they are, with no normalisation.
- **Quantization-aware training (5.5, B FIG. 14).**
  - Weights are fake-quantized with learned power-of-two scales per (term,
    mode). The log2 threshold T is learned TQT-style: gradient `(q − x/s)`
    inside the clip, `q` outside.
  - Activations are int8 [0,127] with learned power-of-two scales.
  - Thresholds start at the MSE-optimal scale for the initial Gaussian.
    Latents are clamped to the clip point, with no gradient past it.
  - Loss = data bits + model bits / S. The model-bits term is the code length
    of every weight under the current histogram, piecewise-linear in |w|. For
    linear grids it is a geometric fit of the histogram; raw class counts made
    a jagged cost whose gradient herded the weights onto odd levels.
  - Adam (0.9, 0.999), cosine schedule, batch 2048, Table 1 learning rates by K.
  - The run restarts with 0.3× the rate if it is not below order-0 by 10% of
    the epochs.
- **Integer inference (4.5, G5).**
  - Every term is computed exactly with small integers held in float lanes
    (`|B| < 2^24` is checked at export), then shifted by its exponent excess
    into an int32 accumulator.
  - The bias is shifted in, then round half up, clip and ReLU.
  - The encoder decodes its own exported model and codes with that, so both
    sides run identical code on identical integers.
- **Segmentation (5.2).** Phase 1 searches cuts top-down with the order-0 proxy
  and `C = M + proxy`, stopping at 2M. Phase 2 prunes bottom-up. Segments are
  capped at 4 MiB. Checked on the document's FIG. 6 example (cut at 12000,
  pruned back to one segment).
- **Clustering (5.3).** Agglomerative: merge while
  `n_ab·H_ab − n_a·H_a − n_b·H_b < 8M` bits.
- **Parallel decoding (5.4)** follows the user's instructions instead of ANS:
  - Each segment is cut into equal chunks, each coded by its own instance of
    coder0's range coder.
  - The history restarts at every chunk. The chunk lengths are stored in the
    segment header (see "Archive format"), then the chunks back to back.
  - The decoder runs up to 16 chunks per thread in SIMD lockstep, one chunk
    per lane of the network's vectors.
- **Model storage.**
  - The header holds dims, K, G, bias flag and the shifts.
  - The weights are one range-coded stream with adaptive binary models, the
    way coder0 stores its own network (`tf/weights_io_compressed.inc`,
    FX2TFWC2), but with contexts: layer and mode, neighbour magnitudes, and the
    running mean magnitude of the matrix. Biases are raw int8.
- **Container.** "GSTT", a version byte, a file table (name, size, FNV-1a
  checksum) and segments. Each segment carries its runs, a mode (raw, static
  order-0 or network) and a payload.

## Extensions beyond the document

Each extension is decided per segment and recorded in the archive. Measured
on book1wrt (see below).

1. **Linear weight grids** (`:qQ` with Q not a power of two, e.g. `:q127`).
   - Weights are the integers −Q..Q times a power-of-two step. Inference stays
     exact integer arithmetic; only the "shifts only" property of {0,±1,±2,±4}
     is lost.
   - The latents grow during training and spread over more levels, at about 4
     bits per weight instead of about 2. This removes most of the quantization
     loss: 5x16 at 60 epochs gives 3.16 bpc linear against 3.48 bpc with
     {0,±1,±2}, where float is 3.05.
2. **Adaptive stage** (`-m 1`, default: both are coded and the smaller kept).
   The network's byte distribution is split into its 8 binary decisions. Each
   decision is mixed in the logistic domain with small adaptive models of the
   chunk so far:
   - orders 0–4 and 6, and a match model;
   - an APM of the network's own probability under an order-1 context;
   - two mixer weight sets, one per partial byte and one per bit position ×
     network confidence × match state;
   - two final APM/SSE stages.

   All of it is integer arithmetic with fixed tables, so it is deterministic
   across compilers. Chunks become long (up to the 2-byte coded-length limit)
   because the stage learns within a chunk. Decoding is then one chunk per
   lane, at about 10 KB/s per lane.

## Archive format

A build decodes the archives of its own version only: there is no version
field.

```
"GSTT"  var nfiles  { var namelen, name, var size, u32 FNV-1a }  var nsegs
segment:  var nruns { var file, var off, var rest }   rest = size - off - len
          u8 mode (0 raw, 1 order-0, 2 network, 3 rnn; +16 x86 transform)
          payload (raw: the bytes; otherwise:)
            var csize
            header:  var lo, var span, var hlen, hlen bytes of one range-coded
                     stream: the alphabet mask (adaptive bits, context = the
                     previous bit and the byte's range: < 32, < 128, the rest),
                     then each chunk length - lo, uniform over [0, span)
            order-0: u16 frequency per symbol | network: u8 pbits, u8 stage,
            [stage options], model | rnn: u8 flags, model
            the chunks back to back
```

Payloads and models carry no length: their readers stop at their end. Per
segment this costs ~9 B for a text alphabet, ~1 B for a full one, and ~8.4
bits a chunk on book1. The previous format spent 32 B on the mask and 2 B a
chunk, plus a varint each on the payload, the model and the run length, and a
version byte:

| archive | previous format | this format |
|---|---|---|
| book1 | 199,867 | 199,780 |
| wcc386 | 221,004 | 220,936 |
| book1wcc | 419,309 | 419,157 |

Per-chunk alphabet masks were measured and do not pay. Excluding the symbols
absent from a lane saves 141 B on book1 and 426 B on wcc386, but the masks
cost about 169 B and 580 B (adaptive estimates, per symbol, with the previous
lane's bit as context). Masks over blocks of 4–32 byte values are cheap
(2–70 B), but they save only 0–15 B: the models already give absent blocks
almost no probability. The gain is in single symbols next to present ones.

## Recurrent mode (`-a rnn`; `rnn.inc`, `lcm.inc`)

This mode implements `PLAN.md`: a recurrent cell, with lanes in place of
windows.

- **Model.** A GRU with h = 80 and an embedding of e = 32, tied between input
  and output:
  - `x = E[c]`;
  - `z, r = σ(W[x;h] + b)`;
  - `c = tanh(Wc[x; r⊙h] + bc)`;
  - `h' = h + z(c − h)`;
  - `y = Q(O h')`, then `logits = E y + bo`, with the softmax restricted to the
    segment's alphabet.

  That is 36K weights, stored at about 4.1 bits each.
- **Integer decoder.**
  - Weights are int8, biases int16. Each tensor's real step becomes an int64
    fixed-point multiplier (2^24).
  - Pre-activations are clamped to [−8, 8) at 1/32. Sigmoid (1/256) and tanh
    (1/128) come from 512-entry tables in the source.
  - The state is int8/128.
  - Logits are in 1/16 bit, and frequencies come from the same exp2 table as
    the window network.
  - There is no float anywhere in decoding.
- **Lanes.**
  - A segment is cut into lanes: 64 for book1, at least 4 KiB each. Every lane
    starts from a learned initial state.
  - Each lane has its own coder0 range coder. The lane lengths are stored in
    the segment header (see "Archive format"), then the lanes back to back.
  - Lanes decode in parallel on all threads.
- **Training (encoder).**
  - Quantization-aware from step 0: STE rounding, a learned log2 step per
    tensor, and activations simulated on the decoder's integer grids.
  - Loss = data bits + model bits. The model bits come from a two-sided
    geometric fit per tensor, which the rate gradient follows.
  - Truncated BPTT over 32 steps, with the lanes as the batch and 16 lanes
    per SIMD vector.
  - Each lane group (64 lanes make 4) trains on a team of threads: by
    default all cores, so a 16-core machine runs 4 teams of 4.
  - A team splits the rows of every product and meets at spin barriers:
    twice per step forward and twice backward.
  - The output layer (y, logits, softmax) does not feed back into the state.
    It runs two phases behind the state in the forward pass, and its
    gradients are computed for all steps before the backward recurrence.
  - Rows keep their arithmetic, so the model is bit-identical for any
    thread count.
  - Quantization, the rate gradient and Adam run in parallel by tensor
    between windows.
  - AdamW, 200 warm-up steps, cosine decay, 300 epochs.
    - AdamW is Adam with decoupled weight decay: θ −= lr·0.03·θ before
      each step, on the matrices only.
    - `GSTT_ADAMW=wd[,mask][,NAME=wd...]` sets it. Mask bit k is tensor k
      of `RT_*`. NAME is a tensor (E ZX RX CX ZH RH CH O ZB RB CB OB S0) or
      a group: X = ZX RX CX, H = ZH RH CH, B = ZB RB CB OB.
    - `GSTT_ADAMW=0` is plain Adam.
    - The decay gains 0.24% on book1 and 1.8% on wcc386 (see Findings).
  - `GSTT_NEWTON=1` trains with coder0's ParamUpdater (`sh_pupdater.inc`,
    branch `claude/nice-volta-emtfal`) instead of Adam. `GSTT_NEWTON=key=value,...`
    sets its knobs: nw, inc, smax, md, mr, dc, rc, r0.
    - Per window: D = clip(mD·D + g), R = clamp(mR·R + F, 0, rc), and
      step = clip(nw·D/(R+inc), smax), scaled by the learning-rate schedule.
    - F is the empirical Fisher information per target: the squares of
      each lane's window gradient, which ROuterAcc gets before it sums the
      lanes.
    - It costs about 10% more time and trains on the CPU only.
    - It is bit-identical for any thread count, like Adam. It is not
      better than Adam: see Findings.
  - The weights are averaged over the last 20% of training, and the average is
    kept if its exact coded size is smaller.
- **The estimate shown while training.**
  - The training loss alone overstated the result by 4–8% at the end, and
    more before. It is the network's bits, as a running mean over an epoch
    in which the weights change, and it misses what the shared models gain
    (2.6% on book1, 7.2% on wcc386).
  - At 5%, 30%, 70% and 97% of the epochs, the segment is coded as the
    encoder will code it, with the current weights.
  - Between calibrations the estimate is the exact model size, plus the
    header, plus the training loss times the last calibration's coded data
    per loss bit.
  - After training, the chosen weights' network-alone ideal bits are scaled
    by the last calibration's coded data per ideal bit. The last calibration
    also codes the averaged weights, for the case that the end keeps them.
  - The first calibration tries every context set; the later ones use the
    better one.
  - Calibrations run only when the progress is shown (not with `-q`). They
    cost about 2.5% of the training time, and leave the archive
    byte-identical.

Measured with plain Adam (before the weight decay):

| file | archive | last line, before | epoch 300, now | final line, now |
|---|---|---|---|---|
| book1 | 199,780 | 206,889 (+3.6%) | 200,759 (+0.5%) | 198,911 (−0.4%) |
| wcc386 | 220,936 | 238,063 (+7.8%) | 222,167 (+0.6%) | 220,980 (+0.02%) |

- The epoch-300 estimate is for the last weights; the end keeps the
  averaged weights, which code about 1% smaller here.
- The final line's error is how far the coded data per ideal bit moves
  between the last calibration (epoch 291) and the end.
- With up to 33 epochs the last calibration falls on the last epoch, and
  the final line is the exact coded size.
- **Weights coding.** One range-coded stream. For each tensor there are
  adaptive bits for zero and sign, plus the magnitude in unary up to 24 with an
  Elias-gamma escape. On trained weights it codes within 0.2% of the best
  geometric fit; neighbour contexts did not help.
- **Shared adaptive models (`-C`, PLAN.md step E).**
  - All lanes advance in lockstep and share one set of adaptive models:
    - orders 0–4 and 6;
    - a match model over all lanes' coded bytes;
    - two mixer weight sets;
    - two APMs.
  - A context set, stored with the segment, adds to that base. The encoder
    tries sets 13 and 15 and keeps the smaller; each try is one coding pass,
    3–4 s on 0.5–0.8 MB.
    - Bit 0, text: the current word, the previous word with the current one,
      the column with the previous byte, the column with the word length.
      Line breaks in book1 come at columns 47–57, and the network has no
      column count.
    - Bit 1, binary: sparse contexts (bytes 2+3, 2+4, 1+3, 4+8, 2, 3).
    - Bit 2: a third weight set, selected by the previous byte.
    - Bit 3:
      - Hashed contexts indexed per bit node rather than by 256-entry slots
        per context. A 2^22-entry table held only 16K contexts before, so
        orders 4 and 6 collided heavily: −0.5% on book1.
      - The tables share 2^26 entries (256 MB).
      - A second match model on 8-byte contexts (the first uses 5), and with
        bit 1 a third on 2-byte contexts.
      - A third APM under an order-2 hash, with the APMs weighted 3/4 in the
        final probability.
      - The mixer's rate drops from 0.020 to 0.010 (0.015 with bit 1). With
        bit 1 the APMs adapt at 1/64 rather than 1/128.
    - Set 0 is the original coder, and older archives use it.
  - At step t every lane predicts with the tables as they were after step
    t−1. The updates of step t are applied afterwards, in lane order, with
    integer arithmetic only.
  - Each step has two parallel phases, with a spin barrier between them:
    - coding: threads take lanes from an atomic counter, then predict and
      code each one;
    - update: threads take jobs from a second counter. There is one job per
      counter table, mixer weight set and APM, one for the match tables, and
      one per lane for the next step's network.
    Each update job applies its lanes in lane order, so the tables are the
    same for any thread count.
  - Unlike per-chunk adaptive models, this does not degrade with the number of
    lanes.

## x86 branch transform (`-x`; `x86.inc`)

Executables call the same functions from many places. CALL/JMP rel32
(E8/E9) and Jcc rel32 (0F 8x) store the target as an offset from the next
instruction, so each call to a given function has different bytes. The
transform stores the target's position in the segment instead, so those calls
become identical strings, which the match model and the network pick up.

- Only offsets in the signed 25-bit range (top byte 00 or FF) are converted,
  modulo 2^25.
- After an opcode the scan always skips the 4 offset bytes, converted or not.
  So no decision of the scan depends on a converted byte, and the decoder
  repeats it exactly.
- It is a per-segment flag (16 in the mode byte); the decoder inverts it after
  decoding the segment.
- Detection: branches sharing a target, at least 32 of them and one per 400
  bytes. Calls to one function from many places are typical of code and very
  rare in other data. A target inside the segment is not required, since a
  slice of a program calls outside it.
  - wcc386: 14,607 such branches; random data and text: 0.
- Tested with 200,000 adversarial random inputs (opcode-heavy alphabets) and
  the test files.

## OpenCL (`-d N`; `ocl.inc`, `rnn_cl.inc`)

The recurrent mode runs on an OpenCL device when `-d N` is given. Without `-d`
nothing changes: the host code is the same as before and gives the same
archives (book1wrt: 187,406 B, byte-identical).

`gstt l` lists the devices, numbered across all platforms, with their geometry:

- compute units and clock;
- the preferred work-group multiple (SIMD or warp width) from a probe kernel;
- work-group and work-item limits, and sub-group sizes;
- Intel slices × sub-slices × EUs × threads, the NVIDIA warp, and the AMD
  SIMDs and wavefront, where the driver reports them;
- whether queues run out of order (so independent kernels may overlap), and
  sub-devices;
- the memory hierarchy.

`gstt l -v` also builds gstt's kernels on each device and prints, for each, the
work-group shape, local and private memory, and how many lanes fill the device.

What runs where:

| work | kernel | host |
|---|---|---|
| training window: forward + backward of all lanes, T steps | `rnn_train` (a work-group = LB lanes) | quantization, rate term, Adam |
| weight gradients, summed over lanes and steps | `rnn_wgrad` (8 weights per work-item) | |
| network codes of known bytes (independent lanes, exact sizes) | `rnn_int_enc` | range coders |
| one step of all lanes (decoding, lane-shared models) | `rnn_int_step` | range decoders, shared adaptive models |

- **Integer kernels.** They compute `RnnInt::Step` bit for bit: the products are
  summed in float, which is exact because every partial sum stays below 2^24.
  The fixed-point rescaling and the tables are integer. Archives therefore
  decode on any path. Archives made with `-d` (Intel, PoCL) and made on the
  host each decode on the host, on Intel and on PoCL.
- **Training kernels.** These are float. The forward pass adds in the host's
  order. The softmax, its exp2 and the backward sums do not, so a model trained
  on a device differs slightly from one trained on the host. With `-d 1`,
  book1wrt comes to 187,551 B, against 187,406 B on the host.
- **Work-group layout.** A work-group of LB × RB work-items runs LB lanes.
  Dimension 0 is the lane, which compilers vectorize and GPUs coalesce;
  dimension 1 is the row of each matrix-vector product, 4 rows per work-item.
  The forward products read transposed weights, so neighbouring rows read
  neighbouring addresses. LB is 16 on CPU devices and 4 elsewhere, halved
  until the local memory fits. `GSTT_CL_LB` and `GSTT_CL_LS` override LB and
  the group size, for tests.
- **Failures.** A device that cannot be opened, or a call that fails, prints
  the error and the host code carries on.

`tools/clcheck.cpp N file` compares device N with the host: the training
gradient of the first windows (relative error ~3e-6) and every integer code
and step (must be equal).

Measured on the 4-core Xeon of this container, Intel's CPU runtime 2026.3, book1wrt:

| | host (AVX-512) | `-d 1` (Intel CPU runtime) | `-d 0` (PoCL 5.0) |
|---|---|---|---|
| training window, 64 lanes | 3.5 ms | 7.7 ms (4.3 train + 3.4 gradients) | ~78 ms |
| codes of 200 KB, independent lanes | 0.45 s | 0.18 s | 0.55 s |
| one decode step, 64 lanes | ~0.19 ms (0.11 ms since the int16 step, coding included) | 0.10 ms | 0.9 ms |
| book1wrt compress, 4 threads | 251 s | ~600 s | |

On a CPU the host code is the faster trainer: it is written for the CPU's
16-lane vectors, and with a thread per lane group it has no per-step barriers. The OpenCL path is meant for GPUs
(no GPU here, so that is not measured). On Intel's CPU runtime with LB < 8, the
vectorizer rounds some forward dot products differently in the last bit. The
scalar and 4-wide vectorizer modes do not, which is why the CPU default is
LB = 16. The error compounds through the carried state, to about 1e-3 relative
by the sixth window. The integer kernels stay exact.

## Results on book1wrt (468,594 bytes)

Baselines:

| coder | bytes | notes |
|---|---|---|
| coder0, PPMd + transformer | 168,359 | plus its weights: 2,845,074 (6m-q4 tfwc2) = 3,013,433 |
| coder0, PPMd only | 197,842 (197,793 reported) | |
| bzip2 -9 | 214,147 | |
| xz -9e | 234,804 | |
| order-1 empirical entropy | 233,824 | no model cost |

gstt, one segment, 4 threads:

| configuration | data | model | total |
|---|---|---|---|
| 5x8, {0,±1,±2}, 60 ep (document design) | ≈216,000 | 5,688 | 221,752 |
| 5x16, {0,±1,±2}, 60 ep | 203,826 | 10,608 | 214,496 |
| 5x16, linear, ±1 inputs, 60 ep | 185,230 | 20,792 | 206,085 |
| 5x12, linear, 60 ep, + adaptive stage (5 chunks) | 186,260 | 17,201 | 203,530 |
| 5x16, linear, 200 ep, + adaptive stage (5 chunks) | 179,658 | 21,018 | 200,745 |
| 5x12, linear, 200 ep, + adaptive stage (5 chunks; the default) | 181,864 | 17,526 | **199,459** |

gstt recurrent mode, one segment, 64 lanes, 4 threads, decode-verified:

| configuration | model | data | archive |
|---|---|---|---|
| rnn h80 e32, 300 ep | 18,578 | 171,704 | 190,344 |
| + weight average over the last 20% | 18,767 | 171,464 | 190,293 |
| + lane-shared adaptive models | 18,767 | 168,576 | 187,406 |
| + context sets 13/15 (later; the default) | 18,767 | 167,535 | **186,365** |

The default run took 251 s to compress and 1.65 s to decompress (4 threads).
With the context sets it takes 307 s and 3.1 s (the coding stage tries two
sets, and decoding runs the larger shared models). Since the int16 step and
the parallel model update (REVIEW.md), the two archives decode in 0.78 s and
1.53 s.
Archives from clang AVX-512, clang AVX2 and g++ builds decode on each other.

Reference points that cannot be stored as they are:

- **Float network:** the 5x16 network trained in float codes the data in
  178,450 B (3.047 bpc). With the adaptive stage on top it codes it in
  176,302 B.
- **Adaptive stage alone:** with a flat network distribution it codes
  195,783 B in one chunk (about PPMd's level) and 212,135 B in the 5 chunks
  that parallel decoding uses.

## Results on book1, wcc386, book1wcc

book1 is English text. wcc386 is an OS/2 LX executable (32-bit x86 code
and tables). book1wcc is the two concatenated: gstt's segmenter splits it at
768,640 and trains one model per segment.

Default options, 4 threads, decode-verified (archives byte-identical after
decompression):

| file | size | ppmonstr | goal | gstt | model + data | compress | decompress |
|---|---|---|---|---|---|---|---|
| book1 | 768,771 | 201,039 | 200,000 | **199,298** | 23,003 + 176,320 | 539 s | 2.0 s |
| wcc386 | 536,624 | 228,565 | 225,000 | **216,888** | 22,706 + 194,186 | 468 s | 2.3 s |
| book1wcc | 1,305,395 | 430,251 | 425,000 | **416,040** | 45,754 + 370,324 | 981 s | 4.0 s |

- With plain Adam the archives were 199,780 / 220,936 / 419,157 B.
- The weight decay gains mostly in the model: −2.0K, −3.3K and −3.1K
  bytes. The data part moves −1.5K to +0.8K.
- Decompression was 4.6, 4.8 and 9.8 s before the int16 network step and
  the parallel model update (REVIEW.md).

Steps from the previous version (full archives, except ≈):

| step | book1 | wcc386 |
|---|---|---|
| h80, context set 0 (the previous default) | 205,298 | 230,891 |
| + x86 branch transform | | 225,231 |
| + text and sparse contexts, a third weight set | 204,069 | 223,242 |
| + order-2 APM, APMs weighted 3/4 | 203,699 | 222,997 |
| + h96 state for segments of 500 KB and more | 201,602 | 222,640 |
| + mixer and APM rates, column + word-length context | ≈201,378 | ≈222,516 |
| + second match model (8 bytes; with binary sets also 2 bytes) | ≈200,948 | 221,390 |
| + per-node hashing, 2^26 table entries | 199,867 | 221,004 |
| + archive header: alphabet and lane lengths coded, redundant lengths dropped | 199,780 | 220,936 |
| + AdamW: weight decay 0.03 on the matrices | **199,298** | **216,888** |

(≈: measured with a cached model, the coding stage alone.)

Notes:

- The network's training curve varies by about 1 KB with the lane split. The
  text segment of book1wcc (131 bytes shorter than book1) comes to 198,739.
- Tried without gain:
  - more epochs (450) or BPTT 48 at h96;
  - h112 (the model grows faster than the data shrinks);
  - e16;
  - learning rates 0.009 / 0.016;
  - EMA decay 0.9995;
  - a capitalization transform (worse for the network);
  - in the shared models: position-mod-4 contexts, word trigrams, an
    order-5 context, a third match model on text, a learned final mixer,
    an APM of the network's own probability as an input, a network
    confidence weight set, counter limits 30–1023.
- Peak memory when decoding: 298 MB (the shared models' tables, 256 MB).
- Cost by byte class on book1 (coding stage): letters 153 KB, other
  (punctuation, digits) 16.5 KB, spaces 9.4 KB, line breaks 2.9 KB.

## Findings

`PLAN.md` is the plan for reaching 190,000 bytes, with prototype measurements.
The plan's status section has the measured outcome of each step.

- **The target of 190,000 bytes is reached by the recurrent mode: 187,406 B.**
  The plain recurrent net gives 190.3K. The lane-shared adaptive models take
  2.9K off the data.
- **Things that did not help the recurrent net on book1** (measured):
  - 600 epochs instead of 300 (+0.9K);
  - λ of 1.25 or 1.5 (+1.3K);
  - h96 or T = 64 (both +0.5K at 100 epochs);
  - finer activation grids (pre-activations at 1/64, sigmoid at 1/4096,
    state at 1/2048: no change at 100 epochs);
  - rate-distortion re-rounding with first-order ranked one-step moves: no move
    survives the exact check;
  - coder0's ParamUpdater (diagonal Newton) instead of Adam (`GSTT_NEWTON`).

    | archive, B | 100 epochs | 300 epochs |
    |---|---|---|
    | book1, plain Adam | 201,564 | 199,780 |
    | book1, ParamUpdater | 201,859 (+0.15%) | 203,091 (+1.7%) |
    | wcc386, plain Adam | 221,985 | 220,936 |
    | wcc386, ParamUpdater | 224,146 (+1.0%) | 223,807 (+1.3%) |

    - The knobs were tuned by coordinate search on 250 KB of each file at 40
      epochs: nw 3.84, mD 0.8, mR 0.99, smax 0.012, inc ≈ 0.
    - Tuning took the proxy from 188,978 B to 187,224 B, level with Adam
      there (187,126 B at lr 0.024). It took book1 at 100 epochs from
      205,329 B to 201,859 B.
    - The gap grows with training length.
    - The likely cause is the curvature. coder0's counters have the exact
      second derivative. Here R is the empirical Fisher, which shrinks as g²
      when the lanes agree, so the step grows as 1/|g|.
    - Before tuning, 60–90% of the gate weights' steps hit the smax clip, so
      the update was mostly a clipped sign step.
- **Weight decay (AdamW) helps the recurrent net.** Decay is applied to the
  matrices, by the training learning rate, before each Adam step.

  | wd | book1, 100 ep | wcc386, 100 ep | book1, 300 ep | wcc386, 300 ep |
  |---|---|---|---|---|
  | 0 (Adam) | 201,564 | 221,985 | 199,780 | 220,936 |
  | 0.01 | 200,584 | 221,728 | | |
  | 0.03 | **200,201** | **220,982** | 199,298 | **216,888** |
  | 0.05 | | | **198,157** | 220,209 |
  | 0.1 | 202,769 | 221,499 | | |
  | 0.3 | 206,116 | 225,800 | | |
  | 1 | 208,620 | 238,482 | | |

  - Adam's normalized step is at most lr, so the decay caps a weight at
    about 1/wd. The largest stored weight is 127 × 0.06 ≈ 7.6, so the decay
    starts to bind around wd 0.1.
  - The decay settles within about 1/(lr·wd) steps: 2,800 steps, or 7
    epochs of book1 at 0.03.
  - At 300 epochs 0.03 and 0.05 both gain on both files. Which is better
    differs by file, by less than the run-to-run variation of the lane
    split (about 1 KB).
  - The default, 0.03, has the better sum (−1.08%, against −0.56%).
  - Per tensor, at 100 epochs, every departure from 0.03 on all the
    matrices loses on the sum of both files.
    - The seed (`-s`, the initial weights) alone moves book1 by 1,095 B
      and wcc386 by 51 B.
    - All 10 departures came out worse, which chance alone would rarely
      give.

    | 100 epochs | book1 | wcc386 | sum |
    |---|---|---|---|
    | 0.03 on the matrices | 200,201 | 220,982 | 421,183 |
    | the same, seed 2 | 199,106 | 220,931 | 420,037 (−1,146) |
    | E 0 / 0.1 | 199,949 / 200,469 | 221,246 / 220,778 | +12 / +64 |
    | ZX RX CX 0 / 0.1 | 200,861 / 200,235 | 221,953 / 221,024 | +1,631 / +76 |
    | ZH RH CH 0 / 0.1 | 200,760 / 201,518 | 221,620 / 221,897 | +1,197 / +2,232 |
    | O 0 / 0.1 | 200,689 / 201,079 | 221,477 / 221,434 | +983 / +1,330 |
    | biases and S0 also 0.03 | 200,960 | 222,065 | +1,842 |

    - The input, recurrent and output matrices each lose both ways, so
      0.03 is near the optimum for each.
    - The embedding hardly cares.
    - Decaying the biases loses.
- The rest of this section covers the window network (`-a 5x12:q127`), whose
  best result is 199,459 B.
- **The quantization loss is precision, and the stored network is the cost.**
  - The 5x16 network itself has the capacity: in float it codes the data in
    178.5 KB at 60 epochs.
  - The document's grid ({0,±1,±2(,±4)}) loses about 0.45 bpc (26 KB) of
    that.
  - Wider power-of-two sets (up to ±64), INQ-style progressive freezing,
    statistics-fitted scales and STE/clamp variants recovered little.
  - Linear integer grids recover it: at 200 epochs the stored network codes
    at 3.08 bpc, as well as the 60-epoch float one. But the network then
    costs 21 KB, and that is most of what is left above the target.
- **The adaptive stage helps the network, and the network helps it more when
  chunked.**
  - The adaptive stage gains 6.7% (1 chunk) or 3.6% (4 chunks) on a
    {0,±1,±2} network, but only 0.5–1.2% on a float-quality one.
  - In one chunk the adaptive models alone (195.8 KB) are about as good as
    network + models + the network's 21 KB.
  - With the chunks that multithreaded decoding needs, adaptive models lose a
    lot (212.1 KB in 5 chunks) while the static network does not. There the
    network saves 11.4 KB net.
- **Why 190 KB is hard here.** A two-part code pays for its model on every
  segment. On a single 468 KB file that price (17–21 KB for a network good
  enough to matter) is the gap. The document means the model cost to be
  amortised over large inputs or clusters of similar files.

## Example: compressing network weights

coder0 ships its transformer as a 2,845,074-byte FX2TFWC2 file: adaptive
order-0 binary trees per tensor type. coder0's `tfwc` unpacks it into 186
BMP images of raw int4 symbols plus a text file (6,192,161 bytes in all).

| coder | bytes |
|---|---|
| coder0 tfwc2 (its own weight coder) | 2,845,074 |
| bzip2 -9 (images + text) | 3,005,174 |
| xz -9e (images + text) | 3,059,112 |
| order-0 entropy of the bytes | 3,138,695 |
| gstt, `a` on the 187 files (clustered into 5 segments; 5x8, 10 epochs) | 2,859,248 |

## Files

| file | contents |
|---|---|
| `gstt.cpp` | modes, container, segment coding, CLI |
| `net.inc` | architecture, float model, fake quantization, forward/backward |
| `train.inc` | segment context, input layout, trainer (Adam, cosine, penalty) |
| `intnet.inc` | integer network, export, weight coding |
| `cm.inc` | the adaptive stage |
| `rnn.inc` | recurrent mode: integer cell, weight coding, trainer |
| `lcm.inc` | adaptive models shared by all lanes of a recurrent segment |
| `seg.inc` | segmentation and clustering |
| `vec.inc` | 16-lane vectors, sparse mode products, thread pool |
| `x86.inc` | x86 branch transform and its detector |
| `ocl.inc` | OpenCL loader, device list and geometry, program builds, launches, statistics |
| `rnn_cl.inc` | the recurrent mode's OpenCL kernels and their host side |
| `rc.inc` | coder0's range coder (memory I/O) |
| `common.inc`, `progress.inc` | utilities; coder0's progress display |
| `tools/gradcheck.cpp` | float backward vs central differences |
| `tools/segtest.cpp` | the document's FIG. 6 segmentation example, clustering |
| `tools/clcheck.cpp` | OpenCL kernels vs the host: gradients, integer codes |
| `proto/` | the JAX prototype and probes behind `PLAN.md` |
