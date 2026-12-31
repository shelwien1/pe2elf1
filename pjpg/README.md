# pjpg

A lossless JPEG recompressor. `pjpg c` takes any file, recodes the JPEG images it finds in it
(as bytes, or inside base64, hex or ASCII85 text, a C array's hex bytes or an HTTP body's
chunks: an email's attachments, a PostScript file's or a PDF's pictures, a program's, a WARC
file's) with a context-mixing model of their DCT coefficients (of a lossless or JPEG-LS
image's samples: camera raw files, medical images), and codes every other byte with a byte
model (a base64 block's decoded bytes rather than its text); `pjpg d` restores the file bit
for bit. Runs of 32 KB or more that repeat bytes before them (a file twice in a tar, a
photograph sent again) are taken out first and restored as copies. Before that, an SQLite
database's payloads that overflow their cells into pages of their own (an MBTiles file's map
tiles, an app's thumbnails in BLOBs), which cut a JPEG image every page, are put together
again, their pages' links left out (version 115), and an Ogg stream's packets that hold a JPEG
image (an Opus or Vorbis file's cover picture) are freed of the headers of the pages they go
on in (version 116). An input of 8 MB or more is cut, where an image starts, into segments
coded as archives of their own, in threads (on four CPUs, 3.3 times as fast; since version 111
an image may take an earlier one of the segments before it as context, which its segment's
decompression waits for; since the release after version 135, smaller inputs of unrelated
photographs too, in pieces of 128 KB or more), and a colour image's chroma is coded in a
thread of its own beside its luma, since version 125 its Cb in one and its Cr in another (a
12.6 MP photograph in about two thirds of the time), and compressing, a plane's decisions are
coded in a thread beside the one that makes their contexts (two thirds of the time again, to
the same archive); with `-b` an image's luma is coded in up to four bands beside each other
and beside its chroma (since version 137; a gray image's too; since version 138 from 1.4 MP
at 4:2:0, 2.1 MP gray; on four CPUs most colour photographs 1.5 to 3.1 times as fast as
without `-b`, their archives 0.07 to 0.5 % larger, those of 1.5 to 4 MP 1.5 to 2.1 times
(4:4:4 ones less), 0.1 to 1.6 % larger, a gray one 2.3 to 3.7 times, 0.7 to 1.5 % larger).

It is assembled from three code bases (`PLAN.md` has the details):

- the JPEG marker parser and coroutine I/O of jpegdet (`pjpg0.inc`, `tag_*.inc`,
  `entropy.inc`, `Lib3/`), extended to keep the coefficients and to write scans again
  (`jwrite.inc`), and to decode and write JPEG-LS scans (`jls.inc`);
- the range coder, model families and IDX tools of ttf-2 (`rc.inc`, `cm.inc`, `fam.inc`,
  `IDX/`);
- the coefficient model of komla-jpeg's strongest mode (`-3`): block order, least-squares
  predictors, contexts and value binarisation (`jfam.inc`, `jpred.inc`, `ols.inc`,
  `jmodel.inc`).

The codec uses integer arithmetic only (tables that need `exp` or `cos` are constants in
`tables.inc`, written by `tools/gentab.cpp`), so every build on every platform writes the same
archives. It is C++20 without exceptions, RTTI or the C++ library.

## Results

Against komla-jpeg's `-3` (the port in `../komla-jpeg`), both built with Clang for AVX2 and run
on one core of the same x86-64 machine; times are user plus system CPU seconds, the least of
three runs of each file, totals over each set (version 144; on a 2.3 GHz Xeon of Sapphire Rapids'
generation):

| Set | Files | Input | komla-jpeg -3 | pjpg | Size | Compress | Decompress |
|---|---:|---:|---:|---:|---:|---:|---:|
| photographs not used in tuning | 19 | 940,741 | 653,453 | 606,250 | -7.22 % | 2.42 s, 1.51 s | 2.44 s, 1.44 s |
| the tuning photographs | 27 | 3,045,133 | 2,236,445 | 2,104,783 | -5.89 % | 8.48 s, 5.10 s | 8.51 s, 4.88 s |
| test corpus (without its lossless images, below) | 33 | 9,292,117 | 6,232,316 | 5,679,111 | -8.88 % | 28.06 s, 15.18 s | 27.53 s, 15.07 s |
| its four largest files | 4 | 5,349,400 | 3,204,600 | 2,870,918 | -10.41 % | 18.22 s, 9.40 s | 17.79 s, 9.26 s |
| text, scripts, binaries of 1 to 15 KB not used in tuning | 21 | 109,367 | 35,788 | 30,499 | -14.78 % | 0.22 s, 0.20 s | 0.22 s, 0.20 s |
| text, and an image's entropy-coded data, 16 to 250 KB | 8 | 827,200 | 474,295 | 466,133 | -1.72 % | 1.07 s, 0.73 s | 1.11 s, 0.83 s |

Over the four sets of images pjpg's time is 52 to 63 % of komla-jpeg's compressing and 52 to
59 % decompressing, least for the largest files. Version 135's table, taken on a 2.8 GHz Xeon of
Cascade Lake's generation, had 56 to 68 % and 56 to 63 % (version 134's, on one of the same kind,
64 to 79 % and 63 to 75 %). On this machine the release after version 135, the binary of that
table, takes 4 to 7 % more time than version 144 both ways (interleaved runs, the least of three:
decompressing the photographs not used in tuning 1.60 s against 1.50, the tuning photographs
5.44 s against 5.07, the four largest files 9.77 s against 9.34): since then a value table's
zero decisions have an array of their own, the fits' solve has no branch a predictor cannot
learn and no load that waits on the store before it, the row above is fetched two blocks ahead,
the value mixers learn by `vpmaddwd`, and a step of 1 is not divided (each bit-exact, PLAN.md
section 16). The archives are version 135's or up to 0.014 % smaller (version 141, below);
versions 136 to 144 otherwise change what `-b` does and how a plane that takes the match model
is coded (drawn images, and high-quality photographs such as `mma.jpg`). Against version 130's
table pjpg's archives are 0.13 to 0.75 % larger for the four sets of images, most for the largest
files, for faster decompression: version 131 codes an edge's count first again, versions 132 and
133 solve a large image's fits less often, and version 134 codes the 7x7 count by a shorter tree
(each below).

Version 135 codes a luma plane's edges place by place again, as version 130 did, where they are
dense (2.5 zeros or fewer after an edge's last nonzero value, over a plane of 8,192 blocks or
more: scanned pages, densely textured photographs), where that takes no more time than the
count, and each edge's count first elsewhere: a tar of a CD's 11 scanned images (54 MB) takes
27,308,990 bytes instead of version 134's 27,371,942 (version 130's 27,291,039) and decompresses
in the same time; of the sets above, A10 and hubble_deep_field take 134 and 67 bytes fewer, the
others the same within a byte. Since version 135's release the compressor so codes a chroma
plane's edges too where the luma plane's are, a chroma plane of 32,768 blocks or more with 5.5
such zeros or fewer (the archive still version 135's): the tar takes 27,278,621 bytes, its pages
decompressing up to 2.3 % slower on one thread and the tar about 1 % slower with the default
threads, where the luma's thread is the longest; the sets above are the same.

Version 136 changes what `-b` does with a colour image whose chroma has threads of its own: its
luma alone is coded in two bands, the lower by a model state of its own in a thread of its own,
and its chroma whole beside them, each chroma row after the luma rows it reads, in whichever
band. Where the cut falls the compressor decides, from each row's blocks and nonzero
coefficients (the time each takes to decompress, fitted on these images' per-thread times): the
cut that finishes all three threads soonest, if it saves 1/16 of the time, else none (a 4:4:4
photograph whose chroma is as much work as its luma, `orig_coffee`). Version 135's `-b`, which
cut every plane in half, took a third state for the lower half's chroma and lost what each
plane learnt above the cut; it is still how a gray image is banded. Decompressing on four CPUs
(medians of three runs; seconds, then the archive's bytes):

| image | without `-b` | version 135's `-b` | version 136's `-b` |
|---|---|---|---|
| big_420 (4096x3072 4:2:0) | 2.04 783,578 | 1.50 785,912 | 1.29 785,442 |
| orig_beach (3840x2160 4:4:4 progressive) | 8.75 5,658,490 | 6.92 5,664,308 | 6.05 5,660,068 |
| orig_bhimtal (2800x1837 4:4:4 progressive) | 2.38 1,262,975 | 1.70 1,264,798 | 1.65 1,263,412 |
| orig_boat-on-the-beach (3840x2400 4:4:4) | 2.45 1,297,679 | 2.27 1,299,049 | 1.72 1,298,372 |
| orig_captain_jack (3840x2560 4:4:4 progressive) | 1.94 970,299 | 1.64 971,238 | 1.53 970,852 |
| orig_common_kingfisher (3840x2560 4:2:0 progressive) | 5.78 2,884,747 | 3.23 2,887,068 | 3.27 2,887,035 |
| orig_coffee (3840x2160 4:4:4 progressive) | 6.25 5,182,652 | 8.03 5,186,580 | 6.13 5,182,653 |
| big_gray (6000x4000 gray) | 2.86 619,850 | 1.71 621,926 | 1.64 621,926 |

Four more 4:4:4 photographs of 9.2 MP and more decompress in 1.16 to 1.28 times less time than
without `-b` (version 135's: 1.18 to 1.27), their archives 0.06 to 0.11 % larger (version
135's: 0.10 to 0.15 %). Compressing takes less time too (orig_beach 6.85 s, version 135's
`-b` 7.67, without 8.49), and the fourth state much less memory than version 135's third and
fourth: decompressing orig_beach at its peak 144 MB (version 135's `-b` 187, without 136), big_420
76 (75.5, 70.7). An archive of version 135 decompresses as before, its `-b` parts by version
135's bands.

Version 137 takes `-b` further: a large image's luma is coded in up to four bands, each by a
model state of its own, and a gray image's too (version 136 still cut a gray image's every plane
in half). The compressor picks the cuts as version 136 picked its one, from each row's guessed
time, the part's time now no less than all its work over four CPUs, and a further band only
where it saves 1/16 of the time again: three cuts in the 4:2:0 and gray photographs below, two
in most 4:4:4 ones (whose chroma follows the first band's rows), none where the chroma takes as
long as the whole luma (one byte, the cuts' count, then a byte for each). Decompressing, the
bands take the threads `-t` leaves first; a colour image's two chroma threads, which mostly wait
for the luma's rows, run beside them where the bands took one (with `-t 3` on three CPUs, Cb's
and Cr's threads taking their places first, big_420 took 1.74 s, beside the bands' 1.19), and
with fewer threads than bands the bands are coded in groups, each group's one after another in
a thread, the largest group's rows as few as can be. Decompressing on four CPUs (medians of three
runs; seconds, then the archive's bytes):

| image | without `-b` | version 136's `-b` | version 137's `-b` |
|---|---|---|---|
| big_420 (4096x3072 4:2:0) | 1.94 783,578 | 1.19 785,442 | 0.92 787,414 |
| orig_common_kingfisher (3840x2560 4:2:0 progressive) | 5.65 2,884,747 | 3.13 2,887,035 | 1.83 2,890,314 |
| orig_beach (3840x2160 4:4:4 progressive) | 7.73 5,658,490 | 5.77 5,660,068 | 4.77 5,662,146 |
| orig_bhimtal (2800x1837 4:4:4 progressive) | 2.34 1,262,975 | 1.62 1,263,412 | 1.29 1,264,398 |
| orig_boat-on-the-beach (3840x2400 4:4:4) | 2.35 1,297,679 | 1.62 1,298,372 | 1.42 1,299,063 |
| orig_captain_jack (3840x2560 4:4:4 progressive) | 1.92 970,299 | 1.40 970,852 | 1.28 971,433 |
| orig_coffee (3840x2160 4:4:4 progressive) | 5.43 5,182,652 | 5.51 5,182,653 | 5.49 5,182,653 |
| big_gray (6000x4000 gray) | 2.68 619,850 | 1.56 621,926 | 0.73 624,440 |
| orig_bike_spoke (3840x2560 gray progressive) | 1.89 548,696 | 1.05 551,282 | 0.52 557,148 |
| orig_be-quiet (3840x2400 gray) | 1.15 285,413 | 0.62 286,450 | 0.33 287,932 |

Three more 4:4:4 photographs of the set (9.2 MP and more) decompress 7 to 12 % faster than with
version 136's `-b`, their archives 0.04 to 0.05 % larger; big_444_prog, as orig_coffee, is not
banded. With `-t 1` decompressing takes the time version 136's `-b` takes; on two CPUs with
`-t 2` big_420 takes 1.56 s instead of 2.42 and orig_beach 8.78 instead of 11.52, on three with
`-t 3` 1.19 instead of 1.63 and 5.75 instead of 9.39. Compressing takes less
time too (orig_common_kingfisher 1.79 s instead of version 136's `-b` 3.01, orig_beach 5.86
instead of 6.82, big_gray 0.79 instead of 1.12), and the bands' states more memory:
decompressing orig_beach at its peak 159 MB (version 136's `-b` 144), orig_common_kingfisher 95
(83), big_420 86 (75), big_gray 86 (80); compressing orig_beach 245 MB (215). An archive of
version 136 decompresses as before, its `-b` parts by version 136's bands.

Version 138 takes `-b` to medium photographs: with `-b` a colour image's chroma is coded
beside its luma from 2,048 chroma blocks (a 0.5 MP 4:2:0 photograph; 8,192 without `-b`),
and the luma of such an image, or of a gray one, is banded from 2^15 blocks instead of 2^17
(1.4 MP at 4:2:0, 0.7 MP at 4:4:4, 2.1 MP gray), the cuts picked as version 137 picks them:
three in most 4:2:0 and gray photographs of 1.5 to 4 MP, one or two in most 4:4:4 ones. 47
such photographs (twelve of the set, resized and saved by cjpeg at quality 88 and 92 4:2:0,
90 4:4:4, 90 gray and 85 progressive) take 0.44 % more with `-b` than without it, 0.10 to
1.63 % each, the smallest the most (one band below the first at most would take 0.19 %, two
0.32 %; banding from 2^14 blocks took 43 smaller images up to 3 % more). Decompressing on
four CPUs (medians of five runs; seconds, then the archive's bytes):

| image | without `-b` | version 138's `-b` |
|---|---|---|
| big_15 (1408x1056 4:2:0) | 0.414 233,000 | 0.237 234,563 |
| big_25 (1824x1360 4:2:0) | 0.595 327,372 | 0.327 329,286 |
| big_40 (2304x1728 4:2:0) | 0.706 362,413 | 0.387 364,354 |
| kf_25 (1936x1280 4:2:0) | 1.212 615,237 | 0.574 617,231 |
| coffee_15 (1632x912 4:2:0) | 0.199 57,142 | 0.129 58,075 |
| main_gray (1824x1360 gray) | 0.533 234,003 | 0.229 235,649 |
| wheels_444 (2000x1248 4:4:4) | 0.821 481,923 | 0.717 483,205 |
| p2_prog (2304x1728 4:2:0 progressive) | 0.648 313,281 | 0.364 315,050 |

With `-t 2` on two CPUs big_15 takes 0.30 s instead of 0.48, kf_25 0.68 instead of 1.28,
wheels_444 0.62 instead of 1.05; with `-t 1` 2 to 4 % more than without `-b` (kf_25 1.34 s
instead of 1.29). The bands' states take memory: decompressing kf_25 at its peak 53 MB
instead of 35, main_gray 37 instead of 21; compressing kf_25 87 MB instead of 49. Images of
2^17 blocks or more give version 137's archives (but for the version byte), and an archive
of version 137 decompresses as before. Since then the compressor guesses the planes' times of
a 4:4:4 part by weights fitted on 4:4:4 photographs (the first weights took its chroma for
1.2 to 1.4 times as slow as it is, so that its last luma band took the longest): with `-b`
such photographs decompress on four CPUs up to 21 % faster (two of 13 2 to 3.5 % slower; wheels_444 0.346 s instead of
0.432, A10 0.462 instead of 0.555, orig_all 1.19 instead of 1.44), their archives 0.03 %
larger (13 of 110 files, +4,558 bytes); a subsampled or gray part's archive is unchanged.

Version 139 bands with `-b` a luma that takes the match model too (until then never banded),
each band's blocks its own match model's, where no more than 32 thousandths of its blocks of
eight nonzero AC coefficients or more equal one before them: a 3840x2160 4:4:4 photograph of
sea and clouds (one thousandth) decompresses on four CPUs in 3.67 s instead of 5.91 (medians
of 11; with `-t 1` 10.17 instead of 10.19), its archive 0.12 % larger (3,467,088 bytes
instead of 3,462,942), at its peak 168 MB instead of 150 (compressing 284 instead of 221).
mma.jpg (551 thousandths; 3.5 % larger in four bands, 2.87 s instead of 5.85) is not banded,
its archive one byte larger. Every other archive of the 110 `-b` files is as version 138's,
and an archive of version 138 decompresses as before.

Version 140 makes the match model shallow in a plane where fewer than 64 thousandths of the
blocks repeat (a photograph's): such a plane looks up and stores its blocks' prefixes up to
the 16th symbol alone. A photograph's longer prefixes are new (of the photograph of sea and
clouds' 5.0 million, 69 % are past the 16th symbol and 0.05 % of those are found), and each
lookup missed a table of megabytes. That photograph decompresses on four CPUs in 4.88 s
instead of 5.45 (with `-t 1` 8.95 instead of 9.67), at its peak in 142 MB instead of 150,
its archive 0.020 % larger; two others whose chroma takes the match model 4.2 and 1.8 %
faster. The 56 high-quality photographs are 0.0029 % larger (six of them), the 3,375 files of
the round-trip lists 1,136 bytes (0.0005 %, eleven of them; a DICOM file's 113 colour frames
40 bytes, each frame's flag); mma.jpg (128 to 317 thousandths) is unchanged. An archive of
version 139 decompresses as before.

Version 141 holds a luma block's DC predictions inside the range its AC leaves the pixels.
With the AC known, a DC beyond a bound would put a pixel past 0 or 2^P − 1, and of the 55
validation and komla test images' 294,233 luma DCs 15,138 blended predictions lay past it
(clipped highlights, a logo's flat white). The AC's quantization rings such an edge past the
range too (15,532 of the DCs lie past it), so each prediction is held to the bound widened by
1 + q0 pixels before the blend. The 82 photographs are 0.012 % smaller (kodim08 at q90 4:4:4
106 bytes, two logos 38 and 23 bytes larger), the 56 high-quality photographs 0.0005 %; the
decompression time is unchanged. An archive of version 140 decompresses as before.

Version 142 adds prefix counters to a plane drawn again (one that takes the match model and
is not shallow: a screenshot, a web page, a chart; a photograph's planes are shallow). The
match model finds one earlier block whose symbols began as this block's have so far; the
prefix counters keep, for each such beginning (the block's count, values and edge counts so
far, with its plane and family), counters of what each decision of the next value was
before, in a 64-byte line of a 16 MB table. mma.jpg is 3.8 % smaller (1,265,270 to 1,217,757
bytes), web pages saved at quality 75 and 90 0.38 % and 0.27 %, screenshots 0.12 % and
0.15 %, charts 0.3 % and 0.2 %, terminal text and code 0.01 % to 0.02 % larger; photographs,
28 game screenshots and the quick set are the same bytes. mma.jpg decompresses 4.5 % slower
with one thread and 4.8 % with the default threads, using 36 MB more; photographs are as fast.
An archive of version 141 decompresses as before.

Version 143 gives the prefix counters of a luma of 2^15 blocks or more (about 2 megapixels)
a table twice the size (32 MB): mma.jpg 0.21 % smaller (1,217,757 to 1,215,185 bytes), as fast
to decompress, 16 MB more; a 3840x2160 crop of it 0.11 %, a 2560x1600 crop 0.07 %. Smaller
images are the same bytes. An archive of version 142 decompresses as before.

Version 144 gives an edge's count (how many of an edge's seven coefficients are not zero) the
prefix counters too, from the line of the edge's values, and doubles the values' input from
them: mma.jpg 0.74 % smaller (1,215,185 to 1,206,171 bytes), as fast to decompress; crops of it
0.5 % to 0.6 %, web pages 0.2 % to 0.26 %, screenshots 0.1 %. Photographs are the same bytes.
An archive of version 143 decompresses as before.

Version 145 slows the prefix counters' learning once a counter has been seen 15 times (to 2/99
of the distance, from 2/33), and lets a new beginning take a slot of the table only from an owner
seen once or never: an owner seen more often loses a visit instead, and the value goes without
the input. mma.jpg is 0.17 % smaller (1,206,171 to 1,204,085 bytes) and decompresses 3 % faster
(a value without the input skips its counters); crops of it 0.08 % to 0.12 %, drawn images within
a few bytes, photographs the same bytes. An archive of version 144 decompresses as before.

Version 146 gives a prefix counter seen only once to three times an input of its own as well,
so the mixers learn how far to trust a counter that has seen little. mma.jpg is 0.067 % smaller
(1,204,085 to 1,203,275 bytes), crops of it 0.055 % to 0.063 %, web pages 0.02 %; other drawn
images within a few bytes, photographs the same bytes, and as fast to decompress. An archive of
version 145 decompresses as before.

Version 147 codes the count of a block's nonzeros, and of each edge's, knowing the count of
the block the match model found for it: each decision of the count by whether it has followed
the candidate's count so far (and which way it left it), and the block's count also by counters
of the candidate's count. mma.jpg is 0.088 % smaller (1,203,275 to 1,202,220 bytes), crops of it
0.08 % to 0.1 %, screenshots, code and text in a terminal 1.4 % to 2.5 %, charts 1.2 % to 1.7 %,
web pages 0.5 % to 0.8 %; photographs the same bytes, and as fast to decompress. An archive of
version 146 decompresses as before.

Version 148 codes each decision of a value that the match model has a candidate for with mixer
weights picked by the candidate: whether its bit there is 1 or 0 and how sure its counter is of
it, or, where its value has already left the decision's range, which way, each by how the
candidate was found and how often it missed. mma.jpg is 0.51 % smaller (1,202,220 to 1,196,056
bytes), crops of it 0.15 % to 0.37 %, screenshots, code and text in a terminal 2.5 % to 4.1 %,
web pages 2.2 %; charts up to 0.4 % larger. A photograph's plane that takes the match model (its
search kept shallow) codes as before: from 0.04 % smaller to 0.18 % larger with the new rows.
Photographs the same bytes, and as fast to decompress; an archive of version 147 decompresses
as before.

Version 149 takes those rows in a photograph's plane of 2^15 blocks or more too (in a smaller
one they learn too little: Kodak's images at quality 50 were 0.13 % to 0.18 % larger, 1024x1024
ones at quality 95 to 99 up to 0.12 %). Of 56 high-quality photographs the three of 8 megapixels
that take the match model are 0.007 % to 0.04 % smaller (2,842 bytes fewer), the others the same
bytes, as are mma.jpg and its crops; within 1 % as fast to decompress. An archive of version
148 decompresses as before.

Version 151 (150 moved the trials' choices: below) makes a value's expected distribution's inputs
by closed forms rather than from tables of its tails and divisions, and gives an edge value's and
a DC's eight predictions a distribution each beside their blend's, in four inputs of the mixers
that photographs left unused; the edges' and the DC's start is learnt with them. Nine large
photographs take 3,658,626 bytes instead of 3,665,031 (−0.17 %), the 19 validation photographs
605,142 instead of 606,250 (−0.18 %), komla-jpeg's 36 test images 2,134,957 instead of 2,139,547
(−0.21 %), the 478 files of the round-trip sets 133,071,537 instead of 133,149,353 (−0.058 %),
mma.jpg 1,195,689 instead of 1,196,056 (−0.03 %); decompressing takes 2.5 to 4 % less time on one
core for photographs. An archive of version 150 or older decompresses as before.

pjpg's archive is the smaller one for every file of every set: the photographs, every JPEG of
the corpus (baseline, progressive, restart intervals, gray, CMYK, odd sizes, several images in
one file), images cut short, which pjpg recodes up to the cut and komla-jpeg codes as bytes (an
image cut in half: 307,025 against 411,820 bytes; one cut to 811 bytes: 234 against 589; two
starts of images in the raw files: 1,118 against 1,948 and 1,518 against 4,030), and the files
it codes as bytes: text (933 against 947 bytes), random bytes (5,013 against 5,016), damaged
images (72 against 84, 85 against 124), an empty and a 4-byte file (10 and 14 against 12 and
16). Motion JPEG frames without their Huffman tables, which komla-jpeg codes as bytes (and
which the test corpus has had since: `x_mjpeg_frames.bin`, not in the table), pjpg recodes:
the corpus's three frames 14,820 against 25,830 bytes, an AVI of 30 frames (ffmpeg, 640x480)
292,035 against 494,232 (version 16: 306,034). So are a TIFF's JPEG strips, without their
tables (the corpus's `x_tiff_jpeg.tif`, since: 36,576 against 51,327).

`COMPARE.md` compares version 52 with paq8px -9, Lepton, packJPG and JPEG XL's lossless
transcoding over the photographs (113 files): pjpg's archives are the smallest in total, paq8px's
15.6 % larger over the sets not used in tuning (smaller on 11 single baseline images, by up to
2.1 %), the others' 9 to 48 % larger; pjpg is about 40 times as fast as paq8px and 5 to 10 times
as slow as Lepton and packJPG. It also splits the costs by component (pjpg's luma AC 1.5 %
larger than paq8px's, its DC 25 % smaller) and lists what might close that gap. Version 130's
archives (the others' sizes not measured again) are 2.33 % smaller than version 52's and the
smallest of every one of the 113 files: paq8px's 18.3 % larger over the 86 not used in tuning,
the closest hubble_deep_field_m1, 95,067 against 94,994 bytes; pjpg compresses 23 to 29 % and
decompresses 14 to 30 % slower than version 52 (one core), still about 30 times as fast as paq8px.

Since version 48 an image of up to 2^24 blocks is recoded (a 1 GP gray image; 716 MP in
4:2:0, 358 MP in 4:4:4); komla-jpeg, and pjpg before, code one of more than 2^22 (179 MP in
4:2:0, 89 MP in 4:4:4) as bytes. A photograph enlarged to 192 MP (16000x12000, 4:2:0,
8,018,708 bytes) takes 2,858,985 bytes instead of 6,843,232 (komla-jpeg 6,583,900), in 28 s
and 614 MB each way; to 660 MP (30000x22000, 21,261,454 bytes) 6,067,175, in 87 s compressing
and 93 s decompressing, and 2.0 GB: about 130 bytes of memory a block. An image over the cap
is coded as bytes with the byte model's tables sized for it (a gray one of 1.09 GP, 24,270,314
bytes: 8,893,165; komla-jpeg 8,771,008).

pjpg's value contexts were tuned on photographs (`PLAN.md` section 15); on some
high-quality ones komla-jpeg's own contexts do better. Since version 15 both sets are in the
model, and the first plane of 4,096 blocks or more (luma, and each chroma plane) takes the
one that coded its first rows in fewer bits, for itself and the later images' planes of that
size (smaller ones, thumbnails, take pjpg's; the decoder makes the same choice, and nothing
is coded for it): a smooth 20 MP
photograph at quality 99 (3,131,701 bytes) is 1,680,054 bytes, komla-jpeg -3's archive
1,708,298 and version 14's 1,752,942; 56 photographs 0.03 % smaller as a whole, each up to
1 % smaller or at most 0.1 % larger. That costs 10 to 27 % more time than version 14,
compressing and decompressing (a 1 MP photograph at quality 99: 1.34 s instead of 1.10;
komla-jpeg -3 1.68 s), and 40 to 100 MB more memory. Since version 16 only a plane quantized
finely (its 63 AC steps summing to 800 or less: a quality of about 90 or more) tries the
other set: in a coarser one the trial chose by noise. The 56 photographs are 37,453,723
bytes, each smaller than komla-jpeg -3's archive (37,861,860 in all), and an image whose
planes are all coarser takes version 14's time and memory again (a 1 MP photograph at
quality 85: 0.17 s and 22 MB instead of 0.23 s and 63 MB). Since version 17 a sequence's
frames (those that take the frame before as context: Motion JPEG, a burst, a DICOM file's
frames) try the other set whatever their size or quantization: komla-jpeg's finer contexts
lose on a clip's first frame and win, for some families, once they have learnt a few, so
both sets learn the first six frames of each plane index, and each family takes, for the
next frames, the set that coded the last of them in fewer bits. An AVI of 30 frames is
292,035 bytes instead of 306,034, a DICOM file of 120 colour frames 2,813,727 instead of
2,863,648, for 8 to 21 % more time (most for the DICOM file, all of whose families then take
komla-jpeg's set: 18.7 s instead of 15.9). Since version 19 an image stored on its side by its EXIF
orientation (5 to 8: a camera's portrait photograph) is coded transposed, as it is shown: the
model's contexts favour one axis (the 56 photographs transposed by jpegtran 0.46 % larger, 49
of them, by up to 1.27 %). Those 56, so stored, are 37,392,230 bytes instead of 37,562,907
(the 56 upright, without their EXIF block, 37,389,276), 49 smaller, by up to 1.22 %; a 12.6 MP
photograph at quality 92 869,032 bytes instead of 879,553, in the same time and memory (its
planes transposed in place). Since version 20 a cut one is coded so too (every third of those
56 cut in half: 7,284,241 bytes instead of 7,332,688), and an image whose frame declares 0
lines, its height in a DNL segment after the first scan (a scanner's or a fax's), is recoded:
the 4:2:2 test image so, 145,683 bytes, takes 105,013 instead of 143,096 (105,008 with its
height in its frame). Since version 21 an arithmetic-coded image cut short or damaged is
recoded up to there too: the 292 arithmetic-coded test images each cut at three points, with
a byte flipped and with 16 bytes zeroed (1,460 inputs) take 140,102,255 bytes instead of
168,195,554 (25 larger, by 1,106 bytes in all: tiny ones, and damaged ones whose decoder read
the damage as data to near the scan's end); the 758,340-byte test image cut in half 306,265
instead of 378,380. Since version 22 a damaged image may instead keep each damaged stretch of
its scans' data as it is, from where it goes bad to the restart marker or the marker after
it, and have the rest recoded, where that leaves fewer bytes as they are than the cut: 120
damaged copies of 15 Huffman-coded test images take 41,189,626 bytes instead of 42,647,248
(34 smaller, none larger: the others are sequential without restart markers, where the cut
is as good), and 27 copies of 9 progressive or restart-marked ones damaged in 3 to 6 places
6,825,505 instead of 7,692,897 (24 smaller, none larger); the 584 damaged arithmetic-coded
test images above 73,583,458 instead of 79,646,154. Since version 23 a gap in a Huffman-coded
scan without restart markers (sequential, or a progressive first scan) may end where its
data decodes whole again rather than at the scan's end: the 120 damaged copies take
40,675,565 bytes instead of 41,189,626 (8 smaller, 2 larger by 1 and 2 bytes), the five
sequential ones the cut won on before 14 to 26 % less (1,096,355 bytes to 812,567 for a
1.4 MB one with 16 bytes zeroed half way). Since version 24 a progressive AC refinement scan's gap may end
inside it too: the 120 copies take 40,531,198 bytes (18 smaller, 3 larger by 1 or 2), a
1.5 MB progressive one with 16 bytes zeroed half way 901,961 instead of 980,056, and the 27
multi-damaged copies 6,816,589 instead of 6,822,444. Since version 25 such a gap resumes with
the DC predictions the image's DC values give across it, the compressor widens it over the
garbage MCUs decoded from the damage at either end, and realigns a scan that damage left out
of step without failing (its data running out MCUs short, every MCU after it in the wrong
place): the 120 copies take 40,441,860 bytes (19 smaller, none larger), the CMYK ones whose
damage decoded silently 349,057 to 349,555 instead of 359,863 to 379,406, and 52 copies
damaged in 2 or 3 places 19,194,022 instead of 19,230,323; 42 copies with a stray marker
written into their scan data take 6,580,529 instead of 8,113,786. Since then (the compressor
alone) a progressive AC first scan that damage left out of step without failing is realigned
too, and a refinement scan's: the 120 copies take 39,482,402 bytes (17 smaller, one 944
larger), a 1.5 MB 4:4:4 progressive one with 7 bytes deleted at a fifth 900,784 instead of
1,093,964 (undamaged 900,495), and the 52 copies damaged in 2 or 3 places 18,849,601 (12
smaller, one 4 larger).

Since version 29 the model does not start from nothing: its mixers start from weights
learnt on 63 photographs (the 27 tuning ones and komla-jpeg's 36 training images;
`prior.inc`, written by version 29's `./mk.sh prior 16 FILE...`), each row of a new context
from its own trained weights, so that a photograph's many new contexts start where others' ended (the
other set's, komla-jpeg's contexts, as before: by slot they lost on sequences of frames), and
its fits from trained weights held in their sums as if seen; its mixers learn more slowly
for it at first. komla-jpeg's 36 test images take 2,208,368 bytes instead of 2,221,829 (0.61 %
smaller, each of them), the 19 photographs not used in tuning 630,785 instead of 634,892
(0.65 %; one 63 bytes larger), 56 high-quality photographs 0.07 % less (one, a film scan of
5.7 MB at quality 100, 1,267 bytes larger), in about the same time (the tables' copies at
each archive's start: 0.2 to 0.4 ms); the binary is 1.88 MB instead of 1.40. Archives of
older versions decode as before. Since version 45 the value families' mixers and the fits
start from weights learnt again on the same photographs by version 44's model, whose
centres, blends and errors changed since (`prior45.inc`: the mixers' as differences from
`prior.inc`'s, which archives of versions 29 to 44 keep): komla-jpeg's 36 test images
2,190,748 bytes instead of 2,192,326 (0.07 %, each smaller), the 27 tuning photographs 2,165,304 instead of
2,166,525, 478 files of every kind 136,595,417 instead of 136,613,651 (16 larger, by 69 bytes
at most); the binary is 1.91 MB instead of 1.77. Version 70 learnt the whole start again (the
count families' too, and the mixers' new contexts: the block's surprise so far, its
orientation, the interior's extent) into `prior.inc` alone, with the families' parameters
tuned again, and reads its own version alone (version 69's pjpg reads the older ones): the 82
tuning photographs 4,932,516 bytes instead of version 69's 4,950,980 (0.37 %, each smaller),
55 photographs it did not learn on 0.34 % less, 478 files of every kind 136,121,434 instead
of 136,210,822 (228 larger, 214 of them by under 10 bytes, a panning Motion JPEG clip by
2,992); the binary is 2.28 MB instead of 2.12 (the old versions' tests taken out of the decoder, 0.3 to 0.5 % fewer instructions).
Version 71 rounds the value coders' mixers' and APMs' updates (a floor's half step down at
each drove the weights down), gives their rates and the output's weights by the decision's
kind (a zero, the sign, an exponent bit, a mantissa bit: the final mixer is now all but still
but at the sign), and learns the start again: the 82 tuning photographs 4,925,940 bytes
instead of 4,932,516 (0.13 %, 79 smaller), 55 photographs it did not learn on 0.13 % less,
478 files of every kind 135,937,121 instead of 136,121,434 (60 larger, 56 of them by under
10 bytes, a photograph at quality 97 by 1,006); it takes 0.5 to 1.2 % more instructions, and
the binary is 2.29 MB. Version 72 gives a lossless image's samples' contexts the classes of
JPEG-LS's three local gradients, their sign kept (a near-lossless JPEG-LS image's its own
context's), in three tables and the mixers' and APMs' selectors, and tunes those contexts
again: 145 lossless images 51,593,719 bytes instead of 51,881,373 (0.55 %, 15 larger by 584
bytes in all), 16-bit colour ultrasound DICOM files 9 % smaller, the JPEG-LS images 0.72 %
and the DICOM files 1.52 %; a JPEG image's archive is the same size; 478 files of every kind
135,649,648 instead of 135,937,121; it takes 2 to 3 % more instructions on lossless images.
Version 73 recodes JPEG-LS images with restart intervals (a DRI in the frame, an interval a
number of lines), which version 72 coded as bytes; an image's archive is otherwise the same.
Version 74 gives a lossless colour image's samples, coded on the differences between its
components, the classes of those differences' gradients too, and tunes the lossless contexts
again: 145 lossless images 51,583,642 bytes instead of 51,593,719 (63 larger, by 747 bytes in
all), in up to 1.7 % more instructions; a JPEG image's archive is the same size.
Version 75 tunes the JPEG families' contexts and parameters again (`ac`, `ed`, `dc`, `nz`,
`ne`; komla-jpeg's set, the mixers' contexts and the trained start kept), those of a kept
image's blocks on files that take kept images too: the 82 tuning photographs 4,925,130 bytes
instead of 4,925,940 (0.02 %, 12 larger by 90 bytes in all), 55 photographs it did not tune on
0.02 % less, 41 web-size sets and clips 0.06 % less, 478 files of every kind 135,627,483
instead of 135,639,411 (88 larger, by 1,368 bytes in all); a lossless image's archive is the
same size.
Version 76 recodes JPEG-LS images as CharLS writes them where T.87 and CharLS part: a MAXVAL
below 2^P - 1 (CharLS codes those as if it were 2^P - 1), scans with mapping tables and frames
past 65535 samples a side; 478 files of every kind 135,602,764 bytes instead of 135,627,483
(four JPEG-LS images of such a MAXVAL smaller, the rest the same).
Version 77 codes a colour image's chroma (of 8,192 blocks or more: 1 MP at 4:4:4, 2 MP at
4:2:0) by a second state of the model, in a thread of its own beside the luma, unless the
image takes the one before it as context: compressing an 8 MP 4:4:4 photograph at quality 99
took 9.8 s instead of 12.3 and decompressing it 10.1 instead of 12.6, a 1 MP one 0.91 and 1.01
instead of 1.31 and 1.47, a 12.6 MP 4:2:0 one 2.2 and 2.3 instead of 2.5 and 2.7, a 48 MP
4:2:0 one 7.0 and 7.0 instead of 8.2 and 8.4 (in CPU time up to 6 % more); 56 photographs
0.009 % larger, 478 files of every kind 135,611,752 bytes instead of 135,602,764. The model's
tables are now shared memory wherever threads may code, which spares the system the work
that threads faulting in a private table's pages make for it: a 15 MB input of three
photographs and two text files, in four segments, 11.3 s instead of 13.8, the system's time
0.6 s instead of 2.3.
Version 78 gives the value coders' mixers rows of their own for an image that takes the one
before it as context (a clip's frame, a web size after a larger one, a burst's photograph),
trained apart on 14 files of such images (`./mk.sh kprior`; the rest of the trained start as
it was, so an archive with no such image is as version 77 wrote it but its version byte): 41
web-size sets and clips 0.11 % smaller (21,788,694 bytes instead of 21,812,935, none larger),
19 clips 0.11 % (10,546,762 instead of 10,558,398), 107 pairs of a photograph and a copy
2,351 bytes smaller, 478 files of every kind 135,601,435 instead of 135,611,752 (47 smaller,
2 larger by 67 bytes in all); the binary 0.28 MB larger, peak memory 1 MB more.

Version 79 adds `-r RAW` (see Use): the bytes pjpg has no model of its own for go to a second
file uncompressed, for a stronger general compressor. Over the 478 files the archives come to
133,768,638 bytes and RAW to 2,567,486, bytes the plain archives (135,601,435) code in about
1.85 MB. The archive plus RAW compressed by pjpg itself, against the plain archive: a tar of
five photographs and 1.1 MB of text 1,927 bytes smaller (16,901,809 instead of 16,903,736), a
3 MB photograph with EXIF 1,115 smaller, a camera DNG, two PDFs of JPEG images and tars of
images 20 to 123 bytes larger each (the second file's overhead); with `xz -9e` for RAW, the
DNG 11,758 smaller (its TIFF tables), the tar with text 49,203 larger. An archive made without
`-r` is version 78's but for its version byte, and version 79 reads version 78's archives.

Version 80 gives the byte model paq8px's record contexts: in binary data whose bytes repeat
at one distance (a table's rows, a raster image's lines, an ICC profile's colour tables, an
executable's structures), the bytes one and two records back stand in for contexts that serve
text. Two JPEGs whose ICC profiles hold large tables other than 16-bit grids 18 and 11 %
smaller (447,851 bytes to 368,426, 597,729 to 533,928), a 5D Mark III DNG 11,986 bytes smaller (its
TIFF tables), an uncompressed TIFF 5.1 %, executables 2.6 to 2.8 %, a BMP 1.9 % smaller, a WAV
2.4 % larger; `-r`'s RAW of a Pixel DNG, as bytes alone, 15 % smaller (58,630 to 49,761; `xz -9e`
46,852); text and photographs as before (the 46 training and validation photographs one byte
smaller). 478 files of every kind 135,300,561 bytes instead of 135,601,435 (50 smaller, 78
larger by 449 bytes in all, 51 at most); the time the same within the noise of measuring it
(instructions 0.4 to 0.9 % more on binary data, the same on photographs).

Version 81 recodes images whose blocks end their zeros in ZRLs. libjpeg ends a block's
zeros after its last nonzero coefficient with an EOB; a streaming or hardware encoder that
writes a ZRL for each 16 zeros as they come ends them with ZRLs, then an EOB for any zeros
left (or always an EOB, if it writes a ZRL only when another coefficient follows). libjpeg
decodes such files, Lepton refuses them, and pjpg until now regenerated them only up to the
first such block, the rest kept as bytes. The compressor finds which of the three ways each
scan's blocks follow; the archive holds one decision for the image and, if it is not
libjpeg's way, each scan's. Test files of A10 (a baseline encoder with the standard tables):
at quality 85, 4:2:0, 258,045 bytes with 57,065 trailing ZRLs, 185,320 archived before and
124,889 now, as the same image written libjpeg's way (173,779 bytes) takes; at half size, 4:4:4,
gray, with restart markers and the other way, 28 to 38 % smaller than before (116,653 bytes:
83,047 to 55,895), cut and damaged copies too (a damaged one with a gap of 42 bytes: 83,047 to
55,926). No file of the 478 has such blocks: 42 bytes more in all (the decision).

Version 82 lets lossless images continue earlier ones, as version 7 let a TIFF's JPEG strips
and tiles. A DNG holds the sensor's samples in lossless JPEG tiles (the Pixel's 192 of 256x256,
the 5D Mark III's 384), a TIFF in strips or tiles, and each was coded alone, its edges'
samples predicted without the neighbours they have in the whole image. Now each such image is
kept (its last two rows, and the latest's last samples of each row, with the model's errors and
residuals there), and the next takes the rows above its first from the kept image whose last
rows best continue it, and the samples left of its rows from the image before it where they
continue them. The Pixel's DNG 11,091,370 bytes to 11,027,692 (-0.57 %), the 5D Mark III's
19,652,212 to 19,519,384 (-0.68 %); as one archive (`-s`), whose tiles all continue each other,
0.61 and 0.76 % smaller. Most of the gain is in the tiles' inner samples, as the model no longer
learns from edges predicted without their neighbours. The 478 files 132,380 bytes smaller (DICOM
files of lossless frames from 533 bytes larger to 362 smaller); instructions on a file of 24
tiles 0.16 % more compressing, the same decompressing, and the memory the same.

Version 83 recodes JPEGs that were decoded and saved again better. A photograph edited and
saved, or re-encoded by a site or an app at a finer quantization, holds an earlier
quantization's values requantized: at a place whose step was q0 and is now q, the magnitudes
fall on the multiples of q0/q, rounded, and those between hardly come. The model's contexts
are smooth in a value's size and could not learn that comb. Now each component's 64 places
keep a histogram of the magnitudes coded there (0 to 255), and each decision of a value's
magnitude (whether it is in a range, given it is in a wider one) takes the histogram's share
of that range as one input more. Each plane carries a flag whether it uses them: the
compressor sets it where the plane's values show such a comb, half a bit a value or more, and
in a clip's or a DICOM file's frames, whose histograms learn each place's values over the
frames. Test images of two photographs saved once by cjpeg at quality 80, 92 and 95 code to
the same size; saved at those after 60, 75 and 85, 1.2 to 4.7 % smaller (at 92 after 75,
250,070 bytes to 238,242). A photograph of 20 MP at quality 99 1.81 % smaller, four of six
photographs saved at quality 95, 97 and 99 0.8 to 2.6 %, a DICOM file of 120 colour frames
0.82 %, a Motion JPEG clip 0.85 %. The 478 files 92,990 bytes smaller (41 smaller by 93,171, 112 larger
by 181 in all: the flags). Decompressing takes 0.5 % more instructions where the flag is off
and about 2 % more where it is on; the histograms take 0.5 MB in each model state that uses
them.

Version 84 does the same for the DCs of those planes. A DC is coded as its difference from a
prediction, but it is a value saved again too, on its earlier step's lattice (at quality 92
after 75, the luma's DCs only the multiples of 8/3, rounded). Each component now keeps a
histogram of its DC values as well, and each decision of a DC's difference takes the share of
the values in its range on either side of the prediction, and its sign the share at the one
side against the other. The test images saved twice 0.2 to 2.6 % smaller than version 83's
(at 92 after 75, 238,242 bytes to 232,144: 7.2 % less than version 82's 250,070), the
photograph of 20 MP at quality 99 2.1 % (1,609,506 bytes to 1,576,040; 1,639,129 as version 82's);
instructions about 1 % more where a plane takes the histograms, the same where none does. The
compressor (after version 84, the format the same) also sets the flag where one place's
magnitudes from 2 up show the comb, as a JPEG saved again at quality 93 does at a few places
alone: four photographs saved again at 93 0.10 to 0.29 % smaller, `mma.jpg` 0.095 %.

Version 85 lets a plane take komla-jpeg's finer contexts from its first row, without the
trial, where its blocks repeat. Text, a terminal, a chart or a window drawn at whole pixels
has the same glyphs and icons again and again, block for block, and komla-jpeg's contexts
learn them better; but the trial (version 15) runs over a plane's first rows, where little
has repeated yet, and picks pjpg's, and a plane coarser than quality 90 never tries. Each
plane now carries a flag, which the compressor sets where a quarter or more of its blocks of
eight nonzero AC values or more (256 or more such blocks) are one before them again, exactly;
photographs have none such. Text drawn by Pillow (1280x800, `test/mksynth.py`) at quality 75
148,069 bytes to 127,271 (14 % smaller; komla-jpeg -3 132,182), at 90 218,904 to 191,354
(199,228); a terminal's text 1.9 to 2.0 %, at 4:4:4 5.1 % (73,585 to 69,808; komla-jpeg
70,343); a bar chart at quality 80 and 95 8.7 and 7.4 % (11,371 to 10,384; komla-jpeg
13,044); the photograph of 20 MP at quality 99 0.14 %. Screenshots of web pages and code,
whose text a browser draws at fractions of a pixel, repeat less (10 to 14 % of those blocks)
and stay as they were; the 478 files otherwise within 3 bytes (the flags). Such a plane takes
the memory of the second set as a finely quantized photograph's does (the text at quality 75
25 MB to 62), and the time of its pages (0.42 s compressing to 0.49, 0.44 decompressing to
0.53).

Version 86 codes such a plane's blocks against the blocks before them, as a match model codes
bytes against those before them. Before each block it takes as its candidate the block coded
last after the same left and above blocks (else after the same left, else the same above); and
wherever one of the block's counts or values turns out not to be the candidate's, the block
coded last that began with the same counts and values takes its place. Each decision of a
value then takes the candidate's bit as one input more, by how often such bits have come true
after as many symbols alike, and a block's counts equal to the candidate's are coded as a flag
first where such flags have mostly held. Each plane carries a flag whether it does this, which
the compressor sets where a thousandth or more of its blocks of eight nonzero AC values or
more (256 or more such blocks) are one before them again. Text drawn by Pillow at quality 75
127,271 bytes to 48,811 (62 % smaller; komla-jpeg -3 132,182), at 90 191,354 to 68,939
(199,228); a terminal's text 24 and 25 %, at 4:4:4 39 % (69,808 to 42,642; komla-jpeg 70,343);
the bar chart at quality 80 and 95 29 and 36 % (10,384 to 7,378; komla-jpeg 13,044);
screenshots of code 9.4 and 9.8 % (89,505 to 81,119; komla-jpeg 91,967) and of a web page 5.7
and 6.0 % (149,128 to 140,573; 153,196); `mma.jpg` (20 MP at quality 99) 18 % (1,572,351 to
1,289,258), the DICOM file of 120 colour frames 0.40 %, a Motion JPEG clip 0.66 %. The 478
files 333,589 bytes smaller (30 smaller by 333,666, 63 larger by 77, at most 4: the flags);
most photographs the same, nothing in them repeating, but one of sea and clouds 0.65 % smaller
and one saved at quality 95, 97 and 99 2.0, 3.2 and 4.5 %. Such a plane's tables take memory
(`mma.jpg` 230 MB to 271 compressing, 225 to 264 decompressing) and its blocks time: the text
at quality 75 1.9 % more instructions decompressing (about 0.51 s to 0.54), `mma.jpg` 2.1 %
(about 7.4 s to 8.3: its tables' misses, and its chroma's trial now picks komla-jpeg's slower
contexts); a plane without the flag 0.4 % more.

Version 87 codes first, before a block of such a plane whose candidate has eight nonzero AC
values or more, a flag whether the block is its candidate's whole, where such flags (by how
the candidate was found and whether the blocks before it were their candidates') have held
often enough; where it is, nothing more of the block is coded, and decompressing copies it.
Text drawn by Pillow at quality 75 48,811 bytes to 47,784 (2.1 % smaller), at 90 68,939 to
67,872 (1.5 %); a terminal's text 0.6 and 0.8 %, at 4:4:4 0.8 %; the bar chart 1.1 and 0.9 %;
screenshots of code 0.7 %. The 478 files 196 bytes larger (4 smaller by 119, 7 larger by 315,
at most 168: the DICOM file of 120 colour frames, whose flags start again in each frame); of
the 569 small files one changes, a checkerboard at quality 100, 130 bytes to 141. A copied
block's symbols are not decoded: the text at quality 75 26 % fewer instructions compressing
and decompressing.

Version 88 lets a block of such a plane that has no candidate take as one a window of the
plane's pixels decoded so far, at any offset the compressor picks: text and other drawn
content repeat at any place, a glyph seldom on the 8x8 grid. The offset is coded as the left
block's or the one above's, as a recent block's rows, or in text lines and characters where
the plane's line and character pitches (which the compressor measures and stores) fit it.
Each plane carries a flag whether it does this, set where half or more of the blocks it tries
find such a window close to them (drawn images 76 % or more, photographs and video frames
34 % at most). Text
drawn by Pillow at quality 75 47,784 bytes to 40,923 (14 % smaller; komla-jpeg -3 132,182),
at 90 67,872 to 56,110 (17 %; 199,228); a terminal's text 19 and 23 %, at 4:4:4 16 % (42,308
to 35,504; komla-jpeg 70,343); screenshots of code 17 and 20 % (80,582 to 67,015; komla-jpeg
91,967), of a web page 8.7 and 9.9 % (140,257 to 128,002; 153,196); the bar chart 0.2 and
0.7 %. Photographs and the 478 files the same within a few bytes. The search takes the
compressor's time: the text at quality 75 0.39 s to 0.49 (komla-jpeg 0.73), code 0.31 to 0.75
(komla-jpeg 0.50); decompressing is as fast as before.

Version 89 lets a block that has a candidate (a block before it that its neighbours' or its
symbols' keys found) take a window in its place the same way: the glyph at the block's own
place is nearer than the same glyph's block on the grid elsewhere. The flag whether it does is
by how the candidate was found and how many nonzero AC values it has, and the compressor takes
the window where its cost is below the candidate's distance. Text drawn by Pillow at quality
75 40,923 bytes to 28,633 (30 % smaller; komla-jpeg -3 132,182), at 90 56,110 to 35,238 (37 %;
199,228); a terminal's text 27 and 34 %, at 4:4:4 33 % (35,504 to 23,793; komla-jpeg 70,343);
screenshots of code 17 and 21 % (67,015 to 55,431; komla-jpeg 91,967), of a web page 9.4 and
10.5 % (128,002 to 116,001; 153,196); the bar chart 3.9 and 8.1 %. Photographs and the 478
files byte for byte the same. The search takes more of the compressor's time: the text at
quality 75 0.72 s instead of 0.51 (komla-jpeg 0.73), code 1.08 instead of 0.76 (komla-jpeg
0.50); decompressing is faster, a copied window's block coded in fewer symbols: the text 0.32 s
instead of 0.37, code 0.33 instead of 0.34.

Version 90 recodes an image nested in a nested image too: a thumbnail that keeps a thumbnail
of its own in its Exif segment (a photograph whose site resized it keeping its Exif, the
resized copy then the thumbnail of another), to 8 levels deep. A photograph of 3,131,701
bytes whose Exif thumbnail (19,127 bytes) holds the camera's (4,981 bytes; alone 3,390) takes
1,285,896 bytes instead of 1,289,323, and with `-r` its RAW file 452 bytes instead of 5,417;
the other 477 of the 478 files byte for byte the same.

The compressor's search for a block's offsets then got faster, its archives byte for byte the
same: a window whose mean is too far from the block's to be nearer than the best found so far
is skipped without its pixels read, the rest's errors are summed in 16 bits where the pixels
allow, the windows a character's pitch apart are taken eight at a time, their first row, then
where any is below the best found their second, those of the eight below it found at once, and
those of the other rows 64 sixteens at a time, a row of all of them at a time, each sixteen kept
or dropped without a branch. The text at quality 75 compresses in 0.44 s instead of 0.66
(komla-jpeg -3 0.67), code in 0.54 instead of 1.11 (komla-jpeg 0.48), the web page in 0.78
instead of 1.46 (komla-jpeg 0.63), for 2 MB more memory; decompressing takes the same time.

Version 91 lets a chroma plane of the luma's size (4:4:4) take the luma's offsets: where the
luma's block took a window, the chroma block's flag whether it takes one is by that, and where
it takes one a flag says whether it is at the luma's offset, in place of the offset. Choosing
a luma block's window, the compressor favours one whose chroma window is near the chroma
block's. A screenshot of code in colour at 4:4:4, quality 75, 48,382 bytes to 47,190 (2.5 %
smaller; komla-jpeg -3 64,522), at 90 71,961 to 70,806 (1.6 %; 103,451); images whose chroma
takes no offsets (the screenshots at 4:2:0, a web page's at 4:4:4, photographs, the 478 files)
byte for byte the same.

Version 92 learns the trained start on: 48 rounds more on the 63 photographs (64 in all), then
16 in which the value coders' APMs learn too, each of their rows that a photograph moved
starting from the photographs' mean instead of the identity (`ja_ac`, `ja_ed`, `ja_dc` in
`prior.inc`, 0.74 MB), then the kept images' rows again. On files it was not trained on,
komla-jpeg's 36 test images take 2,164,314 bytes instead of 2,166,675 (0.11 % fewer), the 19
validation photographs 614,803 instead of 615,446 (0.10 %), the 33 files of the corpus
5,791,464 instead of 5,793,789 (0.04 %), four files that take kept images 2,844,097 instead of
2,844,336; the 478 files of the round-trip sets take 134,668,669 bytes instead of 134,687,817,
the 567 small files 1,132,095 instead of 1,134,371 (417 smaller, 23 larger); of the 57
high-quality files 48 are smaller and 9 larger (5,344 bytes fewer in all), those at quality 97
and 99 a little larger, `mma.jpg` 1,286,209 bytes instead of 1,285,896. The binary is 3.56 MB
instead of 2.81, peak memory 0.7 MB more, the instructions the same. More rounds overfit: at
128 the test images and the photographs a little smaller, the corpus and the kept images'
files larger.

The compressor then sets a plane's offsets flag (version 88) only where the same holds of the
blocks it tries of strong detail (their AC values times their steps adding up to 256 or more)
too, archives of version 92 still. Frames of a video game, 3840x2160 at quality 90 and 4:2:2,
had their smooth chroma take offsets, windows a few pixels off near enough to their weak
blocks, and five of 28 were 5 to 12 % larger than before version 88; the 28 take 12,340,415
bytes instead of 12,513,197 (1.4 % fewer, and fewer than versions 84 to 87 took), one of the
five 444,821 instead of 497,236 and compressed in 3.7 s instead of 15.3. The 478 files, the
small files, the photographs, and the drawn images at quality 15 to 95 byte for byte the same.

Version 93 blends an edge coefficient from an eighth prediction: version 51's second, the
continuity of the values each side extrapolates, of the two blocks' coefficients each pushed
3/4 of its step further from 0 and extrapolated 3/4 of a pixel instead of half. The 28 frames
of the video game take 12,333,269 bytes instead of 12,340,415 (0.06 % fewer), the 27 training
photographs 2,134,202 instead of 2,134,497; komla-jpeg's 36 test images 2,164,117 instead of
2,164,314, the 19 validation photographs 614,622 instead of 614,803, the 33 files of the
corpus 5,790,128 instead of 5,791,464, the four files that take kept images 2,843,983 instead
of 2,844,097; the 478 files of the round-trip sets 134,655,447 instead of 134,668,669 (185
smaller, 69 larger), the 567 small files 1,132,005 instead of 1,132,095; of the 57
high-quality files 38 are smaller and 19 larger (2,508 bytes fewer in all), `mma.jpg`
1,286,421 bytes instead of 1,286,209. Decompressing takes 0.4 % more instructions,
compressing 0.3 %; memory the same.

Version 94 codes a DC by contexts of the gradients across its block's boundaries above and
to the left of values pushed from 0: the block's first row or column and the neighbour's,
whose sums the boundary rows' pixels' sums alone depend on, a chroma block's a whole step
further from 0, a luma block's a quarter; and an edge value by a context of version 93's
eighth prediction. The 28 frames of the video game take 12,321,232 bytes instead of
12,333,269 (0.10 % fewer), the 27 training photographs 2,134,028 instead of 2,134,202;
komla-jpeg's 36 test images 2,164,058 instead of 2,164,117, the 19 validation photographs
614,537 instead of 614,622, the 33 files of the corpus 5,788,299 instead of 5,790,128, the
four files that take kept images 2,843,398 instead of 2,843,983; the 478 files of the
round-trip sets 134,635,350 instead of 134,655,447 (171 smaller, 74 larger), the 567 small
files 1,131,999 instead of 1,132,005; of the 57 high-quality files 42 are smaller and 13
larger (6,935 bytes fewer in all), `mma.jpg` 1,286,332 bytes instead of 1,286,421.
Decompressing takes 0.09 % more instructions, compressing 0.17 %; peak memory 0.3 MB more
(A10's 55 MB).

Version 95's DC fit takes the terms of those pushes, a whole step, as four inputs more: in the
gradients across the boundaries above and to the left and in their plain differences. The 28
frames of the video game take 12,314,812 bytes instead of 12,321,232 (0.05 % fewer), the 27
training photographs 2,133,530 instead of 2,134,028; komla-jpeg's 36 test images 2,163,667
instead of 2,164,058, the 19 validation photographs 614,414 instead of 614,537, the 33 files
of the corpus 5,785,743 instead of 5,788,299, the four files that take kept images 2,843,133
instead of 2,843,398; the 478 files of the round-trip sets 134,611,119 instead of 134,635,350
(180 smaller, 23 larger by 67 bytes in all), the 567 small files 1,131,906 instead of
1,131,999; of the 57 high-quality files 51 are smaller and 6 larger (10,077 bytes fewer in
all), `mma.jpg` 1,283,704 bytes instead of 1,286,332. Decompressing takes 0.07 % more
instructions, compressing 0.10 %; peak memory 0.2 MB more (A10's 55 MB).

Version 96 names mozjpeg's and jpegli's quantization tables as it names the IJG library's:
mozjpeg's eight other table sets (its `cjpeg`'s default is set 3) and jpegli's tables, each at
quality 1 to 100 (`cjpegli`'s default, distance 1.0, is quality 90). Kodak's 24 photographs
saved by jpegli at quality 50, 75, 90 and 95 take 80, 65, 42 and 30 bytes fewer each (0.33 to
0.03 %), the 24 at `cjpegli`'s default 1,975,188 bytes instead of 1,977,679; of the 478 files
of the round-trip sets one is mozjpeg's (49 bytes fewer), of the 567 small files three (55
bytes fewer each); the other sets are the same. The binary is 33 KB larger, its time and
memory the same.

Version 97 names jpegli's Huffman tables, which it optimizes for all the scans that share
them, and its scan headers: the decompressor counts every scan's symbols before it writes the
first. The 28 photographs saved by `cjpegli` take 2,168,856 bytes instead of 2,173,535 (110 to
194 fewer each, a header's 229 bytes 42), twelve of its other settings 1,002,580 instead of
1,004,104; three of the 478 files of the round-trip sets 13 bytes fewer, three of the small
files 11; the other sets are the same. Decompressing a jpegli image takes no more instructions
than before (the second walk over its scans costs less than the header bytes it saves).

Version 98 teaches the byte model five typical headers before the first byte, nothing coded
(an Adobe image's, a small JFIF one, a grey one, a progressive one and a JFIF one as libjpeg
writes it), and gives a header byte its place in its segment as context (between segments, a
marker, a length's bytes, a frame header's fields, JFIF's). A small image's header costs 10 to
14 bytes less: the 615 small files take 3,871,166 bytes instead of 3,883,398 (0.31 % fewer),
the 478 files of the round-trip sets 134,601,460 instead of 134,611,057; komla-jpeg's 36 test
images 2,162,830 instead of 2,163,667, the 57 high-quality files 38,184,319 instead of
38,185,675. An archive's start takes some 3.2 M instructions more, about a millisecond (a 1.2
KB image's 18 % more), and 0.3 to 2.7 MB more memory.

Version 99 recodes a DICOM file's frame split over several items (fragments of N KB, as
DCMTK's `dcmcjpeg +fs N` writes them) as one image, where version 98 recoded it only up to its
first item's end: pydicom's ultrasound frame, lossless in items of 4 KB, takes 100,637 bytes
instead of 158,146 (in one item, 100,633), in JPEG-LS 100,581 instead of 255,873, two 800x600
baseline frames 48,313 instead of 70,445. Other files' archives are the same size.

Version 100 codes the planes of an RGB or CMYK image (its components of one sampling and one
quantization table, as a YCbCr image's are not) as their differences from an earlier plane,
where the compressor's guess of the bits finds that a tenth cheaper or more, and an RGB
image's green plane first where it has no more nonzero values than red (to 1/256): red less
green, blue less green. 96 RGB photographs (Kodak's, `cjpeg -rgb` at quality 50, 75, 90 and
95) take 12,875,371 bytes instead of 13,577,576 (5.2 % fewer, each 2.9 to 9.1 %: 6.2 % at
quality 50, 4.6 % at 95), two TIFFs of RGB JPEG strips 8.5 and 8.9 % fewer, CMYK images 1.2 to
4.2 % fewer, 12-bit RGB ones about 2 to 3 %; two small RGB images decompress in 13 and 16 %
fewer instructions (fewer values to decode). Of the 478 files of the round-trip sets 13 take
85,538 bytes fewer, the others the same; of the 615 small files one takes 31 fewer.

Version 101 adds `-b` (see Use): a large image coded in two bands, each by a model state of
its own, beside each other. Of the 478 files of the round-trip sets 28 hold an image it codes
so (images of 2^17 blocks or more); with `-b` they take 63,598 bytes more (0.071 to 0.64 %
each; 0.047 % of the 134,515,922 bytes of all 478), and without it each archive is version
100's but for its version byte. Six of them, without `-b` and with it (the least of three
runs, four CPUs):

| Image | Archive | with `-b` | Compressing | with `-b` | Decompressing | with `-b` |
|---|---:|---:|---:|---:|---:|---:|
| 4096x3072 4:2:0, 1.41 MB | 802,428 | 804,853 | 3.38 s | 2.23 s | 3.99 s | 2.06 s |
| 6000x4000 gray, 1.31 MB | 641,561 | 643,677 | 4.22 s | 2.80 s | 4.31 s | 2.18 s |
| 4096x3072 4:4:4 progressive, 1.58 MB | 888,635 | 891,023 | 5.89 s | 3.64 s | 4.61 s | 2.97 s |
| 3840x2560 4:2:0 progressive, 3.37 MB | 2,889,958 | 2,892,421 | 8.73 s | 5.59 s | 9.75 s | 5.12 s |
| 3840x2160 4:4:4 progressive, 6.11 MB | 5,202,322 | 5,205,992 | 18.65 s | 10.05 s | 18.44 s | 10.04 s |
| 3840x2560 gray progressive, 0.88 MB | 564,536 | 568,158 | 2.76 s | 2.08 s | 3.40 s | 1.93 s |

Peak memory, compressing and decompressing: the first 73 and 70 MB without `-b`, 94 and 90
with it, the second 72 and 69, 84 and 81, the fifth 176 and 165, 231 and 201.

Version 102 holds the image kept for the next one while a photograph's nested images (its
thumbnail) are coded, and gives it back as it was before each of them and after them: a
thumbnail took the photograph's pixels in place of its coefficients (or cut or turned them),
and the next image, a copy of the photograph or the next shot of a burst, found only those. A
1152x864 photograph with an EXIF thumbnail (848,887 bytes; 614,770 alone) twice takes 615,944
bytes instead of 627,163, four shots of a burst (1600x1200 crops of one photograph, moved and
with noise added, each with a thumbnail) 346,123 instead of 491,726 (341,580 without the
thumbnails). A smaller image of the kept one's shape that takes its pixels takes them reduced
as far as its size allows, as a photograph kept for its own thumbnail is kept: two 4096x3072
photographs with thumbnails decompress in 119 MB at most (135 before, 152 with the pixels
whole) and compress in 204 (144 before, when the second took only the first's pixels; 191 for
the two without thumbnails). The 478 files of the round-trip sets and the 615 small files take
the same bytes as with version 101.

Version 103 codes, in an image that takes the kept image's blocks as context, a flag for each
block whether it is the kept block, and copies it where it is: an edited copy (a dialog over a
web page, a line of code changed, a caption over a photograph) or a still scene's next frame
coded each such block's symbols, about 1.5 to 2 bits a block. The compressor takes the flags
for a plane where they cost fewer bits than it guesses the blocks they copy cost; and it no
longer takes offsets for blocks the kept block predicts. A web page then with a dialog takes
119,052 bytes instead of 135,361 (the page alone 116,163), code then with a line changed
56,848 instead of 67,557 (55,600), a photograph then with a caption 61,176 instead of 65,241
(57,841), 12 frames of a still scene with a moving patch 59,860 instead of 77,633, a DICOM
file of 3D colour frames 2,522,727 instead of 2,694,475; those decompress faster (the DICOM
file in 17.7 s instead of 23.4). The 478 files of the round-trip sets take 134,323,480 bytes
instead of 134,515,922, the 615 small files 3,870,937 instead of 3,871,135, the 17 Xiph clips
10,352,726 instead of 10,358,814 (two of them, of still backgrounds, 2.4 % smaller, the others
within 5 bytes). Version 103 reads versions 100 to 102 too.

Version 104 takes runs of 32 KB or more that repeat bytes before them out of the input before
it is cut into segments, and the decompressor puts them back as copies: a file stored twice in
a tar, a photograph sent again after another, a frame repeated in another segment, random
bytes twice. A run is cut so that an image (or image in text) is in it whole or not at all, as
a run that cuts an image leaves the rest of it to be coded as bytes. The search takes 4.6 ms a
MB (60 MB of random bytes in 0.28 s). As `pjpg c` makes them, a photograph six times (8.5 MB)
takes 802,453 bytes instead of 1,604,928, in 4.2 s instead of 5.1 and 80 MB instead of 387
(with `-t 1` in 3.5 s instead of 8.7); two photographs three times each 1,293,588 instead of
2,591,211; a photograph, another and the first again 1,255,035 instead of 1,855,602; a tar of
24 JPEG files and three texts (11 MB) with three of the JPEG files and a text in it again
4,638,058 instead of 5,386,399; 4.5 MB of random bytes twice 4,500,037 instead of 9,000,010.
An input without such runs takes version 103's archive but for the version byte: the 615 small
files and 40 pairs of synthetic screens take the same bytes, and of the 478 files of the
round-trip sets five are smaller (two DICOM files of ultrasound frames by 281 and 631 bytes, a
photograph twice by 58) and one larger by 56 bytes (a DICOM file of 3D colour frames, whose
seven repeated frames the kept image copied already), 134,322,423 bytes instead of
134,323,480. Version 104 reads versions 100 to 103 too.

Version 105 codes a lossless image's samples plus an offset modulo 2^16 where some of them are
above the frame's precision, as a damaged image's are: past the damage its decoder resumes
with each row's first sample off by what it misread (each row's first sample is predicted from
the one above), so the rest of the image is the same picture plus a constant modulo 2^16, its
dark places wrapped past 0 to near 2^16. The compressor takes the offset that starts the
samples after the widest range of values few of them have (in steps of 256, 2^-14 of the
samples at most in each), where that leaves the others fewer bits, and codes the samples as
16-bit ones whose highest bit is that of most, the rest (the garbage decoded at the damage)
coded whole; an image without such samples codes the offset 0. A Canon raw file with 4 KB
zeroed in its image, which pjpg stored whole (7,489,126 bytes), takes 6,338,446 (the file
undamaged 6,248,700), another with 2 KB zeroed 7,810,324 instead of 8,974,224 (undamaged
7,636,139), a damaged 12-bit lossless test image 412,843 instead of 458,097 and a cut one
244,194 instead of 257,241; a file damaged in 20 places, which leaves nine tenths of its rows
garbage rather than offset, is still stored whole. The compressor also cuts an image short
where its scan's data went bad when bytes written over it hold markers that parse as segments
after the scan (random bytes: their FF C4, say, a bogus Huffman table), where it took the
image as bytes whole: the Canon file with 64 KB of random bytes in its image 6,777,095 instead
of 7,073,847, 30 copies of 15 test images with 4 KB or 512 random bytes in them 7,573,339
instead of 7,715,031 (8 smaller, none larger). The 478 files of the round-trip sets take
134,264,135 bytes instead of 134,322,423 (but for those two, within 4 bytes), the 615 small
files 3,870,772 instead of 3,870,937 (three with random bytes in them 47 to 65 bytes smaller,
the lossless ones within a byte), and 180 damaged copies of the corpus's images the same.
Version 105 reads versions 100 to 104 too.

After version 105, `-t N` counts every thread pjpg runs against N: each segment's thread
started its image's chroma thread too (and `-b` its halves' and their chroma's), so a
segmented input on `-t 4` ran up to 8 threads. A chroma or band thread that finds none left is
coded by the thread that would have started it, after the part beside it, to the same archive.
A tar of 9 photographs (22.6 MB, 6 segments) on `-t 4` compresses about 5 % faster (28.3 to
34.5 s against 29.4 to 35.9 over five runs) and decompresses about 8 % faster (25.6 to 33.4 s
against 29.7 to 35.4); on `-t 2` it now takes 43 to 46 s instead of 33 to 37, since it ran
four threads before.

Version 106 gives a lossless image's samples (but a near-lossless JPEG-LS image's) a match
model: each sample's six neighbours (W, N, NW, NE, WW, NN) and its colour in the mosaic are
hashed to a table of one to two entries a sample (16 KB to 4 MB), each the sample last coded
after them, and where the entry's check holds, that sample is a candidate for the value coder,
with a state by how often it came again there and how many of the image's last candidates were
right. Images with few values or repeated areas gain most: JPEG-LS images made from three of
pydicom's test images take 9,017 bytes instead of 16,960 (12 bits, 528 values), 6,478 instead
of 8,436 (8 bits) and 149,082 instead of 155,948 (an ultrasound image of 67 values); a
two-frame ultrasound image in JPEG-LS 29,273 instead of 31,389, the multi-frame DICOM files of
lossless frames 0.1 to 2.7 % less. The 478 files of the round-trip sets take 134,212,301 bytes
instead of 134,264,135 (58 smaller, 7 larger by 16 bytes in all; the photographs the same),
the 615 small files 3,869,538 instead of 3,870,772. It costs 0.5 % more instructions on a
lossless image (times within their noise) and 4 MB more memory on a large one. Version 106
reads versions 100 to 105 too.

Version 107 codes the samples of a lossless image that takes few of its range's values as
their places in a map of those values, coded first (each value's distance from the one before,
mostly the distance before again): 8-bit data scaled to 16 bits, an ultrasound image's
palette. The compressor takes the map where, near the values of most samples, fewer than a
quarter of the values are taken; the frame before, as context, has its samples mapped too.
JPEG-LS images made from pydicom's test images take 52,248 bytes instead of 149,082 (an
ultrasound image of 67 values) and 4,703 instead of 9,017 (a 12-bit MR image whose values are
8 apart); four frames of the ultrasound image, a rectangle of each moved, 91,978 instead of
266,067; a 16-bit test image made from an 8-bit one 29,695 instead of 79,585. The 478 files of
the round-trip sets take 134,148,844 bytes instead of 134,212,301 (14 smaller, 14 a byte
larger), the 615 small files 3,869,237 instead of 3,869,538; the time and memory are the same.
Version 107 reads versions 100 to 106 too.

Version 108 gives the lossless family's mixers a trained start, as the JPEG families' have had
since version 29: learnt in 8 rounds from 14 lossless images made from the even Kodak images
(`test/mkll.py`: lossless JPEG and JPEG-LS, grey and RGB, 8 to 16 bits, two camera mosaics,
two near-lossless images, crops from 4,096 samples; `./mk.sh lsprior 8`), none of them in the
test sets. The 154 lossless files take 48,272,401 bytes instead of 48,282,960 (111 smaller, 5
larger by 24 bytes in all), small images most: a 12-bit MR image 3,918 instead of 3,976, an
8-bit test image of 97 samples 77 instead of 82, a Canon sRAW 271,419 instead of 271,723. The
478 files of the round-trip sets take 134,135,636 bytes instead of 134,148,844, the 615 small
files 3,867,749 instead of 3,869,237. The table is 0.43 MB of the program's 4.1 MB; it adds no
work a sample. Version 108 reads versions 100 to 107 too, their lossless images from the plain
start.

Version 109 teaches the byte model version 98's five typical headers only when the input
holds a JPEG's start (as bytes, or as base64, hex, ASCII85 or a C array's text), a bit after
the size class saying so: for other bytes they cost an archive's start 3.5 ms, in the pages
they reach, and 5 to 18 bytes. The byte model's counters then are private memory made at
once, in 2 MB pages. An empty input takes 3.0 ms to compress instead of 4.7, a 1 KB text 5.2
instead of 8.0, 250 KB of text 168 ms instead of 192; the 21 small raw files 0.224 s
compressing and 0.221 s decompressing instead of 0.304 and 0.295 (komla-jpeg 0.249 and
0.250), their archives 30,586 bytes instead of 30,752. Images are as before: the 478 files of
the round-trip sets take 134,135,609 bytes instead of 134,135,636, the 615 small files
3,867,742 instead of 3,867,749, with the same time and memory. Version 109 reads versions 100
to 108 too.

Since version 109 the compressor's pre-pass also takes a run that holds a JPEG image's scans
whole but starts in its headers, from the segment where the repeat starts: the same photograph
again with its metadata changed (a date in its EXIF, an XMP packet added, a thumbnail made
again), its bytes before that segment coded as bytes. Not where the image repeated is the one
just before it and the two are likely coded in one segment: there it takes that image's
coefficients (version 65's copy), and its headers and thumbnail their contexts. The archive's
format is the same (version 109's decompressor reads it). Photographs of 4.5 and 6.1 MB and
the first again with a date changed in its EXIF (15.1 MB) take 8,685,291 bytes instead of
12,156,198 (8,679,273 without the third), in 16.2 s instead of 17.9; with an XMP segment added
instead of the date changed, 8,679,334 instead of 12,156,234; the first and its copy with the
date changed (9.0 MB, the two in two segments) 3,482,659 instead of 6,953,860, in 16.5 s of
CPU instead of 34.9. The 478 files of the round-trip sets, the 615 small files and the 154
lossless ones take the same bytes.

Version 110 lets an image take as its context an earlier image of the run, not only the one
kept before it: a part of a new kind (8) gives the earlier image's place (the bytes from its
end to the next part's start, and its length) and how it is kept (its coefficients, or its
pixels, reduced 2, 4 or 8 times where it is that much larger), and each side parses those
bytes again, the decompressor from its output, and keeps that image as version 8's or version
9's kept part would be. The compressor remembers the last 1,024 images it coded whole (not
nested nor in text, neither cut nor with gaps, of 64 luma blocks to 2^20 blocks) and takes one
whose coefficients and steps are the image's (a hash of them: the same photograph saved again
progressive or with other Huffman tables, by jpegtran), else, where the image kept is not of
the image's picture, the one of the last 256 whose thumbnail (version 57's) is nearest the
image's, if near enough (both 64 pixels or more each way): one of its planes' sizes (the
photograph at another quality), else of another size or sampling (its pixels). Kodak's 24
photographs at qualities 95, 90, 75 and 50 (8.2 MB), the 24 of each quality together, take
3,700,238 bytes instead of 5,890,018 (each photograph's four together 3,328,940, as before),
in 21.2 s instead of 20.7 compressing and 17.6 instead of 18.6 decompressing, in 73 MB instead
of 63; three photographs at quality 90 and the first again saved progressive by jpegtran
190,381 instead of 301,567; the three and the three at quality 75 278,420 instead of 382,534;
the three at 768x512 and then at 384x256 266,729 instead of 298,260, at 192x128 and then
768x512 255,870 instead of 260,560; a gray copy of a photograph, another and the photograph
212,681 instead of 279,299; a photograph, another and the first at 4:2:2 218,212 instead of
270,716, at 500x333 209,121 instead of 241,633; 350 overlapping 128x128 crops of five
photographs 767,141 instead of 768,641. The 478 files of the round-trip sets, the 615 small
files and the 154 lossless ones take the same bytes as before. Version 110 reads versions 100
to 109 too.

Since version 111 an image of a segmented archive's segment (an input of 8 MB or more) may
take as its earlier image one of the segments before it, as it may one of its own: the
compressor first parses each segment's input for the images it may keep (`PjCoro::ref_scan()`,
in threads), and each segment's run looks among those of the segments before it too, after its
own; the decompressor of that segment waits until the segments before it have given the
image's bytes (their outputs are read as they grow), then parses it as version 110 does.
Kodak's 96 images by quality and the 24 at qualities 90 and 50 saved progressive by jpegtran
(11.3 MB, three segments) take 3,704,520 bytes instead of 6,648,049 (one run, `-s`:
3,701,241), in 12.8 s instead of 12.4 compressing on four CPUs and 25.5 instead of 32.0 on
one, 17.8 s instead of 10.7 decompressing on four CPUs and 21.0 instead of 26.2 on one; 12
photographs of 3000x2000 a few pixels apart (9.5 MB, two segments) 2,659,069 instead of
2,895,889 (`-s`: 2,657,839), in 18.9 s instead of 18.1 compressing and 28.0 instead of 19.3
decompressing on four CPUs: a segment whose first image takes the last of the segment before
it waits for nearly all of it, so its decompression loses the threads' speed (and gains the
archive's bytes). The 478 files of the round-trip sets and the 615 small files take the same
bytes as before. Version 111 reads versions 100 to 110 too.

Since then the compressor (its archives version 111's) also takes as an earlier image one
whose picture the image's is turned or mirrored from, as jpegtran turns it, or cut from,
turned or not: it turns the image's thumbnail back by each of jpegtran's seven transforms and
compares it with the earlier images' (`PjCoro::thumb_turn()`), and looks for it as a part of
the latest 64 images' thumbnails, at places half a cell apart, where it spans a third of their
sides or more (`crop_diff()`); where the earlier image's coefficients give the image's planes
through such a transform or as a crop (`JModel::kt_usable_of()`, as version 55 tests the image
before), they are kept, and version 55's transforms and crops take them. Eight of Kodak's
photographs at quality 90 (4:4:4), then each turned a quarter, then seven 480x320 crops of
them (2.8 MB) take 832,302 bytes instead of 1,985,269 (the eight alone 832,058), in 3.5 s
instead of 5.9 compressing and 2.7 instead of 6.3 decompressing; the eight at quality 75
(4:2:0), then mirrored, then seven 512x384 crops (1.4 MB) 416,151 instead of 1,031,975 (alone
415,977). After a photograph at quality 90 and two others, the first turned, transposed or
mirrored takes 19 to 58 bytes instead of about 140,000; cut on block lines to 260x180 up to
700x500, baseline or progressive, 19 to 45 instead of 18,237 to 127,848; turned and cut 62
instead of 46,032; saved again mirrored at quality 85 10,818 instead of 122,471. In a
segmented input a turned copy and a crop, in the second segment, of a photograph in the first
take 81 bytes instead of 142,010. Not found: a crop of under a third of a side, one cut off
block lines and saved again, a turned copy saved again with other sampling. The 478 files of
the round-trip sets, the 615 small files, the 154 lossless ones, the 41 web-size sets and the
segmented inputs above take the same bytes as before; 96 photographs with no copies among them
(4.8 MB) compress in 14.0 s instead of 15.0 (the least of two runs). Version 111's
decompressor reads the archives.

Version 112 also takes a crop cut off an earlier image's block lines and saved again, whose
coefficients then do not give the earlier image's: where the crop's thumbnail is found as a
part of the earlier image's (now at every place half a cell apart, `PjCoro::crop_diff()`),
nearer than any image as a whole, the earlier image's pixels are kept as they are, and the
crop takes a rectangle of them as version 58's thumbnails do, at the place about the
thumbnail's whose pixels differ least from the crop's (`JModel::ks_pick()`); a crop of the
earlier image's shape, which took the whole of it resampled, first codes whether it takes a
rectangle. After a photograph at quality 90 (4:4:4) and two others, eight crops of it saved
again, seven at places off its block lines (300x200 to 700x300, at qualities 75 to 95, 4:4:4
or 4:2:0) take 5,616 to 28,232 bytes instead of 24,901 to 111,459, its crop at 100,50 saved
again 13,668 instead of 70,995; eight photographs at quality 90, then a crop of each so cut
and saved again (1.6 MB), 896,976 instead of 1,185,099 (the eight alone 832,058), compressing
in 3.7 s and decompressing in 3.5, about as before. The 478 files of the round-trip sets take
2 bytes more (the flag), the 41 web-size sets 2 fewer, the 615 small files, the 154 lossless
ones and the segmented inputs the same bytes; 96 photographs with no copies among them
compress in 11.8 s instead of 11.9 (the least of two runs). Version 112 reads versions 100 to
111 too.

Version 112's compressor now also finds a part of an earlier image resized smaller, as a web
page's sizes of a photograph are (a 16:9 or square part at 480x270 or 300x300): the crop's
thumbnail is looked for at sides 2^(i/16) times its own too (`PjCoro::scrop_diff()`), and the
rectangle of the kept pixels it takes is found about the place and sides so found, by the
sampled pixels, then by the kept pixels' means over the crop's 4x4 cells at fractions of a
pixel, then by bits (`JModel::ks_pick()`); the archive is version 112's, the rectangle version
58's. After a photograph at quality 90 (4:4:4), eight parts of it, a half to five sixths of it
each way, resized to 192x128 up to 480x384 and saved at qualities 80 to 90 take 3,839 to
11,315 bytes instead of 8,635 to 54,442 (about as each alone); the 41 web-size sets 22,742
bytes fewer (a web page's sizes of a photograph 81,275 instead of 98,242). The 478 files of
the round-trip sets, the 615 small files, the 154 lossless ones and the segmented inputs take
the same bytes, and the time is about as before.

Where the image kept is a thumbnail smaller than the image, which is then taken resampled up,
the compressor now also looks for earlier images as large as the image (`PjCoro::ref_find()`):
two web pages' sizes of a photograph take 68,629 and 35,328 bytes instead of 81,275 and
38,126; the 41 web-size sets 15,444 fewer, the other sets above the same bytes.

Where the image kept is of the image's frame but of another picture (unrelated photographs of
one size), the compressor no longer searches it for a motion, a tone curve and a tile field
(`JModel::tmp_far()`, by the ranks of the two images' means in cells of 16x16 pixels, their
sums over the motions in 32-bit lanes and, where every cell is judged, over rectangles from
sums from the corner): eight photographs of 768x512 compress in 10.5 G instructions instead of
14.2 G (decompressing them takes 9.7 G), in the same bytes, as do the other sets above.

Version 113 counts an Exif block with no TIFF structure in it (shorter than a TIFF header, or
not marked 42), which a decoder skips whole, as no error, as pjpg's parser meant to
(`pjpg0::fatal_for_decoding()`): its parse ended in an error there, and the image, its
thumbnails with it, was coded as bytes. An image whose Exif segment holds a JPEG with no TIFF
header before it takes 785 bytes instead of 1,120. The compressor also looks once more, for an
image, inside the bytes a candidate it refuses has parsed, from the first FF D8 FF after its
start (once: the bytes that candidates found there parse are not looked at again), so a
photograph cut short before its frame, as a download stopped in its first kilobytes, codes its
Exif thumbnail, whole or cut, as a JPEG: five photographs with thumbnails of 6 to 19 KB, cut
in the middle of the thumbnail, just after it and just before the frame's scan, take 87,858
bytes instead of 121,536 (21 to 34 % fewer each). The 478 files of the round-trip sets, the
154 lossless ones, the 41 web-size sets and the segmented inputs take the same bytes, the 615
small files 1,088 fewer (a photograph's first 5,179 bytes 3,476 instead of 4,657; four copies
of a small image in four APPn segments of an image whose Exif segment holds no TIFF header,
1,398 instead of 1,305: each copy recoded, which the byte model took as repeats). Version 113
reads versions 100 to 112 too, as they were made; version 112's refuses version 113's.

Version 114 recodes a JPEG image in an HTTP body sent in chunks (`Transfer-Encoding: chunked`,
as a WARC file's responses and a capture's often are), which a chunk's line (its length in
hex, then CR LF) cuts every few kilobytes, whole: the chunks are a text whose bytes are coded
as any text's (its images as images), with their lengths (less 1); the last may be cut short
by the input's end. The image must start a chunk (one starting inside a chunk, as a frame of a
multipart stream sent in chunks, is not found), the chunks be of 16 bytes to 16 MB and their
lengths' digits of one case. A photograph of 145,746 bytes in chunks of 4 KB takes 102,547
bytes instead of 105,441 (alone 102,492), in chunks of 20 to 3,000 bytes 102,555 instead of
104,271, of 100 bytes 102,532 instead of 143,912, with lengths in upper case 102,544 instead
of 133,617, cut short in a chunk 50,238 instead of 51,916. An image in a text (base64, hex,
ASCII85, a C array, DICOM items or HTTP chunks) now also takes an earlier image as the kept
part (version 110), and is one that a later image takes, in a text or not (the texts' bytes
are kept for that, at most 256 MB of them): four photographs, the fourth the first again, in
mails of other line widths take 296,540 bytes instead of 397,340 (as files 296,473), in chunks
296,633 instead of 458,936, in one base64 block 296,427 instead of 397,227; fourteen
photographs in base64 and again in reverse order 422,053 instead of 728,399; a WARC file of
five chunked responses (photographs of 146 and 169 KB, the first again last, and two small
images) 163,475 instead of 378,053 (its bodies sent whole: 163,193, as before). 25 MB of
mails, responses chunked and whole and random bytes take 4,888,498 bytes instead of 10,629,987
with `-s` (44 s compressing instead of 110, 21 decompressing instead of 48), and 8,719,268
instead of 12,052,438 segmented (a segment now cut before the chunk's line or DICOM item's tag
before its image). Inputs with no text take the same bytes: the 478 files of the round-trip
sets, the 615 small files, the 154 lossless ones, the 41 web-size sets and the segmented
inputs. Version 114 reads versions 100 to 113 too, as they were made; version 113's refuses
version 114's.

Version 115 puts an SQLite database's payloads together again before the input is compressed.
SQLite keeps a row (or an index's key) too long for a page's cell in a chain of overflow
pages, each one's first 4 bytes the next one's number, so that a JPEG image in a BLOB is cut
every page (4 KB by default), its first bytes, in the cell, usually on a page written after
the others: pjpg coded nearly all of it as bytes. Now each chain's bytes are put after its
cell's own, where the number of its first page was, and the pages' numbers left out, before
the input is compressed (with a table of the chains after it: where each one's number was, its
length, its pages); an index's chains only where they hold a JPEG image's start (an index of a
text column's keys took 0.2 % more). The databases are found where "SQLite format 3" starts a
header SQLite writes, the chains in the cells of their table and index pages, each checked to
the end (its pages' numbers in the database, none twice nor another chain's, the last pointing
to none). Twelve photographs (596,964 bytes, alone 301,029) in a database of 4 KB pages take
304,997 bytes instead of 569,018, of 1 KB pages 301,270 instead of 573,420; an MBTiles file of
409 map tiles of 256x256 (3,272,704 bytes; its tiles alone 1,687,127) 1,705,281 instead of
2,045,655; databases of photographs with rows deleted and added since, with auto_vacuum
546,062 instead of 1,036,411, without 669,281 instead of 932,121 (pages left by the rows
deleted coded as bytes), in a WITHOUT ROWID table 275,601 instead of 506,548, in WAL mode
172,077 instead of 318,168, of 512-byte pages 218,368 instead of 407,165, of 64 KB pages (most
of the photographs in their cells) 224,720 instead of 260,312; a tar of three databases
573,774 instead of 1,190,723. Text gains too: 13.8 MB of text in BLOBs takes 427,112 bytes
instead of 803,510 (pages of 1 KB) and 428,075 instead of 710,252 (4 KB); PROJ's proj.db (9.1
MB, two chains) 781,918 instead of 782,016. Inputs with no SQLite database take the same
bytes: the 478 files of the round-trip sets, the 615 small files, the 154 lossless ones, the
41 web-size sets and the segmented inputs. Version 115 reads versions 100 to 114 too, as they
were made; version 114's refuses version 115's.

Version 116 takes Ogg pages' headers out of the packets that hold a JPEG image. An Ogg stream
(an Opus or Vorbis file) keeps its tags in a comment packet, a cover picture in it as base64
text (METADATA_BLOCK_PICTURE, a FLAC picture block), and a packet longer than a page goes on
in pages of its own, each after a header of 27 bytes or more: every 4 KB where mutagen
(Picard, beets) wrote the tags, every 8 KB with TagLib, every 64 KB with libogg. pjpg recoded
the picture up to the first of them and coded the rest as bytes. Now, where a packet that goes
on in other pages holds a JPEG image's start (FF D8 FF, or its base64 at any of its three
places), the headers of those pages are taken out before the input is compressed, with a table
of their types, granule positions and lacing values after it; their stream's and page's
numbers come from the page before, their CRC from the page (one whose CRC is wrong keeps its
header). The pages are found where "OggS" and a 0 start a page, each one right after the one
before, a packet going on only in a page of its stream numbered one after the page before and
marked as going on. Twenty seconds of Opus at 96 kb/s (177,102 bytes, 174,414 as an archive)
with a 112,525-byte cover picture (74,801 alone) take 249,305 bytes instead of 285,911 (the
tags in pages of 4 KB), 249,308 instead of 284,672 (8 KB), 249,294 instead of 270,183 (64 KB);
the same as Vorbis 278,374 instead of 315,731, 278,364 instead of 314,481 and 278,359 instead
of 299,804; the picture in an older COVERART tag (its own base64) 249,272 instead of 286,823;
three such files one after another 454,991 instead of 619,597. Base64 text of a JPEG image
right after an '=' (a tag's or a query's "key=/9j/...") is recoded too, where pjpg took it for
the inside of a text before: the picture after "COVERART=" alone 74,819 bytes instead of
112,071. The 478 files of the round-trip sets, the 615 small files, the 154 lossless ones, the
41 web-size sets and the segmented inputs take the bytes they took before. Version 116 reads
versions 100 to 115 too, as they were made; version 115's refuses version 116's.

Version 117 writes the value-set trials' choices into the archive. Since version 15 a finely
quantized plane of 4,096 blocks or more codes its first rows with both sets of value contexts
and takes, for each of the three value families, the set that coded them in fewer bits; the
decompressor ran the other set over those rows too, only to make the same choice. Now the
compressor writes each trial's choice after the archive's first six bytes (since version 150 at
its end), a byte a trial (the set each family took, whether the later planes of that size keep
them, and whether each family's other set codes again after it, in a later plane or a
sequence's frames), and the decompressor runs a trial's other set only for the families that
code with it later: none, for most trials (226 of the 239 over the round-trip sets keep pjpg's
set for all three families). The 16 of the 46 tuning photographs that have a trial decompress
in 4.74 s instead of 5.49 (13.7 % less, up to 26 % for one), a 6.9 MB photograph at quality 100
(3840x2160) in 16.5 s instead of 18.1 and in 134 MB instead of 155; each of their archives is 3
to 6 bytes larger (103 of the 478 files of the round-trip sets, 431 bytes in all; 22 of the 615
small files, 87; 15 of the 41 web-size sets, 51). Compressing takes the time it took, and an
archive with no trial is version 116's but for its version byte. Version 117 reads versions 100
to 116 too, as they were made (their trials run both sets in the decompressor, as before);
version 116's refuses version 117's.

Version 118 codes a progressive image's end-of-band decisions more cheaply. Where a block ends
its band in a progressive AC scan and the block after it has nothing to code in the band
either, the archive records whether the encoder ended its run of empty blocks there; libjpeg's
rule predicts it almost always (a 4096x3072 progressive photograph, 4:4:4: 670,789 such
decisions in 29 bytes), yet each went through the side information's model, its counters,
mixers and APMs, 1.7 % of the decompressor's instructions. Now each is one adaptive
probability of 16 (by the rule's choice, a first or a refinement scan, the last two
decisions), coded as it is: that photograph decompresses in 44.12 G instructions instead of
44.79 G (1.5 % fewer), its archive 888,610 bytes instead of 888,635; a Kodak image made
progressive by jpegli in 2.63 G instead of 2.68 G (1.7 % fewer), by jpegtran 1.26 G instead of
1.27 G (0.8 %). The 55 photographs of the validation set and of komla-jpeg's test images made
progressive by jpegtran take 2,777,574 bytes instead of 2,777,559, jpegli's 34 progressive
files 2,168,459 instead of 2,168,466, the 478 files of the round-trip sets 134,135,149 instead
of 134,136,042, the 615 small files 3,866,748 instead of 3,866,741; a sequential image's
archive is version 117's but for its version byte. Version 118 reads versions 100 to 117 too,
as they were made; version 117's refuses version 118's.

Version 119 gives the byte model fewer counters for an input that holds a JPEG image. Of such
an input the byte model codes only the headers, a few KB, yet each of its ten hashed tables
had at least 2^14 slots of 64 bytes, 1 MB, and the headers' bytes, with the typical headers
it is taught at the start, reached most of their pages. Now the least is 2^10 slots (the size
class gives more where the headers are longer); where the bytes the byte model is told of (raw
parts, header blobs) come to more than twice the compressor's guess of them, the slots are
made again as version 118 made them (an image the guess counted as scan data and coded as
bytes: a damaged lossless image, a JPEG-LS image of a form pjpg does not recode). A 36 KB
photograph decompresses with 2,902 page faults instead of 3,929, in 5.0 ms of the system's
time instead of 6.0 (of about 71 ms), and compresses in 7.5 ms of it instead of 8.5; a small
image's peak memory is about 1.7 MB lower. The archives: the 478 files of the round-trip sets
134,135,060 bytes instead of 134,135,149 (88 larger, by 12 at most, 58 smaller, by 26 at
most), the 615 small files 3,866,856 instead of 3,866,748 (116 larger, by 7 at most), the 82
photographs of the tuning and test sets 15 bytes larger, the 97 high-quality and web files 43
larger. Version 119 reads versions 100 to 118 too, as they were made; version 118's refuses
version 119's.

Version 120 gives the least-squares fits a directional prediction of each block from its
neighbours' pixels. Where the blocks above, to the left and above-left are there, the
structure tensor of the Sobel gradients of their pixels (the three rows above the row next to
the block, the three columns left of the column next to it) gives the orientation of the
edges they show; the row above the block and the column to its left are carried along that
orientation into the block (49 angles, 0 to 135 degrees in steps of 2.8125: from the left,
straight down, from above-right; each pixel between two of the row or the column by a weight
in 256ths, tables from `tools/gentab.cpp`; a flat area straight down), and the result's coefficients are an input of each interior and edge
fit, beside them the same scaled by the orientation's coherence squared (how clear an edge
the neighbours show: the fit weighs the prediction by it), and the DC fit takes its DC; all
in integers. The fits' trained start has the new inputs' weights (`./mk.sh fprior`, four
rounds over the 63 training photographs). The 27 tuning photographs take 2,121,559 bytes
instead of 2,132,949 (-0.53 %), the 19 validation ones 610,692 instead of 614,004 (-0.54 %),
komla-jpeg's 36 test images 2,153,816 instead of 2,162,882 (-0.42 %): the prediction alone
-0.41, -0.40 and -0.29 %, its scaled copy -0.10, -0.09 and -0.10 %, the DC -0.01, -0.01 and
-0.02 %, the trained start the rest. The 478 files of the round-trip sets take 133,917,924 bytes
instead of 134,135,060 (-0.16 %; 11 larger, by 199 at most, the most two Motion JPEG files and
two large high-quality photographs; 293 smaller), the 615 small files 3,850,019 instead of
3,866,856 (-0.44 %; 46 larger, by 47 at most). It costs about 5 % more instructions to
compress and to decompress (the prediction, 2 % of the time, and the fits' two more inputs):
`main.jpg` (`-t 1`) compresses in 3.06 s of CPU time instead of 2.93 and decompresses in 3.21
instead of 3.03.
Each plane keeps two rows of its blocks' pixels for it, 136 bytes a block. Version 120 reads
versions 100 to 119 too, as they were made; version 119's refuses version 120's.

Version 121 sharpens a chroma block's predictions from luma and from the first chroma. Their
scales (the least-squares ratio of this chroma's coefficients to the luma's, or to the first
chroma's, over blocks already coded) took the blocks to the left and above and an eighth of the
plane's sums; now they take the blocks to the left and above three times, above-left and
above-right once and the plane's sums by 2^-8, so they follow the colours of the place more
closely. Each chroma interior and edge fit takes the luma's coefficient times that scale as one
more input (beside the luma's coefficient as it is, whose weight is the fit's own scale), and
the chroma DC fit the luma's and the first chroma's DC differences from the blocks above and to
the left times their scales; the fits' trained start gives the new inputs weight 0. The 27
tuning photographs take 2,119,037 bytes instead of 2,121,559 (-0.12 %), the 19 validation ones
609,423 instead of 610,692 (-0.21 %), komla-jpeg's 36 test images 2,150,458 instead of
2,153,816 (-0.16 %): the scales -0.05, -0.14 and -0.07 %, the fits' input -0.04, -0.05 and
-0.06 %, the DC fit's -0.02, -0.01 and -0.03 %. The 478 files of the round-trip sets take
133,846,816 bytes instead of 133,917,924 (-0.05 %; 34 larger, by 7 at most; 173 smaller), the
615 small files 3,845,710 instead of 3,850,019 (-0.11 %; 95 larger, by 15 at most). Grey images
are coded as before; colour ones take 0.5 to 1 % more instructions (the fits' one more input):
a Kodak photograph at q90 4:4:4 0.9 % more to compress and 1.0 % more to decompress, at q75
4:2:0 0.6 % more. `main.jpg` (`-t 1`) takes about the same time: 3.29 s of CPU time to compress
instead of 3.26, 3.27 to decompress instead of 3.25. Version 121 reads versions 100 to 120 too,
as they were made; version 120's refuses version 121's.

Version 122 lets a chroma block's directional prediction (version 120's) see the luma inside
the block. The orientation came from the gradients of the chroma neighbours' pixels alone; now
the structure tensor also sums the Sobel gradients of the luma's pixels at the chroma's
resolution inside the block (its rows and columns 1 to 6), which are known when the chroma is
coded and show the edges the chroma shares. The 27 tuning photographs take 2,118,063 bytes
instead of 2,119,037 (-0.05 %), the 19 validation ones 609,314 instead of 609,423 (-0.02 %),
komla-jpeg's 36 test images 2,149,844 instead of 2,150,458 (-0.03 %); the 478 files of the
round-trip sets 133,828,171 instead of 133,846,816 (-0.01 %; 51 larger, by 966 bytes at most,
0.02 % of a 5.7 MB photograph; 160 smaller), the 615 small files 3,844,555 instead of 3,845,710
(-0.03 %; 75 larger, by 52 at most). Grey images are coded as before; colour ones take 0.1 to
0.2 % more instructions. Version 122 reads versions 100 to 121 too, as they were made; version
121's refuses version 122's.

Version 123 codes a block's edges under a constraint across its corner. The mean of the block's
first row less the mean of its first column, each extrapolated half a pixel outward, is about
the like difference of the block above's last two rows and the block to the left's last two
columns. A row's mean holds the first column's coefficients alone, a column's the first row's,
and the DCs cancel, so this is one linear relation between the fourteen edge coefficients,
which no prediction used. Each edge coefficient's blend is now taken for the mean of a
Gaussian, its expected error for the variance, and replaced by its mean given the relation and
the values known: edge 0's with edge 1's still unknown, edge 1's with edge 0's known, value by
value, the expected error reduced with it (the relation's noise a tracked multiple of the
blends' variances); both edges' blends are made before either is coded. The 27 tuning
photographs take 2,106,680 bytes instead of 2,118,063 (-0.54 %), the 19 validation ones 606,671
instead of 609,314 (-0.43 %), komla-jpeg's 36 test images 2,141,785 instead of 2,149,844 (-0.37
%), `main.jpg` 840,068 instead of 856,005 (-1.86 %); the 478 files of the round-trip sets
133,181,199 instead of 133,828,171 (-0.48 %; 2 larger, by 90 bytes at most; 308 smaller), the
615 small files 3,827,823 instead of 3,844,555 (-0.44 %; 29 larger, by 23 at most). It takes
1.0 to 1.3 % more instructions (a Kodak photograph at q90 4:4:4 1.0 % more to compress and to
decompress, at q75 4:2:0 1.3 and 1.2 % more), `main.jpg` (`-t 1`) about 2 % more time to
decompress. Version 123 reads versions 100 to 122 too, as they were made; version 122's refuses
version 123's.

Version 124 puts the directional prediction (version 120's) among the predictions an edge
coefficient's blend weighs by their errors here and at the blocks around, where it was only an
input of the edge's fit: in luma's and Cb's places that a cross-component prediction takes in
Cr, luma's second the same times the coherence squared, and in Cr in place of the extrapolated
continuity. The 27 tuning photographs take 2,104,609 bytes instead of 2,106,680 (-0.10 %), the
19 validation ones 605,976 instead of 606,671 (-0.11 %), komla-jpeg's 36 test images 2,138,875
instead of 2,141,785 (-0.14 %), `main.jpg` 839,488 instead of 840,068 (-0.07 %); the 478 files
of the round-trip sets 133,128,842 instead of 133,181,199 (-0.04 %; 101 larger, by 537 bytes at
most, 0.015 % of a 3.5 MB photograph; 201 smaller), the 615 small files 3,824,383 instead of
3,827,823 (-0.09 %; 137 larger, by 24 at most). It takes 0.4 to 0.8 % more instructions,
`main.jpg` (`-t 1`) about 1 % more time to decompress. Version 124 reads versions 100 to 123
too, as they were made; version 123's refuses version 124's.

Version 125 codes a split image's planes after its first chroma (Cr; with four planes the last
two) by a third state of the model, in a thread of its own beside the luma's and Cb's, where
version 77 coded them after Cb in Cb's state, which left Cr's whole plane to code once the
luma's thread was done: Cr waits for the luma's rows and Cb's as Cb waits for the luma's. On
four CPUs a 12.6 MP 4:2:0 photograph (`main.jpg`) decompresses in 2.43 s instead of 3.00 and
compresses in 2.43 instead of 3.09, a 12.6 MP 4:4:4 progressive one 2.25 and 3.16 instead of
3.82 and 4.41, a 1 MP 4:4:4 one of fine quantization (A10) 0.82 instead of 1.20 (up to 10 %
more CPU time, 4 to 8 MB more memory); with `-t 1` about the time it took. Cr's state learns
from Cr alone, where it learnt from all of Cb first: the 27 tuning photographs take 2,104,907
bytes instead of 2,104,609 (+0.014 %), the 19 validation ones 606,128 instead of 605,976
(+0.025 %), komla-jpeg's 36 test images 2,139,208 instead of 2,138,875 (+0.016 %), `main.jpg`
839,647 instead of 839,488 (+0.019 %); the 478 files of the round-trip sets 133,147,273 instead
of 133,128,842 (+0.014 %; 86 larger, by 0.2 % at most, 4:4:4 photographs of fine quantization
the most, 2,231 bytes of 1.26 MB at most; 6 smaller), the 615 small files 3,824,833 instead of
3,824,383. A cut image whose Cr reached fewer than 4,096 blocks, and `-b`'s bands, keep Cr in
Cb's state as before. Version 125 reads versions 100 to 124 too, as they were made; version
124's refuses version 125's.

After version 125 the compressor codes a plane's decisions in a thread beside the one that
works out their contexts (bit-exact: the archive is the same, and the decompressor, which needs
each value before the contexts of the next, is as it was). Compressing, every value is known,
so `code_block()` makes each decision's predictions, blends and contexts and hands them over
in a ring of 4 MB, and the second thread does the rest, the families' tables, mixers and APMs
and the range coder, in the same order, each family's state at each decision as it was, so
each probability is too; the match model's flags (their probabilities made in the first
thread, which keeps their counters), its inputs to the value coders and the histograms of a
plane saved again (version 83's, added to by the second thread) go over with them. It takes
a thread where one is left (`-t N`) for a plane of 4,096 blocks or more, in the luma's state
(the chroma's threads, started first, would take what is left before the luma's plane). On
four CPUs `main.jpg` compresses in 1.54 s instead of 2.43, a 12.6 MP 4:2:0 photograph of
quality 75 (`m75.jpg`) in 1.10 instead of 1.73, a gray one of quality 90 (`g90.jpg`) in 1.46
instead of 2.21, A10 in 0.62 instead of 0.78, a 1280x853 photograph in 0.28 instead of 0.36;
the 56 high-quality photographs in 69.8 s instead of 88.0 (0.57 to 0.95 of the time, but for
one of quality 99 whose 42 values a block leave the second thread nearly all the work, the
same time), for 1 to 9 % more CPU time and 4 to 5 MB more memory; with `-t 3` or fewer (no
thread left beside the luma's, Cb's and Cr's), as before.

Version 126 codes a raw part of 65536 bytes that look random as it is, each byte one of 256
equally likely, without the byte model (`kPartFlat`): bytes whose values are no further from
equally frequent than random bytes' are (the sum of their counts' squared differences from 256
at most 116,224, an order-0 entropy of 7.995 bits a byte or more) and whose pairs of a byte and
the one before are as many as random bytes' (40,000 of the 65,536 or more: 41,427 expected; a
few hundred where bytes repeat or count up). The byte model gained nothing on such bytes, and
took 1.6 µs a byte: compressing on one thread, xz's and 7z's output and random bytes take 10
bytes more in 65536 than they are (as they did) in about a twentieth of the time (2.1 MB of
xz's in 0.14 s instead of 3.5, 3 MB of random bytes in 0.23 instead of 4.0), gzip's
slightly less (2,881,238 bytes 2,877,632 instead of 2,878,198, its parts that look random
taken, in 2.4 s instead of 4.4), and bzip2's, text, fonts and JPEG images' parts are as they were
(no part of them so taken). Not with `-r`, whose RAW bytes are another compressor's. Version
126 reads versions 100 to 125 too.

With it, inputs of several gigabytes that are mostly another compressor's output (an archive
of archives) took too long and too much memory: a 6 GB archive ran out of memory after taking
20 GB. pjpg read its input into a buffer that doubled as it grew, kept each segment's archive
and then a copy of them all, and copied a segment or an input stored as it is again. Since
then it maps an input of 16 MB or more into memory rather than reading it (on 64-bit builds;
a pipe or a device is read as before, into a buffer of the length the file says), a segment's
archive or output takes room for its length at once rather than doubling, the segments'
archives and outputs are written one after another from where they are rather than copied into
one, and a segment or an input stored as it is is written from the input, its archive's bytes
the input's (decompressing, a stored segment's output is the archive's bytes, checked). 256 MB
of random bytes on four CPUs: compressing, 268 MB of private memory instead of 778, in 7.8 s
instead of 119; decompressing, 155 MB of memory in 0.9 s. A 60 MB file of text, random bytes
and a photograph (8 of its 12 segments stored): 54,684,263 bytes instead of 54,689,688 in 6.2 s
instead of 28.5, private memory 240 MB instead of 308; decompressing, 6.0 s instead of 8.7,
217 MB instead of 321. Since the release after version 149 decompressing writes each segment to
its place in the output's file as it decodes, and reads copies and earlier images back from there:
a 608 MB file of random bytes and photographs takes 73 MB of private memory instead of 591, in
the same time or less. Compressing writes the segments' archives as they are done, 256 MB of
them waiting in memory at most: the same file takes 296 MB instead of 597, in the same time.
A segment is 64 MB long at most since then, so that the first is written early: Linux 6.8's
source tar (1.89 GB, segments of 112 MB before) has it on the disk after 71 s instead of 138, in
the same time in all and 0.04 % less space; inputs up to 1 GB are cut as before.
An input with long repeats (version 104), Ogg pages' headers or SQLite's chains taken out or
moved was copied as it was left; since then it is a list of pieces of the input where they are:
the 608 MB file with 60 MB of it once more at its end takes 293 MB instead of 898, in 7.7 s
instead of 8.3. The same release's `-y` and `t` check each segment as it is made rather than the
archive put together in memory, a pipe's input past 16 MB and what the archives of databases and
Ogg files decompress to first go through a file, and a 32-bit build reads an input of more than
128 MB by windows of 256 KB, 2 MB a thread, rather than whole into memory: with `-y` the 608 MB
file takes 295 MB of private memory instead of 1,737 and 8.3 s instead of 10.2, by a pipe 327 MB
instead of 883, and a 32-bit build compresses and restores 6 GB in 1.5 GB of memory. Version
150 puts the trials' choices (version 117) at the end of a run's archive rather than in front of
it, in reverse, the last byte first to be read: the archives are as large as version 149's, and
the run whose turn it is is written as it is coded, a megabyte at a time. With `-s` the 608 MB
file has its first bytes on the disk after 2.4 s instead of 15.0, 15 s in all as before, and takes
91 MB of private memory instead of 327. Version 150 reads versions 100 to 149 too.
What the compressor looks for in the whole input before it codes any (repeats, images, where
segments are cut) took a pass each; since then it is one walk (`index.inc`), 64 MB at a time, so
that a file larger than memory is read once for it instead of 11 times: with 1.4 GB of memory, a
3 GB file of random bytes and photographs takes 44 s instead of 79; from the page cache the
walk takes half the time (Linux's tar: 6.2 s instead of 14.6). The archives are the same.

The passes over the whole input before its segments start then ran on one thread, at about 60
MB/s: the search for long repeats (version 104) and the walk that finds where segments are cut.
They run in threads since (`par_for()`, thr.inc), the archives the same: the windows' hashes,
and the places where a window equals one before it, a part of 8 MB a thread, the walk then
going from one such place to the next (after a match, the places its copy covers left to the
walk, which looks at them only where it cuts the copy short); where images and texts start, 32
MB at a time in parts of 2 MB (`PjStarts`); the CRC-32 by eight bytes at a time. What was left of an
input with long repeats was held to the end, a segment of it stored written from it; and
decompressing, the output is written from the rest and the copies where they are rather than
put together. A 2 GB file of random bytes and three copies of 30 MB of mixed files: 43 s instead
of 91, 2.2 GB of private memory instead of 3.8; decompressing, 32 s instead of 35, 0.3 GB
instead of 3.8. 256 MB of random bytes: 2.5 s instead of 6.0.

Segments were cut by bytes alone, so that one of a large input could hold most of its work: in
that 2 GB file, the last segment (214 MB, its 30 MB of files that compress among random bytes)
took 22 s of the 43 on one thread, and decompressing most of the 32. The compressor counts each
64 KB that looks random (coded as it is, about 100 times as fast as text) as 1/64 of its bytes,
and ends a segment early where it would take more than twice the input's work over 16 (8 MB at
least): no segment takes much more than an eighth of the work. 35.6 s instead of 44.6,
decompressing 18.0 instead of 34.0, the archive 4.6 KB longer (of 1.9 GB); 370 MB of random
bytes with 35 MB of text and JPEGs among them, 15.5 s instead of 24.0, decompressing 12.0
instead of 18.5, 5.7 KB longer. An input with no random 64 KB, or whose work is spread, is cut
as before (those tried of 12 to 126 MB, text, JPEGs, random and compressed bytes mixed: the
archives the same).

Version 127 lets a cut image, or one with gaps (damaged), take an earlier image as version 110
lets a whole one (a part of kind 8 before its part of kind 3, or before its gaps part, kind 7),
but no image after it takes such an image as its earlier image. The test sets hold many such
copies: a photograph cut short or with bytes zeroed among its scans, after the whole one. Their
thumbnail (version 57's) is made of the blocks some scan reached, and compared with the earlier
images' over the cells those blocks are half of or more (none past a cut of the luma's DC: such
an image is not looked for turned or as a crop); it is looked for though the image kept is near
(a copy of other quality or sampling is often nearer by thumbnail than the image kept), and an
earlier image of its planes' sizes whose luma's first row of blocks and steps are the image's (a
hash of them) is taken before one whose thumbnail is nearer. 111 JPEGs of the test sets (67 MB,
12 segments) take 33,500,209 bytes instead of 37,081,339 (with `-s` 33,624,278 instead of
35,825,287: the segments' cuts no longer cost, as most of their 3.4 % was such copies, whose
earlier image was in a segment before), in 50.0 s instead of 53.3 compressing on four CPUs
(52.0 to 54.4 instead of 45.3 to 49.6 decompressing: more segments wait); the 1,259 of them (248
MB) 100,910,827 instead of 103,886,854; a Kodak photograph at quality 90, another, and the first
with 16 bytes zeroed among its scans 166,157 instead of 260,426; the two and the first at
quality 75 cut short 173,715 instead of 197,017; three photographs, the first cut short and the
first damaged 208,413 instead of 303,429. The 3,375 files of the round-trip sets (whole, cut,
with gaps, lossless) take the same bytes as before. Version 127 reads versions 100 to 126 too.

Version 128 splits an image that takes the kept image's blocks as context moved, by a motion
vector or tile by tile (a clip's frame, a burst's shot, a crop of a panning sequence), by planes
as version 77 splits an image that takes none: its chroma by states of their own, in threads of
their own. Version 77 kept such an image's chroma in its luma's state, which learns from the
luma how well the kept blocks predict (a photograph and seven encodings of it, crops, other
qualities and progressive, are 0.4 % larger split); one taken moved costs little split. 12
shots of 3000x2000 (two segments) take 2,651,497 bytes instead of 2,649,169 (+0.09 %) and
decompress in 15.1 to 15.6 s instead of 17.2 (2.0 of four CPUs busy instead of 1.6; 192 MB of
memory instead of 288), compressing in about the time they took; 16 frames of 1920x1080 Motion
JPEG 2,677,929 instead of 2,679,324, compressed in 10.0 s instead of 12.6 and decompressed in
10.3 instead of 13.3; five crops of 2880x1620 panning across a photograph 2,168,532 instead of
2,168,528, in 12.5 and 13.4 s instead of 13.4 and 15.2. The photograph and its seven encodings
(none moved) take the same bytes, the 111 JPEGs 33,500,324 instead of 33,499,973, the 1,259
100,902,954 instead of 100,901,293. Version 128 reads versions 100 to 127 too.

Since the release after version 128 the compressor (the format unchanged) takes an earlier image
whose luma's first row of blocks and steps are the image's first for a whole image too, where
that row has an AC coefficient (a flat row, a border, is many unrelated frames' alike), and
takes it where its thumbnail's distance is under 320 even where it is not twice as near as the
image kept (as any other must be): a copy damaged where no gap shows (bytes changed that decode
to other coefficients), its thumbnail far from that of the image it came from, took a copy of
other quality, or none. The 111 JPEGs take 32,043,490 bytes instead of 33,500,324 (-4.35 %), the
1,259 99,444,685 instead of 100,902,954 (-1.45 %); Kodak's photographs at four qualities in turn,
the burst, the clip and the panning crops the same bytes, and 16 photographs below one header
bar of 48 rows (a program's screenshots, their first rows alike) too, which without the bound
of 320 take 62 bytes more.

Version 129 takes two of the 7x7 count's contexts, how many coefficients the interior fits
expect nonzero and their sum, from the first 12 fits in zigzag order rather than all 49, and
makes each other fit's sum only where its value is coded (most blocks' last nonzero comes
before): the 4096x3072 4:2:0 image compresses in 2.7 % less CPU time and decompresses in 4.1 %
less (`-t 1`, the least of five runs), the 3840x2560 4:2:0 progressive one in 2.4 and 2.5 %
less, a 550x660 grey photograph in 2.0 and 3.4 % less; a 1152x864 4:2:0 one at quality 90,
whose blocks code more of their places, in the same time. The 478 files of the round-trip
sets take 133,150,183 bytes instead of 133,148,292 (+0.0014 %), the 615 small files 3,824,997
instead of 3,824,833. Version 129 reads versions 100 to 128 too.

Version 130 codes an edge's seven places one by one, each value with its zero decision, rather
than the edge's count first and its values while the count left is short of the places left (a
block with a match candidate, whose count the edge's could copy, keeps the count): the edge
value coder's contexts that took the count left and the count take instead how many of the
places after this one, and of this one on, the count's blends put a half step or more from 0,
with the edge's nonzeros so far, and the coder's trained start is learnt for it (`jp_ed130`,
`ja_ed130`; `./mk.sh eprior`). Nine large photographs take 3,645,476 bytes instead of 3,665,934
(-0.56 %), the 19 validation photographs 605,147 instead of 606,164 (-0.17 %), 36 others
2,136,554 instead of 2,139,313 (-0.13 %), 14 files that take kept images 2,033,876 instead of
2,044,942, a tar of 11 scanned booklet pages at 600 dpi 27,303,984 instead of 27,403,370
(-0.36 %); the 478 files of the round-trip sets 132,871,823 instead of 133,150,183 (-0.21 %),
the 615 small files 3,817,994 instead of 3,824,997 (-0.18 %). It costs time where edges have
few nonzeros, each edge now coding seven decisions: the 4096x3072 4:2:0 image decompresses in
3.98 s instead of 3.55 and compresses in 3.82 instead of 3.57 (`-t 1`, the least of five),
another photograph of that size 4.31 and 4.42 instead of 3.76 and 3.74; 1152x864 images at
quality 90, 4:2:0 and grey, 0.3 to 1.2 % more decompressing and 3 to 4 % more compressing.
Version 130 reads versions 100 to 129 too.

Version 131 codes an edge's count first again, as version 129 did: its archives are version
129's but for their version byte. Decompressing large photographs (`-t 1`, the least of five)
version 130 took 6 to 12 % more time than version 129 (the 4096x3072 4:2:0 image 3.84 s against
3.61, two 3.3 MP photographs 4.11 against 3.75 and 5.02 against 4.47, a 1 MP 4:2:2 one 0.445
against 0.414) for archives 0.2 to 1.0 % smaller (A10, 4:4:4 of fine quantization, 0.07 %
larger and 0.6 % slower), and decompression's speed comes first. Version 131 reads version 130
too (its edges place by place, `jp_ed130`), and 100 to 129.

Version 132 solves a model state's edge fits at every fourth batch of 16 samples, not each,
once the state has coded 2^13 blocks (each batch still merged into the fits' sums at once):
a large photograph's edge fits then remember four times as many samples, and the solves'
time, most of it the edge fits', mostly goes. Decompressing (`-t 1`, the least of five,
against version 131): the 4096x3072 4:2:0 image in 3.35 s instead of 3.50 (783,480 bytes
instead of 783,609), two 3.3 MP photographs in 3.52 and 4.22 s instead of 3.61 and 4.40
(each 0.02 % smaller), A10 in 1.64 instead of 1.66 (609,185 bytes instead of 609,309),
mma.jpg (20.7 MP at quality 98) in 9.95 s instead of 10.29 (1,265,210 bytes instead of
1,265,574; with the default threads 7.89 s instead of 8.10). Nine large photographs take
3,665,045 bytes instead of 3,665,934 (-0.024 %), the 19 validation photographs 606,175
instead of 606,164, 36 others 2,139,324 instead of 2,139,313: an image of fewer than 2^13
blocks a state is coded as before. Version 132 reads versions 100 to 131 too.

Version 133 goes on from there: past a state's 2^13th block its edge fits solve at every
eighth batch and its interior fits at every second, each forgetting twice as much at a solve,
so that they remember as many samples as before. Decompressing (`-t 1`, the least of five,
against version 132): the 4096x3072 image 3.35 s instead of 3.40, the two 3.3 MP photographs
3.41 and 4.24 s instead of 3.48 and 4.27, A10 1.63 instead of 1.65 (1.3 % fewer instructions);
the nine large photographs 3,665,217 bytes instead of 3,665,045 (+0.005 %), the validation
photographs 606,185 instead of 606,175, the 36 others 2,139,334 instead of 2,139,324.
Version 133 reads versions 100 to 132 too.

Version 134 codes the 7x7 count (the interior's nonzero coefficients, 0 to 49) by a tree
that first asks whether it is 2^k or more: below, its k low bits alone; else the old tree of
six decisions, one of them known. k follows the block's expected count (from the fits) and
whether it is luma or chroma, chosen as the counts go by which k would have taken the fewest
decisions; a high-quality block keeps the old tree. Decisions a count: main.jpg saved again at
quality 75 2.44 instead of 6, main.jpg 3.15, A10 5.19. Decompressing (`-t 1`, the least of
three to five, against version 133): main.jpg 3.15 s instead of 3.25, main.jpg at quality 75
2.22 instead of 2.37, a 1 MP photograph at quality 75 (4:2:2) 0.353 instead of 0.381, at 90
(4:2:0) 0.431 instead of 0.458, A10 the same, mma.jpg 1.8 % fewer instructions (1,265,273
bytes instead of 1,264,919); the 19 validation photographs 2.6 % faster in
all, 606,339 bytes instead of 606,185 (+0.025 %), the 36 others 3.7 % faster, 2,139,856
instead of 2,139,334 (+0.024 %); the nine large photographs 3,665,256 bytes instead of
3,665,217. Version 134 reads versions 100 to 133 too.

Since the release after version 134 the decompressor writes a sequential Huffman scan of 8,192
blocks or more in threads where one is left: its MCUs in up to 32 ranges of whole restart
intervals (or of MCUs where there are none), each range's bytes made apart, then joined, with
the pad bits, fill bytes and restart markers between them as before. The writer, which ran
alone after the coding threads, takes half the time: main.jpg's 51 to 55 ms on four CPUs 26 to
28 ms. The output is the same.

Since the release after version 135 a progressive scan of one component (8,192 blocks or more)
is written in threads too. A DC scan is split into ranges like a sequential scan. An AC scan's
first pass reads its blocks by ranges in threads, then walks its runs of end-of-bands in order
on one thread: it decodes the end-of-band decisions and keeps the state at each range's start.
The second pass writes each range from that state in threads and joins them. On four CPUs the
writer takes 42 ms of big_420 made progressive (jpegtran) instead of 135 ms, and the
decompression 1.965 s instead of 2.045 (-3.9 %); A10 made progressive 0.699 s instead of 0.723
(-3.4 %). The output is the same.

Since the release after version 135 the compressor also does in threads the work it did on one
thread before the planes are coded: it writes each sequential scan (and each progressive DC
scan) again by ranges, as the decompressor does, and compares the bytes with the source's
(where they differ it writes the scan alone again, as before, to find where); it hashes the
planes for earlier images in pieces; and it scores each plane's flags as jobs, the histograms
by pieces. The coding of big_420 starts 124 ms after the start instead of 165; big_420
compresses in 1.499 s instead of 1.546 (-3.0 %), A10 in 0.617 s instead of 0.638 (-3.2 %). The
archives are the same.

The compressor's capture (the Huffman decoding of each scan to the planes, on one thread before
the coding starts) is faster since then too: its bit reader holds 64 bits and takes up to seven
bytes at once where no FF byte is near, its decoding calls are inline, and an AC refinement
scan's correction bits are read in groups, the coefficients already nonzero found by a mask. It
reads the same bits and finds each marker at the same place. The capture takes 99 ms of
big_444_prog instead of 179, 20 of big_420 instead of 42 and 10.5 of A10 instead of 22; A10
compresses in 0.569 s instead of 0.586 (-2.9 %). The archives are the same.

The compressor's check of each progressive AC scan (written again and compared with the
source's bytes) is done in threads too, as the decompressor writes such a scan: big_444_prog's
eight AC scans take 91 ms instead of 97 on four CPUs, and big_444_prog compresses in 1.961 s
instead of 2.003. Where the threads cannot write a scan or its bytes differ, the scan is written
alone as before. The archives are the same.

Also since the release after version 134 each value coder times its first 4,096 values, its
counters read by AVX2 gathers and by plain loads in turn, and goes on by the faster; the output
is the same either way. CPUs whose gathers are slow (Intel's of 2015 to 2021 under the
microcode against Gather Data Sampling, AMD's Zen 2) take loads, and then the count coders' and
the fits' gathers are loads too. On the machine of version 135's table, one of those: the sets
of that table 11 to 13 % faster on one core (the 19 validation photographs 2.39 s and 2.24 s
instead of 2.73 and 2.52, compressing and decompressing, the corpus 24.13 and 23.53 instead of
27.86 and 26.88, its four largest files 13.99 and 13.71 instead of 16.08 and 15.63: both builds
timed in turn, on a day the machine ran faster than for the table); main.jpg decompressed with the
default threads in 2.51 s of wall time instead of 2.87.

The byte model (text, executables, metadata) chooses in the same way since then: on this
machine 1.5 MB of text decompressed in 1.65 s instead of 1.92 and compressed in 1.44 instead of
1.59, 1.5 MB of an executable in 1.85 and 1.65 instead of 2.10 and 1.81 (one core).

The table's times are version 109's, which recodes cut images; komla-jpeg does not support
them (it codes them as bytes), and on them pjpg takes about the time it takes on the same part
of the image whole: the image cut in half about 1.05 times
komla-jpeg's time compressing and 1.15 decompressing, the two starts of images in the raw files
about the same as komla-jpeg's, the 811-byte one 0.8 of it. On every other file pjpg is faster,
compressing and decompressing: about 1.5 times as
fast on images, 1.02 to 1.8 times on text (least on 250 KB of it, decompressing), 1.3 to 2.2 times on an
image's entropy-coded data coded as bytes (16 KB of it: 21 ms against 40 ms), and on the
smallest files too (an empty file: 1.9 ms against 6.4 ms compressing, 1.0 ms against 1.2 ms
decompressing, wall clock). Each of the 108 test files, timed on one core, the two programs
taking turns, the least of 5 runs (20 where they came within 3 %): pjpg's time at most 0.95
of komla-jpeg's, compressing and decompressing (before cut images were recoded).
Its byte model (`bm.inc`) is built for what a byte costs in memory reads: a context's counters
for the 15 decisions of a half-byte in one cache line, the slots of a context's runs in one
page, 2 MB pages, inputs gathered with AVX2 for the next decision while this one is coded,
and no learning from decisions it predicted well (`PLAN.md` section 16).

The images M8 added (`PLAN.md` section 14), made from the photographs and the corpus (sizes
of version 45; the cut thumbnails', version 47's). Of the kinds komla-jpeg supports:

| Images | Files | Input | komla-jpeg -3 | pjpg | Size |
|---|---:|---:|---:|---:|---:|
| progressive, last refinement scans missing | 9 | 193,272 | 152,855 | 136,847 | -10.47 % |
| with Exif or JFXX thumbnails | 18 | 4,813,895 | 3,467,529 | 3,366,509 | -2.91 % |
| the same, the Exif thumbnail cut short in its segment | 6 | 1,595,013 | 1,146,485 | 1,115,790 | -2.68 % |

pjpg's archive is the smaller one for each of them, and pjpg is faster on every file,
compressing and decompressing: 0.53 to 0.72 of komla-jpeg's time on the images missing
refinement scans, 0.68 and 0.69 of it over the images with thumbnails (version 45), 0.67
over those whose thumbnail is cut short (version 47, which recodes that thumbnail: version 46
took 1,122,371 bytes for them, coding it as bytes).

komla-jpeg does not support arithmetic coding or 12-bit samples, so these are measured
against the input:

| Images | Files | Input | pjpg | Size |
|---|---:|---:|---:|---:|
| arithmetic coding (`jpegtran -arithmetic`: sequential and progressive, with and without restarts) | 292 | 45,004,031 | 33,187,552 | -26.26 % |
| 12-bit, sequential | 6 | 801,482 | 642,347 | -19.86 % |
| 12-bit, progressive | 6 | 802,470 | 675,013 | -15.88 % |

On the arithmetic-coded images pjpg takes about the time it takes on the same images
Huffman-coded.

Nor does komla-jpeg support lossless JPEG (SOF3), in which Canon's CR2 and DNG raw files hold
the sensor's samples. Whole raw files (their previews, thumbnails and other bytes included),
and the test corpus's lossless images (version 46, as the tables below); times are CPU seconds,
compressing and decompressing:

| File | Samples | Input | pjpg | Size | Compress | Decompress |
|---|---:|---:|---:|---:|---:|---:|
| Canon EOS 350D, CR2 | 8,185,248 | 10,586,467 | 7,668,715 | -27.56 % | 13.90 s | 13.50 s |
| Canon EOS 20D, CR2 | 8,486,560 | 7,489,116 | 6,260,155 | -16.41 % | 8.96 s | 9.44 s |
| Google Pixel, DNG (192 tiles) | 12,582,912 | 13,586,704 | 11,138,322 | -18.02 % | 13.18 s | 13.40 s |
| Canon EOS 5D Mark III, DNG (384 tiles) | 25,165,824 | 23,206,642 | 19,717,723 | -15.03 % | 31.99 s | 32.86 s |
| the 350D's CR2 cut at 7,000,000 bytes | 3,791,902 | 7,000,000 | 4,975,024 | -28.93 % | 10.02 s | 9.44 s |
| corpus: 8-bit RGB, predictor 4 | 589,824 | 381,404 | 286,092 | -24.99 % | 0.53 s | 0.52 s |
| corpus: 12-bit Bayer mosaic | 393,216 | 458,087 | 410,160 | -10.46 % | 0.41 s | 0.42 s |
| corpus: 16-bit grey, point transform 1, restarts | 60,000 | 88,018 | 80,593 | -8.44 % | 0.07 s | 0.07 s |
| corpus: 15-bit YCbCr, Y sampled 2x1 (sRAW) | 203,840 | 292,471 | 271,700 | -7.10 % | 0.22 s | 0.22 s |
| corpus: the Bayer mosaic cut short | 239,812 | 274,852 | 243,057 | -11.57 % | 0.25 s | 0.26 s |

The raw files' samples take 5.11 (350D), 5.67 (20D), 6.95 (Pixel) and 5.98 (5D Mark III)
bits each; the rest of each file is its JPEG previews, recoded as JPEG images, and in the
CR2s an uncompressed RGB thumbnail coded as bytes. The 350D's image holds two of the
sensor's rows in each of its rows (Canon's slices); read in the sensor's rows, its samples
code 4.6 % smaller (the file took 7,947,343 bytes before). Since version 46 a mosaic's
residual is coded about a point a learnt fraction of the way from the blend to the faster
stacking fit (version 44 went the whole way): the Pixel's DNG 5,149 bytes smaller than in
version 45, the 5D Mark III's 5,040, the 20D's CR2 170, the 350D's 1,762 larger. Each takes
about 1 µs a sample, compressing or decompressing. The cut CR2 took 5,700,085 bytes when its cut raw image was
coded as bytes.

Nor does komla-jpeg support JPEG-LS (T.87), which DICOM files use for lossless medical
images and CharLS, DCMTK and ffmpeg write. pjpg decodes a lossless JPEG-LS image's scans to
its samples, codes them with the lossless images' model, and writes the scans again by T.87.
Sizes as bytes are those of the version 9 archive, which coded the image as bytes; times are
CPU seconds, compressing and decompressing:

| File | Samples | Input | As bytes | pjpg | Size | Compress | Decompress |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1024x768 photograph, gray (ffmpeg) | 786,432 | 331,933 | 330,176 | 293,898 | -11.46 % | 0.59 s | 0.55 s |
| the same in RGB (DCMTK, DICOM, by lines) | 2,359,296 | 1,071,300 | 1,066,067 | 840,688 | -21.53 % | 1.91 s | 1.82 s |
| a gray picture stored as RGB (DCMTK) | 90,000 | 39,024 | 38,173 | 14,498 | -62.85 % | 0.06 s | 0.06 s |
| pydicom's `MR_small_jpeg_ls_lossless.dcm`, 16 bits | 4,096 | 6,124 | 5,165 | 4,541 | -25.85 % | 0.01 s | 0.01 s |
| pydicom's CT, 16 bits (CharLS) | 16,384 | 14,251 | 14,261 | 12,830 | -9.97 % | 0.02 s | 0.02 s |

Near-lossless JPEG-LS images (NEAR above 0, each sample within NEAR of the image's: DICOM's
transfer syntax .81) are recoded since version 18, interleaved any way. Their samples are the
decoder's, each on a lattice of values (steps of 2 NEAR + 1 from T.87's prediction there):
pjpg keeps T.87's decoder state, codes each sample as its steps on that lattice from the
lossless model's prediction, and in a run whether the run ends (`version 17` coded the file
as bytes; times as above):

| File | NEAR | Input | Version 17 | pjpg | Size | Compress | Decompress |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1024x768 photograph, gray (CharLS) | 2 | 156,900 | 154,668 | 132,414 | -15.61 % | 0.45 s | 0.43 s |
| the same, NEAR 7 | 7 | 83,008 | 80,451 | 65,274 | -21.36 % | 0.34 s | 0.32 s |
| the same in 12 bits | 5 | 101,294 | 98,584 | 81,765 | -19.28 % | 0.36 s | 0.35 s |
| the same in RGB, by components (CharLS) | 3 | 443,696 | 432,783 | 320,053 | -27.87 % | 1.48 s | 1.41 s |
| by lines (DCMTK's default, DICOM) | 2 | 530,532 | 519,074 | 392,842 | -25.95 % | 1.52 s | 1.42 s |
| by samples (DCMTK, DICOM) | 2 | 545,006 | 496,348 | 382,066 | -29.90 % | 1.75 s | 1.62 s |
| 1536x1536 crop of a photograph, RGB by samples | 2 | 503,076 | 403,190 | 281,077 | -44.13 % | 3.21 s | 3.13 s |
| pydicom's CT, 16 bits (CharLS) | 3 | 8,570 | 8,574 | 7,089 | -17.28 % | 0.02 s | 0.02 s |
| 15 frames of footage, 640x480, gray (DICOM) | 2 | 242,928 | 217,036 | 148,372 | -38.92 % | 1.87 s | 1.80 s |
| 10 frames of it in RGB, by samples (DICOM) | 2 | 482,484 | 439,946 | 317,941 | -34.10 % | 4.37 s | 4.26 s |

A JPEG-LS scan may have restart intervals (a DRI in the frame, an interval a number of lines),
each starting the coding again as the scan's start does; CharLS decodes them, though no
encoder at hand writes them. Since version 73 pjpg recodes them, each interval's padding and
the bytes before its marker kept as a scan's end's are: a 576x432 RGB photograph with a
restart every 16 lines, 398,825 bytes, takes 318,961 (version 72 coded it as bytes, 393,945;
the image without them 318,959), with one every line (449,027 bytes) 318,969; near-lossless,
NEAR 2 by samples every 10 lines, 212,134 bytes to 153,707 (version 74's sizes).

CharLS (GDCM and pydicom's JPEG-LS handler use it) codes an image whose preset parameters give
a MAXVAL below 2^P - 1 as if MAXVAL were 2^P - 1 (its RANGE, LIMIT and, with RESET 64, the
clamp), where T.87 takes them from MAXVAL; version 75 recoded such a file only up to where
T.87's decoding of it failed. Since version 76 pjpg decodes and writes either way, the archive
naming CharLS's where the image is CharLS's: a 600x400 gray photograph of MAXVAL 200 (80,763
bytes) takes 72,393 instead of 80,773, in RGB by samples (262,269) 222,374 instead of 262,279,
16 bits of MAXVAL 60000 (314,410) 231,984 instead of 309,135. Scans whose samples are a
mapping table's indices (an LSE of id 2, the SOS's Tm) are recoded too, the indices coded as
samples and the table kept as header bytes (that RGB one with a table 262,517 bytes to
222,567, version 75 260,798), and frames past 65535 samples a side, whose SOF gives 0 and an
LSE of id 4 the size (a line of 2^18 samples at most): 70000x12 gray 355,590 bytes to 299,135
(version 75 348,314), 66000x12 RGB by samples 920,352 to 293,644 (707,815).


A DICOM file holds a series' frames one after another, each a JPEG image. Lossless frames
(SOF3 or JPEG-LS) take the frame before them, and the one before that, as context where the
compressor finds they predict it (`version 10` coded each alone):

| File | Frames | Input | Version 10 | pjpg | Size |
|---|---:|---:|---:|---:|---:|
| ultrasound, 640x480, gray (16 of pydicom's `color3d_jpeg_baseline.dcm`, CharLS) | 16 | 936,768 | 797,044 | 596,151 | -36.36 % |
| the same in RGB | 16 | 2,747,254 | 1,486,982 | 871,179 | -68.29 % |
| MR, 64x64, 16 bits (pydicom's `emri_small_jpeg_ls_lossless.dcm`) | 10 | 42,834 | 34,690 | 33,757 | -21.19 % |
| footage, 640x480, gray (a motion-JPEG AVI's frames, CharLS) | 15 | 384,920 | 280,134 | 240,469 | -37.53 % |
| a still scene, 512x480, 12 bits, with noise | 10 | 2,399,228 | 2,328,931 | 2,192,698 | -8.61 % |

Where the frames do not predict each other (a pan, CT slices 10 mm apart, a camera's DNG
tiles, which share a frame) they are coded without it, for up to 3 bytes more each (a DNG's
tiles continue each other instead: version 82).

An encoder may also split a frame over several items, its fragments (DCMTK's `dcmcjpeg +fs N`
and `dcmcjpls +fs N`: N KB each, the last what is left). Since version 99 those items' bytes
are read as one text, the frame in them an image as whole as in an item of its own, and the
decompressor writes each item's tag and length again (version 98 recoded the frame up to its
first item's end, the rest as bytes):

| File | Items | Input | Version 98 | pjpg | One item a frame |
|---|---:|---:|---:|---:|---:|
| ultrasound in RGB, 640x480 (pydicom's `US1_UNCR.dcm`), lossless | 4 KB | 394,974 | 158,146 | 100,637 | 100,633 |
| the same in JPEG-LS | 4 KB | 261,498 | 255,873 | 100,581 | 100,576 |
| the same progressive | 2 KB | 77,096 | 71,176 | 54,106 | 54,101 |
| MR, 1024x1024, 12 bits (`MR2_UNCR.dcm`), lossless | 4 KB | 781,128 | 713,481 | 526,263 | 526,260 |
| the same in JPEG-LS | 2 KB | 604,018 | 603,919 | 526,215 | 526,210 |
| a radiograph, 1841x1955, 15 bits (`RG1_UNCR.dcm`), lossless | 64 KB | 4,445,490 | 4,203,228 | 4,113,768 | 4,113,763 |
| two frames, 800x600 (`OBXXXX1A_2frame.dcm`), baseline | 4 KB | 85,446 | 70,445 | 48,313 | 48,306 |
| two 100x100 RGB frames (`SC_rgb_2frame.dcm`), lossless | 1 KB | 14,132 | 2,904 | 780 | 772 |

A 300x100 RGB picture codes to the same size (its samples 32,528 bytes) whichever way the
JPEG-LS file interleaves its components: by components (CharLS) 41,700 to 32,571, by lines
(DCMTK) 42,108 to 32,822, by samples (CharLS) 41,233 to 32,567. Noise takes about 10 bytes
more than as bytes; so does a flat image, which JPEG-LS codes in runs (5000x40: 69 bytes
against 50).

Peak memory, compressing and decompressing (version 77): 106 and 101 MB for a 1.6 MB
progressive 4:4:4 image (komla-jpeg 174 and 214 MB), 83 and 79 MB for a 1.4 MB 4:2:0 one of
12.6 MP (136 and 145 MB), 187 and 180 MB for a 4 MB one of 48 MP (300 and 355 MB), 30 and 28
MB for a 146 KB 4:2:2 image of 1 MP (54 and 50 MB), 13 MB for a 1 KB one (15 MB); 230 and
220 MB for an 8 MP 4:4:4 photograph of 6.9 MB (version 76: 205 and 195). Each of a colour
image's two states takes tables of at most half the rows the image's whole would; the second
state's mixers and fits cost a 1 MP image about 5 MB. A large image's value tables are on 2 MB
pages, which saves 1 to 8 % of the time, where the system makes them of shared memory (on
Linux, `shmem_enabled`) or with `-t 1`, which maps them private; the other set's tables only
once a plane takes it, as a trial that keeps the first set reaches few of their pages (the
12.6 MP image took 162 and 158 MB, the 48 MP one 271 and 264 MB). The
byte model's tables and the match model's are sized by the bytes the byte model codes, as
the compressor guesses them (the input less its images' scans' data): before, an image of
256 KB or more took the largest (a 9.7 MB photograph with 46 KB of headers 286 and 275 MB,
then 240 and 222). Files coded as bytes take
more than in komla-jpeg, whose byte model is smaller: 18 MB for 2 KB of text (15 MB), 75 to
84 MB for 250 KB (69 MB). An image cut short, or a large frame with little data, takes memory
for the blocks its data reaches: a 60 KB JPEG whose frame says 16000x16000 pixels takes 62
and 61 MB (1.5 GB before; komla-jpeg 66 MB).

After version 91 (the same archives), a value table of 4,096 rows or more holds the rows its
image reaches packed from its start, in the order they are reached, with a directory of where
each lies: the contexts put those rows far apart, each in a 4 KB page of its own. An image of
2^17 blocks or more, which reaches most of them, puts them back where their contexts do as it
starts. Peak memory, compressing and decompressing: 53 and 51 MB for an 842 KB 4:4:4
photograph of 1 MP (121 and 119 before; komla-jpeg 88 MB), 39 and 38 MB for a 470 KB one at
quality 95 (97 and 95), 15 and 13 MB for a 65 KB image (19 and 18), 69 and 66 MB
for the 12.6 MP 4:2:0 image (83 and 80), 182 and 174 MB for the 48 MP one (189 and 181).
Since version 135 (the same archives) a directory's entries are 16 bits, not 32 (a table has
at most 2^16 rows; one that reaches 65,535 is put back alone): half the bytes for the caches,
and an image of fewer than 2^17 blocks decompressed 1 to 3.5 % faster.

Since then (the same archives) the byte model's tables are mapped only by a model state that
codes bytes, and the template table that model states map for each family is not mapped for
it (it keeps its own): the address space, which Windows counts as commit charge, 326 MB
instead of 1,037 for a 65 KB image, 650 instead of 2,343 for the 1 MP photograph, 626 instead
of 2,320 for the 12.6 MP one; under `ulimit -v 400000` the small image is compressed and
decompressed (it took 1,200,000 before).

## Building

```
make                  # ./pjpg: Clang if present, AVX2 (x86-64-v3)
make PARCH=           # the plain C++ paths, for any target: same archives, slower
make CXX=g++          # GCC: same archives
make pjpg.exe         # Windows x86-64 with MinGW-w64: same archives
make pjpg32           # 32-bit x86 (-m32, a multilib compiler): same archives
gc.bat                # Windows, with clang
```

The flags are `-std=c++20 -fwrapv -fno-exceptions -fno-rtti -nostdinc++`, linked with
`-nostdlib++`; `-std=c++23` writes the same archives, and so do builds with frame pointers
(`-fno-omit-frame-pointer`, as some distributions build packages) and unoptimised ones (`-O0`).

`pjpg0j.inc` and `MOD/` are generated, and kept in the tree, so a build needs only a compiler.
`./mk.sh` regenerates them (it needs perl) and has the development targets:

| Target | Does |
|---|---|
| `./mk.sh release` | regenerate everything, build `./pjpg` |
| `./mk.sh mod` | regenerate `MOD/l3` after editing `IDX/` |
| `./mk.sh fsm` | regenerate `pjpg0j.inc` after editing `pjpg0.inc` or a `tag_*.inc` |
| `./mk.sh check FILE...` | the tuning, release and plain builds must write the same archives, which must decode |
| `./mk.sh tuning` | `./pjpg-tune`, every IDX parameter patchable (`IDX/opt.pl`) |
| `./mk.sh dump DIR FILE...` | what each family codes, per file (`-DPJPG_DUMP`) |
| `./mk.sh famtune` | `./famtune`, which codes a family's dumps again under patched parameters (`IDX/ftune.py`) |
| `./mk.sh prior [+]ROUNDS FILE...` | rewrite `prior.inc`, the model's trained start (its mixers' and fits' weights, the value families' APMs' rows), from the files (`IDX/prior.py`; with `+`, learning on from `prior.inc` as it is; changes every archive: a new archive version) |
| `./mk.sh lsprior ROUNDS FILE...` | after them, train apart the lossless family's mixers (`IDX/prior.py --ls`), from lossless images (version 108's: `./mk.sh lsprior 8` on the 14 of `test/mkll.py`) |
| `./mk.sh kprior ROUNDS FILE...` | after it, train apart the value families' mixer rows of a plane that takes a kept image's blocks as context (`IDX/prior.py --kept`), from files that take kept images (version 78's: `./mk.sh kprior 16` on 14 such files, from version 74's table) |
| `./mk.sh fprior ROUNDS FILE...` | rewrite the fits' trained start alone (`prior.inc`'s `jp_fits120`, the means over the files of the fits' weights after each), each round from the one before (the first from `jp_fits` with the new inputs' weights 0) (version 120's: `./mk.sh fprior 4` on the 63 photographs of `./mk.sh prior`) |
| `./mk.sh zprior ROUNDS FILE...` | rewrite the mixers' trained start of `ed` and `dc` alone (`prior.inc`'s `jp_ed` and `jp_dc`: with a value's predictions as inputs, version 151; `jp_ed150` and `jp_dc150`, older archives', and the APMs' rows stay), each round from the one before, then `PRIOR_FAMS="ed dc" ./mk.sh kprior` for their rows of `tm` 1 (version 151's: `./mk.sh zprior 32` on the 63 photographs of `./mk.sh prior`, then `kprior 8` on its 14 files) |
| `./mk.sh eprior ROUNDS FILE...` | (version 130's sources) rewrite `ed`'s trained start alone (`prior.inc`'s `jp_ed130` and `ja_ed130`, version 130's alone, which later versions read: an edge's places coded one by one), each round from the one before (the first from `jp_ed` and `ja_ed` where `prior.inc` has no `jp_ed130`), then `PRIOR_FAMS=ed ./mk.sh kprior` for its rows of `tm` 1 alone (version 130's: 32 rounds on the 63 photographs of `./mk.sh prior`, then `PRIOR_FAMS=ed ./mk.sh kprior 16` on its 14 files) |
| `./mk.sh ref` | `./pjpg-ref`, the least-squares fits in floating point, for comparison |
| `./mk.sh tables` | rewrite `tables.inc` (only when a table's definition changes) |

## Use

```
pjpg c [-v] [-q] [-s] [-b] [-y] [-t N] [-r RAW] [-thumb FILE[:WxH[,CxR]]] IN OUT  compress
pjpg d [-v] [-q] [-t N] [-r RAW] IN OUT                 decompress
pjpg t [-v] [-q] [-s] [-b] [-t N] [-r RAW] IN           compress, decompress, compare
```

IN `-` is standard input, for `c`, `d` and `t` (`curl -s URL | pjpg c - photo.pjpg`), and so is
the RAW that `d` reads, but not both; the messages call it `(stdin)`. It is read whole before
the coding starts; sent from a file of 16 MB or more (`< FILE`), it is mapped as a named one is;
from a pipe it is held in memory up to 16 MB, past that in a file without a name beside OUT
(`t`: in the system's directory for such files), as a named file's from there. OUT, the RAW that `c` writes and `-thumb`'s FILE cannot be `-`:
writing to standard output is not supported, and pjpg says so before it reads anything (exit
status 2). A file named `-` is `./-`. On Windows use `cmd` for this: PowerShell before 7.4 passes
text, not bytes, through a pipe.

`d`'s IN may hold other bytes before the archive (since the release after version 135), such as
a small preview image put in front of it (`cat preview.jpg a.pjpg > a.jpg`; on Windows
`copy /b preview.jpg+a.pjpg a.jpg`): an image viewer shows the preview, ignoring the bytes after
a JPEG's end, while `pjpg d a.jpg OUT` gives the input back, as an archiver finds its archive
after a self-extractor's code. Where IN does not begin with an archive, pjpg looks from its start
for the first place holding `PJPG`, a version it reads and a level byte, where the rest of IN
fits what can be checked without decoding it (a segmented archive's table to its end; the
archive inside a frame of copies, of SQLite databases, of Ogg pages or of RAW's shares; a stored
archive's CRC-32), and decompresses from there; the result line ends with the bytes passed over
(`a.jpg: 613154 -> 842468, 716 ms, the archive after 4004 bytes`). An archive with one of its
first six bytes damaged is refused, with its place named, rather than decompressed from an
archive inside it (a segment's, a frame's), which would give a part of the output alone; bytes
before the archive holding `PJPG` and a version byte after it (100 to 135) are refused the same
way, so a preview must not hold them. The search takes about 2.5 ms a MB of bytes before the
archive and none where IN begins with one.

`-v` prints what each part of the model costs. Where stderr is a terminal, a run that takes
more than a second shows a progress line there, written over every quarter of a second
(`pjpg: compressing 18.6 MB: 61.5%, ratio 72.31%, RAM 142 MB, 0:10, 0:07 left`: the input's
size compressing, the archive's decompressing, the share done, the archive's size in percent
of the input's, the memory in use, the time so far and, from 3 s and 2 % on, the time left at
the rate so far), and cleared before the result; `t` and `-y` show the decompression
after it as `testing` or `verifying`; `-q` shows none (since the release after version 135).
The coding threads only count the block rows they finish (compressing, their bytes too: three
adds to shared counters a row; a part that is not split also its place in the archive) and a thread of its own, not one of
`-t`'s, reads the counts and writes the line, so it takes no time measured: the run's share
done is the bytes of its segments, parts and images before it, and of the current image's
bytes (decompressing a split image, its streams') the share of its blocks coded.
The ratio is, compressing, that of the bytes coded so far (the current image's by a guess of
the bits its blocks coded take in it, so that its luma coded before its chroma does not show
as a larger one); decompressing, the whole archive's where it says its output's size (one of
segments or with repeats), else that of the images written so far: none during the first one,
whose size as a JPEG file is not known before it is written. With `-r` RAW's bytes do not
count. RAM is the memory pjpg holds at that moment, without the pages of an input mapped from
its file (16 MB or more). A line longer than 79 columns leaves out `pjpg: `, then the size.
Decompression writes its output only when the archive decodes completely and its CRC matches. OUT and RAW are written to a name beside them
(`OUT.pjpg-PID`) and then renamed, so that they are whole or as they were (where they are a
device, a symbolic link or a file of several names, written to a file without a name and copied
from there once the run has succeeded). These files are
made first and written while the run goes, so that the output is not held in memory, and an OUT
that cannot be written is an error at once. Decompressing, each
segment is written at its place as it decodes; compressing, once it and those before it are
done, those done early waiting in memory, up to 256 MB of them, and past that in a second file,
without a name, beside OUT (all of them at most the archive once more on the disk). The archives
of SQLite databases and Ogg files are decompressed into such a file first (the output's length
once more on the disk) and put back from there. An error, SIGINT,
SIGTERM or SIGHUP (Ctrl-C and the like on Windows) removes `OUT.pjpg-PID`; after a kill that a
process cannot see it stays, OUT as it was; files without a name are gone however the run ends.
An input written to while it is compressed is an error, OUT as it was. `-y` decompresses each
segment's archive as soon as it is made and compares it with the input, as `t` does (about the
time compressing took again; no memory for a copy of either); a segment whose archive does not
give it back is stored as it is, with a note (with `-r`, nothing is
written and the exit status is 1; `t` says `MISMATCH`, exit status 1). `-t N` sets the threads pjpg runs at most (default: one per
CPU, 8 at most): those that make or read a segmented archive's segments, a colour image's
chroma coded in a thread of its own beside its luma (since version 125 its Cb in one and its Cr
in another), `-b`'s halves, and compressing, the thread that codes a plane's decisions beside
the one that makes their contexts (since the release after version 125), each taking one while
one is left (since the release after
version 105; before, each segment's thread started its image's chroma thread too, up to 2N;
since version 137 a `-b` image's two chroma threads run beside them where its bands took one,
as they mostly wait for the luma's rows); where none is left, the thread
that would start one does its work itself (`-t 1` codes a colour image's chroma after its
luma). The archive is the same whatever N is, since its cuts are the
input's alone. Decompressing, a segment's thread that waits for an image of the segments before
it (version 111) leaves its place to a thread made for the next segment not yet begun, (N + 1) / 2
such threads at most beside the N, and once the wait ends, the first of them to finish its
segment with more than N at work ends (since the release after version 126: 1,259 JPEGs of the
test sets, 248 MB in 15 segments, on four CPUs 2.97 of them busy instead of 2.65, about 11 %
less time, the most memory 1,230 to 1,384 MB instead of 1,185). Since the release after
version 127 the compressor makes such waits rarer: where an image's nearest earlier image is
one of a segment before it that ends further into that segment than the image is into its
own, by more than a quarter of a segment (one the decompressor would likely wait for:
`PjCoro::ref_av()`), it takes instead one that ends sooner, where one is about as near (its
thumbnail's distance 30 more at most), of the same size or not as the first and quantized as
close to the image or closer (the format unchanged). The 12 photographs of 3000x2000 below
decompress in 16.7 s instead of 25.5 on four CPUs (1.60 of them busy instead of 1.03), in
2,649,169 bytes instead of 2,644,659; the 1,259 JPEGs 3.02 CPUs busy instead of 2.91, 9,534
bytes smaller; 111 photographs and their variants (67 MB, 12 segments) 3.18 instead of 2.87,
236 bytes smaller. Since the release after version 135, where there are more segments than
threads, the threads take them largest first (by their input's length compressing,
their archive's decompressing), so that the last to begin is a short one: decompressing, a
segment so taken that waits for an earlier one not yet begun gives that one a thread of its own
(beside the (N + 1) / 2), or where none can be made is run again alone once the others are done
(12 unrelated photographs of 0.6 to 6.9 MB, 32.7 MB in 9 segments, on four CPUs:
decompressing in 38.7 s instead of 45.0, 3.87 CPUs busy instead of 3.30; compressing in 40.4
s instead of 42.6; the archive the same). Each thread takes the memory a
run on its segment does (about 100 to 300 MB for a segment of photographs); a segment that runs short of memory beside the others (gigapixel
images, a 32-bit build's address space) is done again alone once they are done, so the archive
stays the same; a segment whose coding fails anyway (an internal check that fails, memory) is
stored as it is, with a note, rather than the whole input lost (but with `-r`). `-s` makes one
archive of the whole input, in one run (its chroma still in a thread beside its luma, unless
`-t 1`): each segment's model starts afresh, and before version 111 the image after a cut lost
the images before it as context, which cost a burst of photographs much; since then it takes
one of the segments before it as its earlier image (12 photographs of 3000x2000 a few pixels
apart, 9,479,513 bytes in one file: with `-s` 2,657,839 bytes in 30.1 s; in two segments
2,659,069 bytes in 18.9 s on four CPUs, 37.7 s of CPU, version 110's 2,895,889), though the
second segment's decompression then waited for the first's last image (28.0 s instead of 19.3,
27.7 with `-s`; since the release after version 127, as above, the second segment's images
take earlier ones of the first).

Since the release after version 135 the compressor also cuts an input of 256 KB or more as
`pj_cuts()` would into segments of 128 KB or more (16 at most), then keeps of those finer
cuts only the ones that no two images of one picture are on either side of (the same
coefficients, or thumbnails a photograph's sizes or crops apart, turned or not, among the
latest 64 images) and that are beside no piece of which more than 1/8 is bytes neither in
images nor 0 (text and metadata lose more apart than photographs do; a tar's padding nothing):
`seg_fine()` in `pjpg.cpp`. A tar of unrelated photographs too small for 4 MB segments is so
made in threads, each segment's images losing only what the images before them would have
taught the model. The pieces' images are found first, in threads (`PjCoro::ref_scan()`, 0.1 to
0.6 s of CPU on 2.5 to 4 MB of photographs), and serve as the segments' earlier images, so they
are not looked for again. On four CPUs (medians of 9, both archives decompressed by the same
build):

| Input | Segments | Archive | Compressing | Decompressing |
|---|---:|---:|---:|---:|
| 24 of Kodak's photographs at 384x256, q70 to q91, 594 KB | 1 → 4 | 417,654 → 419,447 (+0.43 %) | 1.34 → 0.47 s | 1.25 → 0.37 s |
| four of Kodak's photographs (768x512), 358 KB | 1 → 2 | 261,444 → 261,883 (+0.17 %) | | 0.80 → 0.47 s |
| six of them, 481 KB | 1 → 3 | 348,010 → 348,527 (+0.15 %) | | 1.12 → 0.68 s |
| all 24, cjpeg at q75 to q96, 2.6 MB | 1 → 11 | 1,908,984 → 1,913,520 (+0.24 %) | 4.3 → 1.7 s | 5.44 → 1.91 s |

With 30 pieces of 100 KB of text among the 24 (5.6 MB, seven segments instead of one) the
archive is 2,506,835 bytes instead of 2,503,305 (+0.14 %), decompressed in 5.4 s instead of
9.0; 12 large photographs (32 MB, nine segments instead of five) 25,191,156 instead of
25,209,090, decompressed in 31.4 s instead of 39.9 (medians of 3, the machine's times spread by
10 %). Sets of related images keep every finer cut out and take the same bytes as before: the
19 validation photographs (several copies of each picture, apart in the tar), 27 photographs in
pairs, a burst, the corpus's images. Since the release after version 141 a finer cut with
related images on either side moves instead to the nearest place before an image that none
spans, no nearer than 1.5 segments to the cut before it, and a crop of another photograph
(found under `kRefCropD`) no longer counts: 32 photographs each at 1024, 640 and 320 wide, one
after the other (6.2 MB), take 10 segments instead of 2, 2,421,324 bytes instead of 2,412,630
(+0.36 %), decompressed in 4.5 s instead of 11.2; 24 photographs each followed by four crops
(6.8 MB) 3.6 s instead of 11.0 (+0.04 %); 96 small photographs in fours (each one's two sizes
and qualities, 1.7 MB) 768,144 instead of 763,182 (+0.65 %) in 0.76 s instead of 1.07 to 1.19
(two of their segments had waited for another's image, wrongly taken as a crop's). 3 MB of
text alone is not cut. Each segment costs the
decompressor about 6 ms more on one core (the 24 photographs with `-t 1`: 5.29 s, 5.39 in 11
segments). The most memory, decompressing the 24 at 384x256, is 64 MB instead of 37,
compressing the 24 at 768x512 101 MB instead of 54; the archive is the same whatever `-t` is.

`-b` (version 101) codes a large image (of 2^17 blocks or more: 5.6 MP at 4:2:0, 8.4 MP gray,
2.8 MP at 4:4:4; and 32 rows of MCUs or more) in two bands, its upper half's rows of MCUs and
the rest, each by a model state of its own and each beside the other (each band's chroma
beside its luma: four threads), compressing and decompressing. The band below starts with no
context from the rows above it and each band's model learns from its own blocks alone, which
costs 0.07 to 0.6 % of the image's archive, for 1.3 to 2 times the speed on four CPUs and 15
to 30 % more peak memory (version 101's paragraph above has the numbers). Since version 136
a colour image whose chroma is coded beside its luma has its luma alone in two bands, its
chroma coded whole beside them, and the compressor picks where the second band starts from
a guess of each plane's time (blocks and nonzero coefficients): near half way down a 4:2:0
photograph, near a third down a 4:4:4 one, whose chroma takes as long as the luma's upper
band, and no band at all where the chroma takes as long as the whole luma (one byte); the
archive 0.03 to 0.24 % larger instead of 0.07 to 0.3 %, decompressing 1.2 to 1.8 times as
fast (version 136's paragraph above). Since version 137 the luma is coded in up to four bands
and a gray image's too, the cuts the compressor's (the count, then a byte each), the chroma's
two threads beside the bands' where the bands took a thread (version 137's paragraph above);
since version 138 such a colour image, or a gray one, is banded from 2^15 blocks (1.4 MP at
4:2:0, 2.1 MP gray), and with `-b` a colour image's chroma is coded beside its luma from
2,048 chroma blocks (version 138's paragraph above); since version 139 a luma that takes
the match model is banded too where few of its blocks repeat (version 139's paragraph above).
An image that takes
a kept image's blocks or offsets as context, is stitched to the parts before it, is cut or has
gaps, or whose luma takes the match model with many repeated blocks, is coded whole as before; bands that find fewer
threads left than they are are coded in groups, a group's one after another in a thread, a
chroma that finds none after its luma, and `-t 1` codes each band after the one before, to the
same archive. `d` takes no `-b`: the archive says, and one made
without `-b` is version 100's but for its version byte.

`-r RAW` (version 79) writes the bytes pjpg has no model of its own for to a second file,
RAW, as they are, in the input's order, and leaves them out of the archive: everything
around the images (all of an input without images), a text's bytes that are no image, the
payloads of an image's APPn segments (EXIF, XMP, Photoshop's, MPF, ...) but an ICC
profile's, and of its COM segments, and a scan's damaged or extra bytes. The images, their
headers' tables, markers and lengths, the ICC profiles and the text's form stay in the
archive. RAW is then for a stronger general compressor (paq8px, cmix, zpaq, ...) to take; it
holds no header of its own. `pjpg d -r RAW` reads it back, refusing a RAW file of another
length or CRC-32 than the archive records, and RAW's bytes still serve as context to the
bytes the archive codes. `t` keeps RAW in memory and writes nothing. `c` and `d` refuse
IN, OUT and RAW where any two of them are one file (by device and inode, or Windows' volume
and file index, so links and other spellings of a name are caught): RAW written and the
archive then written over it would lose RAW's bytes.

`-thumb FILE[:WxH[,CxR]]` (`c` and `a`) also writes a small JPEG picture of the input's first
images to FILE; the archive is the same with it and without. W and H are the box, in pixels, of
one image's thumbnail (width by height; 160x120 where they are not given), which it fits into,
its shape kept, never enlarged, upright by its EXIF orientation. C and R (1x1 where they are not
given; `FILE:,16x8` gives them alone) are the columns and rows of a sheet of such boxes, filled
in rows by the first C times R images, on mid grey; an input with fewer has the rows (or, in a
sheet of one row, the columns) it does not reach left out, and one image alone makes a picture of
its own thumbnail's size, without a border. What follows FILE's last `:` is taken for sizes only
where it is digits, `x` and `,` alone, so `C:\t.jpg` is a name; a size of 0, a side of the
picture over 65535 or more than 2^28 pixels is refused.

```
pjpg c -thumb t.jpg IN OUT                  the first image, 160x120 at most
pjpg c -thumb t.jpg:64x128 IN OUT           64x128 at most
pjpg c -thumb t.jpg:160x120,16x8 IN OUT     the first 128 images, 2560x960
```

- The images counted are those `pjpg` finds as it compresses: whole JPEG files, or images inside
  any other file, in base64, hex, ASCII85 and C arrays too. Not counted: a thumbnail inside an
  image's segments, the images an image's MPF index lists (a camera's preview, an HDR photograph's
  gain map, a stereo pair's second view), and an image that is another tile's at half its size or
  less (a raw file's preview, `x.jpg` beside `x_small.jpg`): the larger is kept. Not seen: images
  whose bytes a container cuts up (HTTP chunks, SQLite pages, Ogg packets). Passed over: lossless
  JPEG and JPEG-LS, and strips whose tables are elsewhere (TIFF).
- An image's own thumbnail (in its segments, or a preview of its MPF index) is taken where it is
  whole and WxH, or the size the image itself would have in the box give or take a pixel; for one image not
  turned by its orientation its bytes are written as they are. Otherwise the image is reduced from
  its coefficients: only as much of each block's inverse DCT as gives twice the size wanted, then
  a cubic filter, and its luma sharpened (by half where the image is reduced to half its size or
  less, less so above; not where it is not reduced).
- The picture is a baseline JPEG image, 4:4:4 (grey where all its images are) at quality 90:
  about 8 KB at 160x120. An ICC profile of the image is not applied nor kept.
- With no image to show, nothing is written to FILE, which is said, and the archive is made as
  ever (exit status 0). FILE that cannot be written gives 2, and memory that runs short for the
  picture 1, with the archive written.

`cat t.jpg OUT > OUT.jpg` (Windows: `copy /b t.jpg+OUT OUT.jpg`) puts the picture in front of the
archive: a viewer shows it, and `d` finds the archive after it (above).

## What is recoded

Baseline, extended and progressive images, Huffman or arithmetic coded, with 8- or 12-bit
samples, 1 to 4 components, any sampling up to 10 blocks per MCU, with or without restart
markers (and fill bytes before them, which libjpeg skips: version 27; and markers at another
interval than the DRI declares, as mozjpeg writes a progressive image's with `-restart` in
rows: version 52); blocks that end their zeros in ZRLs, as streaming and hardware encoders
write them (a ZRL for each 16 zeros, then an EOB for any left, or always one: version 81);
Motion JPEG frames, which leave out the standard Huffman tables (no DHT: pjpg takes them, as
libjpeg-turbo does); images whose frame declares 0 lines, their height in a DNL segment after
the first scan (a scanner's or a fax's: libjpeg-turbo rejects them; pjpg finds the DNL segment
ahead). pjpg regenerates each image's scans from the coefficients and the side information it
keeps (padding bits, end-of-band runs, bytes after the last scan) and recodes the image only
if the regeneration equals the original. A progressive image whose last refinement scans are
missing has its coefficients coded without the low bits no scan sent. An image inside
another's APPn segments (an Exif or JFXX thumbnail) is coded as an image too, and the outer
image's headers leave its bytes out; since version 47 one that its segment's end cuts short
too, recoded as an image cut short there; since version 62 one that goes on in the APP11
segments after its own (a C2PA manifest's thumbnail: a JUMBF box split over segments as JPEG
XT embeds one, each segment repeating the box's header) is gathered from them and recoded
whole: a 3840x2160 photograph with a C2PA manifest whose 1024x576 thumbnail (118,980 bytes)
spans two segments takes 5,730,316 bytes instead of 5,821,917 (the photograph alone 5,713,276,
the thumbnail alone 86,524). The compressor gathers in the same way an image in a FlashPix
stream split over APP2 segments (the 640x480 screen nail that Kodak's cameras put in an `FPXR`
stream, each segment's 13-byte header naming the stream and the offset of its data): a
381,808-byte Kodak photograph with an 85,454-byte screen nail over two segments takes 275,796
bytes instead of 280,957, in archives that version 62's decompressor reads as they are. Since version 63 an image in an XMP packet's base64 text (an APP1
segment's, the text right after `="` or `>`, in one line or in lines of one length and
ending), going on in the Extended XMP's segments after (Google Camera's GImage:Data, the
photograph before its lens blur; Photoshop's xmpGImg thumbnail) is recoded too, and its text
written again from it: a 1152x864 photograph with its background blurred (104,069 bytes)
holding the sharp one (193,601 bytes) so takes 168,463 bytes instead of 246,216 (alone, 56,567
and 119,342). Since version 90 an image nested in a nested image (a thumbnail's own thumbnail)
is recoded too, to 8 levels deep, though not one gathered from segments or in base64 text. An
image the end of the file, or another image's start (its SOI), cuts short inside a scan (or
right after one) is recoded up to the cut: its scans' MCUs that are whole are regenerated (an
arithmetic-coded one's, since version 21, those decoded before its coder reached past the
end), the bytes after them kept as they are, and the blocks no scan reached are not coded. A
damaged image is recoded as cut short at the damage, or (since version 22) with gaps: each
stretch of scan data from where it goes bad to the next restart marker (whose number says how
many intervals it took) or to the scan's end kept as it is, the writer dropping its state
there, and the rest regenerated; blocks every scan of their component skipped are not coded.
Since version 23 a gap in a Huffman-coded scan without restart markers (sequential, or a
progressive DC or AC first scan) may end inside it: the compressor takes each bit after the
damage in turn as an MCU's start and decodes from there, the first from which the rest of the
scan decodes is where the data resumes (the MCUs left counted from the scan's end), and the
writer resumes there with the DC predictions 0, as after a restart. Since version 24 a
progressive AC refinement scan's gap may end inside it too: a block there decodes only with
its band's history (which of its coefficients the scans before made nonzero, from the planes),
and which block a bit would start is not known, so each start is a bit and a block (the 64
blocks after the damage, or the end of the blocks whose history a gap in a scan before broke),
decoded from to the scan's next gap or its end. Since version 25 a gap in a scan with DC
values resumes with the DC predictions the compressor finds across it (the median jump from
the blocks above to those below, coded with the gap) rather than 0; the compressor takes the
garbage MCUs at either end of a gap into it (a block whose AC sum is 3 times the greatest of
the blocks above or more), and where a scan's data runs out MCUs short after damage that
decoded without failing, finds the row and column where the MCUs went out of step (the rows'
ends jump by the shift; the column from the DC values above and below) and starts a gap there.
A progressive AC first scan has no DC values: there the place is where its blocks stop
agreeing with the image at their own places and agree with it d places on (with coefficients 1
and 2, against the DC gradients; above them, their counts of values against the magnitudes the
scans before gave the coefficients below), d from the data left over after the last block or
the shift that agrees best; a refinement scan's is where the coefficients it makes nonzero
stop agreeing in sign with the DC gradients. Being guesses, the compressor also parses the
image without them and keeps them only if they leave at most 512 bytes more as they are. An
SOI inside a scan's data with no marker after it (a byte damaged to FF before a D8) is the
damage's data, not a second image, and the search for where the data resumes passes over such
stray markers. Random bytes written over a scan hold markers that parse as segments after it,
a bogus table or frame among them; the image is then cut short where its scan's data went bad
(since version 105; it was taken as bytes whole). Lossless images (SOF3, Huffman-coded, 2 to
16 bits, any predictor, point transform and sampling, with or without restart markers; each
component in one scan at most) have their samples coded by a model of their own, and are
recoded up to the cut too (a raw file cut short). JPEG-LS images (T.87, lossless or
near-lossless: 2 to 16 bits, 1 to 4 components, by components, lines or samples, with or
without preset parameters, with or without restart intervals since version 73, mapping tables
and sizes past 65535 since version 76, CharLS's and T.87's of a MAXVAL below 2^P - 1) are
recoded too: their scans decoded to the samples, which the same model codes, and written again
as they were coded (T.87's way or CharLS's), and up to the cut or the damage (their whole
lines) when cut short or damaged. A lossless image whose frame the next image has (a DICOM
file's frames) is kept, and the next takes its samples, and those of the one kept before it,
as context, where the compressor finds they predict it. A TIFF's JPEG strips or tiles, which
leave their tables to the TIFF's JPEGTables (a tables-only stream), are recoded with them: the
archive gives an image's quantization tables it does not define itself (GDAL's GeoTIFFs 1.3 to
2.6 % smaller than with none). Strips and tiles of one image continue each other: a part takes
the row above its first from an earlier part (the compressor picks the one whose bottom row's
pixels best continue its first row's) and the column left of its first from the part before
it, so that GDAL's default strips of 16 rows take 813,619 bytes instead of 883,799, its tiles
of 256x256 814,983 instead of 828,827 (the image as one JPEG: 811,497). So do lossless strips
and tiles (version 82: a DNG's): a lossless image takes the rows above its first from an
earlier one (the compressor picks the one whose last rows best continue its first), and the
samples left of its rows from the one before it, with the model's errors and residuals there.
Motion JPEG's frames and a burst's photographs take the image before as context: where the
next image has its frame, the compressor keeps an image, finds the motion to the next (in
quarter pixels), and the model predicts that one's blocks from the kept one's pixels moved by
it too (an AVI of 30 frames of footage: 306,034 bytes instead of 315,763; made ones of
640x480, a still scene 733,378 instead of 1,332,480, a pan 658,880 instead of 1,261,007; three
photographs of 3000x2000 a few pixels apart 877,949 instead of 1,255,046). The motion is
searched within 256 pixels (before, 32): a pan of 40 pixels a frame (six frames of 1280x720)
takes 538,237 bytes instead of 888,323, two 3000x1800 crops of a photograph 120 pixels apart
(a stereo pair's step, or a burst's) 1,561,522 instead of 2,055,304. A brighter or darker
image (an exposure bracket's, a fade's) takes the image before as context too, the
compressor's test allowing for the change, and (archive version 49) the model can take the
kept pixels through a tone curve the compressor fits: crops of 896x700 at -1, 0 and +1 EV take
251,106 bytes instead of 377,013 (alone 378,841), at -2 to +2 EV 343,669 instead of 577,412
(alone 580,659); brighter or darker and moved too, the motion is searched with the kept pixels
matched to the image's mean and spread (an 800x600 crop moved 37 pixels at twice the light
takes 49,820 bytes after the crop instead of 51,545; 76,810 alone). An image after the same
scene at another quality (frames re-encoded at alternating quality, a photograph saved again)
takes it as context through its pixels, requantized (version 49): six 1280x720 frames of a pan
at quality 80, 85 and 90 in turn take 593,073 bytes instead of 928,061, a crop at quality 95
after it at 90 90,699 instead of 194,642. Since version 50 the kept image can move tile by
tile: the compressor finds each 16x16 tile's motion (32 or 64 pixels square in an image of
more than 4096 tiles), and the archive codes each against the median of its neighbours';
seventeen clips of Xiph's test footage made motion JPEG (CIF at 30 frames, 720p at 12) take
10,448,132 bytes instead of 11,956,448 (12.6 % less; a bus a camera follows 513,682 instead of
669,898, a talking head 297,500 instead of 349,603, a pan with trees passing near 1,553,126
instead of 1,826,427), a 160x120 patch moving over a still photograph (30 frames of 640x480)
153,660 instead of 194,212. Since then a stereo pair's views, whose near things move more than
far ones, take the tiles' motion where the tiles fit far better than one motion and the AC
coefficients' differences take under 19/20 their bits (before, 4/5): views 1 and 5 of
Middlebury's Wood1 scene (1372x1110, quality 90) take 251,278 bytes instead of 264,770 (alone
265,265), views 1 and 4 of its Art scene 412,322 instead of 427,532 (alone 428,499). A screen
or a chart (a plane that takes the match model) takes it only where its blocks' AC
coefficients differ from it in under 17/20 the bits they differ from the block to their left
or above, or from none: halves of a chart take 8,648 bytes instead of 9,815, of a screenshot
42,726 instead of 45,504; less 3/4 of those bits of its blocks equal to the kept ones, which
the kept blocks' flag copies (version 103): a chart drawn again with 80 % of its 64x64 tiles
changed takes 28,001 bytes instead of 29,193, code with 80 % of its rows changed 51,652
instead of 53,110. An image after one of its shape but another size or form (a camera's
preview after its photograph or before it, a picture saved again with other sampling), or
inside it (its thumbnail), takes that one as context: the compressor keeps that one's pixels
(a larger one reduced by its DCT, as libjpeg's scaled decoding does, to no smaller than the
other, 8 times at most), and the model predicts the image's blocks from them resampled to its
size with one of four kernels (box, triangle, cubic, Lanczos-3: the compressor picks the one
whose luma prediction is nearest). A 4096x3072 photograph with a preview of 1638x1228 after it
takes 916,209 bytes instead of 1,079,632 (the preview 47,236 instead of 210,659), with the
preview before it 959,375 instead of 1,090,271 (the photograph 15 % smaller); with a 640x480
preview after it 880,003 instead of 917,389; a picture saved twice (4:2:0, then 4:4:4
progressive) 75,281 instead of 114,414; where one of the two is gray, the luma alone (a gray
image's colour thumbnail). Since version 55 an image after itself turned or cut by jpegtran,
which does so without decoding it (-rotate, -flip, -transpose, -transverse, -crop, -trim), or
recoded baseline or progressive, takes it as context turned to its frame, and cut to it where
it is a crop (the compressor finds where): the corpus's A10 and its copy rotated 90 degrees
take 624,433 bytes instead of 1,228,466 (A10 twice 623,055), flipped 623,078 to 628,256, a
640x480 crop of it 620,099 instead of 802,322, a 1000x750 photograph and its progressive copy
102,030 instead of 103,406; an image kept for the next stays kept past a portrait photograph
between two landscape ones (two crops of A10 8 and 4 pixels apart with another photograph
between them: 227,924 instead of 293,543). Since version 56 a gray copy of a colour image
(jpegtran's -grayscale, turned or cut too) takes that one's luma blocks as context in the same
way: A10 and its gray copy rotated 90 degrees take 620,154 bytes instead of 925,769, a 600x400
crop of it 617,474 instead of 680,199. Since version 57 a photograph's sizes one after
another, as a web site's uploads hold them (WordPress's photo-1024x768.jpg, photo-150x150.jpg,
..., photo-768x576.jpg, photo-scaled.jpg, photo.jpg), each take the best of those before as
context, a larger one reduced rather than a smaller enlarged: a 4096x3072 photograph's eight
take 1,174,943 bytes instead of 1,390,274 (1,724,153 alone). Since version 58 a thumbnail cut
to other sides (WordPress's 150x150 square, WooCommerce's 300x300, a theme's 1200x675) takes a
rectangle of the image kept, resampled: a 3000x2000 photograph's ten sizes, three of them cut,
take 804,898 bytes instead of 897,966. Since version 59 a photograph's square thumbnail coded
before its sizes (WordPress's order for one below 1024 wide: photo-150x150.jpg,
photo-300x225.jpg, ..., photo.jpg) is the centre of a rectangle each takes: an 800x600
photograph's four take 180,786 bytes instead of 182,587, a 600x800 one's 95,671 instead of
97,935; and the compressor tells another photograph's image kept from the photograph's by
their thumbnails, so one's sizes take each other after another's: eight such photographs'
uploads one after another take 964,112 bytes instead of 1,011,746. Since version 64 the image
kept, resampled, can go through a tone curve too, as one of the image's size can since version
49: a gain map after its photograph (Ultra HDR's, ISO 21496-1's: a gray image of a quarter of
its sides, its HDR rendition's gain over it, rising with its brightness) takes it as context
so: A10 with a 288x216 gain map, the log of its highlights, takes 169,024 bytes instead of
173,449 (the map 6,538 instead of 10,963; 11,103 alone). Since version 65 an image whose
coefficients are those of the image kept exactly (the same image again, a copy whose metadata
alone changed, a still clip's frame, jpegtran's copy turned, flipped or cut on the block grid)
is copied rather than coded, in the time of a comparison: A10 twice takes 614,036 bytes
instead of 623,055 (613,986 alone) and half the time, with its copy rotated 90 degrees 614,016
instead of 624,433, a clip of a still photograph's 30 frames 33,634 instead of 41,425,
decompressed 16 times as fast. Copies of a photograph at other qualities one after another
keep the finest of them as context for those after it, rather than the last (no change in the
archive's format): the corpus's copies of A10 (twice, CMYK, quality 95 4:4:4, progressive
4:4:4, cut, quality 90 4:2:0), a text and a 4096x3072 enlargement take 1,599,046 bytes instead
of version 59's 2,097,168. An image stored on its side, its EXIF orientation 5 to 8 (a
camera's portrait photograph), is coded transposed, as it is shown: the model's contexts
favour upright content (version 19). A damaged image, whose scan decodes to what does not
write it again (a run past the end of a block, a code the table lacks) or runs into the next
marker early, is recoded as if the file were cut short where the damage is, the rest of it raw
bytes (no change in the archive's format): 180 damaged copies of the corpus's images (a bit
flipped, 16 bytes zeroed, 5 inserted or 7 deleted, at random) take 52,023,769 bytes instead of
57,348,105. Images inside base64 or hex text (an email's attachments, a data URI in HTML, CSS
or JSON, an XMP packet's thumbnail, an XML plist's data, an RTF document's pictures, a hex
dump) are recoded too: where "/9j/" (FF D8 FF; the URL alphabet's "_9j_"; JSON's "\/9j\/";
hex's "ffd8ff" or "FFD8FF") starts text whose lines have one length (the last may be shorter),
one ending (LF, CR LF, CR, XML's "&#xA;" or "&#10;", a string's "\n" or "\r\n") and one
indent, and the text is what base64 (padded or not) or hex writes from its bytes, the bytes
are coded in its place, the images in them as images and the rest raw, and the decompressor
writes the text from them (an email with two photographs attached: 97,521 bytes instead of
130,768, the photographs themselves 97,292; one with a 1.8 MB photograph 916,272 instead of
1,752,563; an RTF picture 9,899 instead of 18,578). Text cut short or damaged is recoded up to
there, its image as one cut short. Since version 53 so is ASCII85 text (PostScript's and PDF's
ASCII85Decode: ReportLab's PDFs and cairo's PostScript keep their JPEG pictures so): where
"s4I" and two digits more (FF D8 FF) start text of one line or of lines of one length (the
first may start further on in its line, as after "<~"; LF, CR LF or CR; one indent), four zero
bytes as 'z' or in digits, and the text is what ASCII85 writes from its bytes: a ReportLab PDF
with two photographs takes 736,990 bytes instead of 1,011,700 (the photographs themselves
735,804), the PostScript pdftocairo makes of it 737,334 instead of 1,015,685, an EPS of one
215,684-byte page 122,775 instead of 168,040. Since version 54 so is a C array's hex bytes
("0xff, 0xd8, ..." as xxd -i writes them, as embedded programs hold their pictures): each byte
"0x" and two hex digits of one case, a comma and a space or not between two, lines of one
count of bytes (the first may start further on, as where the image starts inside an array; LF,
CR LF or CR, a space before or not; one indent), a comma after the last or not: xxd -i's array
of a 165,608-byte photograph (1,021,311 bytes) takes 121,886 bytes instead of 167,535. Deflate
streams (ZIP entries, gzip files) are coded as bytes: recompressing them is left to tools made
for it, run before pjpg. Any other block of base64 (64 characters or more of either alphabet)
is read the same way (no change in the archive's format): the JPEG images anywhere in its
bytes are recoded, the bytes around them raw, and a block without one, of 128 bytes or more,
is coded as its bytes where an order-0 estimate finds them cheaper than its text: an email
with a PDF of two photographs attached takes 632,786 bytes instead of 1,001,236 (the PDF
itself 632,720), a bundle of certificates 92,272 instead of 101,060, English text in base64
86,615 instead of 116,675. Photographs in separate texts (base64, hex, ASCII85 or C arrays:
the same picture attached twice, a burst sent as attachments, a PDF's or a PostScript file's
pictures) each take the one before as context, as in a raw file: the corpus's A10 twice in
MIME base64 takes 623,088 bytes instead of 1,194,386 (once, 613,986), the ReportLab PDF above
632,696 instead of 736,990 (its two photographs one after the other, 631,695). Since version
114 so is an HTTP body sent in chunks (`Transfer-Encoding: chunked`; the chunks' lengths are
coded), and an image in any text also takes an earlier image of the input as context, and is
one a later image takes, as images out of text are (version 110): a WARC file of five chunked
responses, a photograph among them twice, takes 163,475 bytes instead of 378,053. An ICC
profile in an image's APP2 segments has its curves and its lookup tables' grids coded value by
value, each as its difference from a prediction (version 28): a CMYK photograph with a
557,536-byte print profile (lut16 and lut8 transforms; v4 profiles' lutAtoB and lutBtoA too)
takes 447,190 bytes instead of 606,944, the profile 98,164 instead of 257,983; a photograph
with the 3,024-byte sRGB2014 profile 105,557 instead of 107,115; 61 profiles of displays,
cameras and printers, each in a small image, 3,427,732 bytes instead of 7,356,499. A profile
that is one of eight that JPEG images often carry (Hewlett-Packard's sRGB IEC61966-2.1, Adobe
RGB (1998), Apple's and Google's Display P3, Google's sRGB, GIMP's and Little CMS's built-in
sRGB, the ICC's sRGB2014: `iccdict.inc`), or differs from one in a few bytes (a date, a
rendering intent), costs a few bytes (version 30; Apple's Display P3 version 31): a photograph
with HP's 3,144-byte profile takes 402,438 bytes instead of 402,983 (402,431 without the
profile), one with Adobe RGB 77,063 instead of 77,302 (77,056), a small image with HP's 493
instead of 1,067 (486). A profile's ID, where it is the MD5 of the profile (v4 profiles), is
computed rather than coded (version 33): some 20 bytes less. For an input with any other
profile, the match model starts with the eight (version 34): 95 images with profiles 5,091
bytes smaller in all, HP's profile cut short 551 bytes instead of 2,491. A 16-bit grid after
one of its shape and kind (a rendering intent's after another's) is predicted by each
predictor plus the residual it leaves at that one's point too, and is that one's bytes where
it is that one exactly (version 61): the 61 profiles 3,360,994 bytes instead of version 60's
3,418,909, the CMYK photograph 440,843 instead of 442,767. Anything else (hierarchical images,
images of more than 2^24 blocks, DNL ones cut before their DNL segment, lossless ones
arithmetic-coded or with a component in two scans, JPEG-LS ones subsampled, images cut short
elsewhere, text inside an image's headers, images it cannot reproduce) goes through the byte
model as raw bytes, as does everything around the images.

## Archive format

```
"PJPG" 0x97 0x03                       magic, format version 151, level 3 (0x43 with -r;
                                       0x20 more with -b: version 101; 0x04 more where
                                       the archive ends with the trials' choices:
                                       below; version 117)
range-coded:
  size class                           4 bits: the input's bit length less 10, 0 to 15;
                                       sizes the byte model's tables
  meta                                 1 bit (version 32): the match model starts with
                                       metaprime.inc's text too (XMP in the input's
                                       first megabyte)
  iccp                                 1 bit (version 34): the match model starts with
                                       iccdict.inc's profiles too (a profile not among
                                       them in the input's first megabyte)
  hp                                   1 bit (version 109; 0 at 1/64): the byte model
                                       starts taught five typical headers (the input
                                       holds a JPEG's start, as bytes or as text)
  parts, each:  kind                   0 end, 1 raw bytes, 2 JPEG image, 3 JPEG image cut short,
                                       4 JPEG image kept for the next (version 8; a
                                         lossless one, version 11; for one of its
                                         frame turned, or smaller of its sampling:
                                         version 55; for a gray one of its luma's
                                         size or smaller: version 56),
                                       5 JPEG image kept as pixels (version 9),
                                       6 text: base64 or hex (version 13),
                                         ASCII85 (version 53), a C array's hex
                                         bytes (version 54), DICOM items
                                         (version 99), HTTP chunks (version
                                         114),
                                       7 gaps: the next part's image has them (version 22),
                                       8 earlier: an earlier image kept for the next part
                                         (version 110),
                                       9 flat: 65536 bytes as they are (version 126)
    raw:        length - 1, bytes      up to 65536 bytes, byte model
    flat:       bytes                  65536, each one of 256 equally likely
    JPEG:       length of the headers, the headers (byte model, by segment class
                and (version 98) place;
                standard Huffman and quantization tables (16-bit ones: version
                27; mozjpeg's and jpegli's quantization tables: version 96),
                and libjpeg's optimal Huffman tables, named instead (one
                that ends its segment without its number of symbols: version
                27; jpegli's for all the scans a table serves: version 97),
                and (version 26) a scan header that is libjpeg's scan
                script's (version 97: or jpegli's, but its tables); an ICC
                profile's curves and lookup tables as each
                value's difference from its prediction: version 28; a 16-bit
                grid's after one of its shape and kind with that one's
                residuals too, a bit whether it is that one: version 61; where FF
                D8 is inside an APPn
                segment, 0 or the length less 2 of a nested image, whose bytes
                the headers leave out (version 47: or the rest of the segment
                plus 1, a nested image to its end that the end cuts short,
                whose contents are a cut JPEG's; version 62: or the rest plus
                2, a nested image to its end that goes on in the APPn
                segments after, a JUMBF box's or a FlashPix stream's, then
                the length of the header each repeats (16 or 24, or 13), and
                in each past it the length of the
                image's piece there, or the segment's rest plus 1 where it
                goes on past that segment; version 63: where '/' follows =" or
                > inside an APP1 segment, 0 or the length less 1 of an image's
                base64 text, or the rest plus 2 where it goes on in the
                Extended XMP's segments after, as version 62's, then the
                text's lines and padding, the image's contents a nested
                image's; version 90: inside a nested image's APPn segments
                too, but neither the rest plus 2 nor base64 text); a frame
                of 0 lines takes the height of
                the DNL segment the headers hold after its first scan: version
                20), (version 100) in an image neither cut nor with gaps,
                where every plane has the first's sampling, steps and
                scans' reach, the plane coded first (the others after it
                in their order), and for each plane after the first that
                has them, the earlier plane (as coded) it is the
                difference from, plus 1, or 0 (each plane decoded from
                those it takes after all are), the coefficients
                (block by block: the
                count of nonzero interior coefficients, the interior, the two
                edges with their counts (version 130 alone: a block without
                a match candidate's each place by place, no count), the
                DC; the errors by which the
                edges' and the DC's blends weigh their predictions, and the
                interior fits' errors, the means of those tracked over the
                image and of those at the blocks around: version 40; scaled
                by how the block's coefficients so far erred against theirs:
                version 41; the blends' predictions weighted by those errors'
                fourth powers: version 42; an edge value's centre a quarter
                of the way from the blend to the fit's prediction, a DC
                value's the fit's, and the fits forgetting 2^-7 (interior)
                and 2^-5 (edges) at each solve: version 43; their sums started
                again from their weights at a part of 16 times the blocks of
                the part before or more: version 60; a luma value's
                distance contexts the fit's prediction's: version 44; a luma
                edge value's contexts the two values before it on its edge
                rather than the block's activity: version 66; an edge's
                count's contexts the nonzeros of the interior's row or
                column beside it, of the block to the side on that edge and
                a chroma edge's of the other component on it: version 67;
                an edge's count's and values' contexts the interior's
                extent along the edge, and an interior value's the block's
                orientation so far: version 68; a DC's contexts which
                side of its prediction the DCs above, to the left, above
                left and above right are: version 69; the
                block's surprise so far in the values' APMs' contexts,
                the mixers' contexts, the families' parameters and the
                start learnt again: version 70; the value coders' mixers'
                and APMs' updates rounded, their rates and the output's
                weights by the decision's kind, and the start learnt
                again: version 71; where the part's flag for the plane
                says so (each plane's, before its coefficients), each
                decision of a value's magnitude the share of its range
                in a histogram of the magnitudes coded at its place,
                kept for each component since its steps last changed:
                version 83; and each decision of a DC's residual the
                share of the values in its range either side of the
                prediction in a histogram of the component's DCs, the
                sign the share at the one side against the other:
                version 84; where the part takes the kept part's blocks
                as context (moved or not, not resampled) and its flag
                for the plane says so (each plane's, before its
                coefficients), each block coded whole first whether
                it is the kept block, and where it is nothing more of
                it: version 103;
                the values,
                after the first rows of the archive's first plane of 4,096
                blocks or more of
                each index, with the set of contexts that took fewer bits over
                them: version 15; only planes quantized finely: version 16;
                in a sequence's first six frames both sets learning, the next
                taking the one that coded the last in fewer: version 17; a
                part of more than one plane whose chroma planes have 8,192
                blocks or more, unless it takes the kept part's blocks as
                context, by two states of the model, its luma by the run's
                and its chroma by a second, the same for the run's every
                such part, each through a range coder of its own, whose
                streams follow as their lengths, 5 bytes each, most
                significant first, then their bytes: version 77; its
                planes after the first chroma, where they reached 4,096
                blocks or more, by a third state, through a coder of its
                own whose stream follows the chroma's: version 125; with the
                level's 0x20, a part of 2^17 blocks or more and 32 rows of
                MCUs or more, each plane of whole rows of MCUs, neither cut
                nor with gaps, that takes no kept part's blocks, no edges of
                parts before it, no offsets and no match model in its luma, in
                two bands, its upper half's rows of MCUs and the rest, each
                coded as a part of its own (its chroma by a second state or
                not, as above, but all its chroma by that one), the lower by a third state (and its chroma by
                a fourth), the same for the run's every such part, whose
                streams follow as version 77's do, the upper band's then the
                lower's: version 101; from version 136 such a part that is
                split as version 77's bands its luma alone: first a byte k,
                the compressor's, 0 (no band: the part as version 77's) or 4
                to 60, then its streams as version 77's, its luma's rows of
                MCUs from k/64 of them down by a further state, through a
                coder of its own whose stream follows the others'; from
                version 137 such a part, and a gray one, first a byte m, the
                cuts' count (0 to 3), then m bytes k, each 4 to 60 and 4 or
                more after the one before, the luma's rows of MCUs from each
                cut's k/64 of them to the next cut by a state of its own (the
                second band's, the third's, the fourth's), through a coder of
                its own whose streams follow the others' in order), the
                nested images (each as a
                JPEG part's contents, its own nested images in the same
                place: version 90; version 102: each finds the image kept as
                it was before the first, and the part after this one finds it
                so too), per scan the side information of the
                scan writer (end-of-band decisions, from version 118 each by
                one adaptive probability of 16, then padding bits and tail;
                version 27: at an image's first restart marker whether fill
                bytes come before its restart markers, if so before each their
                number; version 52: at its first scan with restart markers
                whether any scan's interval is not its DRI's, if so each such
                scan's; version 81: at its first sequential Huffman scan
                whether any scan's blocks end their zeros in ZRLs, if so each
                such scan's way, 0 to 2)
    cut JPEG:   as a JPEG part, its headers ending with the cut scan's header;
                after them, the number of that scan's whole MCUs (the writer
                regenerates them, and that scan's tail is the rest of the input);
                a lossless image's samples past them are not coded (a JPEG-LS
                image's: its whole lines' samples, version 12)
    gaps:       in a part after a gaps part, after its headers (and a cut one's
                MCUs), the number of gaps less 1, then each gap's scan less the
                one before's, its first MCU less where the one before in its
                scan resumes, the MCUs it skips less 1, and (version 23) in a
                scan that may resynchronise (version 24: refinement scans too)
                0, or 1 and the bits of the byte
                its data resumes in that come before, then (version 25) if 1
                in a scan with DC values each of its components' DC prediction
                there; its bytes, as the
                writer reaches it: their number, then them (version 22)
    earlier:    the bytes from the end of an earlier image of the output (not
                nested, nor in text before version 114) to the next part's
                start, the image's length less 1, and 0 (its coefficients kept,
                as kind 4 keeps an image's) or 1 + s (its pixels reduced 2^s
                times, s up to 3, as kind 5 keeps them); each side parses the
                image again (whole: neither cut nor with gaps, of 64 luma
                blocks to 2^20 blocks) and keeps it for the next part, a JPEG
                part (kind 2, 4 or 5; version 127: or 3, or kind 7 before one
                of them) of a 256th of its blocks or more, instead of the image
                kept before (version 110); a segment's earlier
                image may be in the segments before it, the bytes counted in
                their output too (version 111); version 114: the next part may
                be in a text, and the image may be one of a text's: where
                texts' bytes come before the next part (the bytes each text
                writes, its images' too, one after another, at most 256 MB of
                them kept: past that the oldest dropped down to 128 MB, the new
                text's with them), first whether the image is a text's; if it
                is, the bytes are counted in the texts' bytes, up to the next
                part's start in its text, or to their end; if it is not, the
                bytes up to the start of the next part's text, if it is in one
    tables:     after a JPEG part's headers (and a cut one's MCUs), for each
                quantization table its scans use that it does not define: none,
                the one given last for its slot, or a new one (a standard one
                named, or its values); a TIFF's JPEG strips take theirs from
                the TIFF's JPEGTables (version 6)
    turned:     after those, of an image not lossless (nor cut, before version
                20), whether its coefficients are coded transposed: block
                (x, y) as (y, x), its coefficient (u, v) as (v, u) (where its
                EXIF orientation is 5 to 8: stored on its side; version 19)
    continues:  before a JPEG part's coefficients (not a lossless one's): the
                distance back of the part whose bottom row is the row above
                its first (0 none; where some part kept has its components,
                sampling, quantization and width), whether the part before it
                is to its left (where it has its form and height): a TIFF's
                strips and tiles (version 7)
    transform:  (version 55) first, where some of jpegtran's eight lossless
                transforms (bit 0 transposed, then 1 mirrored left to right,
                then 2 top to bottom) gives the image kept (kind 4) the part's
                sampling and its size or larger, which; where the image kept
                is then larger, whether the part is a crop of it, and if it
                is, its place across and down in iMCUs; if it is not, but of
                its shape, the part takes it as context as kind 5's (since
                version 102 its pixels reduced as many times, 1, 2, 4 or 8, as
                the part's size allows, as a part kept for it is). A gray
                part after an image kept of more components takes its luma
                alone, as a gray image's (version 56). Where no transform
                gives it, but the image kept is of the part's shape, the part
                takes it as context as kind 5's (version 57); where it is not
                of its shape, a rectangle of it as kind 5's (version 58)
    frames:     then, where the image kept (kind 4: the next image has its frame)
                has the part's form, whether its blocks are the part's context,
                and if they are, the motion: its pixels' offset in quarter luma
                pixels, by which they are moved first (version 8); since
                version 49 also where its quantization tables differ (its
                pixels then requantized by the part's), and then whether its
                pixels go through a tone curve, and if they do, each
                component's 17 knots' offsets, each from the one before;
                since version 50 then whether they move tile by tile, and if
                they do, the tiles' size (8 to 64 luma pixels) and each
                tile's motion, in rows: whether it is the median of its left,
                above and above-right neighbours', and if not, its difference
                from that; since version 65 then, where its blocks are the
                context as they are (not moved, of the part's quantization
                tables, through no curve, not moving by tiles), whether the
                part's coefficients are theirs exactly, and if they are,
                nothing more of them is coded: they are copied
    resized:    then, where the image kept (kind 5: kept for one of its shape
                after it, of another size or form, or for a smaller one inside
                it) has as many components (or either is gray: the luma
                alone), whether its pixels, resampled to the part's size, are
                its context, and if they are, the kernel (since version 64
                then whether they go through a tone curve, and if they do,
                each component's knots, as above); then, in the image
                kept, how many times (1, 2, 4 or 8) its pixels are reduced
                (version 9). Where the image kept is not of the part's shape,
                first whether the part takes a rectangle of it, and if it
                does, the rectangle's place and size in the luma's pixels, as
                differences from the centred one of the part's shape, the
                largest; then as above, of the rectangle (version 58); since
                version 59 the rectangle may be past the image kept's edges,
                around it, up to 4 times its size (a square thumbnail kept
                for the photograph's sizes after it, their centre). Where it
                is of the part's shape and larger both ways, since version
                112 first whether the part takes a rectangle of it, then as
                above (a crop cut off its block lines and saved again), and
                if not, the whole as before
    lossless:   as a JPEG part, the samples in the coefficients' place: for each
                group of components of one size (all of them, or one by one),
                the period of its mosaic (1 to 4: how far along a row the next
                sample of the same colour is), the length of the rows the
                samples are read in (the mosaic's row less it: a half, third
                or quarter of it where one row holds several of the camera's;
                version 5), the low bits zero in every sample, the bits the
                samples use (version 82: then, for a group of all the
                components read in whole rows, where a lossless image kept
                has its form, how many kept images back the one whose last
                rows are above its first is, 0 none, and where the one before
                has its height, whether it is to its left), then the samples
                row by row, each as its
                difference from a prediction (version 4; version 35: with
                predictions on the differences between components; version 36:
                corrected by the mean of its errors in its context; version 37:
                its predictions weighted by their errors at the samples around
                too; version 38: and at the components before at the pixel;
                version 39: two predictions more, from fits of the others;
                version 44: coded about the faster of those fits' prediction,
                the scale widened by its distance from the prediction; version
                46: in a mosaic a learnt fraction of the way, and of the
                distance; version 72: its contexts JPEG-LS's three
                gradients' classes; version 74: on a colour image's
                differences between components, those of the differences;
                version 106: the sample last coded after the same six
                neighbours, of the same colour, a candidate);
                before them, where the lossless image kept has its size,
                whether its samples (and those of the one kept before it) are
                context (version 11), then but for a near-lossless JPEG-LS
                image the offset added to its samples modulo 2^16 while they
                are coded (version 105: 0 but where a sample is above the
                frame's precision, as a damaged image's are; with one, the
                samples of 16 bits), then but with an offset the count of
                the values the samples take, 0 for none, and each value's
                distance from the one before (whether it is the distance
                before; version 107), the samples then coded as their
                values' places among them
    JPEG-LS:    as a lossless image; per scan the side information is the
                padding bits of its last byte and its tail (version 10), and
                at each restart interval's end (version 73) the same; a
                near-lossless one's samples (version 18) each as its steps on
                the lattice T.87's decoder allows there, or in a run whether
                the run ends, without the period, rows and low bits; an
                image with a scan of a MAXVAL below 2^P - 1 (version 76) a
                bit after its header, 1 where it is coded as CharLS codes it
    text:       the length less 1 of the text's bytes, its form (the length of
                its lines, 0 for one line; the spaces or tabs that start the
                lines after the first; the encoding: base64, its URL alphabet,
                hex in lower or upper case, base64 with "\/" for '/', ASCII85
                (version 53), a C array's hex bytes (version 54: its lines'
                length in bytes), DICOM items (version 99: their length in
                bytes, the last's what is left), an HTTP body's chunks
                (version 114: their number, then each one's length less 1, the
                last's to the text's end or past it, cut short); what ends its
                lines (HTTP chunks: the case of their lengths' hex digits);
                whether
                base64 is padded, ASCII85's four zero bytes 'z'; the column
                ASCII85's or the array's first line starts at; the array's
                digits' case, whether a space follows its commas within a line
                and at a line's end, whether a comma follows its last byte),
                then those bytes as parts (raw bytes and images, as above); the
                decompressor writes the text from them (version 13)
  CRC-32 of the input
  (the coder's flush leaves off the 0xFF bytes it ends with)
choices (version 117)                  where 0x04, the last byte first, so that they are
                                       read from the archive's end back (before
                                       version 150 after the six bytes above, in
                                       order): the number of the run's states that
                                       have a trial (1 to 4: the run's, its chroma
                                       state, the second band's, that one's chroma
                                       state; from version 125 1 to 5, the run's Cr
                                       state's fifth; from version 137 1 to 7, the
                                       third and fourth luma bands' sixth and
                                       seventh); for each, its trials' count (in 7-bit
                                       groups) and a byte a trial: bits 0 to 2 the set
                                       each family took (ac, ed, dc; 1 komla-jpeg's),
                                       3 whether the later planes of its index keep
                                       them, 4 to 6 whether each family's other set
                                       codes after it in that state

"PJPG" 0x97 0x00                       a stored archive: the input as it is, then its
                                       CRC-32 (little-endian); pjpg c writes one when the
                                       coded archive would be more than 10 bytes longer

"PJPG" 0x97 0x80                       a segmented archive (version 14): an input of
                                       8 MB or more, cut into N segments of n / 16
                                       bytes, 4 MB at least (since the release after
                                       version 149 64 MB at most), each cut at the first
                                       image (or image in text) that starts after
                                       that, else there unless an image holds it
                                       (version 114's compressor: before the DICOM
                                       item's tag or HTTP chunk's line just before
                                       the image; version 126's: a segment's bytes
                                       fewer where they take more work than twice
                                       the input's over 16, each 64 KB that looks
                                       random counted as 1/64 of its bytes; since
                                       the release after version 135, an input of
                                       256 KB or more also cut so with 128 KB for
                                       4 MB, where no two images of one picture are
                                       on either side of a cut)
  N                                    4 bytes, little-endian
  N times: the segment's length, its archive's length
                                       8 bytes each, little-endian
  the N archives                       each a whole archive (level 3 or stored) of its
                                       segment; since version 111 a segment's image may
                                       take an earlier image of the segments before it
                                       (earlier: the bytes back from the next part to
                                       its end counted in the whole output)

"PJPG" 0x97 0x40                       an archive made with -r RAW (version 79)
  RAW's length, its CRC-32             8 and 4 bytes, little-endian
  M                                    4 bytes: the archives after (a segmented
                                       archive's N, else 1)
  M times: its share of RAW            8 bytes each, little-endian, in order
  the archive                          as made without -r (level 3, or segmented of
                                       level 3 ones), each level 3 archive's level byte
                                       0x43 (0x63 with -b): the bytes of raw parts, of
                                       APPn and COM payloads (but an ICC profile's) and
                                       of gaps and tails are not coded but its share of
                                       RAW's, in order; never stored

"PJPG" 0x97 0x10                       an archive with copies (version 104): an input of
                                       64 KB or more in which runs of 32 KB or more
                                       repeat bytes before them, each cut so that an
                                       image (or image in text) is in it whole or not
                                       at all (or a JPEG image's scans whole, from a
                                       segment of its headers on), coded without those
                                       runs
  M, the input's length                in 7-bit groups, the low first, the top bit of
                                       each byte set where another follows
  the input's CRC-32                   4 bytes, little-endian
  M times: the bytes from the end of the run before (or the input's start) to the
  run, the run's length, how far before it the bytes it repeats are
                                       in 7-bit groups each
  the archive                          as made of the input less the runs (level 3,
                                       segmented, -r or stored); pjpg c stores the
                                       input instead where this would be more than
                                       10 bytes longer than it (never with -r)

"PJPG" 0x97 0x08                       an archive of SQLite databases (version 115): an
                                       input holding databases (where "SQLite format
                                       3" and a NUL start a header SQLite writes)
                                       whose payloads overflow their cells into chains
                                       of pages, coded with each chain's bytes after
                                       its cell's, in place of the number of its first
                                       page, and its pages' numbers left out (of an
                                       index's chain, only where it holds a JPEG
                                       image's start)
  T, the input's length                in 7-bit groups, as above
  the input's CRC-32                   4 bytes, little-endian
  the archive                          as made of the input so changed, the table of
                                       T bytes after it (with copies, level 3,
                                       segmented, -r or stored; pjpg c stores the
                                       input instead as above)
  the table                            the number of databases; each one's distance
                                       from the end of the one before (the first's
                                       from the input's start), its page size (the
                                       power of 2 less 9), the bytes reserved at each
                                       page's end, its pages, its chains; each
                                       chain's place (from the database's start, else
                                       from 4 bytes after the place of the chain
                                       before it), its length less 1, then its pages
                                       in runs of consecutive numbers: the run's
                                       first's difference from the number after the
                                       run before (the database's first run's, from
                                       2) as 2v or -2v-1, the run's length less 1;
                                       numbers in 7-bit groups

"PJPG" 0x97 0x04                       an archive of Ogg pages (version 116): an input
                                       holding Ogg pages (where "OggS" and a 0 start
                                       one, each right after the one before) whose
                                       packets that hold a JPEG image's start go on in
                                       other pages, coded without those pages' headers
  T, the input's length                in 7-bit groups, as above
  the input's CRC-32                   4 bytes, little-endian
  the archive                          as made of the input less the headers, the
                                       table of T bytes after it (with SQLite
                                       databases' chains, copies, level 3, segmented,
                                       -r or stored; pjpg c stores the input instead
                                       as above)
  the table                            the number of runs (of headers taken out of
                                       pages each right after the one before); each
                                       run's place (of the page before its first
                                       header) from the end of the run before (its
                                       last page's end; the first's from the input's
                                       start), its headers less 1; each header's type
                                       less its lowest bit, plus 1 where its granule
                                       position is not -1 (then the position, 8
                                       bytes, little-endian), its lacing values'
                                       count, how many of them start it as 255, the
                                       others (bytes); numbers in 7-bit groups
```

`pjpg d` reads archives of versions 100 to 151 (version 101's archive made without `-b` is
version 100's but for its version byte, version 104's without copies version 103's, version 105's, 106's, 107's
and 108's without lossless images version 104's, 105's, 106's and 107's, version 110's without
earlier images' parts version 109's, version 111's without segments version 110's, version
112's in which no image follows an image kept as pixels of its shape and larger version 111's,
version 113's in which no image's headers hold an Exif block with no TIFF structure version
112's, version 114's with no image in a text taking an earlier image or taken by a later one,
nor a text of HTTP chunks, version 113's, version 115's of an input with no SQLite database's
chains version 114's, version 116's of an input with no Ogg page's header taken out version
115's, version 117's with no trial version 116's, and version 127's in which no cut image nor
one with gaps takes an earlier image version 126's, and version 128's in which no image that
takes the kept image's blocks moved is split version 127's, and version 150's with no trial
version 149's) and no older: it names an older archive's version and stops; version 150's pjpg
(commit 07209c6) reads versions 100 to 150, version 149's (commit 87a4744) versions 100 to 149,
version 127's (commit 60f9aa3) versions 100 to 127,
version 126's pjpg (commit cca61b3) reads versions 100 to 126, version
116's pjpg (commit 6c649b5) reads versions 100 to 116,
version 115's pjpg (commit 92c14f2) reads versions 100 to 115, version 114's pjpg (commit
f468aaa) reads versions 100 to 114, version 113's (commit 9f3842b) versions 100 to 113,
version 112's (commit 3d0c896) reads versions 100 to 112, version 111's (commit ae869f7) reads
versions 100 to 111, version 110's (commit 7912044) versions 100 to 110, version 109's (commit
5374f39) versions 100 to 109, version 108's (commit 652e571) versions 100 to 108, version
107's (commit 1067d3e) versions 100 to 107, version 106's (commit 4c15217) versions 100 to
106, version 105's (commit 5f2c536) versions 100 to 105, version 104's (commit d0c5d02)
versions 100 to 104, version 103's (commit 34e3ea7) versions 100 to 103, version 102's (commit
d00e4aa) versions 100 to 102, version 101's (commit 4c07b59) versions 101 and 100, version
100's (commit 69f3faa) version 100, version 99's (commit 87469b6) version 99, version 98's
(commit 897cb54) version 98, version 97's (commit 8f74834) version 97, version 96's (commit
6190fc7) version 96, version 95's (commit a0ce8f8) version 95, version 94's (commit 0ef5a5d)
version 94, version 93's (commit 37d9106) version 93, version 92's (commit 279eca8) version
92, version 91's (commit dcea8f5) version 91, version 90's (commit a020baa) version 90,
version 89's (commit f48eb49) version 89, version 88's (commit 2df9d5e) reads version 88,
version 87's (commit 2e06270) version 87, version 86's (commit f9f7ec5) version 86, version
85's (commit fc6565c) version 85, version 84's (commit b226755) version 84, version 83's
(commit 21594fd) version 83, version 82's (commit 53e21f1) version 82, version 81's (commit
26d609c) version 81, version 80's (commit b9aced3) version 80, version 79's (commit 51716b5)
versions 79 and 78 (an archive it made without `-r` is version 78's but for its version byte),
version 78's pjpg (commit 09bbe65) reads version 78, version 77's (commit da4c088) version 77,
version 76's (commit d1297ab) version 76, version 75's (commit 904a252) version 75, version
74's (commit 3162ba2) version 74, version 73's (commit 91e082c) version 73, version 72's
(commit c928cd9) version 72, version 71's (commit 110002e) version 71, version 70's (commit
9ead184) version 70, and version 69's (commit 48f21bb) reads versions 1 to 69 (version 1:
pjpg's before 12-bit, arithmetic coding, shifted coefficients and nested images, and it has
neither of the last two; version 2: before cut images; version 3: before lossless images;
version 4: before Motion JPEG frames and a lossless image's rows, which it reads as the
mosaic's rows; version 5: before an image's tables were given, whose images that do not define
a table take 1s for it; version 6: before parts continued earlier ones; version 7: before
images took the image before as context; version 8: before images took one of another size as
context; version 9: before JPEG-LS images; version 10: before lossless images took the frame
before as context; version 11: before cut JPEG-LS images; version 12: before base64 and hex
text; version 13: before segmented archives; version 14: before the second set of value
contexts; version 15: before that set was tried only in planes quantized finely; version 16:
before a sequence's frames were learnt by both sets; version 17: before near-lossless JPEG-LS
images; version 18: before images were coded transposed; version 19: before DNL images;
version 20: before cut arithmetic-coded images; version 21: before gaps; version 22: before
gaps ended where the data resynchronises; version 23: before refinement scans' gaps did;
version 24: before such a gap resumed with the DC predictions the image gives, rather than 0;
version 25: before scan headers were named; version 26: before fill bytes before restart
markers were recoded and 16-bit quantization tables named; version 27: before ICC profiles'
curves and tables were coded as differences; version 28: before the model's trained start;
version 29: before known ICC profiles were coded against a dictionary of them; version 30:
before Apple's Display P3 was among them; version 31: before an input with XMP started the
match model with XMP's boilerplate; version 32: before an ICC profile's ID was computed;
version 33: before an input with an unknown profile started the match model with the known
ones; version 34: before the lossless model predicted on the differences between components;
version 35: before it corrected its prediction by the mean of its errors in its context;
version 36: before its blend weighted its predictions by their errors at the samples around;
version 37: before it took their errors at the components before at the pixel, and a mosaic's
at its colour's row above; version 38: before it took two predictions more, from fits of the
others; version 39: before a JPEG image's predictions' errors at the blocks around were taken;
version 40: before they were scaled by the block's own; version 41: before the edges' and the
DC's blends weighed their predictions by their errors' fourth powers; version 42: before an
edge value's centre moved toward the blend, a DC value's to the fit's prediction, and the fits
forgot at a rate by set; version 43: before a lossless residual's centre was the faster
stacking fit's prediction, and a luma interior value's distance contexts took the fit's
prediction; version 44: before the value families' and the fits' start was learnt again;
version 45: before a mosaic's residual's centre moved a learnt fraction of the way to that
fit's prediction; version 46: before a nested image that its segment's end cuts short was
recoded; version 47: before an image of more than 2^22 blocks was; version 48: before an image
took the one before of other quantization tables as context, or its pixels through a tone
curve; version 49: before the image kept moved tile by tile; version 50: before a JPEG image's
DC took the medians of its boundary pixels' predictions, a chroma DC's fit the luma's DC
differences, and chroma contexts the luma at the chroma's resolution unscaled; version 51:
before a scan's restart interval could be another than its DRI's; version 52: before ASCII85
text; version 53: before a C array's hex bytes; version 54: before an image kept was turned or
cut to the next one's frame; version 55: before a gray image took the luma of a colour one
kept before it; version 56: before an image of the kept one's shape that no transform gave its
frame took that one's pixels; version 57: before an image of another shape took a rectangle of
it; version 58: before that rectangle could be past its edges; version 59: before a part of 16
times the blocks of the one before started the fits' sums again; version 60: before an ICC
profile's 16-bit grid took the residuals of the grid before of its shape; version 61: before a
nested image that goes on in the APP11 segments after its own was recoded; version 62: before
an image in an XMP packet's base64 text was recoded; version 63: before an image kept,
resampled, went through a tone curve; version 64: before an image whose coefficients are those
of the image kept was copied; version 65: before a luma edge value's context took the two
values before it on its edge; version 66: before an edge's count's contexts took the interior
beside it, the side block's and the other component's counts; version 67: before an edge's
count's and values' contexts took the interior's extent along the edge and an interior value's
the block's orientation so far; version 68: before a DC's contexts took which side of its
prediction the DCs around are).

One model state and one coder run through the whole archive (each segment's); every value the model codes is
a function of what it coded before, so the decoder repeats the encoder's steps. Both start
the byte model's match model with the same bytes: EXIF's openings and a JPEG header as the
IJG library writes one, with the standard Huffman tables, so that an image coded as bytes
(cut short, damaged) is matched from its start. For an input whose first megabyte holds XMP
(version 32), a bit says so and `metaprime.inc`'s text follows: XMP's boilerplate (its
packets' wrappers, namespaces, properties' names in both of its forms, Camera Raw's
settings), so that a photograph's packet costs some 340 to 710 bytes less (a small image
with a 6,970-byte packet 1,461 bytes instead of 2,135). From version 98 both also run five
typical headers through the byte model before the first byte, nothing coded (an Adobe image's,
a small JFIF one, a grey one, a progressive one and a JFIF one as libjpeg writes it), so
that its counters and mixers start knowing a header's bytes; from version 109 only for an
input that holds a JPEG's start (FF D8 FF, or base64, hex, ASCII85 or a C array's text of
it), a bit after the size class saying so, since for other bytes it cost time (the pages it
reaches) and size.

## Tests

| Script | Checks |
|---|---|
| `make test CORPUS=DIR` or `test/rt.sh PJPG FILE...` | round trip; with `REF=OTHER`, the same archive from a second build |
| `./mk.sh check FILE...` | tuning, release and plain builds write the same archives |
| `test/damage.py archive PJPG FILE...` | every byte of the archive damaged (three bit flips) and cut: decoding fails without output, or restores the input |
| `test/damage.py input PJPG FILE...` | damaged JPEGs (flips, cuts, insertions) round-trip |
| `python3 -I test/stream.py PJPG JPEG...` | the input read and the output written while the run goes: archives of every frame, kinds of OUT (new, there already, a link, several names, a device), IN and RAW by pipes and as standard input, IN written to or cut short during the run, failed writes, signals and kills at any time (OUT as it was, no file left), damaged archives, memory, first output and reads from the disk on a large input, also with a copy in it, `-s`, `-y`, `t` and by a pipe |
| `make san` | `./pjpg-san` (GCC, ASan and UBSan) for the two above; run with `ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0:intercept_memcpy=0` (the coroutines copy their stacks) |
| `make nofp` | `./pjpg-nofp`, built with GCC's `-mgeneral-regs-only`, which refuses any floating-point or vector code; it must write the same archives |
| `python3 -I test/thumb.py PJPG A.jpg DIR [JPEG...]` | `-thumb`'s pictures against exact reductions by numpy: sizes, samplings, orientations, sheets, thumbnails and previews taken or not counted, damage, the option's forms; the JPEGs named after them too, and their archives the same without it (Pillow, numpy) |
| `python3 -I test/planes.py FILE...` | the coefficient planes pjpg captures equal those komla-jpeg decodes (`test/kjplanes.cpp`): corpus 46 the same, 6 komla-jpeg does not decode |
| `python3 -I test/trace.py FILE...` | the predictions, block by block, against komla-jpeg -3 (reference fits; images of one image and one stripe): corpus at least 99.85 % equal, the rest off by 1 or 2 (pjpg's integer DCT and fit outputs) |
| `test/mkcorpus.py SRC.jpg DIR` | a corpus of variants of one photograph (Pillow), the cases around images (Motion JPEG frames and a TIFF's JPEG strips among them), and five lossless images (RGB, a camera's Bayer mosaic, 16-bit grey with a point transform and restarts, a Canon sRAW's YCbCr with Y sampled 2x1, the Bayer mosaic cut short) |
| `python3 -I test/mkll.py KODAK DIR` | the 14 lossless images that the lossless family's trained start is learnt from (version 108), made from the even Kodak images: lossless JPEG and, with CharLS, JPEG-LS |
| `python3 -I test/mksynth.py DIR` | seven images drawn at whole pixels (text, a terminal's text, a bar chart), whose glyphs' blocks repeat: version 85's and 86's flags |
| `test/tabcheck.cpp` | `tables.inc` against its definition |

## Files

`PLAN.md` section 2 lists every file; section 16 lists where the implementation departs from
the plan.
