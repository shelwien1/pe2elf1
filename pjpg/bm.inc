// bm.inc -- bin's byte model: the family of bytes (famvars.inc's bin, a
// byte's tree of 255 nodes) in a form of its own, with tc_fam's interface
// and bin.idx's contexts and parameters (IDX/l3/bin.idx through famcfg.inc),
// built for what a byte costs in memory reads and instructions:
//
//  - each counter is 32 bits: P(0) in 16 bits and its count in 8 (bm_upd),
//    and a context's counters for the 15 nodes of a nibble are one slot of
//    64 bytes, one cache line: the first nibble's slot by the context (run
//    0), the second's by the context and the first nibble (runs 1-16);
//  - seven of the ten tables have a cell of coder0i's counter (acnt.inc) by
//    each counter too, which learns its rate and its weight: four contexts
//    (kAcT) give the mixers both, three only the cell's (kAcX). (The other
//    three, orders 2, 5 and 6 of mostly few bytes each, lost by it);
//  - a table whose index has few contexts has a slot for each context and
//    run (17 a context, direct); the others hash a context to a page of 64
//    slots, as many pages as the input's size class asks, and its runs to
//    17 slots in a row there (one page, one TLB entry, for a byte), and a
//    slot's place 0 holds the tag of the context and run it holds: another
//    one takes it over, from zero;
//  - the mixers' inputs: the ten tables' P stretched, four more of the
//    cells', the match model's prediction and the bias, 16 in all, so that
//    a mixer's row is a cache line; three mixers (by
//    the m, w and s indices; on noise, the third by t) and a final one
//    (by node), kalman.inc's; a covariance (512 bytes) for each row of the
//    first two, and for the third, 4.2 million rows, 65,536 that they
//    share (2 GB for one each: book1, wcc386 and three more the same size
//    to 0.01 %);
//  - an SSE by f, refining the final probability by the final mixer's
//    output;
//  - the mixers and the SSE learn only from final errors over kTSkip, the
//    counters from those over kCSkip: most bits of data that the model
//    foresees well cost neither;
//  - while a node is coded, the rows of its children are fetched, and at
//    the first nibble's last level the second nibble's slots (coding, those
//    of the child the bit leads to; decoding, of both); and the inputs of
//    the child (decoding, of both children) are made, so that they do not
//    wait for the bit.
//
// Each row of a mixer or the SSE is by its context and the node's place in
// the context's 256 (npos(): the first nibble's 15 nodes, then each
// subtree's 15), so that a byte reads two runs of a context's rows.
//
// The AVX2 paths and the plain ones give the same numbers.
//
// (Included by pjpg.inc and IDX/famtune.cpp after fam.inc.)

namespace pjpg_fw {

//  A counter: P(0) in bits 0-15, the count in 16-23 (0: not yet updated,
//  P then 1/2)
static INLINE int bm_p(u32 v) {
  if(!(v >> 16))
    return CM_PHALF;
  const int p = (int)(v & 0xFFFF) >> (CM_CBITS - CM_PBITS);
  return p < 1 ? 1 : p;
}
//  (as cm_cnt2::upd)
static INLINE u32 bm_upd(u32 v, int bit, int lim, int mw) {
  int t = (int)(v >> 16);
  int cur = t ? (int)(v & 0xFFFF) : CM_CONE / 2;
  const int target = bit ? mw : CM_CONE - 1 - mw;
  t += t < lim;
  cur += ((target - cur) * cm_rec[t]) >> CM_CBITS;
  return (u32)cur | (u32)t << 16;
}

//  A page's first access a write: a read first maps the zero page, and
//  the write after faults again
static INLINE void bm_touch(void *p) {
#if(defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
  __asm__ volatile("orl $0, %0" : "+m"(*(u32 *)p));
#else
  (void)p;
#endif
}

//  Slot s for the tag t: as it was if it holds t, else from zero (without
//  a branch: whether it does is seldom foreseen)
static INLINE void bm_claim(u32 *s, u32 t) {
#ifdef PJPG_AVX2
  const __m256i keep = _mm256_set1_epi32(-(int)(s[0] == t));
  _mm256_store_si256((__m256i *)s, _mm256_and_si256(_mm256_load_si256((const __m256i *)s), keep));
  _mm256_store_si256((__m256i *)(s + 8), _mm256_and_si256(_mm256_load_si256((const __m256i *)(s + 8)), keep));
#else
  const u32 m = -(u32)(s[0] == t);
  for(int i = 0; i < 16; i++)
    s[i] &= m;
#endif
  s[0] = t;
}

template <int f_DEC, class C> struct bm_fam {
  static constexpr int ENC = (f_DEC == 0);
  static const int NC = C::NC, ND = C::ND, NIN = 16;
  static_assert(NC == 10 && ND == 256, "bm_fam: bin's shape, ten counters and a byte's tree");
  static_assert(C::NMIX == 3 && C::NAPM == 2, "bm_fam: three mixers and two SSEs");
  //  (its tables its own, mapped as wire() and size_class() size them: the
  //  template's, sized for tc_fam, not mapped, 710 MB of address space)
  static constexpr bool kOwn = true;
  //  hashed slots: 2^(c + kSlotX) for inputs of under 2^c bytes, at least
  //  2^kSlotMin, at most 2^kSlotMax; the mixers learn from final errors
  //  over kTSkip (of 65536), the counters from those over kCSkip.
  //  (Version 119: at least 2^kSlotMinJ for an input holding a JPEG, whose
  //  bytes are its headers', a few KB: a 36 KB photograph's 10 tables in
  //  2^11 slots, 1.3 MB, not 2^14's 10 MB, 2,902 page faults decompressing
  //  it, not 3,929, the system's time 5.0 ms, not 6.0, the 97 files'
  //  archives 43 bytes larger; made again with 2^kSlotMin where more bytes
  //  come: reserve())
  static constexpr int kSlotX = -1, kSlotMin = 14, kSlotMinJ = 10, kSlotMax = 17, kTSkip = 160, kCSkip = 768;
  //  The mixers' start: every input's weight the same, 1/16 (the first
  //  ones' stored less it, so that their memory starts as zeros), the final
  //  one's 1/4; and their variances, Q20: eight and six times the image
  //  families' plain ones (raw data changes more: with those 1.2 % more)
  static constexpr int W0 = (1 << KM_WQ) / NIN, WF0 = (1 << KM_WQ) / 4, kP0 = 245 << 10, kPF = 63 << 10;
  //  mixer 3's covariances: 2^kP3 blocks of 16 rows, by a hash of its
  //  context and the nibble's run (0, 1-16), the node's place in it
  static constexpr int kP3 = 12;
  //  the cells' lanes: the table of each, the mixers' input it is (AC_L - kAc
  //  lanes idle)
  static constexpr int kAc = 7;
  static constexpr u8 kAcT[kAc] = {1, 3, 5, 7, 0, 4, 8}, kAcX[kAc] = {10, 11, 12, 13, 0, 4, 8};
  //  and its cells' slots as bits, at most: h's and e's 2^17 slots share
  //  2^15 and 2^16 (0.04 % of raw data for 63 MB)
  static constexpr u8 kAcB[kAc] = {17, 17, 15, 17, 17, 16, 17};
  static constexpr sz kPR = NIN * NIN * sizeof(i16);  // (a covariance's bytes)
  tc_rc<f_DEC> *rc;
#ifdef PJPG_DUMP
  tc_dump dump_;
#endif
  int prp;          // the match model's prediction of P(0), -1 none
  const int *prpa;  // (tc_fam's: bin has none, nor a hint)
  i64 hint;
  int hs;
  u32 *ct0;       // the counters' slots, all tables in one mapping
  sz ctn;         // (its bytes)
  u32 *ct[NC];    // table k's slots, 16 words each
  sz cn[NC];      // how many
  int cbits[NC];  // hashed: the slots' bits (at least kSlotMin, 14, or kSlotMinJ, 10); 0 direct (17 a context)
  //  the byte's contexts (select()): context k's run r in slot pb[k] +
  //  ((ln[k] + r) & lm[k]) 16, tagged (tb[k] + r 0x27D4EB2F) | 1
  u32 *pb[NC];
  u32 ln[NC], lm[NC], tb[NC];
  u32 *cs[NC];      // the slots of the nibble
  alignas(32) int so[16];  // (as words past ct0; past NC 0)
  u32 *cn2[2][NC];  // the second nibble's, either (at nodes 8-15)
  int lim[NC], tg[NC];
  //  (as 32-bit lanes, 16, past NC 0: the counters' limits and targets
  //  for bit 0 and 1, for the vector path)
  alignas(32) int vlim[16], vtg[2][16];
  i32 *W1, *W2, *W3, *WF;
  i16 *P1, *P2, *P3, *PF;
  alignas(32) i32 dg[NIN], dgf[8];  // the covariances' start: its diagonals
  u32 nd;                           // (km_tick()'s)
  ks_pt *A2;
  sz nW1, nW2, nW3, nA2;
  ac_cell *ac0;    // the cells, of those tables' slots as words past ct0,
  sz acn;          // each lane's from ao[]; (their bytes)
  i64 ao[kAc];
  int ac1[kAc], acm[kAc];  // the first of its table's counters, and which bits of a counter's place past it are its cell's
  ac_cell acx;     // (the idle lanes')
  int pst;  // the counters' pages: 1 a byte has reached them, 2 made (reserve())
  //  (version 119) size_class()'s c, priv and lo, and the bytes reserve()
  //  was told of since: where lo left the slots fewer than 2^kSlotMin and
  //  those reach 2^(c+1), more than the guess c came from (an image the
  //  guess counted as scans, coded as bytes: a damaged lossless image, a
  //  JPEG-LS image of a form pjpg does not recode), the slots are made
  //  again, from zero, as before version 119
  int zc, zlo;
  bool zpriv;
  u64 zn;
  u32 rm, rw, rs, rf;  // the rows' bases: context * 256
#ifdef PJPG_AVX2
  //  a node's inputs: its counters (0-7, and 8 and 9 in lanes 0 and 1), and
  //  the mixers' inputs 0-7, and 8 and 9, their Ps stretched; pre[ps] this node's if pv, made at the node before
  struct alignas(32) bm_in {
    __m256i va, vb, s1, s2;
  };
  bm_in pre[2];
  int pv, ps;
  //  Gathers or loads (as jfam.inc's value families, which say why): the
  //  family's first kGtN bits timed by the time stamp counter, by gathers
  //  and by loads in turn (a bit of kGtMax ticks or more, an interrupt's,
  //  not counted), then each bit by the way that took less time a bit;
  //  loads from the start where a family has found them faster already
  //  (jv_gslow), which this one's finding them so sets too. The same
  //  values either way.
  static constexpr u32 kGtN = 8192;
  static constexpr u64 kGtMax = 20000;
  bool vg;
  u32 gtn, gtb[2];
  u64 gts[2];
  NOINLINE void gt_end(u64 t0) {
    const u64 t = __builtin_ia32_rdtsc() - t0;
    if(t < kGtMax)
      gts[vg] += t, gtb[vg]++;
    vg = !vg;
    if(!--gtn) {
      vg = gts[1] * gtb[0] <= gts[0] * gtb[1];
      if(!vg)
        __atomic_store_n(&jv_gslow, 1, __ATOMIC_RELAXED);
    }
  }
  //  (counters 0-7 gathered or loaded, 8 and 9 loaded; bm_p eight at a
  //  time, and cm_stretch of them)
  template <bool G>
  INLINE void xin(u32 pi, bm_in &o) const {
    if(G)
      o.va = _mm256_i32gather_epi32((const int *)ct0, _mm256_add_epi32(_mm256_load_si256((const __m256i *)so), _mm256_set1_epi32((int)pi)), 4);
    else
      o.va = _mm256_setr_epi32((int)ct0[so[0] + pi], (int)ct0[so[1] + pi], (int)ct0[so[2] + pi], (int)ct0[so[3] + pi], (int)ct0[so[4] + pi],
                               (int)ct0[so[5] + pi], (int)ct0[so[6] + pi], (int)ct0[so[7] + pi]);
    o.vb = _mm256_inserti128_si256(_mm256_setzero_si256(), _mm_unpacklo_epi32(_mm_cvtsi32_si128((int)ct0[so[8] + pi]), _mm_cvtsi32_si128((int)ct0[so[9] + pi])), 0);
    const __m256i m16 = _mm256_set1_epi32(0xFFFF), z = _mm256_setzero_si256();
    const __m256i half = _mm256_set1_epi32(CM_PHALF), one = _mm256_set1_epi32(1);
    auto pq = [&](__m256i c) {
      const __m256i fresh = _mm256_cmpeq_epi32(_mm256_srli_epi32(c, 16), z);
      return _mm256_blendv_epi8(_mm256_max_epi32(_mm256_srli_epi32(_mm256_and_si256(c, m16), CM_CBITS - CM_PBITS), one), half, fresh);
    };
    const __m256i pa = pq(o.va), pb8 = pq(o.vb);
    if(G) {
      o.s1 = _mm256_srai_epi32(_mm256_slli_epi32(_mm256_i32gather_epi32((const int *)cm_st, pa, 2), 16), 16);
      o.s2 = _mm256_srai_epi32(_mm256_slli_epi32(_mm256_i32gather_epi32((const int *)cm_st, pb8, 2), 16), 16);
    } else {
      alignas(32) u32 ta[8], tb[8];
      _mm256_store_si256((__m256i *)ta, pa), _mm256_store_si256((__m256i *)tb, pb8);
      o.s1 = _mm256_setr_epi32(cm_st[ta[0]], cm_st[ta[1]], cm_st[ta[2]], cm_st[ta[3]], cm_st[ta[4]], cm_st[ta[5]], cm_st[ta[6]], cm_st[ta[7]]);
      o.s2 = _mm256_setr_epi32(cm_st[tb[0]], cm_st[tb[1]], 0, 0, 0, 0, 0, 0);
    }
  }
#endif
  void Init() {
#ifdef PJPG_AVX2
    pv = ps = 0;
#endif
    for(int k = 0; k < NC; k++)
      ct[k] = nullptr, cn[k] = 0;
    for(int k = 0; k < 16; k++)
      so[k] = 0;
    ct0 = nullptr, ctn = 0, pst = 0;
    ac0 = nullptr, acn = 0, acx = ac_cell{};
    W1 = W2 = W3 = WF = nullptr;
    P1 = P2 = P3 = PF = nullptr, nd = 0;
    A2 = nullptr;
    prp = -1, prpa = nullptr, hint = -1, hs = 0;
#ifdef PJPG_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  void unslot() {
    if(ct0)
      tc_unmap(ct0, ctn), tc_unmap(ac0, acn), ct0 = nullptr, ac0 = nullptr;
    for(int k = 0; k < NC; k++)
      ct[k] = nullptr;
  }
  void Quit() {
    unslot();
    if(W1) {
      tc_unmap(W1, nW1 * NIN * 4), tc_unmap(P1, nW1 * kPR);
      tc_unmap(W2, nW2 * NIN * 4), tc_unmap(P2, nW2 * kPR);
      tc_unmap(W3, nW3 * NIN * 4), tc_unmap(P3, ((sz)16 << kP3) * kPR);
      tc_unmap(WF, 256 * 8 * 4), tc_unmap(PF, 256 * 64 * 2);
      tc_unmap(A2, nA2 * KS_N * sizeof(ks_pt));
      W1 = nullptr;
    }
#ifdef PJPG_DUMP
    dump_.Quit();
#endif
  }
  //  (the template's tables none: kOwn)
  void wire(typename C::T *, tc_rc<f_DEC> *r) {
    rc = r;
#ifdef PJPG_AVX2
    vg = !__atomic_load_n(&jv_gslow, __ATOMIC_RELAXED), gtn = vg ? kGtN : 0, gtb[0] = gtb[1] = 0, gts[0] = gts[1] = 0;
#endif
    tc_ifits("mixer", C::kM, (sz)ND * NIN);
    tc_ifits("mixer 2", C::kW, (sz)ND * NIN);
    tc_ifits("mixer 3", C::kS + C::kT, (sz)ND * NIN);
    tc_ifits("the SSE", C::kF, (sz)ND * KS_N);
    nW1 = C::kM * ND, nW2 = C::kW * ND, nW3 = (C::kS + C::kT) * ND, nA2 = C::kF * ND;
    for(int k = 0; k < NC; k++)
      lim[k] = C::lim[k] < 255 ? C::lim[k] : 255, tg[k] = C::tg[k];
    km_diag<NIN, KM_Q1>(dg, nullptr, 0, kP0), km_diag<8, KM_Q2>(dgf, nullptr, 0, kPF);
    for(int k = 0; k < 16; k++) {
      vlim[k] = k < NC ? lim[k] : 0;
      vtg[0][k] = k < NC ? CM_CONE - 1 - tg[k] : 0;
      vtg[1][k] = k < NC ? tg[k] : 0;
    }
  }
  INLINE void make(const typename C::V &D, tcx &X) {
    TC_DUMP(vars(reinterpret_cast<const int *>(&D), sizeof D / sizeof(int)));
    C::make(D, X);
  }
  //  The input's size class c (its size's bits): the counters' slots; and
  //  the mixers and the SSE, mapped (once) here, not in wire(): a model
  //  state that codes no bytes (JModel's chroma state) maps none of them
  //  (mixer 3 263 MB of address space). (priv: the counters' slots
  //  private, where no byte reaches them before reserve() makes them:
  //  version 109's archive of no JPEG, its bytes not the typical headers'
  //  (PjCoro::hdr_prime()), and so made by reserve() at once, in 2 MB
  //  pages where the system has them (shared memory's are 4 KB ones here):
  //  with the start left out, a 1 KB text 8.0 ms to 5.2, 4,531 faults to
  //  1,703). (lo: the slots' least bits, kSlotMin or kSlotMinJ)
  void size_class(int c, bool priv = false, int lo = kSlotMin) {
    TC_DUMP(rec('Z', c | lo << 8));
    unslot();
    zc = c, zlo = lo, zpriv = priv, zn = 0;
    if(!W1) {
      W1 = (i32 *)tc_map(nW1 * NIN * 4, "mixer 1"), P1 = (i16 *)tc_map(nW1 * kPR, "mixer 1");
      W2 = (i32 *)tc_map(nW2 * NIN * 4, "mixer 2"), P2 = (i16 *)tc_map(nW2 * kPR, "mixer 2");
      W3 = (i32 *)tc_map(nW3 * NIN * 4, "mixer 3"), P3 = (i16 *)tc_map(((sz)16 << kP3) * kPR, "mixer 3");
      WF = (i32 *)tc_map(256 * 8 * 4, "the final mixer"), PF = (i16 *)tc_map(256 * 64 * 2, "the final mixer");
      for(int k = 0; k < 256; k++)
        WF[k * 8] = WF[k * 8 + 1] = WF[k * 8 + 2] = WF[k * 8 + 3] = WF0;
      A2 = (ks_pt *)tc_map(nA2 * KS_N * sizeof(ks_pt), "the SSE");
    }
    int hb = c + kSlotX;
    hb = hb < lo ? lo : hb > kSlotMax ? kSlotMax : hb;
    ctn = 0;
    for(int k = 0; k < NC; k++) {
      const long long v = C::vol[k];
      if(v * 17 <= (1LL << hb))
        cbits[k] = 0, cn[k] = (sz)v * 17;
      else
        cbits[k] = hb, cn[k] = (sz)1 << hb;
      ctn += cn[k] * 64;
    }
    //  (its pages made at once by reserve())
    ctn = tc_mapsize(ctn, true);
    ct0 = (u32 *)tc_map(ctn, "the counters' slots", true, priv);
    pst = 0;
    for(sz k = 0, o = 0; k < (sz)NC; o += cn[k] * 16, k++)
      ct[k] = ct0 + o;
    acn = 0;
    for(int i = 0; i < kAc; i++) {
      const int k = kAcT[i], b = kAcB[i];
      const bool fold = cn[k] > (sz)1 << b;
      ao[i] = (i64)(acn / sizeof(ac_cell)), ac1[i] = (int)(ct[k] - ct0), acm[i] = fold ? (16 << b) - 1 : ~0;
      acn += (fold ? (sz)1 << b : cn[k]) * 16 * sizeof(ac_cell);
    }
    acn = tc_mapsize(acn, true);
    ac0 = (ac_cell *)tc_map(acn, "the counters' cells", true, priv);
  }
  //  context k's run r: its slot, and taken over if another's
  INLINE u32 *slot(int k, u32 r) const { return pb[k] + ((ln[k] + r) & lm[k]) * 16; }
  INLINE void claim(int k, u32 *s, u32 r) const { bm_claim(s, (tb[k] + r * 0x27D4EB2Fu) | 1); }
  //  (sidx() and npos() as tables, by node)
  struct Nodes {
    u8 si[256], np[256];
  };
  static constexpr Nodes nodes() {
    Nodes t{};
    for(int n = 1; n < 256; n++)
      t.si[n] = (u8)(n < 16 ? n : sidx(n)), t.np[n] = (u8)npos(n);
    return t;
  }
  static constexpr Nodes kNodes = nodes();
  static constexpr u32 sidx(int node) {  // (16-255)
    const int d = node >= 128 ? 3 : node >= 64 ? 2 : node >= 32 ? 1 : 0;
    return (u32)((1 << d) | (node & ((1 << d) - 1)));
  }
  static constexpr u32 npos(int node) {
    if(node < 16)
      return (u32)node;
    const int d = node >= 128 ? 3 : node >= 64 ? 2 : node >= 32 ? 1 : 0;
    return 15 * (u32)((node >> d) - 16) + 15 + sidx(node);
  }
  //  n bytes to code in a row, a raw part's (raw) or a header blob's: once
  //  they are many for the counters' size, the counters' pages are made at
  //  once (tc_populate(): 2 MB ones, far fewer faults than one for each
  //  4 KB page reached). Raw bytes reach a page nearly every slot within a
  //  few hundred bytes: a byte for each 128 KB of the counters is enough.
  //  An image's headers repeat themselves, and reach few: a byte for each
  //  8 KB, which they seldom are, so that an image's counters cost only the
  //  pages its headers reach
  void reserve(sz n, bool raw) {
    if(ct0 && zlo < kSlotMin && zc + kSlotX < kSlotMin && (zn += (u64)n) >> (zc + 1))
      size_class(zc, zpriv, kSlotMin);
    if(!(pst & 2) && ct0 && n >= ctn >> (raw ? 17 : 13))
      tc_populate(ct0, ctn, !(pst & 1)), tc_populate(ac0, acn, !(pst & 1)), pst |= 2;
  }
  INLINE void select(const tcx &x) {
    TC_DUMP(rec('S'));
    if(UNLIKELY(!ct0))
      err_raise("internal: a byte before the input's size class");
    pst |= 1;
    for(int k = 0; k < NC; k++) {
      const u32 c = (u32)x.c[k];
      if(cbits[k]) {
        u32 h = c * 0x9E3779B1u;
        h = (h ^ h >> 15) * 0x2C1B3C6Du;
        pb[k] = ct[k] + ((sz)(h >> (38 - cbits[k])) << 10);
        ln[k] = h >> 8 & 63, lm[k] = 63;
      } else
        pb[k] = ct[k] + (sz)c * (17 * 16), ln[k] = 0, lm[k] = ~0u;
      tb[k] = c * 0xC2B2AE3Du;
      cs[k] = slot(k, 0);
      so[k] = (int)(cs[k] - ct0);
      CM_PREFETCH(cs[k]);
    }
    cells(1);
    //  (on noise, mixer 3's rows by t, after s's: by s, nearly every byte
    //  of noise would take the rows of a context not yet seen, four pages)
    if(x.r)
      rs = ((u32)C::kS + (C::hT ? tc_hrow((u32)x.t, C::hT) : (u32)x.t)) * 256;
    else
      rs = (C::hS ? tc_hrow((u32)x.s, C::hS) : (u32)x.s) * 256;
    rf = (C::hF ? tc_hrow((u32)x.f, C::hF) : (u32)x.f) * 256;
    rm = (C::hM ? tc_hrow((u32)x.m, C::hM) : (u32)x.m) * 256;
    rw = (u32)x.w * 256;
    rows(1, 1);
    for(int k = 0; k < NC; k++)
      claim(k, cs[k], 0);
#ifdef PJPG_AVX2
    pv = 0;
#endif
  }
  //  the rows of mixers and SSEs at places p0 and p1, on their way
  INLINE void rows(u32 p0, u32 p1) {
    CM_PREFETCH(W1 + (sz)(rm + p0) * NIN);
    CM_PREFETCH(W2 + (sz)(rw + p0) * NIN);
    CM_PREFETCH(W3 + (sz)(rs + p0) * NIN);
    CM_PREFETCH(A2 + (sz)(rf + p0) * KS_N);
    if(p1 != p0) {
      CM_PREFETCH(W1 + (sz)(rm + p1) * NIN);
      CM_PREFETCH(W2 + (sz)(rw + p1) * NIN);
      CM_PREFETCH(W3 + (sz)(rs + p1) * NIN);
      CM_PREFETCH(A2 + (sz)(rf + p1) * KS_N);
    }
  }
  //  the cell of lane i at the counter ct0[at]; and those of the counters pi
  //  of the slots so, on their way
  INLINE ac_cell *cell(int i, int at) const { return ac0 + (ao[i] + ((at - ac1[i]) & acm[i])); }
  INLINE void cells(u32 pi) const {
    for(int i = 0; i < kAc; i++) {
      const char *const a = (const char *)cell(i, so[kAcT[i]] + (int)pi);
      CM_PREFETCH(a);
      CM_PREFETCH(a + sizeof(ac_cell) - 1);
    }
  }
  //  what the node's children read
  //  (b: coding, the bit, and only its child's)
  INLINE void fetch(int node, int b) {
    const int c0 = 2 * node;
    if(c0 >= 16 && c0 < 32)
      for(int k = 0; k < NC; k++) {
        cn2[0][k] = slot(k, (u32)(c0 - 15));
        cn2[1][k] = slot(k, (u32)(c0 - 14));
        if(ENC)
          CM_PREFETCH(cn2[b][k]);
        else {
          CM_PREFETCH(cn2[0][k]);
          CM_PREFETCH(cn2[1][k]);
        }
      }
    if(c0 >= 16 && c0 < 32) {
      for(int i = 0; i < kAc; i++)
        for(int j = ENC ? b : 0; j < (ENC ? b + 1 : 2); j++)
          CM_PREFETCH(cell(i, (int)(cn2[j][kAcT[i]] - ct0) + 1));
    } else if(ENC)
      cells(kNodes.si[c0 + b]);
    else
      cells(kNodes.si[c0]), cells(kNodes.si[c0 + 1]);
    if(ENC)
      rows(kNodes.np[c0 + b], kNodes.np[c0 + b]);
    else
      rows(kNodes.np[c0], kNodes.np[c0 + 1]);
    CM_PREFETCH(WF + c0 * 8);
  }
  //  mixer 3's covariance row at node (in the run r of its nibble)
  INLINE i16 *cov3(int node, u32 pi) const {
    const u32 r = node < 16 ? 0 : (u32)(node >> (31 - __builtin_clz((u32)node) - 4)) - 15;
    return P3 + ((sz)((rs + r) * 0x9E3779B1u >> (32 - kP3)) * 16 + pi) * NIN * NIN;
  }
#ifdef PJPG_AVX2
  INLINE int bit(int node, int b) { return vg ? bitg<true>(node, b) : bitg<false>(node, b); }
#else
  INLINE int bit(int node, int b) { return bitg<true>(node, b); }
#endif
  template <bool G>
  INLINE int bitg(int node, int b) {
    if(UNLIKELY((unsigned)(node - 1) >= 255u))
      err_raise("internal: decision node %d of a byte", node);
    TC_DUMP(rec('B', node, b, prp, hs));
#ifdef PJPG_AVX2
    const u64 gt0 = gtn ? __builtin_ia32_rdtsc() : 0;
#endif
    u32 pi;
    if(node < 16)
      pi = (u32)node;
    else {
      if(node < 32)
        for(int k = 0; k < NC; k++) {
          cs[k] = cn2[node & 1][k];
          so[k] = (int)(cs[k] - ct0);
          claim(k, cs[k], (u32)(node - 15));
        }
      pi = kNodes.si[node];
    }
    if(node < 128)
      fetch(node, b);
    const u32 pn = kNodes.np[node];
    alignas(32) u32 v[16];
    alignas(32) int x[NIN];
    const int sp = prp >= 0 ? cm_stretch(prp) : 0;
#ifdef PJPG_AVX2
    //  (this node's inputs made at the node before, or now; then its
    //  children's, decoding both, so that they are on their way while this
    //  node's bit is worked out)
    bm_in in;
    if(pv)
      in = pre[ps];
    else
      xin<G>(pi, in);
    pv = node < 8 || (node >= 16 && node < 128);
    if(pv) {
      xin<G>(kNodes.si[2 * node + (ENC ? b : 0)], pre[0]);
      if(!ENC)
        xin<G>(kNodes.si[2 * node + 1], pre[1]);
    }
    _mm256_store_si256((__m256i *)v, in.va), _mm256_store_si256((__m256i *)(v + 8), in.vb);
#else
    for(int k = 0; k < NC; k++)
      v[k] = cs[k][pi];
#endif
    //  the cells, each learnt where its counter is
    ac_bank ac;
    for(int i = 0; i < AC_L; i++)
      if(i < kAc)
        ac.at[i] = cell(i, so[kAcT[i]] + (int)pi), ac.on[i] = -(i32)(v[kAcT[i]] >> 16 != 0);
      else
        ac.at[i] = &acx, ac.on[i] = 0;
    ac.predict();
#ifdef PJPG_AVX2
    {
      const __m256i z = _mm256_load_si256((const __m256i *)ac.z);
      static_assert(kAcX[0] == 10 && kAcX[3] == 13 && kAcX[4] == 0 && kAcX[5] == 4 && kAcX[6] == 8 && kAc == 7, "the lanes' places here");
      _mm256_store_si256((__m256i *)x, _mm256_blend_epi32(in.s1, _mm256_permutevar8x32_epi32(z, _mm256_setr_epi32(4, 0, 0, 0, 5, 0, 0, 0)), 0x11));
      const __m256i h = _mm256_blend_epi32(in.s2, _mm256_permutevar8x32_epi32(z, _mm256_setr_epi32(6, 0, 0, 1, 2, 3, 0, 0)), 0x3D);
      _mm256_store_si256((__m256i *)(x + 8), _mm256_blend_epi32(h, _mm256_setr_epi32(0, 0, 0, 0, 0, 0, sp, 256), 0xC0));
    }
#else
    for(int k = 0; k < NC; k++)
      x[k] = cm_stretch(bm_p(v[k]));
    for(int i = 0; i < kAc; i++)
      x[kAcX[i]] = ac.z[i];
    x[14] = sp;
    x[15] = 256;
#endif
    i32 *const w[3] = {W1 + (sz)(rm + pn) * NIN, W2 + (sz)(rw + pn) * NIN, W3 + (sz)(rs + pn) * NIN};
    i32 *const wf = WF + node * 8;
    bm_touch(w[2]);
    bm_touch(A2 + (sz)(rf + pn) * KS_N);
    //  the three mixers, then the final one of their outputs and the bias
    int xs = 0;  // (the inputs' sum: W0's part of each output)
#ifdef PJPG_AVX2
    {
      const __m256i t = _mm256_add_epi32(_mm256_load_si256((const __m256i *)x), _mm256_load_si256((const __m256i *)(x + 8)));
      __m128i h = _mm_add_epi32(_mm256_castsi256_si128(t), _mm256_extracti128_si256(t, 1));
      h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
      xs = _mm_cvtsi128_si32(_mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1)));
    }
#else
    for(int k = 0; k < NIN; k++)
      xs += x[k];
#endif
    alignas(32) i32 y[8];
    km_dots<NIN, 3>(w, x, y, xs * (W0 >> (KM_WQ - 12)));
    y[3] = 256, y[4] = y[5] = y[6] = y[7] = 0;
    const i32 df = km_dot1<4>(wf, y);
    const u32 p2 = pj_sq16[df + 2048];
    ks_pred f;
    f.pp(A2 + (sz)(rf + pn) * KS_N, df);
    u32 pr = (u32)(C::bw * p2 + (16 - C::bw) * f.p + 8) >> 4;
    pr = pr < 16 ? 16 : pr > 65520 ? 65520 : pr;
    b = tc_bit15(rc, pr >> 1, b);
#ifdef PJPG_AVX2
    ps = ENC ? 0 : b;
#endif
    //  (the mixers and the SSE learn only from a final error over kTSkip:
    //  what the others teach is next to nothing)
    const u32 z = !b;
    const int ef = (int)(z << 16) - (int)p2;
    if(ef > kTSkip || ef < -kTSkip) {
      i16 *const p[3] = {P1 + (sz)(rm + pn) * NIN * NIN, P2 + (sz)(rw + pn) * NIN * NIN, cov3(node, pi)};
      i16 *const pf = PF + node * 64;
      km_learn<NIN, 3>(z, p2, w, p, x, wf, pf, y, km_start{dg, dgf, nullptr, nullptr, 0}, C::kg, C::ke, C::kf, nd);
      f.upd(z, pr, C::sg, C::se);
    }
    //  (the counters likewise, over kCSkip: a context that the model
    //  foresees well enough is left as it is)
    if(ef > kCSkip || ef < -kCSkip) {
      //  (the cells: the final output by each one's, Q12)
      alignas(32) i32 dy[AC_L] = {};
      for(int i = 0; i < kAc; i++)
        for(int j = 0; j < 3; j++)
          dy[i] += ((wf[j] >> 12) * ((w[j][kAcX[i]] + W0) >> 12)) >> 12;
      ac.update((int)z, ef, dy);
#ifdef PJPG_AVX2
    //  (bm_upd, eight counters at a time)
    for(int j = 0; j < 2; j++) {
      const __m256i m16 = _mm256_set1_epi32(0xFFFF);
      const __m256i c = j ? in.vb : in.va;
      __m256i t = _mm256_srli_epi32(c, 16);
      const __m256i fresh = _mm256_cmpeq_epi32(t, _mm256_setzero_si256());
      __m256i cur = _mm256_blendv_epi8(_mm256_and_si256(c, m16), _mm256_set1_epi32(CM_CONE / 2), fresh);
      t = _mm256_sub_epi32(t, _mm256_cmpgt_epi32(_mm256_load_si256((const __m256i *)(vlim + 8 * j)), t));
      __m256i rec;
      if(G)
        rec = _mm256_and_si256(_mm256_i32gather_epi32((const int *)cm_rec, t, 2), m16);
      else {
        alignas(32) u32 tt[8];
        _mm256_store_si256((__m256i *)tt, t);
        rec = _mm256_setr_epi32(cm_rec[tt[0]], cm_rec[tt[1]], cm_rec[tt[2]], cm_rec[tt[3]], cm_rec[tt[4]], cm_rec[tt[5]], cm_rec[tt[6]], cm_rec[tt[7]]);
      }
      cur = _mm256_add_epi32(cur, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(_mm256_load_si256((const __m256i *)(vtg[b] + 8 * j)), cur), rec), CM_CBITS));
      _mm256_store_si256((__m256i *)(v + 8 * j), _mm256_or_si256(cur, _mm256_slli_epi32(t, 16)));
    }
    for(int k = 0; k < 8; k++)
      ct0[so[k] + pi] = v[k];
    ct0[so[8] + pi] = v[8], ct0[so[9] + pi] = v[9];
#else
    for(int k = 0; k < NC; k++)
      cs[k][pi] = bm_upd(v[k], b, lim[k], tg[k]);
#endif
    }
#ifdef PJPG_AVX2
    if(UNLIKELY(gtn))
      gt_end(gt0);
#endif
    return b;
  }
  void dump_discard() { TC_DUMP(discard()); }
  void prime(PriorRef<i32>, PriorRef<i32>) {}  // (no trained start: Model::start())
  static constexpr sz prior_n() { return 0; }
  static constexpr sz prior_cn() { return 0; }
  void learn(PriorTab *, PriorTab *) {}
  static constexpr sz cells_n() { return 0; }
  template <class U> void prime_cells(PriorRef<U>) {}
  void learn_cells(PriorCells *) {}
  //  (tc_fam's calls that a family of bytes never makes)
  int bitm(int, int) {
    err_raise("internal: bin has no mantissa");
    return 0;
  }
  int sign(u32, int) {
    err_raise("internal: bin has no signs");
    return 0;
  }
};

//  The class of a family: bm_fam for the family of bytes, else tc_fam
template <int f_DEC, class C, bool B = (C::ND == 256)> struct tc_fam_of {
  typedef tc_fam<f_DEC, C> type;
};
template <int f_DEC, class C> struct tc_fam_of<f_DEC, C, true> {
  typedef bm_fam<f_DEC, C> type;
};

}  // namespace pjpg_fw
