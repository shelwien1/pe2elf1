// pjpg's families and their variables (included by pjpg.inc, inside
// namespace pj).
//
// PJ_FAMS lists the stock-shape families (fam.inc's tc_fam, template
// IDX/l3/family.inc); PJ_VFAMS the value-shape ones (jfam.inc's jv_fam,
// template IDX/l3v/family.inc). mk.sh reads both lines.
//
// A family's variables, X(name, needs) each, as H_<family>_v has them; every
// value is 0 or more.

#define PJ_FAMS(X) X(nz) X(ne) X(sd) X(bin) X(ctl)
#define PJ_VFAMS(X) X(ac) X(ed) X(dc) X(ls) X(ah) X(eh) X(dh)
// of them, those mapped as the run starts; the other sets (version 15),
// mapped when a plane first runs its trial (jmodel.inc's code_planes); and
// the lossless one, mapped when the first lossless image starts (code_ll)
#define PJ_VMAIN(X) X(ac) X(ed) X(dc)
#define PJ_VALT(X) X(ah) X(eh) X(dh)
#define PJ_VLL(X) X(ls)
// whose SSEs' trained start (prior.inc's ja_FAM) a value family's take: its
// own; the other sets' (version 154) the main set's, whose SSEs' contexts
// (Index a0 and a1 of IDX/l3v/*.idx) they have too
#define PJ_SSE_ac ac
#define PJ_SSE_ed ed
#define PJ_SSE_dc dc
#define PJ_SSE_ls ls
#define PJ_SSE_ah ac
#define PJ_SSE_eh ed
#define PJ_SSE_dh dc

// decision nodes per context: the counts' binary trees (6 bits, 3 bits; the
// 7x7 count's first questions 64-68, version 134), the side information's
// decisions, a byte's tree, ctl's code() nodes
constexpr int H_nz_ND = 72, H_nz_MND = 1, H_nz_NG = 1;
constexpr int H_ne_ND = 8, H_ne_MND = 1, H_ne_NG = 1;
constexpr int H_sd_ND = 2, H_sd_MND = 1, H_sd_NG = 1;
constexpr int H_bin_ND = 256, H_bin_MND = 1, H_bin_NG = 1;
constexpr int H_ctl_ND = TC_NODE, H_ctl_MND = TC_MNODE, H_ctl_NG = 1;
// the value families: 16 decision slots (jfam.inc)
constexpr int H_ac_ND = 16, H_ed_ND = 16, H_dc_ND = 16, H_ls_ND = 16, H_ah_ND = 16, H_eh_ND = 16, H_dh_ND = 16;

//   nz: the 7x7 count. pred its prediction (0-49), nza nzl the neighbours'
//       (to 31), lnz the luma blocks' (chroma; 0-49), lact their activity
//       class, cls 0 luma 1 chroma, ha hl hb neighbours above, left, both,
//       nal nar above-left's and above-right's counts, npr spr the fits'
//       expected nonzeros and their sum's class
#define H_nz_VARS(X) \
  X(pred, 0) X(nza, 0) X(nzl, 0) X(lnz, 0) X(lact, 0) X(cls, 0) X(ha, 0) X(hl, 0) X(hb, 0) X(nal, 0) X(nar, 0) \
  X(npr, 0) X(spr, 0)
//   ne: an edge's count. edge 0 row 1 column, cls, nz the 7x7 count, nbc the
//       neighbour's count on that edge, hn the neighbour exists, npred spred
//       the predictions' expected nonzeros and their sum's class, nzt the
//       first edge's count (0 on edge 0), act the block's activity class;
//       from version 67 (0 before) r1 the interior's row or column beside
//       the edge's count, sbc the block to the side's count on that edge,
//       xcc a chroma edge's the other component's (Cr's Cb's, Cb's the
//       luma's at this resolution of two steps or more); br r1, from
//       version 68 the interior's extent along the edge in the two rows or
//       columns beside it (the place of the farthest nonzero, 0 none), ixl
//       that in all of the interior (0 before)
#define H_ne_VARS(X) \
  X(edge, 0) X(cls, 0) X(nz, 0) X(nbc, 0) X(hn, 0) X(npred, 0) X(spred, 0) X(nzt, 0) X(act, 0) X(r1, 0) X(sbc, 0) \
  X(xcc, 0) X(br, 0) X(ixl, 0)
//   sd: side information. kind 0 padding flag, 1 a padding bit, 2 an end of
//       band, 3 a tail flag; aux the padding's bit count, or libjpeg's rule;
//       hist the last two decisions of the kind; sk the scan kind (0-4)
#define H_sd_VARS(X) X(kind, 0) X(aux, 0) X(hist, 0) X(sk, 0)
//   bin: c1 the byte before, c2 the two before, c3, c4, c6 three, four and
//        six (hashed to 16 bits), pos the place mod 4, b2 and b4 the bytes 2
//        and 4 before, mb and ml the match model's, sect the segment class,
//        wd the word that ends here (letters and digits, case folded;
//        hashed to 16 bits, 0 after any other byte), c5 five (hashed), col
//        the column (bytes since the last newline, to 255) and ab the byte
//        above (in the line before at that column; 0 past its end), lc the
//        line's first byte other than a space or tab (0 before it), w2 the
//        word before and this one (hashed to 16 bits), nd the distinct byte
//        values among the last 64 bytes, by 4 (0-16: noise is high)
#define H_bin_VARS(X)                                                                                           \
  X(c1, 0) X(c2, 0) X(c3, 0) X(c4, 0) X(pos, 0) X(b2, 0) X(b4, 0) X(mb, 0) X(ml, 0) X(sect, 0) X(c6, 0) X(wd, 0) \
  X(c5, 0) X(col, 0) X(ab, 0) X(lc, 0) X(w2, 0) X(nd, 0)
//   ctl: fld the value (kCtl*), p1 the last of it (class)
#define H_ctl_VARS(X) X(fld, 0) X(p1, 0)

//   ac: an interior coefficient (PLAN.md 8.2); from version 68 (0 before)
//       orb the block's orientation so far: 0 the magnitudes coded on this
//       position's side of the diagonal more than twice those on the other
//       side, 1 less than half, 2 neither (or on the diagonal, or none);
//       from version 70 (0 before) sur the block's surprise so far, its
//       errors against those expected: 0 too few yet, 1 below 13/16 of
//       them, 2 below twice, 3 more (in ed and dc too); from version 78
//       tm 1 where the plane takes a kept part's blocks as context (JPlane::
//       prev), else 0: the first field of the mixers' contexts m0 to m2 (in
//       ed and dc too), whose rows of 1 are learnt apart (ptab.inc)
#define H_ac_VARS(X)                                                                                                 \
  X(j, 0) X(kz, 0) X(cls, 0) X(left, 0) X(nz, 0) X(nzd, 0) X(wavg, 0) X(c1, 0) X(c8, 0) X(s1, 0) X(s8, 0) X(s9, 0) \
  X(sa, 0) X(sl, 0) X(sal, 0) X(pls, 0) X(plr, 0) X(lsc, 0) X(act, 0) X(run, 0) X(lrem, 0) X(lrun, 0) X(xpx, 0)    \
  X(xleft, 0) X(lta, 0) X(ltl, 0) X(lleft, 0) X(xpc, 0) X(xpr, 0) X(aa, 0) X(al, 0) X(pc, 0) X(lnz, 0) X(nb, 0)    \
  X(cc, 0) X(orb, 0) X(sur, 0) X(tm, 0)
//   ed: an edge coefficient (PLAN.md 8.3); from version 68 (0 before) e2d
//       the interior's extent along the edge in the two rows or columns
//       beside it less this place, -3..3, plus 3; from version 156 (0
//       before) ls2 three times the log2 of the error that the bank expects
//       of it, and bpb its prediction by the bank (q_pb())
#define H_ed_VARS(X)                                                                                              \
  X(ei, 0) X(edge, 0) X(cls, 0) X(left, 0) X(cnt, 0) X(pbl, 0) X(pbr, 0) X(pbq, 0) X(p1, 0) X(p2, 0) X(pn, 0)    \
  X(ps, 0) X(r1, 0) X(r2, 0) X(conf, 0) X(lconf, 0) X(inn, 0) X(sin, 0) X(svn, 0) X(nz, 0) X(act, 0) X(an, 0)   \
  X(lpbl, 0) X(lact, 0) X(xpx, 0) X(xpbl, 0) X(e2d, 0) X(sur, 0) X(tm, 0) X(ls2, 0) X(bpb, 0)
//   dc: a DC residual (PLAN.md 8.4); from version 69 (0 before) gla which
//       side of the prediction the DCs above and to the left are (4 times
//       above's and left's: 1 below by more than half a step, 2 above, 3
//       neither, 0 no block), gl2 the same with the predictions' spread for
//       the half step, gd2 that of the DCs above left and above right
#define H_dc_VARS(X)                                                                                             \
  X(cls, 0) X(spread, 0) X(conf, 0) X(nav, 0) X(ctxr, 0) X(sra, 0) X(srl, 0) X(nz, 0) X(nze, 0) X(act, 0)      \
  X(xlact, 0) X(frac, 0) X(d0, 0) X(d1, 0) X(d2, 0) X(d3, 0) X(d4, 0) X(aal, 0) X(gla, 0) X(gl2, 0) X(gd2, 0) \
  X(sur, 0) X(tm, 0)
//   ls: a lossless image's sample, its residual (PLAN.md 16). cls the
//       colour (the place in the mosaic's period, from the group's first
//       component), par the row's parity and half, conf the blend's
//       expected error, spread the predictions', ctxr the residuals left
//       and above, sra srl them signed, aal those above left and above
//       right, act the gradients around, lvl the prediction's level, frac
//       its eighths, d0-d4 five predictions against it (W, N, W+N-NW, MED,
//       the slower fit), xr the residual of the sample before in the
//       mosaic (another component's), gdir the gradients' direction, qa
//       qb qc (version 72) JPEG-LS's gradients' classes (NE - N, N - NW,
//       NW - W, each 0..8 with 4 for 0; a near-lossless JPEG-LS image's
//       the sign folded, as its residual is: qa 0..4); xa xb xc (version
//       74) the same of the differences from the component before at the
//       pixel, a colour image's component coded on them (else qa qb qc)
#define H_ls_VARS(X)                                                                                            \
  X(cls, 0) X(par, 0) X(conf, 0) X(spread, 0) X(ctxr, 0) X(sra, 0) X(srl, 0) X(aal, 0) X(act, 0) X(lvl, 0)     \
  X(frac, 0) X(d0, 0) X(d1, 0) X(d2, 0) X(d3, 0) X(d4, 0) X(xr, 0) X(gdir, 0) X(qa, 0) X(qb, 0) X(qc, 0)      \
  X(xa, 0) X(xb, 0) X(xc, 0)

// the variables as the model gives them to a family
#define H_FIELD(f, needs) int f;
#define H_STRUCT(F) struct H_##F##_v { H_##F##_VARS(H_FIELD) };
PJ_FAMS(H_STRUCT)
H_STRUCT(ac) H_STRUCT(ed) H_STRUCT(dc) H_STRUCT(ls)
#undef H_STRUCT
#undef H_FIELD
//   ah, eh, dh: ac's, ed's and dc's other context sets, komla-jpeg -3's
//   (version 15: a large plane takes the set that codes its first rows in
//   fewer bits, JModel::code_planes() and vpair()), with their variables
#define H_ah_VARS H_ac_VARS
#define H_eh_VARS H_ed_VARS
#define H_dh_VARS H_dc_VARS
typedef H_ac_v H_ah_v;
typedef H_ed_v H_eh_v;
typedef H_dc_v H_dh_v;

#ifndef LL_START
#define LL_START 7
#endif
// how a family's value() binarizes (jv_fam::value()): m the mantissa bits
// its full model codes, from the top, those below by an adaptive
// probability of their exponent and place alone; s (0: none) where its
// exponent starts, the first decision "|value| >= 2^e0" with e0 the
// predictor's mean error's top bit less s (0 at least); par 0: without
// the parametric model's inputs (-DLL_PARAM=0 for ls: 0.6 % larger). For a
// lossless image's residuals, whose low bits are noise, and many, and
// rarely small. (dc 1: a DC's, whose histogram, version 84, is of its
// values, jv_fam::hset_dc())
#ifndef LL_PARAM
#define LL_PARAM 1
#endif
template <class V>
struct jv_full {
  static constexpr int m = 16, s = 0, par = 1, dc = 0;
  static constexpr bool zx = false, tm = true;
};
template <>
struct jv_full<H_ls_v> {
  static constexpr int m = 2, s = LL_START, par = LL_PARAM, dc = 0;
  static constexpr bool zx = false, tm = false;
};
template <>
struct jv_full<H_ac_v> {
  static constexpr int m = 16, s = 0, par = 1, dc = 0;
  static constexpr bool zx = true, tm = true;
};
template <>
struct jv_full<H_dc_v> {
  static constexpr int m = 16, s = 0, par = 1, dc = 1;
  static constexpr bool zx = true, tm = true;
};
template <>
struct jv_full<H_ed_v> {
  static constexpr int m = 16, s = 0, par = 1, dc = 0;
  static constexpr bool zx = true, tm = true;
};

// a family's variables as the locals of its index builder (family.inc)
#define H_LOCAL(f, needs) \
  int f = D.f;            \
  (void)f;
