# exjpeg

Lossless conversion of BMPs which were decoded from a JPEG back to JPEG.

The tool finds out how the image was decoded, recovers the quantized DCT coefficients, and stores them as a
normal baseline JPEG, plus a small "metainfo" block with everything that is needed to get the original BMP back
bit by bit (decoder model, header, remaining differences).

    exjpeg c [options] input.bmp output.jpg [output.dif]
    exjpeg d [options] output.jpg [output.dif] restored.bmp

Without `output.dif` the metainfo is stored in the JPEG itself, in APP15 markers tagged `EXJPEG`, which other
software ignores.

    -e<0..3>  search effort (default 1)
    -f        convert even if the image does not look like a decoded JPEG
    -t<n>     number of threads
    -v        show details: of the analysis (c), of the image (d)

`c` always decodes its own result and compares it with the input before it writes anything. `d` checks a CRC32 of
the restored BMP. Both print the sizes, the decoder model and the number of differing samples; `d -v` adds the
BMP and JPEG properties, coefficient statistics, quantization tables and the size of the differences.
The quality is the one of the IJG standard tables (`cjpeg -quality`), for luma (Y) and chroma (Cb, Cr). `~98` means a
custom table, and 98 is the standard quality with the most similar steps. `any`: no coefficient depends on the table.
Exit codes: 0 = ok, 1 = error, 2 = the input doesn't look like a decoded JPEG, nothing written.

Build with `make` (g++ or clang, C++17). The default is AVX2 code; `make CXXFLAGS=-O2` works everywhere, and the
files are compatible.

## What is detected

| | |
|---|---|
| colorspace | gray, RGB, YCbCr with the rounding of IJG/libjpeg-turbo, IJG 9, stb_image, thorfdbg/libjpeg, ffmpeg (swscale: x86 SIMD, C and full chroma versions) |
| DCT | islow, ifast (jdct 6b/turbo and IJG 9), float (C, SSE, 6b, IJG 9), stb_image, thorfdbg/libjpeg, ffmpeg |
| chroma | 1x1 ... 4x4 subsampling; replicated, "fancy" (IJG), stb_image, IJG 9 DCT scaling, thorfdbg/libjpeg, ffmpeg (swscale bicubic) |
| quantization | IJG standard tables with their quality, or any other table, separately for luma and chroma |
| position | images cropped after decoding: offset of the 8x8 grid and of the chroma grid |

Uncompressed BMPs with 8 (gray), 24 and 32 bits are supported. Padding, alpha, top-down order and extra data around of the
pixels are all preserved.

## How it works

1. **Colour.** Wrong YCbCr variants can't produce many of the RGB values in the image. Where nothing was clipped,
   the conversion can be inverted exactly.
2. **Grid, tables.** DCT coefficients of a decoded JPEG sit on multiples of the quantization steps.
   Likelihood of that gives the grid position and the steps, which are then matched to the standard tables.
3. **Candidates.** Detection only ranks the possible parameter sets. Several of them are then really solved on a
   small lively part of the image, and the one with the smallest JPEG + difference wins.
4. **Coefficients.** Every decoded sample bounds the output of the IDCT to an interval. Rounding the forward DCT
   is enough for larger steps. For small ones an integer search looks for the coefficients that
   reproduce the block exactly. Clipped and missing samples only give one-sided or no bounds.
5. **Residual.** Samples that still differ are coded with an adaptive arithmetic coder.

Blocks at small quantization steps (quality 97 and above) and with clipped pixels may have no solution that the
search finds in time, and these make up nearly all of the remaining difference.

## Results

The real photo this was made for, `A10.jpg` (1152x864, 4:4:4, custom tables with most steps = 1), decoded by
libjpeg-turbo; 4 threads, restoring takes 0.1 s:

| | bytes | metainfo | wrong samples | time |
|---|--:|--:|--:|--:|
| BMP | 2,986,038 | | | |
| original JPEG | 842,468 | | | |
| `-e0` | 835,742 | 8,227 | 0.37% | 5.2 s |
| `-e1` | 833,069 | 5,462 | 0.23% | 6.5 s |
| `-e2` | 832,050 | 4,529 | 0.19% | 11.4 s |

Decoded by ffmpeg instead, `-e1` gives 831,637 bytes with the metainfo inside of the JPEG.

Synthetic test set: 6 images, different subsampling and quality, 4 decoders in 7 modes, sizes in bytes including the metainfo.
Every file was restored exactly.

| quality | files | BMP | original JPEG | exjpeg | metainfo | no difference at all | wrong samples |
|---|--:|--:|--:|--:|--:|--:|--:|
| 40-95 | 322 | 88,829,132 | 7,395,374 | 7,200,045 | 6,805 | 264 | 0.003% |
| 97 | 84 | 25,959,948 | 5,738,012 | 5,502,990 | 26,158 | 9 | 0.119% |
| 100 | 98 | 26,946,416 | 10,417,918 | 10,180,690 | 432,814 | 12 | 2.230% |
| **all** | 504 | 141,735,496 | 23,551,304 | 22,883,725 | 465,777 | 285 | 0.448% |

The same images decoded by ffmpeg, plus versions with even width and odd height, with PNG in between and with
`full_chroma_int`; also all restored exactly:

| quality | files | BMP | original JPEG | exjpeg | metainfo | no difference at all | wrong samples |
|---|--:|--:|--:|--:|--:|--:|--:|
| 40-95 | 89 | 26,913,782 | 2,182,204 | 2,131,275 | 1,986 | 66 | 0.005% |
| 97 | 21 | 6,696,042 | 1,429,514 | 1,364,680 | 2,238 | 4 | 0.036% |
| 100 | 14 | 3,849,488 | 1,488,274 | 1,397,756 | 11,542 | 2 | 0.325% |
| **all** | 124 | 37,459,312 | 5,099,992 | 4,893,711 | 15,766 | 72 | 0.044% |

The gain over the original JPEGs is only from optimized Huffman tables, which exjpeg always uses and these files
don't have. With optimized tables A10.jpg has 824,441 bytes, so `-e1` is about 1% above the ideal result.
Files at quality 100 are also the slow ones: more than a minute of CPU time for a 120 kilopixel image in the worst case
(ifast), against 1-2 seconds at common qualities.

## Limits

- The input has to be the direct output of a decoder. Painting over some part is fine and only costs the
  blocks concerned. After scaling, rotation or colour changes there is mostly nothing left to find.
- Decoders which don't work like one of the models above are still handled losslessly, but the difference is bigger, and
  much bigger with subsampled chroma. Run `test/modelcheck` to see if a decoder is known.
- ffmpeg: only what it does by default on x86 (version 6.1 was used for the tests), and with `full_chroma_int`.
  Not covered are other scaler flags, other CPUs with their own SIMD code, 4x2 subsampling, and 4:4:0 images with
  even width, where swscale throws away half of the chroma resolution. Its bicubic filter depends on the
  size of the whole image, so cropped images with such chroma (see the table below) get a bigger difference.
- Chroma upsampled by interpolation at quality 100 can't always be recovered exactly; these files can get
  larger than the original JPEG, up to 20% in the tests (4:2:0, ifast).
- The same goes for thorfdbg-decoded images with subsampled chroma if they were cropped at an odd multiple of 8.
- Progressive or arithmetic coding, restart markers, application markers and the like leave no trace in the
  pixels. The result has the same image data, but it's not the original file.

## Tests

`test/roundtrip.sh file.bmp...` runs both modes on any BMPs. `test/modelcheck x.jpg x.ppm` (`make test/modelcheck`)
tells which decoder model reproduces the output of some decoder exactly.

ffmpeg converts the same JPEG in different ways depending on its size and the output format, so all of these need a test:

| 4:2:0 and 4:2:2 | `-pix_fmt bgr24` (BMP) | `-pix_fmt rgb24` (PNG etc) |
|---|---|---|
| even height | `ycc-sws-simd`, replicated chroma | same |
| odd height, even width | `ycc-sws-half`, bicubic vertically; C code for the last two lines | `ycc-sws-c`, bicubic vertically |
| odd height, odd width | `ycc-sws-bicubic` | same |

## Credits

The models reproduce the arithmetic of other decoders bit by bit, so that they can be predicted:
libjpeg (this software is based in part on the work of the Independent JPEG Group), libjpeg-turbo,
stb_image (public domain), [thorfdbg/libjpeg](https://github.com/thorfdbg/libjpeg) (GPL) and
[ffmpeg](https://ffmpeg.org) (LGPL/GPL). The behaviour of the last two was reimplemented, no code was taken from them.
