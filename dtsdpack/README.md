# dtsdpack

dtsdpack is a lossless compressor for the core of a DTS stream, given the lossless audio it was
coded from. A DTS-HD Master Audio stream carries a lossy DTS core and a lossless extension (XLL);
decoded, the extension gives back the encoder's input exactly. dtsdpack codes the core against that
audio: nearly every quantization index, scale factor, ADPCM predictor, high-frequency vector, LFE
sample and bit allocation of the core is what the DTS encoder makes of that audio, so what is left
to code is where the encoder chose otherwise. Decompression, with the same WAV, restores the core
stream byte for byte.

The core of `s.2.dts` (4 minutes 25 seconds of 5.1 at 1509 kbps; 50008260 bytes) compresses to
76356 bytes (0.15%); without its audio, dtsdpack's model gets 62.25% and `xz -9e` 88.21%.

The core substream's extensions are coded too: XCH (6.1's back centre) and XXCH (7.1's other
channels) as more channels, X96 (DTS 96/24's 24-48 kHz band and the core's residuals) as subbands
of its own. A 96 kHz stream's core is the lower half of a 64-band analysis of its audio, so a WAV at
twice the core's rate is analysed that way: DTS-HD MA 96 kHz cores go to 0.7-5.8%, where nothing
lined up before.

The core comes from [dtssplit](../dtssplit) (`prefix.dtsc`) or from any DTS stream, its bits in
16-bit words big-endian (the core's own), little-endian, or 14 bits a word as a DTS CD's are (DTS
in a WAV file: below); the WAV is the stream decoded, for instance by FFmpeg:

```
ffmpeg -i in.dts -c:a pcm_s24le in_full.wav
dtssplit c in.dts in
dtsdpack c in.dtsc in_full.wav in.dtsd
```

## Usage

```
dtsdpack c [options] input.dtsc input.wav [heights.wav] output.dtsd
dtsdpack d [options] input.dtsd input.wav [heights.wav] output.dtsc
```

- `c` compresses the core stream against the WAV, `d` decompresses it with the same WAV.
- `heights.wav` (since format 155) is a DTS:X stream's heights, dtssplit's `prefix.x.wav` (Lh, Rh,
  Lhr and Rhr), for a WAV of its 7.1 bed with them out: as the WAV is read, each is added into its
  L, R, Lsr or Rsr (FL, FR, BL, BR) at -3 dB, times 23170/32768 rounded, which makes the stream's
  7.1 decode again (below). A WAV that has them in, as FFmpeg's 7.1 decode has, takes none. Without
  one, a 7.1.4 WAV (12 channels, FL, FR, FC, LFE, BL, BR, SL, SR, TFL, TFR, TBL, TBR: FFmpeg's
  master branch's decode of a DTS:X stream, the bed less the heights) has its own last four added
  back the same way. `d` takes the same one.
- `-v` (with `c`) decompresses the output afterwards and compares it with the input.
- `-s` (with `c`) shows the input and output size of each kind of syntax element, and how much of
  the core the audio predicted.
- `-q` turns off the statistics and the progress line.
- `-p` shows the progress line even where stderr is not a terminal.
- `-9` (with `c`) is the model's level, and `-8` the same model with its families' parameters
  tuned on a DTS:X encoder's stream (the Cymatics one, below). Without either, `c` takes `-8`
  where the binding mixes two WAV channels, one with a gain before the mix (that encoder's
  downmix of the back surrounds), else `-9`; `d` takes the level from the file.

The core stream's input and output can be `-` for stdin and stdout, except with `-v`, which reads
the files again; the WAVs are read once from their start, so they can be pipes too (one input from
stdin at most). But `c` lines a stream that starts quiet for longer than 21.8 s (at 48 kHz; 10.9 s
for a 96 or 192 kHz WAV) up with its WAV only where it can read on and back (below): files, not
pipes. The WAV can be any PCM WAV of 16, 24 or 32 bits (RIFF or RF64): FFmpeg's 24-bit decode, or
its 32-bit one (a 24-bit decode in 32 bits).

A WAV that doesn't line up with the core, or isn't a WAV, isn't an error: the core is then coded by
the model alone (`s.2.dts`'s as 62.25% of its size), and the summary line says why. `d` checks that
its WAV is the one `c` had: its format, its size and the CRC of its first 64 KB are in the header
(and the heights WAV's, where one was added).

```
$ dtsdpack c -s s2.dtsc s2_full.wav s2.dtsd
s2.dtsc: 50008260 -> 76356 bytes (0.15%, -9); 24855 frames, 24855 packed; 0 bytes between frames; 5 channels and the LFE against the WAV (offset 512, correlation 1.0000)
  bytes                             input     packed
  bytes kept as bytes                   0          3    0.00%
  headers, container              1059444         32    0.00%
  side information                2521040      36249    1.44%
  bit allocations                 2174812       4467    0.21%
  scale factors                   3512740      15273    0.43%
  subband samples                40631706      20299    0.05%
  bits after the subframes         108518          0    0.00%
  total                          50008260      76323    0.15%
  the audio's indexes: 99.92% of the samples; the audio's scale factors: 99.09%
  the bit allocations' staircases: 95.53% of the ABITS, right in 99.57% of them
  the encoders' allocation table: 94.32% of the ABITS, right in 99.57% of them
  the encoder's searches on the audio: 99.76% of the ADPCM predictors; HF VQ: 92.36% of the groups, 93.04% of the vectors in them
  the binding: core channel 0 = WAV 2; core channel 1 = WAV 0; core channel 2 = WAV 1; core channel 3 = WAV 4; core channel 4 = WAV 5; LFE = WAV 3
```

(`-s`'s byte counts are the coder's estimate of its decisions' costs: for `s.2.dts`, 33 bytes short
of what it writes, 211 before format 103's coder took a decision's share of the range exactly (in
`rc.inc`); before format 102 they took a probability by its top 12 bits, which put its subband
samples at 22802 bytes.) Where stderr is a terminal, or with `-p`, a call shows what the audio is
and a progress line, as [ac3pack](../ac3pack) does.

Exit codes:

| Code | Meaning |
|---|---|
| 0 | OK |
| 1 | usage |
| 2 | input can't be read |
| 3 | output can't be written |
| 4 | not a dtsdpack file, damaged data, or not the WAV it was compressed with (`d`) |
| 5 | `-v` found a difference, out of memory, a level this build lacks, or an internal error |

## Results

| Stream | Core | dtsdpack | Without the WAV | `xz -9e` |
|---|---:|---:|---:|---:|
| `s.2.dts` (5.1, 1509 kbps, 4:25) | 50008260 | 76356 (0.15%) | 62.25% | 88.21% |
| its first 3 MB (6.8 s) | 1275608 | 3470 (0.27%) | | |
| 3 MB from its middle (5.7 s) | 1068372 | 4615 (0.43%) | | |
| FFmpeg's `master_audio_7.1_24bit.dts` (12.5 s) | 2358064 | 2585 (0.11%) | | |

Compressing the whole of `s.2.dts`'s core takes 78 seconds (0.6 MB of core a second; 71 in format
95, 38 before the HF VQ's sampling of format 93, below) and 42 MB of memory, decompressing it 80
seconds and 34 MB, on one thread of a 2.1 GHz Xeon (a virtual machine; each figure here the median
of runs one at a time; from one set of runs to the next, 10% either way, and the host's own speed
wanders by a third; on an earlier 2.3 GHz host, before format 84, it took 22 seconds each way). The
rows were all in the tuning sets (below; the whole of `s.2.dts` since the HF VQ groups' scores were
learned), and `s.2.dts` in what the HF VQ groups' scores and the ADPCM predictors' codewords were
learned from. A 96 kHz stream's 64-band analysis and X96's searches cost more: `96-24.dts`'s core
(1.9 MB) compresses in 4.6 seconds (413 KB of core a second; 4.2 before format 104's calibrations)
and decompresses in 4.3 (435 KB). The decoded WAVs' searches cost too; every other stream below goes
at 550 KB of core a second or more both ways (FFmpeg's encodes, where its encoder is made again,
less: below; `padded.dts`, whose searches run on every value since format 149, 439 KB a second
compressing, 445 decompressing). The short samples below (7 frames, the 96 kHz and XBR ones 14; 7
and 14 KB) take 10 to 41 ms each way at best, 322 to 806 KB a second (FATE's XCH and X96 ones the
slowest, compressing; the best of 25 runs: this host's speed varies by a quarter from run to run,
and by their medians those two compress at 262 and 260 KB a second, decompress at 302): some
milliseconds of a run are the same for any stream (starting, the WAV's header and start, the
alignment, the WAV's continuation past its end, the kernel mapping the 2400 pages the model
touches), and the searches run on every value of a stream's first 2048 (the bit allocation search's
first 512; since format 148 every 8th of them where it has been right 24 times fewer than the first
guess, as on FATE's samples, X96's from its 256th where no more often), which is all of theirs.

FFmpeg's small DTS-HD MA samples (`xll_*`, 7 frames each) round-trip too:

| Sample | Core | dtsdpack | The core is |
|---|---:|---:|---|
| `xll_51_24_48_768` | 7168 | 282 (3.93%) | the WAV's 5.1 |
| `xll_71_24_48_768_0` | 7168 | 263 (3.67%) | a downmix of its 7.1: every channel at -3 dB, each surround its side and rear surround |
| `xll_71_24_48_768_1` | 7168 | 285 (3.98%) | the same, the rear surrounds' sign inverted |
| `xll_xch_61_24_48_768` | 7168 | 543 (7.58%) | its 6.1's 5.1, the back centre in the surrounds at about -3 dB; and in the XCH extension, the back centre |
| `xll_71_24_96_768` | 7168 | 239 (3.33%) | the 96 kHz WAV's 64-band analysis's lower half, a downmix as the 48 kHz one's |
| `xll_51_16_192_768_1` | 7168 | 216 (3.01%) | the 64-band analysis's lower half of the 192 kHz WAV's lower frequency band, as DTS-HD MA's XLL makes it (below) |
| `xll_51_16_192_768_0` | 7168 | 192 (2.68%) | the same (the same WAV, another core) |

Before the downmixes were found, the 7.1 and 6.1 ones went to 36-38%: only 3 of their core's
channels lined up with a WAV channel, and those at the wrong gain in the 7.1 ones. With its XCH
extension kept as bytes (about 140 of each frame's 1024), the 6.1 one went to 26.79%; before the
64-band analysis, the 96 kHz one to 42.16%. The 192 kHz ones went to 48% until their WAV was
decimated by 2, the 96 kHz signal's 64-band analysis then lining up with their cores as a 96 kHz
stream's does with its WAV's; by a lowpass (format 32, a sinc at 40 kHz, its centre where a least
squares fit put it), to 23%, their indexes the audio's 83% of the time. But DTS-HD MA's XLL codes a
192 kHz stream's audio as two frequency bands at 96 kHz, which its decoder puts together by lifting
steps (FFmpeg's `assemble_freq_bands()`, by `ff_dca_xll_band_coeff`), and the encoder's core is
the lower band's 64-band analysis's lower half. So the WAV goes back into those bands exactly
(format 67, `wav.inc`): its even samples are the upper band, its odd ones from the 15th the lower
band from 7 before its first, and the decoder's steps are undone in reverse, from the stream's
start as its decoder runs them, at the stream's own resolution (the samples' common trailing 0
bits: a 16-bit stream's decoded to 24 bits, 8; the binding keeps it; at 24 bits they make 1470
bytes of the first; read on past a quiet start, 4 MB at a time, until 2^16 samples that aren't 0
have come, to 256 MB: where the first 4 MB were silent it was 0, and at 0 the first sample comes
out 4.3 times bigger; with 300 silent frames before it, 1616 bytes then, 852 after; 629 in
format 131, 609 in format 132), the lower band saturating at 24 bits as the encoders' does. Their
indexes are then the audio's 99.5% of the time, their scale factors 99.8% (from 66%), and their
cores 78% and 80% smaller.

Streams of FFmpeg's samples site (`samples.ffmpeg.org/A-codecs/DTS/dts/`, some 5 MB pieces of
longer ones) and FATE's `dts_es.dts`, their cores against FFmpeg's decodes (lossless for DTS-HD MA,
lossy for the others: the decoder's output, which the core's indexes are mostly the re-analysis
of, and whose values the scale factor and bit allocation searches find their scale factors and bit
allocations in):

| Stream | Core | dtsdpack | The core is |
|---|---:|---:|---|
| `96-24.dts` (DTS 96/24, 5.1, 20 s) | 1888194 | 28168 (1.49%) | the 96 kHz decode's 64-band analysis's lower half (99.79% of its indexes, 95.98% before X96's residuals were taken from its top subbands, below); its X96 extension, 12% of each frame, the upper half and the residuals (99.94%) |
| `Master Audio 5.0 96khz.dts` | 1768548 | 3464 (0.20%) | the 96 kHz WAV's 64-band analysis's lower half (99.82%) |
| `Master Audio 7.1.dts` | 1945604 | 4102 (0.21%) | a downmix of its 7.1 |
| `3-1.dts` (DTS-HD MA 3.1) | 2782596 | 3779 (0.14%) | its 3.1 |
| `ES 6.1 16bit.dts` (DTS-ES, XCH) | 5233800 | 1927 (0.04%) | 6.1 by XCH, decoded (1.39% before the bit allocation search) |
| FATE's `dts_es.dts` (DTS-ES, XCH) | 503000 | 1491 (0.30%) | the same (1.95%) |
| `open bitrate.dts` (stereo, open rate) | 5242416 | 609 (0.01%) | decoded (99.99% of the indexes, 99.99% of the scale factors, 99.82% of the bit allocations, 99.99% of the HF VQ groups, 99.82% of the ADPCM predictors; 30.85% before the binding's fit stopped trusting silent subbands at fine steps, below, 2.19% before the scale factor search, and 0.85% before the bit allocation search) |
| `padded.dts` (5.1, 1509 kbps, its frames padded to 2048 bytes, 72 s) | 13756416 | 128443 (0.93%) | decoded (99.15% of the indexes, 99.09% before format 151; 98.16% of the scale factors, 97.19% before format 198, 69.52% before format 149; the bit allocation search taken in 62.8% of the ABITS, right in 95.5%, before format 150 in 35.0%, right in 85.4%: below); its first 340 frames, 5% of them, under -66 dBFS and many of their steps under the 24-bit WAV's LSB, took 61% of its indexes' bytes before format 151 |

A DTS:X stream, `Nigel_Stanford_Cymatics_DTS-X.dts` (5:27; a 5.1 core at 1509 kbps beside DTS-HD
MA's XLL, whose 7.1 bed FFmpeg decodes, and the DTS:X objects' data, which
[dtssplit](../dtssplit) keeps apart), against that decode:

| Stream | Core | dtsdpack | The core is |
|---|---:|---:|---|
| `Nigel_Stanford_Cymatics_DTS-X.dts` | 61758340 | 60631 (0.10%) | the bed's 5.1 downmix, every channel at -3 dB, each surround its side and back surround, the back's samples first times 32767/32768, rounded (at level -8, below; 60720 before format 175's signs, 60907 before format 140's LFE fixed filters at its downmix's gain and -8's hit and smp retuned, 61161 before format 139's LFE hit flags by the predictions' agreement, 61287 before format 131's retunes, 61830 before format 130's -8, 61943 before format 129's retunes, 62024 before format 128's sid retune, 67327 before format 127's LFE error fits, 76800 before format 125's transients, 89909 before format 124's allocation table for its encoder, 92266 before format 123's LFE predictions by class, 179247 before format 122's gains before the mix, below; 184951 before format 117's changes for this encoder's LFE) |

Its surrounds' subband samples were 80 KB of its 180, their bottom subband 36 KB, missed 9% of the
time, the more the louder: what seemed something more in the core than in the bed (white, in time
and across the two surrounds) was the encoder's gain. It put the WAV's channels 4 and 5 (FFmpeg's
back left and right) into the core's surrounds times 32767/32768, a Q15 unity's, each sample rounded
to the nearest integer, then mixed them at the downmix table's 0.707092 with channels 6 and 7. A
sample under 2^14 comes out of that as it was, so where those channels are quiet the table's gain
alone makes the same indexes, and where they are loud it misses. Format 122's binding has each mixed
WAV channel's gain before the mix (below): the core's indexes are the audio's 99.90% of the time
(99.67% before), its subband samples 15 KB of 92; the surrounds' miss as rarely as the fronts'
(0.021-0.026% of them in frames 8000-13999; the centre's 0.039%, its excess in the subbands next to
12 kHz and in its bottom one at ABITS 20-21, hundreds of steps out: the encoder's arithmetic against
loud bass). The bit allocations were 27 KB, the staircases' first guesses taken and missing 1.8% of
them, over all the channels and subbands, the centre's in runs of subframes (neither the last ABITS
as a guess there, nor a shift of each channel's own in the subframe, helped). Yet its encoder
allocates by the DTS-HD MA encoders' table (below): of 8.2 million pairs of a subframe's channels in
a band, 102 have ABITS out of order with their energies and 102 the same ABITS further apart than
its step in the table; with a level for each subframe and an offset for each band, fitted
afterwards, it makes all but 0.10% of them. But its bottom five bands lie 18, 15, 12, 9 and 6 dB
below the rest, where `s.2.dts`'s encoder's lie 18, 15, 12, 7.5 and 4.5 dB below: the table missed
its bands 3 and 4, so the staircases' guesses were taken. Since format 124 that is a third shape:
the table's guesses taken for 95.7% of its ABITS, right in 98.75% of them, its bit allocations 16 KB
and its core 78723 bytes. And at a loud onset its level rises 8 to 23 doublings from a subframe to
the next (37 times), where the budget's level could move 8: it now reaches 32 where the bits meet
the frame's only past 8, the table right in 99.13%, the bit allocations 14 KB (the first channel of
a subframe, the centre, guessed before the subframe's ABITS have moved the level, missed most: 2.2%
of its first guesses, the surrounds' 0.7-0.9%). But the budget left out a transient's second scale
factor, so that the level lay low in subframes with many transients, and this encoder takes
transients from subband 20 up too, where none were expected: since format 125, 5.9 KB, the table
right in 99.55% (below). The HF VQ indexes are 27 KB, their misses in the top subband: 15-16% of the
centre's and the surrounds' groups and vectors there, which hold little but the encoder's FFT noise,
4.5-6.7% of the fronts'; the model's noise there is as strong as it should be (half as strong or
twice made those frames 0.4% and 1.0% bigger). Its LFE, 17 KB before format 123, 14 KB before format
127 and 8.9 KB now, is a fixed filter of the WAV's LFE, rounded up, but at its quietest: one of 64
taps at 6 kHz fitted to half of those frames makes the louder three quarters of the other half's
values to 0.37 steps RMS (81% of them exactly; with 64 ms of the past, 0.32 and 90%), the quietest
quarter, whose steps are about a twentieth of the WAV's unit, to 2 steps; the other channels' low
end explains none of it. The model's best prediction was the value 85.2% of the time over the
stream, one of its twelve 98.2%: format 123 takes the one best for the best's sign and size (below),
88.6%; its fit with 31 ms of the past, or whether its two best agree as a context, made 10-40 bytes
of difference. The fits err as a line by sign: the values are some 0.7% bigger than their
predictions, and those near 0 a sixth of a step nearer it; format 127 takes each prediction less a
fit of that (below), 93.8%.

The 7.1 bed has the DTS:X stream's heights in it, each in the channel under it at -3 dB (L, R, Lsr
and Rsr with Lh, Rh, Lhr and Rhr times 23170/32768, rounded: [dtssplit](../dtssplit) takes them out
of its WAV again), and without them it packs smaller: FLAC (`-compression_level 5`) takes FFmpeg's
7.1 decode to 185462834 bytes, the bed less the heights to 169242780 (8.7% smaller) and the heights
themselves, dtssplit's `prefix.x.wav`, to 98128482, so a store of the audio would keep the bed
without them. Against that bed the core is 27924292 bytes (45.2%), its L, R and surrounds missing
the heights; since format 155 the heights' WAV can follow the WAV (`dtsdpack c cym.dtsc bed.wav
cym.x.wav cym.dtsd`), each height added back into its channel as the WAV is read, and the core is
60730 bytes, the decode's 60720 and the heights' WAV's size and CRC. FFmpeg's releases (to 9.1)
decode such a stream's 7.1 bed, its master branch 7.1.4 (its `parse_x_heights()`): the bed less the
heights, as dtssplit's WAV has its channels, then the heights; dtsdpack adds a 7.1.4 WAV's own
heights back the same way, and the core against one made so from the bed less the heights and
`prefix.x.wav` is 60720 bytes (14653732 before). (A WAV that has the heights in already, as the
releases' 7.1 decode does, would have them twice: 25224008 bytes.) dtssplit's own `prefix.wav` can't
be the WAV, heights or not: its channels coded against the core hold their residuals (here all but
the rear surrounds, which hold the bed's audio less the heights, exactly), which only the core makes
audio again.

FATE's `dtsx_7.1.4_24bit.dts`, two frames of another DTS:X stream (7.1.4), is a cut, it seems: as
with eight frames cut from the middle of the Cymatics stream, FFmpeg decodes its first frame as the
core alone (the back surrounds silent, the core's channels at their own level), the rest as the
bed, the core's channels at -3 dB of it. Its core (4024 bytes) lined up with nothing until the
binding left out the blocks whose windows pass the WAV's end (below): 3274 bytes before, 2406
after (2432 in format 132, below); the Cymatics cut's core (16096 bytes) 12528 before, 3835 after
(3831 in format 122).

No stream at hand has XXCH in its core substream: FATE's XXCH samples (`xxch_71_24_48_2046`,
`xbr_xxch_71_24_48_3840`, `x96_xxch_71_24_96_3840`, 7 frames each) have it in their extension
substreams. Their XXCH frames moved into their core frames after the subframes (EXT_AUDIO set,
EXT_AUDIO_ID 6), the extension substream dropped, make core-substream XXCH streams that FFmpeg
decodes as 7.1; dtsdpack round-trips them against those decodes (11.73%, 10.95%, 8.92%; 15.80%,
17.58% and 14.44% before a twin channel's fields went by the earlier one's, below; the first two
21.64% and 22.63% before the binding stopped taking a gain a clipped decode's fit makes). Their
signal is a silent frame, then white noise near full scale; the decoder undoes XXCH's downmix
pre-scaling (every core channel times 1.41), so the decodes clip, and only partly line up with
any core (their own cores against their core-only decodes, which don't clip, make 18.91%).

FATE's other DTS samples (`dcadec-suite`'s; 7 frames each, the 96 kHz ones 14) round-trip too,
against FFmpeg's decodes of the whole streams. Their signal is the same noise near full scale, and
their decodes clip too (0.3-1.2% of the samples):

| Stream | Core | dtsdpack |
|---|---:|---:|
| `core_51_24_48_768_0`, `_1` (5.1) | 7168 | 1363 (19.02%), 1339 (18.68%) |
| `xch_61_24_48_768` (6.1 by XCH) | 7168 | 1394 (19.45%) |
| `x96_51_24_96_1509` (X96) | 14084 | 2617 (18.58%) |
| `x96_xch_61_24_96_3840` | 14084 | 1927 (13.68%) |
| `xbr_51_24_48_3840`, `xbr_xch_61_24_48_3840` (XBR: its residuals in the decode) | 14084 | 1575 (11.18%), 1986 (14.10%) |
| `xll_x96_51_24_96_1509` (DTS-HD MA, X96) | 14084 | 1291 (9.17%) |

Streams FFmpeg's encoder made (`ffmpeg -c:a dca -strict -2`), against FFmpeg's decodes: their
choices are FFmpeg's own (`libavcodec/dcaenc.c`). Its bit allocations go by each subband's peak
against a masking curve of its own, at the noise level its search finds for the frame's bits; since
format 135 the model makes them again from the WAV as FFmpeg's encoder computes them (`ffenc.inc`,
below), and they are the core's 97.1-98.7% of the time (the model's staircases', 80-89%). Its scale
factors are the least whose range at the subband's ABITS holds the subband's peak, 3 to 14 entries
under the RMS rule's at its fine steps, which since format 133 the scale factor search goes down to,
and since format 135 each one's first guess is the likeliest of four, that rule on the decode's peak
among them (since format 137 the likeliest at that rule's size and the model's distance from it,
below); its code books for each frame's indexes (each channel's for each ABITS: the DTS encoders'
are the same for the whole stream) those that code the values the cheapest, which since format 134
the model codes after the values, by that rule, and since format 135 its bit allocations' books too
(since format 138 the first frame's too, by a flag where they are the rule's: before, the frames
after went by the frames before, and the first frame without FFmpeg's encoder made again); and its
decodes' LFE, which their decimation makes 89-91% of, the model binds since format 134 by its
decimation corrected as a decoded WAV's, and predicts since format 135 by FFmpeg's decoder's
interpolation undone exactly, its scale factors since format 136 by the lattice the WAV's LFE fits
(below). Their bit allocations took 83.3 KB in format 134 and take 5.7 KB, their scale factors 24.4
KB, 8.4 KB in format 136 and 1.7 KB, their LFE 6.0 KB, 0.3 KB in format 135 and 70 bytes; what is
left is mostly the indexes that the decodes don't give back (the first 3 MB's 7.1 KB of 8.8, `open
bitrate.dts`'s encode's 9.8 KB of 10.9), at steps under the WAV's unit, which its rounding hides
(since format 142 their hit flags by how near the boundary they lie against that unit: below).
Making FFmpeg's encoder's choices again takes some time, less since format 137: these cores compress
at 472-1292 KB a second and decompress at 548-1352 in format 142 (format 141 at 494-1304 and
558-1385 in the same runs, the 7-frame samples above at 339 and 380 at the least), the slowest the
768 kbps one, whose frames are half the bytes for the same work (earlier, on the host as it was,
511-1331 and 590-1453, format 137 at 516-1365 and 591-1405 in the same runs, where the 7-frame
samples above go at 449 and 565 at the least; on the host as it was when those went at 484 and 591,
format 134, which doesn't make them, at 566-1320 and 597-1447, and format 136's arithmetic at
432-1156 and 506-1221):

| FFmpeg's encode | Core | dtsdpack | format 141 | format 137 | format 134 |
|---|---:|---:|---:|---:|---:|
| `s.2.dts`'s first 3 MB as decoded (5.1, 1509 kbps, 6.8 s) | 1275608 | 8840 (0.69%) | 9255 | 9386 | 26484 |
| 3 MB from its middle (5.7 s) | 1068372 | 1376 (0.13%) | 1405 | 1514 | 10051 |
| its first 3 MB at 768 kbps | 649216 | 1304 (0.20%) | 1326 | 1390 | 11263 |
| `open bitrate.dts`'s first 20 s as decoded (stereo, 768 kbps) | 1920000 | 10891 (0.57%) | 11188 | 11403 | 23362 |
| a minute of 5.1 shaped noise, its surrounds silent to 30 s (above) | 10597500 | 4588 (0.04%) | 4590 | 4667 | 65358 |

Against the WAV that was FFmpeg's encoder's input, not a decode, the model makes nearly all of an
encode again since format 138: each index as the encoder quantizes the value its transform makes
from that WAV, the LFE by its decimation, as FFmpeg 6.1's encoder does it (its history the input's
last channel's, a sample late), and the scale factors by its rule (below). What is left is the first
frames' (the switches are learned) and a few bits a frame:

| FFmpeg's encode, against its input | Core | dtsdpack | format 137 |
|---|---:|---:|---:|
| `s.2.dts`'s first 3 MB as decoded (5.1, 1509 kbps, 6.8 s) | 1275608 | 173 (0.014%) | 25838 |
| 3 MB from its middle (5.7 s) | 1068372 | 176 (0.016%) | 7495 |
| its first 3 MB at 768 kbps | 649216 | 170 (0.026%) | 11052 |
| `open bitrate.dts`'s first 20 s as decoded (stereo, 768 kbps) | 1920000 | 169 (0.009%) | 9340 |
| 10 s of that one's decode as 16 bits, encoded at FFmpeg's default (1411 kbps) | 1767192 | 136 (0.008%) | 162307 |

FFmpeg's default 16-bit decode of that last one takes 380173 bytes, 445344 in format 137: where
FFmpeg's quantization of the decode's values has been the core's index more often than the model's
prediction where the two differ, it is the prediction (`-s`: "the audio's indexes: 55.45% of the
samples", 39.37% before); its decodes of the 24-bit WAVs' encodes, 16-bit too, take 0.02% less, and
since format 142 1.8% less again (1102817 bytes to 1083123, the five above), their hit flags by how
near the boundary the decode's values lie against the WAV's LSB (below).

Its 24-bit decode took 432519 bytes in format 142, 51.6 KB more than the 16-bit one, which is the
same decode rounded: rounding takes the encode's noise away wherever it lies under half a 16-bit
step, and gives back the encoder's input there (94.6% of the samples, every one in the blocks below
-38 dBFS). So since format 143, where the WAV has more than 16 bits, FFmpeg's transform is made again
from the WAV rounded to 16 bits as well, and an index goes by its quantization of that where it has
been the core's twice as often as that of the WAV as it is, plus 64, the counts halved at
4096 as the signal goes quiet and loud (halved at 2^16, 10% bigger; counted by the subframe's level
too, 0.16% smaller); it is made no more where it has been right less than a quarter as often
(FFmpeg's 24-bit decodes of the 24-bit WAVs' encodes the same bytes and as fast): 334657 bytes, 22.6%
less, and faster to compress (1400 KB a second from 1252), there being fewer misses to code.
And since format 144, where the counts halved at 2^16 say the rounded one as a rule, the transform
not taken gives the other candidate, the alternative, where the two differ: 322932 bytes, 3.5% less
again (by the quickly halved counts alone, FFmpeg's decodes of the 24-bit WAVs' encodes up to 19
bytes bigger); 321616 since format 168's retune of the decoded WAVs' families (below).

A stream whose words are packed otherwise (below) was all bytes between frames until format 145,
kept as bytes; now its frames are unpacked and coded as the core's own are. FFmpeg's samples of DTS
in a WAV file, against their decodes by FFmpeg at 24 bits:

| Sample | Its words | Stream | dtsdpack | format 145 | Before |
|---|---|---:|---:|---:|---:|
| `dtswavsample14.wav` (5.1, 44.1 kHz, 1953 frames, the last cut) | 14 bits each, little-endian | 8000000 | 40778 (0.51%) | 65338 | 7266433 (90.83%) |
| `Fire__VooDoo_Studio_30_sec.wav` (a DTS CD's, 5.1, 44.1 kHz) | the same | 5156908 | 7431 (0.14%) | 16791 | 4680858 (90.77%) |
| `dtswavsample16.wav` (5.1, 48 kHz, each frame padded to 2048 bytes) | 16 bits, little-endian | 47966252 | 37210 (0.08%) | 188826 | 44772325 (93.34%) |

And a stream packed any of the four ways compresses to the same bytes as in the core's own words
(six of the sets' streams, packed so by a script: s.2's head, `96-24.dts`, `ES 6.1 16bit.dts`,
open bitrate's FFmpeg encode, FATE's XCH sample and a cut one).

## How it works

### The stream

The core stream is cut into core frames and the bytes between them, as dtssplit and
[dts2tsv](../dts2tsv) cut it. Each frame is parsed into its record (`syntax.inc`: dts2tsv's walk of
the core, down to every subband sample's quantization index), written back as bits right away and
compared with the frame: if they match, the record is coded; if not, or the frame doesn't parse,
the frame is kept as bytes, and so is everything between frames, so any input round-trips. The same
walk that reads a frame's bits and writes them is, at record level, what codes and decodes the
record: the model (`model.inc`) is its IO, so the two directions can't drift apart.

A stream may have its 16-bit words little-endian (DTS in a WAV at 48 kHz, its bytes swapped), or 14
bits of it in each word, the word's top 2 bits copies of its bit 13 so that played as PCM the
stream is no louder than 14 bits (a DTS CD's, DTS in a WAV at 44.1 kHz: little-endian there,
big-endian too), as FFmpeg reads them all (`pack.inc`). The stream's packing is its first frame's;
a frame packed so is unpacked into the core's own bytes, which are coded, and packed back as it
was. Where packing those bytes again doesn't make the frame's (a word's top bits not those copies,
or the bits past the frame's in its last 14-bit word, or the byte after an odd-sized frame's in its
last 16-bit word, not 0), the frame is kept as bytes, its blocks counted as a frame's.

The extension the frame's header names (EXT_AUDIO_ID), after the core's subframes, is found as
FFmpeg finds it: its sync word at a 4-byte boundary, searched for back from the frame's end; XCH's
and X96's frame size the distance to the end, XXCH's frame header's CRC right. Then it is parsed
into the record as FFmpeg parses it:

- **XCH** (6.1's back centre): its coding header and subframes are the core's syntax for one more
  channel (without an LFE, in the core's subsubframes).
- **XXCH** (7.1's other channels, one channel set as FFmpeg has it): a frame header (the speaker
  masks' size, the core's mask), a channel set header (its channels' speaker mask, the downmix
  coefficients of those the core's channels have embedded), then the core's syntax for its
  channels, a joint channel numbered from its own; the headers' reserved bits and CRCs, and the bits
  after its subframes, are bits of the record.
- **X96** (DTS 96/24): its own syntax, from FFmpeg's `parse_x96_frame()`: each channel's subbands
  from a first one (27 in the streams seen: the core's residuals) to 64, one scale factor each, a bit
  allocation that is 0 for none (the decoder's noise), 1 for VQ (a 16-sample vector each two
  subsubframes) or the quantizer's ABITS + 1, coded as differences by the quantization index books;
  joint intensity for whole channels' upper bands.

XCH's and XXCH's channels are channels after the core's, which the model codes as it codes the
core's, against the WAV; X96's subbands the model codes against the WAV's 64-band analysis (below).
What is left is the bits from the subframes to the extension's sync word (the zeros to the next
4-byte boundary; in X96's stream, a 16-bit word before it too) and the bits after it. Those are
coded as the bytes of the frame they end in, against the last frame's at the same places from the
end: the encoders' patterns go by the frame's 32-bit words (`open bitrate.dts`'s frames end in 1s to
a 32-bit boundary, or 2 short of it, or none, then a 0 word; `ES 6.1 16bit.dts`'s XCH sync word
comes after one of a few hundred 16-bit words, 0x5A5A the most), which made `Master Audio 7.1.dts`
10% smaller. Whether they are all 0, and how many of their last bytes are, are coded by their bits
to the next 32-bit boundary, the fill's odds going by them (`open bitrate.dts` 14% smaller), and the
bits after the subframes by whether the last ones ended in more than 31 0s too: `open bitrate.dts`'s
are 1s, 0 to 10 of them, then 0s, and how many 1s goes by how many 0s the last frame's had (5.3%
smaller). Where the frame has auxiliary data (AUXF), the bits after the subframes are its byte
count, 0s to a 32-bit boundary, its sync word and the data, which an encoder repeats frame after
frame: those bytes go against the last frame's from that boundary, where the data is, not from the
end (`Master Audio 7.1.dts`'s sit 24 or 28 bytes from it: 3.8% smaller). Even so, such a frame's
bits cost a bit or two, more where the fill's size changes. So a tail of 8 bytes or more the same as
one of the last 32 of its kind and size that weren't all 0 (the auxiliary data's are a few, one by
the fill's size) is that one, coded as which, the last first (`Master Audio 7.1.dts` 4.0% smaller,
`Master Audio 5.0 96khz.dts` 2.0%). Where the fill's size changes, the tail is offered as each of
the last 2 with one of its first 4 runs of 0s longer or shorter by their sizes' difference, a flag
each (a field of their own; after a stream's first 4 tries, only while that has been the tail in an
eighth of them): the 7-frame `xll` samples up to 5.2% smaller, `Master Audio 5.0 96khz.dts` 0.8%,
FATE's `core_51_24_48_768_1` 1.1%. `ES 6.1 16bit.dts`'s encoder leaves the bits before the XCH sync
word as an earlier frame had them at the same place: those words are what its frame buffers held (of
a ring of 8: 850 of its 2600 frames' are what one of the 8 frames before has there, 568 of them the
frame 8 before; another 316 a copy of the XCH data started a few bytes early), and the bits before
those bytes, the rest of the core's last byte, are 0. So those bits are first offered as each of the
last 8 frames' bytes at their place, the bits before them 0 (8 back, then 1 to 7; the frames' bytes
kept as they are coded), a flag each where they aren't 0 or one already offered (its core 11.5%
smaller; the other streams' no different). Where the extension doesn't parse, its bytes are the bits
after the subframes again.

Those buffers make the rest of those bits too (format 65). The encoders write a frame over the one 8
frames before, and only its own bits: the core's, 0s to the next 16-bit boundary where an extension
follows, the extension's from its sync word; then, after the last of them, the words to the frame's
end as 0s. So the bits before the sync word are 0s to that boundary, then what the frame 8 before
had there (`ES 6.1 16bit.dts`'s in 2592 frames of its 2600, `96-24.dts`'s, before X96's, in 930 of
938: but for the first 8 frames, all of them). The bits after the subframes are what it had there up
to the next 32-bit boundary, then 0s; or, where the last frame's subframes ran past that boundary,
all 0s (every frame's of `open bitrate.dts`, `3-1.dts` and `master_audio_7.1_24bit.dts` but their
first 8: `open bitrate.dts`'s 1s are the end of the frame 8 before's DSYNC). And where the
subframes end at a 4-byte boundary, the sync word comes a whole word later (`ES 6.1 16bit.dts`'s in
99 frames of 99; FATE's `dts_es.dts`'s in none of 7). So the bits before the sync word are offered
as each frame before's with the bits to the 16-bit boundary 0, then with those of the core's last
byte; XGAP goes by whether the subframes end at a 4-byte boundary (there, as the last one there, at
first a word; else none); and where there is a frame 8 before and no auxiliary data, the zero flag
of the bits after the subframes goes by which of those the rule makes them (all 0s; the frame 8
before's, which are 0s; or not), and where it makes them the frame 8 before's, a flag says whether
they are (a field of its own). `open bitrate.dts`'s bits after the subframes go from 971 bytes to
10, its core 42% smaller; `ES 6.1 16bit.dts`'s before the sync word and XGAP from 1064 to 46, its
core 26%; `3-1.dts`'s after the subframes 149 to 12 (3.0%), `master_audio_7.1_24bit.dts`'s 140 to 11
(3.7%); `96-24.dts`'s before X96's sync word 106 to 6 (0.3%); FATE's `dts_es.dts` is 2 bytes bigger.

### The audio

The encoder's input is the WAV. `anal.inc` computes what the encoder computed from it, in integers
(64- and 128-bit), so that compression and decompression agree everywhere:

- **The subband samples**: the encoder's 32-band analysis filterbank (FFmpeg's `dcaenc`'s transform,
  with the core's prototype filter: FILTS 0 the non-perfect one), the window of block t ending at
  sample 32 t + 512 of the WAV, in the decoder's units (its gain, 2). Quantized by the core's own
  step sizes, scale factors and ADPCM predictions (round to nearest, halves away from zero), they
  give 99.9% of the core's indexes. Where an index isn't the audio's, it is nearly always the one on
  the other side of the rounding boundary, and the nearer the boundary, the likelier: the encoder's
  arithmetic errs by about its signal's level. So whether an index is the audio's is coded by how
  near the boundary the audio's value lies, in steps and in the channel's loudest subband's RMS
  (log2, 16 buckets each), and by the subband's recent misses (of its last 8: 0, 1-3, 4-6, more;
  0, 1, 2, more before format 74) and its channel's (of its last 32: 0, 1-2, 3-7, more; 0, 1, 2-3,
  more before), from adaptive counts straight to the range coder (18-bit probabilities since format
  103, 15 before: the families' are 12). The channel's say 32 times sooner when the WAV has stopped
  being what the encoder had, as in the frames after a cut stream's start (its decoder's state not
  the encoder's), where nearly all of a channel's indexes miss by a step for a while, and in its
  last frame (with them, `3-1.dts`'s core 6.8% smaller, 29% of that in its first six frames and 40%
  in its last, `s.2.dts`'s first 3 MB 6.2%, FATE's XXCH samples 4-5%, the whole `s.2.dts` 0.24%;
  four of the 7-frame samples 9-14 bytes bigger, their counts split). A lossless WAV's go by the
  channel's level at the sample (the root of all its subband samples' squares) instead of its
  loudest subband's: the encoder's arithmetic errs by about all its signal there (held out, 3.6%
  fewer bits for the decisions of `s.2.dts`'s first 3 MB; its core 1.2% smaller). The encoder's
  arithmetic errs more in some subbands than in others, the same ones through a stream (`s.2.dts`'s
  encoder's: those beside the multiples of 3 kHz, 15 and 16 most, then 23, 24, 7 and 8, where an
  index this near the boundary misses 3 to 15 times as often as in subband 5; no direction to it,
  from the subbands beside it, its mirror, its neighbours in time or its own value): the nearness is
  against the level times the subband's error's scale, learned as the stream goes in quarter
  doublings from 2^-2.5 (2^-2.25 in formats 69 to 72: most streams' end up from 2^-0.75 to
  2^-3.75, a decoded WAV's near 2^-0.75; from 1, a short stream's were still on their way down at
  its end: `s.2.dts`'s first 1.2 MB 0.3% smaller), a step where the subband's misses since its last
  have strayed from those its counts expected by more than 1.25 times their root, and only where
  the channel's last 32 missed 3 times or fewer (`s.2.dts`'s core 3.8% smaller, its subband samples
  28.9 KB to 24.4; its first 3 MB 2.0%, `3-1.dts` 1.1%, the other lossless WAVs' 0.4-0.7%,
  `96-24.dts`'s 0.3%, the 7-frame samples within 4 bytes; 0.75% slower). Since format 79, where the
  WAV is at the core's rate, each subband's starts where the lossless WAVs' end on average: 2^-1 to
  2^-2 next to the multiples of 6 kHz (subbands 7-8, 15-16 and 23-24), 2^-3 to 2^-4 elsewhere, the
  same in `s.2.dts`'s, `Master Audio 7.1.dts`'s, `master_audio_7.1_24bit.dts`'s and `3-1.dts`'s,
  three encoders'; back to 2^-2.5 at the least where the scale factor search's rule first holds, a
  decoded WAV's (the short streams 0.1% smaller, `master_audio_7.1_24bit.dts`'s core 0.7%).
  Those subbands are where the encoder's FFT errs most (format 82): its cosine modulation runs
  through a 16-point FFT, subbands 2k and 31 - 2k its bin k, whose rounding errs by the values on a
  bin's path, and those are bin 0's (subbands 0 and 31, where the signal mostly is) for the most
  stages in bin 8 (subbands 15 and 16), then in 4 and 12 (7, 8, 23, 24), then in 2, 6, 10 and 14
  (3, 4, 11, 12, 19, 20, 27, 28): 72% of `s.2.dts`'s indexes' bytes were theirs. Where the bottom
  subband has 90% of the level, a miss's boundary lies within a few 2^-23 of the bottom subband's
  value of the audio's value (subbands 1 to 4 within 1, 11, 12, 19 and 20 within 3, 7 and 8 within
  4, 23 and 24 within 6, 15 and 16 within 12), within less where subband 1 (an odd bin) has it, and
  part of it is a bias: subband 7's misses lie 0 to 3 of those below their boundary, 8's 0 to 4
  above (none from any other subband, from the samples before or after, or where subband 1 or 2
  has the level). So a lossless WAV's subband sample is the analysis's plus m 2^-25 of the bottom
  subband's at the same sample, m from -12 to 12 for each subband: the m that would have made the
  audio's indexes clearly more often (by 8 of the indexes some m could change, the counts halved
  each 16384), from where the encoders' lie at the core's rate (subband 7's -7, 8's 5, 15's -4,
  16's 4, 23's -1, 24's 2, 3's -1, 4's 1, the same signs in `s.2.dts`'s, `Master Audio 7.1.dts`'s,
  `master_audio_7.1_24bit.dts`'s and `3-1.dts`'s), otherwise from 0. And at the core's rate the
  nearness is against the level along the subband's FFT path, as the HF VQ margins are (below): the
  root of a fifth of the sum of the 16 bins' energies, of those that share its bin's first stage,
  its first two, its first three, and its own (by stage 1, 2, 4 and 8 times, as the values grow,
  0.1% bigger; 1, 4, 16 and 64 times, 0.6%). `s.2.dts`'s core 0.94% smaller (the bias 0.65%, the
  nearness 0.14%, the margins 0.1%), its first 3 MB 1.0%, `3-1.dts`'s 0.6%, `Master Audio 7.1.dts`'s
  0.2%, five of the 7-frame samples 1 to 5 bytes bigger; a lossless WAV 5% slower to compress. A
  decoded WAV's misses are the lattice's, not the arithmetic's, and keep the loudest subband's; but
  not for their hit cells since format 142: a decoder rounds its output to the WAV's resolution,
  which errs by the same through the stream, more than its arithmetic does by the level, and
  against the level a 16-bit decode's quiet subbands' error scales ran down to their floor, 2^-8,
  and stayed there (subbands 22-23 of FFmpeg's 16-bit decode of the first 3 MB above, 2-3 and 16-18
  of its middle's, 19-21 of its encode of `open bitrate.dts`'s). So a decoded WAV's hit cells' nearness is
  against 2^21 of its LSBs (16 bits: 256 of the core's units), its scales then ending at 2^-4 to
  2^0.25, and its families' (nl) against the level floored at 2^19: FFmpeg's 16-bit decodes of its
  encodes (above) 1.8% smaller, its 24-bit ones 2.4%, `96-24.dts`'s core 11 bytes, FATE's XXCH and
  XBR samples' 2-10; the decodes that do better against the level, four of FATE's 7-frame samples',
  `dts_es.dts`'s, `ES 6.1 16bit.dts`'s and `open bitrate.dts`'s (all 24-bit), 2-18 bytes bigger.
  Against the level plus 2^K LSBs, the 16-bit decodes were smallest at K = 20-21, the 24-bit ones
  at 21-23; the level at the sample added, as a lossless WAV's (above), took at most 23 bytes off
  the 24-bit ones; the X96 indexes the same either way. Each
  nearness is a doubling's bucket, and within one the miss rate changes several times over; so
  (format 71) a flag's
  probability is the geometric mean of the rates of the cells either side of where its two
  nearnesses lie, each by how near (in 16ths of a doubling, its log2's fraction by the 4 bits after
  the top one; log2 and 2^x by tables made in integers alone), and the flag counts in each of them
  by its weight. And a cell's counts are halved at 128 flags, a row's at 2^14, where they were at
  2^18: the encoder's arithmetic errs by more or less than the level says as the signal goes.
  `s.2.dts`'s core 1.1% smaller (0.4% of that the halving; its subband samples 2.3%, and its scale
  factors 2.4%, their nearness by the subbands' error scales, which learn from these probabilities);
  the other lossless WAVs 0.5-2.8%, FATE's samples 1.0-3.0%, the other decoded WAVs 0.05-0.4%; 2%
  slower. And (format 72) a cell's counts are kept twice, halved at 64 flags and at 2^18, its rate
  the geometric mean of the two; after a subband's error scale has taken 16 steps, a step takes its
  misses 2 times the root of those expected astray, not 1.25, so that a long stream's scales stray
  less (`s.2.dts`'s core 0.13% smaller, `96-24.dts`'s 0.11%, FATE's samples 0.06-0.25%; four
  lossless WAVs and `open bitrate.dts` 1-3 bytes bigger). And (format 73) the faster counts halved
  at 16 flags, with a prior of one flag at the row's rate rather than two, the rows at 2^12, the
  error scales from 2^-2.5 and surer after 8 steps: FATE's samples 0.5-1.6% smaller, the lossless
  WAVs up to 0.7% (`s.2.dts`'s core 0.06%; `master_audio_7.1_24bit.dts` 2 bytes bigger),
  `96-24.dts`'s 0.04% bigger. And (format 80) where a channel coded before missed at the same
  subband's same sample (the core's channels' samples of a subsubframe go channel by channel), the
  channels miss together where the WAV isn't what the encoder had or a decoder's values aren't the
  core's: in 3 MB from `s.2.dts`'s middle, cut from it, a sample missed 0.11% of the time where no
  channel before had, 20% where one had, 85% where two; in a lossless WAV as it goes, where they are
  the channels' near ties, which the nearness already has, 0.09% and 0.5%. So such a sample's hit
  flag has cells of its own, counted always and taken while they have coded those flags in fewer
  bits than the others, by 4 bits and a 32nd (the others then not counting them): the short streams
  0.2% smaller, `master_audio_7.1_24bit.dts`'s core 1.8%, the 7-frame XLL samples with XCH and X96
  2-3%, `s.2.dts`'s the same. And (format 104) the flag's probability is then calibrated: by its
  log2 in halves, the misses each half's flags were expected to make and those they made, the
  probability times their ratio (each with a prior of 2), in two tables, one halved at 4 misses (32
  until format 106) and one at 4096, and of the fast one's, the slow one's and their mean, the one
  whose flags have cost the least so far: the cells' rates, from counts that start empty, aren't
  how often their flags miss (the regression set 0.16% smaller, with the families' cap's fourth
  bin, below, 12 bytes of that; FATE's samples 0.4-1.8%, the 7-frame XLL ones 0.4-1.0%, `s.2.dts`'s
  core 0.10%; `dts_es.dts`'s 0.17% bigger; one table, halved at 1024 misses, 0.08% smaller; since
  format 106, with the cells' prior 2 rows' worth, not 1, the regression set 0.06% smaller again,
  FATE's samples up to 1.1%, the calibration set 0.11%; since format 107 by whole log2s, the same
  tables for subbands with ADPCM prediction and without, the fast one's prior a miss: the short
  streams 22 bytes smaller, `s.2.dts`'s 5). And (format 108) what is calibrated is the cells' rates
  mixed, not their mean: its log2 the sum of the fast counts' rates' log2 (their mean's over the
  cells, by how near), the slow ones', the rows' and 1, each times a weight learned as the flags go
  (from 1/2, 1/2, 0 and 0, by the gradient of each flag's cost), the weight the sum of one for the
  mean's whole log2 and one for that in the subband: the regression set's short streams 0.13%
  smaller (`96-24.dts`'s core 0.18%, FATE's XBR and XXCH sample 0.6%), `s.2.dts`'s 3 bytes bigger
  (the subbands' weights 37 bytes of it, the rows' rates 15). Some decoded WAVs' bottom subband
  isn't the core's values but a filter of them, as if the decode had been high-passed
  (`96-24.dts`'s and `ES 6.1 16bit.dts`'s, whose indexes there were the audio's 94.5% and 99.7% of
  the time): the decode less the core's value is fitted, by least squares (the LFE's fit, below:
  every channel's together, refitted each 64 samples), on the core's last 16 values there, the
  decode's present one, its last 8 and its next 12 in the subframe (0 past it: `ES 6.1 16bit.dts`'s
  core 2.1% smaller, `96-24.dts`'s 0.3%), and the decode less the fit's is the audio's value where
  its index has been the core's more often than the decode's own (98.9% and 99.9% of those indexes,
  the cores 2.3% and 3.4% smaller; a lossless WAV's gains nothing). Since format 203 the fit has the
  decode's next 12 values past the subframe too (the WAV's analysis there, as the subframe's own),
  and the present one where the channel takes its binding's second pair of gains (0 elsewhere). The
  decoder's synthesis and the analysis together make the decode the core's values plus 7.0e-5 of
  them, 4.1e-5 of those 10 either side and less of the rest (FFmpeg's decodes of `padded.dts` and
  `dtswavsample14.wav` alike), more than a step where the bottom subband is loud and finely
  quantized: in `padded.dts`'s frames 4000-6000 (ABITS 20-24) its indexes there missed 21-33% of the
  time, 21.5 KB of its 119 KB, the next values cut at the subframe's end doubling the fit's error
  (0.88 steps RMS to 2.0, by least squares on them); and its binding's two pairs of gains (32767 and
  32768 32768ths), switching, differ by 2^-15, another step RMS there. With their WAVs, the 36 runs
  448753 bytes to 394527 (12.1%: `dtswavsample14.wav` 24.9%, `padded.dts` 18.4% (the gains' term
  4.7% of it), `ES 6.1 16bit.dts` 2.7%, `96-24.dts` 0.7%; `dtswavsample16.wav` 19 bytes bigger);
  without them the same. The next 16, 53 bytes bigger in all. By 60 runs paired with format 202's
  build, FATE's XCH and X96 samples with their WAVs 1.7% and 2.1% more time decompressing (12 more
  analyses a subframe, and past the WAV's end its continuation fitted for every channel), `padded.dts`
  as fast (29-30 seconds each way); by the medians of 15 runs interleaved with it, twice, every sample
  of the check list over 300 KB/s both ways, the least the DTS:X sample with its WAV compressing, 344
  (format 202's build 343). Since format 204 subbands 1 to 3 go the same way, by a fit of their own
  (all channels' and those subbands' together), of symmetric terms, as the joint response is: the
  decode's present value, the sums of its values 2, 4, ..., 12 either side, those of the bottom
  subband's 8 and 10 either side (where that one is loud, 1.7e-6 of its values reach subbands 1 and
  2 at 8 either side: in `padded.dts`'s frames 4000-6000 their indexes missed 1-4% of the time, the
  fit's error there 0.017 steps RMS, 0.25 without those terms), and the second gains' term; only
  where the value and a 32nd of the bottom subband's come to 4 steps or more (its part elsewhere
  under a 20th of a step), and taken where it has been the index more often than the decode's own
  by 16 (by 4, 87 bytes smaller in all, but FATE's X96 sample with its lossless WAV 11 bytes
  bigger). And the lookahead's analyses, every band the subframe's take, are the next subframe's
  first ones where made the same way (the same values: 16 analyses a subframe again, not 28), and
  stop at the WAV's end (0s past it), whose continuation, fitted for every channel, took 1.4% of the
  instructions of FATE's XCH sample with its WAV decompressing (5 bytes bigger in all). With
  their WAVs, the 36 runs 394527 bytes to 388757 (1.5%, abd's retune, below, 1395 of it: Fire 2.2%,
  `padded.dts` 2.6%, `dtswavsample14.wav` 1.0%, `dtswavsample16.wav` 0.4%; FATE's `dts_es.dts`'s
  24-bit decode 2 bytes bigger); without them the same. By 60 runs paired with format 203's build,
  as fast (FATE's X96 sample with its WAV 0.5% less time decompressing); by the medians of 15 runs
  interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the least the
  DTS:X sample without its WAV, 345 compressing and 346 decompressing. Since format 206 the scale
  factor, bit allocation and transient searches see subbands 0 to 3 less those fits' corrections
  too, where the fits have been the index more often than the decode's own by 64, the subframe's
  own values in place of the decoded ones before each (its side information comes before its
  samples): with their WAVs, the 36 runs 376190 bytes to 369755 (1.7%: `dtswavsample16.wav` 4.5%,
  `ES 6.1 16bit.dts` 3.9%, `padded.dts` 2.6%, `dtswavsample14.wav` 0.8%; none bigger); without them
  the same. By 4 and 16, as the indexes take them, 154 bytes smaller still, but FATE's XCH sample
  with its WAV 36 bytes bigger. As fast as format 205 (by 60 runs paired with its build, within
  0.8%); by the medians of 15 runs interleaved with it, twice, every sample of the check list over
  300 KB/s both ways, the least the DTS:X sample with its WAV compressing, 333 (format 205's build
  332). Since format 207 those searches' ADPCM history (the 4 values before
  the subframe) is the last subframe's corrected values too, and the ADPCM predictor search sees
  the corrected values with it: with their WAVs, the 36 runs 369755 bytes to 367309 (0.7%: `ES 6.1
  16bit.dts` 2.5%, `dtswavsample16.wav` 1.9%, `padded.dts` 0.9%, `96-24.dts` 0.7%; none bigger);
  without them the same (the predictor search's values corrected, its history the audio's, 340
  bytes bigger in all). As fast as format 206 (by 60 runs paired with its build, within 1.2%); by
  the medians of 15 runs interleaved with it, twice, every sample of the check list over 300 KB/s
  both ways, the least the DTS:X sample without its WAV compressing, 329 (format 206's build 334,
  by the same code there). An index that is neither, the
  audio's 4 or more, is coded by whether it lies within 4 of the audio's, then its side (that one's,
  or the other) and its distance in unary; else as its magnitude, from the top bit down, as any
  index is without the WAV (the core 2.1% smaller in all: the 7.1 DTS-HD MA streams' and `3-1.dts`'s
  11%, `96-24.dts`'s 2.6%, `s.2.dts`'s 0.5%). A miss beside a smaller index costs less as its
  magnitude (`96-24.dts`'s, where X96's residuals are in the core's values, 1.6 KB more otherwise).
  Since format 109 one past 4 of the audio's goes as its distance past 4 and its side, where such
  misses' distances have so far taken fewer bits than their magnitudes would have (two for each bit
  of their lengths), else as its magnitude: where a cut stream's WAV ends, its last frame decoded
  alone (below), its misses lie nearer the audio's index than 0 (`Master Audio 7.1.dts`'s core
  2.0% smaller, `Master Audio 5.0 96khz.dts`'s 1.8%, `mid.dtsc` 1.6%, the regression set's short
  streams 0.6%), where FATE's XXCH samples' don't (18-76% bigger by their distances alone).
  The misses beyond the rounding boundary are mostly where the WAV ends: a piece cut from a longer
  stream has its last frame's analysis look past it at the audio that came next (`s.2.dts`'s first 3
  MB's last frame, 718 of its 734). And where the binding wasn't what the encoder had: the
  Cymatics stream's core (above) is its 7.1 bed's downmix, but its surrounds seemed to have
  something more (the core's surrounds less the bed's downmix at about -71 dB at the lowest
  frequencies, no channel of the WAV in it), which was a gain on one of each surround's channels
  before the mix, 32767/32768 with each sample rounded (format 122's gains before the mix, below).
  The surrounds' bottom subband, finely quantized, missed 9% of the time, 70% where that is loud,
  there by an offset that changes slowly. So (format 117) a subband's index is
  also the audio's with the decoded values' running difference from it added (each sample taking
  half of the mean), but for half a step of it, taken where it has been the index more often by 16
  (the counts halved at 256): 20% of those misses where loud, the stream's core 1455 bytes smaller;
  the other streams the same (by 0, the short streams 92 bytes bigger: the noise at `3-1.dts`'s
  start enough to switch).
  Since format 151 a decoded WAV's index where its step lies under the LSB goes by the decoder's
  rounding: the decoder rounds its subband samples to the LSB, so the WAV says the rounded value and
  no more of the index (the audio's value less the decoded one spreads the same, 0.05 LSB in
  `padded.dts`'s quiet start, whichever of the indexes that decode to it is the core's), and the
  audio's index, one of them, is no likelier than the rest. Of those, the one in the place most
  often the core's (counted from the one nearest 0, by how many there are and the value: 0, 1 or
  more) is the first guess where it has been the core's more often than the audio's by 16, the next
  most often the second, nearness 0 (`padded.dts`'s 241632 such indexes the audio's 75.1% of the
  time, the place's 78.9%). Where that isn't taken, the audio's value soft-thresholded toward 0 by c
  N / R (N the noise's mean square: the audio's subband samples less the decoder's, where those lie
  near 0; R the subframe's root mean square), where that has been the index more often than the
  audio's by 16: c 48, nearness 0 and the audio's the second, as where the WAV's rounding loses a
  quiet signal (FATE's core and XCH samples 1.6-3.2% smaller, the XXCH streams made from its samples
  (above) 1.7-3.8%; `x96_xch_61_24_96_3840` 6.0% bigger, its WAV bound only in part); where FFmpeg's
  encoder is made again, c 1.4, about a Laplacian prior's sqrt(2) (its 16-bit decodes' noise is
  their rounding's, apart from the signal), with the threshold's own nearness and other side: those
  decodes 1083008 bytes to 1073569 (nearness 0 made the f1 encode's 0.6% bigger). `padded.dts`'s
  core 2.6% smaller, `dtswavsample16.wav`'s 0.7%, the DTS CD's sample's 0.6%, `dtswavsample14.wav`'s
  0.4%; the lossless WAVs' streams the same.
  Since format 152 the decoded value those places go by is the audio's plus the subband's learned
  offset (the decoded values less the audio's where those lie within 64 of 0, a running mean, each
  sample a 64th of it: `padded.dts`'s bottom subband's audio lies half an LSB under the decoder's in
  its quiet start, the other subbands' none), and with it the places hold for ADPCM subbands too, by
  the decoded residual (the value less the prediction; where that is 0, the side by the audio's
  residual with the offset, the other subbands' still by the audio's value: by the residual
  everywhere `dtswavsample16.wav`'s core 23 bytes bigger). And a 16-bit decode's value is fused with
  a fit of the subband's decoded values (a 4-tap NLMS fit of the last 4) by their noises (the WAV's
  half the noise's mean square learned, the fit's its error's), taken where its index has been the
  core's more often than the one before by 16, nearness 0 and that one the second: the 16-bit
  rounding's noise hides the finer steps, and the fit, of values the decoder has exactly, much of
  it: FFmpeg's encodes' 16-bit decodes 1073569 bytes to 1059977 (1.3%). `dtswavsample14.wav`'s core
  2.2% smaller, `padded.dts`'s 0.27%, the XXCH streams made from FATE's samples 0.4-1.1%, the DTS
  CD's sample's and `dtswavsample16.wav`'s 2 and 5 bytes; the rest the same.
  Since format 154 the fit has the 4 earlier channels' decoded values of the sample in it too, an
  8-tap fit, and the fusion holds for ADPCM subbands too, by the whole value, the prediction taken
  off the fused one: FFmpeg's encodes' 16-bit decodes 1059977 bytes to 1004145 (5.3%; the stereo
  one's 25%, the 5.1 ones' 0.6-1.5%), its 16-bit decodes of `open bitrate.dts` and `padded.dts`
  (their own encoders' streams, with ADPCM subbands) 3.7% and 0.1% smaller, the ADPCM subbands'
  0.15% and 0.02% of it; with those channels' samples either side, or the WAV's next values, in the
  fit too, bigger again, as at a step of 0.03 or 0.08 for 0.05; the rest the same.
  Since format 156 a channel the WAV doesn't bind (every channel, where there is no WAV) has its
  indexes against a fit of its decoded values: each subband's by an 8-tap NLMS fit (at a step of
  0.05) of its last 4 and the 4 earlier channels' of the sample, as the 16-bit decodes' above; where
  the indexes have been nearer the fit's index than 0 by a 20th (the mean distances in steps, a 64th
  of each sample's, after 128 of the subband's samples), an index is coded as its residual from the
  fit's, smp's ql then 1 + the residuals' mean distance in half doublings, nr 15, m1 and m2 the last
  two residuals' lengths. Without their WAVs, `s.2.dts`'s core 35933571 bytes to 33934145 (71.86% of
  it to 67.86%; its first 3 MB 2.5% smaller), `open bitrate.dts`'s 3570247 to 2048075 (its two
  channels nearly the same: 42.6%), `96-24.dts`'s 6.3%, `mid.dtsc` 4.1%, `master audio 7.1
  24bit.dts`'s 3.8%, `Master Audio 7.1.dts`'s 3.0%, `ES 6.1 16bit.dts`'s 1.4%, `dts_es.dts`'s 0.8%,
  `3-1.dts`'s 0.35%; FATE's 7-frame samples, white noise, as before (the warm-up as long as they
  are; without it 1.8% bigger); with the WAV, where every channel is bound, every stream the same
  but for the format's byte. Around those settings: the residual where nearer by any, 0.04% bigger
  in all, by a 10th 0.1%, by a 5th 0.5%; the means by a 32nd 0.02%, by a 16th 0.14%; the fit's step
  0.03 0.06%, 0.02 0.13%; the earlier channels' values of the sample before in the fit too 0.04%;
  without nr's mark 0.15%, without ql's spread 0.12%, without the residuals' lengths 0.02%.
  Since format 157 that fit is by least squares, of the subband's last 16 decoded values and the
  4 earlier channels' of the sample: each sample's values weighed by 1 over its step squared and
  forgotten by 0.995 a sample, the fit made again every 16 samples (by Cholesky's factors, a ridge
  of 10^-5 of the sums' mean diagonal), after 32 samples' warm-up; the residual coded toward the
  fit's own value positive (mirrored where that lies below its index), smp's nr 15 down to 12 as
  that value lies further from its index (under 0.05, 0.12, 0.25 of the residuals' mean distance,
  or more). Without their WAVs, `s.2.dts`'s core 33934145 bytes to 33440051 (67.86% of it to
  66.87%), the 12 no-WAV streams 13807365 to 13659882 (1.07%: `mid.dtsc` 4.5%, `s.2.dts`'s first 3
  MB 2.2%, `master audio 7.1 24bit.dts`'s and `open bitrate.dts`'s 1.6%, `96-24.dts`'s 1.0%,
  FATE's 7-frame samples 2.0-3.0%, `Master Audio 7.1.dts`'s 0.03%); with the WAV, where every
  channel is bound, every stream the same but for the format's byte. A run without the WAV is
  about 14% slower (`mid.dtsc` 880 to 759 KB/s compressing, by the median of 9 runs here). Against
  it: format 156's NLMS fit of the last 32 values at its best step, 0.15, 0.42% bigger; 12 values
  0.10%; refitted every 32 samples 0.04% (every 8, 0.02% smaller, for twice the refits); a ridge
  of 10^-3 0.26%; forgetting by 0.994 or 0.996, within 0.01%; the 7 earlier channels, the same;
  the mean distances against the scale factor 0.03% bigger; this fit's and an NLMS fit's mixed by
  their errors 0.03% smaller, for twice the work; the warm-up of 128 samples, the 7-frame samples
  2.4% bigger.
  Since format 158 such a channel's side information goes by the channel before it in the pass
  too, where that has the field in the subband this subframe and the last: scl's pn says how its
  first scale factor moved (2 or more down, 1, none, 1 up, 2 or more), and the channel's last one
  moved by as much is its prediction where that has been the value more often than the last by 4
  and an 8th; its ABITS, without a first guess, the same way; and where both channels are unbound
  and 95% of their side fields have been the same (of 32 or more), each field is first a flag of
  whether it is that one's, as a bound twin's is. Without their WAVs, the 12 no-WAV streams
  13659882 bytes to 13469575 (1.39%: `open bitrate.dts` 9.3%, its side information, bit
  allocations and scale factors 411622 bytes to 224498; FATE's 7-frame samples 7.6-11.9%, the rest
  within 0.1%; `s.2.dts`'s whole core 727 bytes bigger, 0.002%). The prediction always, the
  others 0.34% bigger (ABITS 0.26%); the flags where 75% have agreed, 0.04%; the band below's
  move as nb, 132 bytes smaller alone, 35 bigger with the rest. Otherwise a channel's side
  information without the WAV goes by its own past alone (below).
  Since format 159 that fit has 24 regressors, the 2 nearest earlier channels' values either side of
  the sample too (where it isn't the first or last of its 8: their blocks lie whole before it),
  refitted every 32 samples rather than 16, which keeps it as fast; its residuals have a family of
  their own, smn (smp's and smd's before), tuned on 9 streams' dumps without their WAVs; and an LFE
  not coded against the audio goes by a least squares fit of its decoded values (each by the 8
  before it, forgetting by 0.99 a value, refitted every 4th), its scale factor coded with its first
  value. Without their WAVs, `s.2.dts`'s core 33440778 bytes to 33185178 (66.87% of it to 66.36%),
  the 12 no-WAV streams 13469575 to 13384188 (0.63%: `96-24.dts`'s 2.0%, `mid.dtsc` 1.25%,
  `s.2.dts`'s first 3 MB 0.80%, the others 0.11-0.69%; FATE's 7-frame samples 0.5-1.5% bigger), the
  55 streams of the check lists 130451895 to 129606865 (0.65%; FFmpeg's encodes at 32 and 44.1 kHz
  0.4-0.5% bigger); of the 12 streams' 0.63%, the regressors 0.16%, the LFE's fit 0.12%, smn's
  tuning 0.38%. With the WAV, of the check lists' 67 runs 56 the same but for the format's byte, 10
  smaller (the 192 kHz WAV's quiet start, whose LFE the binding leaves out, 609 bytes to 395; the
  others by 1-3 bytes) and one as big.
  Since format 160 each decision of such a residual (its length's, the two bits below its top one,
  its sign) has a logistic distribution's probability as smn's outside prediction, which its mixers
  weigh with its counters': the distribution about the fit's value, its scale 0.6 of the residuals'
  mean distance, within the index's range (by itself it codes `mid.dtsc`'s residuals 0.9% smaller
  than smn did, `96-24.dts`'s as small). The spreads follow the subband's step where it changes (by
  the step over the root of its scale factor), and smn's nl is the fit's value against the spread,
  pk whether the nearest earlier channel has no values in the subband. Without their WAVs,
  `s.2.dts`'s core 33185178 bytes to 32939110 (66.36% of it to 65.87%), the 12 no-WAV streams
  13384188 to 13338083 (0.34%: `mid.dtsc` 1.13%, `96-24.dts` 0.66%, the others 0.08-0.60%; FATE's
  7-frame samples 1.3-2.9% bigger), the 55 streams of the check lists 129606865 to 129102621 (0.39%;
  the short ones, of 2.3-6.6 KB, 1.3-5.1% bigger, 1.6 KB in all); of the 12 streams' 0.34%, the
  outside prediction 0.18%, nl and pk 0.05%, the spreads 0.08%, smn's retune 0.04%. With the WAV,
  every run of the check lists the same but for the format's byte.
  Since format 161 such a channel's ADPCM predictor is ranked by the LPC of its subband's last 64
  decoded values, as the encoders' two-stage search goes (the 64 groups by their codewords'
  distance from that LPC, then the group's entries by theirs, the last predictor first in both);
  its PMODE has that LPC's gain and the values' lag-1 correlation as sid's contexts; its first
  scale factor, where nothing else predicts it, is the last one moved 0.85 of the way to the
  subband's running mean of them (each new one an 8th of it), scl's nb how far that mean lies; and
  its ABITS, without a first guess, the subband's ABITS' running mean, rounded, once it has had
  more than 6. Without their WAVs, `s.2.dts`'s core 32939110 bytes to 32648442 (65.87% of it to
  65.29%), the 12 no-WAV streams 13338083 to 13240895 (0.73%: `mid.dtsc` 1.33%, `s.2.dts`'s first 3
  MB 0.96%, `master audio 7.1 24bit.dts` 0.93%, the others 0.33-0.92%), the 55 streams of the
  check lists 129102621 to 128675547 (0.33%; two bigger, by 4202 bytes and 2); of the 12 streams'
  0.73%, the scale factors 0.38%, the predictors 0.16%, ABITS 0.16%, PMODE 0.03%; for 6.4% more
  instructions without the WAV (`mid.dtsc`'s, compressing; FATE's 7-frame XCH sample 3.3%). With
  the WAV, every run of the check lists the same but for the format's byte.
  Since format 162 the scale factors' RMS rule bounds such a channel's indexes, part by part (a
  part: a subband's subsubframes before its transient, or those from it on, 8 to 32 values). The
  encoders take the entry nearest the RMS of the part's values, so the indexes' energy (their
  squares' sum) lies in that entry's cell: from the midpoint with the entry below to that with the
  one above, in steps, times the stream's ratio of the parts' energies to their cells' centres
  (`nw_g()`, learned: 0.88-1.02 in the long streams that keep to the rule), plus the rounding's n/12
  and a margin for its spread (`nw_cell()`). Each index of ABITS 2 or more is weighed by how likely
  the indexes after it in its part then put the part's energy in its cell (`nw_bud()`): 0.98 of that
  probability, their squares' sum a chi-square of 1.5 times as many degrees of freedom as there are
  of them (lighter-tailed than independent normal values', the scale factor following their level),
  each of the variance the cell's centre makes, and 0.02; constant over 16 pieces of the index's
  square, exact for the part's last index, and the logistic's masses weighed piece by piece. The
  values the fit doesn't serve (its residuals' spread not under 0.95 of the values', or a subband's
  first 32) are smn's now too, at every ABITS: about the fit's value times its gain (below), the
  logistic's scale the RMS the scale factor says, nl that centre against it, nr 0 (smp's or smd's
  before). And the fit's value is shrunk toward 0 by the subband's least-squares gain of the indexes
  on it (within 0..1, its sums an 64th a sample less) where the indexes have lain nearer it so, by
  their mean distances: the fit's 24 regressors over its memory fit some of their noise. All this
  where the rule has held, in 80% of the stream's last 256 or so parts of ABITS 3 or more, or before
  16 of them: FFmpeg's encoder takes the least scale factor whose range holds the subband's peak,
  and 6-13% of its encodes' parts lie in their cells (`mid.dtsc`'s 97%, `padded.dts`'s 92%,
  `dtswavsample16.wav`'s 62%, FATE's 7-frame samples' 50-67%); without that gate the 55 streams
  below would have been 59815 bytes bigger (FFmpeg's `f4.dts` by 14%, FATE's 7-frame samples by
  2-10%), though `dtswavsample16.wav` 202302 smaller. Without their WAVs, `s.2.dts`'s core 32648442
  bytes to 32111131 (65.29% of it to 64.21%), the 12 no-WAV streams 13240895 to 12991892 (1.88%:
  1.64-2.15% each but for FATE's 7-frame samples, those -0.45 to 0.39%), the 55 streams of the check
  lists 128675547 to 127160127 (1.18%; 18 bigger, FFmpeg's encodes by 0.01-0.05%, FATE's 7-frame
  samples by 1-26 bytes, one other by 166 bytes of 8.7 MB); of the 12 streams' 1.88%, the shrink
  0.10%, the budget for the fit's residuals 0.63%, the values the fit doesn't serve 1.15% (the
  chi-square's 1.5 times the degrees of freedom 0.02%); for 36% more instructions without the WAV
  (`mid.dtsc`'s, compressing: 601 KB/s on this host, 891 before; FATE's 7-frame XCH sample 5.4%).
  With the WAV, every run of the check lists the same but for the format's byte.
  Since format 163, where the rule's cell hasn't held, the cell the stream's parts have kept to:
  the 3% and 97% points of their energies against their cells' centres (in eighths of a doubling,
  each part a 512th less), where those lie within 2 doublings of each other, from 64 parts on, the
  budget and smn's values the fit doesn't serve going by that cell (the gate still counting the
  rule's own cells: `dtswavsample16.wav`'s parts lie 62% in them). And the peak rule, FFmpeg's
  encoder's: it takes the least scale factor that keeps the subband's peak within the quantizer's
  top index, so that a part's peak index lies at that top or near it (`f4.dts`'s at ABITS 1-6 the
  top in 99.1-100% of its parts, at 7 the top or one under it, at 8 within 3 of 16, at 9 and 10
  within 0.85 of the top; `mid.dtsc`'s at ABITS 3 the top in 59%). For each ABITS (11 and up as
  one) the 3% and 99.7% points of the parts' peaks, in 64ths of the top index (each part a 512th
  less), make a cell: where the RMS rule's budget isn't used, from 32 parts on, an index whose
  part's peak hasn't reached the cell's lower end weighs, under that end, 0.98 of how often such
  parts' peaks have then reached it in as many places after, plus 0.02, and past the cell's upper
  end 0.02 (`nw_bud_pk()`); and at ABITS 1 and 2, where 97% of the parts' peaks have reached 3/4
  of the top index or more and neither RMS cell has held, the values the fit doesn't serve are
  smn's too, the logistic's scale the parts' root mean square at that ABITS (from ABITS 3 on, smp's
  coding of them is better: `f4.dts` 0.5% bigger so at 3-6, 4.3% at 7-11, 8.5% from 12; since
  format 182 the z path's where that costs less, below). smn retuned on
  format 162's no-WAV dumps. Without their WAVs, `s.2.dts`'s core 32111131 bytes to 32074689
  (64.21% of it to 64.14%), the 12 no-WAV streams 12991892 to 12986033 (0.05%), the 55 streams of
  the check lists 127160127 to 126739942 (0.33%: `dtswavsample16.wav` 1.02%, FFmpeg's encodes
  0.13-1.94%, the others within 0.19%; 4 bigger, `sil/v.dtsc` by 1164 bytes of 4.2 MB, `Master
  Audio 5.0` by 55, two short ones by 2 and 8); of that, the learned cell 0.20%, smn's retune
  0.10%, the peak rule 0.03% (FFmpeg's encodes 0.49%); for 1.3% more instructions without the WAV
  (`mid.dtsc`'s, compressing; FATE's 7-frame XCH sample 1.9%). With the WAV, every run of the
  check lists the same but for the format's byte.
  Since format 164 a third rule, `dtswavsample16.wav`'s encoder's: the scale factor the entry
  nearest the RMS of the louder of the part's 8-blocks (its subsubframes' values: 88% of its scale
  factors, 95% at ABITS 8 or more, 98% from 12, where the part's own RMS, at its best ratio to the
  entry, makes 49%). The others' are format 162's cell: the entry nearest the part's RMS
  (`mid.dtsc`, `s2h.dts`, `dts_es.dts`, `3-1.dts`, `open bitrate.dts`, `sil/*`: 97-98% at ABITS 8
  or more), or the least at or over it (`padded.dts`, `dtswavsample14.wav`, `96-24.dts`, `ES 6.1
  16bit.dts`: 94-95%, its learned ratio some 0.88). Where the part's rule hasn't held and this one
  has, in 80% of the stream's last 256 or so parts' louder 8-blocks, from 16 of them (its cell
  `nw_cell()`'s for 8 values, its ratio the stream's own), each index of ABITS 2 or more is weighed
  by how likely the rest of its 8-block then keep that block's energy under the cell's upper end,
  and, where no 8-block before it in the part has reached the lower end: at the part's last 8-block,
  put it in the cell; before that, in the cell or under it as often as a later 8-block has then
  reached it (`nw_bud()`'s chi-square of the block's rest, with a weight for the lower end); the
  budget's floor 0.005 (at 0.02, 7139 bytes bigger). Without their WAVs, the 55 streams of the check
  lists 126739942 bytes to 126531976 (0.16%: `dtswavsample16.wav` 30759423 to 30551457, 0.68%; no
  other changed); the budget from ABITS 4, 6 or 8 only, 11922, 27742 and 47487 bytes bigger. For
  0.65% more instructions without the WAV (`mid.dtsc`'s, compressing; FATE's 7-frame XCH sample
  1.0%). With the WAV, every run of the check lists the same but for the format's byte.
  Since format 165 such a channel codes each subband's first scale factor before its ABITS, where
  it has one: first whether the ABITS is 0 (a flag, by whether the last one was: none, 0 or more),
  then, where it isn't, the scale factor (scl's ab the last ABITS, the subband's not yet known:
  `s.2.dts`'s first 3 MB's scale factors 0.1% bigger), then the ABITS against the energy that scale
  factor is, as a bound channel's go by its WAV's: abt's es, de and nb are its scale factor's, nn
  the ABITS seen at the scale factors either side. The ABITS a subband had the last time it had that
  scale factor, in any channel, is its ABITS 86% of the time in `s.2.dts`'s first 3 MB, where the
  last ABITS is 63%; it is the first guess where its misses have weighed less than those of the
  guess as before (each 1 + the log2 of its distance, in 16ths, the last 256 or so weighing most:
  `nw_gpen()`; by their hits alone `open bitrate.dts` 0.26% bigger and `dtswavsample16.wav` 0.04%,
  whose encoder's ABITS go another way: both guesses right 42-46% of the time there, the one seen
  at the scale factor further off). The second guess is then the ABITS seen at the nearest scale
  factor, within 8, where it differs (89% of the first guess's misses in `s.2.dts`'s first 3 MB; on
  the side the subframe's misses have gone, where both lie as near: a miss goes their way 72% of the
  time), sm how near that lies and on which side (1-8 below, 9-16 above: the first guess misses 27%
  of the time a step from it, 3% at two, under 1% further), sx which way the subframe's misses have
  gone. Without their WAVs, `s.2.dts`'s whole core 32074689 bytes to 31821770 (64.14% of it to
  63.63%; its first 3 MB's bit allocations 13739 bytes to 5298), the 55 streams of the check lists
  126531976 to 126068166 (0.37%: `ES 6.1 16bit.dts` 1.11%, `96-24.dts` 0.96%, `mid.dtsc` 0.89%,
  `padded.dts` 0.75%, `open bitrate.dts` 0.35%, FFmpeg's encodes 0.004-0.45%; 21 bigger:
  `dtswavsample16.wav` by 10511 bytes, 0.03%, the DTS CD's sample and its packings by 426-454, the
  short ones by 2-30). Against it: the order chosen by subframe, its scale factors first where the
  ABITS seen at them have done better, else as before, a little bigger on every stream tried (the
  two orders' statistics mixed); the zero flag by the subband below's and the channel before's too,
  49 bytes bigger on 12 streams; the guess seen at the scale factor only once 1024 ABITS have been,
  the short ones 2-15 bytes bigger than format 164's, not 2-30, but the long ones 23-93 bytes bigger
  than without it; the scale factor's ab the ABITS as format 164 would have guessed them, 3-8 bytes
  smaller a stream, left out. The instructions the same without the WAV (`mid.dtsc`'s,
  compressing, 0.05% fewer; FATE's 7-frame XCH sample 0.2% more). With the WAV, every run of the
  check lists the same but for the format's byte.
  Since format 166 such a channel's ABITS and scale factors are families of their own, abn and scn
  (abt's and scl's before; their variables the same), tuned on dumps without the WAV (`s2h.dts`,
  `mid.dtsc`, `dts_es.dts`, 1 MB cuts of seven more, FFmpeg's `f4.dts`, FATE's three 7-frame samples
  each 16 times): the two families' 399161 bytes there to 387927 (abn's 9.2% smaller, scn's 1.3%).
  Without their WAVs, `s.2.dts`'s whole core 31821770 bytes to 31786140 (63.63% of it to 63.56%),
  the 55 streams of the check lists 126068166 to 125820849 (0.20%, none bigger: FATE's 7- and
  14-frame samples 0.6-1.8%, `dts_es.dts` 0.32%, `dtswavsample16.wav` 0.27%, the rest 0.03-0.28%).
  The instructions the same (`mid.dtsc`'s, compressing, 0.02% more; FATE's 7-frame XCH sample 0.05%
  more). With the WAV, every run of the check lists the same but for the format's byte.
  Since format 167 its side fields and its ADPCM predictors' ranks are families of their own too,
  sdn and vpn (sid's and vqp's, then, once under 90% of the stream's indexes had been the audio's,
  the decoded WAVs' sdd and vpd), and the LFE's samples are sdn's where the LFE isn't bound; tuned
  on dumps without the WAV (format 166's set): the two families' 195033 bytes there to 190886
  (sdn's 2.9% smaller, vpn's 0.5%). Without their WAVs, `s.2.dts`'s whole core 31786140 bytes to
  31782609 (63.56% of it to 63.55%), the 55 streams of the check lists 125820849 to 125784931
  (0.03%: FATE's 7- and 14-frame samples 0.17-1.16%, `Fire__VooDoo_Studio_30_sec.wav` 0.11%, the
  rest up to 0.05%; two a byte bigger). With the WAV, 56 of the check lists' 67 runs the same but
  for the format's byte; the 11 where a channel or the LFE isn't bound coded otherwise, the same
  size but for `z192/z.dtsc`'s, a byte bigger.
  Since format 168, in the bottom four subbands, a second fit beside that one, a longer one: its 24
  regressors and then the 17th to the 56th value before, 64 in all, the two by one Cholesky (the
  short fit's sums are the long one's first rows, so its solution is the leading part of the long
  one's factoring, the same as before); the long one's value taken where the mean square of its
  errors has been under 0.95 of the short one's, each sample a 64th of them. Without their WAVs,
  `s.2.dts`'s whole core 31782609 bytes to 31634791 (63.55% of it to 63.26%), the 55 streams of the
  check lists 125784931 to 125339291 (0.35%: `96-24.dts` 0.81%, `mid.dtsc` 0.75%, `3-1.dts` 0.73%,
  FFmpeg's `f2.dts` 0.67%, `dtswavsample16.wav` 0.65%, the other long ones 0.004-0.54%), of which
  the long fit 0.35% and the decoded WAVs' families' retune (below), which code the values the fits
  don't serve (a subband's first 32), 0.006%: by it the 7- and 14-frame samples, whose values are
  mostly those, 6-31 bytes bigger (0.2-0.7%), and FFmpeg's `f4.dts` 777 bytes, the long fit taking
  those back on it. On 9 of the streams: a single fit of 8 or 16 more of the past, 0.01% smaller
  (the DTS CD's sample 0.33% and 0.63% bigger); the long fit in every subband, 8, 16 or 24 more,
  0.16%, 0.30% and 0.35% (24: 29.7% more instructions); 40 more under 8 subbands, 0.40% (20.1%),
  under 2 0.36%, 48 more under 4 0.39%; with 16 more in every subband, taken where nearer at all
  0.26%, by 0.97 0.28%, by 0.90 0.28%, the two mixed by their errors (inverse) 0.25%; with 40 more
  under 8, the long one refitted every 64 samples 0.37%, both forgetting by 0.996 the same, by 0.997
  0.36%. For 8.9% more instructions without the WAV (`mid.dtsc`'s, compressing; FATE's 7-frame XCH
  sample 22%, the fits most of its work): the medians of 15 runs interleaved with format 167's build
  on this host, `mid.dtsc` without its WAV 518 KB/s to 456 compressing, 513 to 445 decompressing,
  the XCH sample 493 to 422 and 496 to 406, and with its WAV 335 to 336 and 377 to 368 (the same
  instructions, 0.3% more). With the WAV, every run of the check lists as by the retune alone.
  Since format 169 that fit's errors are cascaded: an NLMS fit of its last 32 errors, in steps
  (each step 0.02 of their power), and of what that leaves a least squares fit by the 2 nearest
  earlier channels' errors and values of the sample, solved at every sample (by L D L', its ridge
  0.04 of its mean diagonal), forgetting by 0.88 a sample; the fit's value alone, with the NLMS
  fit's, or with both, whichever's errors have the least mean square (each sample a 64th of it),
  and the NLMS fit stepped by the error with both where that has been the less, else by its own.
  What an earlier channel's error says of this one's moves faster than the fit's 200 or so samples
  of memory follow: the 4 earlier channels' errors as the fit's own regressors make the 9 streams
  below 0.03% smaller, in the NLMS fit at their own step (0.1) 0.34%, by a least squares fit
  forgetting by 0.9 0.55%. Without their WAVs, `s.2.dts`'s whole core 31634791 bytes to 31560029
  (63.26% of it to 63.11%), the 55 streams of the check lists 125339291 to 124808444 (0.42%:
  `Fire__VooDoo_Studio_30_sec.wav` and its two packings 2.17%, `z192/z.dtsc` 1.9%,
  `dtswavsample16.wav` 0.61%, `mid.dtsc` 0.58%, FFmpeg's `f2.dts` 0.54%, `lfe/l0.dtsc` 0.53%,
  `96-24.dts` 0.41%, the rest up to 0.37%; 21 bigger: FATE's 7- and 14-frame samples, noise, by
  37-131 bytes, 0.9-2.5%, FFmpeg's `f4.dts` and its packing by 1117 bytes, 0.14%, its 16-bit
  `e16.dts` by 828, 0.07%, `f1c.dts`'s packing by 80, `f3.dts` by 68, `sur/s.dts` by 116). On 9 of
  the streams (10497257 bytes to 10427485, 0.66%): the NLMS fit alone 0.15% (16 or 64 taps 0.13%;
  with 4 or 8 of the fit's own regressors too 0.10% and 0.09%, those alone nothing); the 4 earlier
  channels' errors by least squares forgetting by 0.95 0.52%, by 0.98 0.40%, by 0.8 0.50%; their
  values too, 8 by 8, 0.59% (the 4's or the 8's by their errors 0.60%); the 2 nearest's errors
  either side of the sample too 0.42%; both parts taken or neither 0.62%; the NLMS fit stepped by
  its own error 0.63%, by both's 0.65%; a warm-up of 16 or 32 samples, or the fit's errors at
  0.98, no smaller; the subband below's values of the 8 as the fit's regressors 0.06% bigger; the
  RMS rule's budget at ABITS 1 too 0.03% bigger (there a part's energy lies in its cell 81-89% of
  the time, at 9 and more 96-98%). For 3.9% more instructions without the WAV (`mid.dtsc`'s,
  compressing; FATE's 7-frame XCH sample 6.9%): the medians of 15 runs interleaved with format
  168's build on this host, `mid.dtsc` without its WAV 497 KB/s to 479 compressing, 488 to 469
  decompressing, the XCH sample 460 to 427 and 461 to 430, and with its WAV 348 both and 392 to
  393 (0.06% more instructions). With the WAV, every run of the check lists the size format 168's
  build makes, 1455804 bytes in all.
  Since format 170 the fits are refitted every 16 samples (32 before) and forget more slowly, by
  0.9985 a sample (0.995 before), those of the bottom four subbands by 0.9965; the cascade's mean
  squares go by a 128th a sample (a 64th before), and the residual's logistic scale is 0.75 of the
  spread (0.6 before): with the cascade to follow what moves fast, the fits want a longer memory
  than they did. Without their WAVs, `s.2.dts`'s whole core 31560029 bytes to 31461240 (63.11% of
  it to 62.91%), the 55 streams of the check lists 124808444 to 124639675 (0.14%: FFmpeg's encodes but
  `f2.dts` 0.26-1.5%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings 0.54%, `s.2.dts`'s first 3 MB
  0.35%, `mid.dtsc` 0.28%, `chs/n.dtsc` 0.24%, `dtswavsample14.wav` 0.19%, `dtswavsample16.wav`
  0.11%, the rest up to 0.2%; 21 bigger: the two `sil` streams by 0.21%, the longer memory taking
  more of their quiet subbands for noise, `96-24.dts` and its packings by 0.10%, FATE's short
  samples by 2-93 bytes, `z192/z.dtsc` by 84, the DTS:X 7.1.4 core by 34, FFmpeg's `f2.dts` by
  113). On 9 of the streams (10427485 bytes to 10403585, 0.23%): refitted every 32 as before
  0.20%, every 8 0.25% for 45% more instructions on FATE's 7-frame XCH sample (`dtswavsample16.wav`
  0.17% smaller, by every 16 0.11%, by every 32 0.01%), the short fits every 8 and the long ones
  every 32 0.22% (12% more); between refits a step by the last refit's factor, w += (L L')^-1 (c -
  (R + d I) w), every 1 to 8 samples, 0.6-2.2% bigger (it overshoots where a new sample lies along
  what the fit has seen little of); with refits every 32, both fits forgetting by 0.997 0.10%
  smaller, by 0.998 0.12% (`96-24.dts` 0.20% bigger), by 0.999 0.02%, by 0.993 0.13% bigger; the
  cascade's other constants, the fits' ridge and their switch, no smaller; with refits every 8,
  the spread a 32nd a sample 0.02% smaller but FFmpeg's `f4.dts` 1.7% bigger, `e16.dts` 0.5%. For
  8.8% more instructions without the WAV (`mid.dtsc`'s, compressing; FATE's 7-frame XCH sample
  15.5%, with its WAV the same): the medians of 15 runs interleaved with format 169's build, twice,
  on this host (slower today than at format 169's measure, its own build's `mid.dtsc` 383-389 KB/s
  from 497), `mid.dtsc` without its WAV 389 and 383 KB/s to 349 and 350 compressing, 374 and 368
  to 341 and 343 decompressing, the XCH sample 304 and 344 to 288 and 327 and 302 and 349 to 295
  and 289, and with its WAV, the same instructions, 261 and 257 to 262 and 255 and 292 and 257 to
  300 and 299. With the WAV, every run of the check lists the size format 169's build makes,
  1455804 bytes in all.
  Since format 171 each sample goes into the fits' sums weighed by 1 / (s^2 + e^2 / 4) as well as by
  its step, s the spread (the mean distance of the indexes from their prediction, in steps) and e
  the fit's own error, in steps: fits of what the coder pays for, the error over its spread, that
  don't follow what they can't predict. The cascade's four choices (the fit alone, with the NLMS
  fit's value, with both parts', and their blend, below) go by the means of e^2 / (e^2 + 16 s^2) of
  their errors, a 256th a sample, not by their mean squares: a choice is as good as how often it's
  near, not as how far its misses go; and its NLMS fit steps by 0.08 of the power (0.02 before), its
  least squares part forgets by 0.85 (0.88), its ridge 0.02 (0.04). The blend, a fourth choice: the
  cascade's two parts and, in the bottom four subbands, the other fit's value less the one taken, by
  a least squares fit of the fit's error on the three, forgetting by 0.998 a sample (its ridge 0.01
  of its mean diagonal, solved at every sample by L D L'). Without their WAVs, `s.2.dts`'s whole
  core 31461240 bytes to 31402725 (62.91% of it to 62.80%), the 55 streams of the check lists
  124639675 to 123818319 (0.66%: FFmpeg's 32 and 44.1 kHz encodes 12.2% and 7.5%, its `f4.dts` and
  its packing 7.4%, its 16-bit `e16.dts` 4.9%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings
  2.2%, `dtswavsample16.wav` 0.75%, `96-24.dts` and its packings 0.46%, `lfe/l0.dtsc` 0.36%,
  `chs/m.dtsc` 0.33%, `chs/n.dtsc` 0.29%, the rest up to 0.25%; 12 bigger: FFmpeg's `f2.dts` by 1945
  bytes (0.25%), `f1c.dts`'s packing by 570 (0.86%), `f1.dts` by 241, FATE's short samples by 4-43
  bytes, `dx4/cs.dtsc` by 22, `z192/z.dtsc` by 20). On 9 of the streams (10403585 bytes to 10333421,
  0.67%; the blend alone 0.05%, with the weights 0.59%): weighed by 1 / s^2 alone 0.34% smaller
  (`mid.dtsc` 0.34% bigger), by 1 / s 0.29%, by 1 / (1 + e^2 / 10) 0.10%; with e^2 by 0.1, 0.5, 1 or
  2 in place of 0.25 0.53%, 0.52%, 0.49%, 0.42% (with the blend alone before); s^1.5 for s^2 0.45%;
  for s^2 the mean square of the fit's errors, a 16th or an 8th a sample, 0.48% and 0.52%; e left
  out in the warm-up, FATE's short samples 1.9% smaller but `f2.dts` 2.7% bigger; the cascade's and
  the blend's least squares sums weighed alike too, 0.003% smaller and 0.026% bigger; the choices by
  log(1 + e^2 / (4 s^2)) as good, by e^2 / s^2 0.03% bigger, 4, 8 or 32 for the 16 the same within
  0.004%, a 128th or a 512th a sample (by the log) 0.006% and 0.002% bigger, the two fits' switch
  measured alike too 0.002% smaller; the spread a 16th a sample (and the mean |v| and the shrink's
  sums alike) 0.13% smaller, all of it `Fire__VooDoo_Studio_30_sec.wav`'s (0.63%; `mid.dtsc` 0.14%
  bigger; the spread alone so, `s.2.dts`'s whole core 0.12%); the long fit in the bottom six
  subbands, the same; for the blend, the blend of the two parts in the gate's place 0.015% smaller,
  the fit's own value among its inputs, the blend the whole prediction, 0.52% bigger, the two parts
  alone as a fourth choice 0.031% smaller, with the subband below's error of the sample too 0.041%,
  above the bottom four subbands for the third the fit's value by its weights before the last refit
  0.002% smaller than none, a 16-tap NLMS fit's of the last 16 values 0.04% bigger. The fits'
  Cholesky by rows, each entry less a dot product of whole 4s, makes 6.3% fewer instructions on
  FATE's 7-frame XCH sample but runs 7% slower on `mid.dtsc` and 14% on that sample, its dot
  products' sums waiting on each other. For 1.0% more instructions without the WAV (`mid.dtsc`'s,
  compressing; FATE's 7-frame XCH sample 1.5%, with its WAV the same): the medians of 15 runs
  interleaved with format 170's build on this host (slower again today, format 170's own `mid.dtsc`
  318-346 KB/s from 383-389), `mid.dtsc` without its WAV 318 KB/s to 310 compressing and 316 to 305
  decompressing (in a quieter hour 346 to 341 and 360 to 354), the XCH sample 273 to 276 and 278 to
  271 (of 61 runs, 292 to 282 and 295 to 282), and with its WAV 193 to 200 and 280 to 281. With the
  WAV, every run of the check lists the size format 170's build makes, 1455804 bytes in all.
  Since format 172 the logistic's scale and the fits' weights go by a blend of two spreads, the
  residuals' mean distance from the fit's value a 64th a sample (as the spread was) and an 8th: (1 -
  w) of the slow one and w of the fast, w the channel's, from 0, kept within 0..1 and stepped each
  sample by 0.005 of the gradient of the residual's log-loss under the logistic, (1 - x tanh(x / 2))
  (fast - slow) / s at x = |r| / (0.75 s), s the blend it was coded at (tanh(x / 2) as 1 - 2 times
  the logistic's tail, from its table: + - * / and the table alone, as every machine computes them),
  where the fit's value is the coder's and s 0.5 or more; the slow one is still what the fit's use
  and the family's contexts go by. A stream's channels go to the speed its residuals' spread changes
  at: `Fire__VooDoo_Studio_30_sec.wav`'s weights near 1, `mid.dtsc`'s near 0. And the long fit's 4
  oldest values, the 53rd to the 56th before, are the 4 earlier channels' fit errors of the sample,
  its size the same. Without their WAVs, `s.2.dts`'s whole core 31402725 bytes to 31376045 (62.80%
  of it to 62.74%), the 55 streams of the check lists 123818319 to 123578038 (0.194%: FFmpeg's
  16-bit `e16.dts` 1.26%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings 0.65%, FFmpeg's 32
  and 44.1 kHz encodes 0.65% and 0.33%, `dtswavsample16.wav` 0.29%, `chs/m.dtsc` 0.26%, FFmpeg's
  `f4.dts` and its packing 0.24%, `chs/n.dtsc` 0.22%, `96-24.dts` and its packings 0.19%,
  `dtswavsample14.wav` and `lfe/l0.dtsc` 0.13%, `mid.dtsc` 0.11%, the rest up to 0.10%; 12 bigger:
  `3-1.dts` by 216 bytes (0.010%), FATE's short samples by 5-64 bytes, `z192/z.dtsc` by 12,
  `dx4/cs.dtsc` by 3). On 9 of the streams 10333421 bytes to 10312315 (0.204%: Fire 0.66%,
  `96-24.dts` 0.19%, `mid.dtsc` 0.11%, the rest up to 0.05%, `3-1.dts` 0.010% bigger; the errors
  about 0.02% of it): the blend in every place of the spread, the fit's use and the contexts too,
  0.195% (the fit then taken where it isn't the better: FFmpeg's `f4.dts` 1.03% bigger), in the
  logistic's scale alone 0.09% on `f4.dts` (0.24% with the weights), with the contexts too 0.202%;
  the fast spread in the spread's place, a 16th a sample, 0.109% smaller (Fire 0.43%, but
  `s2h.dtsc`, `dts_es.dtsc` and `mid.dtsc` 0.03-0.09% bigger), from subband 8 or 16 up 0.042% and
  0.009%; one weight for the stream, a 16th or an 8th 0.155% and 0.182%, from 0.25 0.183%, by three
  groups of subbands 0.178%, each subband's 0.180% (FATE's XCH sample 23-86 bytes bigger); the
  channel's, the fast one an 11th or a 6th 0.183% and 0.191%, its steps 0.003, 0.008 or 0.012
  0.191%, 0.199%, 0.201% (the XCH sample to 87 bytes bigger), the slow one a 96th or a 128th 0.198%
  and 0.196% (these with the blend in every place); the earlier channels' errors as 4 more
  regressors of the long fit 0.028% (2.4% more instructions), of both fits 0.040% (the XCH sample
  3.9% bigger), in the short fit's place of the 2 nearest's either side 0.24% bigger (`96-24.dts`
  1.0%), in the cascade's least squares fit (the 4 errors with 2 or 4 values) 0.001-0.002% bigger,
  its sums forgetting too fast for them, among the blend's inputs 0.023-0.026% bigger (Fire 0.2%),
  with a ridge of each input's own diagonal 0.008-0.020%. Offline, on format 170's `mid.dtsc`: the
  surround channels' errors are 2.6-5.2% less in RMS by a fit on the 4 earlier channels' errors,
  1.5-2.9% by the 2 nearest's; the subband below's values and errors (it is coded before, its whole
  8), at the sample and either side, predict none of it; Fire's residuals over their spread are
  Laplace's, `mid.dtsc`'s the logistic's, but their ideal cost under a Laplace distribution (at a
  plain 64th-a-sample spread) is only 0.6% under the logistic's on Fire and 0.7% over it on
  `mid.dtsc`, where the model codes them 5% and 2% under it (by the decisions' costs, its families
  gain about 200 bytes over the logistic on `mid.dtsc`, 68 KB on Fire, most at the lengths' first
  decisions); and the z path's indexes, coded at 1.15-1.4 bits a sample at the coarsest allocation,
  have no neighbour (the earlier channels', the last sample's, the subband below's, the 8's nonzeros
  so far) that lowers their entropy by more than 3%, the model under each one alone already. The
  family's all but sure decisions (by the logistic, under 1 in 1000) sent to the coder straight:
  1.3% fewer instructions but 0.013% bigger (Fire 0.04%, the XCH sample 1.5%). For 0.06% more
  instructions without the WAV (`mid.dtsc`'s, compressing; FATE's 7-frame XCH sample 0.13% fewer,
  with its WAV 0.26% fewer): the medians of 15 runs interleaved with format 171's build on this
  host, `mid.dtsc` without its WAV 340 KB/s to 341 compressing and 322 to 328 decompressing, the XCH
  sample 275 to 272 and 283 to 253 (its best 334 to 358 and 350 to 326: too short a run to time
  apart), and with its WAV 260 to 257 and 286 to 299. With the WAV, every run of the check lists the
  size format 171's build makes, 1455804 bytes in all.
  Since format 173 an unbound channel's HF VQ vectors, but for whether each is the subband's last
  one (sdn's still, first), go by a mixture of six guesses at the 1024 entries: the counts of the
  stream's vectors and of the subband's (each entry 1, and 8 more each time it is seen, halved when
  they reach 2^28), and the vectors of the two channels before at the same subband and subframe,
  each entry by e^(β (c - 1)), β 5 and 12, c its cosine with that vector (the zero vector's with
  itself 1, with any other -1, any other's with it 0; e^-x by a table of 64ths made with + - * /
  alone). The guesses' weights, a set for each of the four ways those two vectors are at hand, start
  at 0.35 each for the counts and 0.075 for each other guess, and step after each vector the mixture
  codes by a 32nd toward each guess's share of its probability, at least 1/1000 each; the subband's
  last vector, which the flag has ruled out, is taken out of the mixture, and the vector's 10 bits
  go to the coder straight, each by the mixture's mass in its two halves. By it alone `chs/m.dtsc`
  is 17291 bytes smaller (sdn's cost of its 120000 vectors 9.52 bits each), `mid.dtsc` 399 (of its
  10620, 9.69). And the logistic's scale is the channel's own, from 0.75 of the spread as before,
  stepped where the blend's weight steps, by 0.002 of the gradient of the residual's log-loss in its
  log, 1 - x tanh(x / 2) at x = |r| / (a s), a the scale (the x the blend's weight steps by too),
  and kept within 0.7..0.9. Without their WAVs, `s.2.dts`'s whole core 31376045 bytes to 31353344
  (62.74% of it to 62.70%), the 55 streams of the check lists 123578038 to 123373913 (0.165%:
  `dtswavsample16.wav` 0.39%, FATE's short samples 0.04-0.46%, `Master_Audio_5.0_96khz.dtsc` 0.27%,
  `pc/p1.dtsc` 0.25%, `chs/m.dtsc` 0.23%, `lfe/l0.dtsc` 0.22%, `chs/n.dtsc` 0.15%, `dts_es.dtsc`
  0.11%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings and `ES_6.1_16bit.dtsc` and its
  packing 0.08%, the rest up to 0.07%, `dx4/cs.dtsc` the same; 5 bigger: FFmpeg's `f1.dts`, `f2.dts`
  and `f3.dts` by 3, 37 and 8 bytes, `sur/s.dts` by 44, `z192/z.dtsc` by 14, 0.46%). On 10 of the
  streams 18831526 bytes to 18804298 (0.145%; the mixture alone 0.119%): one β, 8, 12 or 5, 0.113%,
  0.110%, 0.097% (each entry from half a count and the zero vector's cosines 0, FATE's 7-frame XCH
  sample, a third of its 142 vectors the zero vector and half the channel before's, 0.54% bigger at
  8); β 4 and 16, 6 and 10, 0.117% and 0.118% (5 and 12 0.118%, the weights then stepping by a
  64th); each entry from a 16th or a 32nd of a count 0.118% and 0.117% (an 8th 0.118%); the step
  0.008 0.116%, 0.03-0.06 0.120%. In the flag's place the subband's last vector as a seventh guess,
  from 0.05 or 0.2 of the weight: `z192/z.dtsc`, whose 9210 vectors are nearly all the zero vector
  and the subband's last, 3082 and 3077 bytes, with the flag 3052 (format 172's 3038), with neither
  3116 (without the flag `mid.dtsc` and `s2h.dtsc` 7 and 4 bytes smaller). The scale, on the 8
  streams it moves the most, against the mixture alone: within 0.5..1.2 2099 bytes smaller, but
  FFmpeg's 16-bit `e16.dts` 356 bigger and its 32 kHz encode 200; by 0.001 1456 smaller; within
  0.6..1.0, 0.6..0.9 or 0.55..0.85 2673, 2640, 2466 (`e16.dts` 54, 78, 209 bigger); within 0.7..0.9
  2272 (`e16.dts` 55 smaller, the 32 kHz encode 24, FFmpeg's `f2.dts` 37 bigger, `sur/s.dts` 44);
  before the mixture, on 9 streams within 0.5..1.2, by 0.0005, 0.002, 0.005 or 0.012 0.019%, 0.030%,
  0.038%, 0.032%. The earlier channels' surprise at the sample's place in its 8 as smn's spare
  context again, 0.000%. Offline: by their counts in hindsight the no-WAV HF VQ vectors would cost
  9.27-9.39 bits each on `mid.dtsc`, `s2h.dtsc` and `chs/m.dtsc`, by their counts so far 9.47-9.62;
  a vector is the channel before's 0.4-0.5% of the time (`chs/m.dtsc`'s 16%), the one before that
  one's 1.6-2.4% (11%), and the subband below's no nearer than any (its mean cosine with it within
  0.002 of 0); guesses of exact copies of either gain under 0.01 bits a vector beside the guesses
  above, of a third channel's or of the subband's last vector nothing. The ADPCM predictors' ranks
  by their counts would cost 11.3 and 10.5 bits on `mid.dtsc` and `s2h.dtsc`, against vpn's 9.2 and
  9.0 by the LPC, their copies too rare to help; X96's own VQ vectors (`96-24.dts`'s 11851, without
  its WAV), 9.62 bits each by such a mixture, 9.68 by the stream's counts alone: left as they are.
  For 0.03% fewer instructions without the WAV (`mid.dtsc`'s, compressing, 23798 million to 23791,
  and 0.04% decompressing; FATE's 7-frame XCH sample 1.8% more, the cosines' rows made as its
  vectors come; with its WAV 0.04% more) and 13 MB more memory (the rows, 16 KB each, `mid.dtsc`'s
  about 790): the medians of 15 runs interleaved with format 172's build on this host, `mid.dtsc`
  without its WAV 347 KB/s to 341 compressing and 355 to 339 decompressing (again 350 to 345 and 363
  to 342, for the same instructions), the XCH sample 282 to 257 and 260 to 259 (its best 341 to 344
  and 319 to 337), and with its WAV 254 to 251 and 298 to 288. With the WAV, every run of the check
  lists the size format 172's build makes, 1455804 bytes in all.
  Since format 174 an unbound channel's ABITS, where not 0, have their first two decisions' outside
  predictions (as a bound channel's have the allocation table's shares): from counts of the
  channel's ABITS where its last ABITS (none, or 1-26), de (how the energy, its first scale factor
  coded before them, moved from the last) and lbd (how the subband below's ABITS moved this
  subframe) were the same, the first candidate's share, (n + 0.1) / (t + 2.7), and the second's of
  the rest, the counts halved where they reach 512. The family has lbd as a context of its second
  mixer's weights alone (abn's index w), and its counters see neither it with the last ABITS nor de
  with it: in `dtswavsample16.wav`'s 6.56 million ABITS, where the subband below's stays this one
  stays 88.6% of the time, where that one falls by one this one stays 47.6% of the time and falls
  29.0%, and such counts would cost 0.68 bits an ABITS, by the last ABITS and de 0.80, by the
  subband and the last ABITS 1.16, abn's 0.81. Without their WAVs, `s.2.dts`'s whole core 31353344
  bytes to 31346354 (62.70% of it to 62.68%), the 55 streams of the check lists 123373913 to
  123266780 (0.087%: `z192/z.dtsc` 0.23%, FATE's short samples 0.02-0.21%, `dtswavsample16.wav`
  0.16%, `chs/m.dtsc` 0.15%, `chs/n.dtsc` 0.12%, `open_bitrate.dtsc` 0.11%, `lfe/l0.dtsc` 0.08%,
  `dts_es.dtsc` and `96-24.dts` and its packings 0.06%, the two `sil` streams 0.06%,
  `Fire__VooDoo_Studio_30_sec.wav` and its two packings, `dtswavsample14.wav`, `pc/p1.dtsc`,
  `ES_6.1_16bit.dtsc` and its packing and `padded.dts` 0.05%, the rest up to 0.03%; 2 a byte bigger,
  `dx4/cs.dtsc` and the DTS:X 7.1.4 core). On 12 of the streams (the 10 above, `padded.dts` and
  `dtswavsample16.wav`) 57476190 bytes to 57406084 (0.122%): the counts from 0.4, 0.2 or 0.8 and
  halved at 4096, 0.120%, 0.121%, 0.118%; from 0.4 halved at 1024 or 16384, 0.121% and 0.119%; from
  0.05 halved at 256, 0.122%; the channel before's move at the subband as a fourth context, 0.116%;
  the counts by the last ABITS and lbd alone as the counts' prior, 1 or 3 counts' worth, 0.123%; the
  three in the context of one of abn's counters (its index j) instead, 0.010% bigger
  (`dtswavsample16.wav` 0.017%); such counts' share for an unbound channel's first scale factor's
  first decision too (as the last one or the prediction), by the subband below's move, the channel
  before's and its own last, 330 bytes smaller (offline, by such counts `dtswavsample16.wav`'s scale
  factors would cost 1.90 bits each, scn's about 1.80). Of the no-WAV samples' cost the fit's values
  take 53-91% (`mid.dtsc` 91%, `dtswavsample16.wav` 75%, `chs/m.dtsc` 53%), the shrunk fit's at the
  cell's RMS the rest (`chs/m.dtsc`'s 3.6 bits a sample, `dtswavsample16.wav`'s 2.5), but
  `sur/s.dts`'s 90% goes by neither, its fit's spread never under 0.95 of the indexes' own and no
  cell holding: those samples cost only 0.13-0.15 bits under the log2 of their ABITS's levels, their
  indexes all but uniform. For those at the cell's RMS a learned scale too, as the fit's logistic's
  (per channel, or by ABITS 1-2, 3-8 and the rest), 0.006% smaller on 11 of the streams; a normal
  distribution of the cell's variance in the logistic's place, 0.002% (of 0.95 or 1.05 of its
  spread, 0.004% bigger and 0.007% smaller); offline, those samples' squares over the cell's
  variance against the earlier channels' magnitudes at the same sample over their 8-block's, a
  correlation of 0.005-0.07 (`mid.dtsc`, Fire). For 0.04% more instructions without the WAV
  (`mid.dtsc`'s, compressing, 23791 million to 23802, and 0.06% decompressing, 23546 million to
  23560; FATE's 7-frame XCH sample 0.15% more, with its WAV 0.10%) and 159 KB more memory (the
  counts): the medians of 15 runs interleaved with format 173's build on this host, `mid.dtsc`
  without its WAV 346 KB/s to 333 compressing and 339 to 339 decompressing (again 343 to 337 and 343
  to 343, for the same instructions), the XCH sample 269 to 271 and 277 to 274 (again 261 to 264 and
  292 to 268), and with its WAV 239 to 222 and 264 to 292 (again 256 to 255 and 303 to 306). With
  the WAV, every run of the check lists the size format 173's build makes, 1455804 bytes in all.
  Since format 175 the sign of a difference from a prediction (a value of the hdr, sid, sdd, sdn,
  jsc, abt, abd, abn, scl, scd or scn family's past its first decisions: `model_hdr.inc`'s
  code_diff()) is a decision of the family's own, its last node, under all of the family's contexts
  and through its mixers, and only where both sides could be the value: in the field's range, and
  neither one of the candidates its first decisions ruled out; where one side alone could be, the
  sign isn't coded at all. Before, it went by a sign counter of the family's under the field alone
  (hdr's, the side fields', jsc's), the subband (abt's) or the scale factor's kind (scl's), and was
  coded where one side was ruled out too. And an unbound channel's ABITS, past the two candidates
  format 174's counts predict, have every decision's outside prediction by those counts: the
  magnitude's (code()'s nodes 0-2 and the length 1-5 of the magnitude less 2) and the sign's, each
  by the counts' shares of the values in range but the two candidates (abits_val_n()). Without their
  WAVs, `s.2.dts`'s whole core 31346354 bytes to 31305427 (62.68% of it to 62.60%), the 55 streams
  of the check lists 123266780 to 122815211 (0.366%: FATE's short samples 1.2-2.3%, `z192/z.dtsc`
  1.25%, `dtswavsample16.wav` 0.60%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings 0.59%,
  `padded.dts` 0.53%, `dtswavsample14.wav` 0.43%, `chs/m.dtsc` 0.41%, `dts_es.dtsc` 0.36%,
  `96-24.dts` and its packings 0.34%, `chs/n.dtsc` 0.33%, the DTS:X 7.1.4 core and
  `open_bitrate.dtsc` 0.28%, `lfe/l0.dtsc` 0.25%, `ES_6.1_16bit.dtsc` and its packing 0.22%, the two
  `sil` streams, FFmpeg's `f3.dts` and `pc/p1.dtsc` 0.20%, the rest 0.035-0.18%, `3-1.dtsc` the
  least; none bigger). With their WAVs, the check lists' 67 runs 1455804 bytes to 1447527 (0.57%:
  FATE's short samples 1.4-7.7%, `padded.dts` with its 24-bit decode 3.5% (4.8 KB),
  `ES_6.1_16bit.dtsc` with its 16-bit decode 1.9%, `dtswavsample16.wav` 1.7%, `dts_es.dtsc` with its
  16-bit decode 1.3%, `s2h.dtsc` with its lossless WAV 0.43%, the DTS:X runs 0.36-0.53%, FFmpeg's
  encodes up to 2.2% (with its 16-bit source or decodes 0.00-1.45%); none bigger), and `s.2.dts`'s
  whole core with its WAV 76383 bytes to 76356, the Cymatics core 60720 to 60631 (the tables above
  have this format's). On 12 of the streams (as for format 174) 57406084 bytes to 57116414 (0.505%;
  with a sign coded where a candidate ruled one side out, 57117560): the scale factors' sign alone
  (scn's) 0.129%; the ABITS' alone 0.177%, with the counts' outside predictions too 0.307% (the
  magnitude's alone 0.271%); the two families' 0.436%; the counts from 0.05 or 0.2 rather than 0.1,
  halved at 256 or 1024 rather than 512, 0.305-0.307%. For 0.31% more instructions without the WAV
  (`mid.dtsc`'s, compressing, 23802 million to 23876, and decompressing, 23560 million to 23634;
  FATE's 7-frame XCH sample 0.34% more, with its WAV 0.31%): the medians of 15 runs interleaved with
  format 174's build on this host, `mid.dtsc` without its WAV 348 KB/s to 342 compressing and 332 to
  340 decompressing (again 341 to 346 and 328 to 329), the XCH sample 236 to 242 and 259 to 261
  (again 301 to 282 and 248 to 238), and with its WAV 212 to 253 and 278 to 285 (again 253 to 229
  and 271 to 257).
  Since format 176 an unbound channel's first scale factor of a subband, coded before its ABITS
  where it had one the last subframe, has every decision's outside prediction by a least squares fit
  of its move from that one (`model_smp.inc`'s sfl_x(), sfl_q() and scale_val_n()), of 17 things:
  this subframe's first scale factors' moves at the subband of the two channels before it on its
  table, the channel before's at the subbands either side and its own at the two below, and whether
  there are the channel before's at the subband and its own below; the running mean's distance from
  the last one; the subband below's value now, the subband above's last one and the two channels
  before's values at the subband, each against the last one; the last one's move from the one before
  it; the mean move of its own subbands below and of the channel before's all; and 1. A channel has
  a fit for each of six groups of its subbands (0-1, 2-3, 4-7, 8-11, 12-19 and 20-31) and one of its
  whole, the whole's taken where the group's has had fewer than 256 scale factors; their sums decay
  by 0.999 a scale factor and are refitted every 32 (by Cholesky, ridged by a thousandth of the mean
  diagonal). The outside predictions are a logistic distribution's about the fit's value, of scale
  0.85 of the subband's mean distance from it (each scale factor a 16th; at least 0.3, and 2 before
  there is one): the first decision's (the value the first guess) its share, the magnitude's
  (code()'s nodes 0-2 and the length 1-7 of the magnitude less 2) and the sign's each the share of
  the values left in range. And the fit's value rounded is the first guess where it has been the
  scale factor more often than the first guess as before (the last one, the channel before's move or
  the running mean's), by 64 and a fourth, where the two differ (counted by channel, halved at
  1024). Without their WAVs, `s.2.dts`'s whole core 31305427 bytes to 31256652 (62.60% of it to
  62.50%), the 55 streams of the check lists 122815211 to 122526588 (0.235%: `dtswavsample16.wav`
  0.41%, `chs/n.dtsc` 0.36%, `Fire__VooDoo_Studio_30_sec.wav` and its two packings 0.32%,
  `chs/m.dtsc` and `96-24.dts` and its packings 0.31%, `dts_es.dtsc` 0.27%, FATE's short samples up
  to 0.27% (`dx4/cs.dtsc` 0.07%), `lfe/l0.dtsc` 0.20%, `ES_6.1_16bit.dtsc` and its packing 0.18%,
  `pc/p1.dtsc` 0.17%, `open_bitrate.dtsc` 0.16%, `s2h.dtsc` and its packings, `mid.dtsc`, FFmpeg's
  `f3.dts`, `dtswavsample14.wav` and the two `sil` streams 0.12-0.13%, the rest 0.01-0.08%,
  `pk145/f1c.dts.be14` the least; three the same, none bigger). With their WAVs the sizes are format
  175's (the check lists' 67 runs 1447527 bytes, `s.2.dts`'s whole core with its WAV 76356, the
  Cymatics core 60631). On 12 of the streams (as for format 175) 57116414 bytes to 56943680
  (0.302%): the outside predictions alone, the first guess as before, 0.270%; the fit's value the
  first guess always 0.302% too, but FFmpeg's `f1.dts` and `f3.dts` 644 and 515 bytes bigger (by the
  counts 503 and 514 smaller); by 32 and a fourth 0.304%, but `f1c.dts`'s packing 42 bytes bigger (6
  smaller by 64), and kept to where it last was by a margin either way, or counted for the whole
  stream (`f1.dts` 210 smaller), or by the decisions' costs rather than hits, less; as a second
  guess after the first as before missed, less again (`dts_es.dtsc` 695 bytes smaller where the
  predictions alone make it 918). The fit grew in steps: of the first 12 things alone (one fit a
  channel), 0.196% (of scale 0.6 or 1.0, 0.190% and 0.196%; forgetting by 0.998 or 0.9995, 0.196%
  and 0.194%); the 3 more (the two channels before's values, the last move) 0.237%; the fit's value
  the first guess too 0.269% (the mean distance an 8th or a 32nd a scale factor, 0.267% and 0.270%);
  the two mean moves 0.279%; groups of subbands, 3, 4, 6 or 32 of them, 0.298%, 0.297%, 0.301% and
  0.280%; the whole's fit where the group's has had fewer than 32, 64, 128 or 256 (or 512 or 1024)
  scale factors, 0.301%, 0.302%, 0.302% and 0.302% (0.301% without). Offline, at the first half's
  least squares weights by channel, such a logistic's own cost on the second half against scn's:
  `chs/m.dtsc`'s first scale factors 3.28 bits each against 3.31, `mid.dtsc`'s 3.07 against 3.06,
  Fire's 3.60 against 2.98: in the family's decisions, not in their place. Tried on top of it and
  dropped: the last subframe's residuals' energy, all of it and its last 8's, against the last one,
  as two more things, 13-43 bytes smaller on `mid.dtsc`, `s2h.dtsc` and Fire, a byte bigger on
  `dts_es.dtsc`; the ADPCM predictors' LPC from the last 64 values less their quantizer's noise in
  the lag 0 correlation, 0-39 bytes bigger, or weighed toward the newest by 0.99 a value, 36 and 50
  bytes smaller on `mid.dtsc` and `s2h.dtsc`. For 0.69% more instructions without the WAV
  (`mid.dtsc`'s, compressing, 23876 million to 24042, and 0.70% decompressing, 23634 million to
  23799; FATE's 7-frame XCH sample 0.72% more, with its WAV 0.10%) and 0.4-0.6 MB more memory at the
  peak (`mid.dtsc` without its WAV 27.7 MB to 28.3, `s2h.dtsc` with its WAV 23.7 to 24.1: the fits'
  sums zeroed at every stream's start, and a bigger binary): the medians of 15 runs interleaved with
  format 175's build on this host, `mid.dtsc` without its WAV 345 KB/s to 344 compressing and 329 to
  336 decompressing, the XCH sample 260 to 257 and 231 to 263, and with its WAV 242 to 218 and 281
  to 309 (the host's noise more than the change).
  Since format 177 an unbound channel's ABITS, where not 0, have format 174's counts mixed with a
  map's: of the ABITS by y, the first scale factor (coded before them) less the subband's offset and
  the channel's level this subframe (`model_smp.inc`'s am_mix() and am_learn()). The encoders
  allocate by such a table: in `dtswavsample16.wav`'s subframes, at ABITS 10 and up, a channel's
  first scale factors less 5.55 times their ABITS and less their subband's offset spread by 1.61
  scale factors about their mean, as they would by 1.60 were each ABITS exactly 5.55 of them and the
  rest uniform. The level is the mean, over the channel's subbands coded so far this subframe at
  ABITS 2 and up, of the first scale factor less the subband's offset and the ABITS's centre (the
  mean y at it, each ABITS a 256th of it; 5 times the ABITS plus 10 before any), and before any of
  those the last subframe's; each subband's offset moves a 16th of the way to the first scale factor
  less the level and the centre. The map is two, of subbands 0-7 and 8-31, of the ABITS counted at
  y, each y between its two nearest whole values in proportion, each count from 0.05, a y's halved
  where they pass 128. Its probabilities are mixed with the counts' by a weight for how much of the
  level is the subframe's own (none, one subband's, more), each weight the map's posterior after an
  ABITS with a 20th shared back, from 0.2: the outside predictions of the first two decisions and of
  the rest (abits_val_n()). Without their WAVs, `s.2.dts`'s whole core 31256652 bytes to 31244852
  (62.50% of it to 62.48%), the 55 streams of the check lists 122526588 to 122194262 (0.271%:
  `dtswavsample16.wav` 0.82% (its ABITS 484 KB to 242), `dts_es.dtsc` 0.28%,
  `Fire__VooDoo_Studio_30_sec.wav` and its two packings 0.24%, `open_bitrate.dtsc` 0.21%,
  `chs/n.dtsc` 0.20%, `chs/m.dtsc` and `z192/z.dtsc` 0.17%, `96-24.dts` and its packings 0.12%,
  `lfe/l0.dtsc` 0.11%, the DTS:X 7.1.4 core and `ES_6.1_16bit.dtsc` and its packing 0.09%, FATE's
  short samples and `pc/p1.dtsc` up to 0.08%, `padded.dts`, `dtswavsample14.wav`, the two `sil`
  streams and FFmpeg's encodes 0.02-0.05%, `s2h.dtsc` and its packings 0.03%, `mid.dtsc` 0.025%, the
  rest 0.003-0.016%, `sur/s.dts` the least; one the same, none bigger). With their WAVs the sizes
  are format 176's (the check lists' 67 runs 1447527 bytes, `s.2.dts`'s whole core with its WAV
  76356, the Cymatics core 60631). On 12 of the streams (as for format 176) 56943680 bytes to
  56670254 (0.480%): at y's nearest whole value, one map, one weight with a 50th shared back, the
  counts halved at 1024, the offsets a 64th, 0.431% (the counts from 0.02 or 0.2, 0.431% and 0.430%;
  a 200th or a 20th shared back, 0.426% and 0.434%; halved at 256 or 4096, 0.441% and 0.415%; the
  offsets a 16th or a 256th, 0.435% and 0.418%; the centres a 64th or a 1024th, 0.413% and 0.423%);
  with a 20th shared back, the counts halved at 256 and the offsets a 16th, 0.443%; y between its
  two nearest, 0.464%; a weight for each of the three, 0.470% (a 10th shared back, 0.470%; the
  offsets an 8th, 0.462%; halved at 128, 0.471%); two maps, split at subband 8, 12 or 16, 0.480%,
  0.480% and 0.479%. Tried and dropped: a map for each PMODE (on Fire, `dts_es.dtsc` and
  `open_bitrate.dtsc` 10-81 bytes bigger); before the channel's own level this subframe, the last
  subframe's moved as the channel before's moved (0.471% where the three weights made 0.470%); the
  mixture's two likeliest values as the first two candidates, always or where the likeliest has half
  of it (379-2905 bytes bigger); the level's subbands weighed by the inverse of their ABITS's
  variance of y plus 0.25, 1 or 4 (Fire 475-814 bytes bigger); the last subframe's level in this
  one's mean as 0.5, 1 or 2 subbands' worth (`open_bitrate.dtsc` 233-411 bytes smaller, `chs/m.dtsc`
  189-734 bigger). The fits' sums of format 176 are zeroed where a channel first uses them, not at
  every stream's start, and with the WAV are never touched. For 0.25% more instructions without the
  WAV (`mid.dtsc`'s, compressing, 24042 million to 24102, and 0.15% decompressing, 23799 million to
  23834; FATE's 7-frame XCH sample 0.37% more, with its WAV 0.08% fewer) and no more memory but the
  binary's (the model's at the peak the same, `mid.dtsc` without its WAV 25.0 MB, `s2h.dtsc` with
  its WAV 20.0-20.4, which takes 43 fewer page faults; 0.3 MB more of the binary mapped): the
  medians of 15 runs interleaved with format 176's build on this host, `mid.dtsc` without its WAV
  328 KB/s to 345 compressing and 326 to 326 decompressing, the XCH sample 269 to 275 and 273 to
  268, and with its WAV 194 to 255 and 304 to 289 (the host's noise more than the change).
  Since format 178 that level is the mean of three by their precisions (`model_smp.inc`'s
  am_level()): the last subframe's; the channel before's this subframe plus the difference of the
  two channels' levels, which moves a 16th of the way to each subframe's; and each of the subframe's
  own subbands'. Each is weighed by the inverse of its variance, learned a 64th of the way each
  subframe: of the channel's level about its last one (from 9), about the channel before's plus the
  difference (from 9), and of a subband's about the subframe's mean (from 3). In `chs/m.dtsc`'s
  subframes (a channel's level by its subbands at ABITS 10 and up), a channel's level less the
  channel before's spreads by 1.7-2.9 scale factors where its move from its last subframe's spreads
  by 2.9-3.5 (Fire's 2.2-4.3 and 6.1-7.2); and on `mid.dtsc`, `chs/m.dtsc` and Fire the map alone
  would code the ABITS 8-12% smaller with each subband's level its subframe's other subbands' (which
  the decoder cannot have). Each of the two maps is now three, by how many subbands of its own the
  level has had (none, one, more); the counts from 0.02, a 10th of each weight shared back, the
  offsets a 24th of the way. Without their WAVs, `s.2.dts`'s whole core 31244852 bytes to 31241391
  (62.48% of it to 62.47%), the 55 streams of the check lists 122194262 to 122172276 (0.018%:
  `open_bitrate.dtsc` 0.044%, `dts_es.dtsc` 0.038%, `96-24.dts` and its packings 0.033%,
  `chs/n.dtsc` 0.032%, `ES_6.1_16bit.dtsc` and its packing 0.028%, Fire and its two packings 0.026%,
  `chs/m.dtsc` 0.022%, the two `sil` streams, `lfe/l0.dtsc`, `pc/p1.dtsc` and `padded.dts`
  0.017-0.018%, `dtswavsample16.wav` 0.015% (its ABITS 242 KB to 238), `dtswavsample14.wav` 0.012%,
  `Master_Audio_5.0_96khz.dtsc` 0.011%, FFmpeg's encodes 0.002-0.031%, `s2h.dtsc` and its packings
  0.008%, `mid.dtsc` 0.007%, `sur/s.dts` 0.004%, `3-1.dtsc` 0.002%; FATE's short samples from 2
  bytes smaller to a byte bigger, three of them a byte bigger, the DTS:X 7.1.4 core and the 14-bit
  packing of `f1c.dts` the same). With their WAVs the sizes are format 177's (the check lists' 67
  runs 1447527 bytes, `s.2.dts`'s whole core with its WAV 76356, the Cymatics core 60631). On 12 of
  the streams (as for format 177) 56670254 bytes to 56660250 (0.018%): the three by their
  precisions, learned a 64th of the way, 0.0077% (a 128th, 0.0075%); the maps each three, 0.0151%;
  the constants, 0.0177% (the counts from 0.01, 0.0149%). On four (`chs/m.dtsc`, Fire, `dts_es.dtsc`
  and `open_bitrate.dtsc`, 13023822 bytes): the channel before's level plus the difference in place
  of the last subframe's, 282 bytes smaller (the two's mean, 169; with a weight of its own for the
  map, 339); that as 0.5, 1, 2 or 3 subbands' worth in the subframe's mean, 1235, 1675, 1938 and
  1884 bytes smaller (at 1, the difference learned an 8th or a 32nd of the way, 1711 and 1599; only
  where there is a channel before's, the last subframe's then none, 1419; at 2, 1727); the three by
  their precisions learned an 8th, a 16th, a 32nd or a 64th of the way, 1189, 1683, 2062 and 2193
  (from other variances, the same; the priors' precisions 2, 3 or 5 times, 1733, 1251 and 403 at a
  32nd); the maps two (none of its own, some) or three, 2614 and 2827 (with format 177's level, 377
  and 625); then the counts from 0.01, 0.02 or 0.1, 3182, 3107 and 2322; a 50th or a 10th shared
  back, 2374 and 3032 (with the counts from 0.02, a 10th 3286, a 5th 3175; from 0.01, a 10th 3362);
  the offsets an 8th, a 24th or a 32nd of the way, 1865, 3421 (with the two before) and 2800; halved
  at 64 or 256, 2834 and 2545; the weights from 0.3, 2827 as from 0.2. Tried and dropped: an unbound
  channel's HF VQ vectors guessed from its own last subframe's too, beside format 173's guesses from
  the two earlier channels' (on Fire, `s2h.dtsc`, `mid.dtsc`, `dts_es.dtsc` and `open_bitrate.dtsc`
  34 bytes smaller in all). An unbound channel's flags for an ABITS of 0 are never set on
  `mid.dtsc`, `dts_es.dtsc`, `chs/m.dtsc` or `dtswavsample16.wav`, and cost 3-103 bytes of each:
  nothing there. For 0.015% more instructions without the WAV (`mid.dtsc`'s, compressing, 24102
  million to 24106, and 0.12% decompressing, 23834 million to 23863; FATE's 7-frame XCH sample 0.08%
  more, with its WAV the same) and 0.1 MB more memory without it (the six maps: `mid.dtsc` without
  its WAV 25.0 MB to 25.2 at the peak, 46 more page faults; `s2h.dtsc` with its WAV 20.3 to 19.8):
  the medians of 15 runs interleaved with format 177's build on this host, `mid.dtsc` without its
  WAV 321 KB/s to 320 compressing and 312 to 309 decompressing, the XCH sample 240 to 257 and 253 to
  237, and with its WAV 232 to 222 and 262 to 239 (the host's noise more than the change).
  Since format 179 an unbound channel's HF VQ subbands' scale factors, which the scale factors' pass
  codes after every channel's ABITS, have format 176's fit too: one of their own, of the same
  things, with a tally of its own for the first guess; and each such scale factor is this subframe's
  first for the fits after it (the subbands above, the channels after), as an ADPCM subband's is. A
  transient's second scale factor has a fit of its own, of its move from the first
  (`model_smp.inc`'s sf2_x()): of 1; the first's move from the last subframe's, and whether there is
  one; the transient's place; the channel before's second's move from its first at the subband,
  where it is a transient there too, and whether; the subband below's, the same; and the channel
  before's first's move from its last, and whether. Its logistic's scale is 0.85 times its mean
  distance from the fit's value, by channel, and its first guess by a tally of its own. And abn and
  scn are retuned on format 178's no-WAV dumps of format 166's set (abn's 53529 bytes there to
  53040, scn's 303468 to 302737). Without their WAVs, `s.2.dts`'s whole core 31241391 bytes to
  31231375 (62.47% of it to 62.45%), the 55 streams of the check lists 122172276 to 122096503
  (0.062%: FATE's short samples 1-13 bytes each smaller, 0.04-0.42% (`dx4/cs.dtsc` 0.06%), Fire and
  its two packings 0.218%, `padded.dts` 0.115%, `chs/n.dtsc` 0.082%, `dts_es.dtsc` 0.077%,
  `dtswavsample14.wav` 0.069%, `chs/m.dtsc` 0.065%, `dtswavsample16.wav` 0.063%, `ES_6.1_16bit.dtsc`
  and its packing and FFmpeg's `f3.dts` 0.058%, `lfe/l0.dtsc` 0.037%, the two `sil` streams
  0.030-0.033%, `open_bitrate.dtsc` and `96-24.dts` and its packings 0.029%, `mid.dtsc` 0.026%,
  `pc/p1.dtsc` 0.024%, `s2h.dtsc` and its packings 0.021%, `Master_Audio_5.0_96khz.dtsc` 0.021%,
  FFmpeg's other encodes 0.005-0.024%, `3-1.dtsc` 0.009%, `sur/s.dts` 0.002%; the DTS:X 7.1.4 core
  the same, `z192/z.dtsc` and the 14-bit packing of `f1c.dts` 4 bytes bigger). With their WAVs the
  sizes are format 178's (the check lists' 67 runs 1447527 bytes, `s.2.dts`'s whole core with its
  WAV 76356, the Cymatics core 60631). On 12 of the streams (as for format 178) 56660250 bytes to
  56618870 (0.073%): the two fits 0.0637%, with abn retuned 0.0639%, with scn too 0.0730%. On six
  (`chs/m.dtsc`, Fire, `dts_es.dtsc`, `open_bitrate.dtsc`, `mid.dtsc` and `s2h.dtsc`, 14555396
  bytes): the HF VQ subbands' fit, its scale factors not this subframe's first for the rest, 2135
  bytes smaller, and they so, 4161 (in the ADPCM subbands' fits instead, 1805; the first four HF VQ
  subbands' apart from the rest's, the same, none of these streams having more); the transients' fit
  as the outside prediction alone, 9745, and the first guess too, 10517 (with the transient's place
  in three and the ABITS, and the channel before's seconds' moves at the subbands either side,
  10482; with its transient's place against this one's, 10495). Tried and dropped: an unbound
  channel's first scale factor against the trend of its subband's last values, the last 8's energy
  or peak against the 8 before or the last subframe's (on `mid.dtsc` and `dts_es.dtsc` their
  correlation with the fit's error 0.02-0.06, the logistic alone no smaller). Offline, that
  logistic's scale chosen by the last ABITS, the subband, the fit's move, the scale itself or the
  channel would take 0.3-0.5% off its own cost, the logistic alone, with a bias by the fit's move
  0.4%: the fit's error is the scale factors' own (its value right a fifth of the time). For 0.08%
  more instructions without the WAV (`mid.dtsc`'s, compressing, 24106 million to 24126, and 0.08%
  decompressing, 23863 million to 23882; FATE's 7-frame XCH sample 0.20% more, with its WAV 0.02%)
  and less memory without it (`mid.dtsc` without its WAV 25.2 MB to 24.3 at the peak, 228 fewer page
  faults; `s2h.dtsc` with its WAV the same, 20.2-20.3 MB; 0.1 MB more of the binary mapped): the
  medians of 15 runs interleaved with format 178's build on this host, `mid.dtsc` without its WAV
  334 KB/s to 334 compressing and 330 to 335 decompressing, the XCH sample 209 to 186 and 256 to
  268, and with its WAV 232 to 236 and 262 to 261 (the host's noise more than the change).
  Since format 180 an unbound channel's ADPCM predictor has the channel before's at the subband this
  subframe, where that one predicts there, as the first candidate of both stages, and the last
  predictor second (`model_smp.inc`'s code_pvq_nw()); its PMODE is coded against the channel
  before's at the subband, and its TMODE against the subband below's and the channel before's at the
  subband, both in a place of sdn's contexts that had nothing there for them (tr). Without their
  WAVs, `s.2.dts`'s whole core 31231375 bytes to 31230804 (62.45% of it, as before), the 55 streams
  of the check lists 122096503 to 122071417 (0.021%: Fire and its two packings 0.216%, `96-24.dts`
  and its packings 0.033%, `dtswavsample16.wav` 0.019%, `dtswavsample14.wav` 0.007%, the two `sil`
  streams 0.005%, `chs/m.dtsc` and `chs/n.dtsc` 0.004-0.005%, `dts_es.dtsc`, `lfe/l0.dtsc`,
  `mid.dtsc`, `s2h.dtsc` and its packings and `padded.dts` 0.002-0.004%, the rest 0.0002-0.003%;
  FATE's short samples from 3 bytes smaller to a byte bigger, FFmpeg's encodes the same or a byte
  bigger, `sur/s.dts`, the DTS:X 7.1.4 core and the 14-bit packing of `f1c.dts` the same; `3-1.dtsc`
  8 bytes bigger, `ES_6.1_16bit.dtsc` and its packing 50). With their WAVs the sizes are format
  179's (the check lists' 67 runs 1447527 bytes, `s.2.dts`'s whole core with its WAV 76356, the
  Cymatics core 60631). On 12 of the streams (as for format 179) 56618870 bytes to 56606797
  (0.021%): the predictors alone 0.015% (`dtswavsample16.wav` 4854 bytes smaller, Fire 2961). On six
  (`chs/m.dtsc`, Fire, `dts_es.dtsc`, `open_bitrate.dtsc`, `mid.dtsc` and `s2h.dtsc`, 14543247
  bytes): the predictors 3225 bytes smaller (the last one first and the channel before's second,
  3111); then the PMODEs 392 more; then the TMODEs by the subband below's 294, by the channel
  before's 1628, by both 2279 (each only as whether it is a transient, 1143; the channel before's
  where coded, else the subband below's, 1642). Tried and dropped: the channel before's TMODE in the
  place of the value before in the subframe (P), which is the value's prediction where the subband
  has no last one: 937 bytes smaller on the six, but `dtswavsample14.wav` 2441 bigger. For 0.03%
  more instructions without the WAV (`mid.dtsc`'s, compressing, 24126 million to 24133, and
  decompressing, 23882 million to 23889; FATE's 7-frame XCH sample 0.02% more, with its WAV 0.03%
  fewer) and the same memory (`mid.dtsc` without its WAV 24.3 MB to 24.4 at the peak, 19 more page
  faults; `s2h.dtsc` with its WAV 19.9-20.3 MB): the medians of 15 runs interleaved with format
  179's build on this host, `mid.dtsc` without its WAV 349 KB/s to 344 compressing and 337 to 336
  decompressing, the XCH sample 271 to 276 and 277 to 273, and with its WAV 275 to 255 and 297 to
  292 (the host's noise more than the change).
  Since format 181 an unbound LFE's value is coded under a logistic outside prediction about the
  value of its fit (`model_smp.inc`'s lfe_val_n()), of scale 0.6 of the values' mean distance from
  the fit's, each value a quarter of the way, and 0.3 at least: whether it is the fit's value
  rounded, then its distance's magnitude and sign, each by the share of the values left. An unbound
  channel's ADPCM predictor has the channel two before's at the subband as a candidate too, the
  three first (the channel before's, the last one, the channel two before's) in the order of how
  often each has been the predictor in the channel (code_pvq_nw()). And sdn and vpn are retuned on
  format 181's no-WAV dumps of format 166's set (sdn's 30757 bytes there to 30579, vpn's 61570 to
  61533). Without their WAVs, `s.2.dts`'s whole core 31230804 bytes to 31223715 (62.45% of it to
  62.44%: its LFE values 93532 bytes to 91361, its predictors 260379 to 255913), the 55 streams of
  the check lists 122071417 to 122054023 (0.014%: `dtswavsample16.wav` 0.031%, `96-24.dts` and its
  packings 0.030%, Fire and its two packings 0.029%, `mid.dtsc` 0.025%, `dtswavsample14.wav` and
  `padded.dts` 0.014%, `s2h.dtsc`, its packings and `s2h2.dtsc` 0.009-0.010%, the two `sil` streams,
  `dts_es.dtsc` and `ES_6.1_16bit.dtsc` and its packing 0.007-0.009%, `sur/s.dts` 0.006%, the rest
  0.0001-0.003%; FATE's short samples from 2 bytes smaller to 3 bigger, three of them bigger,
  FFmpeg's encodes the same or up to 15 bytes smaller; `z192/z.dtsc` 10 bytes bigger). With their
  WAVs the check lists' 67 runs 1447527 bytes to 1447535 (`z192/z.dtsc` with its WAV 9 bytes bigger,
  the 14-bit packing of `f1c.dts` against `s2h.dtsc`'s WAV a byte smaller: channels the WAV doesn't
  bind), `s.2.dts`'s whole core with its WAV 76356 bytes and the Cymatics core 60631, as before. On
  12 of the streams (as for format 180) 56606797 bytes to 56594809 (0.021%): the LFE alone 0.0071%
  (`dtswavsample16.wav` 2567 bytes smaller, `padded.dts` 721, Fire 311), the predictors' order alone
  0.0021% (`chs/m.dtsc` 17 bytes bigger), the two 0.0094%, with sdn and vpn retuned 0.021%
  (`dtswavsample16.wav` 9112 bytes smaller, its LFE values 100475 to 97197, its predictors 256842 to
  252541). On eight (`chs/m.dtsc`, Fire, `dtswavsample14.wav`, `s2h.dtsc`, `mid.dtsc`,
  `ES_6.1_16bit.dtsc`, `dts_es.dtsc` and `open_bitrate.dtsc`): the LFE's logistic 1268 bytes
  smaller; of scale 0.7, 0.85 or 1.0 of the distance, each value a 16th of the way, 1097, 1061 and
  1019; 0.6 of it, an 8th or half of the way, 1212 and 1241; the fit of 12 or 16 values, 811 and
  228; the scale by the value's size too, 1042 and 876. Tried and dropped: an HF VQ subband's
  vectors against the transient's envelope (0.06 bits a vector); a flag for an HF VQ vector the
  subband's last one (nothing). For 0.04% fewer instructions without the WAV (`mid.dtsc`'s,
  compressing, 24133 million to 24122, and decompressing, 23889 million to 23873; FATE's 7-frame XCH
  sample 0.03% fewer, with its WAV 0.04% more) and the same memory (`mid.dtsc` without its WAV 24.4
  MB to 24.3 at the peak, 33 fewer page faults; `s2h.dtsc` with its WAV 20.0-20.3 MB): the medians
  of 15 runs interleaved with format 180's build on this host, `mid.dtsc` without its WAV 334 KB/s
  to 337 compressing and 331 to 336 decompressing, the XCH sample 274 to 272 and 259 to 269, and
  with its WAV 262 to 260 and 299 to 298 (the host's noise more than the change).
  Since format 182 the peak rule's path above ABITS 2 too, where it costs less: at each ABITS (26
  and up as one) where neither RMS cell has held but the peak rule's has (from 32 parts on, 97% of
  their peaks at 3/4 of the top index or more) and the fit isn't taken, the first 512 indexes are
  coded as before (smp's) and each is priced as well as the z path's logistic would have it (about
  the shrunk fit, of the peak rule's scale, over the indexes lo..hi, its probability's log in
  integers by `anal.inc`'s lg2tab; what smp's decisions cost, by the coder's sum of them, nacc);
  from then on that ABITS's values go the z path where it priced less (`model_smp.inc`'s code_q()).
  On `sur/s.dts` the switch takes it at ABITS 3-8, 10-12 and 14-16 (at 9 and 13 the z path's
  logistic would have priced the whole stream's values 0.7% and 0.2% dearer), on FFmpeg's `f1.dts`
  at 3-8 and 10-13, `f2.dts` 3-10, `f3.dts` 3-5, its `e_32000.dts` at 6-8, 10-12 and 15-17 and
  `e_44100.dts` at 3-4, 6-7, 10-11 and 13-16; not on `f4.dts` (its lattice: smp's coding there half
  the z path's cost or less) nor on `ff16src/e16.dts` but at ABITS 24. Without their WAVs, the 55
  streams of the check lists 122054023 bytes to 122023120 (0.025%, none bigger: `sur/s.dts` 0.33%,
  8651043 bytes to 8622847, FFmpeg's encodes 0.004-0.11%, `f1.dts` 1150 bytes smaller, `f3.dts` 423,
  `e_44100.dts` 412, `e_32000.dts` 386, `f2.dts` 257, `e16.dts` 40, the 14-bit packing of `f1c.dts`
  39; the rest the same), `s.2.dts`'s whole core 31223715 bytes to 31223716 (62.44% as before). With
  their WAVs the check lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core the same but for
  the format's byte. On 20 streams (the 12, `sur/s.dts` and FFmpeg's encodes, 70035026 bytes to
  70004162), the switch after 256, 1024 or 2048 indexes 27210, 30614 and 30348 bytes smaller,
  against 512's 30864 (at 256 `e16.dts` 136 bytes bigger, `f4.dts` 41); with the peak rule's cells
  by each ABITS to 26 (for 11 and up as one), 29985 (`e16.dts` 33 bytes bigger). Tried and dropped:
  the peak rule's path at every ABITS, with no switch, 103792 bytes bigger (`f4.dts` 105735,
  `e16.dts` 24440; `sur/s.dts` 22913 smaller), from ABITS 14 up alone `f4.dts` 4368 bytes bigger and
  `e16.dts` 21460, at 3-10 alone 22536 and 1584; a normal distribution's tail for code_index_nw()
  (or its mix with the logistic's), 5437 bytes bigger (`dtswavsample16.wav` 3955, `chs/m.dtsc` 1460;
  `mid.dtsc` 206 smaller); the z path's scale by the subband's own spread instead (no smaller); a
  gate on the indexes' low bits (`e16.dts`'s are as random as they come, and its z path still
  loses). Offline, on `sur/s.dts`: its subbands above 0 noise to the fit (the subband below's values
  and fit errors as regressors, R^2 0.001), smp's coding of them about the discrete normal
  distribution's cost at each ABITS; its parts' peaks within 0.875 of the top index or more in 99%
  of them at every ABITS, worth about 0.7 bits a part (3.7 KB a MB), most of which the switch takes.
  For 0.3-0.7% more instructions (callgrind: `mid.dtsc` without its WAV compressing 24122 million to
  24199, decompressing 23873 million to 23983; FATE's 7-frame XCH sample 0.7% more, with its WAV
  0.5%: the coder's test, at every decision, of whether to sum its cost) and the same memory
  (`mid.dtsc` without its WAV 24.3 MB at the peak, `s2h.dtsc` with its WAV 19.9-20.3 MB): the
  medians of 15 runs interleaved with format 181's build on this host, `mid.dtsc` without its WAV
  335 KB/s to 341 compressing and 334 to 341 decompressing, the XCH sample 267 to 270 and 273 to
  267, and with its WAV 256 to 261 and 292 to 296 (the host's noise more than the change).
  Since format 183 an unbound channel's first scale factor's fit (format 176's) has five more things
  (`model_smp.inc`'s sfl_x()): where in its cell the subband's last part fell, by its RMS (its
  indexes' energy over the RMS rule's, its scale factor's square times its samples), by its louder
  8-block's and by its peak index against the top index, each half the log2 of the ratio over the
  log2 of the scale factor table's step there, within -2..2, plus how far that part's scale factor
  lies from its subframe's first (where that first is the last one the fit moves from, else 0);
  where the channel before's last part fell by its RMS; and the running mean of the subband's level
  so found (that first plus the place by the RMS, each part an 8th of the way) against the last one.
  An RMS rule's scale factor, the entry nearest the part's RMS, says that RMS to within half a step;
  the indexes say where in the step it was, and so how far the next one has to go. Its logs are made
  as every build makes them, by frexp() and lg2tab's table (nw_log2()). And the peak rule's switch
  (format 182's) prices smp's coding by the coder's length (`coder.inc`'s coded_len(): 8 bits for
  each byte the range has been renormalized by, less the log2 of the range left, the coder's and the
  decoder's alike) rather than by summing each decision's cost, and takes the z path where its price
  less a 256th of it is the less: the logistic's price runs 0-1.1% over what the z path codes
  (`sur/s.dts`'s at ABITS 3-15), and format 182's sum of rounded-down logs ran about as far over
  smp's. Without their WAVs, the 55 streams of the check lists 122023120 bytes to 122006026 (0.014%:
  `dtswavsample16.wav` 4232 bytes smaller, `chs/m.dtsc` 3406, `chs/n.dtsc` 2622, `lfe/l0.dtsc` 1258,
  `padded.dts` 867; 22 bigger, by 1-14 bytes: FATE's 7- and 14-frame samples 1-6, `s2h.dtsc` and its
  two packings 11, `mid.dtsc` 7, the 14-bit packing of `f1c.dts` 14), `s.2.dts`'s whole core
  31223716 bytes to 31222941 (62.44% as before). With their WAVs the check lists' 67 runs,
  `s.2.dts`'s whole core and the Cymatics core the same but for the format's byte. On 20 streams
  (the 12, `sur/s.dts` and FFmpeg's encodes) 70004162 bytes to 69994174 (0.014%:
  `dtswavsample16.wav` 4232 bytes smaller, `chs/m.dtsc` 3406, `padded.dts` 867, Fire 581,
  `open_bitrate.dtsc` 141; `s2h.dtsc` 11 bytes bigger, `mid.dtsc` 7, the XCH sample 2). On the 12:
  the place by the RMS, by the louder 8-block or by the peak alone 7498, 4185 and 4147 bytes
  smaller, the RMS's and the 8-block's 7670, the RMS's and the peak's 7828, the three 8034; with the
  channel before's too 8648, with the running mean 8659, with both 9394. The switch priced by the
  coder's length at par: `sur/s.dts` 6530 bytes bigger; less a 512th, a 256th, a 128th or a 64th of
  the price, on FFmpeg's encodes and `sur/s.dts` 167 bytes bigger, 342 smaller, 2435 and 4897 bigger
  than by format 182's sum. Tried and dropped: an HF VQ subband's vector's place (its entry's RMS
  and peak against its scale factor's, in its own fit), 17 bytes smaller on the 12. For the same
  instructions compressing or 0.1-0.4% fewer (callgrind: `mid.dtsc` without its WAV 24199 million to
  24180, FATE's 7-frame XCH sample 0.2% fewer, with its WAV 0.4%: format 182's sum gone), 0.8% more
  decompressing (`mid.dtsc` without its WAV 23983 million to 24169: the coder's count of the bytes
  it has renormalized by, kept at every decision) and the same memory (`mid.dtsc` without its WAV
  24.4 MB at the peak, `s2h.dtsc` with its WAV 20.0-20.3 MB): the medians of 15 runs interleaved
  with format 182's build on this host, `mid.dtsc` without its WAV 338 KB/s to 334 compressing and
  332 to 322 decompressing, the XCH sample 253 to 249 and 260 to 274, and with its WAV 252 to 248
  and 291 both.
  Since format 184 two things more about the spread of an unbound channel's indexes. Where a cell's
  rule holds (an RMS rule's, the louder 8-block's or the learned cell), the z path's logistic
  (format 162's, about the shrunk fit) takes its scale times 2^(0.6 u) (`model_smp.inc`'s NW_ZU, in
  code_q()), u where the subband's last part fell by its RMS (format 183's nw_u) against this part's
  scale factor, in the log2 of the RMS, within half the scale factor table's step there (2^x by the
  first five terms of its series): a part's RMS lies, within its cell, near where the last one's
  did. And where the subband's step changes, the spreads (format 160's) follow the step over its
  scale factor's 3/8 power (the root of its root times its root's root, nw_qr) rather than over its
  root: as a scale factor grows, the fit's residuals grow by its 3/8 power, not by its half. Without
  their WAVs, the 55 streams of the check lists 122006026 bytes to 121991458 (0.012%:
  `dtswavsample16.wav` 4576 bytes smaller, `padded.dts` 1015, Fire 850 (two test packings of it 849
  and 856), `sil/v.dtsc` 651, `sil/t.dtsc` 633, `mid.dtsc` 372, FFmpeg's `f2.dts` 388; 7 bigger:
  FFmpeg's `f4.dts` and its packing 172 bytes each, `chs/n.dtsc` 31, `e16.dts` 16, FATE's XLL XCH
  sample 5, `lfe/l0.dtsc` 3, the 14-bit packing of `f1c.dts` 1), `s.2.dts`'s whole core 31222941
  bytes to 31212545 (62.44% to 62.41%). With their WAVs the check lists' 67 runs, `s.2.dts`'s whole
  core and the Cymatics core the same but for the format's byte. On 20 streams (the 12, `sur/s.dts`
  and FFmpeg's encodes, 69994174 bytes to 69985455): the scale's tilt alone at 0.4, 0.5, 0.6 or 0.75
  2934, 3401, 3713 and 4000 bytes smaller (at 0.75 `padded.dts` 89 bytes bigger and `3-1.dts` 64);
  the spreads' exponent alone at 0.3, 0.375, 0.4 or 0.625 3729, 5026 and 4902 bytes smaller and
  15585 bigger (at 0.375 `chs/m.dtsc` 350 bytes bigger and `f4.dts` 171, `dtswavsample16.wav` 2087
  smaller and `padded.dts` 996); both 8719 smaller, with 0.4's exponent 8572. Tried and dropped: the
  RMS rule's budget (format 162's) with its mean square tilted alike, at half the place 566 bytes
  smaller (`Fire__VooDoo_Studio_30_sec.wav` 476 bigger, `chs/m.dtsc` 264, `3-1.dts` 196), at all of
  it 4701 bigger; the louder 8-block's budget (format 164's) by that block's place, 360 smaller and
  551 bigger; the exponent by the change's direction, the root where the scale factor rose and its
  root's root where it fell or the other way round, 5383 and 15359 bytes bigger (a scale factor up
  and back down then leaves the spread changed); the exponent learned per channel, from the root, by
  the gradient of the residuals' log-loss (as format 172's blend is), 11004-15172 bytes bigger
  (`dtswavsample16.wav` 13-17 KB: the spreads weigh the fits' samples too, which the gradient leaves
  out). Offline, on `mid.dtsc`'s and `dtswavsample16.wav`'s fit-path indexes without their WAVs: the
  logistic's scale as it is the cheapest of 0.8-1.25 times it, a scale from the RMS of the subband's
  residuals in a window about each (±4 to ±32 samples, the residual itself left out) 0.4-1.6%
  dearer; the fit's gain on the indexes 11-12 dB in subband 0, 6-10 dB in subband 1, 4.3-6.1 dB
  above; so what is left there is the fit's to take. And the coder counts the bytes it renormalizes
  by (format 183's nsh) in its byte loops rather than at every decision. For 0.2% more instructions
  compressing (callgrind: `mid.dtsc` without its WAV 24180 million to 24228; FATE's 7-frame XCH
  sample 0.05% more, with its WAV 0.03%), 0.4% fewer decompressing (`mid.dtsc` without its WAV 24169
  million to 24068: the byte count's) and the same memory (`mid.dtsc` without its WAV 24.4 MB at the
  peak, `s2h.dtsc` with its WAV 19.9-20.3 MB): the medians of 15 runs interleaved with format 183's
  build on this host, `mid.dtsc` without its WAV 340 KB/s to 332 compressing and 328 to 326
  decompressing, the XCH sample 278 to 271 and 272 to 268, and with its WAV 269 to 262 and 296 to
  293.
  Since format 185 the cascade's least squares part (format 169's, of the 2 nearest earlier
  channels' errors and values of the sample) is two fits of the same, forgetting by 0.9 and by 0.97
  a sample (`model_smp.inc`'s NWC_LAM and NWC_LAM2: nwc_R, nwc_Rs), the one whose errors' mean
  (format 171's measure, nwc_m2 and nwc_m2s) has been the less taken; and the blend of the cascade's
  parts (format 171's) two as well, forgetting by 0.997 and by 0.98 (NWB_LAM, NWB_LAM2), the faster
  one's taken where its mean is under 0.99 of the other's (NWB_K). What an earlier channel's error
  says of this one's holds for a few samples in some streams and for some tens in others: one fit
  forgetting by 0.94 rather than 0.85, `dtswavsample16.wav` 43480 bytes smaller and Fire 12598
  bigger; the two, both smaller. With them the no-WAV model's older constants retuned: the NLMS
  fit's step 0.1 of the power (NWC_MU, 0.08 before), the long fit's forgetting 0.996 (NW_LAML,
  0.9965), the fits' weights' NW_WG 0.15 (0.25), the fast spread a 6th a sample (NW_BF, an 8th) and
  its blend's step 0.008 (NW_BE, 0.005), the channel's logistic scale within 0.65..1 (NW_LCL and
  NW_LCH, 0.7..0.9) by steps of 0.004 (NW_LCE, 0.002). And the two least squares solves, the blend's
  and the cascade's (nwb_solve(), nwc_solve()), by the pivots themselves rather than over their
  inverses: 4 and 10 fewer divisions at every sample, the 4 by 4 solve about 15% quicker (`e16.dts`
  83 bytes smaller, the rest the same). Without their WAVs, the 55 streams of the check lists
  121991458 bytes to 121814538 (0.145%: `dtswavsample16.wav` 82700 bytes smaller, `lfe/l0.dtsc`
  20682, `chs/m.dtsc` 14587, `sil/t.dtsc` 10984, `sil/v.dtsc` 10964, `padded.dts` 9025, `pc/p1.dtsc`
  5934, `chs/n.dtsc` 5374, `96-24.dts` and its packings 2772 each, FFmpeg's `f2.dts` 2654; 19
  bigger: `sur/s.dts` 221 bytes, `s2h2.dtsc` 103, `Master_Audio_5.0_96khz.dts` 93, `s2h.dtsc` and
  its packings 72 each, `f3.dts` 32, `e16.dts` 28, FATE's 7- and 14-frame samples 2-16), `s.2.dts`'s
  whole core 31212545 bytes to 31208782 (62.41% as before). With their WAVs the check lists' 67
  runs, `s.2.dts`'s whole core and the Cymatics core the same but for the format's byte. On 20
  streams (the 12, `sur/s.dts` and FFmpeg's encodes, 69985442 bytes to 69870666): the one fit
  forgetting by 0.9, 0.92, 0.94 or 0.96 31846, 42112, 46734 and 36918 bytes smaller (by 0.8 31987
  bigger); the two, at 0.85 and 0.94, 0.85 and 0.97, 0.8 and 0.96, 0.9 and 0.96 or 0.9 and 0.97,
  59905, 56998, 60883, 62593 and 61303 smaller (Fire between 2024 smaller and 2142 bigger); with the
  constants 99942 smaller; the second blend at 0.98 by the less of the two means, or under 0.95,
  0.97 or 0.99 of the other's, 13112, 8047, 11511 and 14951 smaller still (by the less, `padded.dts`
  852 bytes bigger and `open_bitrate.dtsc` 537: the switch's noise), at 0.95, 0.97 or 0.985 by the
  less 10116, 12930 and 12256. On the 55 and `s.2.dts`'s core: the slow fit at 0.96 rather than
  0.97, 1097 and 1748 bytes bigger; NW_WG 0.25 as before, 3746 bigger and 1064 smaller; NW_LCL 0.7
  as before, 6061 bigger and 2164 smaller; the faster blend under 0.97 of the other's, 3687 bigger
  and 438 smaller. Tried and dropped: the two fits both among the blend's inputs, 3158 bytes bigger
  than the one taken; the 3 or 4 earlier channels' errors in the fit (5 or 6 regressors, one fit at
  0.94), 3217 and 7315 bigger; the long fit (format 168's) in subbands 4 or 4 and 5 too, 13592 and
  20222 smaller, all but 1688 and 2426 of it `dtswavsample16.wav`'s, for 2.8% and 5.6% more
  instructions; the constants a step further, NWC_MU 0.12 5090 smaller (13 of the 20 bigger),
  NW_LAML 0.995 9108 smaller (the other 19 1165 bigger), NW_WG 0.1, NW_LCL 0.6, NW_BF 5, NW_BE
  0.012, NW_LCE 0.006, NWB_LAM 0.996 within 2228 (the other 19 none smaller by 300), NWC_LAM2 0.95
  1193 bigger, NW_LAM 0.998 99 smaller, the cascade's means a 128th a sample 644 bigger. For 1.7%
  more instructions compressing (callgrind: `mid.dtsc` without its WAV 24228 million to 24634;
  FATE's 7-frame XCH sample 2.4% more, with its WAV the same), 1.7% more decompressing (24068
  million to 24474) and the same memory (`mid.dtsc` without its WAV 24.4 MB at the peak, `s2h.dtsc`
  with its WAV 19.9-20.2 MB): the medians of 15 runs interleaved with format 184's build on this
  host, twice, `mid.dtsc` without its WAV 332 KB/s to 320 and 316 to 300 compressing, 314 to 319 and
  304 to 301 decompressing, the XCH sample 228 to 239 and 255 to 252, 246 to 254 and 263 to 252, and
  with its WAV 245 to 248 and 234 to 250, 285 to 279 and 277 to 283 (the host slower than at format
  184's: its build compressed `mid.dtsc` at 332 KB/s then, at 332 and 316 now).
  The same output since in 13.8% fewer instructions without the WAV (callgrind: `mid.dtsc` 24634
  million to 21226 compressing, 24474 to 20995 decompressing; FATE's 7-frame XCH sample 183.4
  million to 159.8) and 1.1% fewer with it (that sample 177.4 million to 175.4, `s2h.dtsc` 16099 to
  15922): the fits' Cholesky (nw_refit()) by blocks of 4 columns, each entry's products the same,
  in the same order, as column by column, and L z = c one more row of it; code_index_nw()'s tails
  at the ends of the magnitude's interval kept, each of the mantissa's decisions finding only its
  midpoint's, the lengths' edges found by stepping on from the last one; nw_bud()'s pieces put in
  order as they are made; the rings read newest first as two runs (nw_rev()); code_rank()'s 33
  least keys alone kept in order, each put in place by halving; and code_q() by code of its own for
  a channel the WAV binds and for one it doesn't (code_q_t(): with the rest alone the bound
  channels' 0.4% more, their registers allocated otherwise). The same memory (`mid.dtsc` without
  its WAV 24.4 MB at the peak, `s2h.dtsc` with its WAV 19.9-20.3 MB); the medians of 15 runs
  interleaved with format 185's first build on this host, twice, `mid.dtsc` without its WAV 325
  KB/s to 385 and 330 to 387 compressing, 322 to 373 and 317 to 379 decompressing, the XCH sample
  265 to 272 and 253 to 274, 260 to 271 and 253 to 267, and with its WAV 259 to 261 and 255 to 291,
  298 to 284 and 291 to 300.
  Since format 186 the cascade's NLMS part (format 169's) is five fits of the same, stepping by 0.1
  (as before), 0.25, 0.03, 0.01 and 0.003 of the power (`model_smp.inc`'s NWC_MU and nwc_mux()),
  each by its own error, its value theirs weighed by (m / m_i)^32, m_i a fit's errors' mean (format
  171's measure) and m the least of them; the weighed value's own errors' mean is the part's. And
  the cascade's four choices (the fit alone, with the NLMS part, with both parts, the blend after
  its warm-up), where the one whose mean had been the least was taken, are weighed so too, by (m /
  m_k)^64 (each power by squaring, + - * / alone). A fast fit follows what moves, a slow one is the
  surer where little does; the weights take each where its errors have been the fewer, both where
  they are near. Without their WAVs, the 55 streams of the check lists 121814538 bytes to 121710351
  (0.086%: `dtswavsample16.wav` 47030 bytes smaller, `chs/n.dtsc` 7835, `chs/m.dtsc` 7782,
  `lfe/l0.dtsc` 6234, Fire's WAV and its two packings 5706-5751 each, `padded.dts` 4377,
  `pc/p1.dtsc` 2228, `dtswavsample14.wav` 2077, the two `sil` streams 1840 and 1851; 17 bigger:
  FFmpeg's `f4.dts` and its packing 1953 bytes each (0.27%), its 16-bit `e16.dts` 1071, FATE's 7-
  and 14-frame samples 2-59 bytes, the DTS:X 7.1.4 core 4), `s.2.dts`'s whole core 31208782 bytes
  to 31188610 (62.41% to 62.37%). With their WAVs the check lists' 67 runs, `s.2.dts`'s whole core
  and the Cymatics core the same but for the format's byte. Against format 185, on the 55 and
  `s.2.dts`'s core: one more fit, the one whose mean had been the less taken, at 0.25 or 0.03,
  29006 and 9946 bytes smaller (the core 468 and 6304); two more, at 0.25 and 0.03, 0.2 and 0.03,
  0.35 and 0.03 or 0.25 and 0.05, 37795, 34898, 36535 and 36962 (the core 5804-6868); three (0.25,
  0.03, 0.01) 43921 (the core 7405); those three weighed by 1 / m_i^P, P 4, 8, 16 or 32, 45082,
  53828, 61538 and 63973 (the core 4020-10975), with 0.003 too at 16, 67099; the choices weighed
  too, by 1 / m_k^4 or 1 / m_k^16, 28057 and 90159, by (m / m_k)^32, ^64 or ^128, 102748, 98689
  and 89736 (the core 19334, 19223 and 17919); with 0.003 too, at 32 and 64, 104187 (the core
  20172). Tried and dropped: the cascade's two least squares fits weighed so too, and its two
  blends, 107068 and 108748 bytes smaller but `s.2.dts`'s core 1763 and 3411 bigger; the choices
  by the least in the warm-up, the same within 7 bytes; a fast least squares fit of the subband's
  last 8 values (forgetting by 0.98) among the blend's inputs, 4341 bigger; the long fit in subband
  4 too (format 185's NW_BL 5 again), 15250 smaller still, 10618 of it `dtswavsample16.wav`'s, for
  2.8% more instructions. For 2.2% more instructions without the WAV (callgrind: `mid.dtsc` 21226
  million to 21697 compressing, 20995 to 21466 decompressing; FATE's 7-frame XCH sample 159.8
  million to 165.3, with its WAV the same, 175.4 and 175.3) and 0.2 MB more memory at the peak
  (`mid.dtsc` without its WAV 24.4 MB to 24.5-24.6, `s2h.dtsc` with its WAV 20.0-20.3 MB to
  20.1-20.4): the medians of 15 runs interleaved with format 185's sped-up build on this host,
  twice, `mid.dtsc` without its WAV 381 KB/s to 367 and 383 to 371 compressing, 366 to 365 and 380
  to 362 decompressing, the XCH sample 257 to 258 and 229 to 225, 278 to 255 and 257 to 229, and
  with its WAV 254 to 257 and 206 to 228, 292 to 285 and 261 to 247.
  Since format 187, where the stream's scale factors keep to their rule (format 162's gate, the
  RMS rule's, or format 164's, the louder 8-block's: `model_smp.inc`'s nw_rule()), the long and
  short fits' values in the subbands under NW_BL (format 168's), where the one whose errors' mean
  square had been the less was taken, are weighed by (m / m_i)^4 (NW_SWP), and the fit's value
  shrunk and as it is (format 162's), where the one whose mean distance had been the less was
  taken, by (m / m_i)^8 (NW_SSP); the logistic's scale is the root of the spread's square plus the
  cascade's four choices' variance about their weighed value and the two fits' (by their weights),
  each times a weight of the channel's from 0, learned by the log-loss's gradient as the spread's
  blend is (nw_hl, nw_hd); and the NLMS fits step by s / sqrt(s^2 + 0.05 e^2) of their errors
  (NWC_RK), robust to the errors they can't follow as the fits' samples are weighed. A switch's
  choice is as good as its last errors, and near a tie the two are worth both; where the choices or
  the fits disagree, the residual is surer to be far. FFmpeg's encodes (their parts' peaks keep to
  the peak rule, nw_rule() false) keep the choices. Without their WAVs, the 55 streams of the check
  lists 121710351 bytes to 121626069 (0.069%: `dtswavsample16.wav` 47913 bytes smaller,
  `chs/m.dtsc` 6566, `lfe/l0.dtsc` 5176, `chs/n.dtsc` 4776, `padded.dts` 2332, `pc/p1.dtsc` 1910,
  `dtswavsample14.wav` 1831, Fire's WAV and its two packings 1247-1284 each, the two `sil` streams
  1126 and 1136; 11 bigger: FFmpeg's 16-bit `e16.dts` 851 bytes (0.08%), `e_32000.dts` 185,
  `f3.dts` 142, `e_44100.dts` 126, FATE's 7- and 14-frame samples 5-28 each, 48 smaller in all),
  `s.2.dts`'s whole core 31188610 bytes to 31176771 (62.37% to 62.34%). With their WAVs the check
  lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core the same but for the format's byte.
  Against format 186, on the 55 and `s.2.dts`'s core, each alone: the fits weighed everywhere, by
  (m / m_i)^P, P 1, 2, 4, 8 or 16, 10206, 17807, 21209, 18954 and 14073 bytes smaller (the core
  1095 bigger to 4924 smaller); the choices' variance in the scale's square 14167 (the core 948),
  the NLMS fits' spread too 15372; the robust steps at 0.02, 0.05, 0.15 or 0.5, 13097, 21505,
  17592 and 2213 (the core 4 smaller to 2664 bigger); the shrink weighed everywhere, P 4, 16, 32 or
  64, 6190, 15750, 15598 and 12965, but FFmpeg's encodes 18009, 8441, 4642 and 2355 bigger.
  Together, ungated (the shrink at 16), 73197 smaller, FFmpeg's encodes 10686 bigger; behind the
  gate (the shrink at 32) 76898, the fits behind it too 78728 (FFmpeg's encodes 657 bigger), with
  the two fits' variance 79640, the shrink at 16 or 8 83322 and 84282. Tried and dropped: the
  shrink, or the fits too, soft or hard per channel by their running mean distances, 2340 and 7282
  less smaller than the soft shrink alone (the core 2271 and 5601 bigger); the robust steps only
  after the subband's warm-up, the short samples 273 smaller but the rest 3337 bigger (the slowest
  fits keep what they learn early), or behind the gate too, 930 bigger (FFmpeg's encodes 638
  smaller); the blend's third input by the hard choice, 567 bigger; the earlier channel's surprise
  in the scale, 19561 smaller but the core 1087 bigger; a second short fit forgetting faster, 18387
  smaller but the core 17492 bigger; the cascade's two least squares fits and its two blends
  weighed so too, 19998 bigger and 6048 smaller (the core 4687 and 3624 bigger). For 0.6% more
  instructions without the WAV (callgrind: `mid.dtsc` 21697 million to 21834 compressing, 21466 to
  21601 decompressing; FATE's 7-frame XCH sample 165.3 million to 166.5, with its WAV the same,
  175.3 and 175.4) and the same memory (`mid.dtsc` without its WAV 24.6 MB at the peak, `s2h.dtsc`
  with its WAV 19.9-20.3 MB): the medians of 15 runs interleaved with format 186's build on this
  host, twice, `mid.dtsc` without its WAV 354 KB/s to 350 and 374 to 366 compressing, 349 to 355
  and 362 to 355 decompressing, the XCH sample 270 to 266 and 272 to 266, 267 to 272 and 276 to
  274, and with its WAV 278 to 279 and 264 to 267, 309 to 311 and 274 to 280.
  Since format 188 the long fit (format 168's) is in the subbands under 8 (NW_BL, 4 before); in
  those from 4 up (NW_BS) it forgets by NW_LAM (0.9985) as the short fits do, not by NW_LAML, and
  is refitted every other 16 samples, the short one from its sums' first rows every 16 still (the
  same values as the whole's); where the stream's scale factors keep to their rule (nw_rule()),
  the cascade's four choices are weighed by (m / m_k)^32, half NWC_PT, not ^64; the scale's
  weights learn at 0.008 (NW_HE, 0.004 before); and there the logistic's scale is the root of
  format 187's square plus nw_hz times the spread's square times z^2 - 1, z the same channel's
  subband below's surprise at the sample (its residual's distance from its fit's value over its
  spread, its 8 values coded before this subband's), at a quarter of the spread's square at
  least, nw_hz the channel's, learned as format 187's weights are. What moves a subband's value
  far from its fit (an onset, a burst of noise) moves its neighbour's at the same moment; and the
  long fit gains past subband 3 where its memory is the short one's. Without their WAVs, the 55
  streams of the check lists 121626069 bytes to 121556489 (0.057%: `dtswavsample16.wav` 36280
  bytes smaller, `lfe/l0.dtsc` 7757, `chs/n.dtsc` 6742, `pc/p1.dtsc` 5632, `chs/m.dtsc` 3312,
  Fire's WAV and its two packings 1120-1144 each, `dtswavsample14.wav` 1019; 24 bigger, 918 bytes
  in all: FFmpeg's `f4.dts` and its packing 156 each, `s2h.dtsc` and its two packings 70 each,
  FATE's short samples 1-23 each), `s.2.dts`'s whole core 31176771 bytes to 31159061 (62.34% to
  62.31%). With their WAVs the check lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core
  the same but for the format's byte. Against format 187, on the 55 and `s.2.dts`'s core, each
  alone: the long fit to subband 4, 5 or 7, 17289, 27622 and 44874 bytes smaller (the core 1455,
  2873 and 4314), to 5 and 7 for 4.1% and 8.2% more instructions; the choices' power halved where
  the rule holds 9060 (the core 687; everywhere 4083, doubled 12524 bigger); NW_HE 0.008 716
  (0.002 761 bigger); the surprise 22584 (the core 7326) but FFmpeg's encodes 2414 bigger. With
  the long fit to 7, the halved power and NW_HE, 55322 (the core 5264); the long fit forgetting
  as the short ones from subband 4 up 54017 (13432), at 0.9975 59926 (11310); refitted every
  other 16 from 4 up 53482 (5556) for 5.4% more instructions, not 8.1%, everywhere 37810 (5721)
  for 2.6%; the surprise too 68978 (9352; FFmpeg's encodes 2766 bigger), behind the rule's gate
  71883 (9463; FFmpeg's 137), one-sided (z > 1 alone) 69687 (10431); ungated with the slower
  forgetting 68541 (17599); all of it 69580 (17710). Tried and dropped: a second surprise term
  with a weight of its own, the subband below's either side of the sample 2096 smaller, the one
  two below's 200 bigger, the earlier channel's 2740 smaller, but the core 1041, 2475 and 6098
  bigger; the surprise's one-sided part too, 15023 bigger; the earlier channel's surprise alone
  (as format 187 found) 7364-14200 smaller but the core 1962-2255 bigger; the NLMS fits' power
  doubled outside the gate 6736 smaller but `sur/s.dts` 3345 bigger; format 187's constants a
  step either way (NWC_P 16 or 64, NW_SWP 2 or 8, NW_SSP 4, NW_HL 2 or 8, NWC_RK 0.03 or 0.08)
  16-8399 bigger. For 5.6% more instructions without the WAV (callgrind: `mid.dtsc` 21834 million to
  23059 compressing, 21601 to 22820 decompressing; FATE's 7-frame XCH sample 166.5 million to 184.7,
  the long fits' first refits in 4 more subbands; with its WAV the same, 175.4 and 175.3) and 0.3 MB
  more memory at the peak (`mid.dtsc` without its WAV 24.6 MB to 24.9, `s2h.dtsc` with its WAV
  19.9-20.3 MB to 19.8-20.0): the medians of 15 runs interleaved with format 187's build on this
  host, twice, `mid.dtsc` without its WAV 355 KB/s to 341 and 357 to 345 compressing, 367 to 342 and
  348 to 337 decompressing, the XCH sample 244 to 208 and 243 to 209, 232 to 205 and 212 to 212, and
  with its WAV 218 to 251 and 252 to 270, 276 to 289 and 294 to 278.
  Since format 189 the long fit is in the subbands under 14 (NW_BL, 8 before), those from 8 up
  (NW_B4) refitted every 4th 16 samples, not every other (the short one from the long one's sums'
  first rows every 16 still); the subband below's surprise's weight in the logistic's scale learns
  at 0.001 (NW_HZ), not at NW_HE's 0.008; and, where the stream's scale factors keep to their rule,
  the scale's square gains nw_hc times the spread's square times z^2 - 1 too, z the channel before's
  surprise in the subband at the sample (its 8 values coded before this channel's), nw_hc learned as
  nw_hz: what moves one channel's values far from their fit moves the next one's at the same moment.
  Without their WAVs, the 55 streams of the check lists 121556489 bytes to 121497513 (0.049%:
  `dtswavsample16.wav` 21508 bytes smaller, `lfe/l0.dtsc` 7424, `pc/p1.dtsc` 6249, `chs/n.dtsc`
  5968, `chs/m.dtsc` 2501, the silences `sil/t.dtsc` and `sil/v.dtsc` 1896 and 1878, `padded.dts`
  1709, Fire's WAV and its two packings 1512-1519 each; 13 bigger, 397 bytes in all: FFmpeg's 32 kHz
  encode `e_32000.dts` 293, the others 1-20 each), `s.2.dts`'s whole core 31159061 bytes to 31139378
  (62.31% to 62.27%). With their WAVs the check lists' 67 runs, `s.2.dts`'s whole core and the
  Cymatics core the same but for the format's byte. Against format 188, on the 55 and `s.2.dts`'s
  core, each alone: the long fit to subband 9, 11, 13 or 15, refitted every 4th 16 samples from
  subband 4 up (to 9 every other), 12681, 21175, 29607 and 33060 bytes smaller (the core 5506, 9887,
  14513 and 18360) for 2.6%, 2.5%, 4.5% and 6.4% more instructions; to 11 refitted every other 16
  from 4 up 24984 (10191) for 5.1%, every 4th from 8 up 24108 (10049) for 3.9%; nw_hz's rate 0.004,
  0.002, 0.001, 0.0005 or 0.00025, 7857, 11286, 12323, 12057 and 11292 smaller (the core 2976, 4584,
  5392, 5745 and 5863), 0.016 15306 bigger, the surprise off (rate 0) 17055 bigger; with nw_hz at
  0.001, the channel before's surprise 14482 smaller still (the core 332 bigger), the same subband's
  at the sample before 1238 (213 bigger), NW_HE 0.016 or 0.004 550 smaller and 418 bigger. All of it
  58976 (19683); refitted every 4th 16 from subband 4 up instead, 56197 (19519; FFmpeg's 32 kHz
  encode 433 bigger) for 1.1% fewer instructions. Tried and dropped: nw_hz by 2 or 3 groups of
  subbands, 3118 and 4895 bigger; forgetting from subband 8 up by 0.999 (the long fit to 11) 3919
  bigger (the core 211 smaller); the cascade's least squares part by the subband below's fit error
  of the sample, 119837 bigger (the core 7377); the scale's floor an eighth or a half of the
  spread's square, 526 smaller and 949 bigger. The fits' Cholesky (nw_chol()) each row below a block
  of 4 columns its 4 entries in turn, and their sums (nw_add()) a block's 4 rows at once: the same
  values, 4.8% fewer instructions. For about the same instructions without the WAV (callgrind:
  `mid.dtsc` 23059 million to 23013 compressing, 22820 to 22777 decompressing; FATE's 7-frame XCH
  sample 184.7 million to 184.8; with its WAV 175.3 and 175.4) and 0.5 MB more memory at the peak
  (`mid.dtsc` without its WAV 24.9 MB to 25.3, `s2h.dtsc` with its WAV 19.9-20.0 MB to 20.3): the
  medians of 15 runs interleaved with format 188's build on this host, twice, `mid.dtsc` without its
  WAV 327 KB/s to 331 and 341 to 332 compressing, 339 to 324 and 349 to 336 decompressing, the XCH
  sample (7 KB) 218 to 199 and 235 to 219, 240 to 223 and 235 to 218 (a millisecond more to start,
  the long fit's sums in 6 more subbands: of 60 runs interleaved the least 24.1 ms to 24.8, the
  median 29.3 to 31.0), and with its WAV 249 to 214 and 247 to 256, 282 to 253 and 282 to 287.
  Since format 190 the long fit is in the subbands under 16 (NW_BL, 14 before); where the stream's
  scale factors keep to their rule, the scale's square gains nw_h3 times the spread's square times
  z^2 - 1 too, z the channel two before's surprise in the subband at the sample, nw_h3 learned as
  nw_hc; and a channel's HF VQ index is by a mixture with three more guesses, the entries near the
  subband's last vector (that one itself still left out after sdn's flag), near the subband below's
  in the channel's subframe and near the subband above's last one (each at the two betas, the
  weights by which of the five guesses there are). Without their WAVs, the 55 streams of the check
  lists 121497513 bytes to 121484732 (0.0105%: `dtswavsample16.wav` 4100 bytes smaller,
  `lfe/l0.dtsc` 2719, the silence `sil/v.dtsc` 2209, `pc/p1.dtsc` 1449, `chs/n.dtsc` 1348,
  `sil/t.dtsc` 1076; 18 bigger, 3506 bytes in all: `sur/s.dts` 3325, the others 1-33 each),
  `s.2.dts`'s whole core 31139378 bytes to 31135745 (62.27% to 62.26%). With their WAVs the check
  lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core the same but for the format's byte.
  Against format 189, on the 55 and `s.2.dts`'s core, each alone: the long fit to subband 15 3089
  bytes smaller (the core 3823), the channel two before's surprise 4371 (the core 297 bigger); with
  the two, the HF VQ guesses: the subband's last vector's 3384 smaller (the core 3 bigger), the
  subband below's 2744 (86 smaller), both 4538 (78), the subband above's last one's too 5275 (117).
  Tried and dropped: in both fits the encoder's ADPCM prediction of the sample in place of the 16th
  value back, 2693 bigger (the core 205); the fits' samples weighed by the scale with the surprises,
  4347 bigger, the cascade's steps so too 13439; the channel before's surprise by the mean of z^2
  over its subbands either side too, 1885 bigger (the core 1287 smaller), over its samples either
  side 3530, over both 1412; NW_WG 0.1 or 0.2, NW_LCE 0.003 or 0.006, NW_BE 0.005 or 0.012, NW_HL 8,
  754 smaller to 2855 bigger (the core 641 smaller to 1215 bigger). With the long fit to 15 and the
  third surprise: the surprises' terms by z^2 less the channel's running mean of it, or by |z| less
  its mean, 4802 and 11266 bigger; the channel three before's surprise 542 smaller (the core 305
  bigger), the channel before's subbands either side as a term of their own 713 (78). In
  code_index_nw() the pieces' tails from each side's first piece on, the piece holding 0 found from
  where they end, and nw_bud()'s roots and chi-square arguments 4 at a time in the AVX2 build: the
  same values, 2.0% fewer instructions. For about the same instructions (callgrind: `mid.dtsc`
  without its WAV 23013 million to 22946 compressing, 22777 to 22671 decompressing; FATE's 7-frame
  XCH sample 184.8 to 191.2, with its WAV 175.4 to 175.3; `s2h.dtsc` with its WAV 15931 to 15925)
  and 0.3 MB more memory at the peak (`mid.dtsc` without its WAV 25.3 MB to 25.7, `s2h.dtsc` with
  its WAV 19.9-20.4 MB to 20.3-20.4): the medians of 15 runs interleaved with format 189's build on
  this host, twice, `mid.dtsc` without its WAV 309 KB/s to 320 and 326 to 322 compressing, 310 to
  318 and 328 to 323 decompressing, the XCH sample (7 KB) 205 to 198 and 216 to 210, 222 to 201 and
  196 to 211, and with its WAV 235 to 242 and 246 to 232, 283 to 286 and 282 to 285.
  Since format 191 the scale factors' logistic's scale is 0.4 plus 0.5 times the fit's mean distance
  (SFL_SA, SFL_SB; at least SFL_S0; 0.85 times it before), the transients' second's too: where the
  mean is large it overstated the distance to come. And a channel's HF VQ index is by a mixture with
  each guess again by the entries the subframe decodes, where those are fewer than the 32 (an entry
  whose decoded ones are an earlier entry's as far as can be, the encoders' search taking the first
  of them), with how often each entry has been the index in the channel's subband and how often
  lately (that tree halved at 2^12), the other trees halved at 2^16 (2^28 before), and the mixture's
  weights the channel's, each a step 1/11 toward its share (1/32 before). Without their WAVs, the 55
  streams of the check lists 121484732 bytes to 121448238 (0.0300%: `chs/n.dtsc` 6208 bytes smaller,
  `lfe/l0.dtsc` 5527, `chs/m.dtsc` 5132, the silences `sil/v.dtsc` 4310 and `sil/t.dtsc` 3723,
  `dtswavsample16.wav` 2940, `pc/p1.dtsc` 2460; 6 bigger, 1 byte each: FATE's short XCH and XLL
  samples), `s.2.dts`'s whole core 31135745 bytes to 31132166 (62.26% to 62.25%). With their WAVs
  the check lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core the same but for the
  format's byte. Against format 190, on the 55 and `s.2.dts`'s core, each alone: the scale 0.3 plus
  0.55 times the mean 4848 bytes smaller (the core 1258), the transients' second's so too 5253
  (1267); (0.2, 0.6), (0.4, 0.5), (0.5, 0.45) or (0.6, 0.4) 4387, 5758, 5902 and 5691 (the core
  1194, 1227, 1114 and 936; `pc/p1.dtsc` 94 and 199 bytes bigger at the last two); the HF VQ guesses
  by the decoded entries in place of the 32 518 bigger (the core 1342 smaller), an entry whose
  decoded ones are an earlier entry's as far as can be 776 smaller (1672), both kinds of guess 2320
  (1494). With the scale at (0.3, 0.55) and both kinds, the weights the channel's 9020 smaller still
  (the core 361); with the scale at (0.4, 0.5), their step 1/64, 1/16, 1/11.3 or 1/8 13614, 19135,
  19610 and 19716 smaller in all (the core 2946, 3089, 3025 and 2903), at 1/32 the weights by
  channel and subband 16057 (3103); at 1/16 the trees halved at 2^20 19213 (3121), the channel's
  subband's counts too 26383 (3125); at 1/11 with those, the trees halved at 2^20, 2^18, 2^16 or
  2^14 27026, 28628, 33245 and 31548 (the core 3103, 3348, 3491 and 668); with the lately counts at
  2^12 too, the others at 2^20, 2^18, 2^17 or 2^16 32861, 33845, 35134 and 36494 (the core 3792,
  3833, 3778 and 3579), the lately counts at 2^14 or 2^11 (the others at 2^20 and 2^18) 30097 and
  32109 (3528 and 3566). Tried and dropped: the first scale factors' scale by a calibration of the
  mean distance (by its quarter binade, each bucket's running mean distance) 3514 smaller (the core
  538); the LFE's logistic's scale 0.75 of its mean distance (0.6), with the scale at (0.3, 0.55),
  the same in all. Measured offline and left: the indexes' logistic's scale and centre, by buckets
  of either, within 0.02% of their calibration; `s.2.dts`'s HF VQ vectors from the ones before and
  the earlier channels' by least squares, 0.29 dB of prediction gain. For 0.6% more instructions
  without the WAV (callgrind: `mid.dtsc` 22946 million to 23093 compressing, 22671 to 22820
  decompressing; FATE's 7-frame XCH sample 191.2 to 202.5, with its WAV 175.3 to 175.4; `s2h.dtsc`
  with its WAV 15925 to 15925) and, without the WAV, up to 17 MB more memory, the second guesses'
  rows (16 KB for each vector seen, made as first asked for: `mid.dtsc` without its WAV 25.7 MB to
  38.8 at the peak; `s2h.dtsc` with its WAV 20.0-20.3 MB to 20.1-20.4): the medians of 15 runs
  interleaved with format 190's build on this host, twice, `mid.dtsc` without its WAV 350 KB/s to
  340 and 339 to 329 compressing, 337 to 336 and 333 to 332 decompressing, the XCH sample (7 KB) 223
  to 210 and 214 to 202, 231 to 211 and 218 to 202, and with its WAV 268 to 277 and 261 to 257, 308
  to 307 and 289 to 291.
  Since format 192 a subband under 16 (NW_BL) is by the short fit alone for its first 128 values
  (NW_LS0, 8 frames' worth), the long fit after them, started from the short one's sums and fit as
  if its other regressors had been 0 before; and the fit's error cascade only after the subband's
  first 128 values (NW_CS0), its rings kept before. So FATE's and FFmpeg's 7-frame samples (112
  values a subband) go by the short fit alone, without the cascade, and sooner. Without their WAVs,
  the 55 streams of the check lists 121448238 bytes to 121442609 (0.0046%: `ffe/f2.dts` 1452 bytes
  smaller, `ffe/f4.dts` and its 16-bit word copy 769 each, the short samples 1.1-5.1% each, 29-262
  bytes; 17 bigger, 889 bytes in all: `Fire__VooDoo_Studio_30_sec.wav` and its two copies 159-162
  each, `ff16src/e16.dts` 126, the others 1-69 each), `s.2.dts`'s whole core 31132166 bytes to
  31132213. With their WAVs the check lists' 67 runs, `s.2.dts`'s whole core and the Cymatics core
  the same but for the format's byte. Against format 191, on the 55 and `s.2.dts`'s core, each
  alone: the long fit after the stream's first 4, 8 or 16 frames (the cascade from the start) 8669,
  7236 and 7157 bytes smaller (the core 75, 42 and 12 smaller), after its first 8 with the cascade
  after them too 4743 (the core 47 bigger); by the subband's values, the long fit after the first
  128 with the cascade after the first 64 6943 (the core 11 bigger), but slower on the short
  samples. Tried and dropped: an unbound channel's values at ABITS 1 without the fits (by the index
  coder about 0), `ffe/f3.dts` 4.8% bigger; with the long fit after the first 8 frames, its sums at
  ABITS 1 by the short fit's regressors alone and the refits only where 16 values over ABITS 1 had
  come, 6623 smaller (`dtswavsample16.wav` 1193 bigger, the core 77); the fits' sums and refits on a
  thread of their own, the same output, 6% faster only (each sample's record passed between the
  cores cost about what it saved). hv_row()'s rows in AVX2 (the dot products 8 entries at a time in
  integers, the doubles' steps 4 at a time as the scalar code takes them, the sums in order), the
  entries' square sums from a table and HvDup's marks by a hash, nw_refit()'s sums scaled into
  nw_chol()'s matrix in one pass: the same values. For 2.4% fewer instructions without the WAV
  (callgrind: `mid.dtsc` 23093 million to 22531 compressing, 22820 to 22241 decompressing; FATE's
  7-frame XCH sample 202.5 to 117.0, with its WAV 175.4 to 175.4; `s2h.dtsc` with its WAV 15925 to
  15931) and 0.3 MB more memory at the peak (`mid.dtsc` without its WAV 38.8 MB to 39.1; `s2h.dtsc`
  with its WAV 20.1-20.4 MB to 20.2-20.4): the medians of 15 runs interleaved with format 191's
  build on this host, twice, `mid.dtsc` without its WAV 322 KB/s to 342 and 327 to 324 compressing,
  315 to 319 and 325 to 333 decompressing, the XCH sample (7 KB) 192 to 315 and 201 to 333, 201 to
  323 and 203 to 342, and with its WAV 246 to 247 and 246 to 246, 291 to 287 and 277 to 286.
  Since format 193, without the WAV, a stream whose unbound values have lately been at ABITS 1 or
  under 5/8 of the time or more (NW_LEAN, each value a 4096th of the running share) is lean: there
  the fit's error cascade is skipped at ABITS 1 (its rings kept, as before its start), a long fit
  takes its ABITS 1 values into its short regressors' rows of its sums alone, a fit whose 16 values
  since its last refit were all at ABITS 1 or under refits only every 4th time (else its sums are
  forgotten as a refit forgets them), and the long fits' long refits come half as often. Without
  their WAVs, the 55 streams of the check lists 121442609 bytes to 121443013 (0.0003%: FFmpeg's
  `f3.dts`, at 768 kbps with 72% of its values at ABITS 1, 407 bytes bigger (0.09%),
  `open_bitrate.dtsc` 19, `sil/v.dtsc` 4, `z.dtsc` 2, `padded.dts` 28 smaller, the rest the same),
  `s.2.dts`'s whole core the same (31132213). With their WAVs the check lists' 67 runs, `s.2.dts`'s
  whole core and the Cymatics core the same but for the format's byte. In turn on `f3.dts`: the lean
  mode with the cascade skipped and the quiet refits 289 bytes bigger, the long rows 72 more, the
  long refits 46. Measured and left: the first two in every stream, not the lean ones alone, 54174
  bigger on the 55 (`dtswavsample16.wav` 12832, `lfe/l0.dtsc` 9550), or where the subband's own
  share of ABITS 1 is past 1/2, 3/4 or 9/10, 41081, 36859 and 33324 on 8 of them; the quiet refits
  every 8th, 185 more for 0.7% fewer instructions. The same values: the fits' sums of h h' a refit's
  16 samples at a time (each entry's sum in the samples' order; R read and written once a refit, not
  once a sample); smn's decisions without the next node's rows prefetched (in its length trees the
  next decision is rarely node + 1's); c's search of the alignment past the decoders' usual delays
  only where the best of them correlates under 0.95 (0.99 before: a DTS:X core's channel 0, a mix,
  correlates 0.986 at its decoder's delay, and the search of all the offsets, which found that one,
  was 59% of its 2-frame sample's compression; the 67 runs lined up as before). For 3.6% fewer
  instructions without the WAV (callgrind: `mid.dtsc` 22531 million to 21718 compressing, 22241 to
  21498 decompressing; `f3.dts` 20527 to 15899, `dts_es.dtsc` 11983 to 11542; FATE's 7-frame XCH
  sample 117.0 to 115.5, with its WAV 175.4 to 175.2; `s2h.dtsc` with its WAV 15931 to 15915; the
  DTS:X sample with its WAV 364.3 to 147.5 compressing) and 1.1 MB more memory at the peak
  (`mid.dtsc` without its WAV 39.1 MB to 40.2; `s2h.dtsc` with its WAV 20.0-20.4 MB to 19.6-20.4):
  the medians of 15 runs interleaved with format 192's build on this host, twice, `f3.dts` without
  its WAV 209 KB/s to 287 and 228 to 297 compressing, 223 to 305 and 222 to 291 decompressing;
  `dts_es.dtsc` 289 to 308 and 287 to 306, 297 to 304 and 280 to 303; `mid.dtsc` 317 to 344 and 313
  to 336, 312 to 328 and 309 to 326; FATE's XCH sample with its WAV 232 to 243 and 230 to 226, 287
  to 248 and 262 to 255; the DTS:X sample (4 KB) with its WAV 68 to 129 and 69 to 142, 128 to 132
  and 159 to 151 (still under 300: `f3.dts` compressing, and those two with their WAVs).
  The same output since, in fewer instructions where a decoded WAV's subbands are predicted, and
  each run's end sooner: code_pvq()'s search of a subband's ADPCM predictors keeps ab_cut_any()'s
  entries for each pair of an ABITS and a scale factor at the search's cut (the step, its
  reciprocal, the indexes' range, the limit: the same for every predictor the search tries, the
  DTS:X sample's first subbands' searches hundreds of them; the searches within those, at cuts of
  their own, as before) as the first predictor to reach the pair made them, in a table of 27 by 125
  on the coroutine's zeroed pages (211 KB, each entry marked by the search's count); and a run of c
  or d without -v leaves its tables and its coroutine mapped as it ends, for the process's end to
  free (a 7-frame sample's 108 unmappings; with -v a second run follows, and the first's pages are
  unmapped as before). For 7.5% fewer instructions with the DTS:X sample's WAV (callgrind: 147.5
  million to 136.4 compressing, 130.0 to 118.9 decompressing; FATE's XCH sample with its WAV 175.25
  to 174.97 and 144.05 to 143.77, its X96 sample's 381.90 to 381.85 and 339.21 to 339.18; without
  their WAVs the same) and 0.2 MB more memory where a decoded WAV's predictors are searched (RssAnon
  peaks: `dts_es.dtsc` with its WAV 16.8 MB to 17.0; `mid.dtsc` without its WAV 40.1 MB and
  `s2h.dtsc` with it 20.0-20.4 MB the same): the DTS:X sample with its WAV decompressing, by the
  medians of 60 runs interleaved with format 193's build on this host, twice, 23.87 ms to 23.42 and
  23.04 to 23.14 (the best 18.90 to 18.19 and 18.79 to 18.00; the system's time 5.73 ms to 4.05 and
  5.20 to 5.14); by the medians of 15 runs, twice, the rest within the host's noise, its compressing
  140 KB/s to 148 and 142 to 137, FATE's XCH sample with its WAV 255 to 228 and 217 to 223
  compressing, 293 to 286 and 281 to 285 decompressing, without it 304 to 318 and 307 to 319, 307 to
  321 and 259 to 262; `f3.dts` without its WAV 298 to 301 and 312 to 302, 309 to 297 and 302 to 302
  (and still under 300 on this host: the DTS:X sample both ways, the XCH and X96 samples with their
  WAVs).
  Since format 194, where a decoded WAV's subbands are predicted, code_pvq()'s search of a subband's
  ADPCM predictors is left out, but for every 16th, where of its last 4 or more searches (their
  counts halved past 256) fewer than an eighth found the predictor coded: the DTS:X sample's 14 none
  (its WAV a lossless decode, not the core's). And until one has, the search's first fit is looked
  for in the first 64 predictors of its order alone: the DTS:X sample's 4 searches found theirs 66
  to 980 down, none of them the predictor coded, while where the searches find it, as on the decoded
  WAVs, the first fit lies near the order's start. The 75 runs with their WAVs 430 bytes smaller
  (`padded.dts` against its 24-bit decode 383, `dtswavsample14.wav` against its 24-bit decode 47,
  FATE's `x96_xch_61_24_96_3840.dtsc` 1; `cx_x96_xxch_71_24_96_3840.dts` 1 bigger; the rest the same
  size, the Cymatics core's the same but for the format's byte, the DTS:X sample's 2420 bytes the
  same size but others, its searches left out), without their WAVs the 55 streams and `s.2.dts`'s
  whole core the same size (the six cmp'd the same but for the format's byte). And the same output,
  sooner: past the search's first fit, short of an exact one, the rest of the order on its lattice
  is summed at once against that fit's limit (which only falls, so a sum that reaches it now never
  fits), the few under it kept and taken in the order as before; the counters' rows placed in the
  order a stream first selects them, through one map (a short stream's rows lie spread over its
  tables, a page or two each, but fit a tenth of them together: a 7-frame sample's counters' pages
  half as many); the HF VQ code book's trees and weights made where first used; and the run's start
  leaves the coroutine's zeroed pages untouched (77 memsets of 0 were there). For 30% fewer
  instructions with the DTS:X sample's WAV (callgrind: 136.4 million to 95.6 compressing, 118.9 to
  78.2 decompressing; FATE's XCH sample with its WAV 175.0 to 173.4 and 143.8 to 142.2, its X96
  sample's 381.9 to 382.4 and 339.2 to 339.9; without their WAVs 1.5-4% more, the map's: the XCH
  sample 115.5 to 120.2 and 110.8 to 115.4, `f3.dts` 15899 to 16263, `dts_es.dtsc` 11542 to 11715),
  a fifth fewer page faults on the short samples (the XCH sample with its WAV 2622 to 2119
  compressing and 2441 to 1942 decompressing, the DTS:X sample's 2803 to 2237 and 2619 to 2058) and
  less memory (RssAnon peaks: `mid.dtsc` without its WAV 40.1 MB to 38.5, `s2h.dtsc` with its WAV
  20.4 to 18.6-18.8, `dts_es.dtsc` with its WAV 17.0 to 14.6, the DTS:X sample with its WAV 8.8-9.4
  to 6.8-7.1): by the medians of 15 runs interleaved with format 193's build on this host, twice,
  the DTS:X sample with its WAV 138 KB/s to 205 and 127 to 213 compressing, 156 to 216 and 161 to
  253 decompressing, without it 249 to 248 and 234 to 252, 244 to 253 and 238 to 249; FATE's XCH
  sample with its WAV 251 to 261 and 203 to 206, 293 to 299 and 285 to 304, without it 332 to 351
  and 342 to 340, 328 to 347 and 333 to 360; its X96 sample with its WAV 240 to 245 compressing, 214
  to 262 decompressing; `f3.dts` without its WAV 302 to 301 and 298 to 300, `dts_es.dtsc` 313 to 306
  and 297 to 300, once (still under 300 on this host: the DTS:X sample both ways, with its WAV and
  without, and the XCH and X96 samples with their WAVs compressing).
  Since format 195, the WAV's continuation past its end (wav_fit()'s Levinson recursion) and the
  LFE's slow fit (LfeFit's refit(), an LDL' solve) are in doubles, not in the soft float, whose
  128-bit steps were the DTS:X sample's 15 continuation fits' 5.9 million instructions of its 95.6
  and FATE's XCH sample's LFE fits' 2.7% of its with its WAV; and of a decoded WAV's first 512
  ABITS, the bit allocation search runs where it has been right no more often than the first guess
  (by no margin: 24 before), else every 8th (the DTS:X sample's, right 36 times to the first
  guess's 99, ran on all 280 of its ABITS: 5% of its instructions). The measures from here on are of
  the corpus `../samples/get_dts_samples.sh` makes again from FFmpeg's sites, 67 runs (`s.2.dts`,
  the Cymatics stream and the streams FFmpeg's encoder made, measured above, can't be had again
  here): 8 bytes bigger (`ES_6.1_16bit.dtsc` against its 16-bit decode 24672 to 24677,
  `dtswavsample14.wav` against its 24-bit decode 40731 to 40734; the rest the same size, the DTS:X
  sample's 2420 bytes the same but for the format's byte). For 10% fewer instructions with the DTS:X
  sample's WAV (callgrind: 95.6 million to 85.9 compressing, 78.2 to 70.5 decompressing; FATE's XCH
  sample with its WAV 173.4 to 163.7 and 142.2 to 136.5, its X96 sample's 382.4 to 371.1 and 339.9
  to 331.8, `dts_es.dtsc`'s 6932 to 6739 and 5851 to 5660, `ES_6.1_16bit.dtsc`'s with its 16-bit
  decode 73252 to 71324 and 70547 to 68623; without their WAVs the same) and the same memory: by the
  medians of 15 runs interleaved with format 194's build on this host (faster since it restarted),
  twice, the DTS:X sample with its WAV 257 KB/s to 251 and 268 to 283 compressing, 332 to 329 and
  315 to 311 decompressing, without it 274 to 271 and 256 to 261, 335 to 340 and 290 to 297; FATE's
  XCH sample with its WAV 349 to 366 and 337 to 350, 401 to 403 and 391 to 397, its X96 sample's 330
  to 342 and 331 to 344, 346 to 367 and 352 to 347; `dts_es.dtsc` without its WAV 375 to 370 and 380
  to 360, 367 to 373 and 357 to 371 (still under 300 on this host: the DTS:X sample compressing,
  with its WAV and without, and decompressing without it).
  And the same output, sooner: where the WAV has no samples, c's alignment search (find_bind())
  binds nothing at once, as every window it would correlate is 0s, each offset correlating 0, or as
  none where too few probes lie in the WAV: without their WAVs (`empty.wav`) the DTS:X sample 21%
  fewer instructions compressing (callgrind: 100.3 million to 79.6), FATE's XCH sample 12% (139.5
  to 123.1), its X96 sample 7% (227.9 to 211.5), and the DTS:X sample's peak memory 12.6 MB to 10.8
  (VmHWM; RssAnon 8.2 to 7.4): by the medians of 15 runs interleaved with format 195's build on
  this host, twice, the DTS:X sample without its WAV 274 KB/s to 337 and 248 to 302 compressing,
  the rest within the host's noise (still under 300: the DTS:X sample with its WAV compressing, 294
  to 299 and 285 to 286; without it decompressing, 325 to 330 and 297 to 295).
  And the same output, sooner without the WAV: the tables that only a WAV's samples use (the
  analysis's prototype filters and cosines in halves, the ADPCM code book by coefficient, the HF VQ
  code book's energies, first values and values as doubles) made where first used, not as every
  run starts (0.9 million instructions and some 120 pages of each run's start); and the chi-square
  table of the fit without the WAV (nw_chi()) made 4 columns at a time, and nw_bud()'s pieces'
  roots and CDFs 4 at a time by gathers, each by the same IEEE operations as before: without their
  WAVs the DTS:X sample 4.1% fewer instructions compressing (callgrind: 79.6 million to 76.4) and
  4.2% decompressing (77.5 to 74.2), FATE's XCH sample 1.0% and 1.1% (123.1 to 121.8, 115.4 to
  114.1), and less memory (the DTS:X sample's VmHWM 10.8 MB to 10.3 compressing, 11.2 to 10.5
  decompressing); with them the same: by the medians of 15 runs interleaved with the last build on
  this host (slower this time), twice, without their WAVs the DTS:X sample 310 KB/s to 317 and 304
  to 293 compressing, 303 to 310 and 289 to 310 decompressing, FATE's XCH sample 409 to 415 and 393
  to 363, 420 to 432 and 396 to 382, the rest within the host's noise.
  Since format 196, where the scale factor search's rule is taken, PMODE's search (whose fit is the
  context of PMODE's flag) runs on every 16th of its chances alone, its fit else 1 (near a
  lattice), and the bit allocation search as where the rule isn't taken, wherever of PMODE's last
  32 or more searches whose step lay 8 of the WAV's LSBs or more above (where a decoded WAV's values
  lie on its lattice within its rounding), in subbands it then didn't predict, under a 16th found
  the values on a lattice: a WAV not the core's audio. So is the DTS:X sample's, its 7.1 bed
  without the heights (its indexes the audio's 36.8% of the time; 2 of its first 32 such searches
  found one): with its WAV 3.1% fewer instructions compressing (callgrind: 85.9 million to 83.3) and
  3.7% decompressing (70.4 to 67.8), its 2420 bytes the same size; the corpus's other 66 runs the
  same, none of theirs under a 16th (counted on every step, `padded.dts`'s quiet start, its steps
  under its WAV's LSB, went under, its core 3700 bytes bigger; counted on predicted subbands too,
  those of `ES 6.1 16bit.dts`'s 16-bit decode, 27 bigger). By the medians of 15 runs interleaved with
  the last build on this host, twice, the DTS:X sample with its WAV 289 KB/s to 291 and 266 to 268
  compressing, 325 to 337 and 301 to 326 decompressing, the rest within the host's noise (still
  under 300 on this host, slower than before: the DTS:X sample with its WAV compressing; and about
  it, FATE's X96 sample with its WAV compressing, 307 to 302 and 289 to 306, and the DTS:X sample
  without it, 317 to 317 and 293 to 307 compressing, 310 to 309 and 310 to 304 decompressing).
  And the same output, sooner with a WAV: the encoder's first predictor for a subband's LPC
  (pvq_first()), which pmode_gain() and je_gains() take for PMODE's contexts, from the 64 block
  codewords' distances and the nearer block's 64 entries' alone, as it reads no more of them (all
  4096 entries' were made for each subband PMODE coded against a WAV's values); and the HF VQ
  code book's distances between a group's entries summed 16 values at once: with their WAVs the
  DTS:X sample 2.6% fewer instructions compressing (callgrind: 83.3 million to 81.1) and 3.2%
  decompressing (67.8 to 65.6), FATE's XCH sample 1.4% and 1.7% (163.7 to 161.4, 136.5 to 134.2),
  its X96 sample 0.4% both ways (370.6 to 369.1, 330.9 to 329.5), `dts_es.dtsc` 1.7% and 2.0%
  (6743 to 6630, 5658 to 5545); without them the same.
  By the medians of 15 runs interleaved with format 196's build on this host (faster again at
  the time), twice, the DTS:X sample with its WAV 289 KB/s to 297 and 299 to 303 compressing, 340 to
  338 and 344 to 358 decompressing, the rest within the host's noise (`dts_es.dtsc` with its WAV,
  803 to 754 and 799 to 772 compressing there, 792 to 818 and 802 to 803 by 30 runs each, twice);
  at or over 300 on this host then, every sample of the check list both ways, the DTS:X sample with
  its WAV compressing about it.
  Since format 197, where PMODE's searches say the WAV's values aren't the core's decode (format
  196's rule), the scale factor search is left out too, the better RMS rule's taken (as where it
  isn't tried), and the transient search (the lossless WAVs' rule's), the HF VQ code book's nearest
  entries and the ADPCM predictor search: the DTS:X sample with its WAV 7.6% fewer instructions
  compressing (callgrind: 81.1 million to 74.9) and 9.5% decompressing (65.6 to 59.4), its core
  2420 bytes to 2400 (its scale factor search right less often there than the RMS rules); the
  corpus's other 66 runs the same. (Its first frame, before the scale factor search's rule is
  taken, has no PMODE searches to say so: its scale factor and HF VQ searches run there.) And two
  faults damaged files found, the second in every build since format 152, the first since 183:
  a scale factor at the last step of its table (SF6's entry 62, SF7's 124, whose next entries are
  FFmpeg's tables' 0s) took the log2 of 0 for the step there without the WAV, which the machine's
  count of a 0's leading 0s made (undefined; UBSan's report), now the pair's below, and log2x()
  takes 0 as 1; and where a damaged scale factor at a table's 0s made a step of 0, the decoded-value
  candidates of a decoded WAV divided by it (SIGFPE, exit status 136 rather than 4), now taken where
  the step isn't 0. Neither changes a stream of the corpus (the same bytes); damaged files of the
  short samples, with their WAVs and without, 10 seeds of 2800 under ASan and UBSan, all exit 4.
  By the medians of 15 runs interleaved with the last build on this host, twice, the DTS:X sample
  with its WAV 318 KB/s to 345 and 317 to 336 compressing, 375 to 413 and 366 to 403 decompressing,
  the rest within the host's noise (`dts_es.dtsc` without its WAV 387 to 366 compressing there, 388
  to 384 by 30 runs): every sample of the check list over 300 both ways, the least FATE's X96 sample
  with its WAV compressing, 316 to 324 and 343 to 344.
  And the same output, sooner against a decoded WAV with X96: the table of every vector X96's
  decoder makes of its code book's entries at each scale factor (VqMade, 63488 of them, 1 MB), which
  x96_pvq_fit() and x96_plain() each made for itself, made once for both, 16 values at a time, by a
  hash that takes them so (which of a vector's makers its chain finds first decides nothing:
  whether one of them is the vector, value by value; 16 64-bit steps before); and select_rank()'s
  first by one pass alone: FATE's X96 sample with its WAV 4.2% fewer instructions compressing
  (callgrind: 370.2 million to 354.8) and 4.8% decompressing (329.9 to 314.2), and 1 MB less memory
  (VmHWM 15.3 MB to 14.2); without its WAV the same, and `xll_x96_51_24_96_1509.dtsc`'s 0.5%.
  By the medians of 15 runs interleaved with format 197's build on this host (slower again at the
  time), twice, FATE's X96 sample with its WAV 295 KB/s to 316 and 340 to 359 compressing, 338 to 352
  and 376 to 394 decompressing, the rest within the host's noise: over 300 both ways, every sample of
  the check list, the least the DTS:X sample, with its WAV 318 and 320 compressing, without it 323
  and 312 decompressing.
  And the same output, sooner at every run's start: the CM squash table from `cm_sq.inc` (the values
  its 4095 exp() calls made, 0.3 million instructions of each start), the Huffman code books sorted
  in runs of 8, then merged (the insertion sort took 0.7 million), and the Monte Carlo samples that
  hf_mc() and sf_mc() take made where first asked (a run without the WAV never asks): a run's start
  2.08 million instructions to 1.26 (callgrind), the DTS:X sample without its WAV 1.1% fewer both
  ways (76.4 million to 75.6 compressing, 74.2 to 73.4 decompressing), with it 0.9% and 1.2%
  (75.2 to 74.5, 59.5 to 58.8). By the medians of 15 runs interleaved with the last build, twice, the
  rest within the host's noise (slow again in the second): the DTS:X sample without its WAV 330 KB/s
  to 341 and 317 to 330 decompressing; every sample of the check list over 300 both ways, the least
  the DTS:X sample with its WAV compressing, 345 to 341 and 317 to 311.
  And the same output, sooner by fewer branches the processor guesses wrong, where a decision goes
  either way about as often: fbit()'s (every decision's) unlikely value, bin and whether the decision
  went that way by masks; a family's new row by a count; code_index_nw()'s halvings of the budget's
  pieces (tpw(), tnw()), nw_bud()'s merging of equal starts and nw_bud_v()'s clipping by moves and
  counts; code_rank()'s insertion's halving, requant()'s sign, index_cell()'s ends and the code
  books' class (sample_coding()) likewise; vq_err()'s bound tested by 4s; and nw_chol()'s back
  substitutions in whole 4s with AVX2 (the products past the entries still to come, which nothing
  reads after, made as they come). By cachegrind's model of the branch predictor the DTS:X sample
  without its WAV 27% fewer mispredicted decompressing (296 thousand to 215), with it 19% fewer
  compressing (263 to 213), FATE's X96 sample with its WAV 13% (1.25 million to 1.09); the
  instructions within about 2% either way (callgrind: the DTS:X sample with its WAV 0.8% fewer
  compressing, 74.5 million to 73.9, 0.7% more decompressing, 58.8 to 59.2; without it 1.0% and 0.8%
  more, 75.6 to 76.3 and 73.4 to 74.0; FATE's X96 sample without its WAV 2.3% and 0.7% fewer). (Its
  X96 searches' heap and its joint fit's pick so too, cachegrind's mispredictions there 12% fewer
  still, measured no faster: kept as they were; and fbit()'s halvings, rare, by branches still, by
  masks 8 more instructions a decision.) By the
  medians of 80 runs paired with the last build's, the DTS:X sample with its WAV 4.0% less time
  compressing and 2.2% decompressing, without it 2.9% decompressing, FATE's X96 sample with its WAV
  2.1% compressing; by the medians of 15 runs interleaved with it, twice, the DTS:X sample with its
  WAV 335 KB/s to 362 and 317 to 331 compressing, without it 338 to 352 and 328 to 334
  decompressing, the rest the same or faster within the host's noise: every sample of the check list
  over 300 both ways, the least the DTS:X sample with its WAV compressing (331) and without it
  decompressing (334).
  Since format 198, where the scale factor search's rule is taken (a decoded WAV's) and the search
  is unsure of a scale factor (its best's error not 4 times under the next's), its best is kept with
  the band of that ratio (2 to 4, 1.25 to 2, under 1.25), and taken where it has been the core's
  more often than the RMS rule's, by 4, in that band (counted where the two differ, halved past
  128), the nearness then the least; the kind and band a context of the scale factor's family (pl,
  15 alone where the search's rule is taken before): 14 less the band where the best is taken, 11
  less it where the RMS rule's is and they differ, 8 less it where they're the same. The 16-bit
  decodes gain most, the steps of their quiet subbands near their rounding: `open bitrate.dts`'s
  core 60987 bytes to 36205 (its scale factors 38932 bytes to 14150, the audio's 86.28% of the time
  to 95.15%), `ES 6.1 16bit.dts`'s 24677 to 21171 (96.74% to 97.99%), FATE's `dts_es.dts`'s 9256 to
  7545 (81.77% to 90.18%); and `padded.dts`'s 132761 to 128443 (97.19% to 98.16%), Fire's 7431 to
  6709, `dtswavsample16.wav`'s 37210 to 35872: the corpus's 36 runs with their WAVs 518649 bytes to
  477738 (7.9%), none more than 5 bytes bigger (the DTS:X sample's 2400 to 2405, FATE's X96
  sample's 2617 to 2620), those without the same. Against it: the best taken wherever 2 times
  nearer, 4.6% smaller (`padded.dts`'s 0.6% bigger), 1.25 times, 3.4% (3.3% bigger); the switch
  without the contexts, 6.2%; the surest band's bests counted toward the search's rule too, 150
  bytes smaller (FATE's `x96_xch_61_24_96_3840` sample's core 1926 bytes to 1799), but the rule then
  held for the DTS:X sample, 7% more instructions; every band's, 5.8% bigger than before.
  And the same output decompressing sooner: each of fbit()'s bins' corrections ((m + a) 2^16 /
  (e + a), the cap's (2 f + 1) 2^18 / (2 n + 2)) made as the bin changes, not as the next decision
  asks, so that its division is off the path from the decision's probability through the coder to
  the bit, which the next decision's contexts wait for (compressing nothing waits so: as before).
  By the medians of 80 runs paired with the last build's, the DTS:X sample without its WAV 1.4% less
  time decompressing, with it 2.2% compressing; by the medians of 15 runs interleaved with it,
  twice (the host slow again), the rest within its noise: every sample of the check list over 300
  both ways, the least the DTS:X sample without its WAV, 313 KB/s to 322 and 323 to 319 compressing,
  313 to 320 and 331 to 343 decompressing.
  Since format 201 a VQ subband's scale factor where the search is unsure (its best taken all the
  same since format 153, the nearness the least) has the band of its sureness a context too, the
  same pl: 5 for 2 to 4, 4 for 1.25 to 2, and under 1.25, 3 where the second nearest lies above the
  best, 2 below (in `open bitrate.dts`'s 16-bit decode its scale factors missed 0.05% of the time in
  the first band, 4.2% in the second and 56% in the third, two thirds of those toward the second);
  scd's pl thresholds tuned again for them, on new dumps as format 199's. With their WAVs, the 36
  runs 467642 bytes to 466197 (0.31%: the 16-bit decodes of `ES 6.1 16bit.dts`, `open bitrate.dts`
  and FATE's `dts_es.dts` 2.9%, 1.9% and 0.5%, `dtswavsample16.wav` 0.4%; FATE's `dts_es.dts`'s
  24-bit decode a byte bigger); without them the same. As fast as format 200 (by 80 runs paired):
  by the medians of 15 runs interleaved with it, twice (the host slow then: format 200's build the
  DTS:X sample without its WAV 309 KB/s and 305 compressing, 326 and 307 decompressing), every
  sample of the check list over 300 both ways, that one the least, 325 and 304, 329 and 307.
  Since format 202 the bit allocation search's ABITS are the first guess not only where its rule
  holds (right clearly more often than the first guess without it, over all its tries) but also
  where, at its sureness (gc, to 7), it has been right more often than that guess (the staircase's,
  else the ABITS seen at the energy), by 8 and a 32nd (counted where it ran, halved past 4096):
  in `open bitrate.dts`'s 16-bit decode, whose rule wasn't taken, it was right 77% of the time at
  sureness 0 and 99.9% from 1 on, the staircase where it was taken in their place 93-96%. There
  the search's guess is now taken for 46% of the ABITS (18% before), right in 97.8% of them, its
  ABITS 9104 bytes to 5978; `padded.dts`'s 29295 to 22513 (the search's 77% of them from 63%).
  With their WAVs, the 36 runs 466197 bytes to 448753 (3.7%: `open bitrate.dts`'s 16-bit decode
  9.0%, `padded.dts` 5.4%, `ES 6.1 16bit.dts`'s 16-bit decode 3.8%; FATE's X96 sample a byte
  bigger); without them the same. Against it: the search's also not taken where at its sureness it
  has been right clearly less often, though its rule holds, 0.2% smaller in all (`96-24.dts` 1.8%
  bigger, Fire 4.3%); by 4 and a 32nd, 179 bytes smaller but three of FATE's samples up to 2 bytes
  bigger; halved past 1024, 1.0% bigger than past 4096. As fast: by the medians of 15 runs
  interleaved with format 201's build, twice, every sample of the check list over 300 KB/s both
  ways, the least the DTS:X sample without its WAV, 324 and 341 compressing, 330 and 332
  decompressing.
  Since format 212, where the search is unsure of a decoded WAV's VQ subband's scale factor: the
  values rounded to whole units are some code book entry's decode at the scale factor the encoder
  took (99.8% of `dtswavsample16.wav`'s), and where they are small, at several, 2-4 of the guess and
  those above it in its top subbands, the encoder's the next one up 37-41% of the time where one or
  two lie above it. So the first of the 4 above the guess at which an entry decodes to them (by the
  entries indexed by their first value, as format 208's) is the second guess, after the guess and
  before the difference from it; and where none does but the guess itself, pl is as where the
  search is sure (the guess right 97% of the time there, 32-62% where some above it decode so).
  With their WAVs, with the predictor search's change above, the 36 runs 356157 bytes to 355650
  (0.14%: `ES 6.1 16bit.dts`'s 16-bit decode 2.2%, `dtswavsample16.wav` 0.56%; `padded.dts`'s two
  packings 3 bytes bigger each); without them the same. (The second guess alone, 76 bytes off
  `dtswavsample16.wav`; the 12 above the guess tried, as small, for 4-12% more instructions on
  FATE's samples with their WAVs; where the values all lie within 7 units, only 11 bytes off it.)
  The two for 2% more instructions on FATE's core and XCH samples with their WAVs (the rest of the
  check list 0.02-0.25% more), as fast as format 211 by 60 runs paired with its build (FATE's core
  sample with its WAV 0.2% more time compressing, its 90% interval -0.8% to 1.3%); `ES 6.1
  16bit.dts`'s 16-bit decode 2.2% more time compressing and 3.9% decompressing (by 9). By the
  medians of 15 runs interleaved with format 211's build, twice, every sample of the check list over
  300 KB/s both ways, the least the DTS:X sample without its WAV compressing, 318 (format 211's
  build 316).
  Since format 213, where the bit allocation search's ABITS is the first guess and its fit isn't
  exact, and the subband's last ABITS' lattice fits the values as nearly (at a scale factor from 3
  below the RMS rule's to 5 above, or about the peak's): the last ABITS is the first guess, the
  search's the second, without the search's sureness as a context, where in such ties the last
  has been the ABITS 8 times as often as the search's and by 32 (the counts halved at 4096).
  `dtswavsample16.wav`'s encoder keeps a subband's ABITS where another lattice fits as well: of
  the search's misses, 5627 were the last ABITS with its lattice within 1% as near, while of its
  1.47 million hits where the last ABITS differed, 73 were such ties. With their WAVs, the 36 runs
  355650 bytes to 354405 (0.35%: `dtswavsample16.wav` 5.4%, `padded.dts`'s two packings 0.03%;
  Fire 7 bytes bigger); without them the same.
  Against it: with exact fits counted as ties, 499 bytes bigger (where the search's lattice fits
  exactly, so do finer ones, and it is right); ties within 1/64 and the search's sureness kept as
  the context, the last taken where right in ties by 8 and an 8th, 1020 smaller in all but Fire 73
  bigger, where right 4 times as often, 1140 smaller but Fire 42 bigger and three more runs 6-28,
  and that without the sureness, 1208 smaller, Fire 25 bigger and three more 5-13; exact ties and
  4 times, 1247 smaller, Fire 26 bigger. As fast as format 212 (by 60 runs paired with its build,
  within 2%; the check list's instructions within 0.34%); by the medians of 15 runs interleaved
  with it, twice, every sample of the check list over 300 KB/s both ways, the least FATE's XCH
  sample with its WAV compressing, 347 (format 212's build 366 there, 356 the DTS:X sample without
  its WAV compressing; the host faster since a restart).
  Since format 214 a bound channel's side information goes against the channel before's at the
  subband in the subframe where the stream links its channels': `open bitrate.dts`'s encoder gives
  its second channel the first's scale factors (99.98% of them; in its 16-bit decode 12228 of the
  12230 that the scale factor search's guess missed, mostly where the decode is silent), ABITS
  (98.1%; 9547 of the 10522 first guesses missed) and HF VQ vectors (all 32060). So the channel
  before's scale factor, where it isn't the guess, is the guess (the guess the second) where it has
  been the value 4 times as often as the guess where the two differ, and by 32; its ABITS likewise
  where 2 times as often, and has been the ABITS 16 times as often as not in all; and a decoded
  WAV's HF VQ vector is first flagged as the channel before's where the two have been the same 8
  times as often as not (the counts halved at 4096). With their WAVs, the 36 runs 354405 bytes to
  346212 (2.3%: `open bitrate.dts`'s 16-bit decode 28.9%, its scale factors 13094 bytes to 7214, its
  vectors 3626 to 1977; its 24-bit decode a byte smaller; no other run changed); without them the
  same. Against it: the channel before's first wherever it had matched 97% (scale factors) or 94%
  (ABITS) of the time, the 16-bit decode 23.4% smaller but its 24-bit one 30.8% bigger and the
  lossless WAVs' 2-7% (where the guess is right and the channels' match only as often); the scale
  factors' switch at 2 times, 9 bytes more off it and four of FATE's samples 2-7 bigger; the
  ABITS' at 2 times without the match rate, 626 more off it but `padded.dts` 24 bigger each and
  FATE's XCH sample 13; the vectors flagged where a third matched, `dtswavsample16.wav` 715 bigger
  and `Master Audio 7.1.dts` 749 (their quiet vectors match across the channels, and cost little
  without), and at 8 times but in lossless WAVs too, that one 187. As fast as format 213 (by 60
  runs paired with its build, within 1.1%: FATE's `dts_es.dts` with its WAV 1.1% more time
  compressing, its 90% interval 0.7% to 1.6%); by the medians of 15 runs interleaved with it,
  twice, every sample of the check list over 300 KB/s both ways, the least the DTS:X sample without
  its WAV decompressing, 350 (format 213's build 352).
  Since format 215, where a decoded WAV's values are silent (all under half the WAV's LSB) or the
  scale factor search is unsure, the guess less the subband's last scale factor is a context in the
  place of the last less its prediction (lp). In a 16-bit decode's silent subbands the guess is the
  rounding noise's scale factor, the encoder's near it, and how far the last lies from the guess
  says which way: in `open bitrate.dts`'s silent VQ subbands the scale factors' entropy about the
  guess was 9160 bytes, by that distance 8119. With their WAVs, the 36 runs 346212 bytes to 345770
  (0.13%: `open bitrate.dts`'s 16-bit decode 1.1%, `ES 6.1 16bit.dts`'s 0.28%, FATE's `dts_es.dts`'s
  0.23%, `padded.dts` 0.07%; none bigger); without them the same. In the silent VQ subbands alone,
  267 bytes smaller; in every silent subband, 295; in every decoded WAV's scale factor, 412. And a
  decoded WAV's ABITS have their first guess less the last ABITS (-4..4) as a context, in the place
  of the budget's (bg), which goes unused there, abd's d and k indexes each splitting it every way
  (sd had only said whether the two were the same): where the search's lattices are ambiguous the
  encoder's ABITS move from the last ones by steps, and the side the guess lies on says which way.
  With the scale factors', the 36 runs 346212 bytes to 344159 (0.59%: `dtswavsample16.wav` 1.5%,
  `open bitrate.dts`'s 16-bit decode 1.2%, `padded.dts` 0.77%, `ES 6.1 16bit.dts`'s 16-bit decode
  0.46%, Fire 0.17%; none bigger); without them the same; at -8 the ABITS' context `padded.dts`
  1.1% smaller too. Against it: the context split at -2, -1, 0, 1 and 2 alone, 723 bytes bigger;
  -3..3 in its place, 50 smaller but `dtswavsample16.wav` 81 bigger; split in abd's s index too,
  2298 bigger. As fast as format 214 (by 60 runs paired with its build, within 1.2%: the DTS:X
  sample with its WAV 1.1% more time decompressing, its 90% interval 0.4% to 2.0%); by the medians
  of 15 runs interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the
  least the DTS:X sample without its WAV decompressing, 359 (format 214's build 359, compressing
  it).
  Since format 216, where a decoded WAV's ABITS have the staircase's as the first guess (the bit
  allocation search unsure) and the search has one, what the search says is the context ag in the
  place of what the encoders' allocation table says (1 the same, 2 the second guess, 3 above, 4
  below; abd's d and k indexes split all of them, -8's d index): the search, unsure, still says how
  sure the staircase's is. In `padded.dts`'s, the staircase's was right 96% of the time where the
  search's was the same, 73% where it was the second guess, 71% where it lay above and 62% below;
  the table said little of it there. With their WAVs, the 36 runs 344159 bytes to 338351 (1.7%:
  `open bitrate.dts`'s 16-bit decode 10.2%, `ES 6.1 16bit.dts`'s 3.7%, `padded.dts` 1.8%;
  `96-24.dts` 17 bytes bigger, five others a byte); without them the same; at -8 `open
  bitrate.dts`'s 16-bit decode 7.2% smaller, `padded.dts` 2.0%. Against it: the search's ABITS first
  where it and the last ABITS agree against the staircase's, and the staircase's where it and the
  last agree against the search's (`padded.dts`'s two agreeing right more often there: at the
  search's least sureness the search's 5800 times to the staircase's 2408, the staircase's 12722 to
  the search's 8705), 1.4-1.6 KB bigger, the contexts having told those cases apart already; the
  search's word only where the table had none, a byte bigger; as 1 the same, 2 the last ABITS, 3
  another, 4437 bytes smaller; 2 the last or the second guess, 5407; the second guess alone, 5610;
  above and below apart, 5755; the search's sureness as sc too, 813 or 381 bigger
  (`dtswavsample14.wav` 192); and where the search's is the first guess, the staircase's word as the
  second guess rather than the last ABITS, 446 bigger. As fast as format 215 (by 60 runs paired with
  its build, within 1.4%: FATE's `dts_es.dts` with its WAV 1.1% more time decompressing, its 90%
  interval 0.2% to 2.5%); by the medians of 15 runs interleaved with it, twice, every sample of the
  check list over 300 KB/s both ways, the least the DTS:X sample without its WAV compressing, 318
  (format 215's build 312, decompressing it: the host slower in the second round for both).
  Since format 217, a decoded WAV's channels linked as format 214 found them (the channel after
  given this one's scale factors and HF VQ vectors, lks and lkv saying so): a VQ subband's scale
  factor goes by the mean of the two channels' values, whose subband the decoder made of the same
  vector at the same scale factor, the decode's rounding in each its own, and so do the searches for
  its vector; and outside the VQ, where the two have the same ABITS and neither a transient, the
  scale factor search runs on both channels' values. `open bitrate.dts`'s 16-bit decode 17902 bytes
  to 16083 (10.2%: the scale factors' mean 4.5%, the vectors' 4.4%, the joint search 1.6%). Against
  it: the bit allocation search on both channels' values too, 502 bytes bigger. And a decoded WAV's
  TMODE has the transient rule's as its second guess (model_smp.inc's er_guess()), in the place of
  the subsubframe after the largest rise: Fire's and `dtswavsample14.wav`'s encoder (and
  `padded.dts`'s) takes a transient at the first subsubframe whose energy is over some T times the
  one's before, the subframe before's last subsubframe counted (in subbands 0-19 at ABITS 5 and up,
  where the largest rise was into the subframe's first it took one 0-3% of the time, against 53-88%
  where the largest lay within, 1.4 times or more), never in a subband that predicts (none of Fire's
  14835 there, of `dtswavsample14.wav`'s 17182, of `padded.dts`'s 77625) nor above subband 19
  (`padded.dts` 0.24% of the time there, 25% below), and its T falls as the ABITS rise (2 at ABITS
  1, 3/2 at 9-10, 21/20 at 16 and up: coarse steps round a quiet subsubframe's values to 0, and its
  decode rises more). So the rule's T is the one of six that has been right most often at the
  subband's class of ABITS, and it has none in a predicted subband or a subband where transients
  have been rare (under a 16th and a 32nd of the time). And where the search finds none (sure), its
  sureness's context says whether a transient at the rule's would have shown: the RMS rule's scale
  factors of the parts before it and from it on the same, one apart or more (the encoder's
  transients the search can't see are those whose two scale factors are the same). Fire's TMODEs
  3883 bytes to 2927, `dtswavsample14.wav`'s 6210 to 4304, `padded.dts`'s 4123 to 3354: with their
  WAVs the rule at a fixed 3/2, the 36 runs 968 bytes smaller; its T by the ABITS, none in predicted
  subbands or above subband 19, fixed, 3003; learned, 3774; with the context, 4394. Against it: the
  neighbours' TMODEs against the rule's where the search has none, 7 bytes bigger; how many of the
  six T agree, in the energy's change's place (ec), 939 bigger. With their WAVs, the 36 runs 338351
  bytes to 332138 (1.8%: Fire 16.6%, `open bitrate.dts`'s 16-bit decode 10.2%, `dtswavsample14.wav`
  6.7%, `padded.dts` 0.9%; four 1-2 bytes bigger); without them the same. As fast as format 216 (by
  60 runs paired with its build, within 1.5%: FATE's `core_51_24_48_768_0` sample with its WAV 1.4%
  more time compressing, its 90% interval 0.4% to 2.2%); by the medians of 15 runs interleaved with
  it, twice, every sample of the check list over 300 KB/s both ways, the least the DTS:X sample
  without its WAV decompressing, 311 (format 216's build 313; the host slower in the first round).
  Since format 218, the transient rule's T may also be 1 + b/19 in subband b, the first guess, and
  the energy before the subframe that it compares with is that of the last subframe in which the
  subband didn't predict: so Fire's encoder's rule, found by its decode's values
  (`dtswavsample14.wav`'s the same; `padded.dts`'s T too), whose detector skips the subframes that
  predict, keeping the energy it had (after one, the rule was Fire's TMODE at ABITS 9 and up 65% of
  the time by the subframe before's energy, 99% by the last one's that didn't predict;
  `dtswavsample14.wav`'s 69% and 99%). In subbands 0-19 the rule was Fire's TMODE 98% of the time at
  ABITS 9-10, 99% at 11-12, 99.7% at 13-15, 98.7% at 16 and up, but 72% at ABITS 1, whose three
  levels show little of the energy (a floor of the least step's noise in each subsubframe's energy,
  74% at best). And how near the ratios of the subsubframes' energies up to the rule's TMODE came to
  its T (within 21/20 of it, 11/10, 11/9, 3/2, 9/4, further) is the TMODE's context st, in the place
  of whether the value before kept its last, with whether the rule has a transient and whether the
  search has one (sdd's j and w indexes split them all). Fire's TMODEs 2927 bytes to 2006,
  `dtswavsample14.wav`'s 4304 to 2514, `padded.dts`'s 3354 to 2571: with their WAVs, the margin as
  the context with the six T, the 36 runs 773 bytes smaller; with whether the rule has a transient,
  1035; and whether the search has one, 1086; with T 1 + b/19 too, 3387; with the energy of the last
  subframe that didn't predict, 4263. Against it: the margin as the nearest after a subframe that
  predicted or had ABITS 0, 253 bytes smaller by the subframe before's energy, nothing by the last
  one's that didn't predict; skipping the subframes of ABITS 0 too, the same. With their WAVs, the
  36 runs 332138 bytes to 327875 (1.3%: Fire 19.3%, `dtswavsample14.wav` 6.7%, `padded.dts` 0.9%;
  ten 1-8 bytes bigger, `open bitrate.dts`'s 16-bit decode 8); without them the same. As fast as
  format 217 (by 60 runs paired with its build, within 1.2%: FATE's `dts_es.dts` with its WAV 1.0%
  more time compressing, its 90% interval -0.1% to 2.1%); by the medians of 15 runs interleaved with
  it, twice, every sample of the check list over 300 KB/s both ways, the least the DTS:X sample
  without its WAV decompressing, 335 (format 217's build 337).
  Since format 219, a channel's TMODE where the WAV doesn't bind it (or there is none) has the
  transient rule's context too: whether the rule would take a transient at the subframe's first
  subsubframe (TMODE 0) or go on to the next, by the subband's first scale factor (coded with its
  ABITS since format 165), whose square 8 times over is the most energy that subsubframe can have,
  against T (1 + b/19) times the energy of the subband's last 8 decoded values before the subframe
  (the last subframe's in which it didn't predict): the context st, 3-9 by that ratio's square
  (under 1/32, 1/8, 1/2, 1, 2, 16, and over), 10 where the subband has no first scale factor, 11
  where it predicts, 12 above subband 19 (sdn's j, w, h and i indexes split them). Without their
  WAVs, as the context in j and w, the 31 runs 23114 bytes smaller; in h too, 28195; and in i, 28715
  (in i but not h, 25205). Without their WAVs, the 31 runs 57330114 bytes to 57301399 (0.05%:
  `padded.dts` 0.17%, `dtswavsample14.wav` 0.16%, Fire 0.15%, `ES 6.1 16bit.dts` 0.025%; 17 of
  FATE's short samples 1-3 bytes bigger each); with them the same. As fast as format 218 (by 60 runs
  paired with its build, within 0.7%: FATE's XCH sample with its WAV 0.7% more time decompressing,
  its 90% interval -1.2% to 3.5%); by the medians of 15 runs interleaved with it, twice, every
  sample of the check list over 300 KB/s both ways, the least the DTS:X sample without its WAV
  decompressing, 317 (format 218's build 327; by 60 runs paired with it, 0.6% less time, its 90%
  interval -1.6% to 0.2%).
  Since format 220, subband 0 of a channel the WAV doesn't bind (or where there is none) has a long
  fit of its own, of 80 regressors: the short fit's 24, the subband's past from the 17th value
  before to the 56th (the other subbands' to the 52nd), the earlier channels' 4 errors, and 12 of
  the LFE's decoded values where the LFE isn't bound, the one whose time the sample's is in and
  every second one before it, each by a 16th (0 for those not yet coded): the LFE is mostly the bass
  that the main channels carry in subband 0, and the subframe's LFE values are coded before its
  subbands'. On the four biggest without their WAVs (Fire, `dtswavsample14.wav`, `padded.dts` and
  `dtswavsample16.wav`: 45239997 bytes), each alone: in subband 0, 4 of the LFE's values in the
  place of the long fit's 4 oldest, 13021 bytes smaller (those dropped alone, 3987 bigger), 2 or 8
  of them, 13033 and 11378; by a 16th, not a 64th, 13612 (by 1/256, a 4th or 1, 10733, 13397 and
  13321); every long fit's past to the 56th, 6575, with subband 0's 4 oldest the LFE's, 20409;
  subband 0's own fit, with 4 of them, to the 52nd, 16963, to the 56th, 64th, 72nd and 80th, 19603,
  22868, 24133 and 25129 (4.9% more time compressing Fire); to the 64th with 8, 12, 16 or 24 of the
  LFE's values, 24908, 27097, 29376 and 32052, 8 or 16 every second one, 27801 and 33038 (8.1% more
  time compressing Fire), 8 every 4th, 22423, the 4 from the one after the sample's back, 21451;
  subband 1 too (to the 64th, 4 of the LFE's), 25205 (22868 without); this, 28478 (by the same
  measure 1.3% more time compressing Fire). Without their WAVs, the 31 runs 57301399 bytes to
  57271972 (0.05%: Fire 0.095%, `dtswavsample16.wav` 0.088%, `master_audio_7.1_24bit.dts` 0.023%,
  `dtswavsample14.wav` 0.013%, `3-1.dts` and `96-24.dts` 0.012%; `dts_es.dts` 3 bytes bigger); with
  them the same. By 60 runs paired with format 219's build, as fast on the check list's samples
  (within 1.5%: the DTS:X sample without its WAV 1.5% less time compressing, its 90% interval -3.8%
  to 1.2%); Fire without its WAV, by 16, 3.1% more time compressing (its 90% interval 0.9% to 3.5%)
  and 1.5% decompressing (-1.1% to 7.1%); by the medians of 15 runs interleaved with it, twice,
  every sample of the check list over 300 KB/s both ways, the least the DTS:X sample without its WAV
  decompressing, 305 (format 219's build 306; the host slower in the second round).
  Since format 221, the first scale factor of a channel the WAV doesn't bind (coded with its ABITS
  since format 165, by format 176's fit) has four more things in its fit: the gain of the subband's
  ADPCM predictor this subframe, where it predicts, on the subband's last 16 decoded values (half
  the log2 of the last 12's energy over that of the prediction's errors at them, each plus 1, within
  -2..6), the same of the last subframe's predictor, where it predicted then, and whether each
  predicts; and where the subband's PMODE has switched from the last subframe's (or it predicts
  where it had none then), the logistic is 1.25 times as wide. A predicting subband's scale factor
  is the level of the prediction's residual, not of the values: in `dtswavsample16.wav`, where a
  subband began to predict the fit's value lay 2.82 steps over the scale factor on average (RMS
  3.87), where it stopped 2.37 under it (3.71), 161 thousand of its 3.27 million first scale factors
  (some 81 KB of them). On the four biggest without their WAVs (Fire, `dtswavsample14.wav`,
  `padded.dts` and `dtswavsample16.wav`: 45211519 bytes), each alone: the two gains alone, 6980
  bytes smaller; whether each predicts alone, 17294; both, 18895 (with whether both do too, 18880);
  the logistic 1.25 or 1.5 times as wide at a switch, 19156 and 18317; the gains over the last 64,
  32, 24 or 8 values, 19156, 19653, 20045 and 18808; over 16, 20171. Against it: the samples'
  spreads at a switch rescaled by how the level the scale factor says moved, 1359 bytes bigger, by
  its root 1780 smaller but Fire and `dtswavsample14.wav` 53 and 114 bigger. Offline, on format
  220's `dtswavsample16.wav`: the first scale factors' residuals from the fit as far above it as
  below (1.89 and 1.86 steps on average), a two-piece logistic best with one scale on both sides.
  Without their WAVs, the 31 runs 57271972 bytes to 57248140 (0.04%: `96-24.dts` 0.063%,
  `dtswavsample16.wav` 0.059%, `master_audio_7.1_24bit.dts` and `open bitrate.dts` 0.055%,
  `padded.dts` 0.033%; four of FATE's short samples a byte bigger); with them the same. By 60 runs
  paired with format 220's build, as fast on the check list's samples (within 0.8%: the DTS:X sample
  without its WAV 0.75% more time decompressing, its 90% interval -3.8% to 6.0%); Fire without its
  WAV, by 16, 0.6% less time compressing (its 90% interval -2.5% to 0.5%) and 0.7% less
  decompressing (-2.0% to 0.7%); by the medians of 15 runs interleaved with it, twice, every sample
  of the check list over 300 KB/s both ways, the least the DTS:X sample with its WAV compressing,
  310 (format 220's build 312).
  Since format 222, the long fits of subbands 1 to 15 of a channel the WAV doesn't bind have 8 more
  regressors after the earlier channels' errors: the subband below's decoded values from the 6th
  before the sample's time to the one after it, the subsubframe's last at most (0 past it, and all 0
  where the subband below has no ABITS, its values coming at the subframe's end): a subsubframe's
  subbands are coded in turn, the subband below's 8 before the subband's. The bank's neighbouring
  subbands overlap, a sound near their common edge in both. On the four biggest without their WAVs
  (Fire, `dtswavsample14.wav`, `padded.dts` and `dtswavsample16.wav`: 45191348 bytes), each alone:
  in the short fit (and so in the long ones too), 4 of the values from the one before the sample's
  time, of its subsubframe alone, 10217 bytes smaller (3 of them, 8619), from the second before,
  14822, with the subsubframe before's, 22649, from the third before, 25959, from the fourth (the
  sample's time's left out), 17202, 8 from the 6th before, 38203 (10% more time compressing
  `dtswavsample14.wav`); in the long fits alone, 12 from the 10th before, 39193, 8 from the 5th
  before, 35805; this, 35525 (3.5% more time compressing `dtswavsample14.wav`). As the regressors of
  format 169's cascade, which fits the fit's errors, they had made 9 streams 0.06% bigger. Without
  their WAVs, the 31 runs 57248140 bytes to 57208723 (0.069%: `dtswavsample16.wav` 0.10%,
  `master_audio_7.1_24bit.dts` 0.094%, `96-24.dts` 0.087%, `padded.dts` 0.056%, Fire 0.035%;
  `Master_Audio_7.1.dts` 37 bytes bigger); with them the same. By 60 runs paired with format 221's
  build, the check list's samples within 1.6% (the DTS:X sample without its WAV 1.6% more time
  decompressing, its 90% interval 0.7% to 2.3%); Fire without its WAV, by 16, 6.1% more time
  compressing (its 90% interval 4.6% to 7.7%) and decompressing (5.5% to 7.8%); by the medians of 15
  runs interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the least
  the DTS:X sample with its WAV compressing, 349 (format 221's build 350; the host faster than at
  format 221's timing), `dts_es.dtsc` without its WAV 377-380 compressing and 374 decompressing
  (format 221's build 401-404 and 394-400).
  Since format 223, every long fit (subbands 0 to 15 of a channel the WAV doesn't bind) has 12 more
  regressors after the others (subband 0's after the LFE's): the channel before's values of the
  subband from the 2nd to the 5th before the sample's time and after it, and the channel two
  before's at the 2nd and 3rd, the subsubframe's last at most (0 past it, and all 0 where the
  channel has no ABITS there): a subsubframe's channels are coded in turn, all of a channel's
  subbands' 8 before the next channel's. The short fit has their values at the sample's time and
  either side of it (format 159); a sound reaching two microphones at different times, or a mix's
  delays, put the channels' likeness further apart. On the four biggest without their WAVs (Fire,
  `dtswavsample14.wav`, `padded.dts` and `dtswavsample16.wav`: 45155823 bytes), each alone: in the
  long fits from subband 1 up, the channel before's at the 2nd and 3rd before and after, 23251 bytes
  smaller, to the 5th, 29735 (the channel two before's in their place, 8733), the 2nd and 3rd of
  both, 30390; in subband 0's too, the channel before's to the 5th, 32496, the 2nd and 3rd of both,
  34593, the channel before's to the 7th, 36982; this, 41648 (`dtswavsample16.wav` 36543, Fire
  3304). With it, against: the long fits under subband 4 forgetting by 0.9955 a sample (0.996), 2048
  bytes smaller but for `dtswavsample16.wav` (3261 smaller) 1213 bigger, by 0.9965 or 0.997 3372 and
  8834 bigger; those from 4 up by 0.998 or 0.999 (0.9985), 137 and 3708 bigger; their ridge 3 times
  as big, 236; the channel before's 2nd and 3rd in the short fit too (the long fits' from the 4th
  instead), 6111 smaller but Fire and `padded.dts` 1388 and 1809 bigger, in the short fits from
  subband 16 up alone (the long fits' as they are), 7307 smaller, Fire and `padded.dts` 596 and 947
  bigger; the long fits of subbands 1 to 3 refitted every other 16 values, not every 16, 5999 bigger
  (`dtswavsample16.wav` 5631; 2.6% fewer instructions). Without their WAVs, the 31 runs 57208723
  bytes to 57154719 (0.094%: `ES_6.1_16bit.dtsc` 0.27%, `96-24.dts` 0.15%, Fire and
  `dtswavsample16.wav` 0.13%, `master_audio_7.1_24bit.dts` 0.058%; `open bitrate.dts` 20 bytes
  bigger); with them the same. By 60 runs paired with format 222's build, the check list's samples
  within 1.7% (the DTS:X sample without its WAV 1.7% less time compressing, its 90% interval 2.8%
  less to 0.2% more); Fire without its WAV, by 16, 8.1% more time compressing (its 90% interval 6.4%
  to 9.1%) and 10% decompressing (6.9% to 11%); by the medians of 15 runs interleaved with it,
  twice, every sample of the check list over 300 KB/s both ways, the least `dts_es.dtsc` without its
  WAV, 343-344 compressing and 338-343 decompressing (format 222's build 370-380 and 365-370).
  Since format 224, the extension pass's channels (XCH's back centre, XXCH's) take the core's
  channels as their earlier ones, at the same time: a decoder mixes an extension channel into the
  core's (6.1's back centre into the surrounds, at 1/sqrt(2)) and takes it out again, so the core's
  surrounds hold much of it. The core's pass is the frame's first, and a core channel's rings hold
  its values of the whole frame (where the WAV binds it in none of its subframes): the short fit's 4
  earlier channels' values at the sample's time and the 2 nearest's either side of it (format 159's)
  are theirs, as are format 223's 12 in the long fits, from the frame's values, not the
  subsubframe's, and the cascade's two channels' values (without their errors); the first scale
  factor's fit (format 176's) takes their scale factors this subframe and the last as the channel
  before's and the one before it, the HF VQ coder their vectors as its guesses, PMODE's and the
  predictor's coders (format 180's) theirs. Without its WAV, `ES_6.1_16bit.dtsc`'s XCH channel's
  values 520052 bytes to 265298. On `ES_6.1_16bit.dtsc` and `dts_es.dtsc` without their WAVs
  (3801783 bytes), each alone: the short fit's, 269537 bytes smaller; the long fits' too, 274234;
  the cascade's too, 275250; then the scale factors, 9896, the HF VQ vectors, 3052, PMODEs and
  predictors, 186. Against: format 158's ABITS guess by the core's channel before, the same; the
  flag of whether a subband's ABITS is 0 by the channel before's ABITS at the subband this subframe,
  2 bytes bigger (in every pass, the four biggest without their WAVs 5 bigger); the values' context
  pk as that of a channel with a channel before, 1177 bigger; the core channels' fit errors in the
  long fits and the cascade too, kept by the frame's time, 895 smaller for 0.25 MB more memory;
  their surprises (format 189's) too, 85. Without their WAVs, the 31 runs 57154719 bytes to 56866339
  (0.50%: `ES_6.1_16bit.dtsc` 7.7%, `dts_es.dtsc` 6.1%, FATE's `xbr_xch_61_24_48_3840`,
  `xch_61_24_48_768` and `xll_xch_61_24_48_768` 5, 2 and 1 bytes smaller; FATE's
  `x96_xch_61_24_96_3840` 10 bytes bigger); with them the same. By 60 runs paired with format 223's
  build, `dts_es.dtsc` without its WAV 1.9% more time compressing (its 90% interval 0.4% to 5.2%)
  and 0.2% decompressing (0.9% less to 1.1% more), FATE's 7-frame XCH sample and the DTS:X sample
  without their WAVs within 0.6% compressing; Fire without its WAV, by 16, 1.2% more time
  compressing (its 90% interval 0.8% less to 2.7% more); by the medians of 15 runs interleaved with
  it, twice, every sample of the check list over 300 KB/s both ways, the least `dts_es.dtsc` without
  its WAV, 335-350 compressing and 329-344 decompressing (format 223's build 337-339 and 333-341),
  and the DTS:X sample without its WAV decompressing, 333-363 (format 223's build 308-366).
  Since format 225, the values of a channel the WAV doesn't bind (or where there is none) have more
  to go by. smn has 13 more contexts, each in some of its indexes: the budget's state (none, the
  last value of its 8-block or part, one to five before it, six or more), its kind (the louder 8's
  rule, the RMS rule's part, the peak rule's with the part's peak short of the cell, or reached),
  its pressure (the middle of what the values left may take over what they would at the cell's
  middle: none, or under 1/4, 1/2, 0.8, 1.25, 2, 4 or more) and, by the peak rule, how likely the
  part then reaches its peak (under 0.1, 0.25, 0.5, 0.75, 0.9, 0.97 or more); the sample's place in
  its 8; how many values the subband has had (their bits, to 8); which side of the subband's
  transient it lies; whether this subframe's step change rescaled the spreads, and which way; the
  extension pass, and the channel's place in the pass; the residual's spread's square against its
  base's (under 0.8, 1.1, 1.5, 2, 3, 5, 9 or more); the sign of the subband's last residual from the
  fit's value, and that of the channel before's fit error at the sample, past a quarter of a step,
  each against the fit's side. The fit's logistic's scale (format 173's) is times two more by the
  sample's place in its 8, each from 1 and learned as the channel's is, within 0.5..2: one by the
  channel and the subband's group (0, 1-3, 4-15, the rest), one by the channel and the subband. The
  z path's (format 182's) is times the channel's own and one by the subband below's surprise at the
  sample's place this subsubframe (its |residual| over the scale it was coded at, by either path, in
  8 steps, or none), learned so too. Where both the fit and the z path can code a value (the fit
  warm and a cell's rule held), each one's logistic prices every 4th value, -log2 of its mass at the
  value (the one not taken at the scale it would have had), and the fit is taken where the sum of
  its price less the z path's, decayed by 1/512 a priced value, is under 0, its spread under format
  172's NW_TH of the values' or not. The first scale factor's fit (format 176's) has the subband's
  trend, its last 8 values' energy over the 8 before's (in halved log2, within -4..4), and an
  extension pass's channel whose two channels before are the core's (format 224's) the scale factor
  their values' sum's RMS over 2 would take this subframe, against the subband's last, as a decoder
  mixes 6.1's back centre into both surrounds. smn's patterns and numbers were climbed on format
  225's dumps of 12 pieces of the no-WAV streams (13 MB), with the rows each index can address (its
  variables' buckets multiplied) capped, then pruned for speed: of the new variables' 68 thresholds
  in the 9 indexes over their tighter caps, 37 cleared, the cheapest on the dumps first for each
  halving of an index's rows, to a third to a twelfth of the climb's rows; scn, abn, sdn and vpn
  retuned on the same dumps. On the four biggest without their WAVs (Fire, `dtswavsample14.wav`,
  `padded.dts` and `dtswavsample16.wav`: 45114175 bytes), 148454 bytes smaller (0.33%: Fire 0.90%,
  the others 0.26-0.32%); without each part (its patterns 0, or its code left out): the contexts,
  126057 bytes bigger; the switch, 24195 (`dtswavsample16.wav` 16800); the fit's scales by the
  place, 19127 (`dtswavsample16.wav` 18853, `padded.dts` 306 smaller); the retunes of scn, abn, sdn
  and vpn, 7395; the z path's scales, 2431; the trend, 1041; and on `ES_6.1_16bit.dtsc` and
  `dts_es.dtsc` without their WAVs, the sum's scale factor, 672 and 71. Against: the contexts with
  no cap on their rows (and the prices on every value), 44134 bytes smaller than these, for 31% and
  41% more time on `dts_es.dtsc` without its WAV (decompressing, compressing); the climb's patterns
  unpruned, 1152 bigger, for 3-11% more time than format 224's build (these 0-4%, in the same
  runs); three more thresholds cleared, which the dumps (3 MB of `dtswavsample16.wav`'s 48) priced
  62 bytes smaller, 3610 bigger; the prices on every value (with the uncapped contexts), 507
  smaller, on every second, 888; the fit's logistic mixed into the z path's by how the two had
  priced the last few values, 10392 smaller for 1.9% more instructions, the mixture's weight learned
  by the prices' difference, 3111 and 4053 bigger than that; one logistic in the mixture's place
  (its mean and variance, or its centre the two's mixed and its scale the z path's or the two's
  mixed), bigger than none. The same values, for 0.6% fewer instructions: frexp() by the double's
  bits where it is normal, and the step's ratio of logistic scales from tables of SF6's and SF7's
  entries; and smn's counters in an order where its 29 commonest nodes (the length's root, the sign,
  the length tree's first levels) come first in the row, its first 174 bytes of 660: 2% less time
  on `dts_es.dtsc` without its WAV. Without their WAVs, the 31 runs 56866339 bytes to 56700156
  (0.29%: Fire 0.90%, `dts_es.dtsc` 0.56%, `dtswavsample14.wav` 0.32%, `dtswavsample16.wav` 0.30%,
  `ES_6.1_16bit.dtsc` 0.29%, `padded.dts` 0.26%, `96-24.dts` 0.18%; FATE's 18 short samples, their
  signal noise near full scale, 46 to 100 bytes bigger each, 1.4-2.6%, of their 1205 bytes the
  contexts' 302 and the retunes' 588); with them the same but for the DTS:X sample with its
  heights' WAV, 4 bytes smaller. Callgrind: `dts_es.dtsc` without its WAV 13656 million
  instructions to 13912 compressing (1.9% more), 13442 to 13683 decompressing (1.8%).
  By 60 runs paired with format 224's build, `dts_es.dtsc` without its WAV 6.0% more time
  compressing (its 90% interval 4.0% to 7.3%) and 6.6% decompressing (5.3% to 7.8%), the DTS:X
  sample without its WAV 3.0% compressing (0.1% to 7.1%), FATE's 7-frame XCH sample without its WAV
  0.3% (1.4% less to 3.2% more); Fire without its WAV, by 16, 5.8% more time compressing (4.5% to
  6.1%). Compressing `dts_es.dtsc`, as cachegrind simulates it, the first level's instruction
  cache misses 112 million times (format 224's build 54.7 million; the sample's code 59 KB of
  machine code, 49 KB in format 224, smn's coder's 60 KB), its data cache 141.3 million times
  (136.5 million). By the medians of 15 runs interleaved with it, twice, every sample of the check
  list over 300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 316-321 compressing and
  307-310 decompressing (format 224's build 327-332 and 326-328), and the DTS:X sample without its
  WAV decompressing, 307-376 (format 224's build 317-389).
  Since format 226, the long fits from subband 4 up (NW_BS) are refitted half as often, those to 7
  every 4th 16 samples and those from 8 (NW_B4) every 8th (a lean stream's every 8th and 16th);
  between, as the short fit is taken from the long one's sums' first rows (format 188's), the long
  fit's first 24 weights, the short regressors', are solved again by its others as they are: one
  block Gauss-Seidel step, (R_s + d I) w_s = c_s - R_ls' w_l, R_s and c_s the sums' first 24 rows
  and R_ls the rows below them, their first 24 columns, by the short fit's own factor, with no more
  factoring. That pays for format 225's mixture, left then for its time: where both the fit and the
  z path can code a value (the fit warm, a cell's rule held) and the z path does, its logistic is
  mixed with the fit's, the fit's weight 1 / (1 + 2^d), d the fit's price less the z path's on the
  subband's values decayed by half a value (NW_QD), none under 0.1 (NW_QL) and 0.7 at most (NW_QH),
  the prices on every value the z path codes there and every 4th the fit does (format 225's switch
  by every 4th still). And 17 of the sample model's constants are retuned: by coordinate descent on
  12 pieces of the six biggest streams without their WAVs (7855186 bytes by format 225's build; with
  its model, then with this one), 23 of the 63 tried moved, to 7851626 bytes; then on the six whole
  streams, each put back alone, six made those bigger and stay as they were (NWC_LAM 0.93, 3091
  bytes, Fire 5914; AM_C, 2347; AM_O, 618; NW_BM, 406; AM_VR, 356; SFL_SB, 43). Of the 17, each put
  back alone: NWC_GR 150 (256), 5730 bytes bigger (`dtswavsample16.wav` 6237); LFN_LAM 0.983 (0.99),
  4035; NWC_MU 0.13 (0.1), 1523; NW_LS 1.07 (0.75), 1482; NW_LCL 0.55 (0.65), 1401; NW_TH 0.977
  (0.95), 1058; the other 11, 49 to 793 each. On the six without their WAVs (Fire,
  `dtswavsample14.wav`, `padded.dts`, `dtswavsample16.wav`, `ES_6.1_16bit.dtsc` and `dts_es.dtsc`:
  48468039 bytes), 30363 bytes smaller (0.063%), each of them; with format 225's constants, 9101
  (the mixture alone 9510; the schedule and the step alone 367 bigger). By callgrind on
  `dts_es.dtsc` without its WAV, in an experiment's build: the schedule 3.1% fewer instructions, the
  step 1.6% more, the mixture 2.1% more. Against: the schedule without the step, 6971 bytes bigger
  (`dtswavsample16.wav` 6289); with these, subbands 1 to 3 refitted every other 16 samples too, 3372
  bigger for 2.3% fewer instructions, subband 0 too, 8083 bigger for 3.2% fewer, subband 0 alone,
  4787 bigger for 1.0% fewer; the step by a factoring of its own, the same size for 0.6% more; the
  prices on every value, 3 bytes smaller on the pieces; a second outside prediction for smn's
  decisions, in the lane of its hint: the z path's logistic at 1.5 times its scale, 118 bytes
  smaller on the pieces, at twice or half, 26 and 783 bigger, the other path's where both are
  priced, 237 smaller. Without their WAVs, the 31 runs 56700156 bytes to 56668385 (0.056%:
  `dts_es.dtsc` 0.096%, Fire 0.080%, `dtswavsample16.wav` 0.079%, `dtswavsample14.wav` 0.052%,
  `96-24.dts` 0.035%, `master_audio_7.1_24bit.dts` 0.033%, `ES_6.1_16bit.dtsc` 0.031%, `padded.dts`
  0.022%; FATE's 18 short samples 68 bytes bigger in all, 12 of them 5 to 22 bigger, 6 of them 1 to
  11 smaller); with them the same but for the DTS:X sample with its heights' WAV, 2 bytes smaller.
  Callgrind: `dts_es.dtsc` without its WAV 13912 million instructions to 13932 compressing (0.15%
  more), 13683 to 13676 decompressing (0.05% fewer). By 60 runs paired with format 225's build,
  compressing `dts_es.dtsc` without its WAV takes 1.3% more time (its 90% interval 0.3% to 2.6%),
  more than its instructions, and decompressing it 1.8% more (0.7% to 3.2%); the DTS:X sample
  without its WAV 1.0% less compressing (2.3% less to 0.3% more) and 0.7% less decompressing (1.0%
  to 0.3% less), FATE's 7-frame XCH sample without its WAV 0.5% less compressing (1.5% less to 1.0%
  more); Fire without its WAV, by 16, 0.1% less (1.1% less to 0.9% more). By the medians of 15 runs
  interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the least
  `dts_es.dtsc` without its WAV, 324-332 compressing and 321-329 decompressing (format 225's build
  331-332 and 331-337).
  Since format 227, once a stream has had 100000 of code_index_nw()'s decisions (NW_PW), each of
  them whose outside prediction is within 4 of 4096 sure, either way (NW_PX), is coded by that
  prediction alone, as is each of the fit's magnitudes' top bits (the two after the length's; the z
  path's by smn as before): none of smn's counters', mixers' or APMs' work, nor their training, each
  calibrated as format 108's kinds of decision are, by the path and the decision (the length's, the
  top bits' first and second, the sign's), eight kinds of their own (FC_PRP's: pbit()). Where the
  fit's value codes a sample, smn had done no better than its outside prediction past the length
  (the magnitude's class is where its contexts tell), and its work is about 700 instructions a
  decision; before the 100000, every decision by smn as before, which early in a stream does better
  than the prediction alone (below). And where the LFE isn't against the audio's (format 159's fit),
  a second fit beside the first, of the same, forgetting by 0.93 a sample (LFN_LAM2), the first now
  by 0.995 (0.983): the value the two fits' weighed by the mean squares of their errors, each value
  0.15 of the way (LFN_RQ), each fit's weight the other's mean over the two's sum. And NWC_GR 115
  (150), NWC_MU 0.169 (0.13) and NW_TH 0.9823 (0.977): format 226's coordinate descent's steps taken
  a step further on the six whole streams. On the six without their WAVs (48437676 bytes by format
  226's build), 20472 bytes smaller (0.042%): the outside prediction alone 10351, the LFE's two fits
  7095, the constants 3042, the 100000 decisions' wait 16 bigger. Against, on the tuner's 12 pieces
  of the six (7852283 bytes by format 226's build): the near-sure decisions alone, 171 smaller, with
  the fit's top bits 1127, the top bits' first and second in one kind 58 bigger; with the wait, the
  fit's lengths by the outside prediction too, 6827 bigger, the fit's signs 706, the z path's top
  bits 369, its signs 235; every decision so (no wait), 25186 bigger than format 226's build.
  Without the wait, the 19 short runs without their WAVs 427 bytes bigger in all and
  `master_audio_7.1_24bit.dtsc` 1539 bigger (with it, 217 smaller); a wait of 30000 decisions, the
  six 8 bytes smaller but the other six biggest runs 932 bigger; of 300000, the six 26 bigger and
  those 56; of 1000000, those 142; an APM of the outside prediction by the node for the fit's top
  bits, at three quarters or half of it, those six runs 2216 and 628 bytes bigger. The LFE's one fit
  at 0.9713, 3471 bytes smaller than at 0.983, against the two fits' 7095; three fits (0.997, 0.97
  and 0.9), 236 smaller than two; the two at 0.995 and 0.9, at 0.99 and 0.93, or each value 0.3 of
  the way, 735, 270 and 314 bigger; the LFE's scale's constants (LFN_K, LFN_RE, LFN_S0) moved,
  within 90 bytes on `dtswavsample16.wav`, `dtswavsample14.wav` and Fire. A second fit of the first
  scale factors' moves (format 176's), forgetting faster, weighed with the first as the LFE's two:
  at 0.995 106 bytes smaller on the pieces, at 0.97 1182 bigger; not taken. Without their WAVs, the
  31 runs 56668385 bytes to 56646978 (0.038%: `dtswavsample16.wav` 0.064%, `dtswavsample14.wav`
  0.028%, `padded.dts` 0.0073%, `ES_6.1_16bit.dtsc` 0.0064%, `open_bitrate.dtsc`,
  `master_audio_7.1_24bit.dtsc`, `Master_Audio_7.1.dtsc`, `3-1.dtsc`, `Master_Audio_5.0_96khz.dtsc`
  and `96-24.dtsc` 104-234 bytes each, `dts_es.dtsc` 8; Fire 102 bytes bigger, FATE's short samples
  57 bigger in all, 15 of them 1 to 12 bigger, 2 of them 1 and 7 smaller); with them the same.
  Callgrind: `dts_es.dtsc` without its WAV 13932 million instructions to 13447 compressing (3.5%
  fewer), 13676 to 13285 decompressing (2.9% fewer). By 60 runs paired with format 226's build,
  compressing `dts_es.dtsc` without its WAV takes 4.5% less time (its 90% interval 3.7% to 5.5%
  less), more than its instructions, and decompressing it 4.6% less (2.9% to 6.0% less); the DTS:X
  sample without its WAV 0.3% less compressing (4.2% less to 1.2% more) and 0.9% more decompressing
  (1.1% less to 3.0% more), FATE's 7-frame XCH sample without its WAV 1.2% more compressing (1.8%
  less to 4.9% more); Fire without its WAV, by 16, 6.0% less (5.2% to 7.0% less). By the medians of
  15 runs interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the
  least the DTS:X sample without its WAV, 328-350 compressing and 331-338 decompressing (format
  226's build 333-345 and 334-353), `dts_es.dtsc` without its WAV 341-352 and 338-358 (format 226's
  build 325 and 322-340).
  Since format 228 the magnitudes' bits past the top ones (LEN_TOP) are coded by code_index_nw()'s
  outside prediction alone too, each path's a kind of its own (pbit(): FC_PRP's 8 and 9), once the
  stream has had format 227's NW_PW of its decisions, and where the prediction has mass; else by
  smn's mantissa counters as before. Every decision's calibration (fbit()) goes by half octaves of
  the unlikely value's probability, not octaves (FC_S: 17 bins with the last one's end, the
  correction between a bin's and the next one's as before), its a 1 to 511 of 4096 and 8 past it (2
  to 255 and 16 before), its counts halved at 65536 decisions (16384). And smn's decisions there
  through its mixers, calibrated as FC_MIX's before, are kinds of their own, by the path and the
  decision (FC_NW's 16: the length's by its tree's level, to 4, the top bits' first and second, the
  sign's). By the decisions' costs on the tuner's 12 pieces without their WAVs (format 227's build):
  of the subband samples' 7169011 bytes, the fit path's lengths 2072244 (0.60 bits a decision), its
  top bits 1043985 (0.93), the bits past them 982034 (0.9986), its signs 792451 (0.93); the z path's
  lengths 1191433 (0.71), top bits 364114 (0.87), the bits past them 165773 (0.9964), signs 511172
  (0.986); by the outside prediction, the bits past the top ones 0.9964 and 0.9924 bits. On those 12
  pieces (7850831 bytes by format 227's build): the bits past the top ones by the outside
  prediction, the fit path's 2097 bytes smaller, both paths' 2698 (from the stream's first decision
  on, 2785, but `master_audio_7.1_24bit.dtsc` without its WAV 1112 bigger than with the wait); the
  half octaves for the outside prediction's kinds 125 more, for every kind 485; the a's and the
  halving 180 more; smn's kinds by the decision 424 more, by the path too 541, the length's first
  level apart 158 more, every level and the top bits' first and second 58 more: 4207 smaller in all,
  4124 with the wait. Against: the bits past the top ones by their counter and the prediction mixed
  (the mantissa mixer's, by the node and smn's n context), the fit path's 1069 bytes smaller and
  both paths' 1610, against 2097 and 2785 by the prediction alone; their first bit's kind and the
  rest's apart, 26 bigger; the outside prediction's kinds apart where a budget weighs the tails, 4
  smaller; a quarter of an octave a bin, 7 bigger than half; the halving at 8192 or 32768, 92 bigger
  and 39 smaller; the a's 4 and 32, 142 bigger, 1 and 8 (from 256 as before), 91 smaller, 2 and 16
  from 128 or 512, 99 bigger and 60 smaller; the cap's counts by kind, for the outside prediction's
  kinds or all, 12 and 15 smaller (not taken); the other families' decisions through the mixers by
  their nodes' kind (the value's length's and the family's own), 8 bigger; a second outside
  prediction into smn's mixers (the hint's input, which smn has free), the logistic at twice the
  scale, 16 bigger, the other path's logistic, 6206 bigger. Without their WAVs, the 31 runs 56646978
  bytes to 56615400 (0.056%: `3-1.dtsc` 0.086%, `dtswavsample16.wav` 0.059%,
  `Master_Audio_5.0_96khz.dtsc`, `Master_Audio_7.1.dtsc`, `master_audio_7.1_24bit.dtsc` and
  `padded.dtsc` 0.053-0.055%, `dtswavsample14.wav` and `dts_es.dtsc` 0.050-0.051%,
  `open_bitrate.dtsc` 0.049%, Fire 0.048%, `ES_6.1_16bit.dtsc` 0.042%, `96-24.dtsc` 0.030%; the 19
  short samples 90 bytes smaller in all, 18 of them 1 to 13 smaller, the DTS:X sample the same);
  with them 327869 to 327870 (`96-24.dtsc` with its full WAV 17 bytes smaller, six others 1-2
  smaller, twelve 1-4 bigger). Callgrind: `dts_es.dtsc` without its WAV 13447 million instructions
  to 13502 compressing (0.4% more), 13285 to 13294 decompressing (0.07% more). By 60 runs paired
  with format 227's build, compressing `dts_es.dtsc` without its WAV takes 0.1% more time (its 90%
  interval 0.6% less to 1.3% more), decompressing it 0.8% more (0.4% to 1.2% more); the DTS:X sample
  without its WAV 1.7% more compressing (0.9% to 2.5% more) and 1.4% more decompressing (1.1% to
  1.8% more), FATE's 7-frame XCH sample without its WAV 0.8% more compressing (0.2% less to 1.4%
  more); Fire without its WAV, by 16, 1.1% less (1.6% less to 1.4% more). By the medians of 15 runs
  interleaved with it, twice, every sample of the check list over 300 KB/s both ways, the least
  `dts_es.dtsc` without its WAV, 335-338 compressing and 328-334 decompressing (format 227's build
  336-338 and 334-336), the DTS:X sample without its WAV 350-365 and 342-346 (351-356 and 350-353).
  Since format 229 two quick fits beside the subband's fits, from the subband's 96th value on
  (NW_XS0, 32 before the cascade, the only reader of their values: a short stream, whose subbands
  have fewer, without them): one of 12 regressors, the subband's last 4 values and the 8 earlier
  channels' values of the sample the short fit has (NW_XO, NW_XN), forgetting by NW_XLAM (0.97) a
  sample; one of the 4 earlier channels' values of the sample alone (NW_X2N), by NW_X2LAM (0.995);
  their samples weighed as the fits' are, each refitted every NW_K samples, its ridge NW_XRIDGE
  (1e-4) of its mean diagonal (nw_xrefit()). The fits, of some hundreds of samples, follow the
  channels' ties slowly, the quick fits as they have been of late: their values less the fit's, in
  steps, are the blend's fourth and fifth inputs, and two more choices beside the cascade's four,
  weighed by their errors' means as those are (nw_xm), the six by half the power the four were
  (NWC_PT 64 to 32: (m / m_k)^16 where the stream's scale factors keep to their rule, ^32
  elsewhere). The blend's coefficients are kept (nwb_a, nwb_af) and re-solved every NWB_P-th (4th)
  sample, where they were solved every sample; and the cascade's and the blend's constants are
  retuned (NWC_LAM 0.9 to 0.915, NWC_LAM2 0.97 to 0.95, NWC_RIDGE 0.026 to 0.075, NWC_GR 115 to 90,
  NWB_LAM 0.997 to 0.998, NWB_RIDGE 0.01 to 0.075, NWB_LAM2 0.98 to 0.95). On the tuner's 12 pieces
  without their WAVs (7846707 bytes by format 228's build): the first quick fit 10205 bytes smaller,
  the second 2305 more, the blend re-solved every 4th sample 311 back, the constants 1197 more, the
  two choices 2155 more, their power 613 more, the constants again 570 more, the quick fits from the
  subband's 96th value, not its first, 22 more: 16756 smaller (0.214%). Against: the first quick fit
  of other regressors (the subband's and the channels', by 0.97, in the blend alone), 4 and none
  1904 smaller, 8 and none 2602, none and 8 8944, 4 and 4 8137, 8 and 4 7762, 8 and 8 9370, 12 and 4
  6850 (against 10205); by 0.95 (8 and 8, 8572) or 0.98 (9315), less; with the 4 earlier channels'
  fit errors of the sample (nwc_r's) too, 196 bigger; refitted every other NW_K samples (8 and 4),
  1410 bigger; its samples unweighed, 702 bigger; the fit's value one of its regressors, 476 bigger,
  and the other fit's too, 857; the square of its value less the fit's a term of the spread's square
  (as nhd's is), 4613 bigger; a fit of the short fit's 24 regressors beside the fit, forgetting by
  0.99, weighed into the fit's value by their errors' means, 3065 bigger (by 0.98 and 0.995, 9346
  and 1841), its value less the fit's in the place of the long and the short fits' difference in the
  blend, 6929 smaller (by 0.97), the blend's fourth input, 7161. The second quick fit of the 8
  earlier channels' values the short fit has, 81 bytes more than of the 4 (by 0.995, re-solved every
  sample), but 0.5% more instructions; of the subband's last 4 values and the 4 channels', 547 less;
  of the subband's 4 and the 8, by 0.99, 705 less; by 0.99 and 0.998, 68 and 99 less, by 0.9 and
  0.97, 753 and 276; its ridge 1e-3 (the 8), 31 less. The blend re-solved every 2nd sample, 169
  back, every 8th, 570; the slower one every 4th and the faster every 2nd, 210 back, the other way,
  201; with the six choices every 8th, 332 bigger. A seventh choice, the other fit's value less the
  fit's (in the subbands under NW_BL) or the quick fits' mean, 181 bigger than six (by NWC_PT 64);
  the quick fits' errors' means by a 75th or a 300th a sample where the others' are by a 150th, 2783
  and 3307 bigger (by the power a mean that moves at another rate is the least by its rate as much
  as by its errors); NWC_PT 16 and 128 (by NWC_GR 150), 1317 and 2301 bigger than 32, and 16 by
  NWC_GR 90 or 60, 635 and 240 bigger; the power 32 where the rule holds too, 598 bigger; the quick
  fits from the subband's 64th, 112th, 120th or 128th value (the cascade's start) on, 16, 35, 278
  and 600 bigger than from its 96th. Each sample goes into the quick fits' sums as it comes, not
  kept till a refit as the fits' samples are (the same sums: their R small), and the cascade's and
  the blend's state is zeroed at the subband's 128th value, where the cascade starts, not at its
  first: the same output, a short stream's subbands leaving those pages untouched (the DTS:X sample
  without its WAV, of 32 values a subband, 81.3 million instructions to 79.3 and 2748 page faults to
  2514, format 228's build 79.1 million and 2602). Without their WAVs, the 31 runs 56615400 bytes to
  56487390 (0.226%: `96-24.dtsc` 0.43%, Fire 0.34%, `dtswavsample16.wav` 0.31%,
  `Master_Audio_7.1.dtsc` 0.28%, `dts_es.dtsc` 0.24%, `padded.dtsc` 0.15%,
  `master_audio_7.1_24bit.dtsc` 0.11%, `open_bitrate.dtsc` 0.10%, `dtswavsample14.wav` and
  `ES_6.1_16bit.dtsc` 0.06%, `Master_Audio_5.0_96khz.dtsc` 0.05%, `3-1.dtsc` 0.005%; the 19 short
  samples the same, their subbands' values too few for the cascade); with them the same, 327870.
  Callgrind: `dts_es.dtsc` without its WAV 13502 million instructions to 13972 compressing (3.5%
  more), 13294 to 13758 decompressing (3.5% more). By 60 runs paired with format 228's build,
  compressing `dts_es.dtsc` without its WAV takes 4.7% more time (its 90% interval 4.0% to 5.4%
  more), decompressing it 4.2% more (3.0% to 4.9% more); the DTS:X sample without its WAV 1.7% less
  compressing (3.4% less to 0.6% more) and 1.4% less decompressing (4.8% less to 2.1% more), FATE's
  7-frame XCH sample without its WAV 0.6% less compressing (2.4% less to 2.9% more); Fire without
  its WAV, by 16, 6.0% more (4.1% to 6.8% more). By the medians of 15 runs interleaved with it,
  twice, every sample of the check list over 300 KB/s both ways, the least `dts_es.dtsc` without its
  WAV, 319-320 compressing and 311-314 decompressing (format 228's build 335-337 and 326-328), the
  DTS:X sample without its WAV 342-347 and 338-350 (334-340 and 338-344).
  Since format 230 the long fits under NW_BS, refitted whole every NW_K samples before, are refitted
  whole every NW_PC-th (4th) time, and where the factor kept isn't whole; between, as where a refit
  isn't whole (format 226's short fit and block step), then by one preconditioned conjugate gradient
  step by the factor of the last whole refit, kept (nw_lf, nw_lf0; nw_prefit()): r = c - (R + d I)
  w, z = (L L')^-1 r, w += a z, a = r'z / z'(R + d I) z, where finite. The factor of a few NW_K
  samples before nearly solves the sums now, and the step takes w most of the way, for a sixth of a
  whole refit's work. In the subbands under NW_BL a third quick fit (nw_fx3), from the subband's
  NW_XS0-th value on: of 32 regressors (NW_X3N), the first quick fit's 12, the subband below's 8
  values of the long fits (subband 0's, the LFE's first 8) and the 2 earlier channels' 12 about the
  sample, forgetting by NW_X3LAM (0.99) a sample, its ridge NW_X3RIDGE (1e-4) of its mean diagonal;
  its samples' h's kept till its sums take them every NW_K samples, as the long fits' are, and it
  solved every NW_X3S-th (2nd) time (nw_x3learn()): the channels' ties of a few hundred samples,
  which the first quick fit, of fewer, forgets. Its value less the fit's, in steps, is the blend's
  sixth input (the blend of five elsewhere, its solve by its inputs) and a seventh choice, weighed
  by its errors' mean as the others are. The sums the fits forget at a refit are forgotten as
  nw_flush() takes the samples (R read and written once, not twice), nwh is zeroed where it's read
  alone, not whole, and the block step's sums are kept in registers: the same output. And ten of the
  sample model's constants are retuned (NW_LAM 0.9985 to 0.9991, NW_LAML 0.996 to 0.99636, NW_LT
  0.95 to 0.97, NW_WG 0.15 to 0.089, NWC_MU 0.169 to 0.13, NWC_LAM 0.915 to 0.9065, NW_BE 0.008 to
  0.0176, NW_BM 0.5 to 0.385, SFL_SB 0.5 to 0.455, AM_VR 64 to 29). On the tuner's 12 pieces without
  their WAVs (7829951 bytes by format 229's build): the step between whole refits alone 263 bytes
  bigger, with the third quick fit 2447 smaller (the fit alone 2684), the constants 1434 more: 3881
  smaller (0.050%). Against: two steps between whole refits, 54 bigger (than format 229's build, one
  263); NW_PC 8 by two or three steps, 121 and 67 bigger, NW_PC 2 by one, 191; no step (the short
  fit and the block step alone), by NW_PC 2 and 4, 671 and 1530 bigger; a Richardson step in its
  place (w += a z, a the trace of the sums factored over the sums' now: no second product), with the
  third quick fit 7842 and 13248 bigger by NW_PC 4 and 8 (against 2447 smaller), the step by NW_PC
  8, 2269 smaller; every long fit refitted whole every time, 507 smaller (the bound); from NW_BS up,
  one or two steps after the block step, 500 and 533 smaller, more work than they're worth. The
  third quick fit solved every time, 3050 smaller (against 2684 every 2nd), every 4th, 2193; in the
  subbands under 8 alone, 1682; by 0.993, 0.996 and 0.998, 2982, 2756 and 2511 (solved every time,
  against 3050 by 0.99); without the subband below's 8 (24 regressors), 2143 smaller, 1910 solved
  every 2nd; without the channels' 12 (20), 1149; the subband's last 4 and the channels' 12 alone
  (16), 62 to 179 bigger; in the first quick fit's place (by 0.97 or 0.98), 1659 and 1076 bigger, in
  the second's (by 0.99 or 0.995), 289 and 256; solved at the long fits' refits from their own sums,
  its rows and columns of them (no sums of its own, the long fits' forgetting), 1880 smaller,
  against 2447. The first quick fit of 4 regressors more: the channel before's 4 values about the
  sample past the short fit's, 280 smaller, the subband below's 4 about the sample's time, 604
  bigger, the subband's 17th to 20th last values, 1235 bigger, its 5th to 8th last, 446 bigger (not
  taken). The fifteen constants a tuner moved on format 229's build, 1627 smaller on the pieces, but
  without their WAVs `padded.dtsc` 340 bytes bigger, `master_audio_7.1_24bit.dtsc` 315,
  `open_bitrate.dtsc` 127, the five XCH and XXCH samples at 3840 and 2046 bytes 19 to 37 each and
  three XLL 7.1 ones 2 to 6; five of them left as they were (NW_X2LAM 0.9935, NW_RIDGE 1.21e-5,
  NWB_K 0.9938, AM_O 18.5 and AM_C 433 back to 0.995, 1e-5, 0.992, 24 and 256), the corpus 3665
  smaller than by the fifteen, though `master_audio_7.1_24bit.dtsc` 261 bigger still (by NW_LAM: at
  0.9985 the corpus 8886 bigger, at 0.9988 3681). Format 230's own constants a step each way: NW_X3S
  1, 432 smaller on the pieces for 1.6% more instructions; NW_X3LAM 0.9925, NWB_LAM 0.997, NWC_GR 75
  and NWB_RIDGE 0.05 together, 197 smaller on the pieces and 2613 on the corpus,
  `dtswavsample16.wav` 3135 smaller but `padded.dtsc` 500 bigger and five others 10 to 134 bigger
  (not taken). Without their WAVs, the 31 runs 56487390 bytes to 56458824 (0.051%:
  `ES_6.1_16bit.dtsc` and `96-24.dtsc` 0.107%, Fire 0.092%, `dtswavsample16.wav` 0.060%,
  `dtswavsample14.wav` 0.036%, `Master_Audio_5.0_96khz.dtsc` and `Master_Audio_7.1.dtsc`
  0.030-0.032%, `dts_es.dtsc` 0.022%, `padded.dtsc` and `master_audio_7.1_24bit.dtsc` 0.017%,
  `open_bitrate.dtsc` 0.010%, `3-1.dtsc` 0.009%; the 19 short samples 94 bytes smaller in all, 13 of
  them 1 to 21 smaller, the five XCH and XXCH samples at 3840 and 2046 bytes 3 to 22 bigger, the
  DTS:X sample the same); with them the same, 327870. Callgrind: `dts_es.dtsc` without its WAV 13972
  million instructions to 13940 compressing (0.2% fewer), 13758 to 13721 decompressing (0.3% fewer):
  with the step and the third quick fit 14117 compressing, the forgetting in nw_flush() and nwh
  zeroed where it's read 137 million fewer, the block step's sums in registers 46 million fewer. By
  60 runs paired with format 229's build, compressing `dts_es.dtsc` without its WAV takes 0.4% less
  time (its 90% interval 1.2% less to 0.1% more), decompressing it 0.3% less (0.8% less to 0.5%
  more); the DTS:X sample without its WAV 1.2% less compressing (2.0% less to 2.8% more) and 2.3%
  less decompressing (3.5% less to 1.0% more), FATE's 7-frame XCH sample without its WAV 2.5% more
  compressing (0.0% less to 4.6% more); Fire without its WAV, by 16, 0.7% less (2.2% less to 1.1%
  more). By the medians of 15 runs interleaved with it, twice, every sample of the check list over
  300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 328-341 compressing and 324-327
  decompressing (format 229's build 321-337 and 324-336), the DTS:X sample without its WAV 347-348
  and 347-353 (343-349 and 343-346).
  Since format 231 the long fits from subband NW_BA (4) up have, in the place of the subband's 17th
  to 52nd values before (NW_NLP, 36), the 2 earlier channels' values of the subbands either side of
  the sample's: the channel before's subband above's and its subband below's, then the channel two
  before's, each at the sample's time and the NW_NAD (4) either side of it, by turns from it
  (nw_nad()), the subsubframe's last at most (0 past it, and all 0 where the channel has no ABITS in
  that subband; a core channel's in the extension pass, the frame's). A delay between two channels
  that isn't a whole number of the bank's 32 samples puts their likeness into the subbands either
  side as well, and from NW_BA up that is worth more than the subband's own far past, under it less.
  As many regressors as before (84): the fits' work the same, the values' gathering a little more.
  On the tuner's 12 pieces without their WAVs, 7826070 bytes to 7812025 (0.179%). Against, on the
  corpus's 31 runs without their WAVs (56458824 bytes by format 230's build): the channels' values
  in every subband from 1 up, 28 of them (3 either side of the sample's time) in the place of the
  25th to the 52nd values, 91540 smaller, but `padded.dtsc` 3888 bigger, `3-1.dtsc` 1445,
  `master_audio_7.1_24bit.dtsc` 1169, `open_bitrate.dtsc` 556, `dtswavsample14.wav` 180 and
  `Master_Audio_7.1.dtsc` 45 (on those six, the 28 beside all 36 values, 112 regressors, 544 smaller
  in all); so from subband 2 up (the 17th to 24th values kept), 106755 smaller, from 4 up, 110282;
  from 4 up, 36 (4 either side) and none of the subband's values, 116683 (taken); so from 3 up,
  114154, from 5 up, 109823; 32 (the channel before's 4 either side, the one before it's 3) and the
  17th to 20th values, 115644; the channel before's 5 either side and the one before it's 3, 115320;
  in subbands 2 and 3 half the values and half the channels' (the 25th to 38th and 14 of theirs),
  109545 against 110282. The long fits from NW_BS (4) up forgetting by 0.9994 or 0.9996 a sample
  (NW_LAM's 0.9991, as the short fits), 2285 and 2359 smaller, but `padded.dtsc` 1290 and 2610
  bigger and `master_audio_7.1_24bit.dtsc` 568 and 1171 (not taken). Without their WAVs, the 31 runs
  56458824 bytes to 56342141 (0.207%: `ES_6.1_16bit.dtsc` 0.878%, `96-24.dtsc` 0.580%,
  `dtswavsample16.wav` 0.286%, `Master_Audio_5.0_96khz.dtsc` 0.131%, Fire 0.074%, `dts_es.dtsc`
  0.013%, `dtswavsample14.wav` 0.008%; `master_audio_7.1_24bit.dtsc` 0.034% bigger, `padded.dtsc`
  0.020%, `3-1.dtsc`, `open_bitrate.dtsc` and `Master_Audio_7.1.dtsc` 23 to 40 bytes; the 19 short
  samples the same); with them the same, 327870. Callgrind: `dts_es.dtsc` without its WAV 13940
  million instructions to 14004 compressing (0.46% more), 13721 to 13795 decompressing (0.53% more).
  By 60 runs paired with format 230's build, compressing `dts_es.dtsc` without its WAV takes 0.6%
  more time (its 90% interval 0.1% less to 1.5% more), decompressing it 0.6% more (0.1% less to 0.9%
  more); the DTS:X sample without its WAV 0.9% more compressing (0.6% less to 2.4% more) and 0.4%
  more decompressing (0.3% less to 1.4% more), FATE's 7-frame XCH sample without its WAV 0.3% less
  compressing (1.2% less to 1.6% more); Fire without its WAV, by 16, 0.4% more (0.1% to 2.6% more).
  By the medians of 15 runs interleaved with it, twice, every sample of the check list over 300 KB/s
  both ways, the least `dts_es.dtsc` without its WAV, 326-327 compressing and 325 decompressing
  (format 230's build 327-353 and 328), the DTS:X sample without its WAV 354-359 and 356-369
  (357-358 and 352-371).
  Since format 232 the short fits from NW_BA (4) up have from a subband's NW_HS0-th (64th) value on,
  in the place of its 5th to 16th last values (the last NW_NH, 12, of NW_NO), 12 of the 2 earlier
  channels' values of the subbands either side of the sample's that format 231's long fits have: the
  channel before's subband above's and its subband below's at the sample's time, then each 1 either
  side of it, the channel two before's at it, then the channel before's 2 either side (code_q()'s
  ngs; of each source the first nw_hn() of nw_nad()'s turns). At the NW_HS0-th value their rows and
  columns of the fit's sums, their weights and the samples' yet to come are zeroed (nw_hstart()): a
  subband's first values, all of a short stream's, by its own lags alone. Under NW_BL, where the
  long fit's first NW_NS regressors are the short fit's, its NW_NLP slots then have the subband's
  own values the short fit lost and format 231's channels' values but the short fit's: its
  regressors as before, in another order, its short part (and the short fit before the subband's
  NW_LS0-th value) by the channels' values too. From NW_BL up, where there's no long fit, the fit
  has them alone. Each source's values are found once a sample (nw_ngv()), not once a value, and the
  short fit's written out; and the rings' last NW_YD (32) values are kept as doubles too (nw_yd),
  twice over and 0 at the NW_YZ (5) to come, push_y() zeroing as it goes: code_q()'s own lags, the
  channels' values about the sample (these, format 231's and format 223's) and the subband below's
  (format 222's) read from it whole, without the ring's wrap, the test or the conversion, and a core
  channel's in the extension pass as a run (nw_cvr()): the same values. On the tuner's 12 pieces
  without their WAVs, 7812025 bytes to 7807369 (0.060%). Against, on the corpus's 31 runs without
  their WAVs (56342141 bytes by format 231's build): from subband 16 up alone, 53859 smaller, from
  12 and 8 up, 57640 and 60659, from 4 up 62264 (taken); from 3, 2 and 1 up (under NW_BA the long
  fit's own 17th to 40th last values, not to the 52nd), 61705, 59648 and 53177; under 16 fewer of
  them, the long fit's regressors the same, 2, 4 (the channel before's at the sample's time, then
  the one before it's), 6 and 8 (the first 6 and 8 of the 12), 53970, 54454, 56582 and 57315
  smaller. From 16 up: 4, 8 and 12 from a subband's first value, 20241, 36592 and 53456 smaller, but
  the 19 short samples 429, 501 and 528 bigger; 16, the subband's 3rd and 4th last values (the quick
  fits' too) gone, 36611 (`master_audio_7.1_24bit.dtsc` 1440 bigger); 12 from the 32nd, 64th
  (taken), 96th, 128th or 240th value on, 53700, 53859, 53805, 53882 and 53621 smaller (the short
  samples 281 bigger, 222 smaller, 128 smaller, the same and the same); 10 and 14 from the 64th,
  44170 and 51698; the channel's own subband below's values at the sample's time and before (format
  222's values of the long fits) in the place of the channel two before's (2), of the channel
  before's 2 either side of the sample's time above (2), above and below (4), or all three (6),
  2438, 6743, 7853 and 7111 bigger than without. Without their WAVs, the 31 runs 56342141 bytes to
  56279877 (0.111%: `dtswavsample16.wav` 0.188%, Fire 0.129%, `ES_6.1_16bit.dtsc` 0.106%,
  `96-24.dtsc` 0.104%, `Master_Audio_5.0_96khz.dtsc` 0.098%, `dtswavsample14.wav` 0.016%, `3-1.dtsc`
  0.008%, `Master_Audio_7.1.dtsc` and `open_bitrate.dtsc` 43 and 36 bytes;
  `master_audio_7.1_24bit.dtsc` 0.031% bigger, `padded.dtsc` 0.010%, `dts_es.dtsc` 2 bytes; the 19
  short samples 680 bytes smaller in all, 16 of them 2 to 192 smaller, `xbr_51_24_48_3840.dtsc` 3
  bigger, the DTS:X sample and `xll_71_24_96_768.dtsc` the same); with them the same, 327870.
  Callgrind: `dts_es.dtsc` without its WAV 14004 million instructions to 13994 compressing (0.07%
  fewer), 13795 to 13778 decompressing (0.12% fewer): as format 231's fill gathered its values,
  14255 compressing (1.8% more), the rings as doubles 60 million fewer, the short fit's written out
  145 million, a core channel's values as runs and each channel's tests once for its two subbands 56
  million. By 60 runs paired with format 231's build, compressing `dts_es.dtsc` without its WAV
  takes 0.3% less time (its 90% interval 1.8% less to 0.4% more), decompressing it 0.5% less (1.3%
  less to 0.2% more); the DTS:X sample without its WAV 0.9% less compressing (4.4% less to 1.8%
  more) and 0.7% less decompressing (1.6% to 0.04% less), FATE's 7-frame XCH sample without its WAV
  0.6% more compressing (2.4% less to 3.7% more); Fire without its WAV, by 16, 0.9% less (5.1% less
  to 0.9% more). By the medians of 15 runs interleaved with it, twice, every sample of the check
  list over 300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 325-329 compressing and
  325-327 decompressing (format 231's build 326-329 and 321-325), the DTS:X sample without its WAV
  347-348 and 341-346 (342-344 and 343-348).
  Since format 233 the fit's logistic's scale has, where format 188's term of the subband below's
  surprise at the sample's place is, a term of its surprises either side of it: nw_hy times the
  spread's square times the mean of z^2 - 1 of the subband below's values either side of the
  sample's place in its 8 (nw_zb1()), nw_hy learned as nw_hz is; and its multipliers a third, nw_la
  by the ABITS (15 the rest), learned as nw_lj is at NW_LAE (0.0005): at ABITS 1 and 2 the values
  lie nearer their centres than the spread says. The z path's multiplier nw_za is by the bucket of
  the root mean square of the subband below's surprises at the sample's place and either side of it,
  those coded this subsubframe (nw_zbs()), not of the one at the place; and its centre, format 162's
  g nwd0, is nwd0 (g (1 + k1) + (1 - g) k2), k1 and k2 the channel's by the ABITS' class (0-2, 3-6,
  7-10, the rest, nw_akc()), from NW_KC0 (-0.4) and 0, each value the z path codes a step NW_KCE
  (0.04) of the log-loss's gradient, tanh(e / 2) times each regressor over the scale s (g nwd0 / s
  and (1 - g) nwd0 / s, e the residual over s), over 1 plus their squares, within -1..1. Seven of
  the fits' constants are retuned on the tuner's 12 pieces: NW_LAM 0.9991 to 0.99947, NW_LAML
  0.99636 to 0.99669, NW_RIDGE 1e-5 to 1.1e-5, NW_WG 0.089 to 0.0685, NW_XLAM 0.97 to 0.9645,
  NWC_LAM2 0.95 to 0.9615 and NWC_RIDGE 0.075 to 0.0444. Format 232's every sample's centre, scale
  and cost, dumped from the tuner's pieces of `dts_es.dtsc`, `dtswavsample16.wav`, `padded.dtsc` and
  Fire without their WAVs, had shown no linear structure left in the residuals over their scales
  (`dts_es.dtsc`'s joint fit on those of the samples about them, in time, in the subband below and
  in the 2 channels before, R^2 0.0008; at lags 17 to 1024 in time their correlations within twice
  noise's), but the scales wanting the subband below's surprises either side and the ABITS, and the
  z path's values nearer 0 than its centre (the residuals' slope on the centre, both over the scale,
  -0.3 to -0.57). The logistic's shape is not what's left: a mixture of two of the same centre at
  two scales prices `dts_es.dtsc`'s values no less than one at the best scale. On the 12 pieces
  without their WAVs (7807369 bytes by format 232's build): nw_hy where format 188's term is 1164
  smaller, everywhere the fit codes 1138; format 188's term by the mean of z^2 at the place and
  either side instead, 1130; both, everywhere, 1005; with nw_hy, nw_la 158 smaller (taken), the
  shrink's move squared a term too 91; the constants alone 636 smaller, with those two 1948; then
  the subband below's 2 either side too in nw_hy's mean (those 1 away counted twice) 32 smaller, the
  sample's subband's own last surprise or the channel before's subbands' either side at it a term
  too, 23 and 47 bigger; nw_za's bucket by the 3 (taken), or a second multiplier by the 2 either
  side, 314 and 180 smaller; then the centre's gains learned from 0 at NW_KCE 0.002, 0.006, 0.015,
  0.04, 0.1 and 0.25, 517, 891, 1268, 1547, 1578 and 1403 smaller, at 0.04 from k1 -0.4, 1681
  (taken); at 0.006 the reverse mixture's z centre by them too, 29 smaller; the fit's centre by two
  such gains too (nwd and nwd0 - nwd), 1836 bigger: 7803426 in all (0.051%). On the corpus's 31 runs
  without their WAVs (56279877 bytes by format 232's build): nw_hy alone 12141 smaller, the
  constants alone 7422 (`master_audio_7.1_24bit.dtsc` 638 bigger, `96-24.dtsc` 277), with nw_la
  20544 smaller; with nw_hy and nw_la, the constants 7596 smaller, all but NW_LAM 46, NW_WG,
  NWC_LAM2 and NWC_RIDGE alone 193 bigger, those with NW_LAM 0.9993 4626 smaller (NW_LAM 0.99947
  alone `master_audio_7.1_24bit.dtsc` 704 bigger, `96-24.dtsc` 455). Without their WAVs, the 31 runs
  56279877 bytes to 56250250 (0.053%: Fire 0.171%, `dts_es.dtsc` 0.137%, `dtswavsample14.wav`
  0.074%, `padded.dtsc` 0.070%, `ES_6.1_16bit.dtsc` 0.051%, `dtswavsample16.wav` 0.048%,
  `Master_Audio_5.0_96khz.dtsc` 0.031%, `Master_Audio_7.1.dtsc` 0.019%, `3-1.dtsc` 0.009%,
  `open_bitrate.dtsc` 0.008%; `master_audio_7.1_24bit.dtsc` 0.045% bigger, `96-24.dtsc` 0.021%; the
  19 short samples 30 bytes bigger in all, 14 of them 1 to 11 bigger, the DTS:X sample 22 smaller, 3
  others 1 to 4); with them 327870 to 327848, the DTS:X sample's split run 22 smaller. Callgrind:
  `dts_es.dtsc` without its WAV 13994 million instructions compressing, as format 232's (the new
  terms' 4.9 million more, the constants' as many fewer), 13778 to 13784 decompressing (0.05% more).
  By 60 runs paired with format 232's build, compressing `dts_es.dtsc` without its WAV takes 0.15%
  more time (its 90% interval 0.6% less to 1.1% more), decompressing it 0.3% more (0.1% less to 1.0%
  more); the DTS:X sample without its WAV 0.4% less compressing (0.9% less to 0.3% more) and 0.3%
  less decompressing (1.2% less to 0.5% more), FATE's 7-frame XCH sample without its WAV 0.4% more
  compressing (0.7% less to 1.1% more); Fire without its WAV, by 16, 1.7% more (0.3% less to 4.1%
  more). By the medians of 15 runs interleaved with it, twice, every sample of the check list over
  300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 311-319 compressing and 309-320
  decompressing (format 232's build 310-322 and 314-318: the host slower than at format 232's
  timing), the DTS:X sample without its WAV 341-347 and 340 (340-341 and 335-337).
  Since format 234 every gradient the fit's learned scales and weights take their steps by (the
  blend's weight, the logistic's scales, the variances' weights) is that of -log of the logistic's
  mass over the value's bin, |r| - 1/2 to |r| + 1/2, not of its density at |r| (nw_dgs(); past
  NW_DGT, 8, scales from the bin's near end the density's, as before): at the low ABITS a bin is as
  wide as the scale. The z path's mixture of the fit's logistic into the values it codes (format
  226's, the fit's weight 1 / (1 + 2^dq) by the price difference dq) has dq plus a learned bias,
  nw_qb, the channel's by the ABITS' class (0-2, 3-6, 7-10, the rest) and the subband below's
  surprise's bucket (nw_zbs()'s, 0-8), from 0, each value the z path codes there a step NW_QBE
  (0.01) against (pf - pz) w (1 - w) / (w pf + (1 - w) pz), pf and pz the two logistics' masses at
  the value and w the weight before its limits, within -8..8. The ADPCM predictors' entries are
  ranked by their distances not from the LPC of the subband's last 64 decoded values but from it
  moved toward the code book's coefficients of the channel's last predictor, the channel before's
  and the channel two before's at the subband, where there are those, 10, 22 and 10 64ths of the way
  (PV_BF, PV_B1, PV_B2): the encoders' LPC is of the subframe's own values, which those predictors
  say more of than the last 64 do. NW_HZ, NW_KC0 and NW_BF are retuned (0.001 to 0.000769, -0.4 to
  -0.52, 6 to 6.6). The context mixing models take the outside prediction in two more inputs: in
  smn, abn, scn and vpn (the families without the WAV), where code() has no hint, the mixers' input
  of the hint's counter is the prediction's stretch times its magnitude, 2^-11, its weights from 0
  (famcfg.inc's x23q); in those and abd and vqr the final mixer has a fifth input, the stretch, its
  weight from 0 (f5q; TC_FIN 5). And in every family the final mixer's row is by the node and an
  index of its own, x, not by the node and the hint's state: each .idx has a line for each variable
  its family's other indices use, in the classes ftune chose on the families' dumps (smn's by the
  ABITS, a new variable zp, the path that codes the sample, the budget's state, the subband, whether
  it predicts, the code, the length of the audio's index, the extension pass and the channel's place
  in it), smn's hashed to 2^8 rows; a family's rows are made where first selected, as the counters'
  are, and fetched with the others'. On the 12 pieces without their WAVs (7803426 bytes by format
  233's build): the gradients the mass's 283 smaller (the z path's learned scales and centre gains
  by it too, 235; those alone, 22 bigger; those again after the rest below, 52 bigger); the bias 144
  smaller (by the channel and the ABITS alone, 127; no mixture at ABITS 1, or at 1 and 2, 188 and
  289 bigger; its weight capped at 0.35 there, 49 smaller); the predictors' blend 734 smaller (13,
  26 and 13 64ths, 641; 6, 16 and 6, 702); then the tuner, 21 constants tried, those three, 130
  smaller: the four 7802117 (1309 smaller). On those: in smn's mixers' spare input the stretch times
  its magnitude 166 smaller (its positive and its negative values alone, 95 and 91; its cube, 81;
  its magnitude, 136 bigger), in every family's, 187, but the 36 WAV runs 27 bytes bigger than by
  the four (327839); x23q and f5q in smn, abn, scn and vpn, smn's final mixer by the ABITS and the
  path and its s and f indices by five classes of the ABITS, 2810 smaller, f5q in abd and vqr too
  the WAV runs 418 smaller (in every family with three mixers 2822 and 390, with x23q everywhere
  2820 and 337); x408's retune of smn's patterns on format 233's dumps 1608 smaller still, but
  compressing `dts_es.dtsc` without its WAV took some 10% longer: not taken. Then x in every family,
  ftune's lines: smn's, tuned with 2^16 rows, 2487 bytes smaller on its dumps than its default's
  (the ABITS and the path), hashed to 2^12, 2^10 and 2^8 rows 2334, 1863 and 732, tuned with 2^8
  2439 (2^16 rows took `dts_es.dtsc` without its WAV 5% longer than 2^8); abd's dumps 6.6% smaller,
  sdd's 13.7%; on the 12 pieces 4920 smaller, the WAV runs 9151 (2.8%, 327421 to 318270). Without
  smn's s and f indices' ABITS classes, 610 bigger but `dts_es.dtsc` some 2% faster (taken): 7794997
  in all (0.108%). Without their WAVs, the corpus's 31 runs 56250250 bytes to 56168449 (0.145%:
  `96-24.dtsc` 0.315%, `padded.dtsc` 0.239%, Fire 0.162%, `dtswavsample16.wav` 0.135%,
  `ES_6.1_16bit.dtsc` 0.124%, `master_audio_7.1_24bit.dtsc` 0.121%, `open_bitrate.dtsc` 0.112%,
  `dtswavsample14.wav` 0.095%, `Master_Audio_5.0_96khz.dtsc` 0.091%, `dts_es.dtsc` 0.090%,
  `Master_Audio_7.1.dtsc` 0.050%, `3-1.dtsc` 0.048%; the 19 short samples 13 bytes smaller in all,
  10 of them 1 to 12 smaller, 9 3 to 6 bigger; with every x at its default, before ftune's lines,
  50358 smaller); with them 327848 to 318268 (2.9%: `padded.dtsc` and `padded.dts` 2727 each,
  `dtswavsample16.wav` 2497, `ES_6.1_16bit.dtsc`'s 16-bit run 400, `dtswavsample14.wav` 376,
  `open_bitrate.dtsc`'s 16-bit run 332, Fire 237, `96-24.dtsc` 158; 6 runs 2 to 18 bigger). Without
  changing the output its time is held to format 233's: the final mixer's rows made where first
  selected and fetched with the others', the compressor's page faults on the DTS:X sample with its
  WAV 2755 to 2206 (format 233's 2085), on the 96 kHz X96 sample with its 4287 to 3266 (3076); the
  long fits' flush by pointers to the samples' rows and nw_ro() in unsigned arithmetic, 312 million
  instructions fewer compressing `dts_es.dtsc` without its WAV; the Cholesky update's rows below a
  block two at a time, sharing the block's loads, 93 million. Callgrind: `dts_es.dtsc` without its
  WAV 13995 to 13757 million instructions compressing (1.7% fewer), 13784 to 13566 decompressing
  (1.6%); by cachegrind its last level cache misses 39.55 million to 39.83 (0.7% more). By 60 runs
  paired with format 233's build, compressing `dts_es.dtsc` without its WAV takes 0.03% less time
  (its 90% interval 1.7% less to 1.0% more), decompressing it 0.1% less (1.1% less to 0.7% more);
  the DTS:X sample without its WAV 1.5% more compressing (1.7% less to 3.4% more) and 0.7% more
  decompressing (1.2% less to 1.2% more), FATE's 7-frame XCH sample without its WAV 2.1% more
  compressing (0.4% less to 3.9% more); Fire without its WAV, by 16, 0.6% more (0.4% less to 1.4%
  more). By the medians of 15 runs interleaved with it, twice, the check list's samples within some
  4% of format 233's build's both ways, every one over 300 KB/s both ways but the DTS:X sample
  without its WAV compressing in the second round, 299 (format 233's build 297): the host slower
  than at format 233's timing, the more so in the second round. The least `dts_es.dtsc` without its
  WAV, 305-320 compressing and 302-318 decompressing (format 233's build 307-320 and 306-321), and
  the DTS:X sample without its WAV, 299-329 and 302-339 (297-331 and 303-335; three times more,
  300-315 and 302-318, format 233's build 307-318 and 303-317; at format 233's timing its build
  341-347 and 340).
  And the same output, sooner as a stream starts, by fewer page faults: a page of the model's that
  is read before it is written faults twice, the zero page mapped at the read, a page of its own at
  the write, so while tc_touch (a stream's first 64 frames) the model writes each place as it first
  reaches it, before it reads it (CM_TOUCH, an or of 0: a page's first touch a write): a family's
  context entry and its new block's ends, the final mixer's row past a page, mixers 1 and 2's rows
  where fetch() doesn't take them, a mantissa node's counter, the no-WAV ABITS' counts and their sum
  (nwa_n, nwa_t), the header fields' last two values, and each unbound channel's rings of decoded
  values, as its subframe starts (nw_touch()); and nw_bud()'s chi-square table (290 KB) is made
  where first asked for, 64 rows at a time, a row an x's 47 values (the DTS:X sample asks for its
  x's under 32 alone), the whole of it once a stream is 64 frames in, with AVX2 a copy of it by m
  for nw_bud4()'s gathers. The minor page faults compressing the DTS:X sample without its WAV 2653
  to 2324 (12% fewer; decompressing 2618 to 2297), FATE's XCH and X96 samples without theirs 3133
  to 2884 and 3137 to 2779, with their WAVs 2324 to 2231, 2526 to 2426 and 3385 to 3263; for 0.1%
  to 0.8% more instructions (callgrind: the DTS:X sample without its WAV 79.5 million to 80.2
  compressing, 77.9 to 78.4 decompressing; `dts_es.dtsc` without its WAV 13757 million to 13784 and
  13566 to 13587, 0.2%). By 60 runs paired with format 234's build, compressing the DTS:X sample
  without its WAV takes 3.7% less time (its 90% interval 5.3% to 2.7% less), decompressing it 2.9%
  less (3.6% to 2.6% less), FATE's X96 sample without its WAV 1.3% less compressing (3.0% to 0.3%
  less), its XCH sample 1.7% less (5.6% less to 3.5% more), the DTS:X sample with its WAV 0.3% less
  (1.0% less to 0.5% more); `dts_es.dtsc` without its WAV 0.2% more compressing (0.2% less to 0.8%
  more), 0.1% less decompressing (0.6% less to 0.4% more). By the medians of 15 runs interleaved
  with it, twice, the DTS:X sample without its WAV 371 KB/s to 382 and 346 to 356 compressing, 371
  to 377 and 344 to 355 decompressing, the rest within the host's noise (faster than at format
  234's timing): every sample of the check list over 300 both ways, the least `dts_es.dtsc` without
  its WAV, 332-343 compressing and 326-338 decompressing (format 234's build 327-333 and 326-344).
  Since format 235, where a decoded WAV's step lies under its LSB (format 151's places, above) and
  two or more indexes decode to the WAV's value, the index goes first by its place among them
  (dpl_code()): whether it lies among them (where it doesn't, it is coded on as before), and where
  it does, its rank there: the first guess 0 and the second 1, where they lie there, then the rest
  from the end nearest 0 (where the value is 0: 0, then the audio's side and the other by turns),
  the rank's length in unary, the two bits below its top one, the rest even (where a bit would take
  it past the last, none). Format 234 coded them as it codes the other indexes, the guess's flags
  and then a miss by its distance from the guess, as if the nearer the guess the likelier; but which
  of them the core took doesn't show in the decode, so what is left to say is the prior's tilt
  across the LSB, toward 0, the steeper the quieter the subband is against the LSB. Each of the
  place's decisions goes by a mix of six counters' two probabilities (cm_cnt2's adaptive one and
  fast one) and a bias: by cx (the subband: 0, 1-4, 5-27 or more; the value's size: 0, 1, under 8 or
  more; and the count of indexes that decode to it, by its length); by cx, how many of the subband's
  last indexes missed (to 3) and which guess is the first (the audio's index, the place's, the soft
  threshold's or the fusion's); by cx and how many of the channel's last indexes missed (0, 1-2, 3-7
  or more); by the ABITS and the subband's RMS over the subframe (in quarter LSBs, by its length);
  by the place in the 8-block and the length of the subband's last rank (or that it lay outside);
  and by the ABITS and the value's size against that RMS. The mixer's row goes by the decision and
  the count (under 4, 16, 128 or more); the counters take 3.1 MB, touched where reached. On the
  corpus's 36 WAV runs (318268 bytes by format 234's build): the rank after the guess's flags, its
  decisions by counts, 314598; in front of them, by counts by cx alone, 311860; by the mix, 308278
  (3.1% smaller). On `padded.dtsc`, `dtswavsample14.wav` and `dtswavsample16.wav` with their WAVs
  (123655 bytes by format 234's build): the decisions by counts by cx and the guess, 118995; a mix
  of the first three counters, 117976 (the mixer's rate, its limit and its first weights each within
  20 bytes of it either way); with the ABITS and the RMS, 117595; the six, 117153 (with the last
  three by cx too, 117290; the second and third by fewer of cx's classes, 58 and 138 bigger); and
  with the decision whether the index lies among them coded once, not twice as in those trials,
  117134 bytes. By the field costs (`-DDTSD_FSTAT`'s), the place's decisions are 27950 bytes of
  `padded.dtsc`'s 77528 (its ABITS 18207, its other indexes 14339), 7312 of `dtswavsample14.wav`'s
  22228 and 3046 of `dtswavsample16.wav`'s 17247. And the families without the WAV but smn (scn,
  sdn, abn and vpn) are retuned by ftune on format 234's dumps of the 12 pieces, their output there
  537334 bytes to 536848. The corpus's 36 WAV runs 318268 bytes to 308275 (3.14%: `padded.dtsc` and
  `padded.dts` 3439 each, 4.2%; `dtswavsample14.wav` 2280, 9.3%; `dtswavsample16.wav` 802, 4.4%;
  Fire 28; 4 more 1 to 6 smaller, 3 2 to 5 bigger, the other 24 the same), the 31 without 56168449
  to 56166388 (0.004%, every one smaller: `dtswavsample16.wav` 749 bytes, Fire 340,
  `dtswavsample14.wav` 260, `padded.dtsc` 248, `ES_6.1_16bit.dtsc` 147). Callgrind: compressing
  `dts_es.dtsc` with its WAV 6981 million instructions to 6994 (0.19% more), the DTS:X sample with
  its WAV 75.9 million to 76.0, FATE's XCH and X96 samples with theirs 167.8 to 168.1 and 361.8 to
  362.2; without their WAVs `dts_es.dtsc` 13784 million to 13788 compressing and 13587 to 13591
  decompressing (0.03%), the DTS:X sample 80.16 million to 80.19. The minor page faults compressing
  the DTS:X sample without its WAV 2325 to 2389 (the retuned families' rows), FATE's XCH sample with
  its WAV 2426 to 2512 (the place's counters). By 60 runs paired with format 234's build,
  compressing `dts_es.dtsc` with its WAV takes 0.4% less time (its 90% interval 0.6% to 0.2% less),
  decompressing it 0.25% less (0.4% to 0.1% less), the DTS:X sample with its WAV 0.6% less (0.9% to
  0.0% less), FATE's X96 sample with its 0.2% more (0.1% less to 0.6% more); without their WAVs,
  `dts_es.dtsc` 0.1% more compressing (0.1% less to 0.3% more), 0.3% less decompressing (1.5% less
  to 0.4% more), the DTS:X sample the same compressing (1.3% less to 2.1% more): those two after the
  host was restarted, on a slower one. By the medians of 15 runs interleaved with it, twice, every
  sample of the check list over 300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 349-350
  compressing and 349 decompressing (format 234's build 330-351 and 339-349), and the DTS:X sample
  without its WAV, 355-372 and 360-376 (359-366 and 362-381). On the slower host, by the medians of
  15 runs interleaved, `dts_es.dtsc` without its WAV 305 KB/s both ways (format 234's build 308 and
  303), the DTS:X sample without its WAV 315 and 313 (320 and 316).
  And the same output, sooner without the WAV, where a wall-clock profile (a timer's samples of the
  instruction waiting to retire) showed the time going: the logistic tail's table (nw_tail()) holds
  each 64th's value and its difference to the next side by side, the same difference as made where
  read, read with it from one line; in the AVX2 build, the cascade's and the blend's sums of a
  sample (nw_tri4(), nw_tri6()) take their entries 4 at a time, each by the same products and sums,
  and their two fits' solves, the faster's and the slower's, run side by side, each in a lane of its
  own (nwc_solve2(), nwb_solve2()): the same operations, a pivot's two divisions in one instruction;
  the NLMS step's sum of the inputs' squares is made as the inputs are, its 32 additions in turn
  under the rest, not at the step; the long fits' sums take each block's rows of R with the next
  block's on their way (R's 29.5 KB out of the cache since the last flush); where smn's rows aren't
  fetched ahead (famcfg.inc's pf), a decision's APM rows and mixers' rows are asked for as it
  starts, before its counters' inputs are made (fetch_late()); the final mixer's 5 inputs (AVX2) as
  4 products in 64-bit lanes and the last, its update so too, its inputs read each by a load of its
  own, as set() has just stored them (one load of the four waits for the stores to leave the
  buffer); and a mixer's output's stretch, which the final mixer and APM 2 take, from one table of
  squash and stretch composed (cm_sqst()), not by the two lookups in turn. Callgrind: compressing
  `dts_es.dtsc` without its WAV 13788 million instructions to 13359 (3.1% fewer), decompressing it
  13591 to 13179 (3.0%); the DTS:X sample without its WAV 80.19 million to 78.83 compressing and
  78.48 to 77.20 decompressing, FATE's XCH and X96 samples without theirs 128.07 to 125.97 and
  216.80 to 212.43 compressing (1.6% and 2.0%); with their WAVs 0.3% to 1.1% fewer (the DTS:X sample
  76.03 to 75.19, FATE's XCH sample 168.07 to 167.61, its X96 sample 362.18 to 360.70); their minor
  page faults within 2 of format 235's build's. By 60 runs paired with format 235's build, on the
  slower host, compressing `dts_es.dtsc` without its WAV takes 6.9% less time (its 90% interval 7.6%
  to 5.0% less), decompressing it 5.6% less (7.1% to 4.8% less), the DTS:X sample without its WAV
  3.0% and 3.9% less compressing (4.5% to 1.8% less, 4.6% to 2.1% less) and 3.1% less decompressing
  (4.9% to 1.4% less); with their WAVs `dts_es.dtsc` 1.1% less compressing (2.5% less to 1.2% more)
  and 0.4% more decompressing (1.3% less to 1.0% more), the DTS:X sample the same (2.1% less to 1.5%
  more), FATE's X96 sample 0.6% less compressing (3.6% less to 0.1% more) and 0.9% less
  decompressing (2.0% less to 0.7% more), its XCH sample 0.4% more compressing (2.6% less to 1.8%
  more). By the medians of 15 runs interleaved with it, three times, `dts_es.dtsc` without its WAV
  293 KB/s to 317, 295 to 320 and 298 to 312 compressing, 296 to 318, 295 to 310 and 288 to 312
  decompressing (format 235's build under 300 on this host), the DTS:X sample without its WAV 314 to
  329, 292 to 298 and 301 to 311 compressing, 322 to 330, 292 to 303 and 300 to 317 decompressing;
  every sample of the check list over 300 both ways in the first and third rounds, and in the
  second, slower for both builds, all but the DTS:X sample without its WAV compressing (298) and
  FATE's XCH sample with its WAV compressing, 275 (format 235's build 302; its three rounds 307, 275
  and 343 against 323, 302 and 334, which the 60 paired runs put at the same time).
  Since format 236, a decoded WAV's LFE, where the scale factor search is the rule taken and the WAV
  is at the core's rate (so that the fifth prediction, FFmpeg's interpolation undone, above, inverts
  the decode's own), is guessed by the fifth alone where the step is 5 times the root of its errors'
  mean square or more (made from the values decoded, each a 16th of the way, an error at most 4
  times the root), not by the choice among the 24 (their best lately, or its class's); the fifth
  errs by the WAV's rounding of the decode, which the step outgrows. Under that, by the bucket of
  the step's ratio to the root (under 1, 1.5, 2, 3, 4 or 5), the guess is the choice's or that moved
  1/4, 1/2 or 3/4 of the way to the fifth's: whichever of the four has been the value most often in
  the bucket lately (their counts halved at 1024), a moved one by more than 2. By the guesses'
  misses on the 16 WAV runs with an LFE, 12789 by the choice: the fifth where the step is 2, 3, 4 or
  6 times the root or more, 12654, 12370, 12255 and 12249 (`dtswavsample14.wav`'s 3010 of its 31248
  values 2697, 2640, 2646 and 2685, the fifth taken for 80%, 73%, 67% and 61% of them); on 9 of them
  (`padded.dtsc` once), the choice's 9289, the fifth's from 5 times the root 8785, from 8 times
  8817; the choice between the two by counts in the ratio's buckets, 8853 to 9094; the two weighed
  by their errors' recent mean squares, 10460 (`dtswavsample16.wav`'s 663 misses 2342); the four in
  the buckets under 5 times, 8427. And the families with the WAV (abd, sdd, hid, smd, jsc, smp and
  hit) retuned by ftune on format 235's dumps of the 35 WAV runs. The corpus's 36 WAV runs 308275
  bytes to 304622 by the retune alone, 304345 with the fifth where sure, 304171 with the buckets
  (1.33%: `padded.dtsc` and `padded.dts` 1411 each, 1.8%; `dtswavsample14.wav` 376, 1.7%;
  `dtswavsample16.wav` 232, 1.3%; `ES_6.1_16bit.dtsc` with its 16-bit WAV 185 and
  `open_bitrate.dtsc` with its 177, 1.2% and 1.1%; Fire 183, 5.1%; `96-24.dtsc` 41,
  `ES_6.1_16bit.dtsc` with its full WAV 39, 2.4%; 14 more 1 to 13 smaller, 7 1 to 7 bigger, the
  other 6 the same), the LFE's field costs (`-DDTSD_FSTAT`'s) with the fifth where sure
  `dtswavsample14.wav`'s 1520 bytes to 1381, `dtswavsample16.wav`'s 429 to 382, `padded.dtsc`'s 1651
  to 1626. Without the WAV jsc codes the joint scale factors, and hit and smp the indexes
  code_index() takes (an LFE's, X96's), as with it: the 31 runs without it 56166388 bytes to
  56164955 (`Master_Audio_5.0_96khz.dtsc` 594 smaller, `master_audio_7.1_24bit.dtsc` 463,
  `padded.dtsc` 378, `96-24.dtsc` 80, `dtswavsample16.wav` 37, `Master_Audio_7.1.dtsc` 34,
  `open_bitrate.dtsc` 5, Fire 1; FATE's X96 samples 13 to 41 bigger, its XBR samples 3 to 15, its
  other short ones within 4 either way; 5 the same). Callgrind: compressing `dts_es.dtsc` without
  its WAV 13359 million instructions to 13358, decompressing it 13179 to 13179, the DTS:X sample
  without its WAV 78.83 million to 78.82 and 77.20 to 77.20; FATE's XCH and X96 samples without
  theirs 125.97 to 126.42 and 212.43 to 213.61 compressing (0.36% and 0.56% more: jsc's, hit's and
  smp's rows), 120.32 to 120.74 and 200.34 to 201.45 decompressing; with their WAVs the DTS:X sample
  75.19 to 75.52 compressing (0.44%) and 60.73 to 61.05 decompressing, FATE's XCH sample 167.61 to
  167.72 and 140.87 to 141.02, its X96 sample 360.70 to 361.35 and 322.39 to 323.02; the minor page
  faults of FATE's X96 sample with its WAV 3303 to 3397 compressing and 3075 to 3170 decompressing,
  the others' 39 more at most. By 60 runs paired with format 235's build, compressing `dts_es.dtsc`
  with its WAV takes the same time (its 90% interval 2.4% less to 2.4% more), decompressing it 1.4%
  less (3.6% less to 1.1% more), the DTS:X sample with its WAV the same (1.2% less to 2.4% more),
  FATE's X96 sample with its 0.9% less compressing (1.9% less to 1.5% more) and 0.4% more
  decompressing (0.5% less to 1.8% more), its XCH sample with its the same compressing (2.2% less to
  1.8% more); without their WAVs, `dts_es.dtsc` 0.3% more compressing (1.0% less to 1.2% more) and
  1.5% less decompressing (3.0% to 0.4% less), the DTS:X sample the same compressing (1.5% less to
  1.4% more). By the medians of 15 runs interleaved with it, three times, every sample of the check
  list over 300 KB/s both ways, the least `dts_es.dtsc` without its WAV, 316, 312 and 305
  compressing and 313, 314 and 307 decompressing (format 235's build 311, 313 and 307, and 313, 308
  and 310), then the DTS:X sample with its WAV compressing, 337, 314 and 326 (337, 317 and 333).
  Since format 237, a decoded WAV's TMODE, where the transient search runs (above), is coded against
  four things more (sdd's sa, sb, sp and sk): how many of the channel's other subbands in the
  subframe the search finds a transient in, above it and below it (none, 1, 2, 3-4, 5-8, 9-16, more;
  the searches made at the subframe's first TMODE); how likely the transient rule (T 1 + b/19,
  above) is to find one in the values the encoder may have had, each the decode's and its
  quantization's error, uniform over the step s of the subband's ABITS at the RMS rule's scale
  factor, so that each subsubframe's energy, and that of the subband's last 8 values where it last
  didn't predict, is near a normal (the decoded values' squares' sum and 8 s^2/12, its variance
  s^2/3 that sum and 8 s^4/180), each rise's chance taken as if the energies were apart (under
  0.001, 0.01, 0.05, 0.15, 0.35, 0.65, 0.85, 0.95, 0.99, more); and where the likeliest TMODE so
  lies (the rule's, none, another). On the dumps of the 35 WAV runs, sdd 13910 bytes to 13384 (by sp
  and sk alone 13439, by sa and sb alone 13882): `dtswavsample14.wav`'s 2729 to 2539, Fire's 1956 to
  1761, `padded.dtsc`'s 3444 to 3370. Its scale factors where the search is unsure (above: the
  posterior's classes outside the VQ subbands and in them) are coded against gq, where the RMS of
  the subband's values, their mean square less the WAV's rounding noise's (its variance a 32nd of
  the LSB's square over 12 a value, half that where two channels' values are meaned), lies against
  the guess's scale factor: outside the VQ subbands in eighth octaves from 1/2 to 2, in them quarter
  octaves from 1/16 to 2^(1/2). Where the decode's values are small, several scale factors' lattices
  fit them, and which the encoder's is goes with how loud they are against each:
  `dtswavsample16.wav`'s unsure VQ scale factors under 1/13.5 of the guess's were the guess 63% of
  the time, from 1/13.5 to 1/6.7 37%, the next one up 42%; outside the VQ subbands
  `dtswavsample14.wav`'s the guess 98% of the time under 1, the next one up 82% from 1 to 1.09, and
  the 16-bit decode of `ES_6.1_16bit.dtsc`'s the guess 96% from 0.84 to 1, the next one up 30% from
  1 to 1.09, the third up 83% from 1.30 to 1.41. scd 31832 bytes to 28527 (the VQ subbands' alone,
  31206): `padded.dtsc`'s 4251 to 3107, `dtswavsample16.wav`'s 6613 to 6253, the 16-bit decodes of
  `ES_6.1_16bit.dtsc` and `open_bitrate.dtsc` 4429 to 4107 and 5790 to 5636, `dtswavsample14.wav`'s
  512 to 385. And the staircases its ABITS are guessed by (above) go by its values' energies less
  that noise, which the encoder's values hadn't, floored at a quarter of it: abd 43013 bytes to
  41720 (`padded.dtsc`'s 16378 to 15731; by half the noise 16282, by twice it 15843; with the floor
  all of it 15867, 1/256 of it 16268), and with abd's staircase lines retuned 41674 (`padded.dtsc`'s
  15725, `open_bitrate.dtsc`'s 16-bit decode's 2889 to 2871, `dtswavsample16.wav`'s 3430 to 3417).
  The RMS rule's scale factors that the ABITS and PMODE go by, on the mean square less the noise
  too, 3 bytes bigger. sdd's, scd's and abd's lines retuned by ftune on those dumps. The corpus's 36
  WAV runs 304171 bytes to 299002 (1.70%: `padded.dtsc` and `padded.dts` 1872 each, 2.5%;
  `dtswavsample16.wav` 374, 2.2%; `ES_6.1_16bit.dtsc` with its 16-bit WAV 320 and
  `open_bitrate.dtsc` with its 170, 2.0% and 1.1%; `dtswavsample14.wav` 313, 1.4%; Fire 214, 6.3%;
  `dts_es.dtsc` with its 16-bit WAV 34 and with its full WAV 11, `96-24.dtsc` 6, the DTS:X sample 1;
  FATE's two 5.1 core samples 5 and 3 bigger, its XXCH sample 5, its XCH sample 3, its two X96
  samples 1 each; the other 19 the same), the 31 without it the same. Callgrind: compressing
  `dts_es.dtsc` without its WAV 13358.5 million instructions to 13360.5, decompressing it 13179.5 to
  13182.5; with their WAVs FATE's XCH sample 167.72 to 168.66 compressing (0.56% more: the other
  subbands' transient searches and the noise's sums) and 141.02 to 141.65 decompressing, its X96
  sample 361.35 to 362.21 and 323.02 to 323.85, the DTS:X sample 75.52 to 75.63 and 61.05 to 61.12;
  without them 0.1% more at most; the minor page faults with their WAVs 93 to 161 more (the DTS:X
  sample's 2288 to 2381 compressing and 2102 to 2198 decompressing, FATE's XCH sample's 2531 to 2692
  and 2351 to 2514, its X96 sample's 3397 to 3553 and 3170 to 3324), without them 15 more at most.
  By 60 runs paired with format 236's build, compressing `dts_es.dtsc` with its WAV takes 2.3% more
  time (its 90% interval 1.1% to 3.7% more), decompressing it 1.9% more (1.1% to 4.0% more), the
  DTS:X sample with its WAV 2.0% more (1.6% to 3.0% more; a sample of 4024 bytes, its time 12
  milliseconds, where the page faults cost more than the instructions), FATE's X96 sample with its
  1.0% more compressing (0.3% to 2.3% more) and 1.4% more decompressing (0.5% to 2.1% more), its XCH
  sample with its 2.3% more compressing (0.8% to 4.5% more); without their WAVs, `dts_es.dtsc` the
  same compressing (1.5% less to 0.9% more) and 1.3% less decompressing (1.7% less to 0.2% more),
  the DTS:X sample the same compressing (1.3% less to 1.4% more), FATE's XCH sample the same
  decompressing (1.0% less to 2.2% more). By the medians of 15 runs interleaved with it, three
  times, every sample of the check list over 300 KB/s both ways but, in one round each, the DTS:X
  sample without its WAV compressing (238; format 236's build's runs there slow too, their 10th
  percentile 172 as this one's 171) and FATE's XCH sample without its WAV decompressing (280; format
  236's build 332), which four rounds more put at 314, 330, 331 and 349 and at 396, 392, 399 and 396
  (format 236's build 311, 324, 340 and 361, and 387, 397, 410 and 397); the least `dts_es.dtsc`
  without its WAV, 312, 310 and 316 compressing and 317, 309 and 311 decompressing (format 236's
  build 317, 305 and 310, and 316, 308 and 316), and the DTS:X sample with its WAV compressing, 305,
  329 and 320 (312, 331 and 327).
  Since format 238, a channel the WAV doesn't bind has its ADPCM predictors' two ranks (the code
  book's 64 blocks, then the block's 64 entries, above) by keys that are each one's distance from
  the point the encoders' LPC is guessed at (format 234's, above) over the mean of the 64 it ranks
  among, plus PV_G (3) times its prediction error over theirs: the error the coefficients (the
  block's codeword's, the entry's) make on the subband's last NW_NY (64) decoded values, the last
  weighed 1 and each before it PV_LAM (0.9) times the one after (pv_corr(): the weighed sums of the
  values' products at lags 0 to 4; pv_err()), as an encoder's search by the error on the subframe's
  own values goes; where those values are all 0, the distances alone. On the 12 pieces without their
  WAVs (7794289 bytes by format 237's build) 3863 smaller (PV_G 2, 4.5 and 6: 3692, 3861 and 3780;
  PV_LAM 0.8, 0.85, 0.93 and 0.96: 3200, 3610, 3868 and 3665). Not taken: the ranks' gain context
  (gn) by each stage's least error, its halvings under the values' energy, 4 smaller (both stages by
  the first's, 5 bigger); PMODE's ug and gq by the two stages' least error in quarters of halvings,
  166 and 137 smaller (both, 156), but compressing `dts_es.dtsc` without its WAV takes 3.9% more
  instructions (13360.5 million to 13889.1, 128 errors at every subband's PMODE, where the keys'
  take 13369.9). Nine of the model's constants are retuned by the tuner (four rounds on the 12
  pieces, 77 constants tried, 7794289 bytes to 7793845): NW_TH 0.9823 to 0.977, NW_BM 0.385 to 0.35,
  NW_LCH 1 to 1.3, NW_LJE 0.0005 to 0.00065, NW_KC0 -0.52 to -0.676, NW_HE 0.008 to 0.0104, NWA_A
  0.3 to 0.39, AM_O 24 to 18.5, AM_C 256 to 432; with the keys, 7789969 (4320 smaller). And a
  decoded WAV's first scale factor of a subband in a subframe, where the search is unsure (pl 2-14,
  above), is coded against bq too: the channel's scale factor at the subband below in this subframe
  less the guess, -3 to 3 (none where that subband has no ABITS and isn't a VQ one), in four of
  scd's indexes (d, f, k and w; ftune's choice of the seven it was tried in): on the dumps of the
  six decoded runs (`padded.dtsc`'s, the 16-bit decodes of `dts_es.dtsc`, `ES_6.1_16bit.dtsc` and
  `open_bitrate.dtsc`, the two WAV samples'; `padded.dtsc`'s twice, as the corpus has it with
  `padded.dts`), scd 25252 bytes to 25022. The corpus's 31 runs without their WAVs 56164955 bytes to
  56134848 (0.054%: `dtswavsample16.wav` 17737, `padded.dtsc` 5815, `master_audio_7.1_24bit.dtsc`
  1574, `ES_6.1_16bit.dtsc` 1048, `open_bitrate.dtsc` 919, `96-24.dtsc` 752, `3-1.dtsc` 689, Fire
  621, `dtswavsample14.wav` 433, `Master_Audio_7.1.dtsc` 306, `dts_es.dtsc` 65; the short samples
  (FATE's and the DTS:X sample) 1 to 19 smaller, but FATE's two 16-bit XLL samples at 192 kHz 5 and
  9 bigger; `Master_Audio_5.0_96khz.dtsc` 4 bigger), its 36 WAV runs 299002 to 298752 (0.084%:
  `open_bitrate.dtsc` with its 16-bit WAV 69, `padded.dtsc` and `padded.dts` 52 each,
  `ES_6.1_16bit.dtsc` with its 16-bit WAV 41, `dts_es.dtsc` with its 14, the DTS:X sample with its
  two WAVs 9; 8 more 1 to 4 smaller, `dts_es.dtsc` with its full WAV 2 bigger and Fire 5; the other
  20 the same). Callgrind: compressing `dts_es.dtsc` without its WAV 13360.5 million instructions to
  13400.5 (0.30% more; the keys' alone, 13369.9), decompressing it 13182.5 to 13221.9; the DTS:X
  sample without its WAV 78.83 to 78.99 compressing and 77.20 to 77.36 decompressing, FATE's XCH
  sample without its 126.44 to 126.45 and 120.76 to 120.76, its X96 sample 213.79 to 213.75 and
  201.64 to 201.58; with their WAVs 0.03% more at most; the minor page faults with their WAVs 42 to
  67 more (FATE's X96 sample's 3530 to 3597 compressing and 3303 to 3369 decompressing), without
  them 17 more at most. By 60 runs paired with format 237's build, compressing `dts_es.dtsc` without
  its WAV takes the same time (its 90% interval 1.1% less to 0.6% more), decompressing it the same
  (0.5% less to 2.0% more), the DTS:X sample without its WAV 1.8% less compressing (3.5% less to
  0.2% more); with their WAVs, compressing `dts_es.dtsc` 1.9% less (2.3% to 0.6% less) and
  decompressing it 0.4% less (0.9% to 0.1% less), the DTS:X sample 3.0% less compressing (4.7% less
  to 0.9% more), FATE's X96 sample the same compressing (2.6% less to 1.9% more) and decompressing
  (0.8% less to 0.3% more), its XCH sample the same compressing (3.2% less to 0.8% more). By the
  medians of 15 runs interleaved with it, three times, every sample of the check list over 300 KB/s
  both ways; the least `dts_es.dtsc` without its WAV, 321, 329 and 336 compressing and 325, 326 and
  327 decompressing (format 237's build 322, 334 and 326, and 321, 328 and 329).
  Since format 239, a channel the WAV doesn't bind has its HF VQ indexes (format 173's mixture,
  above) by one count more: how often each entry has been the index in the stream where the
  subband's scale factor is 0 and where it isn't, by which it is (hv_tq), its weight from 0.35 as
  the stream's: a silent subband's index is the encoder's one entry there. On the 12 pieces without
  their WAVs (7789969 bytes by format 238's build) 392 smaller (`padded.dtsc`'s piece 152,
  `Master_Audio_5.0_96khz.dtsc`'s 147, `Master_Audio_7.1.dtsc`'s 85); the mixture's weights by it
  too, 401; the subband's last one not flagged first where its scale factor's being 0 has changed
  since (the index then by the mixture with it in), 386.
  Its samples' spread (the fit's logistic's scale, format 187's, above) has two terms more where
  format 188's is: nw_hw times the spread's square times m over pi^2 / 3, less 1, m the mean square
  of the channel's surprises (each value's distance from the centre it was coded about, over the
  scale it was coded at) at the sample's place this subsubframe in the subbands under the one below,
  each weighed NW_WD (0.8) times the one above it's, and nw_hw2 times the same of the mean of those
  at the places either side; nw_hw and nw_hw2 learned as nw_hz is, at NW_HWR (0.005) and NW_HWR2
  (0.0025). The z path's scale (format 225's) is times the root of 1 plus nw_zw and nw_zw2 times the
  same two, the root at least 1/2, each from 0 a step NW_ZWR (0.015) or NW_ZWR2 (0.01) of its
  gradient as nw_za's, within 0..2. The four are by the channel and the ABITS' class (nw_akc()): the
  subbands' surprises go together, a loud moment's in every one. The sums are kept by the channel
  and the place, through the last subband coded there and through the one before it (nw_wput()), and
  read as the subband's first sample in the subsubframe finds them (nw_wsnap()): those its 8 go by,
  as they would at each sample. On the 12 pieces (7789577 bytes with the count above) 3404 smaller
  (Fire's piece 1588, `dts_es.dtsc`'s 738, `dtswavsample16.wav`'s 554, `ES_6.1_16bit.dtsc`'s 222).
  On the way: the fit's term of the 3 subbands under the one below, undecayed, 1350 smaller alone,
  the z path's by a table of 9 buckets of m's root alone 659, both 1664; of 2, 5, 7, 11 and 31 under
  it, 1250, 1842, 1900, 2033 and 1912; of all of them weighed 0.7, 0.8 and 0.9 times the one above
  it's, 2151, 2234 and 2214; from the subband below (format 188's at the place too), 2078; the fit's
  rate 0.001 and 0.0025, 2254 and 2294 (0.0015, 2234); the z path's by a weight on m as the fit's
  (taken), at rates 0.0008, 0.002, 0.005, 0.01, 0.02, 0.03 and 0.05, 2344, 2341, 2388, 2440, 2483,
  2479 and 2436 (its table, 2294); at 0.02, the weights 0.7 and 0.9 times, 2274 and 2453; the places
  either side's terms (taken), 2921, at half and twice the rates 2897 and 2868; the four by the
  channel and the ABITS' class (taken), 3264, by the ABITS (15 the rest), 3058; the place's rates
  1.5, 2 and 3 times, 3271, 3278 and 3214, the fit's alone twice and 3 times, 3322 and 3349, the z
  path's alone twice, 3218, the fit's twice and the z path's 0.015, 3395, with the places either
  side's z path's rate 0.01 (taken) or 0.005, 3404; format 187's to 233's terms' weights by the
  ABITS' class too, 198 bigger, by the ABITS 676.
  Its first scale factor's logistic (sfl_q()'s) is wider by the root of 1 plus sfw_w times m over
  pi^2 / 3, less 1, at least 1/2, m the mean square of the channel's first scale factors' surprises
  this subframe in its subbands below (|v - mu| over the scale each was coded at), each weighed
  NW_WD times the one above it's; sfw_w from 0 a step SFW_R (0.003) of the logistic's log-loss
  gradient, within 0..2: a subframe's scale factors move together, an onset's in every subband. 452
  smaller (7786173 to 7785721); at the rates 0.01 and 0.001, 432 and 447; weighed 0.6 and 1, 392 and
  394; with the channel before's whole subframe's a second term, 4 bigger (at 0.01, 41).
  Its first scale factor's fit (sfl_x()'s things, format 221's) has seven more: how the first scale
  factors so far this subframe came out against their fits' values, v - mu: the mean of the
  channel's in its subbands below, the subband below's, the channel before's mean over its subframe
  and its at the subband, the channel two before's at the subband (sfw_ma, sfw_na, sfw_eb); and the
  subband's own the last time it had one and the running mean of its, each a 1 - SFW_BD (0.99) of it
  (sfw_bm, sfw_bn): 0 where there is none. The first five 1981 smaller (the channel's mean over the
  scales, each subband weighed 0.8 times the one above it's, alone 860; with the subband below's
  1217, with the channel before's mean 947, both 1246; undecayed, 987 alone, 1243 with both; then
  not over the scales, 1419; the channel before's at the subband too, 1725 (and the subband two
  below's, 1671); without the channel before's mean, 1704: its at the subband above too, 1629, the
  mean of its at the subbands either side, 1609, the channel two before's at the subband, 1933; with
  the channel before's mean back, 1981); the last two 1238 more (the last alone 780, the running
  mean alone 408; the running mean's weights 0.9, 0.95, 0.97, 0.995 and 0.998: 1153, 1181, 1205,
  1236 and 1234; the surprise before the last too, 79 bigger; the subband above's last one, 2; the
  subband below's running mean, 24). A transient's second scale factor (sf2_x()'s things) by how the
  first came out, v - mu, and whether there is that, and the subband below's first's: 1097 smaller
  (1019 without the subband below's; the channel before's second's too, 3 bigger; the transient's
  place, the subband below's second's, the first's times the place or the channel before's first's,
  10 smaller to 6 bigger; not taken, the second's logistic wider by the first's surprise, at three
  rates 42 to 54 smaller). And its TMODE (sdn's) by how the first came out too, as sa: 1 none, 2-9
  under -2, -1, -1/2, 0, 1/2, 1, 2 and more, in sdn's indexes h, i and x: in Fire's first 20
  subbands a transient's first scale factor is under its fit's value by 2 or more 78% of the time,
  over it by 2 or more 20%, the part before the transient quiet. 790 smaller, with ftune's patterns
  for sa 291 more. Not taken: sfl's constants (SFL_LAM 0.999 and 0.9975, SFL_RIDGE 0.003 and 0.0003,
  SFL_SB 0.42 and 0.49) 18 smaller to 226 bigger; the ABITS' zero flag (format 165's, above) by the
  subband below's this subframe, the channel before's at the subband or the subband above's last, 12
  to 58 bigger.
  The families without the WAV (smn, abn, scn, sdn and vpn: sdn on the dumps of a build with sa, the
  others on the dumps of one with the count above) and seven with it (abd, vqr, sdd, scd, vpd, abt
  and sid, on the dumps of the corpus's 35 two-file WAV runs and the 12 pieces) are retuned by
  ftune, but for smn's indexes e, s, f, j and m and the width of its first APM (qs), left as format
  238's: on the 12 pieces 857 smaller. With those too, 2003, but the tuner's e had 24.9 million
  contexts where format 238's has 4320, hashed into a map of 2^22 rows whose pages a context's first
  row touches, and its APM 123 interpolation points by s where format 238's has 4: `dts_es.dtsc`
  without its WAV took 88 MB where format 238's build takes 49, at 287 KB/s where it runs at 327
  (the DTS:X sample without its WAV, 280 where it runs at 346). e alone back, 116 bytes bigger and
  64 MB; qs alone, 24 and 84 MB; both, 139 bigger and 58 MB (1.62% more instructions than format
  238's build, 7.2% more first level data cache misses and 5.5% more of a 2 MB last level's, as
  cachegrind simulates them; smn's tables wholly format 238's, 1.30%, 5.0% and 1.4%, 1815 bytes
  bigger), but still 4.7% slower than format 238's build decompressing the DTS:X sample without its
  WAV and 4.0% compressing it (the medians of the ratios of 60 runs paired with it), a round of the
  check list's medians 296 KB/s. smn's other indexes back too, each on top of e: s 424 bytes bigger
  (4.2 MB less), f 353 (1.1 MB), j 204, i 97, b 37, l 22, c 17, m 17 and k 10. s, f, j and m on top
  of e and qs (taken), 1007 bytes bigger and 51 MB, as fast as smn's tables wholly format 238's:
  1.6% slower than format 238's build decompressing `dts_es.dtsc` without its WAV and 1.9%
  compressing it, 1.6% and 2.1% the DTS:X sample (30 and 60 runs paired; smn's tables wholly format
  238's, 1.1%, 2.8%, 0.7% and 2.0%); j and m alone on top of e and qs, 219 bytes bigger, 1.5% to
  3.3% slower than with s and f too; s and f alone, 779 bigger, 3.3% slower decompressing
  `dts_es.dtsc` than smn's tables wholly format 238's. In all, 7789969 bytes to 7779461 (10508
  smaller, 0.135%: Fire's piece 0.474%, `dts_es.dtsc`'s 0.367%, `dtswavsample16.wav`'s 0.144%,
  `dtswavsample14.wav`'s 0.140%, `padded.dtsc`'s 0.103%, `ES_6.1_16bit.dtsc`'s 0.079%, the others'
  0.012% to 0.070%).
  The corpus's 31 runs without their WAVs 56134848 bytes to 56053864 (0.144%: `dtswavsample16.wav`
  41880, Fire 11762, `dtswavsample14.wav` 9557, `padded.dtsc` 7935, `ES_6.1_16bit.dtsc` 3833,
  `dts_es.dtsc` 1178, `open_bitrate.dtsc` 971, `96-24.dtsc` 970, `Master_Audio_7.1.dtsc` 916,
  `master_audio_7.1_24bit.dtsc` 890, `Master_Audio_5.0_96khz.dtsc` 741, `3-1.dtsc` 366, the DTS:X
  sample 2; FATE's 18 short samples 7 smaller to 8 bigger, 10 of them bigger; with smn's s, f, j and
  m the tuner's, 56038538, `dtswavsample16.wav` 5842 smaller again, `padded.dtsc` 4477,
  `dtswavsample14.wav` 1455, Fire 1340, `ES_6.1_16bit.dtsc` 1310: the long streams fill the bigger
  contexts), its 36 WAV runs 298752 to 297756 (0.333%: `padded.dtsc` and `padded.dts` with their WAV
  290 and 289, `dtswavsample16.wav` with its 68, `ES_6.1_16bit.dtsc` and `open_bitrate.dtsc` with
  their 16-bit WAVs 63 each, `dts_es.dtsc` with its 49, `dtswavsample14.wav` with its 27; 26 more 1
  to 19 smaller, the DTS:X sample with its full WAV the same, FATE's X96 samples with theirs 1 and 2
  bigger). Callgrind: compressing `dts_es.dtsc` without its WAV 13400.5 million instructions to
  13604.9 (1.53% more), decompressing it 13221.9 to 13425.5 (1.54% more); the DTS:X sample without
  its WAV 78.99 to 80.22 compressing and 77.36 to 78.56 decompressing, FATE's XCH sample without its
  126.45 to 128.68 and 120.76 to 122.96, its X96 sample 213.75 to 216.62 and 201.58 to 204.41; with
  their WAVs 0.04% less to 0.03% more; the minor page faults without their WAVs 39 to 89 more (the
  DTS:X sample's 2391 to 2430 compressing and 2348 to 2387 decompressing, FATE's XCH sample's 2924
  to 3007 and 2866 to 2953, its X96 sample's 2856 to 2945 and 2759 to 2847), with them 53 to 108
  fewer (FATE's X96 sample's 3598 to 3490 compressing and 3369 to 3261 decompressing). By 60 runs
  paired with format 238's build, compressing `dts_es.dtsc` without its WAV takes 2.9% more time
  (its 90% interval 1.8% to 4.3% more), decompressing it the same (1.0% less to 2.1% more), the
  DTS:X sample without its WAV the same compressing (3.0% less to 7.1% more) and decompressing (2.3%
  less to 2.5% more); with their WAVs, compressing `dts_es.dtsc` the same (0.7% less to 2.3% more)
  and decompressing it the same (0.5% less to 0.8% more), the DTS:X sample the same compressing
  (2.3% less to 0.2% more), FATE's X96 sample 1.5% less compressing (2.5% to 0.3% less) and the same
  decompressing (5.5% less to 0.3% more), its XCH sample 1.8% less compressing (3.7% to 0.3% less).
  By the medians of 15 runs interleaved with it, three times, every sample of the check list over
  300 KB/s both ways but, in the first round, the DTS:X sample without its WAV (283 compressing and
  284 decompressing; format 238's build 289 and 279 there, and its DTS:X sample with its WAV 279
  compressing) and `dts_es.dtsc` without its WAV compressing (298; format 238's build 315); four
  rounds more of those two put `dts_es.dtsc` at 305, 306, 307 and 302 compressing and 305, 306, 310
  and 308 decompressing (format 238's build 310, 305, 313 and 312, and 309, 308, 310 and 306) and
  the DTS:X sample at 330, 315, 298 and 317 and 334, 314, 308 and 327 (328, 316, 307 and 321, and
  335, 309, 308 and 327): a host slower than format 238's note's, where format 238's build ran
  `dts_es.dtsc` without its WAV at 321 to 336. The least `dts_es.dtsc` without its WAV in the three
  rounds, 298, 318 and 311 compressing and 305, 322 and 309 decompressing (format 238's build 315,
  318 and 328, and 309, 324 and 315).
  Since format 240, X96's joint scale factors where their source can't say what they are (where it
  decodes to silence, and all of them without the WAV: coded against 13/16 of the subband's running
  mean and 3/16 of the subband below's, below) have a second guess too: that less the source
  channel's scale factor's move from its last in the subband, where it has a last, 5734 4096ths of
  an index a step of the 6-bit table's (2867 of the 7-bit one's, whose steps are half as big): the
  joint scale follows its source's level where the subband's own holds. The one coded against is the
  one whose misses (each guess's distance from the scale factor coded, both sums halved where they
  reach 16384: jds_e) have lately summed to less, the first where they tie. `96-24.dtsc` without its
  WAV 313 bytes smaller (its piece 127), with its WAV 26; FATE's four X96 samples the same. The
  second guess alone in the first's place: `96-24.dtsc` 320 smaller without its WAV and 36 with it,
  but two of FATE's four X96 samples 250 bigger each without their WAVs, 72 and 89 with them.
  Seven of the model's constants without the WAV are retuned by the tuner (two rounds on the 12
  pieces, 84 constants tried): NW_LJL 0.65 to 0.845 (the floor of the place scales nw_lj and nw_ls
  and of the z path's nw_zc), NW_ZE 0.002 to 0.00118 (the z path's scales' rate), NW_ZAL 0.39 to
  0.507 (nw_za's floor), NW_HE 0.0104 to 0.01352 (the rate of nw_hl and nw_hd, the spread's weights
  on the choices' variances), NW_HZ 0.000769 to 0.000455 (nw_hz's rate), NW_WD 0.8 to 0.88 (format
  239's weights of the subbands below's surprises, each NW_WD times the one above it's) and SFL_LAM
  0.9983 to 0.9987 (the first scale factor's fits' forgetting): on the 12 pieces 542 smaller (Fire's
  piece 387, `dtswavsample16.wav`'s 46, `dtswavsample14.wav`'s 35, `padded.dtsc`'s 28;
  `Master_Audio_5.0_96khz.dtsc`'s and `Master_Audio_7.1.dtsc`'s 9 bigger each), the corpus's 31 runs
  without their WAVs 2839 smaller. The tuner's eighth, NW_RIDGE 1.1e-5 to 1.859e-5, not taken: on
  the pieces 58 smaller again, but on the corpus's runs without their WAVs 470 bigger (FATE's 18
  short samples 5 to 58 each, 367 in all, Fire 280; `dtswavsample16.wav` 198 smaller): the pieces
  are their streams' first parts, none of them as short as FATE's samples (at 1.43e-5, 233 bigger).
  Five of the families with the WAV (abd, hid, sdd, scd and abt) take the patterns of ftune's run on
  format 239's dumps (above) as it ended, format 239's being those it had come to part way: replayed
  on those dumps, 105.5, 12.5, 19.4, 194.1 and 56.0 bytes smaller. Not taken: smd's, 14.7 smaller
  there, but `master_audio_7.1_24bit.dtsc` without its WAV 115 bigger (the corpus's WAV runs 7
  smaller, those without 120 bigger); vqr's, vpd's, smp's, hit's and jsc's the same.
  And three cuts make the same output in fewer instructions: the first scale factor's fits' Cholesky
  factorization (sfl_fit()) goes by columns, the AVX2 build's 4 rows of a column at a time, and its
  forward substitution likewise, each sum over j in the order the rows' version takes it; and the
  autocorrelation of a subband's last 64 decoded values, whose LPC the subband's predictor ranks and
  PMODE go by (nw_lpc_r()), sums their products in 64 bits (each value within 2^23), then scales the
  sums: on format 239's build, compressing `dts_es.dtsc` without its WAV 0.79% fewer instructions
  (13604.9 million to 13497.9).
  Against format 239: the 12 pieces without their WAVs 7779461 bytes to 7778785 (676 smaller); the
  corpus's 31 runs without their WAVs 56053864 to 56050706 (3158 smaller: `dtswavsample16.wav` 1186,
  `dtswavsample14.wav` 596, `padded.dtsc` 402, Fire 315, `96-24.dtsc` 244, `ES_6.1_16bit.dtsc` 212,
  `open_bitrate.dtsc` 127, `3-1.dtsc` 71, `master_audio_7.1_24bit.dtsc` 46, `dts_es.dtsc` 14,
  `Master_Audio_7.1.dtsc` 3; `Master_Audio_5.0_96khz.dtsc` 35 bigger, 14 of FATE's 18 short samples
  1 to 3 bigger, the other 4 the same), its 36 WAV runs 297756 to 297344 (0.138%: `padded.dts` and
  `padded.dtsc` with their WAV 124 and 123, `96-24.dtsc` with its 31, `dtswavsample16.wav` with its
  29, `open_bitrate.dtsc` and `ES_6.1_16bit.dtsc` with their 16-bit WAVs 25 and 24; 20 more 1 to 8
  smaller, `3-1.dtsc`, `dts_es.dtsc` and FATE's XLL X96 sample with their full WAVs 1 bigger each, 7
  the same). Callgrind: compressing `dts_es.dtsc` without its WAV 13604.9 million instructions to
  13500.7 (0.77% fewer), decompressing it 13425.5 to 13320.3 (0.78% fewer); the DTS:X sample without
  its WAV 80.22 to 79.75 compressing and 78.56 to 78.09 decompressing, FATE's XCH sample without its
  128.68 to 127.30 and 122.96 to 121.56, its X96 sample 216.62 to 215.03 and 204.41 to 202.79; with
  their WAVs 0.15% fewer to 0.02% more; the minor page faults without their WAVs 3 fewer to 7 more,
  with them 31 to 69 more (FATE's X96 sample's 3490 to 3559 compressing and 3263 to 3330
  decompressing: the five WAV families' new patterns). By 60 runs paired with format 239's build,
  compressing `dts_es.dtsc` without its WAV takes the same time (2.1% less to 0.3% more) and
  decompressing it the same (1.6% less to 0.3% more), the DTS:X sample without its WAV the same
  compressing (1.2% less to 0.2% more) and decompressing (1.4% less to 4.4% more); with their WAVs,
  compressing `dts_es.dtsc` the same (0.7% less to 1.6% more) and decompressing it the same (1.9%
  less to 2.8% more), the DTS:X sample the same compressing (2.1% less to 1.3% more), FATE's X96
  sample 1.4% more compressing (0.1% to 2.1% more) and the same decompressing (3.6% less to 0.9%
  more), its XCH sample the same compressing (0.3% less to 2.2% more). By the medians of 15 runs
  interleaved with it, three times, every sample of the check list over 300 KB/s both ways but, in
  the third round, the DTS:X sample without its WAV compressing (295; format 239's build 230 there,
  the host slow); in two more rounds beside a candidate's build, that sample 328 and 276 compressing
  and 333 and 269 decompressing, the host slow as the second began (the DTS:X and XCH samples 4% to
  19% slower in it than in the first, the candidate's build 281 and 268 there), and by 60 runs
  paired with that build 312 and 323. The least of the rest, `dts_es.dtsc` without its WAV: in the
  three rounds 311, 301 and 306 compressing and 309, 306 and 300 decompressing (format 239's build
  310, 297 and 295, and 306, 298 and 302), in the two more 306 and 307, and 305 and 309.
  Since format 241, an unbound channel's ABITS go by two models of format 177's kind (AmModel, am_m:
  each its own maps, offsets and levels), whose ABITS' centres are fixed (cen; format 240 learned
  them, the mean y at each ABITS, an AM_C-th, 432, at a time, from 5 ABITS + 10): AM_TA, 0.325, and
  AM_TB, 1.25, of the way from about the least-squares centres of most of the corpus's streams (C0:
  38.25 at ABITS 2 up to 55.2 at ABITS 9, then 60 at 10 and 5 a step above) to
  `dtswavsample16.wav`'s (C1: 32.9 up to 54.8, then 60.0 and about 5.1 a step). Fitted by least
  squares (each stream's subbands' offsets, its channels' levels in each subframe and the centres,
  60 at ABITS 10), the other streams' centres at ABITS 2 come to 37.5 (`open_bitrate.dtsc`) to 40.5
  (`ES_6.1_16bit.dtsc`), about 2 to 3.5 a step up to ABITS 9 and 4.5 to 5 above, but
  `dtswavsample16.wav`'s to 5 to 6 less at the lowest ABITS: its encoder allocates by another table.
  The two models' probabilities are mixed by the first's share (am_al, from a half: its posterior
  after each ABITS, AM_MS, 0.002, of it shared back).
  The subbands' offsets are learned as the channel's subframe ends (level()), from each of its
  subbands at ABITS 2 and up, e less the ABITS's centre less the subframe's whole level: an offset's
  first updates a running mean's, then each an AM_O-th (before, each subband's as its ABITS came,
  against the level so far, each an AM_O-th from 0). And y is less a learned sum of residuals this
  subframe, each e - off - L - the centre at the ABITS coded (L the level as the subband's ABITS
  were coded; u.g): of the channel's subbands 1 to 4 below and of the channels 1 to 3 before's at
  the same subband, 0 where there isn't one or it's under ABITS 2, the weights (fw) by normalized
  least mean squares (each a step AM_MU of the miss times its residual over 1 plus the residuals'
  squares' sum). The second model's rates are its own (AM_O2, AM_L2, AM_MU2, AM_VR2 and AM_DR2 for
  AM_O, AM_L, AM_MU, AM_VR and AM_DR), all but the last slower: the streams that go by its table are
  long, and the first's rates are tuned on the pieces, their streams' first parts, and FATE's short
  samples.
  Against format 240, the corpus's 31 runs without their WAVs: the two models at format 240's other
  constants (AM_TA 0.25), their offsets learned at the subframe's end, 70760 bytes smaller (one
  model alone, C1's centres, 58481; the two with AM_TA 0.4 and AM_MS 0.005, the offsets as before,
  68966, and the offsets learned at the subframe's end 1651 more; before the fixed centres, the
  learned ones from a prior of C0's, 432 counts each, 40037 smaller, and with them and the offsets
  learned from the subframe's whole level as it ends, 43260); with the tuner's seven constants
  (below) 818 more; the offsets' running-mean start 716 more; the residual terms (each step 0.003)
  2789 more; the model's constants retuned by the tuner on the 12 pieces and FATE's 18 short
  samples, before the residual terms and with them (12 and 13 tried, four rounds each), 15931 more:
  AM_S 0.06 to 0.0162 (0.021 between), AM_O 18.5 to 150.7 (40.6), AM_VR 29 to 22.3, AM_A 0.02 to
  0.0154, AM_V0 9 to 6.92, AM_L 128 to 75.8 (58.3) and AM_TA 0.25 to 0.325; the second model's own
  rates 3779 more (`dtswavsample16.wav` 3473, `dtswavsample14.wav` 71, `open_bitrate.dtsc` 58,
  `padded.dtsc` 57; `dts_es.dtsc` 4 bigger); and NWB_RIDGE back at format 240's (below) 138 more:
  94931 in all.
  The second model's AM_O2, 1000, and AM_L2, 300, are from the corpus's runs (AM_O2 600, the rest
  the first's, 1081 smaller than the first's rates; with AM_L2 300 and AM_MU2 0.0015, 2131; AM_MU2
  0.0008, 2351; AM_O2 1500 and AM_L2 600, 2385), its AM_MU2, 0.000166, AM_VR2, 82.8, and AM_DR2,
  1.96, the tuner's (one round on the whole of `dtswavsample16.wav` and `dtswavsample14.wav` without
  their WAVs, the streams that go by the second's table: 33099257 bytes to 33097950, 11 of its
  constants tried; AM_DR2 583 of that, AM_VR2 476, AM_MU2 248). The first model's AM_DR at 8 or 4
  instead, or its AM_VR at 30, 193, 588 and 38 bigger; its AM_DR at 24 or 32, 32 and 38 smaller, not
  taken. Tried and dropped (on 7 of the runs without their WAVs: `ES_6.1_16bit.dtsc`,
  `Master_Audio_7.1.dtsc`, `dts_es.dtsc`, `master_audio_7.1_24bit.dtsc`, `padded.dtsc`,
  `dtswavsample14.wav` and Fire): the subband's own residual in the channel's last subframe (with
  those of the subbands 1 and 2 below, 1065 bigger than without it), the channel before's at the
  subbands either side of b (60 bigger), the weights by least squares in NLMS's place (373 bigger;
  forgetting a 10000th, 902), a set of weights for the subbands under AM_GB and one for the rest (10
  bigger); and on the corpus's 31 runs, a share for the subbands under AM_GB and one for the rest
  (11 smaller), a share for each channel (80 bigger).
  Six of the model's constants without the WAV are retuned by the tuner (one round on the 12 pieces
  and FATE's 18 short samples, 84 constants tried, then a second that took none): NW_RIDGE 1.1e-5 to
  1.35e-6 (the long fits' ridge, of their mean diagonal), NW_TH 0.977 to 0.9701 (the fit taken over
  the z path only where its spread is under NW_TH of the values'), NW_ZU 0.36 to 0.277 (the z path's
  scale by where the last part fell), NW_X2LAM 0.995 to 0.9935 (the second quick fit's forgetting),
  NW_LCH 1.3 to 1.69 (the ceiling of the channels' logistic scales, nw_lsc) and HV_B1 12 to 9.23
  (the HF VQ entries' second sharpness about the decoded vector, beta). On format 240's build the
  corpus's 31 runs without their WAVs 960 smaller: FATE's 18 short samples 10 to 181 each, 1277 in
  all, `ES_6.1_16bit.dtsc` 187; `dtswavsample16.wav` 205 bigger, `dtswavsample14.wav` 134, Fire 122,
  `96-24.dtsc` 75. Each of the tuner's seven left at format 240's in turn (all seven, 819 smaller):
  NW_RIDGE 953 bigger, NW_TH 620, NW_X2LAM 162, NW_ZU 128, NW_LCH 81, HV_B1 80; and the seventh,
  NWB_RIDGE (the fits' blend's ridge, 0.075; the tuner's 0.0577), 141 smaller: it stays. The long
  streams would have NW_RIDGE bigger: at 5e-6, 812 smaller (the short samples 528;
  `dtswavsample16.wav` 123 smaller, `96-24.dtsc` 60 bigger), at 3e-6, 498.
  Seven of the families with the WAV (scd, abt, abd, vpd, smd, hid and sdd) take the patterns of
  ftune's two passes over format 240's dumps (the 12 pieces and the corpus's 35 two-file WAV runs):
  replayed on those dumps, 102.3, 23.7, 11.7, 9.9, 3.8, 3.5 and 2.8 bytes smaller (158.6 in all;
  vqr's, smp's, hit's, jsc's and sid's 0.7 or less, not taken); the corpus's 35 two-file WAV runs
  159 smaller.
  Against format 240: the 12 pieces without their WAVs 7778785 bytes to 7768788 (9997 smaller,
  0.129%: `dtswavsample16.wav`'s 2395, `ES_6.1_16bit.dtsc`'s 1375, `padded.dtsc`'s 1018,
  `dts_es.dtsc`'s 897, `master_audio_7.1_24bit.dtsc`'s 884, `dtswavsample14.wav`'s 820,
  `Master_Audio_7.1.dtsc`'s 607, `96-24.dtsc`'s 560, Fire's 486, `Master_Audio_5.0_96khz.dtsc`'s
  465, `3-1.dtsc`'s 290, `open_bitrate.dtsc`'s 200); the corpus's 31 runs without their WAVs
  56050706 to 55955775 (94931 smaller, 0.169%: `dtswavsample16.wav` 51026, 0.181%, `padded.dtsc`
  12672, `ES_6.1_16bit.dtsc` 7710, 0.246%, `dtswavsample14.wav` 7484, `master_audio_7.1_24bit.dtsc`
  2874, Fire 2508, `open_bitrate.dtsc` 2414, `Master_Audio_7.1.dtsc` 1965, `96-24.dtsc` 1687,
  `Master_Audio_5.0_96khz.dtsc` 1494, `3-1.dtsc` 929, `dts_es.dtsc` 897, 0.280%, FATE's 18 short
  samples 10 to 185 each, 0.40% to 3.89%, 1272 in all; the DTS:X sample 1 bigger), its 36 WAV runs
  297344 to 297186 (0.053%: `padded.dtsc` and `padded.dts` with their WAV 70 and 69, `96-24.dtsc`
  with its 17, `ES_6.1_16bit.dtsc` with its 16-bit WAV 15, FATE's X96 XXCH sample with its 5, 15
  more 1 to 3 smaller; `open_bitrate.dtsc` with its 16-bit WAV 26 bigger, `dts_es.dtsc` with its
  16-bit 5, `dtswavsample16.wav` with its 5, `open_bitrate.dtsc` with its full WAV 3, FATE's core_0
  sample 2, 4 more 1 bigger each, 7 the same). Callgrind: compressing `dts_es.dtsc` without its WAV
  13500.7 million instructions to 13544.2 (0.32% more), decompressing it 13320.3 to 13363.3 (0.32%
  more); the DTS:X sample without its WAV 79.75 to 80.12 compressing and 78.09 to 78.45
  decompressing, FATE's XCH sample without its 127.30 to 127.74 and 121.56 to 121.98, its X96 sample
  215.03 to 215.60 and 202.79 to 203.37; with their WAVs 0.01% fewer to 0.13% more; the minor page
  faults without their WAVs 15 to 50 more, with them 7 fewer to 31 more. By 60 runs paired with
  format 240's build, compressing `dts_es.dtsc` without its WAV takes the same time (0.9% less to
  2.9% more) and decompressing it the same (0.9% less to 2.2% more), the DTS:X sample without its
  WAV the same compressing (1.0% less to 0.4% more) and decompressing (4.6% less to 4.1% more); with
  their WAVs, compressing `dts_es.dtsc` the same (1.7% less to 0.6% more) and decompressing it 0.5%
  less (1.1% to 0.1% less), the DTS:X sample the same compressing (1.1% less to 1.8% more), FATE's
  X96 sample the same compressing (0.8% less to 0.2% more) and 0.6% more decompressing (0.3% to 1.3%
  more), its XCH sample the same compressing (1.0% less to 0.6% more). By the medians of 15 runs
  interleaved with it, three times on the host idle, every sample of the check list over 300 KB/s
  both ways: the least, the DTS:X sample without its WAV compressing in the first round, 321 (format
  240's build 333; 384 and 349 in the other two, format 240's 381 and 349), and `dts_es.dtsc`
  without its WAV, 331, 345 and 324 compressing and 337, 341 and 327 decompressing (format 240's
  build 328, 344 and 318, and 316, 344 and 331).
  Since format 242, smn's patterns are chosen by the pages their contexts make as well as by the
  bytes they save. A family's tables take memory only where a run writes them (map_pages()), and a
  page's first touch costs about 0.9 microseconds on the timing host by itself, 1.2 to 1.7 within a
  run (MADV_POPULATE_WRITE, 16 pages at a time, about 0.42 each, but a run's pages are known only as
  it makes them: populated beforehand from a list of the pages the same run touches, the DTS:X
  sample without its WAV takes 2% to 4.5% less time; from what a run could guess, its tables' pages
  dense from their first, about 0.5%, not done): the DTS:X sample without its WAV, 11.5 milliseconds
  compressing, makes about 2450 of them (about 200 as the process starts), some 30% of its time.
  famtune now prints a replay's minor page faults beside its bytes (FT_BOTH; with FT_PAGEW=W, the
  bytes plus W bytes a fault, for ftune.py). Replayed on format 241's dumps of the 12 pieces (by a
  build with the four families' retune below), against 4937501 bytes and 205587 faults in all, each
  of the 333 bits of smn's context lines cleared alone and each of the 20 that set C adds (format
  240's note) set alone: 50 of the clears save bytes or faults and cost neither, as far as the
  replays' noise (12 faults) tells (314.6 bytes and 5196 faults in the trials' sum), and 18 of set
  C's bits save bytes (1974.3, for 9812 more faults; the other two 2.3 and 7.9 bytes bigger). Those
  68 are taken (smn's bits set 502 to 470; replayed together, 1388 bytes smaller and 4139 more
  faults). Then each index's lines all cleared in turn: c's only 45.6 bytes bigger, for 641 fewer
  faults, and t's 9.5, for 333; the other 14 indexes' 246 (l) to 4923 (s) bytes bigger (f's 939, for
  6627 fewer faults). c and t are left with no lines (each then the same for every sample; smn's
  bits set 449).
  On the corpus's 31 runs without their WAVs, the four families' retune 812 bytes smaller than
  format 241, the 68 flips 14570 more and c and t without lines 137 more: 15519 in all. Set C's 20
  bits on the four families' retune instead, 15409 smaller, but slower: by 60 runs paired with
  format 241's build, compressing `dts_es.dtsc` without its WAV 2.3% more time (0.7% to 3.4%),
  decompressing it 2.0% (0.7% to 3.3%), the DTS:X sample without its WAV 2.5% and 3.7% more. The 68
  flips alone take the same time compressing `dts_es.dtsc` (1.5% less to 0.5% more), 1.5% more
  decompressing it (0.5% to 2.5%), and 2.9% and 1.7% more for the DTS:X sample; with c and t without
  lines and the counts below (format 242's first candidate), the DTS:X sample without its WAV still
  2.8% more compressing (0.6% to 4.0%) and the same decompressing (0.9% less to 3.1% more), its page
  faults 2558 and 2522 where format 241's build makes 2476 and 2438: the APMs below take those back.
  With 0.05 byte a fault instead (the 50 clears, the 72 that lose less than 0.05 byte a fault they
  save, 233.3 bytes for 10602 faults, and the 15 of set C's bits that save more than 0.05 byte a
  fault they make), 5635 smaller than format 241 and faster: compressing `dts_es.dtsc` without its
  WAV 2.1% less time, the DTS:X sample 2.2% less, decompressing them 1.1% and 2.7% less.
  The patterns of four of the families without the WAV (abn, scn, sdn and vpn) take ftune's pass
  over format 241's dumps of the 12 pieces: replayed on them, 192.5, 82.9, 34.6 and 1.9 bytes
  smaller (311.9 in all); the corpus's 31 runs without their WAVs 812 smaller.
  And the ABITS maps' counts (cnt and tot, 84 pages of the two maps') are no longer zeroed as a map
  is first used: they start as the run's coroutine's pages do, at 0, a page of them made where the
  stream first reaches it. The same output; the DTS:X sample without its WAV, compressing, 46 fewer
  page faults.
  Two APMs are narrower. An APM's row is a context's buckets, 4 bytes each (the value less the
  identity's, so a row needs no filling), the rows in the order they're first used: a row's first
  use makes a page about every 1024 buckets. smn's APM 2 (qf) had 77 buckets and abn's APM 1 (qs)
  125; replayed on format 241's dumps of the 12 pieces with each family's widths in steps (the
  Number lines' qs and qf), smn's qf at 43 buckets 51.4 bytes smaller and 2546 fewer faults, abn's
  qs at 43 10.8 bytes bigger and 1666 fewer. The other APMs tried the same way (abn's qf, sdn's,
  vpn's and scn's, and hdr's qs) save at most 247 faults (hdr's qs at 17 buckets, 11.7 bytes
  bigger): left as they were. The corpus's 31 runs without their WAVs 163 bytes bigger than the
  first candidate (`dtswavsample16.wav` 142, `padded.dtsc` 76, `dtswavsample14.wav` 37; the others
  92 smaller in all); the DTS:X sample without its WAV the same 3138 bytes, with 2480 page faults
  compressing and 2441 decompressing.
  The long fits under subband 4 (NW_BS) forget at a rate learned as the stream goes, one for them
  all, NW_LAML's (0.99669 a sample) to begin with. From a fit's 32nd refit on (NW_AFW), each of its
  samples' errors by its weights before its last refit and by those before the one before is summed
  beside its own (each weighed as the fit's samples are; an older weights' error 3.08 times the
  fit's own at most, NW_AFC), and as each block ends the three sums go into the stream's, decayed by
  0.996 an update (NW_AFR), the fit's own times the samples between the two older weights' refits:
  the drift r, what a sample more of age costs a fit over its own error, is the older weights' sum
  less the newer's over that. From the stream's 64th update on (NW_AFN) the rate is stepped a fifth
  of the way (NW_AFM) to sqrt(r / (3.55 n)), n the fit's regressors (NW_AFK: the rate whose drift
  costs as much as the noise of the fit's weights, n times the rate's half, so), kept within 0.1 and
  4 times NW_LAML's rate (NW_AFL, NW_AFH). On the tuner's sum (the 12 pieces and FATE's 18 short
  samples without their WAVs), with the constants below, 1478 bytes smaller than at NW_LAML's rate
  (7831102 to 7829624); the 12 longer runs without their WAVs, at the rule's first constants,
  55873164 to 55861984 (11180 smaller, 0.020%). Tried and dropped: the long fits from subband 4 up,
  which forget by NW_LAM's 0.99947, at a rate tied to the learned one (NW_LAM's rate times the
  learned rate's ratio to NW_LAML's, 507 bytes bigger; times its root, 227) or at 1.5 or 0.67 times
  NW_LAM's rate (97 and 59 bigger).
  The long fits' and the third quick fit's sums of h h' take each block's 16 samples in floats
  (nw_flush_f): the samples' h's rounded to floats, each entry's products summed in floats from 0 in
  the samples' order, the sum then added to the entry, a double, and the entry forgotten where the
  flush forgets; the AVX2 build 8 or 4 of a row's entries at a time, each lane one entry's sum in
  the plain build's order, with no fused multiply-adds: the same values both ways. The short fits'
  sums as before, in doubles (with theirs in floats too, 41.2 million more instructions than with
  the others' alone). On the tuner's sum 10 bytes smaller (7829886 to 7829876); compressing
  `dts_es.dtsc` without its WAV 13504.8 million instructions to 12978.5 (3.9% fewer).
  The third quick fit (format 230's: the first quick fit's 12 regressors, the subband below's 8 and
  the 2 earlier channels' 12, forgetting by 0.99 a sample) is in every subband, not under subband 16
  (NW_BL) alone: from subband 16 up solved every 4th block, not every 2nd (NW_X3SU), and the long
  fits' regressors it doesn't read (their lags, the channels' values and the earlier channels'
  errors) not set there. On the tuner's sum 1443 bytes smaller (7829620 to 7828177:
  `ES_6.1_16bit.dtsc`'s piece 734, `dtswavsample16.wav`'s 265, `Master_Audio_5.0_96khz.dtsc`'s 251,
  Fire's 79; `dtswavsample14.wav`'s 17 bigger); compressing `dts_es.dtsc` without its WAV 2.57% more
  instructions (12983.9 million to 13317.6), the DTS:X sample, FATE's XCH and X96 samples without
  their WAVs 0.04%, 0.24% and 0.45% more, the same bytes. On the floats' build before the constants
  below: solved every 2nd block above subband 16 too, 113 bytes more saved for 0.61% more
  instructions; in the subbands under 24 alone, every 2nd block, 1314 bytes smaller where every
  subband's are 1573.
  And four of the model's constants are retuned by the tuner (coordinate descent on its sum, with
  the rule above at its first constants: a round of its 97 constants, 7829886 bytes to 7829700, then
  32 of a second, to 7829624, and stopped): NW_AFK 3 to 3.55, NW_AFC 3 to 3.08, AM_VR 22.3 to 17.2
  (the ABITS model's variances learned each subframe an AM_VR-th) and NW_BM 0.35 to 0.32 (the spread
  from which the channel's blend of the two spreads is learned). Rounded, on the floats' build,
  7829876 bytes to 7829620 (256 smaller).
  Against format 241: the 12 pieces without their WAVs 7768788 bytes to 7764066 (4722 smaller,
  0.061%: `dtswavsample14.wav`'s 1395, `ES_6.1_16bit.dtsc`'s 973, `dtswavsample16.wav`'s 614,
  `padded.dtsc`'s 406, `Master_Audio_5.0_96khz.dtsc`'s 377, Fire's 262, `96-24.dtsc`'s 190,
  `master_audio_7.1_24bit.dtsc`'s 154, `open_bitrate.dtsc`'s 120, `dts_es.dtsc`'s 105, `3-1.dtsc`'s
  66, `Master_Audio_7.1.dtsc`'s 60); the corpus's 31 runs without their WAVs 55955775 to 55917565
  (38210 smaller, 0.068%: `dtswavsample16.wav` 14586, `dtswavsample14.wav` 6875, 0.137%,
  `padded.dtsc` 5710, `ES_6.1_16bit.dtsc` 5636, 0.181%, Fire 2949, `Master_Audio_5.0_96khz.dtsc`
  765, `96-24.dtsc` 549, `open_bitrate.dtsc` 401, `Master_Audio_7.1.dtsc` 267, `3-1.dtsc` 168,
  `master_audio_7.1_24bit.dtsc` 160, `dts_es.dtsc` 105, FATE's 18 short samples 11 smaller to 3
  bigger, 43 smaller in all; the DTS:X sample 4 bigger), its 36 WAV runs 297186 to 297190 (the DTS:X
  sample with its split WAV 4 bigger, the others the same). Callgrind: compressing `dts_es.dtsc`
  without its WAV 13544.2 million instructions to 13317.9 (1.67% fewer), decompressing it 13363.3 to
  13141.7 (1.66% fewer); the DTS:X sample without its WAV 80.12 to 79.30 compressing and 78.45 to
  77.64 decompressing, FATE's XCH sample without its 127.74 to 127.11 and 121.98 to 121.40, its X96
  sample 215.60 to 215.57 and 203.38 to 203.42; with their WAVs 0.05% fewer to 0.03% more; the minor
  page faults without their WAVs 27 fewer to 92 more (the X96 sample 87 and 92 more, the XCH sample
  25 and 27 fewer, the DTS:X sample 8 and 2), with them 12 fewer to 36 more. By 60 runs paired with
  format 241's build, compressing `dts_es.dtsc` without its WAV takes 1.0% less time (0.3% to 2.3%
  less) and decompressing it the same (0.6% less to 1.3% more), the DTS:X sample without its WAV
  1.6% more compressing (1.3% to 2.0% more) and the same decompressing (2.0% less to 2.0% more);
  with their WAVs, compressing `dts_es.dtsc` the same (1.7% less to 2.5% more) and decompressing it
  the same (0.7% less to 0.6% more), the DTS:X sample the same compressing (2.2% less to 0.7% more),
  FATE's X96 sample the same compressing (0.6% less to 1.3% more) and decompressing (0.7% less to
  0.6% more), its XCH sample the same compressing (4.9% less to 3.7% more). By the medians of 15
  runs interleaved with it and with format 243's build, three times on the host idle, every sample
  of the check list over 300 KB/s both ways but, in the second round, the DTS:X sample without its
  WAV decompressing, 293 (format 241's build 329 there and format 243's 331; the slowest tenth of
  the three builds' runs 225, 243 and 243, their best 344 to 351, the host slow a while; by the
  paired runs, the same as format 241's). The least of the rest, `dts_es.dtsc` without its WAV in
  the first and third rounds, 304 decompressing and 308 compressing (format 241's build 305 and
  314), and FATE's XCH sample with its WAV compressing in the second, 310 (format 241's 311);
  `dts_es.dtsc` without its WAV 323, 354 and 308 compressing and 304, 349 and 310 decompressing
  (format 241's build 300, 345 and 314, and 305, 343 and 309). In a round before them beside format
  241's build alone, the least 302, `dts_es.dtsc` without its WAV decompressing (format 241's build
  306).
  Since format 243 the subbands from NW_BL (16) up have long fits too (nw_fu), of 64 regressors
  (NW_NGU) where those under it have 84: the short fit's 24 (NW_NS), the 24 values of the subbands
  either side by the 2 earlier channels (those the long fits under NW_BL hold past the subband's own
  12 older lags, NW_NLP - NW_NH), the 4 earlier channels' errors (NW_NE) and the channels' 12 values
  about the sample (NW_NC), gathered from the long fits' regressors (nwhu): without the subband's
  own older lags and the subband below's values. Their samples are flushed and refitted as the long
  fits' from NW_B4 (8) up are (nw_learn_l()), but whole every 16th block of NW_K (16) samples, not
  every 8th, and they forget at half NW_LAM's rate (NW_LAMU, 0.999735 a sample); their values, by
  all their regressors and by their short fit's weights alone, go into the blend as the long fits'
  under NW_BL do. The third quick fit isn't in their subbands (NW_BL to NW_BU - 1, 31): its value
  not in the blend there, its sums not kept.
  On the test set (the 12 pieces and FATE's 18 short samples without their WAVs, 7828177 bytes by
  format 242's build), the long fits under NW_BL with all 84 regressors further up (NW_BL 20 and 24)
  2563 and 4266 bytes smaller. With 64, to subband 23, 4251 smaller, for 3.21% more instructions
  compressing `dts_es.dtsc` without its WAV, to subband 31, 4994, for 4.75%; without the channels'
  values about the sample (52 regressors) or without the neighbours' (40), 2321 and 2472 bytes fewer
  saved for 0.97% and 1.52% fewer instructions, with the short fit's and the errors alone (28) 579
  bigger than format 242's build. Forgetting at half NW_LAM's rate, 121 bytes smaller than at
  NW_LAM's own (at a quarter of it 72, at 0.707 of it 104, at 1.414 times it 163 bigger, at twice
  461). The third quick fit not beside them 302 bytes bigger, for 1.27% fewer instructions. A gate,
  a fit's samples into its short regressors' rows alone while its errors' mean square was 0.9, 0.97
  or 1 times its short fit's or more, 1511, 1118 and 939 bigger: not taken. To subband 27 (NW_BU 28)
  4737 smaller, to subband 31 4760, for about as many instructions (2.79% more than format 242's
  build).
  Those instructions are bought back from the fits' refits. From NW_BS (4) up, of a long fit's
  refits that aren't whole (its short regressors' weights by the others' as they are, format 226's),
  those on every 4th block alone are made (NW_SRP), the others' sums forgotten as the refit would
  forget them (nw_forget()): under NW_B4 one in three of them, from NW_B4 to 15 two in seven, from
  NW_BL up four in fifteen. The third quick fit, under NW_BL alone now, is solved every 4th block
  (NW_X3S; every 2nd before). And in the long fits of subbands 1 to 15 the samples at ABITS 2 or
  under go into the short regressors' rows alone, lean or not (as a lean stream's at ABITS 1 or
  under have since format 193). Each trade by the bytes it costs a million instructions it saves
  (the test set's, compressing `dts_es.dtsc` without its WAV): those refits every 2nd block from
  NW_BS up 0.5, every 4th 1.3 more, every 8th 7.1 more; the part samples at ABITS 2 in subbands 1 to
  15 2.6 to 3.0 (at 3, 11 more); the upper fits refitted whole every 16th block 3.0; the third quick
  fit every 4th block 3.8; taken. Not taken: the upper fits' samples at ABITS 1 or under into their
  short rows alone 4.1 (at 2, 6.5), the third quick fit off everywhere 4.7, the steps between the
  whole refits under NW_BS (nw_prefit()) every 2nd block alone 8.8.
  Against format 242: the 12 pieces without their WAVs 7764066 bytes to 7760447 (3619 smaller,
  0.047%: `dtswavsample16.wav`'s 1626, `Master_Audio_5.0_96khz.dtsc`'s 1287, `ES_6.1_16bit.dtsc`'s
  792, `96-24.dtsc`'s 136, `dtswavsample14.wav`'s 36, `padded.dtsc`'s 32, `open_bitrate.dtsc`'s 15;
  `master_audio_7.1_24bit.dtsc`'s 129 bigger, Fire's 105, `Master_Audio_7.1.dtsc`'s 51,
  `dts_es.dtsc`'s 19, `3-1.dtsc`'s 1); the corpus's 31 runs without their WAVs 55917565 to 55876350
  (41215 smaller, 0.074%: `dtswavsample16.wav` 29534, 0.105%, `ES_6.1_16bit.dtsc` 7655, 0.246%,
  `Master_Audio_5.0_96khz.dtsc` 2313, 0.262%, `dtswavsample14.wav` 2128, `96-24.dtsc` 348,
  `3-1.dtsc` 23; `master_audio_7.1_24bit.dtsc` 393 bigger, `padded.dtsc` 169, Fire 113,
  `Master_Audio_7.1.dtsc` 72, `open_bitrate.dtsc` 20, `dts_es.dtsc` 19; FATE's 18 short samples and
  the DTS:X sample the same), its 36 WAV runs the same, 297190. Callgrind: compressing `dts_es.dtsc`
  without its WAV 13317.9 million instructions to 13087.6 (1.73% fewer), decompressing it 13141.7 to
  12910.1 (1.76% fewer); the DTS:X sample without its WAV 79.30 to 79.29 compressing and 77.64 to
  77.65 decompressing, FATE's XCH sample without its 127.11 to 126.95 and 121.39 to 121.26, its X96
  sample 215.57 to 214.90 and 203.41 to 202.78; with their WAVs 0.01% more at most; the minor page
  faults without their WAVs 174 fewer to 10 more (the X96 sample 172 and 174 fewer, the XCH sample
  63 and 61 fewer, the DTS:X sample 10 and 7 more), with them 22 fewer to 6 more. By 60 runs paired
  with format 242's build, compressing `dts_es.dtsc` without its WAV takes 0.9% less time (0.3% to
  1.6% less) and decompressing it the same (0.3% less to 1.8% more), the DTS:X sample without its
  WAV the same compressing (0.4% less to 0.6% more) and decompressing (0.3% less to 0.4% more); with
  their WAVs, compressing `dts_es.dtsc` the same (2.1% less to 0.3% more) and decompressing it the
  same (0.6% less to 0.8% more), the DTS:X sample the same compressing (0.1% less to 1.3% more),
  FATE's X96 sample the same compressing (0.3% less to 0.1% more) and decompressing (5.7% less to
  5.4% more), its XCH sample the same compressing (0.3% less to 0.2% more). By the medians of 15
  runs interleaved with it and with format 241's build, three times on the host idle, every sample
  of the check list at 300 KB/s or more both ways: the least `dts_es.dtsc` without its WAV in the
  first and third rounds, 300 decompressing and 308 compressing (format 242's build 304 and 308),
  and FATE's XCH sample with its WAV compressing in the second, 316 (format 242's 310);
  `dts_es.dtsc` without its WAV 314, 358 and 308 compressing and 300, 343 and 312 decompressing
  (format 242's build 323, 354 and 308, and 304, 349 and 310), the DTS:X sample without its WAV 328,
  335 and 342 compressing and 331, 331 and 341 decompressing (format 242's 311, 333 and 347, and
  318, 293 and 342).
  Since format 244, where dpl_code() (format 235's, above) takes up a 24-bit decode's index, the
  decode's samples rounded to the 16-bit lattice, as an encoder fed 16-bit PCM had them, are
  analysed as the core's channel is (r16_get(): through the binding, each WAV channel's analysis by
  its gains, as analyze_bound() makes a decoded WAV's; by channel and subband sample, made where
  first asked for in the subframe), and that analysis less the prediction is requantized
  (code_q_t()): where the decode's errors stay under half the 16-bit LSB, that analysis is the one
  the encoder made, and its index the core's. Clamped into the indexes that decode to the WAV's
  value, that index goes first where it isn't the one dpl_code() ranks first and has been the core's
  more often than that one by 16 (r16_c's counts, by how many indexes decode to the value, 2, 3, 4
  or more, and how far outside them the index lay, 0, 1 or more), nearness 0 and that one the other
  candidate. dpl_code()'s mix takes a seventh counter, by cx and kr: 0 where no such index is made
  (the counter's two inputs then 0, and it not updated), else 1 + 2 times how far outside the
  interval the index lay (0, 1 or more) + whether, clamped, it isn't the one ranked first. And the
  mix goes through two APMs, by the decision and ka and by the decision and cx (DPL_AQ, 24 buckets a
  row, at rate DPL_AR, 6), the probability coded half the mix's and half the APMs' mean.
  On 9 WAV runs, 184581 bytes by format 243's build (`padded.dts` 73779, `dtswavsample14.wav` and
  `dtswavsample16.wav` with their 24-bit decodes 21537 and 16585; the other 6, `96-24.dtsc`,
  `open_bitrate.dtsc`, `ES_6.1_16bit.dtsc` and `dts_es.dtsc` with their 16-bit decodes,
  `Master_Audio_7.1.dtsc` and `3-1.dtsc`, have no such indexes and are the same in every trial): the
  counter by whether the index lay outside the interval and else whether it was the first guess,
  182788 bytes; with the index going first by its counts, 182358; the index clamped, against the one
  ranked first, the counts by the interval's size and the distance, 182132 (without it going first,
  182582); the counter's inputs 0 where no index is made, 182173; the analysis through the binding
  (before, the WAV channel the core's is bound to alone, as it is), 181980; with the APMs, 181802
  (1.51% smaller: `dtswavsample14.wav`'s 19481, 9.5%, `dtswavsample16.wav`'s 16041, 3.3%,
  `padded.dts`'s 73600, 0.24%). Format 244's build without the index going first, 19779 and 16258 on
  those two (8.2% and 2.0% smaller than format 243's). An eighth counter, by the interval's size,
  kr, how many of the analysis window's rounded samples lay over a quarter of the 16-bit LSB from
  the lattice (0, 1 to 3 or more: whether the rounding gave the source back there) and how near a
  decision boundary the requantized value lay (under an eighth of the step, a quarter or more), 22
  bytes bigger without the binding and 48 smaller with it: not taken. The APMs on format 243's
  build: by the decision and ka 103 bytes smaller, by it and cx 93, by it and kd 73, by it and kj
  157 bigger; by ka and cx 183 smaller (of 32 buckets 191, at rate 5 or 7 163 and 178, weighed 3/4
  to the mix's 1/4 170), by ka and kd 150. The scale factors the same analysis's RMS gives by the
  encoder's rule, as a variable in four of scd's indexes (where a 24-bit decode's scale factor is
  unsure): `dtswavsample16.wav` 32 bytes smaller, `dtswavsample14.wav` 11, `padded.dts` 47 bigger;
  not taken. The analysis gives the encoder's samples back where the decode's errors are small, in
  finely quantized subbands, whose scale factors are sure already: of the 24041 scale factors of
  `dtswavsample16.wav`'s that the search misses (13524 of them unsure VQ subbands', quiet and high),
  it gives 8.7%.
  And NW_X2LAM is 0.99155 (0.9935 before; a retune of the 97 constants of the model without the WAV
  on the test set moved no other by more than 30 bytes), and the families without the WAV (smn, abn,
  scn, sdn and vpn) take ftune's patterns from its run over format 243's dumps of the 12 pieces (the
  bytes plus 0.05 byte a fault), as far as it had got. On the test set (the 12 pieces and FATE's 18
  short samples without their WAVs, 7824558 bytes by format 243's build), 7823395 (1163 smaller,
  NW_X2LAM's 34 of them: the 12 pieces 7760447 to 7759210, `dtswavsample16.wav` 395 smaller,
  `ES_6.1_16bit.dtsc` 143, `padded.dtsc` 125, Fire 91, `master_audio_7.1_24bit.dtsc` 78,
  `96-24.dtsc` 77, `Master_Audio_7.1.dtsc` 76, `dtswavsample14.wav` 74, `3-1.dtsc` 73,
  `Master_Audio_5.0_96khz.dtsc` 54, `dts_es.dtsc` 49, `open_bitrate.dtsc` 2; FATE's 18 short samples
  1 to 7 bigger, 74 in all), for 0.48% more instructions compressing `dts_es.dtsc` without its WAV
  (smn's contexts, D9_smn_make(), 41.7 million more, code_index_nw() 24.9 million): about 18 bytes a
  million.
  Not taken, on the test set by format 243's build: the long fits' weights drawn toward their own
  running mean (a ridge toward it of K times the short block's mean diagonal), 759 bytes bigger (K
  0.01 on the long regressors, the mean an EMA of 0.05 a refit) to 5058 (every regressor),
  `Master_Audio_7.1.dtsc` and, at the weakest, `dtswavsample16.wav` alone smaller; the fits' values
  each sample's mean within its bin under the logistic it was coded by, not the bin's centre: as
  their targets 1381 bigger (the targets drawn toward the fits' own predictions stall their learning
  as they start), as their regressors alone 144 smaller, for about 0.5% more instructions. By a dump
  of each sample the fit path codes, the fit's seven choices disagree little (their weighed spread
  half a scale or more on 4% to 16% of the samples, a scale or more on 0.4% to 1.1%): their
  logistics mixed by their weights 0.008% to 0.039% smaller, stacked online (an NLMS by channel and
  ABITS class) 0.037% at most, the scale calibrated by class 0.03% at most. A model warmed on other
  audio first: FATE's short samples 27% to 37% bigger, even in their first frames. The trades by the
  bytes a million instructions: the outside prediction alone in code_index_nw() (its bypass further,
  or some of smn's decisions' bits by it) 5.8 to 17.5 bytes a million saved, dearer than format
  243's taken (3.0 to 3.8); the other way, more of the CM's work or format 243's trades bought back,
  2.0 to 3.8 a million spent, none more than the cheapest trade not taken would cost to pay for it
  (4.1): no swap pays. The cost follows the bits coded, not the samples (callgrind's instructions an
  input byte, compressing the pieces' first 120 KB without their WAVs: `dts_es.dtsc`'s 26085, the
  others' 21913 to 26373 but two quiet starts' 13945 and 16642): the high-rate pieces would leave 7%
  to 16% at most for more work, and format 243's speed trades undone make `dtswavsample16.wav`'s
  piece 553 bytes smaller (0.031%) and Fire's 110: no richer tier by bitrate. And `96-24.dtsc`'s X96
  joint scale factors (60001, 37462 of them by the fallback with the WAV, 20.4 KB; their source's
  ABITS 0 and its scale factor 0 mostly): least-squares mixes of running means, the last, the
  subband below, the power ratio and the levels' difference at most 0.004 bits a scale better than
  the model's, the encoder's noise ratios in silent bands.
  The corpus's 36 WAV runs 297190 bytes to 294188 (3002 smaller, 1.01%: `dtswavsample14.wav` 2056,
  9.5%; `dtswavsample16.wav` 544, 3.3%; `padded.dtsc` and `padded.dts` 179 each, 0.24%; Fire 43,
  1.3%; FATE's XBR XCH and XXCH samples 1 each, its second core sample 1 bigger; the other 28 the
  same), its 31 without 55876350 to 55868657 (7693 smaller, 0.014%: `dtswavsample16.wav` 5875, Fire
  600, `ES_6.1_16bit.dtsc` 460, `96-24.dtsc` 164, `Master_Audio_7.1.dtsc` 141, `padded.dtsc` 113,
  `dtswavsample14.wav` 106, `Master_Audio_5.0_96khz.dtsc` 100, `3-1.dtsc` 97,
  `master_audio_7.1_24bit.dtsc` 52, `dts_es.dtsc` 49, `open_bitrate.dtsc` 10; FATE's 18 short
  samples 1 to 7 bigger, 74 in all; the DTS:X sample the same). Callgrind: compressing `dts_es.dtsc`
  without its WAV 13087.6 million instructions to 13150.1 (0.48% more), decompressing it 12910.1 to
  12974.6 (0.50% more); the DTS:X sample without its WAV 79.30 to 79.75 compressing and 77.65 to
  78.12 decompressing (0.57% and 0.60% more), FATE's XCH sample without its 126.95 to 127.17 and
  121.26 to 121.51, its X96 sample 214.90 to 215.19 and 202.78 to 203.12; with their WAVs 0.05% (the
  X96 sample) to 0.56% more (the XCH sample, 0.49% compressing and 0.56% decompressing); the minor
  page faults without their WAVs 68 fewer to 52 fewer (ftune weighs the pages its patterns touch:
  the DTS:X sample 67 and 68 fewer, the X96 sample 59 and 61, the XCH sample 55 and 52), with them
  17 fewer to 26 more (the XCH sample 26 and 21 more). By 60 runs paired with format 243's build,
  compressing `dts_es.dtsc` without its WAV takes the same time (1.7% less to 0.9% more) and
  decompressing it the same (1.8% less to 1.0% more), the DTS:X sample without its WAV 2.0% less
  compressing (3.8% less to the same) and the same decompressing (3.6% less to 4.2% more); with
  their WAVs, compressing `dts_es.dtsc` the same (0.1% less to 3.1% more) and decompressing it 1.5%
  more (0.2% to 3.1% more), the DTS:X sample the same compressing (4.3% less to 2.8% more), FATE's
  X96 sample the same compressing (3.0% less to 0.4% more) and decompressing (2.1% less to 1.3%
  more), its XCH sample the same compressing (4.3% less to 4.5% more). By the medians of 15 runs
  interleaved with it and with format 242's build, three times on the host idle (an attempt between
  the first and second noisy, format 242's build under 300 in it), every sample of the check list at
  300 KB/s or more both ways: the least FATE's XCH sample with its WAV compressing in the first
  round, 314 (format 243's build 318), `dts_es.dtsc` without its WAV compressing in the second, 318
  (format 243's 320), and the DTS:X sample without its WAV compressing in the third, 311 (format
  243's 307); `dts_es.dtsc` without its WAV 323, 318 and 325 compressing and 326, 321 and 319
  decompressing (format 243's build 328, 320 and 322, and 328, 313 and 315), the DTS:X sample
  without its WAV 319, 323 and 311 compressing and 340, 325 and 312 decompressing (format 243's 325,
  319 and 307, and 338, 320 and 318).
  Since format 245, an ADPCM subband's index from the rounded-16 analysis (format 244's, above) is
  made with the prediction from that analysis's own values of the 4 samples before (r16_get() from
  the fourth sample before j: the 4 before the subframe's too), not the decoder's: the encoder's
  open loop, its residual the audio's value less the prediction from the audio's values.
  `dtswavsample14.wav`'s subband 0 is ADPCM in 91% of its place-coded indexes, and of those the
  index by the decoder's prediction is the core's 57.1% of the time, by the open loop's 68.5%;
  FFmpeg's encoder (`padded.dts`'s) predicts in a closed loop, so the decoder's prediction is kept
  where its index has been the core's more often where the two differ, by 32 (r16_oc). kr
  (dpl_code()'s seventh counter's, DPL_KR 13) takes 10, 8 or 6 more where the index lay inside the
  interval and its value within a 16th, an 8th or a quarter of the step of the rounding boundary.
  The index goes first where it has been the core's more often than the one dpl_code() ranks first
  at all (by 16 before); the second candidate is then, where it goes first or is the same, the index
  across the rounding boundary nearer its value, or where it lay outside the interval the next one
  in, and where it doesn't go first, it. And the rest of the interval is ranked from it outward by
  turns, from the side its second candidate lies on (zc and zs), not from the end nearest 0.
  On `dtswavsample14.wav`, `dtswavsample16.wav`, `padded.dts` and Fire with their 24-bit decodes,
  19481, 16041, 73600 and 3144 bytes by format 244's build: the open loop from the analysis's values
  of the samples before within the subframe (the decoder's before it), 18966, 16044 and 73613 (Fire
  the same); from j -4 and with a nearness class (6 more within a quarter step), 18812, 16024 and
  73610; with the second candidates, 18696, 15972, 73396 and 3143; ranked from the index, 18683,
  15966 and 73324; with the three nearness classes, 18677 and 15967; going first at any lead, format
  245's build, 18656, 15937, 73340 and 3131 (4.2%, 0.65%, 0.35% and 0.41% smaller). Without the open
  loop 19267, 15936, 73304 and 3131; without the nearness classes 18745, 15959, 73339 and 3131;
  without the second candidates 18712, 15956, 73619 and 3131; without the ranking 18666, 15941,
  73413 and 3131; going first by 16, as before, 18677, 15967, 73324 and 3143.
  Not taken: subband 0's analysed value corrected by the last sample's error (`dtswavsample14.wav`'s
  subband 0 lies off the analysis of the 16-bit lattice at 20 to 80 Hz, the error correlated 0.88
  from one sample to the next), with the nearness classes, 19084, 16014, 73600 and 3144; with the
  error's change too, 19268 on the first; the counts split by subband 0 or not, 19170; the open
  loop's index taken where it has been the core's more often than the closed loop's at all, 18829
  (18812 always).
  The corpus's 36 WAV runs 294188 bytes to 292734 (1454 smaller, 0.49%: `dtswavsample14.wav` 825,
  4.2%; `padded.dtsc` and `padded.dts` 260 each, 0.35%; `dtswavsample16.wav` 104, 0.65%; Fire 13,
  0.41%; FATE's XCH sample 5 bigger and its two core samples 1 and 2; the other 28 the same), its 31
  without the same. Callgrind: compressing `dts_es.dtsc` without its WAV 13150.1 million
  instructions to 13150.9 (0.006% more), decompressing it the same; with their WAVs the DTS:X sample
  75.73 to 75.74 compressing and 61.26 to 61.27 decompressing (0.012% and 0.030% more), FATE's XCH
  sample 169.30 to 169.36 and 142.40 to 142.47 (0.037% and 0.045%), its X96 sample 362.39 to 362.41
  and 324.15 to 324.20 (0.006% and 0.014%); without their WAVs 0.018% more at most (the XCH sample
  compressing); the minor page faults 9 fewer to 10 more (the XCH sample with its WAV 10 and 9 more,
  the X96 sample with its 4 and 9 fewer). By 60 runs paired with format 244's build, every sample of
  the check list takes the same time but FATE's X96 sample with its WAV decompressing, 2.5% more
  (0.7% to 3.0% more, its instructions 0.014% more): `dts_es.dtsc` without its WAV 0.1% less
  compressing (2.8% less to 0.5% more) and 0.7% more decompressing (0.6% less to 1.3% more), the
  DTS:X sample without its WAV 0.6% and 1.3% more (1.2% less to 2.7% more, and 1.9% less to 2.7%
  more), with their WAVs `dts_es.dtsc` 1.2% more compressing (3.6% less to 1.8% more) and 0.3% less
  decompressing (1.8% less to 2.2% more), the DTS:X sample 0.1% more compressing (2.3% less to 1.8%
  more), FATE's X96 sample 0.8% less (4.2% less to 0.6% more), its XCH sample 0.7% more (0.6% less
  to 1.5% more). By the medians of 15 runs interleaved with it and with format 243's build, three
  times on the host idle (an attempt between the first and second noisy, format 243's build under
  300 in it), every sample of the check list at 300 KB/s or more both ways: the least the DTS:X
  sample without its WAV decompressing in the first and second rounds, 318 and 303 (format 244's
  build 319 and 307), and the DTS:X sample with its WAV compressing in the third, 300 (format 244's
  301; its least there FATE's XCH sample with its WAV decompressing, 268); `dts_es.dtsc` without its
  WAV 322, 322 and 316 compressing and 319, 315 and 311 decompressing (format 244's build 325, 324
  and 306, and 320, 321 and 309), the DTS:X sample without its WAV 325, 310 and 309 compressing and
  318, 303 and 310 decompressing (format 244's 321, 298 and 306, and 319, 307 and 301).
  Since format 246, the rounded-16 analysis's values (format 244's, above) are taken at a gain
  learned by subband, and an ADPCM subband's prediction from them (format 245's open loop) is
  rounded to whole units of the decoder's: `dtswavsample14.wav`'s encoder analysed its subbands 0
  and 1 about 0.3% quieter than the decode's (a gain about 0.9965, drifting) and rounded its
  prediction so. Of its subband 0's ADPCM indexes the place coder takes up, the core's is the one by
  that prediction 83.9% of the time, by the prediction rounded the other way 52.0%, either 94.9%;
  the encoder's prediction that the core's index implies lies within half a unit of the analysis's
  at the gain for 80.6% of them (the analysis's errors in the values before blur the edges) and
  within a whole unit for 87.2%, where its floor, its ceiling or its value truncated would be the
  core's 67% to 68% of the time. The gain is the least squares' of the subband's non-ADPCM indexes
  on the values in steps (r16_gs, its sums decayed by 0.999 an index and drawn to 1 as by 10000 more
  at 1), taken where the indexes at it have been the core's more often than those at gain 1 by 2
  (r16_gk, the counts decayed by 0.999), else 1. And kr (dpl_code()'s seventh counter's) takes 13
  more where the open loop's prediction made the index and 26 where it lay within a sixth of a unit
  of its rounding boundary (DPL_KR 39): of those subband 0 indexes the core's 71.2% of the time
  within a 20th of it, 88.4% at 0.3 or more.
  On `dtswavsample14.wav`, `dtswavsample16.wav`, `padded.dts` and Fire with their 24-bit decodes,
  18656, 15937, 73340 and 3131 bytes by format 245's build: the gain by a hill climb on the counts
  of the indexes at a step either side of it, with the rounding, 17070, 15929, 73346 and 3131; by
  the least squares, gated, instead 16833, 15934 and 73343; the gate's counts decayed by 0.999
  (0.995) and its lead 2 (1), 16813 and 15933; with kr's classes, format 246's build, 16763, 15935,
  73340 and 3131 (10.1% and 0.01% smaller, the other two the same). The rounding alone 18480, 15929
  and 73345; the gain alone 18374, 15935 and 73338; at the first gate, the least squares not gated
  16823, 15983 and 73336, its lead 0 16841, 15939 and 73339, its sums decayed by 0.998 16846, by
  0.9995 16828 and 15933, drawn to 1 as by 1000 16836, by 100000 16923; the gate's counts decayed by
  0.9995 with a lead of 3 16825 (`padded.dts` 73345), by 0.999 with 4 16843 and 15930; kr's nearness
  within a fifth 16766, a quarter 16774, a third 16794, an eighth 16770, in three classes (a tenth
  and a quarter) 16767.
  Not taken: the analysis's values filtered by their neighbours in time before the gain
  (least-squares fits of 3 or 5 taps, causal, centred or ahead, over the whole file or online: of
  subband 0's indexes the core's 83.6% to 84.8% of the time, the gain alone 85.1%; the neighbours'
  weights about 0.001); the place coder's second candidate by the prediction rounded the other way
  where the open loop's index goes first (of subband 0's, either the core's 98.79% of the time to
  98.92%: 7 bytes); kr by the predictor's size too (the sum of its coefficients' magnitudes: subband
  0's indexes the core's 92.4% of the time under 1, 74.9% over 2), at the first gate 16837, 15936
  and 73339 (16833, 15934 and 73343 without), with the nearness 16810 (16799 without).
  And smn takes ftune's patterns from its run over format 243's dumps as it ended (format 244 took
  them as far as it had got): on the test set 7823395 bytes to 7822209 (1186 smaller: `padded.dtsc`
  371, `dtswavsample16.wav` 158, Fire 142, `dtswavsample14.wav` 128, `ES_6.1_16bit.dtsc` 90,
  `master_audio_7.1_24bit.dtsc` 66, `96-24.dtsc` 51, `dts_es.dtsc` 50, `Master_Audio_5.0_96khz.dtsc`
  43, `open_bitrate.dtsc` 42, `Master_Audio_7.1.dtsc` 21, `3-1.dtsc` 13; FATE's 18 short samples 4
  smaller to 2 bigger, 11 smaller in all), for 82 million more instructions compressing
  `dts_es.dtsc` without its WAV: 14 bytes a million spent, more than the cheapest trade not taken
  would cost (4.1).
  The corpus's 36 WAV runs 292734 bytes to 290840 (1894 smaller, 0.65%: `dtswavsample14.wav` 1893,
  10.1%; `dtswavsample16.wav` 2, 0.01%; `padded.dtsc` 1 bigger; the other 33 the same), its 31
  without 55868657 to 55860852 (7805 smaller, 0.014%: `padded.dtsc` 3165, `dtswavsample16.wav` 2328,
  `dtswavsample14.wav` 1010, `ES_6.1_16bit.dtsc` 466, Fire 345, `96-24.dtsc` 135,
  `open_bitrate.dtsc` 118, `Master_Audio_5.0_96khz.dtsc` 74, `Master_Audio_7.1.dtsc` 69,
  `dts_es.dtsc` 50, `master_audio_7.1_24bit.dtsc` 22, `3-1.dtsc` 12; FATE's short samples 4 smaller
  to 2 bigger, 11 smaller in all; the DTS:X sample the same). Callgrind: compressing `dts_es.dtsc`
  without its WAV 13150.9 million instructions to 13233.0 (0.62% more), decompressing it 12974.6 to
  13058.0 (0.64% more); without their WAVs the DTS:X sample 79.75 to 80.32 compressing and 78.12 to
  78.67 decompressing (0.71% more each), FATE's XCH sample 0.36% more each, its X96 sample 0.29%;
  with their WAVs the DTS:X sample 75.74 to 75.77 and 61.27 to 61.30 (0.035% and 0.041% more),
  FATE's XCH sample 169.36 to 169.43 and 142.47 to 142.57 (0.041% and 0.071%), its X96 sample 362.41
  to 362.49 and 324.20 to 324.29 (0.021% and 0.030%); the minor page faults 58 fewer (the DTS:X
  sample without its WAV compressing) to 41 more (FATE's X96 sample with its WAV decompressing). By
  60 runs paired with format 245's build, every sample of the check list takes the same time but
  `dts_es.dtsc` with its WAV decompressing, 1.2% more (0.1% to 2.0% more), and the DTS:X sample
  without its WAV compressing, 0.9% less (1.6% to 0.2% less): `dts_es.dtsc` without its WAV 0.7%
  less compressing (2.6% less to 0.6% more) and 1.2% more decompressing (0.7% less to 3.5% more),
  the DTS:X sample without its WAV 1.6% less decompressing (3.0% less to 0.7% more), with their WAVs
  `dts_es.dtsc` 0.8% less compressing (2.1% less to 1.0% more), the DTS:X sample 1.1% more
  compressing (1.2% less to 3.0% more), FATE's X96 sample 0.3% less compressing (1.9% less to 0.4%
  more) and 0.1% less decompressing (1.1% less to 1.3% more), its XCH sample 0.6% more compressing
  (1.2% less to 2.9% more). By the medians of 15 runs interleaved with it and with format 244's
  build, three times on the host idle (two attempts between the first and second noisy), every
  sample of the check list at 300 KB/s or more both ways: the least the DTS:X sample with its WAV
  compressing in the first round, 306 (format 245's build 304, the DTS:X sample without its WAV
  compressing), FATE's XCH sample with its WAV compressing in the second, 301 (format 245's 295, the
  DTS:X sample without its WAV compressing), and `dts_es.dtsc` without its WAV decompressing in the
  third, 308 (format 245's 311); `dts_es.dtsc` without its WAV 313, 308 and 316 compressing and 310,
  311 and 308 decompressing (format 245's build 315, 315 and 315, and 315, 308 and 311), the DTS:X
  sample without its WAV 318, 315 and 322 compressing and 318, 328 and 335 decompressing (format
  245's 304, 295 and 311, and 308, 322 and 313).
  Since format 247, where a channel's place coder has taken up the rounded-16 analysis (format
  244's, above), a decoded WAV's TMODE has the transient rule (format 218's, at T(b) = 1 + b/19) run
  on that analysis's values (r16_rule(): the energy before the subframe kept as format 218's is,
  from the analysis's values where the rule ran on them, else the decode's) as its second guess
  where it isn't the search's (else er_guess()'s, as before); and in sdd's pq, in the place of
  er_guess()'s, the three's relation: er_guess()'s where the rule's is the search's, else 5 + the
  rule's where er_guess()'s is the rule's, else 9 + the rule's, 4 more where er_guess()'s isn't the
  search's; and 16 more where in the subband's group (subbands 0-1, 2-3, 4-5, 6-7, 8-11, 12-15,
  16-23 and 24-31) the search's has been the core's more often than the rule's where the two
  differed (r16_wc, the counts halved at 1024). Where the encoder was fed 16-bit PCM the analysis's
  values are those its rule ran on: with its 24-bit decode `dtswavsample14.wav`'s TMODEs are the
  search's 96.7% of the time and the rule's on the analysis 84.8% (in subbands 0-15 96.5% to 99.5%,
  in 16-31 68% to 78%; where the two differ the rule's 97% of the time in subbands 0-1, 51% in
  12-15, 5% at most above), Fire's 95.9% and 82.6%; where the two differ `padded.dts`'s the rule's
  91% of the time in subbands 0-1, 48% in 2-3, 3% at most above.
  And a decoded WAV's LFE where the fifth isn't sure (format 236's buckets) is guessed by the best
  of the 24 predictions but the fifth's four (by lfh, as the choice is), or that moved toward the
  fifth's 1 to 16 16ths of the way, a moved one by any lead: format 236's choice there was the fifth
  more often than not, which moving toward the fifth left where it was. And the hit flag of an LFE
  value (hid's) has lk (in its indexes a, c and x) and lj (in b and l): 1 + the bucket, 8 where the
  fifth is sure, else 0, or the search's code (below) where it ran.
  And where FFmpeg made a 24-bit decode, its interpolation of the LFE (lfe_fir0_float()'s: each of a
  value's 64 samples the sum of 8 values' products with ff_dca_lfe_fir_64's coefficients over 2^23,
  as floats, times 2^31 to the nearest integer, the WAV its top 24 bits) is made again exactly
  (lfx_block()), in the order of the sums that has made the WAV's blocks 8 times in a row, until one
  it doesn't (lfx_track(): FMA3's, each of its four lanes a product with another fused into it;
  SSE's and AVX's; C's; or C's with each product fused; a fused product the hardware's where the
  build has FMA, else made from doubles, lfx_fma(): of 180 million triples, random, cancelling, the
  filter's and ties, none differs), and where a value's step is under 16 times the root of the
  inversion's mean square error (format 236's: where it is coarser the inversion is the index all
  but always) and its own block lies within the WAV (beyond it every block passes: lfx_gate()), its
  candidates (FFmpeg's values: the index times the step, >> 27) are searched (lfx_search()): those
  within 4 of either of two inversions of the WAV (format 236's least squares, and one blind to a
  constant added to its 1024 samples, which a digitally silent WAV's flooring doesn't add:
  `lfefir.inc`, below), within 8 where the nearer inversion's squared errors have lately averaged
  over 2.25 (lfx_er, each a 16th of the way, at most 64), or within 2 of the prediction, whose block
  and the 4 after it, with some continuation of values within as much of their own inversions, are
  the WAV's exactly. Where one passes, its value one index's, the guess is that index (lk 9: of
  `dtswavsample14.wav`'s 31240 values with its 24-bit decode 15016 searched and 12609 so, every one
  the core's; of `dtswavsample16.wav`'s 187360, 6995 and 5050, of `padded.dts`'s 53356, 20046 and
  14413, every one the core's too; of Fire's 20136, 2 and none); where several indexes make it (a
  step under the decode's unit: 2302 values), the one of them nearest the prediction, the second the
  next, the nearness from the half way between (lk 10: 64.9% the first, 32.8% the second); where
  several pass (64), the index nearest the prediction of the one nearest it (lk 11); where none
  passes or the search's checks run out, the guess as before (lk 12: 41). A value's search checks
  4096 blocks at most, and no more than 128 a value banked to 65536 allow: on `padded.dts`, whose
  first and last tenths are quiet (its values there about 100 units, the least squares inversion's
  errors 3.7 and 5.5 RMS, the blind one's 1.6 and 3.0), its checks 1.6 million without the gate, 37%
  of those without the bank, and 17 bytes fewer (`dtswavsample14.wav`'s the same, 1.1 million: 36 a
  value), with it 1.3 million (`dtswavsample14.wav`'s 1.0, 66 a value searched;
  `dtswavsample16.wav`'s 2.0 to 0.24). The gate costs 4 bytes (1 each on `dtswavsample14.wav`,
  `ES_6.1_16bit.dtsc`, `dts_es.dtsc` and `core_51_24_48_768_1.dtsc` with their 24-bit decodes) and
  spares FATE's XCH sample with its WAV its 40 searches (5163 checks, 4145 of them on its last
  value, whose block lies past the WAV's end, where every candidate passes), for 3.1% fewer
  instructions compressing it (lfx_cands() takes the integers of each window alone: past the WAV's
  end the two inversions can lie millions apart). With the search only where the fifth isn't sure,
  FFmpeg's decodes of `dtswavsample14.wav` by its C code and its SSE code are searched as its FMA3
  code's is (15519 bytes to 14819 and 15495 to 14796, the FMA3 code's 15509 to 14810).
  And a decoded WAV's bottom subband's fit (format 39's, above) takes its last 8 analyses as their
  differences from the decoded values there, and ridges each of its terms by the term's own sum of
  squares over 2^23 (and 1), not by the terms' mean one: the decode less the core's value there is
  mostly a fixed linear function of the values about it plus an offset (FFmpeg's 24-bit decodes
  floor their PCM, by half an LSB on the whole, which the bottom subband takes as its DC: its
  analysis less its values about -0.5 LSB on `dtswavsample14.wav`'s and `padded.dts`'s 24-bit
  decodes, the other subbands' 0.00), which the past differences say, but the mean's ridge kept the
  fit from them (their sums of squares 10^-8 to 10^-10 of the others'). By least squares on the same
  terms over the whole of `dtswavsample14.wav`'s 24-bit decode, the fit lies 0.06 LSB RMS from the
  core's values there and settles every index whose step is the LSB or more; with the fit as it was,
  16829 of those 263360 indexes (6.4%) missed, all in its quiet first 60%, nearly all where the
  steps were 1 to 2 LSBs (26% of those). And the place coder's decoded value (format 151's) is the
  fit's value where that is taken (b0fit's or b1fit's), not the analysis with the subband's offset
  (format 152's).
  On `dtswavsample14.wav`, `dtswavsample16.wav`, `padded.dts` and Fire with their 24-bit decodes,
  16763, 15935, 73340 and 3131 bytes by format 246's build: with the rule's TMODE 15654, 15935,
  73340 and 3005; the blend from the best of the others, in 16ths, 15563, 15895 and 73305 (Fire's
  the same up to the fit); the hit flag by the bucket, a moved one by any lead, 15509, 15882 and
  73276; the search, within 4 of the inversions, 14803, 15705 and 73227; the nearness 14798, 15705
  and 73196; the windows of 8 and 2 and the bank 14793, 15704, 73070 and 3005; the bottom subband's
  fit by its past differences, ridged term by term, 7501, 15717, 69465 and 3000; the place coder's
  decoded value the fit's, 7435, 15723, 69436 and 3000; the search gated, format 247's build, 7436,
  15723, 69436 and 3000 (55.6%, 1.3%, 5.3% and 4.2% smaller).
  Not taken: the rule's TMODE in the place of er_guess()'s where it isn't the search's (as the
  second guess, in pq, and its margin in st), 16179, 15936, 73410 and 3068 (its margin in st
  everywhere 16183, 73418 and 3077; only while it had been the core's more often than er_guess()'s
  16244, 73404 and 3093); as the second guess alone 16508 and 3084, and also in st and sp where the
  search's is unsure (gc under 7) 16503 and 3055; pq er_guess()'s plus 4 where the rule's isn't the
  search's 15977 and 3050; pq the second guess 16151 and 3029; er_guess()'s where the rule's is the
  search's, else 5, 6 or 7 as er_guess()'s is the rule's, the search's or neither, 15661 and 3040;
  else 5 + the rule's 15738 and 3019; the relation without a gate 15672 and 3015 (in st and sp too
  where the search's is unsure 15674 and 3010), the gate where any channel's place coder has taken
  up the analysis 15672 and 3016, where the channel's has in the subframe or the one before 16606
  and 3108; the gate without the group's 16, 15669 and 3011; instead of the 16, the rule left out
  where the group's counts don't favour it 15890, 73336 and 3129 (where they don't favour it
  strictly 15893, 73336 and 3131), from subband 16 15887 and 3090; the 16 from subband 8 instead
  15686, 73341 and 3011. The blend from the best of the others in quarters 15581, 15908 and 73305,
  from the choice in 16ths 15641, 15935 and 73342; at the blend's build, a moved one by any lead
  15560, 15889 and 73304, the fifth sure from 7 times the root (a seventh bucket under it) 15568,
  15894 and 73299; the hit flag by the bucket in lk alone, a moved one by more than 2, 15520, 15891
  and 73281 (by any lead 15517, 15883 and 73280); lk and lj by 16 levels of the step's square over
  the fifth's mean square error, sure or not, 15517, 15888 and 73279 (lk alone 15521, 15889 and
  73284). The search only where the fifth isn't sure 14810, 15717 and 73241 (to 3 blocks after
  14826, 15720 and 73247); without the bank, the window about the prediction left out 14798 and
  73106 (with it 14793 and 73087), 3 wide 14793 and 73085, the wide window from an error of 1 14794
  and 73081, from 4 14792 and 73091, 6 wide 14793 and 73092, 12 wide 14793 and 73064 for 6.7 million
  checks on `padded.dts` (8 wide 4.3 million); with the bank 12 wide 14793 and 73070 (1.6 million
  checks either way), 16 wide 14794 and 73070, 24 wide 14795 and 73073, from an error of 1 and 12
  wide 14796 and 73075; the bank 64 a value 14821 and 73084, 32 14968 and 73102, 256 the same for
  2.2 million checks; banked to 8192 14798 and 73077, to a million 14793 and 73073 (2.8 million
  checks); at format 247's build, the search gated where the step is under 5 times the root instead
  (where the fifth is sure) 7443, 15734, 69449 and 3001 (45 bytes more in all), under 64 times the
  same; by the step alone the same, by the block alone 3 bytes fewer (but
  `core_51_24_48_768_1.dtsc`'s 1 more than ungated), for 2.0% and 1.1% fewer instructions
  compressing FATE's XCH sample with its WAV than ungated (both 3.1%). The bottom subband's fit
  ridged by the terms' mean sum of squares over 2^35, 2^40 or 2^50 instead (not 2^23), its last 8
  analyses as they were, 7643 and 70843, 7611 and 71210, 7617 and 71468 (subbands 1 to 3's fit's
  ridge 2^-40 of theirs too 7611 and 71268); at the fit's build, subbands 1 to 3's fit ridged term
  by term too 7501 and 69566, and with their last 8 as differences 7509 and 73081; at format 247's
  build, the bottom subband's last 16 as differences 7436 and 69451; the bottom subband's fit
  forgetting 2^-4 of its sums at each refit (not 2^-5) 7444 and 69458, 2^-6 7435 and 69614; the
  rounded-16 analysis's PCM the 16-bit sample's mean given the decode (its noise Gaussian, its
  deviation 24 or 40 256ths of the 16-bit step, or the window's RMS) the same within 7 bytes;
  rounded only within a quarter of the 16-bit step of it 7853, 69430 and 3115; the analysis by the
  other prototype filter than the stream's 13245, 69429 and 3177.
  The corpus's 36 WAV runs 290840 bytes to 273186 (17654 smaller, 6.07%: `dtswavsample14.wav` 9327,
  55.6%; `padded.dts` and `padded.dtsc` 3904 each, 5.32%; `dtswavsample16.wav` 212, 1.33%;
  `ES_6.1_16bit.dtsc` with its 24-bit decode 173, 10.7%; Fire 131, 4.18%; `ES_6.1_16bit.dtsc` with
  its 16-bit decode 7; `dts_es.dtsc` with its 16-bit decode 3; `xbr_xch_61_24_48_3840.dtsc` 1;
  `dts_es.dtsc` with its 24-bit decode 6 bigger, `core_51_24_48_768_1.dtsc` and
  `xxch_71_24_48_2046.dtsc` 1 each; the other 24 the same), its 31 without the same. Callgrind:
  compressing `dts_es.dtsc` without its WAV 13233.0 million instructions to 13232.3, decompressing
  it 13058.0 to 13058.1; without their WAVs the short samples within 0.021% (FATE's XCH sample
  0.021% fewer compressing); with their WAVs the DTS:X sample 75.77 to 75.85 compressing and 61.30
  to 61.38 decompressing (0.10% and 0.13% more), FATE's XCH sample 169.43 to 170.23 and 142.57 to
  143.37 (0.47% and 0.56%), its X96 sample 362.49 to 362.57 and 324.29 to 324.41 (0.020% and
  0.037%); the minor page faults 7 fewer (FATE's X96 sample without its WAV decompressing) to 19
  more (the DTS:X sample and FATE's XCH sample with their WAVs compressing). By 60 runs paired with
  format 246's build, every sample of the check list takes the same time: `dts_es.dtsc` without its
  WAV 2.4% more compressing (0.1% less to 3.6% more) and 0.8% more decompressing (0.4% less to 2.4%
  more), the DTS:X sample without its WAV 0.4% less compressing (0.7% less to 0.4% more) and 1.3%
  more decompressing (3.0% less to 4.8% more), with their WAVs `dts_es.dtsc` 0.1% less compressing
  (1.3% less to 1.8% more) and 0.7% less decompressing (2.8% less to 0.5% more), the DTS:X sample
  0.3% more compressing (1.6% less to 2.8% more), FATE's X96 sample 1.3% more compressing (1.7% less
  to 3.6% more) and 0.1% more decompressing (3.9% less to 5.9% more), its XCH sample 0.9% more
  compressing (1.5% less to 3.2% more). By the medians of 15 runs interleaved with it and with the
  builds of formats 245, 248, 249, 250 and 251, three times on the host idle (two attempts before
  the first noisy), every sample of the check list at 300 KB/s or more both ways in the first round;
  the second and third on the host the container restarted on, slower with the shortest samples
  (format 245's build there compressing the DTS:X sample with its WAV at 303 and 316 KB/s, 344 in
  the first round, and without it at 313 and 327, 329 in the first), this build compressing the
  DTS:X sample without its WAV at 293 and with it at 298 in the second: the least `dts_es.dtsc`
  without its WAV compressing in the first round, 327 (format 246's build 326, `dts_es.dtsc` without
  its WAV decompressing), the DTS:X sample without its WAV compressing in the second, 293 (format
  246's 296, the DTS:X sample with its WAV compressing), and the DTS:X sample with its WAV
  compressing in the third, 304 (format 246's 305); `dts_es.dtsc` without its WAV 327, 314 and 315
  compressing and 330, 309 and 311 decompressing (format 246's build 335, 312 and 313, and 326, 309
  and 307), the DTS:X sample without its WAV 331, 293 and 316 compressing and 336, 311 and 317
  decompressing (format 246's 329, 307 and 316, and 333, 308 and 312).
  Since format 248, where the transient rule's TMODE (format 247's r16_rule(): on the rounded-16
  analysis's values where the rule ran on them, else on the decode's, with the energy before the
  subframe kept for each) is the search's, a decoded WAV's TMODE has as its second guess the rule's
  the other way at its nearest comparison (rule_alt()), where that isn't the search's too (else the
  second guess as before): of the comparisons the rule made, each subsubframe's energy (+ 1) against
  T times the one's before (+ 1), to the rise it took (all of them where it took none), the one
  whose ratio lies nearest T (the ratio over T, or its inverse, the least), the TMODE were that
  comparison the other way: where it is the rise the rule took, the next rise past T (0 where there
  is none), else a rise there. Where ADPCM is off and the subframe has more than one subsubframe, by
  format 247's build: of `dtswavsample14.wav`'s 289709 such TMODEs with its 24-bit decode the
  search's wasn't the core's 9612 times, the second guess the core's then 9313 times, the rule's the
  other way in its place 9498 (it takes the place 187423 times); Fire's 186128, 7550, 6679 and 7003
  (116318); `padded.dts`'s 941981, 6119, 4808 and 4957 (381011); and in none of 10 buckets of the
  nearest comparison's ratio (their bounds' logarithms doubling from 0.005 to 1.28) is the other
  way's the core's less often than the guess whose place it takes: where the rule all but took a
  rise, or all but didn't, the encoder (its rule on its own values, which the analysis makes again
  within a few LSBs) may have gone the other way.
  And where FFmpeg made a 16-bit decode, an LFE value is searched for as format 247 searches a
  24-bit decode's (lfx_search()), FFmpeg's samples the interpolation's floats times 2^15 rounded to
  the nearest, ties to even, and clipped (lrintf()'s and av_clip_int16()'s), where the value's step
  is 64 units or more (LFX_M16), the windows about the inversions and the prediction 256 times as
  wide (LFX_K16: in the 16-bit LSB's units), the values past the subframe's last on the step's
  lattice too (where a 24-bit decode's take every integer of each window), and a value whose search
  passes none or spends its checks hit-flagged by its bucket, as one not searched (where a 24-bit
  decode's is lk 12): of `ES_6.1_16bit.dtsc`'s 20800 values with its 16-bit decode, 3748 found with
  one index (every one the core's) and 13 with several (11 the core's), 89 more of its values hits
  (18351 before); of `dts_es.dtsc`'s 2000 with its 16-bit decode, 395 with one (394 the core's), 3
  more hits (1981 before).
  On `dtswavsample14.wav`, Fire, `padded.dts` and `dtswavsample16.wav` with their 24-bit decodes,
  7436, 3000, 69436 and 15723 bytes by format 247's build: with the second guess the rule's the
  other way 7411, 2962, 69436 and 15723; on `ES_6.1_16bit.dtsc` and `dts_es.dtsc` with their 16-bit
  decodes, 15232 and 6831: with the search 15199 and 6831.
  Not taken: instead of the swap, the nearest comparison's bucket and the other way's TMODE against
  the search's (its difference, -3 to 3) in sdd's index j, 7441, 2989, 69439 and 15723; with the
  swap, those in its index a 7396, 2970, 69437 and 15723 (the bucket in index w too 7401, 2975,
  69443 and 15724; the buckets in pairs 7396, 2969, 69437 and 15723; in index b instead 7439, 2978,
  69439 and 15723): within a few bytes of the swap alone, for a variable more in the side families.
  On `ES_6.1_16bit.dtsc` with its 16-bit decode, each candidate's continuation checked to the
  subframe's last value alone 1 byte more, and a value searched for in vain at lk 12 2 more; with
  both, the least step searched 16 or 128 units 2 and 3 more than at 64, the windows 64 times as
  wide the same, 1024 times 18 more.
  The corpus's 36 WAV runs 273186 bytes to 273089 (97 smaller: Fire 38, `ES_6.1_16bit.dtsc` with its
  16-bit decode 33, `dtswavsample14.wav` 25, `96-24.dtsc` 1; the other 32 the same), its 31 without
  the same. Callgrind: compressing `dts_es.dtsc` without its WAV 13232.3 million instructions to
  13233.1, decompressing it 13058.1 to 13058.4; without their WAVs the short samples within 0.011%
  (FATE's XCH sample compressing, more); with their WAVs the DTS:X sample 75.85 compressing and
  61.38 decompressing both (0.004% more), FATE's XCH sample 170.23 to 170.37 and 143.37 to 143.49
  (0.079% and 0.087% more), its X96 sample 362.57 to 362.68 and 324.41 to 324.51 (0.032% and
  0.029%); the minor page faults within 3 of format 247's. By 60 runs paired with format 247's
  build, every sample of the check list takes the same time: `dts_es.dtsc` without its WAV 2.0% more
  compressing (0.7% less to 4.3% more) and 0.6% less decompressing (2.4% less to 1.3% more), the
  DTS:X sample without its WAV 0.2% more compressing (2.5% less to 3.0% more) and 0.8% less
  decompressing (4.1% less to 2.5% more), with their WAVs `dts_es.dtsc` 1.2% more compressing (0.5%
  less to 3.2% more) and 1.2% more decompressing (1.8% less to 4.1% more), the DTS:X sample 2.0%
  more compressing (2.0% less to 6.3% more), FATE's X96 sample 0.4% less compressing (2.0% less to
  1.2% more) and 1.2% more decompressing (0.8% less to 4.5% more), its XCH sample 1.4% more
  compressing (0.9% less to 7.7% more). By the medians of 15 runs interleaved with it and with the
  builds of formats 245, 246, 249, 250 and 251, three times on the host idle (two attempts before
  the first noisy), every sample of the check list at 300 KB/s or more both ways in the first round;
  the second and third on the host the container restarted on, slower with the shortest samples
  (format 245's build there compressing the DTS:X sample with its WAV at 303 and 316 KB/s, 344 in
  the first round, and without it at 313 and 327, 329 in the first), this build compressing the
  DTS:X sample without its WAV at 287 and with it at 299 in the second: the least FATE's XCH sample
  with its WAV compressing in the first round, 325 (format 247's build 327, `dts_es.dtsc` without
  its WAV compressing), the DTS:X sample without its WAV compressing in the second, 287 (format
  247's 293), and the DTS:X sample with its WAV compressing in the third, 306 (format 247's 304);
  `dts_es.dtsc` without its WAV 336, 319 and 315 compressing and 333, 308 and 312 decompressing
  (format 247's build 327, 314 and 315, and 330, 309 and 311), the DTS:X sample without its WAV 333,
  287 and 313 compressing and 339, 308 and 317 decompressing (format 247's 331, 293 and 316, and
  336, 311 and 317).
  Since format 249, a WAV file's header first in the stream (a DTS-WAV's: RIFF, WAVE, a PCM fmt
  chunk of 16 bytes whose byte rate and block align follow from its channels, rate and bits, then
  the data chunk's header, 44 bytes in all: wavh_make()'s) is a chunk of a kind of its own, CK_WAVH,
  its fields coded each bit as likely as not (a stream has one): the channels 2 and the bits 16 by a
  flag each (else 16 bits each), the rate 44100 by a flag, else 48000 by another (else 32 bits), the
  data chunk's length by its bits' count (6 bits), the place of its last 1 (5 bits) and the bits
  between those two 1s (a DTS-WAV's data a whole number of its frames' blocks of 2048 or 4096 bytes:
  20 to 24 bits, not 32), and the RIFF chunk's length the data's and 36 by a flag (else 32 bits).
  Kept as bytes, the raw family's counters cold, the 44 cost 44 or so. The kind is one only where no
  chunk has come before, and the kinds after it are coded as a stream's first; past the first chunk
  the kinds' alphabet is CK_BAD's as before, so that every other stream codes as it did. On
  `dtswavsample14.wav`, Fire and `dtswavsample16.wav` with their 24-bit decodes, 7411, 2962 and
  15723 bytes by format 248's build: 7373, 2925 and 15685; without them 4990388, 2425844 and
  28044720: 4990351, 2425806 and 28044681.
  Not taken: the kinds' alphabet CK_WAVH's throughout, `3-1.dtsc` and `96-24.dtsc` without their
  WAVs 1 byte bigger each, `dtswavsample14.wav` and `dtswavsample16.wav` 1 or 2 bytes bigger than
  with it CK_BAD's past the first chunk. `dtswavsample14.wav`'s last 468 bytes, kept as bytes (with
  its header, 512 bytes in 452 by format 248's build), are a frame cut short (409 of its 3584 bytes
  unpacked: its header, its side information and the start of its samples, which its decode doesn't
  cover); as a frame of records, zero-padded, the fields past the cut would be coded too (the model
  doesn't know where in the frame's bits a field lies), for more than the 120 bytes or so it might
  save.
  Also not taken, without their WAVs: an unbound channel's first scale factors' logistic about its
  fit's value (scale_val_n()) by other shapes, on the 12 pieces' 964789 such scale factors and
  transients' second ones (354811 bytes coded, 359824 by the logistic alone, each one's ideal code
  length): its scale 0.9, 1.1 or 1.2 times 967, 1350 and 4243 bytes more by those, its centre a
  tenth of a step lower or higher 205 and 355 more, two-piece (its scale 0.9 times below the centre
  and 1.1 above, or the other way, or 0.8 and 1.2) 1689 to 9046 more, a 5-20% part 2 or 3 times as
  wide 1101 to 3876 more; and a sample index's logistic about its fit's value (code_index_nw()) a
  mixture in its table, 1 - w of it with w of one K times as wide (no more instructions): the 12
  pieces 7757886 bytes by this build, at w 0.1 and K 2 1009 more (`open_bitrate.dtsc` 28 fewer), at
  0.05 and 3 1446 more, at 0.2 and 1.5 458 more.
  The corpus's 36 WAV runs 273089 bytes to 272976 (113 smaller: `dtswavsample14.wav` and
  `dtswavsample16.wav` with their 24-bit decodes 38 each, Fire with its 37; the other 33 the same),
  its 31 without 55860852 to 55860738 (114 smaller: `dtswavsample16.wav` 39, Fire 38,
  `dtswavsample14.wav` 37; the other 28 the same). Callgrind: compressing `dts_es.dtsc` without its
  WAV 13233.1 million instructions and decompressing it 13058.4, as by format 248's build (1297 more
  and 2063 fewer); the short samples, with their WAVs and without, 503 to 601 more each (under
  0.001%); the minor page faults within 5 of format 248's. By 60 runs paired with format 248's
  build, every sample of the check list takes the same time: `dts_es.dtsc` without its WAV 1.5% more
  compressing (1.8% less to 5.4% more) and 1.7% less decompressing (4.8% less to 0.6% more), the
  DTS:X sample without its WAV 0.8% less compressing (5.1% less to 3.1% more) and 1.3% less
  decompressing (3.5% less to 1.4% more), with their WAVs `dts_es.dtsc` 1.3% less compressing (3.8%
  less to 1.9% more) and 1.3% more decompressing (0.8% less to 3.8% more), the DTS:X sample 0.8%
  more compressing (0.2% less to 1.4% more), FATE's X96 sample 1.4% more compressing (2.4% less to
  4.1% more) and 1.6% less decompressing (6.9% less to 5.0% more), its XCH sample the same
  compressing (2.4% less to 3.5% more). By the medians of 15 runs interleaved with it and with the
  builds of formats 245, 246, 247, 250 and 251, three times on the host idle (two attempts before
  the first noisy), every sample of the check list at 300 KB/s or more both ways in the first round;
  the second and third on the host the container restarted on, slower with the shortest samples
  (format 245's build there compressing the DTS:X sample with its WAV at 303 and 316 KB/s, 344 in
  the first round, and without it at 313 and 327, 329 in the first), this build compressing the
  DTS:X sample without its WAV at 289 and with it at 297 in the second: the least FATE's XCH sample
  with its WAV compressing in the first round, 325 (format 248's build 325), the DTS:X sample
  without its WAV compressing in the second, 289 (format 248's 287), and the DTS:X sample with its
  WAV compressing in the third, 304 (format 248's 306); `dts_es.dtsc` without its WAV 334, 314 and
  307 compressing and 335, 301 and 305 decompressing (format 248's build 336, 319 and 315, and 333,
  308 and 312), the DTS:X sample without its WAV 328, 289 and 312 compressing and 337, 306 and 316
  decompressing (format 248's 333, 287 and 313, and 339, 308 and 317).
  Since format 250, an X96 channel's scale factors where the WAV doesn't bind the channel (a
  stream's all, without its WAV) go by a logistic about a fit's value (scale_val_n(), as the core's
  first scale factors do, by scn's family), not by scl's about the last one: a least squares fit for
  each kind of subband (with bits, VQ'd, or neither), x96_sfit(), on the last scale factor, the
  subband below's now and its last, the channel before's now, the subband above's last, the last but
  one, the channel before's below and above now and its last, the subband two below's now (each with
  whether it is there), the subband's place, its ABITS (where it has bits) and 1, its sums forgotten
  by 0.999 a scale factor and ridged by 0.03, solved by Cholesky's factors after each of its first
  255 scale factors and every 16th after. The logistic's scale is 0.85 / 2 ln 2 times the mean
  magnitude of the fit's misses (each moving it a 64th of the way) where the subband below lay as
  far from the fit's value (that rounded 0, 1, 2 or more, or no subband below; the misses' in all
  till the class has had 16); its context the channel before's move at the subband (as the core's
  pn) and the subband below's distance from the fit's value, rounded, -4 to 4 (nb); the value
  rounded the first guess where it has been right more often than the last one, by 8 and a fourth of
  the last one's count. Without their WAVs `96-24.dtsc` 1090499 bytes by format 249's build to
  1086375 (0.38% smaller), the X96 piece 451699 to 450026 (its X96 subbands 57760 to 56069; its
  core's scale factors 17 bytes bigger, the scn family's counts shared), FATE's
  `x96_51_24_96_1509.dtsc` and `xll_x96_51_24_96_1509.dtsc` 5008 and 5021 to 4849 and 4862
  (`x96_xch_61_24_96_3840.dtsc` and `x96_xxch_71_24_96_3840.dtsc`, whose frames code no X96
  subbands, the same); The corpus's 36 WAV runs the same (272976 bytes), its 31 without 55860738 to
  55856296 (4442 smaller: `96-24.dtsc` 4124, FATE's two X96 samples 159 each, as above; the other 28
  the same). Callgrind: compressing `dts_es.dtsc` without its WAV 13233.1 million instructions and
  decompressing it 13058.4, as by format 249's build (707 and 888 more); FATE's
  `x96_51_24_96_1509.dtsc` without its WAV 7.31 million more compressing (3.4%) and 7.29
  decompressing (3.6%), with its WAV 6617 more and 6323 fewer; the other short samples, with their
  WAVs and without, 675 to 784 more each; the minor page faults within 15 of format 249's. By 60
  runs paired with format 249's build, every sample of the check list takes the same time but FATE's
  X96 sample without its WAV, 4.6% more compressing (3.6% to 6.7% more) and 3.6% more decompressing
  (0.9% to 6.4% more), as its instructions (3.4% and 3.6% more), the DTS:X sample with its WAV
  compressing, 0.4% less (1.3% to 0.1% less), and FATE's XCH sample with its WAV compressing, 2.1%
  less (3.5% to 0.6% less): `dts_es.dtsc` without its WAV 0.8% more compressing (0.9% less to 1.5%
  more) and 0.2% more decompressing (1.3% less to 4.4% more), the DTS:X sample without its WAV 0.7%
  less compressing (1.9% less to 1.4% more) and 0.4% less decompressing (1.0% less to 0.8% more),
  with their WAVs `dts_es.dtsc` 1.2% less compressing (2.1% less to 1.3% more) and 0.5% more
  decompressing (2.6% less to 2.5% more), FATE's X96 sample 0.8% less compressing (4.5% less to 2.6%
  more) and 1.6% less decompressing (4.0% less to the same). By the medians of 15 runs interleaved
  with it and with the builds of formats 245, 246, 247, 248 and 251, three times on the host idle
  (two attempts before the first noisy), every sample of the check list at 300 KB/s or more both
  ways in the first round; the second and third on the host the container restarted on, slower with
  the shortest samples (format 245's build there compressing the DTS:X sample with its WAV at 303
  and 316 KB/s, 344 in the first round, and without it at 313 and 327, 329 in the first), this build
  compressing the DTS:X sample with its WAV at 295 in the second: the least `dts_es.dtsc` without
  its WAV compressing in the first round, 320 (format 249's build 325, FATE's XCH sample with its
  WAV compressing), the DTS:X sample with its WAV compressing in the second, 295 (format 249's 289,
  the DTS:X sample without its WAV compressing), and `dts_es.dtsc` without its WAV decompressing in
  the third, 308 (format 249's 304, the DTS:X sample with its WAV compressing); `dts_es.dtsc`
  without its WAV 320, 315 and 315 compressing and 320, 313 and 308 decompressing (format 249's
  build 334, 314 and 307, and 335, 301 and 305), the DTS:X sample without its WAV 330, 308 and 310
  compressing and 339, 307 and 320 decompressing (format 249's 328, 289 and 312, and 337, 306 and
  316).
  Not taken (the X96 piece and `96-24.dtsc` without their WAVs; this format 1673 and 4124 bytes
  smaller than format 249's build): first the fit on the first six regressors and 1, scl's family,
  the scale by the misses in all, the ridge 1, 1032 and 2670 smaller; there scn's family, 13 and 19
  bytes bigger; the scale by the subband below's class, 253 and 562 smaller still, and with it the
  logistic's centre moved by the class's mean signed miss, 28 and 24 bigger; then the misses
  forgotten by 0.995 or 0.9997, 66 and 219 bigger, 18 bigger and the same; the scale 0.8 or 1.25
  times, 21 and 39 smaller, 35 and 77 bigger; the first guess the fit's at no margin, 1 and 5
  bigger. Then (scn's family and the centre moved: 47 and 93 smaller than scl's) the context pn, 37
  and 59 smaller, or nb, 11 and 62; the channel before's below and above now and the subband's place
  as regressors too, 78 and 166 smaller; the scale 0.85 times, 7 and 16 smaller; the centre not
  moved, 29 and 30 smaller, and the classes signed then (the subband below's rounded distance from
  the fit's value, -3 to 3), 6 bigger and 2 smaller. With all of those but the centre moved, the
  channel before's last, the subband two below's now and the ABITS as regressors too, 57 and 195
  smaller, and then the centre not moved, 46 and 48 smaller; the ridge 0.3 or 3 instead of 1, 112
  and 215 smaller, 104 and 266 bigger; the forgetting 0.998 or 0.9995, 45 and 180 bigger, 31 and 99
  smaller; the scale 0.75 times, 8 and 14 bigger; the first guess at a margin of 32, 14 smaller and
  2 bigger. Then (the centre not moved) the ridge 0.3, 0.1, 0.01 or 0.003 instead of 0.03, 37 and 81
  bigger, 5 and 12 bigger, 3 bigger and 4 smaller, 2 bigger and 2 smaller (FATE's two X96 samples 5,
  6, 0 and 3 bytes bigger each); at the ridge 0.1 the forgetting 0.9995 or 0.9998, 6 bigger and 6
  smaller, 25 and 28 bigger; at 0.1 and 0.9995 the margin 32, 4 smaller and 3 bigger, and there the
  scale 0.8 or 0.9 times, 4 and 6 bigger, 1 and 1 smaller, scl's family instead, 43 and 69 bigger
  (FATE's two 14 bigger each), or the scale by the misses in all, 299 and 650 bigger.
  Since format 251, where the WAV doesn't bind an X96 channel (a stream's all, without its WAV), its
  indexes in the core's subbands (below 32, where X96 codes the core's residual) go by counts in the
  context of the core's index at the sample, x96_qr(), not by the families of the core's index coder
  (code_index(), smp's); its HF VQ indexes by a mixture over the code book as the core's
  (x96_hfvq_nw(), as code_hfvq_nw()); its ADPCM predictors by the LPC of the subband's decoded
  values as the core's (x96_pvq_nw(), by code_pvq_nw()'s ranks). The indexes, of ABITS 2 to 4 (as
  coded) and at most 17 of them: whether 0, the sign, whether the size is past 1, 2 and 3 on (the
  sizes' counts by the sign), each decision by its odds so far, (2 n0 + 1) / (2 n + 2), halved at
  4096, in the context of the ABITS, the core's index at the sample (0, 1 or more in size, v's sign
  taken as the core's; or none, the core's subband VQ'd, without bits or not coded) and the core's
  step against X96's in quarters of doublings from 2^-4 to 2^4 (lg16()'s). X96's residual is the
  audio's offset within the core's cell: where neither is 0 it lies against the core's sign 65% of
  the time (the audio's values thinning out away from 0, more of each cell's lie on its side nearer
  0); where the core's step is under about 5/4 of X96's, mostly in the core's top two subbands,
  which its decimation to 48 kHz attenuated (X96's residual there, by least squares, 0.4 and 11
  times the core's value), with it. The HF VQ indexes: after sid's flag of whether the subband's
  last one (sdd's where the decoded WAV's rule holds), its 10 bits by the masses of a mixture of
  count trees (the stream's, the subband's, the channel's subband's, and the stream's by whether the
  subband's scale factor is 0) and the core's cosine kernels at HV_B0 and HV_B1 about the first 16
  values of six guesses' entries (the channel before's and the one before it at the subband and
  pair, the subband's last, the subframe's pair before, the subband below's at the pair, the subband
  above's last), the weights by the channel and which guesses there are. The predictors: against the
  LPC of the subband's last 64 decoded values (a ring of its own, an inactive subband's 0), moved
  toward the last predictor's coefficients and those of the channel before and the one before it at
  the subband; the three first by how often each has been the predictor in the channel. Without
  their WAVs the X96 piece 450026 bytes by format 250's build to 448429 (0.35% smaller: its indexes
  1476, its HF VQ indexes 67, its predictors 54), `96-24.dtsc` 1086375 to 1082445 (0.36%: 3545, 276
  and 109), FATE's `x96_51_24_96_1509.dtsc` and `xll_x96_51_24_96_1509.dtsc` 4849 and 4862 to 4771
  and 4784 (5, 73 and 0 each; `x96_xch_61_24_96_3840.dtsc` and `x96_xxch_71_24_96_3840.dtsc` the
  same); The corpus's 36 WAV runs 272976 bytes to 272978 (`96-24.dtsc`'s X96 subbands 2 bigger, the
  other 35 the same), its 31 without 55856296 to 55852210 (4086 smaller: `96-24.dtsc` 3930, FATE's
  two X96 samples 78 each, as above; the other 28 the same). Callgrind: compressing `dts_es.dtsc`
  without its WAV 13233.2 million instructions and decompressing it 13058.9, as by format 250's
  build (0.14 and 0.46 million more); FATE's `x96_51_24_96_1509.dtsc` without its WAV 0.31 million
  fewer compressing (0.14%) and 0.20 decompressing (0.10%), with its WAV 0.16 and 0.21 million more;
  the other short samples, with their WAVs and without, 12111 fewer to 19723 more each; the minor
  page faults of the X96 sample without its WAV 1038 more compressing and 1042 decompressing (the
  new tables, most of them the HF VQ's count trees of each channel's subband, 4 MB), the others'
  within 27 of format 250's. By 60 runs paired with format 250's build, every sample of the check
  list takes the same time but FATE's X96 sample without its WAV, 9.0% more compressing (5.0% to
  11.5% more) and 10.1% more decompressing (8.8% to 12.0% more), its instructions 0.14% and 0.10%
  fewer (the new tables' page faults, above), and `dts_es.dtsc` with its WAV decompressing, 1.6%
  more (0.1% to 2.6% more): `dts_es.dtsc` without its WAV 0.2% more compressing (2.4% less to 1.3%
  more) and 0.2% more decompressing (2.8% less to 2.9% more), the DTS:X sample without its WAV 1.3%
  more compressing (0.3% less to 4.1% more) and 1.0% less decompressing (3.3% less to 0.2% more),
  with their WAVs `dts_es.dtsc` 0.4% less compressing (1.6% less to 0.8% more), the DTS:X sample
  0.4% more compressing (0.2% less to 1.7% more), FATE's X96 sample 0.6% more compressing (1.1% less
  to 1.4% more) and 0.1% more decompressing (0.2% less to 0.8% more), its XCH sample 0.7% less
  compressing (1.5% less to 0.1% more). By the medians of 15 runs interleaved with it and with the
  builds of formats 245 to 249, three times on the host idle (two attempts before the first noisy),
  every sample of the check list at 300 KB/s or more both ways in the first round; the second and
  third on the host the container restarted on, slower with the shortest samples (format 245's build
  there compressing the DTS:X sample with its WAV at 303 and 316 KB/s, 344 in the first round, and
  without it at 313 and 327, 329 in the first), this build compressing the DTS:X sample with its WAV
  at 295 and without it at 299 in the second, and with it at 298 in the third: the least
  `dts_es.dtsc` without its WAV decompressing in the first round, 305 (format 250's build 320,
  `dts_es.dtsc` without its WAV compressing), the DTS:X sample with its WAV compressing in the
  second, 295 (format 250's 295), and the DTS:X sample with its WAV compressing in the third, 298
  (format 250's 308, `dts_es.dtsc` without its WAV decompressing); `dts_es.dtsc` without its WAV
  330, 315 and 310 compressing and 305, 312 and 309 decompressing (format 250's build 320, 315 and
  315, and 320, 313 and 308), the DTS:X sample without its WAV 333, 299 and 314 compressing and 340,
  300 and 318 decompressing (format 250's 330, 308 and 310, and 339, 307 and 320).
  Not taken (the X96 piece and `96-24.dtsc` without their WAVs). The indexes, from the steps' ratio
  in half doublings (the piece 1463 bytes smaller, `96-24.dtsc` 3470, FATE's X96 samples 6 each): in
  quarters, 13 and 75 smaller (FATE's 1 bigger each); ABITS to 3, 23 and 55 bigger (FATE's 4 each);
  to 6 (in quarters), 1 bigger and the same; one set of the sizes' counts for both signs, 13 and 35
  bigger (FATE's 2 each); the counts halved at 1024, 3 and 11 bigger, at 16384 1 smaller each. By an
  offline model of the piece's (the counts as here, 22042 bytes, the coder's 22046): contexts of the
  subband (27-29, 30 or 31) too, 3 bytes smaller, of the last index's size, 59 bigger, of the core's
  PMODE, 8 bigger; logistic mixtures of two to five such models, 42 to 91 bigger. Before it, the
  dump of the piece's indexes in the core's subbands: their cost 23509 bytes; by counts on the ABITS
  alone 23710, with the core's index in size 23694, its sign taken out of v 23361, and the steps'
  ratio in half doublings 22347 (`96-24.dtsc`'s 55214, 55626, 55525, 54759 and 52167); the
  residual's least squares fit on the core's values at the sample and its neighbours in time and
  frequency as good as on the sample's alone. The core's step as a regressor of the scale factors'
  fit (x96_sfit(): the scale factor whose step at X96's ABITS is the core's), 2 bytes smaller on the
  piece, 1 bigger on `96-24.dtsc` (FATE's 3 and 2 smaller). The HF VQ indexes (alone 67 and 276
  smaller, FATE's 73 each): the kernels by the first 32 values, 8 and 11 bigger (FATE's 4 smaller
  each); the earlier channels' guesses alone, 1 and 6 smaller (FATE's 8 and 9 bigger), the others
  alone, 24 and 25 bigger (FATE's 17 each); no count tree by the scale factor's 0, 2 and 8 bigger
  (FATE's 8 and 9); the weights' steps 1/32, 5 and 6 bigger (FATE's 16 each); the flag against the
  pair before, the same. The predictors (alone 47 and 97 smaller, FATE's 2 bigger each): the ring
  kept through an inactive subband, the same.
  And the same output, sooner without the WAV. A family's index builder (idx2inc.pl's MakeIndex)
  sums each index's terms by Horner's rule at every call, and smn's is called for every decision of
  a sample's index that its family codes (D9_smn_make(), 3.0% of the instructions compressing
  `dts_es.dtsc` without its WAV); its .idx now names the variables that keep their values over many
  calls, a subband's rather than a sample's (`#@slow ab hw pk pm bd cv xp wn tr`, IDX-FORMAT.md's),
  and the terms that read only those are summed apart, once for each new set of their values, into a
  static the builder checks them against, the others by Horner's rule on top of that sum at every
  call: the same integers (the builder 2.5% of the instructions, the sums' check with it). And where
  the WAV has no samples, find_alignment() returns after its first search (from the stream's loud
  start find_bind() would bind none either, and the WAV, never read, needs no rewinding), and
  align_at() stops gathering probes after the first frame's (find_bind() binds none of a WAV of no
  samples at once, whatever the probes, and reads none of them): the probes of the rest of the
  window, the loud start's search and its frames no more. Callgrind: compressing `dts_es.dtsc`
  without its WAV 13233.2 million instructions to 13076.0 (1.19% fewer: the builder 0.51%, the
  alignment 0.69%), decompressing it 13058.9 to 12992.0 (0.51%, the builder's); the DTS:X sample
  without its WAV 80.33 million to 79.40 compressing (1.15%) and 78.69 to 78.33 decompressing
  (0.46%), FATE's 7-frame XCH sample without its 127.65 to 124.69 (2.32%) and 121.96 to 121.67
  (0.24%), its `x96_51_24_96_1509.dtsc` without its 222.82 to 217.00 (2.61%) and 210.80 to 210.38
  (0.20%); the three with their WAVs 559 to 1420 instructions more compressing, the same
  decompressing; the minor page faults of the X96 sample without its WAV 70 fewer compressing, the
  others' within 31 of format 251's. By 60 runs paired with format 251's build, every sample of the
  check list takes the same time but the DTS:X sample without its WAV compressing, 1.7% less (2.9%
  to 0.6% less), FATE's XCH sample without its WAV compressing, 2.0% less (3.1% to 1.0% less), and
  FATE's X96 sample without its WAV compressing, 2.3% less (3.7% to 1.8% less): `dts_es.dtsc`
  without its WAV 0.9% less compressing (2.4% less to 0.9% more) and 0.5% less decompressing (2.3%
  less to 0.6% more), the DTS:X sample without its WAV 1.1% less decompressing (2.7% less to 0.3%
  more), FATE's X96 sample without its WAV 0.8% less decompressing (3.0% less to 2.6% more), with
  their WAVs `dts_es.dtsc` 0.4% more compressing (1.4% less to 3.0% more) and 0.6% less
  decompressing (2.8% less to 1.3% more), the DTS:X sample the same compressing (2.2% less to 1.1%
  more), FATE's X96 sample 0.6% less compressing (2.2% less to 2.0% more) and 0.2% less
  decompressing (0.9% less to 0.8% more), its XCH sample 0.1% more compressing (2.1% less to 1.5%
  more). By the medians of 15 runs interleaved with it and with the builds of formats 245 and 252,
  three times on the host idle (an attempt between the first and second noisy), every sample of the
  check list at 300 KB/s or more both ways: the least `dts_es.dtsc` without its WAV compressing in
  the first round, 310 (format 251's build 306), `dts_es.dtsc` without its WAV decompressing in the
  second, 317 (format 251's 314, the DTS:X sample with its WAV compressing), and `dts_es.dtsc`
  without its WAV compressing in the third, 322 (format 251's 330); `dts_es.dtsc` without its WAV
  310, 326 and 322 compressing and 315, 317 and 340 decompressing (format 251's build 306, 322 and
  330, and 312, 316 and 331), the DTS:X sample without its WAV 324, 355 and 370 compressing and 333,
  340 and 349 decompressing (format 251's 316, 347 and 365, and 318, 341 and 351).
  Since format 252, an unbound channel's HF VQ index's ten bits (code_hfvq_nw(), the core's;
  x96_hfvq_nw(), X96's) are each coded at 3/8 the mixture's probability and 5/8 the mean of two
  APMs' refinements of it, both by the bit's place (the core's 0-9, X96's 10-19), the first by
  whether the subband's scale factor is 0 too, the second by whether the index's bits before it have
  each been the one the mixture favoured (65 buckets of the stretch, the rate 8: hv_bit()); and
  every APM (the families' two, these two) rounds its steps to nearest, keeps its values with 3 more
  bits (in eighths of a 4096th) and counts to 2047 where its rate is 8 or more, not 255; and scn's,
  sdn's and vpn's patterns are retuned. An APM's step floored left a bucket's value on average half
  a unit a step under its decisions' odds: at the limit of 255 counts, 128/4096 under the odds of a
  0; at 2047 counts, in whole units, its steps all but rounded to nothing. Without their WAVs the 12
  test pieces 7754616 bytes by format 251's build to 7753370 (1246 smaller: the HF VQ bits' APMs
  500, the steps rounded 511, the bits and the limit 190, the patterns 45), each piece 47 (Fire) to
  202 (`dtswavsample16.wav`) smaller; FATE's `x96_51_24_96_1509.dtsc` and
  `xll_x96_51_24_96_1509.dtsc` 4771 and 4784 to 4747 and 4760. The corpus's 36 WAV runs 272978 bytes
  to 273033 (55 bigger: `dtswavsample16.wav` with its 24-bit decode 52 and `open_bitrate.dtsc` with
  its 16-bit decode 25 bigger, their scale factors, `padded.dts` and `padded.dtsc` 11 smaller each;
  12 others within 6, the other 20 the same), its 31 without 55852210 to 55844790 (7420 smaller,
  0.013%: `dtswavsample16.wav` 3697, `padded.dtsc` 752, `dtswavsample14.wav` 572; the DTS:X sample 1
  bigger). Callgrind: compressing `dts_es.dtsc` without its WAV 13076.0 million instructions by the
  speed-up's build to 13123.2 (0.36% more) and decompressing it 12992.0 to 13039.5 (0.37% more): 26
  bytes of the test pieces a million instructions; without their WAVs the short samples 0.57% (the
  DTS:X sample compressing) to 1.05% more (FATE's X96 sample decompressing); with their WAVs, and
  `dts_es.dtsc` with its, 0.31% fewer (`dts_es.dtsc` compressing) to 0.35% more (the DTS:X sample
  decompressing); the minor page faults within 24 of the speed-up's build's. By 60 runs paired with
  the speed-up's build, every sample of the check list takes the same time but `dts_es.dtsc` without
  its WAV compressing, 1.2% more (0.1% to 1.7% more; its instructions 0.36% more), `dts_es.dtsc`
  with its WAV decompressing, 2.9% more (1.1% to 5.3% more; its instructions 0.04% more), the DTS:X
  sample with its WAV compressing, 1.1% less (2.4% to 0.5% less; its instructions 0.08% more),
  FATE's X96 sample with its WAV compressing, 2.3% less (4.8% to 0.8% less; its instructions 0.08%
  fewer), and FATE's XCH sample with its WAV compressing, 0.7% less (1.2% to 0.1% less; its
  instructions 0.21% fewer), the last four more than their instructions account for: `dts_es.dtsc`
  without its WAV 1.2% more decompressing (0.7% less to 2.4% more), the DTS:X sample without its WAV
  0.3% less compressing (2.4% less to 0.5% more) and 0.5% less decompressing (2.8% less to 0.4%
  more), FATE's X96 sample without its WAV 0.6% less compressing (5.6% less to 8.4% more) and 0.8%
  more decompressing (1.6% less to 5.6% more), FATE's XCH sample without its WAV 0.3% less
  compressing (1.3% less to 0.6% more), with their WAVs `dts_es.dtsc` 0.1% more compressing (0.4%
  less to 2.6% more), FATE's X96 sample 0.1% less decompressing (1.4% less to 1.2% more). By the
  medians of 15 runs interleaved with it and with the builds of formats 245 and 251, three times on
  the host idle (an attempt between the first and second noisy), every sample of the check list at
  300 KB/s or more both ways: the least `dts_es.dtsc` without its WAV decompressing in the first
  round, 309 (the speed-up's build 310, `dts_es.dtsc` without its WAV compressing), the DTS:X sample
  with its WAV compressing in the second, 315 (the speed-up's 317, `dts_es.dtsc` without its WAV
  decompressing), and `dts_es.dtsc` without its WAV decompressing in the third, 323 (the speed-up's
  322, `dts_es.dtsc` without its WAV compressing); `dts_es.dtsc` without its WAV 311, 325 and 330
  compressing and 309, 322 and 323 decompressing (the speed-up's build 310, 326 and 322, and 315,
  317 and 340), the DTS:X sample without its WAV 327, 356 and 348 compressing and 331, 344 and 373
  decompressing (the speed-up's 324, 355 and 370, and 333, 340 and 349).
  Not taken. The HF VQ bits' APMs (x728's dump of each bit's probability, an offline mirror of the
  APMs in floating point, the 12 pieces' core HF VQ indexes 87967 bytes): one APM by the place, 33
  buckets, rate 6, half the mixture's, 361 bytes smaller (in the coder 392); 65 buckets at rate 7,
  460, at rate 8, 479; 5/8 of the APM's, 501 (3/4, 544 with two; 1/2, 525); the two APMs' contexts,
  555; a third by the place alone, 557; their count limits 510 or 1022, 565 and 567 (now 2047);
  contexts of how many samples the subband has, or of whether the index is the subband's first,
  nothing. The APMs' rounding alone (the HF VQ bits' two) 95 bytes smaller; the counters' steps
  rounded too (cm_cnt's and cm_cnt2's fast probability, by tc_fam's vectors as well), -2 to +2 a
  piece; the limit 1023 without the 3 bits, 184 bigger, with them 174 smaller, 511 123, 255 27 (and
  the interpolated value rounded, 25); an update to the nearer bucket only, 268 bigger, the
  farther's step by twice its weight, 92 bigger, each by its weight (a weighted mean, a division a
  step), 28 smaller (FATE's X96 samples 5 bigger each); a mixer's output as the next one's input
  without the round trip through its 12-bit squash (at 1500 that round trip makes 1515, at 1900
  1848), the same. The samples' spread by the channel before's surprises at the place, pooled over
  its subbands (nw_hw's term, format 239's): 275 bytes smaller for 1.26% more instructions, or 79 to
  191 (a window of 3 subbands to all, by prefix sums) for 0.47%. An unbound channel's first scale
  factor's logistic scale by its neighbours' surprises' squares (the channel before's at the
  subband, the one two before's, the subband's own last, the subband above's last, the channel
  before's either side; x687's dump: no linear structure left, |z| against the channel before's |z|
  0.125 correlated, all six terms 1049 bytes offline): in the coder 287 bytes bigger, the channel
  before's alone 68 smaller (scn's contexts price most of it). The LFE predicted from the mains'
  bass (ffmpeg's decode of the 9 LFE pieces, lowpassed at 150 Hz and decimated by 64): the
  residual's variance 0.11 to 1.31 of the LFE's own past's, but it would take the subframe's LFE
  values from subband 0's long fits (format 220's).
  Since format 253, every decision's calibration (fbit(): format 108's tables, by the kind of
  decision, of how often the decisions whose unlikely value's probability lay in a half octave went
  that way against how often they were expected to) goes by which value is the unlikely one too, a
  table of the kind's decisions whose unlikely value is 0 and one of those whose is 1; the cap's
  four bins (the decisions within 8 of 4096 sure, format 104's) by which end; and code_index_nw()'s
  decisions (FC_PRP's, by the outside prediction alone, and FC_NW's, smn's through its mixers) by
  the scale of its logistic in steps too, ns, in four classes (under 1/4, 1/2, 1, more: NW_FS). A
  kind's tables had pooled the decisions whose unlikely value was 0 with those whose was 1, and the
  logistic's narrow scales with its wide ones. Without their WAVs the 12 test pieces 7753370 bytes
  by format 252's build to 7752464 (906 smaller: the unlikely value 518, the cap's ends 12, the
  scale's classes 376), each piece 22 (`Master_Audio_7.1.dtsc`) to 219 (`padded.dtsc`) smaller. The
  corpus's 36 WAV runs 273033 bytes to 272978 (55 smaller: `dtswavsample16.wav` with its 24-bit
  decode 21, `ES_6.1_16bit.dtsc` with its 16-bit decode 10, `padded.dts` and `padded.dtsc` 9 each;
  16 others within 7, the other 16 the same), its 31 without 55844790 to 55834310 (10480 smaller,
  0.019%: `dtswavsample16.wav` 5377, `padded.dtsc` 2028, `dtswavsample14.wav` 1104;
  `xbr_xxch_71_24_48_3840.dtsc` and `xxch_71_24_48_2046.dtsc` 1 bigger each, 7 the same). Callgrind:
  compressing `dts_es.dtsc` without its WAV 13123.2 million instructions by format 252's build to
  13150.2 (0.21% more) and decompressing it 13039.5 to 13058.1 (0.14% more): 34 bytes of the test
  pieces a million instructions; without their WAVs the short samples 0.06% (FATE's X96 sample
  decompressing) to 0.29% more (the DTS:X sample decompressing); with their WAVs 0.04% (FATE's X96
  sample decompressing) to 0.10% more (the DTS:X sample compressing); the minor page faults 1 to 43
  more than format 252's build's. By 60 runs paired with format 252's build, every sample of the
  check list takes the same time but the DTS:X sample without its WAV decompressing, 1.1% less (1.9%
  to 0.6% less): `dts_es.dtsc` without its WAV 0.9% less compressing (2.7% less to 0.2% more) and
  the same decompressing (1.0% less to 1.2% more), the DTS:X sample without its WAV 0.7% less
  compressing (1.3% less to 0.1% more), FATE's X96 sample without its WAV 0.4% less compressing
  (3.3% less to 3.5% more) and 0.5% more decompressing (1.5% less to 1.7% more), FATE's XCH sample
  without its WAV 0.6% less compressing (1.5% less to the same), with their WAVs `dts_es.dtsc` 0.6%
  less compressing (1.8% less to 1.2% more) and 0.8% less decompressing (1.6% less to 0.2% more),
  the DTS:X sample 1.2% less compressing (1.9% less to 1.0% more), FATE's X96 sample 0.6% more
  compressing (3.7% less to 2.5% more) and 0.2% less decompressing (1.1% less to 0.1% more), its XCH
  sample 0.5% less compressing (2.0% less to 1.7% more). By the medians of 15 runs interleaved with
  it and with format 245's build, three times on the host idle, every sample of the check list at
  300 KB/s or more both ways: the least `dts_es.dtsc` without its WAV decompressing in the first
  round, 328 (format 252's build 327, the DTS:X sample without its WAV compressing), `dts_es.dtsc`
  without its WAV decompressing in the second, 328 (format 252's 329), and `dts_es.dtsc` without its
  WAV compressing in the third, 329 (format 252's 318, `dts_es.dtsc` without its WAV decompressing);
  `dts_es.dtsc` without its WAV 329, 331 and 329 compressing and 328, 328 and 331 decompressing
  (format 252's build 338, 334 and 333, and 331, 329 and 318), the DTS:X sample without its WAV 339,
  356 and 348 compressing and 334, 355 and 347 decompressing (format 252's 327, 354 and 361, and
  327, 354 and 354).
  Not taken (against format 252's build; the unlikely value and the cap's ends alone 530 smaller):
  the tables by whether the kind's last decision went the unlikely way too, 193 smaller; the bins a
  quarter of an octave, 259; FC_PRP's and FC_NW's kinds by whether a budget weighs the tails, 580;
  by the scale's classes from 1/2 (under 1/2, 1, 2, more), 856, from 1/sqrt(8), 889, from 1/sqrt(2),
  772, three of them (under 1/sqrt(8), 1/sqrt(2), more), 818, eight (from 1/sqrt(8) by half octaves
  to sqrt(8)), 799; by the classes from 1/2 and the ABITS (1-2, 3-6, more), 835, and whether a
  budget weighs the tails, 863, and the centre's offset (|nc| under 1/4 or not), 390; with the
  scale's classes, every family's decisions through its mixers by their node's class too (the small
  values' nodes, the unary length's, the family's own past them: TC_SMALL, TC_NODE), 59 bigger than
  format 253's, each node to 63 its own, 500 bigger.
  Since format 254, a decision through a family's mixers that has an outside prediction
  (code_index_nw()'s through smn's, FC_NW's kinds, and every family's others, FC_FIRST's and
  FC_MIX's, where the prediction is there: the stretch of prp or prpa, x21, not 0) is calibrated by
  dd too, how far the mixture's stretch toward the value it favours lies past the prediction's
  toward that value, in six classes (under -1 nat, -1/4, 0, to 1/4, 1, more; 256 a nat: fc_ddk()),
  the third (-1/4 to 0) by the kind's own tables, each other one by tables of its own (smn's FC_NW
  kinds' 16 FC_NSC from FC_DD, the others' two from FC_DDM; the families but smn holding no more
  than FC_PRP's kinds: FC_KF). A kind's tables had pooled the decisions whose mixture strayed far
  from the prediction, past it or short of it, with those whose mixture kept near it. Without their
  WAVs the 12 test pieces 7752464 bytes by format 253's build to 7749711 (2753 smaller: smn's FC_NW
  kinds alone 2353), each piece 70 (`dts_es.dtsc`) to 595 (`dtswavsample16.wav`) smaller. The
  corpus's 36 WAV runs 272978 bytes either way (`dts_es.dtsc` with its 16-bit decode 4 smaller, Fire
  with its 24-bit decode 3, `ES_6.1_16bit.dtsc` with its 16-bit decode 2; `padded.dts` and
  `padded.dtsc` 3 bigger each, `master_audio_7.1_24bit.dtsc` and `open_bitrate.dtsc` with its 16-bit
  decode 2; 7 others within 1, the other 22 the same), its 31 without 55834310 to 55810748 (23562
  smaller, 0.042%: `dtswavsample16.wav` 11098, `padded.dtsc` 4431, `dtswavsample14.wav` 2472; every
  other one smaller but `xll_xch_61_24_48_768.dtsc`, the same). Callgrind: compressing `dts_es.dtsc`
  without its WAV 13150.2 million instructions by format 253's build to 13207.3 (0.43% more) and
  decompressing it 13058.1 to 13108.7 (0.39% more): 48 bytes of the test pieces a million
  instructions; without their WAVs the short samples 0.33% (FATE's X96 sample compressing) to 0.63%
  more (the DTS:X sample compressing); with their WAVs 0.30% fewer (FATE's XCH sample decompressing)
  to 0.35% more (FATE's XCH sample compressing); the minor page faults within 70 of format 253's
  build's. By 60 runs paired with format 253's build, every sample of the check list takes the same
  time but `dts_es.dtsc` without its WAV, 2.1% more compressing (0.8% to 3.0% more) and 2.4% more
  decompressing (1.0% to 3.8% more), the DTS:X sample without its WAV, 2.8% more compressing (2.0%
  to 3.4% more) and 2.4% more decompressing (0.0% to 3.8% more), FATE's X96 sample without its WAV
  decompressing, 1.1% more (0.6% to 1.5% more), and FATE's X96 sample with its WAV decompressing,
  1.1% less (1.8% to 0.1% less): FATE's X96 sample without its WAV 1.7% more compressing (1.0% less
  to 3.8% more), FATE's XCH sample without its WAV 0.1% less compressing (3.1% less to 4.0% more),
  with their WAVs `dts_es.dtsc` 0.8% less compressing (1.9% less to 0.2% more) and 0.3% less
  decompressing (1.0% less to 0.5% more), the DTS:X sample 1.1% less compressing (2.5% less to 0.4%
  more), FATE's X96 sample 0.3% more compressing (0.6% less to 1.6% more), its XCH sample 0.2% less
  compressing (1.3% less to 0.4% more). By the medians of 15 runs interleaved with it and with
  format 245's build, three times on the host idle (an attempt between the first and second noisy),
  every sample of the check list at 300 KB/s or more both ways: the least `dts_es.dtsc` without its
  WAV decompressing in the first round, 326 (format 253's build 338, `dts_es.dtsc` without its WAV
  compressing), `dts_es.dtsc` without its WAV decompressing in the second, 308 (format 253's 316),
  and `dts_es.dtsc` without its WAV decompressing in the third, 305 (format 253's 315, the DTS:X
  sample without its WAV decompressing); `dts_es.dtsc` without its WAV 337, 329 and 308 compressing
  and 326, 308 and 305 decompressing (format 253's build 338, 321 and 330, and 338, 316 and 326),
  the DTS:X sample without its WAV 336, 327 and 350 compressing and 337, 321 and 319 decompressing
  (format 253's 342, 339 and 347, and 344, 334 and 315).
  Not taken (against format 253's build; smn's FC_NW kinds alone but where said): by whether the
  prediction favours the value the mixture does, 125 smaller; by |x21|'s classes, 564, and whether
  the prediction favours it, 484; dd in three classes at +-1/2 nat, 618, every family's too, 849, by
  |x21| under a nat or not too, 863; at +-1/4, 1460; at +-1, 278; in five (-1, -1/4, 1/4, 1), 1639;
  in four (-1/2, 0, 1/2), 1948, every family's too, 2291, the top class split by whether the
  prediction favours the other value, 1959; in four (-1/4, 0, 1/4), 2178; in two at 0, 1583; in
  eight (-1, -1/2, -1/4, 0, 1/4, 1/2, 1), 2311, every family's too, 2682; in eight (-1, -1/4, -1/16,
  0, 1/16, 1/4, 1), 2267; the six classes' thresholds 3/2 as far, 2155, 3/4 as far, 2369; asymmetric
  (-1, -1/4, 0, 1/8, 1/2), 2333; the classes but the kind's own without the scale's class, 2142;
  with every family's in four (-1/2, 0, 1/2), 2698. On top of format 254's classes, the decisions
  through the mixers by how far smn's three mixers' outputs spread too (the largest stretch less the
  least), in three classes at 1/4 and 1 nat, 870 bigger than format 254's, every family's too, 1125;
  in two at 1/2, 511; at 1/8 and 1/2, 1053. The fit's top bits (zp 0's, by the prediction alone past
  NW_PW decisions) through smn's mixers too, the first 52 smaller, the second 105 bigger, both 52
  bigger. The signs, either path's, and the z path's top bits by the prediction alone, not through
  the mixers: the signs 2079 bigger (calibrated by cs too, 1965), the top bits 1173, all 3254 (with
  cs, 3140), for 4.85% fewer instructions compressing `dts_es.dtsc` without its WAV, some 5 bytes a
  million instructions. Format 226's mixture the other way, the z path's logistic mixed into the
  fit's where the fit codes (the z path's weight by the same price difference, a bias of its own
  learned as nw_qb is, from 0.1 to 0.7): on 4 of the pieces 3172 bigger (`dtswavsample16.wav` 1694),
  with the price difference on every value 2619, the weight to 0.4 at most 2702, from 0.02 3265.
  And the same output, sooner without the WAV: format 254's counts of a bin's expected and made
  (fc_e and fc_m, read and written together for each decision through the mixers) now lie side by
  side, one line of the cache to load rather than two; and fc_ddk()'s class of dd is the sum of its
  five comparisons, the kind's offset in it by a table, not a chain of branches (dd falls either
  side of 0 about as often). By callgrind's simulated caches and branch predictor, compressing
  `dts_es.dtsc` without its WAV, the first level's data misses 183.5 million to 181.9 and the
  mispredicted branches 59.9 million to 56.4, for 0.06% more instructions (13207.3 million to
  13214.6); decompressing it, the misses 182.7 to 183.2 and the mispredicted branches 58.7 to 56.0,
  the instructions 0.08% more (13108.7 to 13119.0); the DTS:X sample without its WAV 12% fewer
  mispredicted compressing (274 thousand to 242) and 7% fewer decompressing (263 to 244), its first
  level data misses 3.6% fewer compressing (659 thousand to 635), its instructions 0.08% and 0.10%
  more (80.59 million to 80.66 and 79.46 to 79.54). The other short samples' instructions 0.04%
  (FATE's XCH sample with its WAV) to 1.24% more compressing (FATE's X96 sample without its WAV) and
  0.07% to 0.42% fewer decompressing, their minor page faults 3 to 18 fewer. By 60 runs paired with
  format 254's build, every sample of the check list takes the same time but the DTS:X sample
  without its WAV compressing, 2.3% less (2.9% to 0.9% less): `dts_es.dtsc` without its WAV 1.6%
  less compressing (2.7% less to 0.2% more) and 0.2% less decompressing (1.0% less to 0.8% more),
  the DTS:X sample without its WAV 1.1% less decompressing (2.0% less to 0.2% more), FATE's X96
  sample without its WAV 0.5% more compressing (2.9% less to 4.6% more) and 0.5% less decompressing
  (1.0% less to 0.2% more), FATE's XCH sample without its WAV 1.2% less compressing (5.7% less to
  2.1% more), with their WAVs `dts_es.dtsc` 0.1% more compressing (0.9% less to 0.5% more) and 0.7%
  more decompressing (0.1% less to 1.6% more), the DTS:X sample 0.2% more compressing (0.6% less to
  1.2% more), FATE's X96 sample 0.9% more compressing (the same to 1.4% more) and 1.6% less
  decompressing (3.7% less to 2.4% more), its XCH sample 0.3% more compressing (1.3% less to 1.6%
  more); the medians of the new build's runs 310 KB/s or more, the least `dts_es.dtsc` without its
  WAV decompressing.
  Since format 255, the fit's value, shrunk by its gain g (code_q_t()'s nwd), is moved toward 0 or
  away from it by a learned share of se, its spread at the logistic's scale (nw_lsc nw_lsj nw_bb):
  the channel's table nw_cs, by up, how far the subband's last part's RMS fell against this part's
  scale factor in its steps (nw_us and nw_u, as the z path's scale goes by since format 184), and by
  log2 |value| / se, bilinear between knots at up -3, -1.4, -0.45, 0, 0.45, 1.4 and 3 (NW_CSU, up
  within -3..3; a row of its own where no part came before) and at |value| / se 1/4, 1/2, 1, 2, 4, 8
  and 16 (within them; the knot by the exponent, the weight the log2 of the mantissa by a quadratic,
  within 0.0077), by the side of the subband's transient (none, before, after) and the PMODE too;
  each value the fit codes, a step NW_CSE (0.0025) of the log-loss's gradient, tanh(e / 2) se / s (e
  the residual over the scale s it was coded at), shared by the four entries by their weights, each
  within -1..1. The spreads (nw_bs and nw_bf) go by the residuals of the value unmoved, as before.
  The louder this part than the last, the further from 0; the quieter, the nearer: some 0.3-0.6 se
  nearer where the value is 2-8 se (`dtswavsample16.wav`'s). Without their WAVs the 12 test pieces
  7749711 bytes by format 254's build to 7747859 (1852 smaller, 0.024%), each piece 27
  (`dts_es.dtsc`) to 440 (`padded.dtsc`) smaller (`master_audio_7.1_24bit.dtsc` 360, `96-24.dtsc`
  227, Fire 184). The corpus's 36 WAV runs the same, each one; its 31 without 55810748 to 55805568
  (5180 smaller, 0.009%: `padded.dtsc` 6179, `dtswavsample14.wav` 929, `96-24.dtsc` 561,
  `master_audio_7.1_24bit.dtsc` 547, `open_bitrate.dtsc` 503, Fire 446, every other long one
  smaller), but `dtswavsample16.wav` 4836 bigger (28024509 to 28029345, 0.017%) and the short
  samples up to 82 bigger (FATE's X96 ones 51-82, `x96_51_24_96_1509.dtsc` 4732 to 4783; its XBR
  ones 3-18, its XCH sample 7, its XXCH sample 13; the DTS:X sample the same). The test pieces are
  cuts from within the streams (starting 26-44% of the way in, but `Master_Audio_7.1.dtsc`'s and
  `dts_es.dtsc`'s), each coded from the start of the model: where the model has learned less, the
  shift gains more. `dtswavsample16.wav`'s extra bytes come evenly through it, up to 0.035% of a
  thousand frames' bytes (three of its 23 thousands a little smaller, its first by 13; its test
  piece, about its frames 9800 to 11200 coded alone, 63 smaller); by the logistic's own price, -log2
  of its mass over the value's bin, the shift makes the fit's 31 KB cheaper there, but smn's lead
  over that price falls 26 KB (498 KB by format 254's build, 472 KB), and 870 thousand of its 52
  million values go by the fit rather than the z path; in `padded.dtsc` the logistic 14.7 KB
  cheaper, smn's lead 2.4 KB more (143 KB, 145 KB), 696 thousand by the fit: what the shift learns,
  smn's mixers had mostly learned in `dtswavsample16.wav` already. Callgrind: compressing
  `dts_es.dtsc` without its WAV 13214.6 million instructions by format 254's build to 13349.7 (1.02%
  more) and decompressing it 13119.0 to 13256.7 (1.05% more): 14 bytes of the test pieces a million
  instructions; without their WAVs the short samples 0.61% (the DTS:X sample decompressing) to 1.92%
  more (FATE's XCH sample decompressing); with their WAVs within 0.01%; the minor page faults within
  11 of format 254's build's. By 60 runs paired with format 254's build, every sample of the check
  list takes the same time but `dts_es.dtsc` without its WAV compressing, 1.5% more (0.8% to 2.4%
  more), and with their WAVs FATE's X96 sample compressing, 0.9% less (1.2% to 0.2% less), and its
  XCH sample compressing, 0.9% less (2.5% to 0.1% less): `dts_es.dtsc` without its WAV 0.6% less
  decompressing (1.3% less to 2.3% more), the DTS:X sample without its WAV 0.2% less compressing
  (0.7% less to 0.1% more) and 5.3% less decompressing (7.2% less to 1.3% more). By the medians of
  15 runs interleaved with it and with format 245's build, three times on the host idle, every
  sample of the check list at 300 KB/s or more both ways: the least `dts_es.dtsc` without its WAV
  decompressing in each round, 306, 304 and 300 (format 254's build 315, 307 and 301, the same);
  `dts_es.dtsc` without its WAV 308, 304 and 312 compressing (format 254's 327, 322 and 317), the
  DTS:X sample without its WAV 338, 359 and 334 compressing and 353, 354 and 330 decompressing
  (format 254's 350, 355 and 330, and 353, 352 and 325).
  Not taken (the 12 test pieces' bytes against format 254's build): the table by classes rather than
  knots, up's under -2, -0.75, -0.15, 0.15, 0.75, 2 or more and |value| / se's under 1/4, 1/2, 1, 2,
  4, 8 or more: one table for every channel, 1037 smaller (`dtswavsample16.wav`'s piece 427 bigger),
  by the side and PMODE too, 1410 (291 bigger), the channel's own, 1547 (5 bigger); on that, no
  shift where up's class says no change or there is none, 1427; the shift only from |value| / se 1/2
  up, 1411; the z path's mixture with the fit's logistic about the value unmoved, 1375; the paths'
  prices (nw_dk, nw_dq and the mixture's bias) by the value unmoved, 1530, those and the spreads,
  1567, and nw_z too, 1571; the spreads alone by the value unmoved, 1613, taken. The z path's centre
  moved too, by such tables of its own in its scale's units, 1515; the z path's alone, 27 bigger. A
  learned factor on the fit's spread by the budget's pressure and kind (D.bp, D.bk), 2671 bigger; on
  the z path's scale so, 828 smaller; on the fit's spread by up's class, 808 smaller. On the classes
  with the spreads by the value unmoved (1613): at NW_CSE 0.003, 1564, at 0.0015, 1588; the tables
  by the ABITS' four classes (nw_akc()) too, 1556; interpolated in log2 |value| / se, 1725, and by
  the ABITS' classes too, 1515; a second table added, the channel's by the ABITS' classes and
  |value| / se's, 1545, interpolated, 1612 (at 0.0015, 1560); by ABITS 1-6 or more too, 1726 at
  0.002 and 1783 at 0.0025, by the ABITS' four classes in place of the transient's side, 1676 and
  1789; bilinear (this format's at 0.0025, 1855 before the code's cheaper form): by ABITS 1-6 or
  more too, 1878 at 0.0025 and 1907 at 0.003, 8 and 9 of the 12 pieces bigger and
  `dtswavsample16.wav`'s piece 117 and 142 smaller; by the ABITS' four classes in place of the side,
  1850; on format 254, the z path's scale by the subband's own recent surprises, on 8 of the pieces
  226-330 bytes bigger. On this format (against its own bytes, which against format 254's are the
  pieces' 1852 fewer, the corpus's 31 runs without their WAVs' 5180 fewer and `dtswavsample16.wav`'s
  4836 more): the fit taken where nw_dk is under -20, -5, 5 or 20 rather than 0, the pieces 339,
  135, 441 and 2768 bigger; the spreads' rule's NW_TH 0.97 or 1.03 times, 1 and 388 bigger. NW_CSE
  0.0007, 0.001 or 0.0015: the pieces 549, 351 and 180 bigger, the corpus 458, 679 and 613 smaller
  (`dtswavsample16.wav` 1346, 956 and 689 smaller, `padded.dtsc` 448, 229 and 71 bigger); a cell's
  rate the greater of NW_CSE and 0.5 / (n + 10), n its steps so far: at 0.0025, the pieces 162
  smaller and the corpus 412 bigger (the short samples 382), at 0.0007, 196 and 263 smaller (the
  short samples 390 bigger). Starts in place of 0 for nw_cs (the mean of the pieces' tables at their
  ends), nw_hl, nw_hd and nw_qb (theirs) and nw_bw (0.3), and the spreads the mean of a subband's
  first values (to its 64th; at 1/64 after it, as before), at NW_CSE 0.0007: the pieces 1636 smaller
  (each piece's tables from the other 11's, 1582), but the corpus 1512 bigger (Fire 644,
  `master_audio_7.1_24bit.dtsc` 680, the short samples 13-188 each, `dtswavsample16.wav` 1307
  smaller); nw_cs's starts alone, the corpus 1185 bigger (the short samples 1005), the spreads'
  means alone, 525 (Fire 472), the others' starts alone, 31. To win `dtswavsample16.wav` back:
  nw_dk's price by the value unmoved, the corpus 409 smaller (`dtswavsample16.wav` 192) and the
  pieces 45 bigger, nw_dq's too, 352 and 52, the mixture's bias too, 80 and 54; nw_rs, nw_z and
  nw_zx by the value unmoved, the corpus 81 bigger and the pieces 25 smaller; all those and the
  mixture's centre, 730 and 140 bigger; the value unmoved the centre coded about, the moved one the
  rest's, the corpus 6835 and the pieces 1843 bigger (`dtswavsample16.wav` 3333 smaller); the shift
  only under ABITS 4, 8, 12, 16 or 20, the corpus 5934, 4444 and 3582 bigger and 274 and 144
  smaller, the pieces 1840, 1420, 772, 156 and 33 bigger (`dtswavsample16.wav` 3365 and 1751
  smaller, 1696 bigger, 254 and 77 smaller: the shift where the ABITS are low moves the channel's
  scale's weights and smn's mixers for all of them).
  And the same output, sooner where the input is 256 KB or more (c's stream, d's compressed file):
  the run's mappings of 2 MB or more (its coroutine, its families' tables) are asked for in huge
  pages (madvise(), Linux's transparent huge pages, where the system's setting is `madvise`, as this
  host's, or `always`), which format 225's note didn't take for every run, so fewer of the model's
  reads miss the processor's caches of address translations: by 40 runs of format 256's build with
  them and without, `dts_es.dtsc` without its WAV 3.8% less time compressing (5.9% to 2.2% less) and
  4.8% less decompressing (5.8% to 3.0% less). It takes 104 MB at its peak rather than 53 (7576
  minor page faults rather than 12633), and with its WAV 91 MB rather than 22 compressing. A shorter
  run maps its pages as before (the check list's samples but `dts_es.dtsc`, the corpus's 19 short
  samples): zeroing bigger pages would cost it more than they save (the DTS:X sample without its WAV
  13 MB to 67, and 304 KB/s to 221 by format 225's note). By 60 runs paired with format 255's build,
  `dts_es.dtsc` without its WAV 3.3% less time compressing (4.5% to 1.6% less) and 2.3% less
  decompressing (4.8% to 0.9% less), with its WAV 1.2% less compressing (4.1% less to 1.3% more) and
  0.4% less decompressing (2.4% less to 2.3% more; its compressed input too short for them); the
  short samples the same, within 1.5% (the DTS:X sample without its WAV 0.1% less compressing, 4.1%
  less to 0.9% more, and 0.6% more decompressing, 0.6% less to 2.4% more; with its WAV 1.1% more
  compressing, 1.1% less to 3.4% more; FATE's X96 sample without its WAV the same compressing, 1.2%
  less to 5.3% more, and 1.5% less decompressing, 6.2% less to 2.4% more).
  Since format 256, the sign of code_index_nw()'s residual, where smn's mixers code it (either
  path's), is calibrated by the class of the residual's centre c (the fit's value or the z path's,
  rounded: nw_cx()) and the subband's PMODE: c 0; the residual's positive way (toward the value
  unrounded) pointing toward 0, from +-1 or from further; pointing away from 0, from +-1 or from
  further. Of the ten classes the first (c 0, no PMODE) goes by its kinds' own tables (FC_NW's kind
  7 of each dd class, scale's class and path), each other one by 48 tables of its own (FC_SXK:
  tc_fam.inc's fc_sx). And the residual's zero decision, its length's between 0 and 1 (where its
  bits so far are 0), goes by tables of its own in six classes, |c| 0, 1 or more by the PMODE
  (FC_ZXK, 240 each: the length's kinds 0-4 of each, fc_zx). By format 255's build on 6 of the test
  pieces (their 41 million decisions through smn dumped, the mixtures' probabilities before
  calibration), where the positive way points away from 0 the residual took it 51.6% of 1.66 million
  times, where smn's mixers said 49.7%; where it points toward 0, 52.0% of 1.94 million, where they
  said 53.3%; where c is 0, 55.2% of 2.29 million, where they said 54.7%: the values lie further
  from 0 than their centres say. The format's version is two bytes since: a 0 where format 255's
  byte was, then the version less 256 (coro.inc's dp_version(); a build before reads version 0, no
  format's, and refuses the stream). And every family's calibration tables (tc_fam.inc's fc_t) hold
  a bin's expected and made counts in 32 bits each since, in 2^-15 of a decision rather than in 64
  bits in 2^-18 (e's steps rounded to the nearest), and the decoder's cached ratios (fc_r) in 32
  bits, 65536 below the ratio as before (zeroed memory reads 1), both clamped to 2^31 - 1: an entry
  8 bytes, not 16; smn's tables 0.63 MB, not 1.26, its cached ratios 0.31 MB, not 0.63 (by format
  255's rates, the corpus's 31 runs without their WAVs and the 12 pieces the same sizes to the byte;
  by this format's, `3-1.dtsc` 1 byte bigger; the bytes differ). And smn learns faster: its mixers'
  rates 24, 24, 18 and 9, not 16, 15, 11 and 8 (the first's, lr; the second's and the third's in
  16ths of the first's, l2 16 and l3 12, not 15 and 11; the final's, lf 6, not 8), its counters'
  limits but the first's (A's) 4 times their patterns' (the patterns' multiplier 4: to 1020), the
  mantissa's (rT) 49, not 197. The faster rates help the 16-bit decodes most (by knobs on this
  format's build with format 255's rates, `dtswavsample16.wav` 3159 bytes smaller, `padded.dtsc`
  1476, Fire 457, `dtswavsample14.wav` 428) and `master_audio_7.1_24bit.dtsc` (416; the mantissa's
  limit 49 rather than 99, 175 of it); `96-24.dtsc` 17 bigger, `Master_Audio_5.0_96khz.dtsc` 8,
  `Master_Audio_7.1.dtsc` 5; of the pieces, the 16-bit decodes' 213 smaller, the others' 73 bigger
  (`96-24.dtsc`'s 32, `3-1.dtsc`'s 21, `master_audio_7.1_24bit.dtsc`'s 20). Without their WAVs the
  12 test pieces 7747859 bytes by format 255's build to 7746434 (1425 smaller, 0.018%: the sign's
  and the zero decision's classes 1285, the rates 140; `dtswavsample16.wav` 757, `padded.dtsc` 461,
  Fire 122, `open_bitrate.dtsc` 35; `3-1.dtsc` 36 bigger). Of the corpus's 36 WAV runs 35 are each 1
  byte bigger, the version's, and the DTS:X sample's with its heights in a file of their own 2
  bigger; its 31 runs without their WAVs 55805568 to 55779643 (25925 smaller, 0.046%: the classes
  19675, the rates 6250; `dtswavsample16.wav` 16653, `padded.dtsc` 5724, Fire 1037,
  `dtswavsample14.wav` 958, `master_audio_7.1_24bit.dtsc` 473, `ES_6.1_16bit.dtsc` 396,
  `open_bitrate.dtsc` 280; every other long one smaller too; the 19 short samples 199 smaller
  together, all but the DTS:X sample, 2 bigger). Callgrind: compressing `dts_es.dtsc` without its
  WAV 13349.7 million instructions by format 255's build to 13414.1 (0.48% more; 13384.5 by this
  format's build with the entries 16 bytes and format 255's rates) and decompressing it 13256.7 to
  13332.1 (0.57% more; 13294.5): 22 bytes of the test pieces a million instructions; without their
  WAVs the short samples 0.47% (FATE's XCH sample) to 0.85% more (the DTS:X sample decompressing),
  and 49 to 111 more minor page faults (smn's calibration tables 0.94 MB rather than 0.4; 1.9 MB
  with the entries 16 bytes, 140 to 247 more); with their WAVs 0.25% fewer (FATE's XCH sample
  compressing) to 0.65% more (the DTS:X sample decompressing), and up to 25 fewer minor page faults.
  By 60 runs paired with this format's build with the entries 16 bytes (with huge pages), the
  entries 8 bytes compress the DTS:X sample without its WAV 1.2% sooner (0.2% to 2.0% sooner) and
  decompress it 0.7% sooner (2.6% sooner to 0.1% later); `dts_es.dtsc` without its WAV 0.2% sooner
  compressing (2.3% sooner to 2.6% later), 0.3% decompressing (2.0% sooner to 0.4% later). By 60
  runs paired with format 255's build (with huge pages), every sample of the check list takes the
  same time but `dts_es.dtsc` without its WAV compressing, 1.7% more (0.4% to 3.1% more), and with
  their WAVs `dts_es.dtsc` decompressing, 1.0% less (2.0% to 0.2% less), and the DTS:X sample
  compressing, 1.0% less (1.6% to 0.4% less): `dts_es.dtsc` without its WAV 0.9% more decompressing
  (0.5% less to 3.6% more), the DTS:X sample without its WAV 0.8% more compressing (0.9% less to
  1.8% more) and 1.0% more decompressing (0.7% less to 2.8% more). By the medians of 15 runs
  interleaved with it and with format 245's build, three times on the host idle, every sample of the
  check list at 300 KB/s or more both ways: the least in the three rounds 305 (`dts_es.dtsc` without
  its WAV decompressing), 301 (the DTS:X sample without its WAV decompressing) and 318 (format 255's
  build's 302, 308 and 311); `dts_es.dtsc` without its WAV 320, 317 and 321 compressing and 305, 312
  and 318 decompressing (format 255's 309, 330 and 327, and 302, 324 and 327), the DTS:X sample
  without its WAV 314, 314 and 322 compressing and 307, 301 and 327 decompressing (format 255's 323,
  318 and 311, and 311, 308 and 336).
  Not taken (by knobs on format 255's build, without the version's byte; the corpus's 31 runs
  without their WAVs and the 12 test pieces, bytes smaller than by format 255's build): the sign by
  the three classes (c 0, toward 0, away), 14126 and 903; by them and sd (the transient's side and
  the PMODE), 15531 and 1136; by them and the PMODE, 15285 and 1114; by this format's five and sd,
  16395 and 1120 (by the five and the PMODE, this format's sign, 16195 and 1125); by sd alone, 355
  smaller and 14 bigger; every one of smn's kinds through its mixers by the three, 17133 and 378. On
  the sign by the three and sd: the length's kinds by the three too, 18065 and 663, by whether c is
  0, 18509 and 1087; the top bits' by the three, 16003 and 1086; every other kind through the mixers
  by the three, 18541 and 612. On this format's sign: the length's second and third levels by
  whether c is 0, 18573 and 1145, by |c|'s three classes, 18810 and 1019; every level by whether c
  is 0, 19176 and 1072, by |c|'s classes, 19427 and 862; the zero decision by whether c is 0, 18676
  and 1292, by |c|'s classes (c 0 by the level's kinds), 18819 and 1274, by them and the PMODE so,
  19021 and 1276, by |c| 0, 1, 2 or more, 18784 and 1247; every length decision whose bits so far
  are 0 by |c|'s classes, 19645 and 1015; the sign's classes by whether toward 0 lands on 0 (the
  magnitude |c|) in place of whether c is +-1, 18234 and 1218, with every length decision on 0s so,
  19059 and 959. By a replay of the dumped decisions through format 255's calibration (6 of the
  pieces, 3994502 bytes of smn's), the sign by the three classes, 777 smaller, and by each of them
  and a second variable: sd, 903, the PMODE, 882, the side of x21 (the outside prediction's
  stretch), 830, the budget's kind (bk), 790, hw, 789, tr, 786, xp, 777, wn, 767, pk, 742, nr, 735,
  cs, 729, bp, 727; format 255's shift's knot, 682, up's class, 568; the decisions by the outside
  prediction alone (FC_PRP's kinds, not the mantissa's) by the three classes, 38 bigger, by them and
  sd, 77; the mantissa's, 41 and 99; every length decision by whether c is 0, 80 smaller, its first
  level's alone 22 bigger, its second's 78 smaller, its third's 32, its fourth's 8 bigger. On this
  format's decisions (6 of the pieces' dumped, with the neighbours' coded residuals), replayed: the
  sign's classes and the zero decision's split further by a neighbour's coded residual in 16 classes
  (the subband below's at the place, before it or after it, the channel before's at the place, the
  subband's own at the place before; with the parity too, 32; by three classes, 3), by the other
  path's centre or by the shift, by the ABITS, the joint index or the channel: every one 17 to 1244
  bytes bigger (of 2656052 of smn's). For smn's adaptation (by knobs on this format's build with
  format 255's rates; the corpus's 12 long runs without their WAVs, its 19 short ones and the 12
  pieces, bytes smaller than by those rates, or bigger where said): every mixer's rate 15% faster,
  2298, 73 and 97; 30%, 3647, 128 and 93; 50%, 4260 and 194, the pieces 32 bigger; 13% slower, the
  long runs 3372 bigger, 25%, 8888; one mixer's 30% faster, the first's, 728 and 53 (the long runs
  and the pieces), the second's, 1557 and 96, the third's, 1028 and 44, the final's, 853 smaller and
  68 bigger; the counters' limits, A's too, twice their patterns', 808 and 60, 4 times, 1066 and 75,
  8 times, 528 and 32, but A's 4 times, 1393, 0 and 69; A's alone 4 times, 289 and 17 bigger, half,
  21 bigger; the mantissa's 4 times, 195 bigger (the long runs), half, 157 smaller; the boosts (mb,
  the others by it) half, 1382 bigger, twice, 1294 and 186 smaller, 19 bigger, 3 times, 1908
  smaller, 210 bigger, 4 times, 1898 smaller, 492 bigger; the calibration's halving at 131072
  decisions, 57 bigger (the long runs), at 262144, 102 bigger, at 32768, 53 smaller, at 16384, 49
  smaller and 16 bigger. With the counters' limits but A's 4 times and the mantissa's 99: the rates
  22, 20, 15 and 8, 4677, 136 and 224; 22, 22, 16 and 8, 5015, 156 and 231; 22, 22, 16 and 9, 5479,
  163 and 187; 24, 22, 16 and 9, 5478, 169 and 175; 24, 24, 18 and 9, this format's, 5886, 196 and
  145, the mantissa's 49 too (this format's), 6055, 196 and 140; 24, 27, 21 and 9, 6174, 231 and
  103; 24, 24, 18 and 10, 6080, 199 and 109; 26, 26, 19 and 9, 5936, 218 and 125: the faster, the
  smaller the long runs (the 16-bit decodes'), but the other streams' pieces bigger. On this
  format's rates (by knobs, the counters' limits as this format's), spread: 24, 30, 18 and 9, the
  long runs 111 bytes smaller, the short ones 25, the pieces 62 bigger; 20, 32, 18 and 9, 167 and 19
  smaller, 77 bigger; 24, 40, 18 and 9, 144 bigger, 45 smaller, 240 bigger; 24, 24, 14 and 9, 626
  and 29 bigger, 7 smaller; 24, 32, 14 and 9, 500 bigger, 8 smaller, 72 bigger; 24, 36, 12 and 9,
  1044 bigger, the same, 165 bigger. On this format's build (by knobs): smn's counters' margins but
  A's 3/4 of their patterns', the long runs 185 bytes smaller, the short ones 74, the pieces 118
  bigger; half, 815 bigger, 149 smaller, 368 bigger; 1.5 times, 1683, 80 and 10 bigger; A's half,
  265 bigger, 16 smaller, 47 bigger, twice, 368 and 28 bigger, 20 smaller. On every family but smn
  (by knobs on this format's build): the counters' limits but A's twice their patterns', the long
  runs 193 bytes bigger, the short ones 65, the pieces 20; 4 times, 931, 135 and 119 bigger, A's
  too, 1611, 351 and 187; the mixers' rates 30% faster, 706 bigger, 18 smaller and 67 bigger, 23%
  slower, 539, 129 and 134 bigger.
  And the same output, sooner decompressing, by fewer branches on values just decoded, which the
  processor guesses wrong: code_index_nw()'s interval's ends (pa and pz, na and nz) in two pairs,
  each decision's midpoint stored at the end its bit moves, the bit an index, not by a branch on it;
  the range decoder's bytes, 0 to 3 by the range, from one load of 4 where the input's buffer holds
  4 more, not by a loop of get()'s; and other branches on decoded values made selects
  (code_index_nw()'s sign, nw_r1's magnitude, nw_pk's peak, fc_zx's class, D.m1's and D.m2's, rlo's
  and rhi's, svar()'s, step_for()'s table and Lg2Tab's steps). By callgrind's simulated branch
  predictor the DTS:X sample without its WAV 15% fewer mispredicted decompressing (258.6 thousand to
  221.0) and 11% fewer compressing (272.1 to 243.0), for 1.0% more instructions decompressing (80.70
  million to 81.50) and 0.26% more compressing (81.67 to 81.88). By 400 runs paired with format
  256's build, the DTS:X sample without its WAV 1.7% less time decompressing (2.0% to 1.3% less) and
  1.2% compressing (1.8% to 0.5% less); by 400 more each, decompressing it, the ends alone 0.8% less
  (1.3% to 0.1% less), the loads on them 0.6% more (1.2% to 0.3%) and the selects on both 0.5% more
  (1.2% to 0.04%). By 60 runs paired, the DTS:X sample with its WAV 1.1% less decompressing (1.8% to
  0.6% less) and 0.2% compressing (0.7% less to 0.4% more); FATE's XCH sample without its WAV 0.7%
  less decompressing (1.1% to 0.5% less) and 0.3% compressing (0.6% to 0.0% less), with it 1.2% more
  decompressing (1.1% less to 4.3% more) and 0.1% compressing (0.8% less to 1.1% more); FATE's X96
  sample without its WAV 0.3% less decompressing (1.3% less to 0.9% more) and 0.6% compressing (1.4%
  to 0.2% less), with it 0.8% more decompressing (1.5% less to 1.6% more) and 0.9% compressing (0.1%
  less to 1.7% more; by 200 more, 0.5%, 0.1% less to 0.8% more); `dts_es.dtsc` without its WAV 0.1%
  less decompressing (1.2% less to 1.0% more) and 0.5% more compressing (0.8% less to 1.5% more; by
  200 more, 0.6% less, 0.9% less to 0.03% more), with it 0.2% more decompressing (0.6% less to 0.6%
  more) and 0.6% compressing (0.03% to 1.4% more; by 200 more, 0.1% less, 0.6% less to 0.4% more).
  By those runs' medians every test of the check list at 314 KB/s or more (format 256's build's, 317
  or more): the DTS:X sample without its WAV 327 compressing and 339 decompressing (format 256's 322
  and 332), `dts_es.dtsc` without its WAV 324 and 314 (329 and 317).
  Since format 257, every family whose patterns give APM 2 a share of the final probability (bw
  under 16: at level 9 12 of the 21, smn's, scn's, vpn's and abn's of the five without the WAV)
  learns that share, each node's, from bw's: tc_fam.inc's fc_bwl, the node's offset from bw's share
  in 2^-24 of the whole, stepped after each decision along the gradient of the squared error, (t -
  p)(pm - pa) FC_BWL_RATE 2^-12 of the whole (FC_BWL_RATE 128; t 1 where the decision went 0, else
  0, p the probability coded, pm the mixers' and pa APM 2's), rounded to the nearest, the share kept
  within 0 and 1; the probability pa + w (pm - pa), w the mixers' share in 2^-16. And smn's patterns
  are retuned for it: bw 12, not 14 (APM 2's share at the start 4/16, not 2/16), and its first three
  mixers' initial weights (wp, wq and wo, in 256ths) a counter's adaptive probability's 8, not 4,
  its fast one's 12, not 6, the outside prediction's 200, not 243; and scn's bw 11, not 13, abn's
  12, not 13, and vpn's 13, not 16 (its APM 2 read and trained since). Without their WAVs the 12
  test pieces 7746434 bytes by format 256's build to 7745735 (699 smaller, 0.009%:
  `dtswavsample14.wav` 203, `padded.dtsc` 135, `dtswavsample16.wav` 91, Fire 73, `ES_6.1_16bit.dtsc`
  44, `open_bitrate.dtsc` 38, `96-24.dtsc` 27, `Master_Audio_5.0_96khz.dtsc` 24,
  `Master_Audio_7.1.dtsc` and `master_audio_7.1_24bit.dtsc` 21 each, `3-1.dtsc` 15, `dts_es.dtsc`
  7). The corpus's 36 WAV runs 273015 bytes to 272927 (88 smaller: `dtswavsample16.wav` with its
  24-bit decode 38, `open_bitrate.dtsc` with its 16-bit decode 24, `padded.dts` and `padded.dtsc` 13
  each; 7 others 1 or 2 smaller, 4 others 1 bigger and the DTS:X sample's with its heights in a file
  of their own 5 bigger, the other 20 the same), its 31 runs without their WAVs 55779643 to 55772108
  (7535 smaller, 0.014%: `dtswavsample16.wav` 2241, `padded.dtsc` 2002, `dtswavsample14.wav` 1258,
  Fire 486, `ES_6.1_16bit.dtsc` 391, `master_audio_7.1_24bit.dtsc` 287, `open_bitrate.dtsc` 242,
  `3-1.dtsc` 171, `96-24.dtsc` 95, `Master_Audio_5.0_96khz.dtsc` 68, `Master_Audio_7.1.dtsc` 65,
  `dts_es.dtsc` 7; the 19 short samples 222 smaller together, all but the DTS:X sample, 5 bigger).
  By knobs on this format's build (the corpus's 31 runs without their WAVs and the 12 pieces, bytes
  smaller than by format 256's build): smn's patterns alone, the shares fixed, 4513 and 190 (its bw
  12 alone, 3644 and 121); scn's, vpn's and abn's bw too, 4835 and 237; on those the shares learned,
  this format, 7535 and 699 (2700 and 462 more: `padded.dtsc` 809 and `dtswavsample16.wav` 607 of
  the corpus's, `dtswavsample14.wav` 107 and Fire 88 of the pieces'); the shares learned on format
  256's patterns, 6519 and 650 (this format's patterns 1016 and 49 more on them). The step 64, the
  corpus's runs 37 bytes bigger and the pieces 47 than by 128 (by knobs with sdn's share too, bw
  14); 256, 130 and 7 bigger; 32, 117 and 83. Callgrind: compressing `dts_es.dtsc` without its WAV
  13435.8 million instructions by format 256's build to 13485.3 (0.37% more; 13530.6 as first
  written, the share clipped in the blend and its step in 64 bits) and decompressing it 13423.7 to
  13481.9 (0.43% more; 13522.5): 14 bytes of the test pieces a million instructions; without their
  WAVs the short samples 0.54% (FATE's XCH sample compressing) to 0.84% more (the DTS:X sample
  decompressing), and 12 to 25 more minor page faults (vpn's APM 2 in use); with their WAVs 0.07%
  (FATE's XCH sample compressing) to 0.61% more (the DTS:X sample decompressing), and 1 to 24 more.
  By 60 runs paired with format 256's build (with huge pages), every sample of the check list takes
  the same time but the DTS:X sample without its WAV decompressing, 1.2% more (0.2% to 2.0% more),
  and with its WAV compressing, 1.0% less (0.6% to 1.3% less); `dts_es.dtsc` without its WAV 2.4%
  more compressing (0.3% less to 3.9% more) and 0.6% more decompressing (0.7% less to 2.7% more),
  the DTS:X sample without its WAV 0.7% more compressing (0.7% less to 1.1% more). By the medians of
  15 runs interleaved with it and with format 245's build, three times on the host idle, every
  sample of the check list at 300 KB/s or more both ways: the least in the three rounds 319
  (`dts_es.dtsc` without its WAV decompressing), 334 (the same) and 307 (it compressing; format
  256's build's 331, 337 and 314); `dts_es.dtsc` without its WAV 332, 335 and 307 compressing and
  319, 334 and 312 decompressing (format 256's 331, 338 and 315, and 337, 337 and 314), the DTS:X
  sample without its WAV 357, 361 and 326 compressing and 336, 356 and 325 decompressing (format
  256's 365, 365 and 329, and 339, 355 and 337).
  Not taken (by knobs; the corpus's 31 runs without their WAVs and the 12 pieces, bytes smaller, or
  bigger where said): on this format's build, sdn's share too (bw 14, not 16), the corpus's runs 4
  bytes bigger and the pieces 4 smaller (with the shares fixed, 15 and 4 smaller), for 16.7 million
  more instructions compressing `dts_es.dtsc` without its WAV (by the experiment's build; vpn's, 2.0
  million); smn's APM 2 by 30 buckets (qf), not 38, 1688 and 19 bigger; its final mixer's rate (lf)
  8, not 6, 241 smaller and 147 bigger, 4, 3009 and 32 bigger; its bw 13, 5 and 27 smaller, 11, 27
  and 36 bigger; the calibration's bins halved at 32768 decisions, not 65536, 46 smaller and 1
  bigger, at 16384, 28 smaller and 15 bigger; the cap's at 16384, 175 and 3 bigger; the bins' priors
  under 6 FC_S 2, not 1, 171 and 25 bigger, from there 4, not 8, 54 and 201 bigger, 16, 245 bigger
  and 58 smaller; the share blending the stretches of pm and pa (sm and sa, in nats), not their
  probabilities, its step by the log loss's gradient, (t - p)(sm - sa) times a rate 2^-16 of the
  whole, at the rate 128, 1 and 148 bigger, 512, 104 smaller and 95 bigger, 2048, 478 and 274
  bigger; by the squared error's, (t - p) p (1 - p)(sm - sa) so, at 1024, 59 smaller and 127 bigger.
  On this format's build with sdn's share too, a third APM (on APM 1's rows, the s context's, by the
  final mixer's stretch) blended with APM 2 by a learned share of its own: smn's (24 buckets, its
  share from 8/16), 414 smaller and 79 bigger; by 12 buckets, 72 smaller and 137 bigger; its share
  from 4/16, 598 and 24 smaller; every family's, 960 and 29 smaller, for a third APM's read and
  update at every decision. On format 256's build with smn's patterns retuned, smn's share alone
  learned (against its fixed share, bw 12): each node's at the step 2, 1431 and 70 smaller; 8, 2021
  and 198; 32, 2300 and 296; 64, 2311 and 310; 128, 2308 and 334; 256, 2150 and 313; one share for
  the family, at 8, 1760 and 204; by node and the side of the mixers' stretch, at 32, 2417 and 270,
  by node and its size in classes, 2601 and 257; the step by the log loss's gradient (over p (1 -
  p)), at 8, 1169 and 89, at 32, 1699 and 205; from bw 14 at 8, 1861 and 232; from bw 10 at 32, 2157
  and 119, from bw 13, 2313 and 327; every family's share at 32, 2646 and 390. With smn's share
  fixed, on format 256's build with its bw 12 and the initial weights: bw 11, 870 smaller and 194
  bigger, 13, 1505 bigger and 43 smaller; wo 180, 39 smaller and 60 bigger, 220, 197 bigger and 4
  smaller; wq 16, 39 and 64 bigger, 24, 296 and 308; wp 12, 54 smaller and 3 bigger, 16, 52 smaller
  and 37 bigger; mixer 3's rate (l3) 15 in 16ths of the first's, not 12, 209 smaller and 13 bigger;
  the first's (lr) 26, not 24, 4 smaller and 13 bigger; APM 2 by 27 buckets, 1291 and 59 bigger.
  Since format 258, the subband samples of a channel the WAV doesn't bind are predicted from as far
  as 172 seconds back (`loops.inc`): music made of repeated samples or loops repeats, exact to a
  fraction of a sample, what the model's fits leave of it. Each such sample's error, in the scale of
  the logistic it is coded under (within 6), is a slot of its channel's subband; a channel's 32
  subbands by 8 slots are made audio by the filter bank's transpose (its prototype's middle 256
  taps), and its last 2^23 samples (175 s at 48 kHz) are kept, 8 bits each, less 0.75 of what the
  prediction below took out of them. What the errors now do is searched for in it, the correlations
  of all the channels summed, against as many samples' energy: every 16 groups of 8 slots (85 ms;
  1.5, 2 and 3 times that with 3, 2 and 1 channels; 4 times as long while the prediction saves under
  0.1% of the errors' energy) the last 1024 samples at the half rate over the last 240000 (5 s), by
  transforms of 4096 points, and every 32 groups the last 4096 over all of the past but its last
  2^17 samples, by 16384 points, 4 pairs of blocks summed. The peaks (16 and 8, more than 200
  samples apart) are placed to the sample at the full rate over 3 windows (4) of 2048, and up to 3
  (5) of them past 0.06 (0.05) of the energy go into each channel's pool of lags, 12 at most, and
  into a memory of the last 64 found, which each channel tries again every 8 groups, with the sums
  and differences of its 4 most evident ones; every 16 groups its 2 most evident ones are tried from
  the other channels' pasts too, and the lags between channels up to 4000 samples come from their
  cross spectra.
  A lag's audio is taken into subbands again, and there each subband of 8 slots has two ridge
  regressions of the errors on its channel's lags: a fast one, its sums kept 0.55 a group, with the
  2 subbands either side and 1.25 times this group's sums of the 6 below it, and a slow one, kept
  0.96, its own subband's; the two are blended by learned shares and shrunk by the correlation their
  class (of 8, by what they explained lately) has had. That moves the logistic's centre, on the fit
  path and the z path both, and its scale by a learned factor (by the class and by 12 levels of the
  lagged audio against the scale).
  Smn's share of APM 2 (format 257) is learned by node and by the class of the outside prediction's
  stretch (fc_bc: 4 zp + fsc, 8 of them), its step 2^-5, the other families' 2^-3 (FC_BWL_SH; 128
  before, 512 now in the units of format 257's note); smn's APM 2 has 52 buckets, not 38, its bw 13,
  and its APM 1 counts to 8191 (CM_APM_CTOP).
  And its speed is bought back in the fits of the samples, for slightly other values: the short
  fits' sums are held back up to 4 blocks of 16 samples and added together (nw_put(), nw_grow(),
  nw_flush_f()), their samples kept as floats; the NLMS cascade works 4 doubles at a time; nw_lg()
  has 16 knots a unit, not 64; the bit budget's prices are summed over 8 or 16 cells of the
  magnitude, 8 floats at a time (nw_bud()); llround() is made inline.
  Without their WAVs the 12 test pieces 7745735 bytes by format 257's build to 7696867 (48868
  smaller, 0.63%: `master_audio_7.1_24bit.dtsc` 15190, 2.9%, `dtswavsample16.wav` 8950, 0.5%,
  `ES_6.1_16bit.dtsc` 7078, 1.2%, Fire 6717, 1.2%, `dtswavsample14.wav` 5382, 0.6%, `padded.dtsc`
  2439, `96-24.dtsc` 1603, `dts_es.dtsc` 700, `Master_Audio_5.0_96khz.dtsc` 425,
  `Master_Audio_7.1.dtsc` 346, `3-1.dtsc` 60; `open_bitrate.dtsc` 22 bigger). The corpus's 31 runs
  without their WAVs 55772108 to 54866082 (906026 smaller, 1.62%: `dtswavsample16.wav` 572827, 2.0%,
  Fire 129245, 5.3%, `ES_6.1_16bit.dtsc` 74845, 2.4%, `dtswavsample14.wav` 55705, 1.1%,
  `master_audio_7.1_24bit.dtsc` 39227, 2.8%, `padded.dtsc` 24854, 0.3%, `96-24.dtsc` 4282, 0.4%,
  `Master_Audio_5.0_96khz.dtsc` 1288, `Master_Audio_7.1.dtsc` 1160, `3-1.dtsc` 1086,
  `open_bitrate.dtsc` 823, `dts_es.dtsc` 700; the 19 short samples 18 bigger together); its 36 WAV
  runs 272927 to 272949.
  By parts, against format 257's build (the corpus's 31 runs without their WAVs and the 12 pieces,
  bytes smaller): the shares, APM 2 and APM 1 alone, 2290 and 78; the predictor on them, as first
  written (16 far candidates, the prototype's 512 taps, its past in floats), 904456 and 48222 more;
  as it is now, on the fits as they were, 896722 and 47778; with the fits' speed-ups, this format,
  903736 and 48790.
  Callgrind: compressing `dts_es.dtsc` without its WAV 13485.3 million instructions by format 257's
  build to 12229.8 (9.3% fewer; the predictor 270 million of them, where its lags save little) and
  decompressing it 13481.9 to 12241.7 (9.2% fewer); compressing the DTS:X sample without its WAV
  82.4 to 72.8, FATE's XCH sample 131.2 to 129.7, the X96 sample 229.0 to 227.1, and with their WAVs
  the three the same within 0.1%. Memory (the greatest resident set): `dts_es.dtsc` 155 MB
  compressing and 145 decompressing (105 and 108 before), `master_audio_7.1_24bit.dtsc` 170 and 163
  (133 and 128), Fire 139 and 134 (94 and 80), `dtswavsample16.wav`, 272 s of 6 channels, 194
  compressing (121), a short sample 14 to 20 (13 to 19): the past's audio is 8 MB a channel, the
  searches' spectra and energies 4 MB, where a stream lasts 175 s, both mapped as they are written.
  The coroutine's stack where it yields is 18 KB at most of the 64 it has. Built by Clang 18, the
  same files.
  By 60 runs paired with format 257's build (with huge pages; the host slowed by its other guests,
  format 257's build at 273 KB/s on `dts_es.dtsc` without its WAV compressing): `dts_es.dtsc`
  without its WAV 5.9% less time compressing (3.7% to 7.7% less) and 7.0% less decompressing (5.6%
  to 9.7%), the DTS:X sample without its WAV 7.6% (6.3% to 9.4%) and 6.5% (4.5% to 8.8%), with it
  the same compressing (2.7% less to 0.4% more); FATE's XCH sample without its WAV the same
  compressing (1.9% less to 2.8% more), with it 2.6% less (1.1% to 4.2%); the X96 sample without its
  WAV the same both ways (0.7% less to 4.9% more compressing, 1.5% less to 3.2% more decompressing),
  with it 1.9% less compressing (0.1% to 2.9%) and the same decompressing; `dts_es.dtsc` with its
  WAV the same both ways. The check list's medians by an idle host, the builds of formats 245 and
  258 to 261 in turn 15 times a round, three rounds, the middle one of the rounds' medians, in KB/s
  compressing and decompressing: `dts_es.dtsc` without its WAV 374 and 368, with it 761 and 859; the
  DTS:X sample 336 and 335, with its WAV 319 and 373; FATE's XCH sample 384 and 388, 325 and 362;
  the X96 sample 480 and 485, 341 and 376. The least of any round 318.
  Not taken: by an estimator that runs the predictor alone over the errors and scales of eight
  pieces (Fire, `ES_6.1_16bit.dtsc`, `dtswavsample14.wav`, `dtswavsample16.wav`,
  `master_audio_7.1_24bit.dtsc`, `96-24.dtsc`, `3-1.dtsc` and `dts_es.dtsc`), the bytes it saves of
  their samples' (the predictor as first written 380831; with 8 far candidates 381040, with 256 taps
  379204, both this format's): the slow fit without the 6 subbands under its own 378904, solved
  every 2nd group 379467, every 4th, 375382, every 8th, 376305; the fast fit with the 8 most evident
  lags alone 376795, 6, 370863, 4, 363494; the slow one with 8, 376913, 6, 374100; the near search's
  reach 120000 samples 377402, 60000, 375027, 30000, 373398; every 24 groups 376382, every 32,
  374970; with 8 candidates 378998, 12, 378379; over 2 windows 378732; the far search every 16
  groups 380462, every 64, 372788; the memory tried every 16 groups 379382, of 32 lags 377903, over
  one window 378263; the cross spectra of every 2nd pair of channels at a time 374657, every 3rd,
  372740; no lags between channels 256562. By the lags a channel has at most, 8, 360378, 10, 366694,
  12, 370670 (this format's), 16, 375363, and on four of the streams whole 729123, 735656, 738849
  and 741604. Earlier forms, on the same eight: one fit a subband, by its loops alone, 212345 (its
  ridge 32, 100 and 300 206370, 207309 and 207753 in the form before; its sums kept 0.65 a group,
  not 0.7, 213371, 0.75, 210765, 0.8, 207723; with 1 subband either side 212822, 3, 210834; 4
  classes 210635, 8, 212934; the lagged audio's level in the scale's factor 217425, kept; solved
  again within the group, every 4 slots 219152, every slot 220658, not kept for their time; solved
  for every 2nd subband alone 211422, every 3rd, 207177; each channel searched by itself 228174, for
  the time of all the channels' transforms; the peaks checked over 2048 samples 218742; the near
  search every 192 slots 214950, every 256, 212814; at a quarter of the rate 212611); with the lags
  between channels 289267; pools of 4, 5, 6, 7 and 8 lags 283405, 296977, 303391, 305734 and 311928;
  the errors in the samples' own units, not their scales', 290645; the fit's sums with a slower
  memory's added 323723, two fits blended 329911, tuned 333328; the fast fit drawn to the slow one's
  weights, not to 0, 333731 at best. On the four streams whole: a reach of 10 s 353337; the lags to
  173 s searched exhaustively 682823, by this format's far search 730013, over the last 8192 samples
  735391, every 64 groups 717972; what the lags predicted as audio of its own in the pool 743400,
  and by the share of it kept out of the past, 0.85, 0.75 (this format's) and 0.65, 741443, 743987
  and 744952. The corrected and the uncorrected logistics mixed, 487 to 1402 more of them, for twice
  the prices. The same lags for the scale factors: 9.5% of `dtswavsample16.wav`'s samples make 70%
  of what it saves, so at most 40 KB of its 1.4 MB of them.
  Not taken, by the 12 pieces or six of them: the predictor turned off by subband where it doesn't
  pay, 746277 of 756438 on the four long streams, for 0.4% of the time of `dts_es.dtsc`; the
  budget's cells spaced evenly 2879401 bytes, in v^2, 2879501, by the 0.7th power, 2879371, 24 of
  them 2879265, 30, 2879236, 8, 2879977 (this format's 2879391; the prices of the pieces themselves,
  as before, 2879592). APM 2's share by smn's node and the class alone, 667 smaller (the corpus's
  runs) and 22 (the pieces) than format 257's, the other families' step 2^-3, 93 and 34, smn's APM 1
  to 8191, 393 and 9; the share's class by dd too 65 bigger and 2 smaller; two of the mixers' inputs
  into the last one 4781, 6234 and 10675 bigger; bw 12 or 14, the step 2^-2, 2^-4 or 2^-6, APM 2's
  counts to 4095, 1755 bigger, to 8191, 4485. (Those screened with more buckets than the build had
  read past their table; they were screened again.)
  Since format 259, the subband samples of a channel the WAV doesn't bind are also predicted by a
  long adaptive filter (`echo.inc`): what the errors of a subband, and those of the other channels
  there, leave of themselves over the next third of a second, as rooms' reverberation and held notes
  do. A subband's errors, as the model's fits leave them (before the lags of format 258 or the
  filter correct them, and within 8 of the logistic's scale), are kept as 16-bit integers, over the
  square root of that scale. The filter of each channel's subband has 512 lags of the subband in
  every channel (the channels coded before it from the sample at hand back, the others from the one
  before) and 32 of the subbands either side; its weights are 16-bit integers too, and learn by
  normalized least mean squares, their steps smaller the longer the lag (over 1 + the lag / 128, /
  64 for the other channels, / 16 for the subbands beside), 0.4 of each in proportion to the energy
  its neighbouring weights have come to. The part of the nearest 64 lags is made at every group of 8
  slots, and at each sample that of the group's samples before it; the part of the other 448 in
  blocks of 64 slots by transforms of 128 (overlap-save, 7 parts of 64 lags, 8 subbands at once):
  their weights, most of the filter's memory, are read once every 64 slots, not every 8, and are on
  their way from the memory while the groups before are coded. Each source's part is shrunk by the
  share it has explained lately, 0 to 1, and the far part by the frequency too. The prediction, with
  that of format 258's lags, moves the logistic's centre on the fit path and the z path both; the
  filter then learns from the sample's error less the lags' part. It starts once there are 128 slots
  of errors, its far part once there are 256, and takes only the channels that have any: from a
  stream's start on, its memory's first touch had made a stream of a few frames a fifth slower.
  The time that takes is won back in the least squares fits (`fit.inc`): their sums and their
  factorizations are in floats, not doubles, the samples' products in 16-bit integers, two samples
  to an addition, each regressor's values in these samples in a unit of its own, the right hand
  sides by the same integers; every fit's samples are held till its sums take them; and the ridge
  has, beside its share of the mean of the diagonal, 1e-6 of each regressor's own sum, 16, 256 and
  4096 times that where the factorization fails.
  And the ADPCM predictors of such channels (the PVQ indexes) are coded by a learned model of the
  code book's entries (`pvmix.inc`), not by ranks: a softmax over the 64 blocks' codewords, as the
  encoders search them, then one over the block's 64 entries, of 18 numbers of each entry: the logs
  of the errors it would leave as a predictor of the subband's last 64 decoded values, weighed 0.85
  a sample back and by their autocorrelation; its distances from those values' own best
  coefficients, from the channel before's predictor, from the subband's last one and from that of
  the channel before the last, plainly and in the autocorrelation's metric, and from the
  coefficients the first and the last of those would have were they as far off the values' best ones
  as in their own channels; the logs of how often it has been the predictor, in the stream and in
  the subband; and whether it is one of those three. The weights learn as the stream goes (Adagrad,
  by steps of 0.2), a set for each stage and for which of the first two predictors there are. X96's
  predictors too. The family vpn, which coded the ranks, is gone: twenty families.
  Without their WAVs the 12 test pieces 7696867 bytes by format 258's build to 7673514 (0.30% less):
  `master_audio_7.1_24bit.dtsc`'s second one 1.01%, Fire's 0.54%, `96-24.dtsc`'s 0.53%,
  `dtswavsample16.wav`'s 0.38%, `dtswavsample14.wav`'s 0.24%, `ES_6.1_16bit.dtsc`'s 0.22%,
  `3-1.dtsc`'s 0.20%, the other five 0.01% to 0.14%. The corpus's 31 runs without their WAVs
  54866082 to 54599586 (0.49% less): `master_audio_7.1_24bit.dtsc` 1.02%, `dtswavsample14.wav`
  0.93%, `96-24.dtsc` 0.62%, `dtswavsample16.wav` 0.57%, `ES_6.1_16bit.dtsc` 0.36%; the samples of a
  fraction of a second, whose streams end before the filter has learned anything, 9 bytes smaller to
  24 bigger (`xxch_71_24_48_2046.dtsc`, 4812 to 4836). Its 36 WAV runs 272949 to 272946.
  By parts, on six pieces without their WAVs (`dts_es.dtsc`, `ES_6.1_16bit.dtsc`,
  `master_audio_7.1_24bit.dtsc`, `3-1.dtsc`, Fire and `open_bitrate.dtsc`), 2879391 bytes by format
  258: the filter 2870030, on the fits in floats and with the ridge 2869931, with the predictors'
  model 2868231, with the filter's start as it is 2868648 (`dtsx_7.1.4_24bit.dtsc`, 2 frames, by it
  1882 pages of memory touched the first time, not 3372, and 2095 by format 258;
  `x96_51_24_96_1509.dtsc` 3201, not 4926, and 3207). On eight pieces (`dtswavsample16.wav`,
  `padded.dtsc`, `dtswavsample14.wav`, `ES_6.1_16bit.dtsc`, Fire, `master_audio_7.1_24bit.dtsc`,
  `3-1.dtsc` and `96-24.dtsc`) the model takes the side information from 157365 bytes to 153906 (the
  PVQ indexes were 48 KB of it).
  And one repair: a damaged stream's LFE scale factor may be past its table's end, where the model's
  value of the LFE, divided by it, was infinite; it is 0 there now. Every other output is as it
  would be without that.
  Compressing `dts_es.dtsc` without its WAV takes 11.99 billion instructions by callgrind (12.23 by
  format 258), decompressing 12.00. `dtswavsample16.wav` without its WAV, 272 seconds, takes 195 MB
  of memory compressing and 189 decompressing (200 and 186 by format 258). The coroutine's stack is
  28841 bytes at its yields at most (18393 by format 258), of the 65560 it has.
  By 60 runs paired with format 258's build, compressing `dts_es.dtsc` without its WAV takes 0.6%
  more time (its 90% interval 3.8% less to 2.4% more), decompressing it 2.8% more (1.0% to 3.9%
  more); the DTS:X sample without its WAV 4.4% less compressing and 3.7% less decompressing, FATE's
  7-frame XCH sample 3.3% less compressing, `x96_51_24_96_1509.dtsc` 2.4% and 2.6% less (their pages
  of memory: before the filter's start was put off they took 17% to 21% more); with their WAVs the
  four of them 1.2% less to 0.6% more. `padded.dtsc` without its WAV, 72 seconds, by 3 pairs, no
  slower. The host was busy: in those runs format 258's build made 296 KB/s of `dts_es.dtsc`, where
  by an idle one it makes 374. The check list's medians by an idle host, taken as format 258's:
  `dts_es.dtsc` without its WAV 369 and 372, with it 760 and 868; the DTS:X sample 351 and 352, 322
  and 374; FATE's XCH sample 396 and 399, 325 and 367; the X96 sample 491 and 499, 339 and 375. The
  least of any round 321.
  Not taken: by an estimator that runs the filter alone over the errors, the scales and the lags'
  parts of eight pieces (Fire, `ES_6.1_16bit.dtsc`, `dtswavsample14.wav`, `dtswavsample16.wav`,
  `master_audio_7.1_24bit.dtsc`, `96-24.dtsc`, `3-1.dtsc` and `dts_es.dtsc`), the bytes it saves of
  their samples' beyond the lags' savings. The filter wholly in time, in 16-bit integers, 99694 (in
  floats 102131): with 128 lags 75074, 256, 92857, 1024, 101276; the first 8, 32, 64, 128 and 256
  lags skipped 27345, 26261, 22159, 16414 and 10535 (of 29894 with the channel's own alone); its own
  channel alone 32842 at best, with one other channel's 64 lags 38801, two 45150, four 54633, six
  56042; four with 256 lags 67449, six 68148; the errors kept in the samples' own units 60143, by
  the power 0.25, 0.4, 0.6 and 0.7 of the scale, not 0.5, 78116, 84491, 84518 and 82030 (of 84393 to
  85706 by its normalization); the sources' shares by the scale's class too 59692 to 84594 of them;
  the corrected errors as the filter's past 100639; spectral shrinking of the weights 87523 at best;
  without the subbands beside 90627, without the channels coded after 92752; the weights stepped for
  the greatest 16 or 8 of 32 errors alone 86095 and 72615, every 2nd or 3rd block for each source
  60814 and 40536; steps by each bin's own power 0.5 of the energy, and a Kalman filter's, diverge
  on Fire. As it is, by transforms (in floats 102790, in integers, this format's, 102018): the near
  lags alone 54961, no filter from subband 16 up 86454, from 24 up 99193, from 8 up 59115; with 768
  lags 103878, 1024, 104002, not worth their time; 64 lags alone from subband 24 up 99451, from 16
  up 96115, and 256 from 4 to 15 91915; every part of the weights kept to its lags at once 100435,
  none 90638; without the sources' shares 91385, one share for near and far lags 97008, for all the
  sources 94635; without the shares by frequency 99409; the sources that explain little left out,
  43411 to 94406 for 62% to 89% of the work; the steps of the channel's own lags 0.75 and 1.3 times
  these, 99513 and 99579 (on 99694); the normalization by the bin's far power 2 and 5 times, not 3,
  101875 and 101575. Its gain grows as a stream goes on, `master_audio_7.1_24bit.dtsc`'s from 0.2%
  to 1.6%, `96-24.dtsc`'s from 0.2% to 2.1%.
  Not taken, by those six pieces or the eight: a second memory for the long fits of subbands 4 to
  31, 4 times as fast, blended by a learned share, 2869831 bytes of 2869931, twice as fast, 2869920,
  1/4 as fast, 2869992; a ridge by each regressor's own weight in the fit before 0.01, 0.1, 1 and 10
  of its share 2869773, 2869642, 2869731 and 2874072; the decoded values moved to the mean of the
  logistic they were coded by within their step, as regressors, 2868067 of 2868231, as the cascade's
  errors too, 2868023, 0.6 of the way, 2868133, as the values the fits learn too, 2868594, in the
  filter's and the loops' errors too, 2868255; the scale factors' fit with the level the subband's
  values extrapolated by their LPC give the subframe, 6350668 of 6351012, or with the levels at the
  lags of format 258, 93230 of `dtswavsample16.wav`'s piece's 93260 and none on two others; the HF
  VQ indexes by the predictors' kind of model, 87868 bytes at best of 88025 on nine pieces; the
  predictors by one softmax over the 4096 entries, 53211 bytes of 53397 on eleven pieces (all by the
  prototype, whose 40 numbers made 52585, these 18, 52792); two APMs on the predictors' bits, as the
  HF VQ's, 153860 of 153906 on the eight. A start of the model learned from other streams (each
  piece coded after the eleven others) makes every piece bigger, `dts_es.dtsc` by 603 bytes,
  `Master_Audio_5.0_96khz.dtsc` by 8001. The filter's estimator with a learned factor of the
  logistic's scale by the surprises of the channels and subbands beside, 0.07% smaller at best,
  0.06% bigger at worst; the centre by recursive least squares from their errors, 0.10% and 0.12% on
  the two pieces with most to gain.
  Since format 260, the logistic a sample of a channel the WAV doesn't bind is coded by has a last
  touch (`trim.inc`): how far its centre moves, in its scales, and what its scale is times, by two
  linear models learned as the stream goes, from the price's gradient on each sample. The centre's
  goes by 24 numbers: how far the values of the long fits (their two memories), of the cascade (with
  and without the other channels' part), of the blend and of the three quick fits lie from the
  centre; the errors of the same sample in the 3 channels before, in the subband 2 below, of the 2
  samples before, and the two that the waves say (below); the centre itself, its side, and that with
  the subband's change of level; the moves of format 258's lags and of format 259's filter; the last
  two values. The scale's by 29: the logs of the scale, of the centre's size over it, of the lags'
  factor and of the subband's usual size; the last values' sizes; the sizes of the last 4 errors, of
  those of the two subbands below, and their means so far in the slot, in the channel and in the one
  before; the surprises of format 239; the level's change; the ABITS, the subband, ADPCM. Each
  weight is the sum of several: one for every sample, one for each class of the scale, for that in
  each channel, for each slot of the 8, for each group of subbands, each channel, each channel's
  subband, and for ADPCM's: what holds everywhere all learn at once, the rest where it is. The
  weights of the errors about have a part times a slope too, how those errors have gone with the
  subband's own lately (in the group of 8 slots at hand, in the subband's last groups, in the
  channel).
  The waves (`waves.inc`) say when in a slot the sound is. An attack is louder for a few samples of
  the 32 of a slot, and the errors of the slot's subbands, which the filter bank makes of it, then
  go together. So the errors known, each over its scale, are made a signal again by the core's
  analysis filters turned round (their middle 192 samples), with its quadrature; its energy, against
  the mean of the 96 samples about, weighs that signal, and the filters' analysis of the weighed
  signal is what the errors of the next subband are to be. A second such guess is the analysis of
  the signal of the channel before, by how the two channels' have gone together at each time. And
  the slots' energies are inputs of the scale.
  The first scale factors of such a channel's subbands have a second stage too (`sftrim.inc`): two
  more fits of their moves by the same numbers, one of the subband's own past (forgetting 0.998 a
  scale factor), one of every channel's (0.9998), and a correction of the logistic's centre and
  scale like the samples', of 45 and 30 numbers: the fit's, the other two's values, and how far the
  scale factors of the subbands and channels about lay from their fits' values.
  The samples' indexes have a coder of their own (`cls.inc`), not smn's counters and mixers: which
  of 15 classes an index falls in (0, 1, 2, 3, 4 to 7, 8 to 15, 16 to 31 or 32 on, on either side of
  the index nearest the centre) is coded in one step of the range coder, by the masses the logistic
  and the budget's cells give the classes, corrected in their logarithms: a weight for each class
  and three factors, of the logarithms, of their squares and of what is odd in them about 0, each
  the sum of 10 rows', the rows that the sample's contexts pick (the scale's class; the centre's
  index's, ABITS and the budget's pressure; the errors' running mean and the path; the budget's
  state; the scale against the subband's slow spread and ABITS; the subband and ABITS; the centre
  over the spread; the subband and the centre's index; that, the spread and the path; and one row
  for all), and an eleventh's weights alone, by the subband's last magnitude and how often it has
  been repeated. The rows learn by the price's gradient over the curvature each has had. Most start
  from what those of some of their contexts came to on the 12 test pieces (`clstab.inc`). The first
  steps of all are larger, up to 8 times, by how far the one row all samples share has had to move:
  where the logistic is wrong throughout a stream, as in streams of a few frames. What is left of an
  index in its class is coded by 8 equal parts at a time, their masses to a learned power. The
  family smn is gone: nineteen families.
  And the fits' solutions are shrunk part by part: in the solution by Cholesky's factor, w = L'^-1
  z, each part z_k times q / (q + k), q the mean of its square and of the running mean of the same
  part's squares in the fits of its kind, k 1.25 times the variance noise alone would give it (2.5
  for the short fits, 8 for the scale factors'): a part that stands little over its noise, there and
  in the fits like it, adds more noise to the fit's value than it takes of the samples' errors. In
  the long fits of subbands 4 to 15 most of the 60 regressors past the short fit's are such parts.
  The steps between whole refits go by what the shrunk solution leaves of the sums.
  Without their WAVs the 12 test pieces 7673514 bytes by format 259's build to 7621944 (0.67% less):
  Fire's 3.57%, `dts_es.dtsc` 1.58%, `master_audio_7.1_24bit.dtsc`'s second one 0.77%,
  `96-24.dtsc`'s 0.65%, `dtswavsample16.wav`'s 0.60%, `ES_6.1_16bit.dtsc`'s 0.51%, the others 0.04%
  to 0.42%. The corpus's 31 runs without their WAVs 54599586 to 54212322 (0.71% less): Fire 3.44%,
  `dts_es.dtsc` 1.58%, `dtswavsample16.wav` 0.78%, `96-24.dtsc` 0.66%, `ES_6.1_16bit.dtsc` 0.63%,
  `dtswavsample14.wav` 0.51%, `padded.dtsc` 0.30%, the other five of a second or more 0.05% to
  0.31%; the samples of a fraction of a second 9 bytes smaller to 58 bigger
  (`xbr_51_24_48_3840.dtsc`, 5295 to 5353). Its 36 WAV runs 272946 to 272937.
  By parts, on the 12 pieces, from format 259 (7672684 before its last change): the correction and
  the waves 7631116, the scale factors' second stage 7625385, the correction's weights by the
  scale's class in each channel and by the slot 7622648 (7622461 with the shares of its steps as
  they are); the classes in smn's place 7624967, for a quarter of the instructions of the whole; the
  fits' shrinkage 7621792; the row all samples share, 7621944, and on the corpus 2893 bytes less
  (`padded.dtsc` 2013, 19 streams of a few frames 1614). Without the waves an estimator that replays
  the correction over the 12 pieces saves 27765 bytes, with them 42026, Fire's 3638 and 14720 of
  them, `dts_es.dtsc`'s 1422 and 3613.
  Compressing `dts_es.dtsc` without its WAV takes 9.97 billion instructions by callgrind (11.99 by
  format 259), decompressing 9.97 (12.00). The whole of `dtswavsample16.wav`, 272 seconds, without
  its WAV takes 176 MB at most compressing and 162 decompressing (196 and 190 by format 259). The
  coroutine's stack is 15721 bytes at its yields at most (28841 by format 259), of the 65560 it has.
  By 60 runs of each paired with format 259's build, `dts_es.dtsc` without its WAV takes 0.862 of
  its time compressing and 0.856 decompressing, the DTS:X sample 0.858 and 0.877; FATE's XCH sample
  1.097 compressing and its X96 sample 1.060 and 1.053, streams of 7 frames, which touch the new
  models' memory for the first time but have little time to win it back by; with their WAVs the four
  take 0.986 to 1.030. The whole of `dtswavsample16.wav` without its WAV compresses in 135 s and
  decompresses in 142 (173 and 156 by format 259's build; single runs, beside other work). The check
  list's medians by an idle host, taken as format 258's: `dts_es.dtsc` without its WAV 425 and 420,
  with it 773 and 873; the DTS:X sample 405 and 403, 324 and 376; FATE's XCH sample 363 and 368, 326
  and 370; the X96 sample 459 and 468, 342 and 379. The least of any round 321.
  Not taken: smn's counters all dropped, its mixers kept, 4263 bytes bigger on the 12 pieces than
  format 259, 2 of its 10 kept, 1507. In the classes' coder (by a simulator that replays the 12
  pieces and two long streams): six rows rather than ten 8.1 thousand bytes against 2.7, any one set
  of the ten dropped 3.2 to 14.8, no further pair or triple of contexts better; each set without the
  factors 2.65 (the last magnitude's, taken) to 4.2, none with them 18.9; steps by a count of the
  row's samples, a logistic mixture's, or calibration by bins of the corrected probability (430
  bytes better, for 250 to 350 instructions a sample); a linear mixture of it and smn 0.04% to 0.08%
  smaller than the better one of the two; learning rates 6.7 times and a quarter of its own mixed
  in, nothing; the exact magnitude in the classes from 4 on; real numbers of the sample as further
  inputs; the level of its first steps by how wrong the last 64, 256 or 1024 samples' masses have
  been, which costs the longer streams 100 to 1500 bytes for what the shortest gain. Its start from
  tables of each context alone or fewer of them: 5.5 thousand bytes without tables, 5.1 to 3.8 with
  one to four, 3.6 with these seven, 3.5 with triples (each piece by the tables of the others).
  Not taken, of the correction: a hidden layer of 32 units beside the linear models, 0.09% smaller
  on the whole of `dtswavsample16.wav`, nothing on the pieces, for some 400 million instructions
  more on `dts_es.dtsc`; matrix steps; its steps falling along a stream; weights to start from
  learned on other streams (744 to 1599 bytes on the 12 pieces); the HF VQ vectors' energies in the
  waves; the waves weighed by the evidence of their energies, or slot by slot; the errors of the
  corrected centres alone kept; the leverage of a sample's regressors, x' R^-1 x over the square of
  its scale, as an input of the scale, 152 to 173 bytes on four pieces of 1919628 bytes. Of the
  shrinkage, on the 12 pieces from 7624967: without the running means 7623334; 2.5, not 1.25, in the
  long fits 7622441, 0.6, 1.25 and 5 there without the quick fits' on four pieces 1920372, 1920114
  and 1920550 of 1920995, q^2 / (q^2 + k^2) 1920756 at best, (1 - k / q) where positive 1920210; the
  short fits of subbands without a long one 7622694; the running mean's share twice as much 7621989,
  its rate a tenth of this 7622357. The quick fits of the fit's errors rather than of the values,
  216 to 2900 bytes bigger on four pieces. The long fits refitted whole twice or four times as
  often: 47 to 257 bytes smaller of 1919628 on four pieces, half as often 174 bigger. The HF VQ
  indexes coded after the samples, by a log-linear model of what both say: 87379 bytes at best of
  88025 on nine pieces.
  Since format 261 what a scale factor says of its samples is taken as it is. An index of a channel
  the WAV doesn't bind is weighed by how likely the samples after it in its part then put the part's
  energy where the scale factor says it was (the budget, formats 162 to 164). But the encoder took
  that energy of the values, and the coder has it of their indexes, each off by a rounding: about
  the values', in steps, it is spread by a variance of 4 times itself over 12, and n over 180. That
  spread widened the cell before, on both sides, its ends as hard as they were. Now the cell is the
  encoder's own, and what the rest of the part may come to is a chi-square that has that variance in
  it too, by its variance and its skewness; and the last samples of a part, which had a hard cell,
  go by it as well, but where their range is wide. Where the cell lies goes by the parts before of
  the same ABITS, what their energies were to their scale factors' squares (4096 of them, where one
  number for all ABITS had the last 64), with half the rounding's 1/12 a sample left in. That ratio
  says the encoder's rule too: at 0.94 or more its scale factor was the table's entry nearest the
  RMS, under that the first at the RMS or above (the encoders of `dtswavsample14.wav`, Fire,
  `padded.dtsc` and `ES_6.1_16bit.dtsc`), and the cell runs from the entry before to the entry. A
  silent part, whose scale factor is the table's first entry, teaches the ratio nothing; but the
  parts that sound in a stream's first 256 slots go by sums of their own, which the silent ones
  there teach too (the 19 streams of a few frames 2.4% smaller for it: they start silent, and have
  little else to go by). The budget serves ABITS 1 too. And the correction (`trim.inc`, format 260)
  learns from the masses as the budget weighs them, no longer from the logistic's alone: by how the
  log of their sum goes with the centre and with the scale.
  The ADPCM predictors of such a channel come after the samples they were chosen from
  (`pvlate.inc`). An encoder takes a subband's predictor, one of 4096 of 4 coefficients, from the
  subframe's own values: the nearest to those that predict them best. So the values say it, where
  from the values before it cost about 9 bits: 850 of them in `dts_es.dtsc` now cost 14 bytes in
  all, 2267 in 30 seconds of Fire 61. But the samples are coded as indexes of what the predictor
  leaves, and it isn't known yet. So each is coded as its value's place on another lattice, of the
  same step, about a prediction both ends can make from the values before it (Levinson and Durbin's
  coefficients of the subframe's so far and of the 60 before it): each value lies in one cell of
  that lattice, as it had one index. Then the predictor, by the values as the cells have them: which
  of its 64 blocks, then which of the block's 64 entries, each a softmax of 8 numbers whose weights
  are learned as the stream goes (whether it is the nearest; how much further than the nearest it
  lies, for how uncertain the cells leave that; what energy it leaves, against what the scale
  factors say it left). And with the predictor known each cell says its index, the one whose value
  lies in it. A quantizer of steps finer than the values' own unit has the lattice of that unit, and
  which of the indexes that make the value follows, each as likely as another. It is so where the
  subband has ABITS 4 or more and a fit to go by; a channel coded as its twin keeps to the order of
  the stream. The budget of such a part goes by the energy the coefficients so far leave.
  The path beside the fit's, the indexes about the fit's value shrunk by its gain at the scale the
  scale factor says (formats 162 to 260: the z path), is for a subband's first 255 values alone:
  with the budget as it is now the fit's is the better from there on. And 17 constants of the fits,
  the cascade and the blends have moved, all at once, each by a scan of a third more or less: the
  long fits forget more slowly (0.99962 a sample for 0.99947, the bottom four subbands' 0.9976 for
  0.9967), the cascade's errors sooner.
  Without their WAVs the 12 test pieces go from 7621944 bytes by format 260's build to 7580471
  (0.54% less): `master_audio_7.1_24bit.dtsc`'s second one 1.96%, `96-24.dtsc`'s 0.77%,
  `dtswavsample16.wav`'s 0.56%, `dts_es.dtsc` 0.54%, `padded.dtsc`'s 0.53%, the others 0.14% to
  0.44%. The corpus's 31 runs without their WAVs from 54212322 to 53895781 (0.58% less):
  `master_audio_7.1_24bit.dtsc` 1.31%, `96-24.dtsc` 0.80%, `dtswavsample16.wav` 0.66%, `padded.dtsc`
  0.58%, `dts_es.dtsc` 0.54%, `ES_6.1_16bit.dtsc` 0.51%, `dtswavsample14.wav` 0.44%, the other five
  of a second or more 0.15% to 0.36%; the 19 samples of a fraction of a second 67126 to 67299, 0.26%
  more. Its 36 WAV runs 272937 to 272936.
  By parts, on the 12 pieces, from format 260: the cells and their spread 7616452, the predictors
  after their samples 7588902, the z path gone after 255 values 7588398, the ratios and the rule by
  ABITS 7584288, the correction by the weighed masses 7581889, the silent parts teaching nothing
  7581385, the constants 7580482 (on the corpus 7343 bytes less, `dtswavsample16.wav` 6524 of them),
  the first slots' own sums 7580471.
  Compressing `dts_es.dtsc` without its WAV takes 10.02 billion instructions by callgrind (9.97 by
  format 260), decompressing 10.01 (9.97). The whole of `dtswavsample16.wav` without its WAV takes
  161 MB at most compressing and 155 decompressing (165 and 171 by format 260's build beside it).
  The coroutine's stack is 15977 bytes at its yields at most, of the 65560 it has.
  As fast as format 260, by 60 runs of each paired with its build: `dts_es.dtsc` without its WAV
  takes 1.002 of its time compressing and 1.001 decompressing, the DTS:X sample 1.003 and 0.999,
  FATE's XCH and X96 samples 0.994 to 0.997, with their WAVs the four 0.986 to 1.002; each made 321
  KB/s or more in those runs. The check list's medians by an idle host, taken as format 258's:
  `dts_es.dtsc` without its WAV 430 and 418, with it 769 and 861; the DTS:X sample 400 and 393, 323
  and 375; FATE's XCH sample 359 and 365, 326 and 368; the X96 sample 455 and 467, 341 and 376. The
  least of any round 321.
  What is left in the samples (92% of what the 12 pieces come to), by the errors of a build between
  the two on nine of the pieces, where the steps are finer than the scale: over their scales they
  are nearly a normal's, their kurtosis 3.1 to 3.7 but for a few in 100000 (a normal's is 3), so
  that to know each sample's own scale exactly, beyond what the model makes of what is before and
  about it, would save at most 0.7% of what they cost, 0.2% to 1.1% by the piece. And the errors
  before a sample and about it (its subband's last 64, the four subbands' below and the two above,
  three channels' on either side, 424 in all) hold by their correlations in each 4096 slots, 2.7
  seconds, 2.5% of the errors' variance in `dtswavsample16.wav`'s piece and 0.9% in `padded.dtsc`'s:
  0.5% and 0.2% of their bits, were each of the 424 coefficients known before those seconds began.
  Not taken, of the budget: a cell for the scale factors' spread as it goes with the level's change,
  or the level that an AR model of the last subframes says for the rest of the part, or the model's
  own scales for the variance of the rest; the exact rule beside the coder's; a grid over the part's
  level with a forecast of the rest (es61's blocks 50.2 bits against 49.9, `dtswavsample16.wav`'s
  49.4 against 49.0); to wait for 16 to 64 parts before the rule holds, which costs the streams of a
  few frames 2% more; to start the ratio lower. By a bound that codes each part's scale factor and
  samples as one, all that is left between the two is 0.1% to 1.8% of a stream's samples. The
  correction by the shares the classes end up with rather than by the budget's masses: 1% bigger on
  four pieces.
  Not taken, of the order: a subframe's channels one after the other, whole, so that a channel's
  fits have the 16 samples of the ones before it, 32 to 1342 bytes smaller on three streams, and
  their first scale factors after those samples, 197 bytes smaller to 294 bigger. The first scale
  factors by the model's own forecast of their 8 or 16 samples: nothing (2.810 bits each for 2.811
  on ES_6.1's piece; were the samples' energy known, 2.376), but for its extension's channel, 0.16
  of 2.0 bits each, 0.05% of the piece.
  Not taken, of the predictors: a bank of a long fit's solutions of the last 8 to 32 times 512
  samples, as further inputs of the correction, as a choice beside the others or in a small fit of
  its own: 285 bytes at best of 1903782 on four pieces. The long fits about the solution of a fit
  that forgets more slowly, 244. A second long filter (`echo.inc`) with steps 16 to 64 times the
  first's: 1730 to 1870 bytes on the 12 pieces for some 440 million instructions, its far lags alone
  788 for 180, but 2091 of the 26.9 million of the whole of `dtswavsample16.wav`; the long filter's
  lags to 1024 slots, not 512: 184 bytes and 2080.
  Since format 262 what a scale factor leaves for the samples after the one at hand goes by what the
  model expects of them. An index of a channel the WAV doesn't bind is weighed by how likely the
  samples after it in its part then put the part's energy where the scale factor says it was (the
  budget, formats 162 to 164, its cells format 261's). What those may come to went by the scale
  factor alone: so many samples, each of its mean square. But a centre and a scale for each are
  mostly at hand before the 8 samples of a subsubframe begin, from the long fits, the short ones,
  the channels beside and the lags: only the subband's own last few values are missing. So as the
  first of the 8 is coded the other 7 are forecast (`nw_look()`), by the same predictors, the values
  between taken as their own forecasts, and each with how it moves with the error of the one at
  hand. Then the sum of their squares has a mean and a variance, both moving with that error, and
  the chance that the part's energy ends in its cell is a chi-square's of that mean, variance and
  skewness. The part's later 8-blocks go by the scale factor as before.
  And the 8 samples are coded as one (`nw_code8()`), which pays for that and more. The values their
  fits go by, all but the subband's own last few, are gathered once into rows of 8 lanes
  (`nw_group()`), and each sum, forecast and share that doesn't hang on the sample before is made
  for the 8 at a time; one after the other go only the subband's own lags, the cascade's, and the
  index (`nw_run8()`). For it some of what was done at each sample is now done at each 8: the
  choices' blend is solved as they begin (at every 4th sample before, and a second one beside it),
  and the scales' factors and terms learn as they end, by the 8 gradients at once. The cascade has 4
  normalized least mean squares fits where it had 5, and one least squares fit of the channels'
  errors where it had two; a subband's first 128 values have none of it.
  The side information of such a channel, too, is coded in one step of the range coder each
  (`sdcls.inc`), where it went a binary decision at a time through the counters and mixers of three
  families, abn, scn and sdn, now gone. A scale factor by 15 classes, the 13 values about the centre
  of the logistic that the fits say and those past them on either side, each class's mass corrected
  in its logarithm by the weights of the rows its contexts pick (the logistic's scale and the
  centre's fraction, where the last value lies from the centre and the one before it, the centre
  itself) and by weights of the value's own: by itself, by the channel, by how far it lies from the
  channel before's and from where that one's move would take it. The ABITS by the levels' maps'
  distribution (formats 174 to 241) to a power that is learned, times such rows: the subband below's
  and the channel before's, how they moved, what the ABITS were when last the scale factor was here.
  PMODE, TMODE and whether an HF VQ index is the last one again by the sum of such rows alone. The
  weights learn from the price's gradient, each step over the curvature the weight has had. A
  transient's second scale factor has a scale of its own, by how far off the subband below's and the
  last ones were; and the LFE's values go by three least squares fits (of its last 32 values, of the
  last 8 forgetting sooner, of 32 hardly forgetting), each weighed by the cube of its errors' mean
  square's inverse.
  Smaller things. Where a part's scale factor goes by the louder of its two blocks of 8
  (`dtswavsample16.wav`'s encoder), a block that falls short of the cell while the other is to come
  weighs a quarter of one that reaches it, where it weighed some 0.9. The parts whose ADPCM
  predictor comes before their samples have energy ratios of their own, and teach the others'
  nothing. Of a channel's loops (`loops.inc`, format 258), the lags one more and one less than those
  found last, than their sums and than their differences are tried too: Fire's loop is 62539.5
  samples long, and of twice that only 125078 and 125080 had been tried. And 16 constants have
  moved, by a scan of 160 (0.035% smaller on the 12 pieces, 0.062% on the corpus): the long fits
  forget more slowly again (0.99981 a sample for 0.99962), the shares' sums sooner (0.97 for 0.984).
  Without their WAVs the 12 test pieces go from 7580471 bytes by format 261's build to 7557927
  (0.30% less): `dtswavsample16.wav`'s 0.60%, Fire's 0.45%, `96-24.dtsc`'s 0.36%, `dts_es.dtsc`
  0.30%, `padded.dtsc`'s 0.22%, the others 0.05% to 0.21%. The corpus's 31 runs without their WAVs
  from 53895781 to 53638677 (0.48% less): `dtswavsample16.wav` 0.69%, Fire 0.52%,
  `ES_6.1_16bit.dtsc` 0.43%, `96-24.dtsc` 0.38%, `dts_es.dtsc` 0.30%, `padded.dtsc` 0.29%,
  `Master_Audio_7.1.dtsc` 0.28%, the other five of a second or more 0.04% to 0.20%; the 19 samples
  of a fraction of a second 67299 to 66270, 1.53% less. Its 36 WAV runs 272936 to 272932.
  By parts, on the 12 pieces and on the corpus's 31 runs, from format 261: the louder block and the
  ADPCM parts' ratios 7577961 and 53858372; the budget's forecast 7566373 and 53751789; the 8
  samples as one 7567426 and 53764077; the lags beside the loops' 7567194 and 53741825; the scale
  factors 7564938, the ABITS 7562110, the flags 7561433 and the LFE 7560545 and 53672200; the
  constants 7557927 and 53638677.
  Compressing `dts_es.dtsc` without its WAV takes 7.58 billion instructions by callgrind (10.02 by
  format 261), decompressing 7.57 (10.01). The whole of `dtswavsample16.wav` without its WAV takes
  161 MB at most compressing and 149 decompressing (166 and 159 by format 261's build beside it).
  The coroutine's stack is 16601 bytes at its yields at most, of the 65560 it has.
  Faster than format 261, by 60 runs of each paired with its build: `dts_es.dtsc` without its WAV
  takes 0.868 of its time compressing and 0.863 decompressing, the DTS:X sample 0.862 and 0.852,
  FATE's XCH and X96 samples 0.850 to 0.863, with their WAVs the four 0.982 to 1.003. The host was
  slow in those runs: the least of format 262's medians, the XCH sample's with its WAV, is 291 KB/s
  where format 261's build made 290, and that one makes 326 on an idle host (its note above);
  without a WAV the least is 392.
  What is left in the budget, by runs of the model's own: from where each of 529 parts of three
  streams stood, its samples to come were drawn many times over from the model's own forecasts,
  every other subband's kept to its scale factor. With the chances so counted a part of
  `dtswavsample16.wav` would cost 0.65 bits less of its 79, one of `ES_6.1_16bit.dtsc` 0.37 of its
  52, one of Fire 0.56 of its 121; what the sample at hand says of its own part's cell the coder has
  already, within the counts' noise (0.98 bits for 1.02, 0.28 for 0.27). The rest lies in what a
  sample says of the other subbands' cells and the other channels': weighed for those too, by
  forecasts of every subband's 8 samples at once, the streams were 0.017% smaller. Not taken.
  Not taken, of the predictors: the long fits' weights by a Kalman filter, alone as good as the
  fits, averaged with them 0.035% smaller on four pieces for some 1.5 billion instructions more; the
  fits' solutions drawn toward those of the subbands and channels beside, 0.01% to 0.02%; the loops'
  searches more often or with more candidates, nothing; the correction's scale by how much of their
  energy the subbands and channels still to come have to deliver, 0.005%; more sets of the
  correction's weights, by any of 34 further contexts of a sample's, 0.02% at most on five pieces,
  two of them 0.04% on the whole of `dtswavsample16.wav`.
  Not taken, of the side information: the ABITS by a small network that learns as it goes, on the
  levels' maps' distribution and the neighbours': 14% bigger on `dts_es.dtsc`, 6% on
  `open_bitrate.dtsc`'s piece; the first scale factors by such a network or a linear layer on top of
  their logistic, 0.1% to 1% bigger; the HF VQ indexes by a log-linear model of the 1024 entries
  (the counts, the cosines with the neighbours' vectors, the entry's norm and autocorrelation),
  0.74% of the 88025 bytes they cost on nine pieces.
  Since format 263 a subband of a channel the WAV doesn't bind has five more long fits (`NwEx`),
  each learning from only those groups of 8 samples that it has said best. What sounds changes from
  one moment to the next, and with it how the channels and the subbands go together: one solution
  for it all is the mean of those states. Each of the five comes to hold for one of them, and is
  there at once when that state comes back. Which one holds is a chance each: a group's values make
  the nearer ones the likelier, and at every sample a little of it all is shared out anew, for the
  states change. The mean of their values by those chances goes into the blend, the choices and the
  correction beside the others'. From subband 4 up the long fit's own sums are theirs together, so
  theirs cost nothing there; each is solved anew once 8 more groups are in its sums, 16 from subband
  16 up.
  What the fits go by is now a table of regressors by source and lag (`NwTab`). As a subband's group
  of 8 is coded, the channels before it have their 8 values already, so its first sample may go by
  what comes 7 slots after it, its last by nothing later than itself. What a slot couldn't have was
  taken as 0, in the sums too, and one solution served all 8. Now the sums take those values as they
  were, by the subband's next group (`nw_due()`), and each slot goes by a solution for just the
  regressors it has, all of them from one factor, the regressors being in the order they come to be
  known (`nw_sets()`). The long fits have 80 to 124 regressors where they had 64 to 96, the quick
  ones are solved every 8 samples where it was 16 or 64, and a subband's first 96 values have a fit
  of 8, then 10 regressors where the short one's 24 served them. The first extension channel's fits
  (ES 6.1's back channel) go by the core's channels on either side of the sample, for the frame's
  core is all known by then.
  A sample weighs in the fits by what the model knew of it, not only by the subband's running
  spread: by the mean of that and of the scale it was coded by, which has the part's level and the
  attacks as well. The blend's and the channels' small fits weigh theirs so too, and have what the
  channel's subbands of a group have in common as a prior (`nwp_R`, `nwp_ms`). Both corrections
  (`trim.inc`, the samples', and `sftrim.inc`, the scale factors') have two sets of weights, a quick
  one and a slow one, whose moves are averaged by shares they learn: the one follows the stream, the
  other's noise is less. And the samples' has weights by six more things a group's 8 samples have in
  common, which cost a group's sum and no sample's: how far the last errors' mean distance is from
  the slower one's, the gain, the level's change, the loop predictor's shift, the last 8 values'
  peak, the ABITS. New beside them (`edge.inc`): the errors of the channels after in the last group
  and of those before in this one, by the slot, each with a gain by least squares, 0 where it
  doesn't stand above its noise. The loop predictor keeps twice as long a past, 350 s, and searches
  it 2 to 4 times as often.
  A stream may have been made from the decoded sound of another DTS stream, its bank's slots the
  other's again. Then a sample was a multiple of the other's step and a little noise, and its index
  in the finer steps is one of a few (`lattice.inc`). `padded.dtsc` is such a stream, in its
  subbands 22 to 27: blocks of 16 slots, one off the group's bounds, their steps those of ABITS 1 to
  8 of a scale factor near its own. Which step a block has isn't known, but learned: 8 ABITS by 8
  scale factors, or none, are weighed by what the blocks before had and by how the block's values so
  far fall. A probe of 32 slots, of one subband of one channel after the other, tells whether there
  are such steps and where their blocks begin. It finds them 1 to 3 seconds into `padded.dtsc` and
  its pieces, and none in any other of the corpus's 31 streams.
  The class coder (`cls.inc`, format 260's note) has six sets of rows by one or two contexts each,
  174 rows, where nine sets of two to four had some 11000: as small, at two thirds of the work.
  Their starting values are from the 12 pieces, but the few rows the sets have learn a stream's own
  within moments.
  And 133 constants of the sample model have moved, all at once. One at a time, as in format 262's
  scan, most of what a constant gains is less than what chance does to a size: which of the five
  learns what parts at any change. But in a design of 256 rows, each row and its negative, every
  constant is a step up in one half of the runs and a step down in the other, each in a different
  half, so the 512 sizes give every one's effect to within some 22 bytes of 11 MB. A step against
  those, then two smaller designs about where that had led, of the 60 and the 28 that mattered most.
  Without their WAVs the 12 test pieces go from 7557927 bytes by format 262's build to 7495909
  (0.82% less): `ES_6.1_16bit.dtsc`'s 2.11%, `96-24.dtsc`'s 1.49%, `dtswavsample16.wav`'s 1.34%,
  `master_audio_7.1_24bit.dtsc`'s 0.97%, `Master_Audio_5.0_96khz.dtsc`'s 0.67%, `padded.dtsc`'s
  0.62%, Fire's 0.49%, the others 0.05% to 0.31%. The corpus's 31 runs without their WAVs from
  53638677 to 53013436 (1.17% less): `ES_6.1_16bit.dtsc` 2.33%, `dtswavsample16.wav` 1.59%, Fire
  1.57%, `96-24.dtsc` 1.33%, `master_audio_7.1_24bit.dtsc` 0.68%, `padded.dtsc` 0.54%,
  `Master_Audio_5.0_96khz.dtsc` 0.39%, `dtswavsample14.wav` 0.33%, `dts_es.dtsc` 0.31%, the other
  three of a second or more 0.09% to 0.16%; the 19 samples of a fraction of a second 66270 to 63799,
  3.73% less. Its 36 WAV runs 272932 to 272918.
  By parts, on the 12 pieces and on the corpus's 31 runs, from format 262: the tables, a solution a
  slot, the corrections' two paces and the errors by the slot 7518813 and 53325442; the samples'
  weights, the weights by a group, the longer past and the five fits 7508155 and 53122987; the
  classes by six sets 7507208 and 53146257; the earlier encoder's steps 7501173 and 53096741; the
  constants 7495909 and 53013436.
  Compressing `dts_es.dtsc` without its WAV takes 10.75 billion instructions by callgrind (7.58 by
  format 262), decompressing 10.73 (7.57). The whole of `dtswavsample16.wav` without its WAV takes
  239 MB at most compressing and 233 decompressing (152 and 147 by format 262's build beside it):
  the five fits' sums and solutions, and the loops' longer past. The coroutine's stack is 18585
  bytes at its yields at most, of the 65560 it has.
  Slower than format 262 without a WAV, by 60 runs of each paired with its build: `dts_es.dtsc`
  takes 1.442 times its time compressing and 1.437 decompressing, the DTS:X sample 1.088 and 1.082,
  FATE's XCH and X96 samples 1.139 to 1.217; with their WAVs the four 0.994 to 0.998. The least of
  format 263's medians in those runs without a WAV is 306 KB/s, `dts_es.dtsc`'s decompressing (441
  by format 262's build beside it), with one 305, the DTS:X sample's (304). The 12 pieces go at 316
  to 487 KB/s compressing without their WAVs, at 458 to 688 by format 262's. But a stream at half
  the usual rate has twice the samples to a byte, and takes twice as long a byte: 20 s of
  `dtswavsample16.wav`'s sound by FFmpeg's encoder at 768 kbps go at 172 KB/s, where format 262's
  build makes 301. That is to be seen to next.
  What is left: the shape of the samples' distribution has next to nothing. By the scale's level in
  half octaves, each sample's place in the coder's own distribution counted in 64 cells, two minutes
  of `dtswavsample16.wav` would be 343 bytes of 12.7 MB smaller were every cell as full as it should
  be. The five fits gain with a stream's length: they and what came with them take 0.13% off Fire's
  piece and 0.68% off its 30 s, 0.37% off `dtswavsample16.wav`'s piece and 0.59% off its 272 s.
  Not taken, of the predictors: three, four or eight fits for five (0.03% and 0.01% bigger, 0.01% to
  0.02% smaller on the two minutes); their sums with a share of all's (0.02% to 0.1% bigger);
  forgetting by their own groups' clock (0.04% bigger); a mixture of their own logistics in place of
  one about their mean (0.001 bits a sample at best, 0.01 to 0.34 worse at wide spreads); such fits
  for the scale factors (0.008% for 0.2% of the time); the decoded sound itself at the loops' lags
  (0.04% of the two minutes, nothing elsewhere); the lags searched by bands of subbands (nothing);
  the long fits' memory by channel (0.01% at best); the quantization's noise taken from the fits'
  sums (0.005 bits a sample either way in a simulation); a steady turning of the ties between
  channels (none seen).
  Not taken, of the coder: a further set of rows by any of a dozen contexts (nothing on the whole of
  `padded.dtsc` and of `dtswavsample16.wav`); its tables trained anew on the final predictors (45
  bytes of the 12 pieces); two more running means of the errors' distances in the correction (-266
  to +224 bytes of 6.4 MB); telling the classes of the earlier encoder's steps, more of its
  quantizers or scale factors (within 60 bytes of the 6515 those steps save of 94869), where its
  blocks begin by how far each place falls short of the best (481 bytes bigger on the whole stream).
  Since format 264 how much is done for a stream's samples goes by the bytes they have. The time
  goes by the samples, the speed is told by the bytes, and at half the usual rate a stream has half
  the bytes to a sample: at 768 kbps FFmpeg's encodes were the slowest there are (format 263's
  note). `nw_effort()` takes the first frame's bytes a sample, of the subbands with indexes, the
  first channel's samples counted as 0.7 of the others' and the second's as 0.9, for their fits are
  smaller. From 0.70 up there is all there is: DTS encoders' streams at 1509 kbps have 0.80 to 1.25,
  the stereo one 0.83. Under it (5.1 at 768 kbps from such an encoder, FFmpeg's at 1152) the long
  fits have 56 to 88 regressors where they have 80 to 124 (`nw_kept()`), the third quick fit serves
  the four lowest subbands alone, and the experts are solved and the loops searched for half as
  often. Under 0.56 (FFmpeg's at 960 and 768 kbps, whose 32 subbands all have indexes) the groups at
  ABITS 1, where a sample has the least bits, go without the cascade, the experts and the quick fits
  too, though what they teach still goes to the likeliest expert.
  What a channel's fits go by is now what it can have (`nw_kd()`). In a group of 8 a pass's first
  channel has no other's values yet, and its second only the first's; the regressors that would be
  theirs were 0, and were summed and solved all the same. Now the long fits of the first channel
  have 20 to 72 regressors and the second's 52 to 96, where the others' have 80 to 124, and the
  quick and the short ones fewer likewise. It changes the values by roundings, and by the means the
  shrinking goes by, which each kind of channel now has of its own.
  The time that saves goes in part to more experts (format 263's note): eight long fits a subband
  where there were five, the first groups going to each by turns for 40 groups where it was 20, and
  0.03 of the chances shared out anew at every sample where it was 0.02. The first scale factors'
  fits have such experts too, three to each group of subbands (`SfxE`), learned and weighed as the
  samples' are; how far their mean lies from the fit's value is one more thing the correction of the
  centre goes by (`sftrim.inc`).
  And what has come to earn nothing is gone. With 22 parts of the samples' scale and of their
  correction left out one at a time, three cost nothing on the 12 pieces and on six longer ones, all
  at once 122 and 265 bytes of 7.5 and 6.4 MB: the scale's two factors by the sample's place in its
  8 (`nw_lj`, `nw_ls`, format 225's) and the correction's weights by the channel and the scale's
  class together. The other 19 earn their time, on the 12 pieces and those six: the correction's
  second pace 17564 and 19734 bytes, the errors made sound (`waves.inc`) 16974 and 1968 (13.2 KB of
  it Fire's), the scale by the channel and by the ABITS 7412 and 5239, the errors about by their
  slopes 5675 and 2822, the quick spread beside the slow one 4972 and 5105, the first quick fit 2870
  and 2237, the second 1829 and 1159, the channels' small fit 1545 and 1152, those left 126 to 1067
  on the pieces.
  It is a format for the time: the sizes are format 263's to a few bytes. Without their WAVs the 12
  test pieces go from 7495909 bytes to 7496195, six longer ones from 6443190 to 6442441, two minutes
  of `dtswavsample16.wav` from 12680856 to 12676465 (0.03% less), the corpus's 31 runs from 53013436
  to 53012560, none of the twelve of a second or more by more than 0.05% either way. Its 36 WAV runs
  are the same 272918 bytes. The streams that get less done for them: 8 s of that sound by FFmpeg's
  encoder at 768, 960 and 1152 kbps 0.46%, 0.26% and 0.17% bigger, at 768 kbps with nothing above 15
  kHz 0.50%.
  By parts, on the 12 pieces, the six longer ones and the two minutes, from format 263: the tables
  by the channel 7495772, 6443107 and 12681215 bytes, at 5.7% fewer instructions on `dts_es.dtsc`;
  eight experts for five 80, 161 and 3729 bytes less, for 1.0% more; the scale factors' three 207,
  219 and 1093 less, for 0.55%.
  Compressing `dts_es.dtsc` without its WAV takes 10.26 billion instructions by callgrind (10.75 by
  format 263), decompressing 10.25 (10.73). The whole of `dtswavsample16.wav` without its WAV takes
  some 255 MB at most either way (240 by format 263's build). The coroutine's stack is 18313 bytes
  at its yields at most.
  By 60 runs of each paired with format 263's build the check list takes 0.987 to 1.012 times its
  time: `dts_es.dtsc` without its WAV 0.996 compressing and 0.987 decompressing, the DTS:X sample
  1.007 and 1.012, FATE's XCH and X96 samples 0.987 to 0.998, the four with their WAVs 0.990 to
  1.003; the least of format 264's medians there 320 KB/s, `dts_es.dtsc`'s compressing. 20 s of
  `dtswavsample16.wav`'s sound by FFmpeg's encoder at 768 kbps, 16 runs of each, take 0.72 times the
  time compressing and 0.71 decompressing (285 and 289 KB/s, by format 263's build beside it 205 and
  203), 8 s of it at 960 and 1152 kbps 0.72 and 0.81 (351 and 355 KB/s, for 255 and 287). Where
  there is most to a sample's fits, in the long streams of six channels, the eight experts take what
  the tables save: `dtswavsample16.wav`'s piece 0.98 times, two minutes of it 1.02, the whole 1.04
  (322 KB/s compressing, for 334).
  What is left for the samples' linear prediction, by the two minutes: beside the centre a sample is
  coded about, in a least squares blend, five more fits (the long table's with memories of 6000,
  1500 and 500 samples, a quick one's with 150 and 50) would save 0.06% of the size. The same five
  given what comes after the group as well, which no coder can have, 0.17%; all ten 0.24%. Filters
  over the errors' last 512 find nothing.
  What is left where the WAV is lossless is the encoder's rounding. As far as the 29849 indexes of
  six streams tell that lie next to their rounding boundary, the encoders make the analysis in
  single precision by Lee's recursion, each level's constants 1 / (2 cos) as floats, but the last
  level's, a division by the float root of 2. They quantize by the reciprocal, as a float, of the
  decoder's step, the product cut to a whole number with 32 - ABITS bits of fraction before the half
  is added: so a negative value goes up an index 2^(ABITS - 32) of a step later than a positive one.
  The noise beyond that is what each sum rounded once makes. But in what order the window's products
  are summed isn't found: none of the 135135 ways to add up 8 of them two at a time, nor any of some
  1500 others (by 16 or 32, from a ring, the products rounded, exact or fused, each of the first
  additions stored or not) tells the misses better than chance does. And the sizes of those
  roundings alone, each sample's by its own values, would make the hit flags no smaller than they
  are: 386 bytes on `3-1.dtsc`, where the ones near a boundary take 375.
  Not taken: twelve or sixteen experts (0.08% and 0.16% bigger on the two minutes of
  `dtswavsample16.wav`: each has too little to learn from); experts of differing memories (0.02%
  bigger at worst, nothing at best); their values joined by a least squares fit about their chances
  (0.01% to 0.1% bigger); their mean in the long fit's place in the blend (0.06% bigger); how likely
  each is by its distance less what the later predictors move them all by (0.05% bigger); their own
  errors' size in the correction (nothing); five or eight of the scale factors' for three (nothing);
  more regressors where the first channel has room, its own further back, the subband above, the
  channels after it (0.02% at best on three pieces); the cascade and the experts only where a probe
  has found them to pay (a table by ABITS and subband does as well); all that at normal rates too
  (0.012% to 0.02% bigger for each 1% of the time, three times what the time is worth elsewhere).
  Format 225's note set its first level's instruction cache misses beside its time, but they don't
  cost it: smn's coder's bit called in code_index_nw(), one copy and not several inlined, cuts
  cachegrind's misses compressing `dts_es.dtsc` without its WAV from 112.2 million to 31.5 million,
  the same output, in the same time (by 15 runs paired with format 225's build, compressing 1.4%
  more, its 90% interval 0.6% less to 2.8% more; decompressing 1.7% less, 4.3% less to 0.3% more). A
  2 MB second level's data misses, as cachegrind simulates it, were 28.2 million by format 224's
  build and 30.8 million by 225's (2.0 million more in code_index_nw(), smn's tables), about half of
  them the long fits' learning (nw_learn_l(), 15 million). Huge pages for the model's tables
  (madvise()), not taken: 3.5% less time compressing `dts_es.dtsc` without its WAV (its 90% interval
  1.2% to 9.7%, where an unchanged build read 2.8% more), but the DTS:X sample without its WAV 304
  KB/s to 221 compressing, its memory 12 MB to 79.
- **The WAV's end**: block t's window ends at sample 32 t + 512, so the core's last frame looks 512
  samples past the WAV's end (a decoded WAV as long as the core's frames are), at what its encoder
  had there: 0s there missed three quarters of that frame's indexes, about 2 KB of `s.2.dts`'s first
  3 MB (with the next 1024 samples of the whole `s.2.dts`'s WAV after it, it went from 5764 bytes to
  3767). So past its end each channel goes on as the linear prediction of order 64 its last 4096
  samples make (their autocorrelation under a half parabola, the newest weighted most, the windowed
  samples taken at 25 bits so that it is a sum in 64 bits; a 10000th of white noise in it;
  Levinson's recursion in doubles, in the LFE fit's soft float before format 195), run on for 2048
  samples; or as 0s, where the encoder's input ended there: where the subbands' analysis first
  reaches past the end, compression takes whichever makes more of that subframe's indexes (those not
  ADPCM's or VQ's) and codes it in a bit. The pieces cut from longer streams went on (`s.2.dts`'s
  first 3 MB 7.2% smaller, `master audio 7.1 24bit.dts` 5.1%, FATE's `dts_es.dts` 8.4%, the others
  0.5-4%); the 7-frame samples, whole programs, ended (as before, within 2 bytes: the LFE, whose
  windows reach on further, has the continuation before the bit). But no continuation is the audio
  a cut stream went on with: where a window lies past the end by more than 224 samples of its 512,
  most of its indexes miss either way. So a second bit says whether the continuation made fewer
  than half of those indexes (of that subframe's), and where it did, such an index is coded without
  the audio, and a scale factor's values leave those samples out (`s.2.dts`'s first 3 MB 5.3%
  smaller, FATE's `dts_es.dts` 6.6%, `master audio 7.1 24bit.dts` 4.2%, `ES 6.1 16bit.dts` 3.7%,
  the other cut ones 0.5-2.7%; the 7-frame samples within a byte); since format 102 with the
  continuation's own index's length and sign as the context of its magnitude and sign (smp's ql and
  sq, else for the audio's index alone: the cut streams 1-5 bytes smaller, before smp was tuned
  again with it). Their last frame is still most of what a frame costs without the audio: 1.0-1.5
  KB of each, 15-42% of their cores' bytes.
- **The scale factors**: the table's entry nearest (linearly) the RMS of the values it scales (an
  ADPCM subband's prediction residual): 98.9% of them. The tables' first entries repeat values (1,
  1, 2, 2, 2, 2, 3, ...): the rule takes a run's first entry for an RMS below the run's value and
  its last from the value on, and so does the encoder, whose arithmetic moves the RMS across the
  value as it does across a midpoint (the HF VQ subbands, quiet, are there: 90% of theirs, and 43%
  of `s.2.dts`'s misses there are the run's other end). So the model knows where the prediction's
  run ends: one entry below or above, two, three or more (`s.2.dts`'s core 1.2% smaller).
  A lossless WAV's rule misses where the encoder's arithmetic moves the RMS across the boundary
  between two entries: by about the channel's level over the root of the values' count (the
  samples' errors, above, averaged), or by about 2^-12 of the RMS (`3-1.dts`'s encoder's, as if it
  took the root less exactly). So outside the VQ subbands the rule's nearness is the nearer of the
  RMS's distance from the boundary times that root against the level times the subband's error's
  scale (the indexes', less their mean, above), from 2^-25 of it (2^-24 before format 74:
  `s.2.dts`'s core 0.24% smaller), and against the RMS, in doublings (`s.2.dts`'s core 1.1%
  smaller, its first 3 MB 0.8%, 3 MB of its middle 0.7%, `3-1.dts`'s 0.1%); the VQ
  subbands' contexts want the nearness as it was. At the core's rate since format 87 the level
  is the one along the subband's FFT path (the indexes', above) at each sample, weighed by the
  value's power there, as the encoder's RMS errs by twice the value times the noise, and times
  2^(3/4) (`s.2.dts`'s core 0.16% smaller, subbands 15 to 30's scale factors; as it is 0.16% less,
  times 2^(1/2) or 2 0.03-0.04% less; its plain mean 0.02% bigger than the channel's level, and
  the top subband's, which goes by its own noise, the same). The measure is a context of its own too (to
  2^-10 of the level, the VQ subbands' as well), of the counters' one by the nearness, one of
  the APMs' and a mixer's, with scl tuned again on it (`s.2.dts`'s scale factors 2.2% smaller).
  Where the prediction ends a run, the run's value is a boundary too, and the nearer counts there
  (`s.2.dts`'s core 0.6% smaller); the nearness against the RMS alone stays the midpoint's, as
  which side of it the RMS lies says which way a miss goes, to the run's other end or past the
  midpoint (with the value counted there too, the misses cost more than the hits gained).
  `s.2.dts`'s encoder puts its fronts' and surrounds' top subband (31, a VQ one) 1 to 4 entries
  above the rule's a third and a quarter of the time (its centre's 5%), in stretches, and the
  likelier the louder the subband below (no fixed offset, leak from below or other rule makes
  them; many are the run's other end, above): the channel's class and the subband below's energy
  are contexts (its core 0.9% smaller).
  It is the encoder's arithmetic: its top subband has its bottom one's signal in it, at about
  2^-20 (-120 dB). The subband is near silence there (its RMS 1 to 3 of the decoder's units, the
  scale factor table's first entries), so that leak, nothing to the other subbands, is about as
  loud as its own. Of the other subbands' values, the bottom one's alone go with what is left of
  the top one's values once the encoder's VQ vector is taken from them (their regression's
  coefficient -3.7e-7, the others' nothing near); no rounding of the filterbank's prototype or
  cosines, 32-bit floats or block floating point makes it, and couplings of the other VQ
  subbands with their mirrors (30 with 1, 29 with 2, 28 with 3) make next to nothing. Taking
  2^-20 of the bottom subband's values from the top one's (not an exact copy of the leak) makes
  the RMS rule right 73.6% of the time there, from 65.9%, and the HF VQ search's first 51% of
  the vectors, from 46%. So a lossless WAV's top subband is that, or m 2^-23 of the bottom one
  taken from it for m even from 0 to 16, where that m has made the RMS rule and the VQ search's
  group right clearly more often than 8 (`s.2.dts`'s core 3.8% smaller: its fronts' and
  surrounds' top subband's VQ vectors 38.7 KB to 33.2, their scale factors 14.8 to 13.6; 3 MB of
  its middle 2.7%; the other lossless WAVs' within 0.2%, a decoded WAV's none). What is left of
  the leak goes with how loud the bottom subband is against the top one: their powers' ratio, in
  doublings, is a context of the top subband's scale factor (for the subband below's energy) and
  of its VQ vector's ranks (for its scale factor), a lossless WAV's (`s.2.dts`'s core 0.5%
  smaller). The next subband down, 30, has subband 1's signal in it the same way, weaker and the
  other way: 3 2^-23 of subband 1's values added to its own make its scale factors and VQ vectors
  right a little more often (0.6 and 1.0 points; subbands 29 and 28 with 2 and 3 nothing), so it
  is taken so (m from -2 to 6, the same way), with the same contexts (`s.2.dts`'s core 0.5%
  smaller). Both at the core's rate only: a 96 kHz WAV's 64-band analysis's subbands 30 and 31
  lie mid-band (taking the leaks from them made `Master Audio 5.0 96khz.dts`'s core 9 bytes
  bigger). The rest of the top subband's leak is noise, about 2^-40 of the bottom subband's
  power: the louder the bottom subband against the top one, the more often the top one's VQ
  vector misses (93% of `s.2.dts`'s in their group at a power ratio of 2^30, 55% at 2^36, 25%
  at 2^39), no coefficient of the bottom subband's values (fixed, by block, by channel, or
  delayed) nor any filter of them taking it out, nor a filter of the input's 512 samples (fitted
  to what the encoder's vectors leave of the values, it makes no more of it than the bottom
  subband's values do: 0.77%). Its power is in the encoder's RMS, though, so the top subband's
  RMS rule adds 2^-40 of the bottom one's mean square (its scale factor right 81.6% of
  `s.2.dts`'s time, from 79.2%; its core 0.1% smaller), and its nearness against the level goes
  against that noise too, the root of the level's unit squared and 2^48 times its power (0.13%);
  and the HF VQ groups' scores don't learn from the vectors it swamps (below). That noise is the
  encoder's FFT's at its bin 0 (above: the top subband is that bin's other half), so it goes
  with the bottom subband's value sample by sample, and a value where the bottom subband is
  loud says less than one where it is quiet. So since format 83 (at the core's rate) the top
  subband's vectors' distances weigh each value's squared difference by T^2 / (T^2 + x0^2), x0
  the bottom subband's value at its sample, T 2^25.5 times a quarter of the code book's unit (an
  entry's step times the scale factor), and its groups' scores the same at 2^26, at a mean of 1:
  `s.2.dts`'s core 0.46% smaller (its top subband's vectors 0.28%, its groups 0.18%; 2^25 and
  2^24 0.03% smaller and 2.4% bigger, the boundary order by the weighed distances between the
  entries 0.07% bigger; the subbands below by their bins' other halves, 29 by 2, 30 by 1, 28 by 3,
  nothing), 3 MB of its middle 0.4%, the others within a byte; 1.3% slower on `s.2.dts`.
  Since format 84 the noise is in the boundary orders too. The encoder's values are these and the
  noise, so its choice flips from the first to another where the noise along the two entries'
  difference crosses their boundary: the distance between them is the noise's spread there, the
  root of their squared differences weighed by each value's noise power, 1 + x0^2 / T^2 (T 2^23
  times that quarter of the unit for the vectors, `s.2.dts`'s core 0.2% smaller; 2^23.5 for the
  groups, their W's distance to the power 1.5 as before, 0.3%; the vectors' keys of the distances
  unweighed, from their own first, 0.2% bigger). A missed group's values go onto its boundary at
  the point likeliest under the noise, each moved by its noise power times the gradient's (T 2^20,
  0.17%). With those, the distances' weights are at T 2^26.5 and the scores' at 2^27 (0.1%); the
  RMS rule adds 3/4 of 2^-40 of the bottom subband's power (0.03%); and the scale factor's
  nearness goes against that noise as the encoder's RMS errs by it, twice the value times the
  noise at each sample: the bottom subband's power at each sample weighed by the top one's,
  rather than its mean (0.05%). And each candidate's boundary key is the largest of its keys
  against the nearest few of those nearer than it, rather than against the first's alone (8 of
  them for the groups, 4 for the vectors), as where another lies between the two, the encoder's
  values cross that one's boundary first: 0.5% (the groups' 0.43%; 2 of them 0.28%, 32 as 8),
  in every subband of 16 values, the others' by their distances unweighed (0.03% of that). In all
  `s.2.dts`'s core 1.37% smaller (89641 bytes to 88414), 3 MB of its middle 0.7%, the short
  streams 50998 bytes to 50940 (three 1 byte bigger), the regression set 162745 to 161462;
  `s.2.dts` 7% slower to compress, 4% to decompress.
  Since format 85 that noise goes by the binade of the bottom subband's value: the square of
  2^(e - 1/2), where 2^(e - 1) <= |x0| < 2^e, rather than x0's own, in the boundary orders'
  noise (`s.2.dts`'s core 0.19% smaller), the distances' and scores' weights (0.02%), the RMS
  rule's noise and its nearness's (0.04%) and the margins' unit (0.03%). It is the noise of
  floating point arithmetic, its rounding errors in units of the last place of values the size
  of the bottom subband's, its steps at the powers of 2 of the analysis's units exactly (with
  them a quarter, a half or three quarters of a doubling off, 0.3-0.4% bigger than with none);
  but not the rounding of x0 itself as a 32-bit float (added to the top subband's values at
  any scale, bigger), and not the leak or format 82's bias, which go with x0 itself. A missed
  group's values go onto their boundary with the group whose key binds, the one its largest key
  is against (0.02%), and the scale factor's nearness has the noise's own square in its noise
  too, as the encoder's RMS errs by it (0.02%). In all `s.2.dts`'s core 0.33% smaller (88414
  bytes to 88118), 3 MB of its middle 0.1%, the others within a byte. Format 86 has vqr and scl
  tuned again on format 85's dumps: `s.2.dts`'s core 0.03% smaller, the others within 3 bytes.
  Since format 87 that binade is in the level along the FFT path too (the indexes' nearness's,
  above). The stages bin 0 shares with the other even bins sum its inputs into its value's
  eighths, quarters and halves, each rounded in units of its last place; the inputs themselves,
  the first stage's, are the twiddled values. So bin 0's energy in the sums of the stages it
  shares is the square of its bottom subband's value's binade (as hf_stair2() has it) and its top
  one's square, while the inputs' sum keeps the plain energy: `s.2.dts`'s core 0.13% smaller,
  its even bins' subbands' indexes (in the inputs' sum too, 0.1% less, as the odd bins' get
  bigger; each bin's own last stage by its own binades, the inputs' weight doubled or halved, or
  the stages weighed by their values' size, bigger). Subband 28, bin 14, shares the first of
  those stages, so its HF VQ boundary orders go by that noise too, at a quarter of the top
  subband's power (0.04%; at the top one's power or a sixteenth of it 0.02% less; the distances'
  and scores' weights nothing; subbands 29 and 30, odd bins, by the bottom subband's power
  nothing, and subband 28's RMS rule with its noise power in it bigger). And the scale factors'
  nearness goes by the path's level (above: 0.16%). Those three: `s.2.dts`'s core 0.43% smaller
  (88088 bytes to 87705), the short streams 5 bytes bigger, the others within a byte.
  The encoder's scale factor says where its values' RMS lay, and its group which group's scores
  its values made the least: each bounds the noise, which the model took at its likeliest point,
  on the region's edge or the boundary where the values lay past it, and as nothing within. Given
  such a bound the noise's mean is a truncated normal variable's. The RMS's square errs by D =
  2/16 x n (and n n / 16, whose mean the RMS rule has), a normal variable of variance 4/256 sum
  x_j^2 s_j, s_j the noise power at sample j (hf_stair2()'s at 1.5 2^-40, twice the RMS rule's);
  so given D in the region the noise at sample j has the mean 2/16 x_j s_j over that variance
  times D's mean there (det_trunc(): the normal's density and tails in IEEE's basic arithmetic,
  e^x by its series), and since format 87 the top subband's groups and vectors go by the values
  plus that mean, always (`s.2.dts`'s core 0.66% smaller; at the RMS rule's power 0.04% less, at
  4 times it 0.02%; where the RMS lies outside the region alone, as before, 0.07% less;
  subbands 28-30's the same, their noise 2^-44 of the power along their FFT path, 0.03%, but the
  short streams 0.06% bigger; subband 28's by the bottom subband's binade nothing; the indexes'
  noise given their scale factors' regions, where the region lies within 3 of its sigmas, 0.01%,
  further out bigger). A missed group's values go to the noise's mean given that the
  encoder's group won against the one its key binds to, along the scores' gradient, past the
  boundary (the values' noise sc 2^10 in the scores' units: 0.11%; 2^8.5 or 2^11.5 0.04-0.06%
  less), and where the group was the scores' first too, given that it won against the next one
  (0.06%). And along x the noise's variance left is D's given the region, so the boundary
  orders' spreads lose that much of their part along x (0.02%). In all, with scl and vqr tuned
  again on format 87's dumps, `s.2.dts`'s core 1.28% smaller (88088 bytes to 86957), 3 MB of its
  middle 0.8%, the short streams 50933 bytes to 50892, the others within 2 bytes; the regression
  set 161130 to 159952, the calibration set 170186 to 169010. Since format 88 subbands 28-30 go
  by that mean too (their noise 2^-44 of the power along their FFT path), where the switch, which
  the top subband's comparisons keep, takes the values moved, with the scores of the values taken
  alone (0.04%; by their own comparisons 0.01% less, and slower), and a group's push in the top
  subband goes on, given that the group won against the one the scores of the pushed values rank
  first of the rest too (0.05%; against two more, or the first again, less; the variance left
  along the push's gradient too, 0.01% bigger): `s.2.dts`'s core 86957 bytes to 86877, the others
  within 3 bytes, 3.6% slower to compress.
  A decoded WAV isn't the encoder's input, and its RMS makes the encoder's scale factors less often
  (58% of `open bitrate.dts`'s, 0.7% of its HF VQ subbands'); but its values are the decoder's,
  the indexes dequantized at the step and scale factor, or a VQ vector scaled. So the scale factor
  search tries the entries from 3 below the RMS rule's to 5 above, rebuilds the values as the
  decoder would at each (the indexes nearest them in the quantizer's range, dequantized as it does;
  the VQ vector the two-stage search finds, or the entry most nearly a multiple of the values,
  scaled as it does), and takes the one whose reconstruction lies nearest, where its error is a
  quarter of the next best's at most (its ratio a context): 99.95% of `open bitrate.dts`'s scale
  factors. A decoded VQ subband's scale factor lies 1 to 12 entries above its RMS rule's (the
  vectors' entries are small), so its search goes to 12 above, and where it isn't sure, its best
  is the prediction all the same. But at the 7-bit table's finer entries it lies 13 to 25 above
  (`dtswavsample16.wav`'s a quarter of the time), and a subband of one index among zeros has its
  RMS 12 dB under its peak, its scale factor 6 entries above the RMS rule's (11 at the 7-bit
  table's): so since format 146 the search tries past its window's top the entries about a VQ
  vector's least-squares scale too, and else the two either side of the one whose step puts the
  peak at the quantizer's top (`dtswavsample16.wav`'s scale factors 70 KB to 18 KB, the DTS CD's
  sample's 1.3 KB to 0.9).
  Since format 153 the vector the two-stage search finds at the subband's last scale factor is a
  candidate too, at its own least-squares scale: where the encoder's scale factor lies far above the
  RMS rule's, its vector is a quiet one, which the searches about the RMS rule's don't find where
  the shape search's is another (`dtswavsample16.wav`'s were the core's 35% of the time there, the
  last scale factor 8 or more entries above the search's in 98% of the far misses). And an unsure
  search's best (no entry's error a quarter of the next's) is a nearness of its own, the least sure,
  where it was with the least sure of the rest, right 98.8% of the time against its 35%:
  `dtswavsample16.wav`'s scale factors 17.7 KB to 13.2 KB, its core 10.5% smaller, `padded.dts`'s 16
  bytes, `ES 6.1 16bit.dts`'s 5, FATE's samples 1-2; the rest the same.
  FFmpeg's encoder takes, at its fine steps, the least scale factor whose quantizer range holds the
  subband's peak (`calc_one_scale()`), 3 to 14 entries under the RMS rule's: so since format 133,
  where after 256 tries more than an eighth of the scale factors have lain under its window, the
  search goes down to 16 under it: its streams' scale factors 76-99% the prediction from 33-71%
  (above; since format 135, where its bit allocations are made again, the first guess goes by its
  rule too, below). Every stream's so, the DTS encoders' decodes found finer lattices than theirs as
  near: `ES 6.1 16bit.dts`'s core 11% bigger.
  Since format 91 a lossless WAV's scale factors go by where the encoder's arithmetic may have put
  the RMS (`sf_post()`): the values with the FFT's noise in them, its power at each sample 2.4
  2^-40 of the bottom subband's binade's (`hf_stair2()`) in the top subband, else 2^-43 (the HF VQ
  subbands 28-30) or 2^-42 (the rest; since format 92 by their index error scales, below) of the
  square of the subband's FFT path's level (the indexes', above); their mean square taken as a
  normal variable of the mean and variance that noise makes, each entry's probability that of its
  cell (the run of equal entries' first taking up to the run's value, its last from it on). Where
  the likeliest's is under 0.999, the scale factor is coded by rank: "this one?" for each in turn,
  at its share of what those before it left, calibrated by how often that share has been right (by
  rank, the first, the second, the rest; in 12 buckets of its logit, 24 until format 107; since
  format 105 its odds times the bucket's hits made against those expected over its misses so,
  between its bucket's and the nearer neighbour's, where they had been mixed with the share, which
  left the bucket's rate as its counts grew, not the share's place in it: `s.2.dts`'s core 0.13%
  smaller, its scale factors 0.7%); past the sixth, as its difference from the likeliest; surer
  than that, by the RMS rule's hit flag as before. That noise is the analysis's where the WAV is
  the encoder's input to the bit, its indexes then the audio's 99.66-99.92% of the time (the
  lossless WAVs' streams at hand), so
  the posterior is taken only where the stream's indexes have been the
  audio's 99.5% of the time, after a 5.1 frame's 2560 of them; a clipped decode's are 79-83%
  (FATE's), another encoder's 97.5-99.2% (FFmpeg's 7-frame DTS-HD MA samples), and without that
  switch their cores were 1-7% bigger. `s.2.dts`'s scale factors 20768 bytes to 15841 (the top
  subband's 12188 to 9409, subbands 28-30's 4539 to 3275, the rest's 4042 to 3157), its core 5.7%
  smaller; the other lossless WAVs' 0.1-2.9%, FFmpeg's 7-frame DTS-HD MA samples' 0-2.3% bigger,
  FATE's `dts_es.dts`'s 0.3%, the rest as they were. Every scale factor this way, the short
  streams were 1.2-1.8% bigger (the counts start from nothing, and the rule's hit flag knows the
  sure ones); with the RMS rule's own noise for the top subband's (3/4 of 2^-40), `s.2.dts`'s
  first 3 MB and 3 MB of its middle 0.7% bigger; behind a switch by whether the likeliest or the
  RMS rule's guess had been the encoder's more often, `s.2.dts`'s core 2.3% bigger; with the
  noise's power adapted to each stream, 12 bytes less in the regression set. Since format 92 the
  ADPCM subbands' noise goes by their index error scales (above) too: 2^-44 of the level's square
  times 2^((s - m) / 8), s the subband's scale and m the mean of the subbands', as the scale says
  how far the WAV's analysis is from the encoder's there: `s.2.dts`'s core 0.19% smaller, the
  regression set 0.12%; by 2^((s - m) / 4), 0.15% bigger than that (at 2^-42); the HF VQ
  subbands by their FFT partner's scale (subband 31 - b), or the top subband by subband 0's, 0.14%
  and 0.25% bigger. Since format 94 the top subband's posterior is by sampling instead (`sf_mc()`):
  the values with that noise drawn 4096 times (since format 96; 256 before: `s.2.dts`'s core 0.07%
  smaller), as the HF VQ's are (below), each sample's mean square counted in its cell. Where the
  subband is weak against its noise, the mean square's distribution is skewed, where the normal one
  isn't: `s.2.dts`'s core 0.13% smaller, the short streams 6 bytes; subbands 28-30's and the rest's
  this way, at any power of their noise from half to 8 times theirs, 0.1-1.4% bigger with 256
  samples, the same with 4096.
- **The ADPCM predictors**: Levinson-Durbin on the autocorrelation of the subframe's subband samples
  and the 4 before them (unwindowed: with a sample fewer or more at either end, the entry nearest is
  the encoder's 14-24% of the time), then a search of the code book in two stages: the nearest of
  64 codewords, each standing for a block of 64 entries (64 g to 64 g + 63), then the block's entry
  nearest the coefficients. The codewords aren't the decoder's: `tools/pvqblocks.py` learns them
  (`pvqblocks.inc`) from five DTS-HD MA streams' predictors (`./mk.sh pvqdump`), by learning vector
  quantization from the medians of their blocks' entries. The entry nearest of all is the
  encoder's predictor 88-91% of the time, the two stages' 99.6-99.8% (98.7% of `s.2.dts`'s with the
  codewords learned from the other four's alone). (Its misses gave it away: where the nearest of
  all isn't the encoder's, the two are in the same block of 64 1.6% of the time, and the encoder's
  is its block's nearest 96%.) The predictor is coded as its block's rank, then its rank in the
  block (`vqr`, each as a bucket and the bits below its top): both are first 99.76% of `s.2.dts`'s
  time, where its rank among all was first 89.5% (its core 11.7% smaller, FFmpeg's
  `master_audio_7.1_24bit.dts`'s 16.1%, `3-1.dts`'s 7.8%). Where the nearest of all has been the
  predictor clearly more often than the two stages (another encoder's), the blocks go by their
  nearest entries instead. The encoder's ADPCM runs closed, so the 4 samples before the subframe are
  the decoder's, not the audio's (they differ by the quantization's noise): its LPC, its PMODE's
  gain and the residual its scale factor and ABITS go by start from them (84.9% before; `s.2.dts`'s
  core 4.8% smaller, 3 MB of its middle 11%). A decoded WAV's are the audio's own, as its values
  are the decoder's. Whether a subband predicts (PMODE) follows the gain of the entry the encoder would
  choose: from 2^(6/4) over the subframe it does, 98% of the time, but only where the subband isn't
  quiet: the encoders seen never predict one whose RMS over the subframe is under 100, at any gain
  (`s.2.dts`'s subbands that would gain predict 2.4% of the time from 99.5 to 100, 97% from 100 to
  100.5), nor an HF VQ subband (none of `s.2.dts`'s 64 that would gain, nor of the other lossless
  WAVs' 86), so such a subband's PMODE goes as a gain of none (`s.2.dts`'s core 1.6% smaller, its
  RMS rule's scale factor under 100 taken for quiet; by the RMS itself 0.05% more, by the VQ
  subbands 0.03%). Nor do they predict where they take a transient (none of `s.2.dts`'s 9353),
  which they do in a subband b below 20 where the energy rises from a subsubframe to the next by
  8 (19 + b) / 19 times or more, to 0.1% in each subband: of `s.2.dts`'s subbands below 20 that
  would gain, the 2441 that rise that much or more don't predict, and of the 216367 that rise less
  130 don't, at any distance from it down to a 64th of a doubling (FFmpeg's
  `master_audio_7.1_24bit.dts` the same). The rise in eighths of a doubling past that threshold is
  a context, tr (`s.2.dts`'s PMODEs 3.2 KB to 1.3, its core 1.9% smaller, at a threshold the ABITS
  moved, as formats 60 and 61 had it; at the subband's, 0.97 KB); and a subband that doesn't
  predict where its gain says it would, from a rise of 3 doublings, has its ABITS guessed by its
  values from the rise on (0.03%). A decoded WAV's values
  less the decoder's prediction are its dequantized indexes, so where the scale factor search's
  rule is taken, the first of the order's first 1024 whose prediction leaves values that fit a
  quantizer's lattice (by the bit allocation search, to a 64th of a step squared a value) is put
  first (its block, and it in its block): `open bitrate.dts`'s predictor was then the first 97.86%
  of the time, from 78% (96.68% by the first 16, which miss 2.4% of its predictors and 8.4% of `ES
  6.1 16bit.dts`'s: with 1024, their cores 4.6% and 3.1% smaller; all 4096 find more that fit by
  chance). But others fit nearly, where their predictions lie near the encoder's: so where the one
  that fits isn't within a 1024th of a step squared a value (as the encoder's nearly always is: of
  the 7648 of `ES 6.1 16bit.dts`'s first fits within it, none was another's), the rest of the 1024
  are tried on its lattice and the nearest taken, the first of equals (`open bitrate.dts`'s
  predictor then the first 99.82% of the time, `ES 6.1 16bit.dts`'s 99.38% from 90.60%: their cores
  16.2% and 21.3% smaller, FATE's `dts_es.dts` 3.6%). (They are tried in turn until one fits, the
  order's next taken from a heap; where none has fitted in a quarter of the tries, as in
  `96-24.dts`'s core, the first 32, a try there counting as none fitted where none of its first 4
  did: one coded against the last one, or by the values under X96's vectors, below, counts as a try
  none fitted.) A prediction's values are tried at the ABITS within 3 of the one last seen at their
  energy in a subband that predicts, and since format 210 up to 3 over the one a subband that
  doesn't predict last had at the energy of the values unpredicted, where that is more:
  `dtswavsample16.wav`'s encoder gives a predicting subband about the ABITS it would give it
  without the prediction, 4 to 12 over the one seen, and 16220 of its 17047 predictors whose values
  fit their lattice to a 1024th went unfound. With their WAVs, the 36 runs 361688 bytes to 358063
  (1.0%: `dtswavsample16.wav` 13.0%, its predictors 4896 bytes to 1565, Fire 0.7%, `padded.dts`
  0.1%; `ES 6.1 16bit.dts`'s two decodes 3 and 5 bytes bigger); without them the same; and
  `dtswavsample16.wav` 23% faster both ways, its searches ending sooner. (Every prediction tried up
  to 12 over the one seen, `dtswavsample16.wav` 117 bytes smaller again but 8 other runs 1 to 31
  bigger, their predictors' fields alone: a prediction before the encoder's in the order fits a
  finer lattice by chance; those ABITS tried only where none of the order fitted within 3, a fifth
  of the gain.) As fast as format 209 elsewhere (by 60 runs paired with its build, within 2%: FATE's
  `dts_es.dts` with its WAV 1.7% more time decompressing, its 90% interval -0.4% to 2.7%, the DTS:X
  sample with its WAV 1.7% less); by the medians of 15 runs interleaved with it, twice, every sample
  of the check list over 300 KB/s both ways, the least FATE's XCH sample without its WAV
  decompressing, 320 (format 209's build 314). Since format 212, where the search takes the order's
  first 32 alone, a subband in which an eighth or more of its last fits (8 or more) were found 16 or
  more down the order takes the first 256: in `ES 6.1 16bit.dts`'s 16-bit decode, whose noise leaves
  most searches without a fit, so that it takes the first 32 throughout, 460 predictors that fit
  lay 32 to 512 down, 442 of them in subbands 20 to 27 (its run 2.2% smaller; taking the first 1024
  there, 1.9%, and 25-30% slower).
  A subband that doesn't predict has its values as they are on a lattice, so PMODE's
  context there is how they fit the one the bit allocation search finds in them (to a 64th of a step
  squared a value, to 16 64ths, worse): `open bitrate.dts`'s subbands that fit to a 64th don't
  predict 465734 times in 465747, those that fit to 16 64ths do 92% of the time (its PMODEs 1712
  bytes to 467). A transient's values fit two lattices, before it and from it on (the bit allocation
  search's, below), and no one: where the search takes such a fit, its distance is the context's
  (`ES 6.1 16bit.dts`'s core 4.5% smaller, `open bitrate.dts`'s 9.3%, FATE's `dts_es.dts`'s 2.1%).
  The search is the one ABITS would make, kept for it.
- **The high-frequency VQ vectors**: a two-stage search, a group of 32 entries, then the entry of
  the group nearest the samples (by 16 / the scale factor); coded as the group's rank and the
  entry's (92% and 93% of `s.2.dts`'s first). The DTS-HD Master Audio encoders' group isn't the
  one whose centroid is nearest, for any centroids made of the entries: nearest the mean of the
  entries each scaled to unit energy, times 0.9 their mean norm (`HF_GC` in `anal.inc`), is their
  group in 61.3-89.0% of the vectors of the five such streams here (81.2% of `s.2.dts`'s; the
  entries' plain mean less). Their silences (the samples all 0: 4.5% of `s.2.dts`'s vectors, 30.6%
  of `Master Audio 7.1.dts`'s) take group 0's entry 0, which those centroids put far down; their
  quietest vectors (`Master Audio 5.0 96khz.dts`'s first third, at the least scale factor) go to
  the groups of small entries; most other misses are near ties. So the groups go by a score
  learned from those five streams' vectors (an averaged perceptron's: `hfgroups.inc`, by
  `tools/hfgroups.py` from `./mk.sh hfdump`'s vectors; as a distance, |16 x / sc - W_g|^2 + e_g),
  and the model learns on as it codes: where its first group isn't the encoder's, the vector is
  added to that group's weights and taken from the first's (1/512 of it, the step halving as the
  steps double from 1024, to 1/16384). Each of the five left out of the learning, its first group
  is the encoder's in 90.8-97.1% of its vectors (`s.2.dts`'s 91.5%) and its core is 5.1-18.3%
  smaller (`s.2.dts`'s 7.6%, `Master Audio 5.0 96khz.dts`'s 18.3%); learned from all five, as
  here, 91.9-97.3% (`s.2.dts`'s core 8.3% smaller, `Master Audio 5.0 96khz.dts`'s 21.5%,
  `3-1.dts`'s 10.2%). FFmpeg's `xll_*` samples, in none of the learning, go from 45-62% to 86-94%
  (their cores 1.4-3.2% smaller). Where the top subbands' leak is 2^32 times their power or more
  (above), the scores don't learn from the vector: its group is the noise's as much as the
  scores' (`s.2.dts`'s core 0.3% smaller, the other streams the same). Nor from one whose peak is
  over 8 times the code book's (format 69): where the WAV isn't the encoder's input, as at a splice,
  a few such moved the scores so far that `s.2.dts`'s first 1.2 MB twice over had 18% of its
  second copy's groups wrong, from 6% (the pair 10315 bytes, now 9346). A score fitted to
  `s.2.dts`'s own vectors makes about 91% of
  them, no more: the rest isn't a function of the samples as the analysis has them. Where the
  encoder's search and the model's differ, it is nearly always a near tie, so how far the first
  beats the second is a context, by doublings from 1/256 of the first's distance (by the
  centroids: 40% of `s.2.dts`'s first 3 MB's groups within 1/256 were the first, 54% within 1/64,
  83% from 1/32 to 1/16, 99% from 1/8; from 1/16 before, its core 1.4% smaller). A lossless WAV's
  vectors miss by the encoder's arithmetic, though, so there how far the nearest beats the next goes
  against the channel's level times the scale factor (at the core's rate, since format 82, the level
  along the subband's FFT path, above: `s.2.dts`'s core 0.1% smaller), by doublings from 2^-23
  (`s.2.dts`'s encoder took subband 28's nearest 97% of the time within 2^-19 of that, 49% within
  2^-24; by the nearest's distance, 63% within 1/256 of it and 99% by 16 times it), while that has been wrong
  where sure (8 or more) no more than 2 times more often than the other: a decoded WAV's vectors
  are nearly its own, and miss at near ties by the nearest's distance (`s.2.dts`'s core 0.3%
  smaller, FATE's samples within 2 bytes). That margin, by doublings from 2^-25, is a context of
  its own too, the groups' as well (their scores run 2^19 times the vectors' distances: half of
  `s.2.dts`'s groups within 2^-4 of the unit were the first, 98% from twice it), of a counter, an
  APM and a mixer; and so is how many of the vectors lie within 2^-19 of the unit of the nearest
  (the groups' within 2^-20; both within 2^-18 before format 74: `s.2.dts`'s core 0.18% smaller)
  (0, 1, 2, 3-4, 5-8, more): where the encoder's arithmetic makes another its choice, which one;
  with vqr tuned again on them (`s.2.dts`'s side information 0.7% smaller). A rank that isn't the
  first is coded as its bucket (1; 2-3; 4-7; ...) in unary, then its bits below the bucket's top,
  and each bucket's flag past the first goes by how far the next bucket's first candidate lies
  from the best against this one's, in doublings: how many lie near goes by where the keys jump
  (`s.2.dts`'s core 0.7% smaller; the bits below a bucket's top by the same, 18 bytes more).
  Where the group isn't the scores' first, the encoder's values lay past the scores' boundary
  between the two, so the vectors go by the values moved onto it, along the scores' gradient, where
  that has ranked the encoder's vector higher clearly more often than the values as they are
  (`s.2.dts`'s top subband's vector the nearest 63.1% of the time there, from 62.2%: its core 0.1%
  smaller; FFmpeg's `master_audio_7.1_24bit.dts` and `3-1.dts` keep the values as they are); and
  the groups' near ties are counted too, in their unit's terms (0.06%). And where the RMS rule's
  region of the encoder's scale factor (with the top subband's leak's noise) doesn't hold the
  values' RMS, the encoder's values were louder or quieter than these, so the groups and the vectors
  go by these scaled into the region (a sixteenth of the way, just past its edge; a quarter
  before format 74, `s.2.dts`'s core 0.1% bigger), where that has ranked the encoder's group higher
  clearly more often than the values as they are (`s.2.dts`'s top subband's group the first 64.3% of
  the time there from 62.7%, its vector the nearest 59.8% from 58.3%: its core 0.5% smaller).
  Since format 87 a lossless WAV's top subband, at the core's rate, goes by the noise's mean given
  the region instead, always (below), and a missed group's values to its mean past the boundary.
  Where the first isn't the encoder's choice, the others go by how near their boundary with the
  first lies to the values, rather than by how near they lie: as the encoder's values are a little
  off these, its choice is one whose boundary they crossed, the nearer the likelier. So a rank past
  the first is in the order of the key's excess over the first's over the distance between the two
  entries (the boundary's distance from the values), or between the two groups' W to the power 1.5
  (as the scores have been learned, better than the boundary's 1: 0.3%; the centroids' to the
  power 1; X96's as well): `s.2.dts`'s core 2.3% smaller (its top subband's HF VQ 31.5 KB to
  29.5), 3 MB of its middle 1.7%, the other lossless WAVs 0.1-0.5%. (The ADPCM predictors' blocks
  and entries in that order make nothing.) The margin against the level then goes in its terms
  too, the second's boundary key against the unit (the groups' 2^-22 of it, the vectors' 2^-5, as
  their W, in 512ths of the vectors' units, run to the power 1.5: 0.5%), and in the top subband
  the unit has the leak's noise in it, the root of its square and that of 2^46 times the noise's
  RMS times the scale factor, a quarter of what the scale factor's nearness takes (0.2%). A
  decoded WAV's values are the vector's, scaled, whatever the encoder searched, so where the entry
  nearest of all lies within 1/64 of the values' energy, the groups go by their nearest entries
  instead (each at 16 times the nearest of all at most): 99.98% of `open bitrate.dts`'s groups
  first, where the centroids' order makes 94%. A lossless WAV's subbands keep the scores' order.
  Since format 205, where the scale factor search's rule is taken, the nearest entries are found
  for every vector, and the groups go by them wherever the nearest of all lies nearer than 0: the
  decoder rounds the vector's values, so at the small scale factors the nearest lies within 1/64 of
  the values' energy only now and then, though it is the vector (the coded one the nearest of all,
  or tied with it, in each of `padded.dts`'s 33585 vectors); and since format 7 the search had run
  past the first 2048 vectors only where it had been near in an eighth of them, else in every 64th:
  `padded.dts`'s quiet start, near in fewer, left its louder rest to the scores' order. Its groups first 71.6% of the time to 78.7%, `dtswavsample16.wav`'s
  98.3% to 99.97%; with their WAVs, the 36 runs 388757 bytes to 376190 (3.2%: `dtswavsample16.wav`
  16.1%, the 16-bit decodes of `ES 6.1 16bit.dts`, `open bitrate.dts` and FATE's `dts_es.dts` 8.2%,
  7.4% and 3.5%, FATE's `dts_es.dts`'s 24-bit one 4.4%, `padded.dts` 1.6%; FATE's XBR XCH sample,
  the DTS:X sample and `ES 6.1 16bit.dts`'s 24-bit decode 2-3 bytes bigger); without them the same.
  Against it: within 1/4 of the energy, 1548 bytes bigger in all (those three as before); where
  the decoded WAVs' families take the decisions (dw_rule()), `3-1.dts` 78 bytes bigger (its first
  frames' noise). By 60 runs paired with format 204's build, FATE's `core_51_24_48_768_0` sample
  with its WAV 1.7% less time decompressing (the scores' orders left out where the nearest entries
  rank); by the medians of 15 runs interleaved with it, twice (the host slow then), every sample of
  the check list over 300 KB/s both ways, the least FATE's X96 sample with its WAV compressing, 328
  (format 204's build 331). But the decoder rounds, so which entry's decode the values are goes
  by the values rounded to whole units: where several entries decode so, they are all as near (102
  of them at the small scale factors of `padded.dts`'s quiet parts, where their values decode to
  0s; there such vectors cost it 5.5 KB), and the decode says nothing of which the encoder chose,
  though it chose some far more often (the zero vector 13% of the time there, two others 6% and
  5%); and where one alone does, the distances to the values unrounded can rank another first. So
  since format 208 the entries whose decode is the values rounded, as often as the encoder has
  chosen each so (plus 0.4; the counts halved at 2^14 in all), give the groups' and the entries'
  probabilities, outside predictions to vqr's mixers: with their WAVs, the 36 runs 367309 bytes to
  362654 (1.3%: `padded.dts` 2.5%, FATE's `dts_es.dts`'s 24-bit decode 1.2%, `dtswavsample16.wav`
  0.2%; none bigger); without them the same. By the entries that decode to 0s alone, 2388 bytes
  bigger in all (and with those alone, ordered by the counts too, 128 smaller, but five of FATE's
  samples 1-8 bytes bigger). The entries are found by their first value (those whose first value
  decodes to the values' first, from an index of them by it), those that decode to 0s kept by scale
  factor as first asked: by 60 runs paired with format 207's build, FATE's `core_51_24_48_768_0`
  sample with its WAV 1.4% more time decompressing (its 90% interval -0.8% to 2.1%), the rest
  within 1%; by the medians of 15 runs interleaved with it, twice (the host slow then: format 207's
  build the DTS:X sample without its WAV 311 KB/s compressing), every sample of the check list over
  300 KB/s both ways, the least that one, 314 decompressing and 315 compressing. Since format 209, where none decodes to the values in a 16-bit decode,
  whose rounding leaves them about 13 units RMS from their vector's decode in `open bitrate.dts`'s
  top subbands, each group's counts, and then each entry's, times e^(-d / 2 s2) (d its distance,
  its nearest entry's, past the nearest's, s2 the values' mean square from the coded entries'
  decodes, a running mean, from the 16th such vector on) give those probabilities: with their WAVs,
  the 36 runs 362654 bytes to 361688 (0.3%: the 16-bit decodes of FATE's `dts_es.dts`, `open
  bitrate.dts` and `ES 6.1 16bit.dts` 3.1%, 2.4% and 0.2%); without them the same. In 24-bit
  decodes too, 9 bytes bigger in all. As fast as format 208 (by 60 runs paired with its build,
  within 0.9%): its work is in 16-bit decodes, none of which is on the check list. By the medians
  of 15 runs interleaved with it, twice, once the host had steadied (on a slower host for an hour
  before, format 202's build too had the DTS:X sample without its WAV under 300 KB/s, though its
  instruction counts there are format 209's), every sample of the check list over 300 KB/s both
  ways, the least the DTS:X sample without its WAV compressing, 320; and by 15 more interleaved
  with format 202's and 208's builds, that sample 335 compressing and 332 decompressing (202's
  build 329 and 338), FATE's XCH sample without its WAV 396 and 398 (402 and 396).
  Since format 93 a lossless WAV's groups and entries go by a Monte Carlo posterior too
  (`hf_mc()`): the encoder's choice made on samples of its noisy values (the noise about
  each value at 3 2^-40 of the square of the bottom subband's binade in the top subband, at 2^-41 of
  the square of the level along the subband's FFT path in subbands 28-30, 2^-40 before format 98:
  `s.2.dts`'s core 0.05% larger), those whose mean square
  the scale factor's region doesn't hold left out, each sample's group by the learned scores' rule
  and its entry the group's nearest. Each candidate's share of the samples gives each decision of
  its rank its probability, one more input to vqr's mixers (its stretch doubled). Alone, the
  posterior codes about as the model does (3 MB of `s.2.dts`'s middle: the top subband's groups 407
  bytes against the model's 420, its entries 457 against 459), but the two differ, and mixed at a
  fixed weight they code 6% less than either. As the mixers' input: `s.2.dts`'s core 1.41% smaller
  (81703 bytes to 80550), 3 MB of its middle 0.9%, its first 3 MB 0.2%. The samples are the normal
  distribution's 256 quantiles in an order of each value's own (the same everywhere, in IEEE's basic
  arithmetic), a pass of them in another pairing where few were kept, the sampling stopping once 32
  kept agree on both, or 1024 have been kept after a pass (at most 2048, in at most 32 passes, or 8
  where none is kept), each sample counting 1/80 of a sample to each candidate (since format 96:
  `s.2.dts`'s core 0.32% smaller; formats 94 and 95 kept 256, at most 512, in at most 8 passes, a
  1/20 each, 0.19% smaller than format 93's 128). Since format 96 the samples are made four at a
  time, the scores' least found in AVX2, and each entry's nearest by a key in 64 bits (each distance
  is 256 y y plus 2^21 sc (2^11 sc e - y v), e the entry's energy): the same choices in a third less
  time, so four times the samples for a tenth more time: `s.2.dts`'s core compresses in 78 seconds
  where format 95's took 71 and format 92's 38 (3 MB of its middle in 2.10 seconds, as format 95).
  Since format 99 how sure the posterior is, its likeliest candidate's share in 8 classes, selects
  the first of vqr's mixers' weights and one of its tables' rows (`s.2.dts`'s core 0.07% smaller,
  0.11% with vqr tuned again on it, the short streams 0.03%; whether the likeliest is the order's
  first too, or 5 or 12 classes, the same; in the other mixers' indexes, bigger). Uniform noise of
  the same variance made 3 MB of its middle 3 bytes bigger and a triangular one the same, and the
  groups' samples at 2/3 or 5/6 of the noise's power (the entries' at all of it) within a byte.
- **The LFE**: the WAV's LFE channel decimated by a filter near the decoder's 512-tap interpolation
  prototype, then quantized by the scale factor nearest its RMS. dtsdpack decimates by the prototype
  and corrects it with a 13-tap filter at the LFE's rate that a least squares fit learns as the
  stream goes (forgetting, ridged; solved by LDL' in doubles, in IEEE's basic arithmetic, each entry
  of the factors a dot product of those before it; before format 195 in a small deterministic soft
  float, each summed exactly at its largest term's scale, then rounded). Each value
  counts by 1 over its step squared (its error in steps is what the coder pays for), and the fit
  forgets 1/32 of the past each subframe (1/128 before, unweighted: `s.2.dts`'s first 3 MB 2.7%
  smaller, FFmpeg's `master_audio_7.1_24bit.dts` 1.8%, `s.2.dts` 0.1%, the XXCH samples 0.3%
  bigger). A decoded WAV's LFE is the decoder's interpolation of the LFE values, 8 of them in each
  of its samples, so a second fit has the last 7 values too, with which it sees the next alone; the
  one whose predictions have been the values more often lately is taken (`ES 6.1 16bit.dts` 10%
  smaller; some lossless WAVs' streams gain too, `Master Audio 7.1.dts` 3.5%). A third fit has the
  prototype's decimations by 32 around each value (those halfway between too, where the LFE's rate
  aliases the filter's band), 27 of them, and forgets 1/2048 of the past a subframe (refitted every
  16th): the encoders' filter doesn't change, so over a long stream that one learns it far better,
  while over a short one the first, learning faster, is often the better (`s.2.dts`'s LFE values
  99.3% their prediction from 96.7%, its core 2.6% smaller). And the DTS-HD MA encoders' filter is
  the same in every stream: a fourth, fixed, is the third's fit to all of `s.2.dts`'s values (99.8%
  of them; `lfefilter.inc`, below), taken from a stream's start where it is the better (`s.2.dts`'s
  LFE 3184 bytes to 223, its core 3.0% smaller in all; FFmpeg's `master_audio_7.1_24bit.dts`'s LFE
  262 bytes to 44, its core 5.9%, `s.2.dts`'s first 3 MB 3.0%; `Master Audio 7.1.dts`'s, which no
  linear filter of its WAV's makes, 0.4% bigger). FFmpeg's interpolation is the same in every decode
  too: a fifth, fixed, is that fit to `ES 6.1 16bit.dts`'s, FATE's `dts_es.dts`'s and `96-24.dts`'s
  values (`lfefilterd.inc`, below), the interpolation undone (in large weights that nearly cancel:
  ridged by 10^-10 of the mean diagonal, as more makes fewer of the values), which makes 90-99% of
  theirs (`dts_es.dts`'s 93% where fitted without it), and is taken where it is the better: from a
  decoded WAV's first values, which the fits haven't learned yet (FATE's 7-frame `dcadec-suite`
  streams with an LFE 18-21 bytes smaller each, their LFE 51-53 bytes to 31-33: their values all
  made but where the WAV is silent or ends). A lossless WAV's choices are the same as without it.
  But `Master Audio 7.1.dts`'s encoder decimates its LFE by another filter at each place of a
  frame's values (8 a frame: a fit at each makes 90% of those that aren't 0 within half a step, the
  one fit 10%). So a sixth is the third at each place apart (format 68; 16 of them, a longer frame's
  16th and later places sharing one), which once learned makes 93% of its values, the best of the
  others 30% (its LFE 1990 bytes to 502, the stream 22% smaller). They are refitted only where the
  first five missed more than a quarter of the values since the last refit: every time, they'd cost
  nearly as much as all the other fits (`s.2.dts`'s first 1.2 MB 1.6% slower to compress). A DTS:X
  encoder (the Cymatics stream's, above) rounds its LFE values up, to the integer at or above, not
  to the nearest: they lie half a step above every fit's prediction, which made 50% of its loud ones
  (the error otherwise about a quarter of a step, white; a silent LFE exactly 0). So each of the six
  has a second prediction half a step up (less a unit, so that 0 stays 0), taken where it has been
  the value more often (format 117: 81% of those values; the stream's core 2690 bytes smaller, `ES
  6.1 16bit.dts`'s 23). And the third leaves out a value further from its prediction than 4 times
  its error's running RMS (in steps, of the last 64 or so, 1 at the least), once it has had 64, so
  that the few it can't explain don't pull it from the rest; the RMS takes those in too, but at most
  100 times its mean square, so that where the fit goes wrong for long it learns again (the Cymatics
  stream's core 659 bytes smaller again, the others the same; the other fits too, `Master Audio
  7.1.dts` 13-22 bytes bigger). Of the twelve predictions (the six, and each half a step up) the one
  taken is the one that has been the value most often lately; since format 123, the one that has
  been the value most often among those whose best's prediction had the same sign and as many steps
  from 0 (under 4, 16, 32 or more; their counts halved every 32 values of the class), where that
  choice has lately made more than 4 more of the values than the best (the two counts halved every
  256). The Cymatics stream's fits err differently by sign and size (its best fit's values less its
  predictions, half a step of which is the encoder's rounding up, 0.2-0.8 steps by size where it
  predicted above 0, 0.6-1.0 below): its LFE values the prediction 88.6% of the time, from 85.2%,
  its core 2.6% smaller; the other streams' the same but `Master Audio 7.1.dts`'s, 89.3% from 89.2%.
  Since format 127 each of the twelve comes again less a fit of its error, a + b x / 64 steps for
  a prediction of x steps, a and b for each sign of x, learned by least mean squares (normalized,
  1/32 of the way at each value within 2 steps of it; 1/16 or 1/64, the Cymatics stream's core 169
  and 82 bytes bigger): its fits' values are a little more than 0.7% bigger than the predictions,
  those near 0 a sixth of a step nearer it, which by-class means (a bias for each class) caught
  only in part. Of the 24 the one taken is as before, those as they are first where the counts
  tie: where a prediction is the encoder's value but for its rounding, as `s.2.dts`'s fixed
  filter's, its error is where in the step the values lie, and less a fit of that they would miss
  (with the twelve corrected alone, `s.2.dts`'s core came 2.1% bigger). The Cymatics stream's LFE
  values are the prediction 93.8% of the time, its LFE 13.1 KB to 7.7, its core 7.9% smaller;
  `ES 6.1 16bit.dts` 6 bytes bigger, `Master Audio 7.1.dts` 3, the others the same within a byte.
  Since format 139 an LFE value's hit flag (the hit family's) goes by how many of the 24 make its
  index too, each weighed by how often it has been the value lately (the counts the choice goes by,
  plus 1), in 0-15 where a subband sample has its loudness nearness, nl, which an LFE value has no
  use for: of the Cymatics stream's values, those where all 24 agree (42% of them) are all the
  prediction, those where 8 or fewer do 72% of the time or less. Its core 254 bytes smaller (0.4%),
  `ES 6.1 16bit.dts`'s 28 (1.2%), the regression set's 23 bytes, the calibration set's 16,
  `s.2.dts`'s 3 bytes bigger; unweighed, the Cymatics stream's 7 bytes less. The count for the
  alternative too, for the flag after a miss, gained nothing (3 bytes bigger: it goes with how near
  the boundary the prediction lies, which that flag has), nor did means or medians of the
  predictions in the place of the one taken, which make the value less often (the best, the median
  of the three that have been the value most often, 93.69% of the Cymatics stream's values, the one
  taken 93.80%); nor the likeliest other value by the same weighed count as the alternative (where
  the two differ, the alternative as it is, the prediction's other neighbour, was the value 1886
  times, the count's 565), nor the last value's error fed back into the prediction (fewer values
  made at any weight), nor the choice by finer classes or faster counts (the best 93.75%). Since
  format 140, where the binding mixes two WAV channels with a gain before the mix (a DTS:X
  encoder's downmix, which takes level -8), the two fixed filters' predictions come at that
  downmix's gain, 23170/32768: the Cymatics stream's LFE runs at 0.69-0.70 of `LFE_W2`'s where it
  is loud, as its core's channels do at 0.707092 of the WAV's, and those two had been the value
  only in its silences (43% of the values). Its LFE 1.4% smaller (8272 bytes to 8155), its core
  0.19%; at 0.695, a little less. Its encoder's filter is not quite those, though: over frames
  7000-13000 that gain falls to 0.50-0.61. With hit and smp retuned at -8 on its dumps, 71 bytes
  more: its core 60907 bytes to 60720 (0.31%).
  The LFE scale factor comes after the samples in the bitstream; the model codes it with the first
  of them (the subframe's values as predicted, for the ones not yet coded), and the samples against
  the predictions at its step. That step is the 7-bit table's entry times 0.56 (the quantizer's
  0.035, times 16) exactly, as the encoder quantizes by it; FFmpeg's decoder rounds it to an
  integer, so a decoded WAV's LFE (where the scale factor search shows the WAV decoded) has its
  values times the rounded one. A quiet LFE's steps come to one unit or a few, which rounding puts
  up to 79% off (a lossless WAV's were rounded too before: FFmpeg's `master_audio_7.1_24bit.dts`'s
  LFE took 2248 bytes, now 262, its core 30% smaller; `s.2.dts`'s core 2.4%, `Master Audio
  7.1.dts`'s 1.0%).
  FFmpeg's decoder makes each LFE value's 64 samples from it and the 7 before (`lfe_fir_float_c()`,
  8 of `ff_dca_lfe_fir_64`'s coefficients each), in floats, the WAV having them floored to its
  resolution; so a value is the least squares solution of the 16 from it whose interpolations are
  the 1024 samples from its own, the 7 before it known: a fixed filter of those samples less a fixed
  combination of the 7 (`lfels.inc`; the WAV's rounding 3.7 times as strong in it). Since format
  135 that is the fifth prediction where the WAV is decoded at the core's rate (LFE_W2D, a fit of
  it, before): on FFmpeg's decode of its encode of `s.2.dts`'s first 3 MB, 5058 of its 5072 LFE
  values within 0.04 of a step, all but the last 14, whose samples pass the WAV's end (`ES 6.1
  16bit.dts`'s too where a step is 8 or more of the decoder's integer LFE units; its quiet
  stretches' steps, a few units or less, the integers blur). Before the scale factor, though, a
  value after the subframe's first has only predictions for some of the 7 before it, and the
  inversion makes their errors grow, 2 to 4 times from one value to the next (where the values' own
  errors are a fair part of a step, the eighth is off by as much as the values). So the scale
  factor's first guess is there the one of four that has been right most often: the RMS rule's,
  FFmpeg's encoder's rule on the predictions' peak (`calc_one_scale()` at ABITS 11, its LFE units
  128 times the decoder's), the least whose step puts that peak within 3/32 of 127, and the RMS
  rule's on LFE_W2D's predictions. The FFmpeg encodes' LFE 6.0 KB to 0.3 KB (their scale factors
  the second's 95.5-96.9% of the time); `ES 6.1 16bit.dts`'s 14 bytes bigger (its scale factors'
  guesses, by the RMS rule, a little less sure), FATE's `dts_es.dts`'s 12 smaller. But the
  inversion stays exact where the values before are the decoder's, and they are where the step is
  right: so since format 136 a fifth (`lfe_lattice()`) is the scale factor, from 8 below the first
  two's to 8 above, at which the subframe's values decoded as FFmpeg's decoder would have them
  there (each the inversion's from the WAV and the values so decoded before it, rounded to the
  step) lie nearest their lattice points, where they lie within 0.06 of a step at the root of their
  mean square, some of them not 0 (at a wrong step the values before go wrong, and the rest drift).
  It is so for 99.5% and 100% of the LFE scale factors of FFmpeg's encodes of `s.2.dts`'s first 3
  MB and of the noise, all right, and 87.7% of `ES 6.1 16bit.dts`'s, all right (the rest are where
  its LFE is quiet): the FFmpeg encodes' LFE 0.3 KB to 71 bytes, `ES 6.1 16bit.dts`'s 13 bytes
  smaller again, `dts_es.dts`'s 2.
- **The transients**: a decoded WAV's subband with a transient (TMODE) doesn't fit one scale
  factor's lattice. So, its ABITS known, the subsubframe from which two scale factors' lattices
  (each the best of 3 below its part's RMS rule's to 5 above, and of the two about its peak's) fit
  4 times better than one, is its TMODE's prediction, the ratio a context: `ES 6.1 16bit.dts` 9.9%
  smaller. Where none does and one fits within a 64th of a step squared a value, it has none.
  Until format 146 such a fit was none before the split was tried; but where a transient's first
  part is quiet, its scale factor far under the second's, its values lie near 0 on the second's
  lattice and fit it that well: the DTS CD's sample had 18905 such of its 53430 transients, its
  TMODEs 11.1 KB of its 16.8 (5.4 since; that alone made its core 31% smaller, the peak's scale
  factors in the parts' fits, which a subband of one index fits only at, 3.6% more). The split goes
  untried only where the fit is within 3 eps, as no split's can then be 4 times nearer, and where
  FFmpeg's encoder is made again (below), which takes no transients. And since format 147 the
  TMODE goes against the subband below's and the channel before's in the subframe too, each as
  none, 0, the search's or another: a transient is at the same subsubframe in the subbands and
  channels it is in, and where its two scale factors are the same its decode shows none (the DTS
  CD's sample's core 4.6% smaller). Since format 211 the second guess, after the search's, is the
  subsubframe after the largest rise in the subband's energy (each subsubframe's against the one's
  before), where it was the subband's last TMODE: where the search sees no transient, for its two
  scale factors are the same, the encoders' is there nearly always (Fire's 5600 of the 6917 the
  search doesn't see, the last TMODE 1036; `dtswavsample14.wav`'s 8197 of 9520, the last 1832), and
  where the search's split misses, too (Fire's 595 of 624). With their WAVs, the 36 runs 358063
  bytes to 356157 (0.5%: Fire 10.5%, `dtswavsample14.wav` 3.9%, `padded.dts` 0.03%; three runs a
  byte bigger); without them the same. (The channel before's transients elsewhere in the subframe,
  or the channel's further below, as a context in the place of the search's TMODE where that is
  none: 8 bytes smaller, and 145 bigger.) As fast as format 210 (by 60 runs paired with its build,
  within 2%: FATE's XCH sample with its WAV 1.8% more time compressing, its 90% interval -0.4% to
  2.3%); by the medians of 15 runs interleaved with it, twice, every sample of the check list over
  300 KB/s both ways, the least the DTS:X sample and FATE's X96 sample with their WAVs compressing,
  321 (format 210's build 320). A lossless WAV's encoders
  make a transient only where a subsubframe's energy is 8 times the one before's at least
  (not once below, in `s.2.dts`'s 3.5 million), never in a subband that predicts and once in one
  from 20 up (the Cymatics stream's encoder 2721 times there), and the likelier the larger the rise
  and the ABITS (1% at ABITS 1, 81% from 13):
  those make a context, and the largest rise's subsubframe the first guess (`s.2.dts`'s TMODEs were
  8.8 KB, 7.1 of them its 9354 transients; its core 2.9% smaller, the 7-frame samples' 4-7%). And
  a lossless WAV's ABITS, which come before its TMODEs, said whether its encoder took a transient's
  mean square from the rise on (below): where the guesses at the two differed, which one the ABITS
  was made the class (`s.2.dts`'s TMODEs 2.1 KB to 1.5 KB, 1.4 KB with sid tuned for it). The
  encoders take one where the rise reaches 8 (19 + b) / 19 times, but for 9 of `s.2.dts`'s 2.27
  million subbands below 20 that don't predict, all within 2% of it: the rise in eighths of a
  doubling against that (PMODE's tr, above) is a context (its TMODEs 1.4 KB to 1.0 at a threshold
  the ABITS moved, its core 0.4% smaller; at the subband's, 0.34 KB), and whether it is reached
  makes the class (0.17 KB, its core 0.07% smaller). From subband 20 up, where the model had them
  take none, they take one where the rise reaches 2000 times (format 125): the Cymatics stream's
  encoder 2719 of its 2721 there so (one rose 287 times, the other 1996), and 88 more subbands
  rise that much; `s.2.dts`'s its one there, the only one that rises 1500 times. The rise against
  that is the context there too, the subband's ABITS go by its mean square from the rise on, as
  below, and the bit budget counts its second scale factor (below): the Cymatics stream's TMODEs
  1168 bytes to 217, its bit allocations 8.1 KB to 5.9 and its core 4.8% smaller.
- **The bit allocations**: an encoder's ABITS rise with a subband's energy, at thresholds that its
  rate control moves from frame to frame. The ABITS a subband had the last time it had its energy
  (as the scale factor index its RMS makes; an ADPCM subband's residual's), in any channel, is its
  ABITS 85% of the time in `s.2.dts` (its last one 63%). But the thresholds fall inside the scale
  factors' buckets (where the ABITS seen at the energy above differs, the ABITS is one more than
  that 9% of the time in the bucket's lowest quarter and 43% in its highest), and a frame's misses
  in a channel go the same way 82% of the time: the frame has a level. So each subband (and whether
  it predicts) has a staircase: for each ABITS, the fine energies it was last seen at (in 128ths of
  a doubling of the values' mean square), less the level then, as intervals that rise with the
  energy, the newest winning; its guess at an energy is the ABITS of the interval the energy lies
  in, or of the nearer of the two either side. The level is the rate control's: at the subframe's
  first ABITS (its PMODEs and predictors all known), the one at which the staircases' ABITS for all
  its subbands would cost what the last subframes' did (a sample's log2 of its quantizer's levels;
  an average, each subframe's weight half the next one's), then, as the subframe's ABITS come, the
  shift from it (to 4 doublings either side) at which the staircases would have said the most of
  them, less a 16th of one for each 128th of a doubling it lies from the centre (the rate control's
  centre is worth more than a few ABITS' say: `s.2.dts`'s core 0.4% smaller). But the encoders seen
  fill their frames to within 16 bits (each of `s.2.dts`'s frames ends its subframe 20 to 35 bits
  before its 16088), and the bits a subband's samples take at an ABITS are the audio's: its values
  quantized at the RMS rule's scale factor, by the code the frame's header gives the ABITS, take the
  stream's bits exactly (in each of `s.2.dts`'s 24855 frames). So once a subframe has been seen, the
  core's centre is where the staircases' ABITS would take the bits the frame has for its samples:
  its bits from the subframe's first ABITS on, less what the samples of the last subframes left of
  theirs (the side information after the ABITS, the bits short of the 16: an average, each
  subframe's weight half the next one's) (`s.2.dts`'s core 3.1% smaller, the other lossless WAVs'
  0.4-2.8%; the nearer of the levels either side, 0.4% more; the rate control as it was stays for
  the subframes before, and for XCH's). Since format 125 a subband's bits there count, where the
  encoders take a transient, its second scale factor's and its TMODE's code's above a 0's: without
  them the level lay low where a subframe had more transients than the last ones had (in the
  Cymatics stream by 31 128ths of a doubling with 20-49 of them, 69 with 50 or more; now 0 and 7),
  `s.2.dts`'s core 1.6% smaller, `Master Audio 7.1.dts`'s 3.6%, the Cymatics stream's 7.9% (its
  values quantized at the two scale factors besides, the same). An ADPCM subband's staircase is the
  subband's, as the other's (its residual's energy meets the same thresholds: 0.8% smaller), and
  once the subframe's ABITS are all known, the staircases have each of them at its last level, not
  the level it came at (1.7% smaller). Its guess is the first guess; the second, the ABITS across
  the edge of its energies the energy lies nearer (a miss's 98% of the time; the last ABITS, the
  second guess before, 39%); then the difference. How near the energy lies to that edge, and on
  which side, is a context, and so are the ABITS seen at the energy and either side, the energy, its
  change, the neighbours' and the loudest subband's. The staircases guess 95.5% of `s.2.dts`'s ABITS
  (the rest are silent subbands', whose ABITS an encoder fills a frame's bits with by a pattern of
  its own: there the ABITS seen at the energy is the first guess) and 98.4% of those right: its bit
  allocations went from 193 KB to 53 KB, its core from 386893 bytes to 249228 (246945 with abt tuned
  again, below), and the other lossless WAVs' streams 12-45%; the second guess took them to 46 KB
  (its core 3.1% smaller), and the energies in 128ths of a doubling instead of 32nds, with the
  margins to the edge in 8 buckets either side instead of 6, to 41 KB (its core 1.9% smaller, the
  other lossless WAVs' 0.5-2.6%), and the frame's bits and the rest above to 29 KB. Without the rate
  control, each subframe's level starting from the last one's, it was 278950. (The level is the
  frame's, not each channel's: the shifts fitted to each channel alone correlate at 0.99 between
  channels.) And since the encoders fill their frames, the bits left say which way a guess near an
  edge of its energies goes: as a subframe's ABITS come, what its samples may still take (the
  frame's bits from the first ABITS on, less the side information after them, as the centre has it),
  less what the ABITS so far and the staircases' guesses for the rest would take, toward the edge in
  steps of the subband's bits across it, is a context (bg). In `s.2.dts`'s first 3 MB, a guess right
  by its lower edge misses 66% of the time where the subframe's guesses would take a step or more
  too many, 14% where they would leave one or more (34% in all; by its upper edge, 79% and 16% of
  42%); at the subframe's last ABITS what is left is within 7 bits (the steps there 12-28). Its bit
  allocations went from 28.8 KB to 26.5 KB, its core 1.6% smaller (with abt tuned for it, below; the
  other lossless WAVs' 0.3-1.6%; a decoded WAV's ABITS go without it, which made theirs 0.1-0.9%
  bigger). And the lossless WAVs' encoders allocate by one table. Fitted afterwards, with a level
  for each subframe, a staircase for each subband (its edges where the fewest ABITS lie on their
  wrong side) misses 0.6% of `s.2.dts`'s ABITS, where the intervals as they come miss 1.6%; and
  those staircases are one, shifted. A subband's ABITS is a where its fine energy, less the level
  and its band's offset, is 0, 3, 5, 6, 8, 10, 12, 13 or 17 steps of a quarter of a doubling of its
  RMS (1.5 dB) or more for ABITS 2 to 10, 4 steps more for each ABITS above (its quantizer's levels
  doubled), and the next ABITS's less (else 1); the bands' offsets are the stream's: bands 5 to 19
  the same, 20 to 27 2 dB more each, and the bottom five 12, 10, 8, 5 and 3 steps lower in two of
  the five lossless WAVs (`s.2.dts` and `master audio 7.1 24bit.dts`), as the others in the rest; in
  the Cymatics stream's, a DTS:X encoder's, 12, 10, 8, 6 and 4 steps lower (format 124, above). A
  subband with a transient goes by the mean square of its values from the transient on (where its
  second scale factor is): where the rise is 4 doublings or more, nearly always (`s.2.dts`'s 4184
  such subbands: by the subframe's mean square, the table right in 43% of them, by theirs in 94%),
  from 3 to 4 the more often the louder those values, as it seemed (where the rise is 3.9 doublings
  or more, those values' ABITS by the table 9 or less, an eighth of a doubling less for each ABITS
  above, to 3: 94% of the 15860 such right, 84% by the subframe's mean square alone): where the
  encoders take a transient, the rise 8 (19 + b) / 19 times or more in subband b (PMODE's, above),
  which climbs with the subband as the ABITS fall (its bit allocations 9.9 KB to 9.0 by that
  threshold). So the stream's offset is the one most of the last ABITS of all its bands say at their
  subframes' levels, in each of the three shapes, and the shape the one most of them say (each
  ABITS's score 1023/1024 of the next's; the scores start again where two in a row lie past them, as
  after the silence `Master Audio 7.1.dts` starts with, each band's own offset by its own ABITS
  taken until then; by those alone, as before format 77, `s.2.dts`'s bit allocations 9.0 KB where
  they are 6.9 and its core 2.2% bigger, the other lossless WAVs' 1.6-6.3%, as a band's own ABITS
  are few at a stream's start and say less wherever its energy moves little), and the core's level
  is where the table's ABITS would take the frame's bits (as the staircases' centre is; both within
  8 doublings of the last subframe's, or, since format 124, within 32 where the bits meet the
  frame's only past 8: the Cymatics stream's core 2.4% smaller, `Master Audio 5.0 96khz.dts`'s 1.0%;
  within 64, `Master Audio 7.1.dts`'s 1.4% smaller, but two of FATE's 7-frame XXCH samples' 1.3% and
  1.7% bigger), plus how far the last subframes' levels lay from that (an average, each subframe's
  weight 31/32 of the next one's), then the shift (within 96 128ths, 64 before format 78) at which
  the table makes the most of the subframe's ABITS so far, less a 16th of one for each 128th, as the
  staircases'. The table's guess is the first one but where it has missed the staircases' misses and
  128 more (of the last 1024 or so where both had one; before format 78, only where it had missed
  fewer, by 2, so that a stream's first ABITS went by the staircases: the short samples 0.35%
  bigger), and what the other one says is a context (ag); a transient's guess at the mean square not
  taken was the second guess where it differed, until the threshold was the encoders' (without it,
  `s.2.dts`'s core 0.15% smaller). That level is a whole 128th, and the encoders' lies between them:
  with the energies exact, a level for each subframe makes all but 0.033% of `s.2.dts`'s ABITS, the
  nearest 128th all but 0.21% (and steps of 1.5 dB, not quarter doublings, all but 0.63%). So the
  levels at which the table makes all of the subframe's ABITS so far are kept, from the energies in
  2^-18 of a log2 (`log2_bits()`, the mantissa squared bit by bit; in quarters of a 128th before
  format 95: 82% of the table's misses are within a 128th of an edge, and the quarters still put a
  third of those on the wrong side; so `s.2.dts`'s core 0.29% smaller, its bit allocations 6474
  bytes to 6239), and how its guess stands against them is a context (sx, format 78; since format 79
  by the share of them that makes another ABITS: under a tenth, half, nine tenths, more): where
  every one of them makes the guess, it misses 0.027% of the time (0.072% by the quarters); where
  some make another ABITS, 6-24%. The guess itself by those energies and the level clamped into the
  range, the short streams 0.2% smaller but `s.2.dts`'s core 0.05% bigger; moved toward the range by
  half a 128th at most, the same as it is. Since format 97 the share of them that makes the guess is
  the first decision's outside prediction too (one more input to abt's mixers: its miss's
  probability, kept within 1/64 of 0 and 1), and the share that makes the second guess, of those
  that don't make the first, the second decision's: the short streams 0.09% smaller, `s.2.dts`'s
  core 0.01% (the first alone, 0.05% and 0.01%). Since format 98 whatever the first guess is (a
  decoded WAV's search's, mostly) and whatever the second candidate (the last ABITS, mostly), the
  table's levels standing for the encoder's: the short streams 0.15% smaller again (`ES 6.1
  16bit.dts`'s core 1.3%, `96-24.dts`'s 0.13%). And since format 100 a lossless WAV's shares are
  those of a normal prior about the subframe's level as the table has it so far (the prior plus the
  shift that makes the most of its ABITS), at a deviation of a quarter of a 128th, with a hundredth
  of the shares as they were: the subframe's level lies within about half a 128th of it half the
  time, and on 3 MB of `s.2.dts`'s middle the first decision costs 82 bytes where the range is
  straddled rather than 524. The margin context already has much of that: `s.2.dts`'s core 0.09%
  smaller (its bit allocations 6225 bytes to 6156), the lossless WAVs' short streams 0.05% (at 0.35,
  0.5 or 0.7 of a 128th 0.08%, 0.05% and 0.03%; a decoded WAV's shares so, its streams 0.04-0.8%
  bigger). The table says 94.75% of `s.2.dts`'s ABITS, right in 99.51% of them (90.53% and 99.53%
  before format 78; by each band's own offset 56.51% and 99.33%, the staircases missing less; 90.96%
  and 99.29% before that, until the transients' threshold went by the subband): its bit allocations
  went from 26.5 KB to 15.9 KB by the table, to 10.5 KB by the transients' mean squares (10.0 KB
  with abt tuned for them, below; 9.0 by their threshold, 6.9 by the stream's offset, 6.5 by sx, 6.2
  by its finer levels), and its core 12.4% smaller in all by format 76 (the other lossless WAVs'
  13-17%), then 2.2% more by the stream's offset and 0.5% by format 78. A decoded WAV's values are
  the decoder's, on the lattice of the step its ABITS and scale factor make, so the bit allocation
  search tries each ABITS from 4 below the first guess to 4 above (3 before: `open bitrate.dts`'s
  core 2.8% smaller, FATE's `dts_es.dts`'s 0.5%, `ES 6.1 16bit.dts`'s 0.3%; 5 either side finds more
  that fit by chance; PMODE's fit is the same search's), with each scale factor from 3 below the RMS
  rule's to 5 above, and takes the pair whose lattice the values lie nearest, in its steps (the
  indexes nearest them in the quantizer's range, dequantized as the decoder does: a finer lattice
  fits as nearly, but in more of its steps, and a coarser one misses the values between its points),
  where an index it makes isn't 0; of pairs as near, the coarser lattice, then the scale factor
  nearer the RMS rule's (a 3-level quantizer's values lie on the 7-level one's lattice at the same
  scale factor too: `ES 6.1 16bit.dts`'s search right 99.23% of the time, from 97.90%, its core 2.1%
  smaller). And where no pair fits within 3 eps (a 64th of a step squared a value until format 147),
  a transient's (its TMODE comes after its ABITS): the ABITS whose lattice fits the subsubframes
  before some one and those from it on, each part at a scale factor of its own, where 4 times
  nearer at least (`ES 6.1 16bit.dts`'s search right 99.71%, its core 12.8% smaller still; FATE's
  `dts_es.dts`'s 9.2%, `open bitrate.dts`'s 10.0%). A transient's quiet part lies near 0 on the
  loud one's lattice, and one lattice fits its values to that 64th: so since format 147 the split
  is tried past it (the DTS CD's sample's search right in 97.8% of its ABITS from 90.6%, its bit
  allocations 2.2 KB to 0.4; `dtswavsample14.wav`'s, right too seldom before to be taken, 15.3 KB
  to 2.1, its PMODEs 1.3 KB to 0.5), and a split where the pair fits to the 64th yields to a coarse
  lattice's one scale factor as near (`dtswavsample16.wav`'s encoder takes no transients: its bit
  allocations 3.7% bigger without). But a subband's ABITS leaps from about its last where its signal
  does, to 1 where it turns quiet: so since format 146 (but where FFmpeg's encoder is made again,
  its ABITS its own) the coarse lattices under the range, ABITS 1 to 3, are searched by themselves,
  only their pairs as near as the range's best, and taken where 4 times nearer; and where as near,
  the one of the two that has been the ABITS more often lately (a 3-level quantizer's values, 0 and
  a step either side, lie as well on the lattices of more levels at a finer step, and which of them
  an encoder takes is its own: `dtswavsample16.wav`'s the coarse one, `ES 6.1 16bit.dts`'s the
  range's). Since format 148, where the range's pair is within 3 eps and no coarse lattice as near,
  the ABITS between those and the range are searched the same way, their ties going as the coarse
  ones' do (a subband whose signal falls takes the quantizer of fewer levels its values lie on,
  under the range as often as in it: 72% of `dtswavsample16.wav`'s misses, its core 14% smaller).
  Then where the pair isn't within 3 eps, the other ABITS are, only their pairs within it, and
  taken where 4 times nearer (`dtswavsample16.wav`'s bit allocations 98 KB to 15 KB, the search
  right in 98.4% of them from 90.3%; every ABITS in the first pass instead lost the range's guess,
  the DTS CD's bit allocations 2.6 KB to 4.3, where by the passes 2.2); since format 148 only while
  a quarter of the range's pairs at least have been within 3 eps lately (FATE's 7-frame samples',
  noise near full scale and clipped, 12%: the pass found none of theirs and cost them 4% of their
  time). Its ABITS is then the first guess, and its margin over the next pair, and whether it is the
  first guess without it, a context: `open bitrate.dts`'s ABITS were that first guess's 81% of the
  time (in its first 400 frames), and are the search's 99.82% (`ES 6.1 16bit.dts`'s 99.71%;
  `96-24.dts`'s core's 85.15%, its values having X96's residuals in them). What the staircase or the
  table guesses is a context of the search's guess: where they agree, the search is right 99.99% of
  the time (`ES 6.1 16bit.dts`'s), where not 80%, and its misses are mostly what the staircase says,
  or the last ABITS where it says that (`open bitrate.dts`'s core 1.1% smaller, `dts_es.dts`'s 0.6%;
  the staircase's as the second guess, in the last ABITS's place, makes `dts_es.dts`'s 5% smaller
  but `ES 6.1 16bit.dts`'s 2.6% bigger). The pairs go by their distance at the two largest values,
  and each one's whole distance is summed, the largest values first, only while it could still come
  under the second best's: the same pair as trying them all, at a fraction of the cost. Since format
  150, where the search's ABITS and the staircase's (or the table's) differ, the staircase's is the
  second candidate where it has been right more often than the last ABITS where the search's missed,
  by 8 and an 8th; and where they lie 2 ABITS or more apart and the staircase's has been right more
  often there at the search's sureness, by 8 and a 16th, the staircase's is the first guess and the
  search's the second: at steps under the WAV's LSB finer lattices fit as well, and the search,
  unsure, takes the coarsest (`padded.dts`'s right 0.3-2% of the time there, the staircase's 80-93%;
  `dtswavsample14.wav`'s 3% and 94%). Its ABITS being the first guess or the second wherever it
  runs, it runs wherever the scale factor search's rule holds too (`padded.dts`'s ran on 36% of its
  ABITS, not clearly more often right than the first guess it is counted against). `padded.dts`'s
  bit allocations 55 KB to 35, its core 12.4% smaller; `dtswavsample14.wav`'s 2.3%, `ES 6.1
  16bit.dts`'s 5.8%, `open bitrate.dts`'s 4.6%, `96-24.dts`'s 0.3%; `dtswavsample16.wav`'s 0.3%
  bigger (its table's guess, the one it takes, right less often than the last ABITS, and the counts
  lag where that turns).
- **FFmpeg's encoder** (since format 135, `ffenc.inc`): where the core's code books have been its
  rule's (below: its encodes') and the frame is as its are (one subframe of 16 blocks, at 32, 44.1
  or 48 kHz, to 6 channels, each bound to a WAV channel as it is, at the core's rate), its bit
  allocations are made again from the WAV: its subband transform of the 512 samples from where the
  core's first block's analysis window ends (the 512 before them its history), each subband's peak,
  its psychoacoustic masking and its search for the noise level whose ABITS the frame's bits allow
  (`assign_bits()`), in its 32-bit arithmetic, its tables computed as its init computes them
  (`ffenctab.inc`, embedded, so that they are the same on every machine), but for the masking's
  MDCT, here in doubles through a 128-point FFT (FFmpeg's rounds at each step: a coefficient's
  centibels the same but where they cross a boundary). Since format 137 the same integers come
  faster: the transform 8 at a time, the masking's sums over the bins that can change them (a bin
  whose spreading entry is -1400 centibels or under adds nothing to a sum that starts at -1114 and
  never falls), its 25 bands side by side, a centibel value searched for among its binade's 60
  entries alone, and each subband's bits at each ABITS once a frame, not at each noise level the
  search tries (FFmpeg's encodes' cores compressed 17-20% faster). Re-encoding FFmpeg's decode of
  its encode of `s.2.dts`'s first 3 MB, FFmpeg's encoder makes 99.99% of the ABITS this makes from
  that decode (all of them in 625 of its 633 frames), and of the stream's own, both 97.2%: the
  decode isn't the encoder's input. Each ABITS is then first a flag, whether it is the one made
  again (not a family's: counts in its contexts), by whether that is 8 or more, how near its SNR
  lies its range's nearer end (11 buckets, 0 to 32 centibels and more) and which end that is, and
  the lattice the decode's values fit: the decoded peak is an index times the step, under the
  encoder's (by 30 centibels at ABITS 1, 14 at 2, 8 at 3), so the ABITS made from it are often one
  under the core's; and at ABITS 1-6 the peak's index is the quantizer's top level (the least scale
  factor that keeps the encoder's peak in range puts it there), so the values are multiples of the
  peak over that level: the least ABITS from 1 to 8 whose lattice they fit within 0.08 of a step at
  the root of their mean square (`FfEnc::lattice()`: none, the one made again, one above, one below)
  tells them apart (the ABITS 39% smaller, `open bitrate.dts`'s encode's 19%). Where it isn't the
  one made again, a second flag says whether it is the lattice's, else the one across that nearer
  end, and else the family codes it as before: the FFmpeg encodes' ABITS the one made again
  97.1-98.7% of the time, `s.2.dts`'s first 3 MB's bit allocations 8.1 KB to 0.9, the noise's 56.6
  KB to 3.2 (`-s`: "FFmpeg's encoder's bit allocations: 99.84% of the ABITS, right in 97.14% of
  them"). Its scale factors (`calc_one_scale()`) are the least whose step keeps the subband's peak,
  as the encoder had it, in the quantizer's range; the decode's peak is under it, so that rule on
  the decode's peak is the core's in 74.0% of `s.2.dts`'s first 3 MB's scale factors, the least
  scale factor whose step puts that peak within 3/32 of the quantizer's top level
  (`FfEnc::scale_within()`; under 4/32, as the table's entries are 1.124 times the last, and at
  ABITS 1 the peak is the step) in 95.9%. So where the ABITS are made again, a scale factor's first
  guess is the one of four that has been the scale factor most often at its ABITS (to 12): the
  model's prediction (right in 76.5%), that rule's, and the least within 3/32 or 8/32 of the top
  level; the four so chosen, 96.7% (that 3 MB's scale factors 9.7 KB to 2.6). Which one is right
  goes by the size too: where the steps are under the WAV's unit the rule and the two within,
  elsewhere the model's prediction more often. So since format 137 the one most often at its ABITS,
  that rule's scale factor (in fours, to 40) and the model's prediction's difference from it (to 2):
  the five FFmpeg encodes' first guesses wrong 1545 times in their 1301664 scale factors, from 8263
  (by the ABITS and that rule's scale factor in twos, 4578; by the difference to 1 or 3, 2572 and
  1639), their scale factors 8.4 KB to 1.8, that 3 MB's 2.6 KB to 0.9. Since format 138 the stream's
  first frame goes by FFmpeg's encoder too where its code books are that rule's (a flag at its
  start; the frames after go by the frames before, `core_books()`): the five FFmpeg encodes 28360
  bytes to 28024. And against the WAV that was the encoder's input, each index is first the one the
  encoder's `quantize_value()` makes of the value its transform makes from that WAV, at the core's
  scale factor and ABITS: the core's every time there. Where it has been the core's 99.5% of the
  time or more (from 256 indexes on) and more often than the model's prediction where the two
  differ, it is taken, sure (as a twin's value is: its miss costs more), and the scale factors'
  first guesses are the rule's; where only more often, it is the prediction, with the index next to
  it toward the model's as the second guess. FFmpeg's encodes' own decodes take it nowhere at 24
  bits, at 16 bits here and there (above). Its LFE values (`lfe_downsample()`, 8 a frame from 64
  times as many samples through its 512-tap filter, `FE_LFE_FIR`, made as its init makes them) are
  made again from each of the first two WAV channels that no core channel takes, with the history
  FFmpeg 6.1's encoder has, its input's last channel's a sample late (`shift_history()` fills the
  LFE's 512 from the slot before each sample's first channel's, the input's last of the sample
  before; the first, before the frame's buffer, as 0), and with the channel's own; where one's
  quantization at the core's scale factor has been the core's values 99.5% of the time (from 8 on;
  the tally at the scale factor, after the values), the scale factor is its rule's on their peak and
  the values its, sure: that 3 MB's encode's LFE 5.5 KB to 10 bytes, its indexes 19.9 KB to 7 bytes
  and the whole 25838 bytes to 177.

A WAV at twice the core's rate (96 kHz for a 48 kHz core) is analysed by the 64-band filterbank
instead: the same transform of 64 bands, by FFmpeg's 1024-tap X96 prototype, each block 64 of the
WAV's samples. Its lower 32 bands are the core's subband samples, as a DTS 96/24 stream's and DTS-HD
MA 96 kHz streams' cores are (99.3-99.8% of the indexes; the spec's encoder decimates the audio
first, and `96-24.dts`'s top two subbands look so, below, but its others don't). The DTS-HD MA
encoders' 64-band analysis is 1 - 1.4e-4 times this one, though: at FFmpeg's prototype's gain
`Master Audio 5.0 96khz.dts`'s bottom four subbands' values round to the encoder's index 98.34% of
the time, and at that one's 99.65% (99.73% by the 32-band analysis in `s.2.dts`'s first 3 MB, whose
gain is the encoder's to 5e-6), the fine steps' indexes the most: a lossless WAV without X96 is
analysed so (its core 38.9% smaller, the 96 kHz `xll` sample's 1.8%; a decoded WAV's analysis keeps
the decoder's gain). X96's subbands are what TS 102 114's encoder makes of it: the upper 32 bands,
and from X96's first subband up the lower ones less the core's decoded samples (the residuals). On
them, X96's elements as the core's, with histories of their own: 99.94% of `96-24.dts`'s indexes
(99.97% before an index far past the WAV's end went without the audio, below). Where X96 codes the
core's subbands too (from its first subband up, `96-24.dts`'s 27-31), the decode's value is the
core's plus X96's, each on its own lattice, and the index nearest it is the core's only 64-85% of
the time there: X96's step is 0.3-0.7 of the core's in `96-24.dts`'s subbands 27-29, and 0.9-2.1 and
35-85 times it in 30 and 31, where the core's values are 0.4 and 0.02 of the decode's (as if its
encoder's decimation to 48 kHz had taken the rest, which X96 codes). So at the subframe's first
sample, where the subband's values aren't all on the core's lattice (within half a unit), the model
looks for X96's step: of those whose ratio to the core's step X96's has had in the subband before
(to a 16th of an octave, or beside), the one that leaves each value's rest on its lattice after some
core index (within 2 of the gain's, the core's values' regression on the decode's, or the nearest),
with the least sum of X96's index magnitudes, then of the core indexes' distances from the gain's
(X96's step plus the core's makes the same values, the core's index off by X96's), the subframe
decoded with them and their ADPCM predictions (the largest step of equals); where none fits, X96's
HF VQ vector of each 16 samples that leaves the rest on the core's lattice, at the scale factors
X96's vectors have had there, by the first sample's entry values first. The core's index that leaves
the rest on the fit's lattice is then the audio's, where it has been the core's clearly more often
than the nearest: `96-24.dts`'s subbands 27-31's indexes 99.4%, 99.5%, 99.8%, 97.8% and 99.4% the
audio's, its core 32% smaller (26% before the distances counted, when a quarter of subband 30's fits
took X96's step plus the core's), at about the same speed. A subband's scale factor there, where it
has one in the subframe, is the first whose step the fit finds (X96's vectors tried only where it
had them the last time) of the prediction and the 2 either side of it, by their distance from it, or
where the gain is under 0.6, the decode saying little of the scale factor, of the last one and the 8
either side of it; where that has been right more often than the prediction, by a margin
(`96-24.dts`'s scale factors 98.1% the audio's, from 89.5%; its core 10.5% smaller, 5.8% of that the
last ones', 26% slower). Where the gain is under 0.6, the decode says little of its scale factors
and ADPCM predictors there: they go against their last values where those have been right more often
than the audio's prediction (by a margin), its core 2.3% smaller. But a decoded WAV's says the
core's values there before its ABITS and scale factors say X96's step: where X96's last ABITS there
was a quantizer's (or a vector's: its 3 levels then), they are the decode less X96's values, on its
lattice at its last scale factor or within 3 of it (the coarsest that leaves each within an eighth
of its step), and the predictor goes by their own LPC, the first of its 1024 nearest whose
prediction (the decoder's) leaves each of them exactly on the lattice of the core's last ABITS at a
scale factor within 12 of its last put first: `96-24.dts`'s subband 31's predictors 99.4% the first
where X96 has its lattice there, its core 10.2% smaller, 1% slower. Those values say the subband's
PMODE too (whether they lie on a lattice of the core's last ABITS as they are, as the context a
decoded WAV's values give it; 0.3% smaller) and, its ABITS and predictor coded, its scale factor
(the first whose lattice they lie on less the prediction: subband 31's 3355 times, all right; 0.2%).
Where X96's last there was its vectors instead, they are the decode less a vector of the code book
at a scale factor within 2 of X96's last (as FFmpeg makes them) that leaves each within 4 of the
core's last step of 0, up to 4 such, the nearer first (subband 31's: 1 mostly, X96's own vector 88%
of the time): the predictor the first of its 1024 nearest that one of them fits, put first (its core
3.6% smaller), the PMODE and the scale factor as above by any of them (0.4% and 0.6%). And where few
of the predictors' first 4 fit (a 96/24 stream's core's), the search tries 32 of them, not 4 (1.0%
smaller, 3% slower). Elsewhere there (`96-24.dts`'s subband 30: the core's input was the 96 kHz audio
decimated, which left it 0.4 of the decode's values, and those shaped), the core's values are a
least squares fit of its decoded ones on the decode's of the subband, 3 either side (the last
subframe's last 3 before it), learned as the stream goes: within half a step of the core's 83.5% of
the time, the decode 62.5%. By the fit's LPC the predictor's median rank is 7, by the decode's 1147
(6.5 bits a predictor from 11.1; its core 1.4% smaller); the scale factor search goes in order from
the fit's RMS rule's, as a 3-level quantizer's values fit a few scale factors (88.8% right from 75.7%;
1.4%); PMODE by the fit's gains (0.5%); and an index against the fit's, where they differ and that
has been the core's more than 3/4 of the time, as the second guess (1.1%).
Its decoded WAV's joint subbands are their source's times the joint scale factor, so where the
source has a level the scale factor is the projection of the one on the other (100% of those); a
subband without bits is the decoder's noise, uniform to half the scale factor, so its scale factor
is 2.1 times the peak (94%); FFmpeg's noise is its generator's draws times the scale factor
(rand_x96(): a linear congruential generator from 1 at the decoder's start, each subframe's subbands
without bits drawing their samples in turn, where the scale factor is above 1), so where FFmpeg is
the decoder the scale factor is the entry whose draws lie nearest the values, taken where that has
been right more often, by a margin (`96-24.dts`'s 99.7% of those; its core 3.7% smaller), and of
entries the same (1 and 2, 3 and 4) the first, as the encoders take them (X96's scale factors 99.4%
the audio's, from 94.5%; 1.5% smaller). X96's VQ vectors are searched as the core's: the groups by
their nearest entries where the nearest lies within 1/64 of the values' energy (`96-24.dts`'s groups
95.0% the first, from 86.4%; its core 1.4% smaller), a predicting subband's values less the open
loop's prediction, which the decoder adds to the vector's (98.2%, from 95.0%; 1.4% smaller), and in
the scale factor search the entry most nearly a multiple of the values too, to 12 entries above the
RMS's, the nearest kept where it isn't sure (its core 3.3% smaller). And X96's ABITS go against its
own bit allocation search's, a decoded WAV's: FFmpeg's noise where its draws fit (the generator's
state as the ABITS before say), else the coarsest lattice of a quantizer that all the values lie on
(within half a unit; its step 1.5 units or more, as a finer one fits nearly anything), else VQ
vectors, each 16 values the shape entry's at some scale factor; taken where it has been right more
often than the first guess without it, by a margin (`96-24.dts`'s: 54% of X96's ABITS, right in
99.99% of them; X96's ABITS 1388 bytes to 62, its core 3.2% smaller). A decoded WAV's X96 ADPCM
predictor is the first of the 1024 nearest its LPC whose prediction, the decoder's from the decode's
own last 4 values (the model's history of the decoder's isn't it after a subband of FFmpeg's noise),
leaves each of the decode's values exactly a vector of the code book at a scale factor within 6 of
X96's last there, or on the lattice of its last ABITS at one, put first (`96-24.dts`'s X96
predictors 1078 bytes to 483, its core 1.6% smaller). Where several fit (X96's values a few small
ones), the first 32 that do go first, in turn; and where none does and its last scale factor was
within 6 of 0, those whose prediction leaves a vector at scale factor 0 (each of the entry's values
over 16, rounded), which the table leaves out: X96's predictors 487 bytes to 233, its core 0.9%
smaller, 1.3% slower. Where the decode is, as it is, such a vector
or on such a lattice, X96's PMODE goes as the core's whose values fit one (0.2%). X96's code books
(each channel's for its scale factors, its bit allocations and its quantization indexes, in its
header; and each subframe's for its joint scale factors) are, in every one of `96-24.dts`'s frames
but one, those that code the values in the fewest bits: so the model codes X96's subframes first,
each book the first of its kind (whose values are all the books'), and the books after them, each
against the one that codes the values the cheapest (the joint scale factors' after them, as any
book's values; the walk's place counted again with the books): `96-24.dts`'s core 5.6% smaller,
FATE's X96 samples' 1.4% and 2.6%. The core's own code books for its indexes (each channel's for
each ABITS, in its coding header) are the DTS encoders' the same for the whole stream, the codes
of fixed length; FFmpeg's encoder takes each frame's for its values (`set_best_code()`: of the
ABITS's Huffman books the first whose codes take the fewest bits, where those and its ADJ's 2 bits
take fewer than the codes of fixed length; for an ABITS no subband has, those), and every one of
its frames' books is that rule's. So since format 134, once a frame's books have been the rule's,
some of them Huffman, the model walks the core's subframes with each channel's last books, their
values in any of an ABITS's books' range (the bit allocations' budget counting the bits those
books take), then codes the books, each against the rule's for the values, and their ADJs (the
walk's place counted again with them), until a frame's aren't the rule's; a stream whose frames
have no Huffman books doesn't take that rule (the DTS encoders': it would have Huffman books more
often than not): the FFmpeg encodes' headers 4055-8076 bytes to 30-170, `s.2.dts`'s first 3 MB's
core 20% smaller, the noise's 40%. Since format 135 the bit allocations' books (BHUFF) come after
the subframes there too, the ABITS walked in any of their books' range, each book against the one
FFmpeg's encoder takes for the frame's ABITS (`set_best_abits_code()`: of the Huffman books the
first whose codes take the fewest bits, where fewer than 5 bits each, else 5 bits; 5 bits where one
is 0 or over 12): the noise's 1839 bytes to 2. Each kind of subband's rule, the RMS rule and the
scale factor search (for X96's subbands with bits or VQ vectors: their vectors 16 samples) are
counted as the stream goes, and the one right more often is the prediction: a lossless WAV makes the
RMS rule the better. The core's scale factors get the same choice, among the RMS rule, the search,
and the first entry above 0.99 times the RMS (`96-24.dts`'s core's, 67% where the RMS rule's is 49%;
the search's, 89%). The searches cost: each is tried in its first 2048 values, then wherever its
rule is the one taken (the core's bit allocation search's in its first 512 values, then while it has
been right clearly more often than the first guess without it: a lossless WAV's, which rarely finds
one, kept it on as often, for nothing), and otherwise in one value in 64, so a lossless WAV's stream
loses no time to them. Since format 149 their rules are counted where the search was tried and found
one, and the core's scale factor search against a rule only where the two differ: the search's count
grew where it was tried and the rules' everywhere, so a search off past its first 2048 values, tried
in one in 64, never came on again; and where it found none (no scale factor 4 times nearer than the
next) it counted as the rule. `padded.dts`'s search (above), unsure in the quiet of its first
frames, was counted there as the RMS rule against the first entry above, which won; now it is taken
from the stream's 47th frame on, from never: its scale factors 97.2% the audio's from 69.5%, its
core 418846 bytes to 167352 (counted where tried, 186653; where the two differ but its none as the
rule, 181522).

c finds how the core lines up with the WAV before it starts (`call.inc`'s `find_alignment()`, in
doubles; the header keeps the result). The offset: from the core's first 4 MB, the 64 blocks with
the most energy, decoded to their plain subband samples, against the WAV's analysis for each of its
channels at the decoders' usual delays (0, 256, 512 and 1024 samples, times 2 for the 64-band
analysis): one that correlates with the core's channel 0 at 0.999 or more is the offset; one at 0.95
or more is where the best of the offsets within 32 of it is (the 3 best by the 16 blocks with the
most energy in channel 0, then by all of them), where that lies inside them. Else at every offset of
-1024..1536 (times 2), by those 16 blocks, then the 64 best of those by all the blocks: the best for
channel 0 gives it. (A WAV at neither the core's rate nor twice it isn't searched: nothing lines
up.) Where the WAV ends within those blocks' windows, as a cut stream's does, a block whose window
passes its end is left out at that offset, and an offset that leaves out more than half of the
blocks it is judged by is none: the encoder had audio there that the WAV hasn't, and at an offset of
512, the Cymatics stream's encoder's and FATE's 7-frame samples', the last frame's blocks reach up
to 480 samples past it (eight frames cut from the middle of the Cymatics stream lined up at 349, by
0.970, their last frame's blocks putting 512 at 0.967; now at 512, by 0.997). The LFE's samples the
same. Where nothing lines up there and the WAV can be read again from its start (a file, not a
pipe), the same from the stream's first block within 30 dB of its loudest, in the core's first 4 MB
or, where the input can be read on and back, its first 68 MB; then the WAV is read from its start
again. A stream that starts quiet for longer than the WAV's window (2^20 samples: 21.8 s at 48 kHz,
10.9 s for a 96 or 192 kHz WAV) has nothing to line up in it: the Cymatics stream's first 3200
frames with 22.4 s more silence at its start, 24.6 s in all, came out at 42.8% of the core without
the WAV, now at 0.21%; with 64 s more, 0.12% (its whole 18.5 MB read first). Then each core channel,
XCH's and XXCH's too (`find_mixes()`): a core may be a downmix of the WAV, as a DTS-HD MA 7.1
stream's is (its lossless extension's primary channel set is the 5.1 the core was coded from, each
surround the side and the rear surround, every channel scaled: coefficients of DTS's downmix table,
FFmpeg's `ff_dca_dmixtable`, Q15). So over up to 256 of the frames read first, a weighted least
squares fit (each decoded subband sample by 1 / its uncertainty squared: its quantization's, step^2
/ 12, and the WAV's own, half a unit, 128 for a 16-bit WAV: the finer, the surer) of the core
channel against every WAV channel and every pair of them gives its best single channel and its best
pair, each with its gains as fitted and as the downmix table's entries either side (signed), and the
best single channel as it is; with the channel the alignment found as it is and by the table's gains
of an unweighted fit, the candidates (the best channel as it is for XCH's channel, which the
alignment doesn't place: FATE's `xbr_xch_61_24_48_3840`'s, its WAV channel as it is, was bound to it
at a gain of 0.065 as fitted; as it is, its core 14% smaller). Of those, the one that makes the most
of the channel's indexes exactly is its binding (a simpler one unless another makes 0.5% more; not
one whose gains are all under 1/64), if it makes a fifth of them. A channel the alignment didn't
place, fewer than 64 of whose samples there aren't 0, isn't bound there (its fit, all 0s where
FFmpeg's encoder gives a silent subband bits, took a gain of 0, which predicts nothing); where the
WAV can be read again, such channels are bound the same way by the frames from the first block where
one of them is within 30 dB of its loudest, as above: a minute of 5.1 shaped noise whose surrounds
start at 30 s, FFmpeg's encode against its decode, came out at 19.81% of its core, its surrounds
bound at a gain of 0, now at 2.13%. At the core's rate the choice is then tried with each gain as
the table's entry nearest it and each WAV channel's samples times 1, 1 - 2^-15 or 1 + 2^-15 before
the mix (a Q15 gain, each product rounded to the nearest integer, a half up; a pair's either or
both), in a third pass: of those that make no fewer of the indexes than the choice, the first in
that order that the one making most doesn't clearly beat, by the samples one of the two makes and
the other doesn't (by more than 8 and 3 sigmas of a fair coin's; not by the misses' count, as misses
of other kinds dilute those of the gain). The Cymatics stream's encoder put one of each surround's
two channels into it that way, times 32767/32768, then at the table's gain. As one gain, the
product, which is how format 121 had it, the fits miss it by about their own noise (0.7070723 and
0.7070695 for the two surrounds, the product 0.7070707, the table's 0.7070923), and two surrounds
bound by their fits differ, so that where they are the same one isn't the other's twin: as the
product, its core 157545 bytes, from 179247. But a sample under 2^14 comes out of the gain before
the mix as it was, which the product doesn't say: so format 122's binding has those gains, applied
to a lossless WAV's PCM before it is mixed (and to the passes' analyses as the product), and that
stream's core is 92266 bytes. Where the frames the passes take are quiet in those channels, the two
make the same indexes and 1 is the choice, though the stream may be louder further on: so where
the choice's gains before the mix are 1 -+ 2^-15, 1 is a second pair of them, and where they are
1, the variant's that makes most of the indexes, where that makes 8 more than the choice; the
model takes either pair for a subframe by which has made more of the channel's decoded indexes
lately (`gain_pick()`: the difference, a quarter of it gone each subframe, past 1; the other pair's
analysis made for that). The Cymatics stream's frames 3000-5999, those channels quiet in their first
1352, came out at 21449 bytes in format 121; now 10611, the second pair taken from their 22nd
frame. Its first 3200 frames with 22.4 s of silence before them, 22572 then, are 10629; its frames
8000-13999 and 20000-25999, 29384 and 27520 then, 19932 and 19159. A minute of 5.1 noise encoded
by FFmpeg's encoder against its decode, whose channels FFmpeg scales by about 0.9999, has one of
them now at 32767/32768 (225914 bytes to 225266; 109620 since format 133, 65358 since 134, above);
the other streams the same. (At twice the rate, a lossless WAV's 64-band analysis being 1 - 1.4e-4
times the passes', 1 - 2^-15 looked better there and wasn't: not tried.) (A clipped decode's
distortion swamps a channel's quiet subbands at fine steps: their fit's gains came out at 0.00007
for channels that are their WAV channels as they are, and as most of those channels' indexes are 0,
such a gain made more of them exactly than the right one: FATE's 5.1 and 6.1 samples' cores came out
36% and 18% bigger, the XXCH ones' 19% and 14%.) (Against a decoded WAV, two kinds of samples break
a fit by steps alone: a silent subband the encoder gave a fine step, as `open bitrate.dts`'s has
ABITS 24 at the smallest scale factor, all its indexes 0, where the WAV has its rounding; and
silence beside a sudden loud onset, where the decoder's filterbank, FILTS 0's not quite perfect
reconstruction, leaves a few percent of the onset in the WAV. Their fine steps made them outweigh
everything else, and the fit's gains came out at 0.017 for a channel that is its WAV channel as it
is.) The encoder mixed in the PCM, before its analysis: each sample's sum of the scaled channels
rounded to the nearest integer (not each product rounded, nor the sum truncated). So a lossless
WAV's mixed or scaled core channel, at the core's rate, is analysed as that rounded PCM, not as its
channels' analyses mixed (`Master Audio 7.1.dts` 14.7% smaller: its indexes the audio's 99.64% of
the time, from 99.51%; the 7-frame 7.1 samples 2%; the XXCH samples' decodes, a decoder's mix, until
the scale factor search shows them decoded, 0.4-0.7% bigger). The LFE gets the remaining WAV channel
whose decimation correlates best with the first 1024 LFE samples that aren't 0 (`Master Audio
7.1.dts`'s first 1024 are all 0), by 0.9 or more; where none does, the one that correlates best, by
more than 0.5, where its decimation corrected as the model's fixed LFE predictors have it does (a
lossless WAV's, or a decoded WAV's: its decoder's interpolation undone): since format 134, FFmpeg's
decodes of its encodes, whose LFE the decimation makes 0.89-0.91 of and the decoded WAV's correction
0.985-0.987 (no other channel more than 0.70 and 0.27), `s.2.dts`'s first 3 MB's core 15% smaller;
and since format 154, in a 16-bit WAV, where none does, by the loudest 1024 of those in the window,
in the stream's order: such a decode rounds a quiet LFE to 0s (FFmpeg's 16-bit decode of `ES 6.1
16bit.dts`, whose first 1024 lie under its LSB: its core 40886 bytes to 25803, its LFE bound; in a
24-bit WAV the 192 kHz quiet-start stream's core 609 bytes to 811 by them);
where the window has fewer than 16 of them and the WAV can be read again, with those further on,
from the first that has 16 more within a window's length, as above (the Cymatics stream's frames
3301-9300 with their LFE made 0 for the first 25.6 s, in the core and the WAV: the LFE went without
the WAV for the rest, 52220 bytes; then 44422, and in format 122 21606). `-s` shows the binding:

```
  the binding: core channel 0 = 0.707092 WAV 2; core channel 1 = 0.707092 WAV 0; ...; core channel 3 = 0.707092 WAV 4*32767/32768 + 0.707092 WAV 6, or with WAV 4*32768/32768; ...; LFE = WAV 3
```

A core channel bound as an earlier one is (the same WAV channels at the same gains: FATE's
samples carry the same noise in several channels, and `xll_xch_61_24_48_768`'s surrounds are the
same mix) is that one's twin (format 89, `model_smp.inc`), and so, for a subframe, is one whose
subband samples there are an earlier one's, not all 0 (FFmpeg's `master_audio_7.1_24bit.dts` has
4 channels the same for 8% of its length; silent ones as twins made `Master Audio 7.1.dts` 0.4%
bigger): the encoder had the same input for both, and nearly always made the same of it. So each
of a twin's side fields (PMODE, the ADPCM predictor, ABITS, TMODE, its scale factors, its HF VQ
vector) is coded first as whether it is the earlier channel's, at the odds that has had for that
field, the two in the same pass (so XXCH's channels are only each other's twins: in FATE's XBR
and X96 XXCH samples its two are bound to one WAV channel); and an index whose ABITS, step and
ADPCM prediction are the earlier channel's goes as that one's index, far from any boundary. Where
they differ but the earlier channel's step is no coarser, its decoded value is taken as the
audio's, once that has been the index clearly more often than the audio's own: against a clipped
decode it is, against a lossless WAV it isn't. The 7-frame DTS-HD MA samples 2-22% smaller,
FATE's other samples 12-28%, the XXCH ones 16-32% (`xbr_xxch_71_24_48_3840`'s 4035 bytes to
2734), `master_audio_7.1_24bit.dts` 1.7%; no other stream at hand has a twin.

### The model

Each element is binarised, and each decision goes to one of sixteen families (`fam.inc`,
ac3pack's, m4vpack's and h264p's): counters chosen by context indices, mixed in the logistic
domain, refined by APMs, then range coded (`rc.inc`). `famvars.inc` lists the variables the model
gives each family; `IDX/l9/<family>.idx` declares level -9's indices over them and their tunable
parameters, and `IDX/l8/` level -8's (the same but for the families' parameters, below), which
`IDX/idx2inc.pl` turns into `MOD/l9/` and `MOD/l8/` (`./mk.sh mod`; the format:
[IDX/IDX-FORMAT.md](IDX/IDX-FORMAT.md)). The tables are mapped zeroed and take memory where they are
written; the APMs' rows and the third mixer's, by their contexts' decision nodes (an APM's up to
504 bytes a node), are laid out in the order a stream first codes them (a context's nodes' rows by
an index of their own: the same model), so that a short stream touches a page of them where it
touched several (a 7-frame stream's run maps 700 fewer pages, a quarter of them). A value against
its prediction (the hdr, side, ABITS and scale factor families') is its difference's magnitude, then
its sign, since format 175 a decision of the family's own (its last node, under all its contexts),
and only where both signs could be the value (a sign counter of its own before, above).

- **hdr**: the frame's header, the coding header and the subframes' headers, each field against its
  last values (the extension's headers too: XCH's and X96's frame size against the one its sync
  word's distance to the frame's end makes); the container's kinds and lengths.
- **sid**: a subband's PMODE (against the gain and the rise above) and TMODE, and the predictors and
  HF VQ vectors coded as they are (X96's, and the core's where X96 codes the subband too). A
  channel's the WAV doesn't bind go without a family since format 262 (sid's until format 167, then
  sdn's), as the LFE's values do where it isn't bound: by classes or rows of weights of their own,
  each in one step of the range coder (`sdcls.inc`, above); the core's HF VQ vectors since format
  173, but for whether each is the subband's last one, by a mixture of their own, below.
- **sdd**: a decoded WAV's (as the scale factor or the bit allocation search shows it, as for abd,
  or at -9 where under 90% of its indexes have been the audio's; sid's until format 132, below).
- **jsc**: the joint scale factors (the core's and X96's), against the source channel's audio or
  their running mean (sid's until format 116, below).
- **abt**: the bit allocations. A channel's the WAV doesn't bind go without a family since format
  262 (abt's until format 166, then abn's), by the maps of the ABITS by the level (formats 174 to
  241, above) and rows of weights (`sdcls.inc`, above).
- **abd**: a decoded WAV's (as the scale factor or the bit allocation search shows it; abt's until
  format 118, below).
- **scl**: the scale factors, against the RMS's (the LFE's too). A channel's the WAV doesn't bind go
  without a family since format 262 (scl's until format 166, then scn's), by classes about the
  values of their fits (`sdcls.inc`, above).
- **scd**: a decoded WAV's (as the scale factor search shows it; scl's until format 118, below).
- **hit**: whether an index that isn't the audio's is the other side's, and an LFE sample's whether
  it is the audio's.
- **hid**: a decoded WAV's (as for sdd; hit's until format 132, below).
- **smp**: the indexes otherwise (and from format 156 to 158 all of them where the WAV isn't bound,
  as their residuals from a fit of the decoded values, where those have been nearer: above):
  magnitude and sign. A channel's the WAV doesn't bind go without a family since format 260 (smp's
  and smd's until format 159, then smn's), as their residuals from the fit of its decoded values
  (above; since format 258 that value and its scale moved by what the model's errors were at the
  places seconds ago that this one repeats, `loops.inc`, since format 259 the value by a long filter
  of those errors' last third of a second, `echo.inc`), by classes, each in one step of the range
  coder (`cls.inc`, above).
- **smd**: a decoded WAV's (as for sdd; smp's until format 132, below).
- **vqr**: the ranks of the HF VQ vectors (their groups', then theirs in the group).
- **vqp**: the ranks of the predictors (their blocks', then theirs in the block; vqr's until format
  116, below). A channel's the WAV doesn't bind go without a family since format 259, by a learned
  model of the code book's entries (`pvmix.inc`, above; vpn's from format 167), since format 261
  after the samples of their subbands (`pvlate.inc`, above).
- **vpd**: a decoded WAV's (as for sdd; vqp's until format 132, below).
- **raw**: bytes kept as bytes, the bits after the subframes, those before the extension's sync word,
  and XXCH's other bits.

A decision's counters (each an adaptive probability and a fast one), A's refinement by the first
APM, the outside prediction (vqr's and abt's), the bias and the hint's counter go to three mixers,
each by an index of its own, and the final mixer mixes theirs by the decision's node and the hint's
state. A mixer's row starts at 1/24 for each input, but since format 111 at a quarter for the
outside prediction, and the final mixer's at a third for each mixer and 0 for the bias (a quarter
each before): the regression set 99 bytes smaller, `s.2.dts`'s core 55, the calibration set 151
(the final mixer's alone 30; the outside prediction's at an eighth or a half, 28 and 36 bytes
bigger than at a quarter; the final mixer's 2/5 each, 18 bigger than before, the bias's a quarter
kept, 18 bigger; the outside prediction in the final mixer too, at 1/5 as the others then, 1187
bigger; a new row of the first three from weights by node that every decision trains, 122).
Since format 112 each family's are its own (`IDX/l9/<family>.idx`'s `wp`, `wq`, `wo` and `wf`,
tuned on its dumps), the counters' too: their adaptive probabilities' 1/15 to 1/5, their fast
ones' 0 to 1/32, the final mixer's a quarter to 0.46 for each mixer: the regression set 70 bytes
smaller (at 1/10 and 0 for every family, 44; the adaptive ones' at 1/48 and the fast ones' at
1/16, 48 bigger). Since format 113 A's refinement's too (`wa`), and the final mixer's rate and
boost its own (`lf` and `bf`, in 16ths of the others'), tuned with the rest (below): 37 bytes
smaller than with format 112's tuned anew (hit's and raw's final mixers at 5/8 of the others'
rate and without the boost, vqr's and smp's at a quarter of it). Since format 114 mixers 2 and 3
have rates of their own too (`l2` and `l3`, in 16ths of mixer 1's), tuned with the rest: 57 bytes
smaller (sid's and scl's mixer 2 all but still, at a rate of 1); since format 115 boosts of their
own too (`b2`, `b3`): 7 bytes smaller. Since format 234 the final mixer's row is by the node and an
index of its own, x, not by the hint's state, and in abd and vqr the outside prediction's stretch is
its fifth input (above).

A family's probabilities are 12-bit, the range coder's 18 (15 before format 103): at 1/4096 a
decision that is all but sure costs 3.5e-4 bits, and most of a stream's are (418 thousand of the
families' 614 thousand in `s.2.dts`'s first 3 MB, 9 of them the other way). So since format 102 a
decision within 4/4096 of either end (8/4096 since format 104) goes to the coder at its own
precision, by how often the family's such decisions went the unlikely way (each family's counts in
bins: at the end, next to it, 3 or 4 off, and since format 104 5 to 8 off; their (f + 1/2) / (n +
1), halved at 2^16), never less sure than its 12 bits: `s.2.dts`'s core 0.71% smaller (79479 bytes
to 78916), `open bitrate.dts`'s 8.0%, `ES 6.1 16bit.dts`'s 2.1%, the lossless WAVs' others
0.15-0.75%, the other decoded ones 0.04-0.17%; the 7-frame samples as they were, too short for the
counts (on six of the streams, the first two bins alone 7 bytes bigger, each end's bins of its own
1 bigger; the fourth bin 2 bytes smaller with the coder at 15 bits, 12 at 18, a fifth to 16/4096 2
more). Past the cap (format 105), a decision's unlikely value goes at its probability times how
often the family's such decisions went that way against how often they were expected to (each with
a prior of 2, by the probability's log2, in halves until format 107); to 255/4096 until format
108: `s.2.dts`'s core 16 bytes smaller, `96-24.dts`'s 9; to 511/4096, `s.2.dts`'s 19 smaller still
but the short streams 14 bigger. Since format 108 every decision goes so, in a table for each kind
of decision (a sign's, a value's first decision's, its others' through the mixers, a mantissa's with
the hint's, one's without), between its bin's correction and the next one's by where in the bin its
probability lies, with a prior of 16 decisions from 256/4096 on, halved at 16384: the regression
set's short streams 0.15% smaller, `s.2.dts`'s core 0.06% (to 1023/4096, by the bins alone and with
a prior of 2, `s.2.dts` 32 bytes smaller and the short streams 9 bigger; a prior of 8 from 256/4096
on, the short streams 17 smaller; every decision, 20 bytes more; the interpolation 26; the kinds'
tables 42; a prior of 32, 14 bigger).

Until format 103 the range coder (`rc.inc`, h264p's) took a 0's share of the range as the range's
top bits times its probability: the range is 2^24 or more, so at 15 bits the share came out short
by up to 2^-9 of itself, a likely 0 dearer by up to 0.003 bits (at 16 bits by twice that: 3-14
bytes bigger on five of the regression set's streams). Since then the share is the exact product,
in 64 bits, and the probabilities have 18 bits (one of 2^-18 still a share of 64 or more):
`s.2.dts`'s core 0.61% smaller (by 482 bytes), `open bitrate.dts`'s 6.0%, `ES 6.1 16bit.dts`'s
2.3%, the lossless WAVs' others 0.1-0.7%, the other decoded ones 0.02-0.4%, the 7-frame samples
within 2 bytes (the product alone, at 15 bits, 0.02-1.0% on six of the streams; 20 bits as 18).
The hit flags' probabilities go to 2^-18 with it, the families' all but sure decisions too. A
decision may then leave the range as little as 64, where at 15 bits it left 512 or more, so the
range comes back to 2^24 by up to three bytes, not two (with two, four decisions in a row each
coded against a probability of 2^-18 could leave the next a share of 0, and the decoder would lose
its way; `s.2.dts` leaves less than 256 of it 15 times, as little as 128, `ES 6.1 16bit.dts` 71).

The parameters started as ac3pack's tuned level -9's (its sid, mag and raw families'), then were
tuned as ac3pack's are: `./mk.sh dump 9 DIR stream wav ...` writes what each family codes,
`./mk.sh famtune 9` builds `famtune`, which codes a family's dumps again, and `IDX/ftune.py`
hill-climbs each family's parameters against them, a bit at a time; `IDX/import.pl` folds the
winners into the `.idx` files. The dumps were of three streams: `s.2.dts`'s first 3 MB and 3 MB of
its middle, and FFmpeg's `master_audio_7.1_24bit.dts`. Two runs of three passes each (the second
after abt's last contexts, on new dumps) took each family's output on them down by: abt 6.8%, sid
9.3%, hit 8.9%, hdr 7.1%, scl 4.1%, raw 3.3%, smp 1.5%, vqr 1.3%; and the whole of `s.2.dts`'s
core, which wasn't in them, by 4.7% (415945 to 396547 bytes). abt was tuned again for its contexts
added since (three passes, on those and two decoded streams: FATE's `dts_es.dts` and 400 frames of
`open bitrate.dts`), 0.9% off its output on them, and as much on streams that weren't; and again for
the staircases (two passes, on those five and `Master Audio 5.0 96khz.dts`, `Master Audio 7.1.dts`
and `3-1.dts`), 7.1% off its output on them, and 0.9% off the whole of `s.2.dts`'s core (then
for the second guess, two passes more, 0.8% off its output); and again after the frame's bits
set the level (three passes, on the lossless WAVs' six and four decoded streams: `open
bitrate.dts`, `ES 6.1 16bit.dts`, FATE's `dts_es.dts` and `96-24.dts`), 4.9% off its output on
them: the decoded streams 0.4-3.4% smaller, the lossless WAVs' within 0.2% (tuned on the lossless
six alone, it took 1.6% off their output but made the decoded ones 0.3-4.5% bigger). Tuning
the other families again on the five's dumps took 0.2% off theirs but made the streams outside
them bigger (`Master Audio 7.1.dts` by 1.9%), so they stayed as they were; so did sid and vqr
after the transients' and the margins' contexts (on the eight, and `96-24.dts`): 5.3% and 0.7%
off their output on them, but `96-24.dts`'s core 1.4% bigger (sid; it wasn't in that set) and the
whole of `s.2.dts`'s 0.2% (vqr), the short streams' faster adaptation not the long one's. After the
HF VQ groups' learned scores, vqr was tuned again (a pass, on the whole of `s.2.dts` and the ten
streams above with a WAV each, `ES 6.1 16bit.dts` and FATE's samples among them, each of the ten's
dumps three times, so that the long stream weighs as much as the short ones): 1.3% off its output on
them, every stream at hand smaller (`s.2.dts`'s core 0.7%; tuned on the whole of `s.2.dts` with the
ten once each, it took 0.75% off that but made `open bitrate.dts` 0.7% bigger, and with `s.2.dts`'s
two 3 MB pieces for it, 0.1%, the short streams 0.1-0.6% smaller). So were scl and abt after the
64-band analysis's gain (a pass each, on the same dumps): 4.2% and 0.9% off their output on them,
the whole of `s.2.dts`'s core 0.7% smaller and `96-24.dts`'s 0.9%, `ES 6.1 16bit.dts`'s 0.8%, but
the short streams and `open bitrate.dts` up to 0.7% bigger (`s.2.dts`'s two 3 MB pieces 0.2% and
0.3%, `open bitrate.dts` 0.7%, the 192 kHz `xll` sample 0.6%), its parameters the long streams'.
Then hit and sid, after the top subband's leak noise (a pass each, on new dumps of the same
streams): 2.1% and 2.2% off their output on them, `96-24.dts`'s core 0.8% smaller, `open
bitrate.dts`'s 1.2%, `ES 6.1 16bit.dts`'s 0.9%, `s.2.dts`'s 0.1%, the rest within 10 bytes (the 192
kHz `xll` sample's 0.3% bigger). Then raw and hdr (a pass each, on those dumps): 14.5% and 12.0% off
their output on them, `open bitrate.dts`'s core 4.4% smaller, `ES 6.1 16bit.dts`'s 2.0%,
`96-24.dts`'s 0.4%, `Master Audio 7.1.dts`'s 0.5%, the `xll` samples' up to 2.2%; a few streams 1-4
bytes bigger. With the predictors' two ranks, vqr again (two passes, on new dumps of the same set):
0.26% off its output on them, `s.2.dts`'s core 0.07% smaller, the others' up to 0.45%. With bg, abt
again (a pass, on new dumps), and sid, scl and hit a little (a part of a pass, on the dumps before):
1.43% off abt's output on them. Then sid, scl, hit and vqr (a pass, on those dumps; hit's nearly):
0.01-0.16% off their output on them; and with the allocation table and the transients' mean squares,
abt and sid (two passes, on new dumps): 2.3% and 0.1% off theirs. After the near misses, the WAV's
end, the staircase's agreement and the channel's misses, smp, abt, sid and hit (on new dumps; two
passes each but hit's one): 1.0%, 0.3%, 0.01% and 0.4% off their output on them, FATE's XXCH samples
0.5-1.4% smaller and its `dcadec-suite` ones 0.4-1.0% (one 2 bytes bigger), the others within 0.4%
(`s.2.dts`'s core 9 bytes bigger). After the searches of formats 38-46, abt, scl, hit, sid and smp
(on new dumps; abt's a pass, the others' a part of one): 1.21%, 0.44%, 0.14%, 0.02% and 0.04% off
their output on them, `ES 6.1 16bit.dts`'s core and `open bitrate.dts`'s 0.8% smaller,
`master_audio_7.1_24bit.dts`'s 0.5%, `s.2.dts`'s 0.06%, the 7-frame samples' up to 4 bytes bigger.
Then vqr, hdr and raw (on new dumps; two passes): 0.11%, 7.4% and 0.75% off their output on them,
`open bitrate.dts`'s core 3.5% smaller, `ES 6.1 16bit.dts`'s 0.7%, `3-1.dts`'s 0.5%, the rest up to
0.6% (one of FATE's samples a byte bigger). After format 51's fit, vqr, scl, sid and hit (on new
dumps; a pass): 0.03%, 0.10%, 0.04% and 0.06% off their output on them, `s.2.dts`'s core 0.04%
smaller, FATE's `dcadec-suite` samples up to 6 bytes bigger. With the nearness and the margin
against the level as contexts of their own (format 55), scl and vqr (on new dumps; a pass):
0.85% and 0.18% off their output on them, the lossless WAVs 0.2-0.7% smaller, the others within
10 bytes. With the groups' margin and the vectors' near ties (format 56), scl, vqr, sid, abt, smp
and hit (scl another pass on those dumps, vqr a pass on new ones, the rest a pass): 0.15%, 0.28%,
0.01%, 0.21%, 0.01% and 0.05% off their output on them, `s.2.dts`'s core 0.4% smaller, every
other stream within 20 bytes, most of them smaller. Then hdr and raw (a pass, on format 56's
dumps), abt and vqr again (a pass each on those), vqr and scl once more: 0.33%, 0.15%, 0.09%,
0.15% and 0.02% off their output on them, `s.2.dts`'s core 0.04% smaller, the rest within 7
bytes. With the scale factors' runs and the rank buckets' gaps (format 58), scl (two passes) and
vqr (a pass) on new dumps: 0.15% and 0.09% off their output on them, `s.2.dts`'s core 0.09%
smaller. With the HF VQ values scaled into their scale factor's region and a missed group's
vectors from the scores' boundary (format 59), vqr and scl (a pass each, on new dumps): 0.02% and
0.17% off their output on them, `s.2.dts`'s core 0.06% smaller. With the HF VQ misses by their
boundaries and PMODE's and TMODE's rise (format 60), vqr (two passes, on two new dumps), scl and
sid (a pass each, on the second and a third): 0.03%, 0.22% and 0.21% off their output on them,
`s.2.dts`'s core 0.18% smaller. With the margins in the boundary order's terms (format 61), vqr
(two passes, on two new dumps): 0.09% and 0.12% off its output on them, `s.2.dts`'s core 0.09%
smaller. With the transients' threshold by the subband (formats 62 and 63), abt, scl, sid, hit,
hdr, raw, smp and vqr (a pass each, on new dumps): 0.40%, 0.04%, 0.41%, 0.12%, 0.10%, 0.03%,
0.00% and 0.01% off their output on them, `s.2.dts`'s core 0.38% smaller (its PMODEs 0.97 KB to
0.57). With the transients' class and the ABITS by that threshold alone (format 63), sid and abt
again (format 64, a pass each on new dumps): 0.32% and 0.06% off their output on them, `s.2.dts`'s core
0.01% smaller. With the LFE by the encoders' filter (format 64), every family again (format 66, a pass
each on new dumps): hit 0.24% off its output on them, scl 0.05%, smp 0.03%, abt and hdr 0.02%, sid
0.01%, vqr and raw 0.00%; `s.2.dts`'s core 0.02% smaller. With the hit cells' fractions, two speeds
and miss classes and the HF VQ near ties (formats 71-74), scl (two passes) and hit (a pass) on
new dumps (format 75): 1.03% and 1.60% off their output on them, `s.2.dts`'s core 0.07% smaller,
FATE's `dcadec-suite` samples up to 1.5%, the rest within 10 bytes. smp, sid and abt (a pass each
on those dumps) took 1.55%, 0.25% and 0.47% off theirs but made the longer streams bigger (smp
the five medium ones 27 bytes in all, sid `96-24.dts`'s core 38 bytes, abt `ES 6.1 16bit.dts`'s
16), and vqr's two passes 0.05% off its output changed little, so they stayed as they were.
Then smp, sid, abt, vqr and hit again (format 76, two passes each) on those dumps with the
longer streams weighted up (`96-24.dts` and `ES 6.1 16bit.dts` three times, `s.2.dts` and
FATE's three dcadec-suite samples once, the rest twice): 0.25%, 0.02%, 0.05%, 0.02% and 0.30%
off their output on them; smp's and vqr's kept, the 25 short and medium streams 69 bytes smaller
in all, the other streams within 3 bytes (sid and abt changed none by more than 4 bytes, hit made
the short streams 38 bytes bigger). With sx (format 78), abt, sid, hdr and raw (two passes each,
on new dumps weighted the same way; hdr's and raw's first passes and sid's start on the dumps
before sx, which they don't see): 1.85%, 0.02%, 3.8% and 7.3% off their output on them; abt's,
hdr's and raw's kept (`s.2.dts`'s core 72 bytes smaller, the short streams 160, `Master Audio
7.1.dts`'s 29), sid's not (the short streams 31 bytes bigger). With sx in six classes (format 79),
abt again (two passes, on new dumps): 0.17% off its output on them, the short streams 9 bytes
smaller, the others within 4. With the hit cells by the channels before (format 80), scl, smp, hit
and vqr (format 81, two passes each, on new dumps): 0.24%, 0.06%, 0.35% and 0.00% off their output
on them; scl's and smp's kept (`s.2.dts`'s core 12 bytes smaller, the medium streams 3-11), hit's
not (the short streams 30 bytes bigger). With the bias and the FFT path's level (format 82), vqr,
hit, smp and scl again (two passes each, on new dumps; none gained in the second): 0.03%, 0.32%,
0.03% and 0.05% off their output on them; vqr's, smp's and scl's kept (`s.2.dts`'s core 11 bytes
smaller, the short streams 20), hit's not (the short streams 27 bytes bigger again). With the
calibrations of formats 104-108, every family again (format 109, one or two passes each, on format
107's dumps of the thirteen streams weighted as before): 0.05% off their output on them in all;
vqr's, scl's, abt's, hdr's and sid's kept (`s.2.dts`'s core 42 bytes smaller, the short streams
16), smp's and hit's not (with the far misses' distances, 4 and 3 bytes bigger). With those, smp
and hit again (format 110, two passes each, on format 109's dumps): 0.32% and 0.23% off their
output on them; smp's kept (the short streams 24 bytes smaller, `s.2.dts`'s core the same), hit's
not (8 bytes bigger). With the mixers' initial weights (formats 111 and 112), every family again
(format 113, on format 109's dumps; two passes each, abt and sid one and part of a second): 0.13%
off their output on them, the regression set 116 bytes smaller (`s.2.dts`'s core 36); and once
more from that (format 114, one pass each): 0.03% more off their output, the regression set 20
bytes smaller; and again (format 115, one pass each, with mixers 2 and 3's boosts): 0.07% more
(scl's alone 1.1%), the regression set 63 bytes smaller. Since format 116 two kinds of values
have families of their own. The joint scale factors were 95% of sid's output on the dumps
(`96-24.dts`'s X96 ones, all but noise: above), so sid's parameters were theirs; now jsc's
(from sid's: 0.08% off theirs apart, then three passes, 0.22% more), and sid's own were tuned
again on its other fields (two passes, 2.2% off their output). And the ADPCM predictors' ranks
went with the HF VQ vectors' (vqr's), which the long `s.2.dts` weighs the most: now vqp's (from
vqr's: apart, 0.6% bigger at first; two passes, 1.5% off that), the HF VQ ranks' tuned again on
their own (three passes, 0.18% off theirs). In all, the regression set 189 bytes smaller
(`96-24.dts`'s core 90, `s.2.dts`'s 42, FATE's XXCH samples 10-17 each). Format 117's
changes are for a DTS:X encoder's streams (the LFE half a step up, the subbands' running
difference, above): the Cymatics stream's core 2.6% smaller, the regression set 23 bytes
(`ES 6.1 16bit.dts`'s LFE). Since format 118 a decoded WAV's bit allocations and scale factors
have families of their own, abd and scd, taken where the scale factor search has been right more
often than the better rule by a 16th (its rule for the rest, ss_rule(), wants 64 more and an 8th:
by that, FATE's 7-frame decoded samples 1-23 bytes bigger each, most of their frames coded before
it switched), the bit allocations also where the bit allocation search's rule says so (X96's
where X96's does). Tuned on the decoded streams' dumps alone (four passes and three), abt's
parameters took 5.4% off theirs there, scl's 2.3%; and on the lossless ones' alone
(three passes and one), abt's 2.1%, scl's 1.7% (one pass of abt's on all of them, 0.04%). In all,
the regression set 309 bytes smaller (`s.2.dts`'s core 115, `ES 6.1 16bit.dts`'s 55), the
calibration set 278, the Cymatics stream's core 233. Tuned apart the same way, smp's, vqp's, hit's
and sid's took 0.3-0.7% off theirs on the decoded streams, too little for families of their own
(until format 132, below: the lossless streams' sid, tuned apart, took 18% off its output on
theirs). Since format 119 the switches to a decoded WAV's rules come sooner: the scale factor
search's, ss_rule() (the rest of the model's, and since format 118 the decoded WAVs' families'),
where it has been right more often than the better rule by a 32nd (it wanted 64 more and an 8th,
which FATE's 7-frame decoded samples never reached; the families, a 16th), X96's subbands' the same
(64 more and an 8th before), and the bit allocation search's by 16 more and a 32nd (32 before). The
decoded WAVs' streams 0.67% smaller in all (the regression and calibration sets' short ones), the
lossless WAVs' the same: the regression set 417 bytes smaller (`96-24.dts`'s core 194, FATE's XXCH
samples' 37-60, `dts_es.dts`'s 64), the calibration set 431. Taken from the first frame on instead
(as a header flag would have them), the decoded WAVs' rules made those streams 26 bytes smaller
again but three of FATE's samples 32 bigger (the XBR samples and x96_xch, whose searches are right
no more often than the RMS rule): not worth a flag. Format 120 retunes abd and scd on format 119's
dumps of the decoded WAVs' streams (three passes each: 1.9% and 1.35% off their output there): the
regression set 46 bytes smaller, the calibration set 34. Format 121 retunes vqr, smp, hit, vqp, abt
and scl on format 120's dumps of the 14 streams (weighted as before; one pass to three, as each kept
gaining): scl's output there 0.7% smaller, vqp's 0.3%, hit's 0.13%, the others' 0.01% or less; on
the Cymatics stream's, hit's 1.9%, scl's 4.3%. Its sid, tuned the same way (1.1% off its output
there), is left out: the Cymatics stream's sid output 2.5 times bigger with it, 2887 bytes. The
regression set 22 bytes smaller, the calibration set 26, the Cymatics stream's core 667. Format 126
retunes abt on format 125's dumps (four passes, 0.17% off its output there): the regression set 54
bytes smaller, the calibration set 43, the Cymatics stream's core 18. Its sid, tuned the same way
(2.3% off its output there; the calibration set 79 bytes smaller again, the 28 short streams 63), is
left out again: the Cymatics stream's core 141 bytes bigger with it. Format 128 retunes sid on
format 127's dumps, the Cymatics stream's among them (weighed as two of 28 streams; part of a pass
in two hours, 3.2% off its output there): the regression set 9 bytes smaller, the calibration set 5,
the 28 short streams 7, the Cymatics stream's core 81 (its transient modes 217 bytes to 143). Its
hit, abt and vqr, tuned the same way (1.2%, 0.8% and 0.3% off theirs there), are left out: each made
the Cymatics stream's core 140-160 bytes smaller and the other sets 9-41 bytes bigger. Format 129
retunes scl, smp, vqp and abd on the same dumps (two hours, the four at once: scl three passes and
part of a fourth, 3.6% off its output there; smp seven, 0.38%; vqp two, 0.1%; abd seven, 0.9%): the
regression set 37 bytes smaller (`s.2.dts`'s core a byte bigger), the calibration set 103, the 28
short streams 114 (none of them bigger), the Cymatics stream's core 113. Format 130 adds level -8
for what format 128 left out: level -9's model with hit's, vqr's, abt's and smp's parameters tuned
on the dumps of the Cymatics stream (weighed twice) and of seven cuts of it, 8 frames to 98 s (two
hours in all, from a tuning on the whole stream alone; their output there 2.1%, 0.6%, 2.4% and 0.6%
smaller than with level -9's parameters), which `c` takes where the binding mixes two WAV channels,
one with a gain before the mix, as that encoder's downmix does: the Cymatics stream's core 543 bytes
smaller (0.88%), the cuts 32-148 bytes smaller each but for the 8-frame one (5 bytes bigger); the
other streams take -9, as before. Tuned on the whole stream alone, the four had made its core 514
bytes smaller but the two cuts that start quiet 13 and 69 bytes bigger and the 8-frame one 51.
Format 131 retunes the four families -8 still had as -9's, scl, sid, vqp and hdr, at each level:
-9's on format 127's dumps of the 14 streams alone, now that the Cymatics stream takes -8, and of
two outside the sets, FATE's 192 kHz sample with 300 silent frames before it (above) and the
silent-surround one (sid 1.4% off its output on the 14 streams' dumps, half off the 192 kHz
stream's, which sid tuned on the 14 alone had made 15% bigger; scl 0.4%; vqp and hdr nothing), -8's
on its and its cuts' (sid 12.8%, scl 4.8%, hdr 8%, vqp 4%): the regression set 27 bytes smaller, the
calibration set 55, the 28 short streams 32 (`open bitrate.dts` 16 bigger), the 25 short streams 15,
the Cymatics stream's core 126 bytes smaller (0.21%), its cuts 9-89 each, the 192 kHz stream's 364
(993 to 629). hit, vqr, abt and smp, retuned the same way at -9 (0.02% off theirs), are left out:
the regression set 10 bytes smaller with them, the 25 short streams 2 bigger. Format 132 gives hit,
smp, vqp and sid a family each for a decoded WAV's decisions, hid, smd, vpd and sdd, taken where abd
is (the scale factor or the bit allocation search right clearly more often) and, at -9, where after
a 5.1 frame's indexes fewer than 90% of them have been the audio's: FATE's XBR and XXCH samples,
whose searches fail too (82.9-85% the audio's; with the other families `x96_xch_61_24_96_3840.dtsc`
and `xbr_xch_61_24_48_3840.dtsc` 23 bytes bigger each; at 95% the lossless WAVs' noisy first frames
went with them, `s2h.dtsc` 13 bytes bigger; at -8 the Cymatics stream's 8-frame cut, its indexes
75.5% the audio's, 20 bytes bigger). Format 118 had found too little apart in these four for
families of their own; it is the lossless streams' parameters that differ now: tuned on format 127's
dumps of those streams alone, sid's took 18% off its output there (851 bytes to 697, a pass), vqp's
4.1%, hit's 0.5% and smp's 0.4%; on the decoded ones' alone, sid's 2.9%, hit's 1.3%, vqp's 0.6% and
smp's 0.3% (50 minutes for each kind, the four at once). From those, tuned again on new dumps of the
14 streams and the two outside the sets (weighted as before), the decoded WAVs' families on their
decisions there (hid's output 1.5% smaller, sdd's 1.5%, vpd's and smd's 0.2% and 0.1%) and the
others on the rest (sid's 3.8%, hit's 0.1%; two and a half hours of tuning in all): the regression
set 195 bytes smaller (`s.2.dts`'s core 18), the calibration set 159, the 28 short streams 170 (13
of them 2-32 bytes smaller, 10 of them 1-11 bigger, FATE's XBR, XXCH and X96 samples the most), the
25 short streams 72, the 192 kHz stream with 300 silent frames before it 20 (629 to 609); FATE's
DTS:X sample, its indexes 37% the audio's, 32 bytes bigger (2400 to 2432). A decoded WAV's families
learn from the first decisions they take, not from the stream's start: with the others' parameters
as they were, those streams came 1-9 bytes bigger. Level -8's four are -9's, the Cymatics stream and
its cuts as they were. Format 140 tunes hit and smp again, whose contexts format 139 changed for
the LFE values: at -8 on the Cymatics stream's dumps (twice) and its cuts', before and after its
LFE's fixed filters took their gain (above), at -9 on the 16 streams' as weighted before (hit's
output there 0.6% smaller, smp's 0.02%). Format 141 tunes the decoded WAVs' hid, smd and scd again
with FFmpeg's five encodes among those dumps, none of which any tuning had had before: their output
2.0%, 1.0% and 0.7% smaller there; FFmpeg's encodes 27764 bytes from 28023 (0.9%), against its
16-bit decodes of them 1102817 from 1105689 (0.26%), its encode of the 16-bit WAV (above) against
its 16- and 24-bit decodes 0.06% and 0.3% smaller; the regression set 22 bytes smaller, the
calibration set 25, the 28 short streams 27, the 25 short streams 24, none bigger. Format 142 tunes
hid and smd again on those dumps made again, the decoded WAVs' hit cells against their LSB (above):
their output 0.7% and 0.2% smaller there, FFmpeg's encodes 55 bytes (27164 to 27109), the 28 short
streams 10 and the 25 short streams 9 of the 34 and 44 they had grown, the calibration set 10 of
its 26. Format 168 tunes the decoded WAVs' six families again, abd, scd, smd, hid, sdd and vpd, on
dumps of decoded WAVs alone: the 24-bit decodes of `96-24.dts`, `dts_es.dts`, FFmpeg's `f1.dts` and
`f4.dts`, a DTS:X cut, a cut of `dtswavsample16.wav` and the first MB of `padded.dts`,
`dtswavsample14.wav`, the DTS CD's sample, `ES 6.1 16bit.dts` and `open bitrate.dts`, and the 16-bit
decodes of `dts_es.dts` and of `f4.dts`'s first 400 KB, weighted by copies (36 in all; 88 minutes,
four to six passes each): their output there 102391 bytes to 99238 (sdd's 9.0% smaller, abd's 7.6%,
scd's 3.8%, vpd's 1.8%, hid's 0.9%, smd's 0.8%). With their WAVs, the check lists' 67 runs 1467537
bytes to 1455804 (0.80%: the DTS CD's sample and its packings 4.5-6.7%, `dts_es.dts`'s 16-bit decode
3.4%, `padded.dts` 3.2%, `ES 6.1 16bit.dts`'s 16-bit decode 2.5%, `dtswavsample14.wav` 2.2%,
`dtswavsample16.wav` 2.1%, `open bitrate.dts`'s 16-bit decode 1.4%, FFmpeg's encode of the 16-bit
WAV against its 24- and 16-bit decodes 0.40% and 0.19%; 16 bigger: `96-24.dts` and its two packings
by 111 bytes each, 0.39%, their scale factors 66 and PMODE 27; `ES 6.1 16bit.dts` and its packing by
81, 4.4%, its scale factors 36, ABITS 21 and PMODE 14; FATE's short samples by 3-38 bytes, 0.2-1.4%,
in scale factors and indexes; FFmpeg's `f2.dts` and the 44.1 kHz encode by 8 and 3). Without their
WAVs the 55 streams 0.006% smaller (above). Format 199 tunes the decoded WAVs' scd and abd again at
-9, scd's pl first (format 198's kinds and bands, which its thresholds, tuned when pl was 15 alone
there, mostly merged: `dtswavsample16.wav`'s core 1.9% smaller), on dumps of twelve runs (the 16-bit
decodes of `open bitrate.dts`, `ES 6.1 16bit.dts` and FATE's `dts_es.dts`, the 24-bit ones of those
three, `padded.dts`, `96-24.dts`, Fire, `dtswavsample16.wav`, and FATE's XCH and
`core_51_24_48_768_0` samples) and of FATE's five other short decoded samples with scale factors to
code, the short ones ten times over and `96-24.dts`'s three times (110 in all): scd's output there
59432 bytes to 58730 in a pass after two on the twelve alone (43342 to 38970 on those, but FATE's
short samples up to 11 bytes bigger), abd's 57064 to 55029 in a pass. With their WAVs, the corpus's
36 runs 477738 bytes to 469727 (1.7%: `dtswavsample16.wav` 7.9%, the 16-bit decodes of `ES 6.1
16bit.dts` and `open bitrate.dts` 3.1% and 2.7%, `ES 6.1 16bit.dts`'s 24-bit one 2.4%, `padded.dts`
1.3%; every run smaller or the same but `96-24.dts`, 14 bytes bigger); without them the same. As
fast: by the medians of 15 runs interleaved with format 198's build, twice (the host slow then),
every sample of the check list over 300 KB/s both ways, the least the DTS:X sample without its WAV
compressing, 300 to 312 and 322 to 330. Format 200 tunes the decoded WAVs' smd, hid, sdd and vpd at
-9 on those dumps (a pass each): their output there 135661 bytes to 132929 (sdd's 4.9% smaller,
vpd's 1.7%, smd's and hid's 1.5%). With their WAVs, the 36 runs 469727 bytes to 467642 (0.44%:
`padded.dts` 0.6%, FATE's short samples 0.5-1.9%, `dtswavsample16.wav` 0.5%; three bigger, FATE's
`dts_es.dts`'s 24- and 16-bit decodes by 4 and 7 bytes and `open bitrate.dts`'s 24-bit one by 5);
and without them, where smd and sdd code too, the 31 runs 1730 bytes smaller (FATE's short samples
0.3-1.1%, `master_audio_7.1_24bit.dts` and `Master Audio 5.0 96khz.dts` 0.07%; `padded.dts` 238
bytes bigger, `Master Audio 7.1.dts` 28, three others within 10). As fast: by the medians of 80 runs
paired with format 199's build, the DTS:X sample's times 0.2-1.4% less, FATE's XCH sample without
its WAV 0.7% decompressing; every sample of the check list over 300 KB/s both ways by the medians of
15 runs interleaved, twice. Format 204 tunes abd again (a pass on format 202's dumps of the
decoded runs and FATE's short decoded samples, those ten times over, `96-24.dts`'s three, from where
an earlier, interrupted pass had stopped: its output there 45968 bytes to 45113 in all, 1.9%): on
format 203, with their WAVs, the 36 runs 1395 bytes smaller (`padded.dts`
598, `dtswavsample14.wav` 66, the 16-bit decode of `ES 6.1 16bit.dts` 46; FATE's `dts_es.dts`'s
24-bit decode 2 bytes bigger); without them the same.
`./mk.sh check 9 stream wav ...` (and `8`)
confirms that the tuning build, the shipping build and the build without AVX2 write the same
files at that level.

### The format

"dtsdpack", the format's version (256; a byte to format 255, since format 256 two, a 0 and the
version less 256), the level (9, or 8: above) and above it the stream's packing (since format 145: 0
the core's own, 1 little-endian, 2 and 3 14 bits a word big- and little-endian); what the WAV was
(whether it was one, and since format 155 whether a heights WAV was added into it, its channels and
bytes a sample, its size and the CRC-32 of its first 64 KB; then the heights WAV's channels, bytes a
sample, size and CRC, where there was one) and the binding (the offset; the WAV's samples to the
core's, 1, 2 or 4 (its lower band, then 2), and the lower band's resolution; the LFE's channel; each
core channel's WAV channel, and where it isn't that channel as it is, the second of its mix and
their gains, a downmix table entry's index where they are one, and where it has them, its WAV
channels' gains before the mix and a second pair of those), numbers in 7-bit groups; then the range
coded chunks (a frame as records, bytes between frames, a frame kept as bytes), the end, and the
CRC-32 of the core stream, which `d` checks. The header is 32 bytes (31 before format 256) for a 5.1
stream bound channel for channel (111 before format 90, every binding's fields at a fixed size: up
to a third of a 7-frame DTS-HD MA sample's output).

## What it doesn't do

- A core channel is bound to at most two of the WAV's channels: one that mixes more (a stereo core
  downmixed from 5.1) is bound to its best two, or isn't. Their gains before the mix are tried
  only as 1 and 1 -+ 2^-15 (the Cymatics stream's encoder's), and only at the core's rate. A
  192 kHz stream's WAV goes into XLL's frequency bands at the resolution its samples show (their
  common trailing 0 bits, in its first 4 MB, or as far as 2^16 of them that aren't 0 go, to 256
  MB): a 24-bit stream of 16-bit audio would be taken at 16 bits, untried; a 176.4 kHz one's is
  taken the same way, untried.
- The LFE is predicted at 64x only (LFF 2); a 128x LFE (LFF 1) is coded by the model alone.
- Without the WAV a channel's side information (bit allocations, scale factors, predictors; HF VQ
  vectors until format 173, above) goes by its own past, not by the channel before's (since
  format 158 by how that one moved too, and by its fields where theirs agree, above):
  `open bitrate.dts`'s second channel, nearly its first (98.1% of its bit allocations and steps the
  same), codes them in full again (its scale factors 230 KB of the 2.05 MB). In the other streams at
  hand the channel before's are the same less often than the channel's own last (28.6-40.8% of the
  bit allocations, against 54.9-68.2%; 5.2-8.3% of the scale factors, against 9.9-19.2%).
- Heights are added back from a heights WAV, or a 7.1.4 WAV's own (FFmpeg's layout, by its channel
  mask exactly): no FFmpeg build that decodes 7.1.4 was at hand, so its WAVs were made by its
  source's rule (`dca_xll.c`); a stream whose XLL codes 7.1.4 itself (none at hand) would have its
  heights added the same way, which its core's downmix may not have, and where FFmpeg clipped the
  bed less a height at 24 bits the sum isn't the bed.
- A heights WAV is taken sample for sample from the WAV's start: dtssplit's `prefix.x.wav` has
  samples for the frames with DTS:X object audio alone, so for a stream with object data in only
  some of its frames (none at hand) they would go into the wrong samples past the first frame
  without: still lossless, but the binding and the model miss them.
- A stream's frames are taken in its first frame's packing alone: a frame packed another way is
  bytes between frames, kept as bytes, and so is one its packing doesn't make again (a bit flipped
  in a word's top two of the DTS CD's sample: its 4 KB frame 4.1 KB of the output).
- XXCH has been tried only on the streams made from FATE's (above), and only one channel set is
  parsed, as in FFmpeg; X96 and XXCH in the extension substream aren't in the core (dtssplit keeps
  the extension substream).
- A decoded WAV can't say what X96's joint scale factors are where their source decodes to
  silence: those are coded against 13/16 of their subband's running mean (each new one an eighth
  of it) and 3/16 of the subband below's (the channels' noises' ratio drifts: `96-24.dts`'s core
  0.9% smaller than by a quarter of the sum of the last one and the one below, which make 7% fewer
  bytes than the last alone), and where the two have any power, 4/5 of that and 1/5 of the root of
  their powers' ratio (0.5%; where the source's mean square is 1 to 2, of the decoder's units, that
  root alone: 3.2 bits a scale from 4.9). Still most of `96-24.dts`'s X96 bytes.
- The scale factor search can't see through the decoder's noise: X96's subbands without bits keep
  the peak rule (94%) where the decoder isn't FFmpeg, whose noise the model draws too, and a
  clipped decode (as the full decodes of FATE's XXCH samples are) has values that aren't the
  decoder's reconstruction, where it isn't sure.
- The bit allocation search fits the core's lattice alone, and a DTS 96/24 stream's core subbands
  hold X96's residuals too (85% of `96-24.dts`'s ABITS right: its indexes are fitted to both
  lattices, above, and a subband's scale factor where it has one in the subframe, but not its ABITS).
- A stream costs most at its ends. A cut one's last frame holds the audio that went on past its
  WAV (its analysis reaches 480 samples past it): 1.0-1.4 KB of each here (`open bitrate.dts`'s
  0.3), about what a frame costs without the audio, 15 KB of the regression set's 69 KB without
  `s.2.dts`. The WAV's continuation by LPC makes the indexes whose windows end 64-128 samples past
  it 71-77% of the time, 42-59% at 128-192, 10-26% at 192-256 (their signs 83-90%); past 224 they
  go without it (192 until format 103: the regression set's cut streams 42 bytes smaller, 6 of them
  1-22 smaller, `open bitrate.dts` 9 bigger, `s.2.dts`'s first 3 MB 6; 128, 160, 256 or 320 bigger
  in all, a choice of them for each stream 15 bytes smaller still). In three of
  them (`Master Audio 7.1.dts`, `Master Audio 5.0 96khz.dts`, the 3 MB from `s.2.dts`'s middle) the
  frame before cost as much again, its analysis all in the WAV: their WAV's last frame is FFmpeg's
  decode of that frame alone, its synthesis without the frames before (as where the lossless
  extension ends before the core does: every channel but the LFE starts at 0 and comes to the
  decode by the frame's end; the decode going on in its place, the 3 MB from the middle 28%
  smaller), and nothing in it says what the frames before add there. The WAV taken a frame shorter
  costs more (67-164 bytes), the last frame's own samples being there; so since format 101 the
  frames before alone take the continuation from that frame's start (every channel but the LFE),
  where that makes more of their indexes, a bit, and go without the audio past it by 256 samples
  or more where it makes fewer than half of those, a second bit (128 to 384 tried): the 3 MB from
  the middle 8.4% smaller, `Master Audio 5.0 96khz.dts` 5.0%, `Master Audio 7.1.dts` 2.9%. (A
  decoded WAV's last frame could be solved for, the decoder's synthesis being known, but the
  system is ill-conditioned for the frame's later blocks; and the frames before's part of a
  last frame decoded alone can't be: the WAV has none of it.) And in its first frames
  the WAV isn't quite the encoder's input: `3-1.dts`'s first six 1.6 KB, noise of about a step,
  white, in all its subbands, as if each channel's decoder state caught up; and a whole program's
  too, `s.2.dts`'s first 15 frames about 0.8 KB (9% of frame 0's indexes missed, 1% of frame 10's,
  0.1% after), noise of 0.15 of a step falling to 0.05, in all its subbands, not a gain or an
  offset, with the XLL residual whole from the first frame: the model's indexes there cost less
  than their hit flags alone would, the noise's level known frame by frame (573 bytes against
  686).
- What is left is mostly the encoders' own arithmetic, which the WAV doesn't show. Of `s.2.dts`'s
  core at format 127 (its costs by field, `-DDTSD_FSTAT`'s, and by subband and the hit flags'
  apart, in a build counting them), the top four subbands, 21 to 24 kHz and little but the
  encoder's FFT noise, took 47.8 KB of 76.4: band 31's HF VQ indexes 24.8 KB and its scale factors
  9.2, subbands 28-30's 13.8; the subband samples' hit flags 20.3 KB, for 47125 misses in 55.7
  million samples, 3.4 bits a miss, where a boundary crossed by Gaussian noise of a known level
  costs 3.3 (3.7 for Laplacian noise); the missed values themselves 12 bytes. The Cymatics
  stream's core: its top four subbands 30.0 KB of 62.0 (band 31's HF VQ indexes at the smallest
  scale factor 11.4 KB, 46676 vectors, the model's first group the encoder's 73% of the time and
  its nearest vector 78%), its hit flags 14.3 KB (34218 misses in 68.8 million, 3.3 bits each;
  3.0 KB of that in its last 3.4 seconds, where the centre alone has the bits, every subband at
  ABITS 24, and 5% of its samples miss), its LFE 8.9 KB, its bit allocations 5.9 KB.
- One thread, and one model: its two levels differ in their families' parameters, -8's tuned on
  one DTS:X stream (and pieces of it); a build holds the model's code once for each (12.1 MB,
  7.0 MB with -9 alone).

## Build

```
./mk.sh release
```

or by hand:

```
g++ -O3 -fno-stack-clash-protection -march=x86-64-v3 -ffp-contract=off -std=c++11 -fno-exceptions -fno-rtti -ILib3 -pthread -static -o dtsdpack dtsdpack.cpp
```

AVX2 or not, the files are the same (`-static` only makes a short run start sooner; without
the static C library, `-static-libstdc++ -static-libgcc`, as `mk.sh` takes then);
`-DDTSD_ONLY=9` builds level -9 alone (7.0 MB, not 12.1; its `c` takes -9 for every stream and
its `d` reads -9's files alone). It needs GCC's or Clang's `__int128`. `MOD/` is generated
from `IDX/` (perl) and kept in the repository, so a plain build needs no perl; `tables.inc` is
generated from FFmpeg's `libavcodec/dcadata.c` by `tools/mktables.py`, `IDX/l9/*.idx`'s first
declarations by `tools/mkidx.py`, and `hfgroups.inc` (the HF VQ groups' scores) by
`tools/hfgroups.py` (numpy) from the vectors `./mk.sh hfdump DIR stream wav ...` writes: those of
`s.2.dts`, `Master Audio 5.0 96khz.dts`, `Master Audio 7.1.dts`, `master_audio_7.1_24bit.dts` and
`3-1.dts`, in that order, make it as it is; and `pvqblocks.inc` (the ADPCM predictor search's
codewords) by `tools/pvqblocks.py` (numpy) from the predictors `./mk.sh pvqdump DIR stream wav ...`
writes: those of `s.2.dts`, `master_audio_7.1_24bit.dts`, `Master Audio 5.0 96khz.dts`, `Master
Audio 7.1.dts` and `3-1.dts`, in that order; and `lfefilter.inc` (the encoders' LFE filter) by
`tools/lfefilter.py` (numpy) from the LFE values `./mk.sh lfedump DIR stream wav ...` writes:
`s.2.dts`'s; and `lfefilterd.inc` (FFmpeg's decodes') by `tools/lfefilter.py -d` from those of
`ES 6.1 16bit.dts`, `dts_es.dts` and `96-24.dts`, in that order; and `ffenctab.inc` (FFmpeg's
encoder's tables, as its init computes them, with the generating machine's libm) by
`tools/fftab.py`, `lfels.inc` (its decoder's LFE interpolation undone) by `tools/lfels.py` (numpy),
and `lfefir.inc` (that interpolation's coefficients as the decoder's floats, and its undoing blind
to a constant added to the WAV's samples) by `tools/lfefir.py` (numpy), all three from
`libavcodec/dcadata.c`.

## License

The tables in `tables.inc` (the QMF and LFE prototypes, the quantizer and scale factor tables, the
ADPCM and HF VQ code books) are FFmpeg's, and those in `ffenctab.inc`, `lfels.inc` and `lfefir.inc`
are computed from FFmpeg's (and `ffenc.inc` follows its encoder's code), so dtsdpack is licensed
under the GNU Lesser General Public License, version 2.1 or later. The framework (`fam.inc`,
`cm*.inc`, `rc.inc`, `Lib3/`, `IDX/`) is ac3pack's.
