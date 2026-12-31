// bm.inc -- bin's byte model: the family of bytes (famvars.inc's bin, a
// byte's tree of 255 nodes) in a form of its own, with tc_fam's interface
// and bin.idx's contexts and parameters (IDX/l3/bin.idx through famcfg.inc),
// built for what a byte costs in memory reads and instructions:
//
//  - each counter is 32 bits: P(0) in 16 bits, its count in 8 and a fast
//    probability Q in 8 (bm_upd), and a context's counters for the 15 nodes
//    of a nibble are one slot of 64 bytes, one cache line: the first
//    nibble's slot by the context (run 0), the second's by the context and
//    the first nibble (runs 1-16);
//  - a table whose index has few contexts has a slot for each context and
//    run (17 a context, direct); the others hash a context to a page of 64
//    slots, as many pages as the input's size class asks, and its runs to
//    17 slots in a row there (one page, one TLB entry, for a byte), and a
//    slot's place 0 holds the tag of the context and run it holds: another
//    one takes it over, from zero;
//  - the mixers' inputs: the ten counters' P stretched, the Q of the four
//    with the slowest rates, the match model's prediction and the bias,
//    16 in all, so that a mixer's row is a cache line; three mixers (by
//    the m, w and s indices; on noise, the third by t) and a final one
//    (by node), in 32-bit arithmetic: each product shifted by 4 before the
//    sum, a weight's step the input times the error (by 2^6) by 2^10, a
//    weight in +-2^20;
//  - the APM by f, refining the final probability by the final mixer's
//    output, in rows of up to 16 points, each point its refinement and
//    count side by side, a row a cache line;
//  - the mixers learn only from final errors over kTSkip, the counters
//    from those over kCSkip: most bits of data that the model foresees well
//    cost neither (and the archive is the smaller for it);
//  - while a node is coded, the rows of its children are fetched, and at
//    the first nibble's last level the second nibble's slots (coding, those
//    of the child the bit leads to; decoding, of both); and the inputs of
//    the child (decoding, of both children) are made, so that they do not
//    wait for the bit.
//
// Each row of a mixer or the APM is by its context and the node's place in
// the context's 256 (npos(): the first nibble's 15 nodes, then each
// subtree's 15), so that a byte reads two runs of a context's rows.
//
// The AVX2 paths and the plain ones give the same numbers.
//
// (Included by pjpg.inc and IDX/famtune.cpp after fam.inc.)

namespace pjpg_fw {

//  A counter: P(0) in bits 0-15, the count in 16-23 (0: not yet updated,
//  P and Q then 1/2), Q in 24-31
static INLINE int bm_p(u32 v) {
  if(!(v >> 16 & 255))
    return CM_PHALF;
  const int p = (int)(v & 0xFFFF) >> (CM_CBITS - CM_PBITS);
  return p < 1 ? 1 : p;
}
static INLINE int bm_q(u32 v) { return v >> 16 & 255 ? (int)(v >> 24) * 16 + 8 : CM_PHALF; }
//  (as cm_cnt2::upd, with Q moving 1/8 of the way, rounded: it stays in
//  3-252)
static INLINE u32 bm_upd(u32 v, int bit, int lim, int mw) {
  int t = (int)(v >> 16 & 255);
  int cur = t ? (int)(v & 0xFFFF) : CM_CONE / 2, cq = t ? (int)(v >> 24) : 128;
  const int target = bit ? mw : CM_CONE - 1 - mw;
  t += t < lim;
  cur += ((target - cur) * cm_rec[t]) >> CM_CBITS;
  cq += ((bit ? 0 : 255) - cq + 4) >> 3;
  return (u32)cur | (u32)t << 16 | (u32)cq << 24;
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

//  An APM in rows of BM_AQ points (64 bytes): cm_apm's arithmetic, each
//  point's refinement (i16) and count (bits 16-23) in one word
constexpr int BM_AQ = 16;
struct bm_apm {
  u32 *__restrict e;
  int q, idx, bkt;
  u16 ident[BM_AQ];
  void init(u32 *tab, int qq) {
    e = tab;
    q = qq < 3 ? 3 : qq > BM_AQ ? BM_AQ : qq;
    idx = bkt = 0;
    for(int j = 0; j < q; j++)
      ident[j] = (u16)cm_squash(j * 4096 / (q - 1) - CM_STMAX - 1);
  }
  //  (by the stretched probability st, in +-CM_STMAX)
  INLINE int pp(int st, u32 row) {
    const int s = st + CM_STMAX;
    const int pos = s * (q - 1);
    const int w = (pos & 4095) >> 5;
    bkt = pos >> 12;
    idx = (int)(row * (u32)BM_AQ) + bkt;
    const int t0 = (i16)(u16)e[idx], t1 = (i16)(u16)e[idx + 1];
    return (((int)ident[bkt] + t0) * (128 - w) + ((int)ident[bkt + 1] + t1) * w) >> 7;
  }
  INLINE void upd1(int i, int b, int g, int lim) {
    const u32 x = e[i];
    const int k = (int)(x >> 16);
    int v = (int)ident[b] + (i16)(u16)x;
    v += ((g - v) * cm_arec[k]) >> 16;
    e[i] = (u32)(u16)(i16)(v - (int)ident[b]) | (u32)(k + (k < lim)) << 16;
  }
  INLINE void upd(int bit, int lim) {
    const int g = bit ? 0 : CM_PONE;
    upd1(idx, bkt, g, lim);
    upd1(idx + 1, bkt + 1, g, lim);
  }
};

//  The mixers' arithmetic: a weight w (as stored: past w0, the start) in
//  +-BM_WLIM, so that (w + w0) x, x in +-2047, stays in 32 bits
constexpr int BM_WLIM = (1 << 20) - (1 << 15);
static INLINE int bm_dot(const i32 *w, const int *x, int n, int w0) {
  int s = 0;
  for(int i = 0; i < n; i++)
    s += ((w[i] + w0) * x[i]) >> 4;
  return s;
}
static INLINE void bm_train(i32 *w, const int *x, int n, int e) {
  for(int i = 0; i < n; i++) {
    const int v = w[i] + ((x[i] * e) >> 10);
    w[i] = v < -BM_WLIM ? -BM_WLIM : v > BM_WLIM ? BM_WLIM : v;
  }
}
static INLINE int bm_clampst(int d) {
#if(defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
  //  (by cmov: as a branch, which compilers may make of it, it is seldom
  //  foreseen)
  const int lo = -CM_STMAX, hi = CM_STMAX;
  __asm__("cmpl %1, %0\n\tcmovl %1, %0\n\tcmpl %2, %0\n\tcmovg %2, %0" : "+r"(d) : "r"(lo), "r"(hi) : "cc");
  return d;
#else
  return d < -CM_STMAX ? -CM_STMAX : d > CM_STMAX ? CM_STMAX : d;
#endif
}
static INLINE int bm_clampp(int p) { return p < 1 ? 1 : p > CM_PONE - 1 ? CM_PONE - 1 : p; }

template <int f_DEC, class C> struct bm_fam {
  static constexpr int ENC = (f_DEC == 0);
  static const int NC = C::NC, ND = C::ND, NIN = 16, NQ = 4;
  static_assert(NC == 10 && ND == 256, "bm_fam: bin's shape, ten counters and a byte's tree");
  static_assert(C::NMIX == 3 && C::NAPM == 2, "bm_fam: three mixers and two APMs");
  //  (its tables its own, mapped as wire() and size_class() size them: the
  //  template's, sized for tc_fam, not mapped, 710 MB of address space)
  static constexpr bool kOwn = true;
  //  hashed slots: 2^(c + kSlotX) for inputs of under 2^c bytes, at least
  //  2^kSlotMin, at most 2^kSlotMax; the mixers learn from final errors
  //  over kTSkip (of CM_PONE), the counters from those over kCSkip.
  //  (Version 119: at least 2^kSlotMinJ for an input holding a JPEG, whose
  //  bytes are its headers', a few KB: a 36 KB photograph's 10 tables in
  //  2^11 slots, 1.3 MB, not 2^14's 10 MB, 2,902 page faults decompressing
  //  it, not 3,929, the system's time 5.0 ms, not 6.0, the 97 files'
  //  archives 43 bytes larger; made again with 2^kSlotMin where more bytes
  //  come: reserve())
  static constexpr int kSlotX = -1, kSlotMin = 14, kSlotMinJ = 10, kSlotMax = 17, kTSkip = 32, kCSkip = 96;
  static constexpr int W0 = (1 << 16) / NIN, WF0 = (1 << 16) / 4;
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
  int lim[NC], tg[NC], qk[NQ];
  //  (as 32-bit lanes, 16, past NC 0: the counters' limits and targets
  //  for bit 0 and 1, for the vector path)
  alignas(32) int vlim[16], vtg[2][16], vqk[8];
  i32 *W1, *W2, *W3, *WF;
  u8 *C1, *C2, *C3, *CF;
  u32 *A2;
  sz nW1, nW2, nW3, nA2;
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
  bm_apm ap2;
  u32 rm, rw, rs, rf;    // the rows' bases: context * 256
  const int *lrc, *lfc;  // the mixers' rates by count, the final one's (select(): on noise or not)
  int lrt[2][CM_AMAX + 1], lft[2][CM_AMAX + 1];
#ifdef PJPG_AVX2
  //  a node's inputs: its counters (0-7, and 8 and 9 in lanes 0 and 1), and
  //  the mixers' inputs 0-7 and 8-13 (lanes 0-5), the Ps stretched and the
  //  Qs; pre[ps] this node's if pv, made at the node before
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
  //  (counters 0-7 gathered or loaded, 8 and 9 loaded; bm_p and bm_q
  //  eight at a time; then cm_stretch of the Ps of 0-7, and of those of 8
  //  and 9 with the four Qs, chosen by lanes 2-5 of vqk)
  template <bool G>
  INLINE void xin(u32 pi, bm_in &o) const {
    if(G)
      o.va = _mm256_i32gather_epi32((const int *)ct0, _mm256_add_epi32(_mm256_load_si256((const __m256i *)so), _mm256_set1_epi32((int)pi)), 4);
    else
      o.va = _mm256_setr_epi32((int)ct0[so[0] + pi], (int)ct0[so[1] + pi], (int)ct0[so[2] + pi], (int)ct0[so[3] + pi], (int)ct0[so[4] + pi],
                               (int)ct0[so[5] + pi], (int)ct0[so[6] + pi], (int)ct0[so[7] + pi]);
    o.vb = _mm256_castsi128_si256(_mm_unpacklo_epi32(_mm_cvtsi32_si128((int)ct0[so[8] + pi]), _mm_cvtsi32_si128((int)ct0[so[9] + pi])));
    const __m256i m16 = _mm256_set1_epi32(0xFFFF), m8 = _mm256_set1_epi32(255), z = _mm256_setzero_si256();
    const __m256i half = _mm256_set1_epi32(CM_PHALF), one = _mm256_set1_epi32(1), eight = _mm256_set1_epi32(8);
    auto pq = [&](__m256i c, __m256i &p, __m256i &q) {
      const __m256i fresh = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_srli_epi32(c, 16), m8), z);
      p = _mm256_blendv_epi8(_mm256_max_epi32(_mm256_srli_epi32(_mm256_and_si256(c, m16), CM_CBITS - CM_PBITS), one), half, fresh);
      q = _mm256_blendv_epi8(_mm256_add_epi32(_mm256_slli_epi32(_mm256_srli_epi32(c, 24), 4), eight), half, fresh);
    };
    __m256i pa, qa, pb8, qb8;
    pq(o.va, pa, qa);
    pq(o.vb, pb8, qb8);
    const __m256i ix = _mm256_load_si256((const __m256i *)vqk);
    const __m256i qi = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(qa, ix), _mm256_permutevar8x32_epi32(qb8, ix),
                                          _mm256_cmpgt_epi32(ix, _mm256_set1_epi32(7)));
    //  (lanes 6 and 7 of i2 CM_PHALF or a Q, in the table either way)
    const __m256i i2 = _mm256_blend_epi32(pb8, qi, 0x3C);
    if(G) {
      o.s1 = _mm256_srai_epi32(_mm256_slli_epi32(_mm256_i32gather_epi32((const int *)cm_st, pa, 2), 16), 16);
      o.s2 = _mm256_srai_epi32(_mm256_slli_epi32(_mm256_i32gather_epi32((const int *)cm_st, i2, 2), 16), 16);
    } else {
      alignas(32) u32 ta[8], tb[8];
      _mm256_store_si256((__m256i *)ta, pa), _mm256_store_si256((__m256i *)tb, i2);
      o.s1 = _mm256_setr_epi32(cm_st[ta[0]], cm_st[ta[1]], cm_st[ta[2]], cm_st[ta[3]], cm_st[ta[4]], cm_st[ta[5]], cm_st[ta[6]], cm_st[ta[7]]);
      o.s2 = _mm256_setr_epi32(cm_st[tb[0]], cm_st[tb[1]], cm_st[tb[2]], cm_st[tb[3]], cm_st[tb[4]], cm_st[tb[5]], cm_st[tb[6]], cm_st[tb[7]]);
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
    W1 = W2 = W3 = WF = nullptr;
    C1 = C2 = C3 = CF = nullptr;
    A2 = nullptr;
    prp = -1, prpa = nullptr, hint = -1, hs = 0;
#ifdef PJPG_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  void unslot() {
    if(ct0)
      tc_unmap(ct0, ctn), ct0 = nullptr;
    for(int k = 0; k < NC; k++)
      ct[k] = nullptr;
  }
  void Quit() {
    unslot();
    if(W1) {
      tc_unmap(W1, nW1 * NIN * 4), tc_unmap(C1, nW1);
      tc_unmap(W2, nW2 * NIN * 4), tc_unmap(C2, nW2);
      tc_unmap(W3, nW3 * NIN * 4), tc_unmap(C3, nW3);
      tc_unmap(WF, 256 * 4 * 4), tc_unmap(CF, 256);
      tc_unmap(A2, nA2 * BM_AQ * 4);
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
    tc_ifits("the APM", C::kF, (sz)ND * BM_AQ);
    nW1 = C::kM * ND, nW2 = C::kW * ND, nW3 = (C::kS + C::kT) * ND, nA2 = C::kF * ND;
    for(int k = 0; k < NC; k++)
      lim[k] = C::lim[k] < 255 ? C::lim[k] : 255, tg[k] = C::tg[k];
    //  (a rate at most 16383: an error times it, by 2^6, under 2^20)
    cm_mix_lrt(lrt[0], C::lr, C::mb), cm_mix_lrt(lrt[1], C::lrn, C::mb);
    cm_mix_lrt(lft[0], C::lrf, C::mb), cm_mix_lrt(lft[1], C::lfn, C::mb);
    for(int n = 0; n <= CM_AMAX; n++)
      for(int j = 0; j < 2; j++) {
        lrt[j][n] = lrt[j][n] > 16383 ? 16383 : lrt[j][n];
        lft[j][n] = lft[j][n] > 16383 ? 16383 : lft[j][n];
      }
    for(int k = 0; k < 16; k++) {
      vlim[k] = k < NC ? lim[k] : 0;
      vtg[0][k] = k < NC ? CM_CONE - 1 - tg[k] : 0;
      vtg[1][k] = k < NC ? tg[k] : 0;
    }
    //  (Q: of the NQ counters of the highest count limits, the first of
    //  equals first)
    for(int j = 0; j < NQ; j++) {
      int best = -1;
      for(int k = 0; k < NC; k++) {
        bool used = false;
        for(int i = 0; i < j; i++)
          used |= qk[i] == k;
        if(!used && (best < 0 || lim[k] > lim[best]))
          best = k;
      }
      qk[j] = best;
    }
    for(int j = 0; j < 8; j++)
      vqk[j] = j >= 2 && j < 2 + NQ ? qk[j - 2] : 0;
  }
  INLINE void make(const typename C::V &D, tcx &X) {
    TC_DUMP(vars(reinterpret_cast<const int *>(&D), sizeof D / sizeof(int)));
    C::make(D, X);
  }
  //  The input's size class c (its size's bits): the counters' slots; and
  //  the mixers and the APM, mapped (once) here, not in wire(): a model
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
      W1 = (i32 *)tc_map(nW1 * NIN * 4, "mixer 1"), C1 = (u8 *)tc_map(nW1, "mixer 1");
      W2 = (i32 *)tc_map(nW2 * NIN * 4, "mixer 2"), C2 = (u8 *)tc_map(nW2, "mixer 2");
      W3 = (i32 *)tc_map(nW3 * NIN * 4, "mixer 3"), C3 = (u8 *)tc_map(nW3, "mixer 3");
      WF = (i32 *)tc_map(256 * 4 * 4, "the final mixer"), CF = (u8 *)tc_map(256, "the final mixer");
      A2 = (u32 *)tc_map(nA2 * BM_AQ * 4, "the APM");
      ap2.init(A2, C::qf);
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
      tc_populate(ct0, ctn, !(pst & 1)), pst |= 2;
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
    //  (on noise, mixer 3's rows by t, after s's: by s, nearly every byte
    //  of noise would take the rows of a context not yet seen, four pages)
    if(x.r)
      rs = ((u32)C::kS + (C::hT ? tc_hrow((u32)x.t, C::hT) : (u32)x.t)) * 256;
    else
      rs = (C::hS ? tc_hrow((u32)x.s, C::hS) : (u32)x.s) * 256;
    rf = (C::hF ? tc_hrow((u32)x.f, C::hF) : (u32)x.f) * 256;
    rm = (C::hM ? tc_hrow((u32)x.m, C::hM) : (u32)x.m) * 256;
    rw = (u32)x.w * 256;
    lrc = lrt[x.r != 0];
    lfc = lft[x.r != 0];
    rows(1, 1);
    for(int k = 0; k < NC; k++)
      claim(k, cs[k], 0);
#ifdef PJPG_AVX2
    pv = 0;
#endif
  }
  //  the rows of mixers and APMs at places p0 and p1, on their way
  INLINE void rows(u32 p0, u32 p1) {
    CM_PREFETCH(W1 + (sz)(rm + p0) * NIN);
    CM_PREFETCH(W2 + (sz)(rw + p0) * NIN);
    CM_PREFETCH(W3 + (sz)(rs + p0) * NIN);
    CM_PREFETCH(A2 + (sz)(rf + p0) * BM_AQ);
    if(p1 != p0) {
      CM_PREFETCH(W1 + (sz)(rm + p1) * NIN);
      CM_PREFETCH(W2 + (sz)(rw + p1) * NIN);
      CM_PREFETCH(W3 + (sz)(rs + p1) * NIN);
      CM_PREFETCH(A2 + (sz)(rf + p1) * BM_AQ);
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
    if(ENC)
      rows(kNodes.np[c0 + b], kNodes.np[c0 + b]);
    else
      rows(kNodes.np[c0], kNodes.np[c0 + 1]);
    CM_PREFETCH(WF + c0 * 4);
  }
  //  a mixer's row: its count and rate, then its weights by the error of pr
  INLINE void train(i32 *w, u8 *cnt, const int *lr, const int *x, int pr, int b) {
    const int er = (b ? 0 : CM_PONE) - pr;
    const int n = *cnt;
    *cnt = (u8)(n + (n < CM_AMAX));
    const int e = (er * lr[n]) >> 6;
#ifdef PJPG_AVX2
    const __m256i ve = _mm256_set1_epi32(e), lo = _mm256_set1_epi32(-BM_WLIM), hi = _mm256_set1_epi32(BM_WLIM);
    for(int i = 0; i < 16; i += 8) {
      const __m256i d = _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_load_si256((const __m256i *)(x + i)), ve), 10);
      const __m256i v = _mm256_add_epi32(_mm256_load_si256((const __m256i *)(w + i)), d);
      _mm256_store_si256((__m256i *)(w + i), _mm256_max_epi32(_mm256_min_epi32(v, hi), lo));
    }
#else
    bm_train(w, x, 16, e);
#endif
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
    _mm256_store_si256((__m256i *)x, in.s1);
    _mm256_store_si256((__m256i *)(x + 8), _mm256_blend_epi32(in.s2, _mm256_setr_epi32(0, 0, 0, 0, 0, 0, sp, 256), 0xC0));
#else
    for(int k = 0; k < NC; k++)
      v[k] = cs[k][pi];
    for(int k = 0; k < NC; k++)
      x[k] = cm_stretch(bm_p(v[k]));
    for(int j = 0; j < NQ; j++)
      x[NC + j] = cm_stretch(bm_q(v[qk[j]]));
    x[NC + NQ] = sp;
    x[NC + NQ + 1] = 256;
#endif
    i32 *const r1 = W1 + (sz)(rm + pn) * NIN, *const r2 = W2 + (sz)(rw + pn) * NIN, *const r3 = W3 + (sz)(rs + pn) * NIN;
    i32 *const rf4 = WF + node * 4;
    //  (a row of mixer 3 not yet trained is zeros: written as such, its
    //  page's first access is a write)
    if(!C3[rs + pn]) {
#ifdef PJPG_AVX2
      _mm256_store_si256((__m256i *)r3, _mm256_setzero_si256());
      _mm256_store_si256((__m256i *)(r3 + 8), _mm256_setzero_si256());
#else
      memset(r3, 0, 64);
#endif
    }
    bm_touch(A2 + (sz)(rf + pn) * BM_AQ);
    //  the three mixers, then the final one of their outputs and the bias
    alignas(16) int xf[4];
    int zf;
#ifdef PJPG_AVX2
    {
      const __m256i x0 = _mm256_load_si256((const __m256i *)x), x1 = _mm256_load_si256((const __m256i *)(x + 8));
      const __m256i w0 = _mm256_set1_epi32(W0);
      auto part = [&](const i32 *r) {
        const __m256i a = _mm256_mullo_epi32(_mm256_add_epi32(_mm256_load_si256((const __m256i *)r), w0), x0);
        const __m256i c = _mm256_mullo_epi32(_mm256_add_epi32(_mm256_load_si256((const __m256i *)(r + 8)), w0), x1);
        return _mm256_add_epi32(_mm256_srai_epi32(a, 4), _mm256_srai_epi32(c, 4));
      };
      const __m256i s1 = part(r1), s2 = part(r2), s3 = part(r3);
      const __m256i h = _mm256_hadd_epi32(_mm256_hadd_epi32(s1, s2), _mm256_hadd_epi32(s3, s3));
      __m128i d = _mm_srai_epi32(_mm_add_epi32(_mm256_castsi256_si128(h), _mm256_extracti128_si256(h, 1)), 12);
      d = _mm_blend_epi32(_mm_max_epi32(_mm_min_epi32(d, _mm_set1_epi32(CM_STMAX)), _mm_set1_epi32(-CM_STMAX)), _mm_set1_epi32(256), 8);
      _mm_store_si128((__m128i *)xf, d);
      //  (the final mixer in scalar: its inputs are out first)
      const int d0 = _mm_cvtsi128_si32(d), d1 = _mm_extract_epi32(d, 1), d2 = _mm_extract_epi32(d, 2);
      zf = bm_clampst((((rf4[0] + WF0) * d0 >> 4) + ((rf4[1] + WF0) * d1 >> 4) + ((rf4[2] + WF0) * d2 >> 4) + ((rf4[3] + WF0) * 256 >> 4)) >> 12);
    }
#else
    xf[0] = bm_clampst(bm_dot(r1, x, 16, W0) >> 12);
    xf[1] = bm_clampst(bm_dot(r2, x, 16, W0) >> 12);
    xf[2] = bm_clampst(bm_dot(r3, x, 16, W0) >> 12);
    xf[3] = 256;
    zf = bm_clampst(bm_dot(rf4, xf, 4, WF0) >> 12);
#endif
    //  (squash's outputs are in 1-4095)
    const int pm = cm_sq[zf + CM_STMAX];
    int pf = pm;
    if(C::bw < 16)
      pf = bm_clampp((C::bw * pm + (16 - C::bw) * ap2.pp(zf, rf + pn) + 8) >> 4);
    b = tc_bit(rc, pf, b);
#ifdef PJPG_AVX2
    ps = ENC ? 0 : b;
#endif
    //  (the mixers learn only from a final error over kTSkip: on data
    //  foreseen well that is a few bits in ten, and those it leaves out
    //  teach next to nothing)
    const int ef = (b ? 0 : CM_PONE) - pm;
    if(ef > kTSkip || ef < -kTSkip) {
      train(r1, C1 + rm + pn, lrc, x, cm_sq[xf[0] + CM_STMAX], b);
      train(r2, C2 + rw + pn, lrc, x, cm_sq[xf[1] + CM_STMAX], b);
      train(r3, C3 + rs + pn, lrc, x, cm_sq[xf[2] + CM_STMAX], b);
      u8 *const cf = CF + node;
      const int n = *cf;
      *cf = (u8)(n + (n < CM_AMAX));
      const int e = (ef * lfc[n]) >> 6;
#ifdef PJPG_AVX2
      const __m128i dw = _mm_srai_epi32(_mm_mullo_epi32(_mm_load_si128((const __m128i *)xf), _mm_set1_epi32(e)), 10);
      const __m128i nw = _mm_add_epi32(_mm_load_si128((const __m128i *)rf4), dw);
      _mm_store_si128((__m128i *)rf4, _mm_max_epi32(_mm_min_epi32(nw, _mm_set1_epi32(BM_WLIM)), _mm_set1_epi32(-BM_WLIM)));
#else
      bm_train(rf4, xf, 4, e);
#endif
    }
    if(C::bw < 16)
      ap2.upd(b, C::rS2);
    //  (the counters likewise, over kCSkip: a context that the model
    //  foresees well enough is left as it is)
    if(ef > kCSkip || ef < -kCSkip) {
#ifdef PJPG_AVX2
    //  (bm_upd, eight counters at a time)
    for(int j = 0; j < 2; j++) {
      const __m256i m16 = _mm256_set1_epi32(0xFFFF), m8 = _mm256_set1_epi32(255), z = _mm256_setzero_si256();
      const __m256i c = j ? in.vb : in.va;
      __m256i t = _mm256_and_si256(_mm256_srli_epi32(c, 16), m8);
      const __m256i fresh = _mm256_cmpeq_epi32(t, z);
      __m256i cur = _mm256_blendv_epi8(_mm256_and_si256(c, m16), _mm256_set1_epi32(CM_CONE / 2), fresh);
      __m256i cq = _mm256_blendv_epi8(_mm256_srli_epi32(c, 24), _mm256_set1_epi32(128), fresh);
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
      cq = _mm256_add_epi32(cq, _mm256_srai_epi32(_mm256_add_epi32(_mm256_sub_epi32(_mm256_set1_epi32(b ? 0 : 255), cq), _mm256_set1_epi32(4)), 3));
      _mm256_store_si256((__m256i *)(v + 8 * j), _mm256_or_si256(_mm256_or_si256(cur, _mm256_slli_epi32(t, 16)), _mm256_slli_epi32(cq, 24)));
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
  void prime(PriorRef<i32>) {}      // (no trained start: Model::start())
  void rates(bool) {}               // (nor rates of one)
  void rise(u64, bool) {}
  static constexpr sz prior_n() { return 0; }
  void learn(PriorTab *, PriorCnt *) {}
  static sz cs_rows_n() { return 0; }
  template <class T_>
  void prime_cnt(PriorRef<T_>) {}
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
