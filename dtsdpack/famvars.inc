// famvars.inc -- what the model gives each family: its decision nodes and sign contexts, and the
// variables its IDX/l<L>/<family>.idx reads (the model fills them; the levels read parts of them).
// Apart from model.inc for IDX/famtune.cpp, which replays a family's decisions without the model.

// the families, X(name) each, in the order the model has them
#define DTSD_FAMS(X) X(hdr) X(sid) X(sdd) X(sdn) X(jsc) X(abt) X(abd) X(abn) X(scl) X(scd) X(scn) X(hit) X(hid) X(smp) X(smd) X(smn) X(vqr) X(vqp) X(vpd) X(vpn) X(raw)

// The fields the hdr family codes, each of their own values (fld): the core frame's header and
// coding header, a subframe's header fields, then the container's (below), then the XCH
// extension's; and the sid family's, a subband's side information (SF_*; its joint scale factors
// the jsc family's, since format 116).
constexpr int NHF = 80;  // (the levels' contexts take parts of a field's number: XXCH's, past 63, share theirs)
// the container's fields, after the frame's: a chunk's kind, the length of bytes kept as bytes,
// the bits after the subframes all zero, and how many of their last bytes are not; the same of the
// bits before the extension (and, at places 1-3, XXCH's other bits)
enum { HX_KIND, HX_RAWLEN, HX_TAILZ, HX_TAILNZ, HX_GAPZ, HX_GAPNZ, HX_TAILTZ, HX_GAPTZ, HX_N };
// sid's fields
// (SF_TMSR, SF_PMSR: TMODE against the transient search, PMODE against the values' fit)
enum { SF_PMODE, SF_PVQ, SF_TMODE, SF_JSHUFF, SF_JSCALE, SF_HFVQ, SF_LFE, SF_TMSR, SF_PMSR, SF_N };

// decisions per context (ND, mantissa nodes MND), sign contexts (NG); the nodes of each:
//   hdr  code() of a field's value less its last one (nodes 0-12), and 13 the value is the last
//        one, 14 the one before it, 15 a flag (a field of one bit), 16 the difference's sign (by
//        field, the sign contexts, before format 175: the families' last node since, model_hdr.inc's
//        code_diff())
//   sid  the same (14: the value is that of the place before in the subframe), then an index
//        (PVQ, HFVQ): 16-31 its top 4 bits as a tree, 32-47 the bits below them by place; 48 the
//        sign
//   sdd  the same, where the WAV is decoded (sid's before format 132; the model's dw_rule(): the
//        scale factor search or the bit allocation search shows it decoded, as for abd, or at -9
//        under 90% of the stream's indexes have been the audio's)
//   sdn  the same, a channel's the WAV doesn't bind (sid's or sdd's before format 167)
//   jsc  hdr's nodes (a joint scale factor)
//   abt  ABITS: code() of its difference from the last (0-12), 13 the last one, 14 the band below's,
//        15 the sign
//   abd  the same (a decoded WAV's ABITS, abt's before format 118)
//   abn  the same (a channel's the WAV doesn't bind, abt's before format 166)
//   scl  a scale factor: code() of its difference from the prediction (0-12), 13 the prediction,
//        14 the last one (no prediction), 15 the sign
//   scd  the same (a decoded WAV's scale factors, scl's before format 118)
//   scn  the same (a channel's the WAV doesn't bind, scl's before format 166)
//   hit  13 an LFE sample's index is the audio's (a subband sample's goes to the coder as it is:
//        model_smp.inc's code_index()), 14 an index that isn't is the one on the other side of the
//        rounding boundary, 15 one that isn't either lies within HIT_NEAR of the audio's, 16 on the
//        side of that one (or above), 17-24 its distance in unary (by the side)
//   hid  the same, where the WAV is decoded (hit's before format 132)
//   smp  a sample's index otherwise: its magnitude, the length (the bits it takes) as a tree and
//        the bits below the top (2-108: model_core.inc's code_len()), the rest in the mantissa
//        plane; 109 the sign
//   smd  the same, where the WAV is decoded (smp's before format 132)
//   smn  the same, a channel the WAV doesn't bind: its residual from the fit of its decoded
//        values (smp's or smd's before format 159); since format 160 nl the fit's value against
//        the residuals' spread in half doublings (0-15: 2^-4 to 2^3.5), pk whether the nearest
//        earlier channel has no values in the subband, and each decision with an outside
//        prediction (model_smp.inc's code_index_nw()); since format 162 also such a channel's
//        indexes the fit doesn't serve, about its value shrunk by its gain where the RMS rule has
//        held: nr 0, nl that centre against the spread the scale factor says, ql that spread's;
//        since format 163 where the stream's parts have kept to a cell of their own too, and at
//        ABITS 1 and 2 where their peaks have reached the top index (FFmpeg's encodes), ql then
//        the spread of the parts' mean square at that ABITS; since format 164 where the louder
//        8's rule has held
//   vqr  a rank (model_smp.inc's code_rank()): 13-24 its bucket (0; 1; 2-3; 4-7; ...) in unary,
//        25-63 the bits below the bucket's top, by the bucket and their place (the first two;
//        the rest)
//   vqp  the same (the ADPCM predictors' ranks, vqr's before format 116)
//   vpd  the same, where the WAV is decoded (vqp's before format 132), and from format 161 to 166
//        a channel's the WAV doesn't bind, by the LPC of its subband's decoded values
//   vpn  the same, a channel's the WAV doesn't bind (vqp's or vpd's before format 167)
//   raw  a byte's bits, by their place in its binary tree (1-255)
enum { HN_SAME = TC_NODE, HN_SAME2, HN_BIT, HN_SIGN, HN_N };
enum { SN_SAME = TC_NODE, SN_SAMEP, SN_BIT, SN_IX, SN_IXPOS = SN_IX + 16, SN_SIGN = SN_IXPOS + 16, SN_N };
enum { AN_SAME = TC_NODE, AN_BELOW, AN_SIGN, AN_N };
enum { CN_HIT = TC_NODE, CN_SAME, CN_SIGN, CN_N };
constexpr int LEN_NODES = 32;  // a length's tree: its nodes by the bits so far (1-31)
constexpr int LEN_TOP = 2;     // and the bits below the top one that follow it, by the length and the bits before them
constexpr int LEN_MAX = 24;    // (lengths 0-24)
constexpr int LEN_TOPN = ((1 << LEN_TOP) - 1) * (LEN_MAX + 1);
enum { QN_LEN = 2, QN_SIGN = QN_LEN + LEN_NODES + LEN_TOPN, QN_N };  // (0-1 unused: hit has those decisions)
static_assert(QN_N == 110, "QN_SLOT's nodes");
// (a row's counters in this order: the nodes a value most often meets first, its length tree's root, the sign, the
// tree's next levels and the commonest mantissa nodes, in one or two cache lines; then the rest)
static constexpr unsigned char QN_SLOT[QN_N] = {29, 30, 31, 0, 2, 3, 4, 5, 6, 7, 15, 16, 17, 18, 19, 20, 21, 22, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 8, 54, 55, 9, 10, 11, 12, 13, 14, 23, 24, 25, 26, 27, 28, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 1};
constexpr int RANK_BITS = 12;  // (a rank: 0 to 2^12 - 1, the ADPCM code book's)
enum { VN_BKT = TC_NODE, VN_BIT = VN_BKT + RANK_BITS, VN_N = VN_BIT + 3 * (RANK_BITS + 1) };
// what vqr ranks (kd): an ADPCM predictor's block (anal.inc's pvq_block_dist()), an HF VQ vector's
// group, the vector in its group, the ADPCM predictor in its block
enum { VK_PVQ, VK_HFG, VK_HFV, VK_PVE, VK_N };
constexpr int M_hdr_ND = HN_N, M_hdr_MND = TC_MNODE, M_hdr_NG = NHF;
constexpr int M_sid_ND = SN_N, M_sid_MND = TC_MNODE, M_sid_NG = SF_N;
constexpr int M_sdd_ND = SN_N, M_sdd_MND = TC_MNODE, M_sdd_NG = SF_N;
constexpr int M_sdn_ND = SN_N, M_sdn_MND = TC_MNODE, M_sdn_NG = SF_N;
constexpr int M_jsc_ND = HN_N, M_jsc_MND = TC_MNODE, M_jsc_NG = SF_N;
constexpr int M_abt_ND = AN_N, M_abt_MND = TC_MNODE, M_abt_NG = 32;
constexpr int M_abd_ND = AN_N, M_abd_MND = TC_MNODE, M_abd_NG = 32;
constexpr int M_abn_ND = AN_N, M_abn_MND = TC_MNODE, M_abn_NG = 32;
constexpr int M_scl_ND = CN_N, M_scl_MND = TC_MNODE, M_scl_NG = 4;
constexpr int M_scd_ND = CN_N, M_scd_MND = TC_MNODE, M_scd_NG = 4;
constexpr int M_scn_ND = CN_N, M_scn_MND = TC_MNODE, M_scn_NG = 4;
constexpr int HIT_NEAR = 4;  // (an index neither the audio's nor alt, within this of the audio's: its distance from it)
enum { HT_HIT = TC_NODE, HT_ALT, HT_NEAR, HT_SIDE, HT_DIST, HT_N = HT_DIST + 2 * HIT_NEAR };
constexpr int M_hit_ND = HT_N, M_hit_MND = 1, M_hit_NG = 1;
constexpr int M_hid_ND = HT_N, M_hid_MND = 1, M_hid_NG = 1;
constexpr int M_smp_ND = QN_N, M_smp_MND = TC_MNODE, M_smp_NG = 1;
constexpr int M_smd_ND = QN_N, M_smd_MND = TC_MNODE, M_smd_NG = 1;
constexpr int M_smn_ND = QN_N, M_smn_MND = TC_MNODE, M_smn_NG = 1;
constexpr int M_vqr_ND = VN_N, M_vqr_MND = 1, M_vqr_NG = 1;
constexpr int M_vqp_ND = VN_N, M_vqp_MND = 1, M_vqp_NG = 1;
constexpr int M_vpd_ND = VN_N, M_vpd_MND = 1, M_vpd_NG = 1;
constexpr int M_vpn_ND = VN_N, M_vpn_MND = 1, M_vpn_NG = 1;
constexpr int M_raw_ND = BYTE_VALUES, M_raw_MND = 1, M_raw_NG = 1;

// Each family's variables, X(name) each, as M_<family>_v has them: what the model fills and the
// family's IDX/l<L>/<family>.idx reads. (Names of one letter are the index builders'.) "Last" is
// the subband's in the subframe before (the frame before's, mostly). A value as a variable is 0 for
// none, else 1 + it (capped); a difference -4..4 is 0-8 (9 none).
//
// hdr: fld the field, lv its last value at the same place in the frame (0 none, else 1 + it, to
//      63), l2 the value before that (0 none, 1 the same as the last, 2 another), pos the place
//      (the field's how many-th in the frame, to 31), st whether the field coded before it kept its
//      last value (0 none, 1 kept, 2 changed), nch how many fields changed so far (to 3)
// sid: fld (SF_*), cc the channel (0 the first, 1 the next two, 2 the others), bd the subband, lv
//      its last value (0 none, else 1 + it, to 63), pq the value of the place before in the subframe
//      (the subband below's; LFE: the sample before), st whether that one kept its last value
//      (SF_TMSR since format 218: 3 + how near the transient rule's energy ratios came to its T,
//      0-5, model_smp.inc's er_guess(), + 6 where the rule has a transient, + 12 where the transient
//      search has one; an unbound channel's TMODE since format 219: 3-9 by how the most energy its
//      first scale factor allows the subframe's first subsubframe compares with the rule's T times
//      that of the subband's last 8 decoded values, 10 no first scale factor, 11 predicted, 12 above
//      subband 19, model.inc), ac the audio's subband's lag-1 autocorrelation over the subframe
//      (0-7, as -1..1; 8 none; since format 161 a channel's the WAV doesn't bind, PMODE's, of its
//      subband's last 64 decoded values; a lossless WAV's TMODE: the transient's class,
//      model_smp.inc's tmode_rule() as whether the encoders take one makes it, model.inc), ab the
//      subband's ABITS where coded before (1 + it; 0 none; PMODE: the gain of the subband's LPC, in
//      quarters of halvings, to 27; an unbound channel's, of those 64 values'), ec how its energy
//      changes over the subframe's subsubframes (0-8, 9 none; PMODE: model_smp.inc's pmode_gain();
//      an unbound channel's, that gain less 2, 0-8), tr (PMODE, TMODE) how its energy rises against
//      where the encoders seen take a transient, and make no prediction (model_smp.inc's pm_rise():
//      0-5; a decoded WAV's TMODE where the transient search's is taken, SF_TMSR: 6 + 4 the subband
//      below's TMODE + the channel before's, each 0 not coded, 1 none, 2 the search's, 3 another,
//      model.inc; 0 for the other fields); SF_TMSR's lv is 1 + the transient search's TMODE, its pq
//      1 + the transient rule's (since format 217: model_smp.inc's er_guess(); formats 211-216 the
//      subsubframe after the largest rise), its ac the search's sureness, and where it finds none
//      (7) and the rule has one, 4-6: how far apart the RMS rule's scale factors of the parts before
//      it and from it on lie (0, 1, more; since format 217); and since format 237 SF_TMSR's sa and
//      sb, how many of the channel's other subbands in the subframe the transient search finds a
//      transient in, above it and below it (1-7: none, 1, 2, 3-4, 5-8, 9-16, more), sp how likely
//      the transient rule has a transient in the values the decode's may have been, their
//      quantization's errors uniform (model_smp.inc's noise_rule(): 1-10, under 0.001, 0.01, 0.05,
//      0.15, 0.35, 0.65, 0.85, 0.95, 0.99, more), sk where the likeliest TMODE lies (1 the rule's,
//      2 none, 3 another); since format 239 an unbound channel's TMODE's sa (sdn's) how its first
//      scale factor came out against sfl's fit's value, v - mu (1 none, 2-9: under -2, -1, -1/2, 0,
//      1/2, 1, 2, more); 0 each for the other fields
// abt: bd, cc, la the last ABITS (1 + it, 0 none), lb the subband below's in the subframe (1 + it,
//      0 none), es the audio's energy in the subband as a scale factor index (the RMS rule's; 1 +
//      it, 0 none), de its change from the last (0-8, 9 none), ls the last scale factor less the
//      last prediction (0-8, 9 none), pm whether the subband predicts (ADPCM), st how the subband
//      below's ABITS changed from its last (0-8, 9 none), nb the energy less its neighbours'
//      larger, in halves of scale factor steps (-4..4 as 0-8, 9 none), mx the loudest subband's in
//      the channel less it, in 4 steps (0-15, 16 none), sn the first guess (1 + it, 0 none): the
//      bit allocation search's (sc), else the staircase's (sm), else the ABITS the subband had the
//      last time it had this energy, in any channel (the one seen); since format 161 a channel's
//      the WAV doesn't bind, where there is none, its last moved toward the subband's ABITS' running
//      mean (model.inc); since format 165 such a channel's es its first scale factor (1 + it), coded
//      before its ABITS, and sn the ABITS seen at it where those have missed less than the guess as
//      before, sm and sx then as model.inc says, sd whether sn is the last one
//      (0 none, 1 it is, 2 not), nn the ABITS seen at the energies either side less the one seen
//      (below's, -1..1 as 0-2 or 3 none, times 4, plus above's; 15 none; 14: that is the nearest
//      energy's, none having been seen at this one), sc where sn is the bit allocation search's
//      ABITS (a decoded WAV's), how sure it is: 1 + 2 times the log2 of its margin over the next
//      pair (to 6) + 1 where it is the first guess without the search (0 none), eq where in its
//      scale factor's bucket the energy lies, in quarters (0-3, 4 none: the encoder's thresholds
//      fall inside the buckets, so where the ABITS seen at the energy above or below differs, its
//      side's quarter makes the change likelier), sm where sn is the staircase's (model_smp.inc's
//      level_guess()), how near the energy lies to where its guess changes and on which side
//      (level_margin(): 0 none, 1-8 below, 9-16 above, by 0, 1, 2-3, 4-7, 8-15, 16-31, 32-63, more
//      128ths of a doubling), bg where sm isn't 0, the core's: the bits its subframe's samples may
//      still take (model_smp.inc's ab_budget()) toward that side's edge, in steps of the subband's
//      bits there (1 two or more, 2 one to two, 3 a half to one, 4 within a half, 5-7 the same away
//      from it; 0 none: the encoders fill their frames, so where the staircases would leave bits,
//      an ABITS near its upper edge rises, and where they would take too many, one near its lower
//      edge falls), ag where sn is the staircase's or the allocation table's, what the other one
//      says (0 none, 1 the same, 2 the ABITS across sn's nearer edge, 3 another; 4 none since
//      format 63, once a transient's guess at its other mean square); where sn is the bit
//      allocation search's, what the staircase's or table's
//      guess says (0 none, 1 the same, 2 the last ABITS, 3 another); since format 216 a decoded
//      WAV's where sn is the staircase's and the search has one, what the search says (1 the
//      same, 2 the second guess, 3 above, 4 below), sx where sn is the
//      allocation table's, how it stands against the levels at which the table makes all of the
//      subframe's ABITS so far, in quarters of a 128th (model_smp.inc's ap_strad(): 1 they all make
//      sn; else by the share of them that makes another ABITS, 2 under a tenth, 3 under half, 4
//      under nine tenths, 5 more; 0 none or they don't bound the level)
// scl: kd (0 a subband's first scale factor, 1 its second, after its transient, 2 a high-frequency
//      VQ subband's, 3 the LFE's), ab its ABITS (1 + it, 0 none; since format 165 a channel's the WAV
//      doesn't bind, its first, coded before them, the last ones), pm whether it predicts, pk whether the audio
//      predicts the scale factor (since format 161 a channel's the WAV doesn't bind, too where its
//      last moves toward the subband's running mean: model_smp.inc's code_scale()), pn how near
//      its RMS lies to the midpoint between two (0-7), lp
//      the last scale factor less the last prediction (0-8, 9 none), hm whether the channel's
//      scale factor before was the prediction (0 none, 1 it was, 2 not), bd the subband, dp
//      where the run of the prediction's value in the table ends (anal.inc's sf_run(): 0 none, 1, 2
//      an entry below, above, 3 both ways, 4, 5 two entries, 6, 7 three or more), cc the
//      channel's class (`s.2.dts`'s encoder puts its fronts' and surrounds' top subband 1-4 entries
//      above the RMS rule's a third and a quarter of the time, its centre's 5%), nb the audio's
//      energy in the subband below less this one's, in halves of scale factor steps (-4..4 as
//      0-8, 9 none; the more the band below's, the likelier that; a lossless WAV's top subbands',
//      31 and 30, VQ: subband 0's or 1's power over their own, in doublings less 24, halved, 0-8;
//      since format 161 a channel's the WAV doesn't bind, how far the subband's scale factors'
//      running mean lies from the last one, rounded, -4..4 as 0-8),
//      pl a lossless WAV's RMS's nearness to the boundary as the encoder's arithmetic errs, in
//      doublings (model_smp.inc's scale_near_lev(): 0-14, 15 none; pn's, outside the VQ subbands);
//      since format 198, where the scale factor search's rule is taken and the search is unsure,
//      its best taken 14, 13, 12 by its band of sureness (2-4, 1.25-2, under 1.25 times the
//      next's error), the RMS rule's taken where the two differ 11, 10, 9, where they don't 8, 7, 6;
//      since format 201 a VQ subband's unsure one, 5 or 4 by those bands, and under 1.25 times, 3
//      where the second nearest lies above it, 2 below; since format 237 gq, where the search is
//      unsure, the RMS of the values less the WAV's rounding noise over the guess's scale factor:
//      outside the VQ subbands (pl 6-14) in eighth octaves, 1 under 1/2, 2-17 to 2, 18 more; a VQ
//      subband's (pl 2-5) in quarter octaves, 19 under 1/16, 20-37 to 2^(1/2), 38 more
//      (model_smp.inc's sf_gq()); 0 else; since format 238 bq, there (pl 2-14), a first scale
//      factor's, the channel's scale factor of the subband below this subframe less the guess
//      (-3..3 as 1-7; 0 none)
// smp: ab ABITS (1-26; 27 an LFE sample's), hw the code (1 Huffman, 2 plain, 3 block codes), pk whether the audio
//      predicts the index, nr how near the rounding boundary its value lies, as log2 of its
//      distance in steps (0-15: 2^-17 or nearer to 2^-2 or farther), nl the same in the channel's
//      loudest subband's RMS (0-15: 2^-28 to 2^-13; from format 139 an LFE value's how many of its
//      24 predictions make its index, weighed by how often each has been the value, 0-15), ql the
//      length of the audio's index (0-21), hm how many of the
//      subband's last 8 indexes weren't the audio's (to 3), pm whether the subband predicts, bd the
//      subband, m1, m2 the lengths of the two indexes before in the subband (22 none), sq the sign
//      of the audio's index (0 none or 0, 1 +, 2 -), s1 that of the index before; since format
//      225 smn's (0 elsewhere): bu the budget's state (0 none, 1 the last value of its 8 or part,
//      2-6 one to five before it, 7 six or more), bk its kind (1 the louder 8's rule, 2 the part's
//      cell, 3 the peak rule's, the part's peak short of the cell, 4 reached), bp its
//      pressure (what the rest may take over what they would at the cell's middle: 0 none or the
//      peak rule's, 1-7 under 1/4, 1/2, 0.8, 1.25, 2, 4, more), bq the peak rule's, how likely the
//      part then reaches its peak (0 none, 1-7 under 0.1, 0.25, 0.5, 0.75, 0.9, 0.97, more), jp the
//      sample's place in its 8, wn how many values the subband has had (their bits, to 8), tr which
//      side of the subband's transient (0 none, 1 before, 2 after), qd whether the subframe's step
//      change rescaled the spreads, and which way (0 no, 1 smaller, 2 bigger), xp the extension pass, cv
//      the channel's place in the pass (to 7), vi the residual's spread's square against its base's
//      (0-7 under 0.8, 1.1, 1.5, 2, 3, 5, 9, more), rs the sign of the subband's last residual from
//      the fit's value and cs that of the channel before's fit error of the sample, past a quarter
//      of a step (0 none, 1 the fit's side, 2 the other); since format 234 zp the path that codes the
//      sample (0 the fit's, 1 the z path's: code_index_nw()'s)
// hit: pm 0 a subband sample, 1 one of an ADPCM subband, 2 an LFE sample; nr, nl, ab, ql, hm as
//      smp's
// vqr: kd what is ranked (VK_*), cc, bd, mg how far the best candidate beats the next (0 within
//      1/256, 1 within 1/128 ... 11 by 4 times or more, 12 by all), gn the prediction gain of the subband's LPC in halvings
//      (VK_PVQ: 0-15) or its scale factor / 8 (0-15; a lossless WAV's top subbands', 31 and 30,
//      VQ: subband 0's or 1's power over their own, in doublings less 26, halved, model_smp.inc's
//      cpl_leak()), lh the subband's last rank of the kind (0 none, 1 the best, 2 another), ml a
//      lossless WAV's HF VQ group's or vector's margin against the channel's level times the scale
//      factor, in doublings from 2^-25 (the groups' scores' from 2^-6; 0-13, 14 the best exact,
//      15 none), nc a lossless WAV's HF VQ group's or vector's candidates but the nearest within
//      2^-18 of ml's unit of it (0, 1, 2, 3-4, 5-8, more: 0-5; 6 none), gr past a miss's first bucket t (the
//      rank 2^t or more?), how far the next bucket's first candidate (2^t) lies from the best against
//      this one's (2^(t-1)), in doublings (0 within 2 times, 6 by 64 or more; 7 none: the first
//      bucket, the bits below a bucket's top, no candidate 2^t), mq a lossless WAV's HF VQ group's
//      or vector's Monte Carlo posterior's (model_smp.inc's hf_mc()) likeliest candidate's
//      probability (0 none; 1-8 below 0.3, 0.45, 0.6, 0.75, 0.9, 0.97, 0.995, else)
// raw: c1, c2 the bytes before, code what the bytes are (0 between frames, 1 a frame kept as bytes,
//      2 the bits after the subframes, 3 those before the XCH extension), at the byte's place
//      (tc_qlog; the tail's and the gap's from their end), cl
//      the byte at the place in the last field of the kind (0 none, else 1 + it)
#define M_hdr_VARS(X) X(fld) X(lv) X(l2) X(pos) X(st) X(nch)
#define M_sid_VARS(X) X(fld) X(cc) X(bd) X(lv) X(pq) X(st) X(ac) X(ab) X(ec) X(tr) X(sa) X(sb) X(sp) X(sk)
#define M_sdd_VARS(X) M_sid_VARS(X)  // (sid's, where the WAV is decoded: the model's dw_rule())
#define M_sdn_VARS(X) M_sid_VARS(X)  // (sid's, a channel the WAV doesn't bind)
#define M_jsc_VARS(X) M_sid_VARS(X)  // (sid's, fld SF_JSCALE)
#define M_abt_VARS(X) X(bd) X(cc) X(la) X(lb) X(es) X(de) X(ls) X(pm) X(st) X(nb) X(mx) X(sn) X(sd) X(nn) X(sc) X(eq) X(sm) X(bg) X(ag) X(sx)
#define M_abn_VARS(X) M_abt_VARS(X)  // (abt's, a channel the WAV doesn't bind)
#define M_abd_VARS(X) M_abt_VARS(X)  // (abt's, where the scale factor or the bit allocation search shows the WAV decoded)
#define M_scl_VARS(X) X(kd) X(ab) X(pm) X(pk) X(pn) X(lp) X(hm) X(bd) X(dp) X(cc) X(nb) X(pl) X(gq) X(bq)
#define M_scn_VARS(X) M_scl_VARS(X)  // (scl's, a channel the WAV doesn't bind)
#define M_scd_VARS(X) M_scl_VARS(X)  // (scl's, where the scale factor search shows the WAV decoded)
#define M_hit_VARS(X) X(pm) X(nr) X(nl) X(ab) X(ql) X(hm) X(lk) X(lj)
#define M_hid_VARS(X) M_hit_VARS(X)  // (hit's, where the WAV is decoded)
#define M_smp_VARS(X) X(ab) X(hw) X(pk) X(nr) X(nl) X(ql) X(hm) X(pm) X(bd) X(m1) X(m2) X(sq) X(s1) X(bu) X(jp) X(wn) \
  X(tr) X(vi) X(qd) X(xp) X(cv) X(bk) X(bp) X(bq) X(rs) X(cs) X(zp)
#define M_smd_VARS(X) M_smp_VARS(X)  // (smp's, where the WAV is decoded)
#define M_smn_VARS(X) M_smp_VARS(X)  // (smp's, a channel the WAV doesn't bind)
#define M_vqr_VARS(X) X(kd) X(cc) X(bd) X(mg) X(gn) X(lh) X(ml) X(nc) X(gr) X(mq)
#define M_vqp_VARS(X) M_vqr_VARS(X)  // (vqr's, kd VK_PVQ and VK_PVE)
#define M_vpd_VARS(X) M_vqr_VARS(X)  // (the same, where the WAV is decoded)
#define M_vpn_VARS(X) M_vqr_VARS(X)  // (the same, a channel the WAV doesn't bind)
#define M_raw_VARS(X) X(c1) X(c2) X(code) X(at) X(cl)

// the variables as the model gives them to a family
#define M_FIELD(f) int f;
#define M_STRUCT(F) struct M_##F##_v { M_##F##_VARS(M_FIELD) };
DTSD_FAMS(M_STRUCT)
#undef M_STRUCT
#undef M_FIELD

// a family's variables as the locals of its index builder (IDX/l<L>/family.inc)
#define M_LOCAL(f) \
  int f = D.f;     \
  (void)f;
