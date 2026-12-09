# pjpg: implementation plan

pjpg is a lossless JPEG recompressor. It is assembled from three existing code bases:

| Part | Taken from | What |
|---|---|---|
| JPEG parser, coroutine I/O | `jpegdet_013` | `pjpg0.inc`/`pjpg1.inc` marker parser, `tag_*.inc`, `entropy.inc`, `cinfo.inc`, `coro_fsm.pl`, Lib3 coroutines |
| Model framework, range coder, IDX | `ttf-2` | `rc.inc`, `rcio.inc`, `cm.inc`, `cmbase.inc`, `mapping.inc`, `fam.inc`, `famcfg.inc`, `err.inc`, `mem.inc`, `IDX/` tools |
| The model itself | `komla-jpeg -3` (`../komla-jpeg`, `MModel`) | block order, predictors, contexts, value binarisation, scan writer rules |

There is one model and one level (id 3). Nothing in this plan is implemented yet. Statements
about the three sources come from reading them; nothing from the two archives was compiled or
run. Points that still need a check are listed in section 15.

## 1. Scope

- Input is any file. JPEG images found in it are recoded; all other bytes go through a byte
  model. Decoding restores the input bit for bit.
- Recoded in version 1: SOF0, SOF1, SOF2 with Huffman coding, 8-bit samples, 1 to 4
  components, sampling factors 1 to 4, at most 10 blocks per MCU, restart markers in order,
  EOI present. This is the set komla-jpeg accepts.
- Everything else is stored through the byte model as a raw part: arithmetic coding, lossless,
  hierarchical, 12-bit, DNL, truncated or damaged images, and any image whose scans the scan
  writer does not reproduce exactly.
- Not in version 1: stripes, threads, speed levels, thumbnails coded as images (section 14, M8).

## 2. Directory layout

```
pjpg/
  PLAN.md
  gc.bat  mk.sh  Makefile
  pjpg.cpp              CLI and file drivers
  pjpg.inc              include list of the single translation unit
  Lib3/                 from jpegdet (superset of ttf-2's; the seven shared files are identical)

  jpeg_marker.inc  cinfo.inc
  pjpg0.inc  tag_APP0.inc tag_APP1.inc tag_APPn.inc tag_DHT.inc tag_SOF.inc tag_DQT.inc
             tag_DAC.inc tag_SOS.inc tag_DRI.inc tag_misc.inc
  coro_fsm.pl
  pjpg0j.inc            generated from pjpg0.inc, kept in the tree
  pjpg1.inc             parser coroutine (struct pjpg)
  entropy.inc           scan decoder, extended to keep coefficients and side information
  jwrite.inc            new: Huffman scan writer, included in struct pjpg like entropy.inc

  err.inc mem.inc cmbase.inc rcio.inc rc.inc cm.inc mapping.inc fam.inc famcfg.inc   from ttf-2
  jfam.inc  jfamcfg.inc new: value family (komla -3 shape) and its configuration class
  detmath.inc           new: exp and ln without libm (port of komla-jpeg's detmath)
  ols.inc               new: least-squares fits (port of ols_Ols*.inc)
  jpred.inc             new: DCT basis, fdct, idct, edge_pred, blend, track, quantizers
  famvars.inc           family list and variable structs
  lv3.inc  levels.inc   the level
  model.inc             Model<f_DEC, LV>: families, block coding
  coro.inc              PjCoro<f_DEC, LV>: archive, parts, drivers

  IDX/  idx2inc.pl opt.pl import.pl famtune.cpp ftune.py IDX-FORMAT.md   from ttf-2, unmodified
        l3/   nz.idx ne.idx sd.idx bin.idx ctl.idx family.inc            stock shape
        l3v/  ac.idx ed.idx dc.idx family.inc                            value shape
        l3p/  par.idx par.inc                                            predictor parameters
  MOD/l3/               generated <family>_h.inc and <family>_p.inc, kept in the tree
  test/                 rt.sh, planes dump, trace compare, damage, corpus list
```

Two template directories exist because `idx2inc.pl` reads one `family.inc` per directory and
the two family shapes need different templates. This keeps `idx2inc.pl` unmodified.

Names stay compatible with the tools: `Prefix H3_<family>`, variables `H_<family>_v`, classes
`C3_<family>` (stock) and `V3_<family>` (value), level struct `Lv3`. `famcfg.inc` and
`ftune.py` (name pattern `H\d+_([a-z0-9]+)_`) then work as they are.

Namespaces: the parser stays global as in jpegdet (`struct pjpg0`, `struct pjpg`), the
framework stays in `h264p`, the codec is in `pj` with `using namespace h264p`.

## 3. Build

Three generators run before the compiler. Their outputs are kept in the tree, so a plain
build needs only a C++ compiler.

| Step | Command | Output |
|---|---|---|
| preprocess | `$CXX -x c++ -E -P pjpg0.inc -o pjpg0i.inc` | one flat file |
| FSM | `perl coro_fsm.pl` (reads `pjpg0i.inc`) | `pjpg0j.inc` |
| IDX | per family: `( cd IDX/<dir> && IDX_NOCONST=<0 or 1> perl ../idx2inc.pl <f>.idx <UseNew> )` | `MOD/l3/<f>_h.inc`, `<f>_p.inc` |

`mk.sh` targets (same meaning as in ttf-2, plus `fsm`):

| Target | Does |
|---|---|
| `fsm` | preprocess and FSM steps |
| `mod` | IDX step for all families, shipping form (`Const 1`, UseNew 0) |
| `release` | `fsm`, `mod`, compile `pjpg` |
| `tuning` | IDX step with `Const 0`, UseNew 1 (`!MAP!` patterns in the binary), compile `pjpg-tune` |
| `check [FILE...]` | build tuning, release, release without AVX2; compress each file with all three; outputs must be byte-identical; decompress and compare |
| `dump DIR FILE...` | build with `-DH264P_DUMP`, write family dumps |
| `famtune` | build `IDX/famtune.cpp` against the tuning tables |

`gc.bat` does the same steps on Windows with clang, in the order of jpegdet's `gc.bat`:
optional IDX loop, delete `pjpg0i.inc pjpg0j.inc`, preprocess, `perl coro_fsm.pl`, compile.
`Makefile` compiles from the generated files without perl.

Compiler flags:

- From jpegdet: `-std=c++23 -fpermissive -Wno-format -I./Lib3 -static -flto`.
- From ttf-2: `-fwrapv -fno-exceptions -fno-rtti`, `PARCH ?= -march=x86-64-v3`.
- Changed: `-O3 -ffp-contract=off`, and no `-Ofast` or `-ffast-math`. The least-squares fits
  use doubles and the two directions are separate template instantiations; with fast-math the
  compiler may evaluate them differently and the decoder would diverge.
- 32-bit builds add `-msse2 -mfpmath=sse`.
- Linker stack size 8 MB on Windows (`-Wl,--stack,8388608`); see section 4.

Rules for edited sources:

- Code in `pjpg0.inc` and `tag_*.inc` must keep the shapes `coro_fsm.pl` accepts: at most one
  `coro2_get*()` per line, none inside a `for`/`while`/`if`/`switch` header, braced bodies.
- `MOD/` and `pjpg0j.inc` are build inputs. Edit the `.idx`, the templates and `pjpg0.inc`,
  never the generated files.

## 4. Coroutines

### 4.1 Objects

```
driver (pjpg.cpp)                       fread / fwrite loop, as ttf-2's drive()
  PjCoro<f_DEC, Lv3>                    the codec coroutine, one per direction
    : Model<f_DEC, Lv3> : tc_rc<f_DEC> : Rangecoder<f_DEC> : RcIo<...> : CoroIo : Coroutine
    owns  pjpg* jp                      encoder only: parses the source image
    owns  pjpg* jq                      both directions: walks the header blob
```

The driver sees only `PjCoro`. Yield codes are ttf-2's (`kYieldIn`, `kYieldOut`, `kYieldEnd`,
`kYieldFail`, `kYieldNote`, `kYieldStats`). The parser objects are inner coroutines that the
codec feeds and calls, the way jpegdet's outer parser drives its thumbnail parser:
`jp->feed(p, n); r = jp->coro_call(jp);`.

`jp` and `jq` are allocated with `coro_new` (each holds a 64 kB stack save area), never on the
stack.

### 4.2 Stack rule

Lib3 saves a coroutine's stack by copying it. The save area is `STKPAD` = 64 kB. Each
coroutine runs `STKPAD0` = 256 kB below the frame that first called it.

- The codec may yield to the driver only from its own frames. `before_yield()` in `rcio.inc`
  already raises an error if the live stack exceeds `STKPAD`.
- While an inner coroutine is running, the codec must not yield. Therefore code running inside
  `jp` or `jq` never calls codec I/O (`get`, `put`, range coder, model).
- Anything that needs both parser state and codec I/O runs as a plain member call on the
  codec's stack, with the parser coroutine suspended. This applies to the scan writer:
  `jq->enc_scan(host)` is an ordinary call.
- Block work arrays (`cur`, neighbours, `lc`, `cc`, `pc8`, `pr8`, least-squares inputs, the
  7 x 8 prediction table) are model members, not locals.
- Machine stack depth: driver, codec (256 kB lower), parser (256 kB lower again). Thumbnail
  recursion in the parser is off (`f_thumb_spans = 0`), so the depth is fixed.

### 4.3 Parser changes for the inner role

- `f_entropy` gets a third value: 0 skip scans, 1 decode scans (jpegdet), 2 yield
  `PJPG_SCAN` after each SOS header and continue with the bytes that follow when called again.
- Hooks used for `jp`: `f_quiet = 1`, `f_stop_at_eoi = 1`, `f_bail_on_err = 1`,
  `f_stop_at_soi2 = 1`, `f_entropy = 1`, capture on.
- Hooks used for `jq`: `f_quiet = 1`, `f_entropy = 2`. The whole blob is fed in one piece
  with `f_quit = 1`.
- New records: `scan_span` per scan (`pos` first byte after the SOS segment, `end` offset of
  the marker that ended the scan, component list, `Ss`, `Se`, `Ah`, `Al`, restart interval).
- `pjpg1.inc` yields `PJPG_QUIT` or `PJPG_ERR` as now; `at()` after `PJPG_QUIT` with
  `f_stop_at_eoi` is the offset just past EOI.

## 5. JPEG layer

### 5.1 Scan decoder (`entropy.inc`)

jpegdet's decoders check a scan and keep only a bitmap of nonzero coefficients. Changes:

- Store coefficients: `i16` planes in natural order, one per component, sized in whole MCUs.
  Progressive scans are applied as libjpeg does (DC first and refinement, AC first with
  `<< Al`, AC refinement with correction bits). Wraparound follows `i16`.
- Record side information per scan into a memory log:
  - the padding bits at each byte alignment (before each restart marker and at the scan end);
  - for progressive AC scans, at each block that ends its band, whether the end-of-band run
    was closed there (`eobrun == 0` after the block);
  - the bytes between the end of the entropy data and the next marker.
- Limits: total blocks at most 2^22 (as komla-jpeg), planes mapped with `tc_map`.
- The arithmetic decoders stay in the file but are not used for capture in version 1.

### 5.2 Scan writer (`jwrite.inc`)

New code; jpegdet has no encoder. It is a port of komla-jpeg's `format_m_encode_scan.inc` and
the `m_encode_seq`, `m_encode_dc`, `m_encode_ac_first`, `m_encode_ac_refine`,
`m_emit_eobrun`, `m_end_of_band` functions, using `cinfo` and the derived Huffman tables.

```
template<class Host> int pjpg::enc_scan( Host& h );
   h.put(byte)            output byte
   h.pad(n)               n padding bits, 1..7
   h.eob_end(rule)        1 if the run closes at this block; rule = what libjpeg would do
   h.tail()               emits the bytes after the last flush
```

Rules are libjpeg's: byte stuffing, restart markers every restart interval counted modulo 8,
end-of-band runs flushed at 0x7FFF and before restart markers. `eob_end` is asked only where
the encoder had a choice (komla-jpeg's `free` condition); elsewhere the answer is forced.

Three hosts use the same writer:

| Host | `put` | decisions |
|---|---|---|
| verify (encoder) | compares with the source bytes | read from the log |
| code (encoder) | discards | read from the log and coded with family `sd` |
| restore (decoder) | codec output | decoded with family `sd` |

### 5.3 A JPEG part

- Blob: all bytes from SOI through EOI except the scan spans `[pos, end)`.
- Planes: the coefficients.
- Side information: the decisions the writer asks for, in the order it asks.

Regeneration: feed the blob to `jq`; at each `PJPG_SCAN` copy the blob bytes consumed so far
to the output, then call `jq->enc_scan(host)`; at `PJPG_QUIT` copy the rest.

The decoder walks the blob twice: once before the coefficients, with scans skipped, to get the
frame geometry and which blocks and bands the scans cover; once to write.

### 5.4 Acceptance and verification

The range coder stream is one run and cannot be taken back. So the encoder decides before it
codes anything of a part:

1. `jp` parses the candidate. It must end with `PJPG_QUIT`, no fatal error, a supported frame
   (section 1), every scan decodable.
2. Build the blob. Run regeneration with the verify host over the captured planes.
3. If every byte matches and the log is consumed exactly, the part is a JPEG part. Otherwise
   the bytes are raw.

The verify pass runs the same writer code the decoder runs. The model codes every `i16`
value (section 7.4), so there is no later failure path.

### 5.5 Finding parts

- The encoder scans the input for `FF D8 FF`. Bytes before a candidate are raw.
- A candidate is parsed from its SOI. While `jp` asks for input, the codec reads more input
  (this may yield to the driver, which is allowed here) and appends it to the buffer `src`.
- Accepted: the part covers `[SOI, EOI]`; the search continues after EOI. Data after EOI,
  including a following image, is handled by the same loop. This replaces komla-jpeg's nested
  trailers with a flat list.
- Rejected: all bytes the attempt consumed become raw and the search continues after them.
  This keeps the scan linear. With `f_bail_on_err` a wrong candidate is given up at its first
  fatal error, so few bytes are consumed.
- Exception: if the parser stopped at a second SOI (`f_stop_at_soi2`), the search resumes at
  that SOI, not after it.

## 6. Archive format

```
"PJPG"  version = 1  level = 3          6 plain bytes
range coder bytes:
  repeat
    ctl(F_PART, kind)                   0 end, 1 raw chunk, 2 JPEG image
    kind 1: ctl(F_RAWLEN, n - 1)        n = 1..65536, then n bytes with family bin
    kind 2: ctl(F_BLOBLEN, n)           then n bytes with family bin (sect = segment class)
            coefficients                section 7.1
            side information            coded while the writer runs (section 5.2)
  CRC-32 of the input                   4 bytes with rc_Byte
  rc_Quit
```

- One model state and one range coder run for the whole archive. There are no stripes.
- The decoder checks the CRC and `input_done()`.
- The format is frozen only after milestone M6 (section 14).

CLI: `pjpg c [-v] IN OUT`, `pjpg d [-v] IN OUT`, `pjpg t IN` (compress, decompress in memory,
compare). `pjpg a OUT IN` is accepted as an alias of `c`, so that `IDX/opt.pl` runs unmodified.

## 7. Model

The reference for every formula in this section is `../komla-jpeg` (`model_MModel*.inc`,
`model_Plane.inc`, `ols_Ols*.inc`, and `ALGORITHMS.md`). Names below are komla-jpeg's.

### 7.1 Coding order

Components one after another; blocks in raster order; per block:

1. `nz77`: number of nonzero coefficients in the 7 x 7 interior (family `nz`).
2. Interior coefficients in zigzag order until `left == 0` (family `ac`).
3. Edge 0 (first row, predicted from the block above): count (family `ne`), then the seven
   coefficients (family `ed`). Edge 1 (first column, from the block to the left): same.
4. DC residual against `pred_dc` (family `dc`).
5. Store the block's state.

Blocks outside what the scans cover (`dc_coded`, `ac_coded`, `dc_w`, `dc_h`, `ac_w`, `ac_h`)
code nothing for that part and stay zero, as in komla-jpeg.

### 7.2 Families

| Family | Shape | Codes | Rows deep (ND) |
|---|---|---|---|
| `nz` | stock `tc_fam`, `tree(f, 6, v)` | interior count 0..49 | 64 |
| `ne` | stock, `tree(f, 3, v)` | edge count 0..7 | 8 |
| `ac` | value | interior coefficient | 16 |
| `ed` | value | edge coefficient | 16 |
| `dc` | value | DC residual | 16 |
| `sd` | stock, single decisions | side information | 2 |
| `bin` | stock, ttf-2's `bin` with its match model | blob, raw chunks, tail bytes | as ttf-2 |
| `ctl` | stock, ttf-2's `ctl` | part kinds and lengths | as ttf-2 |

komla-jpeg shares its 16 tables between interior, edge and DC values and separates them by
hash seed. Here each of the three has its own tables.

### 7.3 Value shape (`jfam.inc`)

`tc_fam` cannot hold komla-jpeg's shape (its asserts allow at most 10 counters, 1 or 3 mixers,
0 or 2 APMs). `jv_fam<f_DEC, C>` is a second family template built from the same `cm.inc`
parts.

```
struct jvx { int c[16]; int m[3]; int s[2]; int z; };

void make( const V& D, jvx& X );          generated from the .idx
void select( const jvx& X );              row bases, prefetch
void param( int pred8, int pmu8, int ps8, int spred8 );
int  value( int v, int may_be_zero );     codes or decodes one value
```

Per decision at slot `n` (0..15):

| Element | Definition |
|---|---|
| counters | 16 tables of `cm_cnt`, row = index `c<i>` (direct if Volume <= 2^h, else `tc_hrow`), 16 counters per row = one cache line |
| distance counter | table `Z`: `(z * 24 + dbucket(d)) * 16 + n`, `d` = distance from prediction to the decision's threshold |
| sign counter | table `G`: `dbucket(spred8) * 8 + min(mb(close), 7)` |
| inputs | 24 (`TC_MIXN`): 16 counters, distance (or sign) counter, bias 256, `pin`, `pin2`, 4 zero |
| mixers | four `cm_mix<24>`: rows `m0`, `m1`, `m2`, and 16 buckets of `pin`; each times 16 slots |
| final mixer | inputs: the four mixer outputs and bias; rows `m0 * 16 + n` |
| APMs | three `cm_apm`: rows `s0`, `s1`, and 32 buckets of `pin`; each times 16 slots |
| output | `p = (bw0*pf + bw1*a0 + bw2*a1 + bw3*a2 + 8) >> 4`, start 4, 4, 4, 4 |

- One probability per counter, not `cm_cnt2`'s two: `cm_mix<N>` is exact in its AVX2 path only
  for N <= 32, and 20 inputs already need N = 24.
- All inputs are stretched P(bit = 0), the framework's convention. komla-jpeg uses P(bit = 1);
  the parametric inputs are computed for the complementary event.
- Mixer learning: `cm_mix::upd(bit, lr, mb)` with the framework's per-row count boost. This
  replaces komla-jpeg's global boost over the first 4000 blocks.
- Hashed rows have no collision check, as in komla-jpeg.

### 7.4 Value binarisation

As `MModel::value`:

| Slot | Decision |
|---|---|
| 0 | value != 0 (skipped when the value cannot be zero) |
| 1 | sign |
| 2..9 | exponent, unary: slot `2 + min(e, 7)` |
| 10 | mantissa bit, exponent 1 |
| 11, 12, 13 | mantissa, exponent 2: first bit; second bit by the first |
| 14, 15 | mantissa, exponent >= 3: first bit; all others |

Changes against komla-jpeg, so that every value is codable:

- The exponent loop runs to 15 steps (komla-jpeg: 14, then "overflow, store the file").
- `pred_dc` is clamped to `i16`. The DC residual is then within 16 bits.

### 7.5 Parametric inputs

Per value the caller gives a centre `pmu8` and a scale `ps8` in 1/8 quantization steps.
`pin` uses a logistic distribution, `pin2` a Laplace distribution, as `cdf`, `mass`,
`stretch_ratio`, `set_param` in komla-jpeg. Tables (16-bit squash, `lap[i] =
round(exp(-i/256) * 65536)`) are built with `detmath.inc`, not libm.

| Family | `pred8` | `pmu8`, `spred8` | `ps8` |
|---|---|---|---|
| `ac` | luma `2 * wavg`, chroma `px` | `pls` | `max(ls_err * psn / 64, 2)`, psn = 16 |
| `ed` | `pls` | `pls` | `max(econf * psn / 64, 2)`, psn = 12 |
| `dc` | `pdc - 8 * pred_dc` | same | `max(econf * psn / 64, 2)`, psn = 12 |

### 7.6 Predictors (`jpred.inc`, `ols.inc`)

Ported without change:

- Quantizers `mb`, `nzb`, `pb`, `dbucket`, `r8`, `clip`; `blend` (weights `2^40 / (e*e + 16)`);
  `track` (`err += (4 * min(|e8|, 2^20) - err) >> 4`).
- Integer DCT basis, `fdct`, `idct`, `edge_pred` (plain and extrapolated continuity).
- Chroma from luma: `lc` = DCT of the co-located luma pixels at chroma resolution; scales
  from the neighbours' `cfl` sums plus `gcfl / 8`; `pc8`, `pr8`; `has_cc` for the third
  component.
- Least squares (`Ols`): doubles, normal equations with forgetting `1 - 1/4096`, ridge 64,
  Cholesky solve every 32 updates, start weights 0.5, 0.5. Fits: 2 x 49 interior (`ls_feats`,
  at most 44 inputs), 2 x 2 x 8 edge (`edge_ls_feats`), 2 DC (10 inputs).
- Interior: `pls` from the fit, `ls_err`, `wavg`, `npr`, `spr`.
- Edges: seven predictions per coefficient `{p1, p2, 8*nb, 8*side, pc8, pr8, pls}`, blended
  with `edge_err`.
- DC: `dp[0..5]` (boundary continuity from above and left, plain and extrapolated; median of
  the neighbours' DC; fit), blended with `dc_err`; `spread`.

### 7.7 State per plane

komla-jpeg keeps all block state for a stripe. Without stripes that would be up to 2^22
blocks, so:

| State | Kept for |
|---|---|
| coefficients | whole image (the scan writer needs them) |
| `nz77` | whole luma plane (chroma reads it), `u8` per block |
| `nze`, `eerr`, `border`, `mask`, `act`, `cfl`, `dcres` | previous and current block row |
| luma pixels (`pix`) | not stored; recomputed with `idct` from the stored luma coefficients when a chroma block needs them |
| `gcfl`, `edge_err`, `dc_err`, `ls_err`, fits | per class, as komla-jpeg |

The recomputed pixels equal the stored ones because both come from the same integer function
of the final coefficients.

### 7.8 Side information, bytes, control values

- `sd`: padding flag "all ones" per flush, raw padding bits otherwise, `eob_end`, tail flag.
  Tail length goes through `ctl`, tail bytes through `bin`.
- `bin`: ttf-2's family and match model. `sect` is the segment class (0 raw, 1 APPn/COM,
  2 DQT, 3 DHT, 4 SOF/SOS/DRI, 5 tail), `pos` the capped offset in the segment. A small
  marker tracker in the codec maintains both for the blob.
- `ctl`: fields `F_PART`, `F_RAWLEN`, `F_BLOBLEN`, `F_TAILLEN`.

### 7.9 Deliberate differences from komla-jpeg -3

| Item | komla-jpeg -3 | pjpg |
|---|---|---|
| Probability | 16 bits, P(1) | 12 bits (`CM_PBITS`), P(0) |
| Counter | 22-bit probability, 10-bit count | `cm_cnt` (16 + 16); komla's counter is the fallback, see M4 |
| Tables | 16 shared, hashed by seed | 16 per value family, direct where they fit |
| Mixer boost | global, first 4000 blocks | per row, by count |
| Final probability | mean of 4 | weighted, start equal |
| Stripes | 2^17 blocks, model reset | none |
| Trailers | nested | flat part list |
| Large values | file stored | coded |
| Byte model | `BModel` | ttf-2's `bin` |
| Unsupported image inside a file | whole file stored | that image raw, the rest coded |

## 8. IDX declarations

### 8.1 Conventions

- A variable is a small integer class. Wide quantities are reduced in the model with
  komla-jpeg's quantizers; the `.idx` then starts with the identity pattern (all ones) over
  the classes. The optimizer can merge classes by clearing ones.
- Small raw counts keep their raw range and get komla-jpeg's quantizer as the starting
  pattern. `nzb` over 0..49 is `1!111111010010001000010000001` (thresholds 0..5, 7, 10, 14,
  19, 26), written `nzb` below. `min(v, 7)` is `1!1111111`, written `m7`; `min(v, 3)` is
  `1!111`, written `m3`.
- Contexts that differ by class use variables that are zero for the other class (prefix `l`
  luma, `x` chroma), so one index covers both.
- Every Volume must stay below 2^31. The largest below is 72,328,704.
- Signed classes: `pb(v)` is 0..30 with zero at 15; `clip(v, 8) + 8` is 0..16;
  `clip(r8(v), 15) + 16` is 1..31.

### 8.2 `ac`

Variables (`H_ac_v`):

| Var | Value | Range |
|---|---|---|
| `j` | position in the interior zigzag order | 0..48 |
| `kz` | zigzag index `>> 3` | 0..7 |
| `cls` | 0 luma, 1 chroma | 0..1 |
| `left` | nonzero coefficients still to come | 1..49 |
| `nz` | `nz77` | 1..49 |
| `nzd` | `min(nz77 - left, 31)` | 0..31 |
| `wavg` | `mb(wavg)` | 0..15 |
| `c1`, `c8` | `mb(abs(c1))`, `mb(abs(c8))` | 0..15 |
| `s1`, `s8`, `s9` | `clip(c1, 8) + 8`, same for `c8`, `c9` | 0..16 |
| `sa`, `sl`, `sal` | `clip(va, 8) + 8`, same for `vl`, `val_al` | 0..16 |
| `pls` | `pb(pls)` | 0..30 |
| `plr` | `clip(r8(pls), 15) + 16` | 1..31 |
| `lsc` | `lsconf` | 0..7 |
| `act` | `mb(act)` | 0..15 |
| `run` | `min(run, 15)` | 0..15 |
| `lrem`, `lrun` | luma: `mb(rem)`, `min(run, 15)`; chroma 0 | 0..11, 0..15 |
| `xpx`, `xleft` | chroma: `pb(px)`, `left`; luma 0 | 0..30, 0..49 |
| `lta`, `ltl`, `lleft` | luma: `tail_a`, `tail_l`, `left`; chroma 0 | 0..7, 0..7, 0..49 |
| `xpc`, `xpr` | chroma: `pb(pc8)`, `pb(pr8)`; luma 0 | 0..30 |
| `aa`, `al` | `mb(act_a)`, `mb(act_l)` | 0..15 |
| `pc` | `clip(prev_c, 8) + 8` | 0..16 |
| `lnz` | `mb(last_nz)` | 0..15 |
| `nb` | `mb(abs(va) + abs(vl))` | 0..15 |
| `cc` | `mb(abs(c1) + abs(c8))` | 0..15 |

Indices:

| Index | Factors | Volume |
|---|---|---|
| `c0` | `j`, `left:nzb`, `wavg`, `cls` | 18,816 |
| `c1` | `j`, `c1`, `c8`, `left:m7`, `cls` | 200,704 |
| `c2` | `j`, `pls`, `wavg`, `lsc:m3`, `cls` | 194,432 |
| `c3` | `j`, `nz`, `nzd`, `cls` | 156,800 |
| `c4` | `j`, `plr`, `left:nzb`, `lsc`, `cls` | 291,648 |
| `c5` | `j`, `act`, `left:nzb`, `cls` | 18,816 |
| `c6` | `j`, `cls`, `lrem`, `lrun`, `xpx`, `xleft:nzb` | 6,999,552 |
| `c7` | `j`, `run`, `left:nzb`, `cls` | 18,816 |
| `c8` | `j`, `sa`, `sl`, `sal`, `cls` | 481,474 |
| `c9` | `j`, `s1`, `s8`, `s9`, `cls` | 481,474 |
| `c10` | `j`, `cls` | 98 |
| `c11` | `j`, `cls`, `lta`, `ltl`, `lleft:nzb`, `xpc`, `xpr` | 72,328,704 |
| `c12` | `j`, `aa`, `al`, `left:nzb`, `cls` | 301,056 |
| `c13` | `j`, `pc`, `lnz`, `run`, `cls` | 426,496 |
| `c14` | `j`, `nb`, `cc`, `left:nzb`, `cls` | 301,056 |
| `c15` | `j`, `pls`, `left:nzb`, `lsc`, `cls` | 291,648 |
| `m0` | `cls` | 2 |
| `m1` | `j`, `cls` | 98 |
| `m2` | `left:nzb`, `wavg:m3` | 48 |
| `s0` | `j`, `cls` | 98 |
| `s1` | `wavg`, `left:nzb` | 192 |
| `z` | `kz` | 8 |

A zero flag is not coded when `left == rem` (`may_be_zero = 0`).

### 8.3 `ed`

Variables (`H_ed_v`):

| Var | Value | Range |
|---|---|---|
| `ei` | `edge * 7 + i - 1` | 0..13 |
| `edge`, `cls` | | 0..1 |
| `left`, `cnt` | nonzeros still to come on this edge; this edge's count | 1..7 |
| `pbl` | `pb(pbl)` | 0..30 |
| `pbr` | `clip(r8(pbl), 15) + 16` | 1..31 |
| `pbq` | `clip(pbl >> 2, 63) + 64` | 1..127 |
| `p1`, `p2`, `pn`, `ps` | `pb` of each | 0..30 |
| `r1`, `r2` | `clip(r8(p1), 15) + 16`, same for `p2` | 1..31 |
| `conf` | `min(mb(econf >> 5), 7)` | 0..7 |
| `lconf` | `min(mb(ea + el), 15)` | 0..15 |
| `inn`, `sin` | `mb(abs(inner))`, `clip(inner, 8) + 8` | 0..15, 0..16 |
| `svn` | `clip(vn, 8) + 8` | 0..16 |
| `nz` | `nz77` | 0..49 |
| `act` | `mb(act)` | 0..15 |
| `an` | `mb(act_a)` on edge 0, `mb(act_l)` on edge 1 | 0..15 |
| `lpbl`, `lact` | luma: `pb(pbl)`, `mb(act)`; chroma 0 | 0..30, 0..15 |
| `xpx`, `xpbl` | chroma: `pb(px)`, `pb(pbl)`; luma 0 | 0..30 |

Indices:

| Index | Factors | Volume |
|---|---|---|
| `c0` | `ei`, `pbl`, `conf`, `left`, `cls` | 55,552 |
| `c1` | `ei`, `p2`, `p1`, `cls` | 26,908 |
| `c2` | `ei`, `pbl`, `inn`, `cls` | 13,888 |
| `c3` | `ei`, `pn`, `ps`, `cls` | 26,908 |
| `c4` | `ei`, `nz:nzb`, `cnt`, `left`, `cls` | 21,504 |
| `c5` | `ei`, `pbl`, `lconf`, `cls` | 13,888 |
| `c6` | `ei`, `cls`, `lpbl`, `lact`, `xpx`, `xpbl` | 13,346,368 |
| `c7` | `ei`, `pbr`, `conf`, `left`, `cls` | 55,552 |
| `c8` | `ei`, `svn`, `sin`, `cls` | 8,092 |
| `c9` | `ei`, `pbq`, `cls` | 3,556 |
| `c10` | `ei`, `lconf`, `conf`, `cls` | 3,584 |
| `c11` | `ei`, `r1`, `r2`, `cls` | 26,908 |
| `c12` | `ei`, `pbl`, `an`, `left`, `cls` | 111,104 |
| `c13` | `ei`, `pn`, `pbl`, `left`, `cls` | 215,264 |
| `c14` | `ei`, `svn`, `pbl`, `cls` | 14,756 |
| `c15` | `ei`, `act`, `conf`, `nz:nzb`, `cls` | 43,008 |
| `m0` | `edge`, `cls` | 4 |
| `m1` | `ei`, `cls` | 28 |
| `m2` | `pbl` halved (`1!010101010101010101010101010101`) | 16 |
| `s0` | `pbl`, `cls` | 62 |
| `s1` | `pbl`, `conf:m3` | 124 |
| `z` | `conf` | 8 |

A zero flag is not coded when `left == 8 - i`.

### 8.4 `dc`

Variables (`H_dc_v`):

| Var | Value | Range |
|---|---|---|
| `cls` | | 0..1 |
| `spread` | `mb(spread)` | 0..15 |
| `conf` | `min(mb(econf >> 5), 15)` | 0..15 |
| `nav` | `min(navail, 3)` | 0..3 |
| `ctxr` | `mb(abs(ra) + abs(rl))` | 0..15 |
| `sra`, `srl` | `clip(ra, 8) + 8`, `clip(rl, 8) + 8` | 0..16 |
| `nz` | `nz77` | 0..49 |
| `nze` | `nze_total` | 0..14 |
| `act` | `mb(act)` | 0..15 |
| `xlact` | chroma: `mb(lact)`; luma 0 | 0..15 |
| `frac` | `pdc - 8 * pred_dc + 4` | 0..8 |
| `d0`..`d4` | `clip(r8(dp[n]) - pred_dc, 15) + 16` | 1..31 |
| `aal` | `mb(act_a + act_l)` | 0..15 |

Indices:

| Index | Factors | Volume |
|---|---|---|
| `c0` | `spread`, `conf`, `nav`, `cls` | 2,048 |
| `c1` | `ctxr`, `conf`, `cls` | 512 |
| `c2` | `spread`, `ctxr`, `cls` | 512 |
| `c3` | `sra`, `srl`, `cls` | 578 |
| `c4` | `nz:nzb`, `nze`, `cls` | 360 |
| `c5` | `act`, `spread`, `cls` | 512 |
| `c6` | `cls`, `conf`, `xlact` | 512 |
| `c7` | `frac`, `conf`, `cls` | 288 |
| `c8` | `d4`, `conf`, `cls` | 992 |
| `c9` | `d2`, `d3`, `cls` | 1,922 |
| `c10` | `d0`, `d1`, `cls` | 1,922 |
| `c11` | `spread`, `cls` | 32 |
| `c12` | `aal`, `conf`, `cls` | 512 |
| `c13` | `spread`, `nz:nzb`, `cls` | 384 |
| `c14` | `frac`, `spread`, `cls` | 288 |
| `c15` | `ctxr`, `act`, `cls` | 512 |
| `m0` | `cls` | 2 |
| `m1` | `cls` | 2 |
| `m2` | `spread` | 16 |
| `s0` | `cls`, `conf` | 32 |
| `s1` | `ctxr`, `cls` | 32 |
| `z` | `conf:m7` | 8 |

`m1` repeats `m0` because komla-jpeg does; a richer selector is a tuning candidate.

### 8.5 `nz` and `ne`

Stock shape, `FC_NC 6`, `FC_NMIX 1`, `FC_NAPM 2`, `bw` 8 (komla-jpeg averages the mixer output
and one APM). Counters `a`..`e` are komla-jpeg's five count contexts; `h` is spare. `m` is its
mixer selector, `f` its APM context. Indices `w`, `t`, `n`, `g` have Volume 1.

`nz` variables: `pred` 0..49, `nza` and `nzl` (`min(.., 31)`), `lnz` 0..49, `lact` (`mb`),
`cls`, `ha`, `hl`, `hb` (`ha && hl`), `nal`, `nar` 0..49, `npr` 0..49, `spr` (`mb`).

| Index | Factors | Volume |
|---|---|---|
| `a` | `pred`, `cls` | 100 |
| `b` | `nza`, `nzl`, `cls` | 2,048 |
| `c` | `lnz`, `lact`, `cls`, `ha`, `hl` | 6,400 |
| `d` | `nal`, `nar`, `cls` | 5,000 |
| `e` | `npr`, `spr`, `pred:nzb`, `cls` | 19,200 |
| `h` | `pred:nzb`, `npr:nzb`, `ha`, `hl`, `cls` | 1,152 |
| `m` | `cls`, `hb` | 4 |
| `f` | `pred:nzb`, `cls` | 24 |
| `s` | `pred`, `cls` | 100 |

`ne` variables: `edge`, `cls`, `nz` (`nz77`), `nbc` (neighbour's count 0..7), `hn`, `npred`
0..7, `spred` (`mb`), `nzt` (first edge's count, 0 on edge 0), `act` (`mb`).

| Index | Factors | Volume |
|---|---|---|
| `a` | `edge`, `nz:nzb`, `nbc`, `hn`, `cls` | 768 |
| `b` | `edge`, `npred`, `spred`, `cls` | 512 |
| `c` | `edge`, `nbc`, `npred`, `cls` | 256 |
| `d` | `edge`, `nzt`, `nz:nzb`, `cls` | 384 |
| `e` | `edge`, `act`, `npred`, `cls` | 512 |
| `h` | `edge`, `nbc`, `nzt`, `hn`, `cls` | 512 |
| `m` | `edge`, `cls` | 4 |
| `f` | `edge`, `npred:m3` | 8 |
| `s` | `edge`, `npred`, `cls` | 32 |

### 8.6 `sd`, `bin`, `ctl`

- `sd`: `FC_NC 4`, `FC_NMIX 1`, `FC_NAPM 0`. Variables `kind` (0 padding flag, 1 padding bit,
  2 `eob_end`, 3 tail flag), `aux` (padding: bit count; `eob_end`: libjpeg's rule; else 0),
  `hist` (last two decisions of this kind), `sk` (scan kind 0..4).
- `bin`, `ctl`: ttf-2's `.idx` files with the prefix changed to `H3_`.

### 8.7 Numbers

Value families (per family; names after the template):

| Number | Start | Meaning |
|---|---|---|
| `r0`..`r15` | 255 | counter count limit |
| `mw0`..`mw15` | 0 | counter target margin |
| `rZ`, `mwZ` | 255, 0 | distance and sign counters |
| `lr`, `mb` | from ttf-2's `num` family | mixer rate and boost, four mixers |
| `lrf`, `mbf` | from ttf-2 | final mixer |
| `rS0`..`rS2` | rate 7 | APM limits |
| `q0`..`q2` | 33 | APM interpolation points |
| `bw0`..`bw3` | 4 | output weights, sum 16 |
| `psn` | 16 (`ac`), 12 (`ed`, `dc`) | parametric scale numerator |
| `! h0`..`h15` | 16 | log2 rows of hashed tables, frozen |

Stock families use the Numbers of ttf-2's template with its starting values.

### 8.8 `par`

A module without tables (`IDX/l3p/par.idx`, template `par.inc`) that makes the predictor
constants tunable Numbers: fit window 4096, ridge 64, solve interval 32, nonzero threshold 8,
blend constant 16, `track` shift 4, `gcfl` weight shift 3, `gcfl` decay shift 4. All frozen
(`!`) until M5.

## 9. Exactness

The decoder must repeat the encoder's arithmetic exactly, on every build.

- Integer code: `-fwrapv`.
- Doubles (fits): only `+ - * /`, `sqrt`, `round`, `fabs`, `isfinite`; `-ffp-contract=off`; no
  fast-math; SSE2 arithmetic.
- No libm transcendental function at run time. Tables come from `detmath.inc`.
- `cm.inc` builds its stretch and squash tables with libm `exp()`. Different C libraries may
  round differently. M0 compares a checksum of these tables across glibc, MinGW and musl
  builds. If they differ, the one `exp` call is replaced by `detmath`'s (a marked local
  change to `cm.inc`). The checksum stays as a start-up self-test either way.
- AVX2 and plain paths, tuning and shipping builds, GCC and Clang, Linux and Windows must
  produce identical archives (`mk.sh check` plus a cross-compiler run in `test/`).

## 10. Memory and speed

Estimates from the Volumes above, with `cm_cnt` at 4 bytes and 16 counters per row:

| Item | Size |
|---|---|
| `ac` tables | about 52 MB (12 hashed at 2^16 rows, 4 direct) |
| `ed` tables | about 32 MB (13 direct, 3 hashed) |
| `dc` tables | under 1 MB |
| `nz`, `ne` | about 13 MB, under 1 MB |
| `bin` | as ttf-2 |
| fits | about 2 MB |
| coefficients | 128 bytes per block |
| per-row state | proportional to image width |

Tables are mapped with `tc_map` (no reserve); only touched pages cost memory. komla-jpeg -3
uses 68 MB of model memory per stripe.

Reference results of komla-jpeg -3 (this repository, Clang build):

| File | Size | komla-jpeg -3 |
|---|---|---|
| `A10.jpg` | 842,468 | 625,807 |
| `big_420.jpg` | 1,410,319 | 819,382 |
| `a10_prog_420.jpg` | 168,524 | 130,327 |

Speed reference: `big_420.jpg` 4.89 s compress, 4.82 s decompress. Targets are in section 14.

## 11. Tuning

- Whole codec: `perl IDX/opt.pl corpus-list pjpg-tune` flips pattern bits in the tuning
  binary and measures the total compressed size; `export.!!!` then `import.pl` write the
  result back into the `.idx`. Slow at this codec's speed, but needs nothing new.
- Per family: ttf-2's dumps and `famtune` replay one family without the rest of the codec.
  Stock families work as they are. Value families need a new dump record `V`: the variable
  struct, `pred8`, `pmu8`, `ps8`, `spred8`, `may_be_zero`, the value. `famtune.cpp` gets a
  branch that replays `jv_fam::value` from it. `ftune.py` is unchanged.
- Predictor constants (`par`) cannot be tuned from dumps; they need the whole codec.
- Order: `ac` first (most of the output), then `ed`, `dc`, `nz`, `ne`, then `bin`.

## 12. Tests

| Test | Checks |
|---|---|
| `test/rt.sh` | round trip of the corpus, all builds; archives identical across builds |
| planes | coefficient planes equal komla-jpeg's `decode_scans` output (dump tool that includes `../komla-jpeg/komla-jpeg.cpp` with `KJ_NO_MAIN`) |
| writer | regeneration equals the source for every corpus image; decision log consumed exactly |
| trace | predictor values (`pls`, `pbl`, `pdc`, counts) equal komla-jpeg -3 block by block, on images of one stripe |
| damage | bytes flipped, cut, inserted in JPEGs (as `../komla-jpeg/tests/damage.py`): round trip holds |
| archive damage | damaged archives: no crash, error reported |
| stack | deepest yield depth reported with `-v`; must stay under `STKPAD` |
| sanitizers | UBSan build; ASan needs the two stack copies in `coro3b.inc` exempted (section 15) |
| Windows | MinGW build under wine: same archives |

Corpus: the komla-jpeg test set plus files with several images, images inside other data,
progressive images with all scan types, restart intervals, non-interleaved scans, sampling
variants, one to four components.

## 13. Risks

| Risk | Handling |
|---|---|
| A yield while a parser coroutine is running corrupts the stack | rule in 4.2; `before_yield()` check; stack test |
| Libm differences change the tables | section 9 |
| `cm_cnt` at count limit 255 cannot move by less than 1/65536 per step, so very skewed decisions adapt worse than with komla-jpeg's counter | measured in M4; fallback is a 32-bit counter type in `jfam.inc` |
| 12-bit probabilities cost bits on skewed decisions | same floor as komla-jpeg's clamp (1/4096); measured in M4 |
| The scan writer does not reproduce an encoder's choices | that image is stored raw; counted in tests |
| Separate tables per value family learn slower than shared ones on small images | measured in M4; sharing by a common index space is possible |
| Fits dominate the time | M6 |
| jpegdet sources may need changes to build with GCC or on Linux | M0 |

## 14. Milestones

Each ends with a round trip of the corpus in the three builds of `mk.sh check`.

| # | Content | Exit condition |
|---|---|---|
| M0 | Tree, build scripts, generators, Lib3, framework files. Codec with raw parts only (`bin`, `ctl`, CRC). Table checksum compared across C libraries. | Archives identical across builds; lowest C++ standard that builds all sources is known |
| M1 | `jp` inside the encoder; coefficient capture for sequential and progressive scans; scan spans; side-information log | Planes equal komla-jpeg's on the corpus |
| M2 | `jwrite.inc`; blob; `jq` with `PJPG_SCAN`; verify host | Regeneration equals the source for all supported corpus images |
| M3 | JPEG parts in the archive; `jv_fam` and its template; `nz`, `ne`, `sd`; blocks coded with constant predictions | Round trip; unsupported and damaged images fall back to raw |
| M4 | Predictors, fits, all contexts of section 8 | Trace test passes; total size within 0.5 % of komla-jpeg -3; counter type decided |
| M5 | Dumps for value families, `famtune` branch, tuning runs | Total size at or below komla-jpeg -3 |
| M6 | Speed: AVX2 mixer path, vectorised fit update, prefetch, fixed summation order shared by both paths | Same archives from AVX2 and plain builds; not slower than komla-jpeg -3; format frozen |
| M7 | Damage and archive-damage tests, sanitizer runs, Windows build, `README.md`, format description | All tests of section 12 pass |
| M8 | Optional: thumbnails as nested parts (jpegdet's `thumb_span`), arithmetic-coded images (needs a QM encoder), 12-bit, coefficient shift for images whose last refinement scans are missing | separate decisions |

M6 changes the summation order of the fits' dot products (four partial sums), which changes
results in the last bit. The trace test against komla-jpeg therefore belongs to M4 and is
replaced by a size comparison afterwards.

## 15. Open points

1. Whether jpegdet's sources compile unchanged with GCC and Clang on Linux, and at which C++
   standard. ttf-2 builds as C++11; jpegdet's `gc.bat` uses C++23 with `-fpermissive`.
2. The exact input offset jpegdet reports for a scan's end when fill bytes precede the next
   marker; it defines the scan span and the tail bytes.
3. Rejected candidates: all consumed bytes become raw. An image embedded in a rejected one
   is then missed. A bounded rescan is the alternative.
4. Table sizes (`h` = 16 everywhere) follow komla-jpeg's cap for one stripe. Without stripes
   larger tables may pay for large images.
5. `nz` and `ne` start in komla-jpeg's shape (one mixer). The stock family's three mixers are
   a one-line change to try in M5.
6. ASan reads the stack redzones during Lib3's stack copy. A test-only exemption of the two
   copy loops is needed, or sanitizer coverage stays UBSan plus valgrind.
7. Licence texts for the files taken from the two archives.
