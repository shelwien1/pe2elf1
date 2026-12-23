# gstt code review

Scope: all of `gstt/` (gstt.cpp and the .inc files) and the tools. Machine:
4-core Xeon, AVX-512, clang 18, 4 threads unless stated otherwise.

The changes keep the format. Every archive made before them decodes to the
same bytes, and with the same trained models (`GSTT_MODEL_CACHE`) the encoder
writes byte-identical archives:

| check | result |
|---|---|
| decode book1, wcc386, book1wcc (199,867 / 221,004 / 419,309 B) | identical |
| re-encode all three from cached models | archives byte-identical |
| decode the book1wrt archives (187,406 B, no shared models; 186,365 B) | identical |
| decode with `-t 1`, `-t 3`, `-t 7` | identical |
| decode wcc386 with `-d 0`, book1 with `-d 1` | identical |
| round trips, release and AddressSanitizer (g++): text, x86 with `-x 1`, empty, 1 byte, random, repeats, `-C 1`, `-c 300000`, `-t 1` | 12/12 OK, no ASan reports |
| baseline x86-64-v2 build (no AVX2: scalar fallbacks) and g++ build | decode identical |
| tools/clcheck on both OpenCL devices (device step vs host step) | ok |

## 1. Bugs fixed

| # | where | bug | effect before | fix |
|---|---|---|---|---|
| 1 | `x` (Decompress) | The stored file name was joined to the output directory as it was. | A crafted archive with the name `../evil` wrote outside the directory. Reproduced with the old binary. | Use the base name only. `""`, `.`, `..` and names containing `:` become `file<N>`. |
| 2 | segment table | The check was `off+len>size`, and `off` is a 64-bit varint, so the sum wraps. | `memcpy` past the buffer. ASan on the old code: heap-buffer-overflow, a WRITE of 32 bytes. | `fi>=nf \|\| off>size \|\| len>size-off`. A segment total must be ≤ 2^32−1. |
| 3 | segment table | The run count came from the archive and sized the allocation directly. | Huge allocation on a corrupt count. | At most (bytes left)/3 runs. |
| 4 | segment header | Unknown mode bits were accepted. | A corrupt mode byte decoded as some mode instead of failing. | Bits beyond `15\|MODE_X86` are rejected. |
| 5 | RnnWCoder | The escape loop let a weight's bit length reach 31. | `1<<nb` overflows int on a corrupt stream. | Cap at 20. Valid magnitudes need ≤ 14, so the same bits are coded. |
| 6 | lockstep loops, host and `-d` | The loops ran `t<csize`, and csize comes from the header or `-c`. | Corrupt csize ≈ 2^32: about 4·10^9 empty steps (a hang). `-c` larger than the segment: empty steps after the last byte. | Stop at `min(csize,n)`, the longest lane. The encoder clamps csize to n. |
| 7 | chunk counts (5 places) | `(n+c-1)/c` in uint wraps for c near 2^32. | 0 lanes. | `NChunks` computes it in 64 bits. |
| 8 | WriteFile | The fclose result was ignored. | A failed final flush (disk full) left a short file, with exit code 0. | fclose is checked. |
| 9 | Compress | Sizes are 32-bit in the format. | Inputs of 4 GiB or more were silently truncated. | Refused, with a message. |
| 10 | Lcm::Init | `n*6` in uint wraps above 715,827,882 bytes. | Small tables (hb drops toward 16) on huge segments, so worse compression. No crash. | Computed in 64 bits. Smaller n are unchanged. |
| 11 | cm.inc, lcm.inc | `ushort` is a glibc typedef. | The Windows build fails. | `word` (uint16_t). |
| 12 | net.inc | The clips `ACT_MAX` and `LOGIT_MAX` were enumerators, and float code compared, added and selected them with floats. `ldexp(ACT_MAX, g)` got an enum. | Deprecated in C++20 (9 warnings), an error in C++26 (`clang -std=c++2c`: 9 errors). Where the float overloads of `ldexp` are global (MSVC), the call is ambiguous: 2 errors, reproduced with libstdc++'s `<math.h>` forced in. | `constexpr float`. `ldexp(double(ACT_MAX), g)` gives the same precision on every library, with an explicit `int(...)` at the one integer site. Network-mode archives are byte-identical to the old binary's. |

### Left as they are

These are robustness or quality notes. None of them corrupts a valid archive.

- **`a` with two inputs of the same base name.** `x` writes both to one
  path, and the second overwrites the first. A fix is to suffix duplicates
  at `a` time, or to store relative paths and sanitize them per component.
- **IntNet::Read (network mode) on a corrupt header.**
  - The dims are bounded one by one: K ≤ 10^5, G ≤ 65536, a and b ≤ 4096.
  - Their product is not bounded, so `q.assign` can request terabytes and
    throw `bad_alloc`, which is an abort rather than a clean error.
  - A fix is to bound the total weight count by the coded stream length
    (each weight costs at least 1/4096 bit, so nm < len·2^15).
- **AVec does not check its allocation.** A failed aligned allocation
  crashes on first use.
- **Cluster (seg.inc)** recomputes the pair costs after every merge. That is
  O(k³) in the number of initial segments: fine for the current
  segmentation (k is small), but slow on many-file archives with one piece
  per file.
- **`-t` above the core count.** The lockstep barrier spins 256 pauses
  before it yields. On 4 cores, `-t 7` decodes book1 in 1.78 s against
  1.72 s with `-t 4`, so oversubscription costs little. Training teams
  (below) are capped at `std::thread::hardware_concurrency()`; the lockstep
  still takes the user's number.
- **`-v` with `-C 1`** prints "0 B ideal" for the shared-model stage, which
  has no ideal estimate. It should print nothing.
- **rc.inc shifts a negative `int`.** `bits` starts at the sentinel
  `0xFF000000`, and `bits<<=1` shifts it while it is negative. That is
  undefined before C++20 and defined (two's complement) since; every
  compiler does the expected thing. UBSan reports it (`shift-base`).
  It is the provided coder, so it stays as it is; with `shift-base` off,
  ASan and UBSan report nothing on an encode and decode.

## 2. Duplicate code removed

| removed | now |
|---|---|
| `AutoChunkRnn`, identical to `AutoChunk` apart from the clamp | `std::min(n, AutoChunk(...))` |
| the symbol search, 3 copies in DecodeNet, DecodeRnn and DecodeRnnDev | `DecodeSym(rc, f, na, tot)` (intnet.inc) |
| the frequency core of `LogitFreqs` and `RnnFreqs` | `ExpFreq(d)`. `freq_of` in the OpenCL source is its device copy (marked). |
| APM lookup and update, written twice (`APM::P/Update` in cm.inc, `ApmAt/ApmUpd` in lcm.inc) | one pair in cm.inc. APM's methods call it. |
| the alphabet-from-mask loop, 4 copies | `AlphaFromMask` |
| the mode-name table, 2 copies | `kModeName` |
| unused parameters of `LcmConfigs(d, n)` | `LcmConfigs()` |
| `if( !st ) return false;` after `Rd::take`, which dies on overrun and never returns null | removed |
| `Lcm::Update`, a serial loop over all tables | `UpdateJob(q)`, one job per table (section 3) |

## 3. Speed: done

Decompression, best of 3, 4 threads, same archives:

| file | before | after |
|---|---|---|
| book1 | 4.6 s | 2.03 s |
| wcc386 | 4.8 s | 2.06 s |
| book1wcc | 9.8 s | 4.11 s |
| book1wrt 187,406 B (network only) | 1.88 s | 0.78 s |
| book1wrt 186,365 B | 3.1 s | 1.53 s |

Peak memory is 300 MB, almost all of it the shared tables (2^26 entries).

Profile of book1 before the change. The network and the coding ran in
parallel as about 3.5 s of wall time:

| part | time |
|---|---|
| network steps | 6.1 s (summed over threads) |
| shared-model coding | 3.5 s (summed over threads) |
| serial model update | 1.5 s |
| Pool::Run wake-up and imbalance | about 1.1 s |

The changes:

1. **int16 network step** (`Dot16`, `Dot4`, `MatVec16`, `RnnInt::Prep`).
   - The value ranges make int16 exact:
     - weights lie within ±127;
     - states lie within [−128,127];
     - the y vector lies within [−256,255];
     - the sums stay below 2^24.
   - So `pmaddwd` gives exactly the int32 sums of the scalar loop, at 16
     products per instruction instead of 8.
   - Dot4 does four rows against one vector, with a single `hadd`
     reduction.
   - The network thread-sum went from 6.11 s to 2.63 s.
2. **Parallel update.**
   - `Lcm::UpdateJob` splits the update into independent jobs: one per
     counter table, one per mixer weight set (accumulate, then apply), one
     per APM, and one for the match tables.
   - Each job applies its lanes in lane order, so every table ends the same
     for any thread count.
3. **One Pool::Run for the whole segment.**
   - The workers loop over the steps themselves, with a spin barrier
     (`SpinBarrier`) between the coding phase and the update phase.
   - Each phase claims work from an atomic counter.
   - The next step's network runs as jobs of the update phase, so it
     overlaps the table updates.
   - Spin count tuning (book1 decode):

     | spins before yield | `-t 2` | `-t 4` | `-t 7` |
     |---|---|---|---|
     | 64 | 3.44 s | 1.91 s | 2.09 s |
     | 256 (chosen) | 3.04 s | 1.72 s | 1.78 s |
     | 4096 | | | 4.23 s |

## 4. Speed: proposals

Compression time is almost all training: book1 takes 545 s, wcc386 506 s.

**Training profile** (book1, `-e 4`, 1,504 windows, 7.1 s):

| part | time |
|---|---|
| windows (Pool::Run over 4 groups) | 6.03 s wall |
| quantize | 0.32 s |
| Adam | 0.13 s |
| gradient sum | 0.06 s |
| inside a window: forward | 6.9 s (summed over the 4 groups) |
| inside a window: backward | 6.1 s (summed over the 4 groups) |
| inside a window: weight gradients | 6.9 s (summed over the 4 groups) |

The proposals, by expected value:

1. **FMA in training (`-ffp-contract=fast`): 4.7 → 4.1 ms per window
   (−13%), measured.**
   - The decoder is integer-only, so this cannot break decoding. It only
     changes which model the encoder trains.
   - Bit-identical encodes across builds are not a format requirement:
     archives from clang AVX-512, clang AVX2 and g++ builds decode on each
     other.
   - On book1 `-e 4`, the archives were 229,472 B without FMA and
     229,807 B with it: one trajectory against another, within the
     ±1 KB noise of training.
   - gstt is one translation unit, so apply it with
     `#pragma clang fp contract(fast)` in rnn.inc's trainer rather than as
     a global flag.
2. **More parallel training. Done.**
   - Before, 64 lanes in 16-wide groups gave 4 jobs per window, so training
     used 4 threads at most, and quantization and Adam ran on one.
   - Each group now trains on a team of threads/4 threads, which split the
     rows of every product.
   - The team meets at spin barriers: twice per step forward and twice
     backward, plus 8 per window. The output layer runs behind the
     recurrence, so it needs no barriers of its own.
   - The model is bit-identical for 1–16 threads, including against the
     previous binary, and ThreadSanitizer reports nothing.
   - The work between windows (gradient sum, rate gradient, Adam,
     quantization) runs in parallel by tensor.
   - Measured with one 16-lane group, book1 `-e 4`, on this 4-core VM:
     the team of 4 trains a window in 1.8 ms, against 2.9–4.0 ms for the
     old single thread.
   - A barrier costs 1–3 K cycles on this VM even with equal work, and
     waits are about 20% of the window. Bare metal should scale better.
   - The default 64 lanes on 4 cores are unchanged (team of 1). A 16-core
     machine runs 4 teams of 4, and should train about 2× faster.
3. **Shared-model coding vectorized across lanes.** In decode thread time
   the shared models (3.5 s coding, 1.5 s update on book1) now outweigh
   the network (2.6 s) two to one.
   - All 64 lanes run the same mixer (≤ 21 inputs, 2–3 weight sets) and
     the same APMs in lockstep.
   - An SoA layout over lanes (16 lanes per AVX-512 vector) would do the
     mixer dot products, `Squash` and `Stretch` for 16 lanes at once.
   - The table lookups stay gathers.
   - The arithmetic is integer, so it can be made bit-exact.
4. **One pass for both context sets in the encoder.**
   - The encoder codes the segment once per set (13 and 15), at 2–4 s each,
     and recomputes the network steps each time.
   - Running both Lcm instances off one network step saves the second
     network pass, about a third of a pass's thread time.
   - Picking the set by a text/binary test (the order-0 histogram) would
     save the second pass entirely. On the three test files the choice is
     always 13 for text and 15 for binary.
5. **`-d` decode** issues one device launch and one Pool::Run per step.
   book1 with `-d 1` takes 4.36 s against 2.03 s on the host. The host could
   code step t while the device computes step t+1 (double-buffered logits),
   as the host path now does.

Tried, not kept:

- **Prefetching the next bit's two candidate counter slots.** Decode times
  were the same within noise (2.11–2.18 s with it, 2.06–2.31 s without):
  64 independent lanes already give the core enough misses in flight.

## 5. Compression: measured

The experiments ran on the shared-model stage only, using the cached
network models. The numbers are that stage's data bytes, decode-verified.
The prototype changes only lcm.inc and adds context-set bits, which is
backward-compatible with sets 0, 13 and 15. A sketch of each prototype is at
the end of this section.

**Byte-repeat rate by distance in wcc386** (Python scan):

- Whole file: distance 12 is the best at 12.5%.
- 128–192 KB: distances 14, 28, 42 and 56 at 18–20.5%, a table of 14-byte
  records.
- From 448 KB: distances 4, 8, 12 and 24 at about 30%.
- From 512 KB: distances 2 and 4 at 60% (fixup-like tables).

So the fixed-size structures are there, but they are local, and their
record lengths differ by region.

| experiment | book1 | wcc386 |
|---|---|---|
| baseline (set 13 for book1, set 15 for wcc386) | 174,849 | 194,973 |
| stride: per-lane R from repeat rates at distances 2..64, decay 1/32; contexts B(R)·B(2R) and B(R)·B(1) | | 194,507 (−466) |
| stride, decay 1/128 or 1/2048 | | 194,595 / 194,578 |
| stride, the first context only (decay 1/128) | | 194,688 (−285) |
| stride + B(R)·(t mod R) (decay 1/128) | | 195,101 (+128) |
| **indirect: the 2 bytes that last followed the order-2 context and the order-1 context (per lane)** | 174,845 (−4) | **193,985 (−988, −0.51%)** |
| indirect + stride | | 194,331 |

The full book1wcc archive with the indirect set available is 418,321 B,
against 419,309 B (−988 B, decode-verified). The wcc segment chose it. The
book1 segment stayed on set 13.

The case for **indirect contexts** (bit 5) is the strongest of these:

- −0.5% on x86 code, with two more hashed tables;
- per-lane history of 128 KB a lane (8 MB in all);
- the coding pass takes 2.6 s instead of 2.1–2.4 s.

To ship it, make bit 5 part of the binary set (47 instead of 15), which adds
no third encoder pass. It needs `LCM_CFGS` 16 → 64 (the flag byte
`1|cfg<<1` has room) and `LCM_MAXH` 14 → 16. Decoders that lack it reject
the new sets as corrupt.

Stride contexts help less than the indirect ones and do not add to them. The
repeat structure is better caught by the existing sparse and match
contexts.

Prototype of bit 5, in the context computation of one lane at step t (i is
the byte position):

```cpp
if( cfg&32 ) {
  if( L.ind2.empty() ) { L.ind2.assign(65536, 0); L.ind1.assign(256, 0); }
  if( t>=1 ) {
    const uint c = d[i-1];
    word& a = L.ind2[(B(3)<<8)|B(2)]; a = word((a<<8)|c);
    word& b = L.ind1[B(2)];           b = word((b<<8)|c);
  }
  const uint i2 = L.ind2[(B(2)<<8)|B(1)], i1 = L.ind1[B(1)];
  cx[k++] = ((i2<<8|B(1))|0x2000000)*0x9E3779B1u+15;
  cx[k++] = ((i1<<16|B(1)<<8|B(2))|0x4000000)*0x9E3779B1u+16;
}
```

The history is private to its lane, so it parallelizes like the rest of the
context computation and touches no shared update job.

**Archive overhead** (done later; README "Archive format"):

- The alphabet mask and the lane lengths are range-coded.
- The payload, model and run lengths are no longer stored.
- book1 is 87 B smaller, wcc386 68 B, book1wcc 152 B (the version byte included).
- Per-lane alphabet masks were measured and lose: the exclusion gain is
  below the masks' cost.

## 6. Compression: proposals, not measured

Each can be measured in seconds with `GSTT_MODEL_CACHE` and
`GSTT_LCM_CFG`, which skip training.

1. **SSE on the network's own confidence.**
   - Key an APM by whether the network's argmax agrees with the bits coded
     so far in the byte, together with a quantized top-symbol probability.
   - Today the shared models see the network only as one stretched input.
2. **Counter state.**
   - Use two rates per slot (fast and slow, both fed to the mixer), or
     bit-history states with an adaptive map.
   - The counters adapt at 1/n up to a limit (255 or 1023). That suits
     stationary statistics but is slow after a change, which binary data
     has at every table boundary.
3. **x86 parsing contexts.**
   - Keep the opcode position within the instruction (prefix, opcode,
     ModRM, SIB, displacement, immediate) as a context, and as a mixer
     selector.
   - The branch transform fixes only rel32 targets, and wcc386 is mostly
     code.
4. **Text.**
   - Add a word-bigram hash and the first letter of the next word's
     context.
   - Bit 0 already covers word, previous word and column. book1 gained
     nothing from indirect contexts, so word-level contexts are the
     remaining source.
5. **Model cost.**
   - The network is 12.5% of the book1 archive (24,955 of 199,867 B).
   - Low-rank WH (rank 32 of 96) or pruning would trade data bits for model
     bits. Measure it with full training, as the margin to the 200,000 goal
     is 133 B and training varies by about ±1 KB.
6. **Training noise as a resource.**
   - Two seeds or two averaging windows, keeping the smaller exact size.
   - Runs differ by about ±1 KB, so the better of two should be a few
     hundred bytes smaller, for 2× training time. Speed proposals 1 and 2
     would partly pay that back.
