// famcfg.inc -- the configuration class of one family at one level: every constant
// tc_fam<f_DEC, C> reads, wrapped from the family's generated headers (h264p's famcfg.inc, as
// h264p_levels.md section 7 describes it).
//
// Included at the end of each family's MOD/l<L>/<family>_p.inc, from the level's template of its
// families (IDX/l<L>/family.inc), which states the level's shape once for all of them -- after
// the family's _h.inc, with
//
//   #define FC_NAME  C9_mag   // the class to define
//   #define FC_PFX   A9_mag_  // the prefix of the generated names
//   #define FC_FAM   mag      // the family: its variables (M_mag_v), node counts
//   #define FC_NC    10       // counters: the first FC_NC of A-E, H-L
//   #define FC_NMIX  3        // mixers: 1 (by index m), or 3 (m, w, s) and the final one
//   #define FC_NAPM  2        // APMs: 0, or 2 (by s, refining A's; by f, the last step)
//   #include "../../famcfg.inc"
//
// and the template declaring the tables of that shape. Every clamp is the consumer's
// (IDX-FORMAT.md sec.5). In the shipping build (MOD/ in the Const form) the members are constant
// expressions, and tc_fam's code has them folded in; in the tuning build they are reads of the
// mapping objects opt.pl patches, initialized when the program starts in the order of the
// definitions below, each after what it reads.

#define FC_CAT2(a, b) a##b
#define FC_CAT(a, b) FC_CAT2(a, b)
#define FCX(n) FC_CAT(FC_PFX, n)              // A9_mag_rA
#define FCF(n) FC_CAT(FC_CAT(M_, FC_FAM), n)  // M_mag_v, M_mag_ND
#define FC_STR2(a) #a
#define FC_STR(a) FC_STR2(a)  // "mag"

// the counters: their tables' letters and their indices', in order
#if FC_NC == 10
#define FC_CNT(X) X(A, a) X(B, b) X(C, c) X(D, d) X(E, e) X(H, h) X(I, i) X(J, j) X(K, k) X(L, l)
#define FC_LASTC L
#elif FC_NC == 8
#define FC_CNT(X) X(A, a) X(B, b) X(C, c) X(D, d) X(E, e) X(H, h) X(I, i) X(J, j)
#define FC_LASTC J
#elif FC_NC == 6
#define FC_CNT(X) X(A, a) X(B, b) X(C, c) X(D, d) X(E, e) X(H, h)
#define FC_LASTC H
#elif FC_NC == 4
#define FC_CNT(X) X(A, a) X(B, b) X(C, c) X(D, d)
#define FC_LASTC D
#elif FC_NC == 2
#define FC_CNT(X) X(A, a) X(B, b)
#define FC_LASTC B
#else
#error "famcfg.inc: FC_NC is 2, 4, 6, 8 or 10"
#endif
#if FC_NMIX != 1 && FC_NMIX != 3
#error "famcfg.inc: FC_NMIX is 1 or 3"
#endif
#if FC_NAPM != 0 && FC_NAPM != 2
#error "famcfg.inc: FC_NAPM is 0 or 2"
#endif

#ifndef FC_STREQ
#define FC_STREQ
static constexpr bool fc_streq(const char* a, const char* b) { return *a == *b && (!*a || fc_streq(a + 1, b + 1)); }
#endif
struct FC_NAME {
  typedef FCF(_v) V;  // the variables, as the model fills them
  // (whether a decision's coding prefetches the next node's rows, tc_fam's bit_x(): not smn's, the
  // unbound channels' indexes', where the next decision is node + 1 at its length tree's root
  // alone; there those reads were wasted, `f3.dts`'s instructions 3.6% fewer without them)
  static constexpr bool pf = !fc_streq(FC_STR(FC_FAM), "smn");
  // (since format 234 the outside prediction in two more inputs: x23q, the mixers' of the hint's
  // counter, where there is no hint, its stretch times its magnitude, 2^-11, its weights from 0
  // (smn's, abn's, scn's and vpn's, the outside prediction's families without the WAV); f5q, the
  // final mixer's fifth, its stretch, its weight from 0 (theirs, abd's and vqr's))
  static constexpr bool x23q = fc_streq(FC_STR(FC_FAM), "smn") || fc_streq(FC_STR(FC_FAM), "abn") ||
                               fc_streq(FC_STR(FC_FAM), "scn") || fc_streq(FC_STR(FC_FAM), "vpn");
  static constexpr bool f5q = x23q || fc_streq(FC_STR(FC_FAM), "abd") || fc_streq(FC_STR(FC_FAM), "vqr");
  // (since format 254 whether the family codes code_index_nw()'s decisions, its calibration's tables holding FC_PRP's,
  // FC_NW's and FC_DD's kinds too: smn's; the others' to FC_PRP, tc_fam's FC_KF)
  static constexpr bool nwq = fc_streq(FC_STR(FC_FAM), "smn");
  // (the sample families' rows in QN_SLOT's order; the first decision's node, which select() prefetches)
  static constexpr bool qslot = fc_streq(FC_STR(FC_FAM), "smn") || fc_streq(FC_STR(FC_FAM), "smp") || fc_streq(FC_STR(FC_FAM), "smd");
  static INLINE int slot(int node) { return qslot ? QN_SLOT[node] : node; }
  static constexpr int node0 = qslot ? QN_LEN + 1 : 0;
  typedef FCX(T) T;   // the level's tables
  static const char* name() { return FC_STR(FC_FAM); }  // (its dump's, fam.inc)
  static INLINE void make(const V& D, tcx& X) { FCX(make)(D, X); }
  // the counters' type (the level's template of the family declares their
  // tables): cm_cnt2, or cm_cnt2s with their probabilities kept stretched
  typedef typename NoRef<decltype(((T*)nullptr)->FCX(A)[0])>::type Cnt;
  static void init(T& t) { t.FCX(Init)(); }
  static void quit(T& t) { t.FCX(Quit)(); }  // (the tuning build: its tables unmapped)
  static const int ND = FCF(_ND), MND = FCF(_MND), NG = FCF(_NG);
  static const int NC = FC_NC, NMIX = FC_NMIX, NAPM = FC_NAPM;
  // the mixers' inputs: two per counter, the APM's refinement of A's (A's
  // own without APMs), the outside prediction, the bias and the hint's
  // counter, in lanes of 8
  static const int NIN = tc_nin(NC);
  static const int lim[NC], tg[NC];             // the counters' limits and targets
  static const int hc[NC];                      // a counter's index: 0 direct, else hashed into 2^h rows
  static const sz kc[NC];                       // its rows
  static const int rT, mwT, mt, rG, mwG;        // the mantissa's counters and tree, the signs'
  static const int lr, mb, lrm, mbm;            // the mixers' rates
  static const int wp, wq, wo, wa, wf;          // their initial weights (tc_fam's wire())
  static const int lrf, mbf;                    // the final mixer's rate and boost
  static const int lr2, lr3, mb2, mb3;          // mixer 2's and 3's rates and boosts
  static const int hM, hT, hN;                  // mixer 1's, the mantissa's, its mixer's index
  static const sz kM, kT, kN, kG;               // their rows, and the signs'
  // (0 where the shape has not the part, which tc_fam then never reads)
  static const int hS;  // mixer 3's and APM 1's index
  static const sz kS;
  static const sz kW;   // mixer 2's rows (its index is direct)
  static const int hX;  // (since format 234) the final mixer's index, x (hashed past 2^hX rows)
  static const sz kX;
  static const int hF;  // APM 2's index
  static const sz kF;
  static const int rS1, rS2, qs, qf, bw;  // the APMs' rates and widths, and the last one's share
  // the tables, in the order tc_fam takes them
  static void tables(T& t, tc_tabs<Cnt>& b) {
#define FC_TAB(U, l)                                                                                 \
  static_assert(SameType<decltype(+t.FCX(U)), Cnt*>::value, "a family's counters of one type"); \
  b.cnt[i++] = t.FCX(U);
    int i = 0;
    FC_CNT(FC_TAB)
#undef FC_TAB
    b.T = t.FCX(MT), b.G = t.FCX(G);
    b.W = t.FCX(W), b.WC = t.FCX(WC), b.WM = t.FCX(WM), b.WMC = t.FCX(WMC);
#if FC_NMIX > 1
    b.W2 = t.FCX(W2), b.W2C = t.FCX(W2C), b.W3 = t.FCX(W3), b.W3C = t.FCX(W3C);
    b.WF = t.FCX(WF), b.WFC = t.FCX(WFC);
#endif
#if FC_NAPM
    b.S = t.FCX(S), b.F = t.FCX(F);
#endif
  }
};

// a hashed index's bits: 0 where the Volume fits the 2^h rows (direct)
#define FC_HASH(v, h) ((v) > (1LL << tc_hbits(h)) ? tc_hbits(h) : 0)
#define set const int FC_NAME::
#define FC_LIM(U, l) clip(FCX(r##U), 1, CM_TMAX),
set lim[FC_NC] = {FC_CNT(FC_LIM)};
#undef FC_LIM
#define FC_TG(U, l) clip(FCX(mw##U) * TC_MW_UNIT, 0, TC_MW_MAX),
set tg[FC_NC] = {FC_CNT(FC_TG)};
#undef FC_TG
#define FC_HC(U, l) FC_HASH(FCX(l##_Volume), FCX(h##U)),
set hc[FC_NC] = {FC_CNT(FC_HC)};
#undef FC_HC
set rT = clip(FCX(rT), 1, CM_TMAX);
set mwT = clip(FCX(mwT) * TC_MW_UNIT, 0, TC_MW_MAX);
set mt = clip(FCX(mt), 0, TC_MTREE);
set rG = clip(FCX(rG), 1, CM_TMAX);
set mwG = clip(FCX(mwG) * TC_MW_UNIT, 0, TC_MW_MAX);
set lr = clip(FCX(lr), 1, TC_LR_MAX);
set mb = clip(FCX(mb), 0, TC_MB_MAX);
set lrm = clip(FCX(lrm), 1, TC_LR_MAX);
set mbm = clip(FCX(mbm), 0, TC_MB_MAX);
set wp = clip(FCX(wp), 0, 255) << (CM_WBITS - 8);
set wq = clip(FCX(wq), 0, 255) << (CM_WBITS - 8);
set wo = clip(FCX(wo), 0, 255) << (CM_WBITS - 8);
set wa = clip(FCX(wa), 0, 255) << (CM_WBITS - 8);
set wf = clip(FCX(wf), 0, 255) << (CM_WBITS - 8);
set lrf = clip(lr * clip(FCX(lf), 1, 255) / 16, 1, 4 * TC_LR_MAX);
set mbf = clip(mb * clip(FCX(bf), 0, 255) / 16, 0, TC_MB_MAX);
set lr2 = clip(lr * clip(FCX(l2), 1, 255) / 16, 1, TC_LR_MAX);
set lr3 = clip(lr * clip(FCX(l3), 1, 255) / 16, 1, TC_LR_MAX);
set mb2 = clip(mb * clip(FCX(b2), 0, 255) / 16, 0, TC_MB_MAX);
set mb3 = clip(mb * clip(FCX(b3), 0, 255) / 16, 0, TC_MB_MAX);
set hM = FC_HASH(FCX(m_Volume), FCX(hM));
set hT = FC_HASH(FCX(t_Volume), FCX(hT));
set hN = FC_HASH(FCX(n_Volume), FCX(hN));
#if FC_NMIX > 1
set hX = FC_HASH(FCX(x_Volume), FCX(hX));
#else
set hX = 0;
#endif
#if FC_NMIX > 1 || FC_NAPM
set hS = FC_HASH(FCX(s_Volume), FCX(hS));
#else
set hS = 0;
#endif
#if FC_NAPM
set hF = FC_HASH(FCX(f_Volume), FCX(hF));
set rS1 = cm_apm_limit(clip(FCX(rS1), 1, CM_APM_RATE_MAX));
set rS2 = cm_apm_limit(clip(FCX(rS2), 1, CM_APM_RATE_MAX));
set qs = cm_apm_q(FCX(qs));
set qf = cm_apm_q(FCX(qf));
set bw = clip(FCX(bw), 0, TC_BW_ONE);

#else
set hF = 0;
set rS1 = 0;
set rS2 = 0;
set qs = 0;
set qf = 0;
set bw = 0;
#endif
#undef set
#define set const sz FC_NAME::
#define FC_KC(U, l) tc_rows(FCX(l##_Volume), FCX(h##U)),
set kc[FC_NC] = {FC_CNT(FC_KC)};
#undef FC_KC
set kM = tc_rows(FCX(m_Volume), FCX(hM));
set kT = tc_rows(FCX(t_Volume), FCX(hT));
set kN = tc_rows(FCX(n_Volume), FCX(hN));
set kG = (sz)FCX(g_Volume);
#if FC_NMIX > 1 || FC_NAPM
set kS = tc_rows(FCX(s_Volume), FCX(hS));
#else
set kS = 0;
#endif
#if FC_NMIX > 1
set kW = (sz)FCX(w_Volume);
set kX = tc_rows(FCX(x_Volume), FCX(hX));
#else
set kW = 0;
set kX = 0;
#endif
#if FC_NAPM
set kF = tc_rows(FCX(f_Volume), FCX(hF));
#else
set kF = 0;
#endif
#undef set
#undef FC_HASH
// (the shipping build: the mixers' rows as wide as their inputs)
static_assert(Extent<decltype(FC_NAME::T::FCX(W))>::value == 0 ||
                  Extent<decltype(FC_NAME::T::FCX(W))>::value == FC_NAME::kM * FC_NAME::ND * FC_NAME::NIN,
              "famcfg.inc: the template's mixer rows are not as wide as the family's inputs");

// (the counters' vector path, fam.inc, loads and stores 8 bytes at a
// 6-byte counter, 2 past a table's last one: in the shipping build the next
// member's, which no decision writes meanwhile -- the counter tables come
// first and another member after them -- and in the tuning build the 8
// bytes each table is mapped longer, idx2inc.pl)
static_assert(Extent<decltype(FC_NAME::T::FCX(A))>::value == 0 ||
                  offsetof(FC_NAME::T, FCX(FC_LASTC)) + sizeof(FC_NAME::T::FCX(FC_LASTC)) + 2 <= sizeof(FC_NAME::T),
              "famcfg.inc: the last counter table is the last member of the family's tables");

#undef FC_LASTC
#undef FC_CNT
#undef FCF
#undef FCX
#undef FC_CAT
#undef FC_CAT2
#undef FC_STR
#undef FC_STR2
#undef FC_NAME
#undef FC_PFX
#undef FC_FAM
#undef FC_NC
#undef FC_NMIX
#undef FC_NAPM
