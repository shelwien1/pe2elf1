# pjpg: implementation plan

pjpg is a lossless JPEG recompressor. It is assembled from three existing code bases:

| Part | Taken from | What |
|---|---|---|
| JPEG parser, coroutine I/O | `jpegdet_013` | `pjpg0.inc`/`pjpg1.inc` marker parser, `tag_*.inc`, `entropy.inc`, `cinfo.inc`, `coro_fsm.pl`, Lib3 coroutines |
| Model framework, range coder, IDX | `ttf-2` | `rc.inc`, `rcio.inc`, `cm.inc`, `cmbase.inc`, `mapping.inc`, `fam.inc`, `famcfg.inc`, `err.inc`, `mem.inc`, `IDX/` tools |
| The model itself | `komla-jpeg -3` (`../komla-jpeg`, `MModel`) | block order, predictors, contexts, value binarisation, scan writer rules |

There is one model and one level (id 3). The plan is implemented; where the implementation
departs from it, section 16 says how and why. Results are in `README.md`.

Implementation rules:

- Integer arithmetic only. The codec has no `float` or `double`, neither at run time nor at
  start-up. Where komla-jpeg uses doubles (the least-squares fits), pjpg uses fixed point
  (section 7.10). Integers are at most 64 bits wide; no `__int128`.
- Tables that need `exp`, `log` or `cos` are written by a separate generator program, which
  may use floating point, and are committed as constants (`tables.inc`).
- C++20 syntax, compiled with `-fno-exceptions -fno-rtti`, C library only: no C++ standard
  library headers and no C++ runtime library at link time.

## 1. Scope

- Input is any file. JPEG images found in it are recoded; all other bytes go through a byte
  model. Decoding restores the input bit for bit.
- Recoded in version 1: SOF0, SOF1, SOF2 with Huffman coding, 8-bit samples, 1 to 4
  components, sampling factors 1 to 4, at most 10 blocks per MCU, restart markers in order,
  EOI present. This is the set komla-jpeg accepts.
- Added by M8 (section 14, archive version 2): 12-bit samples, arithmetic coding (SOF9,
  SOF10), progressive images whose last refinement scans are missing (coefficients coded
  shifted), and images inside an image's APPn segments (thumbnails) coded as images.
- Added after M8 (section 16, archive version 3): Huffman-coded images that the end of the
  input cuts short inside a scan, or after a scan before the marker that follows it, recoded
  up to the cut.
- Added after that (section 16, archive version 4): lossless images (SOF3, Huffman-coded),
  as camera raw files hold them, their samples coded by a model of their own; cut short too,
  as the other cut images.
- Added after that (section 16, archive version 5): Motion JPEG frames, whose scans take the
  standard Huffman tables without a DHT; a lossless image's samples read in rows the
  compressor picks (Canon's slices).
- Added after that (section 16, archive version 6): the quantization tables of an image that
  does not define them (a TIFF's JPEG strips: its JPEGTables, a tables-only stream, holds
  them), given by the archive; and (no format change) damaged images recoded up to the
  damage.
- Added after that (section 16, archive version 7): parts that continue earlier ones (a
  TIFF's strips and tiles of one image), the row above a part's first and the column left of
  its first taken from them.
- Added after that (section 16, archive version 8): images that take the image before as
  context (Motion JPEG's frames, a burst's photographs), its blocks moved by a motion the
  compressor finds.
- Added after that (section 16, archive version 9): images that take one of their shape
  but another size or form before them (or that they are inside) as context, its pixels
  resampled to their size (a camera's preview and photograph, its thumbnail).
- Added after that (section 16, archive version 10): JPEG-LS images (T.87: SOF55, LSE),
  lossless ones, their samples coded as a lossless JPEG image's.
- Added after that (section 16, archive version 11): lossless images (SOF3 or JPEG-LS)
  that take the frame before them, and the one before that, as context (a DICOM file's
  frames).
- Added after that (section 16, archive version 12): JPEG-LS images cut short, recoded up
  to the cut (their whole lines), and so damaged ones up to the damage.
- Added after that (section 16, archive version 13): images inside base64 or hex text (an
  email's attachments, data URIs, XMP thumbnails, RTF pictures): the text decoded, its bytes
  coded as parts in its place, and written again.
- Added after that (section 16, archive version 14): an input of 8 MB or more cut, where an
  image starts, into segments that are archives of their own, made and read in threads.
- Added after that (section 16, archive version 15): komla-jpeg -3's value contexts beside
  pjpg's tuned ones; the archive's first plane of 4,096 blocks or more of each index (luma,
  each chroma plane) takes, for itself and the later ones, the set that took fewer bits over
  its first rows.
- Changed after that (section 16, archive version 16): only a plane quantized finely (its 63
  AC steps summing to 800 or less) runs that trial or takes the other set.
- Added after that (section 16, archive version 17): in a sequence (frames that take the
  frame before as context), both sets learn the first six frames of each index, and each
  value family takes, for the next frames, the set that coded the last of them in fewer bits.
- Added after that (section 16, archive version 18): near-lossless JPEG-LS images (NEAR
  above 0, interleaved any way): the model keeps T.87's state as its decoder and
  codes each sample as its steps on the lattice T.87 allows there, and in a run whether it
  ends.
- Added after that (section 16, archive version 19): an image stored on its side by its
  EXIF orientation (5 to 8: a camera's portrait photograph) is coded transposed.
- Added after that (section 16, archive version 20): an image whose frame declares 0 lines,
  its height given by a DNL segment after its first scan, is recoded.
- Added after that (section 16, archive version 21): an arithmetic-coded image cut short or
  damaged is recoded up to the cut or the damage, as a Huffman-coded one is.
- Added after that (section 16, archive version 22): a damaged image's damaged stretches of
  scan data (each from where it goes bad to the restart marker or the marker after it) kept
  as they are, in gaps, and the rest of the image recoded, where that leaves fewer bytes as
  they are than the cut at the damage.
- Added after that (section 16, archive versions 23 to 25): a gap in a Huffman-coded scan
  without restart markers (sequential, a progressive first scan, or since version 24 a
  progressive AC refinement scan) may end inside the scan, where its data decodes whole to
  the scan's end (or to its next gap) again, rather than at the scan's end; since version
  25 one in a scan with DC values resumes with the DC predictions the image's DC values give
  across it, and the compressor realigns a scan that damage left out of step without
  failing (its data running out MCUs short) and takes an SOI inside a scan's data with no
  marker after it for the damage's data, not a second image.
- Everything else is stored through the byte model as a raw part: hierarchical images,
  DNL ones cut before their DNL segment or with it elsewhere, lossless ones arithmetic-coded or with a component in two scans, JPEG-LS ones
  subsampled or with restart markers, images cut short elsewhere (inside a header
  segment), and any
  image whose scans the scan writer does not reproduce exactly, but for a damaged one's
  scans up to the damage or around it (section 16: recoded as cut short there, or with
  gaps).
- Not part of the design: stripes (one model state runs through the archive, section 6),
  threads, and speed levels (one model, level 3). Every recoded image, of any kind, goes
  through that model.
- komla-jpeg -3 is the reference for size and speed on what it supports. It does not support
  arithmetic-coded, 12-bit, lossless or JPEG-LS images, so pjpg's results on them are measured against
  the input, not against komla-jpeg. It does not support cut images either (it codes them as bytes): on
  them pjpg's archives are compared, its speed is not.

## 2. Directory layout

```
pjpg/
  PLAN.md  README.md
  COMPARE.md            version 52 against paq8px, Lepton, packJPG and JPEG XL
  gc.bat  mk.sh  Makefile
  pjpg.cpp              CLI and file drivers
  pjpg.inc              include list of the single translation unit
  Lib3/                 from jpegdet (superset of ttf-2's; the seven shared files are identical)

  jpeg_marker.inc  cinfo.inc
  pjpg0.inc  tag_APP0.inc tag_APP1.inc tag_APPn.inc tag_DHT.inc tag_SOF.inc tag_DQT.inc
             tag_DAC.inc tag_SOS.inc tag_DRI.inc tag_misc.inc tag_LSE.inc (JPEG-LS parameters)
  coro_fsm.pl
  pjpg0j.inc            generated from pjpg0.inc, kept in the tree
  pjpg1.inc             parser coroutine (struct pjpg)
  entropy.inc           scan decoder, extended to keep coefficients and side information
  jwrite.inc            new: Huffman scan writer, included in struct pjpg like entropy.inc
  jls.inc               new: JPEG-LS scans, decoded and written (section 16), included
                        from entropy.inc

  err.inc mem.inc cmbase.inc rcio.inc rc.inc cm.inc mapping.inc fam.inc famcfg.inc   from ttf-2
  jfam.inc  jfamcfg.inc new: value family (komla -3 shape), both counter types, configuration class
  tables.inc            written by tools/gentab.cpp, kept in the tree: tables from exp, log, cos
  ols.inc               new: fixed-point least-squares fits (section 7.10)
  prior.inc             written by IDX/prior.py (./mk.sh prior), kept in the tree: the
                        model's trained start (version 29; learnt again whole for
                        version 70, section 16)
  iccdict.inc           new: ICC profiles JPEG images often carry, the model's dictionary
                        (versions 30 and 31) and the match model's start for others
                        (version 34, section 16)
  metaprime.inc         new: XMP's boilerplate, the match model's start for an input that
                        holds XMP (version 32, section 16)
  md5.inc               new: MD5, an ICC profile's ID (version 33, section 16)
  jpred.inc             new: fdct, idct, edge_pred, blend, track, quantizers
  famvars.inc           family list and variable structs
  lv3.inc  levels.inc   the level
  model.inc             Model<f_DEC, LV>: families, block coding
  coro.inc              PjCoro<f_DEC, LV>: archive, parts, drivers

  IDX/  idx2inc.pl opt.pl import.pl famtune.cpp ftune.py IDX-FORMAT.md   from ttf-2, unmodified
        prior.py                                                   new: writes prior.inc
        l3/   nz.idx ne.idx sd.idx bin.idx ctl.idx family.inc            stock shape
        l3v/  ac.idx ed.idx dc.idx family.inc                            value shape
        l3p/  par.idx par.inc                                            predictor parameters
  MOD/l3/               generated <family>_h.inc and <family>_p.inc, kept in the tree
  tools/gentab.cpp      table generator; uses floating point; not part of the codec
  test/                 rt.sh, planes dump, trace compare, damage, corpus list,
                        ols_ref.inc (floating-point reference fits, test build only)
```

The ttf-2 framework files are taken as they are, with two marked changes that remove their
only floating point:

- `cm.inc` builds its squash table with `exp()` on doubles at start. The table becomes a
  constant from `tables.inc`.
- `fam.inc` sums `-log2(p)` in doubles for the `-v` statistics. It becomes a Q16 cost table
  and `u64` sums.

The jpegdet sources contain no floating point.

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
| `tables` | build `tools/gentab` with the host compiler and rewrite `tables.inc`; run only when a table's definition changes |
| `ref` | test build with the floating-point reference fits (`-DPJ_REF_FLOAT`, section 7.10) |

`gc.bat` does the same steps on Windows with clang, in the order of jpegdet's `gc.bat`:
optional IDX loop, delete `pjpg0i.inc pjpg0j.inc`, preprocess, `perl coro_fsm.pl`, compile.
`Makefile` compiles from the generated files without perl.

Language and flags:

- `-std=c++20 -fwrapv -fno-exceptions -fno-rtti -nostdinc++`, linked with `-nostdlib++` and
  without libm. This is how `../komla-jpeg` is built, minus `-lm`.
- Also `-O3 -I./Lib3 -static -flto -Wno-format`, `PARCH ?= -march=x86-64-v3`.
- Headers: C and platform headers only (`stdio.h stdlib.h string.h stdint.h stddef.h stdarg.h
  setjmp.h errno.h limits.h inttypes.h time.h`; `sys/mman.h unistd.h` or `windows.h io.h`;
  `immintrin.h` for the AVX2 path). Both archives already include nothing else, except
  `math.h` in ttf-2, which is dropped.
- C++20 features that need no library are free to use: `constexpr` and `consteval` tables,
  concepts for the scan writer's host interface, designated initializers, `[[likely]]`.
- Not used, because they need the C++ runtime: exceptions, RTTI, `new` and `delete`
  (`mem_alloc` and `tc_map` instead), function-local statics with dynamic initialization.
- The codec has no floating point, so floating-point options do not affect the output.
- Linker stack size 8 MB on Windows (`-Wl,--stack,8388608`); see section 4.
- The reference builds differ: jpegdet's `gc.bat` uses C++23 with `-fpermissive`, ttf-2's
  `Makefile` uses C++11. M0 makes the taken sources compile as C++20.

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

`jp` and `jq` are allocated with `coro_new` (each holds a 256 kB stack save area), never on the
stack.

### 4.2 Stack rule

Lib3 saves a coroutine's stack by copying it. The save area is `STKPAD` = 256 kB (64 kB until
an unoptimised build's 106 kB, section 16; an optimised build's codec copies out 8 kB, and
only the pages a yield reaches are touched). Each coroutine runs `STKPAD0` = 256 kB below
the frame that first called it.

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
- Limits: total blocks at most 2^22 (as komla-jpeg; 2^24 since archive version 48, a lossless
  image's samples 2^28 as before), planes mapped with `tc_map`.
- The arithmetic decoders stay in the file; as built (M8) an arithmetic-coded scan is
  captured through capturing versions of them (`cap_ar_mcu_*`, libjpeg's `jdarith.c`), which
  log nothing.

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
the encoder had a choice (komla-jpeg's `free` condition); elsewhere the answer is forced. As
built (M8), an arithmetic-coded scan is written by a port of libjpeg's `jcarith.c`
(`enc_scan_ar`), which makes no choices: its host sees only `put` and `tail`.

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
"PJPG"  version = 41  level = 3          6 plain bytes
range coder bytes:
  size class                            (as built, section 16) 4 bits at probability 1/2
  meta                                  (version 32) 1 bit at probability 1/2: the match
                                        model starts with metaprime.inc's text too
  iccp                                  (version 34) 1 bit at probability 1/2: the match
                                        model starts with iccdict.inc's profiles too
  repeat
    ctl(F_PART, kind)                   0 end, 1 raw chunk, 2 JPEG image, 3 cut JPEG image,
                                        4 JPEG image kept for the next (version 8;
                                          a lossless one, version 11),
                                        5 JPEG image kept as pixels (version 9),
                                        6 text: base64 or hex (version 13),
                                        7 gaps: the next part's (version 22)
    kind 1: ctl(F_RAWLEN, n - 1)        n = 1..65536, then n bytes with family bin
    kind 2: ctl(F_BLOBLEN, n)           then n bytes with family bin (sect = segment class);
                                        where FF D8 is inside an APPn payload,
                                        ctl(F_NEST, 0 or a nested image's length - 2,
                                        or version 47 the segment's rest + 1: one to
                                        its end that the end cuts short);
                                        a frame of 0 lines takes the height of the
                                        DNL segment the blob holds after the first
                                        scan (version 20, section 16)
            coefficients                section 7.1
            nested images               each as kind 2's contents (a cut one's as kind
                                        3's), without nesting (M8)
            side information            coded while the writer runs (section 5.2)
    kind 3:                             as kind 2, the blob ending with the cut scan's SOS
                                        segment; after the blob, ctl(F_TAILLEN, the cut
                                        scan's whole MCUs); that scan's tail is the rest
                                        of the input (version 3, section 16; a JPEG-LS
                                        image's, its whole lines' samples, version 12;
                                        an arithmetic-coded image's, version 21)
            after the blob (and kind 3's MCUs), per quantization table the
            image's scans use but it does not define, ctl(F_QT): 0 none, 1 the
            one given last for its slot, 2 a new one: ctl(F_DQT) a standard
            one, or 0 and ctl(F_QTVAL, value - 1) 64 times (version 6, section 16)
            then, in an image not lossless (nor cut, before version 20), ctl(F_TR, 1 if it is
            coded transposed: its planes' blocks (x, y) as (y, x), their
            coefficients (u, v) as (v, u), its sizes, sampling factors and
            tables so; a part kept before it so too) (version 19, section 16)
            before the coefficients, where a part kept has the image's form,
            ctl(F_STA, distance back of the part above, 0 none), where the
            last part has its form and height, ctl(F_STL, 1 if it is to the
            left) (version 7, section 16)
            then, where the part kept (kind 4) has the image's form,
            ctl(F_TMP, 1 if its blocks are context), and if 1 the motion:
            ctl(F_MVX, 2v or -2v - 1), ctl(F_MVY, ...), v in quarter luma
            pixels (version 8, section 16); or, where the part kept is of
            kind 5 and has as many components (or either is gray),
            ctl(F_TMP, 1 if its pixels resampled are context), and if 1
            ctl(F_KERN, the kernel); then, in a part of kind 5,
            ctl(F_KEEPS, s): its pixels are kept reduced 2^s times
            (version 9, section 16)
            a lossless image (version 4, section 16): a kind 2 or 3 part whose
            samples take the coefficients' place: per group of components coded
            together, ctl(F_LLPER, period - 1), ctl(F_LLROW, the row's samples
            less those of the rows they are read in; version 5), ctl(F_LLZERO, the low bits
            zero in every sample), ctl(F_LLBITS, the precision less those less
            the bits the samples use), then the samples (of a cut one, those the
            scans reached); before them, where the lossless image kept has
            its planes, ctl(F_TMP, 1 if its samples are context) (version 11)
            a JPEG-LS image (version 10): a kind 2 part as a lossless image's,
            its scans' side information the padding bits of each scan's last
            byte and its tail; a near-lossless one (version 18) without
            F_LLPER, F_LLROW and F_LLZERO (n, by lines 1; the row; 0), each
            sample its steps on T.87's lattice, in a run whether it ends
    kind 7: then a part of kind 2 to 5  that part's image has gaps (version 22, section 16):
                                        after its blob (and kind 3's MCUs), ctl(F_GAPS,
                                        n - 1), then per gap, in order, ctl(F_GAPSCAN, its
                                        scan less the gap before's), ctl(F_GAPMCU, its first
                                        MCU less the MCU the gap before resumes at, in the
                                        same scan, else less 0), ctl(F_GAPRUN, the MCUs it
                                        skips - 1), then (version 23) if its scan may
                                        resynchronise (Huffman-coded, no restart interval,
                                        sequential, a progressive first scan or, version
                                        24, a progressive AC refinement scan)
                                        ctl(F_GAPRS, 0, or 1 and the bits of the byte its
                                        data resumes in that come before), then (version
                                        25) if 1 and the scan has DC values (sequential, or
                                        a progressive DC first scan) per component of the
                                        scan ctl(F_GAPDC, 2v, or -2v - 1 if v < 0), v the
                                        DC prediction it resumes with; where the writer
                                        reaches it, ctl(F_GAPLEN, n) and its n bytes with
                                        family bin (sect = tail)
    kind 6: ctl(F_TEXTLEN, D - 1),      D the text's bytes; its form: (((((L * 256 + ind) *
            ctl(F_TEXTFORM, form)       2 + tab) * 8 + enc) * 8 + eol) * 2 + pad), L its
                                        lines' length (0: one line), ind the spaces (tab:
                                        tabs) that start each line after the first, enc
                                        base64, its URL alphabet, hex in lower or upper
                                        case, base64 with "\/" for '/', eol what ends its
                                        lines (LF, CR LF, CR, "&#xA;", "&#10;", "\n",
                                        "\r\n"), pad base64's '=' padding; then parts of
                                        kinds 1 to 5 whose output is its D bytes, from
                                        which the decoder writes the text (version 13,
                                        section 16)
  CRC-32 of the input                   4 bytes with rc_Byte
  rc_Quit                               (as built: the trailing 0xFF bytes left off)

stored (as built, section 16):
"PJPG"  version = 41  level = 0          then the input, then its CRC-32 (4 bytes, LE)

segmented (version 14, section 16):
"PJPG"  version = 41  level = 0x80       then N (4 bytes, LE), N times a segment's input
                                        and archive lengths (8 bytes each, LE), then the
                                        N archives, each a whole archive (level 3 or
                                        stored) of its segment
```

- One model state and one range coder run for the whole archive (a segmented archive's:
  for each segment).
- The decoder checks the CRC and `input_done()`.
- The format is frozen after milestone M5 (section 14) as version 1. M8 made version 2
  (coefficient shift, nested images), cut images version 3, lossless images version 4,
  Motion JPEG frames and a lossless image's rows version 5, the tables of an image that does
  not define them version 6, parts that continue earlier ones version 7, images with the
  image before as context version 8, images with one of another size as context version
  9, JPEG-LS images version 10, lossless images with the frame before as context version
  11, cut JPEG-LS images version 12, base64 and hex text version 13, segmented archives
  version 14, two sets of value contexts version 15, their trial only in a plane quantized
  finely version 16, both sets over a sequence's first frames version 17, near-lossless
  JPEG-LS images version 18, images coded transposed version 19, DNL images version 20, cut
  arithmetic-coded images version 21, gaps in damaged images version 22, resynchronising
  gaps version 23, in refinement scans too version 24, DC predictions at resynchronising
  gaps version 25, libjpeg's scan headers named version 26, fill bytes before restart markers
  and 16-bit quantization tables named version 27, ICC profiles' curves and tables coded as
  differences version 28, the model's trained start version 29, known ICC profiles coded
  against them version 30, Apple's Display P3 among them version 31, the match model
  starting with XMP's boilerplate for an input that holds XMP version 32, an ICC profile's
  ID computed where it is the profile's MD5 version 33, the match model starting with the
  known profiles for an input with another version 34, the lossless model's predictions on
  the differences between components version 35, its prediction corrected by the mean of its
  errors in its context version 36, its blend's weights from its predictions' errors at the
  samples around too version 37, and at the components before's samples at the pixel, a
  mosaic's from its colour's row above version 38, two predictions more, from fits of the
  others, version 39, a JPEG image's predictions' errors at the blocks around too version 40,
  those errors scaled by the block's own so far version 41, its edges' and DC's blends
  weighing their predictions by their errors' fourth powers version 42, its edge values'
  centres moved toward their blends and its DC values' to their fit's, and its fits
  forgetting at a rate by set, version 43, a lossless residual's centre the faster stacking
  fit's prediction and its scale widened by their distance, and a luma interior value's
  distance contexts the fit's prediction's, version 44, its value families' and fits' trained
  start learnt again on that model, version 45, in a camera's mosaic its lossless residual's
  centre a learnt fraction of the way to that fit's, version 46, a nested image that its
  segment's end cuts short recoded as a cut one, version 47, images of up to 2^24 blocks,
  version 48, the image kept of other quantization as context, its pixels requantized, and
  through a tone curve, version 49, the image kept moved tile by tile, version 50; the
  decoder reads versions 1 to 49 too, without what came later.

CLI: `pjpg c [-v] [-t N] IN OUT`, `pjpg d [-v] [-t N] IN OUT`, `pjpg t [-v] [-t N] IN`
(compress, decompress in memory, compare; `-t`: the threads of a segmented archive). `pjpg a OUT IN` is accepted as an alias of `c`, so that `IDX/opt.pl` runs unmodified.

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
| counters | 16 tables, row = index `c<i>` (direct if Volume <= 2^h, else `tc_hrow`), 16 cells per row; cell type per table, see below |
| distance counter | table `Z`: `(z * 24 + dbucket(d)) * 16 + n`, `d` = distance from prediction to the decision's threshold |
| sign counter | table `G`: `dbucket(spred8) * 8 + min(mb(close), 7)` |
| inputs | 16 to 28 counter inputs, distance (or sign) counter, bias 256, `pin`, `pin2`; padded with zeros to NIN = 24 or 32 |
| mixers | four `cm_mix<NIN>`: rows `m0`, `m1`, `m2`, and 16 buckets of `pin`; each times 16 slots |
| final mixer | inputs: the four mixer outputs and bias; rows `m0 * 16 + n` |
| APMs | three `cm_apm`: rows `s0`, `s1`, and 32 buckets of `pin`; each times 16 slots |
| output | `p = (bw0*pf + bw1*a0 + bw2*a1 + bw3*a2 + 8) >> 4`, start 4, 4, 4, 4; from version 71 the weights by the slot's class (a zero, the sign, an exponent bit, a mantissa bit), `bw3` 16 less the others |
| updates | from version 71 the mixers' and the APMs' rounded; the mixers' rates (the first four's and the final one's) and the APMs' by the slot's class |

Counter types. Both are implemented, and each of the 16 tables declares its cell type with a
frozen Number `ty<i>`:

| `ty` | Cell | Bytes per row | Inputs |
|---|---|---|---|
| 0 | `cm_cnt` (ttf-2): 16-bit probability, 16-bit count, limit `r<i>`, margin `mw<i>` | 64 | 1 |
| 1 | `jv_cnt` (komla-jpeg): 22-bit probability and 10-bit count in a `u32`, rate `2 * 65536 / (2n + 3)`, limit `rk<i>` | 64 | 1 |
| 2 | both, updated side by side | 128 | 2 |

- `cm_mix<N>` is exact in its AVX2 path only for N <= 32. Four inputs are fixed, which leaves
  28 counter inputs, so at most 12 tables can have type 2.
- Start: type 1 everywhere, which is the reference model. M4 measures type 0 everywhere and
  type 2 on the tables where it gains most. The mix is then fixed per table.
- The distance and sign tables take a type the same way (`tyZ`).
- `jv_cnt` gives a 16-bit probability; its stretch input uses the top 12 bits.

Other points:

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
`stretch_ratio`, `set_param` in komla-jpeg. Both tables (16-bit squash, `lap[i] =
round(exp(-i/256) * 65536)`) are constants in `tables.inc`.

| Family | `pred8` | `pmu8`, `spred8` | `ps8` |
|---|---|---|---|
| `ac` | luma `2 * wavg` (version 44: `pls`), chroma `px` | `pls` | `max(ls_err * psn / 64, 2)`, psn = 16 |
| `ed` | `pls` | `pls` | `max(econf * psn / 64, 2)`, psn = 12 |
| `dc` | `pdc - 8 * pred_dc` | same | `max(econf * psn / 64, 2)`, psn = 12 |

### 7.6 Predictors (`jpred.inc`, `ols.inc`)

Ported from komla-jpeg. All of it is integer there already, except where noted:

- Quantizers `mb`, `nzb`, `pb`, `dbucket`, `r8`, `clip`; `blend` (weights `2^40 / (e*e + 16)`);
  `track` (`err += (4 * min(|e8|, 2^20) - err) >> 4`).
- `fdct`, `idct`, `edge_pred` (plain and extrapolated continuity). The DCT basis
  `round(c(u) / 2 * cos((2x + 1) * u * pi / 16) * 8192)` is a constant table of 64 integers.
- Chroma from luma: `lc` = DCT of the co-located luma pixels at chroma resolution; scales
  from the neighbours' `cfl` sums plus `gcfl / 8`; `pc8`, `pr8`; `has_cc` for the third
  component. komla-jpeg computes the scale through a 128-bit product; here numerator and
  denominator are shifted right together until the product fits 64 bits.
- Least squares: the fits and features of komla-jpeg's `Ols`: 2 x 49 interior (`ls_feats`, at
  most 44 inputs), 2 x 2 x 8 edge (`edge_ls_feats`), 2 DC (10 inputs). komla-jpeg uses
  doubles; pjpg uses fixed point (section 7.10).
- Interior: `pls` from the fit, `ls_err`, `wavg`, `npr`, `spr`.
- Edges: seven predictions per coefficient `{p1, p2, 8*nb, 8*side, pc8, pr8, pls}`, blended
  with `edge_err`.
- DC: `dp[0..5]` (boundary continuity from above and left, plain and extrapolated; median of
  the neighbours' DC; fit), blended with `dc_err`; `spread`.
- Version 40 (section 16): each of those errors (`edge_err`, `dc_err`, `ls_err`) taken as the
  mean of itself and the prediction's error at the blocks around (`JLocErr`, `j_loc_mean8()`);
  version 41: the interior fit's, the edge's blended and the DC's blended error then scaled by
  the block's errors so far over those expected of them (`j_loc_scale()`); version 42: the
  edge's and the DC's blended prediction weighted by the squares of the blend's weights, its
  error widened by twice its distance from the one weighted by the weights (`j_blend4()`);
  version 43: an edge value's parametric centre `(pls + 3 * blend) / 4` and its error
  `(2 e + |pls - blend|) * 2 / 5` (e the blend's), a DC value's centre the fit's `dp[5]`, and the
  fits forgetting `A >> 7` (interior) and `A >> 5` (edges) at each solve (`fits_dec()`);
  version 44: a luma interior value's `pred8` (the distance contexts', and the sign's `cl`)
  the fit's `pls` rather than `2 * wavg` (`JPlane::lpd`).

### 7.7 State per plane

komla-jpeg keeps all block state for a stripe. Without stripes that would be up to 2^22
blocks (2^24 since version 48), so:

| State | Kept for |
|---|---|
| coefficients | whole image (the scan writer needs them) |
| `nz77` | whole luma plane (chroma reads it), `u8` per block |
| `nze`, `eerr`, `border`, `mask`, `act`, `cfl`, `dcres` | previous and current block row |
| `lerr` (version 40) | previous and current block row, 696 bytes a block (version 41) |
| luma pixels (`pix`) | not stored; recomputed with `idct` from the stored luma coefficients when a chroma block needs them |
| `gcfl`, `edge_err`, `dc_err`, `ls_err`, fits | per class, as komla-jpeg |

The recomputed pixels equal the stored ones because both come from the same integer function
of the final coefficients.

### 7.8 Side information, bytes, control values

- `sd`: padding flag "all ones" per flush, raw padding bits otherwise, `eob_end`, tail flag.
  Tail length goes through `ctl`, tail bytes through `bin`.
- `bin`: ttf-2's family and match model. `sect` is the segment class (0 raw, 1 APPn/COM,
  2 DQT, 3 DHT, 4 SOF/SOS/DRI, 5 tail), `pos` the capped offset in the segment. A small
  marker tracker in the codec maintains both for the blob. (As built, section 16: more
  variables for text and for noise, and a model of its own, `bm.inc`.)
- `ctl`: fields `F_PART`, `F_RAWLEN`, `F_BLOBLEN`, `F_TAILLEN`.

### 7.9 Deliberate differences from komla-jpeg -3

| Item | komla-jpeg -3 | pjpg |
|---|---|---|
| Probability | 16 bits, P(1) | 12 bits (`CM_PBITS`), P(0) |
| Counter | 22-bit probability, 10-bit count | that one, ttf-2's `cm_cnt`, or both, per table (7.3) |
| Fits | doubles, Cholesky | 64-bit fixed point (7.10) |
| `exp`, `cos` tables | computed at start | constants in `tables.inc` |
| 128-bit integers | in the chroma scale | none |
| Tables | 16 shared, hashed by seed | 16 per value family, direct where they fit |
| Mixer boost | global, first 4000 blocks | per row, by count |
| Final probability | mean of 4 | weighted, start equal |
| Stripes | 2^17 blocks, model reset | none |
| Trailers | nested | flat part list |
| Large values | file stored | coded |
| Byte model | `BModel` | ttf-2's `bin` variables, in a model of its own (`bm.inc`, section 16) |
| Unsupported image inside a file | whole file stored | that image raw, the rest coded |
| Value contexts | one set | two: pjpg's tuned ones (`ac`, `ed`, `dc`) and komla-jpeg -3's (`ah`, `eh`, `dh`), a plane's by a trial over its first rows where it is quantized finely, a sequence's frames by both learning its first six (section 16) |

### 7.10 Fixed-point least squares (`ols.inc`)

Same fits, features, update points and schedule as komla-jpeg's `Ols`. The arithmetic is
64-bit integer.

State of a fit with n inputs (n <= 44):

| Field | Type | Content |
|---|---|---|
| `A[i][j]`, i <= j | `i64` | sum of `x[i] * x[j]`, with forgetting |
| `b[i]` | `i64` | sum of `x[i] * y`, with forgetting |
| `w[i]` | `i32`, Q16 | weights; start `w[0] = w[1] = 0.5`, others 0 |

- Inputs and target are `i32`, saturated to +-32767. Units as in komla-jpeg: dequantized
  coefficients for interior and edge fits, 1/8 quantization steps for the DC fit; the
  constant input is 64.
- Predict: `pred = (sum(w[i] * x[i]) + 32768) >> 16`.
  - Interior and edge: `pls = clamp(rdiv(8 * pred, q), -10^6, 10^6)`, where `rdiv` rounds
    half away from zero.
  - Count predictor: `pr = min(abs(8 * pred) / q, 10^6)`.
  - DC: `dp[5] = pred`.
- Update with the coded value `y`: `A[i][j] += x[i] * x[j] - tdiv(A[i][j], 4096)`, same for
  `b`. `tdiv` truncates toward zero. This is komla-jpeg's forgetting factor `1 - 1/4096`.
- Solve every 32 updates: `NS` Gauss-Seidel sweeps over `(A + ridge * I) w = b`, starting
  from the current weights:

  ```
  s    = max(0, bits(max A[i][i]) - 30)             a then fits 31 bits
  a    = tdiv(A, 2^s);  a[i][i] += max(ridge >> s, 1)
  beta = clamp(tdiv(b, 2^s), -2^46, 2^46)
  per sweep, for i = 0 .. n-1:
      r    = (beta[i] << 16) - sum_j a[i][j] * w[j]
      w[i] = clamp(w[i] + r / a[i][i], -2^19, 2^19)
  ```

- Bounds: `|x| < 2^15`, so `|A|` and `|b|` stay below 2^42; `|a| < 2^31`; `|w| <= 2^19`;
  every sum stays below 2^63. No step relies on wraparound.
- Cost per coded coefficient: update n^2 / 2 multiply-adds, predict n, solve `NS * n^2 / 32`.
  Integer sums can be vectorised without changing the result.
- Alternative solver: LDL^T factorisation of `a` in 64-bit fixed point, then substitution.
  It solves exactly, as komla-jpeg does, at n^3 / 6 operations per solve.
- Start: `NS` = 2. The choice (number of sweeps, or LDL^T; forgetting per update or once per
  solve) is made in M4 by compressed size against floating-point reference fits. Those exist
  only in the test build (`test/ols_ref.inc`, `-DPJ_REF_FLOAT`), are checked against
  komla-jpeg by the trace test, and are deleted when the choice is made.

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
- A variable a new archive version adds to a value family's index (`ac`, `ed`, `dc`, `ls`), 0
  for the older versions, is the index's first: a context is its variables' digits, the first
  the most significant, and a small image's tables are capped and hashed (`jv_fam::cap()`), so
  only there does an older archive's context keep its value, and so its row. And a table is
  capped when its rows are more than the cap, so for the older versions `cap()` takes them
  divided by the new variable's values, as they were.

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

From version 68 (0 before; section 16), `orb`, the block's orientation so far: 0 where the
magnitudes coded on this position's side of the diagonal (`u > v` or `u < v`) are more than
twice those on the other side, 1 where they are less than half, 2 otherwise (on the diagonal,
or none coded yet); in `c0`, `c1`, `c2`, `c4` and `c7`.

From version 70 (0 before; section 16), `sur`, the block's surprise so far: its values' errors
so far (4 `abs(e8)` each, version 41's sums, which start from a quarter of the mean of the
blocks above's and to the left's) against the errors expected of them, 0 while the two sums
together are under 512, then 1 where the errors are under 13/16 of those expected, 2 under
twice, 3 more. In `a0` (2 classes: under twice or not) and `a1`, each its index's first, and
`m0` is `orb`, `sur` and `cls` (24 rows; `cls` alone before).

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
| `lpbl`, `lact` | luma: `pb(pbl)`, `mb(act)` (version 66: `mb(4 abs(v1) + 2 abs(v2) + 1)` of the two values before on the edge, 0 at its first); chroma 0 | 0..30, 0..15 |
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

From version 70 (section 16), `sur` (section 8.2) in `a0`, `a1` (3 classes: 0 and 1 one) and
the mixers' `m0` (its `edge` and `cls` tuned away: 4 rows, 1 before) and `m2` (by `pbl`).

From version 68 (0 before; section 16), `e2d`, the interior's extent along the edge in the two
rows or columns beside it (the place of its farthest nonzero, 0 none) less `i`, clipped to -3..3,
plus 3: in `c0`, and in `c11` with -3 and -2, 2 and 3 merged.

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

`m1` repeated `m0` because komla-jpeg does; from version 70 (section 16) `m1` is `gla` (below)
and `cls`, `m0` `sur` (section 8.2) and `cls`, and `a1` takes `sur` too.

From version 69 (0 before; section 16), `gla`, which side of the DC's prediction (`pdc`, in
1/8 steps) the DCs above and to the left are: 4 times above's plus left's, each 1 where
`8 dc - pdc` is below -4 (half a step), 2 above 4, 3 between, 0 no block; `gl2` the same with
`z = 8 max(1, spread >> 3)` for 4; `gd2` `gl2`'s of the DCs above left and above right. `gla`
in `c3`, `gl2` in `c8` and `c15`, `gd2` in `c5`, `c11` and `c12`, each its index's first; those
tables stay direct, their rows' bits raised (`h5`, `h8`, `h11`, `h12`, `h15` 10, 11, 7, 10, 11).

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

From version 67, three more (0 before; section 16): `r1`, the nonzeros of the interior's row or
column beside the edge, `sbc`, those of the block to the side on that edge, and `xcc`, a chroma
edge's those of the other component on it (each 0..7): `a` by `xcc` and `r1`, `b` by `r1`, `e`
and `i` by `xcc`, `k` by `sbc`. From version 68, `b` takes `br` in place of `r1`: `r1` before,
the interior's extent along the edge in the two rows or columns beside it after (the place of
the farthest nonzero, 0 none); and `d` takes `ixl`, that extent in all of the interior (0 before).

From version 70 (section 16): `ne`'s mixer selectors `m` and `w` take `ixl` too (8 classes
each); `nz`'s `w` takes `lnz` (6 classes); and `nz`'s `b` takes `nzl` by thresholds, 16 to 31
among them, where a mask (`&01110`) had folded 16 to 31 onto 0 to 15 (a tuning artifact).

### 8.6 `sd`, `bin`, `ctl`

- `sd`: `FC_NC 4`, `FC_NMIX 1`, `FC_NAPM 0`. Variables `kind` (0 padding flag, 1 padding bit,
  2 `eob_end`, 3 tail flag), `aux` (padding: bit count; `eob_end`: libjpeg's rule; else 0),
  `hist` (last two decisions of this kind), `sk` (scan kind 0..4).
- `bin`, `ctl`: ttf-2's `.idx` files with the prefix changed to `H3_`.

### 8.7 Numbers

Value families (per family; names after the template):

| Number | Start | Meaning |
|---|---|---|
| `! ty0`..`ty15`, `tyZ` | 1 | cell type: 0 `cm_cnt`, 1 `jv_cnt`, 2 both; frozen |
| `r0`..`r15` | 255 | `cm_cnt` count limit |
| `mw0`..`mw15` | 0 | `cm_cnt` target margin |
| `rk0`..`rk15` | 255 | `jv_cnt` count limit |
| `rZ`, `mwZ`, `rkZ` | 255, 0, 255 | distance and sign counters |
| `lr`, `mb` | from ttf-2's `num` family | mixer rate and boost, four mixers |
| `lrf`, `mbf` | from ttf-2 | final mixer |
| `rS0`..`rS2` | rate 7 | APM limits |
| `q0`..`q2` | 33 | APM interpolation points |
| `bw0`..`bw3` | 4 | output weights, sum 16 (version 71: `bz0`..`bm2`, below) |
| `lkz`, `lks`, `lke`, `lkm` | 16 | version 71: the first mixers' rate at a zero, the sign, an exponent bit, a mantissa bit, in 16ths of `lr` |
| `fkz`, `fks`, `fke`, `fkm` | 16 | version 71: the final mixer's, in 16ths of `lrf` |
| `arz`, `ars`, `are`, `arm` | 7 | version 71: the APMs' rate (a shift) |
| `bz0`..`bz2`, `bs0`..`bs2`, `be0`..`be2`, `bm0`..`bm2` | 4 | version 71: the output weights of the final mixer and the first two APMs, the third's 16 less theirs |
| `psn` | 16 (`ac`), 12 (`ed`, `dc`) | parametric scale numerator |
| `! h0`..`h15` | 16 | log2 rows of hashed tables, frozen |

Stock families use the Numbers of ttf-2's template with its starting values.

### 8.8 `par`

A module without tables (`IDX/l3p/par.idx`, template `par.inc`) that makes the predictor
constants tunable Numbers: fit window 4096, ridge 64, solve interval 32, sweeps per solve 2,
nonzero threshold 8, blend constant 16, `track` shift 4, `gcfl` weight shift 3, `gcfl` decay
shift 4. All frozen (`!`) until M5.

## 9. Exactness and portability

The decoder must repeat the encoder's arithmetic exactly, on every build and platform.

- The codec is integer only (rules at the top). There is nothing a compiler, a C library or
  a processor could round differently.
- Signed overflow is defined by `-fwrapv`. Right shifts of negative values are arithmetic
  (guaranteed by C++20). Divisions truncate. Where komla-jpeg rounds a double, pjpg uses
  `rdiv`. The fits are bounded so that they never overflow (section 7.10).
- Tables that need `exp`, `log` or `cos` are constants in `tables.inc`:

  | Table | Used by |
  |---|---|
  | squash, 12-bit (and the stretch table derived from it) | `cm.inc` |
  | squash, 16-bit, 4096 entries | parametric inputs |
  | Laplace `round(exp(-i/256) * 65536)`, 4096 entries | parametric inputs |
  | DCT basis, 8 x 8 | `fdct`, `idct`, `edge_pred` |
  | cost `-log2(p / 4096)` in Q16 | `-v` statistics |

  `tools/gentab.cpp` writes the file and may use floating point and libm. The committed file
  is the definition; the generator is not part of any build target.
- Tables that integers can produce (reciprocals, mappings, zigzag orders) are `constexpr` or
  built at start.
- Archive integers are written byte by byte, low byte first. No multi-byte value is read or
  written through a cast.
- AVX2 and plain paths, tuning and shipping builds, GCC and Clang, Linux and Windows, 64-bit
  and (where built) 32-bit targets must produce identical archives (`mk.sh check` plus a
  cross-compiler run in `test/`).

## 10. Memory and speed

Estimates from the Volumes above, with 4-byte cells (either counter type) and 16 cells per
row. A table of type 2 takes twice its size.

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

Measured after version 29: the model's code runs at about 3.2 instructions a cycle
(callgrind and the clock on a 0.8 MB photograph), its time spread over the value families'
`value()` (38 %), the fits (22 %), the predictors and the count families: no stall or hot
spot to remove. GCC's profile-guided build (`-fprofile-use`, trained on the 27 tuning
photographs) writes the same archives within the timing noise (about 10 % run to run) of
GCC's and Clang's plain ones: not added to the build.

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
- `bin` needs raw data in its dumps besides the images' headers: text, binary files, and a
  long stretch of entropy-coded data (a JPEG cut short). Tuned on short files alone, its
  mixers learn too fast for an image coded as bytes.
- The trained start (version 29, section 16): `./mk.sh prior ROUNDS FILE...` writes
  `prior.inc` from the mixers' and fits' weights the files' models end with; it changes
  every archive, so a new archive version. Versions 45 to 69 took the value families' and
  the fits' start from a second table (`prior45.inc`, differences from `prior.inc`'s, which
  older archives took alone); from version 70 the decoder reads its own version alone, so a
  start learnt again replaces `prior.inc`, as a retune replaces the parameters. The mixers'
  rates were lowered for it by hand (`lrp`, `lrfp`: a primed start's; `lr` and `lrf`,
  frozen: the plain start's, the trainer's first round's, and those a large part's rise
  toward).
  Tune a family's parameters after it (its dumps record the primed start, `famtune`
  replays it), then train the tables again; a change of a mixer's contexts changes the
  tables' rows (`jv_fam::prime()` and `tc_fam::prime()` refuse tables of other sizes).
  Measured after version 29, not taken: `ac`, `ed`, `dc`, `nz` and `ne` tuned under a
  table trained on komla-jpeg's 36 training images alone (on the 46 tuning and
  validation photographs it codes 600 bytes more than the shipped one, which trained on
  27 of them), against those 46 photographs' dumps, the mixers' contexts left as they
  were: 1,878 bytes fewer there (2.81 MB; two thirds from counters' contexts, a third
  from numbers, most of those the count families' counter limits and APM shares), and
  with the tables trained again kj_test 1,330 fewer (0.06 %), the 19 785, the 27 1,101.
  The parameters are folded into the code, and every older archive then decoded as it was
  made, so a retune needed the families compiled twice (the parameters of version 29 and
  before beside the new ones; the model's code was 0.81 MB of the binary's 1.88) and a
  second table (0.48 MB): not worth that much binary for 0.06 %. Version 70, reading its
  own archives alone, retuned them (section 16).

## 12. Tests

| Test | Checks |
|---|---|
| `test/rt.sh` | round trip of the corpus, all builds; archives identical across builds |
| planes | coefficient planes equal komla-jpeg's `decode_scans` output (`test/planes.py`: a `-DPJ_PLANES` build and `test/kjplanes.cpp`, which includes `../komla-jpeg/komla-jpeg.cpp` with `KJ_NO_MAIN`). Corpus: 46 files the same, none different, 6 that komla-jpeg does not decode (no image, cut short) |
| writer | regeneration equals the source for every corpus image; decision log consumed exactly |
| trace | test build with the floating-point reference fits: predictor values (`pls`, `pbl`, `pdc`, counts) equal komla-jpeg -3 block by block, on images of one stripe (`test/trace.py`: `-DPJ_TRACE` here, `-DKJ_TRACE` in `../komla-jpeg`, both at komla's solve interval of 32). Corpus: on the 40 files of one image and one stripe the blocks come in the same order and at least 99.85 % of the values are equal, the rest 1 apart (2 in two files): pjpg's integer DCT and Q16 fit outputs. Not compared: three images of several stripes (pjpg has none) and a file of two images (pjpg keeps its model across them; compared alone, the first differs in 3 lines). A damaged image with DC values beyond 16 bits differs where pjpg saturates its pixels |
| fits | fixed-point fits against the reference fits: compressed size |
| no floating point | no `float` or `double` token in the codec's sources; `nm` of the binary shows no libm and no soft-float symbol; `make nofp` (GCC, `-mgeneral-regs-only`) builds and writes the same archives |
| no C++ runtime | builds with `-nostdinc++ -nostdlib++`; `nm` shows no `std::`, `__cxa_`, `__gxx_` symbol (but glibc's own `__cxa_finalize`, from its start-up code), `ldd` only libc |
| tables | on the reference host, `tools/gentab` reproduces the committed `tables.inc` |
| damage | bytes flipped, cut, inserted in JPEGs (as `../komla-jpeg/tests/damage.py`): round trip holds |
| archive damage | damaged archives: no crash, error reported |
| stack | deepest yield depth reported with `-v`; must stay under `STKPAD` |
| sanitizers | UBSan and ASan (`make san`: no stack instrumentation, section 15): the round trip of all 52 test files (corpus and held-out photographs) clean, after the fix of an empty file's null `fwrite` it found |
| Windows | MinGW build under wine: same archives |

Corpus: the komla-jpeg test set plus files with several images, images inside other data,
progressive images with all scan types, restart intervals, non-interleaved scans, sampling
variants, one to four components.

## 13. Risks

| Risk | Handling |
|---|---|
| A yield while a parser coroutine is running corrupts the stack | rule in 4.2; `before_yield()` check; stack test |
| Fixed-point fits predict worse than komla-jpeg's exact solve in doubles | measured in M4 against the reference fits; more sweeps or the LDL^T solver |
| The generated tables depend on the host's libm | the committed `tables.inc` is the definition; regeneration is compared on one host only |
| Which counter type suits which table is not known (`cm_cnt` at count limit 255 cannot move by less than 1/65536 per step, so very skewed decisions adapt worse) | both types exist; chosen per table in M4 |
| 12-bit probabilities cost bits on skewed decisions | same floor as komla-jpeg's clamp (1/4096); measured in M4 |
| The scan writer does not reproduce an encoder's choices | that image is stored raw; counted in tests |
| Separate tables per value family learn slower than shared ones on small images | measured in M4; sharing by a common index space is possible |
| Fits dominate the time | M6 |
| jpegdet sources may need changes to build with GCC or on Linux | M0 |

## 14. Milestones

Each ends with a round trip of the corpus in the three builds of `mk.sh check`.

| # | Content | Exit condition |
|---|---|---|
| M0 | Tree, build scripts, generators, Lib3, framework files with the two table changes, `tools/gentab.cpp` and `tables.inc`. Codec with raw parts only (`bin`, `ctl`, CRC). | Sources compile as C++20 with `-nostdinc++`; archives identical across builds; the no-floating-point and no-C++-runtime checks pass |
| M1 | `jp` inside the encoder; coefficient capture for sequential and progressive scans; scan spans; side-information log | Planes equal komla-jpeg's on the corpus |
| M2 | `jwrite.inc`; blob; `jq` with `PJPG_SCAN`; verify host | Regeneration equals the source for all supported corpus images |
| M3 | JPEG parts in the archive; `jv_fam` with both counter types and its template; `nz`, `ne`, `sd`; blocks coded with constant predictions | Round trip; unsupported and damaged images fall back to raw |
| M4 | Predictors, all contexts of section 8, reference fits in the test build, fixed-point fits | Trace test passes with the reference fits; fixed-point fits cost at most 0.2 % against them; total size within 0.5 % of komla-jpeg -3; solver, forgetting and counter type per table fixed |
| M5 | Dumps for value families, `famtune` branch, tuning runs | Total size at or below komla-jpeg -3; format frozen |
| M6 | Speed: AVX2 mixer path, vectorised fit update, prefetch | Archives unchanged; same archives from AVX2 and plain builds; not slower than komla-jpeg -3 |
| M7 | Damage and archive-damage tests, sanitizer runs, Windows build, `README.md`, format description | All tests of section 12 pass |
| M8 | Optional: thumbnails as nested parts (jpegdet's `thumb_span`), arithmetic-coded images (needs a QM encoder), 12-bit, coefficient shift for images whose last refinement scans are missing | All four built (section 16), archive version 2; the six test sets' archives unchanged but for the version byte; on the M8 test images of the kinds komla-jpeg supports (missing refinement scans, thumbnails), smaller and faster than komla-jpeg -3 on every file; arithmetic-coded and 12-bit images, which komla-jpeg does not support, 25.5 and 15 to 19 % smaller than the input |

Everything that changes archives (solver, counter types, tuning) is settled by M5. Integer
sums can be reordered and vectorised without changing results, so M6 does not touch the
format. The trace test against komla-jpeg needs the reference fits and ends with M4; after
that, sizes are compared.

## 15. Open points

As they were settled:

1. The sources compile as C++20 with `-nostdinc++`, without `-fpermissive`, with GCC, Clang
   and MinGW-w64 GCC.
2. Whatever offset jpegdet reports for a scan's end, the bytes between the end of the
   regenerated scan and the end of its span are the scan's tail, which is side information
   (`kSdTail`, `kCtlTailLen`), so fill bytes before a marker round-trip.
3. Kept as planned: a rejected candidate's consumed bytes become raw, except that a parse that
   stops at a second SOI goes on from that SOI. An image inside a rejected one is missed
   otherwise.
4. Section 16, "Table rows".
5. `nz` and `ne` use the stock family's three mixers (indices `m`, `w`, `s`), tuned with the
   rest.
6. No exemption: the sanitizer build has no stack instrumentation (`--param asan-stack=0`)
   and runs with the `ASAN_OPTIONS` of `Makefile`'s `san` target.
7. Open: the repository's `LICENSE` is the only licence text in the tree.
8. On x86-64 Lib3 uses `__builtin_setjmp` and `__builtin_longjmp`, which keep only the frame,
   the stack pointer and the resume address (the compiler treats every register as
   clobbered there). `make nofp` builds with GCC's `-mgeneral-regs-only`, which refuses any
   floating-point or vector code: it builds, and writes the same archives.
9. The integer fits (Gauss-Seidel, section 16) cost 0.035 % against komla-jpeg's (doubles,
   Cholesky after every 16 updates, `./mk.sh ref`): 1,057,047 against 1,056,682 bytes on 23
   images.
10. Open, measured after version 29: a split of an image's planes between two model states,
   luma in one, the chroma planes in another started afresh (primed tables), each coded in a
   thread of its own (decompressing: chroma's waiting on luma's rows, which its contexts
   read). Its archives (the second state started at the first chroma plane, one thread):
   kj_test 149 bytes more (0.007 %), the 19 138 fewer, `big_420.jpg` 4,020 fewer (0.03 %);
   with Cb and Cr apart as well, kj_test 1,483 more (0.07 %). Peak memory with both states
   resident: 19 to 24 MB (a Kodak 4:2:0 image), 164 to 176 (`big_420.jpg`), 267 to 289 (a
   3840 by 2160 4:4:4 photograph). The time saved is at most the shorter of the two
   parts: of the model's time luma took 642 of 1,375 ms on `A10.jpg` (so at most 1.78 times
   faster), 1,689 of 2,535 on `big_420.jpg` (1.45), 1,481 of 3,903 on a progressive 4:4:4
   one (1.44; Cb and Cr apart, 2.0), 305 of 405 on a 4:4:4 Kodak image (1.30), 104 of 127 on a
   4:2:0 one (1.19). Not done: section 1 leaves stripes and threads out (one model state
   through the archive; segments, section 16, are the exception for inputs of 8 MB or more),
   and every older archive still decodes as it was made, so the split would sit beside the
   single state, every per-image member of the model sorted into the two states' or the
   image's.
11. Open: the ideas of `doc/pjpg-ideas-1.md`, drawn from PJA's model (`doc/PJA_jpeg_model.md`,
   YadeWira/PJA's stream version 7) and paq8px's JpegModel (`doc/paq8px_JpegModel_design.md`,
   version 218), each checked against version 65. Each is to be tested as a prototype first
   (an environment switch in a scratch copy of the tree), compressed sizes against the
   current version over the 82 tuning photographs (27 training, 19 validation, 36 of
   komla-jpeg's test set: 4,966,767 bytes at version 65), and over the 11 baseline files
   paq8px codes smaller (`COMPARE.md`, "Where pjpg loses") for those aimed at luma AC; a gain
   is then made a format version (its checks as for any: the corpus's round trip and the old
   archives', the pairs, web sets and clips, the sanitizers and no-FP build, damage, `./mk.sh
   check`, callgrind's instructions and peak memory), a loss a section 16 row. A new variable
   joins an index (or replaces a weak one: `nz`'s and `ne`'s ten counters are all used; a
   value family has four mixer inputs to spare) and is pruned by `IDX/ftune.py` once taken;
   the trained start (`./mk.sh prior`) is learnt again only for a version that changes many
   inputs' meaning, its older start kept for older archives. In the ideas' order of
   priority:

   | # | Idea (source) | Test | Status |
   |---|---|---|---|
   | 1 | An edge count's context the interior's row or column beside it (PJA `r1`) | `ne` variable `r1` (0..7) in index `e` or `d`, `edge x r1 x nz`; `r2`, magnitude-weighted | taken: version 67, `r1` in `a` and `b`, -1,481 in `a` alone (section 16); `r2` in `a` -474; version 68, the interior's extent along the edge in `b` (for `r1`) and `d`, and against the place in `ed` (section 16) |
   | 2 | An edge count's context the side neighbour's count on that edge; Cb's (Cr) or the luma's at chroma resolution (PJA `ec2`, `cntY`, `cntP`) | `sbc` in index `w`, `nbc x sbc`; chroma `xcc` | taken: version 67, `sbc` in `k`, `xcc` in `a`, `i` and `e` (section 16) |
   | 3 | An interior zero flag's context its prediction's rank among the positions to come, against `left` (paq8px `runPred`) | keep the count's 49 predictions; `rkl`, the mass form `shr`, paq8px's `nxt`; a table `j x rkl x left` on a spare input, `rkl` a mixer selector | not taken: +228 to +869 (section 16) |
   | 4 | An edge sign's context whether the predictions' signs held in this block (PJA `agr`) | per edge, three sets of `G`: -234 (section 16); per block the last two outcomes over both edges (and the interior), neighbours' records | per edge not taken; per block (`sag`, the last two outcomes over the block's values) -41 in `c1` of `ed`, -72 with `ac`'s `c2` too: not taken (section 16) |
   | 5 | Edge 1 sees edge 0's coefficient at its frequency (new) | `ed` variable `tr` (signed and magnitude, 0 on edge 0); `cur(i, 0)` an edge-1 fit input | in `lact` beside the values before: -1,674 and -2,095 against -2,947 without; as a variable in `x0`, `x5`, `x10`: +548 to +2,388 (section 16); as an edge-1 fit input -246 over the tuning photographs (-0.005 %): not taken (section 16) |
   | 6 | An edge value's context the values before it on its edge (PJA `prevB`) | luma `lact` | taken: version 66 (section 16), -2,947 (-0.059 %); signed `spe`, chroma in another index to test |
   | 7 | In-block neighbours rescaled to this position's step, and those two places back (paq8px `lcp`) | `c1`, `c8`, `c9` rescaled by `q`; `c2`, `c16` | not taken: -87 at most (section 16) |
   | 8 | Nonzeros already coded on this row and column of the block (PJA `rcN`, `ccN`) | `rcn`, `ccn` (0..3) | not taken: +305 to +869 (section 16) |
   | 9 | The density `left / rem` (PJA `ratio`) | `dens` (0..16) with `pls` or `wavg`; `m2` by it | not taken: +213 and +380 (section 16) |
   | 10 | North-only and west-only boundary projections as interior contexts (paq8px `advPred`) | `pb(pn8) x pb(pw8)`, `pb(pls) x db(pn8 - pw8)`; A's higher columns as fit inputs | A's column and L's row are the fit's inputs already, and the edges are coded after the interior; the fit's parts from them, their signs or their difference, -8 to +21: not taken (section 16) |
   | 11 | More mixer selectors: the decision's distance class, density or rank, `ei`, `pbl x conf`, `ed`'s and `dc`'s single-row ones (paq8px's outer mixer sets) | swap single-row selectors; a fifth mixer | taken: version 70, `orb` and `sur` in `ac`'s `m0`, `sur` in `ed`'s `m0` and `m2` and `dc`'s `m0`, `gla` in `dc`'s `m1`, `ixl` in `ne`'s `m` and `w`, `lnz` in `nz`'s `w`, the start learnt again for each (section 16); `nzl` in `nz`'s `m`, `sur` in `ac`'s or `dc`'s `m2`, `gla` in `dc`'s `m2`, `ixl` in `ne`'s `s`, `br` in its `m`, `nz` in its `w`: not taken |
   | 12 | The block's orientation by the position's side of the diagonal (paq8px `texRatio`, as coefficients) | `ori` (3 to 5 classes, signed) with `j`, `left` | taken: version 68, `orb` (3 classes) in five `ac` tables (section 16) |
   | 13 | A neighbour block's distance to its next nonzero (paq8px `cbN`, `cbW`) | `nda`, `ndl` from `mask` | not taken: `nda`, `ndl`, their nearer (`ndm`) in `ac` tables +41 to +383 on 8 files (section 16) |
   | 14 | Edge continuity predictions at a learnt scale (PJA's 5/8) | per class, edge and place a one-input slope; `a p2`, `a' p1` blend members | to test (low) |
   | 15 | Mixer rates by slot (PJA) | Numbers `lrz`, `lre`, `lrm`, `lrs` by `ftune.py` | taken: version 71, by the slot's class (a zero, the sign, an exponent bit, a mantissa bit) the first mixers' and the final one's rates, the APMs' rate and the output's weights, with the mixers' and the APMs' updates rounded (section 16); the count families' final mixers slower: not taken |
   | 16 | A deterministic input (paq8px's stationary maps) | a never-contradicted bit in `jv_cnt`, `stretch(p)` again on spare inputs | to test (low) |
   | 17 | The block's surprise so far as a context (paq8px's APMs by `miss`) | `sur` from `bsa / bsx` in a table or the `a0` APM | taken: version 70, `sur` in `ac`'s and `ed`'s `a0` and `a1`, `dc`'s `a1` and the mixers' selectors (section 16) |
   | 18 | The sampling class in chroma's contexts (paq8px `HVss`) | `m0` by `cls x sub` in `ac`, `ed`, `dc` | not taken: `smp` (luma; chroma as the luma's, halved one way, both) in the three `a0` or `a1` APMs 0 and +3 on 8 files (section 16) |
   | 19 | The DC's boundary estimates' trimmed means (PJA) | in place of the medians: +142 to +1,100 (section 16); as two more blend members and fit inputs | not taken: as luma DC fit inputs -5 on 8 files (section 16) |
   | 20 | The DC's sign by which side of the prediction A's and L's DCs are; the other component's DC residual (PJA `gl`, `ga`, `dX`, `dS`) | `gla`, `xdr` in `dc` tables | taken: version 69, `gla`, `gl2`, `gd2` in six `dc` tables, -1,075 on 8 files (section 16); `xdr` +1 to +2: not taken |
   | 21 | JPEG-LS's 365 gradient contexts, the sign folded (PJA's lossless model) | `qg` hashed in one `ls` table; the residual times its sign | to test (low) |

## 16. As built

Where the code departs from the sections above, and why. Everything listed is settled; the
archive format is version 71 (the value coders' mixers' and APMs' updates rounded, their rates and
the output's weights by the decision's slot, and the start learnt again, after the value coders'
APMs' contexts the block's surprise so far,
the mixers' contexts, the families' parameters and the whole trained start learnt again, the
decoder reading its own version alone, after a DC's contexts which side of its prediction the DCs above, to
the left, above left and above right are, after an edge's count's and values' contexts the
interior's extent along the edge and an interior value's the block's orientation so far, after an edge's count's
contexts the nonzeros of the interior's row or column beside it, of the block to the side on that edge and of the other component on it,
after a luma edge value's context the two values before it on its edge, after a part whose coefficients are those of the image kept exactly,
copied, after an image kept, resampled, through a tone curve too, as for a gain
map after its photograph, after a JPEG image inside an XMP packet's base64 text, going on in
the Extended XMP's segments, recoded, after a nested image that goes on in the APP11 segments after its
own, a JUMBF box's, recoded whole, after an ICC profile's 16-bit grid taking the residuals of the
grid before of its shape and kind, after a part of 16 times the blocks of the one before starting the
fits' sums again, after a photograph's square thumbnail before its sizes taking a
rectangle around it, it their centre, after a thumbnail cut to other sides took a rectangle of the image
kept resampled, after a photograph's sizes one after another took the best of them
before as context, after a gray image took the luma of a colour one kept before it, after
the image kept turned or cut to the next one's frame, after JPEG
images inside a C array's hex bytes were recoded, after those
inside ASCII85 text, after a scan's restart
interval could be another than its DRI's, after a JPEG image's DC took its boundary pixels'
medians and its chroma contexts the luma unscaled, after the image kept moved tile by tile,
after an image took one of other quantization tables as context, through a tone curve too,
after images of up to 2^24 blocks were recoded, after a nested image that
its segment's end cuts short was recoded up to there, after in a camera's mosaic a lossless residual's centre a learnt
fraction of the way to the faster stacking fit's prediction, after the value families' and
the fits' trained start was learnt again, after a lossless residual's centre moved to the faster stacking fit's prediction, its scale
widened by their distance, and a luma interior value's distance contexts took the fit's
prediction, after a JPEG image's edge values' centres moved toward their blends
and its DC values' to their fit's, and its fits forgot at a rate by set, after its edges'
and DC's blends weighed their predictions by their errors' fourth powers, its expected errors
were scaled by how its block's coefficients so far erred against theirs, and its blends
weighed their predictions, and its interior fits' contexts took their errors, at the blocks
around too; version 69's decoder reads versions 1 to 68 too, version 70's version 70 alone).

| Item | Plan | As built |
|---|---|---|
| Value families' counters (7.3) | komla's or `cm_cnt`, per table | komla's 22-bit probability with a 10-bit count in every table, stored XORed with the starting state so that a zero page is that state; one 32-bit update (`d >> 7` times a reciprocal of the count, `>> 9`), the same in the scalar and the AVX2 path |
| Value families' probability (7.9) | 12 bits | komla's 16 bits for the mixing and the APMs, 15 bits to the coder |
| Value families' indices (8.2-8.4) | komla's names | `x0..x15` for the counters, `a0 a1` for the APMs (the names clashed with variables in `make()`) |
| Table rows (15.4) | 2^16 | at most 2^b rows per table, b from the image's block count (10 to 16, komla-jpeg's rule with a lower floor), hashed down where a table is larger: a small image touches few pages |
| Mixer boost (7.9) | per row, by count | as komla-jpeg: from the blocks coded so far, set once per row |
| Fits' forgetting and solves (7.10) | `A -= tdiv(A, 4096)` per update; two sweeps every 32 updates | `A -= A >> 6` once per solve, one sweep every 16 updates (a window of about 1024 updates, no per-update pass): measured 0.04% smaller for the same time; version 43: `A >> 7` for the interior's fits, `A >> 5` for the edges' ("Centres and forgetting") |
| Fits' matrix (7.10) | lower triangle | the upper triangle, in rows of n rounded up to 4, mirrored into the solve's copy at each solve; an update keeps its inputs and target (16-bit), and at the solve the 16 samples' products are summed at once, each row from the diagonal's group of four on (section 16: "Fits' sums formed at the solve") |
| Fits' weights (7.10) | `+-2^19` | `+-2^20` |
| Fits' start | at start | at the first image (`fits_init()`): an archive of bytes alone, or a stored one, never touches their 800 KB, and decodes as fast as komla-jpeg's |
| Fits' inputs | per feature, from the blocks | a table of the block's dequantized neighbours (8 x 64 cells, saturated), gathered 8 at a time; this block's cells filled as its coefficients are coded |
| Reference fits | `test/ols_ref.inc`, deleted after M4 | kept in `ols.inc` under `-DPJ_REF_FLOAT` (`./mk.sh ref`), for measurements |
| `par` module (8.8) | IDX Numbers | constants in `ols.inc` and `jpred.inc`; not tuned (no `IDX/l3p/`) |
| Files (2) | as listed | no `jfamcfg.inc`: a value family's configuration class is generated with its tables (`MOD/l3/<f>_p.inc`, from `IDX/l3v/family.inc`); more: `jmodel.inc` (the coefficient model, from `model.inc`), `jstd.inc` (standard tables and libjpeg's optimal Huffman tables), `bm.inc` (the byte model); `test/` holds `rt.sh`, `damage.py`, `planes.py` with `kjplanes.cpp`, `trace.py`, `mkcorpus.py` and `tabcheck.cpp`, and the reference fits are in `ols.inc` (`-DPJ_REF_FLOAT`) |
| Parser objects (4.1, 4.3) | `coro_new`; `jq` with `f_quiet`, `f_entropy = 2` | on pages of their own (`tc_map`, then placement `new`: `pjpg` has constructors, from `cinfo`), never on the stack; `jp` and `jq` set up alike (`parser_reset()`: `f_stop_at_eoi`, `f_bail_on_err`, `f_stop_at_soi2`, no thumbnails), `jq` with `f_entropy = 2` and no capture; the scan records are `pj_span`: where the scan's bytes start and end, its first side-log entry and whether it decoded; its components, `Ss`, `Se`, `Ah`, `Al` and restart interval are the parser's own when the writer runs |
| Driver's yields (4.1) | ttf-2's six | and `kYieldTick` after each image coded, at which the driver may show the progress |
| Block work arrays (4.2) | model members | locals of `code_block()` (`lc`, `cc`, `pc8`, `pr8`, the 7 x 8 prediction table, the fits' inputs), all of fixed size: at a yield at most 6.5 KB of stack is copied (compressing a 1.6 MB image; `-v` reports it), against `STKPAD`'s 64 KB, and `before_yield()` fails a run that would copy more |
| Coefficient planes (5.1) | mapped with `tc_map` | `calloc` (the C library maps large ones as zero pages) |
| `nz`, `ne` shape (8.5) | `FC_NC 6`, one mixer, two APMs | the stock shape: ten counters (`a`..`e`, `h` as planned, and `i`..`l`: in `nz` `i` by `nza`, `nzl`, `npr`, `cls`, `j` by `lnz`, `pred`, `npr`, `cls`, `k` by `cls`, `hb`, `l` by `npr`, `cls`; in `ne` `i` by `edge`, `nz`, `cls`, `j` by `edge`, `npred`, `nzt`, `cls`, `k` by `edge`, `act`, `nbc`, `cls`, `l` by `edge`, `spred`, `nz`, `cls`), three mixers (`m`, `w`, `s`; 15.5) and two APMs (`s`, `f`), tuned with the rest |
| `sd` shape (8.6) | `FC_NC 4`, one mixer, no APM | the stock shape (ten counters, three mixers, two APMs) over the planned variables, tuned with the rest |
| Value families' Numbers (8.7) | per table: cell type, count limit, margin; APM limits and points | one counter type (above), so per family: `lim` (the 16 tables' count limit), `limz` (the distance and sign counters'), `psn`, `lr` and `lrb` (the first mixers' rate, and how much more at the start, falling to none over 4000 blocks), `lrf` (the final mixer's), `bw0`..`bw3`, `ar` (the APMs' rate); `h0`..`h15` frozen. The APMs' points are fixed (33) |
| Cross builds (9) | a cross-compiler run in `test/`; 32-bit where built | `make pjpg.exe` (MinGW-w64), run under wine on the test sets and compared with the Linux archives; no 32-bit build (its headers are not installed here) |
| Match model | filled at start | its ring and hash tables mapped (zero pages): a run no longer clears 20 MB first; the hash tables sized by the size class (below) |
| Parametric scale | applied by the caller | inside `value()` (`err * psn / 64`, at least 2), so that `psn` is tuned from dumps |
| Dumps of value families (11) | record `V` | records `C` (table cap), `L` (mixer rate), `M` (variables) and `V` (a value and what it is given); `IDX/famtune.cpp` replays them |
| Optimization level | `-O3 -flto -static` | `-O2`: `-O3` measured no faster (images and raw data within the noise, about 3 %); `mk.sh`'s test builds use `-O3`, with the same archives; `-static` for the Windows build |
| Header tables | every blob byte through `bin` | after the first byte of each DHT or DQT table, `ctl` (fields `kCtlDht`, `kCtlDqt`) says whether the rest is one of the four Huffman tables of T.81 Annex K or an IJG quantization table at quality 1 to 100 (`jstd.inc`); those bytes are not coded. A small image's headers cost about 60 % less |
| Optimized Huffman tables | coded as bytes | a DHT table may instead be named libjpeg's optimal table (`jpeg_gen_optimal_table`, ported in `jstd.inc`) for the scan after it, with its number of symbols (`kCtlHufN`): the compressor counts each scan's symbols in the verify walk; the decompressor keeps a placeholder table in the blob and makes the real one from a counting pass of the writer just before the scan, then writes the blob up to it. Progressive images (whose tables libjpeg always optimizes) and `-optimize` ones: headers about 3 times smaller |
| Side information order | in the writer's order | per scan, the end-of-band decisions first (a pass of the writer that writes nothing, and that needs no tables), then the padding bits (whose number follows the code lengths) and the tail, as the scan is written |
| Coder flush (6) | `rc_Quit`, all 8 bytes of low | the value in `[low, low + range)` whose last bytes are `0xFF` for longest, written without them; the decoder reads up to 8 bytes `0xFF` past the end (more: "cut short"). About 2 bytes less per archive |
| Stored archives (6) | none | level byte 0: the input as it is, then its CRC-32. The driver writes one in place of a coded archive more than 10 bytes longer than the input (it has both in memory); the decompressor reads both kinds. Random data: 13 bytes over its size |
| Match model's start | empty | primed, on both sides, with EXIF's two openings and a JPEG header as the IJG library writes one (JFIF, quality-75 quantization tables, a frame header, the four Annex K Huffman tables, a scan header): bytes that repeat them are matched from their start. An 811-byte image cut short and coded as bytes: 24 % smaller; a small image's headers about 10 bytes smaller |
| Byte model (7.8) | ttf-2's `bin` variables | six more: `c5` (the five bytes before, hashed), `col` (the column, to 255) and `ab` (the byte above it, in the line before), `lc` (the line's first byte other than a space or tab), `w2` (the word before and this one, hashed), `nd` (the distinct values among the last 64 bytes, by 4). The final mixer has a rate of its own (`lrf`); on noise (`nd` at `ndt` or above: 48 values or more) the mixers learn at rates of their own (`lrn`, `lfn`): as tuned, the three mixers at 16 in place of 63 and the final one at 31 in place of 15, so that short text keeps the fast rates it wants. A 421 KB image cut short and coded as bytes: 412,591 bytes without the noise rates, 409,957 with them and the retuning |
| Size class (6) | none | the archive's first 4 bits (after the plain header): the input's bit length less 10, 0 to 15 (a 1 KB input or less: 0; since the byte model's tables were sized by the bytes it codes, below, the bit length of the compressor's guess of those). The byte model takes its sizes from it, as komla-jpeg's byte model does from the length it stores: the match model's hash tables (2^(c+1) entries, at most 2^20) and the counters' slots (below). Added after M5; no archive of the earlier format is kept, so the version stays 1 |
| Byte model's tables | a row of 256 nodes per context, `tc_fam` | `bm.inc`: `bin` in a family of its own, with `tc_fam`'s interface and `bin.idx`'s contexts and parameters, built for what a byte costs in memory reads and instructions. A byte's eight decisions in two runs of 15 nodes: nodes 1-15, then the 15 nodes of the subtree under its fifth decision. A counter is 32 bits (P(0) in 16, its count in 8, a fast probability Q in 8), a context's run one slot of 16 counters, a cache line. A table whose index has few contexts has a slot for each context and run (direct); the others hash a context to a page of 64 slots and its 17 runs to 17 slots in a row there, so that a byte touches one page a table: 2^(c-1) slots for size class c, 2^14 to 2^17 (1 to 8 MB a table); a slot's first place holds the tag of the context and run it holds, and another one takes it over, from zero. The counters' pages are made at once, on Linux 2 MB ones (`madvise`), when a raw part (a byte for each 128 KB of them) or a header blob (a byte for each 8 KB) is about to be coded: a file of bytes before its first byte (250 KB of text: 8,600 page faults, komla-jpeg 16,800), an image only the pages its headers reach (a 146 KB image: 27 MB at its peak, 82 MB with all made). Mixers' rows of 16 inputs (the ten counters' P stretched, the Q of the four slowest, the match model, the bias), a cache line; three mixers (by `m`, `w`, `s`) and a final one (by node); on noise (`nd` at `ndt` or above) mixer 3 by `t` (64 contexts: `c1`'s low four bits, `b2`'s low two; frozen, as tuning, which sees sizes only, widened it to 1024 and three times the page faults) in place of `s`, whose 16384 contexts would each be new to a byte of noise, four pages each: 16 KB of a JPEG's entropy-coded data 14,200 page faults, now 1,800 (komla-jpeg 5,800), 41 ms, now 18 ms (33 ms), its archive the same size within 0.1 %; one APM (by `f`), refining the final probability by the final mixer's output, a row of 16 points a cache line; `tc_fam`'s APM by `s` is not used (`rS1`, `qs` frozen). The mixers learn only from final errors over 32 (of 4096), the counters from those over 96, the APM from all: on the raw files 0.1 % smaller and about 10 % faster than learning from all. While a node is coded, its children's rows and, at the first nibble's last level, the second nibble's slots are fetched, and the next node's inputs made (AVX2: one gather for eight counters, two for the stretches): the decoder makes both children's, the encoder only the child the bit leads to. Earlier steps, in `tc_fam`: rows of 256 nodes per context cost a 2 KB text file 22,300 page faults, slots 2,000 (komla-jpeg 3,200). Against `tc_fam` with slots: raw inputs of 16 to 250 KB 1.6 times komla-jpeg's time, now less than its (`README.md`) |
| Tuning (11) | `opt.pl` over the whole codec, and per family | per family only (`ftune.py` over the dumps of 27 photographs; the held-out ones in `README.md` are others): `ac`, `ed`, `dc`, `nz`, `ne` 1.3 to 1.8 % smaller in their dumps, the held-out photographs 2 % smaller in all. Many context bits went to zero, so the tables touch fewer pages: a large image's peak memory fell from 158 to 103 MB. `bin` over the dumps of those photographs' headers, 34 text, script and binary files, 16 KB of gzip data, and a 32 KB and a 128 KB JPEG cut short (coded as bytes): 21 held-out raw files 4.6 % smaller than komla-jpeg's, each of them smaller. `bin` again for `bm.inc`, over the same dumps and a second 128 KB JPEG cut short (twice, the second time with the index `t`): the dumps 0.6 % smaller; the 21 held-out raw files 5.2 % smaller than komla-jpeg's, each of them smaller. What `bm.inc` never reads is frozen (`rS1`, `qs`), and so is `t`, chosen for its page faults |
| Coefficient shift (M8) | none | per component and coefficient (natural order), `sh` = the least `Al` of the progressive scans covering it (a sequential scan's 0; at most 13), from the walk of the blob both sides make (`walk_info()`); values coded `>> sh`, the model's quantization step `<< sh`; the compressor first checks that every value is a multiple of `2^sh` (`planes_multiples()`). 9 images whose last refinement scans are missing: 5 to 10 % smaller than without the shift, 8.6 % smaller than komla-jpeg -3 |
| 12-bit images (M8) | raw | JPEG parts: the writer already takes magnitudes of 15 bits and the model saturates at `i16`. 6 sequential (imagecodecs) and 6 progressive (GDAL) test images 19.2 and 15.1 % smaller than the input (komla-jpeg does not support 12-bit images) |
| Arithmetic coding (M8) | raw | captured through capturing versions of `jdarith.c`'s decoders (`cap_ar_mcu_*`), written by a port of `jcarith.c` (`enc_scan_ar`; its fixed bin a fresh state 0, the same Qe as `jcarith.c`'s state 113, neither ever changing its sense); the parser now sets T.81's default conditioning (L 0, U 1, K 5) at SOI, for images without DAC. Before, the capture took arithmetic scans for Huffman ones and crashed. The arithmetic versions of the photographs and corpus images (`jpegtran -arithmetic`, sequential and progressive, with and without restarts: 292 files) 25.5 % smaller than the input (komla-jpeg does not support arithmetic coding), in about the time pjpg takes on the same images Huffman-coded |
| Nested images (M8) | jpegdet's `thumb_span` | the compressor looks where `code_blob()` will ask (FF D8 FF inside an APPn payload), parses each candidate with a third parser (`jt`; the image's own parse, blob, `ji` and `optt` kept meanwhile) and nests it if pjpg regenerates it, it ends inside its segment, and the blob with zeros in its place walks to the same frame; at most 16 per image. A nested image is coded after the outer image's coefficients (before them, its statistics cost the outer image more than nesting saved) and before its side information, its candidate parsed again then; the decompressor decodes it into a buffer (`sink`) and fills its hole before the writer walks the blob. Exif and JFXX thumbnails of 1.4 to 6.3 KB code 15 to 21 % of their size smaller |
| Archive version (25) | frozen at M5 | 2 since M8: the shift and the nesting change what an archive means. Version 1 archives decode as before (`ver`: no shift, no nest field). 3 since cut images (below): version 1 and 2 archives have no part of kind 3. 4 since lossless images (below), which earlier archives do not have. 5 since Motion JPEG frames and a lossless image's rows (below): in a version 4 archive the samples are read in the mosaic's rows, without `kCtlLlRow`, and the classes' half is the mosaic row's (`JInfo::ll_rows`); no earlier archive has an image without its tables. 6 since an image's quantization tables (below): in a version 5 archive no `kCtlQt` follows a blob, and a table the image does not define is all 1s. 7 since parts that continue earlier ones (below): in a version 6 archive no `kCtlStA` or `kCtlStL` comes before the coefficients (`JInfo::stitch`). 8 since images with the image before as context (below): a version 7 archive has no part of kind 4, and no `kCtlTmp` before the coefficients (`JInfo::tmp`). 9 since images with one of another size as context (below): a version 8 archive has no part of kind 5. 10 since JPEG-LS images (below): a version 9 archive has no JPEG-LS frame (`JInfo::jls`). 11 since lossless images with the frame before as context (below): a version 10 archive keeps no lossless image (a part of kind 4), and has no `kCtlTmp` before a lossless image's samples (`JInfo::ltmp`). 12 since cut JPEG-LS images (below): a version 11 archive has no JPEG-LS image of kind 3. 13 since base64 and hex text (below): a version 12 archive has no part of kind 6. 14 since segmented archives (below): a version 13 archive has no level 0x80. 15 since two sets of value contexts (below): a version 14 archive's planes code their values with the tuned set alone (`JInfo::vtry`). 16 since that trial only in planes quantized finely (below): a version 15 archive's planes run it, or take an earlier choice, whatever their quantization (`JInfo::vfine`). 17 since both sets over a sequence's frames (below): in a version 16 archive a sequence's frames are coded as any plane (`JInfo::vseq`). 18 since near-lossless JPEG-LS images (below): a version 17 archive has none (`JInfo::lsnear`). 19 since images coded transposed (below): a version 18 archive codes no F_TR (`PjCoro::code_dct()`). 20 since DNL images (below): a version 19 archive has none (its decoder takes a frame's 0 lines as they are). 21 since cut arithmetic-coded images (below): a version 20 archive has no arithmetic-coded image of kind 3. 22 since gaps in damaged images (below): a version 21 archive has no part of kind 7. 23 since resynchronising gaps (below): a version 22 archive codes no F_GAPRS. 24 since resynchronising gaps in refinement scans (below): a version 23 archive codes no F_GAPRS for a refinement scan (`walk_info()`). 25 since DC predictions at resynchronising gaps (below): a version 24 archive codes no F_GAPDC, its gaps resuming with the predictions 0 |
| Cut images (after M8) | raw | a Huffman-coded image whose last scan the end of the input cuts short is a part of kind 3. The capture (`decode_scan()`, `f_cut`), at the input's end without a marker: an MCU whose bits ran out is undone (`cap_undo_mcu()`: its coefficients, or the bits this scan adds to them, cleared; the side log back to before it and its restart), and the scan ends after the MCUs before it (`e_cut_mcus`); a scan whose MCUs are all whole but which no marker follows reads ahead to find that the input ends. The blob ends with the cut scan's SOS segment, and that scan's number of whole MCUs is coded after the blob (`ctl(kCtlTailLen)`). The writer (`w_cut`) regenerates that many MCUs, without padding and without the bits of the last byte that belong to the next MCU, and the scan's tail holds every byte from there to the end. Blocks that no scan reached (a component's DC or AC that no scan before the cut one covered, in MCUs from the cut on: `j_cut_mcu()`) are zero, which the compressor checks (`cut_dead_zero()`), and the model does not code them (`code_block()`); its tables are sized by the blocks the scans reached (`JInfo::reached()`). A nested image was never cut before version 47. Every cut point of 8 small images (one per byte: 7,938 inputs) round-trips, each cut inside a scan's entropy-coded data recoded; 779 cuts of the test images (4 at the end and 6 at random of each) 25.8 % smaller than before, none larger. An image cut in half: 307,025 bytes, against 408,872 as bytes (komla-jpeg 411,820), in about the time pjpg takes on the half of the image whole |
| Lossless images (after cut images) | raw | JPEG parts (archive version 4) of Huffman-coded SOF3 images; arithmetic-coded ones stay raw. The capture (`cap_mcu_ll()`) keeps each sample's difference in the planes, a short a sample (`du_side()` and `du_area()` 1), and at the scan's end adds the predictions (`cap_ll_undiff()`, T.81 H.1.2.1: in the first row of the scan and of each restart interval the sample to the left, the first one 2^(P-Pt-1); in the first column the one above); the writer (`enc_scan_ll()`) takes the differences again. Any precision (2 to 16), predictor, point transform and sampling: an interleaved scan's MCU holds each component's H x V samples, dummy ones past the edges too (Canon's sRAW: Y sampled 2x1 or 2x2), each component's rows of a restart interval its V per MCU row; restart intervals of whole MCU rows (libjpeg-turbo refuses others); each component in one scan at most (one in two scans goes raw; one in none is not coded). The model (`JModel::code_ll()`): the components of one size and point transform are coded together as one mosaic, their samples interleaved along each row (a CR2's or a DNG's two components are the Bayer pattern's columns), each other group alone. Per group, coded with `ctl` before its samples: its period (`kCtlLlPer`, 1 to 4: how far along a row the next sample of the same colour is; the compressor takes the one whose differences over every 8th row are least, the number of components unless another is 1/16 less: a mosaic stored as one component gets 2 and codes as small as two components), the low bits zero in every sample (`kCtlLlZero`: 12-bit samples stored shifted in a 16-bit image are coded without them, 40 % smaller) and the bits the samples use (`kCtlLlBits`: a 14-bit camera's in a 16-bit DNG; the predictions' range and the contexts' scale; the 5D Mark III's DNG tiles 1.6 % smaller, the Pixel's 0.4 %); and, since version 5, the rows its samples are read in (`kCtlLlRow`, coded as the mosaic's row less theirs): the mosaic's row, or a half, third or quarter of it where one row of the image holds several of the sensor's, as Canon's slices do (the 350D's CR2 holds the sensor's left half, then its right, two sensor rows to a row); the samples stay in their order, only the rows' length changes, so that N is the sample a sensor row up. The compressor (`ll_row()`) takes the shortest part D, of at least 512 samples, for which, over every 61st sample, W + N - NW with N and NW D samples back errs less than 4/5 as much as with them two periods further back (lined up against not): the 350D's half errs 45 % less; the other cameras' and the corpus's images, at most 9 % less, keep their rows whole (without the 512, one of the 5D Mark III's 384 tiles, whose texture repeats every 32 pixels, was read in quarter rows, 7,733 bytes larger). The 350D's 120-row crop 4.3 % smaller (933,156 to 893,374). Each sample has 12 predictions: W, N, W+N-NW, MED, (W+NE)/2, NN, W+NN-NNW, three from the mosaic's sample to the left (of the other colour: W+L-LW, N+L-LN, (LN+RN)/2) and two least-squares fits (`jols`, forgetting at 2^-5 and 2^-9 a solve) of 20 inputs: 13 neighbours' differences from W and the residuals of 7 neighbours; they are blended with weights 1/error^6 (`ll_weight()`, relative to the least error, no division) of each one's error tracked at the rate 2^-6, all per class: the sample's colour and the row's parity and half (0.5 % on the 5D Mark III's tiles, 0.1 % on the 350D's crop read in sensor rows; 1.5 % on it before those, when a row was two sensor rows). The residual is coded by `jv_fam` (family `ls`, `IDX/l3v/ls.idx`) as a coefficient is, with contexts of the blend's confidence and spread, the residuals around, the level, the four simplest predictions' and the slow fit's differences from the blend and the residual of the mosaic's sample to the left; its error scale from the blend's error, the class's at this level and the residuals around. Two changes in `jv_fam`, for `ls` alone (`jv_full`): the exponent's first decision is whether the residual reaches 2^e0, e0 the error scale's bit length less 7 (below it: zero, then the exponent from the bottom), and the mantissa's bits below the top two are coded by one adaptive probability each (`lbit()`): about 6 full decisions a sample; together 23 % faster, 0.04 % larger. A cut one is recoded as the other cut images are: the MCU that took padding for data undone (`cap_undo_mcu()`: its samples zero), the differences of the whole MCUs made samples (`ll_reach()`: of row y of a component, the samples of whole MCUs; their predictions use only samples of those), the model's samples past the cut not coded (zero, `cut_dead_zero()`), the writer stopping after the whole MCUs (`enc_scan_ll()`, `w_cut`); every cut point of a 3 KB image (3,047 inputs) round-trips; a 350D CR2 cut at 7,000,000 bytes: 4,997,448, against 5,700,085 with its cut raw image as bytes. Tuned with `ftune.py` on 120-row crops of the two CR2 files and on 8 tiles of the two DNG files. About 1 µs a sample compressing or decompressing (0.8 on the corpus's RGB image, 1.2 over the whole of the 5D Mark III's DNG), on one core: since version 5 the fast and the slow fit share one sum of products, added to both at each solve (`jols2`: the same sums), and the coder keeps the tail masses of a value's last bounds (`jv_fam::tail()`: a decision's bounds are mostly the last one's), the same archives from 11 % fewer instructions, 8 to 13 % less time compressing. Results: `README.md`. |
| Motion JPEG frames (after lossless images) | raw | a scan that names a Huffman table 0 or 1 no DHT defined takes the standard one of T.81 K.3 (`make_derived()`), as libjpeg-turbo does (`jstdhuff.c`): Motion JPEG frames (a camera's AVI) leave those tables out. Archive version 5. `jstd.inc`, which holds the tables, is included before the parser now (namespace `pj` opened for it). An AVI of 30 frames from ffmpeg (640x480, `-huffman default`, the DHT segments taken out): 944,324 bytes to 317,693, against 478,225 with its frames as bytes; the corpus's three frames (`x_mjpeg_frames.bin`) 27,324 to 18,470 (25,902) |
| Damaged images (after Motion JPEG frames) | raw | the compressor only (the archive and the decompressor as they were): a Huffman-coded image that does not verify because of its scans' data is parsed again as if the input ended where the damage is, and is a cut image (kind 3) if that verifies, the rest of it raw bytes. The damage: where the verify walk's scan first differed from the source (`Host::fail()`, `w_bad_at`; a decoder's run past a block's end lands on coefficient 63, and a code the table lacks is taken for symbol 0, which neither writes again), or the marker after a scan whose data ran out (a desynchronised scan reads past it: `!ok`); `parse_candidate()` feeds the parser up to `plim`, and `try_jpeg()` tries again, at most 4 times, while the damage found comes earlier. The corpus's files (every JPEG of them, in their own archives as before: no change). 180 damaged copies of its 30 images (6 each: a bit flipped, 16 bytes zeroed, 5 random bytes inserted or 7 deleted, from a fifth of the way in): 57,348,105 bytes to 52,023,769, 54 of them smaller and 5 larger (copies of a 16-bit lossless image of 8-bit samples times 257, which the byte model codes better than the sample model: 69,080 to 77,656 one of them); a 223 KB image with 16 bytes zeroed in its middle: 220,184 to 190,164 |
| Quantization tables an image does not define (after damaged images) | raw | archive version 6. TIFF's JPEG compression (7) keeps the tables in the JPEGTables tag, a tables-only stream (T.81 B.5: SOI, DQT and DHT, EOI), and leaves them out of its strips or tiles, so the parser finds no DQT (the DHT the standard ones, which version 5 takes): the model took 1s for every coefficient, its pixel-domain predictions off by the table's scale. Now after the blob (and the cut's MCUs: `code_qt()`), per table slot an image's scans use without defining it, `ctl(kCtlQt)`: 0 none (1s, as before), 1 the table given last for that slot (`qa`), 2 a new one: `ctl(kCtlDqt)` a standard one as the blob's DQT (IJG base and quality), or 0 and its 64 values (`ctl(kCtlQtVal)`, zigzag order). The compressor's table (`qs`): the latest tables-only stream before the image (each candidate rejected is tried as one: `qs_see()`, `tables_only()`), else the first after it within 32 MB (`qs_ahead()`: libtiff writes the IFD and its JPEGTables after the strips, GDAL before them; `qs_to` keeps the search from going over the same bytes again). Tables-only streams stay raw bytes. GDAL's GeoTIFFs of the corpus's large image: tiled YCbCr 1,421,853 bytes to 828,827 (845,821 before), in strips 894,982 to 883,799, a COG with overviews 1,160,488 to 1,130,503; with the tables in every tile (`JPEGTABLESMODE=0`) 884,047 as before; Pillow's (libtiff) TIFF of the 223 KB image 332,334 to 327,798, ImageMagick's 327,560 to 322,898; the corpus's `x_tiff_jpeg.tif` 37,363 to 36,886 (komla-jpeg, which codes its strips as bytes: 51,327) |
| Parts that continue earlier ones (after an image's quantization tables) | none | archive version 7. A TIFF's strips and tiles are JPEG images of their own, each coded as if nothing were above or left of it: GDAL's default strips of 16 rows (one MCU row of 4:2:0) of the corpus's large image took 883,799 bytes, the image as one JPEG 811,497; its 256x256 tiles 828,827. Now each DCT part's edges are kept (`JEdge`, `edge_push()`): its bottom row's blocks, their counts and side information (`JSide`: the border pixels, the DC residual, the edges' errors, the mask, the activity, the chroma sums), and while it is the latest part, its right column's (the side arrays hold two rows, so the column's is taken as each row ends); a ring of up to 1,024 parts and 8 MB (the latest's column not counted). Before a part's coefficients (`stitch_open()`), where some kept part has its components, sampling, quantization (with the shifts) and width, `ctl(kCtlStA)` the distance back of the part whose bottom row is the row above its first (0 none); where the latest has its form and height, `ctl(kCtlStL)` 1 if it is to the left. `code_block()` then reads the blocks above, left, above-left and above-right past the part's first row and column from them (`JPlane::top`, `lft`, `tlc`, `trc`; the side arrays have an entry before each row, `ri()`, for the left column's): the above-left and above-right corners from the parts beside the one above, where those continued it to their left (`JEdge::lst`). The compressor picks the kept part whose bottom row's luma pixels (row 7, `JSide::border`) differ least from the part's first row's (the coefficients' IDCT), and takes it if that sum is at most twice the first row's differences from the second plus 1 per pixel (`ST_T`, `ST_E`); the left one alike by columns. GDAL's strips of 16 rows 883,799 to 813,619 (with the tables in every strip: 884,047 to 814,006), of 256 rows 817,773 to 812,584, tiles 828,827 to 814,983 (the corners' blocks and the right neighbours' are what is left), the COG with overviews (512x512 tiles) 1,130,503 to 1,122,248; Pillow's TIFF 327,798 to 324,650, ImageMagick's 322,898 to 322,700, the corpus's `x_tiff_jpeg.tif` 36,886 to 36,576; small GDAL TIFFs of a 320x240 crop: tiles of 64 7,384 to 7,282, of 32 without YCbCr 18,915 to 18,584, strips of 16 rows 7,232 to 7,066, greyscale strips of 8 rows 6,016 to 5,798. Unrelated images of one size and tables (eight 512x512 crops, cjpeg -quality 85, one after another) 113,732 to 113,748 (one taken: taking every one, 113,991); the corpus's Motion JPEG frames none taken (+1 byte), an AVI of 30 frames 317,693 to 315,763 (some taken); the other files the same but for the version byte. Memory: the strips' kept rows 8 MB more at most (87 to 95 MB on the strips of 16 rows) |
| Images with the image before as context (after parts that continue earlier ones) | none | archive version 8. Motion JPEG's frames and a burst's photographs are images of one form one after another, each coded alone: a still scene of 640x480 (ffmpeg's MJPEG, `-q:v 3`, 30 frames, with noise) took 1,332,480 bytes, about what 30 different images would. Now the compressor keeps an image for the next where the next image within 1 MB has its frame (the SOF's marker, precision, size, components and sampling: `next_form()`), it is not cut or lossless, and it has 256 luma blocks to 2^20 blocks: its part is of kind 4 (`kPartJpegKept`), and the model keeps its planes as coded (`tmp_keep()`). Before the coefficients of an image of the kept one's form (components, sampling, sizes and quantization: `tmp_open()`), `ctl(kCtlTmp)` 1 if the kept blocks are its context, and then the motion, `ctl(kCtlMvX)`, `ctl(kCtlMvY)` (2v, or -2v - 1): the kept image's pixels at (x + dx/4, y + dy/4) predict this one's at (x, y), in luma pixels (a chroma plane's by its sampling). At (0, 0) the context is the kept blocks; otherwise each row of blocks (`tmp_row()`) is the DCT of the kept image's pixels (the IDCT of its blocks, three rows of them at a time) moved, between pixels a cubic filter (Keys, a = -1/2, weights in 1/4096, the edges' pixels past the edges), quantized by the image's tables (`j_moved_row()`). With it the model takes the context block as one more input of the fits (source 8 of `j_ls_table()`, the fits their own: `tls`, `tels`, `tdls`, made at the first such part), the count's prediction from its count, an edge's neighbours' count from its edge, the AC's and the edges' contexts from its value (clipped) and its DC as a 7th DC prediction and the DC fit's last input (each of these 0.05 to 1.2 % of the still scene and the pan). The compressor (`tmp_pick()`) finds the motion of least mean absolute difference between the luma pixels where they overlap by half at least: of the 4x4 means within 32 pixels, then of every 2nd pixel (4th, 8th: about 2^20 of them at most) within 3 pixels of that, then within 3/4 of a pixel (bilinear; `j_motion()`); it takes the blocks moved if their coefficients' differences from the image's take 1/8 fewer bits than the kept blocks' (the differences' sizes), and the context if the luma DCs' differences from it are below 0.7 of their differences from the left neighbours, on average. (By the DCs alone it took motions that lost an AVI of footage 1.7 KB.) The still scene 1,332,480 to 733,378 (59 % of its nonzero luma coefficients equal the frame before's); a pan of 2 pixels a frame 1,364,865 to 821,890 (without the motion 1,161,151), of (1.5, 0.75) 1,261,007 to 658,880 (in whole pixels 913,713, half 765,237, quarter but bilinear 704,205), of (3, -2) 1,113,633 to 547,431; an AVI of 30 frames of footage 315,763 to 306,034; the corpus's three frames, (8, 4) apart, 18,471 to 14,820; three photographs of 3000x2000 (Pillow, quality 90) a few pixels apart 1,255,046 to 877,949; the eight 512x512 crops 113,748 to 73,174; AVIs of six 160x128 frames (ffmpeg, `-q:v 4`) 4:2:0 13,118 to 8,957, 4:2:2 15,031 to 10,261, of five 168x136 frames 7.5 pixels apart 12,689 to 9,939; Pillow's grey frames 14,257 to 10,584, progressive 4:4:4 17,049 to 13,253; an image and its first 200 KB again (`x_a10_twice.jpg`) 754,230 to 624,749 (of a cut image, the blocks before the cut weighed: with all, none taken); a TIFF's strips and tiles, which keep each other but take none, 2 to 12 bytes more (`x_tiff_jpeg.tif` 36,576 to 36,580, GDAL's 256 tiles 814,983 to 814,995, its COG 1,122,248 to 1,122,258); the other files the same but for the version byte. Tried: the context's fits started from the others' (worse); no `kCtlTmp` where a part continues another (the AVI 315,765: its frames continue each other) Memory: the kept planes, the two luma planes' pixels while the compressor picks (the photographs: compressing 50 to 96 MB, decompressing 48 to 69 MB); time: compressing the photographs about 10 % more (the search), decompressing the same |
| Images with one of another size as context (after images with the image before as context) | none | archive version 9. A camera's JPEG holds its photograph, a preview of it (MPF's second image, after it: 1920x1280 of a 6000x4000 one, say; a raw file's previews, the smaller one first in the 5D Mark III's DNG) and inside it a thumbnail (Exif's 160x120): the same scene at other sizes, each coded alone; and a picture may be saved twice with other sampling or coding. Now the compressor keeps an image (not cut, not lossless: `try_jpeg()`) where the next image within 1 MB (`next_form()`) is a DCT image (SOF0, 1, 2, 9 or 10: the markers may differ) of its precision, with as many components (or either gray), of its shape (the sides' ratios within 1/16: not a TIFF's last strip), and smaller, larger or as large (not either way; of the same frame version 8 keeps it), or where one nested in it is such an image and smaller: its part is of kind 5 (`kPartJpegKeptS`), and after its own context `ctl(kCtlKeepS)` s: its pixels are kept reduced 2^s times (`tmp_keep()`: the IDCT of each block's top-left (8/2^s)^2 coefficients, as libjpeg's scaled decoding, integer bases in 2^13: `j_row_reduced()`), s the most, to 3, that leaves them no smaller than the largest of those images (0 for a larger one), at most 2^26 pixels. Before the coefficients of an image of as many components (or either gray: the luma alone), `ctl(kCtlTmp)` 1 if the kept pixels resampled to its size are its context (`scaled_open()`), then `ctl(kCtlKern)` the kernel: 0 box, 1 triangle, 2 cubic (Keys, a = -1/2), 3 Lanczos-3 (a table in 1/64), its support widened by how many times smaller the image is, as Pillow's resize and other libraries' do (`JScaler`: weights in 2^14, the largest taking the rounding, 64 at most; across into a ring of the rows a row of blocks takes, then down), each block the DCT of its pixels quantized by the image's tables, a row of blocks at a time as the model codes them (`tmp_row()`, as version 8's moved frames). The model takes it as it takes version 8's (the same fits and contexts). The compressor takes the kernel whose luma prediction's coefficients differ from the image's by the fewest bits (their sizes, over every 4th row of blocks, of images of 64 rows or more: the same picks as over all of them, in a third of the time), and the context by version 8's rule on those rows' luma DCs (16 blocks at least). A 4096x3072 photograph (Pillow, quality 92) with a 1638x1228 preview after it (Lanczos, 85): 1,079,632 to 916,209 (the preview 210,659 to 47,236); with the preview before it 1,090,271 to 959,375 (the photograph 15 % smaller from it); with a 640x480 one after it (bicubic) 917,389 to 880,003, a 160x120 one 873,436 to 871,738; previews made by each of Pillow's filters at 1/2.5 and 1/6 cost 22 to 31 % of what they cost alone (box's the most: 63,306 against 205,024); of a 1024x768 picture, its 410x307 preview before it 71,125 to 62,899, the picture saved again in 4:4:4 and progressive after it 114,414 to 75,281; a 480x320 photograph in 4:2:2 with a progressive 4:2:0 preview 16,124 to 14,963; the 18 images with thumbnails 3,412,332 to 3,399,478 (a gray image's colour thumbnails, by the luma alone: 129,664 to 126,629); the 5D Mark III's DNG 19,815,988 to 19,798,713 (its 5760x3840 preview after the 1024x683 one, 5.6 times as large); the corpus's `x_exif_thumb.jpg` 624,232 to 622,634 and `x_two_opt.jpg` 354,030 to 353,187; the README's test corpus 5,871,409 to 5,871,391 (its `x_nested.jpg` 1,396 to 1,378); the other files the same but for the version byte (the CR2s' 160x120 thumbnails hold their 3:2 previews between black bars: of another shape, not taken). Estimated first (numpy): the kernel the preview was made with leaves about 0.05 of its energy, another 0.12 to 0.23; the photograph halved by the DCT nearly as good as whole (0.051 against 0.050), by 2x2 means 0.060. Tried: area-weighted resampling (each pixel's overlap) alone, before the four kernels (the preview 936,554); as a fifth kernel (a box preview 3.6 KB larger, the kernel picked by the bits not the one that codes best; a bilinear one 2.4 KB smaller): dropped; the planes predicted whole before the image is coded (compressing the DNG 383 to 516 MB; a row at a time 387). Memory: the kept pixels (compressing the 4096x3072 photograph and its preview after it 68 to 77 MB, the photograph's samples halved), and the decompressor lets the planes' buffer go where it is over twice the next image's (the photograph's 38 MB of planes stayed through the preview: 87 to 76 MB, against 70); the DNG compressing 383 to 387 MB, decompressing 398 to 381; time (user and system, the least of three runs on one core): the 4096x3072 photograph and its preview after it compressing 3.45 to 3.50 s, decompressing 3.51 to 3.53 s; the preview before it 3.34 to 3.70 s and 3.47 to 3.66 s (compressing, the four kernels' trials over a quarter of the photograph's rows each, then the coding's; the context's fits), 0.2 s less each since the down pass sums each tap's row for a block's 8 columns at once and the context's test takes the kernels' rows |
| JPEG-LS images (after images with one of another size as context) | raw | archive version 10. JPEG-LS (ITU-T T.87; DICOM's transfer syntaxes 1.2.840.10008.1.2.4.80 and .81; CharLS, DCMTK, ffmpeg write it) has a frame of its own (SOF55, 0xF7), parameters in LSE segments (0xF8), and in each scan's SOS its NEAR (Ss), interleave mode (Se: 0 a component a scan, 1 by lines, 2 by samples), point transform (Al) and mapping table (the selector byte). The parser takes them (`tag_LSE.inc`: an LSE of id 1 gives MAXVAL, T1, T2, T3 and RESET, 0 for T.87's default, until the next SOI; other ids are skipped). A scan is recoded where it is lossless (NEAR 0; since version 18 near-lossless too, below), without point transform, restart interval or mapping table, its components sampled 1x1, interleave mode 0 with one component and 1 or 2 with several (`scan_decodable()`). One codec (`jls.inc`) decodes and writes, as CharLS codes: the three gradients quantized by T1..T3 to one of 365 contexts (A, B, C, N), the sign folded, the median of Ra, Rb, Rc corrected by C predicting the sample, the error taken modulo the range, mapped and Golomb-coded with k from A and N, its length limited (LIMIT, from max(2, ceil(log2(MAXVAL+1))) bits); where the gradients are all 0 a run of Ra (RUNindex, J), the sample that ends it in one of two contexts; a RUNindex for each component in a line-interleaved scan; in a sample-interleaved one a pixel's components in turn, a run where each component's gradients are 0, the sample that ends it coded for each component from its Rb. Each line's first sample's Ra is the one above it, its last's Rd its Rb, the first line's line above zeros. The decoder (`decode_scan_ls()`) reads a byte at a time (after 0xFF 7 bits; 0xFF then a byte from 0x80 up a marker) into the capture's planes, a sample a short; the padding bits of the scan's last byte go to the side log, the bytes after them before the marker are the scan's tail (DCMTK pads with FF before EOI, CharLS with a zero byte after a last FF). The writer (`enc_scan_ls()`) codes the samples again and puts padding and tail back. The samples are coded by the lossless model (`JModel::code_ll()`, version 4's: the components of one size as one mosaic, its period, low bits, bits and rows picked as for a SOF3 image), so one image interleaved any of the three ways codes to one size (a 300x100 RGB picture's samples 33,867 bytes; with its headers and padding, from CharLS's 41,700 by components, 41,233 by samples, DCMTK's 42,108 by lines: 33,909, 33,905, 34,160; coded as bytes, version 9, 41,654, 41,069, 41,607). A 1024x768 photograph in gray (ffmpeg) 331,933 to 296,611 (as bytes 330,176), in RGB (DCMTK, by lines) 1,071,300 to 864,411 (1,066,067); a gray one stored as RGB (DCMTK) 39,024 to 14,635 (38,173); pydicom's test files: `MR_small_jpeg_ls_lossless.dcm` (64x64, 16 bits) 6,124 to 4,568 (5,165), its CT (128x128, 16 bits, CharLS) 14,251 to 12,905 (14,261); a 2-bit image 1,129 to 716 (1,107); noise about 10 bytes larger than as bytes, a flat 5000x40 image (708 bytes of runs) 69 against 50. Time: about 0.7 µs a sample, compressing or decompressing (the RGB photograph 1.69 and 1.53 s, the gray one 0.53 and 0.48 s: user and system, the least of three runs on one core). Not taken (raw): near-lossless scans (NEAR above 0: their samples are not the image's, the errors quantized; coding them would take the quantized errors; taken since version 18, below), CharLS 2.4's files with a MAXVAL other than 2^P - 1 (it writes the LSE but codes the scans as if MAXVAL were 2^P - 1: not T.87's), ffmpeg's sample-interleaved colour files (CharLS and ffmpeg decode them alike, but its encoder departs from T.87 there: the scan written again is not theirs), restart intervals, subsampled components, and an image cut short (its last scan's end not reached). Tried: the lossless model's classes not split by the mosaic row's half, as a JPEG-LS image holds no mosaic: some images smaller (a 131x97 RGB one, CharLS by samples, 5,933 to 4,931), the photographs and the raw files' images larger (a crop of the 350D's 3.6 %): kept as it is |
| Lossless images with the frame before as context (after JPEG-LS images) | none | archive version 11. A DICOM file holds a series' frames one after another (an ultrasound or angiography cine, a multi-frame CT or MR), each a JPEG image: lossless ones (SOF3 or JPEG-LS) were coded each alone. Now the compressor keeps a lossless image (not cut) where the next image within 1 MB has its frame (`next_form()`, which takes SOF55 too), at most 2^24 samples (a part of kind 4, as version 8's), and the model keeps its planes as coded (`JModel::lk`), and the image kept before it (`lk2`). Before the samples of a lossless image whose planes are as large as the kept one's, `ctl(kCtlTmp)` 1 if the kept samples are context: the compressor's choice (`ll_tmp_pick()`), where, in blocks of 8x8 samples (every other row of them), the least of the errors of seven predictions (the median predictor, W, N, and T, W + T - TW, N + T - TN, the median plus T less the kept image's median: T the kept sample in the sample's place) is less than 31/32 of the three's without T (the frames below that gain 0 to 0.95; a pan 0.997, a perfusion CT's two frames, slices 10 mm apart, 0.996; a camera's DNG tiles, all of one frame and each kept for the next, mostly 0.985 to 1). Then `code_ll_group()` reads the kept image's rows y - 1, y and y + 1 as it reads the image's (its mosaic, its rows, without the low zero bits), and, with fits and errors of their own (`tlfit`, `tll_err`, `tll_nl`, made at the first): the fits take T, TW, TE, TN, TS and TNW less W as inputs too, in a mosaic the kept sample to the left (of the colour coded before in the pixel), and, where the image kept before has the planes' size too, its sample in place; the blend takes T, W + T - TW, N + T - TN, the median predictor plus T less the kept image's median, in a mosaic L + T - TL, and the two kept samples' mean; their errors in the blend their class's times eT + 4 << lsh over eS + 4 << lsh (eT the frame's change at W, N, NW and NE, eS the residuals there), within 1/16 and 16 times; and the contexts' d2 is W + T - TW's, d3 T's. Results (input; version 10; version 11): pydicom's `emri_small_jpeg_ls_lossless.dcm` (MR, 10 frames of 64x64, 16 bits) 42,834; 34,690; 33,896, made SOF3 by DCMTK 40,584; 34,809; 34,016; 16 of the 120 frames of `color3d_jpeg_baseline.dcm` (ultrasound, 640x480) as JPEG-LS (CharLS) in gray 936,768; 797,044; 626,209, in RGB (by lines) 2,747,254; 1,486,982; 943,552; `eCT_Supplemental.dcm` (the perfusion CT, made JPEG-LS by DCMTK) 89,528; 63,575; 63,576; the DNGs 11,161,202 to 11,161,789 (the Pixel's 191 tiles) and 19,798,713 to 19,799,031 (the 5D Mark III's 383), the flags; frames of the AVIs as JPEG-LS: 15 of footage in gray 384,920; 280,134; 265,400, with noise (sigma 2) 2,105,440; 1,991,879; 1,963,512, 10 in RGB 873,458; 634,140; 600,518, 6 of 320x240 SOF3 94,896; 27,240; 23,654, 10 of a still scene in 12 bits with noise (sigma 8) 2,399,228; 2,328,931; 2,201,128, in RGB (sigma 1.5) 1,164,262; 1,043,057; 996,775, 10 of a pan 1,392,554; 1,266,494; 1,266,496 (not taken: motion is not searched; taken, 1,269,743). CPU time (the least of 3, under load): the RGB ultrasound 6.0 to 7.1 s compressing, 5.5 to 6.7 s decompressing, the gray one 2.1 to 2.5 and 2.0 to 2.5 s, the footage 1.5 to 1.9 and 1.4 to 1.9 s (the fits' 8 inputs and the blend's up to 6 predictions more); where the flag is 0, 0.7 % more instructions (the pan: 22.94 to 23.10 billion compressing, 21.05 to 21.21 decompressing); memory, the RGB ultrasound's, 19.6 to 23.5 MB compressing, 18.3 to 21.7 MB decompressing (the two images kept). Estimated first (numpy): one prediction from the frame before (T, W + T - TW, ...) has more entropy than the median predictor's but in a still scene; a least-squares fit with the frame before's samples 16 % less (8 % with noise), a pan's the same. Tried, for the choice: W + T - TW's errors against the median predictor's over every 4th row, the image taken below 4 times (the CT's 67; but the tiles taken too: the Pixel's DNG 0.6 % larger, the 5D Mark III's 0.3 % smaller; below 2 or 1.5 times, footage that gains 5 to 13 % not taken), the errors' bit lengths, or W + T - TW where it erred less than the median at W and N: neither tells the tiles from the frames. `OBXXXX1A_2frame.dcm`'s second frame (ultrasound, 800x600) is its first inverted: 23 % smaller with the fits' inputs from it, as their weights learn the sign, but the choice does not take it (1.0). Tried, over these files but the CT and the SOF3 ones (each step's sizes in all, added in this order): the predictions' errors by the frame's change (`LL_TLOC`) 0.04 % smaller; the frame before that one (`LL_T2`) 0.3 % (the ultrasound 0.2 to 0.3 %, the still scene 0.8 %, the footage 0.8 % larger); d3 T's (`LL_TD3`, without it 0.7 % larger, the RGB ultrasound 4.0 %); d2 W + T - TW's (`LL_TD2`) 0.4 % more (3.2 %); d0 or d1 from the frame before then 0.6 or 0.3 % larger, `aal` the frame's change the same: dropped; the colour coded before in a mosaic 0.1 to 0.2 % on RGB footage (the ultrasound's RGB frames are coded with period 1: nearly gray) |
| Cut JPEG-LS images (after lossless images with the frame before as context) | raw | archive version 12. A JPEG-LS image that the input's end cuts short inside its last scan, or after it before the marker, is a part of kind 3, as a cut Huffman-coded one: capturing (`f_cut`), `jl_scan()` keeps the lines read before the one that ran out of bits (`e_short` at the input's end, not a marker), `e_cut_mcus` their samples (the scan's MCU a pixel, `MCUs_per_row` the width), and the planes past them stay zero; a scan whose lines are all whole but that no marker follows is cut after them, its padding bits not logged. The writer (`w_cut`) encodes that many lines and leaves the bits of the last byte, which belong to the next line, to the tail. Cut at the line: a code's bits do not end where a sample's do (a run's codes span samples), and a line costs its half on average as tail bytes. Damaged ones: the line its data went bad in (a code past its limit, a run past its line, a marker) gives where the damage is (`pj_span::bad`, the input's position at the line's start), and `try_jpeg()`'s parse cut there keeps the lines before it (data decoded from damage that reads as codes writes again the same). Cut at two thirds: `sg.jls` (CharLS, gray) 8,683 to 8,058 bytes, a 16-bit one 5,683 to 4,153, the photograph (ffmpeg) 220,056 to 200,157, DCMTK's RGB by lines 25,355 to 10,035, the MR series 22,624 to 22,203 (its frames before the cut whole images), the RGB ultrasound's 1,831,502 bytes 770,586 to 684,996. Damaged: 50 bytes zeroed in the middle 13,015 to 12,559 and 330,133 to 315,857, a bit flipped a third of the way in 13,020 to 12,907 and 330,176 to 321,641. CharLS's files with a MAXVAL that is not 2^P - 1, whose predictions CharLS corrects by masking with MAXVAL (not T.87's clamp), decode until the samples differ, and are now recoded up to there: 6,530 to 5,573, 4,094 to 4,098 (no line before), 3,962 to 4,134 (as for damaged Huffman-coded images, the compressor keeps what verifies) |
| Base64 and hex text (after cut JPEG-LS images) | raw | archive version 13. Where the text of FF D8 FF starts (`tx_find()`, beside the search for FF D8 FF: base64's "/9j/", its URL alphabet's "_9j_", hex's "ffd8ff" or "FFD8FF", JSON's "\/9j\/" as PHP writes base64) after a byte not of its alphabet (nor base64's '='), `tx_scan()` reads the text: its first line's length L (in symbols: "\/" is one), lines of L after it that end as the first does (LF, CR LF, CR, "&#xA;", "&#10;", "\n", "\r\n": `kTxEol`) and start with as many spaces or tabs (up to 255: Apple's XML plists, YAML), the last one shorter, base64's '=' that pad it; an empty or a longer line, another ending or indent, or 2^28 symbols end it. Its bytes, decoded, must give the text again (`tx_encode()`: the bits past the last byte zero, a line ended before the character that would make it longer than L, one case of hex); text that ends inside a quantum (cut short, or at a character not of its alphabet) leaves the characters of its last bytes raw. `tx_try()` swaps the bytes into `src` (`in_eof`, `src_off` 0; the tables-only streams' tables saved) and parses them as the main loop does: their first image must be taken (else nothing is coded, and the text's characters are raw: no image starts inside it but at a line's start), and the images after it are tried, the rest raw parts. The raw bytes before the text are coded only once its first image is (`tx_head()`), so text not taken does not split raw parts. The part (kind 6) gives the bytes' length and the form; the decoder runs its parts into `sink` (the bytes), then writes the text, which the CRC covers. Made files (two JPEG images of 19,381 and 111,851 bytes, 9,846 and 87,446 as parts): an email (Python's `email`, CR LF, 76) 130,768 to 97,521 bytes, a data URI in HTML 18,913 to 9,914, URL-safe unpadded in JSON 110,787 to 87,480, XMP's "&#xA;" 19,412 to 9,950, a JSON string's "\n" 19,307 to 9,881, PHP's `json_encode` 18,884 to 9,867, an XML plist's `<data>` (tabs) 19,190 to 9,935, YAML (spaces) 111,624 to 87,511, an RTF picture (hex, 128, CR LF) 18,578 to 9,899, `xxd -p` 110,670 to 87,457, a 1.8 MB photograph in an email 1,752,563 to 916,272 (the photograph 916,209; 3.7 s to compress instead of 2.9, 3.6 to decompress instead of 3.3, as the photograph alone); cut at two thirds 12,506 to 7,331, a character changed 110,767 to 89,514, a '!' a third of the way in 111,433 to 104,215. A 4.7 MB CSV of numbers (its '9's and '8's looked at) is coded as before in the same time. Text inside an image's headers (an XMP thumbnail in APP1) is not looked for: the headers are the blob's bytes |
| Bytes before a marker that are not one (with version 13) | stop | the compressor's look at an image's frame (`frame_at()`, for `next_form()`: whether the next image, or one inside it, is its context) skips them, as the parser and libjpeg's decoder do, instead of giving up: a photograph with two zero bytes before its DQT takes its thumbnail as context again, 10,790 bytes to 9,850 (9,846 without them). Fill bytes (FF) before a marker, junk after a scan or between scans, and bytes after EOI were already recoded. The format does not change |
| Segments and threads (after base64 and hex text) | one archive, one thread | archive version 14. The driver has the whole input; one of 8 MB or more (`2 kSegMin`) is cut into segments (`pj_segments()`), each compressed as an archive of its own (with the store fallback) by a pool of threads (`-t N`, default one per CPU, 8 at most: `pool_run()` in `pjpg.cpp`, pthreads or Windows threads), the decompressor the same way. A segment is n / 16 bytes (`kSegN`) or 4 MB if more; each cut is at the first image that starts that far after the one before (JPEG images walked from the start by their segments and scans, `pj_image_end()`, so one inside another, a thumbnail, is passed over; text that holds one, `pj_text_at()`, to the end of its base64 or hex, `pj_text_end()`), else there unless an image holds that spot (then at its end); the last segment is half a segment or more. The cuts are the input's alone, so the archive is the same whatever the threads. Each segment starts with fresh statistics: on 12 photographs (wallpapers, 32,696,320 bytes in a tar) the segmented archive is 25,779,601 bytes, the whole one 25,827,288 (the model learns a photograph in its first blocks); on the test images, many of them the same picture at other sizes and qualities (34,355,200 bytes), 18,134,590 instead of 17,329,574, +4.6 % (each segment learns its pictures again); an email with three photographs (14,851,409), 8,561,742 instead of 8,571,699 (cut at the end of the first one's base64). On four CPUs the twelve photographs compress in 28.8 s instead of 96.3 s in one thread and decompress in 26.7 s instead of 91.6 s, in 816 and 837 MB instead of 311 and 308 (each thread a segment's model). Static state: the parser's is the coroutine's, the error trap `thread_local` already, the least-squares fits' scratch (`ols.inc`) now `thread_local`. Added after version 19: `-s`, no segments (the archive one of version 19's, the decompressor's as any): an image after a cut loses the one before it as context, which costs a burst much: 12 photographs of 3000x2000 cropped a few pixels apart from one (Pillow, quality 92), 9,479,513 bytes in one file, two segments 3,166,080 bytes (20.4 s on two CPUs, 37.7 s of CPU), one archive 2,933,134 (30.3 s); 32 of the test images (19,752,830 bytes, four segments) 13,129,413 against 13,171,740 whole. Not taken: cuts that avoid an image the one before predicts (which a cut cannot tell without decoding both: a burst's photographs and a camera's unrelated ones share their frame, tables and sizes) |
| Two sets of value contexts (after segments and threads) | one set | archive version 15. The tuned contexts (section 15, `IDX/l3v/ac.idx`, `ed.idx`, `dc.idx`) lose to komla-jpeg -3's on some images: a smooth photograph of 20 MP at quality 99 (gd-jpeg, 4:2:0, 3,131,701 bytes) took 1,752,942 bytes, komla-jpeg -3 1,708,298 (pjpg's values 3 to 5 % larger, its counts within 2 %), and with komla-jpeg -3's contexts in place of the tuned ones 1,676,944; on 56 photographs those take up to 1.2 % more. So both sets are kept: `ah`, `eh` and `dh` (`IDX/l3v/ah.idx`, `eh.idx`, `dh.idx`: the contexts of `ac`, `ed` and `dc` before tuning, komla-jpeg -3's, over the same variables; `famvars.inc`'s `PJ_VALT`). The archive's first plane of each index (luma, the chroma planes) with 4,096 blocks or more (`kVtMin`) runs a trial over its first eighth of rows, 16,384 blocks at most (`kVtMax`, in whole rows): `ac`, `ed` and `dc` code its values, and `ah`, `eh` and `dh` learn them too (`jv_fam::dry`: their statistics updated, nothing coded); over the trial's second half each counts the bits it would take (`meter`, `cost`, from `pj_cost12`); at the trial's end each pair keeps the other set for the rest of the plane, and for the later planes of its index with 4,096 blocks or more, where that took fewer bits by more than 1/256 (`vpick()`, `vdec_`; `vpair()` codes a value with the plane's set); a smaller plane (a thumbnail's, a camera preview's) takes the tuned set, whose coarser contexts learn faster (the 20 MP photograph's thumbnail 305 bytes smaller so). A second trial would be unfair: the other set has learnt only the first one's rows, so on an image that repeats them (a file with an image twice, damaged: both images cut) it seemed 17 % better, was taken, and coded the rest unlearnt, 1.06 % larger than version 14; Motion JPEG clips came out 0.1 to 0.2 % larger, and one 2.5 % smaller (its first frame's trial, 320 blocks metered, too short to show what the later ones did): with one trial, as by version 14. The decoder does the same, so nothing is coded for it. The other set's tables are mapped when a plane first runs a trial (`Model::valt_map()`), and from an image of 2^17 blocks on the value tables are on 2 MB pages where Linux has them (`Model::vhuge()`, `tc_huge()`: about 10 % faster on such images). On the 56 photographs (37,467,227 bytes with version 14) a margin of 0 took the other set where it then lost (+0.24 % on two), of 2/256 or 4/256 left it where it would win; with no bound on the trial's blocks the 20 MP photograph is 1,683,962 bytes, with 8,192 1,678,601 but a 10 MP one 0.15 % larger. Results: the 20 MP photograph 1,680,054 bytes (1.7 % under komla-jpeg -3), a 640 x 640 crop of it 28,294 instead of 29,500; the 56 photographs 37,454,788 instead of 37,467,227 (-0.03 %: a 10 MP photograph -1.0 %, two of 1 MP at quality 97 and 99 -0.4 and -0.7 %, the most lost +0.1 %, by one at quality 75); of the 256 files of the round-trip corpus (the 56 among them), 221 coded as by version 14, the other 35 from 4.2 % smaller to 0.1 % larger. Time, compressing and decompressing, 10 to 27 % more than version 14 (the other set learning in the trial, its tables' first pages, and where it is taken its larger tables): 1.34 s instead of 1.10 to compress a 1 MP photograph at quality 99 (komla-jpeg -3 1.68 s), 7.9 s instead of 6.6 for the 20 MP one (komla-jpeg -3 12.7 s); memory 40 to 100 MB more (264 MB for the 20 MP photograph instead of 172, 63 MB instead of 22 for a 1 MP one at quality 85) Not taken (after version 18): both sets' probabilities mixed at each decision (both coding every value, a learnt mixer of their two stretched probabilities and a bias by the decision's slot, measured offline on every decision of each): on a photograph at quality 90 0.13 to 0.21 % larger than its better set alone, at quality 97 0.17 to 0.25 % smaller (by family), for twice the values' time: the two sets' errors go together |
| The trial only where quantized finely (after two sets of value contexts) | every plane of 4,096 blocks | archive version 16. Where a plane is quantized coarsely the two sets code alike, and version 15's trial chose by the noise of its few rows: over 94 files (the 56 photographs, the corpus's 33, the 20 MP photograph, two Motion JPEG clips, a burst and a still scene) 11 took the other set in a plane where it then lost (up to 0.1 %: crops at quality 75 to 90, the chroma of photographs and of a progressive 4:4:4 image), and an image whose planes all keep the tuned set ran the trial for nothing (a 1 MP photograph at quality 85: 0.23 s instead of 0.17, 63 MB instead of 22). Now a plane runs the trial, or takes the choice of an earlier one of its index, only if its 63 AC quantization steps sum to 800 or less (`kVtQ`, `vfine()`; at 8 bits of precision: a 12-bit image's steps are 16 times as large), a quality of about 90 or more by the IJG luma table (its 90 sums to 733, its 85 to 1,104); a coarser plane takes the tuned set, and no trial maps the other set's tables. Thresholds of 300, 600, 800 and 1,000 against version 15 over the 94 files: +4,410, +4,512, -1,381 and -974 bytes (below 733 a 10 MP photograph's luma, 1.0 % smaller with the other set, is left out; from 888 the chroma of two photographs that lose 0.03 % is in). Results: the 94 files 1,381 bytes smaller (12 from 361 bytes smaller to 170 larger, the 20 MP photograph and the others the same but for the version byte); the 56 photographs 37,453,723 bytes instead of 37,454,788, each smaller than komla-jpeg -3's archive (37,861,860 in all; the kingfisher, 31 bytes larger with version 15, 2,902,697 against 2,902,781); of the 256 files of the round-trip corpus, 230 coded as by version 15, the other 26 from 361 bytes smaller to 170 larger (a camera's previews and photographs 253 to 306 smaller, a DNG's 95 larger, a GDAL TIFF's tiles 244 smaller). Time and memory where every plane is coarser (the least of three runs; compressing, decompressing): the 1 MP photograph at quality 85 0.23 and 0.22 s and 63 MB to 0.17 and 0.17 s and 22 MB, as version 14; a 10 MP one (steps 1,138) 7.36 and 7.07 s and 167 MB to 7.13 and 6.87 s and 82 MB; a crop at quality 75 0.36 and 0.37 s and 58 MB to 0.34 and 0.34 s and 27 MB. Where only the chroma is coarser, as in most of the photographs, the luma's trial maps the other set's tables: the same. Tried, to spare the decompressor the trial: the compressor's trial on tables of its own, its choice coded at the trial's end (the other set then starting there, unlearnt): 0.26 % larger where that set is taken (the 20 MP photograph 1,684,426), shorter trials worse; the other set's tables with half the rows (99 MB instead of 127 for a 1 MP photograph, the 20 MP one 1,268 bytes larger); both sets mixed rather than one picked (the bits each decision would take, both sets' probabilities averaged or mixed: 0.1 % less on a 1 MP photograph at quality 99, nothing on others, for twice the values' time) |
| Both sets over a sequence's frames (after the trial only where quantized finely) | a sequence's frames as any plane | archive version 17. komla-jpeg -3's finer contexts learn slower: over a clip's first frame they take 1 to 9 % more bits than the tuned ones, after a few frames up to 9 % fewer (an AVI of 30 frames of footage, its chroma), and for one family half (a DICOM file's 120 colour frames, its chroma's `ed` values); version 16 never tries them in a clip of small frames or of frames quantized coarsely, and a large one's trial sees them over the first frame's rows, unlearnt. Now a plane of a part that takes the part before as context (`kCtlTmp` 1: `tcon_`) and is kept for the next (kind 4), among the first six of its index (`kVsN`, `vsq_`), is coded in the sets its index chose last (at first the tuned ones), each family's other set learning its values too (`dry`, `vpair()`), the bits of both metered over the whole plane; then each family takes the set that took fewer (`vpick()`) for the later planes of its index in the sequence, of any size or quantization, and for any plane that version 16 would give an earlier choice. The frame that starts a sequence is coded as any plane, and so are images of one size that do not predict each other (a TIFF's tiles, one camera's photographs), where a choice made over one would not fit the next: with the kept part alone as the sign (the first frame learnt by both too), images concatenated two by two lost 371 bytes (one's 1,024 chroma blocks choosing for the next pair) and three of a GDAL TIFF's tilings 20 to 28 bytes. Frames learnt by both, over 7 sequences (6,809,210 bytes with version 16): 4: 73,984 bytes smaller; 6: 74,782; 8: 74,880; 12: 78,556; each such frame takes about twice its time. Results: the AVI of 30 frames 306,034 bytes to 292,035 (4.6 %); clips of 640x480: a still scene 733,378 to 730,680, pans 821,890 to 821,409, 658,880 to 657,911 and 547,431 to 543,154; a burst of three photographs 877,949 to 875,512; the DICOM file 2,863,648 to 2,813,727 (1.7 %); of the 256 files of the round-trip corpus, 249 coded as by version 16 but for the version bytes (a segmented DNG's in each segment), the other 7 these. Time (the least of three; compressing, decompressing) and memory: the AVI 2.67 and 2.28 s and 89 MB to 3.09 and 2.61 s and 119 MB; a pan 4.47 and 3.88 s to 4.82 and 4.30; the burst 4.74 and 4.46 s to 5.10 and 4.89; the DICOM file 15.9 and 13.3 s to 18.7 and 16.1 (every family there then in komla-jpeg's set, the slower). Tried: a choice only where a family took 1,024 bits or more in the plane, or by the bits summed over frames until 4,096 or 16,384: no better |
| Near-lossless JPEG-LS images (after both sets over a sequence's frames) | raw | archive version 18. A near-lossless JPEG-LS scan (NEAR, its Ss, above 0: DICOM's 1.2.840.10008.1.2.4.81, DCMTK's `+en`, CharLS) quantizes each prediction error to steps of Q = 2 NEAR + 1 and codes the steps; its samples are the decoder's, each within NEAR of the image's. `jls.inc` decodes and writes them by T.87, as CharLS does: the gradients 0 within NEAR, the default thresholds T1..T3 raised by 3, 5 and 7 NEAR (over T.87's base for a MAXVAL below 128 too; T1, given or not, at least NEAR + 1), RANGE (MAXVAL + 2 NEAR) / Q + 1, the error quantized (`jl_quant()`) and taken modulo RANGE, B updated by the error times Q, the sample rebuilt as Px plus the steps times Q, wrapped by RANGE times Q outside -NEAR .. MAXVAL + NEAR and clamped (`jl_fix()`); T.87's other mapping only for NEAR 0; a run while the samples are within NEAR of Ra, its end's type by Ra and Rb within NEAR. CharLS decodes 13 files (gray, 16 bits, the three interleave modes, NEAR 1 to 5) as it does. The scans written again from the decoder's samples are the input's: at each sample one number of steps gives it (Px plus the steps times Q lies within -NEAR .. MAXVAL + NEAR, and the clamp moves it NEAR at most), a run's samples are Ra and the sample that ends it is not. Those samples coded as a lossless image's took more than the input (CharLS's 200x150 gray, NEAR 2: 11,560 bytes against 6,397), their errors from any prediction spread over Q values for each step. So the model keeps T.87's state as its decoder (`code_ll_group()`; `JInfo::lsnear`, and of each component its scan's NEAR, interleave mode and MAXVAL, T1, T2, T3, RESET: `llsel`, `lsilv`, `lsp`): each component's two lines with T.87's borders, the contexts' B, C and N (a set for each scan of one component; one for a sample-interleaved scan's components), the runs. The components are one mosaic in the scan's order: period n, the mosaic's rows, no low zero bits, none of them coded; the components of separate scans, each of its own state, are interleaved too, as the order of each one's samples is its scan's. A line-interleaved scan's contexts run over a line of each component in turn, an order the mosaic does not follow: its rows are the components' lines one after another (`pln`: period 1, one set of contexts, a run for each component; a class for each component and half line), and a component after the first takes the previous one's samples in its column where the mosaic takes the other colour's (L, LW, LN, LNN and their residuals at `co`, RN and RNN at `ro`: the next component's above, the first's to the right for the last; `cr`), the first none, as a gray image's. Where the gradients are not all within NEAR (the regular mode) and at a run's end, a sample is coded as its steps from Px (modulo RANGE) less the steps of the blend's prediction (rounded; their fraction, in eighths, the value's), the contexts as a lossless sample's but in half samples, the signed ones in Px's direction (the sign of its context); at a run's end whose Px is the run's value (Ra and Rb within NEAR) the steps are not 0, and are coded without it (the prediction's steps folded to match). In a run, whether it ends at the sample (`ls_bit()`): four contexts (the run's length so far and whether the samples above, at and after it, are within NEAR of its value; how far the blend's prediction is from it, by Q, and the blend's error; whether the four samples above around it are its value; all of the first two with the prediction's distance and the error coarser), each a probability at the rates 1/32 and 1/256, the eight mixed in the stretched domain by weights for the run's length so far (learning at 2^-17). A sample-interleaved scan's run is all of its components': one decision for the pixel, the samples above all within NEAR. Tuned over ten files (2,476,841 bytes; CharLS's, gray, RGB by components and by samples, 8, 12 and 16 bits, NEAR 1 to 7; 1,874,114 bytes at first, 1,809,432 at last): the contexts in steps (in units Q times larger) 0.8 to 1.2 % larger than in samples, in half samples 0.05 % smaller; the run's end one context (the first two's, finer), its probabilities averaged, rates 1/16 and 1/128: 0.8 % larger (by samples, a photograph's crop 4.2 %); without the fold at a run's end 0.85 % (by components 1.5 to 3 %). Results (input; version 17, as bytes; version 18): CharLS's 1024x768 photograph in gray, NEAR 2: 156,900; 154,668; 135,173; NEAR 1, 4, 7, 10: 203,863 to 178,395, 110,775 to 94,788, 80,451 to 66,526, 63,161 to 50,994 (version 17's); preset thresholds 155,494 to 135,464; in 12 bits, NEAR 5: 101,294; 98,584; 83,316; in RGB by components, NEAR 3: 443,696; 432,783; 328,248; by lines, NEAR 2: 529,326; 518,549; 402,457 (DCMTK's 530,532; 519,074; 402,899); by samples, NEAR 2 (DCMTK): 545,006; 496,348; 393,247; a 1536x1536 crop of a photograph by samples: 503,076; 403,190; 293,615; pydicom's CT (16 bits), NEAR 3: 8,570; 8,574; 7,159; a 300x100 RGB picture, NEAR 3, by components, lines and samples: 13,052, 13,201 and 12,527 (17,894, 17,655, 16,290); DICOM frames, each taking the one before as context (version 11's): 15 of footage in gray, NEAR 2: 242,928; 217,036; 155,651; with noise, NEAR 4: 382,746; 371,448; 300,120; 10 in RGB by samples: 482,484; 439,946; 345,965; 10 of a still scene in 12 bits with noise, NEAR 6: 880,636; 853,029; 780,595; cut at two thirds (their whole lines, version 12's): the gray photograph 104,600; 103,393; 89,380, the RGB frames 321,656; 294,978; 231,783; 50 bytes zeroed in the middle: the gray photograph 154,625 to 143,732, the RGB one by components 432,742 to 383,949 (up to the damage). Two of the corpus's files were near-lossless by lines: 518,549 bytes to 402,457, 7,832 to 5,816. Time: 0.35 to 0.7 µs a sample, compressing or decompressing (the gray photograph 0.42 and 0.38 s, losslessly 0.53 and 0.48 s; in RGB by samples 1.60 and 1.41 s; the crop 2.67 and 2.43 s; the gray frames 1.76 and 1.61 s: user and system, the least of three runs on one core). Not taken (raw), as before: a component's samples beyond MAXVAL (CharLS 2.4's files) |
| Images stored on their side (after near-lossless JPEG-LS images) | as stored | archive version 19. The model's contexts and tuning are not alike in a block's two axes: of 56 photographs (the tuning ones and the others), transposed by jpegtran, 49 took more bits, 0.46 % more in all (up to 1.27 %), 7 fewer (up to 0.78 %); flipped horizontally or vertically 0 to 0.2 % more, turned half way 0.02 to 0.1 %. No statistic of an image's coefficients told which (the first row's magnitudes against the first column's, the upper triangle's against the lower, the DCs' differences along each axis: correlations with the difference 0.02, 0.26 and -0.10). A camera writes its sensor's rows and the way it was held as the EXIF orientation: a portrait photograph is stored on its side (orientation 6 or 8; 5 and 7 mirrored), its content transposed from upright (and mirrored, which costs little). So an image whose header blob's first APP1 Exif segment has the orientation 5 to 8 in its IFD0 (`PjCoro::exif_side()`, the compressor's) is coded transposed: ctl(kCtlTr) 1, coded for each image neither lossless nor cut (0 for any other: 128 bytes more over the 308 files of the regression, 10 at most, a TIFF's 80 strips), and `PjCoro::code_tr()` codes its planes transposed (block (x, y) as (y, x), coefficient (u, v) as (v, u)) as an image whose sizes, sampling factors, tables and point transforms are transposed (a copy of `JInfo`), the planes transposed in place (`JModel::transpose_in()`: each block moves to its place along the permutation's cycles, i to i h mod (w h - 1), a bit a block marking those moved; the compressor's back after); the decoder decodes into its planes, zeros, as the transposed image's and transposes them back for the scan writer. Such a part neither continues earlier parts nor keeps its edges for later ones (a TIFF's strips carry no EXIF orientation); the part kept for the next one (Motion JPEG, a burst, a camera's preview) is kept in the layout it was coded in (`kp_tr`) and transposed, its blocks or pixels, sizes and tables, when the next one is coded in the other (`JModel::kept_orient()`). Results (version 18; version 19): the 56 photographs transposed, with the orientation 6: 37,562,907; 37,392,230 bytes (0.45 % smaller; 49 smaller, by up to 1.22 %, 7 larger, by up to 0.79 %); a 12.6 MP photograph at quality 92: 879,553; 869,032 (upright 868,973); two of a 1 MP photograph at quality 99, a burst: 632,545; 628,269; it with a preview of a quarter its size: 626,802; 623,916. The time and memory as before (the 12.6 MP photograph: compressing 166 MB, decompressing 164; with a transposed copy of the planes, first, 202 and 199, and the kept part's copy transposed so too). Not taken: a trial of both (the first rows coded each way, each by a model's state of its own), for the photographs that take fewer bits transposed (the 56 upright, each coded the way it takes fewer: 37,385,354 bytes against 37,389,276, 0.01 % smaller); the orientation of a camera raw file's IFD0 for its previews, which are stored as the sensor's rows (a small part of such a file); the other orientations coded upright (2 to 4: mirrored or turned half way; 5 to 8 upright rather than transposed): the 56 photographs turned half way by jpegtran (trimmed to whole MCUs, against them upright so trimmed, 37,379,301 bytes) 37,404,370, 0.067 % larger (48 larger, from -0.89 % to +0.68 %), flipped horizontally 0.043 %, vertically 0.077 % larger, so an image at orientation 3 would gain 0.067 % and one at 6 or 8, transposed already upright but for a flip, 0.01 % (above), for a flip in the coefficients (each row's blocks reversed, the odd frequencies negated: a partial edge block's replicated pixels then on the left or top) and a kept part held in eight layouts instead of two. Added in version 20: a cut image too (ctl(kCtlTr) coded for it; the blocks past the cut are those of the cut scan's MCUs as stored, `JPlane::cut_mcu()`, which takes the transposed block's coordinates and the sampling and sizes back): every third of the 56 transposed photographs cut in half, 19 files, 7,332,688 bytes (version 19); 7,284,241 (0.66 % smaller; 16 smaller, by up to 1.8 %, 3 larger, by up to 1 %) |
| DNL images (after images stored on their side) | raw | archive version 20. T.81 lets a frame declare 0 lines and give its height in a DNL segment (FF DC, 4, the lines) right after the first scan: an encoder that learns the height only at the end (a scanner, a fax, a line sensor's stream). libjpeg-turbo 2.1.5 rejects such an image ("DNL not supported"); pjpg's parser took the DNL segment's lines once it reached them, after the first scan, whose MCU rows it needs at the SOS (the planes are sized there), so such an image was raw. Now the height is found ahead: `dnl_walk()` walks an image's segments from its SOI to the end of its first scan (fill bytes, RST and TEM passed over; one frame, of 0 lines) and takes the DNL segment there, if one, as the frame's height (`pjpg::dnl_hint`, which `tag_SOF` puts in place of the 0). The compressor walks the candidate (`PjCoro::dnl_ahead()`: windows doubling from 64 KB, to the input's end or the damage's), the decompressor the blob, which holds the DNL segment as it holds the frame. A frame of 0 lines with no DNL segment there (cut before it, or one elsewhere) is raw, as before; a DNL segment's lines other than its scan's are taken as given, the image recoded (whole, or up to where its scans fail to match it) or rejected as any image whose scans do not match its frame. `PjCoro::frame_at()` gives the height found too, so that the next frame (Motion JPEG, a burst) or a preview after it predicts from such an image. Results (version 19; version 20; the image with its height in its frame, version 20), the test images given a DNL segment: 4:2:2 at quality 75, 145,683 bytes: 143,096; 105,013; 105,008; progressive 4:2:0, 168,530: 166,707; 128,088; 128,083; arithmetic-coded, 758,346: 756,430; 619,252; 619,249; a lossless RGB image, 381,410: 365,411; 289,258; 289,253; an image with an Exif thumbnail, both so, 848,906: 825,773; 622,646; 622,639; the 4:2:2 image three times, 437,049: 144,604; 108,932; 108,928; a 17x9 image, 495: 344; 246; 241. Not taken: the height of a DNL image cut before its DNL segment (the MCU rows its scan reaches, which the parser learns only by decoding it with planes sized ahead; a cut image's tail is raw already) |
| Hierarchical images (after DNL images) | raw | Not taken. T.81's hierarchical mode (a DHP segment, then frames of growing size in one SOI-EOI stream, the later ones differential, SOF5 to SOF7 and SOF13 to SOF15, each after an EXP segment saying how the one before is upsampled) has no producer at hand: IJG libjpeg, libjpeg-turbo and mozjpeg neither write nor read it (an unsupported SOF type), nor do cameras or scanners, and DICOM retired its transfer syntaxes for it; none of the test files or collected files holds one. pjpg's parser, header blob, planes and scan writer hold one frame per image, so it would take each frame as a part of its own inside one stream, sharing the tables defined before it; the frames' coefficients would be coded as any image's (a differential frame's DC with no prediction), and nothing would test it but files made for the test |
| Cut arithmetic-coded images (after hierarchical images) | raw | archive version 21. An arithmetic-coded image cut short inside a scan (or right after one), or damaged, is recoded up to the cut or the damage as a Huffman-coded one is (kind 3). The QM decoder fetches its bytes ahead of the decisions it decodes (its register), and past the input's end takes zeros: capturing (`decode_scan()`, `f_cut`), the MCU in which it fetched a byte past the end is undone (`cap_undo_mcu()`; its decisions may hang on that byte) and the scan is cut before it; a scan whose MCUs are all whole and that no marker follows reads the coder's flush bytes to the end and is cut after them. The writer (`enc_scan_ar()`, `w_cut`) codes those MCUs without the flush (the bytes the encoder holds back, its register, the byte it buffers and the 0xFF and zero bytes it stacks, hang on the decisions after the cut), and the scan's tail holds every byte from where its output stops. A damaged one: an arithmetic decoder reads any bytes as decisions, so the damage shows only where they do not write the same again (a magnitude past 2^15, a marker, the scan's end), often well after it, and the MCUs decoded from the damaged bytes before that are coded as the image's, in more bits than the bytes they came from. The 292 arithmetic-coded test images cut a fifth and three fifths of the way and one byte short of the end, a byte flipped half way and 16 bytes zeroed a quarter of the way (1,460 inputs): 168,195,554 bytes (version 20) to 140,102,255 (16.7 % smaller); 25 larger, by 1,106 bytes in all and 96 at most: images of under 250 bytes cut short, by 1 to 4 bytes (the part's fields outweigh what their few MCUs save), and damaged ones recoded through the damage to near their scan's end. The 758,340-byte sequential test image cut in half: 378,380 bytes to 306,265, compressed in 0.9 s (the whole image 1.7 s); a byte flipped a third of the way: 756,425 to 710,841; without its EOI marker 619,268 (whole 619,249) |
| Gaps in damaged images (after cut arithmetic-coded images) | raw past the damage | archive version 22. A damaged image may keep each damaged stretch of its scans' data as it is, a gap, and have the rest recoded, where the cut at the damage (above) would leave the rest of the input raw. A gap is a scan and its first MCU (`pj_gap`); the capture (`decode_scan()`, `gap_skip()`) skips from there to the next marker that ends it, a restart marker whose number fits (d = (n - the one expected) & 7 more intervals skipped, if (interval + d + 1) x ri MCUs are fewer than the scan's) or one of C0 and above, which ends the scan (markers below C0, and restart markers out of place, are the damage's data), and records the MCU it resumes at, where that marker is and where the side log was (which the verify and code walks resynchronise to: a desynchronised decoder logs what the writer does not read). The writer (`w_gap()`) drops its partial state at a gap (the bits of a byte, an end-of-band run and its correction bits, the QM coder's state, which starts afresh after the next restart marker and is not flushed if the gap ends the scan), copies the gap's bytes (`Host::gap()`: ctl F_GAPLEN, then the bytes through the byte model's tail section) and numbers restart markers by their MCU ((m / ri - 1) & 7) rather than counting them. Blocks that every scan of their component skipped are not coded (`JPlane::gap_dead()`, zero in the planes), as a cut image's dead blocks: coded as zero blocks they cost 65 to 484 bytes more than the cut on images where gaps and cut leave the same bytes raw. Search (`gap_search()`): where a verify fails (the MCU `decode_scan()` went bad in: a restart marker missing or out of place, a block that does not decode, the padding limit, an arithmetic-coded scan run short or dead; else the verify walk's first difference, `Host::fail()`; the first time, where the cut is if that is before: the MCUs a Huffman decoder decodes from the damage before it fails write the same again, and cost more coded than as they are, by 7 bytes on one image), a gap from there, or the scan's next gap moved back to it if in the same interval; an arithmetic-coded scan's from its interval's start (its decoder reads anything, and what it decodes from the damaged bytes before the failure writes the same again but costs more coded than as it is: a progressive copy without restarts 1 % larger than the cut before this rule); gaps an earlier gap skipped past dropped; 16 parses at most. Then `gap_deps()`: a refinement scan (AC, Ah > 0) whose block lost bits of its band to an earlier gap decodes the right bits as the wrong values from there (a different history), which write the same again and cost more coded than as they are; so from that block (an arithmetic-coded scan: from its interval's start) to its interval's end is a gap too, a few rounds, without them if they do not verify (a scan whose decoder fails there has its gap already). Gaps are taken where they leave fewer bytes as they are than the cut, counted to the end of the longer, by 24 and an eighth of the cut's (`damaged()`, `kGapMargin`: their fields cost more, and the planes a gap leaves holes in code worse than a cut's dead blocks: of the images both verify for, the two where gaps left 1.0 and 1.9 % fewer bytes raw came out 716 and 108 bytes larger, the next, 21 % fewer, 1,578 smaller). A part of kind 7 precedes only a part with gaps: an undamaged image's archive is the same as version 21's. 120 damaged copies of 15 Huffman-coded test images (sequential and progressive, with restart markers and without, 4:2:0 to 4:4:4, gray, CMYK; a byte flipped, 16 bytes zeroed, 5 random bytes inserted, 7 deleted, at a fifth and half way): 42,647,248 bytes (version 21) to 41,189,626 (3.4 % smaller), 34 smaller (their gaps 938,199 bytes in all), none larger, the rest the same (sequential without restart markers: the cut wins); 27 copies of 9 progressive or restart-marked images (6 arithmetic-coded) damaged in 3 to 6 places (a byte flipped at a quarter, half and three quarters; 64 bytes zeroed at a third and two thirds; 8 random bytes at 6 places): 7,692,897 bytes to 6,825,505 (11.3 % smaller), 24 smaller, none larger (an arithmetic-coded progressive one without restarts the same: two of its luma AC scans would be gaps, its luma left with one band, 145,458 bytes against the cut's 144,742); 1,485 cut and damaged arithmetic-coded images (version 21's set): 149,737,769 bytes to 143,675,073 (4.1 % smaller), the 584 damaged 79,646,154 to 73,583,458 (7.6 % smaller; 277 smaller, none larger), the 901 cut the same. Compressing a damaged image takes 1.5 to 2.7 times as long as in version 21 (a parse and a verify walk per try) |
| Resynchronising gaps (after gaps in damaged images) | to the scan's end | archive version 23. In a Huffman-coded scan without restart markers whose MCUs are a sequential image's (DC and AC), a progressive DC first scan's or a progressive AC first scan's block (an end-of-band run covering its blocks), a gap may end where the data decodes whole again, rather than at the scan's end (version 22's: the cut won on every sequential image without restart markers). Search (`rs_find()`, at the gap's first MCU during the parse, rs 2): each bit from the next unread byte on (the first 2^23 at most), in order, taken as an MCU's start and decoded into nothing with the scan's tables (`rs_mcu()`: no code, a run past the band or a DC size above 15 fails it) to the marker that ends the scan; the first from which every MCU decodes and fewer than 8 bits are left, with fewer MCUs than follow the gap's first, ends the gap (mr the scan's MCUs less them; end and rb its byte and the bits of it before). A memo of each MCU start's outcome (the MCUs from it to the scan's end, or none), keyed by its bit, has each start decoded from once: Huffman codes resynchronise within a few symbols, so the path from a later bit soon joins one decoded before. Work bound: 4 MCU decodes per MCU of the scan plus 2^20. The capture (`gap_resync()`, rs 1) skips the bytes to end, takes that byte's bits after the first rb, and resumes at mr with the DC predictions 0 and no end-of-band run, as after a restart; the writer drops its state at the gap as before, copies the bytes to end, then starts its next byte with the rb bits (F_GAPRS: they after a 1, 1 to 255) and the predictions 0. F_GAPRS is coded only for a gap in a scan that may resynchronise (the decompressor's `walk_info()` marks them, bit 28 of `scm`): other gaps cost what they did (1 to 4 bytes more on 36 of 147 images before that rule). A resynchronising gap is always a new one (not one moved back), the first at the cut's MCU if that is before. 120 damaged copies (above): 41,189,626 bytes (version 22) to 40,675,565 (1.25 % smaller), 8 smaller, 2 larger by 1 and 2 bytes (gaps in scans that may resynchronise that do not: F_GAPRS 0); the copies the cut won on before: CMYK with 7 bytes deleted at a fifth 474,222 to 349,181, 4:2:0 1.4 MB with 16 bytes zeroed half way 1,096,355 to 812,567 (2.9 s to compress against version 22's 2.3: about the undamaged image's 2.8), 4:2:0 q90 208,735 to 164,674 and 192,267 to 164,716, gray 154,583 to 123,274; three progressive ones whose AC first scan resynchronises 929 to 932 and 453 smaller; the 27 multi-damaged copies 6,825,505 to 6,822,444 (a progressive 4:4:4 one 3,062 smaller, one 1 byte larger). Not done: AC refinement scans until version 24 (below), DC refinement scans (a bit per block: any data decodes), scans with restart markers (a gap ends at the next), several damaged places in one scan (only the last resynchronises: a path from before a later one dies there) |
| Resynchronising gaps in refinement scans (after resynchronising gaps) | to the scan's end | archive version 24. In a progressive AC refinement scan (Huffman-coded, no restart interval; one component, as every AC scan) a gap may end at a block inside the scan too. Two things version 23's search does not have: a block's decoding needs its band's history (which of its coefficients the scans before made nonzero: each such one takes a correction bit, and a run's zeros skip it), which the planes the scans before filled give; and which block a bit would start is not known (counting back from the scan's end needs every block's history, the damaged ones' too), so a start is a bit and a block, the block from the gap's lo to its hi: after the scan's own damage the 64 blocks after the gap's first (`kRsWin`), for a run of blocks whose history a gap in a scan before broke (`gap_deps()`: version 22 put a gap over them to the scan's end) the run's end. Search (`rs_find_ref()`, rs 2): each bit from the next unread byte on (the first 2^23 at most), with each such block, decoded from into nothing (`rs_ref_blk()`: no code, a value other than 1, a ZRL before an end-of-band run, or a run past the band's end fails it) to the scan's next gap, or to its end with fewer than 8 bits left and no end-of-band run open; the first that gets there ends the gap (end, rb, mr the block). The memo keys each start by its bit and block, where no end-of-band run is open (a run's blocks take only correction bits, the run's length is the state). Work bound: 8 block decodes per block of the scan plus 2^22. Version 23's trial decoders (`rs_mcu()`) take a ZRL before an end-of-band run as failing too (an encoder writes a ZRL only before a value). The search finds starts in the damage (garbage that decodes to the end, which the writer does not write again: its output then differs soon after the gap resumes), and three rules undo them: a write failure fewer than 64 blocks after the end of a found gap of the same refinement scan has that gap searched again from the byte before the failure on (`pmin`), rather than a gap added (in other scans such a failure is more often damage of its own: searched again, a damaged sequential thumbnail's gap ended later at each parse, to the scan's end, and the cut won, 9 bytes larger); gaps that a found gap before them in their scan took in are dropped before the next parse, which runs at once (`gap_prune()`; a parse stops taking gaps at the first it does not reach, and those left stalled it); after the dependency gaps, up to 4 later gaps of such a scan (`kGapDrops`, from the last on) are each tried dropped, the gap before searched again to its new stop, and kept dropped where the image verifies with fewer bytes as they are (a gap added where the data a broken history decoded went wrong, which the dependency gap now covers). Dependency gaps added in the main loop at each parse instead of after it: tried, and dropped (the multi-damaged copies thrashed: a progressive 4:4:4 one 332,056 bytes for 294,618; the 4:4:4 1.5 MB one with 7 bytes deleted at a fifth 5,765 larger). 120 damaged copies (above): 40,675,565 bytes (version 23) to 40,531,198 (0.35 % smaller), 18 smaller, 3 larger by 1 or 2 bytes; the progressive 4:4:4 1.5 MB one with 16 bytes zeroed half way 980,056 to 901,961 (gaps of 163,139 bytes to 41), the 4:4:4 344 KB one zeroed 279,871 to 265,417 and with bytes inserted 279,970 to 266,162, its 4:2:0 copies 2,235 to 5,546 smaller, the gray ones 661 to 3,962 smaller; the 27 multi-damaged copies 6,822,444 to 6,816,589 (two progressive 4:4:4 ones 3,024 and 2,831 smaller). Not done: DC refinement scans (a bit per block: any data decodes), scans with restart markers, damage that a scan before decodes without failing (the history it leaves is wrong where no gap marks it, and the refinement scans fail far after: the 1.5 MB progressive one with 5 bytes inserted at a fifth, in its AC first scan, stays cut) |
| Out-of-step scans and DC predictions at resynchronising gaps (after resynchronising gaps in refinement scans) | the cut, or a gap from where the data ran out | archive version 25. Four changes to version 23's gaps in sequential and DC first scans, three of them the compressor's alone. Phase: the first bit start whose MCUs decode to the scan's end can be one block out of step in an MCU of several blocks (a CMYK image with one table pair: the realigned C, M, Y and K each one component off, and the data ending with a K block's code rather than padding); a start whose bits after its last MCU are not all 1s (padding is; no Huffman code is) gives way to the first one up to the end of its first MCU whose are (`rs_path()`'s `RS_ODD`). Out of step (`rs_desync()`): damage that decodes without failing, to fewer MCUs than the data holds, leaves every MCU after it d places early, each MCU row ending with the next one's first d (a jump in the DC values at column R - d), and the data runs out d MCUs short, where version 24 took the cut (every MCU coded out of place) or a gap from there. For d up to 16 (`RS_DSY_MAXD`), the row from which that jump rises (the change point of the row ends' jump in units of each row's typical one; the rows after it 3 times the rows before on average or more, `RS_DSY_GAIN`, and 256/256 of a typical one or more, `RS_DSY_FLOOR`) and in it the column `rs_dsy_col()` finds: with dl the shift less that of the rows before (`rs_dsy_before()`: an earlier damage's, the row ends' jump in the 8 rows before at the column of a shift of -16 to 16, the greatest if twice a typical one, twice the candidates' median and 3/2 the next one's, else 0), the column from which the blocks match the block dl MCUs on from the one above rather than the one above (and the block below rather than the block dl on from the one below), by their DC values, the offset the damage left (the median of row cr + 1 less the block dl on from two rows above) taken off. The gap starts there (`gf_dsy`) and is taken if it leaves at most 512 bytes more as they are than the cut (`kDsyRaw`: the cut's MCUs out of place cost more than its bytes say). The column by the DC values without the shift of the rows before or the offset: 166 blocks off on a gray copy damaged in 3 places, and 3,241 bytes more over the 45 copies these rules change; by three horizontal AC frequencies: 1,413 more (an image one 2.5 KB larger). Garbage at the ends (`rs_gstart()`, `rs_garbage()`): the MCUs decoded from the damage before the gap and after its resume perturb the fits (`ols.inc`'s forgetting), and every prediction after differs: the 4:2:0 1.4 MB copy zeroed at a fifth coded 2.5 KB more edge values from about 3 such MCUs. Each of up to 4 MCUs before the gap's first (not before its interval, an earlier gap's resume or the second MCU row), and in a sequential scan after its resume, with a block whose AC sum (of the scan's band) is 3 times the greatest of the 3 blocks a row above or more, plus 16 (`RS_GMUL`, `RS_GMIN`), is taken into the gap (1 to 4 % of the blocks of undamaged images pass that test): that copy 814,111 bytes to 811,539 (undamaged 811,497). Tried: widening every gap by an MCU at either end (small CMYK copies and progressive AC first scans larger: end-of-band runs), the first MCU start that the other bit starts' paths merge into (always one MCU on: a small CMYK copy 47 to 83 bytes larger), the test with twice the block above plus 12 (busy images larger). DC predictions (`rs_rebase()`, F_GAPDC): after a resynchronising gap the DC values were decoded from the predictions 0, each component's off by a constant from the image's; the compressor moves the stretch from the resume to the scan's next gap by the median of the jumps across its top (each block above it, in none of the scan's gaps, less the one below; at most 4,096 of them), unless a value would leave a short's range or the stretch is shorter than 32 MCUs (`RS_REBMIN`: a 2 KB image's 8 MCUs 3 to 5 bytes larger with the moves), and the writer resumes with the moves as the predictions. 120 damaged copies (above): 40,531,198 bytes (version 24) to 40,441,860 (0.22 % smaller), 19 smaller, none larger; the four CMYK ones whose damage decoded without failing (version 24 coded their MCUs out of step to the scan's end) 359,863 to 379,406 bytes to 349,057 to 349,555 (undamaged 348,988), the 4:2:0 1.4 MB ones 378 to 4,902 smaller (zeroed at a fifth 816,441 to 811,539; undamaged 811,497), the gray 1.5 MB ones 1,478 to 2,593 smaller (undamaged 649,698); the 27 multi-damaged copies the same; 52 copies of 13 test images damaged in 2 or 3 places (16 bytes zeroed at a third and two thirds; 16 zeroed at a quarter, 5 bytes inserted half way and 7 deleted at three quarters; a byte flipped at three places; 16 zeroed at 0.40 and 0.46): 19,230,323 to 19,194,022, 8 smaller, 2 larger by 1 and 72 bytes (the gray 1.5 MB one damaged at a quarter, half way and three quarters: version 24's cut coded every MCU as decoded, 657,958 bytes, against 658,030; the gap realigns the last place only, the shifts before stay). Not done: several places out of step in one scan (the last realigned), damage that decodes to more MCUs than the data holds (the scan would end before its data: none of the 120 copies; their scans with data left over are 15 AC refinement scans after damage in a scan before), refinement scans (no DC values: their gaps resume as in version 24) |
| Stray markers in scan data (after out-of-step scans) | the image raw | compressor only (archive version 25's). A byte damaged to FF before a D8 makes an SOI inside a scan's data: the parse stopped there as at a second image and the image was not recoded (a 4:2:0 1024x768 copy with a byte flipped at a fifth: 138,067 bytes, about its bytes as they are; undamaged 102,632). An SOI that ends a scan's data with no FF after it (an image's SOI is followed by a marker) is the damage's data now (`soi_stray()`, from the candidate's bytes): the parse goes on to the next marker, a gap takes it in (`gap_skip()`), and the resynchronising search (`rs_destuff()`) takes it and the other markers that cannot end a scan without restart markers (below C0, restart markers) in as data, its starts after the last of them (the decoder stops at a marker; before, the search ended at the first and found nothing): that copy 102,694. `pj_image_end()` (the segments' cuts) passes over such an SOI too. 42 copies of 7 test images with FF D8, FF 45 or FF D3 written over 2 bytes of their scan data at a fifth and half way: 8,113,786 bytes (version 24) to 6,580,529 (18.9 % smaller), 32 smaller, one 53 larger (a restart-marked one: the MCUs before its gap taken for garbage, above); the 120 damaged copies the same |
| Progressive scans out of step (after stray markers in scan data) | gaps to the scan's end, or the cut | compressor only (archive version 25's). Damage in a progressive AC first scan's data (one component, end-of-band runs) that decodes without failing leaves its blocks after it d places off: the data runs out d blocks short, or the scan's last block comes before its data's end and the data left over decodes to d more blocks (`rs_left()`: a byte of it before the marker, not a fill FF, or a byte's worth of the reader's bits; `rs_leftn()`: those blocks, from the reader's next bit). Version 25 took the first failure, in that scan or in a refinement scan after it decoded on its broken history, and gave gaps to the scan's end or the cut: a 1.5 MB 4:4:4 progressive copy with 7 bytes deleted at a fifth 1,093,964 bytes (2 gaps of 157,859 bytes; undamaged 900,495), with 5 inserted 1,095,835 (cut, 176,557 bytes raw). An AC first scan has no DC values to find the place by (`rs_desync()`'s); a block's values agree with the image at its own place (`rs_acag()`): with Ss 1, its coefficients 1 and 8 against the DC gradients across that place (a ramp's first AC value against its gradient, sign and size); with Ss above 1, its count of values in the band times the bit length of the magnitude sum the scans before gave the coefficients below the band there (texture in both: over a 4:4:4 image's luma their correlation is 0.78 at the block's own place, 0.62 one block off, 0.50 three off). `rs_acdsy()`: d from the data left over (at most half the scan's blocks), else the d of 1 to 64 (`RS_ACD_MAX`; negative when short) whose places agree the most over the last 4,096 blocks (`RS_ACD_TAIL`) or quarter; the sum over the blocks of the agreement at their own place less at the place d before peaks at the block the damage put them out of step at, and the gap starts there, or back over a run of mostly empty blocks just before it (at least 2 of each 4 with no values: the end-of-band run the damage's zeros decode to; at most d + 16 blocks back; 3 of each 4 found none) with a floor at the peak (`pj_gap::fl`: `rs_find()` takes no start before the bit at which the decoder's own path from the gap's first block reaches the peak's block, the blocks before it decoded from the damage, those after from good data; a start back without it can resume in good data before the damage). Data running out short counts only within 64 blocks of the scan's end (a marker's cut runs out far shorter: 3 stray-marker copies 2.7 KB larger in all with every short scan taken). A refinement scan with coefficients 1 and 2, its component's scans without gaps so far: the coefficients 1 and 8 it makes nonzero (of its Al's magnitude) agree with the DC gradients in sign where decoded from data and as noise where decoded from damage (`rs_refag()`, the gradient clamped to 64); the block at which the cumulated agreement P is the most above its share (P^2 / i the most, in 128 bits), with an MCU row each side and the blocks after agreeing a quarter as much as those before at most (`rs_refdsy()`); `rs_refcause()` tries the component's refinement scans before first (data left over in one can be an earlier one's damage: that span is marked bad from there, `e_blame`), then the scan. These are guesses from statistics: the compressor parses the image without them too (`f_noleft`: version 25's gaps or cut) and takes the guess's gaps unless they leave more than 512 bytes (`kDsyRaw`) more as they are, the shorter route's bytes counted to the longer's end (`damaged()`; the route without the guesses can be a cut verified with `plim`, verified again with it: `dmg_cut`); where that route resynchronises the guess's scan from an MCU up to 64 after the guess's start (`kRsWin`), the damage is before that MCU: the guess's gap resumes after it (its floor) and is taken only if it leaves fewer bytes as they are (a progressive 4:2:0 copy cut and damaged 749 bytes larger otherwise, its gap resuming inside the damage; one damaged in 2 places 262). Two changes to the gaps' placing: a refinement scan's search (`rs_find_ref()`) stops at a gap of an earlier AC first scan of the component whose band overlaps its (`e_gb`: the history broken from there; stopping at earlier refinement scans' gaps too, a stray-marker copy 3.2 KB larger and a damaged one 2.5 KB); a resynchronising gap whose output first differs up to 4 MCUs (`kGapBack`) before its first is moved back there and searched again, once (`pj_gap::gs`), unless a gap of the scan resumes within 64 blocks (`kRsWin`) before (a scan whose tables are damaged, each gap failing at the next block, crept back a try at a time; moving back only the guesses' gaps: a 4:4:4 copy 21 KB larger; only a scan's first gap: two copies 4 and 8 KB larger). 120 damaged copies: 40,441,860 bytes (version 25) to 39,482,402 (2.4 % smaller), 17 smaller (the 1.5 MB 4:4:4 progressive ones with 7 bytes deleted, 5 inserted, a bit flipped or 16 zeroed at a fifth 1,092,896 to 1,096,979 bytes to 900,545 to 902,099), one 944 larger (a refinement scan's gap resuming elsewhere: 692 blocks unlike the image's either way); 52 copies damaged in 2 or 3 places 19,194,022 to 18,849,601 (1.8 % smaller), 12 smaller (a 4:4:4 one 289,377 to 266,024, 2 gaps of 104,154 bytes to 6 of 399; undamaged 265,368; the 1.5 MB one zeroed at a quarter, inserted into half way and deleted from at three quarters, coded out of step by version 25, 1,041,111 to 917,192), one 4 larger; the 27 multi-damaged copies 6,816,589 to 6,814,163 (one smaller); the 42 with stray markers the same; the 308 files of version 24 round-trip and their version 25 archives decode, coded as by version 25 but for 2 damaged ones (123,445,822 bytes to 123,434,763: 8,962 and 2,097 smaller); a GCC build gives the same archives over the 33 copies whose archives change, and `./mk.sh check` over 37 damaged copies: the same. Not done: realigning a refinement scan by a guess where its component's scans had gaps before (`gap_deps()`'s), and choosing between the routes per scan rather than per image |
| Scan headers (after progressive scans out of step) | coded as bytes | archive version 26. After an SOS marker, `ctl` (field `kCtlSos`) says whether its segment is the one libjpeg writes for that scan, and by which of three rules (`sos_std()`); those bytes are not coded. The scan is the frame's k-th: in a progressive frame, of `jpeg_simple_progression()`'s script (for 3 components, YCbCr: its 10 scans; for any other number n: the DC scan of all components with Al 1, then per component the AC bands 1 to 5 and 6 to 63 with Al 2 and 1 to 63 refined to Al 1, the DC refinement, and per component 1 to 63 refined to Al 0: 2 + 4n scans); in a sequential one, its only scan, of every component. Tables 0 for the first component and 1 for the others (rules 1 and 3: the YCbCr script, the other one) or 0 for all (rule 2), named as libjpeg-turbo's `write_sos()` names them: in a progressive frame no AC table in a DC scan and no DC table in an AC scan or a DC refinement scan, arithmetic-coded too (IJG libjpeg 9 names the DC table there; libjpeg-turbo 2.1.5's `cjpeg -arithmetic -progressive` and `jpegtran -arithmetic` do not). The frame's components (1 to 4) and their ids come from its SOF (`bt_next()`). After a segment that is none of the three, no later one of the frame is named (mozjpeg's scripts, a DC scan per component and its own bands: a decision for each of a photograph's 13 scans cost 4 bytes; one decision now, a byte at most). `cjpeg -progressive`'s 16 KB sample 12,894 bytes to 12,867 (its headers 84 to 54), its arithmetic-coded copy 12,868 to 12,842, sequential ones 0 to 2 smaller; the test sets 635,051 to 634,931 and 2,191,069 to 2,190,902, the corpus 5,871,409 to 5,871,182 (a small progressive image with a DC scan per component 1 byte larger) |
| Fill bytes before restart markers (after scan headers) | the image cut at the first | archive version 27. T.81 (B.1.1.2) lets any marker follow fill bytes (FF), and libjpeg's decoder skips them, a restart marker's in a scan's data too; the writer wrote none, so the image failed to verify there and was cut before it (`cjpeg -restart 1`'s 16 KB sample with a fill byte before each of its 56 restart markers: 15,964 bytes, 15,867 of them raw; without them 12,881). The writer asks the host for them before each restart marker's FF (`Host::rst()`): verify takes their number from the source (a run of 2 or more FF before D0 to D7, at most 4,096: `kRstFillMax`); code and restore make one decision for the image at its first restart marker (`kCtlRstFill`: whether any of its restart markers has them; the compressor looks for such a run in the rest of the part), then, if so, their number before each (`kCtlRstN`). Huffman-coded, arithmetic-coded and lossless scans; not JPEG-LS ones. That sample 12,873 bytes, 1 more than without them; 3 before each fifth marker of a progressive one, 100 before each second of a gray one, one before each of an arithmetic-coded one and 2 before each third of a lossless one: 1 to 17 bytes more than the same images without them; an image with restart markers and none, one decision (measured before the next row's change: the sample 12,881 to 12,882 bytes, 2 of the corpus 1 byte larger). One decision for the image rather than one per scan: the progressive sample with restart markers (10 scans) 2 bytes larger, now 1. Not done: restart markers numbered out of turn (corrupt by T.81: libjpeg resynchronises, discarding intervals), still gaps (the sample with every marker D0: 10 gaps of 13,415 bytes, 15,495) |
| Quantization tables of 16-bit values, optimal tables' symbol counts (after fill bytes before restart markers) | coded as bytes; the count coded | archive version 27. The IJG library writes a quantization table with 16-bit values (Pq 1, 128 bytes) when one is above 255, as `cjpeg` below quality 24 or so without `-baseline` does (values up to 32767); `ctl(kCtlDqt)` names those as the 8-bit ones (`jstd_qtab16()`): the 16 KB sample at quality 5 1,109 bytes to 1,006, at 10 1,994 to 1,899, at 20 3,349 to 3,279, progressive at 5 1,147 to 1,040. An optimal Huffman table that ends its DHT segment (libjpeg writes one table per segment) is named by `ctl(kCtlDht)` 4, its number of symbols the segment's rest less 16, not coded (`kCtlHufN`): progressive images 5 to 15 bytes smaller (the progressive sample 12,867 to 12,858, a CMYK one 25,363 to 25,348), optimized sequential ones about 4 (12,856 to 12,852); with the two other changes, the test sets 634,931 to 634,892 and 2,190,902 to 2,190,840, the corpus 5,871,182 to 5,871,118. Not done: 16-bit tables in a tables-only stream (version 6's), still named only as 8-bit ones |
| ICC profiles' curves and lookup tables (after quantization tables of 16-bit values) | coded as bytes | archive version 28. An ICC profile (ICC.1: a 128-byte header, a table of 12-byte tags, their data; in a JPEG, APP2 segments of "ICC_PROFILE\0", a chunk's number and their count, and up to 65,519 bytes of it) is mostly the tables of smooth functions: an RGB profile's curves (sRGB2014's one of 1,024 16-bit entries, 2,048 of its 3,024 bytes: 2,107 bytes in a JPEG's headers), a CMYK one's lut16 and lut8 grids (libjpeg-turbo's test profile of a printer, 557,536 bytes: 9^4 x 3 16-bit values, 33^3 x 4 8-bit, three of each; 257,983 bytes). Their bytes say little of the next; their values say much of their neighbours'. `PjCoro::icc_role()` reads the profile as `code_blob()` codes it, from the bytes coded before: its size (the header's), its tag table (up to 1,024 tags; their data past the table, by offset, the longest of the tags at one offset an element), and at each element where its values start: a 'curv' of 2 or more entries (at 12), a lut8 'mft1' (at 48: 256-entry input curves, the grid, the output curves) or a lut16 'mft2' (at 52, the curves of 2 to 4,096 entries), 1 to 15 inputs and outputs, whose values fit in the element and the profile; or a v4 lutAtoB or lutBtoA ('mAB ', 'mBA ': at 32 the offsets of its parts, B's, M's and A's curves and the grid, whose runs are found each where its header ends, `icc_sub()`: a 'curv' of 2 or more entries at 12, a 'para' passed by its function's length, the next curve at the last's length rounded up to 4, the grid at 20, its points per input, 2 or more each, the first input the slowest, and its bytes a value, 1 or 2; a part passed or overlapped dropped; sRGB v4's two grids of 17^3 x 3 16-bit values, 58,956 of its 60,960 bytes); or Apple's video card table 'vcgt' (of type 0, a table: at 18, its channels, entries and bytes an entry at 12) or native display one 'ndin' (at 62, the same at 56): curves. A curve's entry is predicted by the line through the two before it (the first 0, the second the first). A grid's value is predicted from its neighbours before it along the grid's first four axes, the fastest, by up to 19 predictors: Lorenzo's (the sum over the 2^n - 1 corners of the cell behind it, each signed by its number of steps back), the same over each three of four axes, the parallelogram of each two, the line through the two before along each axis and the one before along it; each predictor's error (its absolute value, to 65,535) is kept for the values back to twice the last axis's step (a ring of up to 65,536 values), and summed over the corners of the cell behind and the two cells back along each axis: a 16-bit grid takes the predictor with the least sum, an 8-bit one the mean of them all weighted by (least sum + 16)^4 / (its sum + 16)^4 (in Q16; image coders' blending, the error at the neighbours where the prediction is to be). The byte model codes the difference mod 2^8, or mod 2^16, its high byte then its low byte (`icc_res()`: the decompressor completes the value at its low byte, which may be past the next chunk's header), with a context of its own in place of the byte above (`byte()`'s ab: the byte's kind, 8-bit, high or low, and the bit length of its value's error energy, a grid's least sum times 4 over the cells summed, a curve's differences so far decaying by a quarter a value: CALIC's). ctl(kCtlIcc), at the profile's first such values, says whether they are coded so: 1 where the compressor finds the profile whole (its chunks APP2 segments one after another, numbered in turn, holding its declared size, no nested image in them: `icc_check()`), else 0; a profile without such values (one of 'para' curves: GIMP's sRGB, four of the regression's photographs) codes no decision. Results (version 27; version 28): the CMYK profile in a CMYK photograph 606,944; 447,190 bytes (its headers 257,983; 98,164), in chunks of 4,001 bytes 608,087; 447,581; libjpeg-turbo's other test profile (28,484 bytes, RGB to Lab: lut8, 16^3 x 3) in a photograph 179,989; 168,885 (15,437; 4,331); sRGB2014 in a photograph 107,115; 105,557 (2,133; 574), in a 1 KB one 2,631; 1,072; a synthetic profile of 4,096-entry curves, a lut16 and two lut8 grids (113,770 bytes) 53,453; 17,786; its chunks out of order, a segment between them, the profile cut short: as before (coded as bytes). The 61 profiles of Skia's skcms test set (color.org's, displays', cameras', printers': v2, v4 and v5; 13,236,822 bytes, 11,337,618 of them lut16 and lut8 elements) each in a 1 KB JPEG: 7,356,499; 3,427,732 bytes, 45 smaller (US Web Coated SWOP 258,408; 98,719, Coated FOGRA39 353,726; 124,005, X-Rite's GRACoL7 one of 3,472,256 bytes 1,554,990; 718,515, Kodak's sRGB 78,772; 16,665, sRGB v4 58,951; 37,578, Apple's Wide Color 25,678; 10,401: the seven v4 ones of lutAtoB and lutBtoA 203,652; 117,245, the six with a 'vcgt' or 'ndin' table 791,948; 231,686, 11,824 bytes of it the tables', among them two of Chromium's bug reports' 2,544; 1,493 and 4,507; 1,767, whose curves of 8-bit steps cost more than as bytes, their 'ndin' tables far less), none larger, 16 the same (no such values: 'para' curves or of one entry, matrices; v5's elements). The predictors' gains over those 61 and the 15 above: the grid's chosen or mixed by the errors at its neighbours 311,660 bytes of 4,685,351 over the 26 with grids (Lorenzo's alone before), the context of the error energy 188,477 of 5,090,320 over 70. The time less than version 27's (the 3,472,256-byte profile: 3.0 s against 3.9). Measured, not taken: the differences zigzagged rather than in two's complement (1 KB more of the CMYK profile); second differences along one axis of a coarse grid (9 points: 0.3 bits a value fewer, 1.5 KB of it; a fine one's 0.6 more); a grid predicted from another's (a rendering intent's from the one before: 4.7 bits a value, against 1.8); the differences' bytes in a class of their own (50 bytes of 746,876); a curve's entry by the least-error one of the line through the two before and the one before plus the mean step over the 3 or 8 before (for curves of 8-bit steps: 3,228 bytes more over the 76: the byte model reads the line's alternating differences well); the errors decaying in the order of the values rather than at the neighbours (95,095 bytes more over the 26); a 16-bit grid's predictors mixed too (222,099 more); weights by the cube or the sixth power (4,820 more; 1,839 fewer, the fourth taken); the energy in half bits (8,015 more); a bias correction (CALIC's: the mean difference by channel, predictor and energy bucket added, its counts halved at 256: 10 % more over the 26); an online least-squares fit of the predictors (an estimate: 13 % more over the CMYK profile's grids). Not done: v5's multiProcessElements ('mpet'), a 'vcgt' of a formula (no table), a profile outside a JPEG's APP2 segments (an .icc file's, a TIFF's or a PSD's: raw bytes) |
| Frame pointers and unoptimised builds (after ICC profiles' curves and lookup tables) | a crash; an error | not an archive change. Lib3's coroutine switch for Clang (`coro3_setjmp_x64d.h`; GCC's is `__builtin_setjmp`, which keeps the frame pointer) saved rip and rsp only. Built with frame pointers (`-fno-omit-frame-pointer`, as some distributions build their packages) the code after a switch addressed its locals through rbp, still the other stack's, and every image crashed. The switch keeps rbp too, and passes the buffer's address in rbx, where the code after `setjmp` may take it (its input register there). An unoptimised build (`-O0`) copies 106 kB of the codec's stack out at a yield, more than the save area's 64 kB (`STKPAD`, section 4.2), and every image failed with an error; the area is 256 kB. Clang at `-O3` and `-O1` with frame pointers, GCC with them, and the `-O3` build: the release's archives over 77 files (the corpus, 26 damaged copies, 18 with profiles), and they decode its archives; the archives of two small copies damaged at every seventh byte (the build with frame pointers: 1,047, 1,046 rejected, 1 decoded to the input), a 10 MB raw file in 4 threads; Clang (with and without `-g`) and GCC at `-O0`: the same over 20 small files, and Clang's over a photograph and its progressive copy; Clang and GCC with distributions' hardening flags (`-fstack-protector-strong -fstack-clash-protection -fcf-protection -D_FORTIFY_SOURCE=3`, PIE, frame pointers): the same over the 77. Not handled: a system that enforces CET shadow stacks (opt-in in glibc) would stop the switch, whose jumps leave calls without their returns. |
| Trained start (after frame pointers and unoptimised builds) | each archive's model from the plain start: the value families' mixer weights 2^13 and the final mixer's 18,000, the count families' 0 (W0), the fits' w[0] = w[1] = 1/2 and empty sums | archive version 29. A new context's mixer row learns from nothing, and a photograph has many: kept from one image of the other sampling to the next, the model codes komla-jpeg's 36 test images (kj_test, each alone 2,221,829 bytes; one image of another sampling before each) in 2,208,435 bytes with all of its state, 2,212,421 with its mixers, APMs and fits (its counters reset), 2,218,408 with its fits alone, 2,220,353 with nothing; with each mixer's rows set to their slot's mean (of the rows that moved), 2,216,921. So the start is trained (`prior.inc`; `Model::start(primed)`, primed for archives of version 29 on: older ones decode as before): every row of the count families' mixers 1 to 3 (nz, ne, sd, ctl) and of their final mixers (by node and hs) takes its own weights (`tc_fam::prime()`; 57,132 values: nz 44,288, ne 6,112, sd 2,728, ctl 4,004), every row of the main value set's four mixers and final mixer (ac, ed, dc) its own (`jv_fam::prime()`; 55,424), the other set (ah, eh, dh: finely quantized planes, a sequence's frames) none (by slot, 16 x (4 x 24 + 8) = 1,664 values each, it gained 18 copies of six photographs at quality 95, 97 and 99 22 bytes and lost the DICOM file below 320, the AVI 106 and `mma.jpg` 18), each of the 132 fits (ls, els, dls) its weights, and in its sums as much as R observations of them (A's diagonal R, b R w; R 2^11 for ls, 2^10 for els and dls: `JModel::fits_prime()`, `jols::prime()`), and the value families' first mixers' boost over the first 4,000 blocks is half (`lrb`). 116,264 values: the binary 1.88 MB instead of 1.40. The rates suit a trained start lower: a primed start's are `lrp` and `lrfp` in place of `lr` and `lrf` (`IDX/l3v`, `IDX/l3`; 0 there: the same; `rates()`), which stay older archives' (frozen): ac, ed and dc's first mixers 218, 252, 246 instead of 256, 296, 290 and their final mixers' 96 instead of 128; nz, ne, sd and ctl's mixers 13, 9, 13, 13 instead of 15, 10, 15, 15 and their final mixers' 11, 7, 11, 11 (lr before). Low throughout, they cost long inputs (against version 28: a DICOM file of 120 baseline frames, 6.1 MB, 1,027 bytes more, an AVI of 30 frames of 640 x 480 316, the film scan below 1,599, `mma.jpg`, version 15's photograph of 20 MP at quality 99, 172), so from block 4,096 of the archive to 16,384 they rise halfway to the plain start's (`tc_rise()`: in the value families' `boost()` and the count families' `rise()`, which JModel calls at each row of blocks; ne's mixers stay at 9, half of 9 + 10), and in a part that takes the one before as context (a sequence's frame, `tcon_`: the input long, and like itself) all the way: with the final tables, against halfway, the AVI 177 bytes fewer, the DICOM file 189, 8 images in one file 81 and a photograph twice in one file 150 (a part of its own, as each of the other files' images is, not changed). With round 16's tables of the training below as it was without the rise, against none: the 19, kj_test and 18 copies of six photographs at quality 95, 97 and 99 together 162 bytes fewer, the DICOM file, the AVI, 8 images in one file, the film scan, `mma.jpg` and a photograph twice in one file 974 fewer, three smooth photographs of 12 and 24 MP 271 more; rising all the way 96 and 1,804 fewer and 799 more; the value families' alone all the way, from 2,048 to 8,192, 4,096 to 16,384, 8,192 to 32,768 or 0 to 4,096: on the 19 and kj_test 25 and 50 fewer, 6 and 35 fewer, 0 and 11 fewer, 4 and 114 more; the count families' alone (2,048 to 8,192) 1 fewer and 18 more. Trained by `./mk.sh prior 16 FILE...` on 63 photographs, the 27 tuning ones (section 15) and komla-jpeg's 36 training images: in each round a build that dumps them (`-DPJ_PRIOR_DUMP`) compresses each image from the round before's start (the first from the plain weights, at the primed rates, `-DPJ_PRIOR_PLAIN`), and writes, as the model ends, each mixer row that moved from its start, each slot's (node's) mean of those rows, and each fit's weights; `IDX/prior.py` writes their means over the images (a row no image moved, its slot's or node's mean, or the plain start). Rounds without the rise (kj_test, the 19 photographs not used in tuning, the corpus's 33): 1: 2,213,353, 632,170, 5,864,437; 2: 2,211,628, 631,637, 5,863,114; 4: 2,210,206, 631,228, 5,861,873; 8: 2,209,156, 630,958, 5,860,970; 12: 2,208,687, 630,855, 5,860,581; 16: 2,208,418, 630,798, 5,860,376 (each doubling of the rounds about half the gain of the one before); with it, 16 rounds again: 2,208,368, 630,785, 5,860,442 (5,860,292 with a sequence's frames rising all the way; `./mk.sh prior 16` writes the same table again, in 12 minutes). On the way, each slot's (node's) weights alone (round 10: 2,213,921, 632,327, 5,865,329), then each row its own in the main value set (round 12: 2,210,972, 631,301, 5,862,924; in the other set's too, 16 bytes fewer on kj_test for 102,400 more values), then in the count families (round 8: 2,210,355, 631,141, 5,862,664 against 2,211,344, 631,395, 5,863,246), then the rates above (with round 3's tables: the value families' lrf 96 219 bytes fewer on kj_test and 43 on the 19, with lr x 0.85 337 and 52, lr x 1.15 32 more on the 19, x 0.7 22 fewer on kj_test and 23 more on the 19; the count families' then 161 and 40 fewer; trained with them, at round 8 204 fewer, 2 more, 709 fewer), then the fits' sums (with round 1's tables, R alike for the three sets 2^6, 2^9, 2^10, 2^11, 2^12, 2^13, 2^16, 2^20: on the 19 52, 143, 153, 103 and 15 fewer, 138, 872, 2,126 more; each set's alone at 2^10 106 (ls), 37 (els), 11 fewer (dls); ls's at 2^10 to 2^14 on kj_test 2,213,502, 2,213,353, 2,213,170, 2,212,940, 2,212,675 (none 2,214,322), on the 19 632,179, 632,170, 632,184, 632,215 (none 632,332), on the corpus at 2^11 to 2^13 5,864,437, 5,864,586, 5,864,870 (none 5,865,127): kj_test, the Kodak set's other half, the nearest the training, takes more of it than the rest; els's at 2^9 or 2^12 388 and 394 more on kj_test). The boost (with round 5's tables): a quarter 8 fewer on the 19 and 14 more on kj_test, none 128 more on the 19. Against version 28: kj_test 2,208,368 bytes instead of 2,221,829 (0.61 % less, each of the 36 smaller), the 19 630,785 instead of 634,892 (0.65 %; 18 smaller, `cell_m2` 63 bytes larger), the 27 tuning photographs 2,179,066 instead of 2,189,266 (0.47 %, each smaller), komla-jpeg's 36 training images 2,168,874 instead of 2,182,851 (0.64 %, each), the corpus's 33 5,860,292 instead of 5,871,118 (0.18 %; 30 smaller, the 3 others, not JPEG images, the same), the 56 photographs of version 15's row 37,428,263 instead of 37,453,436 (0.07 %; 55 smaller, one 1,267 bytes larger: a film scan of 5.7 MB at quality 100, which without the rise the trained weights cost about 1,100 bytes and the lower rates about 450). Time: about the same (the tables' copies, 0.2 to 0.4 ms an archive: a 485-byte image 6.9 ms instead of 6.7). The dumps of `./mk.sh dump` record a primed start ('P') and the count families' rise ('L', as the value families' boost) and `famtune` replays them: a family's replay codes what the codec reports. Not taken: each new counter of a value family starting at its slot's probability of a 1 among the first bits such counters saw in training (by table and slot, seen once: with round 3's tables kj_test 246 bytes fewer and the 19 154, but the corpus 436 more, its four copies of one 0.6 MB photograph up to 102 each, and 6 large photographs 120 more; seen never, twice or four times larger still), and a count family's (585 more on the 19; read as 1/2, learning from it, 116 more); each row that few images moved drawn toward its slot's (node's) mean, as if K images more had left it there (K 1, 2, 4 from round 16's dumps: kj_test 41, 87, 173 bytes more, the 19 11, 24, 51 more, the film scan 13, 10, 3 fewer); the other set's rates lower too (18 copies of six photographs at quality 95, 97 and 99, 4,506,017 bytes: its first mixers' x 0.85 20 fewer, x 0.7 127, x 0.55 93; its final mixers' lrf 150 instead of 200 49 fewer; x 0.85 and 150 171 fewer, x 0.7 and 150 168 (and 100: 178 and 194 more): too little for the tables trained again); the small tables' every cell (their counters' first bits are 2.0 million of the 13.5 million over the 63, and a slot's start gained 100 to 150 bytes in all); the value families' APMs from the tables the 63 left them (with the final start: the third's every row that moved, 2,137 of the six families' 3,072, kj_test 151 bytes fewer and the 19 52, for 140 KB more of binary; by slot alone 22 and 10, by the logistic input's bucket alone 52 and 20; the first two by slot 32 and 8; their slots' means in the experiment above 108); with the final start, the first mixers' four unused inputs (the stretched mean of the sixteen counters' probabilities: kj_test 72 bytes fewer and the 19 33, its weights untrained; the least and the greatest of their stretches 347 and 50 more; the logistic input squared 371 and 145 more) and a fifth first mixer in the final mixer's free inputs (its rows by one table's context hashed to 4,096, untrained, tables 0, 2, 3 and the distance counters': kj_test 375 to 599 more, the 19 from 38 fewer to 99 more); two tables, each trained 16 rounds on the images of its class by the first quantization table's AC steps (800 or less, as the trial's: 25 of the 63; more: 38), each image coded from its class's: kj_test 415 bytes fewer (354 of them its coarse images, of the training's kind), the 19 29 more, the 18 copies 204 fewer, `mma.jpg` and the film scan 142 more, for twice the tables; each image compressed at the primed rates scaled by 0.7, 0.85, 1, 1.2 and 1.4, the smallest taken (an oracle, before the cost of saying which, for five times the time): the 19 229 bytes fewer, kj_test 366 (all at 0.7: 52 more and 289 fewer); the fits from the plain start where an image is quantized at quality 99 or 100 (the first table's AC steps summing to 85 or less; the trained ones gain 867 bytes over the 56 photographs, 47 of them smaller): those 9 of the 56 and `mma.jpg` 1,326 bytes fewer, but 1,260 of them the film scan's, and another photograph at 100 190 more. Nor would whole counters help: the 19's value families replayed (`famtune`) after one tuning photograph's, or four's, with their tables kept and the mixers primed again, took more bits than from empty tables: dc 0.53 and 1.79 % more, ed 0.25 and 0.49 %, ac 0.04 % fewer and 0.12 % more (another image's counters, sure of themselves, unlearn slowly). Not done: `ls` and the lossless fits (no lossless images in the training: the test files' lossless images are variants of a few; and one coded after another's whole state, CharLS's gray photograph before 10 DICOM and JPEG-LS images of other sources, took 0.1 to 6.3 % more than alone), the byte model (`bin`; of the 425 test files' archives 1.5 % is raw bytes, and of the 3.5 % that is headers 96 % is 22 files' ICC profiles) |
| Known ICC profiles (after the trained start) | coded as bytes, curves and tables as differences | archive version 30. An editor or a device embeds its profile unchanged in every image it writes: of the 118 photographs of the test sets two carry one, Hewlett-Packard's sRGB IEC61966-2.1 (3,144 bytes: 552 bytes of the archive in version 29) and Adobe RGB (1998) (560 bytes: 246); GIMP's built-in sRGB (672 bytes) took 325 in a photograph. `iccdict.inc` holds seven (9,236 bytes; the binary 1.90 MB instead of 1.88): HP's sRGB, Adobe RGB (1998), Google's Display P3 and sRGB IEC61966-2.1 (Skia's, version 4, parametric curves), GIMP 2.10's built-in sRGB (Little CMS's, its date the export's), the ICC's sRGB2014, and Little CMS's sRGB built-in. At a profile's first byte `ctl` (field `kCtlIccKnown`) says which one it is coded against, 0 none (the compressor's choice: of those of its declared size, the one it differs from in fewest bytes, fewer than an eighth of them, where the profile is whole, `icc_check()`), and then `kCtlIccExact` whether it is that one exactly; each of its bytes is then the known one's, which the match model alone sees (`byte_known()`), or, where it is not exact, `kCtlIccDiff` (its context the one before) says whether the byte differs, and the byte model codes it if so; version 28's differences are not coded for such a profile. At each APP2 payload's first byte `kCtlIccSig` says whether it opens with the chunks' signature ("ICC_PROFILE" and a zero byte; 12 bytes or more in the payload), whose bytes are then known. Results (version 29; version 30; the image without its profile): the photograph with HP's 402,983; 402,438; 402,431, the one with Adobe RGB 77,302; 77,063; 77,056, a 6.9 MB one with GIMP's 5,769,997; 5,769,675; 5,769,672, a 3.6 MB one with GIMP's of another date (5 bytes differ) 2,831,230; 2,830,931; 2,830,907; a 4,379-byte image of Skia's test set with HP's 1,067; 493; 486, with Adobe RGB 731; 493, its copy of rendering intent 1 733; 503, with Google's Display P3 798; 494, Google's sRGB 803; 494, Little CMS's 799; 494, sRGB2014 1,033; 494; HP's in chunks of 1,000 bytes 1,087; 504, Google's Display P3 in chunks of 100 819; 509, HP's with one byte changed 1,075; 502, with every seventh byte past the 200th changed (more than an eighth: coded as before) 1,373; 1,365, cut short at 3,000 of its 3,144 bytes (not whole) 2,497; 2,491; the profiles in many chunks not among the seven (CMYK print profiles of 0.5 to 1.8 MB) 11 to 86 bytes fewer for their signatures, one 18 more (557,536 bytes in 9 chunks). The 81 files with profiles (Skia's set and version 28's) 7,290,860 bytes instead of 7,296,104. Not done: a profile cut short coded against a known one's start (version 34's match model has it: HP's cut to 3,000 bytes 551 bytes instead of 2,491); more profiles (Facebook's compact sRGB, cameras' own: none in hand; Apple's Display P3, version 31) |
| Apple's Display P3 (after known ICC profiles) | coded as bytes | archive version 31: the eighth of `iccdict.inc`'s profiles (version 30's seven `kIccKnown30`), Apple's Display P3 (536 bytes: version 4, parametric curves; as the ICC's registry of RGB spaces gives it, dated 2022), which iPhones write in their photographs, the profile costing 287 bytes of an archive in version 30. A 4,379-byte image with it 494 bytes instead of 773 (486 without it); a copy whose date, copyright year and profile ID are another's (24 bytes differ, as a profile of 2017 would) 535 instead of 772. A profile ID (the MD5 of the profile, its flags, rendering intent and ID zeroed) computed rather than coded: version 33 (such a copy's is another's) |
| Metadata in the match model's start (after Apple's Display P3) | none | archive version 32: a bit after the size class, set when the input's first megabyte holds `xmlns:` (an XMP packet's namespace declarations: JPEG's APP1, TIFF's and DNG's XMP tag, XML text), starts the match model with `metaprime.inc` too (13,939 bytes, after version 1's EXIF and JPEG header bytes). An XMP packet is mostly boilerplate that every tool writes alike: the packet's wrapper, each namespace's URI, the properties' names (Adobe's toolkit an element a line, Exiv2's -- GIMP's, darktable's -- attributes), Camera Raw's hundred-odd settings; version 31 coded a photograph's 12,063-byte packet in 1,572 bytes, mostly the first occurrences of all that. The primer: both forms' wrappers, 25 namespaces (Adobe's, Dublin Core, Exif, TIFF, IPTC Core and Extension, Camera Raw, Lightroom, GIMP, darktable, Google's camera, gain-map and container ones, ...), about 80 properties' names in each form, about 140 of Camera Raw's, xmpMM's history and derivation blocks, then the openings of Photoshop's APP13 resources (resolution, IPTC digest) and of the Ducky and Adobe segments; no test file's values. The 425 files: 131,104,716 bytes to 131,102,613 -- the 6 with XMP 2,148 smaller (three of Budgie's wallpapers 678, 667 and 453, a DNG 290, an XMP sidecar 41, a DICOM file with an XML namespace 19), 61 one byte larger (the bit), 15 a byte or two smaller. Ten other photographs with XMP (Budgie's other wallpapers and the Hubble deep field: 40,929,715 bytes of archive), seven of them not looked at in writing the primer: 342 to 709 bytes each, 4,282 in all. A small image with a wallpaper's 6,970-byte XMP segment: 1,461 bytes instead of 2,135. Without the bit (the primer for every input): 253 of the 425 one to 16 bytes larger (547 in all: its text's chance matches, most in ICC profiles' bytes), 2,021 saved rather than 2,103. Without Photoshop's, Ducky's and Adobe's openings: 4,234 bytes saved over the ten rather than 4,282. A larger match hash for a small input (2^16 to 2^18 slots rather than an 8 KB image's 2^15): 1 to 4 bytes less. Not done: a model of XMP's structure (the closing tag an opening one implies, values by their property: dates, IDs as hex digits); the bit from the whole input rather than its first megabyte (a TIFF whose XMP lies further on) |
| ICC profile IDs computed (after metadata in the match model's start) | coded as bytes | archive version 33: at a profile's offset 84 (unless it is a known profile exactly), a decision: whether its ID -- 16 bytes, by ICC.1 the MD5 of the profile with its flags, rendering intent and ID taken as 0 (v4 profiles; v2 ones mostly leave it 0) -- is that MD5 (`md5.inc`), the compressor's, for a whole profile whose ID lies in one segment. If so, the 16 bytes are not coded: both sides take 0s in their place, in the blob and the profile's bytes, until the profile is whole, then write the MD5 there; the byte model sees none of them (it codes the profile's bytes before them and after; the ID comes before the bytes it is computed from). Of the 89 profiles in the 95 images with profiles, 30 have such an ID, 59 none (0), none another. The 95: 12,844,099 bytes to 12,843,675 (27 smaller, by 1 to 53 bytes, 444 in all; 14 larger, 20 in all: 13 by a byte, the decision, and DisplayCAL's 740,760-byte profile by 7); the 425 files: 131,102,613 to 131,102,227 (25 smaller by 406, 14 larger by 20). With the 16 bytes modelled as 0s, 375 saved over the 95 rather than 424, DisplayCAL's 67 bytes larger (28 to 94 as other bytes: the noise of a large profile's contexts, a few bytes of 81,526 that any change at its start moves) |
| Known ICC profiles in the match model's start (after ICC profile IDs computed) | none | archive version 34: a bit after version 32's, set when the input's first megabyte holds an ICC profile (`acsp` at its offset 36) that is not one of `iccdict.inc`'s eight (of its size and the same from its tag table on: a known one with another date or rendering intent counts as known), starts the match model with those eight too (9,772 bytes, between version 1's bytes and version 32's XMP text). Profiles are made by a few tools from a few colour spaces: their tag tables, descriptions and copyright text, white points, chromatic adaptation matrices, sRGB's and P3's primaries and curves recur, which the dictionary (version 30) reaches only in a profile of a known one's size. The 95 images with profiles: 12,843,675 bytes to 12,838,584 (64 smaller by 5,343: HP's profile cut to 3,000 bytes 1,940, a 7,261-byte sRGB profile of Linotype's 292, LUT-based P3 and sRGB profiles (2.6 KB) 177 and 175, the iPhone 7 Plus's 109, a SWOP CMYK print profile 165; 14 larger by 252: a 26,540-byte display profile of Apple's 150, four CMYK print profiles 8 to 33, the others a byte or two); by colour space RGB 4,707 smaller (73 images), CMYK 290 (14), gray 95 (2). The 425 files: 131,102,227 to 131,099,384 (67 smaller by 3,131, 57 larger by 288, 48 of them by a byte, the bit). Every image with a profile primed: known profiles 1 to 5 bytes larger (13 exact ones 27 in all, 4 near ones 13). The three small ones alone (Adobe's, Google's sRGB, GIMP's): 2,431 saved over the 95 rather than 5,053 |
| EXIF's entries in the match model's start (after known ICC profiles in the match model's start) | none | not taken. EXIF's IFDs as cameras and editors write them (the TIFF header, then IFD0's, the Exif IFD's, Interop's, GPS's and the thumbnail IFD's entries, 103 in all: tag, type, count, a zero value; ExifVersion's, FlashpixVersion's, Interop's and ComponentsConfiguration's values; in both byte orders: 2,344 bytes) after version 1's bytes, for every input (a trial build, measured on the 26 images with EXIF among the tests and Budgie's wallpapers): 6 to 40 bytes smaller each (a photograph's headers cost 1,108 to 3,320 bytes of 2 to 8 MB), 347 in all, none larger. An entry's tag and type, its count and a value of its own: the byte model learns the layout from the first few entries, and what is left is values (dates, makes, MakerNotes) |
| Thumbnails coded after their image (after EXIF's entries in the match model's start) | before it (version 9: the image's context) | not taken. An EXIF thumbnail comes before its image (in APP1): version 9 codes it alone and the image with its pixels as context; coded after the image, it would take the image as context. Measured by moving each thumbnail after its image's EOI (zeros in its place): the 9 test images with thumbnails 5,003 bytes smaller in all, the 20 MP photograph's (its 320x227 thumbnail of 19,127 bytes) 3,299 and a damaged copy of a 1152x864 one (its image not taking the thumbnail as context) 2,675, the other seven 7 to 344 larger: what the thumbnail saves coded after the image, the image saves now from it. It would take a nested image coded out of order, and the decompressor holding the image's headers until the image is decoded |
| Chroma planes' trials skipped (after thumbnails coded after their image) | each plane's own trial | not taken. A large image's peak memory comes in its luma plane's trial, which makes the other set's tables resident (`ah`, `eh`, `dh`: 52, 32 and 1 MB; a 9.7 MB photograph 270 MB at the trial's end, 279 at the end of its planes); letting those tables go (`madvise`) after a trial that took `ac`, `ed` and `dc` for all three brought its peak from 286 to 283 MB only, the chroma planes' trials touching them again. Taking the luma plane's choice for the chroma planes where it took `ac`, `ed` and `dc` (85 of the 94 test images whose luma plane has a trial), without their trials, and letting the tables go: the 94 images 16,272 bytes larger (15 differ: those whose chroma planes take `eh` and `dh`, 3,138 to 5,380 larger each; two whose chroma trials chose badly 1,547 and 2,061 smaller), their peaks 3.9 % lower summed (the photograph 286 to 276 MB), their time 0.7 % less |
| Byte model's tables sized by the bytes it codes (after chroma planes' trials skipped) | the input's size | compressor only (archives of version 34: the decompressor takes the size class the archive gives). The size class sized the byte model's counters' slots and the match model's hash tables by the input's size, though of a JPEG file the byte model codes only the headers: a 9.7 MB photograph with 46 KB of headers took 8 MB of slots for each of its seven hashed contexts, 56 MB made at once (a header blob of 7 KB or more: `bm_fam::reserve()`), as any input of 256 KB or more. Now the compressor gives `size_class()` its guess of the bytes the byte model will code (`PjCoro::bm_guess()`): the input less its images' scans' data (`pj_image_end()` from each FF D8 FF; a hierarchical image's and a lossless arithmetic-coded one's counted with the bytes, as the compressor codes them), the input read for it in doubling steps from 1 MB until 2^18 bytes not of scans are seen (then the input's size: the tables are the largest from there), its end, or 32 MB (then the input's size too). The photograph: 7 MB of slots, its peak compressing 286 to 240 MB, decompressing 275 to 222, its archive 7 bytes larger. The 425 files: 131,099,384 to 131,100,041 bytes (87 larger, by 462 at most: a damaged 16-bit lossless image of 77,657 bytes cut at its damage, 58,094 of its bytes coded as bytes, which the guess counted as scans; 25 smaller, by 32 at most), all decompressed by version 34's decompressor as before; their peaks compressing 12 % lower summed (inputs of 256 KB to 2 MB 97 to 84 MB on average, over 2 MB 192 to 174, 32 to 256 KB 42 to 35, smaller ones the same), 3 DICOM files with about 500 bytes of headers 6.7 MB higher (20 to 27 MB: the 7 MB made at once, where of the 56 MB only the pages reached were made); their time the same. A 1.6 MB progressive image whose headers are under 7 KB 123 to 118 MB (its slots were made only where reached). An image the guess counts and the compressor codes as bytes costs more: A10.jpg with its SOF0 renamed SOF11 (coded as bytes) 823,205 bytes with its data counted, 819,691 as before. A 15 MB input of three photographs and two text files, in segments and in one archive, decompressed by version 34's decompressor (23 bytes larger, 16 smaller); the build without the frame pointer the same archives over 39 files, the Windows build (wine) over 20, `./mk.sh check` over 25; ASan, 200 damaged copies of two images compressed: none wrong |
| Profile-guided optimisation (after byte model's tables sized by the bytes it codes) | none | not taken. GCC 13's (`-fprofile-generate`, then `-fprofile-use`), trained by compressing and decompressing 6 images and a text file: 4 other photographs compressed in 4.08, 1.72, 7.83 and 1.31 s (user and system, the least of two runs), against 4.07, 1.68, 7.99 and 1.25 for the Clang build and 4.03, 1.68, 7.53 and 1.35 for GCC's without it; the archives the same. The time is in the value families' inner loops, already inlined (Clang's needs its profile runtime, not installed here) |
| Trial's margin (after profile-guided optimisation) | the other set where it takes under 255/256 of the bits (`vpick()`) | not taken. The trials that chose badly (a chroma plane of two photographs, 1.5 and 2 KB larger) took 0.9951 to 0.9957 of the bits; those that chose well mostly 0.98 or less, some just under the margin too. The 94 test images whose luma plane has a trial, with the other set taken under 254/256: 11,201 bytes larger in all (14 larger, 4 smaller); 253/256 34,281 larger; 251/256 43,084; 256/256 2,208 smaller (14 smaller, 3 larger, one by 3,893); 257/256 61,836 larger |
| Colour transform for lossless images of 3 components (after trial's margin) | none | not taken. A bit for each lossless image of 3 components (not near-lossless) saying which component, if any, is the base, the others coded as their differences from it modulo 2^bits (and inverted after the image's samples), the compressor's choice by the median predictor's residuals' bits (every fourth row; a base where it saves 1/32). The gain is where the components are the pixels of a YCbCr image (ffmpeg's JPEG-LS of a photograph's decoded pixels, 640x480: 347,296 bytes; G the base 287,616, R 292,359, B 304,678), not in the test sets' RGB images, whose components the cross-component predictions already reach (by base none, R, G, B: a_l 864,411; 872,755; 870,755; 919,102; stc 996,776; 1,002,227; 1,005,757; 1,020,282; ll_rgb_p4 289,252; 294,398; 292,619; 311,002; the gray image stored as RGB 14,635; 16,901; 16,842; 16,854; the 300x100 picture 33,909; 33,625; 33,630; 35,657). The estimate chooses badly: the 66 test images of 3 components 105,702 bytes larger (0.76 %; ultrasound frames in RGB 45,288 and 35,780, a_l 8,344, ll_rgb_p4 5,146); with the residual of the best of the median, W + L - LW and N + L - LN it errs too. With version 35's predictions the transform gains no more where it gained (287,855) and loses as much where it lost; coding G first instead of transforming, 307,093 against 305,288. ffmpeg's encoders (mjpeg 4:2:0, 4:2:2, 4:4:4, default and optimal Huffman tables, q 1; ljpeg bgr24, bgr0, yuvj420p, predictor 7; jpegls gray, rgb24, gray16, pal8): all 14 recoded |
| Predictions on the differences between components (after the colour transform) | none | archive version 35. Where a lossless sample has the other components' samples (a mosaic's, or a line-interleaved near-lossless image's after its first component: `cr`), `code_ll_group()` blends two more predictions (`LL_ND`), L plus the median of W - LW, N - LN and NW - LNW, and L plus their gradient W - LW + N - LN - (NW - LNW), and in a mosaic of period 3 (a pixel-interleaved image's) a third, the sample two to the left (the component before the one before) plus the median of the differences from it, the fits take three more inputs (`LL_NX`: LNW, LNE and LWW less W), and the coder's activity context is the lesser of the component's own (dh + dv) and that of the differences from the component before (their horizontal sum plus 1.5 times their vertical). The 67 images of 3 components (the 66 and ffmpeg's of the decoded photograph): 14,310,565 bytes to 14,152,963 (1.10 %; 56 smaller, the decoded photograph 42,726 (12 %), 10 frames of footage in RGB 16,914, a_l 10,838; 4 larger: near-lossless images of NEAR 3 by 494 and 10, two others by 50 and 3); the 78 other lossless images (1 and 2 components: mosaics of cameras' DNG and CR2 files, gray) 38,528,007 to 38,523,283 (the DNG 3,461 smaller, the CR2 1,152, 2 larger by 39, the gray ones the same). Of the gain over the 67 (a trial build, a near-lossless image's activity its own): the two predictions and activity 85,050, the fits' inputs and the predictions 130,703, the three 133,101, with the third prediction 154,549 (21,448 more: 34 smaller, mostly frames of footage in RGB and the decoded photograph, 3,289; 15 larger, by 18 at most); instead of it L plus the mean of W - LW and N - LN 119,158 (14,000 less), two of the inputs 120,770. The 425 files: 131,100,041 to 130,979,625 (70 smaller, the 8 text files holding images in base64 or hex among them by 43 to 219; 6 larger: those 4 and two mosaics by 25 and 14). Time, the least of 3 runs, over 10 images of 3 components and mosaics: compressing 8.6 % more, decompressing 10.2 %; the raw files' within the noise of single runs here (up to a third between runs of the same build) |
| A model of EXIF's and XMP's structure (after predictions on the differences between components) | the byte model's contexts, the match model's start | not taken. The headers (the byte model's share, `pjpg c -v`) of the 23 test photographs of 300 KB or more that carry EXIF: 107 to 4,790 bytes each (a 20 MP photograph's EXIF, maker notes and XMP), 36,835 bytes of their 86,889,521 (0.04 %; 0.03 % without a damaged copy whose thumbnail is coded as bytes, 11,749). A model of IFD entries or of XML's nesting would save a part of that |
| Lossless fits' sums formed at the solve (after a model of EXIF's and XMP's structure) | each sample's products added to the shared sums (`jols::accum()`: a row for each nonzero input) | the same archives, faster. Callgrind over the 8-bit RGB corpus image: the value family's coding 50 % of the instructions, the fits' updates 13 % (2,000 a sample with their solves, version 35's 23 inputs), their solves 8 %. `jols2` now keeps the 16 samples between solves, each input's 16 values side by side (16-bit: the inputs are within +-32767, `j_sat16()` and the residuals', and so is the target), and at the solve sums each cell's products over them at once, in the AVX2 path four cells by four `_mm256_madd_epi16` (a pair of products is under 2^31), widened and reduced into one register, then added to both fits; the shared sums' matrix goes. The time, compressing and decompressing (the least of 3 runs): the RGB corpus image 0.53 and 0.49 s to 0.46 and 0.46, a_l 1.90 and 1.71 to 1.73 and 1.58, the RGB crop by samples 3.10 and 2.91 to 2.78 and 2.47, the Bayer mosaic 0.40 to 0.38 each, the 20D's CR2 9.13 and 9.07 to 8.60 and 8.89. Checks: the 145 lossless images' archives are the build before's, and decompress; a build without AVX2 (`-march=x86-64-v2`, the plain sums) writes the same over the 140 of them under 2 MB; version 34's archives of them decompress; the sanitizer build's round trip over 10 of them; the build without floating point (`make nofp`) and the Windows build under Wine the same archives over 19 files |
| Bias correction of the lossless prediction (after lossless fits' sums formed at the solve) | none | archive version 36. CALIC's error feedback on the blend's prediction: `code_ll_group()` keeps, by sample class (k), with and without the frame before, the sum and count of the blend's errors (eighths, each within +-32: `LL_BCC`) in 2,048 contexts, which side of the prediction W, N, NW, NE, WW, NN, 2N - NN and 2W - WW are on (8 bits) by the activity's class (q_mb(dh + dv) / 2), both halved at a count of 256 (`LL_BCL`), and adds the sum over the count plus 16 (`LL_BCK`) to the prediction where the context's errors with that have been no more than without (each kept as a sum less 2^-5 of itself, `LL_BCG`); the coder's contexts and the errors' tracking then take the corrected prediction. The 67 images of 3 components: 14,152,963 bytes to 14,048,708 (0.74 %; 63 smaller, us3d16c 25,656 (2.7 %) and its other copy 18,678, a sample-interleaved near-lossless photograph 4,194, 10 frames of footage in RGB 4,077; 4 larger: the decoded photograph 2,879 (0.9 %), 3 others by 32 to 55); the 78 others 38,523,283 to 38,448,750 (0.19 %; 67 smaller, 8-bit footage frames 15,964, the 5D's DNG 15,504, the 20D's CR2 3,989; 4 larger, by 121 at most; 9 the same). On the way (over the 67 unless named): the plain mean (no count added, errors unbounded, halved at 64, classes by the blend's expected error) 44,976 bytes larger over 9 of them, larger for each (a context seen once moves the prediction by its one error); the count plus 64 and errors within +-16, 49,377 smaller; plus 32, 67,363; halved at 256 instead of 64, 71,000; then classes by the activity, 91,885, and plus 16, 95,831 (the 78: 57,561); a ninth bit, whether the component before's sample is below the prediction, the same; 6 bits of sides (no extrapolations), less; a second table, by the signs of the residuals W, N, NW and NE and the activity, its correction averaged with the first's 11,363 less, added 2,693 less; the gate 3,367 more (the decoded photograph's loss 5,327 to 1,643), and with it errors within +-32 8,424 more. The 425 files: 130,979,625 to 130,796,568 (136 smaller, 7 larger by 1 to 121). Each context's sum, count and the two errors are one 16-byte record (1 MB in all, touched by lossless images only), and the correction's division a product by a table of 2^22 / (n + 16) (exact for every sum it meets); with sides compared with the prediction over 8 rounded up rather than each sample times 8, the instructions (callgrind) 0.9 % more compressing the RGB corpus image and the Bayer mosaic, 1.5 % more decompressing the first; times, the least of 3 runs over 10 images, within the noise here (0.5 to 4.6 % more) |
| Blend weights from the errors around (after bias correction of the lossless prediction) | none | archive version 37. The blend weighs each prediction by 1/err^6 (`LL_WP`) of its error tracked by class; now that error is 3/4 the tracked error plus 1/4 the mean of the prediction's errors at the six samples around (W, N, NW, NE, WW, NEE: GraLIC's and paq8px's image models' local error), and is tracked at the rate 2^-4 rather than 2^-6 (`LL_LW`, `LL_LTR`); in a camera's mosaic (period 2 or 4, not near-lossless) 1/8 and 2^-7 (`LL_LWM`, `LL_LTRM`). `code_ll_group()` keeps each prediction's error (eighths, to 65,535) at each sample of the row and the row above, a sample's 24 together (0 for those it lacks), and weighs the two parts in 256ths (192 and 43 of the six errors' sum; in a mosaic 224 and 21). The 67 images of 3 components: 14,048,708 bytes to 13,846,516 (1.44 %; 64 smaller, 10 frames of footage in RGB 36,887 (6.4 %), us3d16c 36,325 (4.0 %) and its other copy 24,941, four copies of the near-lossless footage in RGB 9,483 to 10,656 each; 3 larger: the decoded photograph 1,458 (0.5 %), stc 659, a small image 3); the 78 others 38,448,750 to 38,331,739 (0.30 %; 66 smaller, us3d16g 21,454 (3.4 %), 8-bit footage frames 18,733 (7.2 %), a pan 15,180, the 5D's DNG 9,806, the 20D's CR2 8,692; 6 larger: two ECT images by 680 each (1.1 %), the gray photograph 379, three others by 31 to 122; 6 the same). The 425 files: 130,796,568 to 130,476,880 (0.24 %; 130 smaller, 16 larger by 3 to 680); every cut of two small RGB images, 35,557,171 to 29,305,842 (17.6 %; none larger: the faster tracking learns a small image sooner). On the way (over the 67): the six errors weighted as 2W + 2N + NW + NE, a part of 8/16 about 17,000 larger, 4/16 64,831 smaller, 3/16 81,102, 2/16 86,114, 12/16 larger; the six alike, 3/16 97,723, 2/16 93,419, 4/16 90,797; 2W + 2N + NW + NE + WW + NEE, 3/16 97,149; `LL_WP` 5 the same; tracking at 2^-7 larger, 2^-5 alone 40,846 smaller, with the six at 3/16 146,781, at 2^-4 and 3/16 201,519, 4/16 202,333, at 2^-3 and 2^-2 larger; each prediction's errors tracked apart by the activity's class too (3, 4 or 8 classes of q_mb(dh + dv)), 2,972 to 13,528 larger. The same over the 78: 37,484 smaller, but the 5D's DNG 48,378 and the 20D's CR2 12,290 larger, so mosaics apart: at 2^-6 and 4/16 90,128 smaller, 2/16 111,271, 1/16 110,505, 2^-5 and 4/16 75,153, 2^-7 and 2/16 116,588 (the DNG 9,710 and the CR2 8,514 smaller), 3/16 109,207, 2^-8 and 2/16 116,360; gray images at 2^-5, or with 3/16, larger, 5/16 about the same. Near-lossless images of 2 or 4 components (their period the components') in the mosaics' class 627 bytes larger over 2; the parts in 256ths rather than the mean's 2/3 of the sum in 16ths, 141 larger over the 67 and 423 smaller over the 78. Instructions (callgrind): each prediction's errors in a row of their own (strided by the row), 6.4 % more compressing the RGB corpus image; a sample's together, 4.7 %; the error loops written for AVX2 (eight at once, masked to the predictions there; the plain build's loops give the same archives), 0.2 % more compressing and 0.6 % decompressing it, 0.7 % and 1.0 % for the Bayer mosaic. The errors' rows: 144 bytes a sample of a row (about 1 MB for a 7,000-sample row) |
| More errors for the blend's weights (after blend weights from the errors around) | none | archive version 38. Four changes to the lossless blend, measured against version 37. (1) A sample's predictions' errors at the samples of the components before it at the pixel (X - co, X - 2 co: the RGB pixel's, or pln's lines') join the six around, each counted as 2 of them (`LL_LCW`), for the first 12 predictions (the difference ones mean another thing in another component), not in a mosaic. (2) In a camera's mosaic the four above (N, NW, NE, NEE) come from the colour's own row, y - 2, not y - 1 (the other colours' row): a third row of errors kept. (3) The kept frame's predictions are weighted (`LL_TLOC`: the class's error scaled by the frame's change over the residuals around) from the blended error rather than the class's alone. (4) The slow fit forgets 2^-8 at each solve, not 2^-9 (`LL_FD2B`). The 67 images of 3 components: 13,846,516 bytes to 13,800,536 (0.33 %; 51 smaller, 10 frames of footage in RGB 8,885 (1.6 %), the near-lossless copies of it 3,677 to 7,334 each, the decoded photograph 2,454 (0.8 %); 16 larger, by 110 at most); the 78 others 38,331,739 to 38,293,400 (0.10 %; 45 smaller, the 5D's DNG 22,620, us3d16g 3,758, 8-bit footage frames 1,895 and 2,413, the 20D's CR2 1,647; 20 larger, a pan by 243, the rest by 26 at most; 13 the same). The 425 files: 130,476,880 to 130,394,029 (103 smaller, 36 larger by 1 to 243); every cut of two small RGB images, 29,305,842 to 28,665,092 (2.2 %; 407 larger, of the larger image's cuts). Each alone, over the 67 and the 78: (1) the one component before at weight 1 (and for a pixel's first sample the pixel before's last), 12,291 smaller over the 67, at 2 12,617, at 4 4,874; for all the predictions, larger on the decoded photograph (by 3,476 at 1); the second component before, at 1 5,352 more, at 2 7,633; in a mosaic (the colour to the left) 2,923 over the 78; (2) 22,399 over the 78 (9 smaller, none larger: the DNG 17,783, the CR2 3,096), both rows (ten samples) 7,273; with it the mosaic's part 12/64 1,087 less, 16/64 8,331 less; (3) 18,541 over the 67, 8,502 over the 78; (4) 3,871 and 7,697, 2^-7 1,726 over the 67, 2^-10 9,245 larger; the fast fit's forgetting 2^-4 or 2^-6, 1,031 and 4,293 larger; the coder's error scale from (econf + nl + 2 la) / 4, 1,623 smaller over the 67 but 21,689 larger over the 78, (3 econf + la) / 4 2,550 larger. Instructions (callgrind): compressing the RGB corpus image 0.27 % more, decompressing it 0.03 %; the Bayer mosaic 0.05 % and 0.23 % less. The errors' rows: 192 bytes a sample of a row (four rows) |
| A fit of the predictions (after more errors for the blend's weights) | none | archive version 39. Two predictions more in the lossless blend, from fits of the predictions before them (a stacking): their differences from W the inputs (W's own, 0, left out), the sample's eight times less 8 W the target, a fast and a slow fit by class (`jols2`: forgetting 2^-4 and 2^-7 at each solve, `LL_SFD`, `LL_SFD2`), solved at every 4th batch of 16 samples (`LL_SFS`), each of as many inputs as the class's predictions (a class whose predictions change, with the image's kind, starts them again); and the blend without those two taken where that has erred less, by class and activity's class (`LL_SGS`: the sums of the errors' magnitudes, each less 2^-10 of itself). The 67 images of 3 components: 13,800,536 bytes to 13,760,272 (0.29 %; 65 smaller, a decoded photograph 2,926 (0.35 %), near-lossless images of 8 bits 1,869 to 2,239 each; ls_rgb, a noisy photograph, 1,645 larger (0.54 %)); the 78 others 38,293,400 to 38,256,106 (0.10 %; 54 smaller, the 5D's DNG 11,971, the 20D's CR2 8,934, footage 1,952 and 1,981; 17 larger, a pan by 199, the rest by 49 at most; 7 the same). The 425 files: 130,394,029 bytes to 130,313,027 (127 smaller, 17 larger, 281 the same); every cut of two small RGB images (15,859 cuts), 28,665,092 bytes to 28,457,045 (13,595 different, 230 of them larger). Without the choice of blend: 13,762,779 and 38,272,035 (ls_rgb 7,323 larger, 2.4 %: every form of the fits loses on it, by 1.5 to 2.4 %; the blend without them where it is the fits' predictions themselves that lose, not their errors in the blend's contexts); the choice by class alone, 13,759,410 and 38,257,524; its sums at 2^-9 or 2^-12, 642 and 1,428 larger over both; the two blends weighed by those sums rather than one taken, larger on both test images. Solved at each batch (forgetting 2^-6 and 2^-9): 3,125 smaller over the 67 than at every 4th, but 17 % more instructions rather than 8 %; at every 2nd (2^-5, 2^-8) 1,672 smaller; 2^-3 and 2^-6, or 2^-5 and 2^-8, at every 4th, 1,016 and 10 larger. The fits' prediction added to the blend's rather than in it: half of it 55,061 larger over the 67, a quarter 12,677, three quarters 120,289 (6 % larger on ls_rgb and on 8-bit footage); as one member, one fit of the first 12 predictions (16 with the kept frame; 2^-5) 20,929 smaller, of them all 28,508, two at 2^-5 and 2^-8 40,325; with N - W an input too, 46 larger. Two predictions more besides, N + NE - NNE and N + NW - NNW (alone over the 67: 4,345 and 3,223 smaller; 2N - NN 1,924, NE 1,771, W + NE - N 1,715, NW 1,641, (N + NE)/2 310 larger, CALIC's GAP 3,468, (W + N)/2 2,521, (W + N)/2 + (NE - NW)/4 5,324, (2W + N + NE)/4 3,913, 2W - WW 5,813; the two 6,006 over the 67 and 843 over the 78): with the fits 5,760 and 56 smaller, 422 larger on the Bayer crop, for 1.4 % more instructions: not taken. One of the fixed predictions out of the blend (over the 67): the median 6,949 smaller, (LN + RN)/2 6,382, W + N - NW 4,374, but the three 10,933 larger, and with the two above 4,988 larger; W 23,173 larger, W + NN - NNW 109,104. Version 38's constants again: `LL_LW` 12, 3,510 and 3,321 larger over the 67 and the 78, 20 2,284 larger and 1,037 smaller; `LL_LTR` 5 48,137 and 11,897 larger; `LL_LCW` 1 or 3, 2,495 and 631 larger over the 67; `LL_BCC` 16 2,709 and 16,453 larger; `LL_BCL` 128 393 and 1,484; `LL_WP` 5 1,178 smaller and 17,115 larger. Instructions (callgrind): compressing the RGB corpus image 5.7 % more, decompressing it 6.0 %; the Bayer mosaic 4.3 % and 4.5 % (about half of it the fits' sums and solves, the rest their inputs and predictions and the blend's two members). The blend's loop split at the fits' two and its spread's bounds found in a loop of their own: 4.4 % fewer instructions compressing the RGB image, the same archives (all versions) |
| Fits' sums formed at the solve, JPEG images' too (after a fit of the predictions) | each update adding the products of its nonzero inputs (`jols::accum()`: their rows from the diagonal's group of four on, a mask of the inputs found first) | the same archives, faster. Callgrind compressing A10 at quality 90 (842 KB, 4:2:0): the fits' updates about 1.1 G of the 12.5 G instructions, their solves 0.8 G. A fit (`jols`) now keeps the 16 samples between solves as `jols2` did (in the block that holds its matrix: n4 + 1 rows of 16 16-bit values, 1.4 KB at 44 inputs; the inputs are within +-32767, `j_sat16()`, and the target saturated as before) and sums their products at the solve (`jols_merge()`, now `jols2`'s too, which keeps its samples in its first fit's block), skipping the rows of inputs zero in all 16; a sample's inputs stored four at a time (`_mm_packs_epi32`: one at a time, 1.5 % more instructions over the RGB corpus image than before). A10: 12,549,485,202 instructions compressing to 11,683,002,149 (6.9 % fewer), decompressing 12,202,384,453 to 11,335,828,132 (7.1 %); the RGB corpus image 5,405,457,273 to 5,411,087,117, the Bayer mosaic 4,394,381,340 to 4,396,794,772. With it, the solve's one sweep (`JOLS_NS` 1) in one pass over A: each row decayed and shifted as it is read, its sum with the weights formed from it at once (a's cells being the shifted ones' low 32 bits, as `_mm256_mul_epi32` takes them; the ridge added to the row's sum apart, a's diagonal being under 2^30), and kept only for the sums of the rows below (`lo`); a goes: A10 compressing 11,610,566,953 (0.6 % fewer again), the RGB corpus image 5,367,273,399 (0.8 %). Time (one core, the least of 8 runs, the machine noisy): A10 compressing 1.64 s to 1.55 s, decompressing 1.61 s to 1.55 s. Checks: the 478 files of the round-trip sets (the 425, the 145 lossless images, the 52 JPEG photographs and corpus files) give version 39's archives and decompress; GCC's build and the no-FP build the same over 48, the plain build (`-march=x86-64`) over 6, MinGW under wine over 19; ASan and UBSan round-trip 18. |
| A second interior fit (after fits' sums formed at the solve, JPEG images' too) | none | not taken. A second fit of each interior coefficient's inputs, forgetting at another rate, its prediction blended with the first's by their tracked errors (weights 2^40 / (e^2 + 16), as the edges' and the DC's blends) into `pls` (the count's predictions from the first alone). Over the 19 photographs not used in tuning and the corpus's 33 JPEG files (6,491,095 bytes): forgetting 2^-9 at each solve 1,222 bytes smaller (0.02 %), 2^-8 1,015, 2^-10 1,134; faster, larger: 2^-5 762, 2^-4 1,311. Not worth twice the interior fits' work. |
| Errors at the blocks around, JPEG images' (after a second interior fit) | none | archive version 40. The JPEG model's predictions' errors -- each edge coefficient's seven and the DC's six or seven, by which `blend` weighs them, and each interior fit's, which sets `lsconf` and the coder's error scale -- were tracked over the image alone (`track`); now each is the mean of that and the prediction's error at the blocks around (komla-jpeg's model has no such thing; pjpg's lossless model's local error, version 37, carried over to blocks). Every block keeps, per prediction, the mean of the kept errors of the blocks above and to the left (weight 2) and above-left and above-right (1), of this part, moved half way to its own error (`4 min(|e8|, 2^20)`, as `track`'s target), plus 1; 0 is none: a prediction not made there, an interior position past the last nonzero (not coded), a block no scan reached, a DC not coded. Where no block around has one, the tracked error stands in (`JLocErr`, `j_loc_mean()`, `j_loc_keep()`; kept for two block rows per plane, `lerr`). The 52 JPEG photographs and corpus files: 6,491,095 bytes to 6,473,298 (0.27 %; 46 smaller, the rest coded as bytes the same; the corpus's 4:4:4 progressive image 2,701 (0.30 %), its CMYK image 0.37 %); the 27 tuning photographs 2,177,963 to 2,172,967 (0.23 %; 25 smaller, 2 larger); the 425 files 130,313,027 to 130,121,589 (0.15 %; 263 smaller, a DICOM's 3-D color JPEG frames 24,590 (0.87 %), 4 larger: two TIFFs' JPEG strips by 444 and 434, an AVI's frames by 272, a cut image by 4); the 478 of the round-trip sets 137,112,220 to 136,902,985 (309 smaller, the 4 larger). On the way (over the 52, each against version 39 unless said): the neighbours' last errors alone (above and left, not smoothed), as equal parts with the tracked error 506 smaller, as two thirds 2,326 larger, alone 12,635 larger; smoothed, for the DC alone, equal parts and moved half way 3,892 smaller, a quarter of the way 3,805, an eighth 2,968, two thirds the blocks around's 3,666, two fifths 3,632, a third 3,761; the edges' too 11,976 (a quarter of the way 12,037, a third 11,043); the interior's too (the edges a quarter) 15,624 (half way 15,226, a third 15,045); above-left and above-right too, weighted alike 16,965, as 1 against 2 for above and left 17,076; then every part equal and half way 17,797 (taken: the mean of two a shift, eight at once); the edges' two thirds the blocks around's 17,869, and moved a quarter of the way 17,870; the interior's a quarter of the way 17,790; the DC's 17,663; the interior's two thirds 17,214; every part two thirds 16,854; three fifths the tracked error and a quarter of the way 15,914; an interior position past the last nonzero keeping the mean around rather than none 880 larger. Instructions (callgrind, compressing a 660 x 550 gray JPEG, 18,738 bytes): 1.9 % more (the means of eight predictions at once in AVX2, the division by the weights' sum a multiplication by the reciprocal rounded up, exact for these sums; the plain build's scalar loops, dividing, give the same archives); first written with a 64-bit division per mean, 5.0 %; its means eight at once, 3.3 %; A10 compressing 11,610,236,797 to 11,781,616,375 (1.5 %), decompressing 11,263,072,236 to 11,432,028,516 (1.5 %) |
| The block's errors so far, JPEG images' (after errors at the blocks around) | none | archive version 41. An error expected of a prediction (the interior fit's, `lsconf` and the coder's scale; the edge's and the DC's blended one, `conf` and the scale) is now scaled by how this block's coefficients coded so far erred against what was expected of them: `e (A + w e) / (X + w e)`, A the sum of their errors (`4 min(|e8|, 2^20)`, as `track`'s target), X of those expected, w 8 for the interior and the edges and 4 for the DC (`j_loc_scale()`); the interior's coefficients and the edges' (each against its blend) add to the sums as they are coded, and a block starts from the mean of the sums the blocks above and to the left (of this part) ended with, over 4 (kept in `JLocErr`). The blends' weights and the version 40 errors kept for the blocks after are as before. The 52 JPEG photographs and corpus files: 6,473,298 bytes to 6,463,497 (0.15 %; 41 smaller, 3 larger by 1 to 3 bytes); the 27 tuning photographs 2,172,967 to 2,170,092 (0.13 %; all smaller); the 425 files 130,121,589 to 130,022,312 (0.08 %; 250 smaller, 9 larger), the 478 136,902,985 to 136,793,907 (291 smaller, 12 larger: a motion JPEG clip 836 bytes, the rest 1 to 8). On the way (over the 52, against version 40): the interior's alone, w 1 1,486 larger, 2 283 larger, 4 994 smaller, 8 2,043, 16 2,655, 32 2,717, 64 2,383; with it (32) the edges' blended error, w 32 4,831, 16 5,134, 64 4,251, 128 3,705, 8 4,758, 4 3,478; the DC's (32, without the edges') 63 more; the edges' coefficients added to the sums (16) 6,866 (the edges' w 32 6,275, 8 6,757), with the DC's 32 7,236, 16 7,392, 8 7,506, 64 7,091, the interior's 16 7,176, the edges' 12 7,479, 24 7,116; starting from the blocks around's sums, their mean over 4 8,972, over 3 9,060, 2 8,735, 6 8,690, 8 8,465, 16 8,076, the mean itself 2,962 larger; then the weights again, 16, 16, 8 9,302; 32, 8, 8 9,338; 32, 16, 4 9,039; 16, 8, 8 9,667; 8, 8, 8 9,739; 16, 8, 4 9,736; 8, 8, 4 9,801 (taken); 4, 8, 8 9,622; 8, 4, 8 9,491; with them over 2 9,609, over 8 8,889; without the DC's 8,932. Instructions (callgrind): A10 compressing 11,781,616,375 to 11,836,932,667 (0.5 %), decompressing 11,432,028,519 to 11,487,403,799 (0.5 %); a 64-bit division for each coefficient coded (wall time within the runs' noise over the corpus's 4:2:0 image) |
| Sharper blends, JPEG images' (after the block's errors so far) | none | archive version 42. The edges' and the DC's blends (`j_blend4()`) weigh their predictions by the squares of `j_blend()`'s weights (each `w >> s` squared, s, from the least error, leaving the largest about 16 bits): by the errors' fourth powers rather than their squares, the best prediction counting for more; the blend's error is `j_blend()`'s plus twice the distance between the two weightings' predictions (where the predictions disagree, the blend is less sure). The interior and the version 40 and 41 errors are as before. The 52 JPEG photographs and corpus files: 6,463,497 bytes to 6,458,731 (0.07 %; 40 smaller, 2 larger by 1 and 6 bytes); the 27 tuning photographs 2,170,092 to 2,168,725 (0.06 %; 23 smaller, 4 larger); the 425 files 130,022,312 to 129,971,970 (0.04 %; 251 smaller, 15 larger), the 478 136,793,907 to 136,738,799 (291 smaller, 17 larger: a high-quality photograph of 1.67 MB 754 bytes (0.05 %), a Motion JPEG pan 593, two more high-quality photographs 166 and 214, the rest 10 at most). On the way (over the 52, against version 41): weights `(e_min/e)^p` (a division each), the edges' p 2 the same in all, 3 1,836 smaller, 4 2,524, 6 2,833, 8 2,724; with the DC's, edges' 4 and DC's 2 2,513, 3 3,596, 4 3,490; edges' 5 and DC's 3 3,850; their errors `j_blend()`'s 4,608 (6 and 3: 4,802), the least 3,907, the mean of the two 3,808; `j_blend()`'s plus the distance between the two predictions times 1/2 4,996, 1 5,243, 2 5,089, 4 3,566, 8 1,125 larger (two blends, two loops; the edges' 6 and 2: 5,180); in one loop, the ratios' squares weighting the error, times 1 5,128, 2 4,999 (A10 compressing 3.4 % slower); the squares of `j_blend()`'s weights (p 4 for both), in two loops, times 1 4,730, 2 4,769, in one (taken), times 1/2 4,447, 1 4,726 (A10 compressing 0.8 % slower), 1.5 4,721, 2 4,766 (taken). Not taken, on the way: the 7x7 count's `npr` counting a coefficient whose prediction plus its fit's error over 4 K reach one step (K 1 2,435 larger, 2 2,237, 4 2,116); a chroma interior fit's error plus its distance from the cross-component prediction times k/16 (k 2 76 smaller, 4 126, 8 151, 16 62 larger, 32 1,243 larger); the coder's scale for the interior 14/64 of the error (92 smaller; 18: 389 larger); `j_blend()`'s weights for errors below 1,024 from a table rather than a division (the same archives; A10 decompressing in 1,512 ms against 1,505, the least of six). Instructions (callgrind): A10 compressing 11,836,932,673 to 11,943,926,175 (0.9 %), decompressing 11,487,403,785 to 11,593,537,770 (0.9 %) |
| Centres and forgetting, JPEG images' (after sharper blends) | none | archive version 43. Three changes, measured over the 52 against version 42 (6,458,731 bytes). (1) An edge value's parametric centre (`jv_fam::value()`'s `mu8`), the fit's prediction `pls` before, is `(pls + 3 * blend) / 4`, and the error that sets the coder's scale `(2 e + |pls - blend|) * 2 / 5` (e the blend's: its scale 12/64 of e plus half the two's distance, rather than 15/64 of e); the dist and sign contexts keep `pls`. (2) A DC value's centre is the DC fit's prediction `dp[5]` (where there is one) rather than the blend's. (3) The fits forget `A >> 7` at each solve for the interior and `A >> 5` for the edges (`fits_dec()`; a kept part's fits too; the DC's `>> 6` as before). The 52: 6,458,731 bytes to 6,451,066 (0.12 %; 44 smaller, 2 larger, two small images by 15 and 26 bytes); the 27 tuning photographs 2,168,725 to 2,166,618 (0.10 %; 26 smaller, 1 larger: a deep-sky photograph by 477); the 425 files 129,971,970 to 129,886,516 (0.07 %; 243 smaller, 23 larger), the 478 136,738,799 to 136,645,680 (287 smaller, 25 larger: three Motion JPEG clips 244, 435 and 607 (0.09 % at most), a file of two images 82, the rest 39 at most, among them texts holding a small JPEG image in base64, 34 or 35 each). On the way (over the 52): the edges' centre the blend 2,786 smaller, half way 2,560, three quarters 2,963 (taken); the blend as the dist contexts' prediction 775 smaller, as the sign's 821 larger, as the centre and the dist's 5,045 larger, the centre and the sign's 9,313, all three 15,073; then (against 6,455,768) the scale 13/64 472 smaller, 12/64 571; the error plus the distance times 1/8 192, 1/4 415, 1/2 685, 1 617; 12/64 with 1/2 1,487 (taken; as 4/5 of the sum, 160 larger: rounding), with 3/4 1,643, 11/64 with 1/2 1,396. The DC's centre (against 6,455,768) a quarter of the way to the fit 490 smaller, half 998, three quarters 1,087, the fit (after the edges' above) 1,279. Forgetting (against 6,453,002): the interior's 2^-7 711 smaller, 2^-8 194, 2^-5 2,848 larger; the edges' 2^-5 1,392 smaller, 2^-4 1,313 larger, 2^-7 3,680 larger; 2^-7 and 2^-5 2,116 smaller (taken), 2^-8 and 2^-4 1,128 larger; then the DC's 2^-5 or 2^-7 101 and 22 larger; the interior's first 10 positions 2^-6 549 larger, its positions from the 10th or 20th 2^-8 19 and 18 larger; chroma's edges 2^-4 1 smaller, 2^-6 603 larger, its interior 2^-6 or 2^-8 210 and 83 larger. Four Motion JPEG clips (2,492,362 bytes): 2,489,847 with the kept part's fits as before, 2,489,504 with them by set (taken). Not taken: a stacking fit of the edge's seven predictions (and 64, primed to `pls`) as an eighth in the blend, 1,597 smaller (against 6,455,768; primed as seen 2^6 to 2^18 times, 1,357 to 1,617), for 4.3 % more instructions compressing cell_m2; a slow second interior fit again (section 16 above: its prediction blended with the fit's, by their errors, as the centre alone, 1,477 smaller, as `pls` 1,351; after the forgetting above, 253); a chroma interior value's centre from a blend of `pls` and the cross-component predictions (`pc8`, `pr8`, their errors tracked by position): the blend 3,235 larger, half way 1,323, three quarters of the way 2,504. Instructions (callgrind): A10 compressing 11,943,926,175 to 11,959,703,362 (0.13 %), decompressing 11,593,537,770 to 11,606,947,388 (0.12 %) |
| Centres and distances, lossless images' and luma's (after centres and forgetting, JPEG images') | none | archive version 44. Two changes. (1) A lossless residual's parametric centre (`jv_fam::value()`'s `mu8`), the blend's before (its prediction's fraction `p8`), is the faster of version 39's two stacking fits' prediction (`dp[np - 2]`, as `p8` plus its distance from the blend), and the error that sets the coder's scale and its first exponent (`LL_ES`) is widened by that distance; the distance and sign contexts keep the blend's. (2) A luma interior value's prediction for the distance contexts (`pred8`: `pa`, and the sign's `cl`), the neighbours' mean magnitude `2 * wavg` before, is the fit's `pls` (its magnitude; a chroma value's stays the cross-component `px`). Lossless, over 29 of the lossless files (4,981,981 bytes in version 43): the centre moved toward the two fits' mean a quarter, half, three quarters or all of the way 1,669, 6,277, 8,213 and 9,297 smaller, five and six quarters 8,377 and 6,875; toward the slower fit half or all the way 5,444 and 8,396, toward the faster three quarters or all the way 9,101 and 10,141 (taken), the faster corrected as the blend is (version 36's bias) 2,222 larger than that; then the scale widened by the distance times 1/8, 1/4, 1/2, 1, 2 or 4: 198, 390, 885, 1,542 (taken; 4,970,298 bytes, 0.23 % smaller in all) and 1,308 smaller, 1,193 larger; the distance or sign contexts' prediction the faster fit's (or half way to it) 1,571 to 7,133 larger; the `d4` context the faster fit's distance from the blend, or the slower's, 1,274 and 752 larger; the centre whichever of the two (the blend, the fit) has erred less, by class, forgetting 2^-10 or 2^-6: on the 67 three-component files and the 78 others 13,757,921 and 38,244,417, 13,756,146 and 38,244,070 bytes, against 13,740,088 and 38,243,068 with the fit. JPEG, over the 52 against 6,451,066: the luma `pred8` the larger of `2 * wavg` and `|pls|` 34 larger, their mean 35 smaller, `|pls|` 333 smaller (taken), a quarter or three quarters of the way to it 17 larger and 175 smaller; on the 27 tuning photographs `|pls|` 93 smaller, three quarters 73. The 52: 6,451,066 bytes to 6,450,733 (26 smaller, 13 larger by 9 at most); the 27 2,166,618 to 2,166,525 (14 smaller, 9 larger by 9 at most); the 425 files 129,886,516 to 129,855,157 (202 smaller, 86 larger); the 478 136,645,680 to 136,613,651 (229 smaller, 99 larger: Canon's 19.7 MB lossless DNG by 3,418 (0.02 %), a DICOM file of 8-bit frames 347, a lossless 4:2:2 image 136, the rest 94 at most); of them the 67 three-component lossless files 13,760,272 to 13,740,088 (0.15 %; 15 smaller, 17 larger by 136 at most; DICOM files of 16-bit colour ultrasound 9,673 and 6,293 smaller, 1.1 % and 0.7 %), the 78 other lossless ones 38,245,933 to 38,243,032 (29 smaller, 21 larger), four Motion JPEG clips 2,489,504 to 2,487,984. Not taken (over the 52, against 6,451,066): an interior value's centre `pls` times 14/16, 15/16 or 17/16 6,320, 4,854 and 1,169 larger, an edge value's times 15/16 4,372; a chroma interior value's `pred8` `|pls|` or half way to it 403 and 137 larger; an edge value's half way to the blend or the centre 2,497 and 3,751 larger; a DC value's the centre 147 larger, it and the sign's 38; the interior's coder scale (`psn`) 15 or 17: 11 smaller, 313 larger; the final mixer's three unused inputs as the two parametric inputs and the distance counter's, one or all: 1,426 to 7,105 larger; a DC value's error widened by its distance from the fit's prediction times 1/4, 1/2 or 1: 13, 31 and 25 smaller; the fits' start as seen 2^11 or 2^12 times for the edges (80 and 161 larger) and 2^12 for the interior (68 smaller). Instructions (callgrind): A10 compressing 11,959,703,362 to 11,957,540,923, decompressing 11,606,947,388 to 11,608,065,918 |
| A second trained start (after centres and distances, lossless images' and luma's) | version 29's start (`prior.inc`) | archive version 45. The value families' mixers (ac, ed, dc: the main set's) and the fits start from weights learnt again, by `./mk.sh prior 16` on the same 63 photographs, with version 44's model: since version 29 its centres, blends, errors and the fits' forgetting changed what the mixers' inputs say. `prior45.inc` holds them, the mixers' as their differences from `prior.inc`'s in 16 bits (`jq_FAM`, 55,424 values, 4 of them clamped), the fits' whole (`jq_fits`, 3,708), written by `IDX/prior.py --base prior.inc`; `Model::start()` takes them for archives of version 45 on (`p45_`: `jv_fam::prime()` adds them, `JModel::fits_prime()`), the count families keeping `prior.inc`'s, and older archives `prior.inc`'s alone. A value family's dump records such a start as `Q` (`famtune` replays it: the codec's bytes). The binary 1.91 MB instead of 1.77. Learnt whole again (the count families' too), against version 44: komla-jpeg's 36 test images 2,192,326 bytes to 2,190,754, the 52 6,450,733 to 6,448,447, the 27 tuning photographs (among the 63) 2,166,525 to 2,165,258; the value families' and the fits' part alone 2,190,751 and 6,448,480, the count families' alone 2,192,330 and 6,450,699 (so they keep theirs). Version 45 against 44: the 52 6,450,733 bytes to 6,448,495 (42 smaller, 4 larger by 3 at most); the 27 2,166,525 to 2,165,304 (26 smaller, 1 larger by 4); komla-jpeg's 36 test images 2,192,326 to 2,190,748 (each smaller); the 478 files of the round-trip sets 136,613,651 to 136,595,417 (295 smaller, 16 larger: a Motion JPEG clip by 69, a frame without DHT 33, the rest 28 at most), the 425 129,855,157 to 129,839,161 (253 smaller, 12 larger; a high-quality photograph of the set 1,442 smaller), the 67 lossless images of 3 components the same, the 78 other lossless files 38,243,032 to 38,242,938 (their JPEG previews), the 4 Motion JPEG clips 2,487,984 to 2,487,330. Not taken: a lossless residual's coder error 3/2 of version 44's (`LL_ES`: twice the blend's, its class's at the level and the residuals around's, over 4), and widened, besides by the faster fit's distance from the blend, by the slower's from the faster. Over the 29 lossless files (4,970,298 bytes in version 44): the error times 7/8, 9/8, 10/8, 12/8, 14/8 or 2: 1,297 larger, 776, 1,188, 1,315, 1,007 and 701 smaller; the coder's scale alone (`psn` 12 or 15 rather than 10) 913 and 850 smaller, with 12/8 (`psn` 8 or 12) 1,207 and 1,129; the first exponent from 2^-6 or 2^-8 of the error (`LL_START` 6 or 8 rather than 7) 1,133 larger, 135 smaller; the mantissa's bits under the full model 3 or 1 (`LL_FULL`, 2) 11 smaller, 1,071 larger; the two fits' distance times 1/4, 1/2, 1 or 2: 107, 249, 495 and 491 smaller; times 1 with 12/8: 1,612 (4,968,686); but over all 145 lossless files (51,983,120 bytes) 7,670 larger, 12/8 alone 6,018 and the distance alone 2,675, and the error 7/8 or 9/8 of version 44's (no distance) 1,813 and 498 (the 29 picked it; the 145 do not). Over the 52, against 6,450,733: an interior value's coder error widened by its neighbours' mean magnitude (`wavg`) times 1 or 4, 1,065 and 6,121 larger, by `|pls|` times 1/8, 1/4, 3/8 or 1: 18 and 83 smaller, 20 and 656 larger. Against version 45 (the 52 6,448,495; komla-jpeg's 36 2,190,748; the 27 2,165,304): the value coder's four probabilities mixed by a learnt mixer (per slot, at four rates) in place of their fixed average, 9,221 to 57,629 larger, per slot and pin bucket 8,095, half with the average 3,743; the 7x7 count's expected nonzero count (`npr`) from a fit's prediction of 4/8, 5/8, 6/8 or 7/8 of a step rather than 1: 2,189, 2,401, 1,959 and 1,236 smaller, of 12/8 1,811 larger, the count expected from each fit's error (its Laplacian's mass) 182 to 949 larger, the sum (`spr`) rounded 128 smaller; with 5/8, an edge's count (`npred`) from a blend's prediction of 3/8 to 2 steps rather than 4/8: 26 to 429 smaller up to 12/8 (7/8 427, 1 429), 2 621 larger; 5/8 with 1, 2,830 smaller, but komla-jpeg's 36 725 larger and the 27 209 (the gain in four large high-quality images; the counts' context buckets were tuned to the old counts; nor by size: the 425's 28 photographs over 1 MB 39,038,582 bytes to 39,036,081, 12 smaller, 14 larger by 491 at most), and with the whole start learnt again for it, against the start learnt again alone (6,448,447; 2,190,754; 2,165,258), 2,954 smaller, 511 and 113 larger. Instructions (callgrind), A10 (842 KB): compressing 11,957,540,923 to 11,957,363,238, decompressing 11,608,065,918 to 11,607,899,391. |
| A mosaic's centre learnt (after a second trained start) | none | archive version 46. (1) Version 44's centre (the faster stacking fit's prediction, the scale widened by its distance from the blend) cost the Google Pixel's DNG 4,473 bytes (versions 39 to 43: 11,139,554, 11,139,369, 11,139,223, 11,139,191 and 11,139,073 bytes; version 44 11,143,546, version 45 11,143,471) and the 5D Mark III's 3,418; the raw files' samples are a camera's mosaic. In a mosaic (period 2 or 4) the centre now moves a fraction w of the way to the fit (`JModel::ll_cw`): per kept frame (0, 1) and class, the sums of the blend's error (`8 r - p8`) times the fit's distance from the blend and of that distance squared, forgetting 2^-9 at each sample, w their ratio in 1/4096s, 0 to 1.5 (both sums start at 2^16: the whole way); the scale is widened by w times the distance; other images as in version 45. Over the four raw files (the 5D Mark III's DNG, the 350D's CR2, the 20D's, the Pixel's DNG; 44,793,512 bytes in version 45), in every lossless image: the centre 3/4 or 1/2 of the way -1,255, +275, -91, -1,414 and -1,491, +637, -146, -2,332; the scale widened by half the distance -1,738, -95, -71, +644; the blend's centre in an image's first two rows -24, +4, 0, +158; w by least squares, forgetting 2^-7, the scale widened by the whole distance, by w times it, or w at most 1: -2,379, +1,382, -25, -3,167; -5,166, +1,894, -27, -4,829; -2,461, +1,324, -92, -3,294; but over the 145 lossless files (51,983,026 bytes) 3,402, 2,353 and 2,744 larger (two DICOM files of 16-bit colour ultrasound, by w times it, 3,954 and 2,770: they gain from the whole way), half the way 4,626; w learnt from its error's sign (steps of 1/1024, 1/256 or 1/64: an L1 fit) 15,729 to 18,167 larger. In a mosaic alone, over the 8 mosaic files among these (46,162,205 bytes): forgetting 2^-5, 2^-7, 2^-9 (taken) and 2^-11, 5,744, 7,845, 8,485 and 7,591 smaller; the scale widened by the whole distance, 4,593; w recomputed at every 4th or 16th sample of a class, 109 and 666 larger than at each. Results: the 478 files of the round-trip sets 136,595,417 bytes to 136,590,328 (5 smaller: the 5D Mark III's DNG 19,722,763 to 19,717,723, the 20D's CR2 6,260,325 to 6,260,155, two copies of a corpus mosaic 79 each; 12 larger by 49 at most: the corpus's Bayer mosaic 36, mosaics in base64 text 25), the 425 129,839,161 to 129,834,072, the 78 other lossless files 38,242,938 to 38,237,710 (4 smaller, 5 larger), the 67 of 3 components and the JPEG images the same; outside them the Pixel's DNG 11,143,471 to 11,138,322 (5,149 smaller, below version 39's), the 350D's CR2 7,666,953 to 7,668,715 (1,762 larger), its cut 4,973,869 to 4,975,024. (2) Bit-exact: where every mantissa bit is coded by the full model (`FULL`: the JPEG families), the tails at m and m + 1 are in the tail cache when the sign is coded, so the sign's masses at m and -m come from them (`tml`: a tail's mass of value <= -a kept apart) rather than from 8 more `cdf()`s; the lossless family (`FULL` 2) compiles as before (the same for it, from the cache where there, cost it 0.4 to 0.7 % more instructions). Instructions (callgrind), A10 (842 KB): compressing 11,957,363,241 to 11,901,498,047, decompressing 11,607,899,396 to 11,561,020,239 (0.47 and 0.40 % fewer); the corpus's Bayer mosaic: compressing 4,370,935,442 to 4,393,022,047, decompressing 4,158,688,005 to 4,187,078,225 (0.51 and 0.68 % more: the mosaic's fraction, a division a sample). Not taken: GCC's build with its profile (from 4 photographs and 2 lossless files outside the timed sets; clang's profile runtime is not installed here): a lossless DICOM file 4.4 % faster compressing, the same decompressing, but a 528 KB photograph 5 % slower than clang's build; sharing `cdf()`'s distance between the two kinds in `tail()` and the sign (the compiler does it already: 4,370,935,429 to 4,371,762,095 instructions). |
| Cut nested images (after a mosaic's centre learnt) | coded as bytes (the APPn segment's) | archive version 47. An Exif thumbnail cut short inside its APP1 segment (the segment as long as what is left of it; the six M8 test images whose baseline thumbnail is cut at two thirds) was coded as the segment's bytes: its candidate's parse ran on past the segment into the outer image's headers and failed (`cut_part2` never set). The compressor now parses each candidate (`nest_find()`, and again before coding it) with its input ending where its segment ends (`plim`, as `damaged()` cuts a parse; `Hole::lim`): an image whole inside its segment parses as before (the 18 test images with whole Exif or JFXX thumbnails: archives of the same size), and one that the segment's end cuts short in or after a scan is a cut image ("Cut images" above) running to that end. ctl(kCtlNest) is then the rest of the segment plus 1 (a whole one's length less 2 is at most that rest), so nothing more is coded for it; its contents are a cut JPEG part's (the blob ends with the cut scan's SOS segment, then that scan's whole MCUs, `ctl(kCtlTailLen)`), and the decompressor decodes it as cut (`Hole::cut`, `cut_part`). Results: the six images 1,122,371 bytes to 1,115,790 (A10's 618,150 to 616,684, its CMYK copy's 348,991 to 348,197, its gray copy's 125,256 to 123,909, two phone photographs' 19,807 to 19,386 and 9,469 to 9,046, the 1,984-byte one's 698 to 568; komla-jpeg 1,146,485: -2.68 % rather than -2.10 %), in 0.67 of komla-jpeg's time compressing and decompressing, as version 46's; a 660 x 550 photograph's Exif thumbnail (100 x 120, baseline, 2,336 bytes) and JFXX one (63 x 75, progressive, 1,429 bytes) cut at every 5th byte, each in a segment that ends there (752 inputs): all round-trip, 6,791,754 bytes to 6,618,035, 523 smaller, none larger (cuts in a thumbnail's headers stay bytes); every 7th cut of that photograph with its thumbnail cut (2,452): 11,933,172 to 11,389,208, none larger; the 478 files of the round-trip sets as in version 46 (136,590,328 bytes: none has a cut thumbnail). Not done: a thumbnail cut short by the file's end inside its segment (the outer image's headers are cut too: bytes), one that runs on past its segment |
| Images of up to 2^24 blocks (after cut nested images) | at most 2^22 blocks (komla-jpeg's `MAX_BLOCKS`) | archive version 48. The parser's planes were capped at 2^22 blocks (`CAP_MAX_BLOCKS`, entropy.inc): an image of more than 179 MP in 4:2:0 or 89 MP in 4:4:4 (a medium-format camera's 100 MP photograph in 4:4:4, a stitched panorama, a scan) was coded as bytes, as komla-jpeg codes it. A DCT image's cap is now 2^24 blocks (a lossless or JPEG-LS image's samples stay at most 2^28, `CAP_MAX_SAMPLES`): a plane's coefficient index is then below 2^30, inside the `int` arithmetic of the model and the writer (the parser's and the model's offsets into a plane are `size_t` already), and memory grows by about 130 bytes a block (128 of them the coefficients; the model keeps a byte a block, the rest for two rows of blocks). An image over the cap is coded as bytes as before. Version 47's decoder refuses such an image's archive ("a header blob that is not a JPEG image pjpg writes": its walk of the headers has the old cap), hence the version; the decoder takes the new cap whatever the archive's version (an older one holds no such image). Results (A10 enlarged; one thread): 192 MP (16000x12000, 4:2:0, quality 85, 4.5 M blocks; 8,018,708 bytes) 2,858,985 bytes, against 6,843,232 as bytes (komla-jpeg 6,583,900), in 28 s and 614 MB compressing and 27 s and 598 MB decompressing; the same made progressive by jpegtran (7,418,011) 2,859,650, arithmetic-coded (5,861,613) 2,858,988; 108 MP in 4:4:4 (12000x9000, quality 90, 5.1 M blocks; 9,382,930) 3,877,366 in 32 s and 780 MB; 660 MP (30000x22000, 4:2:0, 15.5 M blocks; 21,261,454) 6,067,175 in 87 s and 2,010 MB, 93 s and 1,959 MB; 1 GP gray (32000x32000, 16.0 M blocks; 23,052,509) 4,544,372 in 82 s and 2,068 MB; 1.09 GP gray (33000x33000, 17.0 M blocks; 24,270,314) over the cap, as bytes 9,953,645 in 17 s and 212 MB. The 478 files of the round-trip sets as in version 47 (none over 2^22 blocks). Not done: more than 2^24 blocks (a 65535 x 65535 gray image's 2^26: indices past 2^31 in `int`, and 8.6 GB), stripes coded apart (komla-jpeg's: less memory, less context) |
| The size guess past images over the cap (after images of up to 2^24 blocks) | their scans' data left out of the guess | compressor only. The byte model's tables are sized by a guess of the bytes it will code (`PjCoro::bm_guess()`: the input less its images' scans' data, `pj_image_end()`), so an input that is one image takes small tables; an image the parser will not take was left out as if it would be recoded (a 1.09 GP gray image over the 2^24-block cap, 24,270,314 bytes: 9,953,645 as bytes in tables for under 2^18 bytes, komla-jpeg 8,771,008). `pj_image_end()` now counts no scan data of an image whose frame is over the cap (`pj_sof_over()`: its blocks as `cap_geometry()` counts them, a lossless image's samples), as of a hierarchical or lossless arithmetic-coded one: that image 8,893,165 bytes. The 478 files of the round-trip sets: the same archives |
| The other set's tables on 2 MB pages once taken (after the size guess past images over the cap) | every value table of an image of 2^17 blocks or more at once | no format change. On 2 MB pages a table costs a whole page for each 2 MB that the coder reaches anywhere; the other set's (`ah`, `eh`: 51.5 and 31.4 MB), hashed, are reached all over by the luma plane's trial alone, though it makes only 5.0 and 8.2 MB of their 4 KB pages (a 12.6 MP 4:2:0 image at quality 90; a 48 MP one 2.6 and 6.5 MB): where the trial keeps `ac`, `ed` and `dc`, the image's peak held 84 MB it barely used. Now `Model::vhuge()` puts only `ac`, `ed`, `dc` and `ls` on 2 MB pages, and the other set's table of a family goes on them once a plane takes it (`vtake()`: the trial's choice, an earlier plane's choice in force, a sequence's frame learning both), its pages made so far collapsed into 2 MB ones (`tc_huge_now()`, `MADV_COLLAPSE`, Linux 6.1 on; an older kernel leaves them 4 KB ones). Results (compressing, decompressing): the 12.6 MP image 162 and 158 MB to 91 and 87 (komla-jpeg -3 136 and 145), the 48 MP one 271 and 264 to 196 and 189 (300 and 355), a 20 MP photograph at quality 99 that takes the other set 205 and 198 MB the same, and its time the same (the least of five: 7.42 and 7.59 s, 7.27 and 7.59 s); the archives the same (the 478 files of the round-trip sets: each archive the same, each decompressed; the corpus's 33 files' peaks 1,340 to 1,268 MB summed, the rest the same within 1 MB; ASan on three images that take 2 MB pages, the Windows build (wine) over 7 files: the same archives). Tried: no 2 MB pages (78 and 183 MB for the two, 13 MB less, but the 20 MP photograph 8 % slower, 8.19 s instead of 7.58 compressing: its tables reached densely); the 2 MB pages saved 1 % of the 12.6 MP image's time and none of the 48 MP one's |
| A wider motion search (after the other set's tables on 2 MB pages once taken) | the 4x4 means within 32 pixels | compressor only (the motion is coded as before, to 1023 pixels either way). `j_motion()` searched the 4x4 means within 8 (32 pixels), then the pixels within 3 of the best: a larger motion (a burst's step at a camera's size, a stereo pair's, a fast pan) took a wrong one, and the image no context (crops of a 1152x864 photograph, 896x700 at quality 90, one after another: the second after the first 93 % of its bytes alone at 40 pixels, 99.6 % at 100). Now it searches the 16x16 means too (every c16-th of them, at most 2^16) within 16 (256 pixels), then the 4x4 means within 6 of that best, and takes the better of that and the 4x4 means' own best on to the pixels. `tmp_pick()`'s test of the DCs takes only the blocks that the kept part moved covers (8 pixels and one more inside its edges), where it took all: a motion of 200 pixels left a 896-wide image's 22 % past the kept part's edge, with nothing to predict them, and the test refused the context the moved blocks' bits chose (115,389 against 507,633). Results (the second crop's bytes after the first, alone about 100,000; before, now): moved (40, 2) 96,706, 37,310; (64, 0) 96,505, 24,808; (100, 20) 102,167, 50,378; (150, 5) 97,962, 52,740; (200, 30) 100,745, 59,988; (250, 60) 100,840, 66,364; (4, 0) 27,957 both. A pan of 40 pixels and 3 down a frame, six frames of 1280x720 (from a 3840x2160 photograph, quality 85): 888,323 to 538,237 bytes (alone 918,628); two 3000x1800 crops 120 and 10 pixels apart (quality 92): 2,055,304 to 1,561,522 (alone 2,055,979). The 478 files of the round-trip sets: each archive the same (no motion past 32 pixels there), each decompressed; the new archives decompressed by the previous build; `./mk.sh check` over 35 files, the pan and the pair among them; ASan on three, 40 damaged copies of a moved pair compressed: none wrong. Time: the pan the same (3.9 s), the pair 4.82 to 5.02 s compressing, 4.80 to 4.92 decompressing (the context's work) |
| Exposure changes in the image before as context (after a wider motion search) | the kept part's DCs as they are | compressor only. `tmp_pick()` took the kept part as context if its luma DCs (moved, if the motion was taken) were nearer this part's than this part's are to their left neighbours' (below 0.7 of that, on average): a brighter or darker image (an exposure bracket, a fade, auto exposure) offsets and scales every DC, and the test refused a context the model gains on (crops of 896x700 at quality 90, the second 10 % brighter: 141,090 bytes after the first, 142,438 alone; forced, 73,388), the fits taking the kept blocks learning the change (each coefficient's weight). Now the DCs' differences are the lesser of theirs as they are and from a line fitted to them (`tmp_dev()`: c = g v + o, least squares, g 1/2 to 2), and the context is taken too if the AC coefficients' differences from the kept part's take fewer bits than this part's own (below 0.95 of them; their sizes', as the motion's test), which an image of the scene shows where clipping bends the DCs off the line (+1 EV in linear light: AC 0.88 of them, DC 0.88 of the neighbours'; unrelated images and a TIFF's tiles 1.01 of them or more). Results (the second crop's bytes after the first, before, now; 896x700 crops of a 1152x864 photograph, the second ImageMagick's): in place, multiplied by 1.1 141,090, 73,388; 8 % added 132,357, 51,737; gamma 1.2 132,909, 54,081; by 0.85 128,116, 39,432; 5 % taken off 130,853, 12,258; moved 64 pixels, the same five 137,747, 81,232; 129,683, 62,651; 130,193, 64,811; 125,620, 71,055; 129,446, 34,243; the sixteen pairs (with them those of levels or saturation changed and of none, which took the context before) 1,616,699 to 843,573. Brackets in linear light: -1, 0, +1 EV 377,013 to 269,678 (alone 378,841; the fit alone, 298,556), +1, 0, -1 377,880 to 271,814, 0, -1, +1 376,985 to 274,251, -2 to +2 EV 577,412 to 380,083 (alone 580,659; the fit alone 431,237). The 478 files of the round-trip sets: each archive the same, each decompressed; the burst, the pan, the pair and the TIFFs the same. ASan on three, 40 damaged copies of the -1, 0, +1 bracket compressed: none wrong; `./mk.sh check` over 36 files (the corpus, two brackets and a moved brighter pair). Time: the -2 to +2 bracket 1.78 to 2.43 s compressing (the context's work), the pair and the burst the same. Not taken: the DCs' threshold raised (to 1.0: two tiled TIFFs 44 and 53 bytes larger, the +1 EV image the same as with the AC test; to 1.3: four TIFFs 189 to 460 larger); the AC test's differences from the kept part times a gain (the least bits of seven, 1/2 to 3): the same archives. Where neither test takes it the context can still gain: +2 EV after 0 EV 98,655 bytes, forced 88,150 (the AC best at a gain of 1/2, 1.22 of this part's own bits) |
| The image before of other quantization, and through a tone curve, as context (after exposure changes in the image before as context) | the kept part context only with this part's quantization tables, its coefficients as they are | archive version 49. The kept part was context (`tmp_open()`) only if its planes had this part's sizes, sampling and quantization tables: the same scene saved again at another quality (frames re-encoded at alternating quality, a photograph edited and saved again) took none of it. Now with other tables it is context through its pixels (`j_row_pixels()` by its own tables), moved as before and requantized by this part's (`j_moved_row()`; at no motion too). And its pixels can go through a tone curve, each component's (`kCtlTone`, then each component's 17 knots' offsets from the identity, each from the one before, `kCtlToneV`: piecewise linear, knots 16 levels apart, offsets in half levels up to 256 either way): an exposure change bends the pixels (gamma, clipping) away from the model's linear fits of the kept coefficients. The compressor fits the luma's curve (`tn_fit()`: every 2nd pixel of every 2nd row where both are, least squares, each pixel weighing on the knots either side of it by its distance, the slopes pulled to 1 by about 4 pixels' weight; 400 Gauss-Seidel sweeps from the identity) as the kept part is and at the motion (an exposure change misleads the motion search: 180 x 283 pixels for a pair 2 EV apart, the curve fitted there taking the context away: 102,408 bytes against 34,908), takes the nearer per pixel, and takes it if it brings the pixels 1/10 nearer; then searches the motion again on the pixels through it and fits each chroma plane at that motion. Not where the image is darker than the kept part (its DCs' sum) and its AC coefficients differ from the kept ones scaled by the DCs' gain (`tmp_dev()`) by under 16/15 the bits they differ from those through the curve, requantized, by: the model's fits scale them finely, the requantizing rounds (0 to -2 EV: 34,908 bytes without the curve, 37,484 with it; -1 to -2 EV 35,777, 38,599). Results (the second image's bytes after the first; before, now): 896x700 crops at quality 90 then 95, in place 194,642, 90,699, moved 64 pixels 191,121, 110,300; six 1280x720 frames of a pan at quality 80, 85 and 90 in turn 928,061, 593,073 (all at 85: 541,663 and 1 byte more). At 85 and below ImageMagick writes 4:2:0 after the 4:4:4 at 90: planes of other sizes, the scaled context (version 9's, no motion): the same. The 20 ordered pairs of the crop at -2, -1, 0, +1 and +2 EV (linear light) 1,720,923 to 1,519,399, e.g. 0 to +2 EV 98,655 to 67,205 (alone 98,966), -2 to +2 98,774 to 74,311, +1 to -2 102,815 to 80,590; brackets -1, 0, +1 EV 269,678 to 251,106 (alone 378,841), -1, 0, +2 279,695 to 244,407, 0, -1, +1 274,251 to 257,456, 0, -2, +2 274,332 to 249,971, -2 to +2 380,083 to 343,669 (alone 580,659), +1, 0, -1 271,814 to 270,942, +2, 0, -2 the same; the sixteen edited pairs (the row before's) 843,573 to 807,279 (one 99 bytes larger); a stereo pair's views, the right one brighter, 158,699 to 143,674 (a curve of +20 levels at the motion); the burst, the pan, the pair and the TIFFs 1 or 2 bytes larger (the flag); the 33 sequences in all 11,976,609 to 11,792,993. The 478 files of the round-trip sets: each decompressed, and its version 48 archive decompressed by this build; seven archives 2 bytes smaller to 2 larger (5 in all: the flag). Time (one core, the least of seven): the -2 to +2 bracket 2.46 to 2.65 s compressing (0.1 s of it the second motion search, which takes 576 bytes off), 2.26 to 2.33 s decompressing; the pan at three qualities 2.11 to 3.65 and 2.15 to 3.34 s (the context's work); the pair and the burst the same within the noise (5.10 and 5.11 s, 8.00 and 8.20 compressing). Not taken: the curve wherever its fit passes (the 20 pairs 1,530,350); the darker test by the DCs' gain below 1 (1,521,662: the +2 to 0 EV pair's highlights, clipped, bend its gain above 1); fitted at the motion alone (above) |
| The image before moved tile by tile (after the image before of other quantization, and through a tone curve) | the kept part moved as a whole (one motion, `kCtlMvX`, `kCtlMvY`) | archive version 50. A scene whose parts move apart (a camera following a bus, a talking head, a pan with trees passing near, a zoom) took the kept part moved one way: where its parts moved otherwise, a poor context or none. Now the kept part can move tile by tile (`kCtlLmv`; `kCtlLmvT` the tiles' size, 8 << z luma pixels): each tile's motion in quarter luma pixels, in rows, coded against the median of its left, above and above-right neighbours' (the part's motion the first's) by a coder of its own (`lm_bit()`: two counters, fast and slow, by context): whether it is the one predicted (by the neighbours' spread and the left's and the above's flags), and if not each difference: whether 0 (not y's if x's is), its sign, its size's bits in unary (2^e <= |d|), the bits below its top. The decoder makes each row's moved blocks a run of tiles of one motion at a time (`lm_row()`; a run at (0, 0) the kept blocks, where they are this part's tables and no curve), from the kept part's pixel rows kept as many as its tiles' motions reach (`mvn`, at most the plane's). The compressor (`lm_search()`, the luma's pixels) takes in each tile the least sum of absolute differences (between pixels bilinear) plus a penalty for a motion not the one predicted (16 per pixel of the tile, and 8 per bit of each difference, in 1/128 pixels), among the motion taken, the one found, none, the one predicted and the neighbours', then the best within 24 pixels in 4x4 means, then within 2 pixels, 1, a half and a quarter; then of that, the one predicted and that's 8 neighbours a quarter pixel away, the one whose blocks' differences from the tile's take the fewest bits (what the model sees). It takes the field if those blocks' differences take under 19/20 the bits of the motion taken's, and either the part takes the kept one as context without it or the field's AC differences take under 4/5 their bits (a field fitted to unrelated pixels matches their DCs by chance: GDAL's strips of 16 rows took it, 812,362 bytes to 840,376; their ratio 0.94 to 1.58, the clips' 0.51 to 0.66); tiles of 16 pixels, 32 or 64 in an image of more than 4096 of them (a burst of three 3008x2000 photographs took a field of 16 pixels, 1,122,988 bytes to 1,137,994: each motion costs bits). Results (v49, now): seventeen clips of Xiph's derf footage made motion JPEG by ffmpeg (`-q:v 3`, 4:2:0 unless said; CIF at 30 frames, 720p at 12) 11,956,448 to 10,448,022 (-12.6 %): akiyo 102,238 to 94,757, bus 669,898 to 513,682, coastguard 459,605 to 437,911, container 230,135 to 216,957, foreman 349,603 to 297,500 (4:2:2 369,338 to 314,517, `-q:v 8` 142,090 to 121,226), hall monitor 269,096 to 267,733, mobile 826,706 to 678,840 (4:2:2 878,031 to 721,240, `-q:v 8` 425,774 to 346,579), news 170,384 to 158,826, tempete 600,360 to 541,710; ducks take off 1,866,539 to 1,806,552, in to tree 1,422,359 to 1,201,609, old town cross 1,347,865 to 1,175,257, park joy 1,826,427 to 1,553,126; a 160x120 patch moving over a still photograph (30 frames of 640x480) 194,212 to 153,660 (the patch still: 41,468, the same); ffmpeg's test source (30 frames of 640x480 4:2:2) 281,112 to 264,112. The 33 sequences 11,792,993 to 11,780,947 (edited pairs 210,612 to 201,471 and 166,950 to 165,619, the stereo pair at 64 pixels 128,346 to 126,768, the rest within 3 bytes). The 478 files of the round-trip sets 136,590,333 bytes to 136,577,279 (ffmpeg's test source at another quality 281,075 to 264,076; a synthetic pan 819,444 to 820,531, a colour DICOM series 2,764,160 to 2,766,765, a stream's motion JPEG frames 14,547 to 14,802: fields whose motions cost more than their estimate; five others within 4 bytes). Bit-exact on the way, for every version: `j_fdct()` sums each row's and column's pixels x and 7 - x first (the basis even or odd in x, exactly: half the products), and `j_moved_row()` divides by the quantizer by a reciprocal (`j_qrecip()`, exact for the dividends below 2^21, the rest divided); park joy 8.88 to 8.30 s compressing, 6.97 to 6.58 decompressing. Times (best of three on one core, the machine within about 10 %; v49, now; compressing, decompressing): foreman 1.60 and 1.49 s to 2.00 and 1.39, bus 2.12 and 1.94 to 2.22 and 1.78, park joy 6.40 and 6.29 (best of five) to 8.11 and 7.05 (the search 2.5 G cycles, its coefficients' choice 1.8 G of them; the moved rows a run of tiles at a time), the burst (no field taken: the search) 7.86 and 7.26 to 8.85 and 7.63; five 896x700 frames of an exposure bracket and two 3000x1800 photographs moved within 5 %. Not taken: tiles of 8 pixels (-5.7 to -7.4 % over the clips with the generic `ctl()` coder: the field's cost), 32 (-11.6 % against -12.6 % with the coder; better by 0.1 to 0.4 % on three of the 720p clips, park joy 1.3 % worse), 64 (-9.2 %); the field through `ctl()` (fields from the fourth on share its contexts but the last value's: foreman's 6,862 bytes, 5,910 with `lm_bit()`; the clips -12.0 % then); through `ctl()` penalties of 2, 8, 32, 64, 128 per pixel alone (-11.5, -11.6, -12.0, -11.8, -11.2 %), through `lm_bit()` 32 alone -12.1 %, 16 and 16 per bit -12.2 %, 32 and 8 -12.2 %, against 16 and 8 (-12.3 %); the pixel test alone (-12.3 %, the coefficients' choice -12.6 %); a penalty in that choice (4 and 2 per bit: -12.58 %, 8 and 4: -12.0 %), a wider one (a half pixel: -12.53 %), again around its best (-12.58 %); a field only where the context is taken without it (park joy 1,553,125 to 1,786,708: a pan whose global motion fails the test) |
| The image before through an exposure change and a motion together (after the image before moved tile by tile) | the motion searched on the pixels as they are, and through a curve fitted there | compressor only. A matrix of 1,034 sequences on version 49 (pairs of images in 24 forms, 8- and 12-bit, baseline, progressive, arithmetic-coded, grey, CMYK, with 33 relations between the two: qualities, tables, exposures, gammas, crops, cuts, damage; and longer sequences), each round-tripped by the release build and by ASan and UBSan's, found no failure, the two builds' archives the same; it found the context left off where the second image is the first brighter or darker and moved (the search's least sum then at the least overlap it allows, where the brighter parts meet, and the curve fitted there nearer per pixel over a quarter of the pixels), and taken on a flat image's tie (`st` and `ss` both 0: the motion's and three curves' cost for nothing). Now `tmp_pick()` fits the curve at the motion of the kept pixels scaled and shifted to this part's mean and spread too (`tn_motion()`: every 2nd pixel of every 2nd row, an integer square root), the nearest per pixel taken; once the motion is searched again through the curve, the curve is fitted again at it from the kept pixels if through it they are nearer there than in place (`tn_err()`); and DCs the kept part gives exactly where the left neighbours do too take it no longer. The field's test (version 50) counts its motions too: a sixteenth per tile of the motion predicted, else a half and a quarter per bit of each difference. `lm_search()`'s choice stops a candidate's sum once past the best's and `j_moved_row()` reads a block whose 11 columns are in the plane without clamping (the same choices and blocks): three frames of foreman 1,683 M instructions to 1,669 M. Results (v50, now): 800x600 crops at quality 90 (the first 87,989 bytes alone), the second after the first: moved 37 pixels at twice the light 51,545 to 49,820 (76,810 alone), moved (8, 3) at twice 48,641 to 46,594, moved 8 at half, quality 75, 13,685 to 12,135, moved (12, 5) 30 levels brighter 47,931 to 46,464, seven others (moved alone, brighter alone, gammas) as they were; eight frames panning 5 pixels a frame through -2 to +1.5 EV at quality 80, 85, 90 284,841 to 283,396; black then white 81 to 75, two greys 95 to 74; version 50's losses: a synthetic pan 820,531 to 819,445, the colour DICOM series 2,766,765 to 2,764,804, the motion JPEG frames 14,802 to 14,548; akiyo 94,757 to 94,866, the seventeen clips 10,448,022 to 10,448,132; the 33 sequences, the different-quality set and the rest of the 478 files as they were. Not taken: the field's motions weighed 2, 3 or 4 times (the edited pairs' fields lost, 1,332 and 1,578 bytes; akiyo, hall monitor and news 161 to 532 more), 16 times (the clips +0.8 %); a tile of the motion predicted free (akiyo, hall monitor and news about as at 4); the coefficients' choice among the 3, 2 or 1 of the least pixel sums (the clips and the five streams above 3,317 and 1,646 bytes smaller at 3 and 2, 3,980 larger at 1; three frames of foreman 3.8 % fewer instructions at 3): an edited pair's field lost (9,140 bytes more, the other's 1,332) |
| An image cut short where another begins (after the image before through an exposure change and a motion together) | the image raw | compressor only (the archive's cut part, as at damage). A parse stopping at a second SOI before the first image's EOI left the first raw (the matrix's quality 75 image cut half way then another: its 12,482 bytes 10,862 raw, 5,394 cut at the file's end). Now `try_jpeg()` verifies it again cut at that SOI (`plim`, as at damage: `kPartJpegCut`, its whole MCUs regenerated, the bytes after them kept as they are), the next image starting there. Results (v50, now; 512x384 crops): at quality 75 cut half way, then another at 50, 19,762 to 16,467 (6,914 and 9,704 alone); after the first at quality 90 42,385 to 34,001; progressive at 85 cut at two thirds, then the other, 28,356 to 23,100 (13,558 and 9,704 alone); the 478 files as they were. Checks (with the row above): the 478 files round-trip; ASan and UBSan round-trip the three cut ones, four of the pairs, the flat pair and three frames of foreman; under ASan the archive of the first cut one damaged at every 17th byte (2,910 archives) all rejected, 40 damaged copies of it compressed none wrong; `./mk.sh check` over 38 (the corpus and five of these): the same |
| Bit-exact speed-ups found by a separate session (after an image cut short where another begins) | as before | the same archives, faster. A session of its own (Claude, given the tree, the corpus and the sequence set) profiled, tried and measured each change against the others left in (ablation: the time without it over the time with it, best of 5 and paired medians, the machine's own noise about +-1 %); eight kept: (1) `jv_fam::bit()` writes the mixers' four inputs `x[16..23]` with one 256-bit store (the four scalar stores re-read at once as one vector could not be forwarded: every decision stalled), A10 2 % each way, big_420 decompressing 4 %; (2) `tc_fam::mix_code()` the same with one 128-bit store, 1 to 2 %; (3) `j_idct16()`: when every `|coef*q|` < 2^15 the inverse DCT in 32-bit lanes (`_mm256_madd_epi16`, row sums within 30 bits, the second pass on their 16-bit halves), the same integers (4 M random blocks against the 64-bit code, 0 differ), the other blocks as before, big_420 compressing 6 %; (4) `jols` keeps a sample's inputs as a row (5 or 6 vector stores, not 44 `vpextrw`) and `merge()` transposes the 16 rows at once (an 8x8 unpack network), the same sums, 1 to 4 %; (5) divisions by the quantizer by a reciprocal: `floor(a / (q*2^k))` = `floor(floor(a / 2^k) / q)`, and `a / q` = `mulhi(2^64 / q + 1, a)`, exact for a, q < 2^32 (Lemire, Kaser and Kurz), otherwise a division as before (`j_divm()`, `j_div()`, `j_ls8m()`; `JPlane::qm[64]`): the 49 expected-nonzero predictions of a block, the least-squares predictions' quantizing, the two in `j_edge_pred()`, and the moved rows of the image before (version 50); (6) the progressive re-encoder: `w_bitlen()` by `clz`, `w_pure()` testing a block with four 16-bit compares and a band mask set a scan (`w_band`), big_444_prog 2 to 3 %; (7) `j_motion()` in 32 bits, the full-resolution search 8 pixels a step (`madd`), E5 compressing 3 to 4 %; (8) the compressor builds an interior coefficient's next context one value ahead (`actx()`, from the block's state after this value, which it knows) and prefetches its 16 counter rows, recomputing if the state differs (`val == sv`); decompressing does not guess (the next value 0 right 24 to 41 % of the time: 2 to 6 % slower). Tried and dropped: the same guess for the edge values (decompressing 3 to 4 % slower), huge pages from 2^14 or 2^15 blocks (up to 4.5 % faster, E5 87 to 139 MB). Times (one core, the two builds taking turns, the least of 5; before, now): A10 compressing 1.40 s to 1.27, decompressing 1.43 to 1.36; big_420 2.71 to 2.50, 2.73 to 2.54; big_444_prog 4.78 to 4.45, 4.64 to 4.29; E5 3.00 to 2.43, 2.31 to 2.21; foreman 1.91 to 1.61, 1.39 to 1.28; park joy 9.15 to 7.26, 7.19 to 6.29. Checks: the 478 files give the same archives (136,573,978 bytes) and decompress; 146 more (the corpus, the sequence set, the quality set, the clips, the cut images, the exposure pairs) the same archives; GCC's build and the no-FP build the same over 72; ASan and UBSan round-trip 28; `./mk.sh check` over 38 the same |
| A damaged image after one like it (after bit-exact speed-ups found by a separate session) | the image before not taken as context, or taken through a wrong tone curve | compressor only. The format matrix's damaged images (section 16's matrix: one byte of `b`'s scan 40 % in XORed with 0x5A) after the image before them: garbage decoded before the damage was found, and after it, where no restart marker stops it, every DC shifted by the wrong DC difference (94 levels in the case below), mislead `tmp_pick()`: the tone fit takes a curve for them that spoils the AC coefficients' match, and the tests then turn the context off. Now blocks whose pixels go past the range by more than half of it (under -1/2 or over 3/2 of it: garbage, `tp_bad()`) and blocks no scan reached for the gaps (`gap_dead()`) are left out of the fits, the motion's and the curve's tests and the context's tests; and a curve is not taken where the blocks' differences, at its motion and through it, take at least the bits they take without it at the motion found without it (`tn_bits()` of each coefficient's difference, requantized pixels; the kept blocks as they are at (0, 0) of the same quantization). Results (kodim05, 512x384 crops, `a` at quality 90 and `b` of the same scene, five forms by four relations; `b` after `a` less `a` alone): baseline `b` at 75 40,679 to 31,685 (`b` alone 41,171, undamaged after `a` 9,689), at 90 8,381 to 6,744 (5,149); arithmetic-coded `b` at half the light 66,556 to 53,990 (alone 66,821), at 90 54,089 to 53,830; restart markers every row, at 90, 6,674 to 6,602; the other 15 the same. What remains is mostly the garbage, which costs about what it costs alone (an arithmetic-coded image decodes garbage to its end; a progressive one's AC scans from the damage on). The 478 files, the sequence set, the clips and the exposure pairs give the same archives (8 of the pairs take a curve, which the new test keeps). Checks: the 478 files round-trip; ASan and UBSan round-trip six of the damaged pairs, three exposure pairs and a cut one; the no-FP build the same on those ten; under ASan the archive of the baseline one at 75 damaged at every 53rd byte (5,457 archives) all rejected, 40 damaged copies of it compressed none wrong; `./mk.sh check` over 38 (the corpus and five of these): the same; compressing the exposure pairs within 2 % of the time |
| Choice fuzzing (after a damaged image after one like it) | a part the compressor could not code, given a global motion past 2047 quarter pixels | compressor only, a check. A test build (`PJ_CFZ=seed`, not kept) replaces `tmp_pick()`'s choices by random valid ones: the context on (7 in 8), the global motion (0, within 4, 80 or 512, anywhere in -4096 to 4095, or an end), the tone curve's 17 knots' offsets (five styles within 512), version 50's field (tiles of 8 to 64, vectors in four styles within 2047); under ASan and UBSan each archive is decompressed and compared. Over 24 files (ten corpus images doubled: CMYK, grey, progressive grey, an odd size, 4:2:2, 4:4:4 progressive, restart markers, at every row and progressive, 4:4:4 at 95 with optimized tables, quality 30; the five damaged pairs, an exposure pair, a cut pair, a three-image file, and five 12-bit pairs made by a numpy SOF1 encoder: the same, twice the light, that moved by (8, 4) pixels at quality 75, grey at half the light, 4:2:0 moved) and 32 seeds, 797 round trips (199 with the context, a curve and a field together, 110 of them 12-bit) decoded exactly, with no sanitizer report. The compressor failed in 9 others: the first tile's vector is predicted by the global motion, up to 4096 away, while a tile's is within 2047, so their difference could reach 4096, past the 4095 its coding takes. `lm_search()` now takes only vectors within 4095 of the prediction, and tries the prediction clamped to 2047 where it is past it. This compressor's global motion stays within 1,135 quarter pixels (`j_motion()`: 256 pixels by the 16x16 means, 24 more by the 4x4 ones, then 3 and 3/4), so no archive changes: the 146 files of the same-archive set (corpus, sequence set, quality set, clips, cut images, exposure pairs) give the same archives; `./mk.sh check` over 38: the same |
| Small files' headers (after choice fuzzing) | the byte model's start: the match model primed with libjpeg's headers (`prime()`), its counters and the byte family's mixers unprimed | not taken. 30 images by Pillow (crops of a Kodak image, 32x32 to 256x256, qualities 50, 75 and 90, 4:4:4 with optimized tables and 4:2:0 with the standard ones): their headers take 22 to 41 bytes each, with the archive's 11 a third of a 32x32 image's (122 to 609 bytes). Of a 4:2:0 one's 22: `FF D8 FF E0`, unmatched, 32 bits; the JFIF segment, matched from its fourth byte, about 30 more, as the match model's counter of each length (`mc[]`, its hits) starts at 1/2 and the byte family's mixers weigh every input alike (it has no trained start, `jp_bin`); the frame's components after its size, 28 bits. Starting the counters at what they end at on any file (hits 0.8 at length 1, 0.94 to 0.96 at 4 to 7, 0.98 to 0.99 at 8 and over): the 30 images 73 bytes smaller (2.4 each), the corpus 64. A warm model is the ceiling: the 32x32 image's headers take 10 bytes after another image, 22 alone, so at most about 12 bytes an archive (4 % of the 32x32 image's, 1 % of a 1 KB one's, 0.1 % of a 10 KB one's) |
| The DC's boundary medians, chroma from the luma unscaled (after small files' headers) | the DC blended from six predictions; chroma's contexts from the luma's prediction scaled by the blocks around's fit (`pc8`) | archive version 51 (`ji.j51`, `JPlane::l51`; an image of 512 blocks or more, `kL51Min`: below, the corpus's images of 72 to 160 blocks came out 1 to 3 bytes larger). (1) The DC: each of the up to 16 boundary pixels' estimate of it (twice the difference across the boundary, plain and of the values each side extrapolates), their two medians a seventh and an eighth prediction in the blend (`dc_err8`, errors of their own) and two more inputs of the DC fit (`dls` of 16 inputs, the six new ones primed 0: their trained means measured no smaller), and `spread` the plain estimates' interquartile range (sorted by a bitonic network, `j_sortn()`, AVX2 and plain the same). (2) A chroma DC fit's inputs also the co-located luma DC's differences from the blocks above's and to the left's, and the second chroma's the first chroma's DC differences. (3) Chroma contexts from the luma's coefficients at the chroma's resolution unscaled (`j_l32()`: `lc` in 1/32 of the chroma's step): ac `xpx`, ed `xpbl`, ne `act` (an edge's sum), nz `lact` (the 49's sum) and, for the first chroma, `lnz` (how many are a step or more); the second chroma's ac `xpr` the first chroma's coefficient as it is and its nz `lnz` the first chroma's count. Against version 50, in bytes (train / val / kjt / qset): (1) -1,928 / -797 / -1,597 / -903; with (2) -2,419 / -901 / -2,776 / -3,472; with the second chroma's (3) -2,795 / -1,107 / -2,708 / -4,103; with ac `xpx` -4,256 / -1,258 / -2,914 / -4,673; with ed `xpbl` -5,832 / -1,412 / -4,159 / -6,706; with `lnz` -5,976 / -1,484 / -4,292 / -6,874; with ne `act` -6,786 / -1,715 / -6,440 / -9,863; with nz `lact` -6,906 / -1,822 / -6,838 / -11,174 (-0.319, -0.291, -0.312, -0.206 %); the corpus -3,840 (big_gray +199, +0.031 %, the rest the same or smaller). Instructions decompressing (callgrind): A10 11,387,649,828 to 11,528,301,192 (+1.24 %), big_420 26,399,245,684 to 26,824,762,671 (+1.61 %); peak memory the same. Not taken (train, against the kept set unless said): a second final mixer by m0 and m1 (-598; val+kjt -780) for 3.2 % more instructions; an APM after the final probability by a hashed context (-798, val+kjt -217); the first and final mixers' rows split by a further context (+-0.01 %); a mixer selected by the counters' novelty (+0.01 %); more parametric inputs (+0.006 to +0.047 %); counters capped after a surprise (+0.001 to +0.012 %); a bias correction of the interior centre (+0.07 to +0.10 %); per-image parameter presets (an oracle of four: -0.025 %); the edges' predictions' median in their blend (+0.03 %); the luma edges' free context slot as the extrapolated continuity's distance from the blend (-155, but a table's rows tenfold: 2.5 MB more on big_420). Measured by a remote session; checked here: the same sizes over the four sets and the corpus, held-out (val, kjt, qset) 8,237,982 to 8,218,148 (-0.241 %); the 478 files of the round-trip sets 136,573,978 to 136,464,990 (-0.080 %); decompressing big_444_prog 47,318,863,764 to 48,521,802,311 instructions (+2.54 %), its peak memory the same (111 MB) |
| Scans' restart intervals not their DRI's (after the DC's boundary medians) | a scan's restart interval its DRI's: a scan whose restart markers come at another one damaged from where the first is missing (the image cut there, the rest raw) | archive version 52 (`ji.j52`, `kCtlRix`, `kCtlRixV`). Found by a remote session's survey of encoders: mozjpeg 4.1.5's progressive files with `-restart N` (in MCU rows) declare one DRI, the first scan's interval (N rows of its MCUs), and give each later scan N rows of its own MCUs with no DRI before it (libjpeg-turbo writes one; its decoder and mozjpeg's own warn of extraneous bytes and decode the image wrong, 24.3 dB from the source for a 300x200 one): in a 4:2:0 image the luma's AC scans have half the markers the DRI says, and everything from the first such scan's first missing marker on was raw (of a 300x200 image's 11,825 bytes 4,798, of a 451x300 one's 21,661 bytes 13,266). The capture (`rix_cands()`, `rix_check()`): for a Huffman scan with a DRI, the intervals the DRI makes taken as rows of the frame's MCUs or of a component's blocks, times the scan's MCUs in a row (65535 at most); before the scan's first restart, at the end of such an interval shorter than the DRI's, a restart marker after only pad bits with no end-of-band run going on takes it; at the DRI's end, no marker (the data goes on) takes the shortest longer one, and a marker after an end-of-band run going on the one that run ends at (no conforming encoder runs past a marker). The archive: at an image's first scan with restart markers one decision whether any scan's interval is not its DRI's, and if so each such scan's (0: the DRI's); the writer writes the scan by it. The two mozjpeg files: 6,860 to 5,326 and 16,599 to 13,202 bytes, all recoded; the corpus's libjpeg-turbo progressive file with a restart every MCU row (`a10_rstrows_prog`, DRIs of 72 and 144 before the scans) with its later DRIs taken out 164,268 to 126,250 (the file as it is: 126,251), with one DRI of 144 (the interleaved DC scan's 72 shorter) 168,055 to 126,249; 33 cut copies of the three: the 27 that had raw bytes from a missing marker on recoded to the cut (the first of those two cut at 113,962 bytes: 108,459 to 81,739), 3 cut in the 451x300 one's first scans raw as before, 3 recoded before too (one 4,240 to 4,038). The 968 other test files with restart markers (cut, damaged and arithmetic-coded ones among them): the same raw bytes, 47 bytes more in all (the decision) |
| JPEG images inside ASCII85 text (after scans' restart intervals not their DRI's) | text: base64 and hex (version 13) | archive version 53 (`PjCoro::tx_scan85()`, `tx_encode()`'s enc 5, `pj_a85_at()`). ReportLab (5.0.1 here) writes a JPEG picture as `/Filter [ /ASCII85Decode /DCTDecode ]`, its digits in one line with 'z' for four zero bytes, then "~>"; cairo's PostScript (`pdftocairo -ps`, `-eps`) in lines of 72, each indented by a space; Python's `base64.a85encode(adobe=True, wrapcol=N)` puts "<~" at the first line's start, so that line holds N - 2 digits. The text's form gains enc 5, its line ends LF, CR LF or CR only ('\\', '&', '#' and ';' are ASCII85 digits, so a string's or XML's escaped line ends cannot be told from them), its pad bit meaning 'z', and the column its first line starts at (bits 48 on; the decompressor refuses one for another encoding, or one not less than the lines' length). The compressor looks for "s4I" and two digits that are FF D8 FF (the '4' found by `memchr`, before the first base64 or hex start); a text that has both 'z' and four zero bytes in digits is not taken; a group that is none (a 'z' inside one, a value of 2^32 or more) or a last digit alone ends the text, and a last group of fewer digits that ASCII85 does not write again (the text cut short) is left raw with what follows. The image must start at a group's start, as every producer above writes it (one 4 bytes into its text stays raw). The segment walk (`pj_text_at()`, `pj_text_end()`) knows ASCII85's start and alphabet too. Measured: a ReportLab PDF with two photographs (842,468 and 165,608 bytes) 1,262,487 bytes, 1,011,700 in version 52, 736,990 now (the photographs themselves 735,804); pdftocairo's PostScript of it 1,300,006: 1,015,685, 737,334; its EPS of the second page 215,684: 168,040, 122,775. Over 6 images (one of them cut short) in 13 forms each (one line; lines of 64, 72 with CR LF, 79 with CR, 75 with 'z' and without; Python's "<~" first line; an indent of 4; cut at three places; two texts in a file; one 4 bytes in), all round-trip, each but the last recoded (the cut ones up to the cut, but where it falls in the headers of a 1,120-byte image). Not done: images in separate texts do not take each other as context (base64's do not either): one photograph twice in two texts takes 236,857 bytes, where version 52's match model found the copy (187,790), as two base64 texts take 236,848 against 124,483 for the two JPEGs as bytes. |
| JPEG images inside a C array's hex bytes (after those inside ASCII85 text) | text: base64, hex, ASCII85 | archive version 54 (`PjCoro::tx_scanc()`, `tx_encode()`'s enc 6, `pj_carr_at()`). Programs hold pictures as arrays of bytes: `xxd -i` writes "0xff, 0xd8, ...", 12 to a line after two spaces, no comma after the last; other converters write upper case, other counts to a line, a comma after the last. The form's enc 6: L and c0 in bytes (c0 in bits 48 to 55: where the image starts inside an array, its first line holds fewer), and in bits 56 to 59 the digits' case, a space after a comma within a line, before a line's end, a comma after the last byte; line ends LF, CR LF or CR. The compressor looks for "0xff" (its 'x' by `memchr`, "0x" lower case only), then two bytes D8 FF after separators (a comma, a space or not, a line's end and an indent or not); it reads tokens and separators as far as they go, takes the form from the first lines (the second line's count of bytes the lines', the first's the start), writes the bytes again, and keeps the text up to where the two part (the most bytes whose text comes before that); a byte of the other case, a token with more letters or digits after it ("0xffU"), anything but a separator ends it. Unlike base64's, ASCII85's and hex's, a C array's image need not start the array: each byte is its own token. Measured, on 4 images (165,608 to 1,120 bytes) in 8 forms each (`xxd -i`; upper case 16 to a line with a comma after the last; no spaces, 20 to a line after a tab; 8 to a line with a space before CR LF; one line; the image 3 bytes into an array; cut at half; lines of 12, then of 10): all round-trip and each is recoded, the one cut in its headers but; `xxd -i` of the 165,608-byte one 1,021,311 bytes, 167,535 in version 53, 121,886 now; where the lines' length changes the text ends there and the rest stays raw (166,743 against 167,837). |
| Blocks of base64 of any bytes (after JPEG images inside a C array's hex bytes) | text: base64 (version 13) | compressor only (no change in the archive's format: a text part's bytes were always parts of any kind, raw ones too; `pj_b64_at()`, `PjCoro::tx_find()`'s block search, `tx_try()`, `pj_o0()`). An emailed PDF, a JSON API's file, a PEM bundle hold base64 whose bytes do not start with a JPEG image, so it stayed text. The compressor now also looks for a block: 64 or more characters of base64's alphabet or its URL's after one that is none of them (nor '\\'), found by looking at every 64th byte, its alphabet the URL's if '-' or '_' comes before '+' or '/' in its first 4096 bytes. It reads the block as `tx_scan()` reads base64 text (lines of one length); every FF D8 FF in its bytes is a candidate, the first `try_jpeg()` takes starts the images, the bytes before it raw after the text part's header. A block with no image is taken whole, as raw bytes, if it holds 128 bytes or more and their order-0 code, and 16 bytes for the part, take no more than 1/64 over its text's (its alphabet's characters, order 0, `pj_lg()` an integer log2 within 0.01): hex digits, DNA, identifiers that look like base64 stay text. A run of one line too short for 128 bytes is not read. A block not taken is passed over (the texts of images inside it still looked for), and the look-ahead for FF D8 FF and for an image's text is kept, in the file's offsets, from one try to the next: a file of 70-character tokens, each a block not taken, costs 1.2 % more instructions (before that, 3.4 times the time). The segment walk knows a block's start too. Measured: an email with a PDF of two photographs attached (the PDF 1,010,178 bytes, 632,720 as itself) in MIME base64, 1,382,436 bytes: 1,001,236 before, 632,786 now; in a JSON string 632,751; after "file=" 632,730; in lines of 64 632,757; as unpadded base64url in JSON (as Gmail's API writes it) 632,761 (996,576); cut in half 365,358 (499,923); the email twice 657,369 (1,003,519). Without images: English text (this file) in MIME base64, 491,631 bytes, 116,675 to 86,615; random bytes 302,467 to 300,661; zlib's 370,474 to 365,035; base64url of the README 20,952 to 15,252 (the README itself 15,295); ca-certificates' bundle (182,023) 101,060 to 92,272, certifi's 112,540 to 102,246; Go's trace viewer page (2,618,942, fonts and pictures in data URIs) 444,200 to 442,688; two icons with base64 PNG 1,351 to 1,278 and 4,278 to 4,253; an HTML page's 334-byte icon stays text (50,595 either way), as do lines of 64 hex digits and FASTA lines of 70. Taking blocks of 48 bytes or more, or with no 16 bytes for the part, lost on the base64 alphabet written out ("ABC...+/") and long identifiers (23 to 47 bytes each). Checks: the 478 files round-trip, all archives version 54's but two smaller (an email cut short, 104,042 to 103,196, and irregular base64, 19,096 to 18,374); the 110 ASCII85 and C array files' archives version 54's; ASan and UBSan round-trip 24 base64 files (blocks with an image 300 bytes in, in lines of 76, 64 and one, in both alphabets; the files above), whose archives the no-FP build gives too; 120 damaged copies of 6 of them round-trip; of 2,070 damaged archives (STEP=3, of 769 and 1,291 bytes) 2,067 are rejected and 3 harmless; `mk.sh check` over the 40 files gives the same archives. |
| Next image's frame looked for inside base64 text (after blocks of base64 of any bytes) | the look-ahead for the next image (version 8) in raw bytes only | compressor only (no change in the archive's format: the model's kept image never was reset at a text part's bounds; `PjCoro::next_form()`, `nf_text()`, `pj_b64_dec()`, `pj_frame_at()`). Whether the model keeps an image's blocks for the next (`next_form()`: within 1 MB after it, the next image with its frame, 1, or of its shape, 2) was decided by looking for FF D8 FF in the bytes after it, so an image in base64 text was found only by an image in the same text: two photographs attached to an email, each in its own text, were coded each without the other. Now the look-ahead also reads base64 text that starts between the image and the next FF (where `tx_find()` would find one: "/9j/" in either alphabet or JSON's escaped form, or a block of 64 characters or more): it decodes up to 1 MB of it (either alphabet, line ends, spaces and tabs, JSON's "\/", "\n" and "\r" passed over) and takes the frame of the first image in it, a text without one passed over. Inside a text, the look-ahead goes on past the text's decoded bytes in the bytes after the text. And an image whose next one has only its shape (2) is not kept where the image kept before (`kp_f`) has the next one's frame and this one has not: the email with the PDF of two photographs attached twice would otherwise keep the PDF's second photograph for the copy's first, 1,143,854 bytes rather than 657,369. Measured, with the corpus's A10 (842,468 bytes, 613,986 alone): twice in MIME base64 (2,276,158 bytes) 1,194,386 before, 623,088 now; twice in JSON strings, "/" escaped, 1,194,381 to 623,086; raw, then in base64 1,194,364 to 623,068; in base64, then raw 1,194,371 to 623,073; four of its versions (quality 90 4:2:0, progressive 4:2:0, quality 75 4:2:2, the first again) in MIME base64 (1,027,812 bytes) 546,322 to 325,738; a PDF in base64, then A10 640,090 either way. A 64x48 image raw, in base64, then another raw: 1,125 to 1,153 (the first no longer kept, as for raw images one after another: its next has its frame, and keeping for that needs 256 blocks; keeping such a small image's pixels (2) for an image of its frame gained on copies (130 bytes on a 96x96 pair) but lost 6 to 91 bytes on four TIFFs of strips and was not taken). Instructions: A10 alone and twice raw the same; twice in base64 2.4 % more (the second copy with the first as context). Checks: the 478 files round-trip, their archives the same as before; the 110 ASCII85 and C array files' too; ASan and UBSan round-trip 42 files (images in texts, small images one after another, blocks without images), the no-FP build gives the release's archives; 60 damaged copies of three (`test/damage.py input`, N=20) round-trip; under ASan, the archives of three (1,583, 1,153 and 815 bytes) damaged at every third byte: 3,564 archives, 3,559 rejected, 5 harmless; `./mk.sh check` over the 40: the same. |
| The 7x7 count told the distribution its values' chances imply (after next image's frame looked for inside base64 text) | the count's tree under its contexts (the fits' expected nonzeros `npr` and `spr`, the neighbours' counts) | not taken (`COMPARE.md`'s first hypothesis). Each interior coefficient's chance of being nonzero learnt from each block's values (by luma or chroma, its band u + v and the `q_mb()` bucket of its fit's prediction), the count's distribution were the 49 values nonzero independently (exact, in 2^30 fixed point), and at each node of the count's tree the P(0) it implies as the mixers' outside input (`prpa`, as the byte model gives its match model's): over the 46 training and validation photographs 2,782,855 bytes to 2,782,501 (-0.013 %); the distribution's mean as `npr` as well 2,782,745, in place of the input 2,783,023. The distribution alone would code retina_m4's counts in 9,690 bytes, the family codes them in 7,999: a block's values are not independent (a block is busy or not), and the fits' expected count, a context already, carries most of what the chances know. |
| APM refinements as the final mixer's inputs (after the 7x7 count told the distribution its values' chances imply) | the value families' final mixer of the four mixers and a bias; three APMs after it, averaged with fixed weights | not taken (`COMPARE.md`'s third hypothesis, after paq8px, whose APMs' outputs enter its outer mixer). Two more APMs on the first mixer's output (rows `ar0` and `ar1`, as the first two APMs'), their outputs stretched as two of the final mixer's three unused inputs, their weights starting at 0 (the trained start's too): over the 46 training and validation photographs 2,782,855 bytes to 2,783,375 (+0.019 %). |
| Next image's frame looked for inside hex, ASCII85 and C array text (after APM refinements as the final mixer's inputs) | the look-ahead for the next image read base64 text only | compressor only (no change in the archive's format; `PjCoro::nf_text()`, `pj_hex_dec()`, `pj_a85_dec()`, `pj_carr_dec()`). `next_form()`'s look-ahead now also reads the texts `tx_find()` recodes in hex (from "ffd8ff" or "FFD8FF"), ASCII85 (`pj_a85_at()`: "s4I" and two digits more) and a C array's hex bytes (`pj_carr_at()`), each decoded as leniently as base64 (up to 1 MB; line ends, spaces and tabs passed over; hex by digit pairs; ASCII85 by groups of five, 'z' four zero bytes, a last group of k digits k - 1 bytes; a C array by its "0x" bytes and their commas), and hex is tested before base64's block, its digits being base64's too. So the case version 53's row left (one photograph twice, each in its own ASCII85 text: 236,857 bytes) takes 124,515 (the two JPEGs as bytes 124,483); its progressive copy twice 176,001 to 92,561, with restart markers 244,624 to 129,214; the ReportLab PDF of the corpus's A10 and a smaller copy of it (1,262,487 bytes) 736,990 to 632,696 (the two JPEGs one after the other 631,695), cairo's PostScript of it 737,334 to 633,039. A 4:2:2 photograph (103,339 alone) twice in ASCII85 201,769 to 105,917, in hex 201,711 to 105,860, in C arrays 201,742 to 105,891, raw then in ASCII85 201,731 to 105,878 (in ASCII85 then raw 105,879 before too: inside a text the look-ahead already went on in the bytes after it), in ASCII85, hex, a C array and base64 one after another 205,267 to 107,950; a 136x136 image twice in ASCII85, hex and C arrays 4,208, 4,182 and 4,211 to 3,384, 3,358 and 3,387. Instructions: A10 alone and twice raw the same; the 4:2:2 photograph twice in ASCII85 10.0 % more, in hex 9.8 % (the second copy with the first as context). Checks: the 478 files round-trip, their archives the same as before; of the 131 ASCII85, hex and C array files 126 the same, the five with two images (above) smaller, all round-trip; ASan and UBSan round-trip 19 files (images twice in each text form, in texts and raw, four forms one after another, the PDFs), the no-FP build gives the release's archives; 60 damaged copies of the three 136x136 pairs (`test/damage.py input`, N=20) round-trip; their archives (3,384, 3,358 and 3,387 bytes) damaged at every third byte: 10,140 archives, 10,136 rejected, 4 harmless, and under ASan the ASCII85 pair's 3,387, 3,386 rejected, 1 harmless; `./mk.sh check` over the 40: the same. |
| Kept image turned or cut to the next one's frame (after next image's frame looked for inside hex, ASCII85 and C array text) | the image kept is the next one's context where that has its frame (version 8), its pixels where that is of its shape (version 9) | archive version 55 (`JModel::tmp_open()`, `kt_fits()`, `kt_apply()`, `kc_apply()`, `kt_pick()`, `kp_pixels()`; `PjCoro::next_form()`, `frame_tr()`, `frame_in()`). jpegtran turns and cuts an image without decoding it: -rotate 90, 180 and 270, -flip, -transpose and -transverse move its blocks and negate their coefficients of odd frequency across a mirror (transposing each block where they transpose), -crop and -trim cut it at iMCU bounds, -progressive and -optimize code its blocks again as they are. An album or a mail with a photograph and such a copy paid for both in full: the copy's frame was not the photograph's (a progressive image's baseline copy, its marker alone other, took the photograph's pixels as context, kind 5). `next_form()` now gives 1 where the next image's frame differs from this one's in its marker alone (both DCT), 3 where it is this one's transposed (the size's sides and each component's sampling factors exchanged), 4 where it is smaller, of this one's components and their sampling as they are or transposed; for 3 and 4 the image is kept as it is (kind 4) unless a nested image takes it reduced, and not where the image kept before has the next one's frame (version 9's rule, now for 3 and 4 too): a portrait photograph between two landscape ones leaves the first kept for the second. A part with a kept image codes, where some of the eight transforms t (bit 0 transposed, then bit 1 mirrored left to right, then bit 2 top to bottom, as jpegtran composes them: -flip horizontal 2, vertical 4, -rotate 180 6, -transpose 1, -rotate 90 3, 270 5, -transverse 7) give the kept planes the part's sampling, its blocks to an iMCU and its size or larger, which (`kCtlKtr`), and the kept blocks are turned so (`kt_apply()`, in place: of each plane the blocks of whole iMCUs mirrored, those of a partial iMCU at the right or bottom edge left where they are, as jpegtran leaves them, its -trim cutting them off; the quantization tables transposed with the blocks). If the kept planes are then larger, whether the part is a crop of them (`kCtlKcrop`), and if it is, its place across and down in iMCUs (`kCtlKoX`, `kCtlKoY`, each at most the least room of the planes; `kc_apply()` cuts the kept planes to it); if it is not, but of the kept image's shape, the kept blocks become the pixels a preview takes (version 9's context, not reduced). Then version 8's context as before, its motion, tone curve and tiles. The compressor (`kt_pick()`) compares the luma DCs times their step, the kept ones and the part's: of the transforms, the one whose differences' sum is least (none unless another halves its sum), and where the kept planes are larger, the place whose 16 sample blocks (at the eighths 1, 3, 5 and 7 of the part's sides) agree within a step each and whose sum, given up past the best's, is least, if it is under half a step a block; none found, no crop. The compressor's least size for the context fell from 256 luma blocks to 64 too (`tmp_pick()`; an image is kept for the next of its frame from 64): a 141x93 image (216 blocks) and its copy take 2,931 bytes instead of 3,336, its progressive copy 2,961 instead of 2,982 (3,367 at 256), an image of 112 blocks with its nested one of its frame 1,129 instead of 1,201; a TIFF's 19 tiles of 64 blocks, each declining, 8 bytes more. Measured (version 54, now): the corpus's A10 (613,986 alone, 623,055 twice) and its copy rotated 90 degrees 1,228,466 bytes to 624,433, 270 degrees 1,228,119 to 624,055, 180 degrees 1,224,526 to 624,712, flipped across 1,223,858 to 623,078 and down 1,222,785 to 628,256, transposed 1,227,998 to 624,498, transversed 1,228,056 to 624,164; a 640x480 crop of it 802,322 to 620,099, 1000x700 1,021,656 to 621,450, rotated 90 degrees and cut to 600x800 959,584 to 624,280. A 1000x750 photograph (4:2:0) and its seven transforms: 197,824 to 199,408 bytes each, now 101,959 to 103,308 (rotated 90 degrees with -trim 197,038 to 103,145, flipped with -trim 196,898 to 101,960, a 333x222 crop 106,563 to 100,908, a 500x600 crop of it rotated 151,559 to 102,764); in 4:2:2 228,256 to 230,029, now 117,410 to 118,689; grey 166,231 to 167,841, now 85,793 to 86,976; progressive 197,815 to 199,395, now 101,943 to 103,289; it and its progressive copy 103,406 to 102,030, a progressive one and its baseline copy 103,432 to 101,981; a 141x93 one (4:2:0) and its copy rotated 90 degrees 3,690 to 3,206, a 136x136 one (4:2:2) 6,054 to 4,817, flipped down 5,786 to 4,704; two 1000x750 crops of A10, 8 and 4 pixels apart, with a portrait one of another photograph between them 293,543 to 227,924. A photograph resized after it is version 9's as before: A10 at 75 % 637,989, at 90 % 647,453 to 647,454 (the bit for no crop). Not done: a grey copy turned (jpegtran -grayscale -rotate 90; a grey copy as it is takes the luma's pixels as context, kind 5: A10 and it 619,311 bytes, turned 925,769). |
| Speed of the context test (after kept image turned or cut to the next one's frame) | `tmp_pick()` summed each candidate motion's differences to the end and searched the tiles' motion (version 50) for every part with a kept image | compressor only (the same archives). Version 55's burst (two 1000x750 crops of A10 with a portrait one of another photograph between them) took 43 % more instructions to compress than version 54's, 2.92 G of them in `tmp_pick()`: `lm_search()` 1.55 G, `j_motion()` 0.79 G, `tn_motion()` 0.33 G, `tn_fit()` 0.15 G. `j_motion()`'s sum of differences (`mad`) now stops after the row where it reaches the best candidate's (as they are compared: the sum times 4096 over the count of the pixels it takes, which the rows to come cannot lower), and at whole pixels (the 16x16 and 4x4 means' searches) it sums the differences without the interpolation's weights: `j_motion()` on the burst 793 M to 387 M. And `lm_search()` is not run where the part takes no context without it and its AC coefficients' differences from the kept ones at the global motion take over twice the bits of the coefficients themselves (another scene; the portrait in the burst 2.43 times). Where tile motion won such a part, following a subject in bus and park_joy, the ratio was 1.17 and 1.32: skipped from 1.1 those two lost 7,394 and 27,554 bytes. Compress instructions (before, now): the burst 9,876 M to 8,469 M (-14.2 %), the 1000x750 photograph and its copy rotated 90 degrees 5,080 M to 4,820 M (-5.1 %), cut to 333x222 2,554 M to 2,533 M, foreman 16,800 M to 16,091 M (-4.2 %), bus 20,729 M to 20,116 M (-3.0 %), A10 twice 16,487 M to 16,341 M (-0.9 %), A10 alone the same. Checks: the 478 files round-trip, their archives the same; the 19 clips' archives the same, all round-trip; ASan and UBSan's build and the no-FP build give the release's archives of 80 files (version 55's pairs and the text forms) and round-trip them; `./mk.sh check` over the 40: the same. |
| Speed of the tiles' motion search (after speed of the context test) | `j_fdct()` in 64-bit arithmetic; `lm_search()` summed a vector tried before for the tile again, and clamped every 4x4 mean's place | compressor only but for `j_fdct()`, whose coefficients are the same (the same archives). Foreman's compression spent 17.5 % of its instructions in `lm_search()`: the pixel sums 885 M, the blocks' cost 1,399 M (`j_fdct()` 533 M of it, at 1,378 instructions a block), the 4x4 means' search 180 M. `j_fdct()`, where every pixel is within 16 bits, now works in 32-bit lanes (`j_fdct16()`, AVX2, as the inverse's `j_idct16()`): a row's sums over its 8 pixels by `_mm256_madd_epi16` (under 8 2^15 4017 < 2^30), split into 16 high bits and 16 low for the columns' sums, whose rounding (s + 2^28) >> 29 is (Sh + (Sl + 2^28) >> 16) >> 13 exactly; against the 64-bit code on 3.5 million random blocks (±32768 and 32767 alternating among them) and 0.5 million past 16 bits (left to it) the same coefficients; 465 instructions a block. It serves the decompressor too: the motion context's blocks (version 8) and the chroma's luma at its resolution (version 51). In `lm_search()`, a vector tried before for the tile is not tried again (12 % of the pixel sums on foreman: the one predicted, the global motion, the neighbours' often the same), nor in the blocks' cost (the one predicted among the 8 around the best); a row's pixel sum is in 32 bits (at most 64 pixels' differences under 2^20; 8 lanes); the sizes of the blocks' coefficients' differences (under 2^16) are four steps of a binary search without a branch (vector lanes; the same as before for all 131,071 differences); and the means' search reads a window of them copied once per tile (the tile's at most 16 x 16, the kept ones' 28 x 28), past the edges the edges', without a clamp in its loop. Instructions (before, now; compress, then decompress): foreman 16,091 M to 15,148 M (-5.9 %), 11,433 M to 11,354 M (-0.7 %); bus 20,116 M to 19,082 M (-5.1 %), 14,954 M to 14,872 M; the burst 8,469 M to 8,207 M (-3.1 %), 6,684 M to 6,652 M; A10 twice 16,341 M to 16,177 M (-1.0 %), 14,350 M to 14,312 M; the 1000x750 photograph and its copy rotated 4,820 M to 4,795 M, 4,387 M to 4,377 M; A10 alone 12,119 M to 12,091 M (-0.2 %), 11,528 M to 11,501 M (-0.2 %). Checks: the 478 files round-trip, their archives the same, and version 55's decode the same; the 19 clips' archives the same, all round-trip; ASan and UBSan's build and the no-FP build (the 64-bit `j_fdct()`) give the release's archives of 80 files and round-trip them; `./mk.sh check` over the 40: the same. |
| Gray copy turned or cut (after speed of the tiles' motion search) | a gray image after one of more components took that one's luma pixels as context where it had its shape (version 9's, kind 5), none where it was turned or of another shape | archive version 56 (`JModel::kp_luma()`, `tmp_open()`; `PjCoro::gray_in()`, `next_form()`). jpegtran's -grayscale keeps a YCbCr image's luma blocks as they are, and its quantization table, and turns and cuts them as it turns and cuts any image, in a gray image's iMCUs of one block. A gray copy turned or of another shape paid in full: the corpus's A10 (613,986 bytes alone) and its gray copy rotated 90 degrees 925,769 bytes, a 600x400 crop of it 680,199. `next_form()` now gives 5 where the next image is gray (a DCT frame of this one's precision), of this one's luma size or smaller, as it is or transposed, and this one has more components, the first of them of their largest sampling (a luma not subsampled, as -grayscale requires). Such an image is kept as it is (kind 4), and so is one whose gray copy has its shape and is not half its size (2, kind 5 before: its pixels). A gray part after a kept part of more components (kind 4) takes the luma alone (`kp_luma()`: the other planes freed; iMCUs of one block, the whole ones the luma's real size over 8), and then goes on as version 55's: a transform, a crop and its place, or the pixels a preview takes, then version 8's context. Measured (version 55, now): A10 and its gray copy 619,311 to 619,185 bytes, rotated 90 degrees 925,769 to 620,154, 270 degrees 925,608 to 619,892, flipped across 922,688 to 619,188, transposed 925,469 to 620,163, a 600x400 crop 680,199 to 617,474, rotated and cut to 400x600 709,089 to 618,948. A 1000x750 photograph (4:2:0; 99,311 alone, its gray copy rotated 84,493 alone) and its gray copy 102,039 to 101,513, under the seven transforms 182,127 to 183,605 each, now 101,488 to 102,638, a 333x222 crop 105,234 to 100,470, rotated and cut to 500x600 142,778 to 102,358; in 4:2:2 197,366 to 198,849, now 116,709 to 117,864; progressive 182,104 to 183,586, now 101,467 to 102,615. Five of the corpus's A10 images (1001x677 4:2:0, 4:2:2, 4:4:4 progressive, 4:2:0 at q90 and with restart markers), each with its gray copies under the eight transforms, with -trim and without, and two crops: 90 pairs, 21,722,151 bytes to 14,040,166, none larger. At 1001x677 a copy rotated 180 degrees costs 2 KB more than one as it is: its partial blocks at the right and bottom stay in place, not mirrored. Small ones (141x93 4:2:0, 136x136 4:2:2) rotated 3,462 to 3,036 and 5,454 to 4,593; the 136x136 one's copy as it is 4,176 to 4,177 and a crop 3,462 to 3,464. Not done: a gray image of the colour one's shape, half its size or smaller, is still taken as its preview (kind 5, reduced), so a crop of that size gains nothing (a 300x200 crop of a 1001x677 image); and a colour image after a gray one would need the luma alone as context, without the chroma. |
| A photograph's sizes one after another (after gray copy turned or cut) | the image kept for the next one alone, reduced as far as that one allows (version 9), each image kept in place of the one before; an image kept as it is (kind 4) no context for a part no transform fitted | archive version 57 (`JModel::tmp_open()`; `PjCoro::kept_better()`, `ks_ahead()`, `shape_ahead()`). A web site's uploads hold a photograph with the sizes made of it, in name order: WordPress's photo-1024x768.jpg, photo-150x150.jpg (a square crop), photo-1536x1152.jpg, photo-2048x1536.jpg, photo-300x225.jpg, photo-768x576.jpg, photo-scaled.jpg (2560 wide), photo.jpg. Each image took the one before it as context where it had its shape (version 9). So the 768x576 was enlarged from the 300x225 and the 2560 from the 768x576, and the 2048 was kept reduced 4 times for the 300x225 after it. The 1024x768 was kept as it is for the square after it (a smaller image of its sampling, version 55's 4), which left the 1536 without a context. Now the compressor: does not keep an image for the next one of its shape where the image kept before is of its shape too and the better context for it (`kept_better()`: of the two, reduced as they would be kept, the smallest of the next one's size or larger, else the larger; the newer where they are as large, as a camera's photograph and its thumbnail after it); reduces an image it keeps only as far as the images of its shape after the next one allow (`ks_ahead()`: the first 16 within 1 MB, up to the first larger, for which it is not reduced, or the first of its size, where it stops: kept whole for it, a 4096x3072 photograph, its thumbnail, another and that one's thumbnail took 33 MB more to compress and to decompress, for 2.4 KB less); and keeps an image whose next is none of its forms for one after that of its shape (`shape_ahead()`, the first 16 within 1 MB: its pixels, kind 5). Version 57: a part after an image kept as it is (kind 4) that no transform takes to its sampling and size or larger, but of its shape (smaller, or of other sampling), takes its pixels as version 9's (`kp_pixels()`, `scaled_open()`). Measured (version 56, now): big_420's (4096x3072) WordPress sizes as above 1,390,274 bytes to 1,174,943 (each alone 1,724,153; largest first 1,123,838); big_444_prog's (4:4:4 progressive) 1,737,252 to 1,427,958; big_420 turned to a portrait 1,491,484 to 1,224,643; at 1600x1200 (no 2048 or 2560) 550,285 to 374,499; A10's (1152x864: 1024x768, 150x150, 300x225, 768x576) 794,147 to 711,665, and A10's set followed by the 1600x1200 one's 1,279,518 to 1,020,619; a 400x300 one with 200x150, the square and 300x225 59,681 to 55,384 (the square first, as before: 55,394), followed by 200x150 and 300x225 54,576 to 45,769. The 4096x3072 photograph, its 800x600 thumbnail, another (a crop of it enlarged) and its thumbnail: 1,733,444 bytes as before. Not done: the square (a crop, then reduced) takes no context (a crop's place and scale would be coded: 5,228 bytes of big_420's set). |
| A thumbnail cut to other sides (after a photograph's sizes one after another) | a part not of the kept part's shape no context (where the kept part is pixels, version 9's: the whole of it resampled to the part); an image kept for a smaller one of its sampling (version 55's crop) or for one ahead of its shape, even a thumbnail cut to other sides, in place of the photograph kept before | archive version 58 (`JModel::ks_open()`, `ks_pick()`, `JScaler::open()`'s rectangle; `PjCoro::crop_of_kept()`). A web site's uploads hold, besides a photograph's sizes, thumbnails cut to other sides: WordPress's 150x150 square, WooCommerce's 100x100 and 300x300, a theme's 1200x675, each the largest rectangle of its shape centred in the photograph, resampled. Now a part not of the kept part's shape takes a rectangle of the kept part's pixels resampled to its size (`ks_open()`: a flag, then the rectangle's x, y, width and height in the kept part's luma's pixels, each as its difference from those of the centred rectangle of the part's shape, the largest; kept blocks made pixels first, `kp_pixels()`; then as version 9's, `scaled_open()`), where the compressor finds it predicts the part (`ks_pick()`: of the centred rectangle, it moved 1/4, 1/2, 1 and 2 of the part's pixels either way along the side it is cut on, it at either end, and the whole kept part, the one whose luma resampled differs from the part's by the fewest bits, then version 9's test of the DCs; none where the rectangle is less than 1/4 of the part's size either way: a thumbnail before the photograph). And the compressor does not keep an image of another shape than the one kept before for a smaller one of its sampling or for one ahead where fewer of the images after it (the first 16 within 1 MB) have its shape than that one's (`crop_of_kept()`: the photograph's shape, most of its sizes'): a 1200x675 crop kept for the square after it, which it does not hold whole, lost the photograph. Measured (version 57, now): a 3000x2000 photograph's ten sizes (100x100, 1024x683, 1200x675, 150x150, 1536x1024, 2048x1365, 300x200, 300x300, 768x512 and the photograph, the crops cut as WordPress cuts them) 897,966 bytes to 804,898; big_420's with WooCommerce's (100x100, 1024x768, 150x150, 1536x1152, 2048x1536, 300x225, 300x300, 600x450, 768x576, 2560x1920 and the photograph) 1,263,580 to 1,189,684; version 57's sets: big_420's 1,174,943 to 1,173,261, big_444_prog's 1,427,958 to 1,425,688, the portrait's 1,224,643 to 1,222,015, the 1600x1200 one's 374,499 to 371,792, A10's 711,665 to 707,014, A10's and the 1600x1200 one's 1,020,619 to 1,011,761, the 400x300 one's with the square after 200x150 55,384 to 52,689; 600x400, 480x360 and 320x240 photographs, each followed by squares, crops and sizes, 108,936 to 103,780, 92,010 to 81,305 and 45,879 to 44,711. Where the square comes first (photo-150x150.jpg before photo-300x225.jpg, a photograph below 1024 wide), it takes nothing: as before. Not done: a part that holds the kept part whole (a thumbnail with black bars above and below, the square before the larger) taking it for a rectangle of itself. |
| A photograph's square thumbnail first (before its sizes, below 1024 wide); another photograph's image kept | a rectangle of version 58's within the kept part; the compressor's choices of versions 57 and 58 taking the image kept before as of the photograph, by its size and shape alone | archive version 59 (`JModel::ks_valid()`, `ks_cover()`, `ks_pick()`'s rectangle around the kept part; `PjCoro::centre_of_next()`, `cur_thumb()`, `scene_diff()`). WordPress names a photograph's sizes photo-WxH.jpg, so its uploads, by name, hold one below 1024 wide as its square thumbnail, then its sizes (photo-150x150.jpg, photo-300x225.jpg, photo-768x576.jpg, photo.jpg): the square the centre of each, version 58's rectangle of it would be past its edges. Now such a rectangle may be: around the kept part or past one of its edges, overlapping it, up to 4 times its size (`ks_valid()`; points past the edges take the edges' pixels, `JScaler`'s spans; version 58's within it as before). The compressor keeps an image (its pixels) for the next where that one is as large or larger in both directions, up to 4 times, and of another shape, and the image kept before is not of the next one's shape, or of another photograph (`centre_of_next()`); `ks_pick()` adds, where the kept part is no larger than the part, the rectangle of the part's shape around it, it the centre; and both its test and version 9's (`scaled_open()`) take the DCs of the blocks the kept part covers whole (`ks_cover()`): over the whole part they took the blocks past the square for its misses. And versions 57 and 58 took the image kept before as of the photograph: photograph after photograph, a site's uploads, one's sizes were not kept for each other where the image kept before, another photograph's, was of their shape, and the next lost its context (an 800x533 gray photograph after a 900x600 one: 31,342 bytes to 55,215). Now an image's thumbnail is made (`cur_thumb()`: its luma's DCs averaged over 16 x 16 cells) and kept with the image kept, and the two compared (`scene_diff()`: their differences over their spread from their means on 8 x 8 points of the centred rectangle of each of the narrower one's shape, or of the wider one's, the less: a crop to a square or to 16:9; measured 0.01 to 0.31 for a photograph's sizes and crops, to 0.26 of one shape, 0.36 to 0.61 for other photographs): the image kept before is the better context (`kept_better()`) only under 0.3 (taking another photograph's for the photograph's costs most there), and of another photograph than a crop of it (`crop_of_kept()`) or the next one's centre (`centre_of_next()`) only over 0.4 (taking the photograph's for another's costs most there). Measured (version 58, now): photographs below 1024 wide, each with its square and its sizes as WordPress makes them, 800x600 (A10's) 182,587 bytes to 180,786, 960x640 (A10 cut, 4:4:4) 205,975 to 204,488, 640x480 (big_420's) 75,363 to 74,098, 900x600 104,904 to 103,756, 600x800 97,935 to 95,671, 720x480 (big_444_prog's) 109,557 to 108,278, 800x533 (big_gray's) 79,395 to 78,384, 960x540 130,262 to 129,775, 500x500 (square: its sizes of its shape) 83,438 the same; version 57's 400x300 and 360x240 ones 52,125 to 50,441 and 38,240 to 37,094 (the 300x225 one alone after the square 22,422 to 20,850), the 400x300 one with the square after 200x150 55,394 to 54,160, version 58's 600x400, 480x360 and 320x240 ones 103,780 to 103,478, 81,305 to 80,968 and 44,711 to 44,455; version 58's other sets (the 3000x2000 photograph's ten sizes, big_420's with WooCommerce's, the photograph's sizes from 1024 wide), the 160x120 and 144x96 ones' and a camera's the same. Eight of those photographs' uploads one after another (1,709,188 bytes) 1,011,746 to 964,112 (985,978 each alone before; with the thumbnails' test alone 1,004,405). Six sets of one scene (A10's, big_420's, big_444_prog's, 8,642,571 bytes) 3,801,677 to 3,802,202: the 480x360 one's 723 smaller, big_444_prog's after it 1,758 larger by the same choices (the model's state after the small images coded otherwise). Not taken: the thumbnails' test on the narrower one's shape alone, at 0.3 for all three choices: the eight 962,360, but the 3000x2000 photograph's sizes 804,898 to 1,031,728 (its 1200x675 crop, 0.31 so, taken for another photograph and kept in place of the photograph); on either shape, at 0.3 for all three: the eight 962,360, the others as now, but that photograph's sizes reach 0.283 (its 300x200 one against its 2048x1365 one), too near where a wrong verdict costs so much. |
| JPEG images inside deflate streams (after a photograph's square thumbnail first) | a ZIP file's deflated entries and a gzip file's stream coded as bytes (the byte model: a deflated photograph costs about what it does, 1 % less) | removed: as bytes, as before. Version 60 as first committed (98f443b) recoded them: where a ZIP entry's local header (method 8, not encrypted) or a gzip header started a deflate stream whose bytes held FF D8 FF and zlib's deflate() wrote the stream again from them at one of its levels and memory levels, the compressor coded the bytes in its place as a text part (kind 6) of encoding 7, the level and the memory level in its form, and the decompressor deflated them again (`dfl.inc`: zlib 1.3's deflate, exact against zlib over 15,984 runs). A ZIP of three photographs (842,468, 1,120 and 1,410,319 bytes) that Python's zipfile wrote took 991,875 bytes instead of 2,228,064, a 14.7 MB ZIP of 15 photographs and a text 5,405,248 instead of 13,589,565; GNU gzip's and Info-ZIP's deflate at level 1 (and at 6 where its blocks end early) wrote other streams, which stayed bytes (a mode for theirs was written, not committed). Recompressing deflate streams is done elsewhere, before an archiver, so pjpg leaves it there: the deflate and inflate code (723 lines) and the stream headers' scans (the segments' cuts, the look-ahead, the byte model's size guess) are gone, and an archive holding such a part (made by that commit from an input with such a stream) is not read: encoding 7 is corrupt |
| A large part after a small one (after JPEG images inside deflate streams) | the fits (version 29's trained start, the sums primed as if seen 2^11 or 2^10 times) made at the archive's first JPEG part, learning on through the parts after | archive version 60 (`JModel::planes_open()`, `jols::reprime()`). The fits' sums carry over from part to part, forgetting 2^-7 or 2^-5 of themselves at each solve (version 43): after a small image they hold its blocks at full weight, and a large image's first blocks move them little. A 256x192 photograph before a 4096x3072 one of another scene (version 9's context none) cost 12,226 bytes more than the large one alone (807,242), 1.5 %, most of it in the values. Now a part of 16 times the blocks of the part before or more starts the fits' sums again from their weights as they are, as the first part's from the table's: what was learnt stays in the weights, the sums weigh as at the start. Measured: that pair 830,020 bytes to 818,452; the large photograph's sizes 16 and 32 times smaller before it (version 9's context none) 828,710 to 818,498 and 819,747 to 811,462; the 478 files of the round-trip sets the same, the web uploads' sets and clips (41) 21,948,467 to 21,947,807 (three smaller, none larger). Not taken: the fits started again from the table at every part (the 478 files 63,031 bytes larger: a TIFF's tiles, each a part, lose what the tiles before taught; g4 and g5 15.6 KB each), the sums from the weights at every part (13,222 larger: g1, g4 and g5 3.2 to 3.9 KB each), the sums shifted right at every part (the pair 828,971, 828,464 and 818,449 at 2, 4 and 8 bits), at 4 times the blocks (the web uploads' sets and clips 579 smaller, one of them 81 larger; the pair the same), at 64 (the pair the same) |
| An image kept for one far wider; the images after the next inside texts (after a large part after a small one) | an image kept for the next where none kept before was the better context (version 57's `kept_better()`, version 59's scene test), for one 16 times as wide or more too; the look-ahead for the images after the next (`shape_ahead()`, `crop_of_kept()`, `ks_ahead()`) in the input's bytes, an image inside a text seen only as the next | compressor only (`PjCoro::frames_ahead()`; the keep rule after `kept_better()`). Version 59's scene test made a tar of three photographs, a (842,468 bytes), b (60x43, of a's shape) and c (4096x3072, another scene), 1,432,723 bytes instead of version 58's 991,863: b replaced a as the image kept, and scaled up 68 times it is no context for c (`scaled_open()`'s test takes none), so c had none. Now an image is not kept for the next where that is more than 16 times as wide (the image kept before stays). And the look-ahead reads the images after the next inside texts too (`frames_ahead()`: in 1 MB, each text's first megabyte decoded, then on in the text being coded), as it read the next one (`next_form()`). Measured: the tar 1,432,723 to 991,863, an email with the three attached (base64, a text each) 1,432,760 to 991,899; the 478 files the same |
| A finer copy kept (after an image kept for one far wider) | an image kept for the next one of its frame, or for a larger one of its shape where the image kept before would be as large (`kept_better()`: this one), in place of the image kept before, a copy of the same photograph of finer detail too | compressor only (`PjCoro::finer_copy_kept()`, `kept_finer()`, `detail()`; the keep rule's first test, `kept_better()`). Copies of one photograph at other qualities after one another (A10 twice, in CMYK, at quality 95 4:4:4, progressive 4:4:4, cut, at quality 90 4:2:0) each replaced the one before as the image kept, so each took the coarser copy before it for its context, and a 4096x3072 enlargement of it after a text took the quality 90 4:2:0 copy (luma quantizers' sum 736) where a 4:4:4 one (592) had been kept (version 60's look-ahead past the text found it; next to each other, version 59's rule did the same). Now the image kept before stays kept where it is of finer detail than this one (as many components or more, its luma's quantizers' sum smaller, its chroma no more subsampled) and either of this one's size and picture, before the next of this one's frame (`kept_diff()` under 50: a video's frames that move are 58 to 219, still ones 0 to 28, its copies 0), or as large as this one would be kept, before a larger one of its shape. Measured: those 4.8 MB (the copies, a text, the enlargement) 2,167,874 bytes to 1,599,046 (version 59: 2,097,168), a 320x240 photograph at qualities 97 (4:4:4), 90 (progressive 4:4:4), 80 and 70 and enlarged to 640x480 at 85 (cjpeg) 55,605 to 39,292, at 97, 70 and 80 33,196 to 28,936, the 15 photographs and the text of the 14.7 MB ZIP (the row two above) one after another 5,931,232 to 5,362,404 (version 59: 5,860,526), in segments; the 478 files, the web uploads' sets and clips (41) and the 107 pairs the same. Not taken: a bound of 300 on the picture for the copies of its size (the same on these, but a video's frames that move are under 300 too: one that varies its quantization would keep a finer frame for frames that have moved on) |
| The size class's flags in one order (after a finer copy kept) | the size class's call (`Model::size_class()`) took the byte model's guess (`bm_guess()`, which may read past the input's first megabyte) and the tests for XMP and for an unknown ICC profile (on the bytes read) as its arguments, evaluated in the order the compiler chose | compressor only (`PjCoro::run()`). GCC's builds evaluated the tests first, on the first megabyte; clang's the guess first, which reads up to 32 MB where those are mostly images, and the tests then on all of it. So where an input holds XMP or an unknown ICC profile only past its first megabyte, the flags that start the match model with metadata's text and with the known ICC profiles (versions 32 and 34) differed, and so did the builds' archives (each decodes the other's: the flags are in the archive). Found on the copies of A10 above, a text after them: clang's archive 592,215 bytes, GCC's 592,269 (the text's bytes 95,514 and 95,569); version 59's builds differed so too (2,097,168 and 2,097,223 with the enlargement). Now the guess is taken first, as clang's builds did: their archives are as they were, and GCC's (the no-FP build, ASan's) are theirs |
| Mixers' rates by row (after the size class's flags in one order) | each of the value families' mixers (the four first, a row by its context, and the final) learning at its family's rate (with the start's boost, falling over the first 4,000 blocks, and the primed start's rise) whatever a row's updates so far | not taken. Each row's updates counted in its last weight, which no input uses (the first mixers' inputs 20 of 24, the final mixer's 5 of 8), its rate the family's plus B K / (K + count), so that a row seen seldom learns faster (lpaq's and paq8px's mixers' rates fall with their updates). Over the 82 tuning photographs (27 training, 19 validation, 36 of komla-jpeg's test set: 4,966,765 bytes): B 128 (the AC values' rate 218, the final mixer's 96) at K 64 +12 bytes, B 256 at K 64 +87, B 128 and the final mixer's 64 at K 256 +212, B 512 at K 16 -1; the rate 3/4 of the family's rising to it and 1/2 more (K 256) -152, at K 1,024 +144, 5/8 rising by 3/4 (K 512) +356; 7/8 of the family's throughout -269 (-0.005 %). The rates are the trained start's (version 45's tuning): a row's first updates start from trained weights, not from 0 |
| ICC grids after one of their shape (after mixers' rates by row) | a 16-bit grid's value predicted from its neighbours before it in the grid by version 28's 19 predictors, the one of the least error sum at the neighbours taken | archive version 61 (`PjCoro::icc_gref()`, `icc_preds()`, `kCtlIccCopy`). A print profile holds a grid for each rendering intent (A2B0, A2B1, A2B2; B2A0, B2A1, B2A2), of one shape; where two differ, they mostly differ smoothly, so the residual a predictor leaves at a point of one is near the one it leaves at that point of the other (version 28 measured the grid before itself as the prediction: 4.7 bits a value, against 1.8). Now at a 16-bit grid's first value, its reference is the last grid before it, of the profile's first 32 16-bit grids, of its inputs, outputs, points along the four fastest axes, value count and kind (its element's first tag's signature but the last byte: an A2B grid takes an A2B one's, a B2A one a B2A one's, not the inverse's), wholly before it. Then a decision, kCtlIccCopy: 1 where the grid is the reference byte for byte (the compressor's, which has the profile whole), its bytes then copied, coded by neither the byte model nor any decision; else each predictor gets a twin, the predictor plus the residual it left at the reference's point, and the least error sum chooses among the 38, the twins' sums weighed 3/2 (a twin taken where it is clearly the better). An 8-bit grid (blended) as before. Measured, version 60; 61: Skia's 61 profiles, each in a 1 KB JPEG, 3,418,909; 3,360,994 bytes (-1.7 %), 11 smaller, one larger (ColorLogic's ISO Coated 620,930; 578,768, Coated FOGRA39 123,962; 118,350, X-Rite's GRACoL7 718,291; 715,627, Japan Color 2001 97,720; 95,734, US Web Coated SWOP 98,657; 96,716, Coated FOGRA27 95,825; 93,893, DisplayCAL's ASUS 81,446; 80,545, PrintOpen's ISO Coated 654,996; 655,579), the 18 other inputs with profiles 3,365,021; 3,359,297 (the CMYK photograph of libjpeg-turbo's test profile 442,767; 440,843, in chunks of 4,001 bytes 443,121; 441,232, in a 1 KB one 98,715; 96,808, Skia's Upper_Left profile in another 1,122; 1,118, the rest the same); the 478 files of the round-trip sets 136,463,109; 136,399,474 (12 smaller and PrintOpen's larger, those; Upper_Right's and a DNG's of as many bytes), the web uploads' sets and clips (41), the 19 clips, the 107 pairs and 23 other files (the copies' sets; tar, ZIP and gzip files) the same; X-Rite's profile's instructions 7 % fewer (its copies pass the byte model by), ColorLogic's 13 % more (twice the predictors). Not taken: the twins without the copy decision (a grid the reference exactly then cost 0.25 bits a value, DisplayCAL's 3.5 KB more: before, the match model copied it at almost nothing; X-Rite's with its A2B2 grid zeroed 361 bytes more), a reference of any kind (a B2A grid taking an A2B one's: the inverse, no gain), the twins' sums weighed 10/8 (more profiles larger), twins for 8-bit grids too, blended (2 % more); estimated offline over the profiles' grids: a residual predicted from the output channel before's at the point by a slope (fitted over the grid: 4.5 % more bits; online: 1.8 % more), Lorenzo's over the difference from the reference (23.5 % more, though the better of it and the predictors' for each value would be 21 % less), a context of the channel before's residual's size and the neighbour's (an entropy 4.1 % less with static tables; the byte model's order-n contexts see the residual before; not tried) |
| Nested images across segments (after ICC grids after one of their shape) | a nested image that its segment's end cuts short: a cut image up to that end (version 47), the rest of it bytes | archive version 62 (`PjCoro::nest_gather()`, `nest_next()`, `kCtlNestK`, `kCtlNestC`). A JUMBF box (ISO 19566-5) larger than a segment is split over APP11 segments one after another as JPEG XT embeds one, the way a C2PA manifest store is put in a JPEG: each payload is "JP", the box's instance (2 bytes), the packet's sequence number (4), the box's LBox and TBox (and XLBox where LBox is 1) repeated, then the box's next bytes. A C2PA claim thumbnail (a JPEG of the photograph, up to 1024 pixels, often 30 to 150 KB) starts somewhere in the store and so mostly spans segments. Version 47 coded it as an image cut at its first segment's end and the rest as bytes (or all as bytes where its headers did not fit). Now where a candidate in an APPn payload that starts "JP" does not parse inside its segment, or its segment's end cuts it, the compressor gathers the image from the segments after (each right after the one before, with the same marker, the same "JP" and instance, the next sequence number and the same box header; 1,024 at most) and parses the gathered bytes: an image pjpg codes whole that ends past its first piece is a hole whose ctl(kCtlNest) is its segment's rest plus 2; ctl(kCtlNestK) then is the length of the payload's header (16 or 24; the headers themselves stay bytes, each the first's again), and in each next segment, past that header, ctl(kCtlNestC) the image's piece there, its length (the last) or the segment's rest plus 1 (to its end, going on). The image is a nested image's contents as before; the decompressor decodes it whole and scatters it to its pieces. Its context: `frame_at()` looked for the outer image's SOF within 64 KB of its SOI, so behind a store over 64 KB the outer image was not kept for its thumbnail; it now follows the segments after the SOI one after another to 64 KB past their end (64 MB at most; compressor only: a byte between them that is not a marker ends that). Measured on photographs with a C2PA-like store (`jumb` boxes: the claim thumbnail, two CBOR assertions, a 600-byte claim and a 3.5 KB signature of random bytes) inserted after their APPn segments, version 61; 62: a 3840x2160 4:4:4 progressive photograph (alone 5,713,276) with a 1024x576 thumbnail at quality 80 (118,980 bytes, alone 86,524) across two segments 5,821,917; 5,730,316 (-1.57 %), with thumbnails at quality 40 of 960x540 (57,329) and 1024x576 (63,176) in one segment each, the SOF then 80 and 86 KB past the SOI, 5,761,294; 5,725,892 and 5,764,986; 5,722,003 (the outer image now kept), a 3840x2560 one (alone 2,897,189) with a 1024x683 thumbnail (60,843, alone 37,490) in one segment, its SOF 65,751 bytes past the SOI, 2,939,864; 2,913,895; A10 (1152x864, alone 103,339) with a 320x240 thumbnail (15,246) over five segments of 4,000 bytes 121,044; 111,145, with one, two and three copies of a 256x192 one (9,815) over segments of 3,000 bytes, its box with an XLBox, 116,270; 110,943, 117,901; 112,728 and 118,991; 114,346, and a 160x120 copy (5,735 bytes) with a 96x72 thumbnail (2,334) over 400-byte segments 6,535; 5,914; the 478 files of the round-trip sets as before (136,399,474: none has a nested image across segments, nor its SOF 64 KB or more past its SOI behind segments that the window change would keep). Not done: a second copy of a nested image coded as a copy (each copy is recoded: 1.6 to 1.8 KB each for the 9,815-byte one, where version 61's byte model copied the second at 1.6 KB and the third at 1.1 KB), a box split otherwise (JPEG XT's residual codestreams, untested: no such file at hand), an image across APPn segments without a JUMBF header (none known) |
| Base64 images in XMP (after nested images across segments) | an XMP packet's base64 text (an APP1 segment's), bytes, a JPEG in it too | archive version 63 (`PjCoro::nest_b64()`, `b64_spot()`, `kCtlNest64`, `kCtlNest64F`). Google Camera's lens blur and portrait photographs keep the photograph before the blur as GImage:Data, a JPEG of the same frame in base64, in the Extended XMP: APP1 segments after the XMP's, each "http://ns.adobe.com/xmp/extension/", the packet's GUID (32 bytes), its length and the chunk's offset (4 each, big-endian), then the chunk (64 KB at most); Photoshop and Bridge put a thumbnail in the XMP as xmpGImg:image (xapGImg), base64 in lines of 76 characters ended `&#xA;`. Now, in an APP1 payload, a '/' right after `="` or `>` (an attribute's value or an element's starting; not right after a hole: `nest_he`, as the decompressor has not the hole's bytes there yet) asks, ctl(kCtlNest64), whether base64 text starts at it: 0, or the text's length less 1 in its segment (or the segment's rest plus 2 where it goes on in the Extended XMP's segments after, as version 62's: ctl(kCtlNestK) 75, the chunks' header, then kCtlNestC each chunk's piece), and ctl(kCtlNest64F) its form (version 13's `tx_mkform()`: the first line's length and the line end, kTxEol, or one line, and '=' padding). The compressor takes it where the text, "/9j/" on, is base64 in one line or in lines of one length ended one way, the bytes it decodes to make it again with `tx_encode()` and are a JPEG pjpg codes whole (from FF D8 to its end, the text's last character its last); the chunks each right after the one before, of the same GUID and length, at the next offset. The image is a nested image's contents (it takes the image kept, the outer one, as context as a thumbnail does: the same frame scaled 1:1); the decompressor decodes it, writes its text and puts it in the hole and its pieces. Measured, version 62; 63 (synthetic, after Google Camera's and Photoshop's): A10 (1152x864) with its background blurred (quality 90, 104,069 bytes, alone 56,567), the photograph (quality 90, 193,601 bytes, alone 119,342) as GImage:Data and a GDepth PNG in five Extended XMP segments 246,216; 168,463 (-31.6 %), the main image the photograph itself 308,990; 126,513 (-59.1 %), with most of it sharp 289,888; 162,668 (-43.9 %); A10 with a 256x192 xmpGImg thumbnail (10,340 bytes, 14,693 of text) 114,156; 106,721 (-6.5 %); a 240x180 copy with a 160x120 one (5,735 bytes) in its XMP in one line 13,998; 10,897 (-22.2 %); a 160x120 one with its photograph in six chunks of 1,500 bytes 8,635; 6,701; the 478 files of the round-trip sets 136,399,474; 136,399,475 (three '/' after `="` or `>` in a file's APP1 segments: one byte). Not taken: the photograph's frame as context (keep 1, the kept image's own blocks, as an image of the same frame after it) rather than the kept image scaled 1:1: 168,379 and 126,441 (-0.05 %). Not done: a second copy coded as a copy, text after white space or indented (none seen), the GDepth map (a PNG: deflate, which pjpg does not recompress) |
| Gain maps (after base64 images in XMP) | a part resampled from the image kept (version 9), as it is | archive version 64 (`JModel::scaled_open()`, `JScaler::tone()`, `tn_code()`, `j_tone()`). An Ultra HDR photograph (Android's; ISO 21496-1's, Apple's too) is a JPEG followed by a gain map, its HDR rendition's gain over it: a gray JPEG of a quarter (or half) of its sides, mostly a function of its brightness (none in the shadows, rising in the highlights, a local tone map's varying with the neighbourhood). It took the photograph kept, resampled, as context, but through no curve: a gain map that rises with the luma other than in step, or falls, gained little (1 to 2 %). Now, where a part takes the image kept resampled, ctl(kCtlTone) whether its pixels go through a tone curve after resampling, before their DCT, as version 49's for a part of the image kept's size, and if they do each component's 17 knots (kCtlToneV, `tn_code()`, shared with version 49's). The compressor fits it (`tn_fit()`'s least squares) to every 4th row of blocks (of 64 rows or more) of the pixels resampled with the kernel it picked, and takes it where the luma's curve takes the pixels 1/10 nearer and the context's DC test then passes, in a part of 256 luma blocks or more (a smaller part's curve took more than it saved: a 100x75 gain map 9 bytes more). Measured, version 63; 64 (synthetic: gray gain maps of the luma through a curve, quality 85, after the photograph at quality 90): A10 (1152x864, alone 162,486) with a 288x216 map, log2 of the highlights' ratio (14,788 bytes, alone 11,103) 173,449; 169,024 (the map 10,963; 6,538), the highlights linearly (15,498, alone 11,706) 174,066; 169,270, the luma inverted (13,137, alone 9,850) 172,185; 167,131, gamma 2.2 (alone 11,311) 173,640; 168,207, and at 576x432 (alone 36,247) 198,516; 177,107, the log map times the neighbourhood's brightness (alone 10,328) 172,686; 169,027, the luma itself 166,866; 166,867; a 3840x2160 photograph (alone 418,952) with 960x540 maps, log (alone 20,851) 440,075; 430,241, times the neighbourhood's brightness (alone 18,427) 437,685; 430,769; a 320x240 one with 160x120 maps 22,815; 21,976 and 22,348; 21,387; the 478 files of the round-trip sets 136,399,475; 136,399,499 (the flag of 37 files' resized parts: thumbnails, previews; none takes a curve). Not taken: a test by bits (the sizes of the luma prediction's differences, as the kernel's choice, less about the knots' cost): it misjudges, the local map's differences 0.4 % fewer bits with the curve where the map codes 36 % smaller with it, the 100x75 map's 9 % fewer where it codes larger. Not done: real gain maps (none at hand: the maps here are functions of the luma, a real one less so), a gain map's metadata (its MPF directory, hdrgm XMP, ISO 21496-1 APP2: bytes as before), a three-component map (each component its curve, untested) |
| Copies (after gain maps) | a part that takes the kept part's blocks as they are, coded as any other, each value in their context | archive version 65 (`JModel::code_planes()`, `kCtlSame`). The same image twice in a file (a document's page images, a folder's archive and its copy's), a copy whose metadata alone changed (an Exif edited, an XMP stripped), a still clip's frames, and jpegtran's copy turned, flipped or cut on the iMCU grid (version 55 turns and cuts the kept blocks to its frame, so its coefficients are then theirs exactly) took the kept blocks as context and still cost about a bit a block: A10 again 9,069 bytes, as much time as A10 alone. Now where a part takes the kept part's blocks as they are (not moved, of its quantization tables, through no tone curve, not moving by tiles, not resampled; turned or cut to its frame or not), ctl(kCtlSame) 1 if its coefficients are theirs exactly (the compressor compares them), and they are copied, nothing more coded for them; the part's edges are then not kept for a later part to continue (version 7's records: their sides hold statistics that coding the blocks makes). Measured, version 64; 65: A10 twice 623,055 bytes to 614,036 (613,986 alone), 23,957 M to 12,912 M instructions compressing and 22,489 M to 11,760 M decompressing (callgrind); with its copy rotated 90 degrees 624,433 to 614,016, flipped 623,078 to 614,012, a 640x480 crop of it 619,534 to 614,015; a 400x300 photograph three times 21,133 to 18,808 (18,788 alone); version 55's 107 pairs 8,866,164 to 8,653,280 (89 smaller, mostly by 2 to 4 KB; four 4:2:0 copies turned 90 or 270 degrees, not the kept blocks exactly at their edges, 1 byte larger); a clip of 30 frames of a still photograph 41,425 to 33,634, 30,165 M to 5,127 M instructions compressing and 26,088 M to 1,616 M decompressing; a DICOM file's 120 colour frames 2,762,958 to 2,741,980; the round-trip sets 136,399,499 to 136,378,105. A flag at each block, the kept one at its place copied, not taken: in akiyo (a CIF clip of a newsreader before a still background, 30 frames) 17,118 of the 71,280 blocks (65 % of those of the 11 frames that take the frame before as it is) are the kept block at their place, but in their context they take 1.1 bits each (2,280 bytes of the clip's 94,681), less than a flag at each block would; hall_monitor's 939 such blocks 352 bytes, news's 3,638 736 |
| Edge values before on the edge (after copies) | a luma edge value's contexts (`ed`'s and `eh`'s) of its predictions, their errors, the interior beside it, the neighbours' and the block's activity: `c6` by its blend's bucket and the block's activity (`lpbl`, `lact`, luma's alone; chroma's `xpx`, `xpbl`), which `c15` has too | archive version 66 (`JModel::code_block()`, `JPlane::lpv`). PJA (YadeWira's JPEG recompressor, its stream version 7) codes an edge value's exponent by the bit length of the value before it on the edge and the prediction's bucket (`eexpo3[pbq][prevB]`); `c6` is the one index of a luma edge value by its blend's bucket and one variable more. Now that variable, `lact`, is `mb(4 abs(v1) + 2 abs(v2) + 1)` of the two values before it on the edge (`v1` the one before; 0 at the edge's first) rather than the block's activity. Over the 82 tuning photographs (27 training, 19 validation, 36 of komla-jpeg's test set): 4,966,767 bytes to 4,963,820 (-0.059 %), 79 smaller, one the same, two 2 and 3 bytes larger; `abs(v1) + 1` -2,181, the last value not zero's -1,861, `abs(v1) + abs(v2) + 1` -2,288, `2 abs(v1) + abs(v2) + 1` -2,830, `(4 abs(v1) + 2 abs(v2) + abs(v3)) / 2 + 1` -2,520, `4 abs(v1) + 3 abs(v2) + 1` -2,659, `8 abs(v1) + 4 abs(v2) + 1` -2,934; `abs(v1) + 1` in four buckets with the activity in four -865; chroma's `lact` `abs(v1) + 1` too -1,367 (its `c6`, by the luma's coefficient and its prediction, loses more than the luma's gains); on edge 1 with the value at its place on edge 0 added -1,674, that value at edge 1's first -2,095. Over the round-trip sets' 478 files 136,378,105 bytes to 136,336,807 (-0.030 %), 288 smaller and 5 larger (Motion JPEG clips of a pan +494 and +13, a 2 KB photograph +2, two tiny test images +1); version 55's and 56's 107 pairs 8,653,280 to 8,645,058, all smaller; the web uploads' sets and clips 21,940,039 to 21,931,687 (three clips larger: akiyo +11, container +8, park_joy +199); the 23 other files 22,988,480 to 22,975,370. Not where the block's context is a kept block (footage's frames): the 19 clips 1,225 bytes larger (the pan's 527 smaller). About 0.1 % more instructions (callgrind: A10 12,091 M to 12,106 M compressing, 11,501 M to 11,509 M decompressing; a large gray photograph 28,538 M to 28,561 M and 27,660 M to 27,696 M), peak memory the same. |
| PJA's other contexts (after edge values before on the edge) | the DC's boundary estimates' means and medians, plain and extrapolated half a pixel each side; an edge value's sign counters by its prediction's bucket and its magnitude's closeness to it; an edge's count by the block across's | not taken. Over the 82 tuning photographs (4,966,767 bytes), from PJA's model too: its DC estimate of each boundary pixel extrapolated a quarter of a pixel each side (`(5 b7 - b6) - (5 c0 - c1)`, the mean of the plain and the half-pixel ones'), in place of the half-pixel ones' median the median of those +156, their mean but the 3 least and 3 greatest of 16 (1 and 1 of 8) +142, in place of the plain ones' median +1,000 and the median +1,100, both medians such means of their own estimates +333; an edge value's sign counters three sets by whether the last value coded on its edge with a prediction (the fit's, at least half a step) had that prediction's sign (PJA's `agr`) -234 (-0.005 %), by the blend's -187, by any prediction not 0 -223, edge 0's carried to edge 1 -160, a disagreeing value above 1 a fourth set -219; edge 0's count's `nzt` (0 there) the count on row 0 of the block to the left (PJA's `ec2`) +173, or the interior's row 1's (PJA's `r1`) +138. PJA's other contexts pjpg has in some form: its edge prediction's half-pixel condition is `j_edge_pred()`'s second prediction, chroma's signs by the luma's and Cb's coefficients (PJA's largest later gain) the fits' inputs and `xpx`, `xpr`, the mantissa's bits by where the prediction falls the distance counters and the parametric inputs, a Cr block's count by Cb's version 51's `lnz`, its mixers' rates by decision the families' |
| Edge counts by the interior, the side and the other component (after PJA's other contexts) | an edge's count's contexts (`ne`) of its edge, the interior's count, the count across on that edge, the predictions' expected nonzeros, the first edge's count and the block's activity | archive version 67 (`JModel::code_block()`, `JPlane::ecx`). PJA counts an edge's nonzeros by the interior's row or column beside it (`r1`), the block to the side's on that edge (`ec2`) and, for chroma, the luma's and the first chroma's (`cntY`, `cntP`); pjpg's counts had the block across's and the first edge's. Now three variables more, 0 before version 67, each 0..7 at full resolution: `r1`, the nonzeros of the interior's row 1 (edge 0) or column 1 (edge 1), in indices `a` and `b`; `sbc`, those of the block to the side on that edge (the left block's first row for edge 0, the upper's first column for edge 1), in `k`; `xcc`, a chroma edge's those of the other component on it (Cr's Cb's; Cb's the luma's coefficients at this resolution of two steps or more, `j_l32()` 64), in `a`, `i` and `e`. `a`'s table is 2^11 rows and `i`'s 2^9, so that both stay direct (an older archive's contexts in rows 64 and 8 apart, unshared, as before). Over the 82 tuning photographs (27 training, 19 validation, 36 of komla-jpeg's test set): 4,963,820 bytes to 4,959,637 (-0.084 %), 79 smaller, three 1 to 6 bytes larger; the nine of the 11 files paq8px codes smaller among them 1,326,114 to 1,325,275. On the way: `r1` alone in `a` -1,481, in `d` -862, in `a` in four buckets -473, the row's magnitudes' bucket (`r2`) in `a` -474; `sbc` in `h` -132; `r1` in `a` and `b` and `sbc` in `k` -2,430 (`sbc` in `h` too -2,349, in `c` too -2,512; `r1` in `d`, `e` or `j` too -2,376, -1,773 with `sbc` in `h`, -2,354); `xcc` then in `a` -3,550, in `a` and `i` -3,805, in `a`, `i` and `e` -3,950 (in `l` too -3,878, in `l` and `d` too -3,745), these with `a` and `i` hashed into 2^10 and 2^8 rows; direct, Cb's luma at one step -4,028, at two -4,183 (at half a step, 1.5, 3 and 4 steps, measured hashed: 254 bytes more than one step, 109, 114 and 35 fewer, two 128 fewer). Index `m` (the first mixer's selector) by `r1` or `sbc` not measured: the trained start's mixer rows are by its contexts. Over the round-trip sets' 478 files 136,336,807 bytes to 136,279,714 (-0.042 %), 220 smaller and 33 larger, by 11 bytes at most and most by one; version 55's and 56's 107 pairs 8,645,058 to 8,641,464, 89 smaller and 9 larger by a byte or two (a 2 KB photograph's turned and flipped copies); the web uploads' sets and clips 21,931,687 to 21,922,244, one 10 bytes larger; the 19 clips 10,619,884 to 10,614,964, all smaller; the 23 other files 22,975,370 to 22,968,553. 0.2 to 0.6 % more instructions (callgrind: A10 12,106 M to 12,129 M compressing, 11,509 M to 11,536 M decompressing; a large gray photograph 28,561 M to 28,681 M and 27,696 M to 27,851 M), peak memory the same within 0.2 MB. |
| Interior and edge values' contexts from the ideas (after edge counts by the interior, the side and the other component) | an interior value's contexts (`ac`, `ah`) of its position, the count left, the fit's prediction, the neighbours' values, the in-block neighbours (`c1`, `c8`, `c9`: signed in `x9`, magnitude buckets in `x1` and `cc` in `x14`), luma's run in `x6` (`lrun`, in four buckets) | not taken. Over the 82 tuning photographs (version 66: 4,963,820 bytes), from `doc/pjpg-ideas-1.md` (section 15, 11): an interior value's context its fit's prediction's rank among those of the positions to come (the count's 49 predictions kept; paq8px's `runPred`) in place of luma's `lrun` +228 to +391, in `x6`'s chroma-only slot (`xpx`, 14 thresholds) beside the run, the rank less `left` (-8..7) +532, -12..11 +676, ties counted half +620, the rank alone +722, `left` times the prediction's share of those to come's sum (16ths, 32nds) +869 and +849; the in-block neighbours rescaled to this position's step (`c1 q[n-1] / q[n]`, rounded; paq8px's `lcp`), the signed ones and the magnitudes -87, the signed ones alone -61 (`s9` not: +10; halfway between them -18; truncated +720), the magnitudes alone +8 (at twice the resolution +29), `cc` too +128; the nonzeros already coded on this value's row and column of the block (PJA's `rcN`, `ccN`, 0..3 each) in `x11` (luma's `lta` and `ltl` there, whose thresholds are none) +869, in `x1` +365, in `x6` +305; the density `16 left / rem` (PJA's `ratio`, 0..16) in `x2` +213, in `x15` +380 (as the third mixer's selector in place of `left` not measured: the trained start's rows). Against version 67 (4,959,637), an edge 1 value's context the value at its place on edge 0 (its magnitude's bucket, 0 on edge 0) in `ed`'s `x5` +2,388, `x0` +1,062, `x10` +548, signed in `x5` +2,311. |
| Edge counts and values by the interior's extent, interior values by the block's orientation (after edge counts by the interior, the side and the other component) | an edge's count's contexts the nonzeros of the interior's row or column beside it (version 67's `r1`) and others, not where they are; an edge value's its place and the predictions; an interior value's its place, its neighbours, the fit and the counts left, not the side of the diagonal its block's magnitudes are on | archive version 68 (`JModel::code_block()`, `JPlane::eor`). The interior is coded before the edges, so its extent along an edge, the place of its farthest nonzero there (0 none), is known: in the two rows or columns beside the edge (`ex2`, a mask of the interior's nonzeros folded) and in all of it (`ex7`). An edge's count's index `b` takes the former (`br`, `r1` before version 68) and `d` the latter (`ixl`, 0 before); an edge value's `c0` and `c11` take the place against the former, `ex2 - i` clipped to -3..3 (`e2d`; in `c11` -3 and -2, 2 and 3 merged). And as paq8px's `texRatio`, with the coefficients: an interior value's contexts which side of the diagonal the magnitudes coded so far in the block are on, against this position's (`orb`: this side's more than twice the other's 0, less than half 1, else, on the diagonal or with none yet, 2), in `ac`'s `c0`, `c1`, `c2`, `c4` and `c7`. All the tables stay direct; in `ac` and `ed` the new variable is its index's first, and for older versions a small image's cap takes those tables' rows without it (section 8.1: appended, the version 67 archives of seven small images did not decode, and with the rows as they are now, of 13 images more). Over the 82 tuning photographs: 4,959,637 bytes to 4,953,372 (-0.126 %), 75 smaller, two the same, five 1 to 9 bytes larger; the nine of the 11 files paq8px codes smaller among them 1,325,275 to 1,324,597. On the way (bytes against version 67's 4,959,637): `b` by the place of the last nonzero on the row beside (`r1l`) for `r1` -426, by the farthest on the two rows beside -886, three -889, four -862, all -808; then `d` by all -1,074 (by `r1l` -53 on `r1l`'s; `r1l` in `a`, `e` or `l`, the across block's last place on the edge in `c` or `h`, the side's in `j`: -39 to +309); an edge value's `c0` by `e2d` -1,915 more (-2,989), by the extent itself +216, by the place against all of the interior's +70 and against the row's beside +592 more than `e2d`, clipped to -2..2 +124, to -4..4 +7, -7..7 +26; `e2d` in `c5` or `c10` +4,957 and +479 (`c5` split by the place already), `c8`, `c9`, `c14` +142, +46, -31, `c11` -187 (-3,176), its ends merged -68 (-3,244); in eh's tables nothing (eh is not chosen on these). The orientation in four classes (none apart): in `c2` -787, then `c0` -877, then `c1`, `c7`, `c15`, `c6`, `c5` -437, -608, -395, -70, +860, `c0`, `c1`, `c2`, `c7` together -743 (-5,651; `c15` too +76); in `c10` alone +762, with the position's side as 12 classes +774, so in `c14` +329; the side's ratio 3 +297, 1.5 -54 (in `c2`), two levels (2 and 4, 6 classes) +360, the nonzeros counted rather than the magnitudes +2,453; with none merged into neither -420 (-6,071, taken); the blocks above's and to the left's orientation, by their nonzeros' places, for a block with none yet: as its own classes +126, merged into neither -297 against four classes, not tried against three; then `c4` -208 (`c15`, `c6`, `c14` +35, +85, +520). The interior's orientation (over all of it) for the edges: `ne`'s `a`, `b`, `d` +104, +400, -19, `ed`'s `c0`, `c10`, `c14` +775, +618, -104 (on three classes -89): not taken. Over the round-trip sets' 478 files 136,279,714 bytes to 136,233,218 (-0.034 %), 188 smaller and 121 larger, three by more than 10 bytes (a raw camera file +33, a 2.9 MB photograph +82, a DICOM file's colour frames +99); version 55's and 56's 107 pairs 8,641,464 to 8,632,681, 85 smaller and 21 larger by 1 to 4 bytes; the web uploads' sets and clips 21,922,244 to 21,909,697, five larger (a clip +64); the 19 clips 10,614,964 to 10,608,685, two larger (+8, +64); the 23 other files 22,968,553 to 22,959,183, 19 smaller. 0.7 to 1.0 % more instructions (callgrind: A10 12,129 M to 12,248 M compressing, 11,536 M to 11,633 M decompressing; a large gray photograph 28,681 M to 28,906 M and 27,851 M to 28,036 M), peak memory A10's 1.0 to 1.1 MB more, the gray photograph's 2.0 to 2.2 MB less. |
| DC contexts by which side of its prediction the neighbours' DCs are (after edge counts and values by the interior's extent, interior values by the block's orientation) | a DC's contexts its neighbours' residuals, the predictions' spread and their differences from the blend, not which side of it each neighbour's DC is | archive version 69 (`JModel::code_block()`, `JPlane::dsd`). As PJA's `gl` and `ga` (section 15.11's #20): the DCs above and to the left against the DC's blended prediction, each above it or below it by more than half a step, or neither, or no block (`gla`, 16 classes) in `c3`; the same with the dead zone an eighth of the predictions' spread, a step at least (`gl2`), in `c8` and `c15`; the DCs above left and above right so (`gd2`) in `c5`, `c11` and `c12` (section 8.4). Each is its index's first; the six tables stay direct, their rows' bits raised (hashed, 30 bytes more on the 8 files below), and an older version's small-image cap takes their rows without it. Over the 82 tuning photographs: 4,953,372 bytes to 4,950,980 (-0.048 %), 44 smaller, three the same, 35 1 to 21 bytes larger, -1,909 of it the Hubble deep field's three; the nine of the 11 files paq8px codes smaller among them 1,324,597 to 1,322,577. On the way (8 of them, version 68's 897,563 bytes): `gla` alone in `c3` -373, `c9` -340, `c10` -326, `c11` -332, `gl2` in `c10` -340; `gla` in six classes a side (half a step and a step) in `c3` -298; `gla` in `c3` and `c8` -462, with the diagonal ones' sides by half a step in `c9` -600 or `c11` -604; then `gl2` for `gla` in `c8` -634, `gd2` for those in `c11` -663, in `c12` too -736, `gl2` in `c15` -979, `gd2` in `c5` -1,045 (taken; with the tables direct -1,075); then `gla` in `c10` -1,044, `gl2` in `c13` -1,038, in `c2` for `c5`'s -996; the extrapolated DCs' sides (`2A - AA`, `2L - LL`) +43; the four sides as one variable in `c11` -328 (alone); the other component's DC change here (`xdr`, the fit's inputs) in `c6` or `c11` +1 to +2. Against version 68 too: a block's record of whether the predictions' signs held, its last two outcomes over its values (`sag`, #4) in `ed`'s `c1` -41, with `ac`'s `c2` -72; an interior value's A's and L's values' sides of its prediction (`gia`) in `ac`'s `c8`, `c2`, `c5` +40, +18, +294, an edge value's across and side neighbours' sides of its (`gea`) in `ed`'s `c5`, `c14`, `c2` +542, +19, +206; edge 1's fit taking edge 0's value at its frequency (#5) +4, over the tuning photographs -246 (-0.005 %): not taken. And on version 69's: the interior fit's parts from A's column and from L's row (#10's north-only and west-only predictions as far as the fit goes: the edges come after the interior), their signs (9 classes) in `ac`'s `c2` -8, `c8` +21, in 25 classes in `c2` -6, their difference in `c4` +17, `c2` -5: not taken. Over the round-trip sets' 478 files 136,233,218 bytes to 136,210,822 (-0.016 %), 166 smaller and 102 larger, three by more than 10 bytes (a 50 KB photograph +21, a photograph at quality 93 +31, `mma.jpg` +45); version 55's and 56's 107 pairs 8,632,681 to 8,631,298, 79 smaller and 22 larger by 1 to 4 bytes; the web uploads' sets and clips 21,909,697 to 21,907,543, nine larger (a clip +15); the 19 clips 10,608,685 to 10,607,537, two larger (+8, +15); the 23 other files 22,959,183 to 22,958,212, 16 smaller. 0.05 to 0.18 % more instructions (callgrind: A10 12,248 M to 12,254 M compressing, 11,633 M to 11,640 M decompressing; a large gray photograph 28,906 M to 28,959 M and 28,036 M to 28,087 M), peak memory 0.2 to 0.4 MB more. |
| The block's surprise so far in the value coders' APMs; the mixers' contexts, the families' parameters and the whole trained start learnt again; an archive version read alone (after DC contexts by which side of its prediction the neighbours' DCs are) | the value coders' APMs by place, class and neighbours; the mixers' contexts komla-jpeg's (`dc`'s `m1` repeating `m0`); version 29's start, and from version 45 the value families' and the fits' learnt again as a second table beside it; the parameters version 29's tuning's, every older archive decoded as it was made | archive version 70, which decodes version 70 alone (an older archive is named and refused; version 69's pjpg, commit 48f21bb, reads versions 1 to 69), so its parameters and start replace version 69's rather than sit beside them. (1) `sur`, the block's surprise so far (section 8.2; section 15.11's #17, paq8px's APMs by `miss`): its values' errors so far (version 41's sums, from a quarter of the mean of the blocks above's and to the left's) against those expected, 0 under 512 of the two together, then under 13/16, under twice, more; first in `ac`'s and `ed`'s `a0` and `a1` and `dc`'s `a1` (`JModel::code_block()`, `JPlane::bsu`). (2) The mixers' contexts (#11): `ac`'s `m0` `orb`, `sur` and `cls`, `ed`'s `m0` and `m2` `sur`, `dc`'s `m0` `sur` and `m1` `gla`, `ne`'s `m` and `w` `ixl`, `nz`'s `w` `lnz` (sections 8.2 to 8.5), each chosen with the start learnt again for it. (3) `nz`'s `b` takes `nzl` by thresholds, 16 to 31 among them: its mask (`&01110`) folded them onto 0 to 15. (4) The families' parameters tuned again (`IDX/ftune.py`, its new `FTUNE_SKIP` keeping the mixers' contexts, which the start's rows follow) on the 27 tuning photographs' dumps: `ac` 985,553 bytes to 984,606, `ed` 749,183 to 747,832, `dc` 148,893 to 148,296, `nz` 114,445 to 113,991, `ne` 149,613 to 148,837, `ctl` and `sd` 182 to 168 (2,147,868 to 2,143,728, -0.19 %). (5) The whole start learnt again (`./mk.sh prior 16` on the 63 photographs, the count families' too) into `prior.inc` alone, 188,404 weights (version 69's `prior.inc` and `prior45.inc` 116,264 and 59,132); `prior45.inc`, `Model::start()`'s `p45_` and the parameters of older versions gone (the next commit takes out the version tests left, its archives the same). The binary 2.29 MB instead of 2.12. Over the 82 tuning photographs: 4,950,980 bytes to 4,932,516 (-0.37 %), each smaller (the Hubble deep field's three -2,719); over 55 photographs the start did not learn on: 2,799,117 to 2,789,603 (-0.34 %). On the way (8 of them, version 69's 896,488 bytes): `sur` alone in `ac`'s `a1` -58, `a0` -30, `ed`'s `a0` -84, `a1` -56, `dc`'s `a1` +19, in `ac`'s tables `x2` +39, `x5` +123; in `ac`'s `a1` and `ed`'s `a0` -170, with `ac`'s `a0` and `ed`'s `a1` -280, `dc`'s `a1` too -294; in 7 classes -248; from sums of 16, 256 or 1,024 together -315, -344, -339, of 512 -373 (taken); in `ne`'s APMs too +17, +3. Then, the start learnt again for each, over the 55 (`sur` in the APMs and the start learnt again whole 2,796,851; as version 45's, the count families' kept, 2,797,503): `sur` in `ed`'s `m0` -1,077; then `gla` in `dc`'s `m1` -391; `sur` in `dc`'s `m0` -250; in `ac`'s `m0` -318, `orb` there -433 (on the start alone -427), both -717; `ixl` in `ne`'s `m` -152; `sur` in `ed`'s `m2` -150; `ixl` in `ne`'s `w` -545; `lnz` in `nz`'s `w` -46 (with the parameters -56); `nzl`'s thresholds alone -22; the parameters then -3,917. Not taken: `nzl` in `nz`'s `m` +14, `sur` in `ac`'s `m2` -28 and in `dc`'s `m2` +16, `gla` in `dc`'s `m2` -1, `ixl` in `ne`'s `s` +313, `br` in its `m` -25, `nz` in its `w` +18; and (8 photographs, against 896,115) the distance to the next nonzero of the block above, to the left and the nearer (`nda`, `ndl`, `ndm`, #13) in `ac`'s tables +41 to +383; the sampling class (`smp`, #18) in the three `a0` or `a1` APMs 0 and +3; the DC's trimmed means (#19) as the luma DC fit's inputs -5. Over the round-trip sets' 478 files 136,210,822 bytes to 136,121,434 (-0.066 %), 212 smaller, 228 larger, 214 of those by under 10 bytes (lossless images and other files: the control family's parameters and start), the rest a panning Motion JPEG clip +2,992 (`ed`'s `x14` by `svn`, which a kept block's value takes, retuned on photographs alone: with version 69's pattern there -2,769, but the other panning clip +733), the other +298, a large gray photograph +247, a photograph of 2.9 MB +69, cut images +27 and +35, a pair +25, JPEG-LS images in DICOM +9 to +12; version 55's and 56's 107 pairs 8,631,298 to 8,607,142 (-0.28 %), each smaller; the web uploads' sets and clips 21,907,543 to 21,851,008, eight larger; the 19 clips 10,607,537 to 10,578,222 (-0.28 %), five larger (still-camera clips +53 to +484, one +251); the 23 other files 22,958,212 to 22,922,710, two larger (+13, +14). Instructions (callgrind): A10 compressing 12,254 M to 12,317 M (+0.51 %), decompressing 11,640 M to 11,725 M (+0.73 %), a large gray photograph 28,959 M to 29,065 M (+0.37 %) and 28,087 M to 28,202 M (+0.41 %) (without the version tests, the next commit: 12,284 M, 11,682 M, 28,912 M, 28,061 M); peak memory 3.4 to 3.7 MB less. |
| Older versions' tests taken out of the decoder (after an archive version read alone) | each test of the archive's version kept: the decoder of version 70 reads its own archives alone, yet its paths for versions 1 to 69 stayed (`ver`) | the same archives, faster: every `ver` test and the branch for older archives taken out (`coro.inc`, `jmodel.inc`, `jfam.inc`; `fam.inc` and `iccdict.inc` their comments and an unused constant), 445 lines out and 296 in. The 59 files of `mk.sh check` code byte for byte as version 70's and decode (the 478 rt files and the four sets earlier on the same change). Instructions (callgrind): A10 compressing 12,317 M to 12,284 M (-0.27 %), decompressing 11,725 M to 11,682 M (-0.36 %), a large gray photograph 29,065 M to 28,912 M (-0.53 %) and 28,202 M to 28,061 M (-0.50 %); the binary 2,285,560 to 2,276,680 bytes |
| The value coders' updates rounded, their rates and output weights by the decision's slot (after older versions' tests taken out of the decoder) | the value families' mixers (the four first and the final one) learning at their family's rates at every decision, their updates and the APMs' floored (an arithmetic shift); the output the final mixer's and the three APMs' probabilities, 4/16 each; the APMs' rate 7 | archive version 71 (section 15.11's #15). (1) `jv_train()`'s step `(err lr) >> 14` and each weight's `(x e) >> 10` were floored, half a unit down on average at every update, so that where the steps are small (the final mixer, slow rates) the weights drifted down; rounded (`+ 8192`, `+ 512`), and the APMs' updates too (`jv_apm::upd()`, `+ 64 << rate`). (2) By the decision's slot (a zero `JS_ZERO`, the sign `JS_SIGN`, an exponent bit, a mantissa bit): the first mixers' rate and the final one's in 16ths of the family's (`lkz`..`lkm`, `fkz`..`fkm`), the APMs' rate (`arz`..`arm`, a shift), and the output's weights of the final mixer and the first two APMs, the third's 16 less theirs (`bz0`..`bm2`): Numbers of the value families (section 8.1), tuned by `IDX/ftune.py` on the 27 tuning photographs' dumps. Tuned, the final mixer all but stands at the trained start (0 to 5/16 of its rate; `dc`'s at the sign its whole rate), the first mixers learn 2 to 4 times as fast at the sign, and `dc`'s mantissa bits take the final mixer and the third APM alone (7/16 and 9/16); the trainer's build (`PJ_PRIOR_DUMP`) learns the final mixer at its rate, which a slot's 0 would leave where it starts. (3) The value families' counters' limits and rates tuned again with them (`lim`, `limz`, `lrb`, `lrp`, `lrfp`), and the start learnt again (`./mk.sh prior 16`). Over the 82 tuning photographs: 4,932,516 bytes to 4,925,940 (-0.133 %), 79 smaller, three 2 to 7 bytes larger (the Hubble deep field's three -978); over 55 photographs the start did not learn on: 2,789,603 to 2,786,027 (-0.128 %). On the way, over the 55: the rates by slot as tuned on the dumps (-1,632 bytes of their 1,877,621: the final mixer still but at the sign, the sign faster) -1,895, each of the 55 smaller; the final mixer's rates alone -1,283, the first mixers' alone -627; the final mixer at a quarter of its rate where the tuning stopped it -267, worse than both still and its whole rate: the floor's drift, which a rate of 0 alone escapes; rounding alone -910, the APMs' alone -51; rounding and the rates -2,321, the rates tuned again with rounding -2,426; the start learnt again -3,137; the APMs' rate and the output's weights by slot -230 more; the Numbers tuned again and the start learnt again -209 more. Not taken: the count families' final mixers slower (`lrfp` 1 or 3 of 6) +453 and +109. Over the round-trip sets' 478 files 136,121,434 bytes to 135,937,121 (-0.135 %), 333 smaller, 60 larger, 56 of those by under 10 bytes, the rest a Motion JPEG frame +13, a cut image +20, a photograph +487 and a photograph at quality 97 +1,006 (a lossless DNG -26,618: `ls` rounds too); version 55's and 56's 107 pairs 8,607,142 to 8,596,711, 17 larger by 1 to 5 bytes; the web uploads' sets and clips 21,851,008 to 21,823,521, three larger (+2, +8, +11); the 19 clips 10,578,222 to 10,565,575, each smaller; the 23 other files 22,922,710 to 22,894,178, none larger. Instructions (callgrind, version 70's, now): A10 12,284 M to 12,431 M compressing (+1.20 %) and 11,682 M to 11,812 M decompressing (+1.11 %), a large gray photograph 28,912 M to 29,064 M (+0.53 %) and 28,061 M to 28,194 M (+0.47 %); peak memory within 0.2 MB of version 70's (A10 119.3 MB and 117.4 MB, the gray photograph 82.3 MB and 79.0 MB); the binary 2,276,680 bytes to 2,286,368. Read by slot from tables, the rates and weights cost A10 +2.77 % both ways and the gray photograph +1.3 %; taken by the slot's class at compile time instead (`jv_fam::bit<K>()`, whose call sites each know their class: the class's Numbers fold, so that a rate of 16/16 is the family's own, a final mixer's 0 leaves out its update, the APMs' shifts are constants) and the four first mixers' sums and updates made together (`jv_dot4()`, `jv_train4()`: their inputs loaded once, the four sums reduced at once), the same archives at half that cost. Not taken: an update whose step is 0 skipped (the same archives) +0.7 % instructions, the step seldom 0; the output averaged in the stretch domain rather than as probabilities, 4 bytes smaller over the 55 |
| Repeated blocks (after images stored on their side) | none | not taken. A block equal to one coded before could be coded as a flag and copied (a match model's skip). Measured on the planes (`-DPJ_PLANES`): in screenshots saved as JPEG (Chromium, 1280x900, a web page and code, quality 75 and 90) 10 to 13 % of the luma blocks with an AC coefficient equal one before (7.6 and 11.7 % of the AC coefficients' cost, taken as 2 + 2 log2 |v| each), the chroma's nearly all (flat), and the last block coded after the same left and above blocks (else the same left, else the same above) is the block for 5 to 8 % of those luma blocks (there is a candidate for half of them, mostly wrong); in text drawn by Pillow at whole pixels, every glyph alike, 76 % equal one before and 58 % are so predicted; in photographs none (a candidate for 1 to 3 % of the blocks, wrong). A browser's text lies at fractions of a pixel, so its glyphs' blocks seldom repeat: at most a few per cent of a screenshot, nothing of a photograph, for a block's bookkeeping (the statistics its neighbours read) made apart from its coding, or a match input to every value decision |

Checks run on the result (section 12): round trip of the corpus; the same archives from the
tuning, release and plain builds (`./mk.sh check`), from GCC and Clang, from `-std=c++20` and
`-std=c++23`, and from the MinGW build under wine (the 108 files of the test sets compressed
and decompressed; wine 9.0's `wineserver` aborts while `TMPDIR` is set, so it runs without
it); damaged archives (every byte,
three bit flips each, and cuts) fail cleanly or decode exactly; damaged JPEGs (flips, cuts, insertions) round-trip; UBSan and ASan (with
the stack-copy settings of `Makefile`'s `san` target) on the corpus and on damaged inputs.
For M8 the same checks ran on the images it added: 292 `jpegtran -arithmetic` copies of the
photographs and the corpus (sequential and progressive, with and without restarts), 12-bit
sequential and progressive images (GDAL), progressive images cut before their last
refinement scans, and Exif and JFXX thumbnails (whole and cut short); `./mk.sh check` over
139 files, the version 1 archives of 82 files decoded by the new decoder, damaged archives
(every byte for the small images, every 41st or 97th byte for the large ones) and damaged
inputs, the sanitizers, and wine. For cut images: every cut point of 8 small images, 779 cuts
of the test images (Huffman and arithmetic, 8- and 12-bit, sequential and progressive, with
restarts and thumbnails), `./mk.sh check` over the corpus and 64 of the cuts, damaged
archives of cut images (every byte for the small ones, every 97th for the large ones) and
damaged inputs, the sanitizers, and the version 2 archives of 140 files decoded by the new
decoder. For lossless images: four whole raw files (two CR2, two DNG) and the corpus's five
lossless images round-trip, and so do 52 variants of a CR2 crop (made by a test encoder):
precisions 2 to 16, point transforms 1 to 15, predictors 1 to 7, restart intervals, one to
four components interleaved or in separate scans, subsampled components, sRAW layouts (Y
2x1 and 2x2 in one interleaved scan, odd sizes), 12-bit samples in 14- and 16-bit images
shifted and not, samples beyond the precision, images of one and two rows, a component never
scanned, and one scanned twice (raw); ffmpeg decodes the sRAW variants to the samples they
were made from. Cut short: every cut point of two small variants (12,049 inputs) and every
13th of twelve more (restarts, three scans, a component missing, sRAW layouts, odd sizes:
47,024 inputs) round-trip, all but those cut before the scan's data recoded up to the cut;
so does a CR2 cut at 7 MB. `./mk.sh check`, GCC and `make nofp` write the same archives of
them; the sanitizers run clean on all of them (and on every 5th or 101st cut point of seven);
damaged archives (every byte of three small ones, whole and cut, and every 31st of three
larger ones) fail cleanly; MinGW under
wine writes the same archives of the variants, the cut ones, the corpus's lossless images
and the corpus; the corpus's archives other than lossless the same
as before but for the version byte, and its version 3 archives decoded by the new decoder.
For version 5: Motion JPEG frames (an ffmpeg AVI without its DHT segments, a cjpeg image
without them, the corpus's three frames) round-trip, and every 3rd, 7th or 11th cut point
of two of them (7,975 inputs); damaged archives of one (every byte: 11,280) fail cleanly or
decode exactly. The lossless images (the 52 variants, the raw files, the corpus's) round-trip
read in their chosen rows, and so does every 3rd to 37th cut point of two images in the
350D's layout (12 and 40 rows of its CR2), two small variants and five more (41,047 inputs,
with the release build's); their version 4 archives (odd sizes, the 350D's crop, a cut one)
decode with the new decoder; the corpus's archives other than lossless and Motion JPEG the
same as version 4's but for the version byte, its version 3 archives decoded; `./mk.sh
check` over 13 of the new cases, GCC and `make nofp` over 30, ASan and UBSan over 71, MinGW
under wine over 105: the same archives, clean.
For version 6: the corpus (with `x_tiff_jpeg.tif`), TIFFs of PIL, ImageMagick and GDAL
(strips, tiles, a COG) and the damaged copies round-trip (75 files), and their version 5
archives decode with the new decoder (54 the same but for the version byte, the TIFFs' and
damaged copies' smaller now); every 13th cut point of `x_tiff_jpeg.tif` (4,028 inputs,
3,971 recoded up to the cut); `./mk.sh check` over six of them, GCC and `make nofp` over 72,
MinGW under wine over 109: the same archives; ASan and UBSan over nine, and over 60 damaged
copies of each of seven inputs: clean, decoding exactly. The version 5 build's damaged
archives (every byte of a Motion JPEG frame, 11,280; every 7th of a folded image and the
corpus's frames; every byte of three cut lossless images and every 31st of four more) and
damaged inputs (40 of each of three): rejected or decoded exactly.
For version 7: the corpus, the TIFFs (PIL, ImageMagick, GDAL's strips, tiles and COG, and
four small ones of tiles, 16-row strips, gray and planar RGB), a Motion JPEG AVI, the
near-duplicate photos and the damaged copies round-trip (79 files), and their version 6
archives decode with the new decoder (64 the same but for the version byte, 15 differ:
the TIFFs, the AVI and the duplicates smaller, `x_nested.jpg` and the frames 1 byte
larger); every 3rd cut point of the tiled and striped TIFFs and every 5th of the gray and
RGB ones (15,506 inputs, 11,506 recoded up to the cut); `./mk.sh check` over six, GCC
and `make nofp` over 46, MinGW under wine over 100: the same archives; ASan and UBSan over
ten, and every byte of the tiled TIFF's archive damaged (21,849 archives: 21,848 rejected,
1 harmless, none decoded wrong).
For version 8: the corpus, the TIFFs, the AVIs (version 7's, a still scene, pans by whole
and by fractional pixels), a burst of three photographs, the near-duplicates and the
damaged copies round-trip (88 files), and their version 7 archives decode with the new
decoder (71 the same but for the version byte, 17 differ: the frames, the AVIs, the burst
and the duplicates smaller, seven TIFFs 0 to 12 bytes larger); every 3rd cut point of two
small Motion JPEG files and every 7th of three more (progressive, 4:2:2, the corpus's
frames: 22,128 inputs, 20,515 recoded up to the cut); `./mk.sh check` over six, GCC and
`make nofp` over 48, MinGW under wine over 107: the same archives; ASan and UBSan over ten:
clean.
For version 9: the corpus, the TIFFs, the AVIs, the bursts, the photographs with their
previews after and before them, the pictures saved twice, the thumbnail set, the DNG and a
CR2 round-trip (105 files), and their version 8 archives decode with the new decoder (86 the
same but for the version byte, 19 differ: the previews, the thumbnails, the pictures saved
twice and the DNG smaller, a file of eight images the same size); every 3rd cut point of six
small files with a preview or a thumbnail (a progressive one with a gray preview among them:
32,721 inputs, 30,545 recoded up to the cut); `./mk.sh check` over eight, GCC and `make nofp`
over 63, MinGW under wine over 126: the same archives; ASan and UBSan over 16, the archives
of five damaged at every byte (three: 52,302 archives) or every 5th (two: 14,895), all
rejected but six that decode to the input, and 120 damaged copies of three: clean.
For version 10: the corpus, the TIFFs, the AVIs, the bursts, the previews, the thumbnail
set, the DNG, a CR2 and 46 JPEG-LS files (CharLS's by components, lines and samples, of 2 to
16 bits, with preset parameters, of 1x1, 1xN and Nx1 pixels; DCMTK's DICOM files in each of
its modes; ffmpeg's; pydicom's) round-trip (152 files), and their version 9 archives decode
with the new decoder (115 the same but for the version byte; the 37 JPEG-LS files recoded
2,027,344 to 1,661,528 bytes, three of them, flat or of a few pixels, 1 to 19 bytes larger;
three of noise recoded but stored; near-lossless ones, CharLS's of another MAXVAL and
ffmpeg's sample-interleaved colour one raw); every 3rd cut point of four small JPEG-LS files
(10,713 inputs, all raw from the cut on); `./mk.sh check` over nine, GCC and `make nofp`
over 110, MinGW under wine over 173: the same archives; ASan and UBSan over 43 JPEG-LS
files, 1,200 damaged copies of six of them and their archives damaged at every byte (three:
27,441 archives, all rejected but three that decode to the input): clean.
For version 11: the files of version 10 and 16 multi-frame DICOM files (pydicom's MR as
JPEG-LS and as SOF3, the perfusion CT, the ultrasound of two frames, 16 frames of the cine
ultrasound in gray and RGB, the AVIs' frames as JPEG-LS and SOF3) round-trip (168 files),
and their version 10 archives decode with the new decoder (152 the same but for the version
byte; 16 differ: the multi-frame files and the DNG); every 7th cut point of the two MR files
and every 97th of the SOF3 footage (12,187 inputs, 6,296 recoded up to the cut, the JPEG-LS
ones raw from the cut on); `./mk.sh check` over seven, GCC and `make nofp` over 126, MinGW
under wine over 189: the same archives; ASan and UBSan over ten multi-frame files and 120
damaged copies of three: clean.
For version 12: the files of version 11 and ten JPEG-LS files cut at two thirds or damaged
(50 bytes zeroed, a bit flipped) round-trip (178 files), and their version 11 archives
decode with the new decoder (165 the same but for the version byte; 13 differ: the cut and
damaged ones smaller, and three of CharLS's files with a MAXVAL not 2^P - 1, above); every
cut point of two small JPEG-LS files, every 7th of the MR series and of another, every 101st
of the photograph and of DCMTK's RGB one (33,522 cut copies, 33,428 coded as cut parts, all
round-trip); `./mk.sh check` over the ten, GCC and `make nofp` over 136, MinGW under wine
over 199: the same archives; ASan and UBSan over the ten and 43 other JPEG-LS files, 800
damaged copies of four of them and the archives of two cut ones damaged at every byte
(36,639 archives, all rejected but four that decode to the input): clean.
For version 13: the files of version 12 and 21 made text files (base64 by Python's `email`,
in HTML, JSON, PHP's JSON, XMP, PEM, plist and YAML forms, hex in RTF and `xxd -p` forms,
cut, damaged, irregular, and text that only looks like an image's) round-trip (199 files),
the files that are not text coded as by version 12 but for the version byte; 1,500 made
texts of five images in random forms (each encoding, line lengths 4 to 300 or one line, the
seven line ends, indents of 1 to 255 spaces or tabs, padded or not, with text before and
after; intact, cut short, a character changed, deleted or put in, an empty line) all
round-trip, 1,061 of them coded as text parts; GCC and `make nofp` over 158, MinGW under
wine over 221: the same archives; ASan and UBSan over 123 files, 1,000 damaged copies of
five texts and the archives of two damaged at every 3rd byte (19,821 archives, all rejected
but one that decodes to the input): clean.
For version 14: the 199 files of version 13 round-trip and their version 13 archives decode,
all coded as by version 13 but for the version byte except a 25 MB camera raw file, now cut
(19,799,031 bytes to 19,793,567); inputs made to be cut (the two tars and the email above,
9 and 16 MB of photographs one after another, 9 MB of random bytes, stored whole)
round-trip in 1, 2 and 4 threads, the same archive in each; ThreadSanitizer over one in two
threads: clean; 14 made segment tables that are wrong (cut short, too many segments,
lengths past the archive or summing over 2^56, a segment that decodes to another length):
each rejected with its message; GCC and `make nofp` over 161 files, MinGW (Windows threads)
under wine over 223: the same archives; ASan and UBSan over seven files in two threads and
an archive of 23 images in segments with its table and its segments' first bytes damaged
(162 archives, all rejected): clean.
For version 15: the 199 files of version 14, the 56 photographs and the 20 MP one round-trip
and their version 14 archives decode (256 files), 221 coded as by version 14 but for the
version byte; `./mk.sh check` (the tuning build, the release build and the one without AVX2:
the same archives) over 640 x 640 crops of the 20 MP photograph, baseline and progressive,
that take the other set, the damaged file with an image twice, a Motion JPEG clip, a
photograph that keeps the tuned set and two with previews; GCC and `make nofp` over 167
files, MinGW under wine over 228: the same archives; ASan and UBSan over ten files in two
threads, 400 damaged copies of the two crops and the archive of one damaged at every 11th
byte (7,722 archives, all rejected): clean.
For version 16: the 256 files of version 15 round-trip and their version 15 archives decode,
230 coded as by version 15 but for the version byte; `./mk.sh check` over the crops, the damaged
file with an image twice, the Motion JPEG clip, a photograph at quality 99 whose luma takes the
other set, one at quality 85 and a crop at quality 75 that no longer try it, a camera's photograph
with its preview and a 12-bit image; GCC and `make nofp` over 167 files, MinGW under wine over 228:
the same archives; ASan and UBSan over ten files in two threads, 400 damaged copies of the two
crops and the archive of one damaged at every 11th byte (7,722 archives, all rejected): clean.
For version 17: the 256 files of version 16 round-trip and their version 16 archives decode,
249 coded as by version 16 but for the version bytes; `./mk.sh check` over the Motion JPEG clip,
its first five frames, images concatenated two by two, a crop, a photograph at quality 99 and the
burst: the same archives; GCC and `make nofp` over 171 files, MinGW under wine over 231: the same
archives; ASan and UBSan over twelve files in two threads (the clip, its first four and five
frames, a pan, the concatenated images and a GDAL TIFF's tiles among them), 100 damaged copies
each of the clip's first four frames and a crop, and the archive of those four frames damaged at
every 37th byte (3,438 archives, all rejected): clean.
For version 18: the 256 files of version 17 round-trip and their version 17 archives decode,
253 coded as by version 17 but for the version bytes (the DNG's segments' too), the three
near-lossless ones recoded (the corpus's two and the small gray image); 52 more near-lossless
files round-trip (gray, RGB by components, lines and samples, 8, 12 and 16 bits, NEAR 1 to 10,
DICOM frames, cut, with bytes zeroed or flipped); `./mk.sh check` over the RGB picture by lines
and by samples, the gray photograph, the 15 gray DICOM frames and the Motion JPEG clip's first
five frames: the same archives; GCC and `make nofp` over 223 files, MinGW under wine over 283:
the same archives; ASan and UBSan over 22 files in two threads (the RGB picture by components
and by samples, the small gray image at NEAR 1 to 5, 12 and 16 bits, the DICOM frames, the
cut, zeroed and flipped files, a lossless JPEG-LS image, lossless DICOM frames and Motion JPEG
frames among them), 100 damaged copies each of the RGB picture by components and by samples
and the small gray image, and their archives damaged at every 7th byte (the gray image's at
every 3rd; 16,623 archives: 16,620 rejected, 3 decoded to the input): clean.
For version 19: the 308 files of version 18 round-trip and their version 18 archives decode,
209 coded as by version 18 but for the version bytes, 99 1 to 10 bytes larger or 1 or 2
smaller (the flag; 128 bytes in all); round-trip too the 56 photographs transposed with the
orientation 6, seven images at orientations 1, 6 and 8 (the 12.6 MP photograph among them),
the burst and the photograph with its preview, each image upright or on its side (8 files),
19 images on their side of each sampling, progressive, with restarts, arithmetic-coded and
gray, 29 files of the corpus and 3 photographs given the orientation 6 (cut, damaged, CMYK,
odd sizes, a nested thumbnail, an image twice), 9 sequences of an image twice or three times,
on its side and upright, and 30 images of 1 to 64 pixels a side; `./mk.sh check` over the
12.6 MP photograph upright and on its side, the burst, a 4:1:1 image on its side, a nested
thumbnail, a sequence, a 17x9 progressive image and a 4:4:4 progressive one at orientation
8: the same archives; GCC and `make nofp` over 318 files, MinGW under wine over 378, and,
the planes transposed in place, all three over the 175 files on their side: the same
archives; ASan and UBSan over 20 files in two threads (the planes transposed in place: 21
more, the sequences and the 12.6 MP photograph among them, and the 30 small ones), 100 damaged
copies each of the burst and the 4:1:1 image, and (in place) the archives of a sequence of
three 64x8 images and of two 17x9 progressive ones, on their side and upright, damaged at
every byte (3,807 archives: 3,806 rejected, 1 decoded to the input), of a 2:1 image on its
side at every 61st byte (5,667 archives, all rejected), and a 17x9 image's first
80 bytes, its Exif orientation (II, then MM), each damaged four ways (640 copies, each coded
and decoded to itself): clean.
For version 20: the 308 files of version 19 round-trip and their version 19 archives decode,
299 coded as by version 19 but for the version bytes, 9 cut ones 1 byte larger or smaller
(the flag, now coded for a cut image too; 7 bytes in all); round-trip too 20 test images
given a DNL segment (sequential, progressive, with restarts, arithmetic-coded, CMYK, gray,
odd sizes, 17x9, four lossless ones, separate scans, a nested pair), three sequences of them
(an image three times, it between two without, a lossless one twice), a photograph whose
Exif thumbnail, outer image or both have one, the progressive and the sequential one each
cut at six places, 25 damaged DNL segments (0, 1, 400, 863, 865, 2000 and 65535 lines, a
length of 6, moved after the last scan, given twice, a byte before it flipped, and one in an
image whose frame gives its height), 60 cut images on their side (the transposed photograph
and the 19 of each sampling, at three cuts each) and 19 of the 56 transposed photographs cut
in half; `./mk.sh check` over 10 of them (DNL images progressive, lossless, arithmetic-coded,
in an Exif thumbnail, a sequence, a nested pair; cut ones on their side): the same archives;
GCC and `make nofp` over 368 files, MinGW under wine over 73: the same archives; ASan and
UBSan over 71 files in two threads, 100 damaged copies each of a small progressive DNL image
and a cut one on its side, and the archives of a small DNL image, a cut progressive DNL one on
its side and a cut one on its side damaged at every byte (11,973 archives: 11,968 rejected, 5
decoded to the input): clean.

For version 21: the 308 files of version 20 round-trip and their version 20 archives decode,
all coded as by version 20 but for the version byte; round-trip too every cut point of five
small arithmetic-coded images (sequential, progressive, a restart each MCU row, gray, and
progressive 4:2:2 with a restart every 2 MCUs: 10,101 inputs, 8,950,238 bytes by version 20,
6,915,641 by version 21), the 292 arithmetic-coded test images each cut at three points, with
a byte flipped and with 16 bytes zeroed (1,460 inputs), and two progressive DNL ones cut after
their DNL segment; `./mk.sh check` over 13 of them (cut and damaged, sequential, progressive,
with restarts, CMYK, gray, a DNL image, a nested pair): the same archives; GCC and `make nofp`
over 550 files, MinGW under wine over 232: the same archives; ASan and UBSan over 235 files
in two threads, 100 damaged copies each of two small arithmetic-coded images, and the
archives of three cut or damaged ones damaged at every byte (10,056 archives: 10,052
rejected, 4 decoded to the input): clean.

For version 22: the 308 files of version 21 round-trip and their version 21 archives decode,
all coded as by version 21 but for the version byte and the 31 damaged ones (8,959,276 bytes
to 8,558,058, none larger; 123,937,628 to 123,536,410 in all); round-trip too the 120 and 27
damaged copies above, the 1,485 arithmetic-coded images of version 21 and 12 small damaged
copies of four small images with restart markers (Huffman- and arithmetic-coded, sequential
and progressive, a restart each MCU). GCC and no-FP builds give the same archives over 323
files (those, the damaged copies with gaps, every fifth file of version 21's GCC set and its
other set); ASan and UBSan over 142 files in two threads, the archives of three small copies
with gaps damaged at every byte (13,119 archives: 13,115 rejected, 4 decoded to the input)
and 100 damaged copies each of four small images (none wrong): clean; `./mk.sh check` over
14 damaged ones: the same.

For version 23: the 308 files of version 22 round-trip and their version 22 archives decode,
all coded as by version 22 but for the version byte and 6 damaged ones (123,536,410 bytes to
123,468,639: two cut 32,667 and 25,868 smaller, one 1 byte larger); its other checks ran on
version 24, which has all its code.

For version 24: the 308 files of version 23 round-trip and their version 23 archives decode,
all coded as by version 23 but for the version byte and 4 damaged progressive ones
(123,468,639 bytes to 123,453,000: 6,652, 4,646 and 4,342 smaller, one 1 byte larger); the
120 and 27 damaged copies above round-trip. GCC and no-FP builds give the same archives over
374 files (version 22's and 23's sets and 51 more, gaps in refinement scans among them) and
decode the release's to the input; ASan and UBSan over 160 files in two threads, the
archives of four small copies with gaps damaged at every byte (18,144 archives: 18,139
rejected, 5 decoded to the input) and 100 damaged copies each of five small images (none
wrong): clean. Its wine, every-cut and `./mk.sh check` runs were made on version 25.

For version 25: the 308 files of version 24 round-trip and their version 24 archives decode,
all coded as by version 24 but for the version byte and 5 damaged ones (123,453,000 bytes to
123,445,822: 5,694, 764, 673, 26 and 21 smaller); round-trip too the 120, 27 and 52 damaged
copies above, 16 copies of a 1024x768 4:2:0 image and 9 of a small CMYK one damaged as the
120, and the 42 with stray markers. GCC and no-FP builds give the same archives over 446
files (version 24's and 72 damaged copies with out-of-step scans, resynchronising gaps and
stray markers) and decode the release's to the input; MinGW under wine over 132: the same
archives; ASan and UBSan over 190 files in two threads, the archives of five small copies
with gaps damaged at every byte (four) and every seventh byte (a CMYK one whose gap resumes
with DC predictions: 25,977 archives, 25,968 rejected, 9 decoded to the input), and 100
damaged copies each of seven small images (none wrong): clean; every cut of 9 small images
(18,876 cuts): round-trip, every archive the size of version 24's; `./mk.sh check`: 28
damaged copies the same.

For version 26: the 308 files of version 25 round-trip and their version 25 archives decode,
148 coded smaller (123,434,763 bytes to 123,433,351), 2 one byte larger (a progressive image
with mozjpeg's script, a Canon raw file's preview); round-trip too, each copy smaller, the
120 damaged copies above (39,482,402 bytes to 39,481,153), the 52 and 27 damaged in several
places (25,663,764 to 25,662,813) and the 42 with stray markers (6,580,529 to 6,580,159).
GCC and no-FP builds give the same archives over 446 files and decode the release's to the
input; MinGW under wine over 132: the same archives; ASan and UBSan over 190 files in two
threads, the archives of five small copies with gaps damaged at every byte (four) and every
seventh byte (the CMYK one: 25,809 archives, 25,804 rejected, 5 decoded to the input), and
100 damaged copies each of seven small images (none wrong): clean; every cut of 9 small images
(18,876 cuts): round-trip, 15,467 archives other than version 25's, 12,990,662 bytes to
12,837,566 (a cut image's scan headers named); `./mk.sh check` over 37 damaged copies and
the corpus: the same.

For version 27: the 308 files of version 26 round-trip and their version 26 archives decode,
73 coded smaller (123,433,351 bytes to 123,431,906), 2 one byte larger (images with restart
markers: the fill decision); round-trip too 41 more (fill bytes before the restart markers
of every kind of scan, IJG tables of 16-bit values, ffmpeg's and Pillow's images: 1,003,239
to 974,271), the 120 damaged copies above (39,481,153 to 39,480,751), the 52 and 27 damaged
in several places (25,662,813 to 25,662,612) and the 42 with stray markers (6,580,159 to
6,580,071). GCC and no-FP builds give the same archives over 487 files and decode the
release's to the input; MinGW under wine over 173: the same archives; ASan and UBSan over
231 files in two threads, the archives of six small copies damaged at every byte (four with
gaps, two with fill bytes) and the CMYK one at every seventh byte (29,844 archives, 29,838
rejected, 6 decoded to the input), and 100 damaged copies each of seven small images (none
wrong): clean; every cut of 9 small images (18,876 cuts): round-trip, 4,990 archives other
than version 26's, 12,837,566 bytes to 12,823,614; `./mk.sh check` over 37 damaged copies,
the corpus and the 41: the same.

For version 28: the 308 files of version 27 round-trip and their version 27 archives decode,
each archive the size of version 27's (none has a profile with curves or tables of values);
round-trip too the 41 of version 27 (the same sizes), 15 images with profiles (3,944,673
bytes to 3,354,349, 11 smaller) and the 61 profiles of skcms's test set each in a 1 KB JPEG
(7,356,499 to 3,427,732, 45 smaller), none larger; the 120 damaged copies above, the 52 and
27 and the 42 with stray markers: the same archives. GCC and no-FP builds give the same
archives over 563 files and decode the release's to the input; MinGW under wine over 249:
the same archives (one compression exited with an error once, and gave the same archive on
the retry and in five more runs); ASan and UBSan over 307 files in two threads, the archives
of nine small copies damaged at every byte (four with gaps, two with fill bytes, three with
profiles: curves, v4 lutAtoB and lutBtoA, vcgt and ndin), two at every third byte (a lut8
profile, a lut16 one), one of 114 KB of lut8 and lut16 grids at every eleventh and a v4
profile of 61 KB at every 29th (51,687 archives, 51,679 rejected, 8 decoded to the input),
and 100 damaged copies each of eleven small images, four with profiles (none wrong): clean;
every cut of the 2 small images with profiles (13,867 cuts): round-trip, 1,188 archives
other than version 27's (the cuts inside scan data: an image cut inside its headers is
stored as raw bytes), 39,270,540 bytes to 36,533,865; `./mk.sh check` over 37 damaged
copies, the corpus, the 41 and the 76 with profiles: the same.

For version 29: the 308 files of version 28 round-trip and their version 28 archives decode,
192 archives smaller, 82 the same (lossless images, files without JPEG images), 34 larger
(123,431,906 bytes to 123,366,558): the film scan by 1,267, the DICOM file of 120 colour
frames by 315, `mma.jpg` by 170, a file of two small images by 18, and 30 lossless images
(SOF3, JPEG-LS, DICOM files of them) by 1 to 5 (`ctl`'s start, their headers'); round-trip
too the 117 of version 28 (7,756,352 bytes to 7,743,557, 113 smaller, a lossless one 1
larger); the 120 damaged copies above (39,480,751 bytes to 39,406,882), the 52 and 27
(25,662,612 to 25,617,505) and the 42 with stray markers (6,580,071 to 6,556,395): the same
parts, each smaller. GCC and no-FP builds give the same archives over 563 files and decode
the release's to the input; MinGW under wine over 249: the same archives (one compression
exited with an error once, and gave the same archive on the retry); ASan and UBSan over 307
files in two threads, the archives of version 28's 13 small copies damaged as there (50,946 archives, 50,937
rejected, 9 decoded to the input),
and 100 damaged copies each of the eleven small images: clean; every cut of the 2 small
images with profiles (13,867 cuts): round-trip, 7,038 archives other than version 28's
(those of cuts inside scan data: an image cut inside its headers is stored as raw bytes, which
the byte model codes as before), 36,533,865 bytes to 36,511,004; `./mk.sh check` over 37
damaged copies, the corpus, the 41 and the 76 with profiles: the same. The trainer writes
the same `prior.inc` again; `famtune` replays the dumps of a photograph twice in one file
(its second part rising all the way) to the codec's bits in each family.

For version 30: the 425 files of version 29 round-trip and their version 29 archives decode,
78 archives smaller, 346 the same, 1 larger (131,110,115 bytes to 131,104,716; the CMYK
photograph with a 557,536-byte profile in 9 chunks by 18); the 7 made for it (a known
profile in chunks, of another date or rendering intent, with one byte changed, with more
than an eighth changed, cut short) round-trip. GCC's no-FP build gives the same archives over
95 files (those with profiles, 6 of kj_test) and decodes the release's to the input; the
MinGW build under wine over 24: the same; ASan and UBSan over 80 files, the archives of 4
small images with known profiles damaged at every byte (6,063 archives: 6,056 rejected, 7
decoded to the input) and 100 damaged copies each of 4: clean; every cut of 2 small images
with known profiles (6,284 cuts): round-trip, the 1,188 archives of cuts inside scan data
smaller (5,498,725 bytes to 4,978,846 in all), the others the same; `./mk.sh check` over
90: the same.

For version 31: the version 30 archives of the 425 files decode to them, and their archives
are version 30's but for the version byte (one in each segment's header too); a small image
with Apple's Display P3 and its copy of another date round-trip, GCC's no-FP build gives the
same archives over them and 30 of the files with profiles, and ASan and UBSan over their
archives damaged at every byte (3,093 archives: 3,092 rejected, 1 decoded to the input) and
100 damaged copies of each: clean.

For version 32: the version 30 archives of the 425 files decode to them, and their version
32 archives round-trip; the ten photographs with XMP and five small images with a
wallpaper's XMP segment round-trip; GCC's no-FP build gives the same archives over 37 files
(the 6 with XMP and the 5 small images among them), MinGW under wine over 18, decoding the
release's; ASan and UBSan over the archives of two of the small images damaged at every
byte (8,718 archives: 8,717 rejected, 1 decoded to the input) and 100 damaged copies of
each: clean; `./mk.sh check` over 25: the same.

For version 33: the version 32 archives of the 425 files decode to them, and their version
33 archives round-trip, as do the 95 images with profiles' (their version 32 archives
decoding too); GCC's no-FP build gives the same archives over 44 files (the 30 whose
profile's ID is its MD5 among them), MinGW under wine over 20, decoding the release's; ASan
and UBSan over the archives of two small images whose profile's ID is its MD5 damaged at
every byte (4,836 archives: 4,834 rejected, 2 decoded to the input) and 100 damaged copies
of each: clean; every cut of those two (5,132 cuts): round-trip, 1,188 archives smaller
(2,909,758 bytes to 2,889,024 in all), the others the same; `./mk.sh check` over 25: the
same.

For version 34: the version 33 archives of the 425 files decode to them, and their version
34 archives round-trip, as do the 95 images with profiles' (their version 33 archives
decoding too); GCC's no-FP build gives the same archives over 79 files (the 64 images with
profiles that version 34 makes smaller among them), MinGW under wine over 20, decoding the
release's; ASan and UBSan over the archives of two small images with unknown profiles (one
of them HP's cut short) damaged at every byte (3,843 archives: 3,842 rejected, 1 decoded to
the input) and 100 damaged copies of each: clean; every cut of two small images with
unknown profiles (5,640 cuts): round-trip, 5,513 archives different (4,695,974 bytes to
1,394,876 in all: a cut profile is coded as bytes, now matched against the known ones), 23
of them larger; `./mk.sh check` over 25: the same.

For version 35: the version 34 archives of the 425 files decode to them, and their version
35 archives round-trip; GCC's no-FP build gives the same archives over 48 files (9 lossless
images of 3 components among them), MinGW under wine over 19 (7 of them), decoding the
release's; ASan and UBSan over the archives of two small RGB lossless images damaged at every
byte and every other byte (10,908 archives: all rejected) and 100 damaged copies of each:
clean; every cut of those two (15,859 cuts): round-trip, 14,173 archives different
(35,952,583 bytes to 35,610,530 in all), 2 of them larger; `./mk.sh check` over 25 (6 of
them): the same.

For version 36: the version 35 archives of the 425 files decode to them, and their version
36 archives round-trip; GCC's build and the no-FP build give the same archives over 48 files
(36 lossless images of 3 components among them), MinGW under wine over 19 (7 of them),
decoding the release's; ASan and UBSan round-trip 9 of them, and over the archives of two
small RGB lossless images damaged at every byte and every other byte (10,872 archives:
10,870 rejected, 2 harmless) and 100 damaged copies of each: clean; every cut of those two
(15,859 cuts): round-trip, 14,115 archives different (35,610,530 bytes to 35,557,171 in all),
3,638 of them larger (the cuts in the first third of the smaller image, by up to 11 bytes: the
corrections still learning); `./mk.sh check` over 25 (13 of them): the same. The record and
the reciprocal (after those checks, the same archives): the 145 lossless images' archives
those of the checked build, decompressing; the no-FP and ASan builds over 9 and wine over 2,
the same.

For version 37: the version 36 archives of the 425 files decode to them, and their version
37 archives round-trip; GCC's build and the no-FP build give the same archives over 48 files
(36 lossless images of 3 components among them), MinGW under wine over 19 (7 of them),
decoding the release's; ASan and UBSan round-trip 9 of them, and over the archives of two
small RGB lossless images damaged at every byte and every other byte (9,327 archives: 9,326
rejected, 1 harmless) and 100 damaged copies of each: clean; every cut of those two (15,859
cuts): round-trip, 14,181 archives different (35,557,171 bytes to 29,305,842 in all), none
larger; `./mk.sh check` over 25 (13 of them): the same. The no-FP build has no vector code,
so its archives are the plain error loops' (the same as the AVX2 ones').

For version 38: the version 37 archives of the 425 files decode to them, and their version
38 archives round-trip; GCC's build and the no-FP build (no vector code: the plain error
loops) give the same archives over 48 files, MinGW under wine over 19, decoding the
release's; ASan and UBSan round-trip 9 of them, and over the archives of two small RGB
lossless images damaged at every byte and every other byte (9,291 archives: 9,290 rejected,
1 harmless) and 100 damaged copies of each: clean; every cut of those two (15,859 cuts):
round-trip, 13,773 archives different (29,305,842 bytes to 28,665,092 in all), 407 of them
larger; `./mk.sh check` over 25 (13 of them): the same.

For version 39: the version 38 archives of the 425 files decode to them, and their version
39 archives round-trip; GCC's build and the no-FP build give the same archives over 48
files, MinGW under wine over 19 (one file failed at a first run and was the same run again,
as was the whole set at a second), decoding the release's; ASan and UBSan round-trip 9 of them,
and over the archives of the same two images damaged at every byte and every other byte
(9,201 archives: 9,199 rejected, 2 harmless) and 100 damaged copies of each: clean; every
cut of those two (15,859 cuts): round-trip, 13,595 archives different (28,665,092 bytes to
28,457,045 in all), 230 of them larger; `./mk.sh check` over 25 (13 of them): the same.

For version 40: the version 39 archives of the 478 files of the round-trip sets decode to
them, and their version 40 archives round-trip; GCC's build, the no-FP build and the plain
build (`-march=x86-64`: the scalar means) give the same archives over 60 files, MinGW under
wine over 23, decoding the release's; ASan and UBSan round-trip 17 of them, and over the
archives of two small JPEG images damaged at every byte (4,860 archives) and of a 660 x 550
gray one at every 20th (2,814): all rejected; 100 damaged copies of that one and of another
small one: clean; every cut of two small JPEG images (2,646 cuts): round-trip, 1,123 archives
different (629,124 bytes to 627,084 in all), 21 of them larger; `./mk.sh check` over 29 (12
of them coded differently): the same.

For version 41: the version 40 archives of the 478 files of the round-trip sets decode to
them, and their version 41 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 60 files, MinGW under wine over 23, decoding the
release's; ASan and UBSan round-trip 17 of them, and over the archives of two small JPEG
images damaged at every byte (4,851 archives: 4,850 rejected, 1 harmless, none decoded
wrong) and of a 660 x 550 gray one at every 20th (2,811): all rejected; 100 damaged copies
of that one and of another small one: clean; every cut of two small JPEG images (2,646
cuts): round-trip, 850 archives different (627,084 bytes to 626,527 in all), 318 of them
larger (all of the quality 30 image's); `./mk.sh check` over 29: the same.

For version 42: the version 41 archives of the 478 files of the round-trip sets decode to
them, and their version 42 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 60 files, MinGW under wine over 23, decoding the
release's; ASan and UBSan round-trip 17 of them, and over the archives of two small JPEG
images damaged at every byte (4,836 archives: 4,835 rejected, 1 harmless, none decoded
wrong) and of a 660 x 550 gray one at every 20th (2,808): all rejected; 100 damaged copies
of that one and of another small one: clean; every cut of two small JPEG images (2,646
cuts): round-trip, 939 archives different (626,527 bytes to 625,017 in all), 40 of them
larger; `./mk.sh check` over 29: the same.

For version 43: the version 42 archives of the 478 files of the round-trip sets decode to
them, and their version 43 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 60 files, MinGW under wine over 23, decoding the
release's; ASan and UBSan round-trip 17 of them, and over the archives of two small JPEG
images damaged at every byte (4,824 archives: 4,822 rejected, 2 harmless, none decoded
wrong) and of a 660 x 550 gray one at every 20th (2,811): all rejected; 100 damaged copies
of that one and of another small one: clean; every cut of two small JPEG images (2,646
cuts): round-trip, 1,148 archives different (625,017 bytes to 622,411 in all), 28 of them
larger; `./mk.sh check` over 29: the same.

For version 44: the version 43 archives of the 478 files of the round-trip sets decode to
them, and their version 44 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 60 files, MinGW under wine over 23, decoding the
release's; ASan and UBSan round-trip 17 of them, and over the archives of two small JPEG
images damaged at every byte (4,821 archives: 4,820 rejected, 1 harmless, none decoded
wrong) and of a 660 x 550 gray one at every 20th (2,811): all rejected; 100 damaged copies
of that one and of another small one: clean; every cut of two small JPEG images (2,646
cuts): round-trip, 476 archives different (622,411 bytes to 622,234 in all), 149 of them
larger (the smaller image's cuts 100 bytes more in all: its luma values' distance contexts
from a fit that has seen little); `./mk.sh check` over 29: the same.

For version 45: the version 44 archives of the 478 files of the round-trip sets decode to
them, and their version 45 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 60 files, MinGW under wine over 23, decoding the
release's; ASan and UBSan round-trip 17 of them; `./mk.sh check` over 29: the same. On the
build before the lossless scale was taken out again (its archives of these images the same):
over the archives of two small JPEG images damaged at every byte (4,806 archives: 4,804
rejected, 2 harmless, none decoded wrong) and of a 660 x 550 gray one at every 20th (2,805):
all rejected; 100 damaged copies of that one and of another small one: clean; every cut of
two small JPEG images (2,646 cuts): round-trip, 1,174 archives different (622,234 bytes to
622,964 in all), 769 of them larger (each of the 751 changed cuts of the 1,431-byte image at
quality 30, 1,702 bytes in all: the start learnt on photographs of higher quality); `famtune`
replays a photograph's `ac`, `ed` and `dc` dumps to the codec's bytes (23,572, 17,258 and
2,978); `./mk.sh prior 16` run again on the 63 photographs writes `prior45.inc` byte for byte.

For version 46: the version 45 archives of the 478 files of the round-trip sets decode to
them, and their version 46 archives round-trip; GCC's build, the no-FP build and the plain
build give the same archives over 62 files (two of them mosaics), MinGW under wine over 25,
decoding the release's; ASan and UBSan round-trip 19 of them; `./mk.sh check` over 31: the
same. Under ASan, the archives of two small JPEG images damaged at every byte (4,806
archives: 4,804 rejected, 2 harmless, none decoded wrong), of a 660 x 550 gray one at every
20th (2,805) and of a 12-bit lossless mosaic (12 rows of 1,758 samples, 2 components) at every
50th (1,371): all rejected; 100 damaged copies of that one, of the gray one and of another
small one: clean. Every cut of two small JPEG images (2,646 cuts): round-trip, the archives
as version 45's; every 7th cut of the mosaic (4,847): round-trip, 4,253 archives different
(50,992,315 bytes to 50,966,997 in all), 420 larger. `famtune` replays a photograph's `ac`,
`ed` and `dc` dumps to the codec's bytes (32,335, 27,712 and 5,310).

For version 47: the version 46 archives of the 478 files of the round-trip sets decode to
them, and their version 47 archives round-trip, of the same sizes; GCC's build, the no-FP
build and the plain build give the same archives over 65 files (three of them with a cut
thumbnail), MinGW under wine over 28, decoding the release's; ASan and UBSan round-trip 22
of them; `./mk.sh check` over 33: the same. Under ASan, the archives of two images with a cut
thumbnail damaged at every byte (568 bytes: 1,707 archives, 1,705 rejected, 2 harmless) and
at every 3rd (9,046 bytes: 9,051 archives, 9,050 rejected, 1 harmless), none decoded wrong;
100 damaged copies of each: clean. The 752 cut thumbnails and the photograph's 2,452 cuts
above: round-trip.

For version 48: the version 47 archives of the 478 files of the round-trip sets decode to
them, and their version 48 archives round-trip, of the same sizes; GCC's build, the no-FP
build and the plain build give the same archives over 66 files (one of them the 192 MP
image), MinGW under wine over 29, decoding the release's; ASan and UBSan round-trip 22 of
them and the 192 MP image; `./mk.sh check` over 33: the same. Under ASan, the archives of
two small images damaged at every byte (3,117 archives: 3,115 rejected, 2 harmless), none
decoded wrong. The large images above round-trip.

For version 49: the version 48 archives of the 478 files of the round-trip sets decode to
them, and their version 49 archives round-trip; the no-FP build and the plain build give the
same archives over 69 files (the corpus, the 33 sequences, three at other qualities); ASan
and UBSan round-trip three that take the new paths (the -1, 0, +2 EV bracket, the crop at
quality 90 then 95, the stereo pair); `./mk.sh check` over 36 (the corpus and those three):
the same. Under ASan, 40 damaged copies of that bracket compressed: none wrong.

For version 50: the version 49 archives of the 478 files of the round-trip sets decode to
them, and their version 50 archives round-trip; the no-FP build gives the release's archives
over 88 files (the corpus, the 33 sequences, three at other qualities, the seventeen clips,
the patch and ffmpeg's test source); ASan and UBSan round-trip eight that take the field
(foreman, bus, mobile at 4:2:2, the patch, park joy, the -1, 0, +2 EV bracket, an edited
pair, the burst); `./mk.sh check` over 38 (the corpus, that bracket, a photograph at quality
95, foreman, the patch, an edited pair): the same. Under ASan, the archive of three frames
of foreman (36,929 bytes, 40,146 in version 49) damaged at every 97th byte: 1,146 archives,
all rejected; 40 damaged copies of the frames compressed: none wrong.

For version 51: the version 50 archives of the 478 files of the round-trip sets decode to
them, and their version 51 archives round-trip (108,988 bytes smaller), as do the 146 of the
photograph sets; the no-FP build gives the release's archives over 72 files (the corpus, the
33 sequences, the cut images); ASan and UBSan round-trip 53 (the corpus, the sequences that
take the field or the tone curve, three clips, four 4:4:4 photographs); `./mk.sh check` over
38: the same. Under ASan, the archive of a 256x256 photograph at quality 90 (22,795 bytes)
damaged at every 23rd byte: 2,979 archives, all rejected.

For version 52: the version 51 archives of the 478 files of the round-trip sets decode to
them, and their version 52 archives round-trip (7 bytes larger); over the 968 other test
files with restart markers, the same; the no-FP build gives the release's archives over the
three restart-interval cases, their 33 cut copies and 24 damaged restart-marked images; ASan
and UBSan round-trip those 65, and 60 damaged copies of two of the cases; `./mk.sh check`
over 40 (the 38 and two of the cases): the same. Under ASan, the archive of the 451x300
mozjpeg file (13,202 bytes) damaged at every 13th byte: 3,051 archives, all rejected.

For version 53: the version 52 archives of the 478 files of the round-trip sets decode to
them, and their version 53 archives round-trip and are version 52's but for the version
byte (one per segment: a 19.7 MB DNG's seven); the 78 ASCII85 forms of six images, the
ReportLab PDF and pdftocairo's PostScript and EPS round-trip; the no-FP build gives the
release's archives over 54 of them, which ASan and UBSan round-trip; 120 damaged copies of
four of them (`test/damage.py input`, N=30) round-trip; under ASan, the archives of two
(1,319 and 413 bytes) damaged at every third byte: 1,740 archives, 1,738 rejected, 2
harmless; `./mk.sh check` over 40 (the 38 and version 52's two cases): the same.

For version 54: the version 53 archives of the 478 files of the round-trip sets decode to
them, and their version 54 archives round-trip and are version 53's but for the version
byte (the DNG's seven); the 32 C arrays of four images round-trip; the no-FP build gives
the release's archives over 18 of them and version 53's 54 ASCII85 files, which ASan and
UBSan round-trip, the ASCII85 ones' archives version 53's but for the version byte; 90
damaged copies of three arrays (`test/damage.py input`, N=30) round-trip; under ASan, the
archives of two (1,361 and 418 bytes) damaged at every third byte: 1,788 archives, 1,784
rejected, 4 harmless; `./mk.sh check` over the 40: the same.

For version 55: the version 54 archives of the 478 files of the round-trip sets decode to
them, and their version 55 archives round-trip, 26 of them other than version 54's but for the
version byte (321 bytes smaller in all: eight photographs in four pairs of one size 289, an
image with a nested one of its frame 72; the transform's field in TIFF strips and tiles and
motion JPEG, up to 9 bytes each); the 131 ASCII85, hex and C array files' archives are
version 54's but for the version byte and one byte more of one; the 63 pairs measured
above and 13 pairs of A10's round-trip; the no-FP build gives the release's archives over 80 files
(the 63, three of A10's and version 54's 14 text files), which ASan and UBSan round-trip; a
test build choosing transforms, crops and places at random among those the archive allows
(`PJ_CFZ`, not kept) round-trips 224 times under ASan and UBSan (228 choices; 18 small
pairs at 12 seeds, 8 others at 4); 80 damaged copies of four small pairs (`test/damage.py
input`, N=20) round-trip; under ASan, the archives of two (3,939 and 4,211 bytes: a 136x136
image and a crop of it, as such and rotated) damaged at every third byte: 8,157 archives, all
rejected; `./mk.sh check` over the 40: the same. Instructions (callgrind): A10 and A10 twice
as before (12,119 M and 16,487 M compressing); the 1000x750 photograph and its copy rotated
10.4 % more compressing (the test of the context, then taken) and 0.6 % fewer decompressing,
and a crop 2.4 % more and as many; the two crops of A10 with the portrait between them 43 %
more compressing
(2,916 M in `tmp_pick()`: the portrait's test against the first turned, which fails, and the
second's) and 0.8 % more decompressing.

For version 56: the version 55 archives of the 478 files of the round-trip sets decode to
them, and their version 56 archives round-trip and are version 55's but for the version byte
(the DNG's seven); so too the 19 clips' and version 55's 59 pairs'; the 48 gray pairs measured
above (the three 1000x750 photographs' 12 each, the two small ones' 6 each) and the 90 of five
of the corpus's images round-trip; the no-FP build gives the release's archives over 128 files
(the 48 and version 55's 80), which ASan and UBSan round-trip; a test build choosing
transforms, crops and places at random among those the archive allows (`PJ_CFZ`, not kept)
round-trips 176 times under ASan and UBSan (164 choices; the 12 small pairs at 12 seeds, 8
others at 4); 80 damaged copies of four small pairs (`test/damage.py input`, N=20)
round-trip; under ASan, the archives of two (4,247 and 3,036 bytes) damaged at every third
byte: 7,290 archives, all rejected; `./mk.sh check` over the 40: the same. Instructions
(callgrind; version 55's, now): A10 as before; A10 and its gray copy rotated 90 degrees
17,239 M to 17,476 M compressing (+1.4 %: the transforms' test, then the context's) and
16,384 M to 16,333 M decompressing, as it is 17,397 M to 17,498 M and 16,451 M to 16,331 M
(the luma's blocks rather than its pixels resampled); the 1000x750 photograph and its gray
copy rotated 4,011 M to 4,216 M (+5.1 %) and 3,841 M to 3,822 M, cut to 333x222 2,432 M to
2,461 M and as many; with its colour copy rotated as before.

For version 57: the version 56 archives of the 478 files of the round-trip sets decode to
them, and their version 57 archives round-trip and are version 56's but for the version byte
(the DNG's seven); so too the 19 clips', version 55's 59 pairs' and version 56's 48 gray
pairs'; the nine web size sets measured above and the camera's four round-trip; the no-FP
build gives the release's archives over 133 files (version 56's 128, the three 400x300 sets,
the 1600x1200 one and A10's), which ASan and UBSan round-trip; 80 damaged copies of four
small sets (`test/damage.py input`, N=20: two of the 400x300 sets, and two of 160x120, 80x60
and 120x90 sizes of a photograph, in name order) round-trip; under ASan, the archives of the
two 160x120 sets (10,253 and 10,186 bytes, 811 and 816 smaller) damaged at every 13th byte:
4,725 archives, all rejected; `./mk.sh check` over the 40: the same. Peak memory as before
(big_420's sizes 184 MB compressing; the 1600x1200 one's 72 MB to 76 MB). Instructions
(callgrind; version 56's, now): A10 alone and the 1000x750 photograph with its gray copy
rotated as before; the 1600x1200 one's sizes 15,103 M to 16,122 M compressing (+6.7 %: more of
the sizes take a context) and 14,223 M to 14,716 M decompressing
(+3.5 %); A10's 19,670 M to 19,870 M (+1.0 %) and 18,528 M to 18,684 M (+0.8 %); the two
400x300 sets 2.9 % and 3.2 % more compressing, 0.9 % and 1.6 % more decompressing.

For version 58: the version 57 archives of the 478 files of the round-trip sets decode to
them, and their version 58 archives round-trip and are version 57's but for the version byte,
but four: a CR2's 1 byte larger (an image of another shape than the one kept: the rectangle's
flag), two TIFFs' and a file of eight JPEG images of as many bytes; the 19 clips' and the 107
pairs of versions 55 and 56 are version 57's but for the version byte, but two crops' (the
flag: 1 byte more and as many); the sets measured above round-trip; the no-FP build gives the
release's archives over 138 files (version 57's 133 and the 600x400, 480x360, 320x240,
160x120 and 144x96 photographs' sets with crops), which ASan and UBSan round-trip; a test
build choosing rectangles at random (`PJ_KSFZ`, not kept: the whole kept part, the centred
rectangle or any, and taken whatever its test) round-trips 88 times under ASan and UBSan (95
rectangles; 11 small sets at 8 seeds); 80 damaged copies of four of those sets
(`test/damage.py input`, N=20) round-trip; under ASan, the archives of the two smallest
(7,705 and 8,417 bytes) damaged at every 13th byte: 3,729 archives, all rejected; `./mk.sh
check` over the 40: the same. Peak memory as before (the 3000x2000 photograph's sizes 105 MB
to 108 MB compressing). Instructions (callgrind; version 57's, now): A10 as before; the
3000x2000 photograph's sizes 35,681 M to 36,886 M compressing (+3.4 %) and 32,355 M to 32,830
M decompressing (+1.5 %); A10's 19,870 M to 20,156 M (+1.4 %) and 18,684 M to 18,762 M
(+0.4 %); the 480x360 one's 2,522 M to 2,731 M (+8.3 %) and 2,342 M to 2,398 M (+2.4 %); the
400x300 one's 1,744 M to 1,778 M (+2.0 %) and 1,593 M to 1,599 M (+0.4 %): the rectangles'
test, and the parts that take them.

For version 59: the version 58 archives of the 478 files of the round-trip sets decode to
them, and their version 59 archives round-trip and are version 58's but for the version byte,
but a DNG's, of as many bytes; the 19 clips' and the 107 pairs of versions 55 and 56 are
version 58's but for the version byte; the sets measured above round-trip; the no-FP build
gives the release's archives over 145 files (version 58's 138, two small photographs' sizes
with their squares, two of the web uploads' sets and three sets' first two images), which
ASan and UBSan round-trip; a test build choosing rectangles at random (`PJ_KSFZ`, not kept:
half of them past the kept part's edges, up to 4 times its size, around it or overlapping it,
and taken whatever its test) round-trips 136 times under ASan and UBSan (127 rectangles; 17
small sets at 8 seeds); 80 damaged copies of four small sets (`test/damage.py input`, N=20:
the 240x180 and 200x150 photographs' with their squares first, a 400x300 one's sizes and the
960x640 one's square and first size) round-trip; under ASan, the 200x150 one's archive
(16,173 bytes, 1,470 smaller) damaged at every 13th byte: 3,738 archives, all rejected;
`./mk.sh check` over the 40: the same. Peak memory as before. Instructions (callgrind;
version 58's, now): A10 and the 3000x2000 photograph's sizes as before; the 400x300 one's
sizes 1,504 M to 1,599 M compressing (+6.3 %) and 1,391 M to 1,418 M decompressing (+1.9 %);
the 800x600 one's 6,324 M to 6,419 M (+1.5 %) and 5,973 M to 6,000 M (+0.4 %); the 600x800
one's 3,353 M to 3,432 M (+2.4 %) and 3,110 M to 3,121 M (+0.4 %): the thumbnails and the
scene test, the rectangle's test, and the sizes that take a rectangle around the square.

For version 60: the version 59 archives of the 478 files of the round-trip sets decode to
them, and their version 60 archives round-trip and are version 59's but for the version byte,
but a DNG's, of as many bytes; the 19 clips' and the 107 pairs of versions 55 and 56 are
version 59's but for the version byte; the web uploads' sets and clips (41) round-trip, as do
the copies' sets and an email of three photographs. (Those ran first on version 60 as first
committed, with deflate streams recoded, its row; without them the 478 files', the clips',
the pairs' and the web sets' archives are that build's, byte for byte, checked again.) ZIP and
gzip files of photographs round-trip, as bytes; that build's archive of a ZIP with a deflate
part is rejected (encoding 7: a corrupt stream); the no-FP build gives the release's archives
over 35 files (ZIP, gzip and tar files of photographs, the 14.7 MB ZIP, the copies' sets,
versions 56 to 59's sets), which ASan and UBSan round-trip; 60 damaged copies of three small inputs
(`test/damage.py input`, N=20: a ZIP of a 320x240 and a 64x48 photograph that Info-ZIP's zip
-1 wrote, the 320x240 one after a 60x43 one, a copies' set) round-trip; under ASan, the pair's
archive (13,688 bytes) damaged at every 13th byte: 3,162 archives, all rejected; `./mk.sh check` over 46
files (version 59's 40, three ZIP and gzip files, the copies' sets): the same. Peak memory as
before (A10 118 MB compressing, 116 MB decompressing; the three photographs' tar.gz 95 MB and
94 MB). Instructions (callgrind; version 59's, now): A10 as before; three small photographs
(81,756 bytes) 1,599 M to 1,602 M compressing (+0.2 %: the look-ahead), decompressing as
before.

For version 61: the version 60 archives of the 478 files of the round-trip sets decode to
them, and their version 61 archives round-trip and are version 60's but for the version byte,
but the 14 with profiles of grids after one of their shape (12 smaller, PrintOpen's 583 bytes
larger, Upper_Right's of as many bytes) and a DNG's, of as many bytes; the web uploads' sets
and clips (41), the 19 clips, the 107 pairs and 23 other files (the copies' sets; tar, ZIP and
gzip files) round-trip, their archives version 60's but for the version byte; the 79 inputs
with profiles (Skia's 61 and 18 others) round-trip, and the no-FP build gives the release's
archives of them, which ASan and UBSan round-trip; 80 damaged copies of three such inputs
(`test/damage.py input`: Skia's Upper_Left profile, 7,460 bytes of A2B and B2A grids, an
intent's after another's of its kind, in a 1 KB JPEG, N=40; libjpeg-turbo's CMYK test profile
in a 1 KB JPEG and DisplayCAL's, whose A2B grids are copies, N=20) round-trip; under ASan, the
first's archive (1,118 bytes) damaged at every byte: 3,357 archives, 3,356 rejected, one
harmless; `./mk.sh check` over 46 files (version 60's): the same. Peak memory as before
(X-Rite's 201 MB compressing, 193 MB decompressing). Instructions (callgrind; version 60's,
now): X-Rite's 25,745 M to 23,991 M compressing (-6.8 %) and 27,038 M to 25,073 M
decompressing (-7.3 %: its copied grids pass the byte model by), ColorLogic's 14,885 M to
16,900 M (+13.5 %) and 15,564 M to 17,579 M (+12.9 %: twice the predictors and their error
sums), the CMYK photograph's 13,108 M to 13,477 M (+2.8 %) and 12,961 M to 13,331 M (+2.9 %).

For version 62: the version 61 archives of the 478 files of the round-trip sets decode to
them, and their version 62 archives round-trip and are version 61's but for the version
byte (a segmented DNG's, at each segment's); the web uploads' sets and clips (41), the 19
clips, the 107 pairs and 23 other files (the copies' sets; tar, ZIP and gzip files)
round-trip, their archives version 61's but for the version byte; 20 inputs with C2PA-like
stores or thumbnails (the round-trip sets' 13 with thumbnails, the 3840x2160 photograph's
three copies and the 3840x2560 one's, A10's copies with a thumbnail over five segments and
with two over segments of 3,000 bytes, the 400x300 copy's with one and with two) round-trip,
and the no-FP build gives the release's archives of them, which ASan and UBSan round-trip;
160 damaged copies of four inputs with thumbnails over segments (`test/damage.py input`,
N=40: a 160x120 copy with a 96x72 thumbnail over 400-byte segments and one with two 80x60
thumbnails over 300-byte segments, the store's box with an XLBox, under ASan; A10's with its
320x240 thumbnail over five segments and the 400x300 copy's with a 200x150 one, release)
round-trip; under ASan, the first's archive (5,914 bytes) damaged at every byte: 17,745
archives, 17,744 rejected, one harmless; the second's (5,960 bytes) at every other byte:
8,943 archives, all rejected; `./mk.sh check` over 49 files (version 61's 46 and three C2PA
copies): the same.
Peak memory: the 3840x2160 photograph with its 1024x576 thumbnail over two segments 273 MB
to 288 MB compressing and 263 MB to 276 MB decompressing (the thumbnail decoded with the image
kept); instructions (callgrind, version 61's, now): A10's copy with a thumbnail over five
segments 3,461 M to 3,592 M compressing (+3.8 %) and 3,284 M to 3,395 M decompressing
(+3.4 %), the 400x300 copy's 529 M to 586 M (+10.8 %) and 496 M to 544 M (+9.6 %: the
thumbnail recoded, with the image kept as context, rather than coded as bytes), A10 with an
Exif and a JFXX thumbnail the same.

For version 63: the version 62 archives of the 478 files of the round-trip sets decode to
them, and their version 63 archives round-trip, version 62's but for the version byte and one
byte more for a file whose APP1 segments hold three '/' after `="` or `>`; the web uploads'
sets and clips (41), the 19 clips, the 107 pairs and 23 other files round-trip, their archives
version 62's but for the version byte; 28 inputs (version 62's 20, its two 160x120 copies with
thumbnails over segments, A10's copies with the blurred background and with the xmpGImg
thumbnail, the 240x180 one, and three of 160x120 copies: one with its photograph in six
Extended XMP chunks of 1,500 bytes, one with an xmpGImg thumbnail, one holding a 96x72 image in
one line) round-trip,
and the no-FP build gives the release's archives of them, which ASan and UBSan round-trip;
120 damaged copies of the three 160x120 copies (`test/damage.py input`, N=40, under ASan) and
80 of A10's with the blurred background and with the xmpGImg thumbnail (release) round-trip;
under ASan, the first's archive (6,701 bytes) damaged at every byte: 20,106 archives, all
rejected; the second's (6,258 bytes) at every other byte: 9,390 archives, all rejected;
`./mk.sh check` over 53 files (version 62's 49 and four with images in their XMP): the same.
Peak memory: A10 with the blurred background 122 MB to 128 MB compressing and 120 MB to 125 MB
decompressing; with the xmpGImg thumbnail 50 MB to 41 MB and 48 MB to 39 MB (the byte model's
tables sized for fewer bytes); instructions (callgrind, version 62's, now): A10 with the blurred
background 3,688 M to 5,429 M compressing (+47 %) and 3,734 M to 5,071 M decompressing (+36 %:
the 1152x864 photograph coded as an image rather than its text as bytes), with the xmpGImg
thumbnail 3,151 M to 3,288 M (+4.3 %) and 3,048 M to 3,137 M (+2.9 %), the 240x180 copy 223 M to
284 M (+27 %) and 217 M to 251 M (+16 %); the 400x300 C2PA copy and A10 with an Exif and a JFXX
thumbnail the same.

For version 64: the version 63 archives of the 478 files of the round-trip sets decode to
them, and their version 64 archives round-trip, version 63's but for the version byte and 24
bytes more over 37 files (the flag of a resized part's curve, one byte or two each, one byte
less for one); the web uploads' sets and clips (41) round-trip, 21 bytes more over 20 of them,
the 19 clips and the 107 pairs, their archives version 63's but for the version byte, and the
23 other files, 9 bytes more over 8; 36 inputs (version 63's 28, A10 with its log, inverted,
gamma 2.2 at 576x432 and local gain maps, two 320x240 copies with 160x120 ones and 400x300
copies with 200x150 and 100x75 ones) round-trip, and the no-FP build gives the release's archives of them, which ASan
and UBSan round-trip; 80 damaged copies of the 320x240 copies with their log and inverted maps
(`test/damage.py input`, N=40, under ASan) and 80 of A10's with its log and local maps (release)
round-trip; under ASan, the first's archive (21,976 bytes) damaged at every 5th byte: 13,191
archives, all rejected; the second's (21,387 bytes) at every 7th: 9,171 archives, all
rejected; `./mk.sh check` over 56 files (version 63's 53, A10 with its log and inverted maps,
the 320x240 copy with its log map): the same.
Peak memory and instructions (callgrind, version 63's, now): A10 with its log map 54.4 MB to
54.5 MB compressing and 52.9 MB to 53.2 MB decompressing, 3,757 M to 3,778 M (+0.5 %) and
3,571 M to 3,578 M (+0.2 %); the 3840x2160 photograph with its local map 127.1 MB to 127.3 MB
and 125.3 MB to 125.4 MB, 17,744 M to 17,829 M (+0.5 %) and 17,108 M to 17,166 M (+0.3 %); the
400x300 C2PA copy 586 M to 590 M (+0.6 %) compressing, decompressing the same; A10 with an Exif
and a JFXX thumbnail the same.

For version 65: the version 64 archives of the 478 files of the round-trip sets decode to
them, and their version 65 archives round-trip, version 64's but for the version byte and five
files: a nested-image test 1,129 bytes to 712, a DICOM file's 120 colour frames 2,762,958 to
2,741,980, a clip and a DNG file of the same size, one file 1 byte more (136,399,499 to
136,378,105 in all); version 55's and 56's 107 pairs round-trip, 89 smaller (8,866,164 to
8,653,280 in all) and four 4:2:0 copies turned 90 or 270 degrees 1 byte more; the web uploads'
sets and clips (41) round-trip, the clip of a still photograph 41,425 to 33,634, akiyo and news
1 byte more, the rest version 64's but for the version byte, and the 23 other files the same; 44
inputs (version 64's 36, A10 twice, with a copy whose Exif changed, progressive twice, its gray
copy twice, an 800x600 crop of it three times, a 400x300 photograph three times, the DICOM file
and the nested-image test) round-trip, and the no-FP build gives the release's archives of them,
which ASan and UBSan round-trip; 80 damaged copies of the 400x300 photograph three times and of
a 4:2:0 pair turned 90 degrees (`test/damage.py input`, N=40, under ASan) and 80 of A10 with its
rotated copy and of the still photograph's clip (release) round-trip; under ASan, a pair's
archive (1,882 bytes) damaged at every byte: 5,649 archives, all rejected; the 400x300
photograph three times' (18,808 bytes) at every 11th: 5,133 archives, all rejected;
`./mk.sh check` over 59 files (version 64's 56, the photograph three times, a pair, the still
photograph's clip): the same.
Peak memory and instructions (callgrind, version 64's, now): A10 twice 135.9 MB to 136.0 MB
compressing and 128.4 MB to 128.1 MB decompressing, 23,957 M to 12,912 M (-46 %) and 22,489 M to
11,760 M (-48 %); with its copy rotated 90 degrees 23,939 M to 12,893 M and 22,504 M to 11,774 M;
the still photograph's clip 53.2 MB to 47.1 MB and 49.3 MB to 43.7 MB, 30,165 M to 5,127 M and
26,088 M to 1,616 M (3.7 s to 0.2 s); akiyo and A10 alone the same.

For version 66: the version 65 archives of the 478 files of the round-trip sets decode to
them, and their version 66 archives round-trip (136,378,105 bytes to 136,336,807: 316 differ,
288 smaller, 23 of the same size, 5 larger); version 55's and 56's 107 pairs round-trip, all
smaller (8,653,280 to 8,645,058); the web uploads' sets and clips (41) round-trip, 21,940,039
to 21,931,687, three clips larger (akiyo +11, container +8, park_joy +199); the 19 clips
10,622,245 to 10,619,884; the 23 other files round-trip, 19 smaller; version 65's 44 inputs
round-trip, and the no-FP build gives the release's archives of them, which ASan and UBSan
round-trip; 80 damaged copies of the 400x300 photograph three times and of a 2 KB photograph
(`test/damage.py input`, N=40, under ASan) and 80 of A10 turned 90 degrees and of a 4:2:0
photograph (release) round-trip; under ASan, the 2 KB photograph's archive (2,368 bytes)
damaged at every byte: 7,107 archives, 7,106 rejected, one decoding exactly; `./mk.sh check`
over version 65's 59 files: the same.
Peak memory and instructions (callgrind, version 65's, now): A10 121.3 MB to 121.1 MB
compressing and 119.3 MB to 119.2 MB decompressing, 12,091 M to 12,106 M (+0.12 %) and
11,501 M to 11,509 M (+0.07 %); a large gray photograph 87.6 MB to 87.5 MB and 84.0 MB to
84.2 MB, 28,538 M to 28,561 M (+0.08 %) and 27,660 M to 27,696 M (+0.13 %).

For version 67: the version 66 archives of the 478 files of the round-trip sets decode to
them, and their version 67 archives round-trip (136,336,807 bytes to 136,279,714: 316 differ,
220 smaller, 63 of the same size, 33 larger); version 55's and 56's 107 pairs round-trip
(8,645,058 to 8,641,464, 89 smaller, 9 larger); the web uploads' sets and clips (41)
round-trip, 21,931,687 to 21,922,244, one larger (+10); the 19 clips 10,619,884 to
10,614,964, all smaller; the 23 other files round-trip, 19 smaller; version 65's 44 inputs
round-trip, and the no-FP build gives the release's archives of them, which ASan and UBSan
round-trip; 80 damaged copies of the 400x300 photograph three times and of a 2 KB photograph
(`test/damage.py input`, N=40, under ASan) and 80 of A10 turned 90 degrees and of a 4:2:0
photograph (release) round-trip; under ASan, the 2 KB photograph's archive (2,369 bytes)
damaged at every byte: 7,110 archives, 7,108 rejected, two decoding exactly; `./mk.sh check`
over version 65's 59 files: the same.
Peak memory and instructions (callgrind, version 66's, now): A10 121.2 MB to 121.4 MB
compressing and 119.2 MB to 119.4 MB decompressing, 12,106 M to 12,129 M (+0.19 %) and
11,509 M to 11,536 M (+0.24 %); a large gray photograph 87.6 MB to 87.5 MB and 84.1 MB to
84.3 MB, 28,561 M to 28,681 M (+0.42 %) and 27,696 M to 27,851 M (+0.56 %).

For version 68: the version 67 archives of the 478 files of the round-trip sets decode to
them, and their version 68 archives round-trip (136,279,714 bytes to 136,233,218: 317 differ,
188 smaller, 8 of the same size, 121 larger); version 55's and 56's 107 pairs round-trip
(8,641,464 to 8,632,681, 85 smaller, 21 larger); the web uploads' sets and clips (41)
round-trip, 21,922,244 to 21,909,697, five larger (a clip +64); the 19 clips 10,614,964 to
10,608,685, two larger; the 23 other files round-trip, 19 smaller; version 65's 44 inputs
round-trip, and the no-FP build gives the release's archives of them, which ASan and UBSan
round-trip; 80 damaged copies of the 400x300 photograph three times and of a 2 KB photograph
(`test/damage.py input`, N=40, under ASan) and 80 of A10 turned 90 degrees and of a 4:2:0
photograph (release) round-trip; under ASan, the 2 KB photograph's archive (2,375 bytes)
damaged at every byte: 7,128 archives, all rejected; `./mk.sh check` over version 65's 59
files: the same.
Peak memory and instructions (callgrind, version 67's, now): A10 121.3 MB to 122.5 MB
compressing and 119.4 MB to 120.4 MB decompressing, 12,129 M to 12,248 M (+0.98 %) and
11,536 M to 11,633 M (+0.84 %); a large gray photograph 87.5 MB to 85.6 MB and 84.3 MB to
82.1 MB, 28,681 M to 28,906 M (+0.78 %) and 27,851 M to 28,036 M (+0.66 %).

For version 69: the version 68 archives of the 478 files of the round-trip sets decode to
them, and their version 69 archives round-trip (136,233,218 bytes to 136,210,822: 268 differ,
166 smaller, 102 larger); version 55's and 56's 107 pairs round-trip (8,632,681 to
8,631,298, 79 smaller, 22 larger); the web uploads' sets and clips (41) round-trip,
21,909,697 to 21,907,543, nine larger (a clip +15); the 19 clips 10,608,685 to 10,607,537,
two larger; the 23 other files round-trip, 16 smaller; version 65's 44 inputs round-trip,
and the no-FP build gives the release's archives of them, which ASan and UBSan round-trip;
80 damaged copies of the 400x300 photograph three times and of a 2 KB photograph
(`test/damage.py input`, N=40, under ASan) and 80 of A10 turned 90 degrees and of a 4:2:0
photograph (release) round-trip; under ASan, the 2 KB photograph's archive (2,373 bytes)
damaged at every byte: 7,122 archives, all rejected; `./mk.sh check` over version 65's 59
files: the same.
Peak memory and instructions (callgrind, version 68's, now): A10 122.4 MB to 122.7 MB
compressing and 120.6 MB to 120.9 MB decompressing, 12,248 M to 12,254 M (+0.05 %) and
11,633 M to 11,640 M (+0.06 %); a large gray photograph 85.6 MB to 85.8 MB and 82.2 MB to
82.5 MB, 28,906 M to 28,959 M (+0.18 %) and 28,036 M to 28,087 M (+0.18 %).

For version 70: the version 70 archives of the 478 files of the round-trip sets round-trip
(136,210,822 bytes to 136,121,434: 440 differ, 212 smaller, 228 larger), and the build
without the version tests (the next commit) writes the same archives and decodes them;
version 69's archives of them are refused, each named ("an archive of version 69, level
3"); version 55's and 56's 107 pairs round-trip (8,631,298 to 8,607,142, each smaller); the
web uploads' sets and clips (41) round-trip, 21,907,543 to 21,851,008, eight larger; the 19
clips 10,607,537 to 10,578,222, five larger; the 23 other files round-trip, 19 smaller;
version 65's 44 inputs round-trip, and the no-FP build gives the release's archives of them,
which ASan and UBSan round-trip; 80 damaged copies of the 400x300 photograph three times and
of a 2 KB photograph (`test/damage.py input`, N=40, under ASan) and 80 of A10 turned 90
degrees and of a 4:2:0 photograph (release) round-trip; under ASan, the 2 KB photograph's
archive (2,360 bytes) damaged at every byte: 7,083 archives, all rejected; `./mk.sh check` over version 65's 59 files: the same; `./mk.sh prior 16` run
again on the 63 photographs writes `prior.inc` byte for byte; `famtune` replays a
photograph's `ac`, `ed`, `dc`, `nz` and `ne` dumps to the codec's bytes (651, 3,568, 1,308,
850 and 1,830).
Peak memory and instructions (callgrind, version 69's, now): A10 122.7 MB to 119.3 MB
compressing and 120.9 MB to 117.5 MB decompressing, 12,254 M to 12,317 M (+0.51 %) and
11,640 M to 11,725 M (+0.73 %); a large gray photograph 85.9 MB to 82.2 MB and 82.5 MB to
79.0 MB, 28,959 M to 29,065 M (+0.37 %) and 28,087 M to 28,202 M (+0.41 %).

For version 71: the version 71 archives of the 478 files of the round-trip sets round-trip
(136,121,434 bytes to 135,937,121: 393 differ, 333 smaller, 60 larger); version 70's archives
of them are refused, each named ("an archive of version 70, level 3"); version 55's and 56's
107 pairs round-trip (8,607,142 to 8,596,711, 17 larger by 1 to 5 bytes); the web uploads'
sets and clips (41) round-trip, 21,851,008 to 21,823,521, three larger; the 19 clips
10,578,222 to 10,565,575, each smaller; the 23 other files round-trip (22,922,710 to
22,894,178), none larger; version 65's 44 inputs round-trip, and the no-FP build gives the
release's archives of them, which ASan and UBSan round-trip; 80 damaged copies of the 400x300
photograph three times and of a 2 KB photograph (`test/damage.py input`, N=40, under ASan) and
80 of A10 turned 90 degrees and of a 4:2:0 photograph (release) round-trip; under ASan, the
2 KB photograph's archive (2,359 bytes) damaged at every byte: 7,080 archives, all rejected;
`./mk.sh check` over version 65's 59 files: the same; `./mk.sh prior 16` run again on the 63
photographs writes `prior.inc` byte for byte; `famtune` replays a photograph's `ac`, `ed`,
`dc`, `nz` and `ne` dumps to the codec's bytes (649, 3,563, 1,305, 850 and 1,830). These ran
on the build that reads the rates and weights by slot from tables, except the sanitizers' and
the no-FP builds' archives, `mk.sh check`, `mk.sh prior` and `famtune`, run on the build with
the classes at compile time and the four first mixers fused, which writes the first build's
archives of the 137 tuning and held-out photographs.
Peak memory and instructions (callgrind, version 70's, now): A10 119.1 MB to 119.3 MB
compressing and 117.3 MB to 117.4 MB decompressing, 12,284 M to 12,431 M (+1.20 %) and
11,682 M to 11,812 M (+1.11 %); a large gray photograph 82.3 MB to 82.3 MB and 78.9 MB to
79.0 MB, 28,912 M to 29,064 M (+0.53 %) and 28,061 M to 28,194 M (+0.47 %).
