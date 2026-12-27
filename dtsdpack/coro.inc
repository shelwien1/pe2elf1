// coro.inc -- the compressor and the decompressor, as coroutines (Lib3's, as m4vpack's and
// ac3pack's): a run, on the buffers of its input and output, at a level.

// The stream: "dtsdpack", the format's version (since format 256 two bytes: dp_version()), the
// model's level; then what the WAV was and how the core lines up with it (bind_put()), in bytes of
// their own lengths; then the arithmetic coded data: the chunks (kind, then the records of a frame,
// or a length and the bytes of bytes kept as bytes), the end, and the CRC-32 of the stream (32 bits
// at 1/2 each).
enum { DP_MAGIC = 8, DP_AT_VERSION = DP_MAGIC, DP_AT_VERSION2, DP_AT_LEVEL, DP_AT_BIND };  // the header's fixed part
enum { DP_BIND_MAX = 3 + 10 + 4 + 2 + 10 + 4 + 5 + 3 + 26 * NCH };       // (and the binding's bytes at most)
static const U8 magic[DP_MAGIC] = {'d', 't', 's', 'd', 'p', 'a', 'c', 'k'};
// (the version a byte to format 255; since format 256 that byte 0 (no format's version), the next the version less
// 256: a build before reads version 0 and refuses it)
static inline int dp_version(const U8* h) { return h[DP_AT_VERSION] ? h[DP_AT_VERSION] : 256 + h[DP_AT_VERSION2]; }
constexpr int DP_VERSION = 264;  // the format's (2: a core channel's binding a mix of two WAV channels; 3: the XCH
                               // extension as records; 4: a WAV at twice the core's rate, X96 and XXCH; 5: the
                               // scale factor search; 6: the bit allocation search; 7: the bits after the
                               // subframes as the bytes they end in, the energy's quarter of its bucket, the
                               // HF VQ groups by their nearest entries where one is near; 8: the transient
                               // and the ADPCM predictor searches; 9: a VQ subband's scale factor search to
                               // 12 above, by the entry most nearly a multiple; 10: the bits after the
                               // subframes by their bits to a 32-bit boundary, abt tuned again; 11: the
                               // LFE's fit with its last 7 values; 12: the bit allocations' staircases and
                               // the rate control's level, abt tuned again; 13: the ADPCM's history the
                               // decoder's, as the encoder's closed loop has it; 14: the transients' rule,
                               // quiet subbands' PMODE, the ranks' margins from 1/256; 15: the HF VQ
                               // groups' centroids from their entries at unit energy; 16: the level's
                               // shift dearer from the rate control's centre, scale factors by channel
                               // class and the band below's energy; 17: a lossless WAV's index misses
                               // against the channel's level, auxiliary data's bytes from its sync word;
                               // 18: the staircases' energies in 128ths of a doubling, their margins
                               // finer; 19: the level's centre from the frame's bits, an ADPCM
                               // subband's staircase the subband's, the staircases at the subframe's
                               // last level, the VQ subbands' scale factors with noise; 20: a
                               // lossless WAV's top subband less 2^-20 of its bottom one, the
                               // noise gone; 21: and the next subband, 30, with subband 1's; the
                               // LFE's fit by the values' steps, forgetting faster; 22: the tails
                               // that repeat one of the last 32, a lossless WAV's mixes in the PCM;
                               // 23: the HF VQ groups by learned scores, the subband 30-31 leaks
                               // at the core's rate only; 24: the bits before the extension's sync
                               // word as an earlier frame's bytes, vqr tuned again; 25: a lossless
                               // WAV's 64-band analysis at the encoders' gain, the bit allocation
                               // search 4 either side, scl and abt tuned again; 26: the top
                               // subband's RMS with the leak's noise, the HF VQ scores not learning
                               // where it swamps the values; 27: hit and sid tuned again; 28: raw
                               // and hdr tuned again; 29: the ADPCM predictor as its block's rank
                               // by the encoders' codewords, then its rank in the block; vqr
                               // tuned again; 30: the ABITS against what the subframe's bits
                               // leave, abt, sid, scl and hit tuned again; 31: the ABITS by the
                               // lossless WAVs' encoders' allocation table, a transient's by its
                               // values from the transient on, TMODE against what the ABITS
                               // said, the WAV's continuation past its end; abt, sid, scl, hit
                               // and vqr tuned again; 32: a WAV at 4 times the core's rate,
                               // decimated by 2; 33: an index that misses the audio's by a few
                               // as its distance from it; 34: the LFE's step exact, a decoded
                               // WAV's rounded as its decoder has it; 35: X96's joint scales
                               // without the audio's against their neighbours, the ABITS
                               // search's against what the staircase or table says, an index
                               // whose window lies far past the WAV's end without the audio; 36:
                               // an index against how many of its channel's last 32 missed; 37:
                               // smp, abt, sid and hit tuned again; 38: where X96 codes the core's
                               // subbands too, the core's index as X96's lattice leaves it; X96's
                               // joint scales by their running mean; 39: a decoded WAV's bottom
                               // subband through a fit of its filter; 40: where X96 codes the core's
                               // subbands too, their scale factors by its lattice; 41: there, more
                               // scale factors tried, around the last one where the gain is low;
                               // X96's subbands without bits by FFmpeg's noise generator; 42: X96's
                               // bit allocation search, its VQ vectors' searches as the core's; 43:
                               // the bit allocation search's equals the coarser lattice, and a
                               // transient's two scale factors; 44: of the ADPCM predictors that fit,
                               // the nearest; 45: PMODE against a transient's fit too; a decoded
                               // WAV's bottom subband's fit by the decode's next values too; X96's
                               // predicting VQ subbands' vectors less the prediction; 46: the
                               // core's ADPCM predictors where X96 codes its subbands too, by its
                               // values, the decode less X96's lattice's; X96's by the ones that
                               // leave the decode a vector or on a lattice exactly; 47: abt, scl,
                               // hit, sid and smp retuned, a part of a pass; the bits after the
                               // subframes by how the last ones ended; 48: X96's code books after
                               // its subframes, its joint scale factors' after them, against the
                               // cheapest for their values; 49: the core's PMODE and scale factor
                               // by its values where X96 codes its subbands too; X96's PMODE where
                               // the decode fits as it is; vqr, hdr and raw retuned; 50: those
                               // values where X96 codes by its vectors, the decode less a nearby
                               // vector; more predictors tried where few fit; 51: elsewhere there,
                               // a fit of them on the decode's, for their predictor, scale factor
                               // search, PMODE and indexes; 52: a tail as a cached one but for a run
                               // of 0s; X96's predictors that fit, to 32 first, and the vectors at
                               // scale factor 0; 53: an index's nearness to its rounding boundary
                               // against the level times its subband's error's scale, learned; vqr,
                               // scl, sid and hit retuned; 54: a lossless WAV's scale factors' too,
                               // against the level and the RMS, and its HF VQ vectors' margin against
                               // the level; 55: those as contexts of their own, the VQ subbands' and
                               // groups' too; scl and vqr retuned; 56: the groups' margin by their
                               // scores' scale, the vectors' near ties; scl, vqr, sid, abt, smp and
                               // hit retuned; 57: hdr, raw, abt, vqr and scl retuned; 58: where the
                               // scale factor's run of equal entries ends, the level nearness to its
                               // value; an HF VQ miss's rank buckets by the candidates' gaps; scl and
                               // vqr retuned; 59: the HF VQ values scaled into their scale factor's
                               // region, a missed group's vectors by the values moved onto the scores'
                               // boundary, the groups' near ties, the top subband's pl as its rule's;
                               // vqr and scl retuned; 60: the HF VQ misses by their boundaries'
                               // distance, the top subband's scale factor nearness with its leak's
                               // noise, PMODE and TMODE by the rise against the transients'
                               // threshold; vqr, scl and sid retuned; 61: the HF VQ margins in the
                               // boundary order's terms, the top subband's unit with its leak's
                               // noise; vqr retuned; 62: the transients' threshold by the subband,
                               // 8 (19 + b) / 19, for PMODE's and TMODE's rise and the transients'
                               // ABITS; a quiet subband by its RMS under 100; no prediction in the
                               // HF VQ subbands; 63: the transients' ABITS and TMODE's class by
                               // that threshold alone, no second guess from the other mean square;
                               // every family retuned; 64: the LFE by the DTS-HD MA encoders' filter,
                               // fixed, and a third fit forgetting slowly, by the decimations by 32;
                               // sid and abt retuned; 65: the bits after the subframes and before
                               // the extension as the encoders' ring of 8 frame buffers leaves them;
                               // XGAP by where the subframes end; 66: FFmpeg's decodes' LFE filter,
                               // fixed, a fifth predictor; every family retuned; 67: a 192 kHz
                               // WAV's lower band as DTS-HD MA's XLL splits it, at the binding's
                               // resolution, in place of a lowpass; 68: a sixth LFE predictor,
                               // the slow fit at each place of a frame's values apart; 69: the
                               // index misses' error scales from -9, the HF VQ groups' scores
                               // not learned from a vector past the code book's reach; 70: the
                               // least squares fits' LDL' by dot products rounded once, their
                               // samples by the step's reciprocal; the WAV's continuation fitted
                               // to its samples at 25 bits; 71: a sample's hit flag by the cells
                               // either side of its nearnesses, their rates' geometric mean; 72:
                               // each cell's rate at two speeds, the error scales' steps surer
                               // after 16; 73: the faster at 16 flags, surer after 8 steps; 74:
                               // the hit cells' classes of the recent misses, the HF VQ near ties
                               // and region, the scale factors' nearness by 2^-25 of the level;
                               // 75: scl and hit retuned; 76: smp and vqr retuned; 77: the
                               // allocation table's offsets one for all the bands, by its shape;
                               // 78: its guesses first from the start, the level's shift wider,
                               // abt's sx (its guess against the subframe's levels in quarters);
                               // abt, hdr and raw retuned; 79: sx in six classes, abt retuned; the
                               // index misses' error scales from the lossless WAVs' at the core's rate;
                               // 80: an index's hit cells by the earlier channels' misses at its sample;
                               // 81: scl and smp retuned; 82: a lossless WAV's indexes with a bias
                               // of the bottom subband's value, their nearness and the HF VQ
                               // margins against the level along the subband's FFT path; 83: a
                               // lossless WAV's top subband's HF VQ groups and vectors by each
                               // value weighed against the FFT's noise there, by the bottom one's;
                               // 84: their boundary orders' distances, and the missed groups' push,
                               // by that noise, its power in the RMS rule 3/4 of it, its scale
                               // factor's nearness by its power weighed by the values'; the HF VQ
                               // boundary orders' keys the largest against the nearer ones; 85:
                               // that noise by the binade of the bottom subband's value, a missed
                               // group's push to the group that binds, the nearness's noise with
                               // its own square; 86: vqr and scl retuned; 87: the FFT path's
                               // level with bin 0's binade in the even bins' stages, subband 28's
                               // HF VQ boundary orders by that noise, the scale factors' nearness
                               // by the path's level weighed by the values' power; the top
                               // subband's HF VQ values by the noise's mean given the scale
                               // factor's region, a group's push by its mean given the group, the
                               // boundary orders by its variance left; scl and vqr retuned; 88:
                               // subbands 28-30's HF VQ values by that mean too, behind the
                               // switch, a second group bound for the top subband's push; 89: a
                               // twin's (a channel bound as an earlier one, or in a subframe
                               // analysed as one) side fields and indexes by the earlier one's;
                               // 90: the header's binding in bytes of their own lengths; 91: a
                               // lossless WAV's scale factors the RMS rule isn't sure of by the
                               // FFT's noise's posterior over the table's cells, sf_post()); 92:
                               // that noise in the ADPCM subbands by their index error scales;
                               // 93: a lossless WAV's HF VQ groups and entries by a Monte Carlo
                               // posterior of the encoder's noisy values too, hf_mc(); scl retuned;
                               // 94: the top subband's scale factors by sampling too, sf_mc(); hf_mc()
                               // to 256 samples kept; 95: the ABITS table's level range in 2^-18 of a
                               // log2, fe_sx; 96: hf_mc() to 1024 samples kept, at most 2048 in 32
                               // passes, sf_mc() 4096 drawn, the samples' prior 1/80; vqr, abt, hit,
                               // scl, smp retuned; 97: abt's first two nodes by the shares of the
                               // levels the subframe's ABITS allow, outside predictions; 98: those
                               // whatever the first guess and the second candidate; subbands 28-30's
                               // MC noise at 2^-41; 99: vqr's mq, the MC posterior's sureness; abt,
                               // smp, hit and vqr retuned; 100: a lossless WAV's range shares under
                               // a normal prior about the subframe's level; 101: a cut stream's WAV
                               // whose last frame a decoder made alone (two bits); 102: the
                               // families' all but sure decisions at the coder's 15 bits, by how
                               // often such went the other way; the WAV's continuation's index as
                               // the context of an index far past its end; abt, smp, scl and sid
                               // retuned; 103: the range coder's probabilities at 18 bits, a
                               // decision's share of the range the exact product; the far past
                               // from 224 samples; hit retuned; 104: the index hit flags
                               // calibrated by their probability's log, two speeds; the cap's
                               // fourth bin, 5-8 of 4096; 105: the scale factors' posterior flags
                               // calibrated in their odds by bucket; the families' unlikely
                               // values to 255 of 4096 by how often such came; 106: the hit
                               // cells' prior 2 rows' worth, the hit calibration's fast table
                               // halved at 4 misses; 107: the calibrations coarser and pooled
                               // (hit by whole log2s and not by PMODE, its fast prior 1 miss;
                               // the families' by whole log2s; the posterior's 12 buckets); 108:
                               // the hit cells' rates mixed by learned weights, the families'
                               // every decision calibrated, by kind, between bins; 109: a far
                               // miss by its distance past HIT_NEAR where that has been cheaper;
                               // 110: smp retuned on format 109's dumps; 111: the mixers'
                               // initial weights, the outside prediction's a quarter, the final
                               // mixer's a third for each mixer and 0 for the bias; 112: each
                               // family's own, the counters' probabilities' too; 113: A's
                               // refinement's too, the final mixer's rate and boost the
                               // family's own, every family retuned; 114: mixer 2's and 3's
                               // rates the family's own, every family retuned again; 115:
                               // their boosts too, every family retuned once more; 116:
                               // the joint scale factors a family of their own (jsc), the
                               // ADPCM predictors' ranks too (vqp); 117: the LFE's
                               // predictions half a step up too, where better, the
                               // slow fit without its outliers; a subband's index by the
                               // decoded values' running difference from the audio's,
                               // where better; 118: a decoded WAV's ABITS and scale
                               // factors families of their own (abd, scd); 119: the
                               // scale factor searches' rules by a 32nd (X96's too), the
                               // bit allocation search's by 16 and a 32nd; 120: abd and
                               // scd retuned on format 119's decoded WAVs' dumps; 121: vqr,
                               // smp, hit, vqp, abt and scl retuned on format 120's
                               // dumps; 122: a mixed channel's WAV channels' gains before the
                               // mix, Q15, the samples rounded, and a second pair of them, the
                               // one for a subframe that has made more of the decoded
                               // indexes, the binding saying so; 123: the LFE's prediction
                               // the best of its class's, by its best's sign and size, where
                               // that has been the value more often lately; 124: the
                               // allocation table's third shape, a DTS:X encoder's, and the
                               // core's level from the budget within 32 doublings of the last
                               // where its bits meet the frame's only past 8; 125: a
                               // transient's second scale factor and TMODE code in the
                               // budget, and the encoders' transients from subband 20 up,
                               // where the energy rises 2000 times; 126: abt retuned on
                               // format 125's dumps; 127: each of the LFE's twelve
                               // predictions again less a fit of its error, a + b x by its
                               // sign, those as they are first among the 24; 128: sid
                               // retuned on format 127's dumps; 129: scl, smp, vqp and abd
                               // retuned on them; 130: level -8, hit's, vqr's, abt's and
                               // smp's parameters tuned for a DTS:X encoder's streams; 131:
                               // scl, sid, vqp and hdr retuned at each level, -9's on format
                               // 127's dumps without the Cymatics stream's (and two test
                               // streams'), -8's on its and its cuts'; 132: hid, smd, vpd and
                               // sdd, hit's, smp's, vqp's and sid's where the WAV is decoded,
                               // each family's parameters tuned on its own; 133: the scale
                               // factor search down to 16 under the RMS rule's where the
                               // scale factors have lain under its window, as FFmpeg's encoder's;
                               // 134: the core's code books after its subframes, by FFmpeg's
                               // encoder's rule, where the frames' have been its; the LFE bound
                               // by its decimation corrected as a decoded WAV's where not as is;
                               // 135: FFmpeg's encoder made again from its decode: the ABITS by
                               // its noise search, its margins and the decode's lattice, their
                               // code books after them by its rule, each scale factor's first
                               // guess the likeliest of its rules', the LFE by FFmpeg's decoder's
                               // interpolation undone, its scale factors by the encoder's rules;
                               // 136: a decoded WAV's LFE scale factor by the lattice its LFE fits;
                               // 137: an FFmpeg encode's scale factors' first guesses by the size
                               // of its rule's and the model's prediction's distance from it too;
                               // 138: its indexes by its encoder's quantization, its LFE by its
                               // decimation, where the WAV is the encoder's input; a flag for the
                               // first frame's code books; 139: an LFE value's hit flag by how many
                               // of its predictions make its index, weighed by their hits; 140: a
                               // DTS:X encoder's LFE by the fixed filters at its downmix's gain; hit
                               // and smp retuned at both levels; 141: the decoded WAVs' hid, smd and
                               // scd retuned with FFmpeg's encodes among the dumps; 142: a decoded
                               // WAV's index hit cells against its LSB, its nl against its level
                               // floored; 143: FFmpeg's encoder's indexes made again from the WAV
                               // rounded to 16 bits too, by it where it has been right more often;
                               // 144: the other of the two as the alternative where the rounded
                               // has been right more often in the long run; 145: streams packed
                               // otherwise, little-endian or 14 bits a word, as their frames
                               // unpacked, the packing in the level's byte; 146: a decoded WAV's
                               // searches past their windows: a transient's split where one scale
                               // factor fits but not to the floor, the peak's scale factors, a VQ
                               // vector's least-squares scale, the bit allocations' coarse lattices
                               // and every ABITS; 147: a decoded WAV's TMODE against its
                               // neighbours', the bit allocation search's transients where one
                               // lattice fits but not to 3 eps; 148: an exact pair's ties with the
                               // ABITS between the coarse ones and the window, the far ABITS by the
                               // exact pairs' rate, the bit allocation searches' first tries fewer
                               // where they lose; 149: the scale factor searches' rules counted
                               // where the search found a scale factor, and the core's where it
                               // differs from the rule's; 150: the bit allocation search's ABITS
                               // against the staircase's, the other the second candidate, the
                               // staircase's first where far and right more often, the search
                               // run wherever the scale factor search's rule holds; 151: a decoded
                               // WAV's index where its step lies under the LSB by the place among
                               // the indexes that decode to the WAV's value most often the core's,
                               // elsewhere from its value soft-thresholded toward 0 by its noise;
                               // 152: that decoded value from the audio's with the subband's
                               // learned offset, ADPCM subbands too; a 16-bit decode's value fused
                               // with a fit of the subband's decoded values; 153: a decoded WAV's
                               // VQ subband's scale factor by the vector the two-stage search finds
                               // at the last one too, its unsure search a nearness bucket of its own;
                               // 154: a 16-bit decode's fit with the earlier channels' decoded values
                               // of the sample, in ADPCM subbands too; the LFE bound by its loudest
                               // values where its first bind none; 155: a DTS:X stream's heights
                               // WAV folded into the WAV, and in the header; 156: a channel the WAV
                               // doesn't bind, its indexes against an NLMS fit of its decoded
                               // values, where nearer it than 0; 157: that fit by least squares,
                               // of the subband's last 16 and the 4 earlier channels', refitted
                               // every 16 samples; the residual toward the fit's value positive,
                               // nr how far that value lies from its index; 158: such a channel's
                               // scale factors and ABITS by how the channel before's moved, its
                               // side fields as that one's where they have agreed; 159: that fit
                               // with the 2 nearest earlier channels' either side of the sample,
                               // refitted every 32, its residuals smn's; the LFE where not against
                               // the audio's by a fit of its decoded values, its scale factor first;
                               // 160: those residuals' decisions with a logistic distribution's
                               // probabilities about the fit's value, smn's nl and pk the fit's
                               // value against the spread and the nearest channel's absence, the
                               // spreads following the step; 161: such a channel's ADPCM predictors
                               // ranked by the LPC of its subband's last 64 decoded values, PMODE by
                               // that LPC's gain, its scale factors and ABITS by their running means;
                               // 162: its indexes weighed by how likely the rest of their part then
                               // keep its energy in the cell its scale factor's RMS rule makes, those
                               // the fit doesn't serve smn's too, about the fit's value shrunk by its
                               // gain, where the stream's parts have kept to their cells; 163:
                               // where they haven't, the cell the stream's parts have kept to, where
                               // within 2 doublings; the peak rule's, FFmpeg's encoder's, the part's
                               // peak's cell by ABITS, and where neither cell has held smn's too for
                               // those the fit doesn't serve at ABITS 1 and 2; smn retuned; 164: where
                               // the part's rule hasn't held, the louder 8's, the scale factor the
                               // entry nearest the RMS of the part's louder 8-block, as a budget for
                               // each 8-block; 165: a subband's first scale factor before its ABITS,
                               // whether they are 0 first, and the ABITS against the ABITS seen at
                               // that scale factor; 166: those ABITS and scale factors families of
                               // their own, abn and scn, tuned without the WAV; 167: its side
                               // fields and ADPCM predictors' ranks too, sdn and vpn; 168: the
                               // decoded WAVs' families, abd, scd, smd, hid, sdd and vpd, retuned,
                               // and without the WAV a second, longer fit in the bottom four
                               // subbands; 169: that fit's errors cascaded, an NLMS fit of its last
                               // 32 and a least squares fit by the 2 nearest earlier channels'
                               // errors and values; 170: the fits refitted every 16 samples, their
                               // memories longer, the logistic's scale 0.75 of the spread; 171: the
                               // cascade's parts and the other fit's value blended by least squares,
                               // a fourth choice; the fits' samples weighed by their spread and
                               // error too; the cascade's choice by its errors' nearness to the
                               // spread, its NLMS fit faster; 172: the logistic's scale and the
                               // fits' weights by a blend of a slow and a fast spread, by the
                               // channel's weight learned from the residuals' log-loss; the long
                               // fit's 4 oldest values the earlier channels' fit errors; 173:
                               // the HF VQ indexes by a mixture of their counts and the earlier
                               // channels' vectors' neighbours, the logistic's scale the
                               // channel's, learned; 174: an unbound channel's ABITS'
                               // first two candidates by the counts of its ABITS by its last one,
                               // its energy's move and the subband below's; 175: the signs of the
                               // hdr, side, ABITS and scale factor families' differences by a node
                               // of each family's own, none where one side is ruled out; an unbound
                               // channel's ABITS by those counts in every decision; 176: an unbound
                               // channel's first scale factor by a least squares fit of its move, in
                               // every decision, and as the first guess where it has more often been right;
                               // 177: an unbound channel's ABITS by those counts mixed with the ABITS
                               // counted at its first scale factor less the subband's offset and the
                               // subframe's level; 178: that level by its precision-weighted priors, the
                               // last subframe's and the channel before's, and the maps by its sureness;
                               // 179: an unbound channel's HF VQ subbands' scale factors and transients'
                               // second ones by fits of their own; abn and scn retuned; 180: an unbound
                               // channel's ADPCM predictor the channel before's first, its PMODE and
                               // TMODE against the channel before's and the subband below's; 181: an
                               // unbound LFE by a logistic about its fit, the ADPCM predictor's first
                               // candidates by their hits; sdn and vpn retuned; 182: the peak rule's
                               // path above ABITS 2 where its first indexes there cost less by it;
                               // 183: an unbound channel's first scale factor by where its last part
                               // fell in its cell, the switch's prices by the coder's length; 184: the
                               // z path's scale by where the last part fell, the spreads by the scale
                               // factor's 3/8 power; 185: the cascade's least squares part and its blend
                               // each two fits forgetting at two speeds, the one with the fewer misses
                               // taken, their solves by the pivots; the no-WAV model's older constants
                               // retuned; 186: the cascade's NLMS part five fits stepping at five
                               // rates, their values weighed by their errors' means, the cascade's
                               // four choices weighed so too; 187: where the stream's scale factors
                               // keep to their rule, the long and short fits' values and the fit's
                               // value shrunk and not weighed by their errors, not chosen; the
                               // logistic's scale with the cascade's choices' and the two fits'
                               // variances; the NLMS fits' steps robust to large errors; 188: the
                               // long fit to subband 7, from subband 4 up forgetting as the short fits
                               // do and refitted every other time; where the stream's scale factors
                               // keep to their rule the cascade's choices' power halved and the
                               // logistic's scale with the subband below's surprise at the sample;
                               // 189: the long fit to subband 13, from subband 8 up refitted every
                               // 4th time; there the logistic's scale with the channel before's
                               // surprise too, the surprises' weights learning slower; 190: the
                               // long fit to subband 15; there the logistic's scale with the
                               // channel two before's surprise too; HF VQ indexes by the subband's
                               // last vector's, the subband below's and the one above's too; 191: the
                               // scale factors' logistic's scale 0.4 + 0.5 times the fit's mean
                               // distance; HF VQ guesses by the cosines over the entries' decoded part
                               // too, the mix's weights by channel, the counts by channel and subband
                               // too, at two speeds; 192: the long fit after a subband's first 128
                               // values, from the short fit's sums and fit; the fit's error cascade
                               // after them too; 193: a lean stream's ABITS 1 values without the
                               // cascade, into the long fit's short rows alone, its refits fewer;
                               // 194: a decoded WAV's ADPCM predictor search left out but every
                               // 16th where it has seldom found the predictor coded, and its first
                               // fit looked for in the first 64 of the order alone until it has;
                               // 195: the WAV's continuation past its end and the LFE's slow fit
                               // solved in doubles; of the first 512 ABITS the search's every 8th
                               // where it has been right no more often than the first guess;
                               // 196: where PMODE's searches on loud steps of subbands not
                               // predicted seldom find their values on a lattice, PMODE's on every
                               // 16th chance alone, the bit allocation search's as without the
                               // scale factor search's rule; 197: there the scale factor, transient,
                               // HF VQ nearest entry and ADPCM predictor searches left out too; and
                               // without the WAV, the scale factor table's step at its last entry
                               // by the pair below; 198: where the scale factor search's rule is
                               // taken and the search is unsure, its best where it has been right
                               // more often than the RMS rule's, by the band of its sureness, the
                               // band and which was taken a context; 199: level -9's scd and abd
                               // families retuned; 200: its smd, hid, sdd and vpd; 201: a VQ
                               // subband's unsure scale factor search's band and second a context;
                               // 202: the bit allocation search's ABITS the first guess too where
                               // it has been right more often at its sureness; 203: a decoded
                               // WAV's bottom subband's fit with the WAV's next values past the
                               // subframe, and the second pair of gains' term; 204: subbands 1 to
                               // 3 by a fit of their own, those values to the WAV's end, abd
                               // retuned; 205: a decoded WAV's HF VQ groups by their nearest
                               // entries wherever the nearest lies nearer than 0; 206: its
                               // searches on subbands 0 to 3 less their fits' corrections; 207:
                               // their ADPCM history so too, and the predictor search's values;
                               // 208: the HF VQ entries whose decode is the values', by how often;
                               // 209: a 16-bit decode's by those counts and their distances;
                               // 210: the predictor search's ABITS up to the unpredicted values';
                               // 211: a decoded WAV's TMODE second guess the largest rise's; 212:
                               // the predictor search deeper by subband, a VQ subband's scale
                               // factor's second guess the next one an entry decodes exactly at;
                               // 213: the last ABITS first where its lattice fits as nearly; 214:
                               // a decoded WAV's channel's scale factors, ABITS, HF VQ vectors by
                               // the channel before's where the stream links them; 215: a
                               // silent or unsure scale factor by its guess less the last one, a
                               // decoded WAV's ABITS too; 216: a decoded WAV's staircase-first
                               // ABITS by what the search says; 217: a decoded WAV's linked
                               // channels' searches on both channels' values, its TMODE's second
                               // guess the encoders' transient rule's; 218: that rule's threshold
                               // by the subband, the energy before the subframe the last one's
                               // that didn't predict, how near it came the TMODE's context;
                               // 219: an unbound channel's TMODE by whether the rule would take
                               // one at the subframe's start, by its first scale factor; 220: an
                               // unbound channel's subband 0 by a long fit of its own, its past to
                               // the 56th value and the LFE's decoded values about the sample; 221:
                               // an unbound channel's first scale factor by its subband's PMODE and
                               // the gain of its predictor on the subband's last values, this
                               // subframe's and the last's; 222: the long fits from subband 1 up
                               // by the subband below's values about the sample; 223: every long
                               // fit by the 2 earlier channels' values about the sample; 224:
                               // the extension pass's channels by the core's of the same time; 225:
                               // the sample model's contexts by the budget, the sample's place, the
                               // residuals' signs and more, the fit's scale by the sample's place in
                               // its 8, the z path's by the subband below's surprise, the first scale
                               // factor's fit by the subband's trend and the core's energy, and the
                               // fit taken where its logistic has priced the last values the less;
                               // 226: the long fits from subband 4 up refitted half as often, their
                               // short part by their others between, the z path's values by its
                               // logistic mixed with the fit's, and the sample model's constants
                               // retuned; 227: the fit's magnitudes' top bits and smn's near-sure
                               // decisions by the outside prediction alone, the LFE's fit by two
                               // weighed by their errors, three constants retuned; 228: the
                               // magnitudes' bits past the top ones by the outside prediction
                               // alone, the decisions' calibration by half octaves and smn's by
                               // the path and the decision; 229: two quick fits of the channels'
                               // ties from 32 values before the cascade, the blend's fourth and
                               // fifth inputs and two more choices, the choices' power halved,
                               // the blend's coefficients re-solved every 4th sample; the
                               // cascade's and the blend's constants retuned; 230: the long
                               // fits' refits under NW_BS between whole ones every 4th by a
                               // preconditioned conjugate gradient step, a third quick fit, the
                               // blend's sixth input and a seventh choice, ten of the sample
                               // model's constants retuned; 231: the long fits from subband 4 up
                               // the 2 earlier channels' values of the subbands either side in
                               // the subband's far past's place; 232: from subband 4 up, from a
                               // subband's 64th value on, 12 of them in the short fit's last
                               // lags' place; 233: the fit's logistic's scale by the subband
                               // below's surprises either side of the sample and by the ABITS,
                               // the z path's by the subband below's surprises about it, its
                               // centre by learned gains, seven constants retuned; 234:
                               // the fit's logistic's scales learned by the gradient of its
                               // mass over the value's bin, the z path's mixture's weight by a
                               // learned bias, the ADPCM predictors' distances from a point
                               // toward the last one's and the channels before's, three
                               // constants retuned; the outside prediction in the mixers' and
                               // the final mixer's inputs, the final mixer's row by a context
                               // index of its own; 235: a decoded WAV's indexes under its LSB by
                               // their place among those that decode to its value, each of the
                               // place's decisions by a mix of six counters; the families
                               // without the WAV retuned; 236: a decoded WAV's LFE guessed by
                               // the inversion of its interpolation where the step is 5 times
                               // the RMS of its errors or more, under that by the choice's
                               // guess moved toward it as far as has been right lately; the
                               // families with the WAV retuned; 237: a decoded WAV's TMODE by how
                               // likely the transient rule's transient is in the values the
                               // decode's may have been, their quantization's errors uniform, and
                               // by how many of the channel's other subbands the transient search
                               // finds one in; its scale factors where the search is unsure by the
                               // RMS of their values less the WAV's rounding noise against the
                               // guess's; its ABITS' staircases on energies less that noise;
                               // 238: a channel the WAV doesn't bind's ADPCM predictors by their
                               // errors on the subband's last decoded values, the latest weighed
                               // the most, beside their distances from a point, each over its
                               // mean; nine constants retuned; a decoded WAV's unsure first scale
                               // factors by the subband below's against the guess;
                               // 239: a channel the WAV doesn't bind's HF VQ indexes by one count
                               // more, the stream's where the subband's scale factor is 0 and where
                               // it isn't; its samples' spreads by the surprises at the sample's
                               // place, and either side, in the subbands under the one below; its
                               // first scale factors' spread by their surprises this subframe in
                               // the subbands below, their fit by how those came out against their
                               // fits (the channel's, the subband below's, the channel before's,
                               // the subband's own last and running mean), its second scale factors
                               // and TMODE by how the first came out; smn, abn, scn, sdn and vpn
                               // retuned, and seven of the families with the WAV;
                               // 240: X96's joint scale factors where the source's values can't say
                               // by a second guess too, the first less the source's scale factor's
                               // move from its last, taken where it has lately missed by less;
                               // seven constants retuned without the WAV, and five of the families
                               // with it;
                               // 241: an unbound channel's ABITS by two maps whose centres are
                               // fixed tables, mixed by a learned share, the subbands' offsets
                               // learned as each subframe ends, y less a learned sum of the
                               // residuals of the subbands below and the channels before; six
                               // constants retuned without the WAV, and seven of the families with
                               // it;
                               // 242: four of the families without the WAV retuned, and smn's
                               // patterns by the bytes and the pages they cost: 18 of its bits on
                               // and 71 off, among them all of its indexes c and t's; the long
                               // fits under subband 4 forgetting at a rate learned from what
                               // their weights lose as they age, the third quick fit in every
                               // subband, the samples' sums in the long fits and the third quick
                               // fit in floats, four constants retuned;
                               // 243: long fits from subband 16 up too, of 64 regressors
                               // forgetting at half the rate, the third quick fit not beside them;
                               // in the long fits of subbands 1 to 15 the samples of ABITS up to 2
                               // into the short regressors' rows alone, lean or not; from subband 4
                               // up the long fits' refits of the short regressors alone made only
                               // on every 4th turn, and the third quick fit solved every 4th time;
                               // 244: a 24-bit decode's indexes under its LSB by its samples
                               // rounded to the 16-bit lattice and analysed, and the place coder's
                               // mix through two APMs;
                               // 245: an ADPCM subband's index by the rounded samples' prediction
                               // from their own values before (the encoder's open loop), the place
                               // coder's second candidate and the rest's ranking about that index;
                               // 246: the rounded samples' values at a gain learned by subband, the
                               // open loop's prediction rounded to whole units, the place coder's
                               // kr by whether it made the index and lay near its rounding
                               // boundary; smn's patterns retuned; 247: a decoded WAV's TMODE by
                               // the transient rule on the rounded samples, its LFE's blend from
                               // the best prediction but the inversion's in 16ths, its LFE's hit
                               // flag by the inversion's sureness, its LFE values searched for
                               // those whose FFmpeg's decode is the WAV's where the step is under
                               // 16 times the inversion's RMS error, and its bottom subband's fit
                               // by its last analyses' differences from the decoded values, ridged
                               // term by term; 248: a decoded WAV's TMODE's second candidate the
                               // transient rule's the other way at its nearest comparison where
                               // the rule's is the search's, and a 16-bit decode's LFE searched;
                               // 249: a WAV file's header first in the stream, its fields; 250:
                               // X96's scale factors without the WAV by a fit on their neighbours;
                               // 251: without the WAV X96's indexes in the core's subbands by the
                               // core's index there, its HF VQ indexes by a mixture over the code
                               // book, its ADPCM predictors by the LPC of its decoded values; 252:
                               // the HF VQ indexes' bits without the WAV through two APMs, every
                               // APM's steps rounded, its values with 3 more bits, its counts to
                               // 2047; scn's, sdn's and vpn's patterns retuned; 253: every
                               // decision's calibration by which value is the unlikely one, the
                               // cap's by which end, the samples' without the WAV by their
                               // logistic's scale too; 254: the decisions through the mixers
                               // with an outside prediction by how far the mixture strays from it;
                               // 255: the fit's value moved by a learned share of its spread, by
                               // the scale factor's change and the value's size against the spread;
                               // 256: the samples' signs without the WAV calibrated by whether
                               // their way points toward 0 and the centre's size, their zero
                               // decisions by the centre's size, both by PMODE too; the
                               // calibration's counts 32 bits; smn's mixers faster, its counters'
                               // limits 4 times as high but the first's, the mantissa's half; the
                               // version two bytes; 257: every family's share of APM 2 learned by
                               // node, from bw's; smn's bw, its first mixers' initial weights,
                               // scn's, vpn's and abn's bw retuned; 258: smn's share by its node
                               // and class, the path's and the scale's, the others' steps four
                               // times; smn's APM 2 by 52 buckets, its bw 13, its APM 1 counting
                               // to 8191; the samples without the WAV by what the model's errors
                               // seconds ago say of theirs (loops.inc) too; the fits' sums of
                               // several blocks at once, the budget's weights by cells of the
                               // index's size, the logistic's table of 16 knots a unit; 259: those
                               // samples by an adaptive filter of the last 512 errors of every
                               // channel (echo.inc) too; the fits' sums of 16-bit samples, solved
                               // in floats, with a ridge by each regressor's own sum; the ADPCM
                               // predictors without the WAV by a learned model of the code book's
                               // entries (pvmix.inc), vpn gone; 260: those samples' logistic by a
                               // learned correction (trim.inc) of its centre and scale, with what
                               // the errors of a slot's other subbands say of where in it the sound
                               // is (waves.inc); their indexes by classes, each in one step
                               // (cls.inc), smn gone; the scale factors without the WAV by two more
                               // fits and a correction of their own (sftrim.inc); the parts of the
                               // fits' solutions by how far they stand over their noise; 261: a
                               // part's loudness known to its indexes' rounding, not in a hard cell,
                               // by the ABITS' own ratio and the encoder's rule, the correction
                               // learning from the masses as that weighs them; the ADPCM predictors
                               // without the WAV after the samples they were chosen from
                               // (pvlate.inc); a subband's quick path gone after its first 255
                               // values; 262: without the WAV the samples 8 at a time, a part's
                               // loudness weighed against what the model expects of its samples to
                               // come (nw_look()), the loops' lags one off tried too, the scale
                               // factors, bit allocations, flags and LFE by classes, each in one
                               // step (sdcls.inc), scn, abn and sdn gone; constants re-tuned; 263: what
                               // those samples' fits go by each slot's own, as far as it is known; five
                               // more long fits, each learning from the groups of 8 it says best (NwEx);
                               // two paces of the corrections' weights, the errors about by the slot
                               // (edge.inc); an earlier DTS encoder's steps in the samples, where there
                               // are such (lattice.inc); the classes by six small sets of rows; the
                               // loops' past twice as long; the constants moved together; 264: what a
                               // channel's fits go by the channels there are before it (nw_kd()); eight
                               // such long fits, and three of the scale factors' (SfxE); a stream of few
                               // bytes to a sample by less of it all (nw_effort()); the samples' scale
                               // without its factors by the slot)

static void put_le(U8* p, U64 v, int n) {
  for (int i = 0; i < n; i++) p[i] = (U8)(v >> (8 * i));
}
// a number in 7-bit groups, the lowest first, each but the last with its top bit set (put_uv(): its
// bytes); a signed one as twice its magnitude, less 1 where negative (zz())
static int put_uv(U8* p, U64 v) {
  int n = 0;
  for (; v > 127; v >>= 7) p[n++] = (U8)(v | 128);
  p[n++] = (U8)v;
  return n;
}
static U64 zz(S64 v) { return v < 0 ? (U64)(-(v + 1)) << 1 | 1 : (U64)v << 1; }
static S64 unzz(U64 u) { return u & 1 ? -(S64)(u >> 1) - 1 : (S64)(u >> 1); }
// a binding's gain (Q23) as a number: 0 for 0; the downmix table's entries, from 1 down, each then
// its negative, 1-482; any other, 483 on (zz())
static U64 gain_code(S32 g) {
  const U64 a = g < 0 ? (U64)(-(S64)g) : (U64)g;
  if (!g) return 0;
  if (!(a & 255))
    for (int k = 241; k >= 1; k--)
      if (DMIX[k] == a >> 8) return 1 + 2 * (U64)(241 - k) + (g < 0);
  return 483 + zz(g);
}
static bool gain_uncode(U64 u, S32& g) {
  if (u < 483) {
    const S32 m = u ? (S32)DMIX[241 - (int)((u - 1) >> 1)] << 8 : 0;
    g = (u - 1) & 1 ? -m : m;
    return true;
  }
  const S64 x = unzz(u - 483);
  if (x < INT32_MIN || x > INT32_MAX) return false;
  g = (S32)x;
  return true;
}
// What the WAV was (whether it was one, plus 2 where a heights WAV was folded into it, 4 where its
// own were, its channels, its bytes a sample, a byte each; its size; the CRC-32 of its first 64 KB, 4 bytes; then
// that heights WAV's the same way, but for whether it was one) and the binding (the offset, signed;
// the WAV's samples to the core's, 1, 2 or 4: its lower band, then 2, and in the upper 4 bits the
// lower band's resolution, a byte; the LFE's channel, plus 1: 0 none; how many core channels
// follow, a byte, to the last bound one; each one's WAV channel, plus 1, plus 128 where it is that
// channel as it is, else where bound, the second of its mix, plus 1, plus 129 where it has gains
// before the mix, and the gains, gain_code()'s, the second's where it has one; then where it has
// those, their differences from 1, Q15 (zz()), the second's where it has one, and 0, or 1 and the
// second pair's the same way), into p: its bytes (DP_BIND_MAX at most)
static int bind_put(U8* p, const Bind& b, const WavIn& w) {
  int n = 0, nb = 0;
  p[n++] = (U8)(w.ok | (w.hw ? 2 : 0) | (w.hself ? 4 : 0));
  for (const WavIn* v = &w; v; v = v == &w ? w.hw : nullptr) {
    p[n++] = (U8)v->nch;
    p[n++] = (U8)v->bps;
    n += put_uv(p + n, v->size);
    put_le(p + n, v->crc, 4);
    n += 4;
  }
  n += put_uv(p + n, zz(b.off));
  p[n++] = (U8)(b.up * b.dec + 16 * b.dsh);
  p[n++] = (U8)(b.lfe + 1);
  for (int ch = 0; ch < NCH; ch++)
    if (b.map[ch] >= 0) nb = ch + 1;
  p[n++] = (U8)nb;
  for (int ch = 0; ch < nb; ch++) {
    const int m2 = b.map2[ch] >= 0;
    const int pre = b.map2[ch] < 126 && (b.alt[ch] || b.p1[ch] != BIND_Q15 || (m2 && b.p2[ch] != BIND_Q15));
    const int plain = b.map[ch] >= 0 && b.map[ch] < 127 && b.unit(ch) && !pre;
    p[n++] = (U8)(b.map[ch] + 1 + 128 * plain);
    if (b.map[ch] < 0 || plain) continue;
    p[n++] = (U8)(b.map2[ch] + 1 + 129 * pre);
    n += put_uv(p + n, gain_code(b.g1[ch]));
    if (m2) n += put_uv(p + n, gain_code(b.g2[ch]));
    if (!pre) continue;
    n += put_uv(p + n, zz(b.p1[ch] - BIND_Q15));
    if (m2) n += put_uv(p + n, zz(b.p2[ch] - BIND_Q15));
    p[n++] = (U8)(b.alt[ch] != 0);
    if (!b.alt[ch]) continue;
    n += put_uv(p + n, zz(b.pa1[ch] - BIND_Q15));
    if (m2) n += put_uv(p + n, zz(b.pa2[ch] - BIND_Q15));
  }
  return n;
}
// what the WAV was (BindWav) and the binding, back from the bytes get() gives (-1: none left): whether
// they are whole and in range (the channels not there unbound)
struct BindWav {
  U8 ok, nch, bps;
  U64 size;
  U32 crc;
  U8 hf, hnch, hbps;  // (whether a heights WAV was folded in, and what it was)
  U8 hself;           // (whether its own heights were)
  U64 hsize;
  U32 hcrc;
};
template <class G>
static bool bind_read(G get, Bind& b, BindWav& w) {
  U64 u = 0;
  int c[3];
  auto uv = [&](U64& v) {  // (at most 10 bytes, the last with the 64th bit at most)
    v = 0;
    for (int s = 0; s < 70; s += 7) {
      const int x = get();
      if (x < 0 || (s == 63 && x > 1)) return false;
      v |= (U64)(x & 127) << s;
      if (!(x & 128)) return true;
    }
    return false;
  };
  auto s32 = [&](S32& v) {
    if (!uv(u)) return false;
    const S64 x = unzz(u);
    if (x < INT32_MIN || x > INT32_MAX) return false;
    v = (S32)x;
    return true;
  };
  b.none();
  for (int i = 0; i < 3; i++)
    if ((c[i] = get()) < 0) return false;
  if (c[0] != 0 && c[0] != 1 && c[0] != 3 && c[0] != 5) return false;  // (heights in a WAV not used: none)
  w.ok = (U8)(c[0] & 1), w.hf = (U8)(c[0] >> 1 & 1), w.hself = (U8)(c[0] >> 2), w.nch = (U8)c[1], w.bps = (U8)c[2];
  auto crc4 = [&](U32& v) {
    v = 0;
    for (int i = 0; i < 4; i++) {
      const int x = get();
      if (x < 0) return false;
      v |= (U32)x << (8 * i);
    }
    return true;
  };
  if (!uv(w.size) || !crc4(w.crc)) return false;
  w.hnch = w.hbps = 0, w.hsize = 0, w.hcrc = 0;
  if (w.hf) {
    const int hn = get(), hb = get();
    if (hn < 0 || hb < 0) return false;
    w.hnch = (U8)hn, w.hbps = (U8)hb;
    if (!uv(w.hsize) || !crc4(w.hcrc)) return false;
  }
  if (!s32(b.off)) return false;
  const int up = get(), lfe = get(), nb = get();
  if (up < 0 || lfe < 0 || lfe > 128 || nb < 0 || nb > NCH) return false;
  b.up = (up & 15) == 2 || (up & 15) == 4 ? 2 : 1;
  b.dec = (up & 15) == 4 ? 2 : 1;
  b.dsh = (S8)(up >> 4);
  b.lfe = (S8)(lfe - 1);
  for (int ch = 0; ch < nb; ch++) {
    const int m = get();
    if (m < 0) return false;
    if (!m) continue;
    if (m > 128) {  // (one WAV channel as it is)
      b.map[ch] = (S8)(m - 129);
      continue;
    }
    int m2 = get();
    if (m2 < 0) return false;
    const int pre = m2 > 128;
    if (pre) m2 -= 129;
    b.map[ch] = (S8)(m - 1), b.map2[ch] = (S8)(m2 - 1);
    if (!uv(u) || !gain_uncode(u, b.g1[ch])) return false;
    if (m2 && (!uv(u) || !gain_uncode(u, b.g2[ch]))) return false;
    if (!pre) continue;
    auto q15 = [&](S32& v) {  // (a gain before the mix: 1/2 to 2)
      if (!uv(u)) return false;
      const S64 x = (S64)BIND_Q15 + unzz(u);
      if (x < BIND_Q15 / 2 || x > 2 * BIND_Q15) return false;
      v = (S32)x;
      return true;
    };
    if (!q15(b.p1[ch]) || (m2 && !q15(b.p2[ch]))) return false;
    const int alt = get();
    if (alt < 0 || alt > 1) return false;
    b.alt[ch] = (S8)alt;
    if (alt && (!q15(b.pa1[ch]) || (m2 && !q15(b.pa2[ch])))) return false;
  }
  return true;
}
// the WAV as it was (got) and as it is (w), and its heights WAV: how they differ (0: they don't)
static const char* bind_differs(const BindWav& got, const WavIn& w) {
  if (got.ok != (U8)w.ok || got.nch != (U8)w.nch || got.bps != (U8)w.bps) return "its format differs";
  if (got.crc != w.crc) return "its first 64 KB differ";
  if (got.size && w.size && got.size != w.size) return "its size differs";
  if (got.hf != (w.hw != nullptr))
    return got.hf ? "it had a heights WAV folded in, here there is none" : "it had no heights WAV folded in";
  if (got.hself != (U8)w.hself)
    return got.hself ? "it had its own heights folded in" : "it had no heights of its own folded in";
  if (!got.hf) return 0;
  const WavIn& h = *w.hw;
  if (got.hnch != (U8)h.nch || got.hbps != (U8)h.bps) return "its heights WAV's format differs";
  if (got.hcrc != h.crc) return "its heights WAV's first 64 KB differ";
  if (got.hsize && h.size && got.hsize != h.size) return "its heights WAV's size differs";
  return 0;
}

// a compression's statistics (its summary line)
struct Stats {
  U64 frames, packed, raw_parse, raw_verify;
  double in_bytes, raw_bytes;
  U64 hits, smp, sf_hits, sf;  // (-s: the samples and scale factors the audio predicted)
  U64 vq[VK_N], vq_hits[VK_N];  // (and the code books' indexes, those its searches found)
  U64 pv, pv_hits;              // (the ADPCM predictors, those found: their blocks' and entries' ranks 0)
  U64 hits9, smp9, sf_hits9, sf9;  // (and X96's samples and scale factors)
  U64 ab9, ab_srch9, ab_hits9;     // (and its ABITS, those its bit allocation search said, those it said right)
  U64 ab, ab_srch, ab_hits;        // (and the ABITS, those the bit allocation search said, those it said right)
  U64 ab_st, ab_sthits;            // (those a staircase said, those it said right)
  U64 ab_ff, ab_ffhits;            // (those FFmpeg's encoder made again said, those it said right)
  U64 ab_tb, ab_tbhits;            // (those the allocation table said, those it said right)

  // c's summary line (out_bytes: the compressed size, at the level), and with -s the bytes by kind
  // of syntax element, the coder's cost and orig (CAT_*)
  void report(const char* name, rp<const double> cost, rp<const double> orig, double out_bytes, int level, int stats,
              const char* bound) const {
    static const char* const cat_name[NCAT] = {"bytes kept as bytes", "headers, container", "side information",
                                               "bit allocations", "scale factors", "subband samples",
                                               "bits after the subframes", "X96's subbands"};
    int i;
    fprintf(stderr, "%s: %.0f -> %.0f bytes (%.2f%%, -%d); %llu frames, %llu packed", name, in_bytes, out_bytes,
            in_bytes ? PERCENT * out_bytes / in_bytes : 0.0, level, (unsigned long long)frames, (unsigned long long)packed);
    if (frames > packed)
      fprintf(stderr, ", %llu kept as bytes (%llu unparsable, %llu not reproduced)", (unsigned long long)(frames - packed),
              (unsigned long long)raw_parse, (unsigned long long)raw_verify);
    fprintf(stderr, "; %.0f bytes between frames; %s\n", raw_bytes, bound);
    if (stats) {
      double o = 0, p = 0;
      fprintf(stderr, "  %-28s %10s %10s\n", "bytes", "input", "packed");
      for (i = 0; i < NCAT; i++) {
        if (i == CAT_X96 && !orig[i]) continue;  // (only where there is some)
        fprintf(stderr, "  %-28s %10.0f %10.0f %7.2f%%\n", cat_name[i], orig[i] / BYTE_BITS, cost[i] / BYTE_BITS,
                orig[i] ? PERCENT * cost[i] / orig[i] : 0.0);
        o += orig[i];
        p += cost[i];
      }
      fprintf(stderr, "  %-28s %10.0f %10.0f %7.2f%%\n", "total", o / BYTE_BITS, p / BYTE_BITS, o ? PERCENT * p / o : 0.0);
      if (smp) fprintf(stderr, "  the audio's indexes: %.2f%% of the samples; the audio's scale factors: %.2f%%\n",
                       PERCENT * hits / smp, sf ? PERCENT * sf_hits / sf : 0.0);
      if (ab_srch)
        fprintf(stderr, "  the bit allocation search: %.2f%% of the ABITS, right in %.2f%% of them\n",
                PERCENT * ab_srch / ab, PERCENT * ab_hits / ab_srch);
      if (ab_st)
        fprintf(stderr, "  the bit allocations' staircases: %.2f%% of the ABITS, right in %.2f%% of them\n",
                PERCENT * ab_st / ab, PERCENT * ab_sthits / ab_st);
      if (ab_tb)
        fprintf(stderr, "  the encoders' allocation table: %.2f%% of the ABITS, right in %.2f%% of them\n",
                PERCENT * ab_tb / ab, PERCENT * ab_tbhits / ab_tb);
      if (ab_ff)
        fprintf(stderr, "  FFmpeg's encoder's bit allocations: %.2f%% of the ABITS, right in %.2f%% of them\n",
                PERCENT * ab_ff / ab, PERCENT * ab_ffhits / ab_ff);
      if (smp9 || sf9)
        fprintf(stderr, "  X96: the audio's indexes: %.2f%% of the samples; the audio's scale factors: %.2f%%\n",
                smp9 ? PERCENT * hits9 / smp9 : 0.0, sf9 ? PERCENT * sf_hits9 / sf9 : 0.0);
      if (ab_srch9)
        fprintf(stderr, "  X96's bit allocation search: %.2f%% of its ABITS, right in %.2f%% of them\n",
                PERCENT * ab_srch9 / ab9, PERCENT * ab_hits9 / ab_srch9);
      if (pv || vq[VK_HFG])
        fprintf(stderr, "  the encoder's searches on the audio: %.2f%% of the ADPCM predictors; HF VQ: %.2f%% of the "
                        "groups, %.2f%% of the vectors in them\n",
                pv ? PERCENT * pv_hits / pv : 0.0,
                vq[VK_HFG] ? PERCENT * vq_hits[VK_HFG] / vq[VK_HFG] : 0.0,
                vq[VK_HFV] ? PERCENT * vq_hits[VK_HFV] / vq[VK_HFV] : 0.0);
    }
  }
};

#include "dtsdcoro.inc"  // DtsCoro: a run of c or d

// A run's coroutine, on pages of its own: zeroed, and taking memory only where the run touches
// them. coro_new() makes it (plain data: then Init()), coro_free() frees it after its Quit().
template <class T>
T* coro_new(void) {
  return (T*)map_pages(sizeof(T));
}
template <class T>
void coro_free(T* p) {
  unmap_pages(p, sizeof(T));
}

// The output of a call: a file, or (c -v) the input to compare with
struct Sink {
  FILE* f;
  int compare;
  U64 pos, diff_at;
  int differs, err;

  void write(pcU8 p, size_t n) {
    static U8 cmp[IO_BUF];  // (the main thread's)
    if (!compare) {
      if (n && fwrite(p, 1, n, f) != n) err = 1;
      pos += n;
      return;
    }
    while (n && !differs) {
      const size_t k = n < sizeof(cmp) ? n : sizeof(cmp);
      const size_t got = fread(cmp, 1, k, f);
      size_t i;
      for (i = 0; i < got && cmp[i] == p[i]; i++) {}
      if (i < k) {
        differs = 1;
        diff_at = pos + i;
        return;
      }
      pos += k;
      p += k;
      n -= k;
    }
  }
};

// Runs the coroutine c in the buffer protocol to its end: in() gives it its next input when it
// asks (Y_IN), out(more) takes what it put in its output buffer when that is full (Y_OUT, more:
// and gives it the next) or as it ends (Y_END, or Y_FAIL after an error: what drive() returns);
// show(code) after each yield (what it tells, Y_AUDIO; the progress line)
template <class C, class In, class Out, class Show>
uint drive(C& c, In in, Out out, Show show) {
  for (;;) {
    const uint r = c.coro_call(&c);
    if (r == Y_IN) in();
    else if (r != Y_AUDIO) out(r == Y_OUT);
    show(r);
    if (r != Y_IN && r != Y_OUT && r != Y_AUDIO) return r;
  }
}

// c on files: its input from f (the n bytes at pre read already, first), its output to s, and
// show(code) after each yield
static U8 io_bufs[2][IO_BUF];  // (the main thread's: input, output)
template <class C, class Show>
uint run_file(C& c, FILE* f, Sink& s, Show show, pcU8 pre = 0, size_t n = 0) {
  const uint kIo = sizeof io_bufs[0];
  U8 *ib = io_bufs[0], *ob = io_bufs[1];
  c.addout(ob, kIo);
  if (n) c.addinp((byte*)pre, (uint)n);
  return drive(
      c,
      [&]() {
        const uint l = (uint)fread(ib, 1, kIo, f);
        if (!l) c.f_quit = 1;
        c.addinp(ib, l);
      },
      [&](bool more) {
        s.write(c.outbeg, c.getoutsize());
        if (more) c.addout(ob, kIo);
      },
      show);
}
