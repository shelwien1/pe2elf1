# pjpg: streaming plan

Done, S0 to S7 (§8; what differs from the text is in §11). Sources as of archive version
149 (`pjpg.cpp`, `coro.inc`; since S5 `index.inc`). Numbers: 4 CPUs, 16 GB, `-t` default. §1 is
what there was before S1.

Goal: memory that does not grow with the input or the output; output on disk while the run goes
on. The input is scanned once by a pass of its own that keeps positions only; coding then
streams.

## 1. What pjpg does now

**Input.** Not read whole where it is a plain file of 16 MB or more in a 64-bit build: mapped
(`map_file()`), its pages the system's to drop. Read whole into memory otherwise: a file under
16 MB, a pipe, any file in a 32-bit build.

**Output.** Held in memory whole, `c` and `d` alike (`Job::out`, moved to `Tail`). `write_file()`
runs at the end of `main1()`: `OUT.pjpg-PID` made, written, renamed `OUT`. So yes, the file is
made only at the end, and an `OUT` that cannot be written is found out only then.

| Run | Input | Output | Private memory, peak | First output byte |
|---|---|---|---|---|
| `c` | 608 MB (24 pieces of random bytes, 24 photographs), mapped | 607 MB | 610 MB | 8.3 s of 8.5 |
| `c -` | the same by a pipe | 607 MB | 1,185 MB | 8.3 s of 8.6 |
| `d` | its archive | 608 MB | 593 MB | 3.4 s of 3.6 |
| `c` | the same + 60 MB of it again (a copy found) | 607 MB | 1,174 MB | 9.5 s of 9.8 |
| `c` | 12 photographs, 32.7 MB | 25.2 MB | 512 MB | 23.0 s of 23.0 |
| `d` | its archive | 32.7 MB | 410 MB | 25.2 s of 25.2 |

The last two rows are the models and planes of four threads, about 120 MB a thread compressing
and 95 decompressing: streaming does not lower those. It removes what is on top of them, which
grows with the file.

**Passes.** There is an input scan already, before any coding, and it keeps mostly positions
(cuts, copies, images). But each part of it walks the whole input for itself. The 608 MB file
with memory capped at 200 MB (a cgroup), bytes read from disk by the end of each part:

| Part | Whole-input reads | Total so far |
|---|---|---|
| Ogg pages, SQLite databases (`pj_ogg_find()`, `pj_sql_find()`) | 2.0 | 2.0 |
| copies (`pj_dedup()`) | 2.0 | 4.0 |
| segments (`pj_segments()`) | 3.0 | 7.0 |
| finer cuts (`seg_fine()`) | 3.0 | 10.0 |
| images for later segments (`ref_scan()`) | 0.9 | 10.9 |

A file larger than memory is thus read from disk 11 times before the first byte is coded (from
the page cache the scan takes 3.2 s for the 608 MB, 0.6 s of 22.4 for the photographs). This run
was then killed for memory while coding, by the output it held.

## 2. What needs the whole input or output, and the way out

| Needs | Where | Way out |
|---|---|---|
| whole output, `c` | `Job::out`, `Tail`: archives kept because their lengths come first in the segment table | the table left empty and filled in by a seek at the end (its fields have fixed width, the number of segments is known before coding) |
| whole output, `d` | `Job::out`, `Tail` | each segment written straight to its place: the table gives every output length |
| earlier output, `d` | an earlier image parsed again (`out_copy()`, `Pool::seg_read()`), copies (`dup_pieces()`) | read back from the output file |
| second copy of the input | `rest` in `compress_dup()`, `compress_sql()`, `compress()` | a list of extents over the input |
| whole `rest`, `d` | `decompress_sql()`, `decompress_ogg()`: their table is at the end of `rest` | `rest` to a temporary file, then put back in one pass |
| a run's end before its start | version 117's trial choices, put after a run's first six bytes (`run()`) | a segment written when it is done, not before; §7 for a run of any length (S7: at its end) |
| an earlier image, `c` | `ref_ptr()`: a pointer into the input | the mapping, by position (as now) |
| whole-input CRC-32 | the frames of copies, SQLite and Ogg | from the scan |
| "stored if not smaller" | each segment; the whole input | a segment: decided when done, before it is written. The input: at the end, the file rewritten from the input |
| archive and output, `-y`, `t` | `main1()` | segment by segment, compared with the input as it comes out |

Nothing in the list needs a format change as long as `OUT` is a file that can be sought in,
which it always is (`-` is refused; devices and pipes: §5).

## 3. Pass 1: the index

One walk over the input, in slabs of 64 MB: all the parts of today's scan run on one slab, while
it is in memory, before the next is touched. What stays after a slab is positions only:

| Kept | Size |
|---|---|
| copies: a hash for each 4 KB window, their table, its filter (freed after the pass) | about 8 MB per GB of input |
| copies found: place, length, source | 24 bytes each |
| Ogg pages' headers; SQLite chains' pages | 8 bytes a page; 4 bytes a page |
| images and texts: start, end, bytes of text before | 24 bytes each |
| images later segments may take (`PjRef`, with thumbnail) | 1.1 KB each, the latest 1,024 a segment |
| which 64 KB blocks look random | 1 bit each |
| CRC-32 of the input | 4 bytes |

Order inside a slab, each step on what the one before leaves:

1. In threads, 2 MB at a time: CRC (joined by the usual shift by length), random-looking blocks,
   places where an image, a text, `OggS` or `SQLite format 3` starts, window hashes.
2. Ogg runs, SQLite chains. A database's pages are read where its tree says, so the part of a
   database outside the slab is read once more.
3. Copies: the slab's windows go into the table, then the slab is searched. `find()` already
   ignores windows that end after the place it is at, so the copies are the same as with the
   whole table made first. A match's source is read again: this is the one other extra read.
4. The walk from image to image over what is left. Where a copy was taken out, the walk starts
   again before the join and goes on until it meets a recorded start.
5. Images parsed for `PjRef` (2 to 3 % of the run on photographs). Kept for the first 60,000
   images (68 MB); past that this step waits until the cuts are known and is a second read of
   the segments' last 1,024 images.

After the last slab, from the lists alone and without the input: `pj_segments()`' cuts (they need
the total work, so cannot be made earlier), `seg_fine()`'s cuts, each segment's images.

Requirement: cuts, copies and images equal to today's, so the archive is byte for byte the same.
Every step can be checked on its own against the present function.

Reads of an input larger than memory: 1 for the index and 1 for coding, instead of 11 and 1.

## 4. The input as extents

```
struct PjSrc {                      // the input, or what is left of it
  size_t n;
  Buf<PjExt> x;                     // {pointer into the mapping or a table, place here, length}
  const u8* view(size_t a, size_t k, Buf<u8>& t);   // a pointer; gathered in t across extents
};
```

- Replaces `rest`. Copies: the input's extents between them. Ogg, SQLite: the same, the table a
  last extent in memory.
- `run()` feeds the coder 1 MB at a time already, so it takes extents as they come.
- `ref_scan()` and `ref_ptr()` need an image in one piece: `view()`. Only an image that spans
  extents is gathered, for the time it is parsed.
- 64-bit: extents point into the mapping. 32-bit: `view()` maps a window of the file, which also
  lifts the limit the address space sets now (positions are `size_t` in the scan and the driver:
  64 bits for them there, or the limit is 4 GB).
- A pipe: past 16 MB it goes to a temporary file, then as a file. The scan needs the input's
  length and a second look at it, so a pipe is not coded as it arrives.

## 5. Pass 2: coding, output as it is made

**Order.** The file is made at the start as `OUT.pjpg-PID`: frames' heads, an empty segment table,
then the segments' archives in order. A segment done is written once all before it are; the table
(and `-r`'s length, CRC-32 and shares) is filled in at the end, then the rename. The archive is
the same for any `-t`, as now.

**Held archives.** A segment done early waits in memory. All held archives together: at most
B = 256 MB; past that, to a second temporary file (1 MB pieces, their places kept in memory, freed
ones used again), copied to the output when their turn comes. No thread ever waits for the output.

- Input up to B: nothing goes to the second file, and segments are taken largest first as now
  (−14 % decompressing, −5 % compressing where it was measured).
- Larger input: segments taken in order, the last 2 N (N the threads) largest first.

**Segment length.** Before S3 max(4 MB, n / 16), so 384 MB for 6 GB: at the 0.36 MB/s of a thread on
photographs the first one is done after 18 minutes. Capped at Z = 64 MB: 3 minutes, and threads
beyond 16 have work. Inputs up to 1 GB keep their cuts and archives. The cost, a fresh start of
the model each 64 MB, was measured at Z = 16, 32 and 64 MB on photographs and on text (§11).

**Memory**, N threads: index + N × (model + the current image) + B, whatever the input's size. A
segment being coded also holds its archive so far, up to Z each, counted in B.

**Not a plain file.** Where `write_file()` now writes in place (device, pipe, symbolic link, file
of several names), the output goes to a temporary file (beside it, or in the system's directory
for those) and is copied at the end, so that what was there stays until the run has succeeded, as
now.

**Failure.**
- `OUT` not writable, disk full: at once or when it happens, not after the whole run.
- The temporary files now live as long as the run: removed on error, and on SIGINT, SIGTERM and
  SIGHUP (`SetConsoleCtrlHandler()` on Windows). After SIGKILL they stay; `OUT` is untouched.
- Input changed between the passes: its length and time are looked at again at the end, and where
  the archive has no frame of copies, SQLite or Ogg the runs' CRC-32s joined must give the scan's;
  else the run fails.

## 6. Decompressing

- `struct PjSink { put(at, p, n); get(at, n, to); }` over the temporary file, by `pwrite()` and
  `pread()`. `put()` replaces `out.append()` in `run()`, `get()` both `out_copy()` and
  `Pool::seg_read()` (its waiting stays: `Gate`, `prog`).
- Segments write to their final places as they decode, 64 KB at a time, in any order: largest
  first stays, nothing is held, no second file. Works for every archive pjpg reads now.
- Copies: `rest`'s bytes go straight to their places in the output (the table of copies is at the
  start of the frame), then the copies in order, read from the output. The whole CRC-32 by reading
  the file once in threads.
- SQLite, Ogg: `rest` to a temporary file, then put back from it: twice the disk, no memory. These
  frames are rare, so no format change for them.
- Memory: N × (model + the current image).
- A damaged table may claim any length: nothing reserved from it, the file grows by what is
  written.
- Windows: positioned writes on one handle wait for each other, so a handle for each job. NTFS
  fills the gap with zeros when a file is written far past its end: make the temporary file sparse
  (`FSCTL_SET_SPARSE`), or take the segments in order there. To be measured.

Mapping the output instead of `pwrite()`: not taken. A full disk is then a signal, not an error,
and 32-bit builds run out of addresses.

**`-y`, `t`:** a segment is decompressed by its own job as soon as it is coded, through a `PjSink`
over the input: `put()` compares, `get()` reads the input. One that differs is stored (with `-r`
the run fails, as now). The frames
of copies, SQLite and Ogg are checked by putting the extents back against the input.

**`-r`:** RAW is written in segment order by the same rule as the archive; `d` maps it.

**`-thumb`:** reads the first images only; no change.

## 7. The format change

Up to version 149 a run's archive cannot be written before the run ends (version 117's choices go
in front of its stream). For segments this costs at most Z each. For `-s`, or one very large image,
it is the whole archive in memory.

Version 150 (S7): the choices after the stream, in reverse, read from the run's end back; the
decompressor finds that end from the table or the file's length. Then `-s` and the segment whose
turn it is are written as they are coded. No size cost.

Not planned: `OUT -`; interleaving segments in 1 MB pieces (would hold nothing at all, but the
order of the pieces, so the archive, would depend on the threads' timing).

## 8. Steps

Each is a commit of its own that leaves pjpg working, in order of gain for risk.

| Step | Content | Archives | Check of its own |
|---|---|---|---|
| S0, done | `test/stream.py`: made-up inputs (608 MB as above; with copies; 6 GB, a few photographs among random bytes), peak `RssAnon`, bytes read, when the first output byte is on disk | – | today's numbers of §1 |
| S1, done | `PjSink`; `d` writes in place; copies from the file | – | the 608 MB: under 100 MB instead of 593; versions 100 to 149 decompress |
| S2, done | `c` writes segments as they are done; empty table filled in; B and the second file; signals | same | the 608 MB: at most B + 50 MB; killed at any point, `OUT` as before |
| S3, done | segments of Z = 64 MB at most | differ over 16 Z | sizes at Z = 16, 32, 64 MB; times old and new over 1 GB |
| S4, done | `PjSrc`, no `rest` | same | input with a copy: as without it |
| S5, done | the index in one walk | same | every list equal to today's functions'; 2 reads instead of 12 |
| S6, done | pipes by a file; `-y` and `t` by segment; SQLite and Ogg back from a file; 32-bit windows | same | `c -` as `c`; the 32-bit build on 6 GB |
| S7, done | version 150 (§7) | new version | `-s` on the 608 MB |

After S1 and S2 the memory problem is gone for plain files without copies; S3 is what makes the
output appear early; S5 matters most for inputs larger than memory.

For every step:
- the round-trip lists' archives byte for byte those of the build before (but S3 over 16 Z, S7),
  and decompressed by both builds;
- `-t 1`, `-t 3`, default; 32-bit, nofp, Windows builds;
- times on photographs (12 photographs, A10, mma), interleaved, within noise: decompression first;
- fuzzed archives under ASan and UBSan, TSan on a segmented one;
- a write that fails half way (`RLIMIT_FSIZE`): an error, no temporary file left, `OUT` as it was.

## 9. Risks

| Risk | Answer |
|---|---|
| slower on small inputs (more system calls) | 64 KB pieces, about 10,000 calls for 608 MB; the final write goes away in exchange. Measured in S1 and S2 |
| a segment run again for lack of memory (`pool_again()`) | writes the same places again (`d`); not yet written (`c`) |
| the walk in slabs differs from today's in a corner (image across slabs, copy's join) | lists compared on the fuzz inputs, not only the archives |
| disk: temporary files | `c`: at most the archive once more; `d`: none but for SQLite and Ogg |
| old temporary files after a crash | named by PID beside `OUT`, as now; mentioned in the README |

## 10. Decided

1. Z (S3): 64 MB, as measured (§11).
2. B (S2): 256 MB fixed, no option: past it archives wait in the second file.
3. Version 150 for `-s` (S7): done.

## 11. As implemented

**S0** (`test/stream.py`, its part `memory`): one input made up of random bytes and the photographs
given, `MB` megabytes of it, and that with a tenth of it once more; peak private memory, first
output, bytes read from the disk. As it is after S7, 600 MB, one run each:

  | | private memory | first output | whole run |
  |---|---|---|---|
  | `c` | 240 MB | 2.3 s | 4.0 s |
  | `c -s` | 90 MB | 1.6 s | 7.6 s |
  | `c -y` | 237 MB | 2.2 s | 4.3 s |
  | `t` | 246 MB | | 4.2 s |
  | `c -`, from a pipe | 238 MB | 2.6 s | 4.3 s |
  | `c`, a tenth of it twice | 227 MB | 2.4 s | 4.3 s |
  | `d` | 64 MB | at once | 0.7 s |

  Each reads its input from the disk once.

**S1** (`outf.inc`; `PjSink` is `OutPlace` there):
- `d` on the 608 MB: 73 MB of private memory instead of 591, in 3.4 s instead of 3.7; with copies
  73 instead of 646.
- SQLite's and Ogg's frames, `t` and `-y` still hold the output in memory (S6).
- An `OUT` written in place (device, link, file of several names): the output (S2: the archive)
  is held in memory and written there at the end, as before, not by way of a temporary file (until
  S6).
- Windows: one handle, positioned writes; the file is made sparse.
- An input that changes while it is read is not looked for (§5, "Failure"; until S6).

**S2** (`Spool`, `Hold`, `OutArc` in `outf.inc`; `Pool::flush()`):
- `c` on the 608 MB: 296 MB of private memory instead of 597, in the same time; by a pipe 875
  instead of 1,185, with copies 874 instead of 1,187: the input, or its rest, in memory (the rest until S4; S6).
- B = 256 MB, fixed. The second file is `OUT.pjpg-PID-2`, without a name once it is open (Windows:
  deleted when closed). One that cannot be made or is full: the archives stay in memory.
- A segment's own archive, while it is coded, is held in pieces of 1 MB, counted in B, and goes to
  the second file by the same rule; the choices that go in front of its stream (§7) are kept apart
  (until S7).
- While all segments done so far are stored ones nothing is written: an input that ends up stored
  whole is then written once.
- `-r`: RAW by the same rule, its length, CRC-32 and shares filled in at the end.
- `c -y` puts the archive together in memory (S6), so its archive is the reference `test/stream.py`
  compares with.

**S3** (`pj_seg_len()`, `kSegMax` in `coro.inc`): a segment is min(n / 16, 64 MB) long, 4 MB at
least; a cut waits up to as much again for an image to start.
- The cost of a cut, 256 MB of each, archive against that of one segment:

  | Z | 144 photographs (wallpapers) | text (part of the Linux 6.8 sources' tar) |
  |---|---|---|
  | one segment | 183,838,540 | 66,370,973 |
  | 128 MB | −0.003 % | −0.12 % |
  | 64 MB | −0.008 % | +0.19 % |
  | 32 MB | −0.008 % | +0.57 % |
  | 16 MB | −0.020 % | +1.17 % |

  Photographs lose nothing at any length; text about 45 KB a cut. 64 MB taken.
- Two inputs over 1 GB, the build before against this one, one run each:

  | | Linux 6.8's tar, 1.89 GB | 3 GB of random bytes, 6 pieces of photographs |
  |---|---|---|
  | archive | 236,599,998 → 236,505,468 | 2,994,509,545 → 2,994,505,064 |
  | `c` | 433.8 → 435.5 s | 57.9 → 53.2 s |
  | first segment on disk | 138 → 71 s | 40 → 39 s |
  | `d` | 471.3 → 471.5 s | 26.7 → 23.1 s |
  | private memory, `c` / `d` | 2,042 → 2,014 / 232 → 232 MB | 702 → 636 / 396 → 342 MB |

  The random bytes' first output waits for the passes over the input (S5) and the first segment
  not stored; the tar's memory is its rest without the copies (until S4).
- Small inputs, the build before `-thumb` against that after S3, archives the same: a 0.8 MB
  photograph at `-t 1` takes 0.04 % more instructions to compress and 0.01 % more to decompress;
  medians of 9 runs 1.52 and 1.49 s, 1.44 and 1.40; a 3.1 MB one 5.43 and 5.05 s, 7.21 and 7.32
  (5 runs); 54 MB of scans 21.4 and 21.0 s, 26.3 and 25.2 (3 runs). Windows builds under Wine: no
  difference beyond the runs' own spread either.

**S4** (`PjSrc`, `PjAt` in `coro.inc`):
- `c` with copies, the build before against this one, the archives the same:

  | | 608 MB + 60 MB of it again | Linux 6.8's tar, 1.89 GB |
  |---|---|---|
  | private memory | 898 → 293 MB | 2,014 → 306 MB |
  | time | 8.3 → 7.7 s | 435.5 → 412.1 s |

  The first is now what it is without the copy (296 MB); its times are medians of 3 runs. The
  tar's are one run each, the second with the slower search for starts below.
- Ogg's headers and SQLite's chains too: a piece is a database page's worth at least, 24 bytes of
  list each. A segment stored whose pieces are short is written 64 KB at a time.
- The scans are templates over a pointer or `PjAt`, a cursor that keeps the piece it is in. An
  input in one piece takes the pointer's: the same instructions as before to within 0.001 %, a
  program 48 KB larger. The search for images' and texts' starts goes through pieces by pointer
  too, but for a piece's ends: by the cursor it took 13 s more of the CPU's time on the tar, 3 s
  more before the first segment.
- `ref_scan()` parses what is there in one piece first. Where the parser asks for more, the bytes
  up to where a walk over the markers says that the image ends, and 64 KB more, are gathered;
  then four times as many each time, up to the most an image kept may have.
- The coder is given its 1 MB at a time as before, gathered only where they span pieces.
- A pipe's input and `-y` are in memory whole as before (S6).
- Checked with a build that cuts every input into pieces of 1 byte to 64 KB: the archives of 2,897
  files, damaged and cut images among them, are the build's before.

**S5** (`index.inc`: `PjIndex`, `PjWalk`; `pj_cuts()` and `idx_refs()` make the cuts and the
segments' images from its lists):
- `c`, the build before against this one, the archives the same:

  | | 608 MB | + 60 MB of it again | Linux 6.8's tar | 3 GB of random bytes, 6 pieces of photographs |
  |---|---|---|---|---|
  | until coding starts | 3.1 → 1.5 s | 3.8 → 1.6 s | 14.6 → 6.2 s | 22.5 → 11.0 s |
  | CPU until then | 11.6 → 5.5 s | 13.8 → 5.7 s | 49.2 → 21.5 s | 84.4 → 39.6 s |
  | first output on disk | 4.6 → 2.5 s | 5.4 → 2.6 s | | 34.3 → 23.8 s |
  | the whole run | 7.2 → 5.6 s | 8.0 → 5.7 s | | 48.3 → 37.5 s |

  From the page cache: two runs each, whole runs three (3 GB: one). With memory capped (a
  cgroup, the file dropped from the page cache first), whole-input reads from the disk:

  | | 608 MB, 420 MB | + 60 MB again, 420 MB | 3 GB, 1.4 GB |
  |---|---|---|---|
  | before coding | 10.0 → 1.0 | 10.7 → 1.0 | 11.9 → 1.0 |
  | in all | | | 13.7 → 2.8 |
  | time | | | 79.3 → 43.9 s |

  Coding reads the input once, but a segment of random bytes, stored as it is, again when it is
  written out (0.8 of the 1.8; as before S5; with that left out: 2.0 in all).
- Twelve photographs: 20.3 and 20.1 s (medians of 6 runs); a 0.8 MB one at `-t 1`: 1.48 and 1.49 s;
  a 3.1 MB one: 5.29 and 5.12. Decompressing is as it was.
- Ogg's headers or SQLite's chains, once found, end the rest of the walk but for the CRC-32 and
  others of them: what is left without them has a walk of its own, so one more read (rare).
- A copy may start before the slab that shows it, up to an image's length or a match grown back: a
  match that goes on at a slab's end waits, and what was taken as left from its start on is taken
  back (`back()`: the pieces, the images in them, their blocks, their `PjRef`).
- An image or a text that may be another near a join, or where bytes are still to come, is walked
  over once more than before, by the cursor; elsewhere the input's own are taken.
- `PjRef`: an image parsed in the walk whose parse looked past its end is parsed again where its
  segment ends there (`PjLate`). Past 60,000 images, and in an input of one slab (64 MB), where
  nothing is gained, they are parsed after the cuts, as before.
- One slab: no CRC-32 unless a frame needs it.
- No read-ahead is asked for (`MADV_WILLNEED`): on the 3 GB it saved 1.4 of 13.9 s, but read 15 %
  of the file twice.
- Checked against the functions there were, kept for it: each list (CRC-32, Ogg's runs, SQLite's
  chains, copies, pieces, images, blocks, cuts for three lengths, segments' images) equal on
  16,000 made-up inputs with slabs of 4 KB to 4 MB, on 2,897 files and on five inputs of
  0.5 to 1.9 GB; 3,590 of the made-up ones under ASan and UBSan, 440 under TSan. The archives of
  the 2,897 files, whole and cut into pieces of 1 byte to 64 KB, are the build's before.

**S6** (`io.inc`: `IoFile`, `PjFile`; `InFile` in `pjpg.cpp`; `OutPlace`, `OutSeq` in `outf.inc`):
- The archives are the same; private memory at its peak, and time (the least of 2 runs), the build
  before against this one (the 608 MB of S1 but where said):

  | | before | after |
  |---|---|---|
  | `c -y` | 1,737 MB, 10.2 s | 295 MB, 8.3 s |
  | `t` | 1,749 MB, 9.6 s | 282 MB, 8.2 s |
  | `c -`, from a pipe | 883 MB, 6.0 s | 327 MB, 6.0 s |
  | `c` | 302 MB, 6.0 s | 301 MB, 5.5 s |
  | `d`, a 105 MB SQLite database | 204 MB, 0.56 s | 6 MB, 0.46 s |
- Files without a name (`O_TMPFILE`, or unlinked once open; Windows: deleted when closed), so that
  none is left however the run ends: a pipe's input past 16 MB (mapped from there), the second file
  of archives that wait (S2), what an archive of databases or Ogg files decompresses to first, and
  an `OUT` that is not a plain file of one name, copied there once the run has succeeded. They are
  made beside `OUT`, or where that cannot be, and for `t`, in the system's directory.
- `-y`, `t`: a segment's job decompresses its archive as soon as it is made, and `OutPlace` compares
  what comes with the input (an earlier image read back from the input too). With `-y` a segment
  that differs is stored, with a note; with `-r` nothing is written; `t` says `MISMATCH`. A frame's
  table is read as `d` reads it and its pieces put back against the input.
- The input is looked at again at the end: its length and time, and where a frame has the input's
  CRC-32, that of the segments coded. One that changed: an error, `OUT` as it was. A mapped one cut
  short during the run: an error too, not a signal's end.
- 32-bit builds: an input of more than 128 MB is read by windows of 256 KB, 8 a thread, `d`'s
  archive too; a window keeps its bytes until its thread has read 7 others. Such a build on 6 GB
  (random bytes, photographs, text, a copy from more than 4 GB before): the 64-bit one's archive,
  5,801,504,301 bytes, and back, in 1,479 and 1,403 MB of memory in all, the models' tables with it;
  4.5 GB, all zeros but for a database and an Ogg stream past 4 GB and what follows them: 428 and
  308 MB. Before, it could not read either.
- Checked: the archives of 2,897 files and of 60 made-up ones (`-t 3`, `-s`, `-b`, `-r`, `-y`, `t`,
  by a pipe) are the build's before, also in a 64-bit build that reads all inputs by windows of
  4 KB; a build made to code segments and frames wrongly: `-y`, `-r` and `t` as above;
  `test/stream.py` (new: pipes, an input written to, longer or cut short during the run); 144 made-up
  inputs and as many damaged archives under ASan and UBSan, half of them by windows of 4 KB; TSan;
  the integer-only, GCC, 32-bit and, under Wine, Windows builds.
- Times on photographs, both ways: as they were. Decompressing, the medians after and before: A10
  with `-t 1` 1.403 and 1.407 s (25 runs), mma 7.31 and 7.35 (15), twelve photographs 18.5 and
  18.6 (5).

**S7** (archive version 150: `vc_tail()` in `coro.inc`; `Spool::place()`, `settle()` in `outf.inc`;
`Pool::turn()` in `pjpg.cpp`):
- The choices are a run's archive's last bytes, in reverse: read from the end back, their count
  first, so that no length is stored. Archives are as large as version 149's to the byte; only the
  level byte's flag (byte 5 of a run's archive) is put in at the end.
- A run's job that has a piece of 1 MB full asks whether all before it are written; from then on
  its full pieces go to their places in `OUT` (and `RAW`), those that waited first, and none is held.
  Until its archive is shorter than the input coded so far, it waits as before: it may be stored.
- The 608 MB, the build before against this one, the archives' sizes the same:

  | | first output | whole run | private memory |
  |---|---|---|---|
  | `c -s` | 15.0 → 2.4 s | 15.3 → 14.7 s | 327 → 91 MB |
  | `c` | 4.6 → 4.2 s | 10.4 → 10.0 s | 293 → 300 MB |

  Decompressing takes 73 MB as before.
- Times on photographs, both ways, as they were: decompressing, the medians after and before, A10
  with `-t 1` 1.412 and 1.403 s (25 runs), mma 7.37 and 7.31 (15), twelve photographs 18.5 and
  18.5 (5).
- Checked: the archives of 2,897 files are version 149's with the choices moved, byte for byte, and
  both are restored; 60 made-up inputs (`-s`, `-b`, `-r`, `-y`, `t`, by a pipe), also with pieces
  of 4 KB and 300 KB held: the same for every `-t`, as large as version 149's; archives of 21 older
  versions; `test/stream.py`; 144 made-up inputs and as many damaged archives, a third of them
  damaged in their last 40 bytes, under ASan and UBSan; TSan; the integer-only, GCC, 32-bit and, under Wine,
  Windows builds.
