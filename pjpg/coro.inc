// pjpg's compressor (PjCoro<0, LV>) and decompressor (PjCoro<1, LV>) as
// coroutines of Lib3, in ttf-2's buffer protocol (rcio.inc): the input comes
// in the buffers addinp() gives, a 0-length one with f_quit set at its end,
// and yield 1 asks for the next; the output goes into the buffer addout()
// gave, yield 2 handing it over full; yield 0 at the end, yield 3 after an
// error (its note says it).
//
// The archive (PLAN.md section 6): "PJPG", the version, the level, then one
// run of the range coder: parts, each ctl(kCtlPart, kind) and its contents,
// then kPartEnd and the CRC-32 of the input.
//
//   raw part    ctl(kCtlRawLen, n - 1), n bytes (bin)
//   JPEG part   ctl(kCtlBlobLen, n), the header blob: the image from SOI
//               through EOI without its scans' entropy-coded bytes (bin);
//               the coefficients (jmodel.inc); its nested images; then,
//               scan by scan as the writer regenerates them, the side
//               information (sd) and the bytes after each scan's last
//               flush (ctl, bin)
//   nested      images inside APPn segments (thumbnails), which the blob
//               does not code: where it has FF D8 inside an APPn payload,
//               ctl(kCtlNest) is 0, or the image's length less 2 (a hole),
//               or (version 47) the rest of the segment plus 1: a hole to
//               the segment's end, whose image that end cuts short, or
//               (version 62) the rest plus 2: a hole to its end whose image
//               goes on in the APPn segments after, a JUMBF box's or a
//               FlashPix stream's, each holding ctl(kCtlNestK) bytes of its
//               header first, then
//               ctl(kCtlNestC) of the image (to the rest plus 1: to the
//               segment's end, going on); after the coefficients, each
//               hole's image as a JPEG part's contents (a cut one's as a cut
//               JPEG's), with holes of its own (version 90, kNestDepth deep:
//               neither base64 nor to the rest plus 2) and their images after
//               its coefficients (PLAN.md 14, M8)
//   cut JPEG    an image the input's end cuts short inside a scan, or
//               after a scan before the marker that follows it: a JPEG
//               part whose blob ends with that scan's SOS segment; after
//               the blob, ctl(kCtlTailLen) the MCUs that scan holds whole,
//               which the writer regenerates (without the last byte's
//               bits of the next MCU); that scan's tail the bytes from
//               there to the end (version 3; a JPEG-LS image's, its
//               whole lines, version 12)
//   lossless    a lossless image (SOF3, Huffman) is a JPEG part whose
//               samples take the coefficients' place (JModel::code_ll():
//               per group of components of one size, ctl(kCtlLlPer),
//               ctl(kCtlLlRow) (version 5), ctl(kCtlLlZero), ctl(kCtlLlBits),
//               then the samples); the writer recomputes each scan's
//               differences from them (version 4)
//   tables      an image that uses a quantization table it does not
//               define: after the blob (and the cut's MCUs), per such
//               table, ctl(kCtlQt): 0 none (all 1), 1 the one given last
//               for its slot, 2 a new one: ctl(kCtlDqt) a standard one as
//               the blob's, or 0 and its 64 values, ctl(kCtlQtVal) each
//               (version 6)
//   continues   before an image's coefficients (not a lossless one's):
//               where a part kept has its form, ctl(kCtlStA) the distance
//               back of the part whose bottom row is the row above its
//               first (0 none); where the part before it has its form and
//               height, ctl(kCtlStL) 1 if it is to the left (a TIFF's strips
//               and tiles, JModel::stitch_open(); version 7)
//   frames      an image kept for the next (whose frame, its SOF, the
//               next image within 1 MB has: Motion JPEG) is a part of kind
//               kPartJpegKept; before the coefficients of an image of the
//               kept one's form, after the above, ctl(kCtlTmp) 1 if the kept
//               one's blocks are its context, then the motion, its pixels'
//               offset in the kept one in quarter luma pixels: ctl(kCtlMvX),
//               ctl(kCtlMvY) 2v, or -2v - 1 if negative (JModel::tmp_open();
//               version 8)
//   resized     an image (not cut, not lossless) kept for a DCT one after
//               it of its precision, components (or either gray) and
//               shape, smaller or larger (or one nested in it: a camera's
//               preview after its photograph or before it, its thumbnail)
//               is a part of kind kPartJpegKeptS; before the coefficients
//               of a part of as many components (or either gray: the luma
//               alone), after ctl(kCtlStA) and ctl(kCtlStL), ctl(kCtlTmp) 1
//               if the kept pixels, resampled to its size, are its context,
//               then ctl(kCtlKern) the kernel (0 box, 1 triangle, 2 cubic, 3
//               Lanczos-3: JModel::scaled_open()); then, in the part kept,
//               ctl(kCtlKeepS) ks: its pixels are kept reduced 2^ks times
//               (version 9)
//   JPEG-LS     a JPEG-LS image (T.87: SOF55, LSE; lossless, interleave
//               mode 0, 1 or 2) is a lossless image's part: its samples
//               coded as a lossless JPEG image's, the writer coding them
//               again by T.87 (jls.inc), the padding bits of each scan's
//               last byte side information, the bytes after them its tail
//               (version 10)
//
// The parser objects (pjpg, from jpegdet) are inner coroutines that the codec
// feeds and calls: jp parses a candidate image in the compressor and keeps
// its coefficients; jq walks a header blob (f_entropy 2), stopping after
// each scan header, where the codec runs the scan writer as a plain call
// (PLAN.md section 4).

static const u8 kMagic[4] = {'P', 'J', 'P', 'G'};
// Version 2 (PLAN.md 14, M8): coefficients coded shifted (JInfo's sh) and
// nested images; 3: cut images; 4: lossless images; 5: a lossless image's
// rows (kCtlLlRow), and images whose scans take the standard Huffman tables
// without a DHT (Motion JPEG); 6: the quantization tables an image uses
// without defining them (kCtlQt: TIFF's strips, whose tables a tables-only
// stream holds); 7: parts that continue earlier ones (kCtlStA, kCtlStL:
// strips and tiles of one image); 8: images with the frame before as
// context (kPartJpegKept, kCtlTmp, kCtlMvX, kCtlMvY: Motion JPEG); 9:
// images with one of another size before as context, resized
// (kPartJpegKeptS, kCtlKeepS, kCtlKern: a camera's preview and its
// photograph, the thumbnail within it); 10: JPEG-LS images (their samples
// as a lossless image's); 11: lossless images with the frame before as
// context (kPartJpegKept of a lossless image, kCtlTmp before its samples:
// a DICOM file's frames); 12: JPEG-LS images cut short (kPartJpegCut,
// their whole lines); 13: JPEG images inside base64 or hex text
// (kPartText); 14: segmented archives (kLevelSegs, pj_segments()); 15: the
// value families' other context sets, komla-jpeg -3's, taken where they
// coded the first rows of the archive's first large plane of an index in
// fewer bits (JInfo::vtry); 16: that trial only in a plane quantized
// finely (JInfo::vfine); 17: in a sequence of frames, both sets learning
// the first frames of each index and each family taking the one that
// coded the last in fewer bits (JInfo::vseq); 18: near-lossless JPEG-LS
// images (JInfo::lsnear); 19: images stored on their side, by their EXIF
// orientation, coded transposed (kCtlTr, PjCoro::code_dct()); 20: images
// whose frame declares 0 lines, a DNL segment after the first scan giving
// them (dnl_walk()), and cut images on their side coded transposed; 21:
// cut arithmetic-coded images (jwrite.inc's enc_scan_ar()); 22: gaps,
// damaged stretches of a scan's data kept as they are, the rest of the
// image recoded (PjCoro::gap_search(), code_gaps()); 23: gaps in Huffman-
// coded scans without restart markers that end where the data is whole
// again (entropy.inc's rs_find()); 24: such gaps in progressive AC
// refinement scans too (rs_find_ref()); 25: such a gap in a scan with DC
// values gives the DC predictions it resumes with (kCtlGapDc, entropy.inc's
// rs_rebase()); 26: a scan header that is libjpeg's (its scan script's)
// one decision (kCtlSos, code_blob()); 27: fill bytes (FF) before a
// restart marker in a scan's data (kCtlRstFill, kCtlRstN, Host::rst()),
// IJG quantization tables of 16-bit values named (jstd_qnamed()), and an
// optimal Huffman table that ends its DHT segment named without its number
// of symbols (code_blob()); 28: an ICC profile's curves and lookup tables
// (APP2; a v4 profile's lutAtoB and lutBtoA elements too: icc_sub()),
// their values coded as the differences from their predictions
// (kCtlIcc, PjCoro::icc_role()); 29: the model's trained start, the value
// and count families' mixers and the fits starting from weights learnt on
// 63 images (prior.inc, Model::start()) and the value families' first
// rate boosted half as much; 30: an ICC profile that one of iccdict.inc's
// is, or nearly, its bytes coded as that one's or not (kCtlIccKnown,
// kCtlIccExact, kCtlIccDiff, PjCoro::icc_known()), and an APP2 payload's
// opening ICC_PROFILE signature named (kCtlIccSig, code_blob()); 31:
// Apple's Display P3 among the known profiles; 32: for an input that holds
// XMP, the match model starting with metadata's text too (metaprime.inc,
// Model::size_class(), PjCoro::run()); 33: an ICC profile's ID, where it is
// the profile's MD5, computed rather than coded (kCtlIccId, md5.inc,
// PjCoro::icc_idf()); 34: for an input with an ICC profile not one of
// iccdict.inc's, the match model starting with those (Model::size_class(),
// icc_unknown()); 35: a lossless image's samples predicted on the
// differences between components (JModel::code_ll_group()); 36: a lossless
// sample's prediction corrected by the mean of its errors in its context;
// 37: the lossless blend's weights from its predictions' errors at the
// samples around too, tracked faster but in a camera's mosaic; 38: and at
// the components before's samples at the pixel, a mosaic's from its colour's
// row above, the kept frame's predictions' too, the slow fit's forgetting;
// 39: two predictions more in the lossless blend, from fits of the
// predictions before it (a stacking); 40: a JPEG image's blends weigh their
// predictions' errors at the blocks around too (JLocErr); 41: and those
// errors scaled by the block's own so far (j_loc_scale()); 42: the edges'
// and the DC's blends weighing their predictions by the errors' fourth
// powers (j_blend4()); 43: the edges' and the DC's values' centres moved
// toward the blend and the fit, and the fits forgetting by set
// (JModel::fits_dec()); 44: a lossless residual's centre the fast fit of
// the predictions, its scale widened by that fit's distance from the
// blend, and a luma interior value's distance contexts from the fit; 45:
// the value families' and the fits' trained start learnt again on version
// 44's model (prior45.inc: differences from prior.inc's); 46: in a
// camera's mosaic, a lossless residual's centre moved toward the fast fit
// a fraction of the way learnt by class (JModel::ll_cw), its scale widened
// by that fraction of the distance; 47: an image nested in an APPn
// segment whose end cuts it short recoded up to there (ctl(kCtlNest) the
// rest of the segment plus 1); 48: an image of up to 2^24 blocks (2^22
// before: entropy.inc's CAP_MAX_BLOCKS); 49: the image kept taken as
// context where its quantization tables differ (its pixels requantized),
// and its pixels through a tone curve (JModel::tmp_open()); 50: the image
// kept moved tile by tile, each tile's motion coded (JModel::lm_row()); 51:
// a JPEG image's DC predicted by the medians of its boundary pixels' too,
// a chroma DC's fit from the luma's (and the first chroma's) DC
// differences, and chroma contexts from the luma at the chroma's
// resolution unscaled (JModel::code_block()); 52: a Huffman-coded scan
// whose restart markers follow another interval than its DRI's, the rows
// it declares times the scan's MCUs in a row (mozjpeg's progressive files
// with -restart in rows: entropy.inc's rix_check(), kCtlRix); 53: JPEG
// images inside ASCII85 text (PostScript's and PDF's ASCII85Decode:
// PjCoro::tx_scan85(), tx_encode()'s enc 5); 54: JPEG images inside a C
// array's hex bytes ("0xff, 0xd8, ...", as xxd -i writes them:
// PjCoro::tx_scanc(), enc 6); 55: the image kept turned to the next
// one's frame (jpegtran's -rotate, -flip, -transpose, -transverse) or cut
// to it (-crop, -trim), or kept for it where the two differ in their
// frame's marker alone (a progressive image and its baseline copy:
// JModel::kt_apply(), kc_apply(), kCtlKtr, kCtlKcrop); 56: a gray
// image after one of more components (jpegtran's -grayscale, turned or
// cut too) takes that one's luma as a gray image's: JModel::kp_luma();
// 57: an image after one kept as it is that no transform turns or cuts to
// its frame, but of its shape (smaller: a photograph's sizes one after
// another, as a web site's uploads hold them), takes that one's pixels as
// a preview's (JModel::tmp_open()); 58: an image not of the kept one's
// shape (a thumbnail cut to a square or to other sides) takes a rectangle
// of that one's pixels resampled to its size (JModel::ks_open()); 59: or
// a rectangle around them, the kept one its centre (a photograph's square
// thumbnail before its sizes, as a web site's uploads hold them where it
// is smaller than 1024: JModel::ks_valid()); 60: a part of 16 times the
// blocks of the one before starting the fits' sums again
// (JModel::planes_open()); 61: an ICC profile's 16-bit grid predicted
// also by each predictor plus the residual it leaves in the last grid
// before of its shape and kind, or that grid's bytes where it is that
// grid exactly (PjCoro::icc_gref(), kCtlIccCopy); 62: a nested image
// continued in the APP11 segments after its own, a JUMBF box's (JPEG XT's
// and C2PA's: PjCoro::nest_gather(), nest_next(), kCtlNestK, kCtlNestC;
// compressor only, a FlashPix stream's too, Kodak's screen nail in APP2
// segments, which version 62's decompressor reads as it is); 63:
// a nested image as base64 text in an APP1 segment, an XMP packet's (Google
// Camera's GImage:Data, going on in the Extended XMP segments after; an
// xmpGImg thumbnail's): PjCoro::nest_b64(), kCtlNest64, kCtlNest64F.
// 64: a kept part resampled to a part of another size through a tone
// curve (a gain map after its photograph: JModel::scaled_open()).
// 65: a part whose coefficients are those of the kept part it takes as
// context, copied (an image again: JModel::code_planes(), kCtlSame).
// 66: a luma edge value's context (ed's and eh's lact) the two values
// before it on its edge, rather than the block's activity, which other
// contexts have (JModel::code_block()).
// 67: an edge's count's contexts the nonzeros of the interior's row or
// column beside it, of the block to the side on that edge, and a chroma
// edge's of the other component on it (JModel::code_block()).
// 68: an edge's count's and values' contexts the interior's extent along
// the edge, and an interior value's the block's orientation so far, which
// side of the diagonal its magnitudes are on (JModel::code_block()).
// 69: a DC's contexts which side of its prediction the DCs above, to the
// left, above left and above right are (JModel::code_block()).
// 70: the value coders' first two APMs' contexts the block's surprise so
// far, its errors against those expected (JModel::code_block()); the
// families' contexts tuned again and the trained start learnt again whole
// (prior.inc), each mixer's rows by its contexts as the start has them.
// 71: the value coders' mixers' and APMs' updates rounded (jv_train(),
// jv_apm), their rates and the output's weights by the decision's slot
// (zero, sign, exponent, mantissa), and the trained start learnt again.
// 72: a lossless image's samples' contexts JPEG-LS's three gradients'
// classes by its default thresholds, the sign kept (a near-lossless JPEG-LS
// image's its own context's, the sign folded), in the value tables, the
// mixers' and the APMs' contexts (IDX/l3v/ls.idx).
// 73: a JPEG-LS scan's restart intervals (DRI in a JPEG-LS frame): each
// interval's padding logged, the bytes before its RSTm (CharLS's zero byte
// after a last 0xFF) the host's as a scan's tail, and the model's state reset
// at each interval's start as T.87's (jl_restart(), Host::itail()).
// 74: a lossless colour image's component coded on the differences from the
// one before, its samples' contexts also the three gradients' classes of
// those differences (xa, xb, xc), and the contexts tuned again
// (IDX/l3v/ls.idx).
// 75: the JPEG families' contexts and parameters tuned again (IDX/l3v: ac,
// ed, dc; IDX/l3: nz, ne), the mixers' contexts kept; ed's svn and ac's pc
// (a kept block's value) tuned apart, with files that take kept images;
// komla-jpeg's set (ah, eh, dh) and the trained start version 74's.
// 76: a JPEG-LS image whose LSE gives a MAXVAL below 2^P - 1 coded as T.87
// codes it or as CharLS does (RANGE, LIMIT and with RESET 64 the clamp of
// 2^P - 1, else the clamp a mask at MAXVAL), the compressor's choice
// (kCtlLsCs, jls.inc's jl_cs); JPEG-LS scans that name a mapping table
// (their samples its indices) and frames whose size an LSE of id 4 gives
// (past 65535) recoded.
// 77: a part of more than one plane whose chroma planes have 8192 blocks or
// more (JModel::kSplitMin), unless it takes the kept part's blocks as
// context, split: its luma coded by the run's state, its
// chroma by a second one (JModel::cw_, with families, fits and trials of
// its own, its tables each at most half the whole part's), each through a
// coder of its own whose stream the archive holds after the two streams'
// lengths (5 bytes each), the chroma in a thread of its own.
// 78: the value families' (ac, ed, dc) mixers m0, m1 and m2 (and the final
// one, by m0's context) by tm too, whether the plane takes a kept part's
// blocks as context (their first field: twice the rows), the rows of tm 1
// in prior.inc trained apart on files that take kept images (./mk.sh
// kprior; the rest version 74's).
// 79: -r RAW (kLevelRaw): the bytes no model of pjpg's own understands --
// raw parts' (all of an input without images), a text's that are no image,
// the payloads of APPn segments other than an ICC profile's and of COM
// segments, a scan's damaged or extra bytes (gaps, tails) -- not coded but
// written to a second file, RAW, in the input's order, for a stronger
// general compressor to take; the decompressor reads them from it, as
// context too (byte_known(): the match model's and the byte model's
// history). An archive without -r is version 78's, which 79 reads too.
// 80: the byte model's records (Model::byte(), word_add()): a byte whose
// last four places (five, at a distance of 32 or less) lie at one distance
// r, the same r found five times in a row, gives the records' length; then,
// in a line of more than 255 bytes or with a control byte among the last
// 64, the contexts ab, wd, c5 and c6 take the bytes one and two records back
// (tables, raster images, ICC profiles' CLUTs, executables' structures).
// 81: sequential Huffman scans whose blocks end their zeros with ZRLs
// (streaming and hardware encoders): a ZRL each 16 zeros and an EOB for any
// left, or a ZRL each 16 zeros another follows and always an EOB
// (entropy.inc's zr_fits(), jwrite.inc's w_zm); an image's first such scan
// codes whether any of its scans' blocks end so (kCtlZrl), and then each
// such scan how (kCtlZrlM, walk_write()).
// 82: lossless images that continue earlier ones (a TIFF's strips and
// tiles, a DNG's): an image coded as one mosaic of all its components, of
// whole rows, is kept (JModel::LlEdge: its last two rows, their
// predictions' errors and the last's residuals, and while it is the latest
// its rows' last samples'); a later one of its form codes the kept image
// whose rows are above its first (kCtlLlA: the distance, 0 none) and
// whether the latest is to its left (kCtlLlL), and takes them as its
// samples' neighbours (code_ll_group(); the compressor's choices
// ll_stitch_pick()).
// 83: each component's place keeps a histogram of the magnitudes coded
// there (jh_add(): 0 to 255, in a Fenwick tree), started again where the
// component's steps change; a JPEG part codes for each plane whether its
// values take it (kCtlVh, JModel::code_planes()), and those that do give
// the value mixers its share of the values in each decision's range as an
// input (jv_fam::hset(), JV_NH): a JPEG decoded and saved again at a finer
// quantization, whose magnitudes fall on the earlier steps' multiples, 1.2
// to 4.7 % smaller.
// 84: where a plane takes them, its component keeps a histogram of its DC
// values too (-2048 to 2047), and each decision of a DC's residual gives
// the value mixers the share of the values in its range either side of the
// prediction, and the sign the share at the one side against the other
// (jv_fam::hset_dc(), hsign()): JPEGs saved again 0.2 to 2.6 % smaller
// than with version 83.
// 85: a JPEG part codes for each plane whether its values take komla-jpeg
// -3's finer contexts (ah, eh and dh) from its first row, with no trial
// (kCtlVo, JModel::code_planes()); the compressor's, where many of its
// blocks of eight nonzero AC values or more are one before them again
// (vo_share()): screenshots of text, charts, 5 to 14 % smaller.
// 86: a JPEG part codes for each plane whether its blocks take the match
// model (kCtlVm, JModel::code_planes()): each block coded against a block
// before it, found by its neighbours' and then by the symbols coded so
// far, whose values are an input to the value mixers and whose counts a
// flag's (JModel::mt_pre(), mt_sym()); the compressor's, where a thousandth
// or more of its blocks of eight nonzero AC values or more are one before
// them again: screenshots of text 6 to 64 % smaller, mma.jpg 18 %.
// 87: a block of a plane that takes the match model, whose candidate has
// eight nonzero AC values or more, codes first a flag whether it is the
// candidate's whole, where that flag of its context has been 1 often
// enough (JModel::mt_bflag()); where it is, nothing more of it is coded:
// screenshots of text 0.6 to 2.1 % smaller, and decoded faster.
// 88: a JPEG part codes for each plane that takes the match model whether
// its blocks take offsets (kCtlVi, kCtlVx, JModel::code_planes()): a block
// with no candidate takes as one the window of the plane's pixels decoded
// so far at an offset the compressor picks, where it codes one
// (JModel::mt_ibc()): screenshots of text, terminals and code 14
// to 23 % smaller, of web pages 9 and 10 %.
// 89: so does a block whose candidate the keys found, in its place, where
// it codes one (whether, by the blocks to the left and above, how the
// candidate was found and its nonzero AC values): screenshots of text and
// terminals 27 to 37 % smaller, of code 17 and 21 %, of web pages 9 and
// 11 %, charts 4 and 8 %.
// 90: an image nested in a nested image (a thumbnail's own thumbnail, as a
// site's resized copy of a photograph keeps its EXIF) is recoded too, to
// kNestDepth (8) deep, though neither one gathered from segments nor one
// in base64 text (PjCoro::nest_in(), code_nested(), dec_nested()).
// 93: an edge coefficient's blend takes an eighth prediction, the second's
// (continuity of the extrapolated values) of the values each pushed 3/4 of
// its step from 0 and extrapolated 3/4 of a pixel (j_edge_pred()).
// 94: the DC coder's contexts from the gradients above and to the left
// take the values of the block's first row or column and of the
// neighbour's pushed from 0, a chroma block's a step, a luma block's a
// quarter; an edge value's r2 context is the eighth prediction's.
// 95: the DC fit takes the terms of those pushes (a whole step) as four
// inputs more, the gradients' and the plain differences' above and to the
// left (chroma's fit 20 inputs, luma's in its four unused).
// 96: a DQT table (and one an image takes from a tables-only stream) may
// be named as mozjpeg's table sets 1 to 8 and jpegli's tables give it
// (jstd_qnamed(): 201 to 2400 after the IJG library's 1 to 200).
// 97: a DHT table may be named as jpegli's optimal table (jstd_jpegli())
// for the symbols of all the scans it serves, those that take it from its
// slot until the slot's next table; the decompressor counts every scan's
// symbols before it writes the first (PjCoro::walk_write()).
// 98: the byte model starts taught five typical headers (PjCoro::hdr_prime(),
// nothing coded), and a header byte's place (hdr_sc()) is its context in
// place of the byte above and the byte 4 back.
// 99: a JPEG image whose bytes go on in the DICOM items after its own (a
// frame split into fragments of L bytes, as dcmcjpeg +fs writes them)
// recoded as a text part of the fragments' bytes (PjCoro::tx_dcm_at(),
// tx_scand(), tx_encode()'s enc 7).
// 100: a JPEG part's planes alike (an RGB or CMYK image's) may be coded as
// their differences from an earlier plane, and any of them first (green),
// before their coefficients (JModel::planes_dif(), kCtlFirst, kCtlDif).
// 101: -b (kLevelBands): a large part coded in two bands, each by a model
// state of its own, beside each other (JModel::band_planes()); an archive
// made without -b is version 100's but for its version byte.
// 102: the kept part held while an image's nested images are coded, and
// given back before each and after them (JModel::kp_hold(), kp_back(),
// kp_unhold()): a photograph's thumbnail no longer leaves the next image
// only its pixels; the kept part's pixels a smaller part of its shape
// takes reduced as far as that allows (JModel::kp_by()).
// 103: of each plane that takes the kept part's blocks, a flag (kCtlKb)
// whether its blocks take a flag each whether it is the kept block, which
// is then copied, none of its symbols coded (JModel::kb_flag(),
// kb_pick()): an edited copy of an image, a still scene's next frame.
// Version 103 reads versions 100 to 102 too (JModel::kb_v103_).
// 104: repeats of 32 KB or more in the input (pj_dedup(): a file stored
// twice in a tar, the same photograph sent again, a frame repeated in
// another segment) taken out before it is cut into segments and put back
// by the decompressor as copies of the bytes before (kLevelDup's frame);
// an input without them gives version 103's archive but for the version
// byte. Version 104 reads versions 100 to 103 too.
// 105: an offset added to a lossless image's samples modulo 2^16 while
// they are coded (kCtlLlOff, JModel::ll_off()): a damaged image's, whose
// samples after the damage are off by a constant and those of its dark
// places wrapped past 0 to 2^16, coded as an image of fewer bits. Version
// 105 reads versions 100 to 104 too (JModel::ll_v105_).
// 106: a lossless image's samples (but a near-lossless JPEG-LS image's)
// take a match model: the samples around each (W, N, NW, NE, WW, NN) and
// its colour hashed to the sample that last had them, a candidate for the
// value coder (JModel::code_ll_group()). Version 106 reads versions 100
// to 105 too (JModel::ll_v106_).
// 107: a lossless image that takes few of its range's values (8-bit data
// scaled to 16 bits, an ultrasound image's palette) coded as its values'
// places in a map of them, coded first (kCtlLlMap, JModel::ll_vmap()).
// Version 107 reads versions 100 to 106 too (JModel::ll_v107_).
// 108: the lossless family's (ls) mixers take a trained start (prior.inc's
// jp_ls, learnt from lossless images alone: ./mk.sh lsprior). Version 108
// reads versions 100 to 107 too, ls from its plain start (Model::lsp_).
// 109: the byte model starts taught typical headers (hdr_prime(), version
// 98) only where the input holds a JPEG's start, as bytes or text (a bit
// after the size class: Model::size_class(), pj_has_jpeg()); else its
// counters' pages private, made at once (2 MB pages). Version 109 reads
// versions 100 to 108 too.
// 110: an image takes an earlier image of the run's (not the kept part) as
// the kept part, parsed again from the output (kPartRef, PjCoro::ref_find()):
// one of its coefficients, else of its picture (its planes' sizes, as
// such; another size, its pixels, reduced where it is 2 to 8 times as
// large). Version 110 reads versions 100 to 109 too.
// 111: of a segmented archive's segment, the earlier image in the segments
// before it too (the compressor finds their images first, PjCoro::
// ref_scan(); the decompressor waits for their output, PjArgs::seg_read).
// Version 111 reads versions 100 to 110 too.
// 112: an image of the kept part's shape, smaller, where the kept part is
// pixels, a rectangle of it if ctl(kCtlKss) (a crop cut off its block lines
// and saved again: JModel::ks_open(true)). Version 112 reads versions 100
// to 111 too.
// 113: an Exif block with no TIFF structure an error no decoder minds, not
// one that ends the parse (parser_reset(): fatal_code, f_exif_soft).
// Version 113 reads versions 100 to 112 too.
// 114: an HTTP chunked body's chunks a text (enc 7, eol 1 or 2: their
// lengths, kCtlChunk, tx_scanh()); an image in a text takes an earlier image
// (of the texts' bytes, ts, if ctl(kCtlRefT), else of the output) and is one
// a later image takes (PjCoro::ref_find()). Version 114 reads versions 100
// to 113 too.
// 115: an SQLite database's payloads that overflow their cells put after
// their cells' bytes, the pages' numbers left out, before the input is
// compressed (kLevelSql's frame, pj_sql_find()). Version 115 reads versions
// 100 to 114 too.
// 116: Ogg pages' headers taken out of packets that hold a JPEG image (a
// Vorbis or Opus stream's cover art) before the input is compressed
// (kLevelOgg's frame, pj_ogg_find()). Version 116 reads versions 100 to 115
// too.
// 117: the trials' choices of the value-context sets after the archive's
// first six bytes, where its level byte has kLevelVc (PjCoro::vc_out()):
// the decompressor runs a trial's other sets only where they code later,
// and takes its choice from there (JModel::code_plane()). Version 117
// reads versions 100 to 116 too (JModel::vc117_).
// 118: a progressive AC scan's end-of-band decisions (kSdEob) by one
// adaptive probability each of 16 contexts, not sd's model
// (Model::eob_bit()). Version 118 reads versions 100 to 117 too
// (Model::sd_v118_).
// 119: bin's counters' slots at least 2^10 per table, not 2^14, for an
// input holding a JPEG (bm_fam::kSlotMinJ). Version 119 reads versions 100
// to 118 too (Model::bs_v119_).
// 120: the lossy fits' inputs of a directional prediction from the
// neighbours' pixels and it by its coherence (j_dir_pred()), and the DC
// fit's of its DC; the fits' trained start for them (prior.inc's
// jp_fits120). Version 120 reads versions 100 to 119 too
// (JModel::dp_v120_).
// 121: the chroma fits' input of the luma's coefficient by the scale of
// the blocks around, and that scale and the first chroma's (of the
// predictions from luma and the first chroma) from the blocks to the left
// and above three times, above-left and above-right once and the plane's
// sums by 2^-8; the chroma DC fit's inputs of the luma's and the first
// chroma's DC differences by them. Version 121 reads versions 100 to 120
// too (JModel::cs_v121_).
// 122: a chroma block's directional prediction by the gradients of the
// luma's pixels inside it as well as the neighbours'. Version 122 reads
// versions 100 to 121 too (JModel::dl_v122_).
// 123: the edges' blends under a constraint across the block's corner (the
// first row's mean less the first column's against the neighbours'), as
// the mean given it and the values known. Version 123 reads versions 100
// to 122 too (JModel::cc_v123_).
// 124: the directional prediction among an edge coefficient's blended
// predictions (luma's twice, the second by its coherence). Version 124
// reads versions 100 to 123 too (JModel::dr_v124_).
// 125: a split part's planes after the first chroma (Cr) coded by a third
// state, in a thread of its own beside the luma's and the first chroma's
// (a third stream; that state's trials' choices a fifth list). Version 125
// reads versions 100 to 124 too (JModel::cr_v125_).
// 126: a raw part of 65536 bytes that look random (no value more frequent
// than random bytes' give, pairs of bytes as many) as it is, each byte
// one of 256 equally likely: kPartFlat (PjCoro::raw_part()). Version 126
// reads versions 100 to 125 too.
// 127: a cut image, or one with gaps, takes an earlier image as version
// 110's (a kPartRef part before its kPartJpegCut or kPartGaps one), but
// is none an image after it takes (PjCoro::ref_find(); compressing, its
// thumbnail of the blocks some scan reached, compared over the cells they
// cover, looked for though the image kept is near, and one whose first
// row of luma blocks is its own first). Version 127 reads versions 100 to
// 126 too.
// 128: a part that takes the kept part's blocks as context moved (a
// motion vector, or tile by tile) split as version 77's (its chroma by
// states of their own, in threads), as one that takes none is
// (JModel::code_planes()). Version 128 reads versions 100 to 127 too
// (JModel::mo_v128_).
// 129: the 7x7 count's contexts of how many the interior fits expect
// nonzero from the first 12 fits alone (in zigzag order), the others' sums
// made where their values are coded: 4 % less time decoding. Version 129
// reads versions 100 to 128 too (JModel::np_v129_).
// 130: an edge's places coded one by one, each value with its zero
// decision, rather than the edge's count first (where no candidate block
// gives the count), and ed's trained start learnt for it (jp_ed130,
// ja_ed130): nine large photographs 0.56 % smaller (each from 0.06 %
// larger to 0.96 % smaller). Version 130 reads versions 100 to 129 too
// (Model::eb_v130_).
// 131: an edge's count first again, as before version 130 (the archive
// version 129's but its version byte): version 130's places one by one took
// 6 to 12 % more time decompressing large photographs (-t 1) for 0.2 to
// 1.0 % smaller archives, and decompression's speed comes first. Version 131
// reads version 130 too, and 100 to 129.
// 132: a state's edge fits solved at every fourth batch of 16 samples once
// it has coded 2^13 blocks (each batch's products still merged at once):
// a large photograph's edge fits remember four times as many samples, and
// most of the solves' time is saved. Version 132 reads versions 100 to 131
// too (JModel::fs_v132_).
// 133: from there the edge fits solved at every eighth batch and the
// interior fits at every second, each forgetting twice as much at a solve
// (as many samples remembered as before): about 1.3 % fewer instructions
// decompressing a large photograph for 0.005 % more bytes. Version 133
// reads versions 100 to 132 too (JModel::fs_v133_).
// 134: the 7x7 count's tree starts with a question whether the count is
// 2^k or more, k by the block's class and expected count, chosen as the
// counts go (JModel::etree(), eupd()), and nz's trained start learnt for it
// (jp_nz; older archives jp_nz133): a low-quality photograph's counts take
// about half the decisions, decompressing 2 to 7 % faster for 0.025 % more
// bytes. Version 134 reads versions 100 to 133 too (Model::ct_v134_).
// 135: of each plane, a flag (kCtlEp) whether its edges are coded place by
// place as version 130 coded them, rather than the edge's count first; the
// compressor's for a luma plane of 8,192 blocks or more whose edges' zeros
// after their last nonzero value are few, 2.5 an edge or fewer (scanned
// pages, densely textured photographs: there the places take no more time
// than the count; JModel::ep_pick()): a tar of a CD's 11 scanned images
// (booklet, tray card, disc) 0.23 % smaller (version 130's coding of every
// plane 0.30 %),
// most photographs the same as version 134 but the flags' bits. Version
// 135 reads versions 100 to 134 too (JModel::ep_v135_).
// 136: with -b (the level's 0x20), a part that would be coded in two bands
// and is split (its chroma by a state of its own) bands its luma alone:
// its rows from the band's by a fourth state in a thread of its own, its
// chroma not banded, waiting on either band's luma rows (JModel::
// split_planes(), luma_wait()); the band's first row k/64 of the luma's
// rows of MCUs down, k a byte before the streams' lengths, the
// compressor's (4 to 60, or 0: none, where the chroma takes as long as the
// luma; JModel::lb_pick()): a 3840x2160 4:4:4 photograph decompresses in
// 6.05 s instead of version 135's 6.92 with -b (8.75 without), its archive
// 0.028 % larger than without -b instead of 0.10 %. Version 136 reads
// versions 100 to 135 too, their -b parts as before (JModel::lb_v136_).
// 137: with -b, a split part's luma in up to four bands, each by a state of
// its own (the third and fourth bands' states new: their trials' choices
// the sixth and seventh lists), and a gray part's too (version 136 coded
// both its halves, every plane in two bands); before the streams' lengths
// the number of cuts (0 to 3) and each cut's k (4 to 60, each 4 or more
// after the one before; JModel::lb_pick(), which counts on four CPUs).
// The bands take the run's threads (-t) first; a colour part's chroma
// threads run beside them where they took one (-t 3 on three CPUs: a
// 4096x3072 4:2:0 photograph in 1.19 s, the chroma's threads taking their
// places first 1.74), and where fewer threads than bands are free, the
// bands are coded in groups (JModel::lb_groups()): a 3840x2160 4:4:4
// photograph decompresses in 4.80 s on four CPUs instead of version 136's
// 5.78 with -b, its archive 0.064 % larger than without -b instead of
// 0.028 %; a 4:2:0 one's (3840x2560) in 1.78 s instead of 3.04, 0.19 %
// larger instead of 0.08 %.
// Version 137 reads versions 100 to 136 too (JModel::lb_v137_).
// 138: with -b, a colour part split into its luma's and chroma's states
// from 2048 chroma blocks (8192 without -b), and a split or gray part's
// luma banded from 2^15 blocks (2^17 before; JModel::split_min(),
// band_rows()): a 2.5 MP 4:2:0 photograph decompresses in 0.57 s on four
// CPUs instead of 1.21 without -b, 47 photographs of 1.5 to 4 MP 0.44 %
// larger than without -b. Version 138 reads versions 100 to 137 too
// (JModel::lb_v138_).
// 139: with -b, a luma that takes the match model banded too, each band's
// blocks its own match model's (band_rows(); the compressor's cuts none
// where more than kVmBand thousandths of its blocks are seen before,
// lb_pick()): a 3840x2160 photograph of sea and clouds decompresses in
// 3.8 s on four CPUs instead of 6.0, 0.12 % larger. Version 139 reads
// versions 100 to 138 too (JModel::lb_v139_).
// 140: a plane that takes the match model with few of its blocks seen
// before (fewer than kVmDeep = 64 thousandths: a photograph's) shallow,
// its prefixes looked for and put up to kMtDeep = 16 symbols alone (the
// match flag 2, JModel::code_planes()): the photograph of sea and clouds
// decompresses on four CPUs in 4.88 s instead of 5.45, 0.020 % larger.
// Version 140 reads versions 100 to 139 too (JModel::mt_v140_).
// 141: a luma block's DC predictions held inside the range its AC leaves
// the pixels (with a margin of 1 + q0 pixels for the AC's quantization):
// 0.012 % smaller over 82 photographs. Version 141 reads versions 100 to
// 140 too (JModel::dc_v141_).
// 142: prefix counters (JModel::px_open()): of a plane that takes the
// match model and is not shallow, each AC and edge value's decisions take
// an input of counters picked by the block's symbols so far: mma.jpg 3.8 %
// smaller, web pages 0.27 % to 0.38 %, photographs unchanged. Version 142
// reads versions 100 to 141 too (JModel::px_v142_).
// 143: the prefix counters of a luma of 2^15 blocks or more in 2^19 lines:
// mma.jpg 0.21 % smaller, as fast, 16 MB more. Version 143 reads versions
// 100 to 142 too (JModel::px_v143_).
// 144: an edge's count takes the prefix counters of an edge value's line
// (JModel::px_take(), tc_fam's pxl), the values' input from them doubled
// (jv_fam's pxs): mma.jpg 0.74 % smaller, as fast; web pages 0.2 %. Version
// 144 reads versions 100 to 143 too (JModel::px_v144_).
// From version 70 the decompressor reads its own version alone: an older
// archive needs the pjpg that wrote it (version 69's reads 1 to 69, 70's
// version 70; 79's 78 and 79, 80's 80, 81's 81, 82's 82, 83's 83, 84's
// 84, 85's 85, 86's 86, 87's 87, 88's 88, 89's 89, 90's 90, 91's 91, 92's
// 92, 93's 93, 94's 94, 95's 95, 96's 96, 97's 97, 98's 98, 99's 99, 100's
// 100, 101's versions 100 and 101, 102's 100 to 102, 103's 100 to 103,
// 104's 100 to 104, 105's 100 to 105, 106's 100 to 106, 107's 100 to
// 107, 108's 100 to 108, 109's 100 to 109, 110's 100 to 110, 111's 100 to
// 111, 112's 100 to 112, 113's 100 to 113, 114's 100 to 114, 115's 100 to
// 115, 116's 100 to 116, 117's 100 to 117, 118's 100 to 118, 119's 100 to
// 119).
const u8 kVersion = 149, kVersionMin = 100;

// (version 98) the byte model's start (PjCoro::hdr_prime()): five typical
// headers' bytes, each coded (v < 256) or known (v | 256: what a name
// gives, a table's or a scan header's) -- an Adobe (Photoshop) image's,
// a small JFIF one of 4:2:0, a grey one, a progressive one (libjpeg's
// script, a DHT before each scan but the DC refinement) and a JFIF one of
// 4:2:0 as libjpeg writes it; each with quality 75's tables and K.3's.
// (Not a comment, gd's "CREATOR: gd-jpeg ...": 406 bytes over the 615
// small files, 1.7 MB more memory, its text's contexts)
struct HpBuf {
  u16 v[4608];
  u32 n = 0;
  NOINLINE void c(const u8* p, size_t m) {
    for (size_t i = 0; i < m; i++) v[n++] = p[i];
  }
  NOINLINE void k(const u8* p, size_t m) {
    for (size_t i = 0; i < m; i++) v[n++] = (u16)(256 | p[i]);
  }
  void jfif() {
    static const u8 h[] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    c(h, sizeof h);
  }
  NOINLINE void dqt(u32 nc) {  // (an image of nc components': one for grey, two else)
    for (int t = 0; t < (nc > 1 ? 2 : 1); t++) {
      u8 q[64];
      const u8 h[5] = {0xFF, 0xDB, 0, 0x43, (u8)t};
      jstd_qtab(t, 75, q);
      c(h, 5), k(q, 64);
    }
  }
  NOINLINE void dht(int cl, int t) {  // (cl 0 DC, 1 AC; t the table)
    const jstd_huff& j = jstd_huffs[cl][t];
    const u8 h[5] = {0xFF, 0xC4, (u8)((j.n + 3) >> 8), (u8)(j.n + 3), (u8)(cl << 4 | t)};
    c(h, 5), k(j.p, (size_t)j.n);
  }
  void dht4() {
    for (int t = 0; t < 2; t++) dht(0, t), dht(1, t);
  }
  NOINLINE void sof(u32 m, u32 hgt, u32 wid, u32 nc, u32 s0) {
    const u8 h[10] = {0xFF, (u8)m, 0, (u8)(8 + 3 * nc), 8, (u8)(hgt >> 8), (u8)hgt, (u8)(wid >> 8), (u8)wid, (u8)nc};
    c(h, 10);
    for (u32 i = 0; i < nc; i++) {
      const u8 f[3] = {(u8)(i + 1), (u8)(i ? 0x11 : s0), (u8)(i ? 1 : 0)};
      c(f, 3);
    }
  }
  NOINLINE void sos(u32 c0, u32 nc, u32 ss, u32 se, u32 ahl) {  // (components c0 to c0 + nc - 1)
    const u8 h[5] = {0xFF, 0xDA, 0, (u8)(6 + 2 * nc), (u8)nc};
    c(h, 2), k(h + 2, 3);
    for (u32 i = c0; i < c0 + nc; i++) {
      const u8 f[2] = {(u8)(i + 1), (u8)(i ? 0x11 : 0)};
      k(f, 2);
    }
    const u8 t[3] = {(u8)ss, (u8)se, (u8)ahl};
    k(t, 3);
  }
  void eoi() {
    static const u8 h[2] = {0xFF, 0xD9};
    c(h, 2);
  }
};
static void hp_build(HpBuf& b) {
  static const u8 kAdobe[] = {0xFF, 0xD8, 0xFF, 0xEE, 0, 0x0E, 'A', 'd', 'o', 'b', 'e', 0, 0x64, 0x80, 0, 0, 0, 1};
  static const u8 kScans[10][5] = {{0, 3, 0, 0, 0x01}, {0, 1, 1, 5, 0x02}, {2, 1, 1, 63, 0x01}, {1, 1, 1, 63, 0x01}, {0, 1, 6, 63, 0x02},
                                   {0, 1, 1, 63, 0x21}, {0, 3, 0, 0, 0x10}, {2, 1, 1, 63, 0x11}, {1, 1, 1, 63, 0x11}, {0, 1, 1, 63, 0x10}};
  b.c(kAdobe, sizeof kAdobe), b.dqt(3), b.sof(0xC0, 400, 600, 3, 0x11), b.dht4(), b.sos(0, 3, 0, 63, 0), b.eoi();
  b.jfif(), b.dqt(3), b.sof(0xC0, 150, 200, 3, 0x22), b.dht4(), b.sos(0, 3, 0, 63, 0), b.eoi();
  b.jfif(), b.dqt(1), b.sof(0xC0, 200, 300, 1, 0x11), b.dht(0, 0), b.dht(1, 0), b.sos(0, 1, 0, 63, 0), b.eoi();
  b.jfif(), b.dqt(3), b.sof(0xC2, 300, 400, 3, 0x22), b.dht(0, 0), b.dht(0, 1);
  for (const auto& s : kScans) {
    if (s[2]) b.dht(1, s[0] ? 1 : 0);
    b.sos(s[0], s[1], s[2], s[3], s[4]);
  }
  b.eoi();
  b.jfif(), b.dqt(3), b.sof(0xC0, 480, 640, 3, 0x22), b.dht4(), b.sos(0, 3, 0, 63, 0), b.eoi();
}
const u32 kRstFillMax = 4096;  // (version 27) fill bytes before a restart marker, at most
const u32 kIccTags = 1024;         // (version 28) the tags of an ICC profile whose elements are read, at most
const u32 kIccRing = 1 << 16;      // (version 28) the most values of an ICC grid whose predictors' errors are kept (a ring)
const u32 kIccGrids = 32;          // (version 61) the 16-bit grids of an ICC profile kept for the next of their shape, at most
const u8 kLevelStored = 0;  // the level byte of a stored archive (kStoredExtra)
// (version 26) libjpeg's jpeg_simple_progression() scripts: for 3 components
// (YCbCr), each scan's first component, the one after its last, Ss, Se and
// Ah Al; for any other number, its passes over the components' AC bands
// (Ss, Se, Ah Al), between and after the DC scans
const u8 kSosY[10][5] = {{0, 3, 0, 0, 0x01},   {0, 1, 1, 5, 0x02},   {2, 3, 1, 63, 0x01}, {1, 2, 1, 63, 0x01},
                         {0, 1, 6, 63, 0x02},  {0, 1, 1, 63, 0x21},  {0, 3, 0, 0, 0x10},  {2, 3, 1, 63, 0x10},
                         {1, 2, 1, 63, 0x10},  {0, 1, 1, 63, 0x10}};
const u8 kSosG[4][3] = {{1, 5, 0x02}, {6, 63, 0x02}, {1, 63, 0x21}, {1, 63, 0x10}};
// (version 97) jpegli's default scripts (its SetDefaultScanScript()), of
// progressive levels 2 and 1: each pass's Ss, Se, Ah Al; the first, DC,
// interleaved when no component is subsampled, the others a scan for each
// component
const u8 kSosJ2[5][3] = {{0, 0, 0x00}, {1, 2, 0x00}, {3, 63, 0x02}, {3, 63, 0x21}, {3, 63, 0x10}};
const u8 kSosJ1[3][3] = {{0, 0, 0x00}, {1, 63, 0x01}, {1, 63, 0x10}};
// The level byte of a segmented archive (version 14): after the six bytes,
// the number of segments (4 bytes, little-endian), each one's input and
// archive lengths (8 bytes each), then their archives, each a whole archive
// of its input, made and read independently (in threads: pjpg.cpp)
const u8 kLevelSegs = 0x80;
// (version 79) -r RAW: this flag in the level byte. Of a whole archive
// (pjpg.cpp): after the six bytes, RAW's length (8 bytes, little-endian),
// its CRC-32 (4), the number of archives m (4: a segmented one's segments,
// else 1) and each one's share of RAW, in order (8 each), then the archive
// as made without -r but for the flag in the level byte of each of its
// runs' archives (LV::id | kLevelRaw), which takes its share of RAW
const u8 kLevelRaw = 0x40;
// (version 101) -b: this flag in the level byte (JModel::band_planes())
const u8 kLevelBands = 0x20;
// (version 117) this flag in the level byte of an archive (a frame's level
// byte is read whole, so kLevelOgg's is not this): the trials' choices of
// the value-context sets follow its first six bytes, before the range
// coder's stream (PjCoro::vc_out(); without the flag the archive has no
// trial): the number of the run's states that have any (1 to 4: the run's,
// its chroma state, the second band's, that one's chroma state), then for
// each in turn the number of its trials (in 7-bit groups, as kLevelDup's
// numbers) and a byte for each, in order: bits 0 to 2 the sets it took
// (vs_), 3 whether its plane index keeps them (vdec_), 4 to 6 whether each
// family's other set codes after it in that state (JModel::code_plane())
const u8 kLevelVc = 0x04;
// (version 104) the level byte of the frame of copies (pjpg.cpp): after the
// six bytes, the number of copies m, the input's length and its CRC-32 (4
// bytes, little-endian), each copy's place in the input after the end of
// the one before, its length and how far before its place its bytes are,
// then the archive of the input less the copies' bytes (pj_dedup()), as
// made without them (the numbers but the CRC in 7-bit groups, the low
// first, the top bit of each byte set where another follows)
const u8 kLevelDup = 0x10;
// (version 115) the level byte of the frame of SQLite databases' chains
// (pjpg.cpp): after the six bytes, the table's length T, the input's length
// and its CRC-32 (4 bytes, little-endian), then the archive of the input
// with the chains' bytes after their cells' (pj_sql_rest()) and the table
// after it: the number of databases, then each one's distance from the end
// of the one before (of the first, from the input's start), its page size
// (as the power of 2 less 9), its bytes reserved on each page, its pages,
// its chains; each chain's place (from the database's start, else from 4
// bytes after the chain's before it), its length less 1, then its pages in
// runs of consecutive numbers: each run's first's difference from the
// number after the run before (the database's first run's, from 2) as 2v
// or -2v-1, then the run's length less 1. Numbers in 7-bit groups, as
// kLevelDup's.
const u8 kLevelSql = 0x08;
// (version 116) the level byte of the frame of Ogg pages' headers taken out
// (pjpg.cpp): after the six bytes, the table's length T, the input's length
// and its CRC-32 (4 bytes, little-endian), then the archive of the input
// less the headers (pj_ogg_rest()) and the table after it: the number of
// runs, then each one's place (of the page before its first header) after
// the end of the one before (its last page's end; the first's from the
// input's start), its headers less 1, and each header: its type less its
// lowest bit times 2, plus 1 where its granule position is not -1 (then the
// position, 8 bytes, little-endian), its lacing values, how many of them
// are 255 at their start, and the others. Numbers in 7-bit groups, as
// kLevelDup's.
const u8 kLevelOgg = 0x04;
const size_t kSegMin = (size_t)1 << 22, kSegN = 16, kSegMax = (size_t)1 << 26;  // (pj_segments())
// (compressor only) the finer cuts' kSegMin: those pjpg.cpp's seg_fine()
// keeps where no two images of one picture are on either side of one
const size_t kSegFine = (size_t)1 << 17;

// whether the frame of the SOF payload s (l bytes, after its length) is
// larger than the parser takes (entropy.inc's cap_geometry(): its blocks,
// a lossless image's samples), so that its image is coded as bytes
inline bool pj_sof_over(const u8* s, size_t l, bool lossless) {
  if (l < 6) return false;
  const u64 y = (u64)s[1] << 8 | s[2], x = (u64)s[3] << 8 | s[4], nf = s[5];
  if (nf < 1 || nf > 4 || l < 6 + 3 * nf) return false;
  u64 hm = 1, vm = 1, tot = 0;
  for (u64 i = 0; i < nf; i++) hm = Max<u64>(hm, s[7 + 3 * i] >> 4), vm = Max<u64>(vm, s[7 + 3 * i] & 15);
  const u64 du = lossless ? 1 : 8, mx = (x + hm * du - 1) / (hm * du), my = (y + vm * du - 1) / (vm * du);
  for (u64 i = 0; i < nf; i++) tot += mx * (s[7 + 3 * i] >> 4) * my * (s[7 + 3 * i] & 15);
  return tot > (u64)(lossless ? pjpg::CAP_MAX_SAMPLES : pjpg::CAP_MAX_BLOCKS);
}

// (compressor only) The input, or what is left of it where a pass before
// took bytes out of it or moved them (its long repeats, Ogg pages' headers,
// SQLite's chains): its n bytes as pieces of memory in order, none empty,
// each left where it is (in the input, or in a table) rather than copied
// into one block
struct PjExt {
  const u8* p;
  size_t at, n;  // (its place here, its length)
};
struct PjSrc {
  size_t n;
  Buf<PjExt> x;
  void Init() { n = 0, x.Init(); }
  void Quit() { x.Quit(); }
  size_t size() const { return n; }
  // its bytes in one piece? (then all at one())
  bool flat() const { return x.size() <= 1; }
  const u8* one() const { return x.size() ? x[0].p : nullptr; }
  // k bytes more, those at q (of the last piece where they follow it there)
  void add(const u8* q, size_t k) {
    if (!k) return;
    if (x.size() && x.back().p + x.back().n == q)
      x.back().n += k;
    else
      x.push_back(PjExt{q, n, k});
    n += k;
  }
  // k bytes more, o's from a on
  void add(const PjSrc& o, size_t a, size_t k) {
    o.each(a, k, [&](const u8* q, size_t l) { add(q, l); });
  }
  // the piece that byte a is in (a < n)
  size_t piece(size_t a) const {
    size_t lo = 0, hi = x.size();
    while (hi - lo > 1) {
      const size_t m = (lo + hi) / 2;
      if (x[m].at <= a) lo = m;
      else hi = m;
    }
    return lo;
  }
  // the bytes from a on (a < n) in one piece, how many in k: k at most
  const u8* run(size_t a, size_t& k) const {
    const PjExt& e = x[piece(a)];
    k = Min(k, e.at + e.n - a);
    return e.p + (a - e.at);
  }
  // f(q, l) for the pieces of the k bytes from a on, in order
  template <class F>
  void each(size_t a, size_t k, F f) const {
    for (size_t i = k ? piece(a) : 0; k; i++) {
      const PjExt& e = x[i];
      const size_t l = Min(k, e.at + e.n - a);
      f(e.p + (a - e.at), l), a += l, k -= l;
    }
  }
  // the k bytes from a on: where they are, if in one piece, else gathered
  // in t (room for them)
  const u8* view(size_t a, size_t k, u8* t) const {
    size_t l = k;
    const u8* const q = k ? run(a, l) : t;
    if (l == k) return q;
    u8* o = t;
    each(a, k, [&](const u8* b, size_t m) { memcpy(o, b, m), o += m; });
    return t;
  }
  const u8* view(size_t a, size_t k, Buf<u8>& t) const {
    size_t l = k;
    const u8* const q = k ? run(a, l) : t.p;
    if (l == k) return q;
    t.clear(), t.reserve(k), t.n = k;
    return view(a, k, t.p);
  }
};
// The scans below (pj_image_end() to pj_dedup()) read p[i], p either a
// pointer or, of a PjSrc of more than one piece, a PjAt: its byte i, the
// piece read last kept. (One that is shared, by threads say, is const, and
// copied to be read)
struct PjAt {
  const PjSrc* s;
  const u8* q;  // (that piece: its bytes, its place, length and index)
  size_t lo, len, k;
  void Init(const PjSrc& o) { s = &o, q = nullptr, lo = len = k = 0; }
  void go(size_t i) {
    const Buf<PjExt>& x = s->x;
    if (!(++k < x.size() && i - x[k].at < x[k].n)) k = s->piece(i);
    q = x[k].p, lo = x[k].at, len = x[k].n;
  }
  u8 operator[](size_t i) {
    if (i - lo >= len) go(i);
    return q[i - lo];
  }
};
// f(p, n), p as the scans take it
template <class F>
inline auto pj_on(const PjSrc& s, F f) {
  if (s.flat()) return f(s.one(), s.n);
  PjAt a;
  a.Init(s);
  return f(a, s.n);
}
// the first place from j on, below n, of a byte b (n if none); whether the
// l bytes at p[c] are those at s, or at p[d]; the l bytes at p[c], where
// they are or gathered in t
inline size_t pj_next(const u8* p, size_t j, size_t n, u8 b) {
  const u8* q = j < n ? (const u8*)memchr(p + j, b, n - j) : nullptr;
  return q ? (size_t)(q - p) : n;
}
inline size_t pj_next(PjAt& p, size_t j, size_t n, u8 b) {
  while (j < n) {
    p[j];
    const size_t e = Min(n, p.lo + p.len);
    if (const u8* q = (const u8*)memchr(p.q + (j - p.lo), b, e - j)) return p.lo + (size_t)(q - p.q);
    j = e;
  }
  return n;
}
inline bool pj_is(const u8* p, size_t c, const void* s, size_t l) { return !memcmp(p + c, s, l); }
inline bool pj_is(PjAt& p, size_t c, const void* s, size_t l) {
  for (size_t i = 0; i < l; i++)
    if (p[c + i] != ((const u8*)s)[i]) return false;
  return true;
}
inline bool pj_same(const u8* p, size_t c, size_t d, size_t l) { return !memcmp(p + c, p + d, l); }
inline bool pj_same(const PjAt& p, size_t c, size_t d, size_t l) {
  while (l) {
    size_t k = l;
    const u8* const a = p.s->run(c, k);
    const u8* const b = p.s->run(d, k);
    if (memcmp(a, b, k)) return false;
    c += k, d += k, l -= k;
  }
  return true;
}
inline const u8* pj_span(const u8* p, size_t c, size_t, u8*) { return p + c; }
inline const u8* pj_span(const PjAt& p, size_t c, size_t l, u8* t) { return p.s->view(c, l, t); }

// where the JPEG image whose SOI is at p[c] ends (after its EOI, or where
// another SOI or the input's end cuts it short), walking its segments by
// their lengths and its scans' data to the next marker (FF and a byte of
// C0 or above, not RST: JPEG-LS's stuffed bytes are below 80); with dn, its
// scans' data's bytes added to *dn (none of a hierarchical image's, a
// lossless arithmetic-coded one's, or one larger than the parser takes:
// coded as bytes)
template <class P>
inline size_t pj_image_end(P p, size_t n, size_t c, size_t* dn = nullptr) {
  size_t j = c + 2, d0 = 0, ds = 0;
  bool data = false, rec = true;
  for (;;) {
    j = pj_next(p, j, n, 0xFF);
    if (j + 1 >= n) {
      if (dn && rec) *dn += ds + (data ? n - d0 : 0);
      return n;
    }
    const u8 m = p[j + 1];
    if (m == 0xFF || (data && (m < 0xC0 || (m >= 0xD0 && m <= 0xD7)))) {
      j++;
      continue;
    }
    if (data && m == 0xD8 && j + 2 < n && p[j + 2] != 0xFF) {  // (an SOI with no FF after it: data)
      j++;
      continue;
    }
    if (data) ds += j - d0;
    data = false;
    if (m == 0xDE || m == 0xCB || (m >= 0xC5 && m <= 0xC7) || (m >= 0xCD && m <= 0xCF)) rec = false;
    if (m == 0xD9 || m == 0xD8) {
      if (dn && rec) *dn += ds;
      return m == 0xD9 ? j + 2 : j;
    }
    if (m < 0xC0 || (m >= 0xD0 && m <= 0xD7)) {  // (RST, TEM, or not a marker)
      j += m < 0xC0 ? 1 : 2;
      continue;
    }
    if (j + 4 > n) {
      if (dn && rec) *dn += ds;
      return n;
    }
    const size_t L = (size_t)p[j + 2] << 8 | p[j + 3];
    if (dn && ((m >= 0xC0 && m <= 0xC3) || m == 0xC9 || m == 0xCA || m == 0xF7) && L >= 2 && j + 2 + L <= n) {
      u8 t[18];  // (pj_sof_over()'s most: four components')
      if (pj_sof_over(pj_span(p, j + 4, Min(L - 2, sizeof t), t), L - 2, m == 0xC3 || m == 0xF7)) rec = false;
    }
    j += 2 + L;
    data = m == 0xDA, d0 = j;
  }
}
// The scans of the image at p[c] (as pj_image_end() walks it): cs where
// its first SOS segment starts, ce where the data of its last scan ends;
// and a2 where the first of its segments at a or after starts (a <= cs).
// False where it has no scan. (pj_dedup(): a repeat may cover an image's
// scans and the segments after a2, its other bytes left as bytes)
template <class P>
inline bool pj_image_core(P p, size_t n, size_t c, size_t a, size_t& a2, size_t& cs, size_t& ce) {
  size_t j = c + 2;
  bool data = false, sos = false;
  a2 = 0;
  for (;;) {
    j = pj_next(p, j, n, 0xFF);
    if (j + 1 >= n) {
      if (data) ce = n;
      return sos;
    }
    const u8 m = p[j + 1];
    if (m == 0xFF || (data && (m < 0xC0 || (m >= 0xD0 && m <= 0xD7)))) {
      j++;
      continue;
    }
    if (data && m == 0xD8 && j + 2 < n && p[j + 2] != 0xFF) {
      j++;
      continue;
    }
    if (data) ce = j;
    data = false;
    if (!sos && !a2 && j >= a) a2 = j;
    if (m == 0xD9 || m == 0xD8) return sos;
    if (m < 0xC0 || (m >= 0xD0 && m <= 0xD7)) {
      j += m < 0xC0 ? 1 : 2;
      continue;
    }
    if (j + 4 > n) return sos;
    const size_t L = (size_t)p[j + 2] << 8 | p[j + 3];
    if (m == 0xDA && !sos) sos = true, cs = j;
    j += 2 + L;
    data = m == 0xDA;
  }
}
// ASCII85 (version 53): a character's digit (0 to 84; 85: 'z', four zero
// bytes), -1 if not one
inline int pj_a85(u32 c) { return c >= '!' && c <= 'u' ? (int)(c - '!') : c == 'z' ? 85 : -1; }
// is p[c] the start of ASCII85 text of FF D8 FF (its first group's "s4I"
// and two digits more)?
template <class P>
inline bool pj_a85_at(P p, size_t n, size_t c) {
  if (c + 5 > n || p[c] != 's' || p[c + 1] != '4' || p[c + 2] != 'I') return false;
  u64 w = 0;
  for (int i = 0; i < 5; i++) {
    const int d = pj_a85(p[c + i]);
    if (d < 0 || d > 84) return false;
    w = w * 85 + (u64)d;
  }
  return w >> 8 == 0xFFD8FF;
}
// a C array's hex bytes (version 54): a hex digit's value, -1 if not one;
// the byte "0x" and two hex digits at p[c] make (-1 if not: more letters or
// digits after them too); the length of a separator at p[c] (a comma, a
// space or not, a line's end and its indent or not; 0 if none); whether
// p[c] starts the bytes FF D8 FF
inline int pj_hexv(u32 c) { return c >= '0' && c <= '9' ? (int)(c - '0') : (c | 32) >= 'a' && (c | 32) <= 'f' ? (int)((c | 32) - 'a') + 10 : -1; }
template <class P>
inline int pj_ctok(P p, size_t n, size_t c) {
  if (c + 4 > n || p[c] != '0' || p[c + 1] != 'x') return -1;
  const int a = pj_hexv(p[c + 2]), b = pj_hexv(p[c + 3]);
  if (a < 0 || b < 0) return -1;
  if (c + 4 < n) {
    const u8 d = p[c + 4];
    if (((d | 32) >= 'a' && (d | 32) <= 'z') || (d >= '0' && d <= '9') || d == '_') return -1;
  }
  return a << 4 | b;
}
template <class P>
inline size_t pj_csep(P p, size_t n, size_t c) {
  if (c >= n || p[c] != ',') return 0;
  size_t e = c + 1;
  if (e < n && p[e] == ' ') e++;
  if (e < n && (p[e] == '\r' || p[e] == '\n')) {
    e += p[e] == '\r' && e + 1 < n && p[e + 1] == '\n' ? 2 : 1;
    while (e < n && (p[e] == ' ' || p[e] == '\t')) e++;
  }
  return e - c;
}
template <class P>
inline bool pj_carr_at(P p, size_t n, size_t c) {
  static const int want[3] = {0xFF, 0xD8, 0xFF};
  for (int i = 0; i < 3; i++) {
    if (pj_ctok(p, n, c) != want[i]) return false;
    c += 4;
    if (i < 2) {
      const size_t l = pj_csep(p, n, c);
      if (!l) return false;
      c += l;
    }
  }
  return true;
}
// a block of base64 (an email's attachment, a string in JSON or XML) that
// may hold JPEG images anywhere in its bytes (a PDF's, an archive's): at
// p[c], after a character that is not base64's (nor '\\', JSON's "\/"),
// kTxRun or more of its alphabet's or its URL's
const size_t kTxRun = 64;
const size_t kTxRawMin = 128, kTxRawBits = 128;  // (a block of base64 without images taken: its bytes, at least; its part's cost)
inline bool pj_b64c(u32 b) { return ((b | 32) >= 'a' && (b | 32) <= 'z') || (b >= '0' && b <= '9') || b == '+' || b == '/' || b == '-' || b == '_'; }  // (either alphabet's)
template <class P>
inline bool pj_b64_at(P p, size_t n, size_t c) {
  if (c + kTxRun > n || (c && (pj_b64c(p[c - 1]) || p[c - 1] == '\\'))) return false;
  for (size_t i = 0; i < kTxRun; i++)
    if (!pj_b64c(p[c + i])) return false;
  return true;
}
// the bits (2^-16) an order-0 code of the bytes p[0, n) takes, of those of
// them that are base64's (b64) or all
inline u64 pj_o0(const u8* p, size_t n, bool b64) {
  u32 c[256] = {};
  u64 m = 0;
  for (size_t i = 0; i < n; i++)
    if (!b64 || pj_b64c(p[i])) c[p[i]]++, m++;
  u64 s = m ? m * pj_lg(m) : 0;
  for (int i = 0; i < 256; i++)
    if (c[i]) s -= c[i] * pj_lg(c[i]);
  return s;
}
// the frame of the image at p[s] (as PjCoro::frame_at() reads it: its SOF's
// marker, precision, size and components' sampling) from bytes p[0, n) in
// f: its length; 0 if none (as frame_at()'s window), or of 0 lines (a DNL
// segment's)
inline int pj_frame_at(const u8* p, size_t n, size_t s, u8* f) {
  bool chain = true;
  for (size_t j = s + 2, e = s + ((size_t)1 << 16); j < e;) {
    if (j + 4 > n) return 0;
    if (p[j] != 0xFF || p[j + 1] == 0xFF) {
      j++, chain = false;
      continue;
    }
    const u8 m = p[j + 1];
    if ((m >= 0xD0 && m <= 0xD7) || m == 0x01) {
      j += 2;
      continue;
    }
    const size_t L = (size_t)p[j + 2] << 8 | p[j + 3];
    if ((m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) || m == 0xF7) {
      if (L < 8 || j + 2 + L > n) return 0;
      const int nf = p[j + 9];
      if (nf < 1 || nf > 4 || L < 8 + 3 * (size_t)nf) return 0;
      int k = 0;
      f[k++] = m;
      for (int t = 4; t < 10; t++) f[k++] = p[j + t];
      for (int c = 0; c < nf; c++) f[k++] = p[j + 10 + 3 * c], f[k++] = p[j + 11 + 3 * c];
      return f[2] || f[3] ? k : 0;
    }
    if (m == 0xDA || m == 0xD9 || L < 2) return 0;
    j += 2 + L;
    if (chain) e = Min(Max(e, j + ((size_t)1 << 16)), s + ((size_t)1 << 26));
  }
  return 0;
}
// base64 (either alphabet) from p[c] decoded into out, its line ends,
// indents, JSON's "\/" and escaped line ends passed over, to the first
// other character, p[lim] or max bytes: where it ends
inline size_t pj_b64_dec(const u8* p, size_t n, size_t c, size_t lim, size_t max, Buf<u8>& out) {
  out.clear();
  u32 acc = 0;
  int nb = 0;
  size_t i = c;
  for (; i < Min(n, lim) && out.size() < max; i++) {
    u32 b = p[i], v;
    if (b == '\\' && i + 1 < n && (p[i + 1] == '/' || p[i + 1] == 'n' || p[i + 1] == 'r'))
      if ((b = p[++i]) != '/') continue;
    if ((b | 32) >= 'a' && (b | 32) <= 'z')
      v = b >= 'a' ? b - 'a' + 26 : b - 'A';
    else if (b >= '0' && b <= '9')
      v = b - '0' + 52;
    else if (b == '+' || b == '-' || b == '/' || b == '_')
      v = b == '+' || b == '-' ? 62 : 63;
    else if (b == '\r' || b == '\n' || b == ' ' || b == '\t')
      continue;
    else
      break;
    acc = acc << 6 | v, nb += 6;
    if (nb >= 8) nb -= 8, out.push_back((u8)(acc >> nb));
    acc &= (1u << nb) - 1;
  }
  return i;
}
// the bytes of hex digits from p[c] (to max), of ASCII85 ('z' four zero
// bytes; a last group of k digits k - 1 bytes), of a C array's "0x" bytes,
// as pj_b64_dec() reads base64 (PjCoro::nf_text()): past line ends,
// spaces and tabs, to another character; returns where it stopped
inline size_t pj_hex_dec(const u8* p, size_t n, size_t c, size_t max, Buf<u8>& out) {
  out.clear();
  int h = -1;
  size_t i = c;
  for (; i < n && out.size() < max; i++) {
    const u8 b = p[i];
    if (b == '\r' || b == '\n' || b == ' ' || b == '\t') continue;
    const int v = pj_hexv(b);
    if (v < 0) break;
    if (h < 0)
      h = v;
    else
      out.push_back((u8)(h << 4 | v)), h = -1;
  }
  return i;
}
inline size_t pj_a85_dec(const u8* p, size_t n, size_t c, size_t max, Buf<u8>& out) {
  out.clear();
  u64 w = 0;
  int k = 0;
  size_t i = c;
  for (; i < n && out.size() < max; i++) {
    const u8 b = p[i];
    if (b == '\r' || b == '\n' || b == ' ' || b == '\t') continue;
    const int d = pj_a85(b);
    if (d < 0 || (d == 85 && k)) break;
    if (d == 85) {
      for (int j = 0; j < 4; j++) out.push_back(0);
      continue;
    }
    w = w * 85 + (u64)d;
    if (++k < 5) continue;
    if (w >> 32) break;
    for (int j = 3; j >= 0; j--) out.push_back((u8)(w >> (8 * j)));
    w = 0, k = 0;
  }
  if (k > 1) {
    for (int j = k; j < 5; j++) w = w * 85 + 84;
    if (!(w >> 32))
      for (int j = 0; j < k - 1; j++) out.push_back((u8)(w >> (24 - 8 * j)));
  }
  return i;
}
inline size_t pj_carr_dec(const u8* p, size_t n, size_t c, size_t max, Buf<u8>& out) {
  out.clear();
  size_t i = c;
  while (out.size() < max) {
    const int v = pj_ctok(p, n, i);
    if (v < 0) break;
    out.push_back((u8)v), i += 4;
    const size_t l = pj_csep(p, n, i);
    if (!l) break;
    i += l;
  }
  return i;
}
// is the start of a JPEG image in base64, hex, ASCII85 or a C array's text
// at p[c] (as PjCoro::tx_find() finds them), or of a block of base64?
template <class P>
inline bool pj_text_at(P p, size_t n, size_t c) {
  auto is = [&](const char* s, size_t l) { return c + l <= n && pj_is(p, c, s, l); };
  return is("/9j/", 4) || is("_9j_", 4) || is("\\/9j\\/", 6) || is("ffd8ff", 6) || is("FFD8FF", 6) || pj_a85_at(p, n, c) || pj_carr_at(p, n, c) || pj_b64_at(p, n, c);
}
// the text at p[c] (pj_text_at()'s) decoded into out, max bytes of it:
// where it ends (0: none starts there)
inline size_t pj_text_dec(const u8* p, size_t n, size_t c, size_t max, Buf<u8>& out) {
  auto is = [&](const char* s, size_t l) { return c + l <= n && !memcmp(p + c, s, l); };
  if (is("/9j/", 4) || is("_9j_", 4) || is("\\/9j\\/", 6)) return pj_b64_dec(p, n, c, n, max, out);
  if (is("ffd8ff", 6) || is("FFD8FF", 6)) return pj_hex_dec(p, n, c, max, out);
  if (pj_a85_at(p, n, c)) return pj_a85_dec(p, n, c, max, out);
  if (pj_carr_at(p, n, c)) return pj_carr_dec(p, n, c, max, out);
  if (pj_b64_at(p, n, c)) return pj_b64_dec(p, n, c, n, max, out);
  return 0;
}
// where the text that holds it ends: the first byte from p[c] on that is
// not one of base64's or hex's (ASCII85's), nor of their line ends and indents
template <class P>
inline size_t pj_text_end(P p, size_t n, size_t c) {
  if (pj_a85_at(p, n, c)) {
    while (c < n && (pj_a85(p[c]) >= 0 || p[c] == '\r' || p[c] == '\n' || p[c] == ' ' || p[c] == '\t')) c++;
    return c;
  }
  if (pj_carr_at(p, n, c)) {
    while (c < n && (pj_hexv(p[c]) >= 0 || p[c] == 'x' || p[c] == ',' || p[c] == '\r' || p[c] == '\n' || p[c] == ' ' || p[c] == '\t')) c++;
    return c;
  }
  for (; c < n; c++) {
    const u8 b = p[c];
    if (!((b | 32) >= 'a' && (b | 32) <= 'z') && !(b >= '0' && b <= '9') && !(b && strchr("+/_-=\\\r\n\t &#;", b))) break;
  }
  return c;
}
// whether an image (FF D8 FF) or the text of one (pj_text_at()) starts at
// p[c], as the walks of pj_segments() and pj_dedup() find them
template <class P>
inline bool pj_starts_at(P p, size_t n, size_t c) {
  const u8 b = p[c];
  // (each text's start has three ASCII bytes after its first: "/9j/",
  // "0xff", "s4I" and a digit, 64 of base64's)
  return b == 0xFF ? c + 2 < n && p[c + 1] == 0xD8 && p[c + 2] == 0xFF
                   : c + 4 <= n && !((p[c + 1] | p[c + 2] | p[c + 3]) & 0x80) &&
                         (b == '/' || b == '_' || b == '\\' || (b | 32) == 'f' || b == 's' || b == '0' || (pj_b64c(b) && c && !pj_b64c(p[c - 1]))) && pj_text_at(p, n, c);
}
// (version 114) the bytes before an image at p[c] (FF D8 FF) that its
// text starts with, as PjCoro::tx_find() takes them: a DICOM item's tag and
// length (8), an HTTP chunk's line (its length in hex, CR LF) with the CR
// LF before it (tx_http_at() looks for that too), else 0
template <class P>
inline size_t pj_lead(P p, size_t c) {
  if (c >= 8 && p[c - 8] == 0xFE && p[c - 7] == 0xFF && p[c - 6] == 0x00 && p[c - 5] == 0xE0) return 8;
  if (c < 5 || p[c - 1] != '\n' || p[c - 2] != '\r') return 0;
  size_t s = c - 2;
  while (s > 2 && c - 2 - s < 8 && pj_hexv(p[s - 1]) >= 0) s--;
  return s < c - 2 && p[s - 1] == '\n' && p[s - 2] == '\r' ? c - s + 2 : 0;
}
// (version 126) whether the 65536 bytes at p look random: their counts'
// squared differences from 256 sum to 116,224 or less, and their pairs of a
// byte and the one before are 40,000 or more (c and m: room for the counts
// and the pairs' bits)
inline bool pj_flat(const u8* p, u32* c, u64* m) {
  memset(c, 0, 256 * sizeof(u32));
  for (size_t i = 0; i < 65536; i++) c[p[i]]++;
  u64 s = 0;
  for (int v = 0; v < 256; v++) s += (u64)(((i64)c[v] - 256) * ((i64)c[v] - 256));
  if (s > 116224) return false;
  memset(m, 0, 1024 * sizeof(u64));
  for (size_t i = 1; i < 65536; i++) {
    const u32 k = (u32)p[i - 1] << 8 | p[i];
    m[k >> 6] |= (u64)1 << (k & 63);
  }
  u32 nd = 0;
  for (int k = 0; k < 1024; k++) nd += (u32)__builtin_popcountll(m[k]);
  return nd >= 40000;
}

// whether the four bytes at q, after the one before them, may be a start's
// (what pj_starts_at() asks of them, but for its look at the text's)
inline bool pj_start4(const u8* q) {
  const u8 b = q[0];
  return b == 0xFF ? q[1] == 0xD8 && q[2] == 0xFF
                   : !((q[1] | q[2] | q[3]) & 0x80) &&
                         (b == '/' || b == '_' || b == '\\' || (b | 32) == 'f' || b == 's' || b == '0' || (pj_b64c(b) && !pj_b64c(q[-1])));
}
// the places from a to b where pj_starts_at(), less wa, in o (of a PjSrc's
// pieces: by pj_start4() first, where a piece holds the five bytes)
inline void pj_starts_in(const u8* p, size_t n, size_t a, size_t b, size_t wa, Buf<u32>& o) {
  for (size_t x = a; x < b; x++)
    if (pj_starts_at(p, n, x)) o.push_back((u32)(x - wa));
}
inline void pj_starts_in(PjAt p, size_t n, size_t a, size_t b, size_t wa, Buf<u32>& o) {
  for (size_t x = a; x < b;) {
    size_t l = n - x;
    const u8* const q = p.s->run(x, l);
    const size_t m = Min(l, b - x);
    for (size_t i = 0; i < m; i++)
      if ((!i || i + 4 > l || pj_start4(q + i)) && pj_starts_at(p, n, x + i)) o.push_back((u32)(x + i - wa));
    x += m;
  }
}

// where images and texts start (pj_starts_at()) in the input of n bytes at
// p, found a window at a time in threads (par_for(), thr.inc): next(a, lim)
// the first from a on below lim, else lim. (A part kPart long, or a
// sixteenth of a shorter input, 64 KB at least: the same starts)
template <class P>
struct PjStartsOf {
  static constexpr size_t kPart = (size_t)2 << 20, kParts = 16;  // (a window's parts, and their length at most)
  P p;
  size_t n, wa, wb, pl;  // (the window: [wa, wb), its starts' offsets from wa in c; a part's length)
  Buf<u32> c, part[kParts];
  void Init(P p0, size_t n0) {
    p = p0, n = n0, wa = wb = 0, c.Init();
    pl = Min(kPart, Max((size_t)1 << 16, (n0 / kParts + 65535) & ~(size_t)65535));
    for (size_t i = 0; i < kParts; i++) part[i].Init();
  }
  void Quit() {
    c.Quit();
    for (size_t i = 0; i < kParts; i++) part[i].Quit();
  }
  static void find(void* ctx, size_t i) {
    PjStartsOf& s = *(PjStartsOf*)ctx;
    Buf<u32>& o = s.part[i];
    o.clear();
    const size_t a = s.wa + i * s.pl;
    pj_starts_in(s.p, s.n, a, Min(s.wb, a + s.pl), s.wa, o);
  }
  void fill(size_t a) {
    wa = a, wb = Min(n, a + pl * kParts);
    const size_t np = (wb - wa + pl - 1) / pl;
    if (np > 1)
      par_for(np, find, this);
    else
      find(this, 0);
    c.clear();
    for (size_t i = 0; i < np; i++) c.append(part[i].p, part[i].size());
  }
  size_t next(size_t a, size_t lim) {
    for (;;) {
      if (a >= lim) return lim;
      if (a < wa || a >= wb) fill(a);
      size_t lo = 0, hi = c.size();
      const u32 k = (u32)(a - wa);
      while (lo < hi) {
        const size_t m = (lo + hi) / 2;
        if (c[m] < k) lo = m + 1;
        else hi = m;
      }
      if (lo < c.size()) return Min(lim, wa + c[lo]);
      if (wb >= lim) return lim;
      a = wb;
    }
  }
};
typedef PjStartsOf<const u8*> PjStarts;

// the length z of the segments of an input of n bytes (pj_segments()):
// n / kSegN, but smin or more and kSegMax or less (so that the first of a
// large input's archives is done, and written, early: 6 GB of photographs
// were segments of 384 MB, a quarter of an hour's work each)
inline size_t pj_seg_len(size_t n, size_t smin = kSegMin) { return Max(smin, Min(n / kSegN, kSegMax)); }
// where the input of n bytes is cut into segments (version 14), into cuts:
// none if it is shorter than 2 kSegMin; else segments of z bytes
// (pj_seg_len(); smin for kSegMin, where given: seg_fine()'s), each
// cut z or more after the one before, at the first image (pj_image_end()'s,
// or text's: pj_text_at()) that starts within z
// after that (walked from the start, so that one inside another is passed
// over), else there unless an image holds it (then at its end); the last
// segment z / 2 or more; at an image, before the bytes of its text before
// it (pj_lead(), version 114). But a segment's z bytes are fewer where they
// take more work than zw, twice the input's work over kSegN (2 kSegMin if
// more), and the last segment's z / 2 or zw / 2: bytes counted by the work
// they take, each 65536 at a multiple of 65536 that look random (pj_flat())
// and that no image or text the walk finds holds as 1024, others as many
// as they are (so that no segment takes much more than an eighth of the
// work: its bytes that compress among many that do not; where none looks
// random, the cuts are those of bytes alone). (The cuts are the input's
// alone, whatever the threads that make the segments' archives.)
template <class P>
inline void pj_segments_of(P p, size_t n, Buf<u64>& cuts, size_t smin) {
  cuts.clear();
  if (n < 2 * smin) return;
  // each block's flag: whether it looks random (in threads), and no image
  // or text the walk finds holds any of it (a walk of its own, where any
  // does)
  const size_t nb = (n + 65535) >> 16;
  u8* fl = (u8*)mem_alloc(nb);
  struct FlatJob {
    const P p;
    size_t n, nb;
    u8* fl;
    static void run(void* ctx, size_t i) {
      FlatJob& f = *(FlatJob*)ctx;
      u32 c[256];
      u64 m[1024];
      u8 t[65536];
      for (size_t k = i * 256, e = Min(f.nb, k + 256); k < e; k++)
        f.fl[k] = ((u64)k + 1) << 16 <= f.n && pj_flat(pj_span(f.p, k << 16, 65536, t), c, m);
    }
  } fj = {p, n, nb, fl};
  par_for((nb + 255) / 256, FlatJob::run, &fj);
  if (memchr(fl, 1, nb)) {
    PjStartsOf<P> st;
    st.Init(p, n);
    for (size_t c = 0; c < n;) {
      c = st.next(c, n);
      if (c >= n) break;
      const size_t e = p[c] == 0xFF ? pj_image_end(p, n, c) : pj_text_end(p, n, c);
      for (size_t k = c >> 16; k < nb && (k == c >> 16 || ((u64)k << 16) < e); k++) fl[k] = 0;
      c = Max(e, c + 1);
    }
    st.Quit();
  }
  // the work of the bytes before x (each block's 65536, or 1024 where it
  // looks random: coded as they are, about 100 times as fast as text); the
  // first place whose bytes before take v or more, n if none
  u64* ws = (u64*)mem_alloc((nb + 1) * sizeof(u64));
  ws[0] = 0;
  for (size_t k = 0; k < nb; k++) ws[k + 1] = ws[k] + (fl[k] ? 1024 : Min((size_t)65536, n - (k << 16)));
  auto wk = [&](size_t x) -> u64 {
    const size_t k = x >> 16;
    return k >= nb ? ws[nb] : ws[k] + (fl[k] ? (u64)(x & 65535) >> 6 : (u64)(x & 65535));
  };
  auto at = [&](u64 v) -> size_t {
    if (v >= ws[nb]) return n;
    size_t lo = 0, hi = nb;
    while (hi - lo > 1) {
      const size_t m = (lo + hi) / 2;
      if (ws[m] <= v) lo = m;
      else hi = m;
    }
    const u64 r = v - ws[lo];
    return Min(n, (lo << 16) + (size_t)(fl[lo] ? r << 6 : r));
  };
  const size_t z = pj_seg_len(n, smin);
  const u64 wn = ws[nb], zw = 2 * Max((u64)smin, wn / kSegN);
  size_t last = 0, w = 0, is = 0, ie = 0;  // (w: where the walk is; [is, ie): the last image it walked)
  PjStartsOf<P> st;
  st.Init(p, n);
  for (;;) {
    const size_t t = Min(last + z, at(wk(last) + zw)), lim = Min(Min(n, t + z), at(wk(t) + zw));
    size_t cut = 0;
    while (w < lim) {
      const size_t c = st.next(w, lim);
      if (c >= lim) {
        w = lim;
        break;
      }
      if (c >= t) {
        cut = p[c] == 0xFF && c - pj_lead(p, c) > last ? c - pj_lead(p, c) : c;
        break;
      }
      is = c, ie = p[c] == 0xFF ? pj_image_end(p, n, c) : pj_text_end(p, n, c), w = Max(ie, c + 1);
    }
    if (!cut) cut = is < t && t < ie ? ie : t;
    if (cut + z / 2 > n && wk(cut) + zw / 2 > wn) break;
    cuts.push_back((u64)cut);
    last = cut, w = Max(w, cut);
  }
  st.Quit(), mem_free(fl), mem_free(ws);
}
inline void pj_segments(const PjSrc& s, Buf<u64>& cuts, size_t smin = kSegMin) {
  pj_on(s, [&](auto p, size_t n) { pj_segments_of(p, n, cuts, smin); });
}

// (version 104) the input's long repeats: the len bytes at at are those at
// from before them (from < at; where they overlap, those at from repeated)
struct PjCopy {
  u64 at, len, from;
};
const size_t kDupMin = (size_t)1 << 15, kDupWin = 4096;
// The copies of the input of n bytes, in order, into cp (version 104): runs
// of kDupMin bytes or more equal to bytes before them, at any distance, of
// any data, found where a window of kDupWin bytes equals one at a multiple
// of kDupWin before it (a rolling hash), then grown both ways; but cut so
// as to leave each image (as pj_segments() walks them) whole or out: a part
// of a decodable image taken out would leave the rest of it as bytes (since
// version 109, but a JPEG image's scans whole with segments of its headers,
// those before or after them left as bytes: its metadata changed)
template <class P>
inline void pj_dedup_of(P p, size_t n, Buf<PjCopy>& cp) {
  cp.clear();
  if (n < 2 * kDupMin) return;
  const size_t W = kDupWin;
  const P sp = p;  // (p, for the threads: PjAt)
  P pb = p;        // (and for the bytes compared with p's, or taken out of a sum as p's come in)
  Buf<u64> im;  // (the images' starts and ends, in order: walked at the first repeat found)
  im.Init();
  bool walked = false;
  auto walk = [&]() {
    PjStartsOf<P> st;
    st.Init(p, n);
    for (size_t c = 0; c < n;) {
      c = st.next(c, n);
      if (c >= n) break;
      const size_t e = p[c] == 0xFF ? pj_image_end(p, n, c) : pj_text_end(p, n, c);
      im.push_back(c), im.push_back(e), c = Max(e, c + 1);
    }
    st.Quit();
    walked = true;
  };
  // the windows at multiples of W: their hashes (sum of p[k] K^(W-1-k)),
  // and a table of the first of each, by the hash (its high half and index)
  const u64 K = 0x100000001B3ull;
  u64 kw = 1;
  for (size_t k = 0; k < W; k++) kw *= K;
  const size_t nb = n / W;
  if ((u64)nb >= 0xFFFFFFFFu) {  // (the windows' numbers in the table's 32 bits)
    im.Quit();
    return;
  }
  int tb = 1;
  while (((size_t)1 << tb) < 2 * nb) tb++;
  const size_t tm = ((size_t)1 << tb) - 1;
  u64* bh = (u64*)mem_alloc(nb * sizeof(u64));
  u64* tab = (u64*)mem_alloc((tm + 1) * sizeof(u64));
  memset(tab, 0, (tm + 1) * sizeof(u64));
  // (and a filter of 8 bits a slot, by other bits of the hash, each window
  // three bits of one word: most windows looked for are in none, and the
  // test of a word is cheaper than the table's)
  const int fb = tb + 3, fw = fb - 6 > 0 ? fb - 6 : 0;
  u64* flt = (u64*)mem_alloc(((size_t)1 << fw) * sizeof(u64));
  memset(flt, 0, ((size_t)1 << fw) * sizeof(u64));
  auto slot = [&](u64 h) { return (size_t)(((h ^ h >> 29) * 0x9E3779B97F4A7C15ull) >> (64 - tb)); };
  auto fmask = [&](u64 h, size_t& w) {
    const u64 x = (h ^ h >> 31) * 0xC2B2AE3D27D4EB4Full;
    w = (size_t)(x >> (64 - fw)) & (((size_t)1 << fw) - 1);
    return (u64)1 << (x & 63) | (u64)1 << (x >> 6 & 63) | (u64)1 << (x >> 12 & 63);
  };
  // (the sum in four parts, K^4 apart: four chains of products, not one)
  u64 k2 = K * K, k3 = k2 * K, k4 = k2 * k2;
  auto hash = [&](size_t a) {
    u8 t[kDupWin];
    const u8* const q = pj_span(sp, a, W, t);
    u64 h0 = 0, h1 = 0, h2 = 0, h3 = 0;
    for (size_t k = 0; k < W; k += 4)
      h0 = h0 * k4 + q[k], h1 = h1 * k4 + q[k + 1], h2 = h2 * k4 + q[k + 2], h3 = h3 * k4 + q[k + 3];
    return h0 * k3 + h1 * k2 + h2 * K + h3;
  };
  // the windows' hashes, in threads (par_for(), thr.inc), and all of them
  // put in the table in order: one that equals one before it left out
  struct HashJob {
    const P p;
    u64* bh;
    size_t nb;
    u64 K, k2, k3, k4;
    static void run(void* c, size_t i) {
      HashJob& h = *(HashJob*)c;
      u8 t[kDupWin];
      for (size_t j = i * 4096, e = Min(h.nb, j + 4096); j < e; j++) {
        const u8* q = pj_span(h.p, j * kDupWin, kDupWin, t);
        u64 h0 = 0, h1 = 0, h2 = 0, h3 = 0;
        for (size_t k = 0; k < kDupWin; k += 4)
          h0 = h0 * h.k4 + q[k], h1 = h1 * h.k4 + q[k + 1], h2 = h2 * h.k4 + q[k + 2], h3 = h3 * h.k4 + q[k + 3];
        h.bh[j] = h0 * h.k3 + h1 * h.k2 + h2 * h.K + h3;
      }
    }
  } hj = {sp, bh, nb, K, k2, k3, k4};
  par_for((nb + 4095) / 4096, HashJob::run, &hj);
  auto insert = [&](size_t j) {
    const u64 h = bh[j];
    size_t w;
    const u64 fm = fmask(h, w);
    flt[w] |= fm;
    for (size_t s = slot(h);; s = (s + 1) & tm) {
      const u64 t = tab[s];
      if (!t) {
        tab[s] = (h >> 32) << 32 | (u64)(j + 1);
        return;
      }
      const size_t q = (size_t)(t & 0xFFFFFFFFu) - 1;
      if (t >> 32 == h >> 32 && bh[q] == h && pj_same(sp, q * W, j * W, W)) return;  // (the first kept)
    }
  };
  for (size_t j = 0; j < nb; j++) insert(j);
  // whether the window at i equals one in the table that ends at i or
  // before: the first such one's start (as the table held then those alone:
  // the windows put in it in order, the slots of those before the same)
  auto find = [&](size_t i, u64 h) -> size_t {
    size_t w;
    const u64 fm = fmask(h, w);
    if ((flt[w] & fm) != fm) return SIZE_MAX;
    for (size_t s = slot(h);; s = (s + 1) & tm) {
      const u64 t = tab[s];
      if (!t) return SIZE_MAX;
      const size_t q = (size_t)(t & 0xFFFFFFFFu) - 1;
      if (t >> 32 == h >> 32 && bh[q] == h && (q + 1) * W <= i && pj_same(sp, q * W, i, W)) return q * W;
    }
  };
  // the places where find() matches (from W on, a window's length or more
  // before the end), in threads, a part of kDupPart at a time (8 MB, or a
  // sixteenth of a shorter input, 64 KB at least: the walk finds the same
  // places whatever the parts' length): each with
  // the end of the bytes equal to those before it there (the walk goes on
  // from there, or from before, where it cuts the copy: the places in
  // between not looked at here, but by the walk where it needs them); a part
  // with more than kDupRuns of them left to the walk, dense
  const size_t kDupPart = Min((size_t)8 << 20, Max((size_t)1 << 16, n / 16)), kDupRuns = (size_t)1 << 12;
  const size_t npart = n - W + 1 > W ? (n - W + 1 - W + kDupPart - 1) / kDupPart : 0;
  struct Part {
    Buf<u64> r;  // (pairs: a place where find() matches, the end of its bytes equal, or the part's end)
    bool dense;
  };
  Part* pt = (Part*)mem_alloc(Max(npart, (size_t)1) * sizeof(Part));
  for (size_t k = 0; k < npart; k++) pt[k].r.Init(), pt[k].dense = false;
  struct HitJob {
    const decltype(find)* fnd;
    const decltype(hash)* hsh;
    Part* pt;
    const P p;
    size_t n, part, runs;
    u64 K, kw;
    static void run(void* c, size_t k) {
      HitJob& j = *(HitJob*)c;
      Part& o = j.pt[k];
      const size_t a = kDupWin + k * j.part, b = Min(j.n - kDupWin + 1, a + j.part);
      P p = j.p, pb = j.p;
      u64 h = (*j.hsh)(a);
      for (size_t i = a; i < b;) {
        const size_t q = (*j.fnd)(i, h);
        if (q != SIZE_MAX) {
          if (o.r.size() / 2 >= j.runs) {
            o.dense = true, o.r.Quit();
            return;
          }
          const size_t d = i - q;
          size_t e = i + kDupWin;
          while (e < b && p[e] == pb[e - d]) e++;
          if (e > b) e = b;
          o.r.push_back(i), o.r.push_back(e);
          if ((i = e) < b) h = (*j.hsh)(i);
          continue;
        }
        if (i + kDupWin < j.n) h = h * j.K - pb[i] * j.kw + p[i + kDupWin];
        i++;
      }
    }
  } hit = {&find, &hash, pt, sp, n, kDupPart, kDupRuns, K, kw};
  if (npart) par_for(npart, HitJob::run, &hit);
  // the window's hash at i (rolled on from the last one's, where that was
  // at i - 1)
  size_t hp = SIZE_MAX;
  u64 hv = 0;
  auto hash_at = [&](size_t i) {
    if (i != hp) hv = hp + 1 == i && hp + W < n ? hv * K - pb[hp] * kw + p[hp + W] : hash(i), hp = i;
    return hv;
  };
  // the first place from i on where find() matches (SIZE_MAX if none), and
  // the window's hash there
  auto next_hit = [&](size_t i, u64& h) -> size_t {
    for (size_t k = i < W ? 0 : (i - W) / kDupPart; k < npart; k++) {
      const size_t a = W + k * kDupPart, b = Min(n - W + 1, a + kDupPart);
      if (i < a) i = a;
      if (i >= b) continue;
      if (pt[k].dense) {
        for (; i < b; i++)
          if (find(i, h = hash_at(i)) != SIZE_MAX) return i;
        continue;
      }
      const Buf<u64>& r = pt[k].r;
      size_t lo = 0, hi = r.size() / 2;
      while (lo < hi) {
        const size_t m = (lo + hi) / 2;
        if (r[2 * m + 1] <= i) lo = m + 1;
        else hi = m;
      }
      for (; lo < r.size() / 2; lo++) {
        if (i <= r[2 * lo]) {
          h = hash_at(i = (size_t)r[2 * lo]);
          return i;
        }
        for (const size_t e = (size_t)r[2 * lo + 1]; i < e; i++)  // (places not looked at)
          if (find(i, h = hash_at(i)) != SIZE_MAX) return i;
      }
    }
    return SIZE_MAX;
  };
  // the first image that ends after a (from the ix-th pair on)
  auto after = [&](size_t ix, size_t a) {
    size_t lo = ix / 2, hi = im.size() / 2;
    while (lo < hi) {
      const size_t m = (lo + hi) / 2;
      if (im[2 * m + 1] <= a) lo = m + 1;
      else hi = m;
    }
    return 2 * lo;
  };
  size_t i = W, last = 0, ix = 0;  // (last: where the copies so far end; ix: the first image that ends after it)
  u64 h = 0;
  // (from each place where find() matches to the next: those between, it
  // matches at none)
  while ((i = next_hit(i, h)) != SIZE_MAX) {
    const size_t q = find(i, h);
    size_t next = i + 1;
    {
      const size_t d = i - q;
      size_t a = i, e = i + W;
      while (a > last && a > d && p[a - 1] == pb[a - 1 - d]) a--;
      while (e < n && p[e] == pb[e - d]) e++;
      next = e;
      // (cut to the images: one that starts before it and ends inside, or
      // starts inside and ends after it, left out; but one whose scans it
      // covers taken, from a segment's start: its bytes before then, the
      // copy's headers that differ, a JPEG image's metadata changed, coded
      // as bytes, and the parse of them stops where they end. Not where its
      // copy is of the image just before it and the two are likely coded
      // in one segment: the image takes that one's coefficients there,
      // kCtlSame, its headers and nested images their contexts)
      if (!walked) walk();
      size_t x = after(ix, a);
      size_t a2, cs, ce;
      auto kept = [&](size_t y, size_t src) {
        return y >= 2 && im[y - 2] <= src && src < im[y - 1] &&
               (n < 2 * kSegMin || (im[y - 1] - im[y - 2]) * 16 < pj_seg_len(n));
      };
      if (x < im.size() && im[x] < a) {
        if (p[im[x]] == 0xFF && pj_image_core(p, n, (size_t)im[x], a, a2, cs, ce) && a <= cs && ce <= e && a2 < e &&
            !kept(x, a2 - d))
          a = a2;
        else
          a = (size_t)Min<u64>(e, im[x + 1]);
        x += 2;
      }
      for (; x < im.size() && im[x] < e; x += 2)
        if (im[x + 1] > e) {
          if (!(p[im[x]] == 0xFF && pj_image_core(p, n, (size_t)im[x], (size_t)im[x], a2, cs, ce) && ce <= e &&
                !kept(x, (size_t)im[x] - d)))
            e = (size_t)im[x] - (p[im[x]] == 0xFF && im[x] - pj_lead(p, (size_t)im[x]) > a ? pj_lead(p, (size_t)im[x]) : 0);  // (version 114: before its text's lead)
          break;
        }
      if (e > a && e - a >= kDupMin) {
        cp.push_back(PjCopy{a, e - a, a - d});
        last = e, next = e, ix = after(ix, last);
      }
    }
    i = next;
  }
  for (size_t k = 0; k < npart; k++) pt[k].r.Quit();
  mem_free(pt), mem_free(bh), mem_free(tab), mem_free(flt), im.Quit();
}
inline void pj_dedup(const PjSrc& s, Buf<PjCopy>& cp) {
  pj_on(s, [&](auto p, size_t n) { pj_dedup_of(p, n, cp); });
}

// (version 115) SQLite databases: a payload that overflows its cell goes on
// in a chain of overflow pages, each the number of the next (4 bytes,
// big-endian; 0 in the last) and the payload's next bytes, so that a JPEG
// image in a BLOB is cut every page, and its first bytes (in the cell, on a
// page made later) usually follow the rest. Such a chain's bytes are put
// after the cell's own (pj_sql_rest()), in place of the number of the
// chain's first page, and the pages' numbers and their next pages' numbers
// left out, before the input is compressed; the decompressor puts them back
// (pj_sql_back()). A database: where its page 1 starts in the input (base),
// its pages (np), its page size (ps) and the bytes of a page in use (us, ps
// less those its header reserves), and its chains (the list's c0 to c1); a
// chain: where the number of its first page is (at), its bytes (len), and
// its pages' numbers (n of them, the list pg's from k on)
struct PjSqlDb {
  u64 base, np;
  u32 ps, us;
  size_t c0, c1;
};
struct PjChain {
  u64 at, len;
  size_t k, n;
};
const u8 kSqlMagic[16] = {'S', 'Q', 'L', 'i', 't', 'e', ' ', 'f', 'o', 'r', 'm', 'a', 't', ' ', '3', 0};
inline u32 pj_be16(const u8* q) { return (u32)q[0] << 8 | q[1]; }
inline u32 pj_be32(const u8* q) { return (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3]; }
// SQLite's number at p[i] (1 to 9 bytes, before e): false where it runs past e
template <class P>
inline bool pj_sql_num(P p, size_t& i, size_t e, u64& v) {
  v = 0;
  for (int k = 0; k < 9; k++) {
    if (i >= e) return false;
    const u8 c = p[i++];
    if (k == 8) {
      v = v << 8 | c;
      return true;
    }
    v = v << 7 | (c & 127);
    if (c < 128) return true;
  }
  return true;
}
// a chain's bytes on the k-th of its pages (U: a page's bytes in use)
inline u64 pj_sql_on(u64 len, u64 U, u64 k) { return Min<u64>(U - 4, len - k * (U - 4)); }
// The databases in the input of n bytes and their chains (version 115):
// each where "SQLite format 3" and its NUL start a header SQLite writes (a
// page size of 512 to 65536 bytes, a power of 2, at least 480 in use, the
// payload fractions 64, 32 and 32), its pages those of the input after it
// (or fewer, those its header says, where that is valid), the next looked
// for after them. A chain: of a cell on a page of a b-tree that keeps
// payloads (a table's leaf, an index's leaf or inner page), its payload
// longer than SQLite keeps in a cell, its pages as many as the rest takes,
// each in the database, not the cell's, nor a page of a chain taken before
// it, nor one holding the number of one, nor twice in it, the last pointing
// to none; and an index's only where it holds a JPEG image's start (FF D8
// FF: an index's key, a text column's, is coded better where its pages are)
template <class R>
inline void pj_sql_find_of(R p, size_t n, Buf<PjSqlDb>& db, Buf<PjChain>& ch, Buf<u32>& pg) {
  db.clear(), ch.clear(), pg.clear();
  Buf<u32> own, seen;  // (by page: 1 a chain's, 2 holding a chain's first page's number; the walk that saw it last)
  own.Init(), seen.Init();
  u32 stamp = 0;
  u8 t4[100];
  u64 walk = 0;  // (the pages the chains' walks went through: at most 4 times a database's pages and 1024)
  for (size_t from = 0; from + 100 <= n;) {
    const size_t base = pj_next(p, from, n - 99, 'S');
    if (base > n - 100) break;
    from = base + 1;
    if (!pj_is(p, base, kSqlMagic, 16)) continue;
    const u8* q = pj_span(p, base, 100, t4);
    const u32 v = pj_be16(q + 16), ps = v == 1 ? 65536 : v;
    if (ps < 512 || (ps & (ps - 1)) || q[18] < 1 || q[18] > 2 || q[19] < 1 || q[19] > 2 || ps - q[20] < 480 ||
        q[21] != 64 || q[22] != 32 || q[23] != 32)
      continue;
    const u32 U = ps - q[20];
    u64 np = (n - base) / ps;
    const u32 hn = pj_be32(q + 28);
    if (hn && pj_be32(q + 24) == pj_be32(q + 92) && hn < np) np = hn;
    if (np < 2 || np > 0xFFFFFFFFu) continue;
    from = base + (size_t)np * ps;
    own.clear(), own.resize((size_t)np + 1), seen.clear(), seen.resize((size_t)np + 1);
    const size_t c0 = ch.size();
    walk = 0;
    const u64 M = (u64)(U - 12) * 32 / 255 - 23;
    for (u64 x = 1; x <= np; x++) {
      const size_t o = base + (size_t)(x - 1) * ps, h = o + (x == 1 ? 100 : 0);
      const u8 t = p[h];
      if ((t != 0x0D && t != 0x0A && t != 0x02) || own[x] == 1) continue;
      const size_t hl = t == 2 ? 12 : 8, nc = pj_be16(pj_span(p, h + 3, 2, t4)), ca = h - o + hl + 2 * nc;
      if (ca > U) continue;
      const u64 X = t == 0x0D ? U - 35 : (u64)(U - 12) * 64 / 255 - 23;
      const size_t cx = ch.size();  // (this page's chains, kept in order of their places)
      for (size_t c = 0; c < nc; c++) {
        const size_t co = pj_be16(pj_span(p, h + hl + 2 * c, 2, t4));
        if (co < ca || co >= U) continue;
        size_t i = o + co + (t == 2 ? 4 : 0);
        u64 P, id;
        if (!pj_sql_num(p, i, o + U, P) || (t == 0x0D && !pj_sql_num(p, i, o + U, id)) || P <= X) continue;
        const u64 K = M + (P - M) % (U - 4), L = K <= X ? K : M;
        if (i + L + 4 > o + U || P - L > (U - 4) * np) continue;
        const size_t at = i + (size_t)L;
        const u64 len = P - L, m = (len + U - 5) / (U - 4);
        // (where it goes among this page's chains: two not within 4 bytes)
        size_t y = ch.size();
        while (y > cx && ch[y - 1].at > at) y--;
        if ((y > cx && ch[y - 1].at + 4 > at) || (y < ch.size() && at + 4 > ch[y].at)) continue;
        int st = t == 0x0D ? 3 : 0;  // (FF D8 FF's bytes seen in a row)
        auto scan = [&](size_t b, size_t l) {
          for (size_t j = 0; j < l && st < 3; j++) {
            const u8 a = p[b + j];
            st = a == (st == 1 ? 0xD8 : 0xFF) ? st + 1 : a == 0xFF ? 1 : 0;
          }
        };
        scan(i, (size_t)L);
        const size_t k0 = pg.size();
        u32 z = pj_be32(pj_span(p, at, 4, t4));
        bool ok = (walk += m) <= 4 * np + 1024;
        ++stamp;
        for (u64 k = 0; k < m && ok; k++) {
          if (z < 2 || z > np || z == x || own[z] || seen[z] == stamp) {
            ok = false;
            break;
          }
          seen[z] = stamp, pg.push_back(z);
          const size_t s = base + (size_t)(z - 1) * ps;
          scan(s + 4, (size_t)pj_sql_on(len, U, k));
          z = pj_be32(pj_span(p, s, 4, t4));
          if (k + 1 == m) ok = z == 0;
        }
        if (!ok || st < 3) {
          pg.resize(k0);
          continue;
        }
        for (size_t k = k0; k < pg.size(); k++) own[pg[k]] = 1;
        own[x] = 2;
        ch.push_back(PjChain{});
        for (size_t w = ch.size() - 1; w > y; w--) ch[w] = ch[w - 1];
        ch[y] = PjChain{(u64)at, len, k0, (size_t)m};
      }
    }
    if (ch.size() > c0) db.push_back(PjSqlDb{(u64)base, np, ps, U, c0, ch.size()});
  }
  own.Quit(), seen.Quit();
}
inline void pj_sql_find(const PjSrc& s, Buf<PjSqlDb>& db, Buf<PjChain>& ch, Buf<u32>& pg) {
  pj_on(s, [&](auto p, size_t n) { pj_sql_find_of(p, n, db, ch, pg); });
}
// The input in as it is compressed (rest): each chain's bytes where
// the number of its first page is, in its stead; the bytes of its pages
// after the chain's (a reserved area, the last page's rest) where they are,
// their numbers of the next page left out
inline void pj_sql_rest(const PjSrc& in, const Buf<PjSqlDb>& db, const Buf<PjChain>& ch, const Buf<u32>& pg, PjSrc& rest) {
  Buf<u64> on;  // (by page: 1 + its chain's index << 32 | its place in the chain, of a chain's page)
  on.Init();
  size_t r = 0;
  for (const PjSqlDb& d : db) {
    on.clear(), on.resize((size_t)d.np + 1);
    for (size_t c = d.c0; c < d.c1; c++)
      for (size_t k = 0; k < ch[c].n; k++) on[pg[ch[c].k + k]] = (u64)(c - d.c0 + 1) << 32 | k;
    size_t c = d.c0;
    for (u64 x = 1; x <= d.np; x++) {
      const size_t s = (size_t)(d.base + (x - 1) * d.ps);
      if (on[x]) {
        const PjChain& e = ch[d.c0 + (size_t)(on[x] >> 32) - 1];
        rest.add(in, r, s - r), r = s + 4 + (size_t)pj_sql_on(e.len, d.us, on[x] & 0xFFFFFFFFu);
        continue;
      }
      for (; c < d.c1 && ch[c].at < s + d.ps; c++) {
        const PjChain& e = ch[c];
        rest.add(in, r, (size_t)e.at - r), r = (size_t)e.at + 4;
        for (size_t k = 0; k < e.n; k++)
          rest.add(in, (size_t)(d.base + (pg[e.k + k] - 1) * (u64)d.ps) + 4, (size_t)pj_sql_on(e.len, d.us, k));
      }
    }
  }
  rest.add(in, r, in.size() - r);
  on.Quit();
}
// The input (want bytes) from rest's m bytes, as pj_sql_rest() made them,
// into out, the databases and chains those the table said (checked there:
// in order, each database's pages in the input, each chain's pages in its
// database and none twice, its place on a page that is no chain's, inside
// the page, the places in order 4 bytes apart at least); false where rest
// is not of the length they take
inline bool pj_sql_back(const u8* rest, size_t m, u64 want, const Buf<PjSqlDb>& db, const Buf<PjChain>& ch,
                        const Buf<u32>& pg, Buf<u8>& out) {
  u64 cut = 0;
  for (const PjChain& e : ch) cut += 4 * (u64)e.n + 4;
  if (cut > want || want - cut != m || (u64)(size_t)want != want) return false;
  out.clear();
  out.reserve((size_t)want);
  Buf<u64> on, cs;  // (cs: by chain, where its bytes are in rest)
  on.Init(), cs.Init();
  cs.resize(ch.size());
  size_t r = 0;
  for (const PjSqlDb& d : db) {
    on.clear(), on.resize((size_t)d.np + 1);
    for (size_t c = d.c0; c < d.c1; c++)
      for (size_t k = 0; k < ch[c].n; k++) on[pg[ch[c].k + k]] = (u64)(c - d.c0 + 1) << 32 | k;
    // (where each chain's bytes are in rest: rest's place rr as the
    // output's o goes past the pages)
    size_t c = d.c0;
    u64 o = d.base, rr = r + (d.base - (u64)out.size());
    for (u64 x = 1; x <= d.np; x++) {
      const u64 s = d.base + (x - 1) * d.ps;
      if (on[x]) {
        const PjChain& e = ch[d.c0 + (size_t)(on[x] >> 32) - 1];
        rr += s - o, o = s + 4 + pj_sql_on(e.len, d.us, on[x] & 0xFFFFFFFFu);
        continue;
      }
      for (; c < d.c1 && ch[c].at < s + d.ps; c++) rr += ch[c].at - o, cs[c] = rr, rr += ch[c].len, o = ch[c].at + 4;
    }
    // (the output)
    c = d.c0;
    u8 t[4];
    auto put = [&](u64 a) {  // (rest's bytes up to the output's place a)
      const size_t l = (size_t)(a - (u64)out.size());
      if (l > m - r) return false;
      out.append(rest + r, l), r += l;
      return true;
    };
    for (u64 x = 1; x <= d.np; x++) {
      const u64 s = d.base + (x - 1) * d.ps;
      if (on[x]) {
        const size_t ci = d.c0 + (size_t)(on[x] >> 32) - 1, k = (size_t)(on[x] & 0xFFFFFFFFu);
        const PjChain& e = ch[ci];
        const u32 z = k + 1 < e.n ? pg[e.k + k + 1] : 0;
        const u64 l = pj_sql_on(e.len, d.us, k), a = cs[ci] + k * (u64)(d.us - 4);
        if (!put(s) || a > m || l > m - a) {
          on.Quit(), cs.Quit();
          return false;
        }
        t[0] = (u8)(z >> 24), t[1] = (u8)(z >> 16), t[2] = (u8)(z >> 8), t[3] = (u8)z;
        out.append(t, 4), out.append(rest + a, (size_t)l);
        continue;
      }
      for (; c < d.c1 && ch[c].at < s + d.ps; c++) {
        const PjChain& e = ch[c];
        const u32 z = pg[e.k];
        if (!put(e.at) || cs[c] != r || e.len > m - r) {
          on.Quit(), cs.Quit();
          return false;
        }
        t[0] = (u8)(z >> 24), t[1] = (u8)(z >> 16), t[2] = (u8)(z >> 8), t[3] = (u8)z;
        out.append(t, 4), r += (size_t)e.len;
      }
    }
  }
  out.append(rest + r, m - r);
  on.Quit(), cs.Quit();
  return out.size() == want;
}

// (version 116) Ogg: a packet longer than a page goes on in the next pages,
// each after a header of its own ("OggS", 27 bytes and a byte for each 255
// bytes of the body or less), so that a picture in a comment packet (a
// Vorbis or Opus stream's METADATA_BLOCK_PICTURE, in base64) is cut every
// page: every 4 KB where mutagen wrote the tags, every 8 KB with TagLib,
// every 64 KB with libogg. Where a packet holds a JPEG image's start (FF D8
// FF, or its base64 in any of its three places), the headers of the pages
// it goes on in are taken out (pj_ogg_rest()) and their types, granule
// positions and lacing values put in a table; the decompressor makes them
// again, their stream's number and page number from the page before and
// their CRC from the page. A run: the place of the page before the first
// header taken out (at), and the places of the headers (n of them, the
// list hd's from k on), each one's page right after the one before
struct PjOggRun {
  u64 at;
  size_t k, n;
};
// Ogg's CRC-32 (the polynomial 0x04C11DB7, not reflected, from 0), a table
// made at start
struct PjOggCrc {
  u32 t[256];
  void Init() {
    for (u32 i = 0; i < 256; i++) {
      u32 c = i << 24;
      for (int k = 0; k < 8; k++) c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7u : c << 1;
      t[i] = c;
    }
  }
  u32 upd(u32 c, const u8* p, size_t n) const {
    while (n--) c = c << 8 ^ t[(c >> 24 ^ *p++) & 255];
    return c;
  }
};
inline u32 pj_le32(const u8* q) { return (u32)q[0] | (u32)q[1] << 8 | (u32)q[2] << 16 | (u32)q[3] << 24; }
// whether the Ogg page at p[j] fits the n bytes, its header's length hl and
// its body's bl
inline bool pj_ogg_page(const u8* p, size_t n, size_t j, size_t& hl, size_t& bl) {
  if (j > n || n - j < 27 || memcmp(p + j, "OggS", 4) || p[j + 4]) return false;
  hl = 27 + (size_t)p[j + 26], bl = 0;
  if (hl > n - j) return false;
  for (size_t i = j + 27; i < j + hl; i++) bl += p[i];
  return bl <= n - j - hl;
}
// the CRC of the page at p[j] (header of hl bytes, its CRC's bytes as 0,
// and body of bl)
inline u32 pj_ogg_crc(const PjOggCrc& cr, const u8* p, size_t j, size_t hl, size_t bl) {
  const u8 z[4] = {0, 0, 0, 0};
  u32 c = cr.upd(0, p + j, 22);
  c = cr.upd(c, z, 4);
  return cr.upd(c, p + j + 26, hl - 26 + bl);
}
// The runs of headers to take out of the input of n bytes (version 116):
// pages each right after the one before, from where "OggS" and a 0 start
// one; a packet's on pages each of its stream, numbered one after the page
// before, marked as going on; its header taken out where the packet holds
// a JPEG image's start and the page's CRC is right
inline void pj_ogg_find(const u8* p, size_t n, Buf<PjOggRun>& run, Buf<u64>& hd) {
  run.clear(), hd.clear();
  PjOggCrc cr;
  cr.Init();
  Buf<u64> op;  // (the pages the open packet went on in, after the one it started on)
  op.Init();
  for (size_t from = 0; from + 27 <= n;) {
    const u8* q = (const u8*)memchr(p + from, 'O', n - 27 - from + 1);
    if (!q) break;
    size_t j = (size_t)(q - p), hl, bl;
    from = j + 1;
    if (!pj_ogg_page(p, n, j, hl, bl)) continue;
    bool open = false, sig = false;
    size_t sp = 0, pj = 0;  // (the page the open packet started on; the page before)
    u64 w = 0;              // (the open packet's last bytes)
    for (;;) {
      const bool cont = p[j + 5] & 1;
      if (open && (!cont || pj_le32(p + pj + 14) != pj_le32(p + j + 14) ||
                   (u32)(pj_le32(p + pj + 18) + 1) != pj_le32(p + j + 18)))
        open = false;
      if (open) op.push_back(j);
      bool skip = !open && cont;  // (the end of a packet started before the run, or broken)
      size_t o = j + hl;
      for (size_t i = j + 27; i < j + hl; i++) {
        const size_t l = p[i];
        if (skip) {
          skip = l == 255, o += l;
          continue;
        }
        if (!open) open = true, sig = false, w = 0, sp = j, op.clear();
        for (size_t b = o; b < o + l && !sig; b++) {
          w = w << 8 | p[b];
          const u32 w4 = (u32)w, w3 = w4 & 0xFFFFFF, x = (u32)(w >> 24) & 255;
          sig = w3 == 0xFFD8FF || w4 == 0x2F396A2F || w4 == 0x2F32502F ||  // ("/9j/", "/2P/")
                (w3 == 0x2F592F && (x == 'P' || x == 'f' || x == 'v' || x == '/'));  // ("/Y/" after one of 4)
        }
        o += l;
        if (l == 255) continue;
        open = false;
        if (!sig) continue;
        for (size_t y = 0; y < op.size(); y++) {
          const size_t x = (size_t)op[y], px = y ? (size_t)op[y - 1] : sp;
          size_t xh, xb;
          pj_ogg_page(p, n, x, xh, xb);
          if (pj_ogg_crc(cr, p, x, xh, xb) != pj_le32(p + x + 22)) continue;
          if (run.empty() || hd.back() != px) run.push_back(PjOggRun{(u64)px, hd.size(), 0});
          hd.push_back(x), run.back().n++;
        }
      }
      const size_t nj = j + hl + bl;
      size_t nh, nb;
      if (!pj_ogg_page(p, n, nj, nh, nb)) break;
      pj = j, j = nj, hl = nh, bl = nb;
    }
    from = j + hl + bl;
  }
  op.Quit();
}
// The input of n bytes as it is compressed (rest): the headers hd taken out
inline void pj_ogg_rest(const u8* p, size_t n, const Buf<u64>& hd, PjSrc& rest) {
  size_t o = 0;
  for (const u64 x : hd) {
    rest.add(p + o, (size_t)x - o);
    o = (size_t)x + 27 + p[x + 26];
  }
  rest.add(p + o, n - o);
}

// CRC-32 (IEEE, reflected), a table made at start
struct Crc32 {
  // (t[k][b]: byte b's CRC followed by k zero bytes; eight bytes a step,
  // "slicing by 8")
  u32 t[8][256];
  void Init() {
    for (u32 i = 0; i < 256; i++) {
      u32 c = i;
      for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[0][i] = c;
    }
    for (int k = 1; k < 8; k++)
      for (u32 i = 0; i < 256; i++) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 255];
  }
  u32 upd(u32 crc, const u8* p, size_t n) const {
    crc = ~crc;
    for (; n >= 8; n -= 8, p += 8) {
      const u32 a = crc ^ ((u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24);
      const u32 b = (u32)p[4] | (u32)p[5] << 8 | (u32)p[6] << 16 | (u32)p[7] << 24;
      crc = t[7][a & 255] ^ t[6][a >> 8 & 255] ^ t[5][a >> 16 & 255] ^ t[4][a >> 24] ^ t[3][b & 255] ^ t[2][b >> 8 & 255] ^
            t[1][b >> 16 & 255] ^ t[0][b >> 24];
    }
    while (n--) crc = t[0][(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
  }
};

// A stored archive: "PJPG", the version, level kLevelStored, the input as
// it is and its CRC-32 (little-endian): kStoredExtra bytes more than it. A
// driver that has the whole input and the coded archive writes it in place
// of an archive longer than it (pjpg.cpp: store()); the decompressor reads
// both.
const size_t kStoredExtra = 6 + 4;

// whether p's n bytes hold s's k (k > 0)
static bool holds(const u8* p, size_t n, const char* s, size_t k) {
  for (const u8* e = p + n; k <= (size_t)(e - p); p++) {
    p = (const u8*)memchr(p, (u8)s[0], (size_t)(e - p) - k + 1);
    if (!p) return false;
    if (!memcmp(p, s, k)) return true;
  }
  return false;
}

// whether the n shorts at p are all zero
static bool pj_zeros(const short* p, size_t n) {
  size_t i = 0;
  for (; i + 16 <= n; i += 16) {
    u64 a, b, c, d;
    memcpy(&a, p + i, 8), memcpy(&b, p + i + 4, 8), memcpy(&c, p + i + 8, 8), memcpy(&d, p + i + 12, 8);
    if (a | b | c | d) return false;
  }
  for (; i < n; i++)
    if (p[i]) return false;
  return true;
}

// (version 109) whether p's n bytes hold the start of a JPEG image, as
// bytes (FF D8 FF) or as text (pj_text_at()'s, a block of base64 aside):
// only then does the byte model start taught typical headers
// (PjCoro::hdr_prime()), which cost an archive's start 3.5 ms (its
// pages) and made other bytes' archives larger (the 21 small files of
// text and binaries 5 to 18 bytes each)
static bool pj_has_jpeg(const u8* p, size_t n) {
  static const char* const sig[] = {"\xFF\xD8\xFF", "/9j/", "_9j_", "\\/9j\\/", "ffd8ff", "FFD8FF"};
  for (const char* s : sig)
    if (holds(p, n, s, strlen(s))) return true;
  for (const u8 *q = p, *e = p + n; (q = (const u8*)memchr(q, 's', (size_t)(e - q))); q++)
    if (pj_a85_at(p, n, (size_t)(q - p))) return true;
  for (const u8 *q = p, *e = p + n; (q = (const u8*)memchr(q, '0', (size_t)(e - q))); q++)
    if (q + 1 < e && q[1] == 'x' && pj_carr_at(p, n, (size_t)(q - p))) return true;
  return false;
}

// (version 34) whether p's n bytes hold an ICC profile ('acsp' at its
// offset 36) that is not one of iccdict.inc's (of its size, the same from
// its tag table on)
static bool icc_unknown(const u8* p, size_t n) {
  for (size_t i = 36; n >= 4 && i <= n - 4; i++) {
    const u8* q = (const u8*)memchr(p + i, 'a', n - 3 - i);
    if (!q) return false;
    i = (size_t)(q - p);
    if (memcmp(q, "acsp", 4)) continue;
    const u8* s = q - 36;
    const u32 sz = (u32)s[0] << 24 | (u32)s[1] << 16 | (u32)s[2] << 8 | s[3];
    bool known = false;
    for (u32 k = 0; k < kIccKnown31 && !known; k++)
      known = kIccKnown[k].n == sz && sz <= n - (size_t)(s - p) && !memcmp(s + 128, kIccKnown[k].p + 128, sz - 128);
    if (!known) return true;
  }
  return false;
}

// (version 110, PjCoro::ref_find()) an image an image after it may take
// as the kept part: its place in the input (whole: of a segmented input
// too), its length, the hash of its coefficients and steps (ref_hash()),
// of its planes' sizes (sh), its blocks, its size, its frame
// (frame_at()), detail (detail()) and thumbnail (cur_thumb()); version 127,
// the hash of its first row of luma blocks (h0, ref_hash0())
struct PjRef {
  u64 at, len, h, sh, nb, h0;
  i64 q;
  int X, Y, nc, sub, fn;
  u8 f[32];
  i32 t[256];
};

struct PjArgs {
  const char* name;  // the archive's (its errors say it)
  bool verbose;
  u64 size;  // compressing, the input's size (unknown: ~0, the largest tables)
  // (version 79) -r: RAW's bytes, written (compressing) or the run's share
  // of them (decompressing: raw_n of them at raw_in)
  // (those at raw_out handed on as they reach raw_lim, by raw_full(raw_ctx),
  // which leaves it empty; null: all kept there)
  bool raw;
  Buf<u8>* raw_out;
  size_t raw_lim;
  void (*raw_full)(void* ctx);
  void* raw_ctx;
  const u8* raw_in;
  size_t raw_n;
  // (version 110, PjCoro::ref_find()) compressing, the whole input (the
  // run's its size bytes from base on); decompressing, the run's own output,
  // own_read(own_ctx, at, n, to): its n bytes from at on into to, of those
  // it has given the caller (0; 1 if they are not to be had)
  const PjSrc* whole;
  int (*own_read)(void* ctx, u64 at, size_t n, u8* to);
  void* own_ctx;
  // (version 111) a segment's run: where its input starts in the whole
  // input (compressing) or its output in the whole output (decompressing);
  // compressing, the earlier segments' images (ext_n of them at ext, in
  // order: PjCoro::ref_at()), or (scan) the run made only to find its own,
  // into scan_out (PjCoro::ref_scan()); decompressing, the earlier
  // segments' output, seg_read(seg_ctx, at, n, to): its n bytes from at on
  // into to, once those segments have made them (0; 1 if they failed, 2 if
  // they ran short of memory beside others)
  u64 base;
  const PjRef* ext;
  size_t ext_n;
  bool scan;
  Buf<PjRef>* scan_out;
  int (*seg_read)(void* ctx, u64 at, size_t n, u8* to);
  void* seg_ctx;
  // (version 117) compressing, the trials' choices (PjCoro::vc_out()), for
  // the caller to put after the archive's first six bytes
  Buf<u8>* vco;
  // compressing, the segments' starts, nsegb + 1 of them (the input's end
  // last; PjCoro::ref_av())
  const u64* segb;
  size_t nsegb;
  // the run's progress, for pjpg.cpp's progress line (null: none)
  PjProg* prog;
  void Init() {
    name = "";
    verbose = false;
    size = ~(u64)0;
    raw = false, raw_out = nullptr, raw_in = nullptr, raw_n = 0;
    raw_lim = ~(size_t)0, raw_full = nullptr, raw_ctx = nullptr;
    whole = nullptr, own_read = nullptr, own_ctx = nullptr;
    base = 0, ext = nullptr, ext_n = 0, scan = false, scan_out = nullptr, seg_read = nullptr, seg_ctx = nullptr;
    vco = nullptr, segb = nullptr, nsegb = 0;
    prog = nullptr;
  }
};

// a parser object, on pages of its own (it has constructors, from cinfo)
static pjpg* parser_new() {
  void* m = tc_map(sizeof(pjpg), "a parser");
  pjpg* p = new (m) pjpg;
  return p;
}
static void parser_free(pjpg* p) {
  if (!p) return;
  p->cap_free();
  free(p->slog);
  free(p->spans);
  p->slog = nullptr, p->spans = nullptr;
  tc_unmap(p, sizeof(pjpg));
}
// ready to parse from its start, as an archive of version ver reads it
static void parser_reset(pjpg* p, uint entropy, int ver) {
  p->coro_init();
  p->sub = nullptr;
  p->level = 0;
  p->stream_base = 0;
  p->f_quiet = 1;
  p->f_stop_at_eoi = 1;
  p->f_bail_on_err = 1;
  p->f_check_scans = 0;
  p->f_stop_at_soi2 = 1;
  p->f_thumb_spans = 0;
  p->f_entropy = entropy;
  p->f_capture = entropy == 1;
  p->f_cut = entropy == 1;
  p->w_cut = 0, p->w_zm = 0;
  p->saw_SOI = 0, p->saw_SOF = 0, p->eoi_reached = 0, p->err_code = 0, p->fatal_code = 0, p->f_exif_soft = ver >= 113;
  p->dnl_hint = 0;
  p->jl_cs = 0, p->jl_low = 0;
  p->f_rix = 0, p->rix_n = 0;
  p->gp = nullptr, p->n_gp = 0, p->gp_i = 0, p->t_src = nullptr, p->t_len = 0;
  p->w_gp = nullptr, p->w_ngp = 0;
  for (uint& o : p->dh_off) o = ~0u;
}

// The lines a DNL segment gives an image whose frame declares 0 (version
// 20): its markers walked from its SOI to its first scan, past that scan's
// data (none in a header blob), to the segment after it, which must be a
// DNL; 0 if the frame declares its lines, the segment is another, or p[0,
// n) ends first (then more)
static uint dnl_walk(const u8* p, size_t n, bool& more) {
  more = false;
  if (n < 2 || p[0] != 0xFF || p[1] != 0xD8) return 0;
  size_t i = 2;
  bool zero = false;  // (a frame of 0 lines seen)
  for (;;) {
    if (i + 4 > n) return more = true, 0;
    if (p[i] != 0xFF) return 0;
    const int m = p[i + 1];
    if (m == 0xFF) {  // (a fill byte)
      i++;
      continue;
    }
    if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
      i += 2;
      continue;
    }
    if (m == 0xD8 || m == 0xD9) return 0;
    const size_t len = (size_t)p[i + 2] << 8 | p[i + 3];
    if (len < 2) return 0;
    if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
      if (zero || len < 8) return 0;
      if (i + 7 > n) return more = true, 0;
      if (p[i + 5] || p[i + 6]) return 0;
      zero = true;
    }
    if (m == 0xDA) {
      if (!zero) return 0;
      size_t j = i + 2 + len;
      for (;;) {  // the scan's data: to a marker not RST
        if (j + 2 > n) return more = true, 0;
        const u8* q = (const u8*)memchr(p + j, 0xFF, n - j);
        if (!q) return more = true, 0;
        j = (size_t)(q - p);
        if (j + 2 > n) return more = true, 0;
        const int c = p[j + 1];
        if (c == 0xFF) j++;
        else if (c == 0 || (c >= 0xD0 && c <= 0xD7)) j += 2;
        else break;
      }
      if (j + 6 > n) return more = true, 0;
      if (p[j + 1] != 0xDC || p[j + 2] || p[j + 3] != 4) return 0;
      return (uint)p[j + 4] << 8 | p[j + 5];
    }
    i += 2 + len;
  }
}

// p parses the n bytes at b, an image, as an archive of version ver reads
// it: its PJPG_QUIT or PJPG_ERR; dry, where given: whether it asked for
// more than they are
static uint parser_run(pjpg* p, const u8* b, size_t n, int ver, bool* dry = nullptr) {
  parser_reset(p, 1, ver);
  bool more;
  p->dnl_hint = dnl_walk(b, n, more);
  if (dry) *dry = more;
  p->f_noleft = 0;
  p->f_rix = 1;
  p->t_src = b, p->t_len = n;
  size_t fp = 0;
  for (;;) {
    uint r = p->coro_call(p);
    if (r != 1) return r;
    const size_t k = Min(n - fp, (size_t)1 << 20);
    if (!k) p->f_quit = 1;
    if (!k && dry) *dry = true;
    p->feed((u8*)b + fp, (uint)k);  // (the parser reads it alone)
    fp += k;
  }
}

// What the coefficient model needs of a frame, from a walk of its header
// blob (both directions alike): the components' planes and which of their
// blocks the scans cover, the quantization tables.
struct JInfo {
  int nc;
  int maxh, maxv;
  int hs[4], vs[4];  // sampling factors
  int pw[4], ph[4];  // planes, blocks (whole MCUs)
  int bw[4], bh[4];  // blocks covering the image
  bool dc_coded[4], ac_coded[4], dc_int[4], ac_int[4];
  bool q_set[4];
  int q[4][64];  // natural order, at least 1
  // the slot of the table each component's first scan found (-1: none
  // possible) and whether the image defined it (version 6: if not, the
  // archive may give it, PjCoro::code_qt())
  int qn[4];
  bool qdef[4];
  int nscans;
  // per component and coefficient (natural order), the scans' last point
  // transform Al: a progressive image whose refinement scans are missing has
  // every value of that coefficient a multiple of 2^sh (PLAN.md 14, M8)
  u8 sh[4][64];
  bool shifted;  // some sh above 0
  // a cut image (version 3): its last scan, interleaved or not, stopped
  // after cut_mcus MCUs (coded before the coefficients; walk_info() keeps
  // it); cut_dc, cut_ac the components whose DC, AC no scan before it
  // covered (j_cut_mcu()); of a lossless image (version 4), cut_dc the
  // components of the cut scan (ll_reach())
  bool cut, cut_inter;
  bool cut_dc[4], cut_ac[4];
  u64 cut_mcus;
  // version 22, an image with gaps: per component, a byte a block (as
  // stored), 1 where no scan reached it (PjCoro::gap_dead()); null none
  const u8* gdead[4];
  // a lossless image (version 4): its precision; per component whether a
  // scan codes it, that scan's predictor and point transform. Its planes
  // hold a sample (16 bits) per data unit, its scan's extent bw x bh
  bool lossless;
  bool jls;  // version 10: a JPEG-LS image (T.87), lossless too
  int prec;
  bool ll_coded[4];
  u8 llsel[4], llpt[4];  // (of a JPEG-LS image llsel its scan's NEAR)
  // version 18: of a JPEG-LS image per component its scan's interleave mode
  // and parameters (jls.inc's jl_params(): MAXVAL, T1, T2, T3, RESET; the
  // MAXVAL of RANGE, the clamp a mask), and whether one is near-lossless
  // (NEAR above 0: JModel::code_ll_group())
  u8 lsilv[4];
  int lsp[4][7];
  bool lsnear;
  // version 76: an LSE's MAXVAL below 2^P - 1 (lslow), coded as CharLS
  // codes it (lscs, kCtlLsCs: jls.inc's jl_cs)
  bool lslow, lscs;
  u32 lsri[4];   // version 73: its scan's restart interval, in lines (0: none)
  bool stitch;   // a part may continue earlier ones (JModel::stitch_open()): not one coded transposed
  int X, Y;      // the image's size
  bool tr;       // version 19: the image coded transposed (PjCoro::code_tr(); version 20: a cut one too)
  // the image kept for the next (version 8): 1 as it is, the next one with
  // its frame; 2 (version 9) its pixels, reduced 2^ks times, the next one
  // of another size (compressing: nx x ny, PjCoro::next_form()) or a
  // nested one smaller
  int keep, ks, nx, ny;
  // whether block (bx, by) of component c has no DC, no AC: past the cut
  bool cut_dead(int c, int bx, int by, bool ac) const {
    if (!cut || !(ac ? cut_ac[c] : cut_dc[c])) return false;
    return j_cut_mcu(cut_inter, hs[c], vs[c], hs[c] ? pw[c] / hs[c] : 0, bw[c], bx, by) >= cut_mcus;
  }
  // how many blocks of component c some scan reached (sizes the model's
  // tables): of a cut image's component that no scan before the cut one
  // covered, the cut scan's
  u64 reached(int c) const {
    u64 n = (u64)pw[c] * (u64)ph[c];
    if (!cut || (dc_coded[c] && !cut_dc[c]) || (ac_coded[c] && !cut_ac[c])) return n;
    u64 k = cut_inter ? cut_mcus * (u64)(hs[c] * vs[c]) : cut_mcus;
    return k < n ? k : n;
  }
  // the samples of row y of component c a lossless image's scans reached
  // (bw[c], or of a cut scan's component those of its whole MCUs, as
  // entropy.inc's ll_reach())
  int ll_reach(int c, int y) const {
    if (!cut || !cut_dc[c]) return bw[c];
    const int H = cut_inter ? hs[c] : 1, V = cut_inter ? vs[c] : 1, mx = bw[c] / H;
    if (mx < 1) return 0;
    const u64 r = (u64)(y / V), full = cut_mcus / (u64)mx;
    return r < full ? bw[c] : r > full ? 0 : (int)(cut_mcus % (u64)mx) * H;
  }
  // the rows of component c in which ll_reach() is not 0 (those below are
  // zero: the compressor's looks over the samples need not read them)
  int ll_rows(int c) const {
    if (!cut || !cut_dc[c]) return bh[c];
    const int H = cut_inter ? hs[c] : 1, V = cut_inter ? vs[c] : 1, mx = bw[c] / H;
    if (mx < 1) return 0;
    const u64 r = (cut_mcus / (u64)mx + (cut_mcus % (u64)mx ? 1 : 0)) * (u64)V;
    return r < (u64)bh[c] ? (int)r : bh[c];
  }
  // the blocks coded of component c: DC, AC
  int dc_w(int c) const { return dc_int[c] ? pw[c] : bw[c]; }
  int dc_h(int c) const { return dc_int[c] ? ph[c] : bh[c]; }
  int ac_w(int c) const { return ac_int[c] ? pw[c] : bw[c]; }
  int ac_h(int c) const { return ac_int[c] ? ph[c] : bh[c]; }
};

// The modes of the scan writer's host (jwrite.inc)
enum { kHostVerify, kHostCode, kHostRestore };

template <int f_DEC, class LV>
struct PjCoro : JModel<f_DEC, LV> {
  static constexpr int ENC = f_DEC == 0;
  PjArgs args;
  int status;
  Crc32 crcs;
  u32 crc;
  pjpg* jp;  // the compressor's: parses a candidate image
  pjpg* jq;  // walks a header blob
  Buf<u8> src;   // compressing: the input from file offset src_off
  u64 src_off;
  bool in_eof;
  Buf<u8> ib;    // what jp is fed from
  Buf<u8> blob;  // a header blob
  Buf<short> planes[4];  // decompressing: the coefficient planes
  static constexpr size_t kPlaneFresh = (size_t)1 << 23;  // a plane of this many coefficients (16 MB) or more taken afresh for each part, decode_head()
  JInfo ji;
  // the blob's segment classes (bin's sect and pos)
  int bt_st, bt_sect, bt_pos;
  u32 bt_left;
  // the tables of a DHT or DQT payload: where the next one starts, and while
  // a DHT table's 16 counts go by, their sum
  u32 tb_at, tb_sum;
  bool tb_cnt;
  u32 bt_scan;  // the SOS markers so far: a table defined here serves scan bt_scan
  u32 bt_mark;  // the marker of the segment the blob is in
  // (version 26) the blob's frame (a DCT one's SOF): its components (0: none
  // yet, or more than 4, or a scan header of it not libjpeg's), progressive,
  // and the components' ids
  u8 sf_n, sf_prog, sf_id[4];
  // (version 97) the frame's largest sampling factors (sf_mh, sf_mv); each
  // component's DC table in the last jpegli scan header with it (sj_td,
  // 0xFF none yet)
  u8 sf_mh, sf_mv, sj_td[4];
  // (version 28) an ICC profile in the blob's APP2 segments (ICC_PROFILE
  // chunks): its bytes so far (icc), the compressor's whole profile (icf);
  // icc_x -1 none yet, 0 coded as bytes, 1 read (its values as residuals
  // once icc_f is 1, coded at its first values: icc_ok, the compressor's
  // choice), 2 done; icc_m: this APP2 payload opens with the chunks'
  // signature; its size
  // (header) and its tag table's end (0: no elements); the tags' data
  // (offset << 32 | length) from the table's end on, sorted, and the next;
  // the element in hand (its start, its end: 0 none), its runs of values
  // and the one in hand; the value's prediction; the decompressor's 16-bit
  // value in hand: its high byte's place and residual byte; a
  // lutAtoB's or lutBtoA's parts still ahead (icc_mab: the element is one)
  struct IccRun {
    u32 at, end, n, ni, no;  // its bytes; a curve's entries (n), a table's inputs, outputs
    u8 g[4], w, clut;        // a table's grid points along its four fastest axes; bytes a value; a table (1) or curves (0)
  };
  struct IccSub {
    u32 at, left;  // where it starts; its curves left (0: the grid)
  };
  Buf<u8> icc, icf;
  const u8* icc_kd;  // (version 30) the known profile its bytes are coded against (none: null),
  bool icc_ke;       // whether they are all its, and the bytes of the ICC_PROFILE signature
  u32 icc_sg;        // still to come (named: kCtlIccSig)
  u32 icc_md;        // (version 33) the ID's bytes still to come as 0s (icc_idf()), and where
  size_t icc_mp;     // in the blob the ID starts (none: ~0) until the profile is whole
  Buf<u64> icc_tags;
  int icc_x, icc_f, icc_ok, icc_nr, icc_ri;
  bool icc_m;
  u32 icc_sz, icc_te, icc_es, icc_el, icc_pi;
  size_t icc_k;
  i64 icc_pv;
  u8 icc_ph;
  IccRun icc_r[3];
  IccSub icc_s[4];
  u32 icc_ns;
  bool icc_mab;
  Buf<u16> icc_ce;      // a grid's predictors' errors at its last values (icc_cr
  u32 icc_cr;           // of them, a ring) and their predictions of the value
  i64 icc_gp[38];       // being coded
  // (version 61) a profile's 16-bit grids so far (up to kIccGrids), and the
  // first byte of the one the grid being coded takes its predictors'
  // residuals from (the last before it of its shape; 0 none)
  struct IccGrid {
    u32 at, n, ni, no, cls;  // cls: its element's tag's signature less its last byte ('A2B', 'B2A', 'gam', ...)
    u8 g[4];
  };
  IccGrid icc_gl[kIccGrids];
  u32 icc_ng, icc_rf;
  u32 icc_cp;  // (version 61) the first byte of a grid that is icc_rf's exactly (its bytes known), or 0
  u32 icc_en, icc_cen;  // the value's error energy; a curve's, decaying
  i64 icc_pp;           // a curve's prediction of the value before
  // libjpeg's optimal Huffman tables (jstd_optimal()): compressing, those of
  // the source's scans (found by the verify walk); restoring, the tables the
  // blob holds placeholders of, made when their scan's symbols are counted
  // (m, version 97: jpegli's for the symbols of all the scans the table
  // serves, made when every scan's are counted; optf both sides')
  struct OptTab {
    u32 scan;
    u16 n;
    u8 tc, th;
    u8 b[16 + 256];
  };
  struct OptFix {
    u32 scan, off;
    u16 n;
    u8 tc, th, m;
  };
  Buf<OptTab> optt;
  Buf<OptFix> optf;
  // (version 97) the symbols counted for each of the image's tables (by the
  // blob offset of its counts, off; its slot, class * 4 + slot) in the
  // scans that took it, verifying and, if the blob names one as jpegli's,
  // restoring (dha_add()); dha_cur: the entry of each slot's last table
  // (~0u none), and kDhaMax the entries, at most
  struct DhAcc {
    u32 off, slot;
    u32 f[256];
  };
  static constexpr u32 kDhaMax = 1024;
  Buf<DhAcc> dha;
  u32 dha_cur[8];
  Buf<u32> fq;   // a scan's symbol counts, [class][table][symbol]
  Buf<u8> elog;  // restoring: a scan's end-of-band decisions, from its first pass (version 97: every scan's, walking twice)
  Buf<u32> wsc;  // (version 97) walking twice: each scan's restart interval and way of ending blocks, from the first walk
  // (compressor only) what the last verify walk's scans asked of the side
  // log, for the code walk to code without writing them again (wv_scan()):
  // its events (t 0: an end-of-band decision, a its rule; 1: a padding
  // bits; 2: fill bytes before a restart marker; 3: the scan's tail), each
  // at log entry li and the source's byte si; each scan's events e0..e1
  // and where its log and source end. wv_ok: they are the walk's, which
  // took no gap and wrote Huffman-coded DCT scans only, of the part wv_sp
  // (wv_sn bytes), parse wv_jp
  struct WvEv {
    u32 t, a, li;
    size_t si;
  };
  struct WvScan {
    u32 e0, e1, li;
    size_t si;
  };
  Buf<WvEv> wv_ev;
  Buf<WvScan> wv_sc;
  bool wv_ok, wv_bad;
  const u8* wv_sp;
  size_t wv_sn;
  const pjpg* wv_jp;
  INLINE void wv_add(u32 t, u32 a, u32 li, size_t si) {
    WvEv e;
    e.t = t, e.a = a, e.li = li, e.si = si;
    wv_ev.push_back(e);
  }
  // Nested images (thumbnails): the holes of an image's blob, where it does
  // not code their bytes (at, in the blob; len; compressing, from: where in
  // the image, and lim: the input's end for its parse, from there; cut: its
  // segment's end cuts its image short, version 47). The next is hole_i;
  // nest_ok: the blob coded may have holes. (Version 62) a hole whose
  // image goes on in the APPn segments after its own, a JUMBF box's or a
  // FlashPix stream's: len its first piece's, to its segment's end; tot the
  // image's length; its pieces after the first npieces[r0] on, nr of them,
  // each past kh bytes of its segment (its header); compressing, the image
  // gathered (nest_g, from) and its frame (gf, of gfn bytes)
  // (Version 63) b64: its bytes base64 text of the form form (tx_encode()),
  // from the '/' at at; tot the text's length, lim the image's; its image
  // compressing in nest_g as a gathered one's
  struct Hole {
    size_t at, len, from, lim;
    bool cut;
    size_t tot;
    u32 r0, nr, kh;
    int gfn;
    u8 gf[32];
    bool b64;
    u64 form;
  };
  struct NPiece {
    size_t at, len;
  };
  Buf<NPiece> npieces;
  Buf<u8> nest_g, nest_t, nest_t2;  // (nest_t, nest_t2: version 63's text, gathered and made again)
  // (version 62) in code_blob(): the hole whose image goes on in the next
  // segment (nest_ch), nest_cn 1 before that segment's marker (nest_cm), 2
  // in it before its byte nest_ck; its pieces so far (nest_pi)
  u32 nest_cn, nest_ck, nest_cm, nest_pi;
  size_t nest_ch, nest_he;  // (nest_he, version 63: past the last hole's bytes so far)
  static constexpr u32 kNestPieces = 1024;  // (version 62) a nested image's pieces after its first, at most
  static constexpr size_t kMaxNest = 16;  // nested images, at most, of an image
  static constexpr int kDmgTries = 4;     // a damaged image's parses cut short, at most
  static constexpr size_t kDsyRaw = 512;   // the bytes a gap that realigns a scan out of step (rs_desync()) may leave as they are beyond the cut's
  static constexpr int kGapTries = 16;    // a damaged image's parses with gaps, at most
  static constexpr int kGapDrops = 4;     // (version 24) gaps tried without at the end, at most
  static constexpr u32 kGapBack = 4;      // a resynchronising gap moved back to a failure this many MCUs before it, at most
  static constexpr u32 kRsWin = 64;       // (version 24) a refinement scan's damaged gap: the blocks after its first it may resume at
  static constexpr size_t kGapMargin = 24;  // the bytes gaps leave as they are fewer than a cut's by, at least, and an eighth of the cut's (their fields cost more, and the planes they leave holes in code worse than a cut's dead blocks)
  static constexpr size_t kQtAhead = (size_t)32 << 20;
  Buf<Hole> holes;
  size_t hole_i;
  bool nest_ok;
  bool cut_part;  // the image is cut short (kPartJpegCut; a nested one by its segment's end, version 47)
  int keep_part;             // decompressing: the image is kept (kPartJpegKept 1, version 8; kPartJpegKeptS 2, version 9)
  int arc_ver;               // the archive's version (compressing kVersion)
  Buf<u8> vcb_;              // (version 117) decompressing, the trials' choices (vc_in())
  // Compressing a damaged image (its scan's data decodes to coefficients
  // that do not write it again, or ends early): parse_candidate() sees the
  // input end at plim (from the candidate's start; 0: its own end), so the
  // image becomes one cut short before the damage, the rest raw bytes.
  // dmg_at: where verify_jpeg() found the damage (0: none), w_bad_at: where
  // the verify walk's scan first differed from the source
  size_t plim, dmg_at, w_bad_at;
  size_t dmg_cut;      // damaged(): the cut its image verified with (plim), 0 if none
  size_t soi2;         // verify_jpeg(): where the parse stopped at a second image's SOI, 0 if not
  // Gaps (version 22): a damaged image's stretches of scan data kept as
  // they are, the rest of it recoded (gap_search()): the image's (a nested
  // image's in gaps2), in order. Compressing, the capture (jp) fills in
  // their ends; the verify walk where it first failed (w_bad_k the scan,
  // w_bad_m its MCU), verify_jpeg() where the image went bad if it can tell
  // (gf_ok: in scan gf_k, MCU gf_m), the verify walk the bytes left as they
  // are (gap_raw in gaps, tail_raw in tails)
  Buf<pjpg::pj_gap> gaps;
  bool gaps_next;     // decompressing: a kPartGaps part came before this one
  Buf<u32> scm;  // walk_info(): each scan's components (bits 0-3), interleaved (bit 4), Ss (8-13), Se (16-21), Ah (24-27), a gap's resynchronising (28)
  Buf<u8> gdead[4];    // gap_dead()'s
  Buf<u64> gband[4];   // gap_deps(): each block's coefficients a gap left out
  Buf<u8> gmcu;        // (and a scan's MCUs in a gap)
  Buf<u8> gneed;       // (and those to add gaps at)
  Buf<pjpg::pj_gap> gsave;  // gap_search(): the gaps before gap_deps() added to them
  Buf<pjpg::pj_gap> gplain; // damaged(): the image's as it is (without the data left over test)
  u32 w_bad_k, w_bad_m, gf_k, gf_m, gf_ri, gf_cut;  // (gf_ri: the scan's restart interval; gf_cut: its MCUs, cut, else ~0)
  bool gf_ok, gf_rs, gf_dsy;  // (gf_rs: a gap in the scan may resynchronise, version 23; gf_dsy: gf_m is where its data went out of step, rs_desync())
  bool gf_left, noleft;  // (gf_left: gf_dsy a progressive scan's, a guess from its blocks: rs_acdsy() or rs_refcause(); noleft: parse_candidate() without those guesses)
  u32 gf_fl;             // (gf_dsy) the block a gap at gf_m resumes at the earliest (rs_acdsy()'s floor), else 0
  size_t gf_at;       // where the verify walk's output first differed (0: the decoder failed)
  size_t gap_raw, tail_raw;
  // Quantization tables an image uses without defining them (version 6):
  // qa the last the archive gave for each slot (both sides); compressing,
  // qs those of the latest tables-only stream (T.81 B.5: SOI, tables, EOI)
  // in the input before the image, else of the first one after it within
  // kQtAhead bytes (TIFF's strips, whose tables its JPEGTables holds, often
  // after them), qs_to how far (in the file) that search has looked, part_s
  // the image's start
  int qa[4][64], qs[4][64];
  bool qa_ok[4], qs_ok[4];
  u64 qs_to;
  size_t part_s;
  Buf<u8>* sink;  // decompressing a nested image or a text's bytes: where the output goes
  size_t sink_lim;  // (the bytes it takes, at most)
  // JPEG images inside text (version 13, kPartText, tx_scan()): the text's bytes
  // (tx_bytes), the parts of which are coded in its place (tx_in;
  // tx_said: its part begun), its form (tx_form: tx_encode())
  Buf<u8> tx_bytes, tx_text;
  Buf<u8> rb;  // decompressing: a raw part's bytes
  bool tx_in, tx_said;
  u64 tx_form;
  size_t tx_raw, tx_k;  // compressing: the raw bytes before the text, src[tx_raw, tx_k), not yet coded
  size_t tx_lead;       // compressing: its bytes before its first image, raw (tx_head())
  bool tx_gen;          // compressing: tx_find() found a block of base64 (whatever its bytes start with)
  size_t tx_http;       // compressing: tx_find() found an HTTP chunk's (version 114): the length of its line (0: none)
  Buf<u32> tx_chunks;   // (version 114) an HTTP text's chunks' lengths
  u64 tx_gen_to;        // compressing: no block of base64 starts before (in the file; or one tried there and not taken)
  u64 tf_from, tf_b, tf_r;  // compressing: in the file, the first text of an image's from tf_from on is at tf_r (tf_b: none before it)
  u64 ff_from, ff_at;   // compressing: in the file, no FF D8 FF in [ff_from, ff_at)
  u64 rj_to;            // compressing: in the file, the end of the bytes a candidate rejected parsed, looked at again
  size_t tx_T;          // compressing: the text's length (tx_try())
  Buf<u8> nf_buf;       // compressing: base64 decoded to find the next image (next_form())
  u8 nf_g[32], kp_f[32];  // compressing: the next image's frame (next_form()), the kept one's
  int nf_m, kp_fn;      // (their lengths, 0 if none)
  i64 kp_q;             // compressing: the kept image's detail (detail()), its components
  int kp_sub, kp_nc;
  i32 kp_t[256], cu_t[256];  // compressing: the kept image's thumbnail, this one's (thumb())
  bool cu_tv;                // (whether cu_t is made)
  // (version 127: whether some of its luma's blocks no scan reached, past a
  // cut or in a gap, and cu_t's cells such blocks are under half of)
  bool cu_d;
  u8 cu_m[256];
  // A nested image's coding (version 90: also one inside a nested image,
  // to kNestDepth deep): nest_d the depth of the image coded (0: a part's).
  // Entering a nested one (nest_in()), the state of the image it is inside
  // goes into nlv[nest_d], the state nlv[nest_d] kept (its buffers) comes
  // out; leaving it (nest_out()), back: compressing, the parse (jp); the
  // blob, ji, optt, optf, dha, gaps, scm, the planes, cut_part, holes and
  // npieces. Decompressing, nbuf[nest_d]: the nested image's output.
  static constexpr int kNestDepth = 8;
  struct NestLv {
    pjpg* jp;
    Buf<u8> blob;
    Buf<OptTab> optt;
    Buf<OptFix> optf;
    Buf<DhAcc> dha;
    Buf<short> planes[4];
    JInfo ji;
    Buf<pjpg::pj_gap> gaps;
    Buf<u32> scm;
    bool cut_part;
    Buf<Hole> holes;
    Buf<NPiece> npieces;
  };
  NestLv nlv[kNestDepth];
  Buf<u8> nbuf[kNestDepth];
  int nest_d;
  // statistics (-v)
  u64 st_jpeg, st_jpeg_bytes, st_raw_bytes, st_rejected, st_nested, st_cut, st_text, st_gaps, st_gap_bytes;
  u64 st_flat;  // (version 126: of st_raw_bytes, those as they are)
  u32 fl_c[256];  // (flat_ok()'s)
  u64 fl_m[1024];
  size_t raw_at;  // (version 79, -r) RAW's bytes so far, written or read
  bool seg_icc;   // (-r) an APP2 segment's: it opens with the ICC signature (its bytes coded)
  // version 110 (ref_find()): compressing, the run's images an image after
  // them may take as the kept part, the latest kRefN (refs a ring of them,
  // ref_n there, the next at ref_w); decompressing, the bytes of such an
  // image; jr parses it again, ref_keep(), the state it changes saved
  // meanwhile in ji_sv, rblob and rscm; ref_nb its blocks (the
  // decompressor's check of the image after it)
  typedef PjRef RefEnt;
  Buf<RefEnt> refs;
  size_t ref_n, ref_w;
  u64 ref_nb;
  Buf<u8> refb, rblob;
  Buf<u32> rscm;
  pjpg *jr, *rp0;
  bool rc0;
  JInfo ji_sv;
  u64 st_refs;
  // (version 114) the bytes of the texts coded so far, both ways (ts_add()):
  // the latest kTsMax at most, from place ts_lo on in all of them; an image
  // in a text one of refs at kTsBase + its place there (ref_ptr())
  Buf<u8> ts;
  u64 ts_lo;
  u64 tx_at;  // compressing: the text's place in the whole input (tx_try())
  // (compressing, with the progress line's counters) a candidate image at
  // the input's top level: its extent the part's (try_jpeg())
  bool pg_top;

  uint32_t Init(const PjArgs* a) {
    this->coro_init();
    JModel<f_DEC, LV>::Init();
    args = *a;
    this->pg_ = args.scan ? nullptr : args.prog, pg_top = false;
    this->rawm_ = args.raw;
    raw_at = 0, seg_icc = false;
    status = 1;
    crcs.Init();
    crc = 0;
    jp = jq = jr = nullptr;
    refs.Init(), refb.Init(), rblob.Init(), rscm.Init(), st_refs = ref_nb = 0, ref_n = ref_w = 0;
    ts.Init(), ts_lo = 0, tx_at = 0;
    src.Init(), ib.Init(), blob.Init();
    optt.Init(), optf.Init(), fq.Init(), elog.Init(), dha.Init(), wsc.Init();
    for (Buf<u8>& w : wsb) w.Init();
    for (Buf<u64>& w : wse) w.Init();
    wso.Init(), wsq.Init(), wpc.Init(), wpv.Init(), wpb.Init(), wpn = wpi = wpk = wpe = 0;
    wv_ev.Init(), wv_sc.Init(), wv_ok = wv_bad = false, wv_sp = nullptr, wv_sn = 0, wv_jp = nullptr;
    holes.Init(), npieces.Init(), nest_g.Init(), nest_t.Init(), nest_t2.Init();
    gaps.Init(), scm.Init(), gmcu.Init(), gneed.Init(), gsave.Init(), gplain.Init();
    for (auto& g : gdead) g.Init();
    for (auto& g : gband) g.Init();
    gaps_next = false;
    w_bad_k = w_bad_m = gf_k = gf_m = gf_ri = gf_cut = 0, gf_ok = false, gf_left = noleft = false, gap_raw = tail_raw = 0;
    hole_i = 0, nest_ok = false, sink = nullptr, sink_lim = 0, nest_cn = nest_ck = nest_cm = nest_pi = 0, nest_ch = 0;
    tx_bytes.Init(), tx_text.Init(), rb.Init(), tx_chunks.Init(), vcb_.Init();
    icc.Init(), icf.Init(), icc_tags.Init(), icc_ce.Init();
    tx_in = tx_said = false, tx_form = 0, tx_raw = tx_k = 0, tx_lead = 0, tx_gen = false, tx_gen_to = 0, tx_http = 0;
    tf_from = tf_b = tf_r = 0, ff_from = ff_at = rj_to = 0, tx_T = 0, nf_m = kp_fn = 0, kp_q = 0, kp_sub = kp_nc = 0;
    nf_buf.Init();
    cut_part = false, keep_part = 0, nest_d = 0, arc_ver = kVersion;
    plim = dmg_at = w_bad_at = dmg_cut = soi2 = 0;
    for (int t = 0; t < 4; t++) qa_ok[t] = qs_ok[t] = false;
    qs_to = 0, part_s = 0;
    for (auto& p : planes) p.Init();
    for (auto& v : nlv) {
      v.jp = nullptr, v.cut_part = false;
      v.blob.Init(), v.optt.Init(), v.optf.Init(), v.dha.Init(), v.gaps.Init(), v.scm.Init(), v.holes.Init(), v.npieces.Init();
      for (auto& p : v.planes) p.Init();
    }
    for (auto& b : nbuf) b.Init();
    src_off = 0;
    in_eof = false;
    st_jpeg = st_jpeg_bytes = st_raw_bytes = st_rejected = st_nested = st_cut = st_text = st_gaps = st_gap_bytes = 0;
    st_flat = 0;
    return 0;
  }
  void Quit() {
    this->cw_stop();  // (a split part's chroma thread, before what it reads goes)
    parser_free(jp), parser_free(jq), parser_free(jr);
    jp = jq = jr = nullptr;
    refs.Quit(), refb.Quit(), rblob.Quit(), rscm.Quit(), ts.Quit();
    src.Quit(), ib.Quit(), blob.Quit();
    optt.Quit(), optf.Quit(), fq.Quit(), elog.Quit(), dha.Quit(), wsc.Quit();
    for (Buf<u8>& w : wsb) w.Quit();
    for (Buf<u64>& w : wse) w.Quit();
    wso.Quit(), wsq.Quit(), wpc.Quit(), wpv.Quit(), wpb.Quit();
    wv_ev.Quit(), wv_sc.Quit();
    holes.Quit(), npieces.Quit(), nest_g.Quit(), nest_t.Quit(), nest_t2.Quit();
    gaps.Quit(), scm.Quit(), gmcu.Quit(), gneed.Quit(), gsave.Quit(), gplain.Quit();
    for (auto& g : gdead) g.Quit();
    for (auto& g : gband) g.Quit();
    tx_bytes.Quit(), tx_text.Quit(), rb.Quit(), nf_buf.Quit(), tx_chunks.Quit(), vcb_.Quit();
    icc.Quit(), icf.Quit(), icc_tags.Quit(), icc_ce.Quit();
    for (auto& v : nlv) {
      parser_free(v.jp), v.jp = nullptr;
      v.blob.Quit(), v.optt.Quit(), v.optf.Quit(), v.dha.Quit(), v.gaps.Quit(), v.scm.Quit(), v.holes.Quit(), v.npieces.Quit();
      for (auto& p : v.planes) p.Quit();
    }
    for (auto& b : nbuf) b.Quit();
    for (auto& p : planes) p.Quit();
    JModel<f_DEC, LV>::Quit();
  }

  void do_process() {
    int r;
    this->io_init();
    ErrTrap t;
    if (!setjmp(t.jb)) {
      err_push(t);
      this->run_trap = &t;
      r = run(IntTag<f_DEC>());
      err_pop(t);
    } else {
      r = 1;
      this->set_note("pjpg: %s: %s", args.name, t.why);
    }
    this->run_trap = nullptr;
    Quit();
    status = r;
    for (;;) yield(static_cast<Coroutine*>(this), r ? kYieldFail : kYieldEnd);
  }

  // --- the blob's segment classes (both directions): the class and place
  // of the next byte, from the bytes before it; then the state moved on by it
  void bt_init() {
    bt_st = 0, bt_sect = kSectHdr, bt_pos = 0, bt_left = 0, tb_at = tb_sum = 0, tb_cnt = false, bt_scan = 0, bt_mark = 0;
    sf_n = sf_prog = 0, memset(sf_id, 0, sizeof sf_id);
    sf_mh = sf_mv = 0, memset(sj_td, 0xFF, sizeof sj_td);
  }
  // (version 98) a header byte's place, the byte model's context in place
  // of the byte above (the low 8 bits) and the byte 4 back (the high
  // ones): between segments (where an FF is due), a marker (after the last
  // segment's), a length's two bytes (the segment's marker), a frame
  // header's fields (its first six, then each component's three: the
  // first's, the second's, the others'), the first 14 bytes of an APP0, a
  // DRI's, a scan header's coded, a table's first byte; -1 where it has
  // none (the bytes of APPn and COM payloads, tables)
  int hdr_sc() const {
    if (bt_st < 4) return bt_st == 0 ? 0x100 : (bt_st + 1) << 8 | (int)bt_mark;
    const u32 m = bt_mark, p = (u32)bt_pos;
    if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return (int)(0x500 | (p < 6 ? p : 6 + Min((p - 6) / 3, 2u) * 3 + (p - 6) % 3));
    if (m == 0xE0) return p < 14 ? (int)(0x600 | p) : -1;
    if (m == 0xDD) return 0x700 | (int)Min(p, 7u);
    if (m == 0xDA) return 0x800 | (int)Min(p, 255u);
    if ((bt_sect == kSectDqt || bt_sect == kSectDht) && (p == 0 || (!tb_cnt && p == tb_at))) return 0x900 | bt_sect;
    return -1;
  }
  // (version 98) the byte model's start, the same on both sides, before
  // the first byte: five typical headers (hp_build()) through it, nothing
  // coded -- the bytes code_blob() codes through it, with their classes
  // and places, and those a name gives (tables, scan headers) as known.
  // The 615 small files 0.31 % smaller (a 1 KB image's header 30 to 40
  // bytes less 10 to 14), the 478 9.6 KB; an archive's start 3.2 M
  // instructions more, 0.3 to 2.7 MB more memory, 3.5 ms (its pages).
  // From version 109 only where the input holds a JPEG (pj_has_jpeg()).
  void hdr_prime() {
    HpBuf h;
    hp_build(h);
    this->tc_dry = true;
    const u64 ts = this->tc_syms[STG_HDR];
    bt_init();
    for (u32 k = 0; k < h.n; k++) {
      const u32 c = h.v[k] & 255;
      if (h.v[k] >> 8) {
        this->byte_known(c);
      } else {
        int sect, pos;
        bt_class(sect, pos);
        const int sc = hdr_sc();
        this->byte(sect, pos, c, sc < 0 ? -1 : sc & 255, sc < 0 ? -1 : sc >> 8);
      }
      tb_head(c);
      bt_next(c);
    }
    bt_init();
    this->bin_settle();
    this->tc_syms[STG_HDR] = ts;
    this->tc_dry = false;
  }
  INLINE void bt_class(int& sect, int& pos) const {
    if (bt_st < 4)
      sect = kSectHdr, pos = bt_st;
    else
      sect = bt_sect, pos = bt_pos < 3 ? bt_pos : 3;
  }
  INLINE void bt_next(u32 c) {
    switch (bt_st) {
      case 0:  // between segments
        if (c == 0xFF) bt_st = 1;
        return;
      case 1:  // after FF: the marker
        if (c == 0xFF) return;
        if (c == 0 || c == 1 || (c >= 0xD0 && c <= 0xD9)) {
          bt_st = 0;
          return;
        }
        if (c == 0xDA) bt_scan++;
        if (c >= 0xC0 && c <= 0xCF && c != 0xC4 && c != 0xC8 && c != 0xCC)  // (a frame: its own components)
          sf_n = 0, memset(sf_id, 0, sizeof sf_id), sf_mh = sf_mv = 0, memset(sj_td, 0xFF, sizeof sj_td);
        bt_mark = c;
        bt_sect = (c >= 0xE0 && c <= 0xEF) || c == 0xFE ? kSectApp : c == 0xDB ? kSectDqt : c == 0xC4 ? kSectDht : kSectHdr;
        bt_st = 2;
        return;
      case 2:
        bt_left = c << 8;
        bt_st = 3;
        return;
      case 3:
        bt_left |= c;
        bt_left = bt_left >= 2 ? bt_left - 2 : 0;
        bt_pos = 0;
        bt_st = bt_left ? 4 : 0;
        return;
      default:  // the payload
        if (bt_mark == 0xC0 || bt_mark == 0xC1 || bt_mark == 0xC2 || bt_mark == 0xC9 || bt_mark == 0xCA) {
          if (bt_pos == 5) sf_n = c <= 4 ? (u8)c : 0, sf_prog = bt_mark == 0xC2 || bt_mark == 0xCA;
          else if (bt_pos >= 6 && (bt_pos - 6) % 3 == 0 && (bt_pos - 6) / 3 < sf_n) sf_id[(bt_pos - 6) / 3] = (u8)c;
          else if (bt_pos >= 7 && (bt_pos - 7) % 3 == 0 && (bt_pos - 7) / 3 < sf_n)
            sf_mh = (u8)Max((u32)sf_mh, c >> 4), sf_mv = (u8)Max((u32)sf_mv, c & 15);
        }
        bt_pos++;
        if (!--bt_left) bt_st = 0;
        return;
    }
  }
  // whether byte c, the next one, starts a table of a DHT or DQT payload
  // (before bt_next(c))
  INLINE bool tb_head(u32 c) {
    if (bt_st != 4 || (bt_sect != kSectDht && bt_sect != kSectDqt)) return false;
    u32 p = (u32)bt_pos;
    if (p == 0) tb_at = 0, tb_cnt = false;
    if (tb_cnt) {  // a DHT table's counts
      tb_sum += c;
      if (p + 1 == tb_at) tb_at += tb_sum, tb_cnt = false;
      return false;
    }
    if (p != tb_at) return false;
    if (bt_sect == kSectDqt)
      tb_at += c >> 4 ? 129 : 65;
    else
      tb_at += 17, tb_sum = 0, tb_cnt = true;
    return true;
  }
  // (version 26) the SOS segment (its length and payload, into p) libjpeg
  // writes as scan k of the blob's frame: of jpeg_simple_progression()'s
  // script for a progressive one (s 0: that for 3 components, YCbCr; s 1:
  // the one for any other), one scan of every component for a sequential
  // one; each component's tables 0 for the first and 1 for the others (r 0)
  // or 0 (r 1), as libjpeg-turbo's write_sos() gives them in the scan (no
  // DC table in a DC refinement scan, arithmetic coded too). Its
  // length, 0 if the script has no scan k
  int sos_std(int s, int r, u32 k, u8* p) const {
    const u32 n = sf_n;
    u32 c0 = 0, cn = n, ss = 0, se = 63, ah = 0, al = 0;  // (the scan: components c0 to cn - 1)
    if (!n) return 0;
    if (!sf_prog) {
      if (k) return 0;
    } else if (s == 0) {
      if (n != 3 || k >= 10) return 0;
      c0 = kSosY[k][0], cn = kSosY[k][1], ss = kSosY[k][2], se = kSosY[k][3], ah = kSosY[k][4] >> 4, al = kSosY[k][4] & 15;
    } else {  // (the DC scan, n AC scans in each of 3 passes, the DC refinement, n AC scans)
      if (k >= 2 + 4 * n) return 0;
      if (k == 0)
        se = 0, al = 1;
      else if (k == 3 * n + 1)
        se = 0, ah = 1;
      else {
        const u32 pass = k <= n ? 0 : k <= 2 * n ? 1 : k <= 3 * n ? 2 : 3;
        c0 = pass < 3 ? k - 1 - pass * n : k - 2 - 3 * n, cn = c0 + 1;
        ss = kSosG[pass][0], se = kSosG[pass][1], ah = kSosG[pass][2] >> 4, al = kSosG[pass][2] & 15;
      }
    }
    const u32 ns = cn - c0, len = 6 + 2 * ns;
    int q = 0;
    p[q++] = (u8)(len >> 8), p[q++] = (u8)len, p[q++] = (u8)ns;
    for (u32 c = c0; c < cn; c++) {
      u32 td = r || !c ? 0 : 1, ta = td;
      if (sf_prog) {
        if (!ss) {
          ta = 0;
          if (ah) td = 0;
        } else
          td = 0;
      }
      p[q++] = sf_id[c], p[q++] = (u8)(td << 4 | ta);
    }
    p[q++] = (u8)ss, p[q++] = (u8)se, p[q++] = (u8)(ah << 4 | al);
    return q;
  }
  // (version 97) the SOS segment jpegli writes as scan k of the blob's frame,
  // by its default script of level lv (2 or 1; a sequential frame's, 0: one
  // scan of every component), but for each component's tables, a byte left
  // 0 at p[4 + 2 * j]: jpegli's DC table of the component and AC table of
  // the scan's context, as it clusters them. Its length, 0 if the script
  // has no scan k; c0 the scan's first component
  int sos_jli(int lv, u32 k, u8* p, u32& c0) const {
    const u32 n = sf_n;
    u32 cn = n, ss = 0, se = 63, a = 0;
    c0 = 0;
    if (!n || (lv == 0) != !sf_prog) return 0;
    if (lv == 0) {
      if (k) return 0;
    } else {
      const u8(*g)[3] = lv == 2 ? kSosJ2 : kSosJ1;
      const u32 np = lv == 2 ? 5 : 3, dc = sf_mh == 1 && sf_mv == 1 ? 1 : n;  // (the DC pass's scans)
      if (k >= dc + (np - 1) * n) return 0;
      u32 pass = 0;
      if (k < dc)
        c0 = dc == 1 ? 0 : k, cn = dc == 1 ? n : k + 1;
      else
        pass = 1 + (k - dc) / n, c0 = (k - dc) % n, cn = c0 + 1;
      ss = g[pass][0], se = g[pass][1], a = g[pass][2];
    }
    const u32 ns = cn - c0, len = 6 + 2 * ns;
    int q = 0;
    p[q++] = (u8)(len >> 8), p[q++] = (u8)len, p[q++] = (u8)ns;
    for (u32 c = c0; c < cn; c++) p[q++] = sf_id[c], p[q++] = 0;
    p[q++] = (u8)ss, p[q++] = (u8)se, p[q++] = (u8)a;
    return q;
  }
  // (version 79) a byte of those -r writes to RAW (route; else, or without
  // -r, coded by bin as byte() codes it): appended to RAW, or the next of
  // the run's share read, and seen by the models as a known byte
  // (sc: hdr_sc()'s, or -1)
  INLINE u32 rbyte(bool route, int sect, int pos, u32 c, int sc = -1) {
    if (!route || !args.raw) return this->byte(sect, pos, c, sc < 0 ? -1 : sc & 255, sc < 0 ? -1 : sc >> 8);
    if (ENC) {
      args.raw_out->push_back((u8)c);
      if (args.raw_out->size() >= args.raw_lim) args.raw_full(args.raw_ctx);
    } else {
      if (raw_at >= args.raw_n) err_raise("corrupt stream: more bytes than its share of RAW (%zu)", args.raw_n);
      c = args.raw_in[raw_at];
    }
    raw_at++;
    this->byte_known(c);
    return c;
  }
  // a byte both sides know: into blob (decompressing) and the segment state
  INLINE void blob_known(size_t i, u32 c) {
    if (!ENC) blob[i] = (u8)c;
    this->byte_known(c);
    tb_head(c);
    bt_next(c);
  }
  // the blob's bytes, coded or decoded (into blob). After the first byte of
  // a DHT or DQT table, ctl says whether the rest is a standard table's
  // (jstd.inc): which of the four Huffman tables, or which quantization
  // table at which quality (16-bit values too, version 27); or that a
  // Huffman table is libjpeg's optimal one for the next scan, and how many
  // symbols it has (version 27: or that it fills the rest of its segment,
  // the number then implied; version 97: or that it is jpegli's optimal
  // table, jstd_jpegli(), for the symbols of every scan that takes it from
  // its slot). Those bytes are not coded: the decompressor fills in a
  // standard table at once, an optimal one when it has counted the scan's
  // symbols, a jpegli one every scan's (walk_write()); until then both
  // sides' models see a placeholder. After an SOS marker (version 26), ctl
  // says whether its segment is the one libjpeg writes for that scan
  // (sos_std(), by which rule; version 97: or jpegli's, sos_jli(), but its
  // tables, each coded as its AC table and whether its DC table is the
  // component's in its scan before), and if so its bytes are not coded
  // either.
  void code_blob(size_t n) {
    bt_init();
    if (!ENC) blob.resize(n);
    optf.clear();  // (this blob's placeholders: one image's)
    hole_i = 0, nest_cn = nest_pi = 0, nest_he = 0;
    alignas(8) u8 qt[128];
    icc.clear(), icc_tags.clear();
    icc_x = icc_f = -1, icc_ok = 0, icc_m = false, icc_sz = icc_te = icc_es = icc_el = icc_pi = 0, icc_k = 0, icc_nr = icc_ri = 0, icc_ph = 0, icc_ns = 0, icc_mab = false;
    icc_cr = icc_en = icc_cen = 0, icc_pp = 0, icc_ng = icc_rf = icc_cp = 0;
    icc_kd = nullptr, icc_ke = false, icc_sg = 0, icc_md = 0, icc_mp = ~(size_t)0;
    int ipend = 0;  // (a 16-bit value's high byte coded, its low one not)
    for (size_t i = 0; i < n;) {
      int sect, pos;
      bt_class(sect, pos);
      // (version 28) a byte of an ICC profile's data: a value's byte coded
      // as a residual, where the profile's are (icc_role())
      const bool idat = bt_st == 4 && bt_mark == 0xE2 && bt_pos >= 14 && icc_m && (icc_x < 0 || icc_x == 1);
      if (idat && icc_x < 0) {
        icc_x = 1, icc_f = -1, icc_ok = ENC ? icc_check(i, n) : 0;
        icc_known();
      }
      if (idat && icc_x == 1 && !icc_kd) {
        if (const int role = icc_role()) {
          icc_res(i, role);
          ipend = role == 2;
          if (icc_sz && icc.size() >= icc_sz) icc_x = 2, icc_idw();
          bt_next(0);  // (an APP2 payload's byte: its value not read)
          i++;
          continue;
        }
      }
      if (bt_st == 4 && bt_mark == 0xE2 && bt_pos == 0) {  // (an APP2 payload: whether it opens with the signature)
        const i64 v = this->ctl(kCtlIccSig, ENC ? bt_left >= 12 && n - i >= 12 && !memcmp(&blob[i], "ICC_PROFILE", 12) : 0);
        if (v < 0 || v > 1) err_raise("corrupt stream: an APP2 segment's signature %lld", (long long)v);
        icc_sg = v ? 12 : 0;
        seg_icc = v != 0;
      }
      if (idat && icc_x == 1 && !icc_ke && icc.size() == 84) icc_idf(i, n);
      u32 c;
      if (icc_sg)
        c = (u8)"ICC_PROFILE"[12 - icc_sg--], this->byte_known(c);
      else if (icc_md)
        c = 0, icc_md--;  // (not one of the model's bytes)
      else if (idat && icc_x == 1 && icc_kd)
        c = icc_kbyte(i, sect, pos);
      else  // (-r: an APPn or COM segment's payload is RAW's, but an ICC profile's)
        c = rbyte(bt_st == 4 && bt_sect == kSectApp && !(bt_mark == 0xE2 && seg_icc), sect, pos, ENC ? blob[i] : 0, hdr_sc());
      if (!ENC) blob[i] = (u8)c;
      if (idat && icc_x == 1) {
        icc.push_back((u8)c);
        if (icc_sz && icc.size() >= icc_sz) icc_x = 2, icc_idw();
      }
      if (bt_st == 4 && bt_mark == 0xE2 && bt_pos < 12) icc_m = (bt_pos == 0 || icc_m) && c == (u8)"ICC_PROFILE"[bt_pos];
      bool head = tb_head(c);
      int dht = bt_sect == kSectDht;
      bt_next(c);
      i++;
      if (nest_cn && nest_next(i, n)) continue;
      if (c == 0xD8 && nest_spot(i)) {
        nest_here(i, n);
        continue;
      }
      if (c == '/' && b64_spot(i)) {
        nest_here(i, n, true);
        continue;
      }
      if (c == 0xDA && bt_st == 2 && sf_n) {  // (an SOS: libjpeg's, by one of 3 rules; version 97: jpegli's, by one of 2)
        alignas(8) u8 ps[5][16];
        int pl[5];
        u32 jc[2];  // (jpegli's: the scan's first component)
        for (int k = 0; k < 3; k++) pl[k] = sos_std(k == 0 ? 0 : 1, k == 1, bt_scan - 1, ps[k]);
        for (int k = 0; k < 2; k++) pl[3 + k] = sos_jli(!sf_prog ? (k ? -1 : 0) : 2 - k, bt_scan - 1, ps[3 + k], jc[k]);
        if (pl[0] || pl[1] || pl[2] || pl[3] || pl[4]) {
          i64 v = 0;
          if (ENC) {
            for (int k = 0; k < 3 && !v; k++)
              if (pl[k] && n - i >= (size_t)pl[k] && !memcmp(&blob[i], ps[k], (size_t)pl[k])) v = k + 1;
            for (int k = 3; k < 5 && !v; k++) {  // (all but the tables' bytes, each a DC and an AC table of 0 to 3)
              bool ok = pl[k] && n - i >= (size_t)pl[k];
              for (int q = 0; q < pl[k] && ok; q++) ok = q >= 4 && q < pl[k] - 3 && !(q & 1) ? !(blob[i + q] & 0xCC) : blob[i + q] == ps[k][q];
              if (ok) v = k + 1;
            }
          }
          v = this->ctl(kCtlSos, v);
          if (v < 0 || v > 5 || (v && (!pl[v - 1] || n - i < (size_t)pl[v - 1])))
            err_raise("corrupt stream: a scan header choice %lld", (long long)v);
          if (!v)
            sf_n = 0;  // (none of its scans after one that is not)
          else if (v <= 3)
            for (int k = 0; k < pl[v - 1]; k++) blob_known(i++, ps[v - 1][k]);
          else {  // (each table byte: the AC table, and whether the DC table is the component's in its scan before, else it)
            const u8* t = ps[v - 1];
            const int len = pl[v - 1];
            for (int q = 0; q < len; q++) {
              u32 b = t[q];
              if (q >= 4 && q < len - 3 && !(q & 1)) {
                const u32 cc = jc[v - 4] + (u32)(q - 4) / 2;
                const u32 e = sj_td[cc] != 0xFF ? sj_td[cc] : cc ? 1 : 0;
                i64 w = 0;
                if (ENC) b = blob[i], w = (b & 3) + ((b >> 4) == e ? 0 : 4 * (1 + (b >> 4)));
                w = this->ctl(kCtlSosT, w);
                if (w < 0 || w > 19) err_raise("corrupt stream: a scan header's tables %lld", (long long)w);
                b = (u32)(w < 4 ? e : w / 4 - 1) << 4 | (u32)(w & 3);
                sj_td[cc] = (u8)(b >> 4);
              }
              blob_known(i++, b);
            }
          }
          continue;
        }
      }
      if (!head || bt_st != 4) continue;
      size_t room = n - i < bt_left ? n - i : bt_left;
      if (dht) {
        u32 tc = c >> 4, th = c & 15;
        if (tc > 1 || th > 3 || room < 17) continue;
        const jstd_huff* h = jstd_huffs[tc];
        int on = 0;  // (compressing: the optimal table's symbols)
        i64 v = 0;
        if (ENC) {
          for (int b = 0; b < 2 && !v; b++)
            if (room >= (size_t)h[b].n && !memcmp(&blob[i], h[b].p, (size_t)h[b].n)) v = b + 1;
          for (size_t k = 0; k < optt.size() && !v; k++) {
            const OptTab& t = optt[k];
            if (t.scan == bt_scan && t.tc == tc && t.th == th) {
              if (room >= 16 + (size_t)t.n && !memcmp(&blob[i], t.b, 16 + (size_t)t.n)) v = 3, on = t.n;
              break;
            }
          }
          for (size_t k = 0; k < dha.size() && !v; k++)  // (version 97: jpegli's for the scans it serves)
            if (dha[k].off == i && dha[k].slot == tc * 4 + th) {
              u8 t[16 + 256];
              const int m = jstd_jpegli(dha[k].f, t);
              if (m && room >= 16 + (size_t)m && !memcmp(&blob[i], t, 16 + (size_t)m)) v = 5, on = m;
              break;
            }
          if (v >= 3 && bt_left <= n - i && 16 + (size_t)on == bt_left) v++;  // (the rest of its segment)
        }
        v = this->ctl(kCtlDht, v);
        if (!v) continue;
        if (v <= 2) {
          const jstd_huff& t = h[v - 1];
          if (room < (size_t)t.n) err_raise("corrupt stream: a standard Huffman table past its segment");
          for (int k = 0; k < t.n; k++) blob_known(i++, t.p[k]);
        } else if (v <= 6) {
          i64 sn = !(v & 1) ? (bt_left <= n - i ? (i64)bt_left - 16 : 0) : this->ctl(kCtlHufN, ENC ? (i64)on - 1 : 0) + 1;
          if (sn < 1 || sn > (tc ? 256 : 16) || room < 16 + (size_t)sn)
            err_raise("corrupt stream: an optimal Huffman table of %lld symbols", (long long)sn);
          u8 ph[16 + 256];
          jstd_placeholder((int)sn, ph);
          optf.push_back(OptFix{bt_scan, (u32)i, (u16)sn, (u8)tc, (u8)th, (u8)(v >= 5)});
          for (int k = 0; k < 16 + (int)sn; k++) blob_known(i++, ph[k]);
        } else
          err_raise("corrupt stream: a Huffman table choice %lld", (long long)v);
      } else {
        const u32 w = c >> 4 ? 128 : 64;  // (a table of 16-bit values, version 27)
        if (c >> 4 > 1u || room < w) continue;
        i64 v = ENC ? jstd_qfind(&blob[i], w == 128) : 0;  // (version 96: mozjpeg's and jpegli's too)
        v = this->ctl(kCtlDqt, v);
        if (!v) continue;
        if (!jstd_qnamed(v, w == 128, qt)) err_raise("corrupt stream: a standard quantization table %lld", (long long)v);
        for (u32 k = 0; k < w; k++) blob_known(i++, qt[k]);
      }
    }
    if (ipend) err_raise("corrupt stream: an ICC profile's value cut short");
    if (nest_cn) err_raise("corrupt stream: a nested image's next segment");
  }

  // --- (version 28) ICC profiles (ICC.1: a 128-byte header, a tag table of
  // 12-byte entries -- signature, offset, length -- and the tags' data, big-
  // endian). Their curves ('curv' of 2 or more entries) and the tables of
  // lut8 and lut16 transforms ('mft1', 'mft2': input curves, a grid of
  // output values over the inputs, output curves) and of v4's lutAtoB and
  // lutBtoA ('mAB ', 'mBA ': curves and a grid at offsets of their own, the
  // grid's points per input, its values of 1 or 2 bytes), and Apple's video
  // card and native display tables ('vcgt' of a table, 'ndin': curves of 1
  // or 2 bytes an entry) are smooth: each value is
  // predicted from those before it (a curve's entry by the line through the
  // two before; a grid's from its neighbours before it along its first four
  // axes, the fastest: by the parallelepiped of them all, of each three of
  // four, the parallelogram of each two, the line along each axis or the
  // neighbour along it, of a 16-bit grid the one of these with the least
  // error at the corners of that parallelepiped and the two cells back
  // along each axis, of an 8-bit one their mean weighted by the fourth
  // power of the least of those errors over each's), and the byte model
  // codes the difference mod 2^8 or 2^16 (a 16-bit one's high byte, then
  // its low one), with the bit length of its value's error energy for
  // context (a grid's least error, a curve's errors so far, decaying).
  // Both sides read the structure from the bytes coded before.

  // the profile's w-byte value at offset o (o + w <= icc.size())
  INLINE u32 icc_be(u32 o, u32 w) const {
    u32 v = 0;
    for (u32 k = 0; k < w; k++) v = v << 8 | icc[o + k];
    return v;
  }
  // at the profile's first values: whether they are coded as residuals (if
  // not, its bytes as any other's from here on)
  bool icc_go() {
    if (icc_f < 0) {
      const i64 v = this->ctl(kCtlIcc, ENC ? icc_ok : 0);
      if (v < 0 || v > 1) err_raise("corrupt stream: an ICC profile's choice %lld", (long long)v);
      icc_f = (int)v;
    }
    if (!icc_f) icc_x = 0, icc_el = 0, icc_mab = false;
    return icc_f == 1;
  }
  // a lutAtoB's or lutBtoA's part ahead, in its place by start
  void icc_put(IccSub e) {
    u32 k = icc_ns++;
    for (; k && icc_s[k - 1].at > e.at; k--) icc_s[k] = icc_s[k - 1];
    icc_s[k] = e;
  }
  // a lutAtoB's or lutBtoA's run that starts at o, read from the header of
  // the part before it (a curve's 12 bytes: 'curv', its entries; 'para'
  // has none, its length its function's; the grid's 20: the grid points
  // of each input, the first the slowest, and its bytes a value): whether
  // there is one (icc_r[0]); parts passed are dropped, none left the
  // element's end
  bool icc_sub(u32 o) {
    while (icc_ns && icc_s[0].at + (icc_s[0].left ? 12 : 20) <= o) {
      const IccSub e = icc_s[0];
      const u32 dp = e.at + (e.left ? 12 : 20), ni = icc[icc_es + 8], no = icc[icc_es + 9];
      for (u32 k = 1; k < icc_ns; k++) icc_s[k - 1] = icc_s[k];
      icc_ns--;
      if (dp < o) continue;
      bool run = false;
      if (e.left) {
        const u32 ty = icc_be(e.at, 4), kCurv = 0x63757276, kPara = 0x70617261;
        u64 len = 0;
        if (ty == kCurv) {
          const u32 n = icc_be(e.at + 8, 4);
          len = 12 + 2 * (u64)n;
          if (n >= 2 && e.at + len <= icc_el) icc_r[0] = IccRun{o, (u32)(e.at + len), n, 0, 0, {}, 2, 0}, run = true;
        } else if (ty == kPara && icc_be(e.at + 8, 2) <= 4) {
          len = 12 + 4 * (u64)"\1\3\4\5\7"[icc_be(e.at + 8, 2)];
        }
        const u64 next = e.at + (len + 3) / 4 * 4;
        if (len && e.left > 1 && next < icc_el) icc_put(IccSub{(u32)next, e.left - 1});
      } else {
        const u32 w = icc[e.at + 16];
        u64 n = no;
        for (u32 k = 0; k < ni && n <= icc_el; k++) n *= icc[e.at + k] >= 2 ? icc[e.at + k] : 0;
        if ((w == 1 || w == 2) && n && e.at + 20 + w * n <= icc_el) {
          IccRun r = IccRun{o, (u32)(e.at + 20 + w * n), 0, ni, no, {}, (u8)w, 1};
          for (u32 k = 0; k < 4 && k < ni; k++) r.g[k] = icc[e.at + ni - 1 - k];
          icc_r[0] = r, run = true;
        }
      }
      if (run) {
        icc_nr = 1;
        return true;
      }
    }
    if (!icc_ns) icc_el = 0, icc_mab = false;
    return false;
  }
  // the byte model's context for a residual byte: its kind (0 an 8-bit
  // value's, 64 a 16-bit one's high byte, 96 its low byte) and the bit
  // length of its value's error energy
  INLINE int icc_ab(int kind) const {
    u32 l = 0;
    for (u32 e = icc_en; e && l < 31; e >>= 1) l++;
    return kind | (int)l;
  }
  // a grid's predictors' errors at the value back before the one at tr in
  // the ring (back < icc_cr), added to sc
  INLINE void icc_errs(u32* sc, u32 tr, u32 back, u32 nc) const {
    const u16* e = &icc_ce[(size_t)(tr >= back ? tr - back : tr + icc_cr - back) * nc];
    for (u32 q = 0; q < nc; q++) sc[q] += e[q];
  }
  // a grid's predictors of the w-byte value at offset o, at c along its na
  // fastest axes (strides st, in values), into gp: Lorenzo's (the sum over
  // the corners of the cell behind), then the line along each axis (the
  // neighbour where one is behind), the parallelogram of each two, the
  // neighbour along each, the parallelepiped of each three of four (each
  // without its neighbours: Lorenzo's)
  void icc_preds(u32 o, u32 w, u32 na, const u32* c, const u32* st, i64* gp) const {
    i64 p = 0;
    for (u32 m = 1; m < 1u << na; m++) {
      u32 back = 0, b = 0;
      bool ok = true;
      for (u32 k = 0; k < na && ok; k++)
        if (m >> k & 1) ok = c[k] != 0, back += st[k], b++;
      if (ok) p += (b & 1 ? 1 : -1) * (i64)icc_be(o - w * back, w);
    }
    u32 q = 0;
    gp[q++] = p;
    for (u32 k = 0; k < na; k++)
      gp[q++] = c[k] >= 2 ? 2 * (i64)icc_be(o - w * st[k], w) - (i64)icc_be(o - 2 * w * st[k], w) : c[k] ? (i64)icc_be(o - w * st[k], w) : p;
    for (u32 a = 0; a < na; a++)
      for (u32 b = a + 1; b < na; b++)
        gp[q++] = c[a] && c[b] ? (i64)icc_be(o - w * st[a], w) + (i64)icc_be(o - w * st[b], w) - (i64)icc_be(o - w * (st[a] + st[b]), w) : p;
    for (u32 k = 0; k < na; k++) gp[q++] = c[k] ? (i64)icc_be(o - w * st[k], w) : p;
    for (u32 x = 0; na == 4 && x < 4; x++) {  // (the parallelepiped of the axes but x)
      i64 s = 0;
      bool all = true;
      for (u32 m = 1; m < 16 && all; m++) {
        if (m >> x & 1) continue;
        u32 back = 0, b = 0;
        for (u32 k = 0; k < 4 && all; k++)
          if (m >> k & 1) all = c[k] != 0, back += st[k], b++;
        if (all) s += (b & 1 ? 1 : -1) * (i64)icc_be(o - w * back, w);
      }
      gp[q++] = all ? s : p;
    }
  }
  // (version 61) at a 16-bit grid's first value: icc_rf the first byte of
  // the last grid before it of its shape (its inputs, outputs, points
  // along each of the four fastest axes and values) and of its kind (its
  // element's first tag's signature but the last byte: A2B1's grid takes
  // A2B0's, not B2A0's of the inverse), wholly before it, or 0; the grid
  // kept for those after
  void icc_gref(const IccRun& r) {
    icc_rf = icc_cp = 0;
    if (r.w != 2) return;
    const u32 n = (r.end - r.at) / 2;
    u32 cls = 0;
    for (u32 t = 132; t < icc_te; t += 12)
      if (icc_be(t + 4, 4) == icc_es) {
        cls = icc_be(t, 4) >> 8;
        break;
      }
    for (u32 k = icc_ng; k-- > 0;) {
      const IccGrid& e = icc_gl[k];
      if (e.n == n && e.ni == r.ni && e.no == r.no && e.cls == cls && !memcmp(e.g, r.g, 4) && e.at + 2 * n <= r.at) {
        icc_rf = e.at;
        break;
      }
    }
    if (icc_ng < kIccGrids) icc_gl[icc_ng++] = IccGrid{r.at, n, r.ni, r.no, cls, {r.g[0], r.g[1], r.g[2], r.g[3]}};
    if (icc_rf) {  // (whether it is that grid exactly: the compressor's, which has the profile whole)
      const i64 v = this->ctl(kCtlIccCopy, ENC ? !memcmp(&icf[r.at], &icf[icc_rf], 2 * (size_t)n) : 0);
      if (v < 0 || v > 1) err_raise("corrupt stream: an ICC grid's copy %lld", (long long)v);
      icc_cp = v ? r.at : 0;
    }
  }
  // compressing: whether the ICC profile whose data starts at blob[i] (its
  // first chunk's) is whole: its chunks APP2 segments one after another,
  // numbered in turn, holding its size (its header's, 132 bytes or more),
  // with no nested image in them; its bytes then in icf
  int icc_check(size_t i, size_t n) {
    icf.clear();
    size_t j = i, left = bt_left;  // (this chunk's data: from i, the rest of its segment)
    u32 seq = blob[i - 2];
    u64 sz = 0;
    for (;;) {
      if (left > n - j) return 0;
      icf.append(&blob[j], left);
      j += left;
      if (icf.size() >= 4) sz = (u64)icf[0] << 24 | (u64)icf[1] << 16 | (u64)icf[2] << 8 | icf[3];
      if (icf.size() >= 4 && icf.size() >= sz) break;
      if (n - j < 18 || blob[j] != 0xFF || blob[j + 1] != 0xE2 || memcmp(&blob[j + 4], "ICC_PROFILE", 12) || blob[j + 16] != (u8)(seq + 1)) return 0;
      const size_t len = (size_t)blob[j + 2] << 8 | blob[j + 3];
      if (len < 16 || len - 16 > n - j - 18) return 0;
      seq = blob[j + 16], left = len - 16, j += 18;
    }
    if (sz < 132) return 0;
    if (hole_i < holes.size() && holes[hole_i].at < j) return 0;  // (the next nested image inside it)
    return 1;
  }
  // (version 30) at the profile's first byte: which known profile it is
  // coded against (0 none; the compressor's: of iccdict.inc's that the
  // archive's version has, of its size, the one it differs from in fewest
  // bytes, fewer than an eighth of them, if the profile is whole) and
  // whether it is that one exactly
  void icc_known() {
    const u32 nk = kIccKnownN;
    u32 k = 0, best = 0;
    if (ENC && icc_ok) {
      const u32 sz = (u32)icf[0] << 24 | (u32)icf[1] << 16 | (u32)icf[2] << 8 | icf[3];
      best = sz / 8;
      for (u32 j = 0; j < nk; j++) {
        if (kIccKnown[j].n != sz) continue;
        u32 d = 0;
        for (u32 o = 0; o < sz && d < best; o++) d += icf[o] != kIccKnown[j].p[o];
        if (d < best) best = d, k = j + 1;
      }
    }
    const i64 v = this->ctl(kCtlIccKnown, k);
    if (v < 0 || v > (i64)nk) err_raise("corrupt stream: a known ICC profile %lld", (long long)v);
    if (!v) return;
    icc_kd = kIccKnown[v - 1].p, icc_sz = kIccKnown[v - 1].n;
    const i64 e = this->ctl(kCtlIccExact, ENC ? best == 0 : 0);
    if (e < 0 || e > 1) err_raise("corrupt stream: a known ICC profile's match %lld", (long long)e);
    icc_ke = e == 1;
  }
  // (version 30) the profile's byte at offset icc.size(), coded against the
  // known profile's: whether it differs (unless none does), and if so the
  // byte
  u32 icc_kbyte(size_t i, int sect, int pos) {
    const u32 kb = icc_kd[icc.size()];
    if (icc_ke) return this->byte_known(kb), kb;
    const i64 f = this->ctl(kCtlIccDiff, ENC ? blob[i] != kb : 0);
    if (f < 0 || f > 1) err_raise("corrupt stream: a known ICC profile's byte %lld", (long long)f);
    if (f) return this->byte(sect, pos, ENC ? blob[i] : 0);
    this->byte_known(kb);
    return kb;
  }
  // (version 33) at the profile's offset 84: whether its ID (16 bytes, all
  // in this segment) is the MD5 that the whole profile gives (icc_md5()).
  // If so, it is not coded: both sides take 0s in its place, in the blob
  // and the profile's bytes, until the profile is whole (icc_idw()); the
  // byte model sees none of them (modelled as 0s, 375 bytes saved over 95
  // images with profiles rather than 424)
  void icc_idf(size_t i, size_t n) {
    int v = 0;
    if (ENC && icc_ok && bt_left >= 16 && n - i >= 16) {
      const u32 sz = (u32)icf[0] << 24 | (u32)icf[1] << 16 | (u32)icf[2] << 8 | icf[3];
      u8 id[16];
      icc_md5(icf.data(), sz, id);
      v = !memcmp(id, &blob[i], 16);
    }
    const i64 f = this->ctl(kCtlIccId, v);
    if (f < 0 || f > 1 || (f && (bt_left < 16 || n - i < 16 || icc_sz < 132)))
      err_raise("corrupt stream: an ICC profile's ID %lld", (long long)f);
    if (!f) return;
    icc_md = 16, icc_mp = i;
    if (ENC) memset(&blob[i], 0, 16);
  }
  // (version 33) the profile whole: its ID in place, if computed
  void icc_idw() {
    if (icc_mp == ~(size_t)0) return;
    u8 id[16];
    icc_md5(icc.data(), icc_sz, id);
    memcpy(&blob[icc_mp], id, 16), memcpy(&icc[84], id, 16);
    icc_mp = ~(size_t)0;
  }
  // the role of the profile's byte at offset icc.size(), the bytes before it
  // known: 0 a byte as any other, 1 an 8-bit value, 2 a 16-bit value's high
  // byte, 3 its low byte (the prediction in icc_pv, of 1 and 2), 4 a byte
  // of a grid that is the one before's exactly (version 61; the byte in
  // icc_pv)
  int icc_role() {
    const u32 o = (u32)icc.size();
    if (o == 4) icc_sz = icc_be(0, 4);
    if (o == 132) {
      const u32 tc = icc_be(128, 4);
      icc_te = tc <= kIccTags && 132 + 12 * tc <= icc_sz ? 132 + 12 * tc : 0;
    }
    if (!icc_te || o < icc_te) return 0;
    if (o == icc_te) {  // the tags' data past the table, by offset (insertion: few)
      for (u32 t = 132; t < icc_te; t += 12) {
        const u32 at = icc_be(t + 4, 4), len = icc_be(t + 8, 4);
        if (at < icc_te || at >= icc_sz || !len) continue;
        const u64 e = (u64)at << 32 | len;
        size_t k = icc_tags.size();
        icc_tags.push_back(e);
        for (; k && icc_tags[k - 1] > e; k--) icc_tags[k] = icc_tags[k - 1];
        icc_tags[k] = e;
      }
      icc_k = 0;
    }
    if (icc_el && o >= icc_el) icc_el = 0;
    if (!icc_el) {  // the next element, if it starts here (the longest of the tags there)
      while (icc_k < icc_tags.size() && (u32)(icc_tags[icc_k] >> 32) < o) icc_k++;
      u32 len = 0;
      for (; icc_k < icc_tags.size() && (u32)(icc_tags[icc_k] >> 32) == o; icc_k++) len = (u32)icc_tags[icc_k];
      if (!len) return 0;
      icc_es = o, icc_el = len < icc_sz - o ? o + len : icc_sz, icc_nr = icc_ri = 0, icc_mab = false;
    }
    const u32 s = icc_es;
    if (icc_mab) {  // (a lutAtoB's or lutBtoA's run, if one is in hand or starts here)
      if (icc_nr && o >= icc_r[0].end) icc_nr = 0;
      if (!icc_nr && !icc_sub(o)) return 0;
      if (!icc_go()) return 0;
      icc_ri = 0;
    } else if (!icc_nr) {  // its runs, where its values start: a curve's, a lut8's or a lut16's
      const u32 ty = o >= s + 4 ? icc_be(s, 4) : 0;
      const u32 kCurv = 0x63757276, kMft1 = 0x6D667431, kMft2 = 0x6D667432, kMab = 0x6D414220, kMba = 0x6D424120, kVcgt = 0x76636774, kNdin = 0x6E64696E;
      const bool v4 = ty == kMab || ty == kMba;
      if (o >= s + 4 && ty != kCurv && ty != kMft1 && ty != kMft2 && !v4 && ty != kVcgt && ty != kNdin) {
        icc_el = 0;
        return 0;
      }
      const u32 room = icc_el - o;
      if (v4 && o == s + 32) {  // (its parts by offset: curves, a grid; their runs found as they come)
        const u32 ni = icc[s + 8], no = icc[s + 9], ab = ty == kMab;
        if (ni < 1 || ni > 15 || no < 1 || no > 15) {
          icc_el = 0;
          return 0;
        }
        // B's curves (at 12): a lutAtoB's outputs, a lutBtoA's inputs; M's (at 20) the same; the
        // grid (at 24); A's curves (at 28): a lutAtoB's inputs, a lutBtoA's outputs
        const u32 at[4] = {12, 20, 24, 28}, left[4] = {ab ? no : ni, ab ? no : ni, 0, ab ? ni : no};
        icc_ns = 0;
        for (u32 k = 0; k < 4; k++) {
          const u32 off = icc_be(s + at[k], 4);
          if (off >= 32 && off < icc_el - s) icc_put(IccSub{s + off, left[k]});
        }
        icc_mab = true;
        return 0;
      }
      if ((ty == kVcgt && o == s + 18) || (ty == kNdin && o == s + 62)) {  // (channels, entries, bytes an entry; then the curves)
        const u32 h = o - 6, ch = icc_be(h, 2), n = icc_be(h + 2, 2), w = icc_be(h + 4, 2);
        if ((ty == kNdin || !icc_be(s + 8, 4)) && ch >= 1 && ch <= 15 && n >= 2 && (w == 1 || w == 2) && (u64)ch * n * w <= room)
          icc_r[0] = IccRun{o, o + ch * n * w, n, 0, 0, {}, (u8)w, 0}, icc_nr = 1;
      } else if (ty == kCurv && o == s + 12) {
        const u32 n = icc_be(s + 8, 4);
        if (n >= 2 && n <= room / 2) icc_r[0] = IccRun{o, o + 2 * n, n, 0, 0, {}, 2, 0}, icc_nr = 1;
      } else if ((ty == kMft1 && o == s + 48) || (ty == kMft2 && o == s + 52)) {
        const u32 w = ty == kMft2 ? 2 : 1, ni = icc[s + 8], no = icc[s + 9], g = icc[s + 10];
        const u32 nie = w == 1 ? 256 : icc_be(s + 48, 2), noe = w == 1 ? 256 : icc_be(s + 50, 2);
        u64 cl = no;
        for (u32 k = 0; k < ni && cl <= room; k++) cl *= g;
        const u64 a = (u64)w * nie * ni, b = (u64)w * cl, e = (u64)w * noe * no;
        if (ni >= 1 && ni <= 15 && no >= 1 && no <= 15 && g >= 2 && nie >= 2 && nie <= 4096 && noe >= 2 && noe <= 4096 && a + b + e <= room) {
          icc_r[0] = IccRun{o, o + (u32)a, nie, 0, 0, {}, (u8)w, 0};
          icc_r[1] = IccRun{o + (u32)a, o + (u32)(a + b), 0, ni, no, {(u8)g, (u8)g, (u8)g, (u8)g}, (u8)w, 1};
          icc_r[2] = IccRun{o + (u32)(a + b), o + (u32)(a + b + e), noe, 0, 0, {}, (u8)w, 0};
          icc_nr = 3;
        }
      }
      if (!icc_nr) {
        if (o >= s + (v4 ? 32 : ty == kMft2 ? 52 : ty == kMft1 ? 48 : ty == kVcgt ? 18 : ty == kNdin ? 62 : 12)) icc_el = 0;
        return 0;
      }
      if (!icc_go()) return 0;
    }
    while (icc_ri < icc_nr && o >= icc_r[icc_ri].end) icc_ri++;
    if (icc_ri == icc_nr) {
      icc_el = 0;
      return 0;
    }
    const IccRun& r = icc_r[icc_ri];
    const u32 w = r.w, d = o - r.at;
    if (d && icc_cp == r.at) {  // (version 61: a byte of a grid the one before's exactly)
      icc_pv = icc[icc_rf + d];
      return 4;
    }
    if (w == 2 && (d & 1)) return 3;
    const u32 t = d / w;
    i64 p = 0;
    if (!r.clut) {
      const u32 k = t % r.n;
      p = k == 0 ? 0 : k == 1 ? (i64)icc_be(o - w, w) : 2 * (i64)icc_be(o - w, w) - (i64)icc_be(o - 2 * w, w);
      if (!k) {
        icc_cen = 0;
      } else {
        const i64 e = (i64)icc_be(o - w, w) - icc_pp, a = e < 0 ? -e : e;
        icc_cen = icc_cen - (icc_cen >> 2) + (u32)(a < 65535 ? a : 65535);
      }
      icc_pp = p, icc_en = icc_cen;
    } else {
      const u32 na = r.ni < 4 ? r.ni : 4, nc0 = 1 + 2 * na + na * (na - 1) / 2 + (na == 4 ? 4 : 0);
      u32 c[4], st[4], j = t / r.no, sv = r.no;
      for (u32 k = 0; k < na; k++) c[k] = j % r.g[k], j /= r.g[k], st[k] = sv, sv *= r.g[k];
      if (!t && (icc_gref(r), icc_cp == r.at)) {
        icc_pv = icc[icc_rf];
        return 4;
      }
      const u32 nc = icc_rf ? 2 * nc0 : nc0;
      if (!t || !icc_cr) {  // (the ring: the values back to twice the last axis's step)
        const u64 want = 2 * (u64)st[na - 1] + 1;
        icc_cr = want < kIccRing ? (u32)want : kIccRing;
        icc_ce.clear(), icc_ce.resize((size_t)icc_cr * nc);
      } else {  // (the predictors' errors at the value before)
        const i64 v0 = (i64)icc_be(o - w, w);
        u16* e = &icc_ce[(size_t)((t - 1) % icc_cr) * nc];
        for (u32 q = 0; q < nc; q++) {
          const i64 x = v0 - icc_gp[q], a = x < 0 ? -x : x;
          e[q] = (u16)(a < 65535 ? a : 65535);
        }
      }
      const u32 tr = t % icc_cr;
      u32 sc[38] = {}, ncell = 0;
      for (u32 m = 1; m < 1u << na; m++) {
        u32 back = 0;
        bool ok = true;
        for (u32 k = 0; k < na && ok; k++)
          if (m >> k & 1) ok = c[k] != 0, back += st[k];
        if (ok && back < icc_cr) icc_errs(sc, tr, back, nc), ncell++;
      }
      for (u32 k = 0; k < na; k++)
        if (c[k] >= 2 && 2 * st[k] < icc_cr) icc_errs(sc, tr, 2 * st[k], nc), ncell++;
      i64* gp = icc_gp;
      icc_preds(o, w, na, c, st, gp);
      p = gp[0];
      if (icc_rf) {  // (each predictor plus the residual it leaves at this place in the grid icc_rf)
        i64 rp[19];
        const u32 orf = icc_rf + w * t;
        icc_preds(orf, w, na, c, st, rp);
        const i64 vr = (i64)icc_be(orf, w);
        for (u32 q = 0; q < nc0; q++) gp[nc0 + q] = gp[q] + (vr - rp[q]);
        for (u32 q = nc0; q < nc; q++) sc[q] = sc[q] * 3 >> 1;  // (their sums weighed 3/2: chosen where clearly better)
      }
      u32 em = sc[0], b = 0, q;
      for (q = 1; q < nc; q++)
        if (sc[q] < em) em = sc[q], b = q;
      icc_en = ncell ? em * 4 / ncell : 0;
      if (w == 2) {
        p = gp[b];
      } else {  // (weights in Q16: the least error over each's, to the fourth)
        i64 num = 0, den = 0;
        for (q = 0; q < nc; q++) {
          const u64 x = (((u64)em + 16) << 16) / ((u64)sc[q] + 16), x2 = x * x >> 16, wq = x2 * x2 >> 16;
          num += (i64)wq * gp[q], den += (i64)wq;
        }
        const i64 x = 2 * num + den, y = 2 * den;  // (den >= 2^16: the least error's weight)
        p = x >= 0 ? x / y : -((-x + y - 1) / y);
      }
    }
    icc_pv = p;
    return w == 1 ? 1 : 2;
  }
  // the profile's byte at offset icc.size() (blob[i]) of role 1 to 3: the
  // difference from its value's prediction, coded (the decompressor's 16-bit
  // value into the blob at its low byte); of role 4, known (version 61:
  // the grid before's, not one of the model's bytes)
  void icc_res(size_t i, int role) {
    const u32 o = (u32)icc.size();
    if (role == 4) {
      if (!ENC) blob[i] = (u8)icc_pv;
      icc.push_back(blob[i]);
    } else if (role == 1) {
      const u32 r = this->byte(kSectApp, 3, ENC ? (u32)(blob[i] - icc_pv) & 255 : 0, icc_ab(0));
      if (!ENC) blob[i] = (u8)(r + (u32)icc_pv);
      icc.push_back(blob[i]);
    } else if (role == 2) {
      const u32 r = this->byte(kSectApp, 3, ENC ? (u32)((i64)(icf[o] << 8 | icf[o + 1]) - icc_pv) >> 8 & 255 : 0, icc_ab(64));
      icc_ph = (u8)r, icc_pi = (u32)i;
      icc.push_back(ENC ? blob[i] : 0);
    } else {
      const u32 r = this->byte(kSectApp, 3, ENC ? (u32)((i64)(icf[o - 1] << 8 | icf[o]) - icc_pv) & 255 : 0, icc_ab(96));
      if (!ENC) {
        const u32 v = ((u32)icc_ph << 8 | r) + (u32)icc_pv;
        blob[icc_pi] = (u8)(v >> 8), blob[i] = (u8)v, icc[o - 1] = (u8)(v >> 8);
      }
      icc.push_back(blob[i]);
    }
  }

  // whether the bytes before blob[i] are FF D8 inside an APPn payload (and
  // more of it follows): where code_blob() asks for a nested part
  INLINE bool nest_spot(size_t i) const { return bt_st == 4 && bt_sect == kSectApp && bt_pos >= 2 && blob[i - 2] == 0xFF; }
  // (version 63) past a '/' in an APP1 payload: where base64 text may start,
  // an XML attribute's value (="/) or an element's (>/)
  // (not a hole's: the decompressor has not its bytes yet)
  INLINE bool b64_spot(size_t i) const {
    return bt_st == 4 && bt_mark == 0xE1 && bt_pos >= 3 && i >= nest_he + 3 && (blob[i - 2] == '>' || (blob[i - 2] == '"' && blob[i - 3] == '='));
  }
  // there: whether a hole is the blob's bytes from i - 2 on (its length
  // less 2, or 0), i past them (decompressing, zeros until its image is
  // decoded); (version 63) b64: from i - 1 on, base64 text, its length
  // less 1, then its form
  void nest_here(size_t& i, size_t n, bool b64 = false) {
    i64 v = 0;
    const Hole* he = nullptr;
    const size_t hs = b64 ? 1 : 2;  // (the hole's bytes before i: '/', or FF D8)
    if (ENC && nest_ok && hole_i < holes.size() && holes[hole_i].at == i - hs && holes[hole_i].b64 == b64) {
      const Hole& h = *(he = &holes[hole_i++]);
      if (h.nr && h.len != (size_t)bt_left + hs) err_raise("internal: a nested image's first piece short of its segment's end");
      v = h.nr ? (i64)bt_left + 2 : h.cut ? (i64)bt_left + 1 : (i64)(h.len - hs);
    }
    v = this->ctl(b64 ? kCtlNest64 : kCtlNest, v);
    if (!v) return;
    if (!nest_ok || v < 0 || (!ENC && holes.size() >= kMaxNest) || nest_cn) err_raise("corrupt stream: a nested image that is not");
    // (version 47: one past the segment's rest, an image to its end that
    // the end cuts short; version 62: two past it, an image to its end
    // that goes on in the segments after, each past kh bytes of its own)
    const bool cut = !b64 && v == (i64)bt_left + 1, more = v == (i64)bt_left + 2;
    if (nest_d && (b64 || more)) err_raise("corrupt stream: a nested image that is not");  // (version 90: inside a nested image, neither)
    size_t k = cut || more ? (size_t)bt_left : (size_t)v;
    if (k > (size_t)bt_left || k > n - i) err_raise("corrupt stream: a nested image past its segment");
    u64 form = 0;
    if (b64) {  // (its text's lines, kTxEol, '=': base64's alphabet, its first line from its start)
      form = (u64)this->ctl(kCtlNest64F, ENC ? (i64)he->form : 0);
      const u64 L = form >> 16 & 0xFFFFFFFF;
      if ((form >> 1 & 7) > 6 || (form >> 4 & 15) || (form >> 8 & 255) || form >> 48 || (L && L < 4) || (!L && form >> 1 & 7))
        err_raise("corrupt stream: a nested image's text of form %llu", (unsigned long long)form);
    }
    u32 kh = 0;
    if (more) {
      const i64 w = this->ctl(kCtlNestK, ENC ? (i64)he->kh : 0);
      if (w < 8 || w > 255) err_raise("corrupt stream: a nested image's segments' header %lld", (long long)w);
      kh = (u32)w, nest_cn = 1, nest_ck = kh, nest_cm = bt_mark, nest_pi = 0;
      nest_ch = ENC ? hole_i - 1 : holes.size();
    }
    if (!ENC) {
      memset(blob.data() + i, 0, k);
      Hole h{};
      h.at = i - hs, h.len = h.tot = k + hs, h.cut = cut, h.r0 = (u32)npieces.size(), h.kh = kh, h.b64 = b64, h.form = form;
      holes.push_back(h);
    }
    i += k, nest_he = i;
    bt_pos += (int)k, bt_left -= (u32)k;
    if (!bt_left) bt_st = 0;
  }
  // (version 62) in code_blob(), past blob[i - 1], where a hole's image
  // goes on in this segment (a JUMBF box's or a FlashPix stream's next,
  // nest_ck bytes in, its header): its piece here, ctl(kCtlNestC) its
  // length (the rest plus 1: to the segment's end, going on in the next);
  // true where i is past it
  bool nest_next(size_t& i, size_t n) {
    if (bt_st == 2) {  // (a marker: the next segment's, of the first's)
      if (nest_cn != 1 || bt_mark != nest_cm) err_raise("corrupt stream: a nested image's next segment");
      nest_cn = 2;
      return false;
    }
    if (nest_cn != 2) return false;
    if (bt_st == 0) err_raise("corrupt stream: a nested image's segment too short");
    if (bt_st != 4 || bt_pos != (int)nest_ck) return false;
    Hole& h = holes[nest_ch];
    i64 v = 0;
    if (ENC) {
      if (nest_pi >= h.nr || npieces[h.r0 + nest_pi].at != i) err_raise("internal: a nested image's piece");
      const size_t l = npieces[h.r0 + nest_pi].len;
      if (nest_pi + 1 < h.nr && l != bt_left) err_raise("internal: a nested image's piece short of its segment's end");
      v = nest_pi + 1 < h.nr ? (i64)bt_left + 1 : (i64)l;
    }
    v = this->ctl(kCtlNestC, v);
    if (v < 1 || v > (i64)bt_left + 1) err_raise("corrupt stream: a nested image's piece of %lld", (long long)v);
    const bool more = v == (i64)bt_left + 1;
    const size_t k = more ? (size_t)bt_left : (size_t)v;
    if (k > n - i || (!ENC && h.nr >= kNestPieces)) err_raise("corrupt stream: a nested image's piece past the blob");
    if (!ENC) memset(blob.data() + i, 0, k), npieces.push_back(NPiece{i, k}), h.nr++, h.tot += k;
    i += k, nest_he = i;
    bt_pos += (int)k, bt_left -= (u32)k;
    if (!bt_left) bt_st = 0;
    nest_cn = more ? 1 : 0, nest_pi++;
    return true;
  }

  // --- the parts
  void raw_part(const u8* p, size_t n) {  // n 1..65536 (compressing)
    // (version 126) a whole part of bytes that look random (flat_ok()) as
    // they are, the byte model not told them: an xz or 7z archive's take
    // 10 bytes more in 65536, not 3 less, and are coded 100 times faster
    // (not with -r: RAW's bytes another compressor's)
    if (n == 65536 && !args.raw && flat_ok(p)) {
      this->ctl(kCtlPart, kPartFlat);
      this->flat_bytes(p, nullptr, n);
      if (!tx_in) crc = crcs.upd(crc, p, n);
      st_raw_bytes += n, st_flat += n;
      return;
    }
    this->ctl(kCtlPart, kPartRaw);
    this->ctl(kCtlRawLen, (i64)n - 1);
    for (size_t i = 0; i < n; i++) rbyte(true, kSectRaw, 0, p[i]);
    if (!tx_in) crc = crcs.upd(crc, p, n);  // (a text's: its text's, tx_try())
    st_raw_bytes += n;
  }

  // (version 126) whether the 65536 bytes at p look random: their values'
  // counts no further from even than random bytes' (the sum of their
  // squared differences from 256 at most 116224, 8.8 standard deviations
  // more than random bytes' mean: an order-0 entropy of 7.995 bits a byte
  // or more), and the pairs of a byte and the one before as many as
  // random bytes' (40000 or more of the 65536: 41427 expected, a few
  // hundred where bytes repeat or count up). The byte model gains next to
  // nothing on such bytes: those of xz, 7z and random bytes take 10 bytes
  // more as they are, bzip2's 0.8 % and gzip's 0.1 % less by it, most
  // parts of either not taken here
  bool flat_ok(const u8* p) { return pj_flat(p, fl_c, fl_m); }

  // --- text that encodes bytes (version 13): base64 (RFC 4648), its URL's
  // alphabet ('-' and '_' for '+' and '/'), hex in lower or upper case,
  // base64 with JSON's "\/" for '/' (as PHP writes it): enc 0 to 4. A
  // character's value, -1 if not the alphabet's ("\/": tx_sym())
  static int tx_val(u32 c, u32 enc) {
    if (enc == 2 || enc == 3) {
      if (c >= '0' && c <= '9') return (int)(c - '0');
      const u32 a = enc == 2 ? 'a' : 'A';
      return c >= a && c <= a + 5 ? (int)(c - a) + 10 : -1;
    }
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 26;
    if (c >= '0' && c <= '9') return (int)(c - '0') + 52;
    if (c == (enc == 1 ? (u32)'-' : (u32)'+')) return 62;
    if (c == (enc == 1 ? (u32)'_' : (u32)'/') && enc != 4) return 63;
    return -1;
  }
  // compressing: the characters of the symbol at src[p] (0: none), its value v
  size_t tx_sym(size_t p, u32 enc, int& v) {
    if (p + 1 >= src.size()) fill(p + 4096);
    if (p >= src.size()) return 0;
    if (enc == 4 && src[p] == '\\') return p + 1 < src.size() && src[p + 1] == '/' ? (v = 63, 2) : 0;
    v = tx_val(src[p], enc);
    return v >= 0;
  }
  // its form: the length of its lines (0: one line), the spaces or tabs
  // that start each after the first (ind, 0 to 255: as Apple's XML plists
  // and YAML indent them), the encoding, what ends its lines (kTxEol's: LF,
  // CR LF, CR, XML's "&#xA;", "&#10;", a string's "\n", "\r\n"), base64's
  // last quantum padded with '=' (ASCII85's: four zero bytes as 'z'); and
  // ASCII85's (version 53), the column its first line starts at (c0, form
  // >> 48: as after "<~"). A C array's (enc 6, version 54): L and c0 in
  // bytes (c0 form >> 48 & 255), and in form >> 56 whether its hex digits
  // are upper case (1), a space follows a comma within a line (2), at a
  // line's end (4), a comma the last byte (8). DICOM items (enc 7, version
  // 99): L the items' length (the last's what is left), each after its
  // item tag (FE FF 00 E0) and its length (32 bits, little-endian). HTTP
  // chunks (enc 7, version 114; what ends lines 1, or 2 where the chunks'
  // lengths are written in upper case): L the chunks, their lengths coded
  // after the form (kCtlChunk, tx_http_put()), the last's more than the
  // bytes left where the input ends inside its bytes
  static constexpr const char* kTxEol[7] = {"\n", "\r\n", "\r", "&#xA;", "&#10;", "\\n", "\\r\\n"};
  static u64 tx_mkform(u64 L, u64 ind, bool tab, u32 enc, u64 eol, bool pad) {
    return ((((L << 8 | ind) << 1 | (u64)tab) << 3 | enc) << 3 | eol) << 1 | (u64)pad;
  }
  // (version 114) n bytes as HTTP chunks of the lengths ch, each written
  // in hex (upper case: up) and CR LF, then its bytes and CR LF, appended
  // to out; the last chunk's bytes those left (fewer than its length: no
  // CR LF after them, the input cut short there)
  static void tx_http_put(const u8* p, size_t n, const u32* ch, size_t nc, bool up, Buf<u8>& out) {
    const char* H = up ? "0123456789ABCDEF" : "0123456789abcdef";
    out.reserve(out.size() + n + nc * 12);
    for (size_t c = 0, i = 0; c < nc && i < n; c++) {
      const u32 L = ch[c], l = (u32)Min<u64>(L, n - i);
      u8 h[10];
      int d = 0;
      for (u32 v = L; v; v >>= 4) d++;
      for (int j = 0; j < d; j++) h[j] = (u8)H[L >> 4 * (d - 1 - j) & 15];
      h[d] = '\r', h[d + 1] = '\n';
      out.append(h, (size_t)d + 2);
      out.append(p + i, l);
      if (l == L) out.push_back('\r'), out.push_back('\n');
      i += l;
    }
  }
  // n bytes as text of that form, appended to out (a line ends before the
  // character that would make it longer than L)
  static void tx_encode(const u8* p, size_t n, u64 form, Buf<u8>& out) {
    const bool pad = form & 1;
    const u32 enc = (u32)(form >> 4 & 7);
    const char* eol = kTxEol[Min<u64>(form >> 1 & 7, 6)];
    const size_t el = strlen(eol);
    const u64 L = form >> 16 & 0xFFFFFFFF, ind = form >> 8 & 255;
    const u8 ic = form >> 7 & 1 ? '\t' : ' ';
    if (enc == 7) {  // (version 99) DICOM items
      out.reserve(out.size() + n + (n / L + 1) * 8);
      for (size_t i = 0; i < n;) {
        const u32 l = (u32)Min<u64>(L, n - i);
        const u8 h[8] = {0xFE, 0xFF, 0x00, 0xE0, (u8)l, (u8)(l >> 8), (u8)(l >> 16), (u8)(l >> 24)};
        out.append(h, 8);
        out.append(p + i, l);
        i += l;
      }
      return;
    }
    if (enc == 6) {  // a C array's bytes
      const u64 c0 = form >> 48 & 255, fl = form >> 56;
      const char* H = fl & 1 ? "0123456789ABCDEF" : "0123456789abcdef";
      out.reserve(out.size() + n * 6 + (L ? (n / L + 1) * (el + ind + 1) : 0) + 1);
      u64 col = c0;
      for (size_t i = 0; i < n; i++) {
        if (i) {
          out.push_back(',');
          if (L && col == L) {
            if (fl & 4) out.push_back(' ');
            out.append((const u8*)eol, el);
            out.append((size_t)ind, ic);
            col = 0;
          } else if (fl & 2)
            out.push_back(' ');
        }
        out.push_back('0'), out.push_back('x'), out.push_back((u8)H[p[i] >> 4]), out.push_back((u8)H[p[i] & 15]);
        col++;
      }
      if (n && (fl & 8)) out.push_back(',');
      return;
    }
    const bool hex = enc == 2 || enc == 3;
    const char* A = enc == 1   ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                    : enc == 2 ? "0123456789abcdef"
                    : enc == 3 ? "0123456789ABCDEF"
                               : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t chars = hex ? 2 * n : n / 3 * 4 + 4;
    out.reserve(out.size() + chars + (L ? (chars / L + 1) * (el + ind) : 0));
    u64 col = form >> 48;
    auto put = [&](u32 c) {
      if (L && col == L) {
        out.append((const u8*)eol, el);
        out.append((size_t)ind, ic);
        col = 0;
      }
      if (enc == 4 && c == '/') out.push_back('\\');
      out.push_back((u8)c);
      col++;
    };
    if (hex) {
      for (size_t i = 0; i < n; i++) put((u8)A[p[i] >> 4]), put((u8)A[p[i] & 15]);
      return;
    }
    if (enc == 5) {  // ASCII85: four bytes as five digits, the last r as r + 1
      auto grp = [&](u32 v, int k) {
        u8 d[5];
        for (int j = 4; j >= 0; j--) d[j] = (u8)('!' + v % 85), v /= 85;
        for (int j = 0; j < k; j++) put(d[j]);
      };
      size_t i = 0;
      for (; i + 4 <= n; i += 4) {
        const u32 v = (u32)p[i] << 24 | (u32)p[i + 1] << 16 | (u32)p[i + 2] << 8 | p[i + 3];
        if (!v && pad)
          put('z');
        else
          grp(v, 5);
      }
      if (n > i) {
        u32 v = 0;
        for (size_t j = 0; j < n - i; j++) v |= (u32)p[i + j] << (24 - 8 * j);
        grp(v, (int)(n - i) + 1);
      }
      return;
    }
    size_t i = 0;
    for (; i + 3 <= n; i += 3) {
      const u32 v = (u32)p[i] << 16 | (u32)p[i + 1] << 8 | p[i + 2];
      put((u8)A[v >> 18]), put((u8)A[v >> 12 & 63]), put((u8)A[v >> 6 & 63]), put((u8)A[v & 63]);
    }
    if (n - i == 1) {
      const u32 v = (u32)p[i] << 16;
      put((u8)A[v >> 18]), put((u8)A[v >> 12 & 63]);
      if (pad) put('='), put('=');
    } else if (n - i == 2) {
      const u32 v = (u32)p[i] << 16 | (u32)p[i + 1] << 8;
      put((u8)A[v >> 18]), put((u8)A[v >> 12 & 63]), put((u8)A[v >> 6 & 63]);
      if (pad) put('=');
    }
  }
  // compressing: where text of a JPEG image's start (FF D8 FF: base64's
  // "/9j/", the URL's "_9j_", hex's "ffd8ff" or "FFD8FF", version 53's
  // ASCII85 "s4I" and two digits) starts in src[a, b); b if nowhere
  size_t tx_find(size_t a, size_t b) {
    fill(b + kTxRun + 6);
    const size_t n = src.size();
    size_t r = b;
    if (tf_b == src_off + b && tf_from <= src_off + a && tf_r >= src_off + a)
      r = (size_t)(tf_r - src_off);  // (looked for before)
    else {
    for (size_t t = a + 1; t < Min(b + 1, n);) {  // base64: the '9', at the start + 1
      const u8* q = (const u8*)memchr(src.data() + t, '9', Min(b + 1, n) - t);
      if (!q) break;
      t = (size_t)(q - src.data());
      if (t + 2 < n && src[t + 1] == 'j' && src[t - 1] == src[t + 2] && (src[t - 1] == '/' || src[t - 1] == '_')) {
        r = t - 1;
        break;
      }
      if (t >= a + 2 && t + 3 < n && src[t - 1] == '/' && src[t - 2] == '\\' && src[t + 1] == 'j' && src[t + 2] == '\\' && src[t + 3] == '/') {
        r = t - 2;  // (JSON's "\/9j\/")
        break;
      }
      t++;
    }
    for (size_t t = a + 3; t < Min(r + 3, n);) {  // hex: the '8', at the start + 3 (before r)
      const u8* q = (const u8*)memchr(src.data() + t, '8', Min(r + 3, n) - t);
      if (!q) break;
      t = (size_t)(q - src.data());
      if (t + 2 < n && (!memcmp(src.data() + t - 3, "ffd8ff", 6) || !memcmp(src.data() + t - 3, "FFD8FF", 6))) {
        r = t - 3;
        break;
      }
      t++;
    }
    for (size_t t = a + 1; t < Min(r + 1, n);) {  // ASCII85: the '4', at the start + 1 (before r)
      const u8* q = (const u8*)memchr(src.data() + t, '4', Min(r + 1, n) - t);
      if (!q) break;
      t = (size_t)(q - src.data());
      if (pj_a85_at(src.data(), n, t - 1)) {
        r = t - 1;
        break;
      }
      t++;
    }
    for (size_t t = a + 1; t < Min(r + 1, src.size());) {  // a C array: the 'x', at the start + 1 (before r)
      const u8* q = (const u8*)memchr(src.data() + t, 'x', Min(r + 1, src.size()) - t);
      if (!q) break;
      t = (size_t)(q - src.data());
      if (src[t - 1] == '0' && t + 2 < src.size() && (src[t + 1] | 32) == 'f' && (src[t + 2] | 32) == 'f') {
        fill(t + 1024);  // (its next two bytes, their separators' indents too)
        if (pj_carr_at(src.data(), src.size(), t - 1)) {
          r = t - 1;
          break;
        }
      }
      t++;
    }
    tf_from = src_off + a, tf_b = src_off + b, tf_r = src_off + r;
    }
    tx_gen = false;
    {  // a block of base64 (before r): kTxRun of its characters after one not
       // its (looked at every kTxRun bytes: a run so long holds one of them)
      const u8* p = src.data();
      const size_t e = Min(r, n >= kTxRun ? n - kTxRun + 1 : (size_t)0);
      for (size_t t = Max(a, (size_t)(Max(tx_gen_to, src_off) - src_off)); t < e;) {
        const size_t z = t + kTxRun - 1;
        if (!pj_b64c(p[z])) {
          t = z + 1;
          continue;
        }
        size_t c = z, m = z + 1;
        while (c > t && pj_b64c(p[c - 1])) c--;
        while (m < n && m < c + kTxRun && pj_b64c(p[m])) m++;
        const bool at = m == c + kTxRun && c < r && pj_b64_at(p, n, c);  // (at r: the text of an image's there)
        while (m < n && pj_b64c(p[m])) m++;  // (its end; or a run too short, or one that began before)
        if (at && (m >= n || (m - c) * 3 / 4 >= kTxRawMin || p[m] == '\r' || p[m] == '\n')) {  // (not one line too short to be taken)
          r = c, tx_gen = true;
          break;
        }
        t = m + 1;
      }
      if (!tx_gen) tx_gen_to = Max(tx_gen_to, src_off + e);  // (none before e)
    }
    tx_http = 0;
    if (r == b && tx_dcm_at(a, b))
      r = b - 8;  // (version 99)
    else if (r == b && (tx_http = tx_http_at(a, b)))
      r = b - tx_http;  // (version 114)
    return r;
  }
  // (version 114) a hex digit's value (-1: none), and in up whether it is
  // an upper-case letter (1), a lower-case one (0) or a digit (-1)
  static int tx_hexv(u8 c, int& up) {
    up = -1;
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return up = 0, c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return up = 1, c - 'A' + 10;
    return -1;
  }
  // (version 114) an HTTP chunk's length line at src[s] (its digits, no 0
  // before them, of one case, then CR LF): its length in l, its case in up
  // (-1: digits alone), the line's length (0: none)
  size_t tx_http_line(size_t s, u64& l, int& up) {
    fill(s + 10);
    l = 0, up = -1;
    size_t d = 0;
    int v, u;
    for (; d < 8 && s + d < src.size() && (v = tx_hexv(src[s + d], u)) >= 0; d++) {
      if (u >= 0) {
        if (up >= 0 && u != up) return 0;
        up = u;
      }
      l = l * 16 + (u64)v;
    }
    if (!d || d > 7 || (d > 1 && src[s] == '0') || s + d + 2 > src.size() || src[s + d] != '\r' || src[s + d + 1] != '\n') return 0;
    return d + 2;
  }
  static constexpr u64 kHttpMin = 16, kHttpMax = (u64)1 << 24;  // (version 114) an HTTP chunk's length to start a text part, at least, and any's at most
  // (version 114) compressing: whether the image at src[b] (FF D8 FF)
  // starts an HTTP chunk's bytes (chunked transfer coding, RFC 9112 7.1:
  // after CR LF, its length in hex and CR LF; kHttpMin or more) that the
  // next chunk's go on from: the length of its line (0 if not)
  size_t tx_http_at(size_t a, size_t b) {
    if (b < a + 5 || b + 3 > src.size() || src[b] != 0xFF || src[b + 1] != 0xD8 || src[b + 2] != 0xFF || src[b - 1] != '\n' || src[b - 2] != '\r') return 0;
    size_t s = b - 2;
    int u;
    while (s > a + 2 && b - 2 - s < 8 && tx_hexv(src[s - 1], u) >= 0) s--;
    if (s == b - 2 || src[s - 1] != '\n' || src[s - 2] != '\r') return 0;
    u64 L, l;
    int up, up2;
    if (tx_http_line(s, L, up) != b - s || L < kHttpMin || L > kHttpMax) return 0;
    fill(b + L + 2 + 10);
    if (b + L + 2 > src.size() || src[b + L] != '\r' || src[b + L + 1] != '\n') return 0;
    return tx_http_line(b + L + 2, l, up2) && l && l <= kHttpMax && !(up >= 0 && up2 >= 0 && up != up2) ? b - s : 0;
  }
  // (version 114) compressing: tx_scan() of HTTP chunks from src[k]
  // (tx_http_at()'s): their bytes up to the last (length 0), a line not a
  // chunk's, one in the other case, or the input's end (inside a chunk's
  // bytes: that chunk's taken as cut short)
  size_t tx_scanh(size_t k, u64& form, size_t& ext) {
    tx_bytes.clear(), tx_chunks.clear();
    size_t p = k;
    int up = -1;
    for (;;) {
      u64 l;
      int u;
      const size_t h = tx_http_line(p, l, u);
      if (!h || !l || l > kHttpMax || (u >= 0 && up >= 0 && u != up) || tx_bytes.size() + l > ((size_t)1 << 28) || tx_chunks.size() >= ((size_t)1 << 24)) break;
      fill(p + h + l + 2);
      size_t m = (size_t)l + 2;  // (its bytes and CR LF)
      if (p + h + l + 2 > src.size()) {
        if (!in_eof || p + h + l <= src.size()) break;  // (its CR LF cut short, or not at the input's end: raw)
        m = src.size() - p - h;  // (its bytes cut short at the input's end)
        if (!m) break;
      } else if (src[p + h + l] != '\r' || src[p + h + l + 1] != '\n')
        break;
      if (u >= 0) up = u;
      tx_bytes.append(src.data() + p + h, Min(m, (size_t)l));
      tx_chunks.push_back((u32)l);
      p += h + m;
      if (m < l) break;
    }
    ext = p - k;
    form = (u64)tx_chunks.size() << 16 | 7u << 4 | (up == 1 ? 2u : 1u) << 1;
    // (tx_http_put() writes these bytes again as they are: lengths in
    // hex of one case, no 0 before them; no copy made to compare)
    return tx_chunks.size() < 2 ? 0 : p - k;
  }
  // (version 99) compressing: whether the image at src[b] (FF D8 FF, b not
  // before a + 8) starts a DICOM item's bytes (after FE FF 00 E0 and its
  // length L, little-endian) that the next item's go on from (its length
  // 1 to L, not a frame's of its own: its bytes not FF D8 FF)
  bool tx_dcm_at(size_t a, size_t b) {
    if (b < a + 8 || b + 3 > src.size() || src[b] != 0xFF || src[b + 1] != 0xD8 || src[b + 2] != 0xFF) return false;
    auto item = [&](size_t q) { return src[q] == 0xFE && src[q + 1] == 0xFF && src[q + 2] == 0x00 && src[q + 3] == 0xE0; };
    auto len = [&](size_t q) { return (u32)src[q + 4] | (u32)src[q + 5] << 8 | (u32)src[q + 6] << 16 | (u32)src[q + 7] << 24; };
    if (!item(b - 8)) return false;
    const u32 L = len(b - 8);
    if (L < kDcmMin || L > kDcmMax) return false;
    fill(b + L + 11);
    if (b + L + 11 > src.size() || !item(b + L)) return false;
    const u32 l = len(b + L);
    return l && l <= L && !(src[b + L + 8] == 0xFF && src[b + L + 9] == 0xD8 && src[b + L + 10] == 0xFF);
  }
  static constexpr u32 kDcmMin = 64, kDcmMax = (u32)1 << 24;  // (version 99) a DICOM item's length to start a text part, at least and at most
  // (version 99) compressing: tx_scan() of DICOM items from src[k] (tx_dcm_at()'s):
  // their bytes while each is as long as the first, to one shorter, an
  // item cut short or what is not an item
  size_t tx_scand(size_t k, u64& form, size_t& ext) {
    auto len = [&](size_t q) { return (u32)src[q + 4] | (u32)src[q + 5] << 8 | (u32)src[q + 6] << 16 | (u32)src[q + 7] << 24; };
    const u32 L = len(k);
    tx_bytes.clear();
    size_t p = k;
    for (;;) {
      fill(p + 8);
      if (p + 8 > src.size() || src[p] != 0xFE || src[p + 1] != 0xFF || src[p + 2] != 0x00 || src[p + 3] != 0xE0) break;
      const u32 l = len(p);
      if (!l || l > L || tx_bytes.size() + l > ((size_t)1 << 28)) break;
      fill(p + 8 + l);
      if (p + 8 + l > src.size()) break;  // (cut short: that item raw)
      tx_bytes.append(src.data() + p + 8, l);
      p += 8 + l;
      if (l < L) break;
    }
    ext = p - k;
    form = (u64)L << 16 | 7u << 4;
    // (tx_encode() writes these bytes again as they are: each item L long
    // but the last, the items read here no longer, the last as long as it
    // is; no copy made to compare)
    return tx_bytes.size() < 8 ? 0 : p - k;
  }
  // compressing: the text at src[k] (tx_find()'s), decoded into tx_bytes,
  // if it is text that tx_encode() writes again: its length (0 if not), its
  // form; in ext how far it reaches. Its lines are of one length but the
  // last, which may be shorter; an empty line, a longer one or another line
  // end ends it. Text that ends inside a quantum (cut short, or a character
  // not of its alphabet) leaves the characters of its last bytes out.
  size_t tx_scan(size_t k, u64& form, size_t& ext) {
    if (!tx_gen && src[k] == 's') return tx_scan85(k, form, ext);
    if (!tx_gen && src[k] == '0') return tx_scanc(k, form, ext);
    if (!tx_gen && src[k] == 0xFE) return tx_scand(k, form, ext);
    if (!tx_gen && tx_http) return tx_scanh(k, form, ext);
    u32 g = 0;  // (a block of base64: its URL's alphabet if '-' or '_' comes before '+' or '/' in its next 4096 bytes)
    for (size_t i = k; tx_gen && i < Min(src.size(), k + 4096); i++) {
      const u8 b = src[i];
      if (b == '+' || b == '/' || b == '-' || b == '_') {
        g = b == '-' || b == '_';
        break;
      }
      if (!pj_b64c(b) && b != '\r' && b != '\n' && !((b == ' ' || b == '\t') && (src[i - 1] == '\n' || src[i - 1] == ' ' || src[i - 1] == '\t'))) break;  // (its end)
    }
    const u32 enc = tx_gen ? g : src[k] == '/' ? 0 : src[k] == '_' ? 1 : src[k] == 'f' ? 2 : src[k] == 'F' ? 3 : 4;
    const bool hex = enc == 2 || enc == 3;
    const int bits = hex ? 4 : 6;  // (a symbol's)
    const size_t qn = hex ? 2 : 4;  // (a quantum's symbols)
    int v;
    ext = 0;
    if (k && (tx_val(src[k - 1], enc) >= 0 || (enc == 4 && k > 1 && src[k - 1] == '/' && src[k - 2] == '\\'))) return 0;  // (inside text; after '=', as "key=" before it, not)
    const size_t cap = (size_t)1 << 28;  // (symbols, at most)
    size_t p = k, end = k, L = 0, lines = 0, n = 0, lm = 0;  // (lm: the last line's symbols)
    size_t at[4] = {0, 0, 0, 0};  // (where the last symbols start, at[symbol & 3])
    int eol = -1;
    size_t ind = 0;  // (the spaces or tabs that start the lines after the first)
    u8 ic = ' ';
    for (;;) {  // a line
      size_t m = 0, c;
      size_t at2[4];
      memcpy(at2, at, sizeof at);
      while ((c = tx_sym(p, enc, v))) {
        at2[(n + m) & 3] = p;
        p += c, m++;
        if (n + m > cap) return 0;
      }
      if (lines && (m == 0 || m > L)) break;  // (it ended with the line before)
      n += m, end = p, lines++, lm = m;
      memcpy(at, at2, sizeof at);
      if (lines == 1) L = m;
      if (m < L) break;  // the last line
      fill(p + 6);
      int e = 0;  // (the longest that matches)
      size_t el = 0;
      for (int t = 0; t < 7; t++) {
        const size_t l = strlen(kTxEol[t]);
        if (l > el && p + l <= src.size() && !memcmp(src.data() + p, kTxEol[t], l)) e = t, el = l;
      }
      if (!el) break;
      fill(p + el + 256);
      const u8 c0 = p + el < src.size() && src[p + el] == '\t' ? '\t' : ' ';
      size_t id = 0;
      while (id < 255 && p + el + id < src.size() && src[p + el + id] == c0) id++;
      if (eol >= 0 && (e != eol || id != ind || (id && c0 != ic))) break;
      eol = e, ind = id, ic = c0;
      p += el + id;
    }
    fill(end + 2);
    ext = end - k;
    size_t q = 0;
    while (!hex && q < 2 && end + q < src.size() && src[end + q] == '=') q++;
    if (q && (n + q) % 4) q = 0;  // (not its padding)
    if (n < 8) return 0;
    // decoded (the bits past the last byte zero, as tx_encode() writes them)
    tx_bytes.clear();
    tx_bytes.reserve(n * (size_t)bits / 8 + 2);
    u32 acc = 0;
    int nb = 0;
    const size_t el = eol < 0 ? 1 : strlen(kTxEol[eol]) + ind;
    for (size_t i = k; i < end;) {
      const size_t c = tx_sym(i, enc, v);
      if (!c) {  // a line's end
        i += el;
        continue;
      }
      i += c;
      acc = acc << bits | (u32)v, nb += bits;
      if (nb >= 8) nb -= 8, tx_bytes.push_back((u8)(acc >> nb));
      acc &= (1u << nb) - 1;
    }
    if (acc || n % qn == 1) {  // (cut short: the characters of its last bytes raw)
      const size_t r = n % qn;
      if (q || lm <= r) return 0;
      n -= r, end = at[n & 3];
      tx_bytes.resize(n / qn * (qn * (size_t)bits / 8));
    }
    form = lines > 1 ? tx_mkform(L, ind, ic == '\t', enc, (u64)eol, q > 0) : tx_mkform(0, 0, false, enc, 0, q > 0);
    tx_text.clear();
    tx_encode(tx_bytes.data(), tx_bytes.size(), form, tx_text);
    if (!tx_text.same(src.data() + k, end + q - k)) return 0;
    return end + q - k;
  }
  // compressing: tx_scan() of ASCII85 text (enc 5, version 53: Adobe's, as
  // PostScript's and PDF's ASCII85Decode read it; four zero bytes as 'z' or
  // in digits, the form's pad), its lines of one length but the first,
  // which may start further on (as after "<~": c0), and the last; its line
  // ends LF, CR LF or CR. A group that is none (a 'z' inside one, a value
  // of 2^32 or more) ends it, as does a last digit alone; a last group of
  // fewer digits that tx_encode() does not write again (cut short) leaves
  // its characters out.
  size_t tx_scan85(size_t k, u64& form, size_t& ext) {
    ext = 0;
    if (k && pj_a85(src[k - 1]) >= 0) return 0;  // (inside text)
    const size_t cap = (size_t)1 << 28;  // (characters, at most)
    size_t p = k, end = k, L = 0, c0 = 0, lines = 0, n = 0;
    int eol = -1;
    size_t ind = 0;
    u8 ic = ' ';
    for (;;) {  // a line
      size_t m = 0;
      for (;; m++) {
        if (p + m >= src.size()) fill(p + m + 4096);
        if (p + m >= src.size() || pj_a85(src[p + m]) < 0) break;
        if (n + m >= cap) return 0;
      }
      if (lines == 1 && m > L && m - L <= 255) c0 = m - L, L = m;  // (the first line started at column c0)
      if (lines && (m == 0 || m > L)) break;  // (it ended with the line before)
      n += m, p += m, end = p, lines++;
      if (lines == 1) L = m;
      if (m < L) break;  // the last line
      fill(p + 2 + 256);
      int e = -1;
      size_t el = 0;
      for (int t = 0; t < 3; t++) {
        const size_t l = strlen(kTxEol[t]);
        if (l > el && p + l <= src.size() && !memcmp(src.data() + p, kTxEol[t], l)) e = t, el = l;
      }
      if (!el) break;
      const u8 c1 = p + el < src.size() && src[p + el] == '\t' ? '\t' : ' ';
      size_t id = 0;
      while (id < 255 && p + el + id < src.size() && src[p + el + id] == c1) id++;
      if (eol >= 0 && (e != eol || id != ind || (id && c1 != ic))) break;
      eol = e, ind = id, ic = c1;
      p += el + id;
    }
    fill(end + 2);
    ext = end - k;
    if (n < 10) return 0;
    // decoded, group by group (ge: where the last whole one ends)
    const size_t el = eol < 0 ? 1 : strlen(kTxEol[eol]) + ind;
    tx_bytes.clear();
    tx_bytes.reserve(n / 5 * 4 + 4);
    bool zs = false, z0 = false;  // ('z' seen; four zero bytes in digits seen)
    u64 w = 0;
    int g = 0;  // (the group's digits so far)
    size_t ge = k, i = k;
    while (i < end) {
      const int d = pj_a85(src[i]);
      if (d < 0) {  // a line's end
        i += el;
        continue;
      }
      if (d == 85) {
        if (g) break;
        zs = true, i++, ge = i;
        for (int j = 0; j < 4; j++) tx_bytes.push_back(0);
        continue;
      }
      w = w * 85 + (u64)d, g++, i++;
      if (g == 5) {
        if (w >> 32) break;
        z0 |= !w;
        for (int j = 3; j >= 0; j--) tx_bytes.push_back((u8)(w >> 8 * j));
        w = 0, g = 0, ge = i;
      }
    }
    if (zs && z0) return 0;
    const size_t whole = tx_bytes.size();
    if (i < end || g == 1) {
      end = ge;
    } else if (g) {  // the last group: g digits of g - 1 bytes
      u64 v = w;
      for (int j = g; j < 5; j++) v = v * 85 + 84;
      if (v >> 32)
        end = ge;
      else
        for (int j = 3; j > 4 - g; j--) tx_bytes.push_back((u8)(v >> 8 * j));
    }
    if (tx_bytes.size() < 8) return 0;
    form = lines > 1 ? tx_mkform(L, ind, ic == '\t', 5, (u64)eol, zs) | (u64)c0 << 48 : tx_mkform(0, 0, false, 5, 0, zs);
    for (int t = 0; t < 2; t++) {
      tx_text.clear();
      tx_encode(tx_bytes.data(), tx_bytes.size(), form, tx_text);
      if (tx_text.same(src.data() + k, end - k)) return end - k;
      if (tx_bytes.size() == whole) break;
      tx_bytes.resize(whole), end = ge;  // (cut short: the last group's characters raw)
    }
    return 0;
  }
  // compressing: tx_scan() of a C array's hex bytes (enc 6, version 54: as
  // xxd -i writes them, "0xff, 0xd8, ..."): each "0x" and two hex digits of
  // one case; between two, a comma and a space or not, at a line's end a
  // comma, a space or not, the line's end (LF, CR LF or CR) and its indent;
  // lines of one length but the first, which may start further on (c0, as
  // where the image starts within an array), and the last; a comma after
  // the last byte or not. The text the first lines' form gives ends where
  // the input departs from it (the bytes before as text, the rest raw).
  size_t tx_scanc(size_t k, u64& form, size_t& ext) {
    ext = 0;
    const size_t cap = (size_t)1 << 26;  // (bytes, at most)
    tx_bytes.clear();
    int up = -1, sp = -1, lsp = -1, eol = -1;
    size_t ind = 0, L1 = 0, L2 = 0, lines = 1, m = 0, p = k, end = k;
    u8 ic = ' ';
    for (bool go = true; go;) {
      fill(p + 6);
      const int v = pj_ctok(src.data(), src.size(), p);
      if (v < 0) break;
      for (int j = 2; j < 4; j++)
        if (src[p + j] > '9') {
          const int u = src[p + j] < 'a';
          if (up < 0)
            up = u;
          else if (up != u)
            go = false;
        }
      if (!go) break;
      tx_bytes.push_back((u8)v), p += 4, end = p, m++;
      if (tx_bytes.size() >= cap) break;
      fill(p + 4 + 256);
      if (p >= src.size() || src[p] != ',') break;
      const size_t q = p + 1;
      const bool s = q < src.size() && src[q] == ' ';
      fill(q + s + 6);
      if (pj_ctok(src.data(), src.size(), q + s) >= 0) {  // within the line
        if (sp < 0) sp = s;
        p = q + s;
        continue;
      }
      int e = -1;
      size_t el = 0;
      for (int t = 0; t < 3; t++) {
        const size_t l = strlen(kTxEol[t]);
        if (l > el && q + s + l <= src.size() && !memcmp(src.data() + q + s, kTxEol[t], l)) e = t, el = l;
      }
      if (e < 0) break;
      const size_t r = q + s + el;
      const u8 c1 = r < src.size() && src[r] == '\t' ? '\t' : ' ';
      size_t id = 0;
      while (id < 255 && r + id < src.size() && src[r + id] == c1) id++;
      fill(r + id + 6);
      if (pj_ctok(src.data(), src.size(), r + id) < 0) break;
      if (lines == 1) L1 = m, lsp = s, eol = e, ind = id, ic = c1;
      if (lines == 2) L2 = m;
      lines++, m = 0, p = r + id;
    }
    ext = end - k;
    size_t n = tx_bytes.size();
    if (n < 8) return 0;
    // the lines' length: the second's (of two, the longer); the first's start
    size_t L = 0, c0 = 0;
    if (lines > 1) {
      L = lines == 2 ? Max(L1, m) : Max(L1, L2);
      c0 = L - L1;
      if (L < 4 || c0 > 255) return 0;
    }
    const u64 fl = (u64)(up > 0) | (u64)(sp > 0) << 1 | (u64)(lines > 1 && lsp > 0) << 2;
    form = (lines > 1 ? tx_mkform(L, ind, ic == '\t', 6, (u64)eol, false) : tx_mkform(0, 0, false, 6, 0, false)) | (u64)c0 << 48 | fl << 56;
    const bool last = end < src.size() && src[end] == ',';
    tx_text.clear();
    tx_encode(tx_bytes.data(), n, form | (u64)last << 59, tx_text);
    if (tx_text.same(src.data() + k, end + last - k)) return form |= (u64)last << 59, end + last - k;
    // where they part: the most bytes whose text comes before it
    size_t d = 0;
    const size_t lim = Min(end + last - k, tx_text.size());
    while (d < lim && tx_text[d] == src[k + d]) d++;
    const size_t el = lines > 1 ? strlen(kTxEol[eol]) : 0;
    auto tlen = [&](size_t t) -> size_t {  // (t bytes' text, no comma after)
      if (!t) return 0;
      const size_t br = L ? (c0 + t - 1) / L : 0;
      return 4 * t + (t - 1 - br) * (1 + (fl >> 1 & 1)) + br * (1 + (fl >> 2 & 1) + el + ind);
    };
    size_t lo = 0, hi = n;
    while (lo < hi) {
      const size_t t = (lo + hi + 1) / 2;
      if (tlen(t) <= d)
        lo = t;
      else
        hi = t - 1;
    }
    if (lo < 8) return 0;
    n = lo, tx_bytes.resize(n);
    tx_text.clear();
    tx_encode(tx_bytes.data(), n, form, tx_text);
    return tx_text.same(src.data() + k, tlen(n)) ? tlen(n) : 0;
  }
  // compressing: the text at src[k], a part of kind 6 if its bytes start
  // with a JPEG image pjpg codes (its parts the images in them that pjpg
  // codes, and raw bytes): the text's length, else 0 and in skip the bytes
  // that become raw
  size_t tx_try(size_t raw, size_t k, size_t& skip) {
    u64 form = 0;
    size_t ext;
    const bool dcm = !tx_gen && src[k] == 0xFE;
    const size_t hl = tx_gen ? 0 : tx_http;
    const size_t T = tx_scan(k, form, ext);
    skip = dcm ? 8 : hl ? hl : Max(ext, (size_t)4);  // (no other image starts inside its text but at a line's start; DICOM items' and HTTP chunks': the image then tried alone)
    if (!T) return 0;
    fill(k + T + ((size_t)1 << 20) + ((size_t)1 << 16));  // (next_form() looks past the text)
    tx_T = T;
    // the bytes in src's place: candidates parsed, and tables-only streams
    // looked for, in them alone
    src.swap(tx_bytes);
    const u64 so = src_off, qt = qs_to;
    const bool ie = in_eof;
    int qsv[4][64];
    bool qso[4];
    memcpy(qsv, qs, sizeof qs), memcpy(qso, qs_ok, sizeof qs_ok);
    tx_at = args.base + so + k;
    src_off = 0, in_eof = true, qs_to = 0;
    tx_in = true, tx_said = false, tx_form = form, tx_raw = raw, tx_k = k;
    const size_t D = src.size();
    size_t sk, n = 0, i = 0;
    tx_lead = 0;
    if (!tx_gen)
      n = try_jpeg(0, sk);
    else  // (a block of base64: its first image that pjpg codes, its bytes before it raw)
      while (i + 3 <= D) {
        const u8* q = (const u8*)memchr(src.data() + i, 0xFF, D - 2 - i);
        if (!q) break;
        const size_t j = (size_t)(q - src.data());
        if (src[j + 1] != 0xD8 || src[j + 2] != 0xFF) {
          i = j + 1;
          continue;
        }
        tx_lead = j, n = try_jpeg(j, sk);
        if (n) {
          n += j;
          break;
        }
        qs_see(j), i = j + sk, st_rejected++;
      }
    // (one with none: its bytes raw if they look no dearer than its text, an
    // order-0 code's bits and the part's kTxRawBits more, as a block's of
    // data, not words or hex that look like base64)
    if (!n && tx_gen && D >= kTxRawMin) {
      const u64 cb = pj_o0(src.data(), D, false) + ((u64)kTxRawBits << 16), ct = pj_o0(tx_bytes.data() + k, T, true);
      if (cb <= ct + ct / 64) tx_lead = D, tx_head(), n = D;
    }
    if (n) {
      size_t i = n, raw = n;
      while (i + 3 <= D) {
        const u8* q = (const u8*)memchr(src.data() + i, 0xFF, D - 2 - i);
        if (!q) break;
        const size_t j = (size_t)(q - src.data());
        if (src[j + 1] != 0xD8 || src[j + 2] != 0xFF) {
          i = j + 1;
          continue;
        }
        for (; raw < j; raw += Min(j - raw, (size_t)65536)) raw_part(src.data() + raw, Min(j - raw, (size_t)65536));
        const size_t l = try_jpeg(j, sk);
        if (l)
          i = j + l, raw = i;
        else
          qs_see(j), i = j + sk, st_rejected++;
      }
      for (; raw < D; raw += Min(D - raw, (size_t)65536)) raw_part(src.data() + raw, Min(D - raw, (size_t)65536));
    }
    tx_in = false;
    src.swap(tx_bytes);
    src_off = so, in_eof = ie, qs_to = qt;
    memcpy(qs, qsv, sizeof qs), memcpy(qs_ok, qso, sizeof qs_ok);
    if (!n) return 0;
    ts_add(tx_bytes.data(), tx_bytes.size());  // (version 114)
    crc = crcs.upd(crc, src.data() + k, T);
    st_text++;
    return T;
  }
  // the text's part begun (before its first image's kind), after the raw
  // bytes before it (in tx_bytes while src holds the text's bytes); its
  // bytes before that image raw
  void tx_head() {
    tx_in = false;
    for (size_t r = tx_raw; r < tx_k; r += Min(tx_k - r, (size_t)65536)) raw_part(tx_bytes.data() + r, Min(tx_k - r, (size_t)65536));
    tx_in = true;
    this->ctl(kCtlPart, kPartText);
    this->ctl(kCtlTextLen, (i64)src.size() - 1);  // (src: its bytes)
    this->ctl(kCtlTextForm, (i64)tx_form);
    if ((tx_form >> 4 & 7) == 7 && (tx_form >> 1 & 7))  // (version 114) HTTP chunks: the lengths of all but the last
      for (size_t c = 0; c < tx_chunks.size(); c++) this->ctl(kCtlChunk, (i64)tx_chunks[c] - 1);
    tx_said = true;
    for (size_t r = 0; r < tx_lead; r += Min(tx_lead - r, (size_t)65536)) raw_part(src.data() + r, Min(tx_lead - r, (size_t)65536));
  }

  // the input from src[i] on, as far as it goes, to at least n bytes
  // (fewer only at its end)
  void fill(size_t n) {
    while (src.size() < n && !in_eof) {
      size_t o = src.size();
      size_t k = Max(n - o, (size_t)1 << 16);
      src.resize(o + k);
      size_t got = this->read(src.data() + o, k);
      src.resize(o + got);
      if (got < k) in_eof = true;
    }
  }

  // compressing: dnl_walk() of the candidate at src[s] (within plim), the
  // input read as far as it needs
  uint dnl_ahead(size_t s) {
    for (size_t want = (size_t)1 << 16;; want *= 2) {
      fill(s + want);
      size_t n = src.size() > s ? src.size() - s : 0;
      if (plim) n = Min(n, plim);
      bool more;
      const uint h = dnl_walk(src.data() + s, n, more);
      if (!more || src.size() < s + want || (plim && n == plim)) return h;
    }
  }
  // jp parses the candidate at src[s]: its PJPG_QUIT or PJPG_ERR
  uint parse_candidate(size_t s) {
    parser_reset(jp, 1, arc_ver);
    for (auto& g : gaps) {  // (a resynchronising one's end the search's)
      g.got = 0, g.log = 0;
      if (g.rs != 1) g.mr = 0, g.end = 0;
    }
    jp->gp = gaps.data(), jp->n_gp = (uint)gaps.size();
    jp->dnl_hint = dnl_ahead(s);
    jp->jl_cs = ji.lscs;
    jp->f_noleft = noleft;
    jp->f_rix = 1;
    size_t fp = s;
    for (;;) {
      jp->t_src = src.data() + s;  // (the bytes read so far, for rs_find())
      jp->t_len = src.size() - s;
      if (plim && jp->t_len > plim) jp->t_len = plim;
      uint r = jp->coro_call(jp);
      if (r != 1) return r;
      if (fp >= src.size()) fill(fp + 1);
      size_t n = Min(src.size() - fp, ib.size());
      if (plim) n = Min(n, s + plim - fp);
      if (!n) jp->f_quit = 1;
      memcpy(ib.data(), src.data() + fp, n);
      fp += n;
      jp->feed(ib.data(), (uint)n);
    }
  }

  // whether jp's parse is an image pjpg codes (PLAN.md section 1); with
  // spans false, whatever its scans' data
  bool supported(bool spans = true) const {
    pjpg& p = *jp;
    // (cut: the input ended in or after its last scan, which is the only cut one)
    bool cut = p.n_spans && p.spans[p.n_spans - 1].cut;
    if (p.fatal_for_decoding() || !p.saw_SOI || !p.saw_SOF || (!p.eoi_reached && !cut)) return false;
    if (p.sof_hier || p.sof_diff) return false;  // (arithmetic coding too: M8)
    if (p.sof_lossless ? p.arith_code : p.data_precision != 8 && p.data_precision != 12) return false;
    if (p.n_frame != 1 || p.f_hier_seen) return false;
    if (p.num_components < 1 || p.num_components > 4) return false;
    if (!p.n_spans || p.slog_bad || !p.cpl[0]) return false;
    for (uint i = 0; spans && i < p.n_spans; i++)
      if (!p.spans[i].ok || (p.spans[i].cut && i + 1 < p.n_spans)) return false;
    for (int c = 0; c < p.num_components; c++) {
      const jpeg_component_info& ci = p.comp_info[c];
      if (ci.h_samp_factor < 1 || ci.h_samp_factor > 4 || ci.v_samp_factor < 1 || ci.v_samp_factor > 4) return false;
      if (!p.cpl[c]) return false;
    }
    return true;
  }

  // --- walking a header blob with jq
  void jq_start() {
    parser_reset(jq, 2, arc_ver);
    jq->jl_cs = ji.lscs;
    bool more;
    jq->dnl_hint = dnl_walk(blob.data(), blob.size(), more);
    jq->w_fq = nullptr, jq->w_cnt_only = 0, jq->w_dry = 0;
    jq->feed(blob.data(), (uint)blob.size());
    jq->f_quit = 1;
  }
  // the first walk: the frame and what its scans cover (into ji); false if
  // the blob is not one the writer can regenerate from
  bool walk_info() {
    u64 cm = ji.cut_mcus;
    const bool cs = ji.lscs;
    memset(&ji, 0, sizeof ji);
    ji.cut_mcus = cm, ji.lscs = cs;
    memset(ji.sh, 0xFF, sizeof ji.sh);  // (no scan yet)
    ji.stitch = true;
    scm.clear();
    jq_start();
    for (;;) {
      uint r = jq->coro_call(jq);
      if (r != PJPG_SCAN) {
        for (int c = 0; c < 4; c++)
          for (int k = 0; k < 64; k++) {
            if (ji.sh[c][k] == 0xFF) ji.sh[c][k] = 0;
            ji.shifted |= ji.sh[c][k] != 0;
          }
        return r == PJPG_QUIT && (cut_part ? !jq->eoi_reached : jq->eoi_reached) && ji.cut == cut_part && ji.nscans > 0 &&
               jq->at() == blob.size();
      }
      if (!jq->scan_ready) return false;
      const pjpg& p = *jq;
      if (!ji.nscans) {
        if (!jq->cap_geometry()) return false;
        ji.lossless = p.sof_lossless, ji.jls = p.sof_ls, ji.prec = p.data_precision;
        ji.nc = p.num_components;
        ji.X = (int)p.image_width, ji.Y = (int)p.image_height;
        ji.maxh = p.max_h_samp_factor, ji.maxv = p.max_v_samp_factor;
        for (int c = 0; c < ji.nc; c++) {
          ji.hs[c] = p.comp_info[c].h_samp_factor, ji.vs[c] = p.comp_info[c].v_samp_factor;
          ji.pw[c] = (int)p.cpw[c], ji.ph[c] = (int)p.cph[c];
          ji.bw[c] = (int)p.comp_info[c].width_in_blocks, ji.bh[c] = (int)p.comp_info[c].height_in_blocks;
        }
      }
      ji.nscans++;
      {
        uint m = p.comps_in_scan > 1 ? 16 : 0;
        for (int i = 0; i < p.comps_in_scan; i++) m |= 1u << (p.cs_cmp[i] & 3);
        m |= (uint)(p.Ss & 63) << 8 | (uint)(p.Se & 63) << 16 | (uint)(p.Ah & 15) << 24;
        // (a gap in it may resynchronise: pjpg's span rsok)
        if (!p.arith_code && !p.restart_interval && !p.sof_lossless && !p.sof_ls &&
            (!p.Ah ? !p.Ss || p.progressive_mode : p.Ss && p.progressive_mode))
          m |= 1u << 28;
        scm.push_back((u32)m);
      }
      if (ji.lossless) {  // each component in one scan; the samples it codes
        // (version 18) a near-lossless JPEG-LS scan: of one component, or
        // interleaved (by lines or samples) of all in their order (the
        // model codes the samples in the scan's order, code_ll_group())
        if (ji.jls) {
          if (!jq->jl_params()) return false;
          ji.lslow |= jq->jl_low != 0;
          if (p.Ss) {
            if (p.Se) {
              if (p.comps_in_scan != ji.nc) return false;
              for (int i = 0; i < p.comps_in_scan; i++)
                if ((int)p.cs_cmp[i] != i) return false;
            }
            ji.lsnear = true;
          }
        }
        for (int i = 0; i < p.comps_in_scan; i++) {
          int c = (int)p.cs_cmp[i];
          if (c >= ji.nc || ji.ll_coded[c]) return false;
          ji.ll_coded[c] = true, ji.llsel[c] = (u8)p.Ss, ji.llpt[c] = (u8)p.Al;
          if (ji.jls) {
            ji.lsilv[c] = (u8)p.Se, ji.lsri[c] = (u32)p.restart_interval;
            ji.lsp[c][0] = jq->jl_maxval, ji.lsp[c][1] = jq->jl_t1, ji.lsp[c][2] = jq->jl_t2, ji.lsp[c][3] = jq->jl_t3;
            ji.lsp[c][4] = jq->jl_reset, ji.lsp[c][5] = jq->jl_rmx, ji.lsp[c][6] = (int)jq->jl_mask;
          }
          uint w, h;
          jq->ll_extent((uint)c, w, h);
          if (w > p.cpw[c] || h > p.cph[c]) return false;
          if (ji.lsnear && (w != p.image_width || h != p.image_height)) return false;
          ji.bw[c] = (int)w, ji.bh[c] = (int)h;
        }
        if (cut_part && (size_t)jq->at() == blob.size()) {  // the cut scan
          ji.cut = true, ji.cut_inter = p.comps_in_scan > 1;
          for (int i = 0; i < p.comps_in_scan; i++) ji.cut_dc[p.cs_cmp[i]] = true;
        }
        continue;
      }
      if (cut_part && (size_t)jq->at() == blob.size()) {  // the cut scan: the blob ends with its SOS
        ji.cut = true, ji.cut_inter = p.comps_in_scan > 1;
        for (int i = 0; i < p.comps_in_scan; i++) {
          int c = (int)p.cs_cmp[i];
          if (c >= ji.nc) return false;
          ji.cut_dc[c] = p.Ss == 0 && !ji.dc_coded[c];
          ji.cut_ac[c] = p.Se > 0 && !ji.ac_coded[c];
        }
      }
      for (int i = 0; i < p.comps_in_scan; i++) {
        int c = (int)p.cs_cmp[i];
        if (c >= ji.nc) return false;
        bool inter = p.comps_in_scan > 1;
        if (p.Ss == 0) ji.dc_coded[c] = true, ji.dc_int[c] |= inter;
        if (p.Se > 0) ji.ac_coded[c] = true, ji.ac_int[c] |= inter;
        {  // the coefficients this scan covers: their Al so far (a sequential scan's 0)
          int al = p.progressive_mode ? (p.Al < 13 ? p.Al : 13) : 0;  // (Al above 13 is not T.81's)
          int k1 = p.progressive_mode ? (p.Se < 63 ? p.Se : 63) : 63;
          for (int k = p.progressive_mode ? p.Ss : 0; k <= k1; k++) {
            u8& sh = ji.sh[c][jpeg_natural_order[k]];
            if (al < sh) sh = (u8)al;
          }
        }
        if (!ji.q_set[c]) {
          ji.q_set[c] = true;
          int qn = p.comp_info[c].quant_tbl_no;
          bool def = qn >= 0 && qn < 4 && !p.quant_tbl[qn].f_undef;
          for (int k = 0; k < 64; k++) ji.q[c][k] = def && p.quant_tbl[qn].quantval[k] ? p.quant_tbl[qn].quantval[k] : 1;
          ji.qn[c] = qn >= 0 && qn < 4 ? qn : -1, ji.qdef[c] = def;
        }
      }
    }
  }

  // The writer's host (jwrite.inc), in one of its modes
  template <int M>
  struct Host {
    static constexpr int kM = M;
    PjCoro* c;
    const u8* sp;    // verify: the source from the part's start
    size_t sn, si;   // its length, the next byte to compare
    const u8* lg;    // verify, code: the side log
    uint li, ln;     // the next entry, the end of this scan's
    size_t tail_end; // verify, code: where this scan's span ends (in the source)
    int sk;          // the scan kind (sd's sk)
    int rf;          // (version 27) code, restore: whether fill bytes come before the
                     // image's restart markers (-1: not yet coded, at its first)
    uint k, cm;      // the scan, (verify) the MCU being written
    bool bad;
    // (verify: where the source first differed, c->w_bad_at, its scan and
    // MCU)
    INLINE void fail() {
      if (M == kHostVerify && !bad) c->w_bad_at = si, c->w_bad_k = k, c->w_bad_m = cm;
      bad = true;
    }
    INLINE void at_mcu(uint m) {
      if (M == kHostVerify) cm = m;
    }
    // restore, verify: a sequential scan's MCUs to mend, or a progressive
    // DC scan's (no gaps or cut), written, or counted, by ranges in threads
    // (ws_run()); false where the writer writes them itself. Verifying,
    // where the bytes differ from the source's, the writer writes the scan
    // again itself, from its start, to find where (w_bad_at, w_bad_m), the
    // events and counts the threads took let go (the scan's counts start
    // from zero)
    bool seq_all(uint mend) {
      if constexpr (M == kHostRestore)
        return c->ws_run(*this, mend);
      else if constexpr (M == kHostVerify) {
        const size_t si0 = si, e0 = c->wv_ev.size(), ba = c->w_bad_at;
        const uint li0 = li, bk = c->w_bad_k, bm = c->w_bad_m;
        pjpg& p = *c->jq;
        if (bad || !c->ws_run(*this, mend)) return false;
        if (!bad && !p.w_err) return true;
        si = si0, li = li0, bad = false, c->wv_ev.n = e0;
        c->w_bad_at = ba, c->w_bad_k = bk, c->w_bad_m = bm;
        p.w_err = 0, p.w_acc = 0, p.w_nbits = 0;
        if (p.w_fq) memset(p.w_fq, 0, 2 * 4 * 256 * sizeof(u32));
        return false;
      } else
        return false;
    }
    // restore: a progressive AC scan's MCUs to mend (one component, no gaps
    // or cut) in its second pass, by ranges in threads (wp_run()), where its
    // first pass took their states (wp_pass1()); false where the writer
    // writes them itself. Verify: its two passes so (wv_prog()); where it
    // was not written or the bytes differ from the source's, as seq_all()
    bool prog_all(uint mend) {
      if constexpr (M == kHostRestore)
        return ph == 2 && c->wp_run(*this, mend);
      else if constexpr (M == kHostVerify) {
        if (bad) return false;
        const size_t si0 = si, e0 = c->wv_ev.size(), ba = c->w_bad_at;
        const uint li0 = li, bk = c->w_bad_k, bm = c->w_bad_m;
        pjpg& p = *c->jq;
        if (c->wv_prog(*this, mend) && !bad && !p.w_err) return true;
        si = si0, li = li0, bad = false, c->wv_ev.n = e0;
        c->w_bad_at = ba, c->w_bad_k = bk, c->w_bad_m = bm;
        p.w_err = 0, p.w_acc = 0, p.w_nbits = 0, p.w_eobrun = 0, p.w_nbe = 0;
        if (p.w_fq) memset(p.w_fq, 0, 2 * 4 * 256 * sizeof(u32));
        return false;
      } else
        return false;
    }
    // a gap's bytes (version 22): from here to the marker after it. The
    // side log goes on from where the capture's was at the gap: the
    // entries the writer took before it are those it codes, whatever they
    // were (damage just before the gap, its bits in the byte the gap
    // begins with, may have taken more or fewer than the capture made)
    void gap(const pjpg::pj_gap& g) {
      size_t n = 0;
      if (M != kHostRestore) li = g.log;
      if (ph == 1) return;
      if (M == kHostVerify) {
        c->wv_bad = true;
        if ((size_t)g.end < si || (size_t)g.end > sn || (g.rs && g.rb && (size_t)g.end >= sn)) {
          fail();
          return;
        }
        c->gap_raw += (size_t)g.end - si;
        si = (size_t)g.end;
        return;
      }
      if (M == kHostCode) n = (size_t)g.end - si;
      n = (size_t)c->ctl(kCtlGapLen, (i64)n);
      if (M == kHostRestore && n > ((size_t)1 << 30)) err_raise("corrupt stream: a gap of %zu bytes", n);
      c->st_gaps++, c->st_gap_bytes += n;
      for (size_t i = 0; i < n; i++) {
        u32 b = c->rbyte(true, kSectTail, (int)Min(i, (size_t)3), M == kHostCode ? sp[si + i] : 0);
        if (M == kHostRestore) c->out1((u8)b);
      }
      si += n;
    }
    // code, restore: a scan in two passes. 1: the end-of-band decisions,
    // which no table changes (restore: counting the symbols, its tables
    // perhaps placeholders; the decisions into c->elog); 2: the padding bits
    // (their number follows the code lengths) and the tail, writing. (Pass 1
    // left out where it decides nothing and counts nothing, walk_write().)
    // Verify: one pass, 0.
    int ph;
    size_t ei;  // restore, pass 2: the next of c->elog
    INLINE void put(u8 b) {
      if (ph == 1) return;
      if (M == kHostVerify) {
        if (si < sn && sp[si] == b)
          si++;
        else
          fail();
      } else if (M == kHostRestore)
        c->out1(b);
      else
        si++;
    }
    // n bytes, as put() each (ws_join())
    void putn(const u8* b, size_t n) {
      if (ph == 1 || !n) return;
      if (M == kHostVerify) {
        if (si + n <= sn && !memcmp(sp + si, b, n))
          si += n;
        else
          fail();
      } else if (M == kHostRestore)
        c->outn(b, n);
      else
        si += n;
    }
    u32 pad(u32 n) {
      u32 v = 0;
      if (ph == 1) {  // (the padding comes in pass 2)
        if (M != kHostRestore) li < ln ? (void)li++ : fail();
        return 0;
      }
      if (M != kHostRestore) {
        if (M == kHostVerify && n) c->wv_add(1, n, li, si);
        if (li < ln)
          v = lg[li++];
        else
          fail(), v = 0;
        v &= (1u << n) - 1;
        if (M == kHostVerify) return v;
      }
      if (!n) return 0;
      u32 ones = (1u << n) - 1;
      if (c->side(kSdPadOnes, (int)n, sk, v == ones)) return ones;
      for (int i = (int)n - 1; i >= 0; i--) v = (v & ~(1u << i)) | (u32)c->side(kSdPadBit, i, sk, v >> i & 1) << i;
      return v;
    }
    // the FF fill bytes the source has before the restart marker at its byte
    // i (T.81 B.1.1.2: any marker may follow fill bytes; libjpeg skips them)
    u32 fill_at(size_t i) const {
      size_t j = i;
      while (j < sn && sp[j] == 0xFF) j++;
      if (j - i < 2 || j >= sn || sp[j] < 0xD0 || sp[j] > 0xD7) return 0;
      return (u32)Min(j - i - 1, (size_t)kRstFillMax);
    }
    // (version 27) the fill bytes the writer writes before a restart
    // marker's FF: one decision for the image, at its first restart marker,
    // whether any of its markers has them (code: in the rest of the part),
    // and if so their number for each
    u32 rst() {
      if (ph == 1) return 0;
      u32 n = M == kHostRestore ? 0 : fill_at(si);
      if (M == kHostVerify) {
        c->wv_add(2, 0, li, si);
        return n;
      }
      if (rf < 0) {
        i64 v = 0;
        if (M == kHostCode)
          for (size_t i = si; i + 2 < sn && !v; i++) v = sp[i] == 0xFF && fill_at(i);
        v = c->ctl(kCtlRstFill, v);
        if (v < 0 || v > 1) err_raise("corrupt stream: a choice of fill bytes %lld", (long long)v);
        rf = (int)v;
      }
      if (!rf) {
        if (n) err_raise("internal: fill bytes before a restart marker not coded");
        return 0;
      }
      i64 v = c->ctl(kCtlRstN, (i64)n);
      if (v < 0 || v > (i64)kRstFillMax) err_raise("corrupt stream: %lld fill bytes", (long long)v);
      return (u32)v;
    }
    // (version 73) the bytes after a JPEG-LS restart interval's padding,
    // before its marker (CharLS a zero byte after a last 0xFF), as a scan's
    // tail (tail()): to the source's next marker (its fill bytes rst()'s)
    void itail() {
      size_t n = 0;
      if (ph == 1) return;
      if (M != kHostRestore) {
        size_t j = si;
        while (j + 1 < sn && !(sp[j] == 0xFF && sp[j + 1] >= 0x80)) j++;
        n = j + 1 < sn ? j - si : 0;
      }
      if (M == kHostVerify) {
        c->wv_bad = true;
        c->tail_raw += n;
        si += n;
        return;
      }
      int has = c->side(kSdTail, 1, sk, n > 0);
      if (!has) return;
      n = (size_t)c->ctl(kCtlTailLen, (i64)n - 1) + 1;
      if (M == kHostRestore && n > ((size_t)1 << 30)) err_raise("corrupt stream: a restart interval's tail of %zu bytes", n);
      for (size_t i = 0; i < n; i++) {
        u32 b = c->rbyte(true, kSectTail, (int)Min(i, (size_t)3), M == kHostCode ? sp[si + i] : 0);
        if (M == kHostRestore) c->out1((u8)b);
      }
      si += n;
    }
    u32 eob_end(int forced, u32 rule) {
      u32 v = 0;
      if (ph == 2) {  // as pass 1 decided
        if (M != kHostRestore) {
          if (li < ln)
            v = lg[li++];
          else
            fail();
          return forced >= 0 ? (u32)forced : v;
        }
        if (forced >= 0) return (u32)forced;
        if (ei >= c->elog.size()) {
          fail();
          return 0;
        }
        return c->elog[ei++];
      }
      if (M == kHostRestore && ph == 1 && forced < 0) {
        u32 d = (u32)c->side(kSdEob, (int)rule, sk, 0);
        c->elog.push_back((u8)d);
        return d;
      }
      if (M != kHostRestore) {
        if (M == kHostVerify && forced < 0) c->wv_add(0, rule, li, si);
        if (li < ln)
          v = lg[li++];
        else
          fail();
        if (M == kHostVerify || forced >= 0) return forced >= 0 ? (u32)forced : v;
      } else if (forced >= 0)
        return (u32)forced;
      return (u32)c->side(kSdEob, (int)rule, sk, (int)v);
    }
    void tail() {
      size_t n = 0;
      if (ph == 1) return;
      if (M == kHostVerify) {
        c->wv_add(3, 0, li, si);
        if (si > tail_end) {
          fail();
          return;
        }
        c->tail_raw += tail_end - si;
        si = tail_end;
        return;
      }
      if (M == kHostCode) n = tail_end - si;
      int has = c->side(kSdTail, 0, sk, n > 0);
      if (!has) return;
      n = (size_t)c->ctl(kCtlTailLen, (i64)n - 1) + 1;
      if (M == kHostRestore && n > ((size_t)1 << 30)) err_raise("corrupt stream: a scan's tail of %zu bytes", n);
      for (size_t i = 0; i < n; i++) {
        u32 b = c->rbyte(true, kSectTail, (int)Min(i, (size_t)3), M == kHostCode ? sp[si + i] : 0);
        if (M == kHostRestore) c->out1((u8)b);
      }
      si += n;
    }
  };
  // the decompressor's output, and its CRC
  // (a nested part's: into sink, which its image's blob takes)
  INLINE void out1(u8 b) {
    if (sink) return sink_put(&b, 1);
    crc = crcs.upd(crc, &b, 1);
    this->put(b);
  }
  void outn(const u8* p, size_t n) {
    if (sink) return sink_put(p, n);
    crc = crcs.upd(crc, p, n);
    this->write(p, n);
  }
  void sink_put(const u8* p, size_t n) {
    if (sink->size() + n > sink_lim) err_raise("corrupt stream: a nested image, or a text's bytes, too long");
    sink->append(p, n);
  }

  // Decompressing, the scan writer's sequential scans (no gaps or cut) by
  // ranges of MCUs, in threads where any of thr_free's is left: it is the
  // last thing a part's decompression does, alone, after the coding
  // threads have ended (main.jpg's 40 ms of 2.1 s). Each range its bits
  // unstuffed (pjpg::ws_chunk()), from the DC predictions the blocks before
  // it leave, or, with restart markers, from a restart interval's start;
  // then, in order, they are stuffed into one buffer, with each interval's
  // padding (h.pad()) and fill bytes (h.rst()) before its marker, decided
  // in the writer's order, into the output (the scan's last bits left to
  // the writer, for its padding). In a scan's first pass (its symbols
  // counted for an optimal table) each range's counts, added. Compressing,
  // the verify walk's scans the same way, compared with the source (its
  // symbols counted): big_420's 30 ms on one thread 9 ms. kWsMin: the
  // blocks a range, at least; kWsMax the ranges, at most
  static constexpr u64 kWsMin = 4096;
  static constexpr uint kWsMax = 32;
  Buf<u8> wsb[kWsMax];   // each range's bytes,
  Buf<u64> wse[kWsMax];  // the ends of its restart intervals before its last (pjpg::ws_chunk()'s ends),
  qword wsa[kWsMax];     // its last bits and
  uint wsn[kWsMax];      // their number
  Buf<u8> wso;           // the ranges' bytes stuffed
  Buf<u32> wsq;          // each range's symbol counts (2 * 4 * 256)
  // (compressing: the verify walk's, let go before the planes are coded,
  // which make the peak: big_420's 4 MB)
  void ws_free() {
    for (Buf<u8>& w : wsb) w.Quit(), w.Init();
    for (Buf<u64>& w : wse) w.Quit(), w.Init();
    wso.Quit(), wso.Init(), wsq.Quit(), wsq.Init();
    wpc.Quit(), wpc.Init(), wpv.Quit(), wpv.Init(), wpb.Quit(), wpb.Init(), elog.Quit(), elog.Init();
  }
  // (a progressive AC scan, wp_run()) the ranges planned for scan wpk (0:
  // none), the states its first pass took (wpi of them) at their first
  // MCUs (wpm), of wpe MCUs
  uint wpn, wpi, wpk, wpe, wpm[kWsMax];
  Buf<pjpg::wp_cap> wpc;
  Buf<u16> wpv;  // (wp_pass1()) each block's end (pjpg::wp_ev()'s ev)
  Buf<qword> wpb;  // and its correction bits (cb)
  // range i of n of mend MCUs (with restart interval ri, of ni intervals:
  // whole intervals)
  static void ws_range(uint n, uint mend, uint ri, uint ni, size_t i, uint& m0, uint& m1) {
    if (!ri)
      m0 = (uint)((u64)mend * i / n), m1 = (uint)((u64)mend * (i + 1) / n);
    else
      m0 = (uint)Min((u64)ni * i / n * ri, (u64)mend), m1 = (uint)Min((u64)ni * (i + 1) / n * ri, (u64)mend);
  }
  struct WsJob {
    PjCoro* c;
    uint n, mend, ri, ni;  // the ranges, the MCUs, the restart interval and the intervals
    u32* fq;               // (null: none counted)
    uint cnt;
    u8 ok[kWsMax];
    void range(size_t i, uint& m0, uint& m1) const { ws_range(n, mend, ri, ni, i, m0, m1); }
    static void run(void* a, size_t i) {
      WsJob& j = *(WsJob*)a;
      PjCoro& c = *j.c;
      uint m0, m1;
      j.range(i, m0, m1);
      u32* q = j.fq ? c.wsq.data() + i * 2048 : nullptr;
      if (q) memset(q, 0, 2048 * sizeof(u32));
      c.wsb[i].clear(), c.wse[i].clear();
      j.ok[i] = (u8)c.jq->ws_chunk(m0, m1, j.ri, c.wsb[i], c.wse[i], &c.wsa[i], &c.wsn[i], q, j.cnt);
    }
  };
  template <class H>
  bool ws_run(H& h, uint mend) {
    pjpg& p = *jq;
    const u64 nb = (u64)mend * (u64)p.blocks_in_MCU;
    if (nb < 2 * kWsMin || __atomic_load_n(&thr_free, __ATOMIC_RELAXED) <= 0) return false;
    WsJob j;
    j.c = this, j.mend = mend, j.ri = p.restart_interval, j.fq = p.w_fq, j.cnt = p.w_cnt_only;
    j.ni = j.ri ? (mend + j.ri - 1) / j.ri : 0;
    j.n = (uint)Min(nb / kWsMin, (u64)kWsMax);
    if (j.ri && j.n > j.ni) j.n = j.ni;
    if (j.n < 2) return false;
    if (j.fq) wsq.resize((size_t)j.n * 2048);
    par_for(j.n, WsJob::run, &j);
    for (uint i = 0; i < j.n; i++)
      if (!j.ok[i]) {
        p.w_err = 1;
        return true;
      }
    if (j.fq)
      for (uint i = 0; i < j.n; i++) {
        const u32* q = wsq.data() + (size_t)i * 2048;
        for (int s = 0; s < 2048; s++) j.fq[s] += q[s];
      }
    if (j.cnt) {
      p.w_nbits = 0;  // (pass 1: its padding none)
      return true;
    }
    ws_join(h, j.n, j.ri);
    return true;
  }
  // the n ranges' bytes (wsb, wse, wsa, wsn), stuffed, with their restart
  // intervals' padding, fill bytes and markers (restart interval ri: a
  // range ends one), into the output; the last bits left to the writer
  template <class H>
  void ws_join(H& h, uint n, uint ri) {
    pjpg& p = *jq;
    // (at most: each byte stuffed; an interval's last bits, padding and
    // marker 4 bytes, but for its fill bytes; a range's last bits 2)
    size_t tot = 8 * (size_t)n;
    for (uint i = 0; i < n; i++) tot += wsb[i].size() + 4 * wse[i].size();
    wso.clear(), wso.room(2 * tot + 64);
    u8* q = wso.data();
    u64 a = 0;  // the bits not yet a byte, b of them
    uint b = 0;
    auto emit = [&](u8 v) {
      *q++ = v;
      if (v == 0xFF) *q++ = 0;
    };
    auto out8 = [&](u64 o) {  // 8 bytes, the first o's highest
      const u64 x = ~o;
      if (!((x - 0x0101010101010101ull) & ~x & 0x8080808080808080ull)) {
        o = __builtin_bswap64(o);
        memcpy(q, &o, 8), q += 8;
      } else
        for (int k = 56; k >= 0; k -= 8) emit((u8)(o >> k));
    };
    auto bytes = [&](const u8* s, size_t n) {
      size_t k = 0;
      for (; k + 8 <= n; k += 8) {
        u64 w;
        memcpy(&w, s + k, 8);
        w = __builtin_bswap64(w);
        if (!b)
          out8(w);
        else
          out8(a << (64 - b) | w >> b), a = w & ((1ull << b) - 1);
      }
      for (; k < n; k++) emit((u8)(a << (8 - b) | (u64)s[k] >> b)), a = s[k] & ((1u << b) - 1);
    };
    auto bits = [&](u64 v, uint l) {  // (l to 7)
      a = a << l | v, b += l;
      if (b >= 8) b -= 8, emit((u8)(a >> b));
      a &= (1ull << b) - 1;
    };
    uint iv = 0;  // the restart intervals ended
    // (verifying: the bytes so far compared, as the writer's h.put() would
    // have before its h.pad() and h.rst(), which take where the source is)
    size_t fl = 0;
    auto sync = [&]() {
      if constexpr (H::kM == kHostVerify) {
        const size_t u = (size_t)(q - wso.data());
        h.putn(wso.data() + fl, u - fl), fl = u;
      }
    };
    // an interval's end (enc_scan()'s, at its restart marker)
    auto rst = [&]() {
      const uint n = (8 - (b & 7)) & 7;
      sync();
      bits(h.pad(n) & ((1u << n) - 1), n);
      sync();
      const u32 f = h.rst();
      if (f) {
        const size_t u = (size_t)(q - wso.data());
        wso.n = u, wso.room(u + f + 2 * tot + 64), q = wso.data() + u;
      }
      for (u32 k = 0; k < f; k++) *q++ = 0xFF;
      *q++ = 0xFF, *q++ = (u8)(0xD0 + (iv & 7)), iv++;
    };
    for (uint i = 0; i < n; i++) {
      const u8* s = wsb[i].data();
      size_t at = 0;
      for (const u64 e : wse[i]) {
        const size_t to = (size_t)(e >> 16);
        bytes(s + at, to - at), at = to;
        bits(e >> 8 & 255, e & 7);
        rst();
      }
      bytes(s + at, wsb[i].size() - at);
      bits(wsa[i], wsn[i]);
      if (ri && i + 1 < n) rst();
    }
    h.putn(wso.data() + fl, (size_t)(q - wso.data()) - fl);
    p.w_acc = a, p.w_nbits = b;
  }

  // Decompressing, a progressive AC scan (one component, no gaps or cut) by
  // ranges of blocks in threads, as a sequential scan (ws_run()), where any
  // of thr_free's is left (wp_plan()): its first pass's blocks in threads,
  // then on this thread its runs of end-of-bands (their decisions decoded)
  // and the state at each range's first block (wp_pass1()); its second pass
  // each range from that state in threads (pjpg::wp_chunk()), the ranges
  // joined (wp_run()). b4p (big_420 made progressive by jpegtran, 10
  // scans): the writer's 135 ms on one thread 42 ms with four
  void wp_plan(uint k) {
    pjpg& p = *jq;
    wpn = wpi = 0;
    if (!p.progressive_mode || p.Ss == 0 || p.arith_code || p.blocks_in_MCU != 1 || p.w_ngp || p.w_cut) return;
    const uint mend = p.MCUs_per_row * p.MCU_rows_in_scan, ri = p.restart_interval;
    const uint ni = ri ? (mend + ri - 1) / ri : 0;
    uint n = (uint)Min((u64)mend / kWsMin, (u64)kWsMax);
    if (ri && n > ni) n = ni;
    if (n < 2 || __atomic_load_n(&thr_free, __ATOMIC_RELAXED) <= 0) return;
    wpc.resize(n);
    for (uint i = 0; i < n; i++) {
      uint m1;
      ws_range(n, mend, ri, ni, i, wpm[i], m1);
    }
    wpc[0].eobrun = wpc[0].nbe = wpc[0].ei = 0;
    wpn = n, wpi = 1, wpk = k, wpe = mend;
  }
  // the first pass of the scan wp_plan() planned, its blocks by the ranges
  // in threads (pjpg::wp_ev(): their symbols but the runs' counted, how
  // each ends), then the runs of end-of-bands on this thread, their
  // decisions decoded and their symbols counted as enc_scan()'s first pass
  // does, the states at the ranges' starts taken (wpc). 0 where enc_scan()
  // would fail
  struct WeJob {
    PjCoro* c;
    uint n, mend, ri, ni;
    u8 ok[kWsMax];
    static void run(void* a, size_t i) {
      WeJob& j = *(WeJob*)a;
      PjCoro& c = *j.c;
      uint m0, m1;
      ws_range(j.n, j.mend, j.ri, j.ni, i, m0, m1);
      u32* q = c.wsq.data() + i * 2048;
      memset(q, 0, 2048 * sizeof(u32));
      j.ok[i] = (u8)c.jq->wp_ev(m0, m1, j.mend, j.ri, q, c.wpv.data(), c.wpb.data());
    }
  };
  template <class H>
  uint wp_pass1(H& h) {
    pjpg& p = *jq;
    if (!p.scan_ready || !p.cap_scan_begin() || !p.w_fq) return 0;
    const uint mend = wpe, ri = p.restart_interval, rf = p.Ah != 0, at = p.w_actbl();
    WeJob j;
    j.c = this, j.n = wpn, j.mend = mend, j.ri = ri, j.ni = ri ? (mend + ri - 1) / ri : 0;
    wpv.resize(mend);
    if (rf) wpb.resize(mend);
    wsq.resize((size_t)j.n * 2048);
    par_for(j.n, WeJob::run, &j);
    for (uint i = 0; i < j.n; i++)
      if (!j.ok[i]) return 0;
    u32* const fq = p.w_fq;
    for (uint i = 0; i < j.n; i++) {
      const u32* q = wsq.data() + (size_t)i * 2048;
      for (int s = 0; s < 2048; s++) fq[s] += q[s];
    }
    // the runs (w_eobrun, w_nbe, w_be: the correction bits packed, the
    // first the most significant)
    u32* const qe = fq + (4 + at) * 256;
    uint run = 0, nbe = 0;
    u64 bw[sizeof(p.w_be) / 64 + 1] = {};
    auto flush = [&]() {
      if (!run) return;
      qe[(pjpg::w_bitlen(run) - 1) << 4]++;
      run = 0;
      memset(bw, 0, ((nbe + 63) >> 6) * 8);
      nbe = 0;
    };
    const u16* ev = wpv.data();
    const qword* cb = wpb.data();
    uint ci = 1;  // the next range
    for (uint m = 0; m < mend; m++) {
      if (ri && m && m % ri == 0) flush();
      if (ci < wpn && m == wpm[ci]) {
        pjpg::wp_cap& c = wpc[ci++];
        c.eobrun = run, c.nbe = nbe, c.ei = (uint)elog.size();
        for (uint i = 0; i < nbe; i++) c.be[i] = (u8)(bw[i >> 6] >> (63 - (i & 63)) & 1);
      }
      const uint e = ev[m];
      if (e & 1) flush();
      if (!(e & 2)) continue;
      run++;
      uint rule = 0;
      if (rf) {
        const uint nb = e >> 3;
        if (nbe + nb > sizeof(p.w_be)) return 0;
        if (nb) {
          const u64 x = cb[m] << (64 - nb);
          const uint w = nbe >> 6, o = nbe & 63;
          bw[w] |= x >> o;
          if (o + nb > 64) bw[w + 1] |= x << (64 - o);
          nbe += nb;
        }
        rule = nbe > 937;
      }
      if (run == 0x7FFF)
        flush();
      else if (e & 4) {
        const u32 d = (u32)this->side(kSdEob, (int)rule, h.sk, 0);
        elog.push_back((u8)d);
        if (d) flush();
      }
    }
    flush();
    if (ci != wpn) return 0;
    wpi = wpn;
    return 1;
  }
  struct WpJob {
    PjCoro* c;
    uint n, mend, ri, ni;
    u8 ok[kWsMax];
    uint eo[kWsMax][3];
    static void run(void* a, size_t i) {
      WpJob& j = *(WpJob*)a;
      PjCoro& c = *j.c;
      uint m0, m1;
      ws_range(j.n, j.mend, j.ri, j.ni, i, m0, m1);
      c.wsb[i].clear(), c.wse[i].clear();
      j.ok[i] = (u8)c.jq->wp_chunk(m0, m1, j.mend, j.ri, c.wpc[i], c.elog.data(), (uint)c.elog.size(), c.wsb[i], c.wse[i], &c.wsa[i],
                                   &c.wsn[i], j.eo[i]);
    }
  };
  template <class H>
  bool wp_run(H& h, uint mend) {
    pjpg& p = *jq;
    if (wpn < 2 || wpi != wpn || wpk != h.k || wpe != mend) return wpn = 0, false;
    WpJob j;
    j.c = this, j.n = wpn, j.mend = mend, j.ri = p.restart_interval;
    j.ni = j.ri ? (mend + j.ri - 1) / j.ri : 0;
    wpn = 0;
    par_for(j.n, WpJob::run, &j);
    for (uint i = 0; i < j.n; i++) {
      // (each range ends with the state the next began with)
      const bool same = i + 1 == j.n || (j.eo[i][0] == wpc[i + 1].eobrun && j.eo[i][1] == wpc[i + 1].nbe && j.eo[i][2] == wpc[i + 1].ei);
      if (!j.ok[i] || !same) {
        p.w_err = 1;
        return true;
      }
    }
    ws_join(h, j.n, j.ri);
    p.w_eobrun = 0, p.w_nbe = 0, h.ei = j.eo[j.n - 1][2];
    return true;
  }

  // Compressing, the verify walk's progressive AC scan of mend MCUs (one
  // component, no gaps, cut or restart markers) by ranges in threads, as
  // restoring's two passes (wp_pass1(), wp_run()): the first pass's blocks
  // in threads; then on this thread its runs of end-of-bands, each of a
  // run's blocks taking a side log entry as h.eob_end() would, those not
  // forced their decisions (into elog, for the second pass, and their
  // events into wv_ev), the states at the ranges' starts taken; then the
  // second pass's ranges in threads, joined and compared with the source
  // (ws_join()). false where it was not written (the caller's to undo what
  // it did). big_444_prog's eight AC scans: 91 ms on four CPUs instead of
  // 97 on one (each block read in both passes: 209 ms of CPU)
  template <class H>
  bool wv_prog(H& h, uint mend) {
    pjpg& p = *jq;
    if (!p.w_fq || p.w_cnt_only || p.restart_interval || !h.lg) return false;
    const uint n = (uint)Min((u64)mend / kWsMin, (u64)kWsMax);
    if (n < 2 || __atomic_load_n(&thr_free, __ATOMIC_RELAXED) <= 0) return false;
    wpc.resize(n);
    for (uint i = 0; i < n; i++) {
      uint m1;
      ws_range(n, mend, 0, 0, i, wpm[i], m1);
    }
    wpc[0].eobrun = wpc[0].nbe = wpc[0].ei = 0;
    const uint rf = p.Ah != 0, at = p.w_actbl();
    WeJob j;
    j.c = this, j.n = n, j.mend = mend, j.ri = 0, j.ni = 0;
    wpv.resize(mend);
    if (rf) wpb.resize(mend);
    wsq.resize((size_t)n * 2048);
    par_for(n, WeJob::run, &j);
    for (uint i = 0; i < n; i++)
      if (!j.ok[i]) return false;
    u32* const fq = p.w_fq;
    for (uint i = 0; i < n; i++) {
      const u32* q = wsq.data() + (size_t)i * 2048;
      for (int s = 0; s < 2048; s++) fq[s] += q[s];
    }
    u32* const qe = fq + (4 + at) * 256;
    uint run = 0, nbe = 0;
    u64 bw[sizeof(p.w_be) / 64 + 1] = {};
    auto flush = [&]() {
      if (!run) return;
      qe[(pjpg::w_bitlen(run) - 1) << 4]++;
      run = 0;
      memset(bw, 0, ((nbe + 63) >> 6) * 8);
      nbe = 0;
    };
    elog.clear();
    const u16* ev = wpv.data();
    const qword* cb = wpb.data();
    uint ci = 1;  // the next range
    for (uint m = 0; m < mend; m++) {
      if (ci < n && m == wpm[ci]) {
        pjpg::wp_cap& c = wpc[ci++];
        c.eobrun = run, c.nbe = nbe, c.ei = (uint)elog.size();
        for (uint i = 0; i < nbe; i++) c.be[i] = (u8)(bw[i >> 6] >> (63 - (i & 63)) & 1);
      }
      const uint e = ev[m];
      if (e & 1) flush();
      if (!(e & 2)) continue;
      run++;
      uint rule = 0;
      if (rf) {
        const uint nb = e >> 3;
        if (nbe + nb > sizeof(p.w_be)) return false;
        if (nb) {
          const u64 x = cb[m] << (64 - nb);
          const uint w = nbe >> 6, o = nbe & 63;
          bw[w] |= x >> o;
          if (o + nb > 64) bw[w + 1] |= x << (64 - o);
          nbe += nb;
        }
        rule = nbe > 937;
      }
      if (h.li >= h.ln) return false;  // (h.eob_end()'s failure)
      if (run == 0x7FFF)
        h.li++, flush();
      else if (e & 4) {
        wv_add(0, rule, h.li, h.si);
        const u8 d = h.lg[h.li++];
        elog.push_back(d);
        if (d) flush();
      } else
        h.li++;
    }
    flush();
    if (ci != n) return false;
    WpJob k;
    k.c = this, k.n = n, k.mend = mend, k.ri = 0, k.ni = 0;
    par_for(n, WpJob::run, &k);
    for (uint i = 0; i < n; i++) {
      const bool same = i + 1 == n || (k.eo[i][0] == wpc[i + 1].eobrun && k.eo[i][1] == wpc[i + 1].nbe && k.eo[i][2] == wpc[i + 1].ei);
      if (!k.ok[i] || !same) return false;
    }
    ws_join(h, n, 0);
    p.w_eobrun = 0, p.w_nbe = 0;
    return true;
  }

  // (version 97) after a scan's symbols are counted (fq): each slot's added
  // to those of the table the parser last defined in it (jq->dh_off), into
  // a new entry when that is another table than the scan before's, while
  // there are fewer than kDhaMax
  void dha_add() {
    for (u32 s = 0; s < 8; s++) {
      const u32 off = jq->dh_off[s];
      if (off == ~0u) continue;
      u32 x = dha_cur[s];
      if (x == ~0u || dha[x].off != off) {
        dha_cur[s] = x = ~0u;
        if (dha.size() >= kDhaMax) continue;
        dha.resize(dha.size() + 1);
        dha.back().off = off, dha.back().slot = s;
        dha_cur[s] = x = (u32)dha.size() - 1;
      }
      const u32* q = fq.data() + s * 256;
      u32* f = dha[x].f;
      for (int i = 0; i < 256; i++) f[i] += q[i];
    }
  }

  // The second walk: the scans written from the planes. Verify compares the
  // whole image (blob and scans) with the source at sp, and finds the scans'
  // optimal Huffman tables (optt; dha the symbols of each table's scans);
  // code codes the side information and tails, restore writes the image,
  // making the optimal tables the blob holds placeholders of (optf) before
  // the scan they serve. Verify's answer: the image regenerated exactly,
  // and the side log was read to its end. (Version 97) code and restore
  // walk an image that names a table as jpegli's for the scans it serves
  // twice: 1, every scan's first pass (and its choices of restart interval
  // and block ends), restore counting its symbols; then the tables made; 2,
  // every scan's second pass. Else once (0), each scan's two passes
  template <int M>
  bool walk_write(const u8* sp, size_t sn) {
    Host<M> h;
    h.c = this, h.sp = sp, h.sn = sn, h.si = 0, h.bad = false;
    h.lg = M == kHostRestore ? nullptr : jp->slog;
    h.li = 0, h.ln = 0, h.tail_end = 0, h.sk = 0, h.rf = -1, h.ph = 0, h.ei = 0, h.k = 0, h.cm = 0;
    if (M == kHostVerify) optt.clear(), w_bad_at = 0, w_bad_k = ~0u, w_bad_m = 0, gap_raw = tail_raw = 0;
    if (M == kHostVerify) wv_ev.clear(), wv_sc.clear(), wv_ok = wv_bad = false, wv_sp = sp, wv_sn = sn, wv_jp = jp;
    // (the code walk: the scans' side decisions as the verify walk found
    // them, if they are this part's)
    const bool rp = M == kHostCode && wv_ok && wv_sp == sp && wv_sn == sn && wv_jp == jp && wv_sc.size() == jp->n_spans && !gaps.size();
    bool two = false;
    if (M != kHostVerify)
      for (size_t i = 0; i < optf.size() && !two; i++) two = optf[i].m != 0;
    if (M == kHostVerify || (M == kHostRestore && two)) {
      dha.clear();
      for (u32& x : dha_cur) x = ~0u;
    }
    int rixf = -1;   // (version 52) code, restore: whether a scan's restart interval is not its DRI's (-1: not yet coded, at the first scan with one)
    int zmf = -1;    // (version 81) code, restore: whether a sequential scan's blocks end their zeros other than libjpeg's (-1: not yet coded, at the first such scan)
    for (int c = 0; c < ji.nc; c++) {
      jq->cpl[c] = M == kHostRestore ? planes[c].data() : jp->cpl[c];
      jq->cpw[c] = (uint)ji.pw[c], jq->cph[c] = (uint)ji.ph[c];
    }
    jq->cap_own = 0, wpn = 0;
    uint k = 0;  // the scan
    for (int wk = two; wk <= 2 * two; wk++) {
      size_t gi = 0;   // the next gap
      size_t fix = 0;  // restore: the next of optf
      size_t bp = 0;   // the blob's bytes written (restore) or compared
      h.si = 0, h.ei = 0, k = 0;
      if (wk == 1) elog.clear(), wsc.clear();
      jq_start();
      for (;;) {
        uint r = jq->coro_call(jq);
        size_t at = (size_t)jq->at();
        if (at > blob.size() || at < bp) return false;
        // the blob up to here (restore: once its tables are made)
        size_t b0 = bp;
        if (M == kHostVerify) {
          if (h.si + (at - bp) > sn || memcmp(sp + h.si, blob.data() + bp, at - bp)) return false;
          h.si += at - bp;
        } else if (M == kHostCode)
          h.si += at - bp;
        bp = at;
        if (r != PJPG_SCAN) {
          if (M == kHostRestore) {
            // (jpegli's (m) are made after walk 1 whatever scan they were
            // counted for: garbage bytes FF DA between segments count as an
            // SOS in the header bytes' count, not in the parse)
            for (size_t i = fix; wk < 2 && i < optf.size(); i++)
              if (!optf[i].m) err_raise("corrupt stream: an optimal Huffman table no scan follows");
            if (wk != 1) outn(blob.data() + b0, at - b0);
          }
          if (r != PJPG_QUIT || bp != blob.size()) return false;
          break;
        }
        const pjpg& p = *jq;
        h.sk = !p.progressive_mode ? 0 : p.Ss == 0 ? 1 + (p.Ah != 0) : 3 + (p.Ah != 0);
        bool cs = cut_part && at == blob.size();  // the cut scan: the blob ends with its SOS
        if (M != kHostRestore) {
          if (k >= jp->n_spans) return false;
          const pjpg::pj_span& s = jp->spans[k];
          h.li = s.log_beg;
          h.ln = k + 1 < jp->n_spans ? jp->spans[k + 1].log_beg : jp->slog_n;
          h.tail_end = (size_t)s.end;
          if (wk != 1 && h.si != (size_t)s.pos) return false;  // (walk 1 writes no byte)
          if (cs != (s.cut != 0) || (cs && s.cut_mcus != ji.cut_mcus)) return false;
        }
        jq->w_cut = cs ? (uint)ji.cut_mcus + 1 : 0;
        const uint ri0 = jq->restart_interval;
        if (wk == 2) {  // (the choices walk 1 made)
          if (2 * (size_t)k + 1 >= wsc.size()) err_raise("internal: a scan the first walk did not see");
          jq->restart_interval = wsc[2 * k], jq->w_zm = wsc[2 * k + 1];
        } else {
          // (version 52) the scan's restart interval: the DRI's, or the one
          // its markers follow (rix_check()); one decision for the image, at
          // its first scan with one, whether any scan's is not its DRI's
          // (code: the spans'), and if so each such scan's (0: the DRI's)
          if (ri0 && !p.arith_code && !p.sof_lossless && !p.sof_ls) {
            uint ri = M == kHostRestore ? ri0 : jp->spans[k].ri;
            if (M != kHostVerify) {
              if (rixf < 0) {
                i64 v = 0;
                if (M == kHostCode)
                  for (uint i = 0; i < jp->n_spans && !v; i++) v = jp->spans[i].rix != 0;
                v = this->ctl(kCtlRix, v);
                if (v < 0 || v > 1) err_raise("corrupt stream: a choice of restart intervals %lld", (long long)v);
                rixf = (int)v;
              }
              if (rixf) {
                i64 v = this->ctl(kCtlRixV, ri == ri0 ? 0 : (i64)ri);
                if (v < 0 || v > 65535) err_raise("corrupt stream: a restart interval of %lld", (long long)v);
                ri = v ? (uint)v : ri0;
              } else if (ri != ri0)
                err_raise("internal: a scan's restart interval not coded");
            }
            jq->restart_interval = ri;
          }
          // (version 81) how a sequential Huffman scan's blocks end their
          // zeros (entropy.inc's zr_fits(), jwrite.inc's w_zm): one decision
          // for the image, at its first such scan, whether any scan's are
          // not libjpeg's (code: the spans'), and if so each such scan's way
          jq->w_zm = 0;
          if (!p.progressive_mode && !p.arith_code && !p.sof_lossless && !p.sof_ls) {
            uint zm = M == kHostRestore ? 0 : jp->spans[k].zm;
            if (zm > 2) zm = 0;
            if (M != kHostVerify) {
              if (zmf < 0) {
                i64 v = 0;
                if (M == kHostCode)
                  for (uint i = 0; i < jp->n_spans && !v; i++) v = jp->spans[i].zm == 1 || jp->spans[i].zm == 2;
                v = this->ctl(kCtlZrl, v);
                if (v < 0 || v > 1) err_raise("corrupt stream: a choice of block ends %lld", (long long)v);
                zmf = (int)v;
              }
              if (zmf) {
                i64 v = this->ctl(kCtlZrlM, zm);
                if (v < 0 || v > 2) err_raise("corrupt stream: a way of ending blocks %lld", (long long)v);
                zm = (uint)v;
              } else if (zm)
                err_raise("internal: a scan's block ends not coded");
            }
            jq->w_zm = zm;
          }
          if (wk == 1) wsc.push_back(jq->restart_interval), wsc.push_back(jq->w_zm);
        }
        // the scan's gaps
        h.k = k, h.cm = 0;
        jq->w_gp = gaps.data() + gi, jq->w_ngp = 0;
        while (gi < gaps.size() && gaps[gi].k == k) gi++, jq->w_ngp++;
        if (M == kHostVerify) {  // and the scan's symbols counted
          fq.resize(2 * 4 * 256);
          memset(fq.data(), 0, fq.size() * sizeof(u32));
          jq->w_fq = fq.data();
        } else if (wk < 2 && !wk && h.sk < 3 && !p.sof_ls &&
                   !(M == kHostRestore && fix < optf.size() && optf[fix].scan <= k)) {
          // (no pass 1 where it would decide nothing and count nothing: a
          // scan with no end-of-band decisions, no table made from it)
          h.ph = 2, h.ei = 0;
          if (M == kHostRestore) outn(blob.data() + b0, at - b0);
        } else if (wk < 2) {  // pass 1
          size_t si0 = h.si;
          uint li0 = h.li;
          h.ph = 1;
          if (M == kHostRestore) {
            if (!wk) elog.clear();
            fq.resize(2 * 4 * 256);
            memset(fq.data(), 0, fq.size() * sizeof(u32));
            jq->w_fq = fq.data(), jq->w_cnt_only = 1;
          }
          jq->w_dry = 1;
          if (M == kHostRestore && !wk) wp_plan(k);
          uint ok = M == kHostRestore && wpn ? wp_pass1(h) : rp ? wv_scan(h, k) : jq->enc_scan(h);
          jq->w_fq = nullptr, jq->w_cnt_only = 0, jq->w_dry = 0;
          if (!ok || h.bad) {
            if (M == kHostRestore) err_raise("corrupt stream: a scan cannot be written");
            return false;
          }
          h.si = si0, h.li = li0, h.ph = 2;
          if (!wk) h.ei = 0;
          if (M == kHostRestore) {
            bool any = false;
            for (; fix < optf.size() && optf[fix].scan <= k; fix++) {
              const OptFix& f = optf[fix];
              if (f.m) continue;  // (made when every scan's symbols are counted)
              u8 t[16 + 256];
              int n = f.scan == k ? jstd_optimal(fq.data() + (f.tc * 4 + f.th) * 256, t) : 0;
              if (n != f.n) err_raise("corrupt stream: an optimal Huffman table that is not");
              memcpy(blob.data() + f.off, t, 16 + (size_t)n);
              if (wk) continue;  // (walk 2's parse takes it)
              JHUFF_TBL& ht = f.tc ? jq->ac_huff_tbl_ptrs[f.th] : jq->dc_huff_tbl_ptrs[f.th];
              ht.bits[0] = 0;
              for (int l = 0; l < 16; l++) ht.bits[l + 1] = t[l];
              memcpy(ht.huffval, t + 16, (size_t)n);
              any = true;
            }
            if (wk)
              dha_add();
            else {
              if (any && !jq->scan_tables_ready()) err_raise("corrupt stream: an optimal Huffman table that is not");
              outn(blob.data() + b0, at - b0);
            }
          }
        } else {  // (walk 2: pass 2 as walk 1 left it)
          h.ph = 2;
          if (M == kHostRestore) outn(blob.data() + b0, at - b0);
        }
        if (wk != 1) {
          const size_t e0 = wv_ev.size();
          if (M == kHostVerify && (p.arith_code || p.sof_lossless || p.sof_ls)) wv_bad = true;
          if (!(rp ? wv_scan(h, k) : jq->enc_scan(h)) || h.bad) {
            if (M == kHostRestore) err_raise("corrupt stream: a scan cannot be written");
            if (M == kHostVerify && !h.bad) w_bad_at = h.si, w_bad_k = k, w_bad_m = h.cm;  // (the bytes written so far were the source's)
            return false;
          }
          if (M == kHostVerify) {
            WvScan w;
            w.e0 = (u32)e0, w.e1 = (u32)wv_ev.size(), w.li = h.li, w.si = h.si;
            wv_sc.push_back(w);
            jq->w_fq = nullptr;
            dha_add();
            for (u32 tc = 0; tc < 2; tc++)
              for (u32 th = 0; th < 4; th++) {
                OptTab t;
                t.scan = k, t.tc = (u8)tc, t.th = (u8)th;
                int n = jstd_optimal(fq.data() + (tc * 4 + th) * 256, t.b);
                if (n) t.n = (u16)n, optt.push_back(t);
              }
          }
          if (M != kHostRestore && h.li != h.ln) {
            if (M == kHostVerify) w_bad_at = h.si, w_bad_k = k, w_bad_m = h.cm;
            return false;
          }
        }
        jq->restart_interval = ri0;
        k++;
      }
      if (gi != gaps.size()) {  // (a gap past the last scan)
        if (M == kHostRestore) err_raise("corrupt stream: a gap in no scan");
        return false;
      }
      if (M == kHostRestore && wk == 1)  // (version 97) the tables jpegli's for the scans they serve
        for (size_t i = 0; i < optf.size(); i++) {
          const OptFix& f = optf[i];
          if (!f.m) continue;
          u8 t[16 + 256];
          int n = 0;
          for (size_t j = 0; j < dha.size(); j++)
            if (dha[j].off == f.off && dha[j].slot == f.tc * 4u + f.th) {
              n = jstd_jpegli(dha[j].f, t);
              break;
            }
          if (n != f.n) err_raise("corrupt stream: an optimal Huffman table that is not");
          memcpy(blob.data() + f.off, t, 16 + (size_t)n);
        }
    }
    if (M == kHostRestore) return true;
    const bool ok = k == jp->n_spans && h.si == sn;
    if (M == kHostVerify) wv_ok = ok && !wv_bad && wv_sc.size() == k && (u64)wv_ev.size() < ((u64)1 << 32);
    return ok;
  }
  // (compressor only) the code walk's pass (h.ph) over scan k as the
  // verify walk's events have it: the side decisions writing it would
  // code, coded alike, and its log and source as writing it would leave
  // them (pass 1 codes the end-of-band decisions; 2 the padding bits, fill
  // bytes and tail)
  template <int M>
  uint wv_scan(Host<M>& h, uint k) {
    const WvScan& w = wv_sc[k];
    for (u32 i = w.e0; i < w.e1; i++) {
      const WvEv& e = wv_ev[i];
      h.li = e.li, h.si = e.si;
      if (h.ph == 1) {
        if (e.t == 0) h.eob_end(-1, e.a);
      } else if (e.t == 1)
        h.pad(e.a);
      else if (e.t == 2)
        h.rst();
      else if (e.t == 3)
        h.tail();
    }
    h.li = w.li, h.si = w.si;
    return !h.bad;
  }

  // The candidate at src[s], parsed: its length if it is an image pjpg codes
  // and regenerates exactly (jp's parse, blob, ji and optt its), else 0 and
  // in skip the bytes that become raw. (Version 76) a JPEG-LS image with an
  // LSE's MAXVAL below 2^P - 1: as T.87 codes it, else as CharLS does
  // (ji.lscs), whichever verifies; neither, the one whose damage is later.
  size_t verify_jpeg(size_t s, size_t& skip) {
    ji.lscs = false;
    size_t l = verify_jpeg1(s, skip);
    if (l || !jp->jl_low) return l;
    const size_t d0 = dmg_at;
    size_t sk = 0;
    ji.lscs = true;
    l = verify_jpeg1(s, sk);
    if (l || dmg_at > d0) {
      skip = sk;
      return l;
    }
    ji.lscs = false;
    return verify_jpeg1(s, skip);
  }
  size_t verify_jpeg1(size_t s, size_t& skip) {
    dmg_at = 0, soi2 = 0, gf_ok = false, gf_dsy = false, gf_left = false, gf_fl = 0;
    uint r = parse_candidate(s);
    size_t at = (size_t)jp->at();
    skip = at ? at : 1;
    if (r == PJPG_QUIT && jp->n_soi > 1 && !jp->eoi_reached) {  // stopped at a second SOI
      skip = at >= 4 ? at - 2 : 1;
      if (at >= 4) soi2 = at - 2;
      return 0;
    }
    if (r != PJPG_QUIT) {
      // (an error after a scan whose data went bad: random bytes over the
      // image, whose markers parsed as segments, a frame's among them: damage
      // where the scan's data went bad, the image cut short there, which
      // verifies as it is)
      if (r == PJPG_ERR)
        for (uint i = 0; i < jp->n_spans; i++)
          if (!jp->spans[i].ok) {
            const pjpg::pj_span& sp = jp->spans[i];
            if (sp.end > sp.pos) dmg_at = (size_t)(sp.bad > sp.pos && sp.bad < sp.end ? sp.bad : sp.end);
            break;
          }
      return 0;
    }
    if (!supported()) {
      // a scan whose data ran out early, or will not decode: damage
      // before its end (the marker after it)
      if (supported(false))
        for (uint i = 0; i < jp->n_spans; i++)
          if (!jp->spans[i].ok) {
            // (a JPEG-LS scan's: where its data went bad, if known)
            const pjpg::pj_span& sp = jp->spans[i];
            if (sp.end > sp.pos) dmg_at = (size_t)(sp.bad > sp.pos && sp.bad < sp.end ? sp.bad : sp.end);
            gf_ok = true, gf_k = i, gf_m = sp.bad_mcu, gf_ri = sp.ri, gf_cut = sp.cut ? sp.cut_mcus : ~0u, gf_rs = sp.rsok, gf_at = 0;
            // (its data ran out after damage that decoded but left the
            // MCUs out of step: the gap realigns them from where that is)
            if (sp.rsok && sp.dsy < sp.bad_mcu) gf_m = sp.dsy, gf_dsy = true, gf_left = sp.left, gf_fl = sp.dfl;
            // (and the MCUs before that decoded from the damage too)
            if (sp.gst < gf_m) gf_m = sp.gst;
            break;
          }
      return 0;
    }
    for (const auto& g : gaps)
      if (!g.got) return 0;
    size_t len = at;
    // the blob: the image without its scans' spans
    blob.clear();
    size_t p = 0;
    for (uint i = 0; i < jp->n_spans; i++) {
      const pjpg::pj_span& sp = jp->spans[i];
      if ((size_t)sp.pos < p || (size_t)sp.end < (size_t)sp.pos || (size_t)sp.end > len) return 0;
      blob.append(src.data() + s + p, (size_t)sp.pos - p);
      p = (size_t)sp.end;
    }
    blob.append(src.data() + s + p, len - p);
    cut_part = jp->n_spans && jp->spans[jp->n_spans - 1].cut;
    ji.cut_mcus = cut_part ? jp->spans[jp->n_spans - 1].cut_mcus : 0;
    if (ji.cut_mcus >= ((u64)1 << 31)) return 0;
    if (!walk_info()) return 0;
    for (int c = 0; c < ji.nc; c++)
      if ((int)jp->cpw[c] != ji.pw[c] || (int)jp->cph[c] != ji.ph[c]) return 0;
    if (ji.shifted && !this->planes_multiples(ji, jp->cpl)) return 0;
    if (ji.cut && !cut_dead_zero()) return 0;
    gap_dead();
    if (!gap_dead_zero()) return 0;
    const bool wok = walk_write<kHostVerify>(src.data() + s, len);
    ws_free();
    if (!wok) {
      // the scan differed (its data decoded to what does not write it):
      // damage there
      for (uint i = 0; i < jp->n_spans; i++)
        if (w_bad_at > (size_t)jp->spans[i].pos && w_bad_at <= (size_t)jp->spans[i].end) dmg_at = w_bad_at;
      if (w_bad_k < jp->n_spans) {
        const pjpg::pj_span& sp = jp->spans[w_bad_k];
        gf_ok = true, gf_k = w_bad_k, gf_m = w_bad_m, gf_ri = sp.ri, gf_cut = sp.cut ? sp.cut_mcus : ~0u, gf_rs = sp.rsok, gf_at = w_bad_at;
      }
      return 0;
    }
    return len;
  }

  // A damaged image at src[s] (verify_jpeg() refused it): its length if
  // it verifies cut short before the damage or with gaps, whichever leaves
  // fewer bytes as they are (its state the last verify_jpeg()'s), else 0
  size_t damaged(size_t s) {
    size_t sk, lc = 0, lg = 0, pc = 0, uc = 0, ug = 0;
    dmg_cut = 0;
    // (a progressive scan out of step by a guess from its blocks'
    // statistics, data left over or run out: the image without those
    // guesses too, the gaps the guess found taken unless they leave more
    // than kDsyRaw bytes more as they are)
    if (gf_left && !noleft) {
      const bool g0 = gf_ok, s0 = gf_rs, d0 = gf_dsy;
      const size_t a0 = gf_at, m0 = dmg_at;
      const u32 k0 = gf_k, mm = gf_m, r0 = gf_ri, c0 = gf_cut, f0 = gf_fl;
      noleft = true;
      gaps.clear();
      size_t lp = verify_jpeg(s, sk), up = 0, pp = 0;
      if (!lp) lp = damaged(s), pp = dmg_cut;
      if (lp) up = gap_raw + tail_raw;
      gplain.copy(gaps);
      noleft = false;
      gf_ok = g0, gf_rs = s0, gf_dsy = d0, gf_left = true, gf_at = a0, dmg_at = m0, gf_k = k0, gf_m = mm, gf_ri = r0, gf_cut = c0, gf_fl = f0;
      // (the image as it is resynchronising the guess's scan from an MCU
      // within kRsWin after the guess's: the damage is before that MCU, so
      // the guess's gap resumes after it, and is taken only if it leaves
      // fewer bytes as they are)
      bool pnear = false;
      for (const auto& g : gplain)
        if (g.k == k0 && g.rs == 1 && g.mr > g.ms && g.ms > mm && g.ms <= mm + kRsWin) {
          pnear = true;
          if (g.ms > gf_fl) gf_fl = g.ms;
          break;
        }
      lg = gap_search(s);
      if (lg) ug = gap_raw + tail_raw;
      if (lg && lp) ug += lp > lg ? lp - lg : 0, up += lg > lp ? lg - lp : 0;  // (to the end of the longer)
      dmg_cut = 0;
      if (lg && (!lp || ug <= up + (pnear ? 0 : kDsyRaw))) return lg;
      gaps.copy(gplain);
      if (!lp) { gaps.clear(); return 0; }
      noleft = true, plim = pp;  // (the image as it is: gaps, or a cut)
      size_t l = verify_jpeg(s, sk);
      noleft = false, plim = 0, dmg_cut = pp;
      if (l != lp) err_raise("internal: an image as it is did not verify again");
      return lp;
    }
    bool g0 = gf_ok, s0 = gf_rs, d0 = gf_dsy, cs = false;
    size_t a0 = gf_at;
    u32 k0 = gf_k, m0 = gf_m, r0 = gf_ri, c0 = gf_cut, ck = ~0u, cm = 0, cr = 0;
    // cut short where the damage is, a few times (its parse cut short may
    // find damage before that)
    for (int t = 0; !lc && dmg_at && t < kDmgTries; t++) {
      size_t at = dmg_at;
      plim = at;
      lc = verify_jpeg(s, sk);
      plim = 0;
      if (lc) pc = at, uc = tail_raw;
      if (!lc && dmg_at >= at) break;
    }
    if (lc && jp->n_spans) ck = jp->n_spans - 1, cm = jp->spans[ck].cut_mcus, cr = jp->spans[ck].ri, cs = jp->spans[ck].rsok;
    if (!g0) return lc;
    gf_ok = g0, gf_k = k0, gf_m = m0, gf_ri = r0, gf_cut = c0, gf_rs = s0, gf_at = a0;
    // the first gap where the cut is if that is before (the MCUs decoded
    // from the damage before the decoder failed, written again the same)
    if (ck < gf_k) gf_k = ck, gf_m = cm, gf_ri = cr, gf_cut = ~0u, gf_rs = cs, gf_at = 0;
    else if (ck == gf_k && cm < gf_m) gf_m = cm;
    lg = gap_search(s);
    if (lg) ug = gap_raw + tail_raw;
    // the bytes either leaves as they are, to the end of the longer
    if (lg && lc) {
      ug += lc > lg ? lc - lg : 0;
      uc += lg > lc ? lg - lc : 0;
    }
    // (a scan out of step realigned: the cut's bytes as they are leave out
    // what coding its MCUs out of place costs)
    if (lg && (!lc || ug + kGapMargin + uc / 8 < uc || (d0 && ug <= uc + kDsyRaw))) return lg;
    gaps.clear();
    if (!lc) return 0;
    plim = pc;
    size_t l = verify_jpeg(s, sk);
    plim = 0, dmg_cut = pc;
    if (l != lc) err_raise("internal: a cut image did not verify again");
    return lc;
  }

  // version 22: gaps for a damaged image, one where each verify_jpeg()
  // failed (gf_k, gf_m), or one moved back to it, kGapTries times at most;
  // the image's length, 0 if none verified (gaps then none)
  size_t gap_search(size_t s) {
    size_t len = 0, sk;
    gaps.clear();
    for (int t = 0; t < kGapTries && !len; t++) {
      if (gap_prune()) {  // (the last parse's failure may be the stall's: again first)
      } else if (gf_ok) {
        if (!gap_add()) break;
      } else {  // gaps the parse did not reach (a gap before took them in): without them
        size_t j = 0;
        for (size_t i = 0; i < gaps.size(); i++)
          if (gaps[i].got) gaps[j++] = gaps[i];
        if (j == gaps.size()) break;
        gaps.resize(j);
      }
      len = verify_jpeg(s, sk);
    }
    // the refinement scans' data the gaps leave undecodable in gaps too
    // (their own mr guessed: again with the capture's, a few times), or
    // without them if they do not verify
    for (int t = 0; len && t < 4; t++) {
      gsave.copy(gaps);
      if (!gap_deps()) break;
      size_t l = verify_jpeg(s, sk);
      if (l) {
        len = l;
        continue;
      }
      gaps.copy(gsave);
      if (verify_jpeg(s, sk) != len) err_raise("internal: an image with gaps did not verify again");
      break;
    }
    // (version 24) a later gap of a refinement scan that may resynchronise
    // (the search may have taken its data, decoded with the history a gap
    // before broke, for damage, which the gaps for it above now leave
    // whole): each dropped, from the last (the gap before it searched
    // again, to its new stop), kept dropped if the image still verifies with
    // fewer bytes as they are
    if (len) {
      size_t u = gap_raw + tail_raw;
      int n = 0;
      for (size_t i = gaps.size(); i-- > 1 && n < kGapDrops;) {
        const u32 k = gaps[i].k;
        if (gaps[i - 1].k != k || k >= scm.size() || !(scm[k] >> 28 & 1) || !(scm[k] >> 24 & 15)) continue;
        gsave.copy(gaps);
        for (size_t q = i; q + 1 < gaps.size(); q++) gaps[q] = gaps[q + 1];
        gaps.resize(gaps.size() - 1);
        if (gaps[i - 1].rs == 1) gaps[i - 1].rs = 2;  // (searched again: its search stopped at the gap dropped)
        n++;
        size_t l = verify_jpeg(s, sk);
        if (l == len && gap_raw + tail_raw < u) {
          u = gap_raw + tail_raw;
          continue;
        }
        gaps.copy(gsave);
        if (verify_jpeg(s, sk) != len) err_raise("internal: an image with gaps did not verify again");
      }
    }
    if (!len) gaps.clear();
    return len;
  }
  // the gaps a gap before in their scan took in, as the last parse found
  // it (a resynchronising one whose search failed ends at the scan's end):
  // dropped (the parse stops taking gaps at the first it does not reach)
  bool gap_prune() {
    size_t j = 0;
    for (size_t i = 0; i < gaps.size(); i++) {
      if (j && gaps[j - 1].k == gaps[i].k && gaps[j - 1].got && gaps[i].ms < gaps[j - 1].mr) continue;
      gaps[j++] = gaps[i];
    }
    const bool any = j < gaps.size();
    gaps.resize(j);
    return any;
  }
  // version 22: gaps where the scan data decodes with the wrong history:
  // in a refinement scan (AC, Ah > 0), from the first block a gap before
  // left coefficients of its band out of (an arithmetic-coded scan's: from
  // the start of its restart interval) to the end of its interval (that
  // data, the rest of it too, decodes to what writes it again, which then
  // costs more coded than as it is); a gap in its interval after that
  // moved back to it. Their mr the interval's end. True if it added any
  bool gap_deps() {
    if (gaps.empty() || ji.lossless || jp->n_spans != scm.size()) return false;
    for (int c = 0; c < ji.nc; c++) gband[c].fill((size_t)ji.pw[c] * ji.ph[c], 0);
    bool added = false;
    size_t gi = 0;
    for (u32 k = 0; k < (u32)scm.size(); k++) {
      const u32 sm = scm[k], ss = sm >> 8 & 63, se = sm >> 16 & 63, ah = sm >> 24 & 15, ri = jp->spans[k].ri;
      const bool inter = sm & 16;
      if (ss > se) return false;
      const u64 band = (se == 63 ? ~0ull : (2ull << se) - 1) & ~((1ull << ss) - 1);
      u64 mcus = 0;  // (the scan's MCUs)
      for (int c = 0; c < ji.nc && !mcus; c++)
        if (sm >> c & 1 && ji.hs[c] && ji.vs[c])
          mcus = inter ? (u64)(ji.pw[c] / ji.hs[c]) * (u64)(ji.ph[c] / ji.vs[c]) : (u64)ji.bw[c] * (u64)ji.bh[c];
      if (!mcus || mcus >= ((u64)1 << 31)) return false;
      const size_t g0 = gi;
      while (gi < gaps.size() && gaps[gi].k == k) gi++;
      gmcu.fill((size_t)mcus, 0);
      for (size_t j = g0; j < gi; j++)
        for (u64 m = gaps[j].ms; m < gaps[j].mr && m < mcus; m++) gmcu[(size_t)m] = 1;
      for (int pass = 0; pass < 2; pass++) {
        if (!pass) {
          if (!ah || !ss) continue;
          gneed.fill((size_t)mcus, 0);
        }
        for (int c = 0; c < ji.nc; c++) {
          if (!(sm >> c & 1)) continue;
          const int pw = ji.pw[c], ph = ji.ph[c], hs = ji.hs[c], vs = ji.vs[c];
          if (!hs || !vs) continue;
          u64* gb = gband[c].data();
          for (int by = 0; by < ph; by++)
            for (int bx = 0; bx < pw; bx++) {
              const u64 m = j_cut_mcu(inter, hs, vs, pw / hs, ji.bw[c], bx, by);
              if (m >= mcus) continue;
              u64& b = gb[(size_t)by * pw + bx];
              if (pass) {
                if (gmcu[(size_t)m]) b |= band;
              } else if (b & band && !gmcu[(size_t)m])
                gneed[(size_t)m] = 1;
            }
        }
        if (pass) continue;
        // (version 24) a refinement scan that may resynchronise: a gap over
        // each run of such blocks, resuming at its end (rs_find_ref()), or
        // the scan's gap that starts in it or right after it, or ends right
        // where it starts, made to
        if (sm >> 28 & 1) {
          for (u64 m = 0; m < mcus; m++) {
            if (!gneed[(size_t)m] || gmcu[(size_t)m]) continue;
            u64 e = m;
            while (e < mcus && gneed[(size_t)e] && !gmcu[(size_t)e]) e++;
            size_t j = g0;
            while (j < gi && gaps[j].ms < m) j++;
            pjpg::pj_gap* h = j < gi && gaps[j].ms <= e ? &gaps[j] : j > g0 && gaps[j - 1].mr == m ? &gaps[j - 1] : nullptr;
            u64 end = e;
            if (h) {
              if (h->ms > m) h->ms = (u32)m;
              if (h->rs && !(h->rs == 1 && h->mr >= e)) {
                if (e >= mcus) h->rs = 0;
                else h->rs = 2, h->lo = h->lo > e ? h->lo : (u32)e, h->hi = h->hi > h->lo ? h->hi : h->lo;
              }
              if (h->mr > end) end = h->mr;
            } else {
              pjpg::pj_gap g;
              bzero(g);
              g.k = k, g.ms = (u32)m, g.mr = (u32)e;
              if (e < mcus) g.rs = 2, g.lo = g.hi = (u32)e;
              gaps.push_back(g);
              for (size_t q = gaps.size() - 1; q > j; q--) gaps[q] = gaps[q - 1];
              gaps[j] = g;
              gi++;
            }
            for (u64 q = m; q < end && q < mcus; q++) gmcu[(size_t)q] = 1;
            m = end > m ? end - 1 : m;
            added = true;
          }
          continue;
        }
        // the first MCU in each interval, a gap from it
        for (u64 m0 = 0; m0 < mcus; m0++) {
          u64 m = m0;
          if (!gneed[(size_t)m] || gmcu[(size_t)m]) continue;
          const u64 i0 = ri ? m / ri * ri : 0, i1 = ri ? i0 + ri < mcus ? i0 + ri : mcus : mcus;
          if (jp->arith_code) m = i0;
          // a gap of the scan in the interval after m: moved back to it
          size_t j = g0;
          while (j < gi && gaps[j].ms < m) j++;
          if (j < gi && gaps[j].ms < i1) {
            gaps[j].ms = (u32)m;
          } else {
            pjpg::pj_gap g;
            bzero(g);
            g.k = k, g.ms = (u32)m, g.mr = (u32)i1;
            gaps.push_back(g);
            for (size_t q = gaps.size() - 1; q > j; q--) gaps[q] = gaps[q - 1];
            gaps[j] = g;
            gi++;
          }
          for (u64 q = m; q < i1; q++) gmcu[(size_t)q] = 1;
          m0 = i1 - 1;
          added = true;
        }
      }
    }
    return added;
  }
  // a gap where the last verify_jpeg() failed (MCU gf_m of scan gf_k; an
  // arithmetic-coded scan's at the start of its restart interval: its data
  // decodes past damage to what writes it again, which then costs more
  // coded than as it is): a new one, or the scan's next moved back to it
  // if it starts in its restart interval (the bytes before it are the
  // damage's too); false if neither can be
  bool gap_add() {
    const u32 k = gf_k, ri = gf_ri, m = !jp->arith_code ? gf_m : ri ? gf_m / ri * ri : 0;
    if (jp->sof_lossless || jp->sof_ls || m >= gf_cut) return false;
    size_t i = 0;
    while (i < gaps.size() && (gaps[i].k < k || (gaps[i].k == k && gaps[i].ms <= m))) i++;
    if (i && gaps[i - 1].k == k && (m < gaps[i - 1].mr || m == gaps[i - 1].ms)) return false;  // (in one, or at one's start)
    const bool rs = gf_rs;  // (a resynchronising one: always its own)
    // a refinement scan's writer output differing soon after its
    // resynchronising gap resumed: it resumed in the damage (data the damage
    // made that decodes to the scan's end, but that the writer does not
    // write again), so where it may resume is searched again from the byte
    // before that on (in other scans the failure is more often damage of
    // its own: a gap from it, as in version 23)
    if (rs && gf_at && i && gaps[i - 1].k == k && gaps[i - 1].rs == 1 && m < gaps[i - 1].mr + kRsWin &&
        k < scm.size() && scm[k] >> 24 & 15 && gf_at - 1 > gaps[i - 1].pmin) {
      gaps[i - 1].rs = 2, gaps[i - 1].pmin = gf_at - 1;
      return true;
    }
    if (!rs && i < gaps.size() && gaps[i].k == k && !gaps[i].rs && (!ri || m / ri == gaps[i].ms / ri)) {
      gaps[i].ms = m;
      return true;
    }
    // (the output differing a few MCUs before a resynchronising gap, no gap
    // of the scan resuming in the kRsWin MCUs before: the gap from there,
    // searched again, once; a gap of its own would have no blocks to resume
    // at before it. Gaps one after another, as where a scan's tables are
    // damaged, each failing at the next MCU, take the gap of their own,
    // which goes to the marker)
    if (rs && i < gaps.size() && gaps[i].k == k && gaps[i].rs && gaps[i].gs && gaps[i].ms - m <= kGapBack &&
        (!i || gaps[i - 1].k != k || gaps[i - 1].mr + kRsWin <= m)) {
      gaps[i].ms = m, gaps[i].rs = 2, gaps[i].gs = 0;
      return true;
    }
    pjpg::pj_gap g;
    bzero(g);
    g.k = k, g.ms = m, g.rs = rs ? 2 : 0;
    if (gf_dsy && gf_fl > m) g.fl = gf_fl;
    g.gs = rs;
    if (rs && k < scm.size() && scm[k] >> 24 & 15) g.lo = m + 1, g.hi = m + kRsWin;  // (a refinement scan's: the blocks it may resume at)
    gaps.push_back(g);
    for (size_t j = gaps.size() - 1; j > i; j--) gaps[j] = gaps[j - 1];
    gaps[i] = g;
    return true;
  }

  // A cut image: every coefficient the model will not code (no scan
  // covers it, or the cut scan stopped before it: JModel::code_block()) is
  // zero in jp's planes, as the decompressor makes it
  bool cut_dead_zero() const {
    if (ji.lossless) {  // (a sample a short: JModel::code_ll_group())
      for (int c = 0; c < ji.nc; c++) {
        const int hr = ji.ll_rows(c);
        for (int y = 0; y < ji.bh[c]; y++) {
          const int x0 = y < hr ? ji.ll_reach(c, y) : 0;
          if (!pj_zeros(jp->cpl[c] + (size_t)y * ji.pw[c] + x0, (size_t)(ji.bw[c] - x0))) return false;
        }
      }
      return true;
    }
    for (int c = 0; c < ji.nc; c++)
      for (int by = 0; by < ji.ph[c]; by++)
        for (int bx = 0; bx < ji.pw[c]; bx++) {
          const short* b = jp->cpl[c] + ((size_t)by * ji.pw[c] + bx) * 64;
          bool ac = ji.ac_coded[c] && !ji.cut_dead(c, bx, by, true) && bx < ji.ac_w(c) && by < ji.ac_h(c);
          bool dc = ji.dc_coded[c] && !ji.cut_dead(c, bx, by, false) && bx < ji.dc_w(c) && by < ji.dc_h(c);
          if (!dc && b[0]) return false;
          if (!ac)
            for (int k = 1; k < 64; k++)
              if (b[k]) return false;
        }
    return true;
  }

  // The candidate at src[s]: a JPEG part if verify_jpeg() takes it (its
  // length), else 0 and in skip the bytes that become raw.
  size_t try_jpeg(size_t s, size_t& skip) {
    gaps.clear();
    size_t len = verify_jpeg(s, skip);
    // (an image cut short where another begins, its SOI: cut there, as at
    // damage)
    if (!len && soi2) {
      const size_t at = soi2;
      size_t sk;
      plim = at;
      len = verify_jpeg(s, sk);
      plim = 0;
      if (len && !cut_part) len = 0, gaps.clear();
    }
    if (!len) len = damaged(s);
    if (!len) return 0;
    if (pg_top) pg_top = false, this->pg_->part(src_off + s, len, this->n_out);
    part_s = s;
    nest_find(s);
    // (version 8: kept for the next image if that has this one's frame)
    u64 nb = 0;
    for (int c = 0; c < ji.nc; c++) nb += (u64)ji.pw[c] * (u64)ji.ph[c];
    // (version 9: kept for the next image if that is of its shape, smaller
    // or larger, or a nested one smaller: reduced 2^ks times, as many as
    // the largest of them is smaller by in both directions, to 8; at most
    // 2^26 pixels kept)
    // (version 11: a lossless image kept for the next if that has its
    // frame: at most 2^24 samples)
    cu_tv = false;
    if (tx_in && !tx_said) tx_head();  // (its first image: the text's part begins; version 114: before an earlier image it takes)
    RefEnt re;
    const bool ra = ref_find(s, len, re);  // (version 110)
    int nf = cut_part ? 0 : next_form(s, s + len, ji.nx, ji.ny);
    const int nf0 = nf;
    // (where the next one is none of those, one after it of this one's
    // shape, smaller or larger: its pixels kept for it, shape_ahead())
    bool ahead = false;
    if (!nf && !cut_part && !ji.lossless) nf = shape_ahead(s, s + len, ji.nx, ji.ny), ahead = nf != 0;
    // (not kept where the image kept before has the next one's frame and
    // this one has not: an attachment again after another, a photograph
    // after its copy of lower quality; version 55: nor where the next one
    // is this one turned or cut, as a portrait photograph among landscape
    // ones)
    if (nf >= 2 && !ji.lossless && kp_fn && kp_fn == nf_m && !memcmp(kp_f, nf_g, (size_t)nf_m)) nf = 0;
    // (nor where the next one is of this one's shape and the image kept
    // before, its pixels, is of its shape too and the better context for
    // it: kept_better())
    if (nf == 2 && !ji.lossless && kp_fn && this->kp_mode && kept_better(ji.nx, ji.ny)) nf = 0;
    // (nor where the next one is more than 16 times as wide: scaled up
    // that far it is no context, scaled_open()'s test takes none; the image
    // kept before stays, a photograph's thumbnail between its sizes)
    if (nf == 2 && !ji.lossless && (u64)ji.nx > 16 * (u64)ji.X) nf = 0;
    // (nor, kept for a smaller one of its sampling or one ahead, where it
    // is not of the shape of the image kept before and fewer of the images
    // after it have its shape than that one's: a thumbnail cut from the
    // photograph, which another cut to other sides takes a rectangle of,
    // JModel::ks_open(), as the first does)
    if ((nf == 4 || ahead) && !ji.lossless && kp_fn && this->kp_mode && crop_of_kept(s + len)) nf = 0;
    ji.keep = 0;
    // (of 64 luma blocks or more: 256 before, where the compressor's test
    // for the context took 256; not where the image kept before is a copy
    // of this one of finer detail, finer_copy_kept())
    if (nf == 1 && (u64)ji.pw[0] * (u64)ji.ph[0] >= 64 && nb <= ((u64)1 << (ji.lossless ? 24 : 20)) && !(!ji.lossless && finer_copy_kept())) ji.keep = 1;
    if (!cut_part && !ji.lossless && ji.keep != 1) {
      u8 f[32], g[32];
      const int n = frame_at(s, f);
      int ks = nf == 2 ? smaller_by(ji.nx, ji.ny) : -1;
      for (size_t k = 0; k < holes.size() && n; k++) {
        const bool hg = holes[k].nr || holes[k].b64;
        if (hg) memcpy(g, holes[k].gf, sizeof g);  // (version 62: gathered, its frame found then; 63: decoded)
        if (!(hg ? holes[k].gfn : frame_at(s + holes[k].from, g)) || !dct_frame(f, g)) continue;
        const int y = g[2] << 8 | g[3], x = g[4] << 8 | g[5];
        if (x && y && x <= ji.X && y <= ji.Y && same_shape(x, y, ji.X, ji.Y)) {
          const int t = smaller_by(x, y);
          if (ks < 0 || t < ks) ks = t;
        }
      }
      const bool big = (u64)ji.pw[0] * (u64)ji.ph[0] >= 64 && nb <= ((u64)1 << 20);
      // (version 55: a smaller image of this one's shape and sampling, not
      // half its size, kept as it is: a crop of it, or else its pixels as a
      // preview takes them, JModel::tmp_open())
      // (version 56: or a gray one of its luma's size or smaller, its
      // luma kept as a gray image's, JModel::kp_luma())
      if (nf == 2 && !ahead && ks == 0 && n && ((nf_m == n && frame_in(f, nf_g)) || gray_in(f, nf_g)) && big) ji.keep = 1;
      else if (ks >= 0 && (nb * 64 >> (2 * ks)) <= ((u64)1 << 26)) {
        ji.keep = 2, ji.ks = ks;
        // (reduced only as far as the images after the next, of its shape
        // too, allow, up to one larger: those it may be the context of,
        // kept_better())
        if (nf == 2 && ks > 0) {
          const int t = ks_ahead(s + len, f, ks);
          if ((nb * 64 >> (2 * t)) <= ((u64)1 << 26)) ji.ks = t;
        }
      }
      // (version 55: kept for the next if that has this one's frame
      // transposed, or is smaller of its sampling, unless a nested image
      // takes it reduced: a photograph of other sides or of a smaller size
      // is seldom its copy turned or cut, its thumbnail always smaller)
      else if ((nf == 3 || nf == 4 || nf == 5) && big) ji.keep = 1;
    }
    // (version 59: where the next one is none of those but larger, not of
    // this one's shape, and the image kept before is not of its shape: its
    // pixels kept for it, centre_of_next(); a photograph's square
    // thumbnail before its sizes, the centre of each, as a web site's
    // uploads hold them where it is smaller than 1024)
    if (!ji.keep && !nf0 && !ahead && !cut_part && !ji.lossless && (u64)ji.pw[0] * (u64)ji.ph[0] >= 64 && nb <= ((u64)1 << 20) && centre_of_next(s))
      ji.keep = 2, ji.ks = 0;
    if (ji.keep && !ji.lossless) kp_fn = frame_at(s, kp_f), memcpy(kp_t, cur_thumb(), sizeof kp_t), detail(kp_q, kp_sub), kp_nc = ji.nc;
    if (!gaps.empty()) this->ctl(kCtlPart, kPartGaps);  // (version 22)
    this->ctl(kCtlPart, cut_part ? kPartJpegCut : ji.keep == 1 ? kPartJpegKept : ji.keep == 2 ? kPartJpegKeptS : kPartJpeg);
    nest_ok = true;
    code_head();
    nest_ok = false;
    if (hole_i != holes.size()) err_raise("internal: a nested image's hole was not coded");
    if (!holes.empty()) this->kp_hold();  // (version 102)
    code_nested(s);
    this->kp_unhold();
    code_tail(s, len);
    if (!tx_in) crc = crcs.upd(crc, src.data() + s, len);
    if (ra) ref_add(re);
    st_jpeg++, st_jpeg_bytes += len, st_cut += cut_part;
    return len;
  }

  // Version 110: an earlier image made the kept part. The compressor keeps
  // (refs) each image of its input it codes whole (not nested nor in text;
  // neither cut nor with gaps, a DCT image not shifted whose steps are its
  // own, of 64 luma blocks to 2^20 blocks: ref_ok()). An image after it
  // takes it, where the kept part is not that already: a kPartRef part,
  // ctl(kCtlRefG) the bytes from that image's end to its own start,
  // ctl(kCtlRefL) that image's length, ctl(kCtlRefS) how it is kept (0 its
  // coefficients, 1 + s its pixels reduced 2^s times), before its own part.
  // Each side then parses those bytes again (the compressor its input's,
  // the decompressor its output's: parse_at()) and makes the kept part of
  // them (ref_keep()); the compressor's keep rules then find it the image
  // kept (its frame, thumbnail and detail that image's). The image after it
  // has a kRefBlocks-th of that image's blocks or more (the decompressor
  // checks it: the parses' work bounded by the images'). The compressor's: an
  // earlier image whose coefficients and steps are its (the same hash,
  // ref_hash(): a copy saved with other Huffman tables or progressive, as
  // jpegtran saves one, another photograph's of its frame between them),
  // whose blocks its code_planes() then finds its own (kCtlSame); or else
  // one of its planes' sizes whose picture is all but its (their
  // thumbnails' scene_diff() under kRefNear, the least among the latest
  // kRefLook images, both kRefSide pixels or more in each direction: not
  // a TIFF's strips) where the kept part's is not (kRefFar or more, twice
  // that one's): the photograph at another quality, others between them;
  // or else one of other sizes whose picture is its (under kRefSize, as
  // before): the photograph at another size, its pixels kept (reduced 2^s
  // times where it is 2^s times as large or more, to 8). Since version
  // 111's (compressor only), among them too an image whose picture turned
  // or mirrored as jpegtran turns it is this one's (the thumbnail turned
  // back, thumb_turn(): under kRefNear), and one whose picture this one's
  // is a part of, turned or not (crop_diff(): under kRefSize, among the
  // latest kRefCrop), each where half as far as the nearest of its planes'
  // sizes and nearer than the nearest of others; of these, and of one
  // taken for its picture, its coefficients kept (kRefS 0) where the image
  // is its copy turned or mirrored or a crop of it (of its components and
  // sampling, kRefCoef blocks at most: ref_keep(), JModel::kt_usable_of()),
  // as of the image before (version 55).
  static constexpr size_t kRefN = 1024, kRefLook = 256;
  static constexpr u64 kRefLen = (u64)1 << 28;
  static constexpr i64 kRefNear = 150, kRefFar = 100, kRefSize = 320, kAvPen = 30;
  static constexpr int kRefSide = 64;
  static constexpr u64 kRefBlocks = 256;  // (an earlier image's blocks at most so many times the image's)
  static constexpr u64 kRefCoef = (u64)1 << 20;  // (its blocks at most, kept as coefficients for a turned copy or a crop)
  static constexpr size_t kRefCrop = 64;         // (a crop's looked for among the latest so many)
  // (a crop, as it is or resized smaller, taken under kRefCropD alone, not
  // kRefSize: compared at so many places, and the resized at 22 scales, an
  // unrelated picture's thumbnail comes under kRefSize at the least of them,
  // 295 and 299 resized and 308 as it is among 96 small photographs (each
  // such image taking another photograph's 384x256 as the kept image, which
  // decompressing made its segment wait for those before it: 1.07 to 1.19
  // s on four CPUs instead of 0.76, the archive 36 bytes longer), where 288
  // parts of 24 photographs, a third to nine tenths of them each way, as
  // they are or resized, came to 220 at most)
  static constexpr i64 kRefCropD = 256;
  static INLINE u64 ref_mix(u64 h, u64 v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
  }
  // compressing: the hash of the planes and steps of the image verified
  // last, in sh that of its planes' sizes. Each plane's coefficients in
  // pieces of kRhPiece bytes, each piece's hash from sh, its plane and its
  // place alone, the pieces in threads where any of thr_free's is left
  // (big_420's 14 ms on one thread 5 ms); the hashes compared only with
  // others of the run, whatever the threads (the pieces are the same)
  static constexpr size_t kRhPiece = (size_t)1 << 20;
  struct RhJob {
    const u8* p[4];
    size_t n[4], i0[5];  // each plane's bytes, its first piece
    u64 sh;
    u64* o;
    static void run(void* a, size_t i) {
      RhJob& j = *(RhJob*)a;
      int c = 0;
      while (i >= j.i0[c + 1]) c++;
      const size_t at = (i - j.i0[c]) * kRhPiece, e = Min(at + kRhPiece, j.n[c]);
      const u64 h = ref_mix(ref_mix(j.sh, (u64)c), (u64)i);
      u64 l[4] = {h, h + 1, h + 2, h + 3};
      for (size_t k = at; k < e; k += 32)
        for (int t = 0; t < 4; t++) {
          u64 v;
          memcpy(&v, j.p[c] + k + 8 * t, 8);
          l[t] = ref_mix(l[t], v);
        }
      j.o[i] = ref_mix(ref_mix(ref_mix(ref_mix(h, l[0]), l[1]), l[2]), l[3]);
    }
  };
  u64 ref_hash(u64& sh) const {
    u64 h = ref_mix(0, (u64)ji.nc);
    for (int c = 0; c < ji.nc; c++) h = ref_mix(h, (u64)(u32)ji.pw[c] << 32 | (u32)ji.ph[c]);
    sh = h;
    RhJob j;
    j.sh = sh, j.i0[0] = 0;
    const int nc = ji.nc < 4 ? ji.nc : 4;
    for (int c = 0; c < nc; c++) {
      j.p[c] = (const u8*)jp->cpl[c], j.n[c] = (size_t)ji.pw[c] * ji.ph[c] * 128;
      j.i0[c + 1] = j.i0[c] + (j.n[c] + kRhPiece - 1) / kRhPiece;
    }
    const size_t m = j.i0[nc];
    Buf<u64> o;
    o.Init(), o.resize(m ? m : 1), j.o = o.data();
    if (m > 1 && __atomic_load_n(&thr_free, __ATOMIC_RELAXED) > 0)
      par_for(m, RhJob::run, &j);
    else
      for (size_t i = 0; i < m; i++) RhJob::run(&j, i);
    for (int c = 0; c < nc; c++) {
      for (int k = 0; k < 64; k += 2) h = ref_mix(h, (u64)(u32)ji.q[c][k] << 32 | (u32)ji.q[c][k + 1]);
      for (size_t i = j.i0[c]; i < j.i0[c + 1]; i++) h = ref_mix(h, o[i]);
    }
    o.Quit();
    return h;
  }
  // compressing, version 127: the hash of the planes' sizes (sh, as
  // ref_hash() gives it), the luma's steps and its first row of blocks (0
  // where some scan did not reach one of them: past a cut, in a gap)
  u64 ref_hash0(u64 sh) const {
    const u8* gd = ji.gdead[0];
    for (int bx = 0; bx < ji.bw[0]; bx++)
      if ((gd && gd[bx]) || ji.cut_dead(0, bx, 0, false) || ji.cut_dead(0, bx, 0, true)) return 0;
    u64 h = sh;
    for (int k = 0; k < 64; k += 2) h = ref_mix(h, (u64)(u32)ji.q[0][k] << 32 | (u32)ji.q[0][k + 1]);
    const u8* p = (const u8*)jp->cpl[0];
    for (size_t i = 0; i < (size_t)ji.bw[0] * 128; i += 8) {
      u64 v;
      memcpy(&v, p + i, 8);
      h = ref_mix(h, v);
    }
    return h ? h : 1;
  }
  // whether the image walked last (ji, jp's planes) may be kept so (with
  // dmg, version 127: may take an earlier one, cut as it may be)
  bool ref_ok(bool dmg = false) const {
    if ((!dmg && (cut_part || ji.cut)) || ji.lossless || ji.shifted || ji.nc < 1 || ji.nc > 4) return false;
    u64 nb = 0;
    for (int c = 0; c < ji.nc; c++) {
      if (!ji.q_set[c] || !ji.qdef[c] || !jp->cpl[c]) return false;
      nb += (u64)ji.pw[c] * (u64)ji.ph[c];
    }
    return nb <= ((u64)1 << 20) && (u64)ji.pw[0] * (u64)ji.ph[0] >= 64;
  }
  // jp parses the n bytes at b: its PJPG_QUIT or PJPG_ERR (dry: parser_run()'s)
  uint parse_at(const u8* b, size_t n, bool* dry) { return parser_run(jp, b, n, arc_ver, dry); }
  // jr parses the n bytes at b as an image (all of them, where whole; else
  // as many as it takes, in len), the walk's state its: true where it may
  // be kept (ref_ok()), its blocks in nb. ref_end() puts the state back.
  bool ref_begin(const u8* b, size_t n, bool whole, size_t& len, u64& nb, bool* dry = nullptr) {
    if (!jr) jr = parser_new();
    rp0 = jp, rc0 = cut_part;
    ji_sv = ji;
    blob.swap(rblob), scm.swap(rscm);
    jp = jr;
    len = 0, nb = 0;
    bool ok = parse_at(b, n, dry) == PJPG_QUIT && supported() && jp->n_spans && !jp->spans[jp->n_spans - 1].cut;
    if (ok) len = (size_t)jp->at(), ok = len <= n && (!whole || len == n);
    if (ok) {  // its blob, as verify_jpeg() makes it
      blob.clear();
      size_t p = 0;
      for (uint i = 0; i < jp->n_spans && ok; i++) {
        const pjpg::pj_span& sp = jp->spans[i];
        ok = (size_t)sp.pos >= p && (size_t)sp.end >= (size_t)sp.pos && (size_t)sp.end <= len;
        if (ok) blob.append(b + p, (size_t)sp.pos - p), p = (size_t)sp.end;
      }
      if (ok) blob.append(b + p, len - p);
    }
    if (ok) {
      cut_part = false, ji.cut_mcus = 0, ji.lscs = false;
      ok = walk_info() && ref_ok();
      for (int c = 0; c < ji.nc && ok; c++)
        ok = (int)jp->cpw[c] == ji.pw[c] && (int)jp->cph[c] == ji.ph[c], nb += (u64)ji.pw[c] * (u64)ji.ph[c];
    }
    return ok;
  }
  void ref_end() {
    jr->cap_free();
    jp = rp0;
    blob.swap(rblob), scm.swap(rscm);
    ji = ji_sv, cut_part = rc0;
  }
  // the image of the n bytes at b made the kept part, if it may be
  // (ref_ok(): false if not), its coefficients (s -1) or its pixels reduced
  // 2^s times (2^26 at most); the state its walk changes as it was. With
  // turn (compressing), its coefficients where they give this image's
  // planes as a copy of them turned or mirrored or a crop of them
  // (JModel::kt_usable_of(), kRefCoef blocks at most): s made -1; else as s
  // says (-2: none, false)
  bool ref_keep(const u8* b, size_t n, int& s, bool turn = false) {
    size_t len;
    u64 nb;
    bool ok = ref_begin(b, n, true, len, nb);
    if (ok && turn && nb <= kRefCoef && this->kt_usable_of(this->kt_of(ji, jp->cpl), this->kt_of(ji_sv, rp0->cpl))) s = -1;
    if (ok && (s < -1 || (s >= 0 && (s > 3 || (nb * 64 >> 2 * s) > ((u64)1 << 26))))) ok = false;
    if (ok) this->kp_set(ji, jp->cpl, s < 0 ? 1 : 2, s < 0 ? 0 : s), ref_nb = nb;
    ref_end();
    return ok;
  }
  // (compressing) the same of the earlier image e
  bool ref_keep(const RefEnt& e, int& s, bool turn) {
    const bool ok = ref_keep(ref_ptr(e), (size_t)e.len, s, turn);
    refb.Quit();
    return ok;
  }
  // (version 111) compressing, a segment's run made only to find its images
  // (args.scan): each image of its input that may be kept (the first at an
  // FF D8 FF, the next after its end), as ref_find() would remember it had
  // it coded it whole, into args.scan_out (the latest kRefN), for the
  // segments after it (args.ext)
  void ref_scan() {
    if (!jr) jr = parser_new();  // (outside ref_try()'s trap)
    PjAt p;
    p.Init(*args.whole);
    const size_t n = (size_t)(args.base + args.size);
    Buf<RefEnt>& o = *args.scan_out;
    for (size_t c = (size_t)args.base;;) {
      c = pj_next(p, c, n, 0xFF);
      if (c + 3 > n) break;
      if (p[c + 1] != 0xD8 || p[c + 2] != 0xFF) {
        c++;
        continue;
      }
      // (its bytes: those from c on in one piece; where its parse asks for
      // more, and there are more, those to where a walk says that it ends
      // and some after them, gathered, or four times as many)
      const size_t m = (size_t)Min<u64>(n - c, kRefLen);
      size_t k = m;
      const u8* b = args.whole->run(c, k);
      RefEnt e;
      bool dry = false, ok = ref_try(b, k, c, e, dry);
      while (dry && k < m) {
        k = Min(m, Max(pj_image_end(p, n, c) - c + 65536, k < m / 4 ? 4 * k : m));
        dry = false;
        ok = ref_try(args.whole->view(c, k, refb), k, c, e, dry);
      }
      if (!ok) {
        c++;
        continue;
      }
      if (o.size() == 2 * kRefN) memmove(o.data(), o.data() + kRefN, kRefN * sizeof(RefEnt)), o.resize(kRefN);
      o.push_back(e);
      c += (size_t)e.len;
      this->tell(kYieldTick);
    }
    if (o.size() > kRefN) memmove(o.data(), o.data() + (o.size() - kRefN), kRefN * sizeof(RefEnt)), o.resize(kRefN);
    refb.Quit();
  }
  // the image at b (n bytes at most) into e (its place at in the input
  // and the rest), where it may be kept: ref_begin()'s, its errors (a
  // damaged image's walk) taken for false; but where memory ran short,
  // raised again once the state is back (ref_end()): the scan fails
  bool ref_try(const u8* b, size_t n, u64 at, RefEnt& e, bool& dry) {
    ErrTrap t;
    if (setjmp(t.jb)) {
      ref_end();
      if (t.code != 1 && err_trap_) err_jump(*err_trap_, t.code);
      if (mem_short_) err_raise_s(t.why);
      return false;
    }
    err_push(t);
    size_t len;
    u64 nb;
    const bool ok = ref_begin(b, n, false, len, nb, &dry);
    if (ok) {
      e.at = at, e.len = len, e.h = ref_hash(e.sh), e.h0 = ref_hash0(e.sh), e.nb = nb;
      e.fn = frame_of(b, len, e.f), e.X = ji.X, e.Y = ji.Y, e.nc = ji.nc, detail(e.q, e.sub);
      cu_tv = false, memcpy(e.t, cur_thumb(), sizeof e.t), cu_tv = false;
    }
    err_pop(t);
    ref_end();
    return ok;
  }
  // the frame of the image of the n bytes at b, as frame_at() gives it (a
  // DNL image's of the height walked: ji.Y)
  int frame_of(const u8* b, size_t n, u8* f) const {
    size_t j = 2;
    while (j + 4 <= n) {
      if (b[j] != 0xFF || b[j + 1] == 0xFF) {
        j++;
        continue;
      }
      const u8 m = b[j + 1];
      if ((m >= 0xD0 && m <= 0xD7) || m == 0x01) {
        j += 2;
        continue;
      }
      const size_t L = (size_t)b[j + 2] << 8 | b[j + 3];
      if ((m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) || m == 0xF7) {
        if (L < 8 || j + 2 + L > n) return 0;
        const int nf = b[j + 9];
        int k = 0;
        if (nf < 1 || nf > 4 || L < 8 + 3 * (size_t)nf) return 0;
        f[k++] = m;
        for (int i = 4; i < 10; i++) f[k++] = b[j + i];
        for (int c = 0; c < nf; c++) f[k++] = b[j + 10 + 3 * c], f[k++] = b[j + 11 + 3 * c];
        if (!f[2] && !f[3]) f[2] = (u8)(ji.Y >> 8), f[3] = (u8)ji.Y;
        return k;
      }
      if (m == 0xDA || m == 0xD9 || L < 2) return 0;
      j += 2 + L;
    }
    return 0;
  }
  // the k-th latest image an image may take (of ref_cnt()): refs', then
  // (version 111) the earlier segments' (args.ext)
  const RefEnt& ref_at(size_t k) const {
    return k < ref_n ? refs[(ref_w + kRefN - 1 - k) % kRefN] : args.ext[args.ext_n - 1 - (k - ref_n)];
  }
  size_t ref_cnt() const { return ref_n + Min(args.ext_n, kRefN - ref_n); }
  // (version 114) an image in a text: refs' at from kTsBase on, its place
  // in the texts' bytes (ts, or those of the text being coded); kTsMax of
  // them kept, a text's at most kRefLen
  static constexpr u64 kTsBase = (u64)1 << 62, kTsMax = (u64)1 << 28;
  u64 ts_end() const { return ts_lo + ts.size(); }
  // the bytes of a text coded, ts's: the oldest dropped where more than
  // kTsMax (to half as many, its own with them)
  void ts_add(const u8* p, size_t n) {
    if (ts.size() + n > kTsMax) {
      const size_t keep = Min(ts.size(), n >= kTsMax / 2 ? (size_t)0 : (size_t)(kTsMax / 2 - n)), d = ts.size() - keep;
      memmove(ts.data(), ts.data() + d, keep), ts.resize(keep), ts_lo += d;
    }
    ts.append(p, n);
  }
  // compressing: whether the image e is still to be had (where in a text,
  // its bytes still in ts or in the text being coded), and its bytes
  bool ref_live(const RefEnt& e) const { return e.at < kTsBase || e.at - kTsBase >= ts_lo; }
  // compressing: whether the decompressor will likely have the image e by
  // the time it reaches the image at av_p in this segment: its own, or one
  // in a text, or an earlier segment's that ends as far into that segment
  // as av_p is into this one, or at most kAvSlack 64ths of a segment
  // further (the segments decompressed at once, at about the same pace; one
  // that ends further, its segment's last images, makes this segment's
  // thread wait for it: Pool::seg_read(), pjpg.cpp)
  static constexpr u64 kAvSlack = 16;
  u64 av_p;
  bool ref_av(const RefEnt& e) const {
    if (e.at >= kTsBase || e.at >= args.base || !args.segb || !args.size) return true;
    size_t i = 0;
    while (i + 1 < args.nsegb && args.segb[i + 1] <= e.at) i++;
    const u64 b = args.segb[i], l = args.segb[i + 1] - b;
    return ((e.at + e.len - b) << 12) / Max(l, (u64)1) <= (av_p << 12) / args.size + (kAvSlack << 6);
  }
  // (in the input: gathered in refb where not in one piece there)
  const u8* ref_ptr(const RefEnt& e) {
    if (e.at < kTsBase) return args.whole->view((size_t)e.at, (size_t)e.len, refb);
    const u64 a = e.at - kTsBase;
    return a >= ts_end() ? src.data() + (size_t)(a - ts_end()) : ts.data() + (size_t)(a - ts_lo);  // (in the text being coded: src its bytes)
  }
  // compressing: the earlier image the image verified last (at src[s],
  // len bytes) takes as the kept part, if any (its kPartRef part coded); in
  // e that image as one of refs, if it may be one (false if not)
  bool ref_find(size_t s, size_t len, RefEnt& e) {
    this->ks_hint_on = false;
    if (!args.whole || nest_d || len > kRefLen) return false;
    // (version 127: a cut image, or one with gaps, takes one too, but is
    // none an image after it takes)
    const bool own = gaps.empty() && ref_ok();
    if (!own && (arc_ver < 127 || !ref_ok(true))) return false;
    // (version 114: in a text, its place in the texts' bytes; an image
    // before the text, the text's place its, as the decompressor's output
    // is there till the text's end)
    e.at = tx_in ? kTsBase + ts_end() + s : args.base + src_off + s, e.len = len, e.h = ref_hash(e.sh), e.fn = frame_at(s, e.f);
    e.h0 = ref_hash0(e.sh);
    av_p = src_off + (tx_in ? 0 : s);
    e.X = ji.X, e.Y = ji.Y, e.nc = ji.nc, detail(e.q, e.sub), memcpy(e.t, cur_thumb(), sizeof e.t);
    e.nb = 0;
    for (int c = 0; c < ji.nc; c++) e.nb += (u64)ji.pw[c] * (u64)ji.ph[c];
    const size_t nr = ref_cnt();
    size_t x = nr;
    for (size_t k = 0; k < nr && x == nr; k++)
      if (ref_at(k).h == e.h && ref_live(ref_at(k))) x = k;
    if (x < nr && this->kp_is(ji, jp->cpl)) return own;  // (the kept part already: kCtlSame)
    bool px = false;
    // (compressor only: an image this one is a copy of turned or mirrored,
    // one it is a crop of, turned or not)
    size_t xt = nr, xc = nr;
    i64 cat[2] = {0, 0}, csz[2] = {0, 0};  // (the crop's place in that one, where not turned, and its sides there)
    int ct = 0;
    if (x == nr) {
      // (where the image kept is smaller one way, a thumbnail kept before
      // it, earlier images as large as this one both ways are looked for as
      // if none were kept)
      // (version 127: for a cut image, or one with gaps, looked for though the
      // image kept is near, its thumbnail telling too little of which copy is
      // nearest; one whose first row of luma blocks is the image's, h0,
      // first. A whole image takes one so first too where that row has an
      // AC coefficient, tx0: a flat one, a border, is many unrelated
      // frames' alike; and takes it within kRefSize even where not twice as
      // near as the image kept, as others must be: a copy damaged where no
      // gap shows, its thumbnail far from the image it came from)
      bool tx0 = false;
      for (int bx = 0; bx < ji.bw[0] && !tx0; bx++) tx0 = !pj_zeros(jp->cpl[0] + (size_t)bx * 64 + 1, 63);
      const i64 kd = own ? kept_diff() : 1000, kky = kp_f[2] << 8 | kp_f[3], kkx = kp_f[4] << 8 | kp_f[5];
      const bool ksm = kp_fn && (kkx < (i64)e.X || kky < (i64)e.Y);
      i64 bd, bs, bt, bc;
      size_t xs;
      const bool big = e.X >= kRefSide && e.Y >= kRefSide;  // (a strip's thumbnail none)
      // (version 127: the thumbnail of an image some of whose blocks no scan
      // reached compared over its cells they are under half of, cu_m; a cut
      // one's, past a cut of its luma's DC, not looked for turned or as a
      // crop)
      const u8* am = cu_d ? cu_m : nullptr;
      const bool tc = !ji.cut || !ji.cut_dc[0];
      i32 tu[8][256];  // (this image's thumbnail turned back by each transform, and its sides)
      i64 tx[8], ty[8];
      if (big)
        for (int t = 0; t < 8; t++) thumb_turn(e.t, t, e.X, e.Y, tu[t], tx[t], ty[t]);
      // the nearest (with avl, of those the decompressor will likely have:
      // ref_av()), and its distance
      auto look = [&](bool avl) -> i64 {
        x = xt = xc = xs = nr, px = false, ct = 0, cat[0] = cat[1] = csz[0] = csz[1] = 0;
        bd = kRefNear, bs = kRefSize, bt = kRefNear, bc = kRefSize;
        for (size_t k = 0, l = 0; k < nr && l < kRefLook && (kd >= kRefFar || ksm) && big; k++) {
          const RefEnt& r = ref_at(k);
          if (!ref_live(r) || (avl && !ref_av(r))) continue;
          l++;
          const i64 kdr = ksm && r.X >= (i64)e.X && r.Y >= (i64)e.Y ? 1000 : kd;
          if (kdr < kRefFar) continue;
          if (r.X < kRefSide || r.Y < kRefSide || r.nb > kRefBlocks * e.nb) continue;
          const i64 d = scene_diff(e.t, e.X, e.Y, r.t, r.X, r.Y, am);
          // (a crop as it is, and turned (transposed) where it does not fit so
          // or is of the other orientation: a portrait one of a landscape
          // image)
          const bool c0 = tx[0] <= r.X && ty[0] <= r.Y && (e.X < e.Y) == (r.X < r.Y);
          if (r.nc == e.nc && r.nb <= kRefCoef && tc)
            for (int t = 0; t < 8; t++)
              if (tx[t] <= r.X && ty[t] <= r.Y) {
                const bool cr = l <= kRefCrop && (t ? (t & 1) && !c0 : true);
                i64 at[2] = {0, 0}, cs[2] = {tx[t], ty[t]};
                const i64 dt = t ? scene_diff(tu[t], tx[t], ty[t], r.t, r.X, r.Y) : 1000;
                i64 dc = cr ? crop_diff(tu[t], tx[t], ty[t], r.t, r.X, r.Y, at) : 1000;
                if (dc >= kRefCropD) dc = 1000;
                if (cr && !t) {  // (or a crop resized smaller, of under 15/16 of it one way: else it is that one resized)
                  i64 a2[2], s2[2];
                  const i64 d2 = scrop_diff(tu[0], tx[0], ty[0], r.t, r.X, r.Y, a2, s2);
                  if (d2 < dc && d2 < kRefCropD && (s2[0] * 16 < r.X * 15 || s2[1] * 16 < r.Y * 15)) dc = d2, at[0] = a2[0], at[1] = a2[1], cs[0] = s2[0], cs[1] = s2[1];
                }
                if (dt < bt && 2 * dt < kdr) bt = dt, xt = k;
                if (dc < bc && 2 * dc < kdr) bc = dc, xc = k, ct = t, cat[0] = at[0], cat[1] = at[1], csz[0] = cs[0], csz[1] = cs[1];
              }
          const bool hm = (!own || tx0) && e.h0 && r.h0 == e.h0;
          if (2 * d >= kdr && !(hm && d < kRefSize)) continue;
          const i64 dq = hm ? -1 : d;
          if (r.sh == e.sh ? dq < bd : dq < bs) (r.sh == e.sh ? bd : bs) = dq, (r.sh == e.sh ? x : xs) = k;
        }
        if (xt != nr && (x != nr ? 2 * bt >= bd : xs != nr && bt >= bs)) xt = nr;
        if (xc != nr && (x != nr ? 2 * bc >= bd : xs != nr && bc >= bs)) xc = nr;
        if (x == nr) x = xs, px = true;
        i64 d = x != nr ? (px ? bs : bd) : 1000;
        if (xt != nr) d = Min(d, bt);
        if (xc != nr) d = Min(d, bc);
        return d;
      };
      const i64 d1 = look(false);
      // (an earlier segment's image the decompressor would wait for: one it
      // will likely have instead, where there is one about as near, kAvPen
      // more at most, of the same size or not as the first, and quantized as
      // close to this image or closer: a burst of 12 photographs of 3000x2000
      // in 2 segments decompressed in 1.6 CPUs instead of 1.0, its archive
      // 0.17 % larger; 1,259 assorted images in 15, 2.91 CPUs to 3.02, 111 in
      // 12, 2.87 to 3.18, their archives 0.009 % and 0.0007 % smaller)
      auto late = [&](size_t y) { return y != nr && !ref_av(ref_at(y)); };
      if (late(x) || late(xt) || late(xc)) {
        const size_t sx = x, sxt = xt, sxc = xc;
        const bool spx = px;
        const int sct = ct;
        const i64 sat[2] = {cat[0], cat[1]}, ssz[2] = {csz[0], csz[1]};
        const i64 d2 = look(true);
        auto first = [&](size_t a, size_t b, size_t c) { return a != nr ? a : b != nr ? b : c; };
        const size_t y1 = first(sx, sxt, sxc), y2 = first(x, xt, xc);
        if (y2 == nr || d2 > d1 + kAvPen || px != spx || q_abs64(ref_at(y2).q - e.q) > q_abs64(ref_at(y1).q - e.q))
          x = sx, xt = sxt, xc = sxc, px = spx, ct = sct, cat[0] = sat[0], cat[1] = sat[1], csz[0] = ssz[0], csz[1] = ssz[1];
      }
    }
    int rs = -1;  // (its coefficients, or its pixels reduced 2^rs times)
    bool kt = false;
    for (int i = 0; i < 2 && !kt; i++) {  // (their coefficients where they give this image turned, mirrored or cut: else as below)
      const size_t y = i ? xc : xt;
      if (y == nr || (i && !ct && (csz[0] != e.X || csz[1] != e.Y))) continue;  // (a crop resized: not by its coefficients)
      const RefEnt& r = ref_at(y);
      int s = -2;
      if (ref_keep(r, s, true)) kt = true, x = y, px = false;
    }
    if (!kt) {
      // (else a crop as it is of one, also where nearer than a pick of
      // another size, px: its pixels as they are, and the crop's place for
      // version 58's rectangle, or version 112's of a part of its shape,
      // JModel::ks_pick())
      bool hc = false;
      if ((x == nr || px) && xc != nr && !ct) x = xc, px = hc = true;
      if (x == nr) return own;
      const RefEnt& r = ref_at(x);
      if (hc) {
        rs = 0;
        this->ks_hint_on = true, this->ks_hint[0] = cat[0], this->ks_hint[1] = cat[1], this->ks_hint[2] = e.X, this->ks_hint[3] = e.Y;
        this->ks_hint[4] = csz[0], this->ks_hint[5] = csz[1];
      } else if (px) {
        rs = 0;
        while (rs < 3 && ((u64)e.X << (rs + 1)) <= (u64)r.X && ((u64)e.Y << (rs + 1)) <= (u64)r.Y) rs++;
        if ((r.nb * 64 >> 2 * rs) > ((u64)1 << 26)) return own;
      }
      if (!ref_keep(r, rs, px && r.nc == e.nc)) return own;
    }
    const RefEnt& r = ref_at(x);
    this->ctl(kCtlPart, kPartRef);
    // (version 114: where the texts coded so far hold bytes, whether it is
    // in a text, and its place back from their end, of this image's)
    const u64 pt = ts_end() + (tx_in ? s : 0), po = tx_in ? tx_at : e.at;
    if (pt) this->ctl(kCtlRefT, r.at >= kTsBase);
    this->ctl(kCtlRefG, (i64)(r.at >= kTsBase ? pt - (r.at - kTsBase) - r.len : po - r.at - r.len));
    this->ctl(kCtlRefL, (i64)r.len - 1);
    this->ctl(kCtlRefS, rs + 1);
    kp_fn = r.fn, memcpy(kp_f, r.f, sizeof kp_f), memcpy(kp_t, r.t, sizeof kp_t), kp_q = r.q, kp_sub = r.sub, kp_nc = r.nc;
    st_refs++;
    return own;
  }
  void ref_add(const RefEnt& e) {
    if (refs.size() <= ref_w) refs.resize(ref_w + 1);  // (as images come, to kRefN)
    refs[ref_w] = e, ref_w = (ref_w + 1) % kRefN, ref_n = Min(ref_n + 1, kRefN);
  }
  // decompressing: the n bytes of the run's output from a on (the
  // driver's, then those not yet given it) into b
  void out_copy(u64 a, size_t n, u8* b) {
    const size_t cur = (size_t)(this->outptr - this->outbeg);
    const u64 fl = this->n_out - cur;
    size_t k = 0;
    if (a < fl) {
      k = (size_t)Min<u64>(n, fl - a);
      if (!args.own_read || args.own_read(args.own_ctx, a, k, b)) err_raise("internal: the output written so far is not to be had");
    }
    if (k < n) memcpy(b + k, this->outbeg + (size_t)(a + k - fl), n - k);
  }
  // (version 111) the n bytes of the whole output from a on into b: of the
  // segments before the run's (args.seg_read(), once they have made them),
  // then of its own
  void whole_copy(u64 a, size_t n, u8* b) {
    const u64 B = args.base;
    size_t k = 0;
    if (a < B) {
      k = (size_t)Min<u64>(n, B - a);
      const int r = args.seg_read ? args.seg_read(args.seg_ctx, a, k, b) : 1;
      // ("out of memory": to be run again alone, after the segment it reads)
      if (r) err_raise("%s: %llu bytes of the output %llu bytes before this segment's are not to be had", r == 2 ? "out of memory" : "corrupt stream", (unsigned long long)k, (unsigned long long)(B - a));
    }
    if (k < n) out_copy(a + k - B, n - k, b + k);
  }

  // compressing: the nested images of the image at src[s], its header coded
  // (version 90: and theirs, kNestDepth deep)
  void code_nested(size_t s) {
    for (size_t k = 0; k < holes.size(); k++) {
      if (k && !nest_d) this->kp_back();  // (version 102: as before the first)
      const Hole h = holes[k];
      const bool g = h.nr != 0 || h.b64;  // (version 62: gathered from its pieces; 63: decoded)
      const size_t at = (g ? 0 : s) + h.from;
      if (g) nest_src(true);
      nest_in();
      plim = h.lim;
      size_t sk, l = verify_jpeg(at, sk);
      plim = 0;
      if (l != (h.b64 ? h.lim : h.tot) || cut_part != h.cut) err_raise("internal: a nested image did not verify again");
      if (nest_d < kNestDepth)
        nest_find(at);
      else
        holes.clear(), npieces.clear();
      nest_ok = nest_d < kNestDepth;
      code_head();
      nest_ok = false;
      if (hole_i != holes.size()) err_raise("internal: a nested image's hole was not coded");
      code_nested(at);
      code_tail(at, l);
      nest_out();
      if (g) nest_src(false);
      st_nested++;
    }
  }

  // The image verified last (verify_jpeg()): its blob and coefficients;
  // then (that at src[s] of len bytes) its side information and tails
  // The quantization tables the image uses without defining them (version
  // 6): the archive gives each (into JInfo's q), from qs compressing
  void code_qt() {
    if (ji.lossless) return;
    int how[4] = {-1, -1, -1, -1};
    for (int c = 0; c < ji.nc; c++) {
      int t = ji.qn[c];
      if (!ji.q_set[c] || ji.qdef[c] || t < 0) continue;
      if (how[t] < 0) {
        i64 v = 0;
        if (ENC) {
          if (!qs_ok[t]) qs_ahead(part_s);
          v = !qs_ok[t] ? 0 : qa_ok[t] && !memcmp(qa[t], qs[t], sizeof qa[t]) ? 1 : 2;
        }
        v = this->ctl(kCtlQt, v);
        if (v > 2 || (v == 1 && !qa_ok[t])) err_raise("corrupt stream: a quantization table choice %lld", (long long)v);
        if (v == 2) {  // as the blob's DQT: a standard table, or the values
          i64 b = ENC ? jstd_qfind(nullptr, false, qs[t]) : 0;
          b = this->ctl(kCtlDqt, b);
          if (b < 0 || b > kQtNamed) err_raise("corrupt stream: a standard quantization table %lld", (long long)b);
          if (b) {
            for (int n = 0; n < 64; n++) qa[t][n] = jstd_qval((int)b - 1, n, 255);
          } else
            for (int k = 0; k < 64; k++) {
              i64 x = this->ctl(kCtlQtVal, ENC ? (i64)qs[t][jpeg_natural_order[k]] - 1 : 0) + 1;
              if (x < 1 || x > 65535) err_raise("corrupt stream: a quantization value %lld", (long long)x);
              qa[t][jpeg_natural_order[k]] = (int)x;
            }
          qa_ok[t] = true;
        }
        how[t] = (int)v;
      }
      if (how[t]) memcpy(ji.q[c], qa[t], sizeof ji.q[c]);
    }
  }
  // compressing: whether src[s] is a tables-only stream (SOI, table and
  // miscellaneous segments, EOI) that defines a quantization table; its
  // tables into q and ok (natural order, a 0 as 1)
  bool tables_only(size_t s, int (*q)[64], bool* ok) {
    int tq_[4][64];
    bool ok_[4] = {false, false, false, false}, any = false;
    size_t i = s + 2;
    for (int n = 0; n < 256; n++) {
      fill(i + 4);
      if (i + 2 > src.size() || src[i] != 0xFF) return false;
      u32 m = src[i + 1];
      if (m == 0xD9) {
        if (!any) return false;
        for (int t = 0; t < 4; t++)
          if (ok_[t]) memcpy(q[t], tq_[t], sizeof tq_[t]), ok[t] = true;
        return true;
      }
      if (i + 4 > src.size()) return false;
      if (m != 0xDB && m != 0xC4 && m != 0xCC && m != 0xDD && m != 0xFE && (m < 0xE0 || m > 0xEF)) return false;
      size_t len = (size_t)src[i + 2] << 8 | src[i + 3];
      if (len < 2) return false;
      fill(i + 2 + len + 4);
      if (i + 2 + len > src.size()) return false;
      if (m == 0xDB)
        for (size_t j = i + 4, e = i + 2 + len; j < e;) {
          u32 pq = src[j] >> 4, tq = src[j] & 15;
          j++;
          if (pq > 1 || tq > 3 || j + 64 * (pq + 1) > e) return false;
          for (int k = 0; k < 64; k++, j += pq + 1) {
            int v = pq ? src[j] << 8 | src[j + 1] : src[j];
            tq_[tq][jpeg_natural_order[k]] = v ? v : 1;
          }
          ok_[tq] = any = true;
        }
      i += 2 + len;
    }
    return false;
  }
  // compressing: the frame (SOF) of the image at src[s]: its precision,
  // size and components with their sampling (not their tables), in f (n
  // bytes); 0 if none within 64 KB, or within 64 KB of the end of the
  // segments that follow the SOI one after another (64 MB at most: a C2PA
  // manifest's or a large ICC profile's segments before the SOF)
  int frame_at(size_t s, u8* f) {
    size_t j = s + 2, e = s + ((size_t)1 << 16);
    bool chain = true;
    while (j < e) {
      fill(j + 4);
      if (j + 4 > src.size()) return 0;
      if (src[j] != 0xFF) {  // (a byte before a marker that is not one: libjpeg's decoder skips it)
        j++, chain = false;
        continue;
      }
      u8 m = src[j + 1];
      if (m == 0xFF) {
        j++, chain = false;
        continue;
      }
      if ((m >= 0xD0 && m <= 0xD7) || m == 0x01) {
        j += 2;
        continue;
      }
      size_t L = (size_t)src[j + 2] << 8 | src[j + 3];
      if ((m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) || m == 0xF7) {
        fill(j + 2 + L);
        if (L < 8 || j + 2 + L > src.size()) return 0;
        int nf = src[j + 9], n = 0;
        if (nf < 1 || nf > 4 || L < 8 + 3 * (size_t)nf) return 0;
        f[n++] = m;
        for (int k = 4; k < 10; k++) f[n++] = src[j + k];
        for (int c = 0; c < nf; c++) f[n++] = src[j + 10 + 3 * c], f[n++] = src[j + 11 + 3 * c];
        if (!f[2] && !f[3]) {  // (version 20: 0 lines, a DNL segment's)
          const uint h = dnl_ahead(s);
          f[2] = (u8)(h >> 8), f[3] = (u8)h;
        }
        return n;
      }
      if (m == 0xDA || m == 0xD9 || L < 2) return 0;
      j += 2 + L;
      if (chain) e = Min(Max(e, j + ((size_t)1 << 16)), s + ((size_t)1 << 26));
    }
    return 0;
  }
  // whether frames f and g (of frame_at()) are both of DCT images (baseline,
  // extended, progressive; Huffman or arithmetic), of one precision and as
  // many components, or one of them gray
  static bool dct_frame(const u8* f, const u8* g) {
    auto dct = [](u8 m) { return m == 0xC0 || m == 0xC1 || m == 0xC2 || m == 0xC9 || m == 0xCA; };
    return dct(f[0]) && dct(g[0]) && f[1] == g[1] && (f[6] == g[6] || f[6] == 1 || g[6] == 1);
  }
  // whether frame g (of frame_at()) is frame f transposed: its size's and
  // its components' sampling factors' sides exchanged (its marker aside)
  static bool frame_tr(const u8* f, const u8* g) {
    if (f[1] != g[1] || f[2] != g[4] || f[3] != g[5] || f[4] != g[2] || f[5] != g[3] || f[6] != g[6]) return false;
    for (int c = 0; c < f[6]; c++)
      if (f[7 + 2 * c] != g[7 + 2 * c] || f[8 + 2 * c] != (u8)(g[8 + 2 * c] << 4 | g[8 + 2 * c] >> 4)) return false;
    return true;
  }
  // whether frame g is smaller than frame f, of its precision, components
  // and their sampling (or of its sampling transposed, and smaller than it
  // transposed)
  static bool frame_in(const u8* f, const u8* g) {
    if (f[1] != g[1] || f[6] != g[6]) return false;
    const int fy = f[2] << 8 | f[3], fx = f[4] << 8 | f[5], gy = g[2] << 8 | g[3], gx = g[4] << 8 | g[5];
    bool s = true, t = true;
    for (int c = 0; c < f[6]; c++) {
      if (f[7 + 2 * c] != g[7 + 2 * c]) return false;
      s = s && f[8 + 2 * c] == g[8 + 2 * c], t = t && f[8 + 2 * c] == (u8)(g[8 + 2 * c] << 4 | g[8 + 2 * c] >> 4);
    }
    return gx && gy && ((s && gx <= fx && gy <= fy && (gx < fx || gy < fy)) || (t && gx <= fy && gy <= fx && (gx < fy || gy < fx)));
  }
  // version 56: whether frame g is a gray image (of a DCT frame, its
  // precision) of frame f's luma size or smaller, as such or transposed,
  // f of more components, its first of their largest sampling (a luma not
  // subsampled: jpegtran's -grayscale takes it, turned or cut too)
  static bool gray_in(const u8* f, const u8* g) {
    if (!dct_frame(f, g) || f[6] < 2 || g[6] != 1) return false;
    for (int c = 1; c < f[6]; c++)
      if ((f[8 + 2 * c] >> 4) > (f[8] >> 4) || (f[8 + 2 * c] & 15) > (f[8] & 15)) return false;
    const int fy = f[2] << 8 | f[3], fx = f[4] << 8 | f[5], gy = g[2] << 8 | g[3], gx = g[4] << 8 | g[5];
    return gx && gy && ((gx <= fx && gy <= fy) || (gx <= fy && gy <= fx));
  }
  // compressing: whether the image kept before (its pixels, reduced
  // 2^kp_s times) is a better context than this one would be for the next
  // (nx x ny, of this one's shape) where it is of its shape too: of the two
  // as they would be kept, the smallest of its size or larger, else the
  // larger; where they are as large, the one of finer detail (kept_finer()),
  // else this one (a photograph's sizes after one another, as a web site's
  // uploads hold them: one reduced predicts better than one enlarged; a
  // photograph's thumbnail after it takes it; its copies of other quality
  // before a larger one, the finest)
  bool kept_better(int nx, int ny) {
    if (!dct_frame(kp_f, nf_g)) return false;
    const int ky = kp_f[2] << 8 | kp_f[3], kx = kp_f[4] << 8 | kp_f[5];
    if (!kx || !ky || !nx || !ny || !same_shape(nx, ny, kx, ky) || kept_diff() >= 300) return false;
    const int ke = this->kp_mode == 2 ? kx >> this->kp_s : kx, be = ji.X >> smaller_by(nx, ny);
    if (ke == be && kept_finer()) return true;
    if (ke >= nx) return be < nx || ke < be;
    return be < nx && ke > be;
  }
  // compressing: whether the image kept before is a copy of this one (of
  // its size, its picture all but the same: kept_diff() under 50, where a
  // video's frames that move are 58 and more) of finer detail: kept for
  // the next one of this one's frame in its place, the copies of a
  // photograph at other qualities after one another taking the finest
  bool finer_copy_kept() {
    const int ky = kp_f[2] << 8 | kp_f[3], kx = kp_f[4] << 8 | kp_f[5];
    return kp_fn && kx == ji.X && ky == ji.Y && kept_finer() && kept_diff() < 50;
  }
  // compressing: whether the image kept before is of finer detail than this
  // one (detail()): as many components or more, its luma's quantizers'
  // sum smaller, its chroma no more subsampled
  bool kept_finer() {
    i64 q;
    int sub;
    detail(q, sub);
    return kp_nc >= ji.nc && kp_q < q && (ji.nc < 3 || kp_sub <= sub);
  }
  // compressing: this image's detail: its luma's quantizers' sum (q), its
  // chroma's subsampling (sub: the luma's blocks to a chroma block's; 0
  // where it has no chroma)
  void detail(i64& q, int& sub) {
    q = 0;
    for (int k = 0; k < 64; k++) q += ji.q_set[0] ? ji.q[0][k] : 1 << 16;
    sub = ji.nc >= 3 && ji.hs[1] > 0 && ji.vs[1] > 0 ? ji.maxh * ji.maxv / (ji.hs[1] * ji.vs[1]) : 0;
  }
  // compressing: 2 where an image after the next one (its SOI within 1 MB
  // of src[e], of the first 16) has the frame of the one at src[s] but for
  // its marker (both DCT) and its size (nx x ny, of its shape, smaller or
  // larger), as next_form()'s 2, its frame in nf_g; else 0
  int shape_ahead(size_t s, size_t e, int& nx, int& ny) {
    u8 f[32], g[17][32];
    int gl[17];
    if (!frame_at(s, f)) return 0;
    const int y = f[2] << 8 | f[3], x = f[4] << 8 | f[5];
    const int k = frames_ahead(e, g, gl, 17);
    for (int i = 1; i < k; i++)
      if (gl[i] > 0 && dct_frame(f, g[i])) {
        const int gy = g[i][2] << 8 | g[i][3], gx = g[i][4] << 8 | g[i][5];
        if (gx && gy && ((gx <= x && gy <= y) || (gx >= x && gy >= y)) && same_shape(gx, gy, x, y)) {
          nx = gx, ny = gy, nf_m = gl[i];
          memcpy(nf_g, g[i], sizeof nf_g);
          return 2;
        }
      }
    return 0;
  }
  // compressing: the frames (their lengths in fl, 0 none) of the first max
  // images after src[e], their SOI within 1 MB of it, as next_form()
  // finds the next one: in src, the first image in each text there
  // (nf_text()), and inside a text, past its end (as next_form()); how
  // many
  int frames_ahead(size_t e, u8 (*fr)[32], int* fl, int max) {
    int k = 0;
    const size_t lim = e + ((size_t)1 << 20);
    fill(lim + 3);
    size_t j = e;
    for (;;) {
      const size_t L = Min(lim, src.size() >= 3 ? src.size() - 3 : (size_t)0);
      if (j >= L || k >= max) break;
      const u8* p = (const u8*)memchr(src.data() + j, 0xFF, L - j);
      const size_t z = p ? (size_t)(p - src.data()) : L;
      size_t te = 0;
      const int m = nf_text(src.data(), src.size(), j, z, fr[k], te);
      if (m != -1) {  // (a text: its first image, after it)
        if (m >= 0) fl[k++] = m;
        if (te <= j) break;
        j = te;
        continue;
      }
      j = z;
      if (!p) continue;
      if (src[j + 1] == 0xD8 && src[j + 2] == 0xFF) {
        fl[k] = frame_at(j, fr[k]), k++, j += 3;
        continue;
      }
      j++;
    }
    if (k < max && tx_in && j >= src.size() - Min(src.size(), (size_t)3)) {  // (inside a text: after its end)
      const size_t a = tx_k + tx_T, b = Min(tx_bytes.size(), a + (lim - Min(lim, src.size())));
      for (size_t t = a; t < b && k < max;) {
        const u8* p = (const u8*)memchr(tx_bytes.data() + t, 0xFF, b - t);
        const size_t z = p ? (size_t)(p - tx_bytes.data()) : b;
        size_t te = 0;
        const int m = nf_text(tx_bytes.data(), tx_bytes.size(), t, z, fr[k], te);
        if (m != -1) {
          if (m >= 0) fl[k++] = m;
          if (te <= t) break;
          t = te;
          continue;
        }
        if (!p) break;
        t = z + 1;
        if (z + 2 < tx_bytes.size() && tx_bytes[z + 1] == 0xD8 && tx_bytes[z + 2] == 0xFF) fl[k] = pj_frame_at(tx_bytes.data(), tx_bytes.size(), z, fr[k]), k++, t = z + 3;
      }
    }
    return k;
  }
  // compressing: whether this image is not of the shape of the image kept
  // before (both DCT) and fewer of the images after src[e] (their SOI
  // within 1 MB, the first 16) have its shape than that one's, the two
  // counted too: the photograph's shape, of most of its sizes, the kept
  // one's
  bool crop_of_kept(size_t e) {
    u8 g[16][32];
    int gl[16];
    const int ky = kp_f[2] << 8 | kp_f[3], kx = kp_f[4] << 8 | kp_f[5];
    if (!kx || !ky || same_shape(ji.X, ji.Y, kx, ky) || kept_diff() > 400) return false;
    int ck = 1, cx = 1;
    const int k = frames_ahead(e, g, gl, 16);
    for (int i = 0; i < k; i++)
      if (gl[i] && dct_frame(kp_f, g[i])) {
        const int y = g[i][2] << 8 | g[i][3], x = g[i][4] << 8 | g[i][5];
        if (x && y) ck += same_shape(x, y, kx, ky), cx += same_shape(x, y, ji.X, ji.Y);
      }
    return ck > cx;
  }
  // compressing: this image's thumbnail (cu_t, made once a part): its
  // luma's DCs, dequantized, averaged over 16 x 16 cells of the blocks
  // covering it (a cell without one: the block at its centre's); version
  // 127: of the blocks some scan reached (cu_d, cu_m)
  const i32* cur_thumb() {
    if (cu_tv) return cu_t;
    const int w = ji.bw[0], h = ji.bh[0], q = ji.q[0][0];
    i64 sum[256];
    i32 n[256], nl[256];
    memset(sum, 0, sizeof sum), memset(n, 0, sizeof n), memset(nl, 0, sizeof nl);
    const short* p = jp->cpl[0];
    const u8* gd = ji.gdead[0];
    auto dead = [&](int bx, int by) { return (gd && gd[(size_t)by * ji.pw[0] + bx]) || ji.cut_dead(0, bx, by, false); };
    cu_d = false;
    for (int by = 0; by < h; by++)
      for (int bx = 0; bx < w; bx++) {
        const int k = by * 16 / h * 16 + bx * 16 / w;
        n[k]++;
        if (dead(bx, by)) {
          cu_d = true;
          continue;
        }
        sum[k] += (i64)p[((size_t)by * ji.pw[0] + bx) * 64] * q, nl[k]++;
      }
    for (int k = 0; k < 256; k++) {
      const int bx = (2 * (k & 15) + 1) * w / 32, by = (2 * (k >> 4) + 1) * h / 32;
      cu_t[k] = nl[k] ? (i32)(sum[k] / nl[k]) : (i32)p[((size_t)by * ji.pw[0] + bx) * 64] * q;
      cu_m[k] = n[k] ? 2 * nl[k] >= n[k] && nl[k] : !dead(bx, by);
    }
    cu_tv = true;
    return cu_t;
  }
  // compressing: the thumbnail a (of an image x x y) as the picture turned
  // back by transform t (JModel::kt_src()'s: bit 0 transposed, then bit 1
  // mirrored left to right, bit 2 top to bottom) has it, into o (of an
  // image X x Y)
  static void thumb_turn(const i32* a, int t, i64 x, i64 y, i32* o, i64& X, i64& Y) {
    for (int cy = 0; cy < 16; cy++)
      for (int cx = 0; cx < 16; cx++) {
        const int u = t & 2 ? 15 - cx : cx, v = t & 4 ? 15 - cy : cy;
        o[t & 1 ? u * 16 + v : v * 16 + u] = a[cy * 16 + cx];
      }
    X = t & 1 ? y : x, Y = t & 1 ? x : y;
  }
  // compressing: how far thumbnail a (of an image x x y) is from b's (X x
  // Y, larger) as a crop of it (as scene_diff(): over b's cells that the
  // crop covers whole, 9 or more, a averaged over each), at the place
  // nearest, across and down in steps of half a cell of b (by 16 cells
  // spread over the crop, then by all at the places around that one, if
  // under 1.5 kRefSize by 16), where a is a third of b or more each way
  // (1000 else); that place into at (in b's pixels: x, y)
  // compressing: crop_diff() of a part of b resized smaller: its sides
  // there x and y times k = 2^(i/16), at every fourth i from 4 while they
  // fit, then at the six i around the nearest; its sides there into cs
  // (1000 where none is near)
  static i64 scrop_diff(const i32* a, i64 x, i64 y, const i32* b, i64 X, i64 Y, i64* at, i64* cs) {
    static constexpr i64 kP16[16] = {65536, 68438, 71468, 74632, 77936, 81386, 84990, 88752, 92682, 96785, 101070, 105545, 110218, 115098, 120194, 125515};
    i64 best = 1000;
    int bi = 0;
    // (at k = 2^(i/16): false where the sides do not fit)
    auto try_k = [&](int i) {
      const i64 f = kP16[i & 15] << (i >> 4), w = (x * f + 32768) >> 16, h = (y * f + 32768) >> 16;
      if (w > X || h > Y) return false;
      i64 t[2];
      const i64 d = crop_diff(a, w, h, b, X, Y, t);
      if (d < best) best = d, bi = i, at[0] = t[0], at[1] = t[1], cs[0] = w, cs[1] = h;
      return true;
    };
    for (int i = 4; i < 64 && try_k(i); i += 4) {}
    if (best < 1000)
      for (int i = bi - 3, c = bi; i <= c + 3; i++)
        if (i != c && i > 0) try_k(i);
    return best;
  }
  static i64 crop_diff(const i32* a, i64 x, i64 y, const i32* b, i64 X, i64 Y, i64* at) {
    if (x <= 0 || y <= 0 || x > X || y > Y || 3 * x < X || 3 * y < Y || (x == X && y == Y)) return 1000;
    i64 P[17][17];  // (a's sums over its cells left of i and above j)
    for (int j = 0; j <= 16; j++)
      for (int i = 0; i <= 16; i++) P[j][i] = i && j ? a[(j - 1) * 16 + i - 1] + P[j - 1][i] + P[j][i - 1] - P[j - 1][i - 1] : 0;
    // (a's sum left of u and above v, in 1/256 of its cells, times 2^16)
    auto S = [&](i64 u, i64 v) {
      int i = (int)(u >> 8), j = (int)(v >> 8);
      i64 fu = u & 255, fv = v & 255;
      if (i >= 16) i = 15, fu = 256;
      if (j >= 16) j = 15, fv = 256;
      return P[j][i] * 65536 + fu * (P[j][i + 1] - P[j][i]) * 256 + fv * (P[j + 1][i] - P[j][i]) * 256 + fu * fv * (P[j + 1][i + 1] - P[j + 1][i] - P[j][i + 1] + P[j][i]);
    };
    const i64 nx = (X - x) * 32 / X, ny = (Y - y) * 32 / Y;
    // (at the place (ox, oy) steps: over all the cells, or 16 of them
    // spread over the crop, 4 down and 4 across)
    auto diff = [&](i64 ox, i64 oy, bool all) {
      const i64 px = nx ? ox * (X - x) / nx : 0, py = ny ? oy * (Y - y) / ny : 0;
      // (the cells the crop covers whole: ci in [i0, i1), cj in [j0, j1))
      const i64 i0 = (px * 16 + X - 1) / X, i1 = (px + x) * 16 / X, j0 = (py * 16 + Y - 1) / Y, j1 = (py + y) * 16 / Y;
      if (i1 - i0 < 3 || j1 - j0 < 3) return (i64)1000;
      i64 va[256], vb[256], ma = 0, mb = 0;
      int n = 0;
      const i64 si = all || i1 - i0 <= 4 ? 1 : 0, sj = all || j1 - j0 <= 4 ? 1 : 0;
      for (int k = 0; k < (sj ? 16 : 4); k++) {
        const i64 cj = sj ? j0 + k : j0 + (2 * k + 1) * (j1 - j0) / 8;
        if (cj >= j1) break;
        const i64 y0 = cj * Y / 16, y1 = (cj + 1) * Y / 16;
        const i64 v0 = (y0 - py) * 4096 / y, v1 = (y1 - py) * 4096 / y;
        for (int m = 0; m < (si ? 16 : 4); m++) {
          const i64 ci = si ? i0 + m : i0 + (2 * m + 1) * (i1 - i0) / 8;
          if (ci >= i1) break;
          const i64 x0 = ci * X / 16, x1 = (ci + 1) * X / 16;
          const i64 u0 = (x0 - px) * 4096 / x, u1 = (x1 - px) * 4096 / x, ar = (u1 - u0) * (v1 - v0);
          if (ar <= 0) continue;
          va[n] = (S(u1, v1) - S(u0, v1) - S(u1, v0) + S(u0, v0)) / ar, vb[n] = b[cj * 16 + ci], ma += va[n], mb += vb[n], n++;
        }
      }
      if (n < 9) return (i64)1000;
      ma /= n, mb /= n;
      i64 d = 0, sp = 0;
      for (int k = 0; k < n; k++) d += q_abs64(va[k] - vb[k]), sp += q_abs64(va[k] - ma) + q_abs64(vb[k] - mb);
      return sp ? Min<i64>(d * 1000 / sp, 1000) : (d ? (i64)1000 : (i64)0);
    };
    // (the place nearest by 16 cells, each place's 4 columns and 4 rows of
    // cells made first, as diff() makes them; then the places around it by
    // all)
    struct Ax {
      int n, c[4];
      i64 u0[4], u1[4];
    };
    auto axis = [](i64 o, i64 no, i64 L, i64 l, Ax& A) {
      const i64 p = no ? o * (L - l) / no : 0, i0 = (p * 16 + L - 1) / L, i1 = (p + l) * 16 / L;
      A.n = 0;
      if (i1 - i0 < 3) return;
      const bool s1 = i1 - i0 <= 4;
      for (int m = 0; m < 4; m++) {
        const i64 ci = s1 ? i0 + m : i0 + (2 * m + 1) * (i1 - i0) / 8;
        if (ci >= i1) break;
        const i64 x0 = ci * L / 16, x1 = (ci + 1) * L / 16;
        A.c[A.n] = (int)ci, A.u0[A.n] = (x0 - p) * 4096 / l, A.u1[A.n] = (x1 - p) * 4096 / l, A.n++;
      }
    };
    Ax ax[33], ay[33];
    for (i64 o = 0; o <= nx; o++) axis(o, nx, X, x, ax[o]);
    for (i64 o = 0; o <= ny; o++) axis(o, ny, Y, y, ay[o]);
    i64 bc = 1000, bx = 0, by = 0;
    for (i64 oy = 0; oy <= ny; oy++)
      for (i64 ox = 0; ox <= nx; ox++) {
        const Ax &A = ax[ox], &B = ay[oy];
        if (A.n * B.n < 9) continue;
        i64 va[16], vb[16], ma = 0, mb = 0;
        int n = 0;
        for (int k = 0; k < B.n; k++)
          for (int m = 0; m < A.n; m++) {
            const i64 ar = (A.u1[m] - A.u0[m]) * (B.u1[k] - B.u0[k]);
            if (ar <= 0) continue;
            va[n] = (S(A.u1[m], B.u1[k]) - S(A.u0[m], B.u1[k]) - S(A.u1[m], B.u0[k]) + S(A.u0[m], B.u0[k])) / ar, vb[n] = b[B.c[k] * 16 + A.c[m]];
            ma += va[n], mb += vb[n], n++;
          }
        if (n < 9) continue;
        ma /= n, mb /= n;
        i64 dd = 0, sp = 0;
        for (int k = 0; k < n; k++) dd += q_abs64(va[k] - vb[k]), sp += q_abs64(va[k] - ma) + q_abs64(vb[k] - mb);
        const i64 d = sp ? Min<i64>(dd * 1000 / sp, 1000) : (dd ? (i64)1000 : (i64)0);
        if (d < bc) bc = d, bx = ox, by = oy;
      }
    if (bc >= 3 * kRefSize / 2) return 1000;  // (by 16 cells too far for a crop taken, kRefSize: none by all)
    i64 best = 1000;
    for (i64 oy = Max<i64>(by - 1, 0); oy <= Min(by + 1, ny); oy++)
      for (i64 ox = Max<i64>(bx - 1, 0); ox <= Min(bx + 1, nx); ox++) {
        const i64 d = diff(ox, oy, true);
        if (d < best) best = d, at[0] = nx ? ox * (X - x) / nx : 0, at[1] = ny ? oy * (Y - y) / ny : 0;
      }
    return best;
  }
  // compressing: how far thumbnails a (of an image x x y) and b (X x Y)
  // are from one picture, in 1/1000: their luma's differences over how far
  // they are from their means (the sums over 8 x 8 of their cells), over
  // the centred rectangle of each of the narrower one's shape, or of the
  // wider one's (a crop to a square, to 16:9), the less. Measured: a
  // photograph's sizes and crops 10 to 310 (to 260 of one shape), other
  // photographs 360 to 610
  static i64 scene_diff(const i32* a, i64 x, i64 y, const i32* b, i64 X, i64 Y, const u8* am = nullptr) {
    if (x <= 0 || y <= 0 || X <= 0 || Y <= 0) return 1000;
    const bool aw = x * Y > X * y;  // (a the wider)
    const i64 lo = Min(x * Y, X * y), hi = Max(x * Y, X * y);
    i64 best = 1000;
    for (int m = 0; m < 2 && (m == 0 || lo < hi); m++) {
      // (in 1/4096 of its sides: m 0 the wider one's narrowed, m 1 the
      // narrower one's cut lower, the other's whole)
      i64 ra[4] = {0, 4096, 0, 4096}, rb[4] = {0, 4096, 0, 4096};
      i64* r = (m == 0) == aw ? ra : rb;
      const i64 f = lo * 4096 / hi;
      r[2 * m] = (4096 - f) / 2, r[2 * m + 1] = r[2 * m] + f;
      i64 va[64], vb[64], ma = 0, mb = 0;
      int nk = 0;  // (the points in a's cells am has: version 127, a cut image's, or one with gaps)
      for (int k = 0; k < 64; k++) {
        const i64 u = (2 * (k & 7) + 1) * 256, v = (2 * (k >> 3) + 1) * 256;
        auto cell = [&](const i64* q) {
          const i64 cx = (q[0] + u * (q[1] - q[0]) / 4096) >> 8, cy = (q[2] + v * (q[3] - q[2]) / 4096) >> 8;
          return q_clamp<i64>(cy, 0, 15) * 16 + q_clamp<i64>(cx, 0, 15);
        };
        const i64 ca = cell(ra);
        if (am && !am[ca]) continue;
        va[nk] = a[ca], vb[nk] = b[cell(rb)], ma += va[nk], mb += vb[nk], nk++;
      }
      if (nk < 16) continue;
      ma /= nk, mb /= nk;
      i64 d = 0, sp = 0;
      for (int k = 0; k < nk; k++) d += q_abs64(va[k] - vb[k]), sp += q_abs64(va[k] - ma) + q_abs64(vb[k] - mb);
      best = Min(best, sp ? Min<i64>(d * 1000 / sp, 1000) : (d ? 1000 : 0));
    }
    return best;
  }
  // compressing: how far the image kept before is from this one's picture
  // (scene_diff()): of it where under 300 (where taking it for another's
  // costs most: kept_better()), of another where over 400 (where taking
  // another photograph's for it costs most: crop_of_kept(),
  // centre_of_next())
  i64 kept_diff() {
    const int ky = kp_f[2] << 8 | kp_f[3], kx = kp_f[4] << 8 | kp_f[5];
    if (!kp_fn) return 1000;
    const i32* t = cur_thumb();
    return scene_diff(t, ji.X, ji.Y, kp_t, kx, ky, cu_d ? cu_m : nullptr);
  }
  // compressing, version 59: whether the next image (its frame in nf_g,
  // next_form()'s) is as large as this one (at src[s]) or larger in both
  // directions, up to 4 times, larger in one, not of its shape (both DCT),
  // and the image kept before, if any, not of its shape: this one the
  // centre of a rectangle of its shape, JModel::ks_pick()
  bool centre_of_next(size_t s) {
    u8 f[32];
    if (nf_m <= 0 || !frame_at(s, f) || !dct_frame(f, nf_g)) return false;
    const u64 gy = nf_g[2] << 8 | nf_g[3], gx = nf_g[4] << 8 | nf_g[5], x = ji.X, y = ji.Y;
    if (!gx || !gy || gx < x || gy < y || gx > 4 * x || gy > 4 * y || same_shape(gx, gy, x, y)) return false;
    const u64 ky = kp_f[2] << 8 | kp_f[3], kx = kp_f[4] << 8 | kp_f[5];
    return !kp_fn || !kx || !ky || !same_shape(gx, gy, kx, ky) || kept_diff() > 400;
  }
  // compressing: the least reduction 2^k (from ks) that leaves this image
  // (of frame f) no smaller than the images of its shape after the next one
  // (DCT, of its precision; their SOI within 1 MB of src[e]), up to the
  // first larger (0 for it) or of its size (a camera's next photograph: not
  // kept whole for it), at most 16
  int ks_ahead(size_t e, const u8* f, int ks) {
    u8 g[17][32];
    int gl[17];
    const int k = frames_ahead(e, g, gl, 17);
    for (int i = 1; i < k && ks > 0; i++)
      if (gl[i] && dct_frame(f, g[i])) {
        const int y = g[i][2] << 8 | g[i][3], x = g[i][4] << 8 | g[i][5];
        if (x && y && same_shape(x, y, ji.X, ji.Y)) {
          if (x > ji.X || y > ji.Y) return 0;
          if (x == ji.X && y == ji.Y) break;
          ks = q_min(ks, smaller_by(x, y));
        }
      }
    return ks;
  }
  // whether an image of x x y pixels has the shape of one of X x Y (its
  // sides' ratio within 1/16: a preview, not a TIFF's last strip)
  static bool same_shape(u64 x, u64 y, u64 X, u64 Y) {
    const u64 a = x * Y, b = y * X;
    return (a > b ? a - b : b - a) * 16 <= (a > b ? a : b);
  }
  // compressing: how many times (2^k, k to 3) the image is larger than a
  // smaller one of size x x y, in both directions
  int smaller_by(int x, int y) const {
    int k = 0;
    while (k < 3 && ((u64)x << (k + 1)) <= (u64)ji.X && ((u64)y << (k + 1)) <= (u64)ji.Y) k++;
    return k;
  }
  // compressing: whether the image after src[e] (its SOI within 1 MB) has
  // the frame of the one at src[s], as Motion JPEG's frames do: 1 (the
  // model keeps this one's blocks for it, JModel::tmp_open()); or that
  // frame but for its marker (both DCT), its size (nx x ny: of its shape,
  // smaller or larger, not either way), the components' sampling (and
  // their number, where one is gray), as a camera's preview and its
  // photograph: 2 (this one's pixels kept, reduced if larger); this one's
  // frame transposed (version 55): 3; smaller, else of its components and
  // sampling (as such or transposed: a crop, version 55): 4; gray, of its
  // luma's size or smaller, as such or transposed (version 56): 5; else 0
  int next_form(size_t s, size_t e, int& nx, int& ny) {
    u8 f[32], g[32];
    nf_m = 0;
    int n = frame_at(s, f);
    if (!n) return 0;
    size_t j = e, lim = e + ((size_t)1 << 20);
    int m = -1;  // (the next image's frame's length, if found)
    while (j < lim) {
      fill(Min(j + ((size_t)1 << 16), lim) + 3);
      size_t L = Min(lim, src.size() >= 3 ? src.size() - 3 : (size_t)0);
      if (j >= L) break;
      const u8* p = (const u8*)memchr(src.data() + j, 0xFF, L - j);
      const size_t z = p ? (size_t)(p - src.data()) : L;
      size_t te;
      if ((m = nf_text(src.data(), src.size(), j, z, g, te)) >= 0) break;  // (an image's text before it)
      if (m == -2) {  // (a block of base64 without one: after it)
        j = te;
        continue;
      }
      j = z;
      if (!p) continue;
      if (src[j + 1] == 0xD8 && src[j + 2] == 0xFF) {
        m = frame_at(j, g);
        break;
      }
      j++;
    }
    if (m < 0 && tx_in && j >= src.size() - Min(src.size(), (size_t)3)) {  // (inside a text: after its end)
      const size_t a = tx_k + tx_T, b = Min(tx_bytes.size(), a + (lim - Min(lim, src.size())));
      for (size_t t = a; t < b && m < 0;) {
        const u8* p = (const u8*)memchr(tx_bytes.data() + t, 0xFF, b - t);
        const size_t z = p ? (size_t)(p - tx_bytes.data()) : b;
        size_t te;
        if ((m = nf_text(tx_bytes.data(), tx_bytes.size(), t, z, g, te)) >= 0) break;
        if (m == -2) {
          t = te, m = -1;
          continue;
        }
        t = z + 1;
        if (p && z + 2 < tx_bytes.size() && tx_bytes[z + 1] == 0xD8 && tx_bytes[z + 2] == 0xFF) m = pj_frame_at(tx_bytes.data(), tx_bytes.size(), z, g);
      }
    }
    nf_m = Max(m, 0);
    memcpy(nf_g, g, sizeof g);
    if (m <= 0) return 0;
    if (m == n && !memcmp(f, g, (size_t)n)) return 1;
    // (version 55: 1 too of this one's frame but for its marker, both DCT,
    // as jpegtran makes a baseline copy of a progressive image; 3 of it
    // transposed, as jpegtran's -rotate 90 and 270, -transpose and
    // -transverse make it: kept as it is, and turned to the next one's
    // frame, JModel::kt_apply())
    if (m == n && dct_frame(f, g) && !memcmp(f + 1, g + 1, (size_t)n - 1)) return 1;
    if (m == n && dct_frame(f, g) && frame_tr(f, g)) return 3;
    if (!dct_frame(f, g)) return 0;
    ny = g[2] << 8 | g[3], nx = g[4] << 8 | g[5];
    const int y = f[2] << 8 | f[3], x = f[4] << 8 | f[5];
    if (nx && ny && ((nx <= x && ny <= y) || (nx >= x && ny >= y)) && same_shape(nx, ny, x, y)) return 2;
    // (version 55: 4 of a smaller frame of this one's components and
    // sampling, as such or transposed, as jpegtran's -crop and -trim make it)
    if (m == n && frame_in(f, g)) return 4;
    return gray_in(f, g) ? 5 : 0;
  }
  // compressing, next_form(): the first text that starts in p[a, b) (an
  // image's in base64, hex, ASCII85 or a C array, or a block of base64, as
  // tx_find() finds them): the frame of the first image in its bytes (its
  // length; 0 if it has no frame, or none in its first MB), -1 if none
  // starts there, -2 if it holds none (it ends at p[te])
  int nf_text(const u8* p, size_t n, size_t a, size_t b, u8* g, size_t& te) {
    for (size_t t = a; t < b; t++) {
      const u8 x = p[t];
      if (!(pj_b64c(x) || x == '\\') || (t && (pj_b64c(p[t - 1]) || p[t - 1] == '\\'))) continue;
      const size_t k = pj_text_dec(p, n, t, (size_t)1 << 20, nf_buf);
      if (!k) continue;
      te = Max(k, t + 1);
      const size_t D = nf_buf.size();
      for (size_t i = 0; i + 2 < D; i++)
        if (nf_buf[i] == 0xFF && nf_buf[i + 1] == 0xD8 && nf_buf[i + 2] == 0xFF) return pj_frame_at(nf_buf.data(), D, i, g);
      return D >= ((size_t)1 << 20) ? 0 : -2;
    }
    return -1;
  }
  // compressing, a candidate rejected at src[s]: a tables-only stream's
  // tables become qs
  void qs_see(size_t s) { tables_only(s, qs, qs_ok); }
  // compressing, the image at src[s] uses a table no tables-only stream
  // before it gave: the first one after it, within kQtAhead bytes
  void qs_ahead(size_t s) {
    size_t j = (size_t)Max<u64>(src_off + s + 2, qs_to) - (size_t)src_off, e = s + kQtAhead;
    while (j < e) {
      fill(Min(j + ((size_t)1 << 20), e) + 3);
      size_t lim = Min(e, src.size() >= 3 ? src.size() - 3 : (size_t)0);
      if (j >= lim) break;  // (the input's end)
      const u8* p = (const u8*)memchr(src.data() + j, 0xFF, lim - j);
      if (!p) {
        j = lim;
        continue;
      }
      j = (size_t)(p - src.data());
      if (src[j + 1] == 0xD8 && src[j + 2] == 0xFF && tables_only(j, qs, qs_ok)) {
        qs_to = src_off + j + 1;
        return;
      }
      j++;
    }
    qs_to = src_off + j;
  }

  // compressing: whether an image's header blob (from its SOI) says it is
  // stored on its side: its first APP1 Exif segment's IFD0 has the
  // orientation (tag 0x112, one SHORT) 5 to 8 (transposed, turned a
  // quarter clockwise, transverse, a quarter anticlockwise). A camera holds
  // its sensor's rows level and writes how the picture was held: a portrait
  // photograph is stored on its side, and the model, tuned on upright
  // photographs, codes it transposed in fewer bits (PLAN.md section 16)
  static int exif_side(const u8* b, size_t n) {
    size_t i = 2;
    if (n < 4 || b[0] != 0xFF || b[1] != 0xD8) return 0;
    while (i + 4 <= n && b[i] == 0xFF) {
      const int m = b[i + 1];
      if (m == 0xFF) {  // (a fill byte)
        i++;
        continue;
      }
      if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
        i += 2;
        continue;
      }
      if (m == 0xDA || m == 0xD9 || (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)) return 0;
      const size_t len = (size_t)b[i + 2] << 8 | b[i + 3];
      if (len < 2 || i + 2 + len > n) return 0;
      if (m == 0xE1 && len >= 16 && !memcmp(b + i + 4, "Exif\0\0", 6)) {
        const u8* t = b + i + 10;
        const size_t tn = len - 8;
        const bool le = t[0] == 'I' && t[1] == 'I';
        if (!le && !(t[0] == 'M' && t[1] == 'M')) return 0;
        auto u16at = [&](size_t o) { return le ? (u32)t[o] | (u32)t[o + 1] << 8 : (u32)t[o] << 8 | t[o + 1]; };
        auto u32at = [&](size_t o) { return le ? u16at(o) | u16at(o + 2) << 16 : u16at(o) << 16 | u16at(o + 2); };
        if (u16at(2) != 42) return 0;
        const size_t ifd = u32at(4);
        if (ifd < 8 || ifd + 2 > tn) return 0;
        const size_t ne = u16at(ifd);
        for (size_t e = 0; e < ne && ifd + 2 + 12 * e + 12 <= tn; e++) {
          const size_t o = ifd + 2 + 12 * e;
          if (u16at(o) != 0x112) continue;
          if (u16at(o + 2) != 3 || u32at(o + 4) != 1) return 0;
          const u32 v = u16at(o + 8);
          return v >= 5 && v <= 8;
        }
        return 0;
      }
      i += 2 + len;
    }
    return 0;
  }
  // version 19: an image not lossless (nor cut: version 20 a cut one too):
  // ctl(kCtlTr) 1 if it is coded transposed (the compressor's choice,
  // exif_side()), its planes coded from (or decoded into) pl[]
  void code_dct(short** pl) {
    const int t = (int)this->ctl(kCtlTr, ENC ? exif_side(blob.data(), blob.size()) : 0);
    if (t < 0 || t > 1) err_raise("corrupt stream: an image's transposition flag %d", t);
    this->kept_orient(t != 0);
    if (t) code_tr(pl);
    else this->code_jpeg(ji, pl);
  }
  // an image coded transposed: its planes, their blocks, sampling factors,
  // sizes and tables transposed (a part kept before it too:
  // JModel::kept_orient(); it is kept so), neither continuing earlier parts
  // nor kept for later ones to continue (no edges: a TIFF's strips have no
  // EXIF orientation)
  void code_tr(short** pl) {
    JInfo jt = ji;
    auto sw = [](int& a, int& b) {
      const int x = a;
      a = b, b = x;
    };
    sw(jt.maxh, jt.maxv), sw(jt.X, jt.Y);
    jt.stitch = false, jt.tr = true;  // (a cut one's blocks past the cut, JPlane::cut_mcu(), its own)
    // the planes transposed in place (the decompressor's are zeros: coded
    // so, then transposed), the compressor's back after
    for (int c = 0; c < ji.nc; c++) {
      sw(jt.hs[c], jt.vs[c]), sw(jt.pw[c], jt.ph[c]), sw(jt.bw[c], jt.bh[c]);
      for (int r = 0; r < 8; r++)
        for (int k = 0; k < 8; k++) jt.q[c][k * 8 + r] = ji.q[c][r * 8 + k], jt.sh[c][k * 8 + r] = ji.sh[c][r * 8 + k];
      if (ENC) this->transpose_in(pl[c], ji.pw[c], ji.ph[c], 64);
    }
    this->code_jpeg(jt, pl);
    for (int c = 0; c < ji.nc; c++) this->transpose_in(pl[c], jt.pw[c], jt.ph[c], 64);
  }

  // version 22: the gaps of an image whose part a kPartGaps one came before
  // (gaps_next): how many, less 1, then each its scan (the difference from
  // the gap's before), its first MCU (in the scan of the gap before, the
  // difference from where that one resumed) and its MCUs (the MCU it
  // resumes at, less its first); the writer refuses those it cannot take
  void code_gaps() {
    const bool has = ENC ? !gaps.empty() : gaps_next;
    gaps_next = false;
    if (!ENC) gaps.clear();
    if (!has) {
      gap_dead();
      return;
    }
    size_t n = (size_t)this->ctl(kCtlGaps, (i64)gaps.size() - 1) + 1;
    if (n > ((size_t)1 << 20)) err_raise("corrupt stream: %zu gaps", n);
    if (!ENC) gaps.resize(n);
    u64 pk = 0, pm = 0;
    for (size_t i = 0; i < n; i++) {
      pjpg::pj_gap& g = gaps[i];
      u64 dk = (u64)this->ctl(kCtlGapScan, ENC ? (i64)(g.k - pk) : 0);
      if (dk) pm = 0;
      u64 ms = (u64)this->ctl(kCtlGapMcu, ENC ? (i64)(g.ms - pm) : 0) + pm;
      u64 mr = (u64)this->ctl(kCtlGapRun, ENC ? (i64)(g.mr - g.ms - 1) : 0) + 1 + ms;
      if (pk + dk >= ((u64)1 << 16) || mr >= ((u64)1 << 31)) err_raise("corrupt stream: a gap's scan or MCUs");
      if (!ENC) g.k = (uint)(pk + dk), g.ms = (uint)ms, g.mr = (uint)mr, g.got = 1, g.log = 0, g.end = 0, g.rs = 0, g.rb = 0, g.pre = 0,
                g.dcp[0] = g.dcp[1] = g.dcp[2] = g.dcp[3] = 0;
      if (ENC && g.rs && !(g.k < scm.size() && (scm[g.k] >> 28 & 1))) err_raise("internal: a resynchronising gap in a scan without");
      if (g.k < scm.size() && (scm[g.k] >> 28 & 1)) {  // (its scan's may) resynchronising: 1 and its last byte's first bits, else 0
        u64 pv = (u64)this->ctl(kCtlGapRs, ENC ? (i64)(g.rs ? g.pre : 0) : 0);
        if (pv > 255) err_raise("corrupt stream: a gap's last bits");
        if (!ENC && pv) {
          g.rs = 1, g.pre = (uint)pv;
          while ((pv >> (g.rb + 1)) != 0) g.rb++;
        }
        // (version 25) its scan's DC values: the DC predictions it resumes
        // with, each component of the scan's, 2v or -2v - 1 if negative
        if (g.rs && !(scm[g.k] >> 8 & 63) && !(scm[g.k] >> 24 & 15)) {
          const int nci = __builtin_popcount(scm[g.k] & 15);
          for (int ci = 0; ci < nci; ci++) {
            const i64 d = g.dcp[ci];
            u64 dv = (u64)this->ctl(kCtlGapDc, ENC ? (d >= 0 ? 2 * d : -2 * d - 1) : 0);
            if (dv > 131071) err_raise("corrupt stream: a gap's DC prediction");
            if (!ENC) g.dcp[ci] = dv & 1 ? -(int)(dv >> 1) - 1 : (int)(dv >> 1);
          }
        }
      }
      pk = g.k, pm = g.mr;
    }
    gap_dead();
  }
  // version 22: the blocks no scan reached for the gaps (ji.gdead): of a
  // component, those each of its scans left in a gap, or in none of its
  // MCUs (j_cut_mcu())
  void gap_dead() {
    for (int c = 0; c < 4; c++) ji.gdead[c] = nullptr;
    if (gaps.empty() || ji.lossless) return;
    for (int c = 0; c < ji.nc; c++) {
      const int pw = ji.pw[c], ph = ji.ph[c], hs = ji.hs[c], vs = ji.vs[c];
      if (!hs || !vs) continue;
      gdead[c].fill((size_t)pw * ph, 1);
      u8* d = gdead[c].data();
      size_t gi = 0;
      bool any = false;  // (a block dead)
      for (u32 k = 0; k < (u32)scm.size(); k++) {
        const size_t g0 = gi;
        while (gi < gaps.size() && gaps[gi].k == k) gi++;
        if (!(scm[k] >> c & 1)) continue;
        const bool inter = scm[k] & 16;
        const u64 mcus = inter ? (u64)(pw / hs) * (u64)(ph / vs) : (u64)ji.bw[c] * (u64)ji.bh[c];
        for (int by = 0; by < ph; by++)
          for (int bx = 0; bx < pw; bx++) {
            u8& x = d[(size_t)by * pw + bx];
            if (!x) continue;
            const u64 m = j_cut_mcu(inter, hs, vs, pw / hs, ji.bw[c], bx, by);
            if (m >= mcus) continue;
            bool in = false;
            for (size_t j = g0; j < gi && !in; j++) in = m >= gaps[j].ms && m < gaps[j].mr;
            if (!in) x = 0;
          }
      }
      for (size_t i = 0; i < gdead[c].size() && !any; i++) any = d[i];
      if (any) ji.gdead[c] = d;
    }
  }
  // compressing: the blocks gap_dead() found are zero in jp's planes, as
  // the decompressor makes them
  bool gap_dead_zero() const {
    for (int c = 0; c < ji.nc; c++) {
      if (!ji.gdead[c]) continue;
      const size_t n = (size_t)ji.pw[c] * ji.ph[c];
      for (size_t i = 0; i < n; i++)
        if (ji.gdead[c][i])
          for (int k = 0; k < 64; k++)
            if (jp->cpl[c][i * 64 + k]) return false;
    }
    return true;
  }

  void code_head() {
    this->ctl(kCtlBlobLen, (i64)blob.size());
    code_blob(blob.size());
    if (ji.lslow) this->ctl(kCtlLsCs, ji.lscs);
    if (ji.cut) this->ctl(kCtlTailLen, (i64)ji.cut_mcus);
    code_gaps();
    code_qt();
    short* pl[4] = {jp->cpl[0], jp->cpl[1], jp->cpl[2], jp->cpl[3]};
#ifdef PJ_PLANES
    // (test build, test/planes.py: the planes as test/kjplanes.cpp writes them,
    // each image's appended to $PJ_PLANES_OUT)
    if (FILE* f = fopen(getenv("PJ_PLANES_OUT") ? getenv("PJ_PLANES_OUT") : "pj.planes", "ab")) {
      auto put32 = [f](u32 v) {
        for (int k = 0; k < 4; k++) fputc((int)(v >> 8 * k & 255), f);
      };
      put32((u32)ji.nc);
      for (int c = 0; c < ji.nc; c++) {
        put32((u32)ji.pw[c]), put32((u32)ji.ph[c]);
        fwrite(pl[c], 2, (size_t)ji.pw[c] * ji.ph[c] * (ji.lossless ? 1 : 64), f);  // (little-endian hosts)
      }
      fclose(f);
    }
#endif
    if (ji.lossless) this->code_ll(ji, pl);
    else code_dct(pl);
  }
  void code_tail(size_t s, size_t len) {
    if (!walk_write<kHostCode>(src.data() + s, len)) err_raise("internal: a verified image did not code");
  }

  // an image's state and a nested image's, exchanged (NestLv): nest_in()
  // entering the nested one, nest_out() leaving it
  void nest_xch(NestLv& o) {
    if (ENC) {
      pjpg* t = jp;
      jp = o.jp, o.jp = t;
    }
    JInfo t = ji;
    ji = o.ji, o.ji = t;
    blob.swap(o.blob), optt.swap(o.optt), optf.swap(o.optf), dha.swap(o.dha), gaps.swap(o.gaps), scm.swap(o.scm), holes.swap(o.holes), npieces.swap(o.npieces);
    for (int c = 0; c < 4; c++) planes[c].swap(o.planes[c]);
    const bool b = cut_part;
    cut_part = o.cut_part, o.cut_part = b;
  }
  void nest_in() {
    if (nest_d >= kNestDepth) err_raise("internal: images nested too deep");
    if (ENC && !nlv[nest_d].jp) nlv[nest_d].jp = parser_new();
    nest_xch(nlv[nest_d++]);
  }
  void nest_out() { nest_xch(nlv[--nest_d]); }

  // (version 62) compressing: src the images gathered (nest_g) for a
  // while (in true), as tx_try() puts a text's bytes in its place
  struct NestSrc {
    u64 so, qt;
    bool ie;
    int qs[4][64];
    bool qo[4];
  } nsv;
  void nest_src(bool in) {
    src.swap(nest_g);
    if (in) {
      nsv.so = src_off, nsv.qt = qs_to, nsv.ie = in_eof;
      memcpy(nsv.qs, qs, sizeof qs), memcpy(nsv.qo, qs_ok, sizeof qs_ok);
      src_off = 0, in_eof = true, qs_to = 0;
    } else {
      src_off = nsv.so, qs_to = nsv.qt, in_eof = nsv.ie;
      memcpy(qs, nsv.qs, sizeof qs), memcpy(qs_ok, nsv.qo, sizeof qs_ok);
    }
  }
  // (version 62) compressing: whether the image at blob[h.at] (FF D8) in
  // the APPn payload from p0 (its marker mark) goes on in the segments
  // after: a JUMBF box's (ISO 19566-5, as JPEG XT and C2PA put one in APP11
  // segments: each payload "JP", the box's instance, its packet's number,
  // then the box's LBox, TBox, and XLBox where LBox is 1), the image inside
  // the box past the first payload's header, each next payload's header
  // the first's with the next number; or a FlashPix stream's (as Kodak's
  // cameras put a screen nail in APP2 segments: each payload "FPXR", 0, 0
  // (its version), 2 (stream data), the stream's index (2 bytes) and the
  // offset in the stream of its data (4), the image inside the stream past
  // the first payload's header, each next payload's header the first's
  // with the offset past the data before). Its pieces (to npieces from
  // h.r0) and the image whole (to nest_g, h.from) where the gathered bytes
  // are an image pjpg codes whole, past its first piece
  bool nest_gather(Hole& h, size_t p0, size_t mark) {
    const size_t b = h.at, e = b + h.lim, gs = nest_g.size(), r0 = npieces.size();
    const bool fpx = e - p0 >= 14 && !memcmp(&blob[p0], "FPXR\0\0\2", 7);
    if (!fpx && (e - p0 < 16 || blob[p0] != 'J' || blob[p0 + 1] != 'P')) return false;
    const u32 kh = fpx ? 13 : be32_at(p0 + 8) == 1 ? 24 : 16;
    if (b < p0 + kh || e - p0 < kh) return false;
    // (the next payload's number, or its data's offset in the stream)
    u32 z = fpx ? be32_at(p0 + 9) + (u32)(e - p0 - kh) : be32_at(p0 + 4) + 1;
    nest_g.append(&blob[b], e - b);
    for (size_t j = e; npieces.size() - r0 < kNestPieces;) {  // (the segments after, one after another)
      if (j + 4 > blob.size() || blob[j] != 0xFF || blob[j + 1] != mark) break;
      const size_t L = (size_t)blob[j + 2] << 8 | blob[j + 3], q = j + 4;
      if (L < 2 + kh + 1 || j + 2 + L > blob.size()) break;
      if (fpx) {
        if (memcmp(&blob[q], &blob[p0], 9) || be32_at(q + 9) != z) break;
        z += (u32)(L - 2 - kh);
      } else {
        if (memcmp(&blob[q], &blob[p0], 4) || be32_at(q + 4) != z || memcmp(&blob[q + 8], &blob[p0 + 8], kh - 8)) break;
        z++;
      }
      npieces.push_back(NPiece{q + kh, L - 2 - kh});
      nest_g.append(&blob[q + kh], L - 2 - kh);
      j = q + L - 2;
    }
    size_t l = 0;
    if (npieces.size() > r0) {
      nest_src(true);
      nest_in();
      plim = nest_g.size() - gs;
      size_t skip;
      l = verify_jpeg(gs, skip);
      plim = 0;
      nest_out();
      if (l > e - b && !nlv[nest_d].cut_part) h.gfn = frame_at(gs, h.gf);
      nest_src(false);
    }
    if (l <= e - b || nlv[nest_d].cut_part) {
      npieces.resize(r0), nest_g.resize(gs);
      return false;
    }
    // (the pieces it takes, the last to its end)
    size_t left = l - (e - b);
    u32 nr = 0;
    while (left) {
      NPiece& pc = npieces[r0 + nr++];
      if (pc.len >= left) pc.len = left;
      left -= pc.len;
    }
    npieces.resize(r0 + nr), nest_g.resize(gs + l);
    h.len = e - b, h.tot = l, h.from = gs, h.lim = l, h.cut = false, h.r0 = (u32)r0, h.nr = nr, h.kh = kh;
    return true;
  }
  INLINE u32 be32_at(size_t o) const { return (u32)blob[o] << 24 | (u32)blob[o + 1] << 16 | (u32)blob[o + 2] << 8 | blob[o + 3]; }
  // (version 63) compressing: whether the base64 text at blob[h.at] ('/', in
  // an APP1 payload from p0 to pe) is a JPEG image that pjpg codes whole: the
  // text to its end, in its segment and on in the segments after where that
  // is an Extended XMP one's (each "http://ns.adobe.com/xmp/extension/", the
  // same GUID and length, the next offset: 75 bytes before its piece),
  // through its line ends (kTxEol) to its '=' padding, as tx_encode() makes
  // it of one form. Its pieces (to npieces from h.r0), its image (to nest_g,
  // h.from) and frame
  bool nest_b64(Hole& h, size_t p0, size_t pe) {
    const size_t b = h.at, gs = nest_g.size(), r0 = npieces.size();
    if (pe <= b) return false;
    nest_t.clear();
    nest_t.append(&blob[b], pe - b);
    u32 kh = 0;
    if (pe - p0 >= 75 && !memcmp(&blob[p0], "http://ns.adobe.com/xmp/extension/", 35)) {
      kh = 75;
      u32 off = be32_at(p0 + 71), len = (u32)(pe - p0 - 75);
      for (size_t j = pe; npieces.size() - r0 < kNestPieces;) {
        if (j + 4 > blob.size() || blob[j] != 0xFF || blob[j + 1] != 0xE1) break;
        const size_t L = (size_t)blob[j + 2] << 8 | blob[j + 3], q = j + 4;
        if (L < 2 + 75 + 1 || j + 2 + L > blob.size()) break;
        if (memcmp(&blob[q], &blob[p0], 71) || be32_at(q + 71) != off + len) break;
        off += len, len = (u32)(L - 2 - 75);
        npieces.push_back(NPiece{q + 75, len});
        nest_t.append(&blob[q + 75], len);
        j = q + L - 2;
      }
    }
    // the text: base64's characters, line ends between them, '=' at most twice
    const size_t T = nest_t.size();
    size_t t = 0, nd = 0, np = 0, last = 0, L = 0;
    int eol = -1;
    nest_t2.clear();  // (its characters but the line ends)
    while (t < T) {
      const u8 ch = nest_t[t];
      if (!np && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/')) {
        nest_t2.push_back(ch), nd++, last = ++t;
        continue;
      }
      if (ch == '=' && np < 2) {
        np++, last = ++t;
        continue;
      }
      int e = -1;
      size_t el = 0;
      for (int q = 0; q < 7; q++) {
        const size_t l = strlen(kTxEol[q]);
        if (l > el && t + l <= T && !memcmp(&nest_t[t], kTxEol[q], l)) e = q, el = l;
      }
      if (e < 0 || (eol >= 0 && e != eol)) break;
      if (eol < 0) eol = e, L = nd + np;
      t += el;
    }
    if (nd < 8 || (np && (nd + np) % 4) || nd % 4 == 1 || (eol >= 0 && L < 4)) return npieces.resize(r0), false;
    // its bytes
    const size_t N = nd / 4 * 3 + (nd % 4 ? nd % 4 - 1 : 0);
    nest_g.resize(gs + N);
    u32 acc = 0;
    size_t o = gs, m = 0;
    for (size_t u = 0; u < nd; u++) {
      const u8 ch = nest_t2[u];
      const int v = ch >= 'A' && ch <= 'Z' ? ch - 'A' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 : ch >= '0' && ch <= '9' ? ch - '0' + 52 : ch == '+' ? 62 : 63;
      acc = acc << 6 | (u32)v, m++;
      if (m == 4) nest_g[o++] = (u8)(acc >> 16), nest_g[o++] = (u8)(acc >> 8), nest_g[o++] = (u8)acc, acc = 0, m = 0;
    }
    if (m == 2) nest_g[o++] = (u8)(acc >> 4);
    if (m == 3) nest_g[o++] = (u8)(acc >> 10), nest_g[o++] = (u8)(acc >> 2);
    const u64 form = tx_mkform(eol >= 0 ? L : 0, 0, false, 0, eol >= 0 ? (u64)eol : 0, np > 0);
    nest_t2.clear();
    tx_encode(&nest_g[gs], N, form, nest_t2);
    size_t l = 0;
    if (o == gs + N && nest_t2.same(&nest_t[0], last) && N >= 3 && nest_g[gs] == 0xFF && nest_g[gs + 1] == 0xD8 && nest_g[gs + 2] == 0xFF) {
      nest_src(true);
      nest_in();
      plim = N;
      size_t skip;
      l = verify_jpeg(gs, skip);
      plim = 0;
      nest_out();
      if (l == N && !nlv[nest_d].cut_part) h.gfn = frame_at(gs, h.gf);
      nest_src(false);
    }
    if (l != N || nlv[nest_d].cut_part) {
      npieces.resize(r0), nest_g.resize(gs);
      return false;
    }
    // (the pieces it takes, the last to its end)
    u32 nr = 0;
    if (last > pe - b) {
      size_t left = last - (pe - b);
      while (left) {
        NPiece& pc = npieces[r0 + nr++];
        if (pc.len >= left) pc.len = left;
        left -= pc.len;
      }
    }
    npieces.resize(r0 + nr);
    h.len = nr ? pe - b : last, h.tot = last, h.from = gs, h.lim = N, h.cut = false, h.r0 = (u32)r0, h.nr = nr, h.kh = nr ? kh : 0, h.b64 = true, h.form = form;
    return true;
  }
  // Compressing, the image at src[s] verified: its holes. Each image inside
  // its APPn segments where code_blob() will ask (FF D8 FF in a payload)
  // that pjpg codes and that ends inside its segment (its parse's input
  // ends with the segment: one that end cuts short, version 47, a cut
  // image to there), as long as the blob with zeros in the holes walks to
  // the same frame (the decompressor's walk_info() comes before the nested
  // images). The parse of the depth below (nlv[nest_d].jp) parses them.
  // (Version 90: a nested image's too, kNestDepth deep, but neither one
  // gathered nor one in base64 text.)
  void nest_find(size_t s) {
    holes.clear(), npieces.clear(), nest_he = 0;
    if (!nest_d) nest_g.clear();
    size_t cand[kMaxNest][5];  // in the blob; to the payload's end; the payload's start; its marker; base64 (version 63)
    size_t nc = 0;
    bt_init();
    for (size_t i = 0; i < blob.size() && nc < kMaxNest;) {
      u32 c = blob[i++];
      bt_next(c);
      if (c == 0xD8 && nest_spot(i) && i < blob.size() && blob[i] == 0xFF)
        cand[nc][0] = i - 2, cand[nc][1] = (size_t)bt_left + 2, cand[nc][2] = i - (size_t)bt_pos, cand[nc][3] = bt_mark, cand[nc][4] = 0, nc++;
      else if (c == '/' && !nest_d && b64_spot(i) && i + 3 <= blob.size() && !memcmp(&blob[i], "9j/", 3))  // (FF D8 FF's text)
        cand[nc][0] = i - 1, cand[nc][1] = i + (size_t)bt_left, cand[nc][2] = i - (size_t)bt_pos, cand[nc][3] = bt_mark, cand[nc][4] = 1, nc++;
    }
    if (!nc) return;
    size_t end = 0;
    for (size_t k = 0; k < nc; k++) {
      size_t b = cand[k][0], bo = 0, p = 0;  // in the image: past the spans before it
      if (b < end) continue;
      if (cand[k][4]) {  // (version 63: base64 text, not right after a hole: b64_spot())
        if (b < end + 2) continue;
        Hole h{};
        h.at = b, h.r0 = (u32)npieces.size();
        if (nest_b64(h, cand[k][2], cand[k][1])) holes.push_back(h), end = h.nr ? npieces[h.r0 + h.nr - 1].at + npieces[h.r0 + h.nr - 1].len : b + h.len;
        continue;
      }
      for (uint i = 0; i < jp->n_spans; i++) {
        size_t n = (size_t)jp->spans[i].pos - p;
        if (b < bo + n) break;
        bo += n, p = (size_t)jp->spans[i].end;
      }
      size_t from = p + (b - bo);
      nest_in();
      plim = cand[k][1];
      size_t skip, l = verify_jpeg(s + from, skip);
      plim = 0;
      nest_out();
      const bool cut2 = nlv[nest_d].cut_part;
      Hole h{};
      h.at = b, h.from = from, h.lim = cand[k][1], h.r0 = (u32)npieces.size();
      // (version 62: an image its segment's end cuts short, or that has
      // not all its headers there, going on in the segments after, a JUMBF
      // box's or a FlashPix stream's: its pieces gathered, verified whole)
      if (!nest_d && (!l || cut2) && nest_gather(h, cand[k][2], cand[k][3])) {
        holes.push_back(h), end = npieces[h.r0 + h.nr - 1].at + npieces[h.r0 + h.nr - 1].len;
        continue;
      }
      if (l && l <= cand[k][1] && (!cut2 || l == cand[k][1])) h.len = h.tot = l, h.cut = cut2, holes.push_back(h), end = b + l;
    }
    if (holes.empty()) return;
    // the decompressor's walk_info(), on the blob with its holes zeros (in
    // the depth below's buffers, free till a nested image is coded)
    Buf<u8>& b2 = nlv[nest_d].blob;
    JInfo& j2 = nlv[nest_d].ji;
    b2.copy(blob);
    for (const Hole& h : holes) {
      memset(b2.data() + h.at + (h.b64 ? 1 : 2), 0, h.len - (h.b64 ? 1 : 2));
      for (u32 r = 0; r < h.nr; r++) memset(b2.data() + npieces[h.r0 + r].at, 0, npieces[h.r0 + r].len);
    }
    blob.swap(b2);
    j2 = ji;
    bool same = walk_info() && !memcmp(&ji, &j2, sizeof ji);
    ji = j2;
    blob.swap(b2);
    if (!same) holes.clear();
  }

  // compressing: the size class's input size (Model::size_class(): the
  // byte model's tables, the match model's), about how many bytes the byte
  // model will code (raw parts, header blobs) where fewer than 2^18 (the
  // tables the largest from there on): the input's less its images' scans'
  // data (pj_image_end()'s), the input read as far as 32 MB for it; else
  // n, the input's size (a JPEG photograph of 1 to 10 MB: 7 MB of counters'
  // slots instead of 56; the decompressor takes the class the archive gives)
  u64 bm_guess(u64 n) {
    for (size_t want = (size_t)1 << 20;; want *= 2) {
      fill(want);
      const u8* p = src.data();
      const size_t m = src.size();
      size_t data = 0;
      for (size_t c = 0; c + 2 < m;) {
        const u8* q = (const u8*)memchr(p + c, 0xFF, m - c - 2);
        if (!q) break;
        c = (size_t)(q - p);
        if (p[c + 1] == 0xD8 && p[c + 2] == 0xFF)
          c = Max(pj_image_end(p, m, c, &data), c + 1);
        else
          c++;
      }
      if (m - data >= ((size_t)1 << 18)) return n;
      if (in_eof) return m - data;
      if (want >= ((size_t)1 << 25)) return n;
    }
  }

  // compressing: the input in, the archive out (version 111: or with
  // args.scan its images found alone, ref_scan())
  int run(IntTag<0>) {
    if (args.scan) {
      jq = parser_new();  // (walk_info()'s)
      ref_scan();
      return 0;
    }
    this->bands_ = pj_bands;
    u8 head[6] = {kMagic[0], kMagic[1], kMagic[2], kMagic[3], kVersion, (u8)(LV::id | (args.raw ? kLevelRaw : 0) | (this->bands_ ? kLevelBands : 0))};
    this->write(head, sizeof head);
    this->start(true);
    this->tc_verbose = args.verbose;
    this->rc_Init();
    // (version 32) XMP in the input's first megabyte (its namespaces'
    // declarations), or as far as bm_guess() read it (up to 32 MB of
    // mostly images): the match model starts with metadata's text too;
    // (version 34) an ICC profile there not one of the known ones: with
    // those too. (The guess first, then the two: one call's arguments, in
    // the order the compiler chose, made GCC's builds look in the first
    // megabyte alone, clang's further, and their archives differ.)
    fill((size_t)1 << 20);
    const u64 guess = bm_guess(args.size);
    const int meta = holds(src.data(), src.size(), "xmlns:", 6);
    const int iccp = icc_unknown(src.data(), src.size());
    int hp = pj_has_jpeg(src.data(), src.size());
    this->size_class(guess, meta, iccp, hp);
    if (hp) hdr_prime();
    jp = parser_new(), jq = parser_new();
    ib.resize((size_t)1 << 16);
    size_t i = 0, raw = 0;  // the next byte to look at; where the raw bytes not yet coded start
    for (;;) {
      if (this->pg_) this->pg_->at(src_off + raw, this->n_out, src_off + raw);
      while (i - raw >= 65536) {  // a full chunk of raw bytes
        raw_part(src.data() + raw, 65536);
        raw += 65536;
      }
      fill(i + 3);
      size_t lim = src.size() >= 2 ? src.size() - 2 : 0;  // a candidate needs three bytes
      size_t stop = Max(i, Min(lim, raw + 65536));
      size_t j = i;
      if (ff_from <= src_off + i && src_off + i <= ff_at) j = Min((size_t)(ff_at - src_off), stop);  // (looked at before)
      while (j < stop) {
        const u8* q = (const u8*)memchr(src.data() + j, 0xFF, stop - j);
        if (!q) {
          j = stop;
          break;
        }
        j = (size_t)(q - src.data());
        if (src[j + 1] == 0xD8 && src[j + 2] == 0xFF) break;
        j++;
      }
      ff_from = src_off + i, ff_at = src_off + j;
      const size_t k = tx_find(i, j);  // (text of one before it)
      i = j;
      if (k < j) {  // a candidate: text of FF D8 FF (the raw bytes before it coded if taken)
        size_t skip;
        const bool gen = tx_gen;
        size_t n = tx_try(raw, k, skip);
        if (n) {
          i = k + n;
          raw = i;
          this->tell(kYieldTick);
        } else if (gen)
          i = k + 1, tx_gen_to = src_off + k + skip;  // (the texts of images inside it looked for still)
        else
          i = k + skip;
      } else if (i < stop) {  // a candidate: FF D8 FF
        while (raw < i) {
          size_t n = Min(i - raw, (size_t)65536);
          raw_part(src.data() + raw, n);
          raw += n;
        }
        size_t skip;
        pg_top = this->pg_ != nullptr;
        size_t n = try_jpeg(i, skip);
        pg_top = false;
        if (n) {
          i += n;
          raw = i;
          this->tell(kYieldTick);
        } else {
          st_rejected++;
          qs_see(i);
          // (an image inside the bytes it parsed, a cut photograph's
          // thumbnail in its Exif: looked for there, once, the bytes parsed
          // by candidates inside them not again)
          if (src_off + i >= rj_to && skip > 3) {
            rj_to = src_off + i + skip;
            for (size_t j = i + 2; j + 3 <= i + skip; j++) {
              const u8* q = (const u8*)memchr(src.data() + j, 0xFF, i + skip - 2 - j);
              if (!q) break;
              j = (size_t)(q - src.data());
              if (src[j + 1] == 0xD8 && src[j + 2] == 0xFF) {
                skip = j - i;
                break;
              }
            }
          }
          i += skip;
        }
      } else if (in_eof && i + 2 >= src.size()) {  // the end (src as tx_find() filled it: lim may be short of
                                                    // an image there, its FF D8 FF across where src ended)
        while (raw < src.size()) {
          size_t n = Min(src.size() - raw, (size_t)65536);
          raw_part(src.data() + raw, n);
          raw += n;
        }
        break;
      }
      // drop what is coded
      if (raw > ((size_t)1 << 20)) {
        src.erase_front(raw);
        src_off += raw;
        i -= raw;
        raw = 0;
      }
    }
    this->ctl(kCtlPart, kPartEnd);
    for (int k = 0; k < 4; k++) this->plain_byte(crc >> 8 * k & 255);
    this->rc_Quit();
    vc_out();
    this->tell(kYieldStats);
    return 0;
  }

  // (version 117) the run's states (JModel::vc_out(): the run's, its
  // chroma state, the second band's, that one's chroma state, (version 125)
  // the run's Cr state, (version 137) the third and fourth bands'; those
  // not made null)
  void vc_states(JModel<f_DEC, LV>** s) {
    s[0] = this, s[1] = this->cw_, s[2] = this->bw_, s[3] = this->bw_ ? this->bw_->cw_ : nullptr, s[4] = this->cr_, s[5] = this->bx_[0], s[6] = this->bx_[1];
  }
  // compressing, at the run's end: the trials' choices (kLevelVc's), into
  // args.vco, which the run's caller puts after the archive's first six
  // bytes and flags in its level byte (pjpg.cpp's run()); empty where no
  // state made any
  void vc_out() {
    JModel<f_DEC, LV>* s[7];
    vc_states(s);
    int ns = 0;
    for (int i = 0; i < 7; i++)
      if (s[i] && s[i]->vcn_) ns = i + 1;
    Buf<u8>* const o = args.vco;
    if (!o) return;
    o->clear();
    if (!ns) return;
    o->push_back((u8)ns);
    for (int i = 0; i < ns; i++) {
      u32 m = s[i] ? s[i]->vcn_ : 0;
      if (m) s[i]->vc_need();
      for (; m >= 128; m >>= 7) o->push_back((u8)(m | 128));
      o->push_back((u8)m);
      if (s[i]) o->append(s[i]->vcp_, s[i]->vcn_);
    }
  }
  // decompressing: the trials' choices after the archive's first six bytes
  // (vc_out()'s), each state's list (JModel::vcq_, vcl_)
  void vc_in() {
    auto get = [&]() -> u32 {
      u8 b;
      if (this->read(&b, 1) != 1) err_raise("the compressed stream is cut short");
      return b;
    };
    const u32 ns = get();
    if (ns < 1 || ns > (this->lb_v137_ ? 7u : this->cr_v125_ ? 5u : 4u)) err_raise("corrupt stream: the trials' choices of %u states", ns);
    u32 m[7] = {0, 0, 0, 0, 0, 0, 0};
    for (u32 i = 0; i < ns; i++) {
      for (int sh = 0;; sh += 7) {
        const u32 b = get();
        if (sh > 21) err_raise("corrupt stream: the trials' choices of a state too many");
        m[i] |= (b & 127) << sh;
        if (b < 128) break;
      }
      for (u32 k = 0; k < m[i]; k++) vcb_.push_back((u8)get());  // (as they come)
    }
    const u8* p = vcb_.p;
    this->vcq_ = p, this->vcn_ = m[0], p += m[0];
    for (int i = 0; i < 6; i++) this->vcl_[i].p = p, this->vcl_[i].n = m[i + 1], p += m[i + 1];
  }
  // decompressing, at the run's end: each state's choices all read
  void vc_done() {
    JModel<f_DEC, LV>* s[7];
    vc_states(s);
    const u32 m[7] = {this->vcn_, this->vcl_[0].n, this->vcl_[1].n, this->vcl_[2].n, this->vcl_[3].n, this->vcl_[4].n, this->vcl_[5].n};
    for (int i = 0; i < 7; i++)
      if (m[i] && (!s[i] || s[i]->vci_ != m[i])) err_raise("corrupt stream: trials' choices left over");
  }

  // decompressing a stored archive (kStoredExtra): all of the rest but its
  // last four bytes, the CRC, which are held back until the input ends
  int run_stored() {
    u8 b[4 + 1024];
    size_t h = 0;  // the bytes held at b's start
    for (;;) {
      size_t n = this->read(b + h, 1024);
      if (!n) break;
      n += h;
      h = Min(n, (size_t)4);
      outn(b, n - h);
      memmove(b, b + n - h, h);
    }
    if (h < 4) err_raise("the compressed stream is cut short");
    u32 want = (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
    if (want != crc) err_raise("corrupt stream: CRC mismatch");
    if (args.raw && args.raw_n) err_raise("corrupt stream: a stored archive with a share of RAW (%zu bytes)", args.raw_n);
    this->tell(kYieldStats);
    return 0;
  }

  // decompressing a JPEG part's contents: its blob and coefficients (then
  // walk_write() writes it)
  void decode_head() {
    size_t len = (size_t)this->ctl(kCtlBlobLen, 0);
    if (len > ((size_t)1 << 30)) err_raise("corrupt stream: a header blob of %zu bytes", len);
    code_blob(len);
    ji.lscs = false;
    if (!walk_info()) err_raise("corrupt stream: a header blob that is not a JPEG image pjpg writes");
    if (ji.lslow) {  // (version 76: T.87's way, or CharLS's)
      const i64 v = this->ctl(kCtlLsCs, 0);
      if (v < 0 || v > 1) err_raise("corrupt stream: a JPEG-LS image's MAXVAL flag %lld", (long long)v);
      ji.lscs = v != 0;
      if (ji.lscs && !walk_info()) err_raise("corrupt stream: a header blob that is not a JPEG image pjpg writes");
    }
    if (keep_part && (ji.cut || (ji.lossless && keep_part != 1)))
      err_raise("corrupt stream: a cut image kept, or a lossless one so");
    if (ref_nb) {  // (version 110: the earlier image kept for it, its parse's work bounded by the image's)
      u64 nb = 0;
      for (int c = 0; c < ji.nc; c++) nb += (u64)ji.pw[c] * (u64)ji.ph[c];
      if (ref_nb > kRefBlocks * nb) err_raise("corrupt stream: an earlier image of %llu blocks kept for one of %llu", (unsigned long long)ref_nb, (unsigned long long)nb);
      ref_nb = 0;
    }
    ji.keep = keep_part;
    ji.cut_mcus = ji.cut ? (u64)this->ctl(kCtlTailLen, 0) : 0;
    if (ji.cut_mcus >= ((u64)1 << 31)) err_raise("corrupt stream: a cut scan of %llu MCUs", (unsigned long long)ji.cut_mcus);
    code_gaps();
    code_qt();
    short* pl[4] = {nullptr, nullptr, nullptr, nullptr};
    for (int c = 0; c < ji.nc; c++) {
      // A large plane is taken afresh, zero: of an image cut short, or of a
      // large frame with little data, only the pages written are made, as
      // the compressor's, pjpg::cap_alloc() (a 60 KB image of 16000x16000
      // pixels took 1.5 GB decompressing). A smaller one is reused, cleared
      // (a video's frames: faulting each frame's pages in afresh costs more
      // than clearing them); one much larger than this part takes is let
      // go (a camera's preview after its photograph).
      const size_t m = (size_t)ji.pw[c] * ji.ph[c] * (ji.lossless ? 1 : 64);
      if (m >= kPlaneFresh) planes[c].zeros(m);
      else {
        if (planes[c].cap > 2 * m + 65536) planes[c].Quit();
        planes[c].clear();
        planes[c].fill(m, 0);
      }
      pl[c] = planes[c].data();
    }
    if (ji.lossless) this->code_ll(ji, pl);
    else code_dct(pl);
  }

  // decompressing: the nested images of the image whose header was decoded
  // last, into its blob (version 90: and theirs, kNestDepth deep)
  void dec_nested() {
    for (size_t k = 0; k < holes.size(); k++) {
      if (k && !nest_d) this->kp_back();
      const Hole h = holes[k];
      Buf<u8>& nb = nbuf[nest_d];
      nest_in();
      cut_part = h.cut;
      nb.clear();
      Buf<u8>* const sk = sink;
      const size_t sl = sink_lim;
      sink = &nb, sink_lim = h.b64 ? h.tot / 4 * 3 + 2 : h.tot;
      holes.clear(), npieces.clear();
      nest_ok = nest_d < kNestDepth;
      decode_head();
      nest_ok = false;
      dec_nested();
      walk_write<kHostRestore>(nullptr, 0);
      sink = sk, sink_lim = sl;
      nest_out();
      const u8* hb = nb.data();
      if (h.b64) {  // (version 63: its text)
        nest_t.clear();
        if (nb.size() >= 2) tx_encode(nb.data(), nb.size(), h.form, nest_t);
        if (nest_t.size() != h.tot || nest_t[0] != '/') err_raise("corrupt stream: a nested image's text that does not fit");
        hb = nest_t.data();
      } else if (nb.size() != h.tot)
        err_raise("corrupt stream: a nested image that does not fit");
      if (nb.size() < 2 || nb[0] != 0xFF || nb[1] != 0xD8) err_raise("corrupt stream: a nested image that does not fit");
      memcpy(blob.data() + h.at, hb, h.len);
      for (size_t r = 0, o = h.len; r < h.nr; r++) {  // (version 62: its pieces after the first)
        const NPiece& pc = npieces[h.r0 + r];
        memcpy(blob.data() + pc.at, hb + o, pc.len), o += pc.len;
      }
      st_nested++;
    }
  }

  // decompressing: a part of kind (raw bytes or an image) into the output
  // (into sink inside a text); false if not a kind of those
  bool dec_part(int kind) {
    if (this->pg_) this->pg_->at(this->n_in, this->n_in, this->n_out);
    if (kind == kPartFlat && arc_ver >= 126) {
      rb.resize(65536);
      this->flat_bytes(nullptr, rb.data(), 65536);
      outn(rb.data(), 65536);
      st_raw_bytes += 65536, st_flat += 65536;
    } else if (kind == kPartRaw) {
      size_t len = (size_t)this->ctl(kCtlRawLen, 0) + 1;
      if (len > 65536) err_raise("corrupt stream: a raw part of %zu bytes", len);
      rb.resize(len);
      for (size_t i = 0; i < len; i++) rb[i] = (u8)rbyte(true, kSectRaw, 0, 0);
      outn(rb.data(), len);
      st_raw_bytes += len;
    } else if (kind == kPartJpeg || kind == kPartJpegCut || kind == kPartJpegKept || kind == kPartJpegKeptS) {
      cut_part = kind == kPartJpegCut;
      keep_part = kind == kPartJpegKept ? 1 : kind == kPartJpegKeptS ? 2 : 0;
      holes.clear(), npieces.clear();
      nest_ok = true;
      decode_head();
      nest_ok = false;
      keep_part = 0;
      if (!holes.empty() && arc_ver >= 102) this->kp_hold();
      dec_nested();
      this->kp_unhold();
      walk_write<kHostRestore>(nullptr, 0);
      st_jpeg++, st_cut += cut_part;
      cut_part = false;
      this->tell(kYieldTick);
    } else if (kind == kPartRef && (!sink || (sink == &tx_bytes && arc_ver >= 114)) && !gaps_next && arc_ver >= 110) {  // (version 110: ref_find())
      // (version 111: of a segment, in the whole output, the segments before
      // it the earlier image's too; version 114: or in the texts' bytes, ts
      // and the text's so far, and the image after it in a text)
      const u64 B = arc_ver >= 111 ? args.base : 0;
      const u64 pt = arc_ver >= 114 ? ts_end() + (sink ? tx_bytes.size() : 0) : 0;
      const i64 t = pt ? this->ctl(kCtlRefT, 0) : 0;
      if (t < 0 || t > 1) err_raise("corrupt stream: an earlier image of kind %lld", (long long)t);
      const u64 g = (u64)this->ctl(kCtlRefG, 0), L = (u64)this->ctl(kCtlRefL, 0) + 1, P = t ? pt : B + this->n_out;
      if (L > kRefLen || g > P || L > P - g || (t && P - g - L < ts_lo)) err_raise("corrupt stream: an earlier image of %llu bytes, %llu bytes before", (unsigned long long)L, (unsigned long long)g);
      const i64 rs = this->ctl(kCtlRefS, 0) - 1;
      if (rs < -1 || rs > 3) err_raise("corrupt stream: an earlier image kept reduced %lld times", (long long)rs);
      refb.resize((size_t)L);
      if (t) {
        const u64 a = P - g - L, e = ts_end();
        const size_t k = a < e ? (size_t)Min<u64>(L, e - a) : 0;
        if (k) memcpy(refb.data(), ts.data() + (size_t)(a - ts_lo), k);
        if (k < L) memcpy(refb.data() + k, tx_bytes.data() + (size_t)(a + k - e), (size_t)L - k);
      } else if (B)
        whole_copy(P - g - L, (size_t)L, refb.data());
      else
        out_copy(P - g - L, (size_t)L, refb.data());
      int s = (int)rs;
      if (!ref_keep(refb.data(), refb.size(), s)) err_raise("corrupt stream: an earlier image that is none to keep");
      st_refs++;
      const int k = (int)this->ctl(kCtlPart, 0);
      // (version 127: or a cut one, or one with gaps)
      if (k != kPartJpeg && k != kPartJpegKept && k != kPartJpegKeptS && (arc_ver < 127 || (k != kPartJpegCut && k != kPartGaps)))
        err_raise("corrupt stream: an earlier image before a part of kind %d", k);
      return dec_part(k);
    } else if (kind == kPartGaps && !gaps_next) {  // the image after it has gaps
      gaps_next = true;
      const int k = (int)this->ctl(kCtlPart, 0);
      if (k != kPartJpeg && k != kPartJpegCut && k != kPartJpegKept && k != kPartJpegKeptS) err_raise("corrupt stream: gaps before a part of kind %d", k);
      return dec_part(k);
    } else
      return false;
    return true;
  }

  // decompressing: the archive in, the output out
  int run(IntTag<1>) {
    u8 head[6];
    size_t n = this->read(head, sizeof head);
    if (n < 4 || memcmp(head, kMagic, 4)) {
      this->set_note("pjpg: %s: not a pjpg archive", args.name);
      return 1;
    }
    bool vok = n >= 5 && head[4] >= kVersionMin && head[4] <= kVersion;
    if (n == 6 && vok && head[5] == kLevelStored) return run_stored();
    // (the level less the bands' flag, version 101's, and the trials'
    // choices', version 117's)
    const int fl = n < 6 ? 0 : (head[4] >= 101 ? kLevelBands : 0) | (head[4] >= 117 ? kLevelVc : 0);
    const int lev = n < 6 ? -1 : head[5] & ~fl;
    if (n == 6 && vok && lev == (LV::id | kLevelRaw) && !args.raw) {
      this->set_note("pjpg: %s: an archive made with -r alone (its RAW file's length, CRC and shares not before it)", args.name);
      return 1;
    }
    this->bands_ = n == 6 && (head[5] & fl & kLevelBands);
    arc_ver = n >= 5 ? head[4] : 0;
    this->vc117_ = arc_ver >= 117, this->sd_v118_ = arc_ver >= 118, this->bs_v119_ = arc_ver >= 119, this->dp_v120_ = arc_ver >= 120, this->cs_v121_ = arc_ver >= 121, this->dl_v122_ = arc_ver >= 122, this->cc_v123_ = arc_ver >= 123, this->dr_v124_ = arc_ver >= 124, this->cr_v125_ = arc_ver >= 125, this->mo_v128_ = arc_ver >= 128, this->np_v129_ = arc_ver >= 129, this->eb_v130_ = arc_ver == 130, this->fs_v132_ = arc_ver >= 132, this->fs_v133_ = arc_ver >= 133, this->ct_v134_ = arc_ver >= 134, this->ep_v135_ = arc_ver >= 135, this->lb_v136_ = arc_ver >= 136, this->lb_v137_ = arc_ver >= 137, this->lb_v138_ = arc_ver >= 138, this->lb_v139_ = arc_ver >= 139, this->mt_v140_ = arc_ver >= 140, this->dc_v141_ = arc_ver >= 141, this->px_v142_ = arc_ver >= 142, this->px_v143_ = arc_ver >= 143, this->px_v144_ = arc_ver >= 144, this->px_v145_ = arc_ver >= 145, this->px_v146_ = arc_ver >= 146, this->px_v147_ = arc_ver >= 147, this->px_v148_ = arc_ver >= 148, this->px_v149_ = arc_ver >= 149;
    this->kp_v102_ = arc_ver >= 102, this->ks_v112_ = arc_ver >= 112, this->kb_v103_ = arc_ver >= 103, this->ll_v105_ = arc_ver >= 105, this->ll_v106_ = arc_ver >= 106, this->ll_v107_ = arc_ver >= 107, this->lsp_ = arc_ver >= 108;
    if (n < 6 || !vok || lev != (LV::id | (args.raw ? kLevelRaw : 0))) {
      this->set_note("pjpg: %s: an archive of version %d, level %d (this reads version %d, level %d;"
                     " an older archive needs the pjpg that wrote it)", args.name,
                     n > 4 ? head[4] : -1, n > 5 ? head[5] : -1, kVersion, LV::id);
      return 1;
    }
    if (head[5] & fl & kLevelVc) vc_in();
    this->start(true);
    this->rc_Init();
    int hp = arc_ver >= 109 ? 0 : -1;
    this->size_class(0, 0, 0, hp);
    if (hp) hdr_prime();
    jq = parser_new();
    for (;;) {
      int kind = (int)this->ctl(kCtlPart, 0);
      if (kind == kPartEnd) break;
      if (kind == kPartText) {  // text: its bytes' parts
        if (sink) err_raise("corrupt stream: text inside text");
        const u64 D = (u64)this->ctl(kCtlTextLen, 0) + 1, form = (u64)this->ctl(kCtlTextForm, 0);
        const u64 L = form >> 16 & 0xFFFFFFFF, enc = form >> 4 & 7;
        const u64 c0 = enc == 6 ? form >> 48 & 255 : form >> 48, fl = enc == 6 ? form >> 56 : 0;  // (c0: an ASCII85 text's, version 53, or a C array's, 54; fl a C array's)
        const u64 hs = enc == 7 ? form >> 1 & 7 : 0;  // (version 114: HTTP chunks, 1 or 2)
        if (D < 2 || D > ((u64)1 << 28) || L > ((u64)1 << 28) || (L && L < 2) || (L && L < 4 && !hs) || (!L && form >> 7 & 511) || (form >> 1 & 7) > (enc == 7 ? (arc_ver >= 114 ? 2u : 0u) : enc >= 5 ? 2u : 6u) || (c0 && (enc < 5 || enc == 7 || c0 >= L)) || fl > 15 || (enc == 6 && form & 1) ||
            (enc == 7 && ((L < kDcmMin && !hs) || (hs && (L > D || L > ((u64)1 << 24))) || form >> 7 & 511 || form & 1))) err_raise("corrupt stream: text of %llu bytes, form %llu", (unsigned long long)D, (unsigned long long)form);
        if (hs) {  // (version 114) the chunks' lengths, the last's the bytes left or more
          tx_chunks.clear();
          u64 sum = 0;
          for (u64 c = 0; c < L; c++) {
            const u64 l = (u64)this->ctl(kCtlChunk, 0) + 1;
            if (l > kHttpMax || (c + 1 < L ? sum + l >= D : sum + l < D)) err_raise("corrupt stream: an HTTP chunk of %llu bytes", (unsigned long long)l);
            tx_chunks.push_back((u32)l), sum += l;
          }
        }
        tx_bytes.clear();
        sink = &tx_bytes, sink_lim = (size_t)D;
        do {
          kind = (int)this->ctl(kCtlPart, 0);
          if (kind == kPartEnd || kind == kPartText || !dec_part(kind)) err_raise("corrupt stream: a part of kind %d in text", kind);
        } while (tx_bytes.size() < D);
        sink = nullptr;
        if (arc_ver >= 114) ts_add(tx_bytes.data(), tx_bytes.size());
        if (hs) {  // (version 114) HTTP chunks
          tx_text.clear();
          tx_http_put(tx_bytes.data(), tx_bytes.size(), tx_chunks.data(), tx_chunks.size(), hs == 2, tx_text);
          outn(tx_text.data(), tx_text.size());
        } else if (enc == 7)  // (version 99) DICOM items: written as they go, the text's copy saved
          for (size_t i = 0, n = tx_bytes.size(); i < n;) {
            const u32 l = (u32)Min<u64>(L, n - i);
            const u8 h[8] = {0xFE, 0xFF, 0x00, 0xE0, (u8)l, (u8)(l >> 8), (u8)(l >> 16), (u8)(l >> 24)};
            outn(h, 8), outn(tx_bytes.data() + i, l);
            i += l;
          }
        else {
          tx_text.clear();
          tx_encode(tx_bytes.data(), tx_bytes.size(), form, tx_text);
          outn(tx_text.data(), tx_text.size());
        }
        st_text++;
        this->tell(kYieldTick);
      } else if (!dec_part(kind))
        err_raise("corrupt stream: a part of kind %d", kind);
    }
    u32 want = 0;
    for (int k = 0; k < 4; k++) want |= this->plain_byte(0) << 8 * k;
    if (want != crc) err_raise("corrupt stream: CRC mismatch");
    if (!this->input_done()) err_raise("corrupt stream: data after its end");
    vc_done();
    if (raw_at != args.raw_n) err_raise("corrupt stream: %zu bytes of its share of RAW left", args.raw_n - raw_at);
    this->tell(kYieldStats);
    return 0;
  }
};

// The coroutine of a run, on pages of its own -- zeroed, as Coroutine's
// members ask: made by coro_new() (plain data: Init() sets it up), and after
// its Quit() freed by coro_free()
template <class T>
T* coro_new() {
  static_assert(__is_trivially_constructible(T), "a coroutine is plain data, not constructed");
  return (T*)tc_map(sizeof(T), "a coroutine");
}
template <class T>
void coro_free(T* p) {
  tc_unmap(p, sizeof(T));
}

// Runs the coroutine c in the buffer protocol to its end (ttf-2's drive()).
template <class C, class In, class Out, class Show>
uint drive(C& c, In in, Out out, Show show) {
  for (;;) {
    ErrTrap* t = err_hold();
    uint r = c.coro_call(&c);
    err_resume(t);
    show(r);
    if (r == kYieldIn) {
      in();
      continue;
    }
    if (r >= kYieldNote) continue;
    out(r == kYieldOut);
    if (r != kYieldOut) return r;
  }
}
