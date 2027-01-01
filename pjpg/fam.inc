// A model family (oggcomp's tc_fam, balrogg-P-hash tc_fam.inc): the integer
// coder every IDX family is. A value is a cascade of binary decisions --
// zero? one? two? then the length of the rest in unary and its bits below
// the top one -- and each decision is predicted from up to ten counters
// (tables A-E, H-L under as many contexts), an SSE of the first one's, three
// mixers, a final one of theirs and two SSEs of its output (kalman.inc: a
// row each of a Kalman filter), all indexed by the decision's node in the cascade; a level's
// families may have fewer (four counters and one mixer at -1: the shape is
// the family's class's, famcfg.inc). Decisions outside the cascade use
// bit() with nodes of their own, and the sign of a value has its own
// counters (G). prp, when set, is one more prediction for the mixer; hint,
// a magnitude the value is expected near, one more set of counters.
//
// Changed from oggcomp: no codebook-derived priors (tc_pcur), errors jump
// to traps (err.inc), and the parameters come from a class (the template
// argument C) whose constants the shipping build folds into the code.

namespace pjpg_fw {

constexpr int TC_MIXN = 24;
constexpr int TC_NODE = 13;
constexpr int TC_MTREE = 6;
constexpr int TC_MPER = (1 << TC_MTREE) - 1 + 13;
constexpr int TC_MNODE = 13 * TC_MPER;
constexpr int TC_NBMAX = 62;
static INLINE int tc_node_len(int k) { return 3 + (k < 9 ? k : 9); }
//  A mantissa bit's node: by the length, and for the top mt bits (up to
//  TC_MTREE) by the bits above them (pref, a 1 and those), the rest by
//  position
static INLINE int tc_node_man(int nb, int p, u64 pref, int mt) {
  return (nb > 12 ? 12 : nb) * TC_MPER + (p < mt ? (int)pref - 1 : (1 << TC_MTREE) - 1 + (p > 12 ? 12 : p));
}
static void tc_vfits(const char *what, sz vol, sz nodes) {
  if(!(vol > 0 && vol < ((sz)1 << 31) && nodes > 0))
    err_raise("an IDX family gives the %s an index of %" PRIu64 " rows; a Volume must stay under 2^31", what, (u64)vol);
}
static void tc_ifits(const char *what, sz vol, sz mult) {
  tc_vfits(what, vol, mult);
  if(!(vol * mult < ((sz)1 << 31)))
    err_raise("an IDX family gives the %s %" PRIu64 " rows of %" PRIu64 "; the product must stay under 2^31", what, (u64)vol, (u64)mult);
}
//  The context indices of one value: what idx2inc.pl's MakeIndex builds
//  (c: the counters', A-E, H-L in turn)
struct tcx {
  int c[10];
  int s, f, m, w, t, n, g;
  int r;  // 1: noise (bm.inc: mixer 3's rows by t; C::make sets it)
};
//  noise: a family's variable nd (the distinct bytes lately) at t or above
//  (t 0, or a family without nd: never)
template <class V>
INLINE auto tc_noise_(const V &D, int t, int) -> decltype((void)D.nd, 0) {
  return t && D.nd >= t;
}
template <class V>
INLINE int tc_noise_(const V &, int, long) {
  return 0;
}
template <class V>
INLINE int tc_noise(const V &D, int t) {
  return tc_noise_(D, t, 0);
}
//  A family's tables, in the order tc_fam takes them (its class's
//  tables(), famcfg.inc): those its shape has (the counters' of its
//  class's type, C::Cnt)
template <class Cnt>
struct tc_tabs {
  Cnt *cnt[10];
  cm_cnt *T, *G;
  i32 *W, *WM, *W2, *W3, *WF;
  ks_pt *SA, *S, *F;
  void Init() { memset((void *)this, 0, sizeof *this); }  // (none)
};

//  The range coder of a run (a stream compressed or decompressed), with
//  where its bits went, by stage (-v): the base of the run's model, which
//  is the coroutine the run is (rcio.inc), and what the model's families
//  code through, each by a pointer to it (wire()). Runs share nothing, so
//  that any number of them can go at once, on as many threads (-t). The
//  direction is a template parameter, f_DEC as in Rangecoder: 0 codes, 1
//  decodes.
template <int f_DEC> struct tc_rc : Rangecoder<f_DEC> {
  u64 tc_bits[32];  // (pjpg: in 1/65536 bit, from tables.inc's pj_cost12)
  u64 tc_syms[32];
  int tc_stage;
  bool tc_verbose;
  bool tc_dry;  // (pjpg, version 98: the byte model's start) bits learnt, not coded
  void Init() {
    for(int i = 0; i < 32; i++)
      tc_bits[i] = 0, tc_syms[i] = 0;
    tc_stage = 0;
    tc_verbose = false;
    tc_dry = false;
  }
};
//  One bit through it (in a dry run, bit as it is, decompressing too): p
//  P(0) in 12 bits, or (tc_bit15()) f in 15
template <int f_DEC> static INLINE int tc_bit(tc_rc<f_DEC> *rc, int p, int bit) {
  if(UNLIKELY(rc->tc_dry))
    return bit;
  uint b = (uint)bit;
  if(!f_DEC && rc->tc_verbose)
    rc->tc_bits[rc->tc_stage] += pj_cost12[bit ? CM_PONE - p : p];
  rc->rc_Process((uint)(p << 3), b);
  return (int)b;
}
template <int f_DEC> static INLINE int tc_bit15(tc_rc<f_DEC> *rc, u32 f, int bit) {
  if(UNLIKELY(rc->tc_dry))
    return bit;
  uint b = (uint)bit;
  if(!f_DEC && rc->tc_verbose)
    rc->tc_bits[rc->tc_stage] += pj_cost12[bit ? CM_PONE - (f >> 3) : f >> 3];
  rc->rc_Process((uint)f, b);
  return (int)b;
}

//  The dump (IDX/famtune.cpp): what each family is asked to code as the
//  compressor runs, written by a build with PJPG_DUMP to
//  $PJPG_DUMP/<family>.dump -- R where a stream starts, then the
//  variables of each value (M, at make()), each select() (S), and each
//  decision with what reaches it from outside the family: the outside
//  prediction and the hint's state (B a decision of bit_x(); m a mantissa
//  bit, by its place in the number, so that the tree's depth mt can
//  change; G a sign). None of it depends on the family's parameters, so
//  that famtune codes one dump again under each of them. A record is its
//  letter and its numbers, each a zigzag varint (a byte for those within
//  -64..63), in the order of tc_dump's calls below.
static INLINE void tc_dump_put(FILE *f, i64 v) {
  u64 u = ((u64)v << 1) ^ (u64)(v >> 63);
  for(; u >= 0x80; u >>= 7)
    putc((int)(u & 0x7F) | 0x80, f);
  putc((int)u, f);
}
static INLINE i64 tc_dump_get(const char *&p, const char *e) {
  u64 u = 0;
  for(int s = 0;; s += 7) {
    if(UNLIKELY(p == e || s > 63))
      err_raise("a dump cut short");
    u8 c = (u8)*p++;
    u |= (u64)(c & 0x7F) << s;
    if(!(c & 0x80))
      break;
  }
  return (i64)(u >> 1) ^ -(i64)(u & 1);
}
#ifdef PJPG_DUMP
//  (version 77: the chroma planes' state's families, ".c": their own files)
static thread_local const char *tc_dump_sfx = "";
//  (each family's own, for each model: R as its model starts; none for a
//  decompressor's, fam null)
struct tc_dump {
  FILE *f;
  long start;  // where this model's records begin
  void Init(const char *fam) {
    f = nullptr;
    start = 0;
    const char *dir = getenv("PJPG_DUMP");
    if(!fam || !dir || !*dir)
      return;
    size_t n = strlen(dir) + strlen(fam) + strlen(tc_dump_sfx) + 8;
    char *fn = (char *)mem_alloc(n);
    snprintf(fn, n, "%s/%s%s.dump", dir, fam, tc_dump_sfx);
    f = fopen(fn, "ab");
    if(!f) {
      char why[256];
      snprintf(why, sizeof why, "cannot write %s", fn);
      mem_free(fn);
      err_raise("%s", why);
    }
    mem_free(fn);
    fseek(f, 0, SEEK_END);
    start = ftell(f);
    putc('R', f);
  }
  void Quit() {
    if(f)
      fclose(f);
    f = nullptr;
  }
  //  a model whose compression starts over (kRestart): its records go
  void discard() {
    if(!f)
      return;
    fflush(f);
#ifdef _WIN32
    _chsize_s(_fileno(f), start);
#else
    if(ftruncate(fileno(f), start))
      err_raise("cannot cut a dump short");
#endif
    putc('R', f);  // (appended: at the end, where it was cut)
  }
  template <class... A> void rec(char tag, A... a) {
    if(!f)
      return;
    putc(tag, f);
    int unused[] = {0, (tc_dump_put(f, (i64)a), 0)...};
    (void)unused;
  }
  void vars(const int *v, int n) {  // M
    if(!f)
      return;
    putc('M', f);
    for(int i = 0; i < n; i++)
      tc_dump_put(f, v[i]);
  }
};
#define TC_DUMP(x)                                                                                                     \
  do {                                                                                                                 \
    if(ENC)                                                                                                            \
      dump_.x;                                                                                                         \
  } while(0)
#else
#define TC_DUMP(x)                                                                                                     \
  do {                                                                                                                 \
  } while(0)
#endif

//  A counter's probabilities stretched: looked up (cm_cnt2), or as the
//  counter keeps them (cm_cnt2s)
static INLINE int tc_sp(const cm_cnt2 &c) { return cm_stretch(c.P()); }
static INLINE int tc_sq(const cm_cnt2 &c) { return cm_stretch(c.Q()); }
static INLINE int tc_sp(const cm_cnt2s &c) { return c.sp; }
static INLINE int tc_sq(const cm_cnt2s &c) { return c.sq; }
#ifdef PJPG_AVX2
//  (1 once a value family has found loads faster than AVX2 gathers,
//  jfam.inc: then the count families' tables and the fits' inputs, j_ls_x(),
//  are read by loads too)
static int jv_gslow;
//  The same of four counters at once (four false: two, the upper lanes 0),
//  as the 32-bit lanes P and Q of each in turn (v: P and Q so)
static INLINE __m256i tc_st4(cm_cnt2 *const *, bool, __m256i v) {
  if(__atomic_load_n(&jv_gslow, __ATOMIC_RELAXED)) {
    alignas(32) u32 t[8];
    _mm256_store_si256((__m256i *)t, v);
    return _mm256_setr_epi32(cm_st[t[0]], cm_st[t[1]], cm_st[t[2]], cm_st[t[3]], cm_st[t[4]], cm_st[t[5]], cm_st[t[6]], cm_st[t[7]]);
  }
  return _mm256_srai_epi32(_mm256_slli_epi32(_mm256_i32gather_epi32((const int *)cm_st, v, 2), 16), 16);
}
static INLINE __m256i tc_st4(cm_cnt2s *const *c, bool four, __m256i) {
  auto ld = [&](int k) {
    int v;
    memcpy(&v, &c[k]->sp, 4);
    return v;
  };
  return _mm256_cvtepi16_epi32(four ? _mm_setr_epi32(ld(0), ld(1), ld(2), ld(3)) : _mm_setr_epi32(ld(0), ld(1), 0, 0));
}
//  At their update, what a counter's 8-byte store writes above its q, in
//  the odd lanes' upper halves: the next counter's p as it was (cm_cnt2,
//  from cv, the counters as read), or its new P stretched (cm_cnt2s, from
//  nv, the new p and q, and t1, the new counts; sn: P and Q stretched)
static INLINE __m256i tc_upper(cm_cnt2 *const *, __m256i cv, __m256i, __m256i, __m256i &) {
  return _mm256_andnot_si256(_mm256_set1_epi32(0xFFFF), cv);
}
static INLINE __m256i tc_upper(cm_cnt2s *const *, __m256i, __m256i nv, __m256i t1, __m256i &sn) {
  const __m256i m16 = _mm256_set1_epi32(0xFFFF);
  __m256i v = _mm256_max_epi32(_mm256_srli_epi32(_mm256_and_si256(nv, m16), CM_CBITS - CM_PBITS), _mm256_set1_epi32(1));
  v = _mm256_blendv_epi8(v, _mm256_set1_epi32(CM_PHALF), _mm256_cmpeq_epi32(t1, _mm256_setzero_si256()));
  sn = _mm256_and_si256(_mm256_i32gather_epi32((const int *)cm_st, v, 2), m16);
  return _mm256_slli_epi64(_mm256_and_si256(sn, _mm256_set1_epi64x(0xFFFF)), 48);
}
//  and cm_cnt2s's Q stretched, after the store
static INLINE void tc_put_sq(cm_cnt2 *const *, bool, __m256i) {}
static INLINE void tc_put_sq(cm_cnt2s *const *c, bool four, __m256i sn) {
  c[0]->sq = (i16)_mm256_extract_epi16(sn, 2);
  c[1]->sq = (i16)_mm256_extract_epi16(sn, 6);
  if(four) {
    c[2]->sq = (i16)_mm256_extract_epi16(sn, 10);
    c[3]->sq = (i16)_mm256_extract_epi16(sn, 14);
  }
}
#endif
//  counter A's P stretched, as the mixers see it without SSEs (p1 = its P)
static INLINE int tc_x20(const cm_cnt2 *, int p1) { return cm_stretch(p1); }
static INLINE int tc_x20(const cm_cnt2s *c, int) { return c->sp; }

// a prefix counter's rate by its count n (tc_fam::px_up()): 2 / (2n + 3),
// Q16 (jv_fam's); (version 145) at its count's top, 15, 2 / 99 (as a count
// of 48): mma.jpg 0.13 % smaller (the values' 0.11 %, the edges' counts'
// 0.02 %), crops of it 0.07 % to 0.09 %, drawn images the same within a
// few bytes (2 / 21, 2 / 51, 2 / 83, 2 / 131, 2 / 259: 0.10 % larger, 0.08
// %, 0.12 %, 0.12 %, 0.09 % and 0.01 % smaller)
static const u16 tc_pxr[16] = {43690, 26214, 18724, 14563, 11915, 10082, 8738, 7710, 6898, 6241, 5698, 5242, 4854, 4519, 4228, 3971};
static const u16 kPxR145 = 1323;

//  A family of a level: C is its configuration class (famcfg.inc), whose
//  constants (the shape, the rates, which indices are hashed) shape the
//  code here and, in the shipping build, are folded into it
template <int f_DEC, class C> struct tc_fam {
  static constexpr int ENC = (f_DEC == 0);
  static const int NC = C::NC, NIN = C::NIN, ND = C::ND, MND = C::MND;
  static_assert(NC % 2 == 0 && NC >= 2 && NC <= 10, "tc_fam: an even count of counters, up to 10");
  static_assert(ND < 256, "tc_fam: a family of bytes is bm_fam's");
  static constexpr bool kOwn = false;  // (its tables the template's: wire())
  typedef typename C::Cnt Cnt;  // cm_cnt2, or cm_cnt2s
  tc_rc<f_DEC> *rc;  // the coder of the model it belongs to
#ifdef PJPG_DUMP
  tc_dump dump_;
#endif
  Cnt *cnt[NC];  // the counters' tables: A-E, H-L, the first NC
  cm_cnt *G, *T;
  //  The mixers and the SSEs are coder0i's (archive version 152: kalman.inc),
  //  of the decision's 0 (its P(0), stretched, as the counters' are): the
  //  three first mixers' weights and covariances (by m, w and s), the final
  //  one's (by node and hs), the mantissa's; an SSE by s that refines the
  //  first counter, as an input, and those by s and f of the output
  i32 *W[3], *WF, *WM;
  i16 *P[3], *PF, *PM;
  u32 nd;  // (km_tick()'s)
  ks_pt *SA, *S, *F;
  //  a covariance's start by the node: its diagonal, of the first mixers and
  //  the final one, and the trained one (prior.inc's jc_FAM: a node's of the
  //  first mixers, then those of the final one; null: the plain one); the
  //  mantissa mixer's
  i32 *dg, *dgf, dgm[8];
  const i32 *cst;
  alignas(32) int x[NIN];  // (the inputs)
  int prp;          // an outside prediction of P(0) for the mixers, -1 for none
  const int *prpa;  // or one per node
  //  (archive version 144) or, where pxl is set (null: none), counters of
  //  the decision's node in a line of the prefix counters (JModel::px_take():
  //  an edge's count), the node's at pxi (px_in(), px_up())
  u16 *pxl;
  u32 pxi;
  u8 pxd;  // (version 147) pxl a row of a counter per node (JModel::px_row(): the 7x7 count's)
  u16 pxr15;  // the rate at the count's top (JModel::px_take(): tc_pxr's, or version 145's kPxR145)
  //  A magnitude code() expects the value near, -1 none: each decision
  //  then also sees the hint's own decision there while the value agrees
  //  with it so far, or which side of it the value went (hs: 0 no hint,
  //  1/2 the hint decides 0/1, 3 the value is above it, 4 below), through
  //  counters of its own by the t index and node (Z; ZM for the mantissa).
  i64 hint;
  int hs;
  u32 bz;
  Buf<cm_cnt2> Z;
  Buf<cm_cnt> ZM;
  sz cb[NC];  // the rows of the counters' contexts (select()), and of the others:
  u32 bs, bf, bm[3], bt, bn, bg;  // (the SSEs', the three mixers', the mantissa's, the signs')
  //  the counters' limits and targets (bit 0, 1) as 32-bit lanes, two each
  //  (cn_v: their arrays in this order in memory, coded at once)
  int cn_lim[24], cn_tg[2][24];
  bool cn_v;
  //  (Init(), then wire() to its tables as the model starts; on zeroed
  //  memory: what it sets not, as it codes, is 0)
  void Init() {
    Z.Init();
    ZM.Init();
    cn_v = false;
    for(int i = 0; i < 3; i++)
      P[i] = nullptr;
    PF = PM = nullptr, dg = dgf = nullptr, cst = nullptr, nd = 0;
    ptab = pctab = nullptr, pcells = nullptr;
#ifdef PJPG_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  void Quit() {
    if(ENC && ptab)
      told(true), ptab = pctab = nullptr;
    if(ENC && pcells)
      prior_train->g.lock(), told_cells(), prior_train->g.unlock(), pcells = nullptr;
    Z.Quit();
    ZM.Quit();
    for(int i = 0; i < 3; i++)
      if(P[i])
        tc_unmap(P[i], mix_rows(i) * sizeof(i16) * NIN * NIN), P[i] = nullptr;
    if(PF)
      tc_unmap(PF, mix_rows(3) * sizeof(i16) * 64), PF = nullptr;
    if(PM)
      tc_unmap(PM, C::kN * MND * sizeof(i16) * 64), PM = nullptr;
    mem_free(dg), dg = nullptr, mem_free(dgf), dgf = nullptr;
#ifdef PJPG_DUMP
    dump_.Quit();
#endif
  }
  void wire(typename C::T *t, tc_rc<f_DEC> *r) {
    rc = r;
    tc_tabs<Cnt> b;
    b.Init();
    C::tables(t, b);
    for(int k = 0; k < NC; k++)
      cnt[k] = b.cnt[k];
    T = b.T;
    G = b.G;
    {
      static const char *const name[10] = {"counter A", "counter B", "counter C", "counter D", "counter E",
                                           "counter H", "counter I", "counter J", "counter K", "counter L"};
      for(int k = 0; k < NC; k++)
        tc_vfits(name[k], C::kc[k], ND);
      // (and their rows times nodes: bt and bg, below, are 32-bit products)
      tc_ifits("counter T", C::kT, MND);
      tc_ifits("counter G", C::kG, C::NG);
      static const char *const mix[4] = {"mixer", "mixer 2", "mixer 3", "final mixer"};
      for(int i = 0; i < 4; i++)
        tc_ifits(mix[i], mix_rows(i), i < 3 ? NIN * NIN : 64);
      tc_ifits("mantissa mixer", C::kN, (sz)MND * 64);
      tc_ifits("SSE by s", C::kS, (sz)ND * KS_N);
      tc_ifits("SSE by f", C::kF, (sz)ND * KS_N);
      //  (a covariance's memory zeros, no page of it made before its row learns)
      W[0] = b.W, W[1] = b.W2, W[2] = b.W3, WF = b.WF, WM = b.WM;
      for(int i = 0; i < 3; i++)
        P[i] = (i16 *)tc_map(mix_rows(i) * sizeof(i16) * NIN * NIN, "a family's mixer");
      PF = (i16 *)tc_map(mix_rows(3) * sizeof(i16) * 64, "a family's final mixer");
      PM = (i16 *)tc_map(C::kN * MND * sizeof(i16) * 64, "a family's mantissa mixer");
      SA = b.SA, S = b.S, F = b.F;
      dg = (i32 *)mem_alloc(sizeof(i32) * ND * NIN), dgf = (i32 *)mem_alloc(sizeof(i32) * ND * 8);
      cst = nullptr, starts();
      km_diag<8, KM_Q2>(dgm, nullptr, 0, KM_P0);
      for(sz k = 0; k < C::kN * MND * 8; k++)
        WM[k] = k % 8 < 3 ? (1 << KM_WQ) / 3 : 0;
    }
    //  (the inputs past the last are 0 for good)
    for(int i = 0; i < NIN; i++)
      x[i] = 0;
    cn_v = true;
    for(int k = 0; k < 12; k++)
      for(int i = 0; i < 2; i++) {
        cn_lim[2 * k + i] = k < NC ? C::lim[k] : 0;
        cn_tg[0][2 * k + i] = k < NC ? CM_CONE - 1 - C::tg[k] : 0;
        cn_tg[1][2 * k + i] = k < NC ? C::tg[k] : 0;
      }
    for(int k = 0; k + 1 < NC; k++)
      cn_v &= cnt[k] < cnt[k + 1];
    prp = -1;
    prpa = nullptr;
    pxl = nullptr, pxi = 0, pxd = 0, pxr15 = tc_pxr[15];
    hint = -1;
    hs = 0;
  }
  //  The rows of mixers 1-3 and (3) of the final one, and the covariances'
  //  starts of the nodes
  static constexpr sz mix_rows(int i) { return i == 3 ? (sz)ND * 5 : (sz)(i == 0 ? C::kM : i == 1 ? C::kW : C::kS) * ND; }
  static constexpr sz kCs = km_half(NIN), kCf = km_half(8);
  void starts() {
    for(int n = 0; n < ND; n++) {
      km_diag<NIN, KM_Q1>(dg + n * NIN, cst ? cst + (sz)n * kCs : nullptr, NIN, KM_P0);
      km_diag<8, KM_Q2>(dgf + n * 8, cst ? cst + ND * kCs + (sz)n * kCf : nullptr, 8, KM_PF);
    }
  }
  //  The start: the trained one (archive version 29 on; prior.inc), every
  //  row of mixers 1-3 its own weights, Q16, the final mixer's rows (node and
  //  hs) theirs, the covariances by the node; or (null) the plain one, a
  //  mixer's weights alike and their sum 1
  void prime(PriorRef<i32> p, PriorRef<i32> c) {
    TC_DUMP(rec('P', p.p != nullptr));
    if(p.p && (p.n != prior_n() || c.n != prior_cn()))
      err_raise("internal: %s's start weights in prior.inc are not its mixers'", C::name());
    const i32 *q = p.p;
    for(int i = 0; i < 4; i++) {
      const int n = i < 3 ? NIN : 8, m = i < 3 ? 2 * NC + 4 : 4;
      i32 *const w = i < 3 ? W[i] : WF;
      const sz e = mix_rows(i) * (sz)n;
      for(sz k = 0; k < e; k++)
        w[k] = q ? q[k] * 256 : k % (sz)n < (sz)m ? (1 << KM_WQ) / m : 0;
      q = q ? q + e : q;
    }
    cst = c.p, starts();
  }
  //  (its values, by the family's contexts)
  static constexpr sz prior_n() { return (mix_rows(0) + mix_rows(1) + mix_rows(2)) * NIN + mix_rows(3) * 8; }
  static constexpr sz prior_cn() { return (sz)ND * (kCs + kCf); }
  //  (pjpg p, ptab.inc) those told to tables m and c, as the model starts
  //  and, by Quit(), as it ends
  PriorTab *ptab, *pctab;
  void learn(PriorTab *m, PriorTab *c) {
    if(prior_train->learn && !prior_train->cells)
      ptab = m, pctab = c, told(false);
  }
  //  (archive version 153) the counters' start (ptab.inc), in the tables as
  //  they are mapped; and (pjpg p) what they have become as the model ends
  static sz cells_n() {
    sz n = 0;
    for(int k = 0; k < NC; k++)
      n += C::kc[k] * ND;
    return (n + 15) / 16 * 16;
  }
  template <class U> void prime_cells(PriorRef<U> p) {
    if constexpr(sizeof(U) == 2) {
      int i = 0;
      sz o = 0;
      cells_each(p, cells_n(), C::name(), [&](sz k, u32 P, u32 n) {
        while(k - o >= C::kc[i] * ND)
          o += C::kc[i++] * ND;
        cnt[i][k - o].start((u16)P, (u16)(n < (u32)C::lim[i] ? n : (u32)C::lim[i]));
      });
    }
  }
  PriorCells *pcells;
  void learn_cells(PriorCells *t) {
    if(prior_train->learn && prior_train->cells && t->cells)
      pcells = t;
  }
  NOINLINE void told_cells() {
    sz o = 0;
    for(int i = 0; i < NC; o += C::kc[i++] * ND)
      for(sz k = 0; k < C::kc[i] * ND; k++)
        if(cnt[i][k].t)
          pcells->told(o + k, cnt[i][k].p, cnt[i][k].t, 4);
  }
  NOINLINE void told(bool end) {
    prior_train->g.lock();
    if(end) {
      for(int i = 0; i < 3; i++)
        prior_rows<NIN, KM_Q1>(ptab, pctab, (sz)i, W[i], P[i], dg, 0, [](sz k) { return k % ND; });
      prior_rows<8, KM_Q2>(ptab, pctab, 3, WF, PF, dgf, 1, [](sz k) { return k / 5; });
    } else {
      const PriorSec s[4] = {{mix_rows(0), NIN, ND, false}, {mix_rows(1), NIN, ND, false}, {mix_rows(2), NIN, ND, false}, {mix_rows(3), 8, 0, false}};
      const i32 *const w[4] = {W[0], W[1], W[2], WF};
      ptab->begin(s, w, 4);
      prior_cov<NIN>(pctab, ND, dg, dgf);
    }
    prior_train->g.unlock();
  }
  //  The coding calls of the model: make() a value's indices from its
  //  variables (C::make; a dump records them), select() the rows they
  //  pick, then code it (code(), codes(), bit(), sign())
  INLINE void make(const typename C::V &D, tcx &X) {
    TC_DUMP(vars(reinterpret_cast<const int *>(&D), sizeof D / sizeof(int)));
    C::make(D, X);
  }
  //  (bin's: its slots)
  void size_class(int, bool = false, int = 0) {}
  INLINE void select(const tcx &x) {
    TC_DUMP(rec('S'));
    for(int k = 0; k < NC; k++)
      cb[k] = (sz)(C::hc[k] ? tc_hrow((u32)x.c[k], C::hc[k]) : (u32)x.c[k]) * ND;
    bs = (C::hS ? tc_hrow((u32)x.s, C::hS) : (u32)x.s) * ND;
    bf = (C::hF ? tc_hrow((u32)x.f, C::hF) : (u32)x.f) * ND;
    bm[0] = (C::hM ? tc_hrow((u32)x.m, C::hM) : (u32)x.m) * ND, bm[1] = (u32)x.w * ND, bm[2] = bs;
    bz = C::hT ? tc_hrow((u32)x.t, C::hT) : (u32)x.t;
    bt = bz * MND;
    bn = (C::hN ? tc_hrow((u32)x.n, C::hN) : (u32)x.n) * MND;
    bg = (u32)x.g;
    fetch(0);
  }
  INLINE int bit(int node, int b) {
    if(UNLIKELY((unsigned)node >= (unsigned)ND))
      err_raise("internal: decision node %d of a family of %d", node, ND);
    return bit_x(node, b);
  }
  void dump_discard() { TC_DUMP(discard()); }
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
      err_raise("internal: sign context %u of a family of %d", sc, C::NG);
    TC_DUMP(rec('G', sc, s));
    cm_cnt g = G[bg * (u32)C::NG + sc];
    s = tc_bit(rc, g.P(), ENC && s);
    g.upd(s, C::rG, C::mwG);
    G[bg * (u32)C::NG + sc] = g;
    return s;
  }
  //  The rows a decision of the node reads, on their way into the cache
  //  (for the first node from select(), for the next while one is coded)
  INLINE void fetch(int node) {
    for(int k = 0; k < NC; k++)
      CM_PREFETCH(cnt[k] + cb[k] + node);
    CM_PREFETCH(SA + (sz)(bs + (u32)node) * KS_N + 8);
    CM_PREFETCH(S + (sz)(bs + (u32)node) * KS_N + 8);
    CM_PREFETCH(F + (sz)(bf + (u32)node) * KS_N + 8);
    for(int i = 0; i < 3; i++) {
      const sz r = bm[i] + (u32)node;
      CM_PREFETCH(W[i] + r * NIN);
      CM_PREFETCH(W[i] + r * NIN + NIN - 1);
      CM_PREFETCH(P[i] + r * NIN * NIN);
      CM_PREFETCH(P[i] + r * NIN * NIN + 16);
    }
  }
  //  (No -Wmaybe-uninitialized here: cnt_inputs sets the counters' vectors
  //  and cnt_update reads them, both where cn_v, but GCC at -O3 with AVX2
  //  cannot tell that the coding in between leaves cn_v as it was. Reading
  //  cn_v once instead, so that it could, ran 0.05% more instructions at -1
  //  and measured up to 3% slower there: the origin codec's review, A8.)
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
#ifdef PJPG_AVX2
    __m256i cv[(NC + 3) / 4], st[(NC + 3) / 4];
#endif
  };
  INLINE int bit_x(int node, int b) {
    TC_DUMP(rec('B', node, b, prpa ? prpa[node] : prp, hs));
    if(node + 1 < ND)
      fetch(node + 1);
    CntRows r;
    for(int k = 0; k < NC; k++)
      r.cp[k] = cnt[k] + cb[k] + node;
#ifdef PJ_CELLS_ONLY
    if(prior_train && prior_train->cells) {
      for(int k = 0; k < NC; k++)
        r.cp[k]->upd(b, C::lim[k], C::tg[k]);
      return b;
    }
#endif
    //  The mixers' inputs: the counters' two probabilities each (in the
    //  order of the arrays), an SSE's refinement of the first's, the outside
    //  prediction, the bias and the hint's counter (stretched), then zeros
    //  to a multiple of 8
    ks_pred sa;
    sa.pp(SA + (sz)(bs + (u32)node) * KS_N, cm_stretch(cnt_inputs(r)));
    int pp = prpa ? prpa[node] : prp;
    cm_cnt2 *zc = hs ? &Z[((sz)bz * ND + (u32)node) * 5 + (u32)hs] : nullptr;
    mix_inputs(r, sa.z, pp >= 0 ? cm_stretch(pp) : pxl ? px_in(node) : 0, zc ? cm_stretch(zc->P()) : 0);
    b = mix_code(node, b);
    sa.upd(!b, sa.p, C::sg, 0);
    if(pxl)
      px_up(b);
    cnt_update(r, b);
    if(zc)
      zc->upd(b, C::rT, C::mwT);
    return b;
  }
  //  (version 144) a node's prefix counter (nodes 1 to 8 one each, the
  //  rest the slot's last 7 by a hash): a 12-bit P(1) and a 4-bit count, 0
  //  not seen; its input 4 times the stretched P(0), as an outside
  //  prediction's (x 1 took 0.07 % more of mma.jpg, x -1 0.08 %, x 2 0.01
  //  %, x 8 0.05 %)
  //  (version 147: a row's (pxd), the node's own, twice the stretched P(0))
  INLINE int px_in(int node) {
    pxi = pxd ? (u32)node : node <= 8 ? (u32)node : 9 + (u32)(((u64)((u32)node * 0x9E3779B1u) * 7) >> 32);
    const u32 c = pxl[pxi];
    return (c & 15) ? (pxd ? -2 : -4) * cm_stretch((int)(c >> 4)) : 0;
  }
  //  (the rate 2 / (2n + 3), tc_pxr; at 15 pxr15)
  INLINE void px_up(int b) {
    const u32 c = pxl[pxi], n = c & 15;
    i32 p = n ? (i32)(c >> 4) : 2048;
    p += (i32)(((i64)((b ? 4095 : 0) - p) * (i32)(n < 15 ? tc_pxr[n] : pxr15)) >> 16);
    p = p < 1 ? 1 : p > 4094 ? 4094 : p;
    pxl[pxi] = (u16)((u32)p << 4 | (n + (n < 15)));
  }
  //  the counters' probabilities, as the mixers' inputs (where cn_v, in
  //  r.st); A's (the first counter's) P
  INLINE int cnt_inputs(CntRows &r) {
    int pa;
    constexpr int NV = (NC + 3) / 4;  // the counters' vectors: four in each, the last two or four
#ifdef PJPG_AVX2
    //  (cn_v: the counters all at once, as 64-bit lanes p, t, q and the next
    //  counter's p, cm_cnt2s's own P stretched, four to a vector; their
    //  probabilities as 32-bit lanes, P and Q of each in turn)
    if(cn_v) {
      auto ld2 = [&](int k) {
        return _mm_unpacklo_epi64(_mm_loadl_epi64((const __m128i *)r.cp[k]), _mm_loadl_epi64((const __m128i *)r.cp[k + 1]));
      };
      for(int j = 0; j < NV; j++)
        r.cv[j] = 4 * j + 2 < NC ? _mm256_inserti128_si256(_mm256_castsi128_si256(ld2(4 * j)), ld2(4 * j + 2), 1)
                               : _mm256_inserti128_si256(_mm256_setzero_si256(), ld2(4 * j), 0);
      const __m256i m16 = _mm256_set1_epi32(0xFFFF), z = _mm256_setzero_si256();
      for(int j = 0; j < NV; j++) {
        // (cm_cnt2::P and Q, then cm_stretch, or as cm_cnt2s keeps them)
        __m256i t = _mm256_srli_epi32(_mm256_shuffle_epi32(r.cv[j], 0xA0), 16);
        __m256i v = _mm256_max_epi32(_mm256_srli_epi32(_mm256_and_si256(r.cv[j], m16), CM_CBITS - CM_PBITS), _mm256_set1_epi32(1));
        v = _mm256_blendv_epi8(v, _mm256_set1_epi32(CM_PHALF), _mm256_cmpeq_epi32(t, z));
        if(!j)
          pa = _mm256_cvtsi256_si32(v);
        r.st[j] = tc_st4(r.cp + 4 * j, 4 * j + 2 < NC, v);
      }
    } else
#endif
    {
      for(int k = 0; k < NC; k++) {
        r.cn[k] = *r.cp[k];
        x[2 * k] = tc_sp(r.cn[k]);
        x[2 * k + 1] = tc_sq(r.cn[k]);
      }
      pa = r.cn[0].P();
    }
    (void)NV;
    return pa;
  }
  //  the mixers' inputs, the counters' and the four more
  INLINE void mix_inputs(const CntRows &r, int x20, int x21, int x23) {
    (void)r;
#ifdef PJPG_AVX2
    if(cn_v) {
      //  the 32-bit lanes in vectors of 8: the counters', then the four
      //  more (after the last two counters' where their count is not a
      //  multiple of 4), then zeros
      __m256i *const zz = (__m256i *)x;
      const __m128i ex = _mm_setr_epi32(x20, x21, 256, x23);
      for(int j = 0; j < NC / 4; j++)
        _mm256_store_si256(zz + j, r.st[j]);
      if(NC % 4)
        _mm256_store_si256(zz + NC / 4, _mm256_inserti128_si256(r.st[NC / 4], ex, 1));
      else
        _mm256_store_si256(zz + NC / 4, _mm256_inserti128_si256(_mm256_setzero_si256(), ex, 0));
    } else
#endif
    {
      x[2 * NC] = x20;
      x[2 * NC + 1] = x21;
      x[2 * NC + 2] = 256;
      x[2 * NC + 3] = x23;
    }
  }
  //  the mixing, the bit coded with it, and the mixers and SSEs trained:
  //  all of P(0), the event that the bit is 0
  INLINE int mix_code(int node, int b) {
    i32 *w[3];
    i16 *p[3];
    for(int i = 0; i < 3; i++)
      w[i] = W[i] + (sz)(bm[i] + (u32)node) * NIN, p[i] = P[i] + (sz)(bm[i] + (u32)node) * NIN * NIN;
    const sz fr = (sz)node * 5 + (u32)hs;  // by node and hint state
    i32 *const wf = WF + fr * 8;
    i16 *const pf = PF + fr * 64;
    alignas(32) i32 y[8];
    km_dots<NIN, 3>(w, x, y);
    y[3] = 256, y[4] = y[5] = y[6] = y[7] = 0;
    const i32 df = km_dot1<4>(wf, y);
    const u32 p2 = pj_sq16[df + 2048];
    ks_pred s, f;
    s.pp(S + (sz)(bs + (u32)node) * KS_N, df), f.pp(F + (sz)(bf + (u32)node) * KS_N, df);
    u32 pr = (u32)(2 * C::bw * p2 + (16 - C::bw) * (s.p + f.p) + 16) >> 5;
    pr = pr < 16 ? 16 : pr > 65520 ? 65520 : pr;
    b = tc_bit15(rc, pr >> 1, b);
    const u32 z = !b;
    const km_start st = {dg + node * NIN, dgf + node * 8, cst ? cst + (sz)node * kCs : nullptr, cst ? cst + ND * kCs + (sz)node * kCf : nullptr, NIN};
    km_learn<NIN, 3>(z, p2, w, p, x, wf, pf, y, st, C::kg, C::ke, C::kf, nd);
    s.upd(z, pr, C::sg, C::se), f.upd(z, pr, C::sg, C::se);
    return b;
  }
  //  the counters, trained
  INLINE void cnt_update(CntRows &r, int b) {
    constexpr int NV = (NC + 3) / 4;
#ifdef PJPG_AVX2
    if(cn_v) {
      // as cm_cnt2::upd, each counter's q through its p's arithmetic with
      // the rate 8192 / 65536; written back in the order of the arrays,
      // each with the next counter's p as it was (rewritten after, where
      // the next counter is one of these), or cm_cnt2s with its new P and
      // Q stretched (tc_upper, tc_put_sq)
      const __m256i m16 = _mm256_set1_epi32(0xFFFF), z = _mm256_setzero_si256();
      const __m256i even = _mm256_setr_epi32(-1, 0, -1, 0, -1, 0, -1, 0);
      for(int j = 0; j < NV; j++) {
        __m256i t = _mm256_srli_epi32(_mm256_shuffle_epi32(r.cv[j], 0xA0), 16);
        __m256i cur = _mm256_blendv_epi8(_mm256_and_si256(r.cv[j], m16), _mm256_set1_epi32(CM_CONE / 2), _mm256_cmpeq_epi32(t, z));
        __m256i t1 = _mm256_sub_epi32(t, _mm256_cmpgt_epi32(_mm256_loadu_si256((const __m256i *)(cn_lim + 8 * j)), t));
        __m256i rec;
        if(__atomic_load_n(&jv_gslow, __ATOMIC_RELAXED)) {
          alignas(32) u32 tt[8];
          _mm256_store_si256((__m256i *)tt, t1);
          rec = _mm256_setr_epi32(cm_rec[tt[0]], 8192, cm_rec[tt[2]], 8192, cm_rec[tt[4]], 8192, cm_rec[tt[6]], 8192);
        } else
          rec = _mm256_and_si256(_mm256_mask_i32gather_epi32(_mm256_set1_epi32(8192), (const int *)cm_rec, t1, even, 2), m16);
        __m256i tg = _mm256_loadu_si256((const __m256i *)(cn_tg[b] + 8 * j));
        __m256i nv = _mm256_add_epi32(cur, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(tg, cur), rec), CM_CBITS));
        __m256i sn = z;
        __m256i up = _mm256_blend_epi32(_mm256_slli_epi32(t1, 16), tc_upper(r.cp + 4 * j, r.cv[j], nv, t1, sn), 0xAA);
        __m256i o = _mm256_or_si256(_mm256_and_si256(nv, m16), up);
        __m128i lo = _mm256_castsi256_si128(o);
        _mm_storel_epi64((__m128i *)r.cp[4 * j], lo);
        _mm_storel_epi64((__m128i *)r.cp[4 * j + 1], _mm_unpackhi_epi64(lo, lo));
        if(4 * j + 2 < NC) {
          __m128i hi = _mm256_extracti128_si256(o, 1);
          _mm_storel_epi64((__m128i *)r.cp[4 * j + 2], hi);
          _mm_storel_epi64((__m128i *)r.cp[4 * j + 3], _mm_unpackhi_epi64(hi, hi));
        }
        tc_put_sq(r.cp + 4 * j, 4 * j + 2 < NC, sn);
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
      err_raise("internal: mantissa node %d of a family of %d", node, MND);
    cm_cnt t = T[bt + node];
    // (no outside prediction: the families that code() a magnitude give
    // one per node of its head, prpa, or none)
    if(hs) {
      // with the hint's counter, through the mantissa mixer the value
      // would not use otherwise
      cm_cnt &z = ZM[((sz)bz * MND + (u32)node) * 5 + (u32)hs];
      alignas(32) i32 y[8] = {cm_stretch(t.P()), cm_stretch(z.P()), 256, 0, 0, 0, 0, 0};
      i32 *const w = WM + (sz)(bn + (u32)node) * 8;
      i16 *const p = PM + (sz)(bn + (u32)node) * 64;
      const u32 pm = pj_sq16[km_dot1<3>(w, y) + 2048];
      b = tc_bit15(rc, (pm < 16 ? 16 : pm > 65520 ? 65520 : pm) >> 1, b);
      if(!p[0])
        km_open<8, KM_Q2>(p, dgm, nullptr, 0);
      km_update<8, KM_Q2>(w, p, y, km_event(!b, pm), C::kf);
      if(km_tick(nd))
        km_noise<8, KM_N2>(p, dgm);
      t.upd(b, C::rT, C::mwT);
      T[bt + node] = t;
      z.upd(b, C::rT, C::mwT);
      return b;
    }
    b = tc_bit(rc, t.P(), b);
    t.upd(b, C::rT, C::mwT);
    T[bt + node] = t;
    return b;
  }
  //  the hint's counters made (JModel::etree_h(): a count's decisions by
  //  hs, as code()'s)
  void hint_on() {
    if(Z.empty())
      Z.fill(C::kT * (sz)ND * 5, cm_cnt2{}), ZM.fill(C::kT * (sz)MND * 5, cm_cnt{});
  }
  i64 code(const tcx &v, i64 x) {
    static_assert(ND >= TC_NODE, "tc_fam: code() takes nodes up to TC_NODE - 1");
    int k, p, nb = 0, hst = 0, hnb = 0;
    u64 u, hu = 0;
    select(v);
    if(UNLIKELY(ENC && x < 0))
      err_raise("internal: a negative magnitude");
    if(hint >= 0) {
      // hst: 1 the value agrees with the hint so far, 3 it is above, 4 below
      hst = 1;
      hint_on();
      hu = hint >= 3 ? (u64)(hint - 3) + 1 : 0;
      for(u64 t = hu; t; t >>= 1)
        hnb++;
    }
    for(k = 0; k < 3; k++) {
      int hb = hint == k;
      hs = hst == 1 ? 1 + hb : hst;
      int b = bit_x(k, ENC && x == k);
      if(hst == 1 && b != hb)
        hst = b ? 4 : 3;
      if(b) {
        hs = 0;
        return k;
      }
    }
    u = ENC ? (u64)(x - 3) + 1 : 1;
    if(ENC) {
      u64 t = u;
      while(t) {
        nb++;
        t >>= 1;
      }
    }
    for(k = 0;; k++) {
      int hb = hnb == k + 1;
      hs = hst == 1 ? 1 + hb : hst;
      int b = bit_x(tc_node_len(k), ENC && nb == k + 1);
      if(hst == 1 && b != hb)
        hst = b ? 4 : 3;
      if(b) {
        nb = k + 1;
        break;
      }
      if(UNLIKELY(k + 2 > TC_NBMAX))
        err_raise("%s a value of 2^%d or more", ENC ? "internal:" : "corrupt stream:", TC_NBMAX);
    }
    {
      u64 pref = 1;
      for(p = 0; p < nb - 1; p++) {
        int hb = (int)(hu >> (nb - 2 - p) & 1);
        hs = hst == 1 ? 1 + hb : hst;
        TC_DUMP(rec('m', nb, p, (int)((u >> (nb - 2 - p)) & 1), hs, prp, prpa != nullptr, pref));
        int mb = bitm(tc_node_man(nb, p, pref, C::mt), ENC && ((u >> (nb - 2 - p)) & 1) != 0);
        if(hst == 1 && mb != hb)
          hst = mb > hb ? 3 : 4;
        pref = pref * 2 + (u64)mb;
      }
      if(!ENC)
        u = pref;
    }
    hs = 0;
    return (i64)(u - 1) + 3;
  }
};

}  // namespace pjpg_fw
