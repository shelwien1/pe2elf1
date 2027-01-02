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

Default options (`-l 1312 -C 8`, the built-in starts), 4 threads, on the
4-vCPU Xeon (Ice Lake, 2.6 GHz) this container now runs on; it has no GPU.
Times elsewhere in this file are from its earlier CPU (Sapphire Rapids,
2.1 GHz) unless they say otherwise. Every archive was decompressed and
compared with the input.

| file | size | gstt2 | network | lanes | compress | decompress, 4 / 1 threads | `-l 0 -C 0` | earlier gstt2 | gstt |
|---|---|---|---|---|---|---|---|---|---|
| book1 | 768,771 | **193,383** | 6,058 B | 375 | 58 s | 1.18–1.20 s / 4.4–4.5 s | 192,196 (45 s) | 191,936 | 199,298 |
| wcc386 | 536,624 | **210,804** | 10,681 B | 262 | 72 s | 1.01–1.03 s / 3.8–3.9 s | 206,669 (40 s) | 203,371 | 216,888 |
| f05_200.bmp | 505,286 | **25,203** | not kept | 123 | 66 s | 0.42–0.52 s / 1.28–1.31 s | 25,494 (35 s) | 24,338 | 45,323 |

- **The defaults** are for a GPU's decoding speed: up to 1,312 lanes of
  2 KB or more (`-l`), 16 on each of an RTX 3090's 82 SMs, and at most 8
  contexts (`-C`), which a lane's 32 work-items take in one pass. `-l 0
  -C 0` gives the defaults before: 256 lanes, up to 1,024 of 4 KB in
  segments over 1 MB, and up to 22 contexts. On the 3090, enwik8 at
  `-S 5373952` with them: 20,865,678 bytes, decoded at 23.4 MB/s; with
  `-l 1312 -C 8` (before the search's swaps at the cap): 21,231,041 bytes
  (+1.75%) at 30.9 to 31.7 MB/s. On the files above +0.76% (book1),
  +1.43% (wcc386, 19 contexts before) and −1.14% (f05_200.bmp). The
  search takes longer at the cap: it removes contexts from its starting
  set one at a time, then tries swaps (f05_200.bmp's candidate sets have
  18 to 22). The host decodes faster with fewer contexts: wcc386 in
  2.7–2.9 s on one thread instead of 4.6–5.1.
- **Earlier gstt2** is the lockstep bank with 64 lanes ("GST2" archives).
  The bank was rebuilt so that a GPU can decode: 256 lanes instead of 64,
  and 8 bytes per lane between model updates instead of 1, which cost 0.45%
  on book1, 1.9% on wcc386 and 4.7% on f05_200.bmp. On this machine it compressed in 92 / 70 / 53 s and decompressed in about
  1.6 / 1.6 / 0.95 s. Decompression times are ranges over three runs. This
  VM varies by about ±10% from minute to minute.
- **Fewer lanes compress better and decode more slowly on a GPU.** The
  encoder halves the lanes while that gains 3% or more (f05_200.bmp: 246 to
  123), down to 96. `-c` sets the lane length by hand.
- **More epochs.** `-e 160 -m 0` gave 191,740 on book1 with the defaults
  before (80 epochs: 192,580 with `-m 0`).
- **f05_200.bmp.** ppmd gives 44,765 and the target was 40,000. On this file
  the bank alone wins. The 216-byte records are found from the data, and the
  search picks record contexts on its own. There is no image model.
- **Compression time** on book1 breaks down as:
  - context search 26.6 s (18.3 s with `-C 0`);
  - bank pass 2.9 s (it includes trying half the lanes);
  - network training 73.9 s (80 epochs);
  - coding 1.2 s, and 0.1 s now that it reads the bank pass's record.
- **Starts** (`-E`, `-w`, `-N`; ENCODER_PLAN.md, M2). A segment's network
  fine-tunes for 40 epochs from the start of its class instead of training
  80 from scratch, at a rate that falls with the steps of an epoch (about
  the segment's bytes / 2048) above 400: `-B` × (400 / steps)^0.35, 0.0069
  for 3.9 MB. On enwik8's first 3,946,208 bytes (one segment, `-m 0`),
  840,833 / 841,288 / 841,019 bytes at 0.006 / 0.0069 / 0.008 against
  841,990 at 0.012 (0.003: 843,513; 0.0045: 842,103); on its next 2 MB
  439,046 at 0.008, 439,196 at 0.010, 439,163 at 0.012, 440,230 at 0.006.
  Runs differ by about 0.05% for small changes. book1 and wcc386 (390 and
  325 steps) keep 0.012: at 0.006 they lost 0.27% and 0.9%. A start gains
  little on a segment of 4 MB: from scratch with 40 epochs that segment
  gave 842,424 (at 0.012), and with 80 on the 3090 840,597. Text and x86 code have built-in starts (`starts.inc`);
  `-w none` gives the archives of the encoder before them. Before and
  after, on this CPU:

  | input | `-w none` | now | time | now |
  |---|---|---|---|---|
  | book1 | 194,291 | 193,383 (−0.47%) | 92 s | 58 s |
  | wcc386 | 211,210 | 210,804 (−0.19%) | 102 s | 72 s |
  | enwik8's first 3.5 MB, `-S 1310720` (3 segments) | 795,775 | 795,522 (−0.03%) | 360 s | 321 s |
  | book1 on Intel's OpenCL (`-d 1`, `GSTT2_CL_W=64`) | 194,245 | 193,379 | | 284 s |

  The encoder before M2 gave enwik8's 3.5 MB 796,415. Without a built-in
  start its segments 2 and 3 fine-tune from segment 1's network; with it,
  all three fine-tune from the built-in start: training 218 s → 167 s.
  A segment's fine-tune took 48 to 57 s in these runs, for the same work.
  Training on Intel's OpenCL device: 69 s (125 s before M2, on the earlier
  CPU).

  The built-in starts were chosen from networks trained as one segment on
  each candidate, by the gain over no start on inputs none was trained on.
  Text: book1, 1 MB of enwik8, and 512 KB each of Silesia's dickens, xml
  and samba. x86: wcc386 (32-bit, Watcom), and 512 KB each of Silesia's
  ooffice (32-bit, MSVC; other bytes than its candidate's), Debian's i386
  coreutils (GCC) and x86-64 libclang:

  | class | trained on | license | mean gain |
  |---|---|---|---|
  | text | enwik8's first MB | CC BY-SA | −0.94% |
  | text | 1.5 MB of enwik9 from byte 900 M | CC BY-SA | −0.94% |
  | text | 1.5 MB of 8 Project Gutenberg novels | public domain | −0.95% |
  | text | **3.86 MB of the same novels** | public domain | **−1.04%** |
  | x86 | 1.5 MB of x86-64 python3 | PSF | −0.86% |
  | x86 | 1.5 MB of numpy's 32-bit Windows DLL (MSVC) | BSD | −1.01% |
  | x86 | **1.17 MB, SQLite's code built for i386 (GCC)** | public domain | **−1.11%** |
  | x86 | 4 MB: that, numpy's DLLs, toybox | public domain, BSD, 0BSD | −1.14% |
  | x86 | 1.5 MB of Silesia's ooffice | LGPL / SISSL | −1.27% |
  | x86 | 1.5 MB of Debian's i386 busybox (GCC) | GPL | −1.39% |

  Every start gained on every input of its class but two: the x86-64 one
  on wcc386 (+0.28%), and a start from 500 KB of busybox (+0.17%). The
  gains are larger on the 512 KB pieces (−0.46% to −2.26%) than on book1
  and enwik8 (−0.13% to −0.54%) and wcc386 (−0.13% to −0.27%). Starts
  from 500 to 750 KB were worse than from 1.5 MB. The chosen two are public domain;
  `tools/startcorpus.py` rebuilds their inputs and gives the commands that
  train them, and gives the same networks. Packed to 8 bits a weight, they
  gave book1 193,383 against 193,246 from the float start, and wcc386 the
  same 210,804.

  A given start (built in, or `-w`) stays the start of every segment of
  its class: on enwik8's 3.5 MB, segment 1's network as the start of
  segments 2 and 3 gave 795,930 (segment 1 fine-tuned from the built-in
  start).

  On f05_200.bmp, training stops at 65% because the network cannot beat the
  bank. With `-e 40 -S 5373952`, an RTX 3090 encodes enwik8 to 21,221,556
  bytes in 434 s and decodes it in 3.6 s; an i9-12900KF without a device
  took 2,436 s (21,218,754 bytes) and 38 s, before the changes to the host's
  bank and trainer described below: 1,475 s went to the context search, 890
  to the training (`ENCODER_PLAN.md`: an encoder planned anew for speed).
  With the shared contexts and the training queue: the RTX 3090 312 s
  (21,221,219 bytes; search 77, training 217) and 3.4 s, the i9-12900KF 807
  s (21,222,184; search 136, bank pass 38, training 625) and 28.5 s.
- **Decoder memory** is up to about 1.2 GB, almost all of it context tables:
  up to 2^19 slots per context (2^20 above 1 MB), capped at 1 GiB. A device
  needs twice that.

## Build

```
./gc.sh            # clang++ -O3 -march=native, Linux
gc.bat             # Windows (clang + VC2019 headers), as gstt's
```

Both build `gstt2dec` as well (below).

One translation unit: `gstt2.cpp` includes the `.inc` files. The decoder is
integer-only. Archives decode the same on AVX-512, AVX2 and plain x86-64
builds, on any compiler, and on an OpenCL device. This was checked with
`-march=x86-64` and `-march=x86-64-v3` builds, and with Intel's CPU runtime
and PoCL as devices.

The host's trainer fuses the multiply-adds of its products (`MV`, `OG` and
two smaller sums in `train.inc`, by `#pragma clang fp contract(fast)`; the
rest builds with `-ffp-contract=off`). Its model need not match the
device's. Only sums of one product a step are fused, so AVX2 and AVX-512
builds give the same model, for any `-t`. Rounding alone moves a size by
about 0.1%: book1 came out at 193,135, 193,207, 193,383 and 193,486 B, and
wcc386 at 210,672 to 210,935, with the same training. ISPC compiled `MV` to
the same speed as the C++ vectors (1.47 µs for 64 × 64 and 16 lanes, 0.94
fused, the C++ 0.85), so it is not used.

Once the weights are on their grid (every fine-tune from a start; from
scratch, after 40% of the training), AVX2 builds compute the trainer's
products in 16-bit integers (`MVI`, `OGI`). The weights are their integers
(|k| ≤ 2047), E's rows too; a state is rounded to 2^-13 (2^-12 in the
gradients' products), and a gradient to a power of 2 of its own, per lane
in the backward pass and per window for the weights' gradients. The bits
are chosen so that no int32 sum overflows, so the sums are exact: AVX2's
`vpmaddwd` and AVX-VNNI's `vpdpwssd` (chosen at run time, as on Alder Lake
and Sapphire Rapids; `-DGSTT2_NO_VNNI` leaves it out) give the same model,
and so do AVX-512 builds. Builds without AVX2 keep the float products. On
this machine a 64 × 64 product for 16 lanes takes 0.80 µs (VNNI 0.69)
instead of 1.40, a weight gradient over a window 26 µs instead of 55. With
the same weights the gradients are within 0.2–0.7% of the float ones and
the loss within 1e-6. The sizes stay within the float's own rounding
noise: book1 193,465 B (float 193,486), wcc386 210,705 (210,786), the
first 4 MB of enwik8 below 930,954 (930,819). A scale is at most 2^14: a
short last window (1 or 2 steps) had set 2^16 or more, and its largest
gradients wrapped around in 16 bits.

E's side of the gates is by symbol. The window's distinct symbols (about
100 in 512 bytes of text) take a slot each. Forward, E's rows times the X
matrices are a table of the slots, the same sums as by lane and step, so the
forward pass is unchanged. Backward, the gates' gradients are summed by
slot, then multiplied by the X matrices (E's gradient) and by E's rows (the
X matrices'), the slots as the lanes of `MVI` and `OGI`; the gradients move
by 0.2–0.7%. The training of the first 4 MB of enwik8 (below) went from
69.0 to 54.4 s, book1's from 26.2 to 20.9 s (193,430 B), wcc386's from 21.5
to 17.9 s (210,554). The sums over a step group's weights in `ModelBits`
and `Update` are 16 lanes of doubles (they were one chain of dependent
adds, 7% of the training), and the evaluations after the training are jobs
of the queue (they were 0.7 s a segment one after another, with all
threads, on the i9-12900KF).

OpenCL is optional. `gc.sh` uses the Khronos headers when they are installed
(`opencl-headers`). The OpenCL library is loaded at run time, so a build
without a runtime still works on the host.

## Usage

```
gstt2 c|d [options] input output     compress, decompress a file
gstt2 a [options] archive files...   compress several files
gstt2 x [options] archive directory  extract them
gstt2 l [-v] [-K dir]                list the OpenCL devices
```

| option | meaning |
|---|---|
| `-d N` | use OpenCL device N, as `gstt2 l` lists them: the bank (context search, bank pass, decoding) and the network's training. Coding reads the bank pass's record on the host's threads. Without it, with `-d -1` (any negative N) or an N that is not in the list (one line says so), the host does the work, and also what the device fails at twice. Archives are the same format either way, and either side decodes them |
| `-d N,M,...` | several at once; -1 is the host: `-d -1,0` compresses and decompresses on the host and device 0 (*Several devices at once*, below). A list takes about as long as the fastest of it alone, or less. A CPU's device does not run the bank: beside others the host does that part for it, so `-d 0` with a CPU's device 0 decodes on the host |
| `-v` | statistics and the training curve; `-v -v` adds the chosen contexts and the model by tensor group |
| `-q` | quiet: no progress line, no closing line |
| `-k` | verify each segment by decoding it |
| `-t N` | threads (default: all). Decoding on devices takes one of them for each device, and one for the output if the host is left with 8 or more and the archive has several segments |
| `-K dir` | keep the OpenCL programs built in `dir` and load them from there (NVIDIA: their PTX, with the build log in a `.txt`; see *The bank on a GPU*) |
| `-a bank\|net\|auto` | no network; always keep the network; keep it if smaller (default). Segments under 64 KB never get one |
| `-e N` | training epochs from scratch (80) |
| `-E N` | epochs of a fine-tune from a start (40; 0: every network from scratch). A segment's start is the built-in start of its class (text, x86 code) or one from `-w`; in a class without one, the network of the first segment of the class of 1 MiB or more |
| `-w file` | a start from a file (written by `-N`) in place of the built-in one of its class. `-w none`: no built-in starts (the archives of the encoder before them) |
| `-N file` | write the last network trained in full (not from a start of the archive) to a file, as a start for `-w` |
| `-H h,e[,T]` | state and embedding size (multiples of 16) and BPTT window (64,32,32) |
| `-B X` | learning rate (0.012) |
| `-W X` | decay of the weight average (0.998; 0 turns it off) |
| `-L X` | weight of the model size in the loss (1) |
| `-m N` | rounds of the context search (1; 0: only the candidate sets) |
| `-c N` | bytes per lane (default: as `-l` says; half as many lanes while that gains 3% (images), but at least 96) |
| `-C N` | at most N contexts a segment (6 to 22; default 8; 0: the search's own limit, 22): the search starts from its set less those that cost least, half the excess (rounded up) a round (one at a time gave the same contexts in 4 MB of enwik8, book1 and wcc386, and f05_200.bmp's bank 10 bytes larger, in 25 runs of the sample instead of 34 from 12 contexts, 42 instead of 125 from 18), and at the cap its rounds try their two best additions each in place of another. With 8 or fewer a lane's 32 work-items take a pass for all their parts, instead of two |
| `-l N` | lanes of the default: up to N, of 2 KB or more (default 1312: an RTX 3090 gets 16 lanes on each of its 82 SMs in every segment of 2.7 MB or more). 0: 256, up to 1024 of 4 KB in segments over 1 MB (the default before) |
| `-b N` | epoch length: the bytes a lane codes between updates of the models (1, 2, 4, 8 or 16; default 8). Longer epochs are faster on a device and compress less |
| `-G t[,n]` | the bank's first layer learns from 1 in 2^n of the bits it predicted with an error under 2^(t-9), with 2^n times the step (5,2; 0: from all). Fewer atomics on a device, about the same compression |
| `-j N` | segments trained at once on the device (auto: a GPU up to 32, 16 work-groups of 4 lanes per compute unit; a CPU's device 16 lanes per compute unit). Without a device, the host prepares N (auto: all, up to 128 MB of input) and trains them at once (*Threads*, under the network). The archive does not depend on it |
| `-g N` | lanes per training step, rounded up to 16 (64) |
| `-x N` | x86 branch transform: 2 when the segment looks like x86 code (default), 1 always, 0 never |
| `-s N` | seed |
| `-n` | no segmentation |
| `-M N` | model size assumed by the segmenter (12000) |
| `-S N` | largest segment (4 MiB). With `-l 0`, lanes are 4 KB up to 2,048 of them, and `-S 5373952` gives an RTX 3090 16 lanes on each of its 82 SMs |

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
anything. Every 16th epoch's `bk_apl` launch (every 8th step's `update` in
training) gets an event callback. When the device has run that launch, the
callback stores how far the step is, so the line shows the device's
progress, not what the host has queued. There is no extra `clFinish` or
read, and nothing on the queue waits for the line. Without a progress line,
no events are made at all. The device's
speed on the line is its speed between marks, kernel builds and transfers
included; the `MB/s` of the closing line is the bank's time on the device
(with several backends, from the first segment's start to the last one's
end).

### Several devices at once

`gstt2 d -d -1,0` decodes on the host and on device 0 together, `-d 0,1` on
two devices (`multi.inc`). The archive's headers are read first; then each
backend takes whole segments, so an archive of one segment gains nothing.

- **Threads.** A thread of its own serves each device: it uploads a segment,
  queues the launches and waits for them (NVIDIA's driver waits in a loop,
  so it needs a whole processor). The main thread joins the segments, sums
  and writes them. The host's bank keeps its threads in step several times
  an epoch, so one that loses its processor stops all of them. Its pool is
  therefore smaller than the machine: of 16 threads, 14 decode with one
  device, 13 with two; one more if the archive is a single segment. A GPU's
  thread also gets a higher priority (Windows: above normal; Linux: where the
  process may). `-v` prints the split.
- **Opening and closing.** A device opens in its own thread while the host is
  already decoding (without -1 in the list the host waits for the devices). A
  CPU's device does not decode, and is not opened for it: the host stands in.
  At the archive's end nobody waits for a device that still opens, builds
  its kernels or runs a segment that another one has ended, and none is
  closed: the process ends.
- **Which segment.** A 3090 decodes a segment of 5 MB in 0.15 s, a host of
  2.6 MB/s in 2 s: taking whatever comes next, the host would often end long
  after the GPU. A backend takes a segment only if the archive is done
  earlier for it; a slow one plans the set of segments that fills the time
  the others need for the rest. A backend's speed is known once a twentieth
  of its first segment is done. Until then nobody counts on it: the host takes
  the smallest segments. The fast ones go from the archive's start, as the
  output needs it, the slow ones from its end.
- **Wrong estimates.** When nothing waits that is worth taking, a backend
  decodes a segment again that another is expected to end later, or of whose
  speed nothing is known, and the first to end stops the other. So a device
  that still builds its kernels, or a host that another program slows down,
  does not hold up the end. Any number may do so with a segment: of the
  devices that open one after another the last may be the fastest. A run that
  may be stopped waits for its queue every 20 to 60 ms, so a stop takes no
  longer.
- **Failures.** A failed device's segment goes to another backend, and the
  others go on while it is opened again. After two failures no device gets
  that segment. If a device decoded something wrong (the checksum), the host
  decodes the archive again.
- **With one device** (`-d 0`) the host has only what the device cannot do:
  segments of fewer than 32 lanes, or after failures. Reading the headers,
  joining and writing no longer wait between a device's segments.

There is no GPU here, so the schedule was tested with simulated backends
(they sleep): 24 segments of 2.9 to 5.4 MB, a GPU at the 3090's speed and a
host at 2.6 MB/s, which is what a 12900KF's 16 threads did. A GPU opens in
0.3 s, and its speed is not known before:

| | seconds | the best of them alone |
|---|---|---|
| host and GPU | 3.30 | 3.52 |
| the GPU builds its kernels first (2.3 s) | 5.45 | 5.82 |
| the host's speed taken for 3 times what it is | 3.30 | 3.52 |
| the GPU's for a tenth of what it is | 3.30 | 3.52 |
| a host of 6 MB/s | 2.98 | 3.52 |
| two GPUs | 1.95 | 3.52 |
| two GPUs and the host | 1.93 | 3.52 |
| a device of 1 MB/s taken for 30, 4 s of builds | 28.2 | 37.2 (the host) |
| one of 0.15 MB/s taken for 9 (an HD 7950's times) | 37.2 | 37.2 (the host) |
| that one, a single segment of 0.77 MB | 0.57 | 0.55 (the host) |
| the same segment, with a GPU that opens 0.13 s after a device of 0.9 MB/s | 0.18 | 0.18 (the GPU) |

**Compression** by a list (`team.inc`) works towards the same: no device is
waited for that another one, or the host, can do without.

- **The context search.** The bank gives the same numbers everywhere (the
  costs are the same to about 0.03 bytes, a device's rounding), so a call's
  candidates can be divided. In the first call all run all of them, and
  the first to end stops the others; how far those were gives their times.
  From then on each gets as many as let all end together. A device needs a
  time for the call itself, whatever is in it (its launches), and one for each
  candidate: both are learned from the calls so far. Who is through does again
  what another one still works on.
- **The bank pass** runs on all, but for those known to be more than 1.5
  times as slow as the best, and the first to end stops the others.
- **The training.** A network's numbers depend on who trains it, so it has one
  trainer from its first window to the last. In the first batch all
  trainers start on all networks, each with its own copies. When two of them
  have been timed for half a second (2 s if they are close), each network goes
  to one of them: all to the fastest, or some to each if the batch is done 10%
  earlier that way. The others drop it. What the winner had done by then
  counts, so the race costs the host only the processors that a device takes
  from it for that time. Later batches are divided from their start.
- **A CPU's device and the host train a network together**, if -1 is in the
  list. The host is the trainer: it has the weights, their updates and the
  quantizer. Of the four lane groups of a step (16 lanes each, a window of 32
  bytes) the device does none to all: it gets the quantized weights and the
  groups' states, and gives back their gradients, states and losses. It keeps
  nothing from one step to the next, so every step can be divided anew. All
  shares are tried for a few steps each, several times in turn; the fastest
  stays, and it and its neighbours are tried again after 1, 2, 4 and then
  every 5 s. The device joins once its kernels are built. If it fails, the
  host does those groups of that step itself. Several networks are first
  divided as above, and the device helps with those that the host still has
  when its own are done. Both sides use the same memory (OpenCL 2.0's
  fine-grained buffers); with transfers instead (`GSTT2_CL_SVM=0`, or an older
  runtime) a step takes about 0.7 ms more on Intel's runtime: each is a
  command of 0.1 to 0.2 ms, whatever its size.

  book1 with 2 threads on each side (4-vCPU Xeon with AVX-512, 2.8 GHz,
  Intel's OpenCL runtime 2026.3 held to 2 threads by `DPCPP_CPU_NUM_CUS=2`;
  default options, two runs):

  | | training, s | whole file, s | bytes |
  |---|---|---|---|
  | `-t 2 -d -1`, the host | 87.7, 87.0 | 112.5, 112.5 | 192,877 |
  | `-t 2 -d 0`, the device (the host searches) | 88.4, 91.2 | 115.3, 117.1 | 193,154 |
  | `-t 2 -d -1,0`, both | 55.7, 48.9 | 84.2, 74.2 | 192,865, 193,042 |

  A lane group's window is one job, so a host with four threads or more does
  a step in the time of one window, and no device can shorten that for a
  network alone; it still can for several. The search and the bank pass stay
  the host's.
- **Failures.** A device that fails is opened again and starts its part over;
  what it had finished before stays. After two failures the others do that
  segment's part, or the host if there are none, and the device has to show its
  speed again before it gets a share.
- **Who takes part.** All devices train, and the host if -1 is in the list. The
  devices that can run the bank do, and the host if -1 or a CPU's device is in
  the list; without either it does what no device could.
- **The archive** may differ from run to run, by a few hundred bytes in a
  million: the trainers' sums run in different orders, and the clock decides
  who trains a network. With one device, or the host alone, it is the same
  every time. Any gstt2 decodes any of them.
- **One device alone** (`-d 0`) does all that it can, however slow it is.

### The decoder alone

`gstt2dec.cpp` decodes the same archives on one thread, without OpenCL and
without the other files (1,180 lines; `c++ -std=c++17 -O3 -march=native
gstt2dec.cpp`):

```
gstt2dec d archive output         # an archive of one file
gstt2dec x archive directory      # every file of an archive
```

It writes nothing until all checksums are right. The rules are gstt2's, but
the code is written for one thread: records in the order of their keys, the
weights in the order the products need, no jobs. Against `gstt2 d -t 1`
(AVX2 builds, 2.1 GHz Xeon, 2 or 3 runs each in turn): the first 4 MB of
enwik8 10.8–11.9 s (gstt2 13.4–13.9), book1 1.9–2.4 s (2.2–2.5), wcc386
1.6–1.9 s (2.1–2.6). The gain is mostly from prefetches that gstt2's decoder
does not have: the final maps' rows, the slot beside the hashed one, the
order-2 history. On Linux 2 MB pages for the context tables gave 8% of it.
Without AVX2 it is about 3 times slower (book1 6.8 s).

Checked with clang and gcc, with AVX2, AVX-512 and plain x86-64, on some 300
archives of random configurations (6 to 32 contexts, records, every epoch
length, up to 1,200 lanes, networks of h 16 to 256 with random weights and
multipliers), on damaged archives with the address and undefined-behaviour
sanitizers, and on archives of real files. The Windows build was compiled
(mingw), not run.

## Design

### Segments

Segmentation and clustering are as in gstt (`seg.inc`):

- Large files are cut where the byte statistics change. The cut tree is
  built a level at a time on all threads, with each order-0 size's terms
  computed only for the counts that changed: enwik8 in 3.9 s on 4 threads
  (15.5 s on one) instead of 38 s, with the same cuts.
- Small pieces, and whole small files, are merged when sharing a model is
  cheaper.
- Each segment is coded on its own: raw, or bank (+ network).

### The bank (`bank.inc`, `bank_cl.inc`)

A segment is cut into lanes of 2 KB or more, up to 1,312 by default (`-l`).
All lanes advance together, one epoch of B = 8 bytes at a time.
The first epochs are shorter (1, 2, 4 bytes, doubling at steps 128, 256 and
512) while the models learn fastest.
An epoch has two phases:

1. **Code.** Every lane codes its bytes from the models as the previous
   epoch left them. Nothing shared is written, so the lanes can run on any
   thread or work-group in any order. What a lane learns goes into records.
2. **Update.** The records are applied, and every rule is
   order-independent:
   - counts are summed and applied once;
   - a weight row's gradients are summed over the epoch and applied as one
     step. A row of the first layer steps by an integer RMSProp: its V
     moves 5/256 of the way to the mean square of the epoch's gradients,
     and the rate is 0.012·lr/18 over sqrt(V+0.001). A row of the second
     layer steps at a rate scaled by 1/sqrt(the row's uses);
   - a contested slot goes to the record with the highest number (found
     before new, then the latest).

So the archive does not depend on the thread count, the vector width, the
order the threads run in, or whether the host or a device does the work.
Lanes of a match model point only at bytes from before the epoch, or at
the lane's own bytes. The two shared match models find those through tables
filled at the end of each epoch; the third, lane-local one through the
lane's own table, filled at every byte.

**The sums of an epoch and their integers.** An epoch has up to
lanes × B × 8 bits: 83,968 with the defaults, 262,144 at most. Counters by
the bit's place in its byte get at most lanes × B of them (32,768), but an
entry of a context's map, and a row of the third weight set (picked by the
counts of five contexts), may be used for every bit. In the segments that
the header flags, which are all that this encoder writes:

- the maps' uses and ones are counted in full, not in 16 bits each. The
  device keeps its 32-bit atomics: it counts in 2, 4 or 8 copies, by the
  bit's place, and `bk_upd` adds them up;
- a gradient is shifted by s more bits, the least s for which 2^19 (its
  bound) × the row's possible uses >> s stays below 2^31: 2 with the
  defaults, 5 for the third set. The step makes up for it;
- the mixers' weights stop at ±4.0. Trained on text, code or bitmaps they
  stay below 1.6.

Before, all three wrapped around, and only data with long runs of one state
got that far. 8 MB of zeros with a random byte in 1 of 100 (some 168,500
bytes of information), bank alone:

| | wrapping | map counts | and gradients | and weights |
|---|---|---|---|---|
| 2,048 lanes, `-b 16` | 467,009 | 341,113 | 215,871 | 179,507 |
| 1,312 lanes, `-b 8` (the defaults) | 176,361 | | | 174,004 |

A count just past a multiple of 65,536 leaves fewer uses than ones, and the
entry says it is certain. A wrapped gradient steps a row anywhere, and a
wrapped weight changes its sign (on a file like this one two sixteenths of
the segment then took 73 KB each, most others 7). On the first 4 MB of enwik8 the bank's
size changes by +19 bytes of 908,904, on 8 MB of a shared library by -3 of
934,089.

The gradients' sums can wrap from 4,097 bytes an epoch on (lanes × B), a
third-set row's from 513: below 8,192 the flag also pays. The bank alone on
2 MB with a random byte in 1 of 10 (other files: within 0.03% either way):

| | rate 6 | 12 | 22 |
|---|---|---|---|
| 511 lanes, `-b 16`, wrapping | 252,142 | 330,557 | 350,396 |
| the same, flagged | 250,420 | 269,865 | 271,188 |
| 1,023 lanes, `-b 8`, wrapping | 251,128 | 294,703 | 299,752 |
| the same, flagged | 251,166 | 271,641 | 266,360 |

Archives without the flag are decoded with the sums wrapping as they did.

Models:

- **Contexts.** 6 to 32 per segment (the encoder takes up to 8 by
  default, `-C`), out of a pool of 64 descriptions (`kPool`). There are orders 1 to 8, sparse bytes with masks,
  word/column/word-length hashes, the bytes that followed the order-1 and
  order-2 contexts last time, record-relative contexts and lane-private
  ("P") contexts.
- **Slots.** Each context has a 64-byte slot per nibble. The slot holds the
  nibble's 15 bit-tree nodes (probability, count, last two bits), a check
  byte, and the last symbol with its run length.
- **Mixing.** An adaptive map turns each node into a probability; the counts
  are kept, so a count of 1 or 2 means what it has meant in this file. A run
  model per context and three match models feed the mixer too: two shared
  ones (from 4 and 8 bytes, tables of all lanes' bytes before the epoch) and
  a lane-local one (from 4 bytes, a table of 4,096 entries in each lane,
  updated at every byte). The third match's input is the bias pair's upper
  half.
- **Two-layer mixer.** Four or five weight sets, selected by:
  - the partial byte;
  - order 1;
  - the confidence of contexts 2–6;
  - order 2;
  - the byte one record back, when there are records.

  The second layer, selected by the partial byte, mixes their outputs.
- **APMs.** Three of them: order 0, order 1, and hashed order 2.
- **Encoder's choice.** The encoder picks the contexts and the mixer's rates
  on a sample, the first quarter of every lane (at least 512 bytes):
  - First it tries the candidate sets: text, binary, record and image. Their
    first layer's rates (18, 22, 12) are for the defaults' 1,312 lanes of 8
    bytes. In larger epochs a row's step, the rate times its summed
    gradients over the root of its uses, grows with the root of the epoch
    where the gradients agree, so the rate falls by as much: 10 for text at
    2,045 lanes of 16.
  - Then a third of the rate and the least, 2. Where nearly every bit is
    certain (long runs of one byte) the mixer overshoots at the usual rates,
    and the contexts' costs would be noise. If a low rate won, the usual
    ones are tried again once `-C` has trimmed the set.
  - Then, in each round (`-m`), it tries every single change: adding a pool
    context (up to 22, which fit the device's faster kernel), removing any
    context but o1 and o2, or changing the rate by half either way. It
    applies the best change, then every other removal that gained on its
    own.
  - Last, one change of a rate: the first layer's by half either way, or the
    second's to 2 or 16.
  - Each context is charged for decoding time: 0.1% of the sample per unit,
    where a unit is one context plus a quarter of the mixer width it adds.
    A context stays only if it pays for its speed.

  The numbers of the chosen contexts are stored in the segment header.
  With `-d`, each candidate's cost is computed on the device, one after
  another. The host computes a stage's candidates together, with the same
  costs (`Bank::Costs`): what a context reads and learns depends on the
  data alone, so a context that candidates share runs once, on all the
  threads, and each candidate runs only its mixer. A round that tries 50
  contexts beside 8 others runs 58, not 450. `-v` prints the search's time
  at each stage.

On the host the encoder knows every bit beforehand, so it looks up a whole
epoch's slots for one context at a time, prefetched, and mixes a byte's 8
bits as one vector (AVX2). The decoder takes 8 lanes together a bit at a
time. Both add up the mixer's gradients as they go, a set of sums per
thread. Before, every candidate was a bank of its own on one thread or a
few, and wrote each bit's inputs (15 MB an epoch at 1,312 lanes) for the
update jobs to read again. book1 with `-a bank`, the same archive, on this
machine's 4 threads (AVX2 build, best of 3):

| | before, 1 thread | now | before, 4 threads | now |
|---|---:|---:|---:|---:|
| context search | 66.3 s | 10.0 s | 19.2 s | 3.0 s |
| bank pass | 5.2 s | 2.3 s | 1.7 s | 0.8 s |
| decoding | 2.7 s | 1.8 s | 0.9 s | 0.56 s |

All arithmetic is integer. A binary range coder per lane codes only the
bits that the segment's alphabet leaves open. It is a port of oggcomp's
`rc.inc` (32-bit range, 64-bit low with carries, a flush that drops the
0xFF bytes at the end) with these differences:

- Probabilities have 16 bits, as the bank's, and the range is multiplied in
  full: `range*p >> 16`, not `(range >> 16)*p`. That costs nothing and book1
  (192 lanes) takes 199,847 B, against 199,912; the entropy is 199,780.
- The host renormalizes with `while( range<2^24 )`. A byte is due every 18 to
  170 decisions here, so the branch is mostly right, and the next decision
  need not wait for the shift. On the recorded decisions of book1, wcc386
  and f05_200.bmp (clang, ns a decision, coding / decoding):

  | | book1 | wcc386 | f05_200.bmp |
  |---|---|---|---|
  | gstt2's coder before (carryless, two bounds) | 3.10 / 3.47 | 3.50 / 3.47 | 2.00 / 2.97 |
  | `rc.inc` as it is, with the full product | 3.76 / 3.73 | 4.04 / 3.86 | 3.40 / 3.46 |
  | `ac.inc` | 2.22 / 2.40 | 2.40 / 2.39 | 1.78 / 1.85 |

  That is some 6 ms of a book1 decode of 3 s on one thread: the bank is
  the time, not the coder.
- On the device the four decisions of a half byte take eight bytes at most,
  so the window that is loaded for them always does. `bk_code` compiled for
  decoding alone has 2,840 instructions instead of 2,952 (sm_86, W = 64),
  most of the difference on the path that a byte of output takes; the
  registers are the same. The encoder's carries go straight to the output
  buffer. Not timed on a GPU. On Intel's OpenCL CPU runtime (4 cores, each
  launch at its fastest of 7 to 29 interleaved rounds) `bk_code` takes the
  same time as with the old coder: book1 in 256 lanes 1.002 of it at
  W = 64, its first 60,000 bytes 1.006 at W = 64 and 1.000 at W = 32. With
  no coder at all those 60,000 bytes take 0.996 and 0.987.

### The network (`net.inc`, `train.inc`)

The network is a GRU over the bytes, h = 64 and e = 32 by default. It sees
the bank's stretched probability `st` of every coded bit and corrects it:

```
x = E[previous byte];  z, r = σ(W[x;h]+b);  c = tanh(Wc[x; r⊙h]+bc);  h' = h + z(c−h)
y = O h'  (the byte's code);  g = G·h' + gb  (trust in the bank)
bit logit = st·(1+g) + V[node]·y + vb[node]
```

The bank never sees the network. The encoder runs the bank once and records
its probability p of every coded bit. The network trains on `st[p >> 4]`, so
it learns only what the bank misses, and the coder codes the segment from
the record: with the network, `sq[Final(st[p >> 4], g, node)]`; without it,
p. That is the same code as a pass of the bank would give, without running
the bank again. The `auto` mode keeps the network only when model + data
comes out smaller than the bank alone.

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
  - the bank's input fades in from 15% to 40%;
  - the quantizer starts at 40%;
  - the size penalty ramps from 40% to 60%;
  - the weights are averaged (EMA) over the last 20%, and the encoder keeps
    the last or the averaged weights, whichever is smaller.
- **Starts.** A segment whose class (text, x86 code, other) has a start
  fine-tunes from it instead of training from scratch: 40 epochs (`-E`),
  the bank's input and the quantizer from the first step, the size
  penalty ramped in over the first half, a warm-up of 20 steps. The start
  is the class's built-in one (text, x86 code), or one from a file (`-w`,
  written by `-N`); a class without one takes the network of its first
  segment of 1 MiB or more. Every segment of a class starts from the same
  network, so that they could train at once (ENCODER_PLAN.md). With the penalty in full from the first step, a start
  from another file was pruned before it adapted.
- **The gate at its clamps.** g is clamped to [-1, 4]. While the bank fades
  in, more of it always helps, so g runs to the top. Its gradient used to
  be cut off there, so it stayed above 4 and the bank counted 5 times once
  it was in full: on the first segment of enwik8 the data cost went from
  845 KB to 1,540 KB and never came back, and the segment was coded by the
  bank alone (875 KB). In an RTX 3090's log the loss jumped on 21 of
  enwik8's 29 segments and 5 of them gave up. At a clamp the gradient now
  passes when it leads back into the range: that segment codes to
  825 KB (5.7% smaller). On the 3090 enwik8 codes to 21,005,982 bytes
  instead of 21,297,128 (−1.37%), and every segment keeps its network
  without a jump. On book1 −0.43% (193,662 before), on wcc386
  +0.71% (206,850 before: the run jumped once while the size penalty
  ramped up, with the gate in range).
- **Early stop.** The encoder stops training once the size penalty is in
  full force (65%) if model + data is still above the bank alone. f05_200.bmp
  stops there and saves about 40% of its training time.
- **Threads.** Truncated BPTT over 32 steps. A training step takes 64 of
  the lanes (`-g`), 16 per SIMD vector: all 256 at once trained worse
  (book1: +2.4 KB). Gradients are summed in group order, then Adam runs by
  tensor group. The model is the same for any thread count.
  Without a device the host prepares all segments (`-j`; up to 128 MB of
  input, 2 GB of records) and trains them at once. Their jobs, a lane
  group's window (about 1 ms) or a tensor group's update, are in one queue
  that every thread takes from (`TrainQueue`), and the network with the most
  work left goes first. One network has 4 jobs at a time at most, so the
  long ones must not be left for the end; this way all end together. Before,
  each thread, or a team of up to 4, trained one network after another: on
  16 threads and enwik8, the threads of the short segments idled for 15% of
  the training. One segment alone still keeps only 4 threads busy.
  A window's activations (1.1 MB for h64 e32) are a thread's own, reused by
  every group it takes; the gradients are a step's groups', and `st` is read
  from the bank's record, not copied (16 bytes a byte of the segment).
  With AVX2, `MV` sums 6 rows a pass and `OG` 2 × 3 products (12 sums in 16
  registers; 4 × 4 did not fit), from inputs packed in the order it reads
  them. Its gradients are the earlier code's to the float's rounding. The
  integer products (*Build*) take half their time.
  The first 4 MB of enwik8 on the host alone (AVX2 builds, 4 threads of a
  2.1 GHz Xeon, `-e 40 -S 1048576`, 5 segments; one run each):

  | | before both changes | float products | 16-bit products | E by symbol |
  |---|---:|---:|---:|---:|
  | context search | 96.6 s | 19.0 s | 17.3 s | 20.3 s |
  | bank pass | 9.7 s | 4.5 s | 4.4 s | 4.6 s |
  | training | 162.4 s | 89.4 s | 69.0 s | 54.4 s |
  | in all | 269.9 s | 114.1 s | 92.0 s | 80.5 s |
  | decoding | 6.7 s | 4.9 s | 5.8 s | 5.7 s |
  | size | 931,579 B | 930,819 B | 930,954 B | 931,370 B |

  (The search and decoding do not use the trainer: their times show the
  machine's noise.) Without VNNI the 16-bit training took 74.5 s. With the
  2^14 cap: 931,571 B, the training 58.5 s in one run, the same speed as
  without it in runs taken in turn.

Inference (decoder and encoder) is integer only:

- weights `|q| ≤ 2047` times a fixed-point multiplier (2^-24);
- pre-activations at 1/32 in [−8, 8), sigmoid and tanh from tables;
- the state at 1/128, y at 1/32, g and logits at 1/256 nat.

The products use an interleaved int16 layout with AVX-512 VNNI `vpdpwssd`
where available. Eight lanes are stepped together, with the activations
vectorized. There is a scalar fallback, and every path gives the same
integers.

### The bank on a GPU (`bank_cl.inc`)

The bank on a device takes three launches per epoch, with nothing read back:

| kernel | work |
|---|---|
| `bk_code` | one work-group of W items per lane: 128, 64 or 32, see the race below. It runs the lane's epoch: fields and context hashes, match lookups, slot loads, node inputs, the first layer, the second layer and the final maps, the network's step when there is one, the arithmetic coder, then the records, the slots' marks and the gradients (as atomics) |
| `bk_upd` | one item per slot record, map entry, weight, final-map record and counter. It applies the epoch's records as the host's update jobs do. A slot that one record used is updated here; of a shared one the records' counts are summed, first in the work-group, then in a small table |
| `bk_apl` | the shared slots, from the entries of that table, and the final maps' entries; it clears the marks |

How the kernels were fitted to a GPU, with no GPU here to time them:

- **Bit-exact.** `tools/clbank.cpp` runs the host bank and the device bank
  on the same input and compares cost, every coded bit's p (its st before the
  bank pass recorded p), the code and the decoded bytes. They were identical on Intel's CPU runtime at
  W = 1, 7, 64, 128 and 256, on PoCL at W = 1, 8 and 16, and under
  oclgrind at W = 16 (race checker) and 32 (memory checker). After the
  register work: Intel at W = 16, 32, 64 and 128, PoCL at 128, and
  oclgrind's race checker at W = 64 on input with matches (it finds the
  race that a first version of the change had). The previous kernels: Intel
  at W = 16, 32, 64 and 128 and with a race of the widths, PoCL at 32 and
  128, oclgrind's memory checker at 32 and race checker at 64, and a 3.9 MB
  segment of enwik8 (963 lanes), coded by the host and decoded at W = 32.
  The previous ones: Intel at W = 16, 32, 64 and 128, and decodes with the
  race and with the updates launched in parts (`GSTT2_CL_SPLIT=1`). The
  present ones: the same, plus networks of byte weights at W = 32, 64 and
  128, and four archives decoded by the device on Intel (book1, wcc386 and
  the first segment of enwik8 with byte weights, and one whose weights do
  not fit a byte). For the new updates: those cases, the second part of
  the sums forced by a first part of 4 to 256 entries, no merging, a file
  of zeros, and decodes of book1, wcc386, f05_200.bmp and enwik8's first
  segment. oclgrind's race checker reports two things there that are meant:
  the work-items of a group that meet at a place write their numbers to it
  and any of them will do, and `bk_apl` clears an entry that another item
  has read before a local barrier. For the range coder: the 15 cases of
  the matrix, the first segment of enwik8 (963 lanes) coded by the host and
  decoded by the device, the reverse with 256 lanes, and an archive with a
  network. A carry out of 64 bits does not occur in files, so the kernel's
  lines of the coder also ran as C++ on 12,000 constructed streams (594
  carries, runs of 0xFF up to 592 bytes) against `ac.inc` and `rc.inc`.
  The code that only NVIDIA builds have (inline PTX) ran in the simulator
  below on whole captured epochs at W = 32, 64 and 128, with the same
  buffers as a result. PoCL 5.0's
  default work-group method crashes in `bk_code` from W = 32 up, and its
  loop methods (the default, `loops`) give other codes than the host's at
  W = 8 and 16, with these kernels and with those before GST5. With
  `POCL_WORK_GROUP_METHOD=cbs`, W = 8 to 128 are identical. A CPU
  device does not run the bank unless `GSTT2_CL_W` is set. The cases covered: with and without a network,
  h/e = 32/16, 64/32 and 96/48, up to 27 contexts, records, B = 2, 4, 8
  and 16, and 32 to 1000 lanes.
- **AMD's compiler for GCN 1** (AMD-APP 1214.3, an HD 7950). The kernels
  were built with that compiler for Tahiti and its machine code run in an
  emulator of the card (waves of 64 work-items, local memory by group,
  barriers), not on the card. Two things went wrong there, both only
  outside NVIDIA's path:
  - A barrier in an `if` on a value that a block before it also tests is
    copied into that block. At W = 128 a group is two waves, and in
    `bk_code` the wave with work-item 0 passed 19 barriers where the other
    passed 16: codes differed from the host's and atomics went to addresses
    outside every buffer. `HALF_DONE` is one barrier now.
  - An argument structure that is indexed by a variable, or that stands
    beside a private array, is copied to private memory, and the size the
    compiler declares leaves it out (`net_quant`: 224 bytes declared, 720
    used). `net_*` and `cs_rows` read theirs with constant indices (`SPI`,
    `SO`, `SH`), `net_mask` has no private array.

  Then the encodes with and without the search, the joint search's costs,
  the network's training and coding, and decoding ran without either, the
  bank's archives the same as the host's.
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
- **Measured on an RTX 3090** (82 SMs, driver 581.57), decoding, with the
  kernels two versions back (two launches, W = 128 unless noted; µs a
  launch):

  | file | lanes, contexts | `bk_code` | `bk_upd` | MB/s |
  |---|---|---|---|---|
  | book1 | 256, 11 | 132.9 | 47.9 | 8.2 |
  | book1, W = 64 | | 146.7 | 47.4 | 7.7 |
  | book1, no register cap | | 133.5 | 48.0 | 8.1 |
  | wcc386 | 256, 19 | 162.2 | 120.0 | 4.7 |
  | wcc386, W = 64 | | 168.3 | 120.5 | 4.6 |
  | wcc386, no register cap | | 152.3 | 120.7 | 4.8 |
  | enwik8 | 550–1018, 12–13 | 340.7 | 254.0 | 10.3 |

  An epoch of enwik8 codes about 6.2 KB, so 20 MB/s leaves 310 µs for all
  of its launches (about 5 s of 16,036 epochs). The register cap made no clear difference at 256 lanes.
  The clocks of `GSTT2_CL_PROF=1` put about 30% of `bk_code` on the
  network: with its products the phase of the slot loads takes about 2.7
  times as long as without it and the second layer 1.6 times. Each is a
  quarter of the time.
- **The previous kernels**, simulated first, then measured on the 3090 at
  15.8 MB/s on enwik8 (6.33 s of device time; µs a launch, over all
  epochs): `bk_code` 261.5 at W = 64 (14,458 launches, of which about 1,700
  are the short epochs at a segment's start; about 285 on full epochs),
  243.8 at W = 128 (1,514), `bk_upd` 74.9, `bk_apl` 47.9. Their changes:
  - *Memory traffic of the updates.* On a segment of enwik8, 42% of the slot
    records are their slot's only one in the epoch. `bk_code` marks the
    slots in 2^20 pairs of bits, which stay in the L2 cache, and only
    records that met another go through the accumulators. In a model of a
    6 MB L2 the DRAM lines an epoch moves drop from 2.15 to 0.74 million,
    those of the updates from 1.36 to 0.38 million.
  - *Loads.* clang's PTX had split every 16-byte load into four, and a load
    costs an SM's load/store units the same whatever its width. Inline PTX
    loads 16 bytes at once: the network's matrices take 48 loads a warp and
    byte instead of 192, and all of L1's traffic is about half.
  - *Instructions.* The first layer's products use `dp2a` too, on weights
    split into bytes, and the matches and the network's multipliers need
    fewer operations. With 64 items a lane, a lane takes 5,800 warp
    instructions a byte (7,100 before these two changes).
  - *Local memory*: 5.2 KB a lane instead of 8.3.
- **The previous kernels**, measured on the 3090 at 15.3 MB/s on enwik8
  (6.52 s decoding; an archive made with the gate fix, so that all 29
  segments run a network; µs a launch): `bk_code` 295.6 at W = 64 on full
  epochs (12,393 launches), 308.1 at W = 128 (1,274), 295.9 at W = 32
  (513), 87.0 on the short epochs; `bk_upd` 77.7, `bk_apl` 53.5. A full
  epoch takes about 427 µs, so 20 MB/s needs about 1.5 s less. The race,
  µs a full epoch with its updates at W = 128, 64 and 32:

  | lanes | W = 128 | 64 | 32 | W = 32's cap |
  |---|---|---|---|---|
  | 1,018 | 597 | 506 | 469 | 152 |
  | 812 | 478 | 342 | 421 | 200 |
  | 548 | 338 | 275 | 340 | none |
  | 256 (KP = 48) | 202 | 238 | 297 | none |

  *Lanes run in waves.* `GSTT2_CL_PROF=1` counts 26,200 clocks a byte of a
  lane at W = 128 and 39,300 (548 lanes) to 46,900 (812) at W = 64. With
  the 1,850 MHz that both imply, 17.5 µs a launch, and the measured
  updates, these numbers give the race's lines if an SM holds 4 lanes at
  W = 128 and 10 at W = 64, and the rest run as another wave:

  | lanes | W = 128, model | measured | W = 64, model | measured |
  |---|---|---|---|---|
  | 548 | 332 | 338 | 274 | 275 |
  | 812 | 480 | 478 | 344 | 342 |
  | 1,018 | 620 | 597 | 493 | 506 |

  and 294 µs for `bk_code` at W = 64 over all segments (295 measured). A
  lane at W = 64 takes about 22,100 clocks a byte plus 2,500 for each lane
  of its SM: most of it is latency, so a wave of 2 lanes an SM takes
  nearly as long as one of 10. 82 SMs hold 820 lanes at once, and 20 of
  enwik8's 29 segments have 840 to 1,018. The kernel's machine code is
  about as long as the simulator's static count (2,920 instructions at
  W = 64), so an SM issues about one instruction a clock. The races of an
  encoding, without a network, were not used for the model and agree: at
  W = 64 the lines for 351, 481 and 703 lanes (one wave) put 963 lanes at
  264 µs of `bk_code` in two waves and 192 in one; it took 279.

  With the updates launched in parts
  (`GSTT2_CL_SPLIT=1`, 7.37 s): `bk_upd`'s slots 57.6 µs, its final maps
  27.7; `bk_apl`'s slots 40.6, its maps 1–2 15.5; each other part about
  5 µs, mostly the launch's own cost. The slots' random lines are most of
  the updates. Their changes:
  - *The race* (below) times full epochs. The previous one began on the
    short epochs at a segment's start, so each width ran on a different
    epoch length. It kept W = 64 (about 285 µs a full epoch) on segments
    of 550 to 1,018 lanes, while W = 128 took about 245 on the segments of
    963 and 843 lanes where the race picked it.
  - *W = 32's register cap* depends on the lanes: the most registers that
    still let every lane run at once (82 SMs × 11 lanes at 900 lanes:
    184), at least 128.
  - *The network's output products* use `dp2a` on weights split into
    bytes, as the first layer does: 156 fewer instructions a byte on the
    critical path at each width (W = 128: 2,789 instead of 2,945).
  - *Launch labels*: `-v` times the short epochs apart (`bk_code, ramp`).
    `GSTT2_CL_SPLIT=1` launches each part of `bk_upd` and `bk_apl` on its
    own on full epochs, so that `-v` times the parts.
- **Measured on the 3090 at 20.0 MB/s** (enwik8, the kernels below, with
  the register cap put in the PTX): `bk_code` 3.39 s, `bk_upd` 0.95,
  `bk_apl` 0.47, `bk_zero` and `bk_init` 0.03; the rest of the 4.99 s is
  the gaps between launches. A full epoch with its updates, in µs, by the
  lanes an SM (the race's times, decoding):

  | lanes an SM | W = 64 at the cap for one wave | W = 64 at 128 | W = 32 |
  |---|---|---|---|
  | 7 (548 lanes) | | 233 | 286 |
  | 9 (703) | 318 (96 registers) | 348 | 306 (168) |
  | 10 (812) | 338 (96) | 364 | 322 (168) |
  | 11 (891) | 394 (80) | 374 | 332 (168) |
  | 12 (909) | 408 (80) | 378 | 340 (168) |
  | 13 (1,006) | 447 (72) | 386 | 499 (152: two waves) |

  W = 64 in one wave lost to W = 32 everywhere: its spills (96 to 188 B,
  in the driver's log) cost more than the wave. At 13 an SM the cap of
  152 was wrong: a warp's registers come from one of an SM's four parts,
  so 13 lanes of 32 need 128. In an encoding, W = 32 at 128 registers took
  318 µs there against 351 at W = 64. The clocks of `GSTT2_CL_PROF=1`
  at W = 32 rise by about 2,000 a byte for each lane of the SM from about
  27,000 (45,000 at 9 lanes, 54,000 at 13): about half of a lane's time
  at 12 an SM is still latency. The updates take 96 µs a full epoch
  (`GSTT2_CL_SPLIT=1`: `bk_upd`'s slots 53, final maps 12; `bk_apl`'s slots
  23, maps 1–2 18), and the launches about 20 µs of gaps.
- **Measured on the 3090 at 20.7 MB/s** (kernel source `e93856b6`): the
  race of W = 32 at the cap for all lanes, W = 32 at 128 and W = 64 at 128
  (µs a full epoch with its updates, decoding):

  | lanes an SM | W = 32 at the cap | W = 32 at 128 | W = 64 at 128 |
  |---|---|---|---|
  | 7 (548 lanes) | 279 (none) | | 229 |
  | 9 (703) | 300 (168) | 309 | 351 |
  | 10 (812) | 311 (168) | 322 | 367 |
  | 11 (891) | 329 (168) | 337 | 377 |
  | 12 (909) | 331 (168) | 341 | 380 |
  | 13 (1,006) | | 363 | 383 |

  `bk_code` 3.23 s (W = 32 at 168: 11,800 launches of 220 µs), `bk_upd`
  0.94, `bk_apl` 0.47. Without `-K` the segments' setup took 0.30 s, with
  it 0.09; writing the output 0.23 s, the checksums' rest 0.003 s. At
  W = 32 the race's times fit 186 + 0.159 µs a lane at 168 registers and
  177 + 0.183 at 128: 1,312 lanes (16 an SM, all at once at 128) would
  take 417 µs an epoch, 25.2 MB/s, against 22.2 at 1,006.

  The PTX that the driver wrote (`-K`) for W = 32 has `.reqntid 32`;
  ptxas 12.9 makes 167 registers of it with `.maxnreg 168`, 128 with 128,
  both without spills (3,696 instructions), and 128 with 4 B of spills
  without a cap. W = 64 at 128: 2,808 instructions, no spills. `bk_apl`
  takes 64 registers, `bk_upd` 40. `gstt2 l -v`'s two queues ran one after
  the other on the 3090 (98% of the two times), in part on Intel's CPU
  runtime (77%): two segments at once would not overlap there.
- **This version**, not measured on a GPU:
  - *The output* is written while the segments decode: the checksums'
    thread appends each file's finished part to it (the 0.23 s above). A
    failed decoding (a wrong checksum, a corrupt archive, a file that
    cannot be written) removes the files it wrote.
  - *Up to 2,048 lanes* in a segment (1,024 before). The encoder still
    takes lanes of 4 KB (now with `-l 0`), so the default `-S` of 4 MiB gives at most 1,024;
    `-S 5373952` gives 1,312, 16 an SM on a 3090's 82 SMs. On the first
    5,373,952 bytes of enwik8, bank only (`-a bank -m 0`): one segment of
    1,312 lanes 1,190,865 B, the default two (970 and 341 lanes)
    1,212,659 B. Lanes of 3 KB instead (`-c 3008`, 1,312 lanes in 3.9 MB)
    cost 0.68% on the first segment.
- **The version measured at 20.7 MB/s changed** (against the 20.0):
  - *The race* (below): W = 32 at the cap that fits all lanes (168 for up
    to 12 an SM, 128 for 13 to 16) and at 128, then W = 64 at 128; for 5 to
    8 lanes an SM W = 64 at 128 against W = 32; W = 32 runs before the race
    (the first 8 MB ran W = 64 at 80: 302 µs a launch, against 223 at
    W = 32). At 13 an SM: 363 µs instead of 499.
  - *The register cap* is always put in the PTX, so the registers do not
    depend on what the driver's cache kept.
  - *Load ahead*: at the end of a byte's first half the next byte's
    indirect entries and the bytes before the match candidates load
    together; they waited one after the other.
  - *The checksums* (FNV-1a, 0.08 s for 100 MB on the host) run in a thread
    while the segments decode. `-v` prints the host's own part of a
    decoding: the segments' setup, with their kernels' builds, and the
    checksums' and the output's rest.
- **What the kernels measured at 20.0 MB/s changed** (against the 15.3):
  - *One wave.* At W = 64 the register cap followed from the lanes an SM has
    to hold: 96 for 9 or 10, 80 for 11 or 12, 72 for more. ptxas 12.9 gets
    there on clang's PTX with 12, 52 and 84 B of loads from spills in the
    code. Driver 581.57 did not keep the caps (128 registers at 128, 96, 80
    and 72), until the cap went into the PTX; then W = 64 in one wave lost
    to W = 32 (above).
  - *Bytes.* When the weights of the network's products fit a byte, they are
    stored by bytes and multiplied with `dp4a`, 4 products an instruction
    instead of 2, with half the loads. A trained network's weights are far
    smaller than a byte allows (on enwik8's first segment at most 92,
    book1 26, wcc386 58), since the size penalty keeps them small. Only the
    gate has had one or two beyond it (277 on 1 MB of enwik8), so the high
    bytes of its row are apart, and used if there are any. `-v` says "by
    bytes" for such a kernel; with any other weight beyond a byte the
    kernel stays as it was.
  - *Unsigned offsets* for the work-items' loops: their remainder by W is
    an and (a signed one takes 5 instructions).

  - *The shared slots' sums* had a line of their own for every slot of the
    tables, up to 1 GiB at random places. They have a table of 2^16 or so
    entries of 40 B now, by the slot's hash (a second part with room for
    every record takes what finds no place in 32 tries), and `bk_apl` goes
    through that table instead of all records. It also saves the memory:
    the device needs the slot tables once, not twice.
  - *Merging.* The records of a text crowd: in an epoch of enwik8 (963
    lanes, 12 contexts, 184,896 records) 124,660 records share 25,278
    slots, the busiest has 2,832, and an entry of a final map gets 4,497
    of 61,632 bits. Each was one or two atomics on the same address. A
    work-group of 128 adds up its own records first: the busiest slot gets
    69 atomics, that entry 61 (`GSTT2_CL_OPT=-DNOMERGE`: without this).
  - *Order.* The records are stored by byte, and `bk_upd` takes the last
    bytes' first, whose slots are still in the cache.

  In a model of a 6 MB L2 (LRU, 128-byte lines) on that epoch, the slots'
  updates move 187,000 lines instead of 258,000 (9.2 MB instead of 13.3).
  What the atomics cost depends on the GPU: `gstt2 l -v` measures it.

  In the simulator, on an epoch of enwik8 at 128 lanes, all warps take a
  byte:

  | W | before | bytes | and unsigned offsets |
  |---|---|---|---|
  | 64 | 5,233 | 4,896 | 4,758 (−9.1%) |
  | 32 | 5,094 | 4,754 | 4,503 (−11.6%) |

  (The simulator used to count a remainder or a quotient by a constant as
  a division, about 22 instructions: the counts above this one are about
  380 too high a byte at W = 64, 150 at W = 32.)
- **The race of the widths.** With fewer work-items a lane takes longer over
  a byte, but an SM holds more lanes: its 65536 registers fit 4 lanes of
  128 items at a cap of 128 (`-cl-nv-maxrregcount`), more with fewer items
  or registers. What is best depends on the lanes an SM has to hold and on
  the GPU. What a lane codes to does not depend on it, so once a run has
  coded 8 MB, gstt2 times the likely ways on the next long segment's own
  full epochs (two heats of 8 epochs each, from the first full epoch) and
  keeps the fastest for segments of the same shape with as many lanes an
  SM. On NVIDIA these are W = 128 and 64 for up to 4 lanes an SM, W = 64
  at 128 and W = 32 for up to 8, W = 32 at caps of 168 and 128 for up to
  12, and for more W = 32 at 128 alone; elsewhere the three widths. The
  first is what runs before a race; on the 3090 it won every one, so W = 64
  from 9 lanes an SM, which lost by 1 to 20%, was taken out. Only runs over
  whole lanes hold a race, not the context search's samples (*A failure
  part-way*, below). `-v` prints the times. `GSTT2_CL_W` sets a
  width and turns the race off (`GSTT2_CL_W=16x2`: two lanes of 16).
- **Two lanes a warp** (`W=16x2`, LG = 2 in the kernel). The PTX of
  W = 32 from the 3090's cache shows how much of a byte runs on a lane's
  work-item 0 alone or on 16 of its 32: the byte's fields and the matches
  (about 870 instructions a byte), the coder's bits (about 200 a half
  byte), the second layer and the final maps of the 15 nodes, the matches'
  inputs and updates. A warp issues those for one lane at W = 32; with two
  lanes of 16 work-items it issues them once for both. The wide stages
  (the slots of 14 contexts' quarters, the products, the gradients, the
  network) take twice the steps a lane, so for them it is the same. An SM
  holds 16 lanes in 8 warps, so the kernel has no register cap and holds
  its work-items' constants (`HOLD`) instead of computing them again each
  half byte. Each lane has its own local memory; the group's barriers are
  the same for both. A lane that ends before the other (the last lane, or
  one past it when the lanes are odd) runs on with it and writes nothing
  that counts: no records, marks, sums or bytes. In the warp simulator
  (below) on a captured decoding epoch of book1 (64 lanes, 12 contexts,
  a network of 64/32 by 16-bit weights) a lane's byte takes 3,492 warp
  instructions instead of 4,905 at W = 32 (−29%; HOLD alone, at W = 32:
  4,502), its global memory 240 warp instructions instead of 300 (805
  clocks of the load/store units: 707), its local memory 415 instead of
  467; the buffers after the launch are the device's. A lane's own work
  takes longer, the wide stages twice the steps, and an SM has half the
  warps to hide memory's latency with. On the 3090 (184 registers) it lost
  every race of an enwik8 run, by 7 to 22% of a full epoch with its
  updates against W = 32 (464 µs against 416 for 1,085 lanes, 397 against
  325 for 753, 295 against 249 for 481, where W = 64 took 213): fewer instructions in all, a longer
  chain a lane, and the chain is what a byte waits for. So it no longer
  races; `GSTT2_CL_W=16x2` runs it. Checked against the host on Intel's CPU runtime (odd
  lanes, a short last lane, records, networks, KP up to 80, B = 4 and 16:
  costs, codes and decoding the same) and with oclgrind's memory checker
  (33 lanes, the last ending part-way).
- **`bk_apl` by lists: slower, undone.** `bk_upd` listed each place of
  the sums it took and each entry of the final maps 1-2 it was the first
  to add to, so that `bk_apl` would not scan the sums' table and every bit
  of the epoch (about 390,000 work-items an epoch at 1,312 lanes, for some
  25,000 places and as many entries). On the 3090 `bk_upd` went from 71.7
  to 100.8 µs a launch and `bk_apl` from 36.1 to 54.9 (enwik8 at
  `-S 5373952`: 4.46 s of decoding became 5.06): each listing is an atomic
  count on one word, some 50,000 an epoch, and the 3090 does 1.6 G atomics
  a second at one place (about 30 µs), and a listed entry is one more load
  that waits for another.
- **Registers.** A work-item's constants (its contexts, products and their
  addresses) are computed again each half byte instead of held through the
  epoch (`GSTT2_CL_OPT=-DHOLD` holds them; no faster on the 3090). ptxas
  12.9 gives the kernels 130 to 240 registers on clang's PTX without a cap.
  NVIDIA's own compiler took 80 for the previous version under a cap of 128,
  with 24 B of spills.
- **The register cap.** NVIDIA's compiler gets `-cl-nv-maxrregcount`, and
  driver 581.57 ignores it. So gstt2 takes the program's binary, which on
  NVIDIA is PTX, adds the directive `.maxnreg` to `bk_code` and builds
  that; the 3090 kept it (96, 80 and 72 registers at W = 64, 128 at
  W = 128). If the binary is not PTX or does not build, the option is
  tried once more without its `=`, and otherwise the first build stays. `-v` and `gstt2 l -v` print which of these happened and
  the registers. The race leaves out a cap that gives a kernel with the same
  registers as another, and `-v` labels the launches with the registers
  (`bk_code W=64/80`; `W=64/<=80` with the cap if the log
  does not give them).
- **Where the time goes.** With `GSTT2_CL_PROF=1`, an NVIDIA build reads
  the SM clock in work-item 0 at each barrier. At the end of a run it
  prints the clocks a lane spends on a byte in each phase: the byte's
  fields and matches, the slot loads, the node inputs, the first layer,
  the second layer with the final maps, the network's output and its part
  of the nodes, the coder's bits, the maps' counts with the first layer's
  gradients, and the other updates (until kernel source `d6f4c1e6` the
  second layer, the network and the updates were three phases). It prints the launches' average times by eighths of the lanes'
  bytes, and for the last full epoch of each eighth how long its lanes took
  (from their start to their end, by the GPU's timer), how many an SM ran
  at once, and the clock (an epoch that the lanes' end cuts short does not
  count: lanes of 4,097 to 4,100 bytes have 1 to 4 bytes in their last
  one). On the 3090 `bk_code` takes about as long all through a segment,
  some 4% more at its end. With `-v` the table of launches gives how their times spread:
  the time half of them took at most, 90% and 99% of them, and the longest.
- `-b 16` halves the epochs. It costs 0.37% on book1 and 0.9% on wcc386
  and f05_200.bmp (bank alone).
- **The atomics, timed** (kernel source `d6f4c1e6`, enwik8 at `-S 5373952`,
  W = 32). `GSTT2_CL_OPT` leaves out a kind of `bk_code`'s atomics, and
  then decodes wrongly (`GSTT2_CL_TIMING=1` keeps the host from decoding
  it again): `-DXM` the maps' counts, `-DXK` the second marks, `-DXG` the
  first layer's gradients, `-DXC` the rows' uses and the second layer's
  gradients, `-DXA` all four. µs a launch of `bk_code` at 128 and 168
  registers, then MB/s:

  | | all | XM | XC | XG | XA |
  |---|---|---|---|---|---|
  | `bk_code` at 128 | 267.9 | 271.1 | 297.3 | 214.3 | 197.7 |
  | `bk_code` at 168 | 217.8 | 220.2 | 233.3 | 180.6 | 155.6 |
  | MB/s | 22.2 | 24.9 | 24.6 | 31.0 | 26.6 |

  Each variant decodes other bytes (XC is slower), and the update
  kernels' times depend on them (`bk_upd` 34 to 96 µs against 72.7), so
  only the large changes count: the first layer's gradients cost about a
  fifth of `bk_code`, the maps' counts nothing. Those are 64-bit atomic
  adds that the PTX issues as `atom.global.add.u64` with the result
  unused: 16 pairs × 4 sets for each of a byte's 8 bits, some 4.4 million
  an epoch at 1,312 lanes, which at the 3090's rate for them (90.8 G/s in
  `gstt2 l -v`) is about 50 µs. A set's root row gets one from every lane
  on every byte.
- **Fewer of the first layer's updates** (`-G t,n`, 5,2; a format change:
  earlier archives have t = 0 and decode as before). Of the bits a set
  predicted with an error under 2^(t-9), here 1/16, the first layer learns
  from 1 in 2^n, with 2^n times the step. Which ones is a hash of the
  byte's position (t × lanes + lane + 1) and the bit, so the host and the
  device agree. Bank alone, in bytes, and the share of the updates left
  out:

  | `-G` | enwik8's first 5.37 MB (1,312 lanes) | book1 | wcc386 |
  |---|---|---|---|
  | 0 | 1,182,604 | 196,988 | 220,683 |
  | 5,2 | 1,182,475 (53%) | 197,017 (50%) | 220,678 (33%) |
  | 6,2 | 1,182,796 (58%) | | |
  | 7,2 | 1,182,880 (62%) | 197,387 (60%) | 220,866 (50%) |
  | 6,3 | 1,182,972 (67%) | 197,346 (64%) | 220,825 (47%) |
  | 3,0 | 1,184,799 (56%) | 197,208 (51%) | 220,643 (26%) |
  | 4,0 | 1,186,393 (62%) | 196,992 (57%) | 220,638 (32%) |
  | 5,0 | 1,189,113 (67%) | 196,872 (62%) | 220,711 (39%) |

  Leaving the bits out (n = 0) costs enwik8 0.2 to 0.6%: their steps are
  small but all point the same way. The well predicted bits are also the
  ones that every lane shares, the first of a byte above all, so the hot
  rows lose most. Checked on Intel's CPU runtime: decoding the same,
  encoding the host's bytes (wcc386, a bitmap with records).

  On the 3090 (kernel source `a6f540c0`, enwik8 at `-S 5373952`, now
  20,865,678 bytes): 22.7 MB/s against 22.2 for the same binary on the
  archive without it (`bk_code` 255.1 µs a launch at 128 registers
  against 266.4, 215.5 at 167 against 220.1; `bk_upd` and `bk_apl` the
  same). A second run of the same decoding: 23.0 MB/s, 249.6 and 214.3
  µs, so about 2% is noise. The `-DXG` run's fifth was mostly its
  wrong bytes. With nine phases, `GSTT2_CL_PROF` (16 lanes an SM, clocks
  a byte, before and after) shows the updates as long as before (10,278
  and 11,124) and the second layer shorter (10,909 and 8,681): the
  atomics cost the phases that wait for memory, not their own.
- **Instructions.** In the PTX of `GSTT2_CL_PROF`'s kernel the phases of
  a half byte have about 3,000 instructions (the counts and gradients
  659, without a load from global memory; the inputs 657, the slots 436,
  the first layer 421), and the byte's start 863: 16 lanes on an SM's
  four schedulers keep them busy about half the time. The gradients'
  loop computed its row's node, error, sampling and place in every
  work-item and step (65 instructions a step); the half's rows now get
  them once, in local memory (34 on clang's PTX). On the 3090 that
  phase went from 7,194 clocks a byte to 5,623, all of `bk_code` from
  48,720 to 46,947 (12 lanes an SM); launches of 167 registers 214.3 µs
  to 207.3-212.5.
- **Shared memory.** The rows took 128 more bytes of local memory, and
  that cost more than they saved: NVIDIA's compiler gives a work-group 1
  KB of shared memory besides its own and an SM has 100 KB, so 16
  work-groups an SM fit only at 5,376 bytes or less; `bk_code` went from
  5,304 to 5,432, the segments of 16 lanes an SM ran 15 at once and the
  16th after them, and their launches took 380 µs instead of 255. The
  rows now share the first layer's sums' memory, dead from the second
  layer to the next half's first. The log names each `bk_code`'s local
  bytes. After it (5,304 bytes): 23.3 and 23.4 MB/s, launches of 128
  registers 245 µs, of 168 210 and 208.
- **Tables or arithmetic.** Stretch, squash, sigmoid and tanh all come from
  tables. What else was tried (bank alone unless noted; the host's mixer
  loop timed in one process, the variants in turn):
  - *Squash from 33 values and a line between them*, for the first layer's
    errors: up to 195/65536 off, so another format. The size is the same
    (book1 197,852 against 197,923 bytes, wcc386 221,265 against 221,286),
    the loop 5 to 15% slower: 4 or 5 values a bit do not fill a vector.
    With the right values at no cost it would gain 0 to 4%, and it is 11 to
    16% of a bank-only run. An exact squash from arithmetic takes 32 cubics.
  - *Stretch* is not computed for a bit on the host: a map entry's is kept
    beside it and changes once an epoch.
  - *The network's sigmoid* is exact as 8 parabolas in 16-bit arithmetic,
    and tanh(x) is its table at 2x, less 128. With AVX2 that took as long as
    reading the tables. The 64-bit sums before them were not vectorized for
    AVX2; now they are: a step of the network takes about a fifth less, a
    segment with a network decodes in 6 to 7% less time.
  - *On the 3090* the tables also win (enwik8, 21,221,219 bytes, each
    decoded twice, in turn; `bk_code` against the unchanged kernel of the
    same round):

    | | W = 32, µs a launch | | W = 128 | MB/s |
    |---|---|---|---|---|
    | unchanged | 232.2, 235.7 | | | 30.6, 30.4 |
    | the first layer squashed late | 230.8, 233.4 | -0.6%, -1.0% | -4.6%, -5.5% | 30.9, 30.6 |
    | half of squash's table | 242.3, 245.5 | +4.3%, +4.2% | +6.2%, +4.9% | 29.9, 29.5 |
    | a node's row computed | 238.1, 240.1 | +2.5%, +1.9% | +4.0%, +3.3% | 30.2, 30.0 |
    | the tables in constant memory | 248.1, 250.3 | +6.8%, +6.2% | +0.7%, -0.9% | 29.4, 29.2 |
    | all four | 241.2, 242.9 | +3.9%, +3.1% | +1.3%, -0.5% | 29.9, 29.8 |

    Evidently 30 KB of tables do not crowd the L1 cache, and arithmetic in
    their place costs more than the reads. The first is now the only way:
    the first layer's outputs are squashed when the half's bits are known,
    the 16 values that learn instead of all nodes' 75. It also takes 224
    bytes less local memory (4,696 at W = 32). The others are removed. The
    40 steps are bytes in all of these (4 KB, 8 before).
- **Prefetches** (timing experiments, since removed): sending the second
  half's slot lines to L2 when the first half's bits were known (while its
  updates go out), or the final maps' rows at the start of each half,
  changed nothing measurable (22.0 and 22.1 MB/s without, 22.1 and 21.9
  with the first, 21.7 and 21.6 with the second, 21.5 and 21.4 with
  both).
- **Lanes an SM.** A full epoch of 82·L lanes takes about 133 + 15.7·L µs
  on the 3090 (`bk_code` 108 + 9.5·L, `bk_upd` 18 + 4·L, `bk_apl` 7 +
  2.2·L, from enwik8's segments of 10 to 16 lanes an SM), so a segment
  decodes at about 22.6 MB/s with 10 lanes an SM, 24.5 with 12 and 27.3
  with 16. Lanes of 4 KB give a segment of 3.5 MB 854 lanes (10.4 an
  SM). `-l 1312` gives it 1312 lanes of 2.7 KB: 785,942 bytes instead of
  779,122 (+0.88%, enwik8's first 3.5 MB, bank only). All of enwik8 at
  `-S 5373952 -l 1312` (with the networks): 20,953,788 bytes instead of
  20,865,678 (+0.42%), decoded at 25.3 MB/s instead of 23.4: 23 of the
  24 segments have 1312 lanes, and their launches take 265 µs
  (`bk_code`), 82 (`bk_upd`) and 43 (`bk_apl`), 26.9 MB/s at full
  epochs.
- **Longer epochs.** `-b 16` would spread the updates' fixed part over
  twice the bytes (about 5% by the model above), but costs 0.96% (the
  same 3.5 MB at 1312 lanes: 793,460 bytes).
- **Two segments at once.** Their kernels on two queues could fill each
  other's gaps, but NVIDIA's runtime (581.57) runs kernels of two queues
  one after the other: `gstt2 l -v`'s test of it gives 98-101% of the
  two times on the 3090 (Intel's CPU runtime: 72-84%).
- **Fewer contexts.** A context is 4 parts of a slot, one a work-item:
  up to 8 take one pass of a lane's 32 work-items, more take two (the
  kernel is built for 14 at KP=32). For 8 or fewer the kernel is built
  for 8: on clang's PTX 11% fewer instructions in `bk_code`'s loop, no
  spills at 128 registers (92 bytes before) and 4,912 bytes of local
  memory. `bk_upd`'s and `bk_apl`'s slot records are as many as the
  contexts. What `-C` costs (enwik8's first 3.5 MB, 1312 lanes, bank
  only; the search picks 11 to 13 there): 10 contexts +0.71%, 8 +1.86%,
  6 +4.52%. At the cap the search's round tries its two best additions
  each in place of the context that costs least: 8 contexts +1.55%
  (798,139 bytes; more rounds found nothing more).
  On the 3090, all of enwik8 at `-S 5373952 -l 1312 -C 8` (before the
  swaps): 21,231,041 bytes (+1.32% against no cap, +1.75% against
  neither option), decoded at 30.9 MB/s (25.3 without the cap). Its
  launches take 228 µs (`bk_code`), 57 (`bk_upd`) and 34 (`bk_apl`)
  against 265, 82 and 43: 32.9 MB/s at full epochs. The profile: 49.5K
  clocks a byte of a lane instead of 56.6K, the inputs 9.1K instead of
  13.2K, the slots 7.7K instead of 9.7K.
- **Safety net.**
  - Encoding: the host codes the first 64 bytes of every lane and compares
    them with the device's streams. If they differ, gstt2 warns and the host
    codes the segment.
  - Decoding: if a file's checksum fails after the device decoded it, the
    host decodes the archive again.
  - `-k` always verifies on the host.
- **Fallback.** The device is used only with at least 32 lanes, enough
  memory, and an encoder output that fits. Otherwise the host runs the bank.

### The context search on a GPU (`bank_cl.inc`, PART 4)

A segment's search costs about 130 candidate configurations on its sample
(the first quarter of every lane), in 15 to 20 calls of `BankCosts`. Each
used to be a full bank run (`DevCost`: `bk_code` in mode 0). On a GPU the
calls now go to `BankCl::SrchCosts`, which gives the same costs to the bit:

- **The contexts' streams, once a segment.** What a context gives the
  mixer (its map's and run's stretched pair, its class) depends on the data
  alone, never on the other contexts, and neither do the matches. So
  `bk_code`, built with `STREAMS`, writes them for the pool's contexts that
  the candidates use, in runs of up to 32 contexts over the sample:
  int `STR[bit][66]` (a column a pool context, column 64 matches 0 and 1,
  column 65 the bias and match 2),
  `SCF[context][half-byte]` the four classes. That is 2.2 GB for enwik8's
  segments of 1,312 lanes.
- **The bits by weight row, once a segment.** An epoch's bits are sorted
  by the row each uses in sets 0, 1, 3 and 4 (the partial byte, the last
  byte and the one before, the record's byte), and in set 2 by the row of
  each key (contexts 2 to 6, whose classes make the row): `cs_key`
  (rows, counts), `cs_scan` (an epoch a work-group: offsets, tasks of up to
  2,048 bits of one row), `cs_scat`. Up to 24 groupings are kept, the
  oldest key's slot reused.
- **Up to 64 candidates at once**, an epoch in 4 launches:
  - `cs_rows`, a task a work-group of 256: the task's bits' inputs into
    local memory 32 at a time, each candidate's dot product with the row's
    weights, its output, its error; the row's gradients summed in registers
    (a work-item up to 12 pairs of weights) and the step taken at once when
    the task has all of the row's bits, else by 64-bit atomics;
  - `cs_mid`, a task of set 0 (a partial byte): the second layer, the final
    maps, the cost; the partial byte's second-layer weights and map 0
    stepped there; maps 1 and 2 by atomics, the first bit to add marked;
  - `cs_upd`: the steps of rows of several tasks; `cs_apl`: maps 1 and 2.
- **Exactness.** Every sum is `bk_code`'s integer sum in another order,
  and each step reads all of its epoch's sums, so the weights and maps after
  every epoch are `bk_code`'s. `GSTT2_CL_SRCHCHK=1` costs every candidate
  both ways and prints any difference. On PoCL (book1's first 128 KB at 64
  lanes, `-m 0` and `-m 1`; 300 KB of 52-byte records with record contexts
  at 146 lanes; 512 KB in 3 segments of 93, 88 and 73 lanes; with only 7
  grouping slots) no cost differed and the archives were byte-identical.
- **Fallback.** No 64-bit atomics, a candidate with fewer than 6 or more
  than 32 contexts, settings that differ between the candidates, fewer than
  32 lanes, or too little memory: `DevCost` one candidate at a time. The
  stats line `the search's candidates: N on the device's mixers, M one by
  one` counts them. `GSTT2_CL_SEARCH=0` turns it off; `GSTT2_CL_CMAX` and
  `GSTT2_CL_NG` cap the batch and the groupings.

### Decoding several segments at once (`many_cl.inc`)

`ManyCl` decodes with a work-item per lane, and the lanes of several
segments in one launch. Segments of one shape (contexts, sets, network,
epoch, most lanes) go in a batch together; one with no partner runs alone.

It is the default on GPUs, 4 segments a launch, 8 with a network, but not on
NVIDIA's from compute capability 8.0 on, which decode a segment at a time
with `bk_code` above (a work-group a lane). `GSTT2_CL_SEGS=N` sets the
segments a launch on any device, 0 is `bk_code`. Two chips were measured,
on enwik8 with networks, and each is faster with the other one's decoder:

| | `bk_code` | `bm_code`, 8 segments |
|---|---|---|
| V100 (compute capability 7.0) | 15.0 MB/s | **21.4 MB/s** |
| RTX 3090 (8.6) | **30.8 MB/s** | 19.9 MB/s |

(The 3090's `bk_code` with the format before GST5, whose start takes 256
launches a segment instead of 64. `bm_code` was the default there too for a
while: an epoch of 7 segments took 1,834 µs, `bk_upd` 610 and `bk_apl` 175,
against 228, 55 and 35 for one segment with `bk_code`.)

| kernel | work |
|---|---|
| `bm_code` | a lane's epoch in one work-item, work-groups of 32 (`GSTT2_CL_LW`): fields and hashes, matches, slots, the two layers and the final maps, the network, the decoder, then the records, the counts and the gradients (atomics) |
| `bk_upd`, `bk_apl` | `bank_cl.inc`'s, the segment their second dimension (`-DMANY`): a segment's arrays are at `O_*` in its share of one buffer |

- **Bit-exact.** `tools/clmany.cpp` decodes on the host and the device and
  compares, on PoCL (`POCL_WORK_GROUP_METHOD=cbs`), with and without a
  network, 1 to 3 segments a launch. On the V100 below every decode of the
  three archives gave enwik8, at 1, 2, 4 and 8 segments a launch.
- **Measured on a V100** (SXM2 16 GB, 80 SMs) on enwik8: e8bank
  (`c -K cl -a bank -S 5373952`, 22,667,279 bytes, 24 segments), e8net
  (`c -K cl -S 5373952`, 21,229,887), e8def (`c -K cl`, 21,448,554, 29
  segments). MB/s of the decoding, best of 2:

  | archive | `bk_code` | defaults | `-d -1,0` | other settings |
  |---|---|---|---|---|
  | e8bank | 16.8 | 24.9 | 26.0 | `-DWAGG=0` 24.6, `GSTT2_CL_LW=64` 24.2, 8 segments 23.7 |
  | e8net | 15.0 | 21.4 | 22.1 | 4 segments 19.3 (with WAGG=5 18.7), 8 with WAGG=5 21.6 |
  | e8def | 14.9 | 20.6 | 21.3 | 4 segments 19.7 (with WAGG=5 19.2), 8 with WAGG=5 20.7 |

  `-d -1,0` gives the host (4 threads) the short segment of 571,584 bytes,
  which the device would decode alone.
- **Where the time goes** (e8bank, 4 segments a launch). An epoch:
  `bm_code` 926 µs, `bk_upd` 224, `bk_apl` 127. `GSTT2_CL_MPROF=1`
  (NVIDIA: the clock read by inline PTX at the phases' ends, the lanes'
  sums in local memory, printed by batch) puts 176,600 clocks on a lane's
  byte: its fields 7.3%, nibbles and slots 9.6%, the maps' inputs 15.5%, the
  first layer 8.6%, the second and the final maps 11.4%, the decoder 2.1%,
  the maps' counts 8.1%, the sets' counts and gradients 34.7%, the node's
  2.4%. At 1, 4 and 8 segments a launch the clocks of a byte are 93.0K,
  176.6K and 384.2K, for 1, 2 and 4 warps an SM: an SM decodes about as
  many bytes a clock with one warp as with four, and from 4 segments on a
  batch of twice as many takes twice as long (8: 23.7 MB/s, 6: 24.4, 5:
  24.3).
- **The atomics.** A second atomic at the same address costs a launch of
  4 segments 24.6% (the counts, `-DX2C`) and 30.0% (the gradients,
  `-DX2G`); at scattered rows 1.5% (`-DX2D`) and 37.5% (`-DX2E`). The
  counts pay for the lanes that meet at a row, the 64-bit gradients for
  their number. `-DNOAT=bits` leaves kinds out (a wrong decode;
  `GSTT2_CL_TIMING=1` keeps the host from decoding it again): 1 the sets'
  counts -16%, 2 their gradients -37%, 4 the node's -35%, 8 the maps'
  -11%, on other bytes than the real ones.
- **WAGG** (NVIDIA; 5 by default without a network, off with one): a
  warp's lanes at the byte's node and of one segment, found by ballots on
  its bits, sum their adds over shuffles and one of them adds: 1 the
  counts, 4 the second layer's gradients, 8 the first set's gradients at the
  first `WAGG>>4` bits. A launch of 4 segments takes 926 µs at 5 against
  970 (4: 934; 13: 974; with bit 8 at 2 or 5 bits: 972, 990), one of 1
  segment 680 against 530. With `match.any` in place of the ballots (about
  250 clocks on a V100) all of them were slower. A warp holds lanes of two
  segments where a batch has a segment of fewer lanes than its shape's
  (e8def's 11th, 1,096 lanes): the groups are taken within the segment.
- **Tried, slower or no faster** (e8bank, MB/s against 24.6):
  - the counts of a byte's first nodes in local memory, by work-group
    atomics (22.5) or by each lane (24.0);
  - the squash, stretch and states' tables in local memory (24.0: 4
    segments 4.8% slower, 1 segment 8.5% faster);
  - both of the next node's choices loaded before the bit (24.7);
  - the updates of one batch beside the next batch's `bm_code` on two
    queues: `gstt2 l -v` finds that two queues' kernels do not overlap on
    the V100 (107% of one after the other).

### The network's trainer on a GPU (`net_cl.inc`)

The whole training loop runs on the device, for several segments at once:
the segment (its slot) is a grid dimension of every launch. Each segment
keeps its latent weights, Adam's moments, the weight average and the
quantizer steps in device buffers, beside its bytes and its bank record,
in its own layout (its alphabet and tree set the sizes of E and V). A
training step takes five to seven launches for all the segments; what
differs between them (window, lanes, rate, schedule) goes in as one struct
argument. Nothing is read back but the loss and the weights, at the end of
the epochs that are printed or may stop the training:

| kernel | work |
|---|---|
| `net_quant` | weights onto their grids, with copies of the matrices laid out for the forward and the backward products |
| `net_stats` | the code-length model of each group (once quantizing) |
| `net_fwdbwd` | forward and backward through the window for one step's lanes. A work-group holds LB lanes in LP groups, H × LP items: item r·LP+q computes row r for the lanes of group q (q, q+LP, ...), so a weight is loaded once for LB lanes while an item keeps the registers of LB/LP. Weights are loaded four at a time and the products unrolled (by 8 with LP > 1, by 4 with LB > 1), so many loads are in flight on a GPU |
| `net_fbmma` | on NVIDIA's GPUs of compute capability 8.0 and up: `net_fwdbwd`'s work with its products on the tensor cores (*On the tensor cores*, below) |
| `net_mask` | (with `net_fwdbwd`; `net_fbmma` writes the same bits itself, in its prologue) for each lane, the rows of EP (its steps' symbols, from `SYM`) and of VP (its valid bytes' nodes) that the window added to: `MSK`, a work-item a lane. In `net_fwdbwd` the same bits (local atomics) cost it 30% on a V100, from 168 registers to 186 and 3 work-groups a compute unit to 2 |
| `net_wgrad` | gradients of the embedding, output nodes, biases and G, from per-lane partial sums: one work-item for each of these weights (the matrices' are `net_wgemm`'s). The embedding's and the nodes' partial sums are stored by row, the 64 lanes' copies of a row together (8 KB in a row for h64 e32, where 64 pieces of 128 bytes lay 32 KB apart). Of them only the rows that `MSK` names are read (a lane's window touches its 32 symbols' rows of 257 and its bytes' nodes); the others hold +0, which is what is added for them, so the sums are unchanged: enwik8's 29 segments read 244 MB a launch before. With `net_fwdbwd` each row read is cleared for the next window. `net_fbmma` writes `MSK` itself (no `net_mask`) and takes +0 at a row's first touch in the window instead of loading what `net_wgrad` left, so `net_wgrad` only reads |
| `net_wgemm` | gradients of the matrices: a tiled product over the step's (step, lane) pairs, 32 pairs a pass, a work-group of 16 × 16 for 64 rows × 32 columns (10 tiles a slot for h64 e32; with 80 tiles of 16 × 16 the pairs' loads were most of its 810 µs for 24 slots on a 3090). The tiles sit in local memory as float4 rows with the pairs within them, so a load takes 4 pairs (as `vload4` from a float row it took 4 loads, with 2-way bank conflicts): 13.8 KB a work-group (by 64 pairs within a column: 24.6 KB, so a V100 held 3 a compute unit, enwik8's 290 work-groups ran in two rounds and each pair came in its own load). Each output's sum runs as before: the same archives |
| `net_wgemm` (with `net_fbmma`) | the same on the tensor cores: a slot's jobs by shared operand, each operand loaded once (*On the tensor cores*, below) |
| `net_update` | the rate term, AdamW and the weight average, per weight |
| `net_step` | the step gradients summed per group, and their Adam update |
| `net_eval` | once a slot ends: its data cost at the last weights and at their average (each quantized by `net_quant`), forward through every window over all its lanes at once. The host's pass over the segment did this in Finish: about 1.2 s a segment of 4 MB on the i9-12900KF (28 s of enwik8's 434 s). Book1, wcc386 and a batch of two on Intel's OpenCL and PoCL gave the host's estimates to the byte and the same archives |

- **Batches.** The encoder prepares segments (the search, the bank pass
  and its record) until a batch is full, trains them together, then
  finishes them in order: the evaluation, the coding, `-k`, the archive.
  A batch holds segments that train as long (all fine-tunes, or all from
  scratch) with as many lanes a step. A segment whose class has no start
  yet waits for the next batch if a network of this one may become that
  start (one of 1 MiB or more trained from scratch). By default a batch
  fills the device (32 segments on a 3090: *Lanes a work-group*), and the
  segments left are split evenly (40: two batches of 20); a CPU's device
  takes 16 lanes a compute unit (one segment for 4, four for 16). `-j N`
  sets it. With `-v` one segment's lines come
  as it goes; the others' wait for their turn.
- **Lanes a work-group (LB) and their groups (LP).** One segment's 64
  lanes a step fill a GPU only as one lane a work-group, and then every
  lane reads all the weights through the caches at every step of the
  window: 165 KB a lane and step, and every segment of a batch has its own.
  A batch of 15 cost about 7.5 times one segment on the 3090 (enwik8, M3:
  517 s overall). So a GPU gets 1 lane a work-group while there are fewer
  than two work-groups a compute unit, otherwise 2, 4 or 8, in 2 groups,
  and a batch takes up to 32 segments (as many as one launch's arguments
  take); a CPU has kernels of its own (below). `GSTT2_CL_LB=N` (1 to 16) sets LB,
  `GSTT2_CL_LP=N` the groups (at most 256 work-items: NVIDIA's driver runs
  no more of this kernel, and fewer if it says so for the built kernel),
  `GSTT2_CL_UNR=N` the unrolling (0: fully), `GSTT2_CL_FBREGS=N` (NVIDIA)
  caps `net_fwdbwd`'s registers (`-v` prints them). With 4 in 1, clang's PTX of
  `net_fwdbwd` for sm_86 takes 182 registers (1: 255, 8: 255 and spills).
  A V100, `fwdbwd` a launch with enwik8's 29 segments at once: 4 lanes in
  1 group 2,409 µs, 4 in 2 1,639, 4 in 4 1,958, 8 in 2 1,624, 8 in 4 1,857,
  16 in 4 2,276 (unrolled by 4); 8 in 2 unrolled by 8 1,529, by 2 2,317,
  fully 4,533; with 6 segments (20 MB): 2 in 1 883 µs, 2 in 2 612, 4 in 2
  634. At 8 in 2 `net_fwdbwd` takes 168 registers, so a compute unit holds
  3 of its work-groups (128 work-items); above 170, 2: capped there it
  spills and gains nothing. A lane's sums run in the same order for any LB and LP: those all
  gave the same archive, as did LB 1, 2 and 4 with BV 1 and 4 on Intel's
  OpenCL. `-v` prints the batch's LB and LP.
- **On the tensor cores (`net_fbmma`).** On NVIDIA's GPUs of compute
  capability 8.0 and up (an RTX 3090: 8.6) with 8 lanes a work-group in 2
  groups (as above, once a batch fills the GPU), `net_fbmma` takes
  `net_fwdbwd`'s place: its products as `mma.sync.m16n8k16` in bf16, summed
  in float, a warp's instruction 16 rows × 8 lanes × 16 inputs. The
  work-group is the same, H/16 warps; warp w has rows 16w.. of the products
  of H rows, and those of E rows (O forward, the X matrices backward) are
  split by their inputs over H/E warps, the parts added up where they are
  used. A thread holds the sums of two adjacent rows for two lanes: one word
  of the next product's input in local memory (the weights' tiles have their
  rows in the order 0 2 4 … 14 1 3 … 15 for it), and the elementwise work of
  those four. `net_quant` lays the matrices out as the warps' fragments (QM,
  forward and transposed: 80 KB a segment for h64 e32). Once quantizing they
  are the integers on the grid, exact in bf16 up to 256 (the largest seen in
  tests: 68), and the group's step multiplies the sums forward and the errors
  backward; before, the latent weights in bf16. bf16 has float's exponent,
  so nothing needs a scale: with int8 (m16n8k32, twice the rate) the errors
  would need one per lane and step (a maximum over the rows, one more
  barrier), and the weights before quantizing are not integers. A warp
  takes 40 `mma` a step (bf16's rate is fp16's: on a 3090, by
  `tools/mmabench.cpp`'s peak, one every 31 clocks or so of a
  sub-partition); forward, 2 barriers a step (`net_fwdbwd` 6), backward 2
  (4); see below. Each phase's fragments are loaded as it starts, 80 KB a
  work-group and step from the caches (`net_fwdbwd` loads 160): then
  NVIDIA's compiler gives it 166 registers (clang's PTX for sm_86: 226,
  without spills at 168), and a compute unit holds 3 work-groups (enwik8's
  232 on a 3090 in one round). Kept in registers for the window
  (`GSTT2_CL_MMAREG=1`) they take 232 and spill 224 bytes at 168. So its
  cap is 168 by default, where it is over (`GSTT2_CL_FBREGS=N` sets it, 0:
  none). Its sums are bf16's, so the model is not `net_fwdbwd`'s to the last
  bits, nor worse: through the stand-in below on Intel's OpenCL, book1
  192,853 bytes (`net_fwdbwd` 192,858), wcc386 209,966 (210,267), both
  decoded. enwik8 on a 3090 (driver 581.57): 21,275,584 bytes
  (`net_fwdbwd` 21,274,892), 164.5 s (253.1 s), training 99.7 s (188.3 s),
  565 µs a window (1,623); `GSTT2_CL_MMAREG=1` 637 µs. Its clocks a step
  there (`GSTT2_CL_FBPROF=1`, work-item 0's) were 30,600: the products'
  phases 2,100 to 4,500 each, but 8,000 for the nodes' probabilities and
  5,200 for the partial sums, loads that wait on one another between two
  barriers (a byte, then its node, then V's row; the old partial sums,
  then the new). So what waits on no product is out of the steps: at a
  window's start its symbols, bytes and their bits' nodes go to local
  memory (2.5 KB more, 20 KB a work-group), V's rows are read 4 floats at a
  time, and the old partial sums are loaded a phase (VP, VBP) or a step
  (EP) before they are added to: the last write of each is the same
  work-item's, so it is in place. The same operations in the same order:
  the stand-in's outputs are the earlier ones to the bit (h 32 to 128, 3 to
  64 lanes, two windows), and so should the archives be. Then the steps
  were pipelined, so that only the recurrence waits on barriers: 2 a step
  each way, not 4 and 3. Forward, O of step t-1 reads the same h as z,r of
  step t, so they are one phase, and the nodes of step t-1 go with c,h of
  step t, their partial sums with z,r of step t+1 (the node work-items keep
  V's rows in local memory for them, 9 KB); none of these waits on its
  phase, and their loads overlap the weights'. Backward, the products of O'
  for step t-1 go with C' of step t (its errors are the forward's dy, so
  they wait on no step), and its elementwise work follows dh at the end of
  Z', R', X' of step t (dh is the same work-item's registers); dz, dr and dc
  by the step's parity. To stay at 3 work-groups a compute unit (cc 8.6:
  100 KB of local memory) the forward's arrays and the backward's share a
  union: 24 KB a work-group. Each value's operations are as before and in
  the same order: through the stand-in every buffer of three windows is
  the committed kernel's to the bit (h 32 to 128, e 16 to 64, 3 to 64
  lanes), planted mistakes in the steps' order show up, and book1's archive
  is the same. clang's PTX for sm_86 takes 240 registers without a cap and
  spills 40 bytes at 168, loop invariants (addresses, mostly the
  backward's) reloaded from L1; loaded at the start of the sums' phase,
  the old partial sums made it 92 bytes (h128 e32: 348, h64 e64: 504; now
  68 and 244, where the earlier kernel spilled 0 and 24).
  `GSTT2_CL_FBPROF=1` counts the phases as `z,r,o,sums`, `c,h,p`, `c',o'`
  and `z',r',x',o'`. `GSTT2_CL_MMA=0`
  turns it off; `GSTT2_CL_MMA=2` runs
  the same through local memory on any device, a test (a CPU's with
  `GSTT2_CL_CPUK=0 GSTT2_CL_LB=8 GSTT2_CL_LP=2`): every buffer it writes is
  `net_fwdbwd`'s within bf16's rounding (0.1 to 0.5%, h 32 to 256, e 16 to
  64, 64, 60 or 3 lanes of the 64), and planted errors in the fragments'
  order or in the parts' sums show up 100 times as large. The real one
  assembles for sm_86 (clang, ptxas); on a device whose driver does not
  build it, `net_fwdbwd` runs. `-v` says which, and its registers.
- **The matrices' gradients on the tensor cores (`net_wgemm` with
  `net_fbmma`).** With `net_fbmma`, `net_wgemm` runs on the tensor cores
  too: dW[r][c] = Σ A[k][r]·B[k][c] over the window's (step, lane) pairs k
  as `mma.m16n8k16` in bf16, summed in float. On the 3090 the float kernel
  took 263 µs a window for enwik8's 29 segments (22.1 s of the 99.7 s of
  training), yet its products are only 84 MFLOP a segment. It is its loads:
  2.8 MB of activations a segment, read 2.8 times over by its 10 tiles of
  64 × 32, with a barrier every 32 pairs and nothing loaded ahead. So a
  segment's work is split by the operand the matrices share: Z, R and C,
  each the gate's errors by [x | its input from h] (x the rows of E that
  SYM names, h before the step, for C r·h), its X and H matrices at once
  (64 rows × 96 columns for h64 e32), and O, h after the step by ADY. Each
  operand comes from global memory once: 4 work-groups a segment, 116 for
  29. A work-group of 8 warps has a tile of 64 rows by up to 96 columns,
  warp w rows 16·(w&3).. and half of the columns (w>>2). Each stage of 32
  pairs goes into local memory as bf16 in words of a row's k and k+1 (so a
  fragment is a word), the rows' words 8 banks apart (a warp's loads of a
  fragment hit 32 banks), in two buffers, one barrier a stage: the next
  stage is loaded into registers while the tensor cores take this one.
  `net_fbmma` writes the errors and r·h, which `net_wgemm` alone reads, as
  such words: the bf16 that wgemm rounds them to (the stand-in's are the
  floats' bf16 to the bit), half their bytes, so 1.8 MB a segment is left to
  read. clang's PTX for sm_86 needs 126 registers and no spills; above 128
  a compute unit holds one work-group of 256 instead of two, so it is capped
  at 128 where NVIDIA's compiler gives more (`-v` says its registers). Its
  sums are of bf16, as `net_fbmma`'s products are. Through the stand-in the
  gradients are the host's products of the same bf16 in double to within
  5·10⁻⁷ of Σ|a·b| (of the floats: 0.04 to 0.2%), h 32 to 256, e 16 to 64,
  3, 60 or 64 lanes, both windows; so is the code of the real fragments,
  with an emulated `mma`. Planted errors in the order of a fragment's words
  or of a pair, in the columns' split and in an operand's place show up as
  0.16 to 2.5. Through the stand-in on Intel's
  OpenCL: book1 192,899 bytes (the float `net_wgemm` 192,853, `net_fwdbwd`
  192,858), wcc386 209,998 (209,966, 210,267), both decoded. Not yet timed
  on a GPU: by its loads (53 MB a window for 29 segments at the 3090's
  936 GB/s) and its `mma` (56 µs for a compute unit with two work-groups)
  it should take well under half of the float kernel's 263 µs.
- **On a CPU's device (`net_cpu.inc`)** the kernels above are slow: a
  work-item a row of the matrices, with a barrier after every product. There
  `net_cwin` does the forward and backward pass instead, a work-item for each
  lane group, its 16 lanes a `float16`, with packed weights and with products
  by blocks of rows that fit the registers (8 rows, 4x4 for the gradients with
  AVX-512; 6 and 2x3 else: by the device's native vector width), and
  `net_csum` adds the groups' gradients. book1 on Intel's runtime with two
  threads: 11.4 s an epoch before, 2.2 s now, 2.2 s for the host's code on two
  threads. The losses are the host's but for the rounding, and the archives as
  large. One program does steps of any number of lanes, so it is built during
  the search (4 to 7 s on Intel's runtime; `-K` keeps it). It is built with
  `-cl-denorms-are-zero`: a CPU computes denormals, which gradients through
  closed gates become, up to 170 times as slowly (18% of the windows' time on a
  file of long runs). Where it does not build, the GPUs' kernels train;
  `GSTT2_CL_CPUK=0` runs them there as a test.
- **Determinism.** Each segment's sums run in a fixed order whatever else
  is in its batch, so a device gives the same model on every run and for
  any `-j` or LB. That model is not bit-identical to the host's: the summation
  order and `exp` differ. The model is stored as integers either way, so
  archives made with `-d` decode on the host.
- **Failures.** If the device fails, the batch's training starts again on
  it, and at the second failure on the host (*A failure part-way*, below). A new process (`relaunch.inc`) goes on from
  the batch's first segment.
- **`gstt2 l -v`** builds the bank's and the trainer's kernels on each
  device and prints their work-group limits and their local and private
  memory. On NVIDIA it also prints the bank kernels' register use and
  spills from the compiler's log (`-cl-nv-verbose`). The log can be empty
  when the driver takes the kernels from its cache. Then it times the
  device's memory with the bank's kinds of access (`mem_cl.inc`): atomics
  and 64-byte loads at random places of 64 B to 1 GB, an empty launch, and
  whether kernels on two queues run at once. The work-group limit
  says nothing about registers: NVIDIA's driver reports 256 for every
  kernel.
- **A failure part-way** (a kernel's fault, a reset by the driver) is
  reported with the call that saw it, the launches since the host last
  waited and the last of them, what the driver says about it, and where the
  bank's run was (costing, encoding or decoding; lanes, KP, width and cap;
  epoch and step). The device is then opened again, after pauses of 1, 2
  and 4 s (its programs from the kernel cache, if there is one), and the
  run repeated or the training started again. NVIDIA's driver can refuse a
  new context for the rest of a process that had a fault; then gstt2 starts
  itself anew with the same command line and waits for that process
  (`relaunch.inc`). An encoder goes on from the first segment that is not
  written yet (that of the batch in work): a file `archive.resume` holds
  the finished ones until the new process has read it. A decoder starts over. At the second failure of the bank or of the
  training in the same segment the host does that part of that segment, and
  the device everything else. An encoder starts 16 processes at most, a
  decoder 2; after that the host does the segments where the device fails.
  (A decoder with other backends does not start over: they go on.)
- **The fault at 1,085 lanes.** Encoding enwik8 with `-S 5373952` lost the
  3090 at the third segment in three runs of three
  (`CL_INVALID_COMMAND_QUEUE`), and once the device was gone the host
  trained 93% of the windows: 6,500 and 9,275 s instead of 1,850. It was
  the first heat at W = 64 of a race inside the context search's sample.
  The kernels' 16-byte loads are inline PTX, which was not marked
  `volatile`, so NVIDIA's compiler was free to load ahead of the test that
  guards a load. The driver's PTX (`-K`) shows it in every kernel of W = 128
  and of W = 64 with 32 inputs, and in none of W = 32: the network's output
  weights are loaded before the loop over the bytes, in runs without a
  network too, and by work-items that have no row. That PTX, translated to
  C and run on the state of those 8 epochs with each access checked, reads
  up to byte 4,720 of a buffer that the segment before had left at 2,240,
  and makes no other access outside a buffer. (Such a read faults only if
  nothing is mapped there, so most runs got away with it.) Now the loads
  are `volatile`, and the network's buffers have room for all that these
  loads can reach.
- **Overrides**, for experiments: `GSTT2_CL_W` sets the bank's work-items per
  lane, without a race (32, 64, 128 or 256; it also lets a CPU device run
  the bank, and with fewer than 32 lanes). `GSTT2_CL_LB` and `GSTT2_CL_LP` set the trainer's lanes per
  work-group and their groups (above), `GSTT2_CL_MMA` and `GSTT2_CL_MMAREG`
  the tensor cores' kernel (above). `GSTT2_CL_FBPROF=1` (NVIDIA) prints `net_fwdbwd`'s
  (or `net_fbmma`'s) clocks a step by phase, from `%clock` (such a build runs 5 to 8% faster: compare
  them with each other). `GSTT2_CL_STCS=1` stores its activations evict-first
  (`st.global.cs`; no faster on a V100). `GSTT2_CL_BV` turns on the
  GPU's blocked loads on another device. `GSTT2_CL_REGS` sets NVIDIA's
  register cap for the bank (without it, the race's; 0: none). `GSTT2_CL_SPLIT=1` launches the update kernels'
  parts one by one (above). `GSTT2_CL_W8=0` keeps the network's weights
  16-bit. `GSTT2_CL_FAIL=n` makes every n-th launch fail, to test what
  follows a failure (above); with `-n` the device does not open again in
  that process. `-v`
  and `gstt2 l -v` print the options the bank's build took (the cap,
  `-DASM=…` when `dp2a` built, `-DWIDE` when the 16-byte loads did,
  `-DPROF`) and a hash of the kernels' source, which tells the versions
  apart in a log; `-v` starts with the time gstt2 was built. `GSTT2_CL_OPT` adds build options to the bank's kernels
  (`-cl-opt-disable` let oclgrind run them). `GSTT2_CL_PROF=1`: the bank's
  phase clocks, above. `-v` also prints the time to close the device and
  the time from `main`'s start.
- **`-K dir`** (or `GSTT2_CL_CACHE=dir`; `gstt2 l -v -K dir` too) keeps
  each program gstt2 builds in `dir` (made if missing): its binary, which NVIDIA's driver gives as PTX (`.ptx`; other
  devices `.bin`), and a `.txt` with the platform, device and driver, the
  options and the build log (on NVIDIA the registers and spills). The
  name says which program it is (`bk_code-W32-KP32-S4-N64x32-cap168-…`,
  `bk_upd-…`, `net-…`, `mem-…`) and ends in a hash of the source, the
  options, the device and the driver, so another version of gstt2 or of
  the driver writes new files. Later runs load the binary instead of
  compiling the source; if it does not build, the source is compiled and
  the file written again. A program built from its PTX need not log its
  registers again (the driver may have the machine code already), so a
  loaded one's log is the `.txt`'s: `-v` says them, and the register caps
  (`GSTT2_CL_FBREGS`) act, as at the first build. On NVIDIA the PTX with `.maxnreg` is written
  too (`…-maxnreg168-…`, with ptxas' log) but is made again from the
  program's PTX at each run. `gstt2 l -v` with it writes every shape the
  listing builds. `-v` prints the directory, marks loaded kernels "(from
  the kernel cache)" and counts the programs loaded and written. A
  directory that cannot be made, a file that cannot be written (with the
  system's reason), a driver that gives no binary and a binary that does
  not build are said in any case. NVIDIA's machine code (SASS) is not
  given to OpenCL programs; the driver compiles the PTX into it.
- **`GSTT2_CL_EXT=dir`** (NVIDIA): `bk_code` from other compilers. gstt2
  writes the source of each `bk_code` it builds to `dir/<shape>.cl`, its
  options and the device's `cl_khr_int64_base_atomics` as `#define`s
  ahead of it (without that, clang's `bk_code` added the gradients in two
  halves, which the driver's `bk_upd` read as one sum: a wrong checksum,
  and the host decoded), and if `dir/<shape>.ptx` is there
  it loads that PTX instead of the driver's build (with `.maxnreg`, a
  `.reqntid` if it has none, and for nvcc's PTX the target
  `texmode_independent` and its pointers `.ptr .global`, as OpenCL's
  PTX has them); the log names the file. A PTX that does not build is
  said, and the driver builds the kernel. `tools/clcuda.h` makes the
  source CUDA's for nvcc (`nvcc -arch=sm_86 -ptx -x cu -include
  tools/clcuda.h`), `tools/clnvptx.h` has the OpenCL builtins for
  clang's `nvptx64-nvidia-nvcl` target without libclc. `cu.bat 9`
  decodes archive 9 with the driver's kernels, then nvcc's, clang's
  (`-O3`) and clang's with `-fno-unroll-loops` (`cu.bat 9 nvcc clang
  clangnu clang2`: any of them; `clang2`: `-O2`), twice each, and says
  whether the output is the same and whether the host had to decode.
  nvcc's `-O` is the host code's: its device code is always optimized
  (`-Xcicc -O3`, the default, and `-O0` give the same PTX). With clang
  the smaller variants spill less: `-O2` 3,384 instructions, 68 bytes;
  `-fno-unroll-loops` 3,176, 16 bytes.
  The same 8-context kernel through ptxas 13.0 (128 registers, its
  static instructions): the driver's PTX ("NVVM 7.0.1") 3,264, no
  spills; nvcc 13.0's 3,248, 12 bytes spilled; clang 18's 3,832 with
  libclc, 3,688 without (76 bytes spilled). Static counts say nothing of
  loops and inlining: the 3090 decides. On it (logM_d's archive, `-l 1312
  -C 8`) the driver's `bk_code` at W = 32 takes 220 µs a launch, 31.6 MB/s;
  nvcc's 244.5 µs, 29.5 MB/s; clang 23's 302 µs (`-O3`) and 299 µs
  (`-fno-unroll-loops`), 25.4 MB/s; all with the same output. clang
  newer than 18 makes the kernel a stub that calls a `.func` with its
  body, which reads `Par` from local memory (a 136 to 152 byte stack
  frame) and gets its parameters copied; gstt2 now moves the body into
  the entry and reads `Par` with `ld.param`, as the driver's PTX does
  (the log: "clang's call inlined"). ptxas 13.0 then makes clang 23's
  3,424 instructions (`-O3`) and 3,264 (`-fno-unroll-loops`), 128
  registers, no spills; the timings above are of the calls. Inlined,
  both take 240.5 µs, 29.9 MB/s: still 9% behind the driver. With the
  same 3,264 instructions, clang loads shared memory 16 bytes at a time
  8 times where the driver does 32 (188 single loads to its 116), and
  global memory 30 times to its 44; nvcc vectorizes as the driver does
  but reads `CX` through global memory (58 `cvta`, no `ld.const`). The
  driver's build stays.

## Archive format

There is no version field: a build reads archives of its own format.
Archives of the earlier gstt2 ("GST2", the lockstep bank; "GST3", another
arithmetic coder; "GST4", two match models and the old step of the first
layer) are refused with a message. Builds before the flag of
128 refuse the segments that have it ("corrupt segment header"). The
decoder refuses a segment whose context tables would exceed 1 GiB, the
encoder's own limit.

```
"GST5"  var nfiles  { var namelen, name, var size, u32 checksum }  var nsegs
segment: var nruns { var file, var off, var rest }   u8 mode (0 raw, 1 bank; +16 x86)
  raw:  the bytes
  bank: var csize, u8 flags (1: network; 2..30: gt << 1; 32..96: gn << 5;
        128: the sums of an epoch do not wrap around), u8 lr, u8 lr2, u8 tb,
        u8 B, var R, u8 K, K × u8 context numbers,
        var lo, var span, var hlen, hlen bytes of one coded stream:
          the alphabet mask, then each lane length - lo,
        [the network: u8 e/16, u8 h/16, 15 × signed var (each tensor's
         fixed-point multiplier), var len, len bytes: the coded integer
         weights],
        the lanes' streams back to back
```

A coded stream ends without its last 0xFF bytes: the decoder reads 0xFF past
the end.

The runs cover every file, each byte once, and nothing follows the last
segment. A var has 64 bits at most. The alphabet has at least one symbol; with
one alone nothing is coded, and the lanes' streams (and the network) are there
but not used. gn without gt has no effect. R = 1 excludes the contexts with
`r1,-1` (41, 42, 47), which would be the byte to be decoded; the encoder's
record lengths start at 4. The decoders refuse whatever breaks these rules.

If two files of an archive have one name after all, `x` appends the later
one's number to it and says so.

## Files

| file | contents |
|---|---|
| `gstt2.cpp` | command line, segments, context search, archive |
| `gstt2dec.cpp` | the decoder alone, in one file: one thread, no OpenCL |
| `bank.inc` | the CM bank on the host |
| `bank_cl.inc` | the CM bank on an OpenCL device, bit-exact with `bank.inc` |
| `net.inc` | the integer network (decoder and encoder) |
| `train.inc` | the network's trainer on the host |
| `starts.inc` | the built-in starts (`tools/mkstarts.py`) |
| `net_cl.inc` | the trainer on an OpenCL device |
| `net_cpu.inc` | its forward and backward passes for a CPU's device |
| `many_cl.inc` | decoding several segments in one launch on a GPU, a work-item a lane (`bm_code`) |
| `mem_cl.inc` | the memory timings of `gstt2 l -v` |
| `ocl.inc` | OpenCL loader, device list, buffers and launches |
| `tabs.inc` | integer tables (stretch, squash, rates), the rules the host and the device share, the dot products |
| `ac.inc` | binary range coder |
| `seg.inc` | segmentation and clustering |
| `x86.inc` | x86 branch transform |
| `pool.inc` | thread pool and spin barrier |
| `progress.inc` | the progress line |
| `multi.inc` | decoding on several devices and the host at once: who takes which segment |
| `team.inc` | compression by several devices and the host: the search divided, a race for each network's training |
| `relaunch.inc` | after a device failure: failures by segment, going on in a new process |
| `common.inc` | basics |
| `cu.bat` | Windows: an archive decoded with `bk_code` from NVIDIA's driver, nvcc and clang (`GSTT2_CL_EXT`) |
| `tools/clcuda.h`, `tools/clnvptx.h` | `bk_code`'s source for nvcc (as CUDA) and for clang without libclc |
| `ENCODER_PLAN.md` | a plan for an encoder written anew around this decoder, for speed |
| `tools/gputest.sh` | a test on a Linux machine with a GPU: builds, compresses enwik8, decodes it on the GPU, on the GPU and the host and on the host alone, compares, packs the logs |
| `tools/banktest.cpp` | the bank alone on a file, for experiments with contexts |
| `tools/startcorpus.py` | the inputs the built-in starts were trained on, cut from their downloads, and the commands that train them |
| `tools/mkstarts.py` | `starts.inc` from networks written by `-N`, packed to 8 bits |
| `tools/clbank.cpp` | the device's bank against the host's: cost, p, code, decoding (`steps=N`: the cost of every lane's first N bytes only, as the context search runs it) |
| `tools/clmany.cpp` | `many_cl.inc`'s decoding against the host's, several segments a launch (`segs=N`, `net=1|2`) |
| `tools/dectime.sh` | decoding times by settings (lines of environment on stdin): the rate, the kernels' times, whether the output is the original; `DEVS=-1,0` for the host too |
| `tools/clsrc.cpp`, `tools/membench.cpp` | a kernel's source and options as gstt2 builds them; a device's rates of the bank's kinds of memory access |
| `tools/mmabench.cpp` | `mmabench [-a] [-v] [-o dir] [device]` (built by `gc.bat`): NVIDIA's tensor cores from OpenCL (`mma.sync` as inline PTX: int8, fp16, tf32) against float and `dp4a`, in the shape of the trainer's steps: what the driver builds, whether the sums are the host's to the bit, the peak on registers, the time of a step by lanes a work-group with the weights in global or local memory. gstt2 itself does not use them. `-e` runs the kernels with a stand-in for `mma` on any device |
