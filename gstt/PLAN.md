# Plan: book1wrt ≤ 190,000 bytes with a parallel-decodable static network

**Target.** book1wrt (468,594 B) in at most 190,000 B. All of the model must be stored
in the archive. Decoding runs as L independent lanes in lockstep, so it scales across
GPU threads. No adaptive state may be kept per lane: per-lane adaptive models stop
helping once there are many lanes (measured in §1).

## Status (implemented in `rnn.inc` and `lcm.inc`, `-a rnn`, the default for large segments)

**Result: 187,406 B**, decode-verified, with a separate `gstt d` and `cmp`.
Compression takes 251 s and decompression 1.65 s, on 4 threads. Archives
from clang AVX-512, clang AVX2 and g++ builds decode on each other.

| step | outcome |
|---|---|
| A: integer decoder | Done as in §3. Fixed-point multipliers (int64, 2^24 scale) replace float steps; the sigmoid and tanh tables are constants in the source. |
| B: C++ trainer | Done as in §4. 300 epochs take 4 min on 4 threads (the prototype needed 25 min on 1 core for 362). Result 190,344 B. |
| C1: more training, seeds | 600 epochs: +0.9K; λ = 1.25 / 1.5: +1.3K; a second seed: ±0.1K. Averaging the weights over the last 20% of steps (kept if the exact size is smaller) helps: 190,293 / 190,271 B. |
| C3: RDO rounding | First-order ranked one-step moves (greedy batches, exact check) found nothing: curvature dominates. Dropped. |
| C5: weight-coder contexts | Neighbour and row contexts cost more than they gained. The coder is per-tensor zero/sign/unary-to-24 bits, within 0.2% of the geometric fit. |
| other probes, at 100 epochs | h96: +0.5K. T = 64: +0.5K. Finer activation grids (1/64, 1/4096, 1/2048): ±0. |
| E: lane-shared adaptive models | Done (§6), integer only, lanes in lockstep. Data 171,464 → 168,576 (−2.9K; the float prototype measured −3.1K). |
| D: GPU kernels | Done in OpenCL rather than CUDA (`-d N`, `rnn_cl.inc`). Training window, weight gradients, batched integer encode and decode step. The integer kernels are bit-identical to the host on Intel's CPU runtime and PoCL; archives cross-decode. No GPU was available to measure. |
| C2 (GSTT recurrent matrices), C4 | Not done. |
| Later: book1, wcc386, book1wcc | All three goals reached (200,000 / 225,000 / 425,000): 199,867 / 221,004 / 419,309. Added: an x86 branch transform, context sets for the lane-shared models (text, sparse, more match models, per-node hashing), and h96 for segments of 500 KB and more. Details in README.md. |

Final archive: model 18,767 + data 168,576, plus 63 B of headers.

**Where we were.** The best before this work was 199,459 B. That is the 5x12:q127 SBT window
network, 5 chunks, plus the per-chunk adaptive stage. Without the adaptive stage it is
201,083 B.

**Main finding.** A small recurrent cell, quantized and trained with a rate term, does
much better. The prototype reaches **189,743 B** (171,485 data + 18,258 model) at 64
lanes, after 25 minutes on one CPU core. With realistic coder overheads that is
≈190.1K. The cell also needs 14× fewer operations per byte than the SBT stack. The
plan below ports that cell and then adds 2–5 KB of margin.

Every number here was measured in this session with `proto/rnn_probe.py`, a JAX
prototype that simulates the integer decoder with fake quantization. "est." marks
estimates.

## 1. Why the current design stops near 200K

| measurement | value |
|---|---|
| SBT 5x12:q127, 200 epochs: data / model | 183,557 / 17,526 B |
| SBT 5x16, trained in float (60 epochs): data | 178,450 B; even unquantized, the window net stays above the GRU's 171.5K |
| SBT operations per byte | 5·12·2·16³ ≈ 491K shift-adds |

The per-chunk adaptive stage loses its gain as the number of chunks grows. Network =
SBT 5x16, 200 epochs:

| chunks | network alone | network + adaptive stage |
|---|---|---|
| 1 | 180,564 | 177,854 |
| 16 | 180,600 | 180,260 |
| 64 | 180,717 | 180,676 |
| 256 | 181,212 | 181,611 (worse than without it) |

This confirms the premise: per-lane adaptive models are useless at GPU lane counts.

The weights are already coded close to their entropy, so better weight coding cannot
close the gap. On the recurrent net (§2):

- one two-sided geometric model per matrix: 17,783 B;
- the adaptive coder0-style coder: 17,895 B;
- the best oracle context, a row×column scale model with no side information charged:
  17,461 B, which is −1.8% at most.

The bytes have to come from a better predictor per stored bit.

## 2. Measured layouts

Setup for every run:

- Linear integer weights, a learned real step per matrix, rate term λ=1.
- Integer activations unless marked "float act.": pre-activations at 1/32 in [−8,8),
  sigmoid at 1/256, tanh and the state at 1/128.
- Tied embedding.
- 64 lanes for both training and evaluation.
- Learning rate 1.2e-2 unless marked.
- Times are wall-clock on one CPU core; the cosine schedule follows the time budget.

| layout | params | budget, epochs | data | model | total |
|---|---|---|---|---|---|
| SBT 5x12:q127 window (current; real coder) | 30,720 | 40 min ×2 threads, 200 | 183,557 | 17,526 | 201,083 |
| **GRU h80 e32** | 35,488 | 25 min, 362 | **171,485** | **18,258** | **189,743** |
| LSTM h72 e32 | 38,780 | 25 min, 279 | 171,779 | 18,883 | 190,662 |
| GRU h80, float for the first 15% of epochs | 35,488 | 25 min, 362 | 172,370 | 19,167 | 191,537 |
| GSTT-GRU h144 = 12×12, recurrent matrices = Σ₁₀ L⊗R | 33,740 | 25 min, **110** | 173,595 | 17,796 | 191,392 |
| GSTT-GRU, also GSTT input/output projections | 19,916 | 15 min, **66** | 181,462 | **12,891** | 194,353 |
| GRU h80 e32, trained with 256 lanes | 35,488 | 15 min, 128 | 175,618 | 18,333 | 193,952 |
| minGRU, 3 layers h80 (training parallel over time) | 39,996 | 15 min, 93 | 178,903 | 18,923 | 197,826 |
| minGRU, 2 layers h96 | 34,268 | 15 min, 108 | 181,153 | 16,834 | 197,987 |
| GRU h80 e32, lr 6e-3 | 35,488 | 9 min | 175,058 | 17,556 | 192,615 |
| GRU h80 e24, lr 6e-3 | 31,844 | 9 min | 178,267 | 15,913 | 194,180 |
| GRU h80 e24, lr 6e-3, float act. | 31,844 | 9 min | 176,378 | 16,494 | 192,872 |
| GRU h80 e24, float act. | 31,844 | 9 min | 175,870 | 16,581 | 192,451 |
| GRU h96 e16, lr 1e-2, float act. | 37,292 | 9 min | 178,954 | 17,242 | 196,196 |
| MGU h112 e24, lr 6e-3, float act. | 38,100 | 9 min | 179,154 | 17,330 | 196,485 |

What the runs show:

- **A recurrent state beats the 32-byte window.** At the same model size the data is
  12K smaller.
- **GSTT matrices pay for themselves per epoch.** They lose on CPU wall time only
  because the prototype rebuilds the Kronecker sums every step. The fully structured
  variant stores 12.9K instead of 18.3K.
- **Integer activations cost about 1.3K** (9-min runs, e24 at lr 6e-3: 194,180 with them
  against 192,872 without). Exact integer decoding needs them.
- **Quantizing from the first step beats a float warm-up**, by 1.8K.
- **Not worth pursuing:** minGRU, MGU and e16 trail by 3–8K.

**Lanes cost little.** Data size for GRU h80 e32 by lane count:

| lanes | data | change vs 16 lanes |
|---|---|---|
| 16 | 171,449 | — |
| 64 | 171,485 | +36 |
| 256 | 171,813 | +364 |
| 1024 | 173,035 | +1,586 |

Each lane also costs about 4 B: about 2 B of range-coder flush and the u16 length.

**Operations per byte:**

| network | operations per byte |
|---|---|
| GRU h80 e32 | 3·80·(32+80) + 80·32 + 32·188 ≈ 35K int8 MACs (14× fewer than the SBT stack) |
| GSTT-GRU h144 with materialised U | ≈ 87K MACs |

## 3. Target design: recurrent GSTT cell ("R-GSTT")

**Input.** The previous byte as an index into the segment alphabet (A ≤ 256; 188 for
book1wrt), plus one start symbol. Its embedding is the row `E[c]` (e = 32), with
integer weights.

**Cell.** A GRU: `z = σ(W_z x + U_z h + b_z)`, `r = σ(W_r x + U_r h + b_r)`,
`c = tanh(W_c x + U_c (r⊙h) + b_c)`, `h' = h + z⊙(c − h)`.

- U and W are dense, or GSTT: `U = Σ_k L_k ⊗ R_k` with `h = a·b`, optionally with G
  groups as in the document.
- The decoder may either evaluate the Kronecker form or materialise U as integers
  (products of two quantized integers, summed over k, fit in int16 or int32).

**Output.** `y = Q(O h)`, then `logit = E y + b_o` with the embedding tied. The restricted
softmax and the exp2 table are unchanged. The output frequencies go to coder0's range
coder, one instance per lane, combined with the u16 length prefixes.

**Integer decoder, bit-exact on any compiler or GPU:**

| quantity | integer form |
|---|---|
| weights | int8; each matrix's real step becomes a fixed-point multiplier and shift (int32), or a power-of-two step if that costs nothing (to measure) |
| accumulators | int32; worst case 112·127·127 < 2²⁴, so float lanes stay exact as well |
| pre-activations | 512 levels at 1/32, clipped to [−8,8); sigmoid and tanh from 512-entry tables (outputs u8/256 and s8/128) |
| state | int8/128; `h' = h + ((z·(c−h) + 128) >> 8)`, `r⊙h` requantized the same way |
| lane start | every lane starts from the learned `s0` (h bytes, stored) |

The rounding rule must be identical in the training simulation and in the decoder:
`floor(x + 1/2)` in both (the prototype rounds half to even).

**Mapping to a GPU.** At each step, the L lanes need:

- one gather (`E[c]`);
- one int8 GEMM, (L×112)·(112×240);
- table lookups;
- one GEMM each for `O` and for the logits;
- an exp2 table lookup, a prefix sum over A, then the range-coder step, one thread per
  lane.

Many segments can run at once with grouped GEMM, each segment with its own weights.

## 4. Training

**Loss.** `bits(data) + λ·bits(model)` with λ = 1. The model bits come from a
two-sided geometric code per matrix, fitted to the current integer levels, plus 7 bits
per bias and 16 per step. On real weights this estimate is within 0.7% of the adaptive
coder.

**Quantization.**

- Quantization-aware training from step 0, with a straight-through estimator on
  rounding.
- A learned log2 step per matrix.
- Activations fake-quantized exactly as in §3.

**Optimizer.** Adam (0.9, 0.99), gradient-norm clip at 1, learning rate 1.2e-2 with 200
warm-up steps, cosine decay to 1%.

**Unrolling.** Truncated BPTT over windows of T = 32, with the state carried between
windows. The lanes are the batch, and they are the same chunks the decoder will use.

**Budget.** 9 min gives 192.6K (lr 6e-3); 25 min gives 189.7K, and the curve is still falling
(about 2.5K over the last 250 s, which is partly the end of the cosine schedule). A GPU
turns this budget into seconds. Its spare width can go to more epochs, to several seeds,
or to a hyperparameter sweep run in parallel.

## 5. Steps and checkpoints

| step | work | acceptance |
|---|---|---|
| **A** | Integer R-GSTT decoder and encoder in gstt (C++, 16-lane SIMD as now), static mode, lanes = chunks. First load the weights trained by `rnn_probe.py`. | Round trip passes; real archive ≤ 190.3K; integer and simulated data differ by < 0.1%. |
| **B** | C++ trainer: BPTT over T = 32, Adam, quantization-aware training plus the rate term, threads over lanes. Model size estimate for segmentation set to about 18K. | Reproduces ≤ 190.0K in ≤ 30 min on 4 threads. |
| **C** | Margin; each item is switched on only if it measures better: C1–C5 below. | ≤ 188.5K. |
| **D** | CUDA: batched decode kernel and training kernel. | GPU decode bit-identical to CPU; throughput reported. |
| **E** (optional) | Adaptive models shared by all lanes (§6). | Measured −3.1K. |

Margin items for step C:

| item | change | effect |
|---|---|---|
| C1 | More training, best of N seeds | est. −1..−2K |
| C2 | GSTT U and W (h144, K≈10, G≥1), compared at equal epochs (it is better per epoch, see §2) | est. −1..−3K |
| C3 | Rate-distortion-optimised rounding after training: greedy or Hessian-diagonal re-rounding of each weight, minimising data + model bits | est. −0.5..−1.4K, 3–8% of the model |
| C4 | Embedding rows quantized with a step that depends on symbol frequency (fine for frequent symbols, coarse for rare ones) | est. −0.1..−0.5K |
| C5 | Weight-coder contexts (row/column scale) | at most −0.3K, measured oracle |

Projection: step A ≈ 190.1K, then ≈ 185–188K after step C, then ≈ 182–185K with step E.

## 6. Optional, parallel-friendly adaptation

All lanes read and update **one shared** set of adaptive tables. The prediction at step
t sees what every lane coded before step t, and the updates of step t are applied
afterwards in one batch. On a GPU that is a scatter-add. With count-based state
(n0, n1 integer adds) the result does not depend on the order of the updates, so it
stays deterministic. Unlike per-chunk adaptive models, this does not degrade with the
lane count:

| measurement (`proto/lockmix.cpp`, ideal code lengths, float mixer) | 1 lane | 64 lanes | 256 lanes | 1024 lanes |
|---|---|---|---|---|
| shared adaptive models alone (orders 0–6, match model, mixer, APM) | 196,305 | 196,358 | 196,599 | 197,590 |
| GRU h80 e32 alone | — | 171,484 | 171,811 | — |
| GRU h80 e32 + shared models | — | **168,343** | **168,774** | — |

This is an extension, not the main line. It needs integer mixing and a deterministic
reduction.

## 7. Quantization and weight coding: what is settled

**Settled:**

- **Weight grid.** Linear integers with a learned real step per matrix and the rate in
  the loss. The document's power-of-two grids ({0,±1,±2}) lose about 0.45 bpc on SBT. On
  a GPU, int8 MACs are native, so power-of-two values gain nothing.
- **Precision follows each matrix's role, set by training.**

  | matrix | E | c_x | O | z_x | r_x | c_h | z_h | r_h |
  |---|---|---|---|---|---|---|---|---|
  | bits per weight | 5.41 | 4.77 | 4.67 | 3.97 | 3.96 | 3.79 | 3.30 | 3.08 |

  The embedding E is 23% of the model (6,048 weights, 4.1 KB).
- **The model gets smaller through structure.** Tied embedding and GSTT factorisation
  matter more than coder contexts: with GSTT everywhere the model is 12.9K, against 18.3K
  dense.
- **Quantization cost.** GRU h96 e24, 9 min, float against integer weights: 170,654
  against 173,930 data (+1.9%).

**Open (to measure):**

- power-of-two steps against fixed-point multipliers;
- clipping E to int8 (max |w| = 83);
- per-row steps;
- an untied embedding.

## 8. Next experiments that could change the plan

- A two-layer or residual recurrent stack.
- Embeddings of the last 2–4 bytes fed to the cell, instead of only the last one.
- A small attention or copy head over the lane's own history. It would do the match
  model's job without any adaptive state.
- Larger h with G > 1 groups.
- More files than book1wrt, so the plan is not tuned to one file. Segmentation must use
  the new model size (≈18K per segment).

## 9. Risks

- **Mismatch between simulation and integer decoder** (rounding, tables). Use the exact
  tables in the training forward pass.
- **CPU training time.** 362 epochs × 468,594 bytes × 35K MACs × 3 (forward and
  backward) ≈ 1.8·10¹³ MACs. At 20–40 GMAC/s on 4 threads that is an estimated 8–15 min
  for 190K.
- **Accounting.** Real coder overheads (range-coder flush, u16 lengths, header) total
  about 0.4K at 64 lanes and are included in "≈190.1K".

## Reproducing

`proto/` holds the tools that produced these numbers:

- `rnn_probe.py`: training and evaluation (needs JAX).
- `wstats.py`: weight statistics.
- `dump_probs.py`: the network's probabilities, as input for `lockmix`.
- `lockmix.cpp`: shared-table adaptive models.

Example run (the GRU h80 e32 result):

```bash
PYTHONPATH=<jax> OMP_NUM_THREADS=1 python3 proto/rnn_probe.py --data book1wrt --arch gru --h 80 --e 32 --T 32 --q 1 --aq 1 --lr 1.2e-2 --ep 2000 --secs 1500 --evl 1 --save gru80.pkl
```
