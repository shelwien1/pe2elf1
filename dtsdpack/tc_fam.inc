// tc_fam.inc -- fam.inc's tc_fam: a family of a level.

//  A family of a level: C is its configuration class (famcfg.inc), whose
//  constants (the shape, the rates, which indices are hashed) shape the
//  code here and, in the shipping build, are folded into it
//  A table's rows by context and node, made where a stream first codes
//  each: a context's nodes' rows (a block of ND, each 1 + the row, 0 none)
//  where the context is first selected, a node's row the next one free
//  where it is first coded. The same model as the direct rows (each row
//  zeroed, until coded, and its own), on fewer pages: those of the rows a
//  short stream codes, in order, rather than all those its contexts' rows
//  lie on (an APM's row is its buckets, up to 504 bytes a node).
struct tc_slots {
  u32 *ctx, *node;  // (a context's block in node: 1 + its start; 0 none)
  sz nctx;
  u32 nblk, nrow;
  void Init() {
    ctx = node = nullptr;
    nctx = 0;
    nblk = nrow = 0;
  }
  void map(sz contexts, int nd) {
    nctx = contexts;
    if(!contexts)
      return;
    ctx = (u32 *)tc_map(contexts * sizeof(u32), "a model table's index");
    node = (u32 *)tc_map(contexts * (sz)nd * sizeof(u32), "a model table's index");
  }
  void unmap(int nd) {
    tc_unmap(ctx, nctx * sizeof(u32));
    tc_unmap(node, nctx * (sz)nd * sizeof(u32));
    Init();
  }
  //  (while tc_touch a context's entry touched as written before it is read, and a new block's
  //  ends always: a page's first touch a write)
  INLINE u32 *block(u32 c, int nd) {
    u32 &e = ctx[c];
    if(UNLIKELY(tc_touch))
      CM_TOUCH(&e);
    if(!e) {
      e = 1 + nblk++ * (u32)nd;
      CM_TOUCH(node + (e - 1));
      CM_TOUCH(node + (e - 1) + nd - 1);
    }
    return node + (e - 1);
  }
};

template <int f_DEC, class C> struct tc_fam {
  static constexpr int ENC = (f_DEC == 0);
  static const int NC = C::NC, NIN = C::NIN, ND = C::ND, MND = C::MND;
  static_assert(NC % 2 == 0 && NC >= 2 && NC <= TC_NC_MAX, "tc_fam: an even count of counters, up to 10");
  static_assert(C::NMIX == 1 || C::NMIX == TC_FIN - 2, "tc_fam: one mixer, or three and the final one");
  static_assert(C::NAPM == 0 || C::NAPM == 2, "tc_fam: no APM, or two");
  typedef typename C::Cnt Cnt;  // cm_cnt2, or cm_cnt2s
  Coder<f_DEC> *rc;  // the coder of the run it belongs to
#ifdef DTSD_DUMP
  tc_dump dump_;
#endif
  Cnt *cnt[NC];  // the counters' tables: A-E, H-L, the first NC
  rp<cm_cnt> G, T;  // (tables of their own, each counter by itself)
  cm_apm ap, ap2;                  // (with APMs)
  cm_mix<NIN> mx, mx2, mx3;        // (mx2, mx3: three mixers)
  cm_mix<TC_FIN> mxf;              // (three mixers)
  cm_mix<TC_MIN> mxm;
  int prp;          // an outside prediction of P(0) for the mixers, -1 for none
  const int *prpa;  // or one per node
  //  A magnitude code() expects the value near, -1 none: each decision
  //  then also sees the hint's own decision there while the value agrees
  //  with it so far, or which side of it the value went (hs: HS_*),
  //  through counters of its own by the t index and node (Z; ZM for the
  //  mantissa).
  i64 hint;
  int hs;
  u32 bz;
  Buf<cm_cnt2> Z;
  Buf<cm_cnt> ZM;
  sz cb[NC];  // the rows of the counters' contexts (select())
  //  (and where in its table each row is: made where first selected, each counter's rows in
  //  the order a stream first selects them, rmap 1 + a row's place, 0 none, rnext the places
  //  taken; one mapping for all of them. The same model as the rows by their index, each its
  //  own and zeroed until coded, on fewer pages: a short stream's rows lie spread over its
  //  tables, a page or two each, but fit a tenth of them together; the 7-frame samples'
  //  counters' pages half as many)
  u32 *rmap[NC];
  u32 rnext[NC];
  sz rmap_n;
  u32 *xmap, xnext;  // (since format 234 the final mixer's rows so too, by the x index)
  u32 bm, bw2, bx, bt, bn, bg;
  //  (the s and f contexts' nodes' rows: APM 1, mixer 3 and its counts by
  //  slS, APM 2 by slF; ps and pf the selected contexts' blocks)
  tc_slots slS, slF;
  u32 *ps, *pf;
  //  the counters' limits and targets (bit 0, 1) as 32-bit lanes, two each,
  //  for TC_NC_PAD of them (cn_v: their arrays in this order in memory,
  //  coded at once)
  alignas(32) int cn_lim[2 * TC_NC_PAD], cn_tg[2][2 * TC_NC_PAD];
  bool cn_v;
  //  A decision within 8 of the 12-bit probabilities' ends (1 to 8 of CM_PONE, or as near 1),
  //  coded at the coder's 18 bits (15 until format 103) by how often the family's such decisions
  //  went the unlikely way (cap_f of cap_n, (f + 1/2) / (n + 1), in four bins: at the end, next
  //  to it, 3-4 off, 5-8 off, the last since format 104; halved at 2^16), and no likelier than the
  //  12 bits say: at 1/4096 a decision that is all but sure costs 3.5e-4 bits, and most of a
  //  stream's are (3 MB of `s.2.dts`'s first 418 thousand of the families' 614 thousand, 9 of them
  //  the other way)
  //  (since format 253 by which end too, k + 4 the unlikely value 1's: 12 bytes smaller on the 12 test pieces)
  u32 cap_n[8], cap_f[8];
  //  (decoding, each bin's q, less 2^17, which a bin's 0 counts make: made as the bin changes, not as
  //  the next decision asks, so that its division is off the path from the decision's probability
  //  through the coder to the bit, which the next decision's contexts wait for; the same of fc_r,
  //  each bin's (m + a) 2^16 / (e + a) less 2^16. Coding, nothing waits so: each as it is asked)
  S32 cap_q[8];
  //  And past the cap (format 105; to 255 of 4096 until format 108): the unlikely value's
  //  probability e times how often the family's such decisions went that way against how often
  //  they were expected to, (made + a) / (expected + a), by e's log2 (in halves until format 107,
  //  12 bytes bigger): to 255 of 4096 `s.2.dts`'s core 16 bytes smaller, the short streams 1
  //  bigger, to 511 the short streams 14 bigger and `s.2.dts` 19 smaller still (a of 2, halved at
  //  1024 decisions; at 16 or with a of 1, bigger). Since format 108 every decision so, a table for
  //  each kind of decision (FC_K: a sign's, a value's first node's, its others' through the
  //  mixers, a mantissa's with the hint's, one's without), the correction between the bin's and
  //  the next one's by e's place in the bin (each counting the decision by that weight), a of 2 to
  //  255 of 4096 and 16 past it (8 or 32 bigger), halved at 16384 decisions: the regression set's
  //  short streams 0.15% smaller, `s.2.dts`'s core 0.06% (to 1023 of 4096 alone, a of 2, `s.2.dts`
  //  32 bytes smaller and the short streams 9 bigger; a of 8 past 255 the short ones 17 smaller;
  //  every decision 20 more, the bins' interpolation 26, the kinds' tables 42; the cap's counts by
  //  kind too, the same). Since format 227 eight more, FC_PRP's: the decisions code_index_nw()
  //  codes by their outside prediction alone (pbit()); since format 228 ten (the magnitudes' bits
  //  past LEN_TOP too, by the path), and 16 for smn's decisions there through the mixers, FC_NW's
  //  (bit()'s kind: by the path, and the length's by the level of its tree, to 4, the top bits'
  //  first and second, the sign's), and the bins half an octave (FC_S an octave, and the last's end:
  //  FC_B), a of 1 to 511 of 4096 and 8 past it, halved at 65536 decisions. Since format 253 each
  //  kind's bins by which value is the unlikely one too (a table of a kind's 0s and one of its 1s,
  //  2 FC_K: kind 2 k + the unlikely value), and FC_PRP's and FC_NW's kinds by the scale of
  //  code_index_nw()'s logistic in steps, ns, in FC_NSC classes (under 1/4, 1/2, 1, more: NW_FS)
  //  (the 12 test pieces without their WAVs 7753370 bytes by format 252's build to 7752464, 906
  //  smaller: the unlikely value 518, the cap's ends 12, the scale's classes 376; the corpus's 31
  //  runs without their WAVs, by the unlikely value and the cap's ends alone, 5580 smaller, its 36
  //  WAV runs 55. Against, with those two: the tables by whether the kind's last decision went the
  //  unlikely way too, 193 smaller in all, not 530; the bins a quarter of an octave, 259; the scale's
  //  classes from 1/2 (1/2, 1, 2), 856, from 1/sqrt(8), 889, from 1/sqrt(2), 772, 3 of them (to
  //  1/sqrt(2)), 818, 8 (from 1/sqrt(8) to sqrt(8)), 799; by the ABITS too (1-2, 3-6, more), 835,
  //  not 856; by whether a budget weighs the tails, 863; by the centre's offset, |nc| under 1/4 or
  //  not, 390)
  static constexpr int FC_NSC = 4, FC_DDC = 6;
  enum { FC_SIGN, FC_FIRST, FC_MIX, FC_HINT, FC_PLAIN, FC_DDM, FC_PRP = FC_DDM + 2 * (FC_DDC - 1),
         FC_NW = FC_PRP + 10 * FC_NSC, FC_DD = FC_NW + 16 * FC_NSC, FC_K = FC_DD + (FC_DDC - 1) * 16 * FC_NSC };
  //  (since format 256 smn's sign through the mixers by fc_sx too, and its zero decision (code_index_nw()'s length's
  //  between 0 and 1, where its bits so far are 0) by fc_zx: kinds of their own past FC_K, FC_SXK for each of the
  //  sign's classes but 0 (FC_NW's kind 7 of each dd class, scale's class and path), FC_ZXK for each of the zero
  //  decision's (kinds 0-4 of each); the classes model_smp.inc's nw_cx())
  static constexpr int FC_SXN = 10, FC_ZXN = 6, FC_SXK = (FC_K - FC_NW) / 8, FC_ZXK = 5 * FC_SXK;
  static constexpr int FC_ZX0 = FC_K + (FC_SXN - 1) * FC_SXK;
  //  (the kinds the family's tables hold: since format 254)
  static constexpr int FC_KF = C::nwq ? FC_ZX0 + FC_ZXN * FC_ZXK : FC_PRP;
  int fc_sx, fc_zx;
  //  (since format 257 APM 2's share learned: each node's offset from bw's, in 2^-24 of the whole, since format 258
  //  smn's each node's and class's, fc_bc, set by model_smp.inc's code_index_nw(); mix_code())
  i32 fc_bwl[C::nwq ? 8 * ND : ND];
  int fc_bc;
  static constexpr int FC_S = 2, FC_B = 8 * FC_S + 1;
  //  (a bin's expected and made side by side, e and m, one line to load, not two: since format 254's speed-up;
  //  with fc_ddk()'s class by a sum, compressing `dts_es.dtsc` without its WAV, by callgrind's simulated caches
  //  and branches, first level data misses 183.5 million to 181.9, mispredicted branches 59.9 to 56.4, 0.06% more
  //  instructions)
  //  (since format 256 e and m 32 bits each, in 2^-15 of a decision (FC_EB), not 64 bits in 2^-18,
  //  e's steps rounded to the nearest, and the decoder's cached ratio fc_r 32 bits, 65536 below the
  //  ratio (zeroed memory: 1), both clamped to 2^31 - 1: smn's tables 0.63 MB, not 1.26; by format
  //  255's rates the corpus's 31 runs without their WAVs and the 12 pieces the same sizes to the
  //  byte, compressing the DTS:X sample without its WAV 1.2% sooner by 60 paired runs,
  //  `dts_es.dtsc` 0.2%; against, the ratios by exact double divisions, the same output, no sooner)
  struct fc_em {
    u32 e, m;
  };
  static constexpr int FC_EB = CO_PBITS - 3;
  static constexpr int FC_BWL_SH = C::nwq ? 5 : 3;  // (the learned share's step: mix_code())
  fc_em fc_t[2 * FC_KF][FC_B];
  S32 fc_r[2 * FC_KF][FC_B];
  static INLINE U64 fc_ratio(U64 m, U64 e, U64 a) {
    const U64 r = ((m + a) << 16) / (e + a);
    return r < 0x7fffffffu ? r : 0x7fffffffu;
  }
  //  (since format 254 a decision through the mixers with an outside prediction, x21 its stretch (0 none), by dd too,
  //  the final probability's stretch toward the value it favours less x21's, in FC_DDC classes: under -1 nat, -1/4, 0,
  //  to 1/4, 1, more (256 a nat), the third (-1/4 to 0) the kind itself; smn's FC_NW kinds, each other class its
  //  16 FC_NSC from FC_DD, and every family's FC_FIRST and FC_MIX, each other class two from FC_DDM)
  //  (the 12 test pieces without their WAVs 7752464 bytes by format 253's build to 7749711, 2753 smaller, each 70
  //  (`dts_es.dtsc`) to 595 (`dtswavsample16.wav`) smaller, smn's FC_NW kinds alone 2353. Against, smn's alone but
  //  where said: by whether x21 favours the value the mixture does, 125 smaller; by |x21|, 564, and whether x21 favours
  //  it, 484; 3 classes at +-1/2 nat, 618, every family's too, 849, by |x21| under a nat or not too, 863; at +-1/4,
  //  1460; at +-1, 278; 5 (-1, -1/4, 1/4, 1), 1639; 4 (-1/2, 0, 1/2), 1948, every family's too, 2291, the top class
  //  split by whether x21 favours the other value, 1959; 4 (-1/4, 0, 1/4), 2178; 2 at 0, 1583; 8 (-1, -1/2, -1/4, 0,
  //  1/4, 1/2, 1), 2311, every family's too, 2682; 8 (-1, -1/4, -1/16, 0, 1/16, 1/4, 1), 2267; the thresholds 3/2 as
  //  far, 2155, 3/4 as far, 2369; (-1, -1/4, 0, 1/8, 1/2), 2333; the classes but the kind's own without the scale's
  //  class, 2142; with every family's at (-1/2, 0, 1/2), 2698)
  static INLINE int fc_ddk(int kind, int p, int x21) {
    const bool nw = kind >= FC_NW && kind < FC_DD, mk = kind == FC_FIRST || kind == FC_MIX;
    if(!x21 || (!nw && !mk))
      return kind;
    const int xs = cm_stretch(p), dd = xs >= 0 ? xs - x21 : x21 - xs;
    //  (the class by a sum of the comparisons, 0-5, the kind's offset by a table, not by branches: dd falls
    //  either side of 0 near as often)
    const int m = (dd >= -256) + (dd >= -64) + (dd >= 0) + (dd > 64) + (dd > 256);
    static constexpr int G = 16 * FC_NSC, ONW[6] = {FC_DD - FC_NW, FC_DD + G - FC_NW, 0, FC_DD + 2 * G - FC_NW,
                                                    FC_DD + 3 * G - FC_NW, FC_DD + 4 * G - FC_NW},
                         OMK[6] = {FC_DDM - FC_FIRST, FC_DDM + 2 - FC_FIRST, 0, FC_DDM + 4 - FC_FIRST,
                                   FC_DDM + 6 - FC_FIRST, FC_DDM + 8 - FC_FIRST};
    return kind + (nw ? ONW[m] : OMK[m]);
  }
  INLINE int fbit(int p, int b, int kind) {
    const bool lo = p <= 8, hi = p >= CM_PONE - 8;
    if(LIKELY(!lo && !hi)) {
      //  (by masks, not branches: which value is the unlikely one, the bin and whether the decision
      //  went the unlikely way, each as likely as not to go either way; the halvings, rare, by branches)
      const U32 um = 0u - (U32)(p < CM_PONE / 2);  // (all ones: the unlikely value 0)
      const int e = (int)(((U32)p & um) | ((U32)(CM_PONE - p) & ~um));
      const int lb = 31 - __builtin_clz((unsigned)e);
      //  (e's place: its octave, 8-15 the first, and the 256ths of it, 0 to 2048 in all; the bin, 9-11:
      //  0, 12-15: 1, 16-23: 2, ..., 1536-2047: 15, 2048: 16, and the 256ths toward the next)
      const int g = ((lb - 3) * 256 + ((e << 8) >> lb) - 256) * FC_S;
      const int k = g >> 8, f = g & 255, k1 = k + (f > 0);
      const int kx = 2 * kind + (int)(um & 1);  // (since format 253: by the unlikely value too)
      fc_em *const ft = fc_t[kx];
      S32 *const fr = fc_r[kx];
      const U64 a0 = (U64)(k < 6 * FC_S ? 1 : 8) << FC_EB,  // (each bin's a)
                a1 = (U64)(k1 < 6 * FC_S ? 1 : 8) << FC_EB;
      const U64 e18 = (U64)e << (CO_PBITS - CM_PBITS);
      const U64 r0 = ENC ? fc_ratio(ft[k].m, ft[k].e, a0) : (U64)(fr[k] + 65536),
                r1 = ENC ? fc_ratio(ft[k1].m, ft[k1].e, a1) : (U64)(fr[k1] + 65536);
      U64 q = e18 * (((U64)(256 - f) * r0 + (U64)f * r1) >> 8) >> 16;
      q = q < 1 ? 1 : q > CO_ONE / 2 ? CO_ONE / 2 : q;
      b = rc->code_bit(((U32)q & um) | ((CO_ONE - (U32)q) & ~um), b);
      const U64 hm = (U64)0 - (U64)((U32)b ^ (um & 1));  // (all ones: it went the unlikely way)
      constexpr int ES = 8 + CO_PBITS - FC_EB;  // (e18 w's shift to 2^-FC_EB)
      ft[k].e += (u32)((e18 * (U64)(256 - f) + (1u << (ES - 1))) >> ES);
      ft[k1].e += (u32)((e18 * (U64)f + (1u << (ES - 1))) >> ES);
      ft[k].m += (u32)(((U64)(256 - f) << (FC_EB - 8)) & hm);
      ft[k1].m += (u32)(((U64)f << (FC_EB - 8)) & hm);
      if(ft[k].e + ft[k].m >= 65536u << FC_EB)
        ft[k].e >>= 1, ft[k].m >>= 1;
      if(ft[k1].e + ft[k1].m >= 65536u << FC_EB)
        ft[k1].e >>= 1, ft[k1].m >>= 1;
      if(!ENC) {
        fr[k] = (S32)fc_ratio(ft[k].m, ft[k].e, a0) - 65536;
        fr[k1] = (S32)fc_ratio(ft[k1].m, ft[k1].e, a1) - 65536;
      }
      return b;
    }
    const int e = lo ? p : CM_PONE - p, k = (e <= 2 ? e - 1 : e <= 4 ? 2 : 3) + (lo ? 4 : 0);
    const U32 nom = (U32)e << (CO_PBITS - CM_PBITS);
    U32 q = ENC ? (U32)(((U64)(2 * cap_f[k] + 1) << CO_PBITS) / (2 * (U64)cap_n[k] + 2)) : (U32)(cap_q[k] + (1 << (CO_PBITS - 1)));
    q = q < 1 ? 1 : q > nom ? nom : q;
    b = rc->code_bit(lo ? q : CO_ONE - q, b);
    cap_n[k]++;
    cap_f[k] += lo ? b == 0 : b == 1;
    if(cap_n[k] >= 1u << 16)
      cap_n[k] >>= 1, cap_f[k] >>= 1;
    if(!ENC)
      cap_q[k] = (S32)(((U64)(2 * cap_f[k] + 1) << CO_PBITS) / (2 * (U64)cap_n[k] + 2)) - (1 << (CO_PBITS - 1));
    return b;
  }
  //  (Init(), then wire() to its tables as the model starts; on zeroed
  //  memory: what it sets not, as it codes, is 0)
  void Init() {
    Z.Init();
    ZM.Init();
    slS.Init();
    slF.Init();
    for(int k = 0; k < NC; k++)
      rmap[k] = nullptr, rnext[k] = 0;
    rmap_n = 0;
    xmap = nullptr, xnext = 0;
    cn_v = false;
#ifdef DTSD_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  void Quit() {
    Z.Quit();
    ZM.Quit();
    slS.unmap(ND);
    slF.unmap(ND);
    if(rmap_n)
      tc_unmap(rmap[0], rmap_n * sizeof(u32));
    for(int k = 0; k < NC; k++)
      rmap[k] = nullptr, rnext[k] = 0;
    rmap_n = 0;
    if(xmap)
      tc_unmap(xmap, (sz)C::kX * sizeof(u32));
    xmap = nullptr, xnext = 0;
#ifdef DTSD_DUMP
    dump_.Quit();
#endif
  }
  void wire(typename C::T &t, Coder<f_DEC> *r) {
    rc = r;
    tc_tabs<Cnt> b;
    b.Init();
    C::tables(t, b);
    for(int k = 0; k < NC; k++)
      cnt[k] = b.cnt[k];
    {
      sz n = 0;
      for(int k = 0; k < NC; k++)
        n += C::kc[k];
      u32 *m = (u32 *)tc_map(n * sizeof(u32), "a model table's index");
      for(int k = 0; k < NC; k++)
        rmap[k] = m, m += C::kc[k], rnext[k] = 0;
      rmap_n = n;
    }
    T = b.T;
    G = b.G;
    {
      static const char *const name[TC_NC_MAX] = {"counter A", "counter B", "counter C", "counter D", "counter E",
                                                  "counter H", "counter I", "counter J", "counter K", "counter L"};
      for(int k = 0; k < NC; k++)
        tc_vfits(name[k], C::kc[k], ND);
      // (and their rows times nodes: bt and bg, below, are 32-bit products)
      tc_ifits("counter T", C::kT, MND);
      tc_ifits("counter G", C::kG, C::NG);
      tc_ifits("mixer", C::kM, (sz)ND * NIN);
      tc_ifits("mantissa mixer", C::kN, (sz)MND * TC_MIN);
      // The mixers' initial weights (cm_mix's w0v), where not 1 / their inputs: since format 111
      // the first three's outside prediction's a quarter (1/24 before; an eighth or a half 28 and
      // 36 bytes bigger), the final mixer's a third for each mixer and 0 for the bias (a quarter
      // each before): the regression set 99 bytes smaller, the final mixer's alone 30 (2/5 each 18
      // bigger than before; the bias's a quarter kept, 18 less in all). The outside prediction in
      // the final mixer too, its weight 1/5 as the others', 1187 bytes bigger; A's APM refinement's
      // a quarter too, 124; each new row of the first three from weights by node that every
      // decision of the node trains, 122; the final mixer's rate twice or half the others', 684 and
      // 928. Since format 112 the family's own (famcfg.inc's wp, wq, wo and wf, in 256ths), each
      // counter's probabilities' too, the adaptive one's (P) and the fast one's (Q), tuned on the
      // families' dumps (the regression set 70 bytes smaller; the same for every family, P's 1/10
      // and Q's 0, 44; P's 1/16 and Q's 1/48, 30; Q's 0 and P's 1/12 or 1/8, 38 and 24; P's 1/6, 41
      // bigger; P's 1/48 and Q's 1/16, 48 bigger). Since format 113 A's APM refinement's too (wa),
      // and the final mixer's rate and boost the family's own (lf, bf: famcfg.inc's lrf and mbf),
      // all tuned again with the rest (the regression set 37 bytes smaller than with format 112's
      // tuned anew; A's refinement's from 0 for every family, 8 bigger). Since format 114 mixer 2's
      // and 3's rates the family's own too (l2, l3: famcfg.inc's lr2 and lr3), tuned with the rest
      // (the regression set 57 bytes smaller: sid's and scl's mixer 2 all but still, at a rate of
      // 1). Since format 115 their boosts too (b2, b3: famcfg.inc's mb2 and mb3; sid's and scl's
      // mixer 2 boosted 4 and 8 times, 7 bytes smaller).
      mx.init(b.W, b.WC);
      for(int k = 0; k < NC; k++)
        mx.set_w0(2 * k, C::wp), mx.set_w0(2 * k + 1, C::wq);
      mx.set_w0(2 * NC, C::wa), mx.set_w0(2 * NC + 1, C::wo);
      if(C::x23q)
        mx.set_w0(2 * NC + 3, 0);
      if(C::NMIX > 1) {
        tc_ifits("mixer 2", C::kW, (sz)ND * NIN);
        tc_ifits("final mixer", C::kX, (sz)ND * TC_FIN);
        tc_ifits("mixer 3", C::kS, (sz)ND * NIN);
        mx2.init(b.W2, b.W2C);
        mx3.init(b.W3, b.W3C);
        for(int k = 0; k < NC; k++) {
          mx2.set_w0(2 * k, C::wp), mx2.set_w0(2 * k + 1, C::wq);
          mx3.set_w0(2 * k, C::wp), mx3.set_w0(2 * k + 1, C::wq);
        }
        mx2.set_w0(2 * NC, C::wa), mx2.set_w0(2 * NC + 1, C::wo);
        mx3.set_w0(2 * NC, C::wa), mx3.set_w0(2 * NC + 1, C::wo);
        if(C::x23q)
          mx2.set_w0(2 * NC + 3, 0), mx3.set_w0(2 * NC + 3, 0);
        mxf.init(b.WF, b.WFC);
        xmap = (u32 *)tc_map((sz)C::kX * sizeof(u32), "a model table's index");
        xnext = 0;
        for(int i = 0; i < 3; i++)
          mxf.set_w0(i, C::wf);
        mxf.set_w0(3, 0), mxf.set_w0(4, 0);
      }
      if(C::NAPM) {
        tc_ifits("APM 1", C::kS, (sz)ND * C::qs);
        tc_ifits("APM 2", C::kF, (sz)ND * C::qf);
        ap.init(b.S, C::qs);
        ap2.init(b.F, C::qf);
      }
      mxm.init(b.WM, b.WMC);
    }
    if(C::NMIX > 1 || C::NAPM)
      slS.map(C::kS, ND);
    if(C::NAPM)
      slF.map(C::kF, ND);
    //  (the inputs past the last are 0 for good)
    for(int i = 0; i < NIN; i++)
      mx.x[i] = 0;
    cn_v = true;
    for(int k = 0; k < TC_NC_PAD; k++)
      for(int i = 0; i < 2; i++) {
        cn_lim[2 * k + i] = k < NC ? C::lim[k] : 0;
        cn_tg[0][2 * k + i] = k < NC ? CM_CONE - 1 - C::tg[k] : 0;
        cn_tg[1][2 * k + i] = k < NC ? C::tg[k] : 0;
      }
    for(int k = 0; k + 1 < NC; k++)
      cn_v &= cnt[k] < cnt[k + 1];
    prp = -1;
    prpa = nullptr;
    hint = -1;
    hs = 0;
  }
  //  The coding calls of the model: make() a value's indices from its
  //  variables (C::make; a dump records them), select() the rows they
  //  pick, then code it (code(), codes(), bit(), sign())
  INLINE void make(const typename C::V &D, tcx &X) {
    TC_DUMP(vars(reinterpret_cast<const int *>(&D), sizeof D / sizeof(int)));
    C::make(D, X);
  }
  INLINE void select(const tcx &x) {
    TC_DUMP(rec('S'));
    for(int k = 0; k < NC; k++) {
      u32 &e = rmap[k][C::hc[k] ? tc_hrow((u32)x.c[k], C::hc[k]) : (u32)x.c[k]];
      if(UNLIKELY(tc_touch))
        CM_TOUCH(&e);
      const u32 z = e == 0;  // (a new row, the next: by a count, not a branch)
      rnext[k] += z;
      e |= rnext[k] & (0u - z);
      cb[k] = (sz)(e - 1) * ND;
    }
    if(C::NMIX > 1 || C::NAPM)
      ps = slS.block(C::hS ? tc_hrow((u32)x.s, C::hS) : (u32)x.s, ND);
    if(C::NAPM)
      pf = slF.block(C::hF ? tc_hrow((u32)x.f, C::hF) : (u32)x.f, ND);
    bm = (C::hM ? tc_hrow((u32)x.m, C::hM) : (u32)x.m) * ND;
    if(C::NMIX > 1) {
      bw2 = (u32)x.w * ND;
      u32 &e = xmap[C::hX ? tc_hrow((u32)x.x, C::hX) : (u32)x.x];
      if(UNLIKELY(tc_touch))
        CM_TOUCH(&e);
      const u32 z = e == 0;
      xnext += z;
      e |= xnext & (0u - z);
      bx = (e - 1) * ND;
      if(UNLIKELY(tc_touch))  // (the block's end, past a page's: fetch() writes its node's row alone)
        CM_TOUCH(mxf.w + (sz)(bx + ND - 1) * TC_FIN + TC_FIN - 1);
    }
    bz = C::hT ? tc_hrow((u32)x.t, C::hT) : (u32)x.t;
    bt = bz * MND;
    bn = (C::hN ? tc_hrow((u32)x.n, C::hN) : (u32)x.n) * MND;
    bg = (u32)x.g;
    fetch(C::node0);
  }
  //  The row of the selected s context's node (APM 1, mixer 3), and of the
  //  f context's (APM 2): made where first coded, its pages' first touch a
  //  write (as fetch_rows()'s)
  INLINE u32 row_s(int node) {
    u32 &e = ps[node];
    if(UNLIKELY(!e)) {
      e = ++slS.nrow;
      const sz r = e - 1;
      if(C::NAPM) {
        CM_TOUCH(ap.e + r * (u32)ap.q);
        CM_TOUCH(ap.e + (r + 1) * (u32)ap.q - 1);
      }
      if(C::NMIX > 1) {
        CM_TOUCH(mx3.w + r * NIN);
        CM_TOUCH(mx3.w + (r + 1) * NIN - 1);
        CM_TOUCH(mx3.c + r);
      }
    }
    return e - 1;
  }
  INLINE u32 row_f(int node) {
    u32 &e = pf[node];
    if(UNLIKELY(!e)) {
      e = ++slF.nrow;
      const sz r = e - 1;
      CM_TOUCH(ap2.e + r * (u32)ap2.q);
      CM_TOUCH(ap2.e + (r + 1) * (u32)ap2.q - 1);
    }
    return e - 1;
  }
  //  (since format 227) a decision by an outside prediction p alone, calibrated as kind FC_PRP + k
  //  (since format 253 k 0-9 by the scale's class, 10 c + k: code_index_nw()'s):
  //  none of the counters', mixers' or APMs' work, nor their training
  INLINE int pbit(int p, int b, int k) { return fbit(cm_pclip(p), b, FC_PRP + k); }
  //  (kind: the decision's calibration's, where not FC_MIX's, or FC_FIRST's for node 0)
  INLINE int bit(int node, int b, int kind = -1) {
    if(UNLIKELY((unsigned)node >= (unsigned)ND))
      fatal("internal: decision node %d of a family of %d", node, ND);
    return bit_x(node, b, kind);
  }
  i64 codes(const tcx &v, i64 x, u32 sc) {
    i64 m = code(v, ENC ? (x < 0 ? -x : x) : 0);
    if(!m)
      return 0;
    return sign(sc, x < 0) ? -m : m;
  }
  //  The sign of a nonzero value, under the g index of the last select()
  //  and sign context sc: 1 negative.
  int sign(u32 sc, int s) {
    if(UNLIKELY(sc >= (u32)C::NG))
      fatal("internal: sign context %u of a family of %d", sc, C::NG);
    TC_DUMP(rec('G', sc, s));
    cm_cnt g = G[bg * (u32)C::NG + sc];
    s = fbit(g.P(), ENC && s, FC_SIGN);
    g.upd(s, C::rG, C::mwG);
    G[bg * (u32)C::NG + sc] = g;
    return s;
  }
  //  The rows a decision of the node reads, on their way into the cache
  //  (for the first node from select(), for the next while one is coded)
  INLINE void fetch(int node) {
    if(UNLIKELY(tc_touch))
      fetch_rows<true>(node);
    else
      fetch_rows<false>(node);
  }
  //  (as a stream starts, tc_touch: each row written as it is fetched, so
  //  that a page's first touch is a write, CM_TOUCH)
  template <bool W>
  INLINE void fetch_rows(int node) {
#define TC_FETCH(p)   \
  do {                \
    if(W)             \
      CM_TOUCH(p);    \
    else              \
      CM_PREFETCH(p); \
  } while(0)
    for(int k = 0; k < NC; k++)
      TC_FETCH(cnt[k] + cb[k] + C::slot(node));
    const u32 rs = C::NMIX > 1 || C::NAPM ? ps[node] : 0, rf = C::NAPM ? pf[node] : 0;  // (1 + the rows made; 0 not yet)
    if(C::NAPM) {
      if(rs)
        TC_FETCH(ap.e + (sz)(rs - 1) * (u32)ap.q);
      if(C::bw < TC_BW_ONE && rf)
        TC_FETCH(ap2.e + (sz)(rf - 1) * (u32)ap2.q);
    }
    const i32 *w1 = mx.w + (sz)(bm + node) * NIN;
    TC_FETCH(w1);
    TC_FETCH(w1 + NIN - 1);
    if(C::NMIX > 1) {
      const i32 *w2 = mx2.w + (sz)(bw2 + node) * NIN;
      TC_FETCH(w2);
      TC_FETCH(w2 + NIN - 1);
      if(rs) {
        const i32 *w3 = mx3.w + (sz)(rs - 1) * NIN;
        TC_FETCH(w3);
        TC_FETCH(w3 + NIN - 1);
      }
      const i32 *wf = mxf.w + (sz)(bx + (u32)C::slot(node)) * TC_FIN;  // (since format 234 the final mixer's too)
      TC_FETCH(wf);
      TC_FETCH(wf + TC_FIN - 1);
    }
    TC_FETCH(mx.c + bm + node);
    if(C::NMIX > 1) {
      TC_FETCH(mx2.c + bw2 + node);
      if(rs)
        TC_FETCH(mx3.c + rs - 1);
      TC_FETCH(mxf.c + bx + (u32)C::slot(node));
    }
#undef TC_FETCH
  }
  //  (without C::pf, smn's: the decision's rows but the counters', on their way as it starts: APM
  //  2's whole, its bucket waiting on the mixers, its lines not; APM 1's and the mixers')
  INLINE void fetch_late(int node) {
    if(C::NAPM && C::bw < TC_BW_ONE) {
      const u32 rf = pf[node];
      if(rf) {
        const char *a = (const char *)(ap2.e + (sz)(rf - 1) * (u32)ap2.q), *const z = (const char *)(ap2.e + (sz)rf * (u32)ap2.q) - 1;
        for(; a < z; a += 64)
          CM_PREFETCH(a);
        CM_PREFETCH(z);
      }
    }
    const u32 rs = C::NMIX > 1 || C::NAPM ? ps[node] : 0;
    if(C::NAPM && rs)
      CM_PREFETCH(ap.e + (sz)(rs - 1) * (u32)ap.q);
    const i32 *w1 = mx.w + (sz)(bm + node) * NIN;
    CM_PREFETCH(w1);
    CM_PREFETCH(w1 + NIN - 1);
    if(C::NMIX > 1) {
      const i32 *w2 = mx2.w + (sz)(bw2 + node) * NIN;
      CM_PREFETCH(w2);
      CM_PREFETCH(w2 + NIN - 1);
      if(rs) {
        const i32 *w3 = mx3.w + (sz)(rs - 1) * NIN;
        CM_PREFETCH(w3);
        CM_PREFETCH(w3 + NIN - 1);
      }
      const i32 *wf = mxf.w + (sz)(bx + (u32)C::slot(node)) * TC_FIN;
      CM_PREFETCH(wf);
      CM_PREFETCH(wf + TC_FIN - 1);
    }
  }
  //  (a tree's next node is not node + 1: the rows of mixers 1 and 2 that fetch() leaves, while
  //  tc_touch, each touched as written as its node is coded)
  INLINE void touch_mix(int node) {
    const i32 *w1 = mx.w + (sz)(bm + node) * NIN;
    CM_TOUCH(w1);
    CM_TOUCH(w1 + NIN - 1);
    if(C::NMIX > 1) {
      const i32 *w2 = mx2.w + (sz)(bw2 + node) * NIN;
      CM_TOUCH(w2);
      CM_TOUCH(w2 + NIN - 1);
    }
  }
  //  (No -Wmaybe-uninitialized here: cnt_inputs sets the counters' vectors
  //  and cnt_update reads them, both where cn_v, but GCC at -O3 with AVX2
  //  cannot tell that the coding in between leaves cn_v as it was. Reading
  //  cn_v once instead, so that it could, measured slower in h264p.)
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
  //  A decision's counters (bit_x): their rows (cp), and their 64-bit lanes
  //  in vectors of four (cv) with their probabilities stretched (st), where
  //  cn_v, else copies of them (cn)
  struct CntRows {
    Cnt *cp[NC];
    Cnt cn[NC];
#ifdef DTSD_AVX2
    __m256i cv[(NC + TC_CPV - 1) / TC_CPV], st[(NC + TC_CPV - 1) / TC_CPV];
#endif
  };
  INLINE int bit_x(int node, int b, int kind = -1) {
    TC_DUMP(rec('B', node, b, prpa ? prpa[node] : prp, hs));
    if(C::pf && node + 1 < ND)
      fetch(node + 1);
    else if(!C::pf && UNLIKELY(tc_touch))
      touch_mix(node);
    CntRows r;
    for(int k = 0; k < NC; k++)
      r.cp[k] = cnt[k] + cb[k] + C::slot(node);
    if(!C::pf)
      fetch_late(node);
    //  The mixers' inputs: the counters' two probabilities each (in the
    //  order of the arrays), the APM's refinement of A's (A's own without
    //  APMs), the outside prediction, the bias and the hint's counter
    //  (stretched; since format 234 for C::x23q, where there is no hint, the
    //  outside prediction's stretch times its magnitude, 2^-11), then zeros
    //  to a multiple of 8; the mixers' are the same, packed once
    int pa = cnt_inputs(r);
    const u32 rs = C::NMIX > 1 || C::NAPM ? row_s(node) : 0;
    int p1 = C::NAPM ? ap.pp(pa, rs) : pa;
    if(p1 > CM_PONE - 1)
      p1 = CM_PONE - 1;
    int pp = prpa ? prpa[node] : prp;
    const rp<cm_cnt2> zc = hs ? &Z[((sz)bz * ND + (u32)node) * HS_N + (u32)hs] : nullptr;
    const int x20 = C::NAPM ? cm_stretch(p1) : tc_x20(r.cp[0], p1), x21 = pp >= 0 ? cm_stretch(pp) : 0,
              x23 = zc ? cm_stretch(zc->P()) : C::x23q ? (x21 * (x21 < 0 ? -x21 : x21)) >> 11 : 0;
    cm_x16<NIN> xp;
    mix_inputs(r, x20, x21, x23, xp);
    b = mix_code(node, b, xp, rs, kind, x21);
    cnt_update(r, b);
    if(zc)
      zc->upd(b, C::rT, C::mwT);
    return b;
  }
  //  the counters' probabilities, as the mixers' inputs (where cn_v, in
  //  r.st); A's (the first counter's) P
  INLINE int cnt_inputs(CntRows &r) {
    int pa;
    constexpr int NV = (NC + TC_CPV - 1) / TC_CPV;  // the counters' vectors: four in each, the last two or four
#ifdef DTSD_AVX2
    //  (cn_v: the counters all at once, as 64-bit lanes p, t, q and the next
    //  counter's p, cm_cnt2s's own P stretched, four to a vector; their
    //  probabilities as 32-bit lanes, P and Q of each in turn)
    if(cn_v) {
      auto ld2 = [&](int k) {
        return _mm_unpacklo_epi64(_mm_loadl_epi64((const __m128i *)r.cp[k]), _mm_loadl_epi64((const __m128i *)r.cp[k + 1]));
      };
      constexpr int V = TC_CPV;
      for(int j = 0; j < NV; j++)
        r.cv[j] = V * j + 2 < NC ? _mm256_inserti128_si256(_mm256_castsi128_si256(ld2(V * j)), ld2(V * j + 2), 1)
                               : _mm256_inserti128_si256(_mm256_setzero_si256(), ld2(V * j), 0);
      const __m256i m16 = _mm256_set1_epi32(UINT16_MAX), z = _mm256_setzero_si256();
      for(int j = 0; j < NV; j++) {
        // (cm_cnt2::P and Q, then cm_stretch, or as cm_cnt2s keeps them; t: the counts)
        __m256i t = _mm256_srli_epi32(_mm256_shuffle_epi32(r.cv[j], TC_DUP_EVEN), TC_I16_BITS);
        __m256i v = _mm256_max_epi32(_mm256_srli_epi32(_mm256_and_si256(r.cv[j], m16), CM_CBITS - CM_PBITS), _mm256_set1_epi32(1));
        v = _mm256_blendv_epi8(v, _mm256_set1_epi32(CM_PHALF), _mm256_cmpeq_epi32(t, z));
        if(!j)
          pa = _mm256_cvtsi256_si32(v);
        r.st[j] = tc_st4(r.cp + V * j, V * j + 2 < NC, v);
      }
    } else
#endif
    {
      for(int k = 0; k < NC; k++) {
        r.cn[k] = *r.cp[k];
        mx.set(2 * k, tc_sp(r.cn[k]));
        mx.set(2 * k + 1, tc_sq(r.cn[k]));
      }
      pa = r.cn[0].P();
    }
    (void)NV;
    return pa;
  }
  //  the mixers' inputs, the counters' and the four more, packed
  INLINE void mix_inputs(const CntRows &r, int x20, int x21, int x23, cm_x16<NIN> &xp) {
    (void)r;
#ifdef DTSD_AVX2
    if(cn_v) {
      //  the 32-bit lanes in vectors of 8: the counters', then the four
      //  more (after the last two counters' where their count is not a
      //  multiple of 4), then zeros
      constexpr int NZ = NIN / CM_V32, V = TC_CPV;
      __m256i zz[NZ];
      const __m128i ex = _mm_setr_epi32(x20, x21, TC_BIAS, x23);
      for(int j = 0; j < NC / V; j++)
        zz[j] = r.st[j];
      if(NC % V)
        zz[NC / V] = _mm256_inserti128_si256(r.st[NC / V], ex, 1);
      else
        zz[NC / V] = _mm256_inserti128_si256(_mm256_setzero_si256(), ex, 0);
      for(int j = NC / V + 1; j < NZ; j++)
        zz[j] = _mm256_setzero_si256();
      for(int i = 0; i + CM_V16 <= NIN; i += CM_V16)
        xp.v[i / CM_V16] = _mm256_packs_epi32(zz[i / CM_V32], zz[i / CM_V32 + 1]);
      if(NIN % CM_V16)
        xp.t = _mm_packs_epi32(_mm256_castsi256_si128(zz[NZ - 1]), _mm256_extracti128_si256(zz[NZ - 1], 1));
    } else
#endif
    {
      mx.set(2 * NC, x20);
      mx.set(2 * NC + 1, x21);
      mx.set(2 * NC + 2, TC_BIAS);
      mx.set(2 * NC + 3, x23);
      xp.pack(mx.x);
    }
  }
  //  the mixing, the bit coded with it, and the mixers and APMs trained
  INLINE int mix_code(int node, int b, const cm_x16<NIN> &xp, u32 rs, int kind, int x21) {
    (void)xp;
#ifdef DTSD_AVX2
    const cm_x16<NIN> *xq = &xp;
#else
    const cm_x16<NIN> *xq = nullptr;
#endif
    int pm;
    if(C::NMIX > 1) {
      //  (the mixers' outputs by their stretches, pst: the same, by one lookup)
      mx.mix(bm + (u32)node, mx.x, xq), mx2.mix(bw2 + (u32)node, mx.x, xq), mx3.mix(rs, mx.x, xq);
      mxf.set(0, mx.pst), mxf.set(1, mx2.pst), mxf.set(2, mx3.pst);
      mxf.set(3, TC_BIAS);
      mxf.set(4, C::f5q ? x21 : 0);
      pm = mxf.mix(bx + (u32)C::slot(node));  // by node and index x (before format 234 by node and the hint's state)
    } else {
      pm = mx.mix(bm + (u32)node, mx.x, xq);
    }
    //  (since format 257 APM 2's share learned, each node's, from bw's: fc_bwl its offset in 2^-24
    //  of the whole, stepped after each decision along the gradient of the squared error,
    //  (t-p)(pm-pa) 2^-FC_BWL_SH of the whole (t 1 where the decision went 0, else 0; p the
    //  probability coded), rounded to the nearest, the share kept within 0..1; against bw's shares
    //  fixed, by format 257's patterns the corpus's 31 runs without their WAVs 2700 bytes smaller
    //  and the 12 pieces 462, by format 256's 6519 and 650; the steps floored, not rounded, every
    //  run bigger, the shares drifting toward APM 2's; since format 258 smn's each node's and
    //  class's, fc_bc, its path's and scale's (4 zp + fsc), its step 2^-5, the others' 2^-3, not
    //  2^-5: with smn's APM 2 by 52 buckets, its bw 13 and its APM 1 counting to 8191 the corpus's
    //  runs 2290 bytes smaller and the pieces 78, smn's class alone 667 and 22, the others' steps
    //  alone 93 and 34)
    const int xi = C::nwq ? 8 * node + fc_bc : node;  // (fc_bwl's)
    int pa = 0, pf = pm;
    if(C::NAPM && C::bw < TC_BW_ONE) {
      pa = ap2.pps(C::NMIX > 1 ? mxf.pst : mx.pst, row_f(node));
      const int w = ((C::bw << 20) + fc_bwl[xi]) >> 8;  // (within 0..65536: the step's clamp)
      pf = pa + ((w * (pm - pa) + 32768) >> 16);
    }
    const int pc = cm_pclip(pf);
    int kd = fc_ddk(kind >= 0 ? kind : node ? FC_MIX : FC_FIRST, pc, x21);
    if(C::nwq && (fc_sx | fc_zx)) {  // (since format 256 the sign's and the zero decision's kinds by their classes)
      const int r = kd - FC_NW;
      kd = fc_sx ? FC_K + (fc_sx - 1) * FC_SXK + (r >> 3) : FC_ZX0 + (fc_zx - 1) * FC_ZXK + (r >> 3) * 5 + (r & 7);
    }
    b = fbit(pc, b, kd);
    if(C::NAPM && C::bw < TC_BW_ONE) {  // (the share's step: (t-p)(pm-pa) 2^-FC_BWL_SH of the whole, rounded)
      const int t = b ? 0 : CM_PONE, g = (t - pc) * (pm - pa);  // (in 2^-24 of the whole, as fc_bwl)
      fc_bwl[xi] = clip(fc_bwl[xi] + ((g + (1 << (FC_BWL_SH - 1))) >> FC_BWL_SH), -(C::bw << 20),
                        (1 << 24) - (C::bw << 20));
    }
    mx.upd(b, C::lr, C::mb, mx.x, xq);
    if(C::NMIX > 1) {
      mx2.upd(b, C::lr2, C::mb2, mx.x, xq);
      mx3.upd(b, C::lr3, C::mb3, mx.x, xq);
      mxf.upd(b, C::lrf, C::mbf);
    }
    //  (APM 2 with no share, bw TC_BW_ONE, is neither read nor trained:
    //  what it would give goes nowhere)
    if(C::NAPM) {
      ap.upd(b, C::rS1);
      if(C::bw < TC_BW_ONE)
        ap2.upd(b, C::rS2);
    }
    return b;
  }
  //  the counters, trained
  INLINE void cnt_update(CntRows &r, int b) {
    constexpr int NV = (NC + TC_CPV - 1) / TC_CPV;
#ifdef DTSD_AVX2
    if(cn_v) {
      // as cm_cnt2::upd, each counter's q through its p's arithmetic with
      // the rate 8192 / 65536 (1 / 2^CM_FAST_SHIFT); written back in the
      // order of the arrays, each with the next counter's p as it was
      // (rewritten after, where the next counter is one of these), or
      // cm_cnt2s with its new P and Q stretched (tc_upper, tc_put_sq)
      constexpr int V = TC_CPV;
      const __m256i m16 = _mm256_set1_epi32(UINT16_MAX), z = _mm256_setzero_si256();
      const __m256i even = _mm256_setr_epi32(-1, 0, -1, 0, -1, 0, -1, 0);
      for(int j = 0; j < NV; j++) {
        __m256i t = _mm256_srli_epi32(_mm256_shuffle_epi32(r.cv[j], TC_DUP_EVEN), TC_I16_BITS);
        __m256i cur = _mm256_blendv_epi8(_mm256_and_si256(r.cv[j], m16), _mm256_set1_epi32(CM_CONE / 2), _mm256_cmpeq_epi32(t, z));
        __m256i t1 = _mm256_sub_epi32(t, _mm256_cmpgt_epi32(_mm256_loadu_si256((const __m256i *)(cn_lim + 2 * V * j)), t));
        __m256i rec = _mm256_and_si256(_mm256_mask_i32gather_epi32(_mm256_set1_epi32(CM_CONE >> CM_FAST_SHIFT), (const int *)cm_rec,
                                                                   t1, even, sizeof(u16)), m16);
        __m256i tg = _mm256_loadu_si256((const __m256i *)(cn_tg[b] + 2 * V * j));
        __m256i nv = _mm256_add_epi32(cur, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(tg, cur), rec), CM_CBITS));
        __m256i sn = z;
        __m256i up = _mm256_blend_epi32(_mm256_slli_epi32(t1, TC_I16_BITS), tc_upper(r.cp + V * j, r.cv[j], nv, t1, sn),
                                        TC_ODD32);
        __m256i o = _mm256_or_si256(_mm256_and_si256(nv, m16), up);
        __m128i lo = _mm256_castsi256_si128(o);
        _mm_storel_epi64((__m128i *)r.cp[V * j], lo);
        _mm_storel_epi64((__m128i *)r.cp[V * j + 1], _mm_unpackhi_epi64(lo, lo));
        if(V * j + 2 < NC) {
          __m128i hi = _mm256_extracti128_si256(o, 1);
          _mm_storel_epi64((__m128i *)r.cp[V * j + 2], hi);
          _mm_storel_epi64((__m128i *)r.cp[V * j + 3], _mm_unpackhi_epi64(hi, hi));
        }
        tc_put_sq(r.cp + V * j, V * j + 2 < NC, sn);
      }
    } else
#endif
    {
      for(int k = 0; k < NC; k++) {
        r.cn[k].upd(b, C::lim[k], C::tg[k]);
        *r.cp[k] = r.cn[k];
      }
    }
    (void)NV;
  }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
  INLINE int bitm(int node, int b) {
    if(UNLIKELY((unsigned)node >= (unsigned)MND))
      fatal("internal: mantissa node %d of a family of %d", node, MND);
    if(UNLIKELY(tc_touch))  // (the counter touched as written before it is read)
      CM_TOUCH(&T[bt + node]);
    cm_cnt t = T[bt + node];
    // (no outside prediction: the families that code() a magnitude give
    // one per node of its head, prpa, or none)
    if(hs) {
      // with the hint's counter, through the mantissa mixer the value
      // would not use otherwise
      cm_cnt &z = ZM[((sz)bz * MND + (u32)node) * HS_N + (u32)hs];
      mxm.set(0, cm_stretch(t.P()));
      mxm.set(1, cm_stretch(z.P()));
      mxm.set(2, TC_BIAS);
      int pm = mxm.mix(bn + (u32)node);
      b = fbit(cm_pclip(pm), b, FC_HINT);
      mxm.upd(b, C::lrm, C::mbm);
      t.upd(b, C::rT, C::mwT);
      T[bt + node] = t;
      z.upd(b, C::rT, C::mwT);
      return b;
    }
    b = fbit(t.P(), b, FC_PLAIN);
    t.upd(b, C::rT, C::mwT);
    T[bt + node] = t;
    return b;
  }
  i64 code(const tcx &v, i64 x) {
    static_assert(ND >= TC_NODE, "tc_fam: code() takes nodes up to TC_NODE - 1");
    int k, p, nb = 0, hst = 0, hnb = 0;
    u64 u, hu = 0;
    select(v);
    if(UNLIKELY(ENC && x < 0))
      fatal("internal: a negative magnitude");
    if(hint >= 0) {
      // hst: HS_AT0 the value agrees with the hint so far, HS_ABOVE it is above, HS_BELOW below
      hst = HS_AT0;
      if(Z.empty())
        Z.fill(C::kT * (sz)ND * HS_N, cm_cnt2{}), ZM.fill(C::kT * (sz)MND * HS_N, cm_cnt{});
      hu = hint >= TC_SMALL ? (u64)(hint - TC_SMALL) + 1 : 0;
      for(u64 t = hu; t; t >>= 1)
        hnb++;
    }
    for(k = 0; k < TC_SMALL; k++) {
      int hb = hint == k;
      hs = hst == HS_AT0 ? HS_AT0 + hb : hst;
      int b = bit_x(k, ENC && x == k);
      if(hst == HS_AT0 && b != hb)
        hst = b ? HS_BELOW : HS_ABOVE;
      if(b) {
        hs = HS_NONE;
        return k;
      }
    }
    u = ENC ? (u64)(x - TC_SMALL) + 1 : 1;
    if(ENC) {
      u64 t = u;
      while(t) {
        nb++;
        t >>= 1;
      }
    }
    for(k = 0;; k++) {
      int hb = hnb == k + 1;
      hs = hst == HS_AT0 ? HS_AT0 + hb : hst;
      int b = bit_x(tc_node_len(k), ENC && nb == k + 1);
      if(hst == HS_AT0 && b != hb)
        hst = b ? HS_BELOW : HS_ABOVE;
      if(b) {
        nb = k + 1;
        break;
      }
      if(UNLIKELY(k + 2 > TC_NBMAX)) {
        if(ENC)
          fatal("internal: a value of 2^%d or more", TC_NBMAX);
        rc->err = 1;  // (damaged data: the walk fails the chunk)
        nb = 1;
        break;
      }
    }
    {
      u64 pref = 1;
      for(p = 0; p < nb - 1; p++) {
        int hb = (int)(hu >> (nb - 2 - p) & 1);
        hs = hst == HS_AT0 ? HS_AT0 + hb : hst;
        TC_DUMP(rec('m', nb, p, (int)((u >> (nb - 2 - p)) & 1), hs, prp, prpa != nullptr, pref));
        int mb = bitm(tc_node_man(nb, p, pref, C::mt), ENC && ((u >> (nb - 2 - p)) & 1) != 0);
        if(hst == HS_AT0 && mb != hb)
          hst = mb > hb ? HS_ABOVE : HS_BELOW;
        pref = pref * 2 + (u64)mb;
      }
      if(!ENC)
        u = pref;
    }
    hs = HS_NONE;
    return (i64)(u - 1) + TC_SMALL;

  }
};
