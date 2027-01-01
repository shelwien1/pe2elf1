// The model (ttf-2's model.inc, for JPEG): the IDX families (famvars.inc)
// and what each is fed from. Both directions run the same code, which takes
// a value to code (ENC) and returns it (decoding: the value decoded), so the
// model sees the same state at every value.
//
//   ctl        the archive's values: part kinds, lengths
//   bin        bytes: raw parts, header blobs, scan tails (ttf-2's family,
//              with its match model)
//   sd         the scan writer's side information (jwrite.inc)
//   nz ne      counts of nonzero coefficients (jmodel.inc)
//   ac ed dc   coefficient values (jfam.inc's value families, jmodel.inc)
//
// (Included by pjpg.inc, inside namespace pj.)

// A family's tables, mapped: zero is every table's starting state, and a
// page costs memory only once the coder reaches it. (Mapped as pop ones,
// aligned to 2 MB pages, so that tc_huge() can put a large image's on them.)
template <class T>
static T* tc_table() {
  return (T*)tc_map(sizeof(T), "a model table", true);
}
template <class T>
static void tc_untable(T* t) {
  tc_unmap(t, tc_mapsize(sizeof(T), true));
}
// The pages of a table that the coder has not yet reached made 2 MB ones,
// where the system has them: for an image that reaches nearly all of its
// rows, as fewer TLB entries then cover it (photographs of 10 and 20 MP
// coded about 10 % faster)
template <class T>
static void tc_huge(T* t) {
#ifdef TC_HUGE
  if (t && sizeof(T) >= ((sz)1 << 21)) madvise((void*)t, tc_mapsize(sizeof(T), true), MADV_HUGEPAGE);
#else
  (void)t;
#endif
}
// tc_huge() for a table the coder has reached already: the pages made so
// far collapsed into 2 MB ones too, where the system can (MADV_COLLAPSE,
// Linux 6.1 on; elsewhere they stay as they are)
template <class T>
static void tc_huge_now(T* t) {
#ifdef TC_HUGE
  tc_huge(t);
#if !defined(MADV_COLLAPSE) && defined(__linux__)
#define MADV_COLLAPSE 25
#endif
#ifdef MADV_COLLAPSE
  if (t && sizeof(T) >= ((sz)1 << 21)) madvise((void*)t, tc_mapsize(sizeof(T), true), MADV_COLLAPSE);
#endif
#else
  (void)t;
#endif
}

// where the bits go (-v)
enum { STG_CTL, STG_BIN, STG_HDR, STG_SD, STG_NZ, STG_NE, STG_AC, STG_ED, STG_DC, STG_MT, STG_LS, STG_N };
static const char* const kStage[STG_N] = {"archive", "raw bytes", "headers", "side information", "7x7 counts",
                                          "edge counts", "7x7 values", "edge values", "DC values",
                                          "block copies", "lossless samples"};

// what ctl codes (kCtlLl*: a lossless image's, JModel::code_ll_group();
// kCtlTr, version 19: an image coded transposed, PjCoro::code_dct();
// kCtlGap*, version 22: an image's gaps, PjCoro::code_gaps(), Host::gap(); kCtlGapRs version 23,
// kCtlGapDc version 25; kCtlSos, version 26: a scan header libjpeg's, PjCoro::code_blob();
// kCtlRstFill, kCtlRstN, version 27: fill bytes before restart markers, Host::rst();
// kCtlIcc, version 28: an ICC profile's values coded as differences, PjCoro::icc_role();
// kCtlIccKnown, kCtlIccExact, kCtlIccDiff, version 30: a profile coded against a known one,
// iccdict.inc; kCtlIccSig: an APP2 payload opening with the ICC chunks' signature;
// kCtlIccId, version 33: a profile's ID its MD5, PjCoro::icc_idf();
// kCtlRix, kCtlRixV, version 52: a scan's restart interval not its DRI's, PjCoro::walk_write();
// kCtlKtr, kCtlKcrop, kCtlKoX, kCtlKoY, version 55: the transform that turns a kept part to the part's
// frame, and the part's place in it if it is a crop, JModel::tmp_open();
// kCtlKsc, kCtlKsX, kCtlKsY, kCtlKsW, kCtlKsH, version 58: a rectangle of the kept part's pixels
// resampled to the part, JModel::ks_open(); kCtlIccCopy, version 61: an ICC profile's 16-bit grid
// the grid before of its shape and kind exactly, PjCoro::icc_gref(); kCtlNestK, kCtlNestC,
// version 62: a nested image's segments' header, and its piece in each, PjCoro::nest_next(); kCtlNest64,
// kCtlNest64F, version 63: a nested image as base64 text, and the text's form, PjCoro::nest_here();
// kCtlSame, version 65: a part's coefficients the kept part's, JModel::code_planes(); kCtlLsCs,
// version 76: a JPEG-LS image's MAXVAL below 2^P - 1 as CharLS codes it, PjCoro::verify_jpeg();
// kCtlZrl, kCtlZrlM, version 81: a sequential scan's blocks ending their zeros with ZRLs,
// and how, PjCoro::walk_write(); kCtlLlA, kCtlLlL, version 82: the lossless image a lossless
// image continues below, whether it continues the one before to its left, JModel::code_ll_group();
// kCtlVh, version 83: whether a plane's values take its exact values' histograms, JModel::code_planes();
// kCtlVo, version 85: whether a plane's values take komla-jpeg -3's contexts from its first row, JModel::code_planes();
// kCtlVm, version 86: whether a plane's blocks take the match model, JModel::code_planes();
// kCtlVi, kCtlVx, version 88: whether a plane's blocks take offsets, its lines' pitch, and its characters', JModel::code_planes();
// kCtlSosT, version 97: a jpegli scan header's tables, PjCoro::code_blob(); kCtlDif, kCtlFirst,
// version 100: the plane a plane is coded as the difference from, and the plane coded first,
// JModel::planes_dif(); kCtlKb, version 103: whether a plane's blocks take the flag whether each
// is the kept part's, JModel::code_planes(); kCtlLlOff, version 105: the offset added to a
// lossless image's samples while they are coded, JModel::code_ll(); kCtlLlMap, kCtlLlMapG,
// version 107: the count of a lossless image's map of values, a value's distance from the one
// before, JModel::ll_vmap_code(); kCtlRefG, kCtlRefL, kCtlRefS, version 110: the bytes between an
// earlier image and the part after a kPartRef part, that image's length, and how it is kept,
// PjCoro::ref_find(); kCtlKss, version 112: whether a part of the kept part's shape takes a
// rectangle of it, JModel::ks_open(); kCtlChunk, version 114: the lengths of an HTTP text's
// chunks, less 1, PjCoro::tx_head(); kCtlRefT, version 114: whether the earlier image a
// kPartRef part takes is one in a text, PjCoro::ref_find(); kCtlEp, version 135: whether a
// plane's edges are coded place by place, JModel::code_planes(); kCtlRs, version 154: whether a
// part is coded from the trained start again, JModel::code_planes())
enum {
  kCtlPart, kCtlRawLen, kCtlBlobLen, kCtlTailLen, kCtlDht, kCtlDqt, kCtlHufN, kCtlNest,
  kCtlLlPer, kCtlLlZero, kCtlLlBits, kCtlLlRow, kCtlQt, kCtlQtVal, kCtlStA, kCtlStL, kCtlTmp, kCtlMvX, kCtlMvY, kCtlKeepS, kCtlKern,
  kCtlTextLen, kCtlTextForm, kCtlTr, kCtlGaps, kCtlGapScan, kCtlGapMcu, kCtlGapRun, kCtlGapLen, kCtlGapRs, kCtlGapDc, kCtlSos, kCtlRstFill, kCtlRstN, kCtlIcc, kCtlIccKnown, kCtlIccExact, kCtlIccDiff, kCtlIccSig, kCtlIccId, kCtlTone, kCtlToneV, kCtlLmv, kCtlLmvT, kCtlRix, kCtlRixV, kCtlKtr, kCtlKcrop, kCtlKoX, kCtlKoY, kCtlKsc, kCtlKsX, kCtlKsY, kCtlKsW, kCtlKsH, kCtlIccCopy, kCtlNestK, kCtlNestC, kCtlNest64, kCtlNest64F, kCtlSame, kCtlLsCs, kCtlZrl, kCtlZrlM, kCtlLlA, kCtlLlL, kCtlVh, kCtlVo, kCtlVm, kCtlVi, kCtlVx, kCtlSosT, kCtlDif, kCtlFirst, kCtlKb, kCtlLlOff, kCtlLlMap, kCtlLlMapG, kCtlRefG, kCtlRefL, kCtlRefS, kCtlKss, kCtlChunk, kCtlRefT, kCtlEp, kCtlRs, kCtlN
};
// part kinds
// (kPartGaps, version 22: the JPEG part after it has gaps; kPartRef, version 110: the JPEG part
// after it takes an earlier image of the output as the kept part, PjCoro::ref_find(); kPartFlat,
// version 126: 65536 bytes as they are, PjCoro::raw_part())
enum { kPartEnd, kPartRaw, kPartJpeg, kPartJpegCut, kPartJpegKept, kPartJpegKeptS, kPartText, kPartGaps, kPartRef, kPartFlat };
// the byte classes of bin (sect): raw bytes, APPn and COM, DQT, DHT, the
// other segments, scan tails
enum { kSectRaw, kSectApp, kSectDqt, kSectDht, kSectHdr, kSectTail };
// what sd codes (kind)
enum { kSdPadOnes, kSdPadBit, kSdEob, kSdTail };

static INLINE int ql(i64 v) {
  int q = tc_qlog(v);
  return q > 31 ? 31 : q;
}

// The match model of a stream of bytes (ttf-2's): where the last k bytes
// were seen before (k the long order, else k2), the byte that came after
// them there, as long as the bytes go on as they did (len, the bytes that
// agree); after one that does not, the place past it, as though it were one
// byte changed, while no k-gram finds better (len 1).
struct MatchModel {
  u8* ring;
  u64 mask, pos, ptr, miss;
  u64 *ht, *ht2;  // (ring and these mapped: zeros, a page only once touched)
  u32 rbits, hbits;
  int k, k2, len;
  cm_cnt mc[16];  // whether its bit is right, by its length (lenc())
  //  The last n bytes' sums b_1 K + b_2 K^2 + .. + b_n K^n (b_i the byte i
  //  back, plus 1), kept as bytes come (the ring's start reads as zeros):
  //  for the hashes of k and k2 bytes (sk, sk2), and of 6 and 5 (s6, s5:
  //  byte()'s contexts). pk is K^(n+1) for each, nk n K^n.
  static constexpr u32 KH = 0x2F0F3E35u;
  static constexpr u64 K6 = 0x9E3779B97F4A7C15ull, K5 = 0xD6E8FEB86659FD93ull;
  u32 sk, sk2, pk, pk2, nk, nk2;
  u64 s6, s5, p6, p5;
  template <class T> static T power(T K, int n) {
    T r = 1;
    while (n-- > 0) r *= K;
    return r;
  }
  template <class T> static T ones(T K, int n) {
    T s = 0;
    for (int i = n; i >= 1; i--) s = (s + 1) * K;
    return s;
  }
  void Init(int kk, int kk2, u32 rb, u32 hb) {
    rbits = rb, hbits = hb;
    ring = (u8*)tc_map((sz)1 << rbits, "the match model");
    mask = ((u64)1 << rbits) - 1;
    pos = ptr = miss = 0;
    ht = (u64*)tc_map(sizeof(u64) << hb, "the match model");
    ht2 = (u64*)tc_map(sizeof(u64) << hb, "the match model");
    k = kk;
    k2 = kk2;
    len = 0;
    memset(mc, 0, sizeof mc);
    sk = ones(KH, k), sk2 = ones(KH, k2), s6 = ones(K6, 6), s5 = ones(K5, 5);
    pk = power(KH, k + 1), pk2 = power(KH, k2 + 1), p6 = power(K6, 7), p5 = power(K5, 6);
    nk = (u32)k * power(KH, k), nk2 = (u32)k2 * power(KH, k2);
  }
  void Quit() {
    if (ring) tc_unmap(ring, (sz)1 << rbits), tc_unmap(ht, sizeof(u64) << hbits), tc_unmap(ht2, sizeof(u64) << hbits);
    ring = nullptr, ht = ht2 = nullptr;
  }
  u8 at(u64 p) const { return ring[p & mask]; }
  int expected() const { return len ? at(ptr) : -1; }
  int lenc() const {
    if (len < 8) return len;
    int b = 0;
    for (int l = len >> 3; l > 1; l >>= 1) b++;
    return b > 7 ? 15 : 8 + b;
  }
  //  (the hash of the last n bytes: n K^n + their sum, mixed)
  u32 hk(u32 s) const { return (s ^ (s >> 15)) >> (32 - hbits); }
  void find(u64* t, int n, u32 s) {
    if (pos < (u64)n) return;
    u32 h = hk(s);
    u64 q = t[h];
    t[h] = pos + 1;
    if (!q || len > 1) return;
    q--;
    if (pos - q >= mask || q < (u64)n) return;
    for (int i = 1; i <= n; i++)
      if (at(q - i) != at(pos - i)) return;
    ptr = q, len = n;
  }
  void update(u8 c) {
    if (len) {
      if (at(ptr) == c && pos - ptr < mask)
        len += len < 65535, ptr++;
      else
        miss = len > 8 ? ptr + 1 : 0, len = 0;
    } else
      miss = 0;
    sk = (sk + c + 1) * KH - (at(pos - k) + 1u) * pk;
    sk2 = (sk2 + c + 1) * KH - (at(pos - k2) + 1u) * pk2;
    s6 = (s6 + c + 1) * K6 - (at(pos - 6) + 1u) * p6;
    s5 = (s5 + c + 1) * K5 - (at(pos - 5) + 1u) * p5;
    ring[pos & mask] = c;
    pos++;
    if (miss && pos - miss < mask) ptr = miss, len = 1;
    find(ht, k, nk + sk);
    if (k2 < k) find(ht2, k2, nk2 + sk2);
  }
};

template <int f_DEC, class LV>
struct Model : tc_rc<f_DEC> {
  static constexpr int ENC = f_DEC == 0;
#define H_FAM(F)                       \
  typename tc_fam_of<f_DEC, typename LV::F>::type f_##F; \
  typename LV::F::T* t_##F;
  PJ_FAMS(H_FAM)
#undef H_FAM
#define H_VFAM(F)                      \
  jv_fam<f_DEC, typename LV::F> v_##F; \
  typename LV::F::T* t_##F;
  PJ_VFAMS(H_VFAM)
#undef H_VFAM
  ErrTrap* run_trap;
  // (version 77) the range coder the families code through: this run's, or
  // a part's stream of its own (rewire(); JModel's luma and chroma states)
  tc_rc<f_DEC>* rco_;
  bool vhuge_;  // vhuge() done
  u8 vtook_;    // the other set's families a plane took (vtake()), by bit
  bool primed_;  // the trained start (archive version 29 on; prior.inc)
  bool rawm_;    // (version 79) -r: a raw part's bytes are RAW's, not bin's

  MatchModel mb_;
  u64 ctl_last_[kCtlN];
  u8 binpos_;
  u32 word_;  // bin's wd: the hash of the word that ends here
  u64 line_, line0_;  // where this line and the one before start (mb_.pos)
  u32 word0_;         // the word before (word_ as it ended)
  u8 lc_;             // bin's lc
  u8 win_[64];        // the last 64 bytes (from word_add()), and how often
  u8 wcnt_[256];      // each value is among them, and how many values are
  u32 wpos_, wnd_;
  int sd_hist_[4];
  // (version 118) a progressive AC scan's end-of-band decisions (kSdEob):
  // one adaptive probability each of 16 contexts (the rule, the scan's
  // kind, the last two decisions), P(1) in 22 bits and how many it has
  // seen (to kSdLim), not sd's model
  u32 sdp_[16];
  u16 sdn_[16];
  static const int kSdLim = 255;
  // (version 80) bin's records (byte(), word_add()): the last four places
  // of each byte value (rcp_[0] the latest), the record length found
  // (rlen_, 0 none) and the one being counted (rcand_, rcnt_ times), how
  // many of the last 64 bytes are control bytes (nbin_)
  u64 rcp_[4][256];
  u64 rlen_, rcand_;
  int rcnt_;
  u32 nbin_;

  void Init() {
    tc_rc<f_DEC>::Init();
#define H_INIT(F) f_##F.Init(), t_##F = nullptr;
    PJ_FAMS(H_INIT)
#undef H_INIT
#define H_VINIT(F) v_##F.Init(), t_##F = nullptr;
    PJ_VFAMS(H_VINIT)
#undef H_VINIT
    run_trap = nullptr;
    rco_ = this;
    vhuge_ = false, vtook_ = 0, primed_ = rawm_ = false;
    memset(&mb_, 0, sizeof mb_);  // (size_class() makes it)
    memset(ctl_last_, 0, sizeof ctl_last_);
    binpos_ = 0;
    word_ = 0;
    line_ = line0_ = 0;
    word0_ = 0;
    lc_ = 0;
    memset(win_, 0, sizeof win_);
    memset(wcnt_, 0, sizeof wcnt_);
    wcnt_[0] = 64;  // (the window starts as 64 zeros)
    wpos_ = 0, wnd_ = 1;
    memset(sd_hist_, 0, sizeof sd_hist_);
    for (int i = 0; i < 16; i++) sdp_[i] = 1u << 21, sdn_[i] = 0;
    memset(rcp_, 0, sizeof rcp_);
    rlen_ = rcand_ = 0, rcnt_ = 0;
    nbin_ = 64;  // (the window's 64 zeros)
  }
  // The match model's start, the same on both sides: EXIF's two openings
  // and a JPEG header as the IJG library writes one (JFIF, the quantization
  // tables of quality 75, a frame header, the four Huffman tables of K.3, a
  // scan header), so that bytes that repeat them -- an image coded as raw
  // bytes, cut short or damaged, or the header blob's own bytes -- are
  // matched from their start; with iccp (version 34), then iccdict.inc's
  // eight profiles, for an input with a profile not among them; with meta
  // (version 32), then the text of metaprime.inc, for an input that holds
  // XMP. Only the match model sees them.
  void prime(bool meta, bool iccp) {
    static const u8 kExif[] = {'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0,   '*', 0, 0, 0, 8, 0,   0,
                               'E', 'x', 'i', 'f', 0, 0, 'I', 'I', '*', 0,   8, 0, 0, 0, 0xFF, 0xD9};
    static const u8 kJfif[] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    static const u8 kSof[] = {0xFF, 0xC0, 0, 0x11, 8, 0, 0x10, 0, 0x10, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
    static const u8 kSos[] = {0xFF, 0xDA, 0, 0x0C, 3, 1, 0, 2, 0x11, 3, 0x11, 0, 0x3F, 0};
    auto put = [this](const u8* p, int n) {
      for (int i = 0; i < n; i++) mb_.update(p[i]);
    };
    put(kExif, sizeof kExif);
    put(kJfif, sizeof kJfif);
    for (int t = 0; t < 2; t++) {
      u8 q[5 + 64] = {0xFF, 0xDB, 0, 0x43, (u8)t};
      jstd_qtab(t, 75, q + 5);
      put(q, sizeof q);
    }
    put(kSof, sizeof kSof);
    for (int t = 0; t < 2; t++)
      for (int c = 0; c < 2; c++) {
        const jstd_huff& h = jstd_huffs[c][t];
        u8 m[5] = {0xFF, 0xC4, (u8)((h.n + 3) >> 8), (u8)(h.n + 3), (u8)(c << 4 | t)};
        put(m, 5);
        put(h.p, h.n);
      }
    put(kSos, sizeof kSos);
    if (iccp)
      for (u32 k = 0; k < kIccKnown31; k++) put(kIccKnown[k].p, (int)kIccKnown[k].n);
    if (meta) put((const u8*)kMetaPrime, (int)sizeof kMetaPrime - 1);
  }
  void Quit() {
#define H_QUIT(F)                               \
  f_##F.Quit();                                 \
  if (t_##F) {                                  \
    LV::F::quit(t_##F);                         \
    tc_untable(t_##F);                          \
    t_##F = nullptr;                            \
  }
    PJ_FAMS(H_QUIT)
#undef H_QUIT
#define H_VQUIT(F)                              \
  v_##F.Quit();                                 \
  if (t_##F) {                                  \
    LV::F::quit(t_##F);                         \
    tc_untable(t_##F);                          \
    t_##F = nullptr;                            \
  }
    PJ_VFAMS(H_VQUIT)
#undef H_VQUIT
    mb_.Quit();
  }
  // the families' numbers, and what one's mixers start from: r (prior.inc's),
  // or in pjpg p what it has learnt (ptab.inc)
#define H_NUM(F) kFam_##F,
  enum { PJ_FAMS(H_NUM) PJ_VFAMS(H_NUM) kFams };
#undef H_NUM
  static INLINE PriorRef<i32> start_of(int f, PriorRef<i32> r) { return ENC && prior_train ? prior_train->jp[f].ref() : r; }
  // the tables, mapped, as the run starts; primed, the mixers' and the
  // fits' trained weights (prior.inc) in place of their plain start, and
  // the mixers' rates of that start (prime(); else rates() of the plain one)
  void start(bool primed) {
    primed_ = primed;
#define H_MAP(F)                                                                       \
  if (!decltype(f_##F)::kOwn) t_##F = tc_table<typename LV::F::T>(), LV::F::init(t_##F); \
  H_START(F)
#define H_START(F)                                                                     \
  f_##F.wire(t_##F, rco_);                                                             \
  if (primed_) {                                                                       \
    f_##F.prime(start_of(kFam_##F, prior_ref(jp_##F)));                                \
    if (ENC && prior_train) f_##F.prime_cnt(prior_train->jc[kFam_##F].ref());          \
    else f_##F.prime_cnt(prior_ref(jc_##F));                                           \
  } else                                                                               \
    f_##F.rates(false);                                                                \
  if (ENC && prior_train) f_##F.learn(prior_train->jp + kFam_##F, prior_train->jc + kFam_##F);
    PJ_FAMS(H_MAP)
#undef H_MAP
#define H_VMAP(F)                                                                    \
  t_##F = tc_table<typename LV::F::T>(), LV::F::init(t_##F), v_##F.wire(t_##F, rco_); \
  H_VSTART(F)
#define H_VSTART(F)                                                                  \
  if (primed_) {                                                                     \
    v_##F.prime(start_of(kFam_##F, prior_ref(jp_##F)));                              \
    if (ENC && prior_train) {                                                        \
      v_##F.prime_apm(prior_train->ja[kFam_##F].ref());                              \
      v_##F.prime_cnt(prior_train->jc[kFam_##F].ref());                              \
    } else {                                                                         \
      v_##F.prime_apm(prior_ref(ja_##F));                                            \
      v_##F.prime_cnt(prior_ref(jc_##F));                                            \
    }                                                                                \
  } else                                                                             \
    v_##F.rates(false);                                                              \
  if (ENC && prior_train) v_##F.learn(prior_train->jp + kFam_##F, prior_train->ja + kFam_##F, prior_train->jc + kFam_##F);
    PJ_VMAIN(H_VMAP)
  }
  // (version 154) the families that code coefficients as start() made them:
  // nz and ne, and ac, ed and dc, in place where they can be (jv_fam::
  // again()), else mapped anew; the other value set's tables given back,
  // for valt_map() (JModel::state_new())
  void restart() {
#define H_RST(F)                                              \
  f_##F.Quit(), f_##F.Init();                                 \
  LV::F::quit(t_##F), memset((void*)t_##F, 0, sizeof *t_##F); \
  LV::F::init(t_##F);                                         \
  H_START(F)
    H_RST(nz)
    H_RST(ne)
#undef H_RST
#undef H_START
#define H_VRST(F)                                                   \
  if (!primed_ || (ENC && prior_train) || !v_##F.again()) {         \
    v_##F.Quit(), LV::F::quit(t_##F), tc_untable(t_##F);            \
    v_##F.Init();                                                   \
    H_VMAP(F)                                                       \
  } else {                                                          \
    H_VSTART(F)                                                     \
  }
    PJ_VMAIN(H_VRST)
#undef H_VRST
#define H_VBACK(F) \
  if (t_##F) v_##F.Quit(), LV::F::quit(t_##F), tc_untable(t_##F), t_##F = nullptr, v_##F.Init();
    PJ_VALT(H_VBACK)
#undef H_VBACK
    vhuge_ = false, vtook_ = 0;
  }
  // the other value sets' tables, mapped (once) as a plane first runs its
  // trial: an archive of small images never takes their memory
  void valt_map() {
    if (t_ah) return;
    PJ_VALT(H_VMAP)
  }
  // the lossless family's table, mixers and APMs, mapped (once) as the first
  // lossless image starts: an archive of JPEG images never takes their
  // memory (version 72's selectors made them 0.7 MB)
  void vll_map() {
    if (t_ls) return;
    PJ_VLL(H_VMAP)
#undef H_VMAP
#undef H_VSTART
#define H_HUGE(F) v_##F.unpack(), tc_huge(t_##F);
    if (vhuge_) PJ_VLL(H_HUGE)
#undef H_HUGE
  }
  // the value families' tables on 2 MB pages from here on (tc_huge()), their
  // rows where their contexts put them (jv_fam::unpack()); the other set's
  // (ah, eh, dh) only those a plane takes (vtake()): a trial that keeps ac,
  // ed and dc reaches few of their pages, which as 2 MB ones were all made
  // (a 48 MP photograph's peak 271 MB, now 183)
  void vhuge() {
    if (vhuge_) return;
    vhuge_ = true;
#define H_HUGE(F) v_##F.unpack(), tc_huge(t_##F);
    PJ_VMAIN(H_HUGE)
    PJ_VLL(H_HUGE)  // (ls's where mapped already; else vll_map())
#undef H_HUGE
    const u8 k = vtook_;
    vtook_ = 0;
    for (int f = 0; f < 3; f++)
      if (k >> f & 1) vtake(f);
  }
  // a plane codes family f (0 ac, 1 ed, 2 dc) in the other set, or learns
  // it there over all of its blocks (a sequence's frame): that set's table
  // on 2 MB pages, those made in the trial collapsed, and its rows where
  // their contexts put them, where vhuge()
  void vtake(int f) {
    if (vtook_ >> f & 1) return;
    vtook_ |= (u8)(1 << f);
    if (!vhuge_) return;
    if (f == 0) v_ah.unpack(), tc_huge_now(t_ah);
    if (f == 1) v_eh.unpack(), tc_huge_now(t_eh);
    if (f == 2) v_dh.unpack(), tc_huge_now(t_dh);
  }
  INLINE void stage(int s) { rco_->tc_stage = s; }
  // (version 77) the families' coder from here on r (the families mapped
  // later are wired to it too)
  void rewire(tc_rc<f_DEC>* r) {
    rco_ = r;
#define H_RW(F) \
  if (t_##F || decltype(f_##F)::kOwn) f_##F.rc = r;
    PJ_FAMS(H_RW)
#undef H_RW
#define H_VRW(F) \
  if (t_##F) v_##F.rc = r;
    PJ_VFAMS(H_VRW)
#undef H_VRW
  }

  // a tree of nbits decisions of family f (select()ed): v coded, or decoded
  template <class F>
  INLINE int tree(F& f, int nbits, int v) {
    int node = 1;
    for (int i = nbits - 1; i >= 0; i--) node = node * 2 + f.bit(node, ENC && (v >> i & 1));
    return node - (1 << nbits);
  }

  // --- the archive's values
  // The input's size class, first in the stream: the bit length of its size
  // (n, compressing; decompressing, 0), 10 to 25, as 4 bits as they are.
  // The byte model's tables are sized by it: the counters' slots and the
  // match model's hash, so that a small input touches few pages. Then
  // (version 32: meta 0 or 1, the compressor's) a bit as it is: whether the
  // match model starts with metadata's text too (prime()); then (version
  // 34: iccp, the same) whether it starts with the known ICC profiles too.
  // Then (version 109: hp 0 or 1, the compressor's, the archive's back)
  // whether the byte model starts taught typical headers (PjCoro::hdr_prime()): 0 at 1/64 (6 bits; an archive with a
  // JPEG 0.02 bits).
  int size_class(u64 n, int meta, int iccp, int& hp) {
    stage(STG_CTL);
    int c = 0;
    while (c < 64 && n >> c) c++;
    c = c < 10 ? 0 : c > 25 ? 15 : c - 10;
    int v = 0;
    for (int i = 3; i >= 0; i--) v = v * 2 + tc_bit(this, CM_PHALF, ENC && (c >> i & 1));
    c = v + 10;
    meta = tc_bit(this, CM_PHALF, ENC && meta);
    iccp = tc_bit(this, CM_PHALF, ENC && iccp);
    hp = (int)tc_bit(this, CM_PONE / 64, ENC && hp);
    f_bin.size_class(c, !hp, hp ? f_bin.kSlotMinJ : f_bin.kSlotMin);
    mb_.Quit();
    mb_.Init(12, 4, 22, c + 1 < 20 ? c + 1 : 20);
    prime(meta > 0, iccp > 0);
    line_ = line0_ = mb_.pos;
    return c;
  }
  i64 ctl(int fld, i64 v) {
    stage(STG_CTL);
    H_ctl_v D;
    D.fld = fld;
    D.p1 = ql((i64)ctl_last_[fld]);
    tcx X;
    f_ctl.make(D, X);
    v = f_ctl.code(X, ENC ? v : 0);
    ctl_last_[fld] = (u64)v;
    //  (the byte model told how many bytes follow: a raw part, a header blob;
    //  with -r a raw part's are none of its own)
    if ((fld == kCtlRawLen && !rawm_) || fld == kCtlBlobLen) f_bin.reserve((sz)v + (fld == kCtlRawLen), fld == kCtlRawLen);
    return v;
  }
  // a byte as it is (the CRC's)
  u32 plain_byte(u32 b) {
    stage(STG_CTL);
    if (ENC && this->tc_verbose) this->tc_bits[STG_CTL] += 8 << 16;
    return this->rc_Byte(b);
  }
  // (version 126) n bytes as they are (a kPartFlat part's): the n at p
  // coded, or decoded into q
  void flat_bytes(const u8* p, u8* q, size_t n) {
    stage(STG_BIN);
    if (ENC && this->tc_verbose) this->tc_bits[STG_BIN] += (u64)n << 19;
    if (ENC)
      for (size_t i = 0; i < n; i++) this->rc_Byte(p[i]);
    else
      this->rc_Bytes(q, n);
  }

  // --- bytes (bin): sect the class, pos the place in the segment
  // (ab >= 0: a context of the caller's in place of the byte above; b4 >=
  // 0, another in place of the byte 4 back)
  u32 byte(int sect, int pos, u32 c, int ab = -1, int b4o = -1) {
    stage(sect == kSectRaw ? STG_BIN : STG_HDR);
    const MatchModel& m = mb_;
    u8 b1 = m.at(m.pos - 1), b2 = m.at(m.pos - 2), b3 = m.at(m.pos - 3), b4 = m.at(m.pos - 4);
    H_bin_v D;
    D.c1 = b1;
    D.c2 = b1 | b2 << 8;
    D.c3 = (int)(((u32)b1 | (u32)b2 << 8 | (u32)b3 << 16) * 0x9E3779B1u >> 16);
    D.c4 = (int)(((u32)b1 | (u32)b2 << 8 | (u32)b3 << 16 | (u32)b4 << 24) * 0x85EBCA77u >> 16);
    D.c6 = (int)(m.s6 >> 48);
    D.c5 = (int)(m.s5 >> 48);
    const u64 col = m.pos - line_;
    D.col = col > 255 ? 255 : (int)col;
    D.ab = ab >= 0 ? ab : col < line_ - line0_ ? m.at(line0_ + col) : 0;
    D.lc = lc_;
    D.nd = (int)(wnd_ >> 2);
    D.w2 = (int)((word_ ^ word0_ * 0x2C1B3C6Du) * 0x9E3779B1u >> 16);
    D.pos = sect == kSectRaw ? binpos_ & 3 : pos > 3 ? 3 : pos;
    D.b2 = b2;
    D.b4 = b4o >= 0 ? b4o : b4;
    int e = m.expected();
    D.mb = e < 0 ? 256 : e;
    D.ml = m.lenc();
    D.sect = sect;
    D.wd = (int)(word_ >> 16);
    // (version 80) in a record -- binary data (a control byte among the
    // last 64, or a line of more than 255 bytes) where a record length was
    // found (word_add()), the caller giving no context of its own -- the
    // byte one record back (r1) as the byte above, the word's context
    // (index a) r1 and the byte two records back (r2), c5's hash r1, r2
    // and the byte before, c6's r1, the byte before and the place in the
    // record (its low 4 bits): paq8px's record model in the contexts of
    // text and words, which binary data does not use. An ICC profile's
    // tables that are no 16-bit grids (lut8, CMYK CLUTs) 6 to 18 % smaller,
    // a DNG's float tables and uncompressed preview 9 to 18 %, executables
    // 2 to 3 %, an uncompressed TIFF 5 %
    if (ab < 0 && rlen_ && (col > 255 || nbin_) && m.pos >= 2 * rlen_) {
      const u32 r1 = m.at(m.pos - rlen_), r2 = m.at(m.pos - 2 * rlen_), rc = (u32)(m.pos % rlen_) & 15;
      D.ab = (int)r1;
      D.wd = (int)(r1 | r2 << 8);
      D.c5 = (int)((r1 | r2 << 8 | (u32)b1 << 16) * 0x85EBCA77u >> 16);
      D.c6 = (int)((r1 | (u32)b1 << 8 | rc << 16) * 0x9E3779B1u >> 16);
    }
    tcx X;
    f_bin.make(D, X);
    c = byte_tree(f_bin, X, mb_, c);
    word_add(c);
    binpos_++;
    this->rco_->tc_syms[this->rco_->tc_stage]++;
    return c;
  }
  // a byte that both sides know already (a standard table's): only the
  // match model sees it
  void byte_known(u32 c) { mb_.update((u8)c), word_add(c); }
  // (version 98) after the byte model's start (PjCoro::hdr_prime()): no
  // record length (records as at the start, those of its headers' bytes
  // forgotten; its words, lines and window kept, as is the match model's
  // history)
  void bin_settle() {
    memset(rcp_, 0, sizeof rcp_);
    rlen_ = rcand_ = 0, rcnt_ = 0;
  }
  INLINE void word_add(u32 c) {
    {
      // (version 80) a record length r (paq8px's RecordModel): a byte
      // value seen at four places r apart (five if r is 32 or less), r
      // from 2 to 65535; r is bin's record length (byte()) once found 5
      // times running, until another is
      const u32 b = c & 255;
      const u64 p = mb_.pos - 1, r = p - rcp_[0][b];  // (after mb_.update(c))
      if (r > 1 && r < 65536 && r == rcp_[0][b] - rcp_[1][b] && r == rcp_[1][b] - rcp_[2][b] && (r > 32 || r == rcp_[2][b] - rcp_[3][b])) {
        if (r != rcand_)
          rcand_ = r, rcnt_ = 0;
        else if (++rcnt_ > 3)
          rlen_ = r;
      }
      rcp_[3][b] = rcp_[2][b], rcp_[2][b] = rcp_[1][b], rcp_[1][b] = rcp_[0][b], rcp_[0][b] = p;
    }
    {
      u8& o = win_[wpos_++ & 63];
      // (version 80) control bytes: 0-8, 11, 12, 14-31, 127
      auto ctrl = [](u32 x) { return x < 9 || x == 11 || x == 12 || (x >= 14 && x < 32) || x == 127; };
      nbin_ += (u32)ctrl(c & 255) - (u32)ctrl(o);
      wnd_ -= --wcnt_[o] == 0;
      wnd_ += wcnt_[c & 255]++ == 0;
      o = (u8)c;
    }
    if (c == '\n')
      line0_ = line_, line_ = mb_.pos, lc_ = 0;  // (after mb_.update(c))
    else if (!lc_ && c != ' ' && c != '\t')
      lc_ = (u8)c;
    u32 l = c | 0x20;
    if ((c >= '0' && c <= '9') || (l >= 'a' && l <= 'z'))
      word_ = (word_ + l + 1) * 0x9E3779B1u;
    else if (word_)
      word0_ = word_, word_ = 0;
  }
  // a byte through family f's tree, with the match model m's prediction
  template <class F>
  u32 byte_tree(F& f, const tcx& X, MatchModel& m, u32 c) {
    f.select(X);
    int e = m.expected(), l = m.lenc();
    u32 node = 1;
    for (int i = 7; i >= 0; i--) {
      int eb = e >= 0 && (u32)(e | 256) >> (i + 1) == node ? e >> i & 1 : -1;
      int pc = m.mc[l].P();
      f.prp = eb < 0 ? -1 : eb ? CM_PONE - pc : pc;
      int b = f.bit((int)node, (ENC || this->rco_->tc_dry) && (c >> i & 1));
      if (eb >= 0) m.mc[l].upd(b != eb, 255, 0);
      node = node * 2 + (u32)b;
    }
    f.prp = -1;
    m.update((u8)node);
    return node & 255;
  }

  // (version 118) an end-of-band decision: aux the rule (libjpeg's
  // decision), sk the scan's kind
  int eob_bit(int aux, int sk, int bit) {
    const int k = (aux ? 8 : 0) + (sk > 3 ? 4 : 0) + sd_hist_[kSdEob];
    u32& p = sdp_[k];
    u32 f = ((1u << 22) - p) >> 7;  // P(0) in 15 bits
    f = f < 1 ? 1 : f > 32767 ? 32767 : f;
    uint b = (uint)(bit != 0);  // (decompressing, decoded below but in a dry run)
    tc_rc<f_DEC>* const r = rco_;
    if (!r->tc_dry) {
      if (!f_DEC && r->tc_verbose) {
        const u32 p12 = f >> 3;
        r->tc_bits[STG_SD] += pj_cost12[b ? 4096 - p12 : p12];
      }
      r->rc_Process(f, b);
    }
    const i32 t = b ? (i32)(1u << 22) : 0;
    p = (u32)((i32)p + (t - (i32)p) / (i32)(sdn_[k] + 2));
    if (sdn_[k] < kSdLim) sdn_[k]++;
    sd_hist_[kSdEob] = (sd_hist_[kSdEob] * 2 + (int)b) & 3;
    r->tc_syms[STG_SD]++;
    return (int)b;
  }
  // --- side information (sd): one decision of kind, aux its detail, sk the
  // scan kind
  int side(int kind, int aux, int sk, int bit) {
    stage(STG_SD);
    if (kind == kSdEob) return eob_bit(aux, sk, bit);
    H_sd_v D;
    D.kind = kind;
    D.aux = aux > 7 ? 7 : aux;
    D.hist = sd_hist_[kind];
    D.sk = sk;
    tcx X;
    f_sd.make(D, X);
    f_sd.select(X);
    bit = f_sd.bit(1, ENC && bit);
    sd_hist_[kind] = (sd_hist_[kind] * 2 + bit) & 3;
    this->rco_->tc_syms[STG_SD]++;
    return bit;
  }
};
