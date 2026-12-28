// A model family (oggcomp's tc_fam, balrogg-P-hash tc_fam.inc): the integer
// coder every IDX family is. A value is a cascade of binary decisions --
// zero? one? two? then the length of the rest in unary and its bits below
// the top one -- and each decision is predicted from up to ten counters
// (tables A-E, H-L under as many contexts), an APM, three mixers and a
// second APM, all indexed by the decision's node in the cascade; a level's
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
//  A primed start's mixer rate p rising halfway to the plain start's q
//  (archive version 29 on): from block TC_RISE0 of the archive to TC_RISE1,
//  as the weights leave the trained ones for the input's; all the way
//  (full) in a part that takes the one before as context (a sequence's
//  frame: the input long, and like itself)
constexpr u64 TC_RISE0 = 4096, TC_RISE1 = 16384;
static INLINE int tc_rise(int p, int q, u64 b, bool full) {
  const int m = full ? q : (p + q) / 2;
  return b <= TC_RISE0 ? p : b >= TC_RISE1 ? m : p + (int)((i64)(m - p) * (i64)(b - TC_RISE0) / (i64)(TC_RISE1 - TC_RISE0));
}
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
  int r;  // 1: the mixers learn at their rates on noise (C::lrn, lfn; C::make sets it)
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
  u8 *WC, *WMC, *W2C, *W3C, *WFC;
  i16 *S, *F;
  u8 *SC, *FC;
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
//  One bit through it (in a dry run, bit as it is, decompressing too)
template <int f_DEC> static INLINE int tc_bit(tc_rc<f_DEC> *rc, int p, int bit) {
  if(UNLIKELY(rc->tc_dry))
    return bit;
  uint b = (uint)bit;
  if(!f_DEC && rc->tc_verbose)
    rc->tc_bits[rc->tc_stage] += pj_cost12[bit ? CM_PONE - p : p];
  rc->rc_Process((uint)(p << 3), b);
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
#ifdef PJ_PRIOR_DUMP
//  (the trainer's build, ./mk.sh prior: a model's mixer weights as it ends,
//  appended to $PJ_PRIOR_DUMP, for IDX/prior.py.) rows of n weights; for
//  each key (a row's index mod nk), the mean of the rows that moved from
//  their start (init, or row r's that of ref's row r mod refnk): "kind
//  family mixer key rows weight..."
//  The dump file opened to append, fully buffered (64 MB), so that each
//  model's dump is written whole at fclose: the threads' do not interleave.
static FILE *pj_dopen(const char *fn) {
  FILE *f = fopen(fn, "a");
  if(f)
    setvbuf(f, nullptr, _IOFBF, (size_t)1 << 26);
  return f;
}
static void tc_prior_dump(char kind, const char *fam, int id, const i32 *w, sz rows, int n, int nk, i32 init,
                          const i32 *ref, sz refnk) {
  const char *fn = getenv("PJ_PRIOR_DUMP");
  FILE *f = fn && w ? pj_dopen(fn) : nullptr;
  if(!f)
    return;
  for(int key = 0; key < nk; key++) {
    i64 acc[32] = {0}, cnt = 0;
    for(sz r = (sz)key; r < rows; r += (sz)nk) {
      const i32 *q = w + r * n;
      bool mv = false;
      for(int k = 0; k < n; k++)
        mv |= q[k] != (ref ? ref[r % refnk * n + k] : init);
      if(!mv)
        continue;
      cnt++;
      for(int k = 0; k < n; k++)
        acc[k] += q[k];
    }
    if(!cnt)
      continue;
    fprintf(f, "%c %s %d %d %lld", kind, fam, id, key, (long long)cnt);
    for(int k = 0; k < n; k++)
      fprintf(f, " %lld", (long long)(acc[k] / cnt));
    fprintf(f, "\n");
  }
  fclose(f);
}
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
//  counter A's P stretched, as the mixers see it without APMs (p1 = its P)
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
  static_assert(C::NMIX == 1 || C::NMIX == 3, "tc_fam: one mixer, or three and the final one");
  static_assert(C::NAPM == 0 || C::NAPM == 2, "tc_fam: no APM, or two");
  static constexpr bool kOwn = false;  // (its tables the template's: wire())
  typedef typename C::Cnt Cnt;  // cm_cnt2, or cm_cnt2s
  tc_rc<f_DEC> *rc;  // the coder of the model it belongs to
#ifdef PJPG_DUMP
  tc_dump dump_;
#endif
  Cnt *cnt[NC];  // the counters' tables: A-E, H-L, the first NC
  cm_cnt *G, *T;
  cm_apm ap, ap2;                  // (with APMs)
  cm_mix<NIN> mx, mx2, mx3;        // (mx2, mx3: three mixers)
  cm_mix<4> mxf;                   // (three mixers)
  cm_mix<3> mxm;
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
  sz cb[NC];  // the rows of the counters' contexts (select())
  //  A family of bytes (ND 256: bin) codes a byte's eight decisions in
  //  two runs of 15 places of each table: nodes 1-15 at a base's places
  //  1-15 (cb, s0, f0: select()), then the nodes of the subtree under the
  //  fifth decision's node (16-31) at another base's 1-15 (cb1, s1, f1:
  //  bit_x() there), each at 1 + its place in the subtree (sidx()). In a
  //  context's row of 256 the subtrees follow nodes 1-15, 15 places each
  //  (npos()): a byte reads two runs of a row, not eight places across it.
  //  Once the input's size is known (size_class()), the runs of the large
  //  tables are slots, handed out in the order they are first used, from
  //  the table's start, so that the pages an input touches are few and
  //  full:
  //  - each large counter (4096 rows or more): 2^sb[k] slots of 16 places,
  //    as many as the input's size needs, at most as many as the table
  //    holds; the context hashed to one, and with the first four
  //    decisions' outcome to the second, through an index (cix);
  //  - APM 1 and mixer 3 (s), APM 2 (f): slots of 15 rows, one for each
  //    context's first run and one for each of its subtrees (six, fix),
  //    exactly (the same model as rows).
  static constexpr bool NIB = ND == 256;
  static constexpr int kSlotX = 2;  // slots: 2^(c + kSlotX) for inputs of under 2^c bytes
  int sb[NC];   // a slotted counter's slot bits; 0: rows of ND
  u32 hc1[NC];  // its context (select()), and its second slot's first node
  sz cb1[NC];   // (bit_x(), at the fifth decision)
  u32 *cix[NC];  // its slots by the hash: 1 + the slot, 0 none yet
  u32 cnx[NC];   // its slots handed out
  u32 *six, *fix;  // s's and f's slots (none: rows), by 17 * context + run
  u32 snx, fnx;
  u32 sctx, fctx;      // s's and f's context (slots)
  u32 s0, s1, f0, f1;  // their runs' bases
  u32 bs, bf, bm, bw2, bt, bn, bg;
  int lrc, lfc;  // the mixers' rates for this value (select(): on noise or not)
  int rlr[2], rlf[2];  // mixers 1-3's and the final mixer's, as a rule and on noise (rates())
  bool rpr;            // a primed start's (rise())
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
    rates(false);
    for(int k = 0; k < NC; k++)
      cix[k] = nullptr, sb[k] = 0;
    six = fix = nullptr;
#ifdef PJ_PRIOR_DUMP
    for(int i = 0; i < 4; i++)
      snap_[i] = nullptr;
#endif
#ifdef PJPG_DUMP
    dump_.Init(ENC ? C::name() : nullptr);
#endif
  }
  void Quit() {
#ifdef PJ_PRIOR_DUMP
    // (the trainer's build: each node's mean, 's', and each row's, 'q', of
    // the rows that moved from their start, and the mixers' contexts, 'h')
    if(ENC && C::NMIX > 1 && snap_[0]) {
      i32 *const w[4] = {mx.w, mx2.w, mx3.w, mxf.w};
      const sz rows[4] = {C::kM * ND, C::kW * ND, C::kS * ND, (sz)ND * 5};
      for(int i = 0; i < 4; i++) {
        tc_prior_dump('s', C::name(), i, w[i], rows[i], i < 3 ? NIN : 4, i < 3 ? ND : ND * 5, 0, snap_[i], rows[i]);
        if(i < 3)
          tc_prior_dump('q', C::name(), i, w[i], rows[i], NIN, (int)rows[i], 0, snap_[i], rows[i]);
      }
      if(FILE *f = pj_dopen(getenv("PJ_PRIOR_DUMP")))
        fprintf(f, "h %s %d %d %d\n", C::name(), (int)C::kM, (int)C::kW, (int)C::kS), fclose(f);
      mx.w = mx2.w = mx3.w = mxf.w = nullptr;  // (Quit() again: none)
    }
    for(int i = 0; i < 4; i++)
      mem_free(snap_[i]), snap_[i] = nullptr;
#endif
    Z.Quit();
    ZM.Quit();
    unslot();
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
      slots(-1);  // (rows, until size_class())
      // (and their rows times nodes: bt and bg, below, are 32-bit products)
      tc_ifits("counter T", C::kT, MND);
      tc_ifits("counter G", C::kG, C::NG);
      tc_ifits("mixer", C::kM, (sz)ND * NIN);
      tc_ifits("mantissa mixer", C::kN, (sz)MND * 3);
      mx.init(b.W, b.WC);
      if(C::NMIX > 1) {
        tc_ifits("mixer 2", C::kW, (sz)ND * NIN);
        tc_ifits("mixer 3", C::kS, (sz)ND * NIN);
        mx2.init(b.W2, b.W2C);
        mx3.init(b.W3, b.W3C);
        mxf.init(b.WF, b.WFC);
      }
      if(C::NAPM) {
        tc_ifits("APM 1", C::kS, (sz)ND * C::qs);
        tc_ifits("APM 2", C::kF, (sz)ND * C::qf);
        ap.init(b.S, b.SC, C::qs);
        ap2.init(b.F, b.FC, C::qf);
      }
      mxm.init(b.WM, b.WMC);
    }
    //  (the inputs past the last are 0 for good)
    for(int i = 0; i < NIN; i++)
      mx.x[i] = 0;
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
  //  The mixers' rates: a primed start's (C::lrp, ...), or the plain one's
  //  (C::lr, ...: rise()'s aim)
  void rates(bool primed) {
    rlr[0] = primed ? C::lrp : C::lr, rlr[1] = primed ? C::lrnp : C::lrn;
    rlf[0] = primed ? C::lrfp : C::lrf, rlf[1] = primed ? C::lfnp : C::lfn;
    rpr = primed;
  }
  //  and a primed start's rising halfway to the plain one's, or all the way
  //  (tc_rise(); JModel, at each row of blocks, with the blocks coded so far
  //  and whether the part takes the one before as context)
  void rise(u64 blocks, bool full) {
    TC_DUMP(rec('L', (i64)blocks, (i64)full));
    if(!rpr || blocks <= TC_RISE0)
      return;
    rlr[0] = tc_rise(C::lrp, C::lr, blocks, full), rlr[1] = tc_rise(C::lrnp, C::lrn, blocks, full);
    rlf[0] = tc_rise(C::lrfp, C::lrf, blocks, full), rlf[1] = tc_rise(C::lfnp, C::lfn, blocks, full);
  }
  //  The trained start (archive version 29 on; prior.inc): every row of
  //  mixers 1-3 its own weights, the final mixer's rows (node and hs)
  //  theirs, and its rates. (A family without them: the rates.)
  void prime(decltype(nullptr)) {
    TC_DUMP(rec('P'));
    rates(true);
  }
  template <sz N> void prime(const i32 (&p)[N]) {
    static_assert(C::NMIX > 1, "prior.inc: start weights of a family of one mixer");
    const sz rows[3] = {C::kM * ND, C::kW * ND, C::kS * ND};
    if(N != (rows[0] + rows[1] + rows[2]) * NIN + (sz)ND * 5 * 4)
      err_raise("internal: %s's start weights in prior.inc are not its mixers'", C::name());
    TC_DUMP(rec('P'));
    i32 *const w[3] = {mx.w, mx2.w, mx3.w};
    const i32 *q = p;
    for(int i = 0; i < 3; i++)
      memcpy(w[i], q, sizeof(i32) * rows[i] * NIN), q += rows[i] * NIN;
    memcpy(mxf.w, q, sizeof(i32) * ND * 5 * 4);
    rates(true);
  }
#ifdef PJ_PRIOR_DUMP
  i32 *snap_[4];  // (the trainer's build) the mixers' start (prior_snap())
  void prior_snap() {
    if(C::NMIX < 2)
      return;
    const i32 *const w[4] = {mx.w, mx2.w, mx3.w, mxf.w};
    const sz n[4] = {C::kM * ND * NIN, C::kW * ND * NIN, C::kS * ND * NIN, (sz)ND * 5 * 4};
    for(int i = 0; i < 4; i++)
      snap_[i] = (i32 *)mem_alloc(sizeof(i32) * n[i]), memcpy(snap_[i], w[i], sizeof(i32) * n[i]);
  }
#endif
  //  The coding calls of the model: make() a value's indices from its
  //  variables (C::make; a dump records them), select() the rows they
  //  pick, then code it (code(), codes(), bit(), sign())
  INLINE void make(const typename C::V &D, tcx &X) {
    TC_DUMP(vars(reinterpret_cast<const int *>(&D), sizeof D / sizeof(int)));
    C::make(D, X);
  }
  //  The input's size class c (its size's bits): the slots (-1: rows)
  void size_class(int c, bool = false, int = 0) {
    TC_DUMP(rec('Z', c));
    slots(c);
  }
  //  (its slots are made as they are reached: nothing to reserve)
  void reserve(sz, bool) {}
  void slots(int c) {
    unslot();
    for(int k = 0; k < NC; k++) {
      int b = 0;
      if(NIB && c >= 0 && C::kc[k] >= 4096) {
        //  (at most as many as the table holds)
        int cap = 0;
        while(((sz)2 << cap) <= C::kc[k] * (ND / 16))
          cap++;
        b = c + kSlotX < cap ? c + kSlotX : cap;
      }
      sb[k] = b;
      cnx[k] = 0;
      if(b)
        cix[k] = (u32 *)tc_map(sizeof(u32) << b, "a counter's slots");
    }
    //  (17 runs of 15 rows a context in its 256: kS, kF 15 or more)
    snx = fnx = 0;
    if(NIB && c >= 0) {
      if((C::NMIX > 1 || C::NAPM) && C::kS >= 16)
        six = (u32 *)tc_map(sizeof(u32) * 17 * C::kS, "slots of mixer 3");
      if(C::NAPM && C::kF >= 16)
        fix = (u32 *)tc_map(sizeof(u32) * 17 * C::kF, "slots of APM 2");
    }
  }
  void unslot() {
    for(int k = 0; k < NC; k++)
      if(cix[k])
        tc_unmap(cix[k], sizeof(u32) << sb[k]), cix[k] = nullptr;
    if(six)
      tc_unmap(six, sizeof(u32) * 17 * C::kS), six = nullptr;
    if(fix)
      tc_unmap(fix, sizeof(u32) * 17 * C::kF), fix = nullptr;
  }
  //  counter k's slot of hash h, handed out if new (its place 0, which no
  //  node has, written: touch())
  INLINE sz cslot(int k, u32 h) {
    u32 &e = cix[k][h];
    if(!e)
      e = ++cnx[k], touch(cnt[k] + (sz)(e - 1) * 16);
    return (sz)(e - 1) * 16;
  }
  //  s's run r of its context (0 the first, 1 + j the subtree under node
  //  16 + j) as a base (its rows base + 1 to base + 15), handed out if new:
  //  its first row and its last written, so that its pages are made by a
  //  write (zeros, as they are)
  INLINE u32 sslot(u32 r) {
    u32 &e = six[sctx * 17 + r];
    if(!e) {
      e = ++snx;
      const u32 b = (e - 1) * 15;
      if(C::NMIX > 1)
        mx3.w[(sz)(b + 1) * NIN] = 0, mx3.w[(sz)(b + 16) * NIN - 1] = 0, mx3.c[b + 1] = 0;
      if(C::NAPM)
        ap.t[(sz)(b + 1) * (u32)ap.q] = 0, ap.t[(sz)(b + 16) * (u32)ap.q - 1] = 0, ap.c[(sz)(b + 1) * (u32)ap.q] = 0,
                                     ap.c[(sz)(b + 16) * (u32)ap.q - 1] = 0;
    }
    return (e - 1) * 15;
  }
  INLINE u32 fslot(u32 r) {
    u32 &e = fix[fctx * 17 + r];
    if(!e) {
      e = ++fnx;
      const u32 b = (e - 1) * 15;
      ap2.t[(sz)(b + 1) * (u32)ap2.q] = 0, ap2.t[(sz)(b + 16) * (u32)ap2.q - 1] = 0, ap2.c[(sz)(b + 1) * (u32)ap2.q] = 0,
                                     ap2.c[(sz)(b + 16) * (u32)ap2.q - 1] = 0;
    }
    return (e - 1) * 15;
  }
  //  A slot's node 0, which no decision reads, written: the slot's page,
  //  if new, is made by this store, not by a read first and a write after
  //  (two faults). (Its count, not its p: a store of the counter before
  //  rewrites that p as it read it, tc_upper.)
  static INLINE void touch(Cnt *c) {
    const u16 z = 0;
    memcpy((char *)c + 2, &z, 2);
  }
  //  A byte's node's place in its context's row of 256 (NIB): the 15
  //  nodes of the first four decisions first, then the 16 subtrees of the
  //  last four, 15 nodes each, the subtree of the first nibble's outcome
  //  in turn: a byte's eight places in two runs of 15, not across the row
  //  (fewer cache lines and pages; the same model). Place 0 is no node's.
  static INLINE u32 sidx(int node) {  // (16-255)
    const int d = node >= 128 ? 3 : node >= 64 ? 2 : node >= 32 ? 1 : 0;
    return (u32)((1 << d) | (node & ((1 << d) - 1)));
  }
  static INLINE u32 npos(int node) {
    if(!NIB || node < 16)
      return (u32)node;
    const int d = node >= 128 ? 3 : node >= 64 ? 2 : node >= 32 ? 1 : 0;
    return 15 * (u32)((node >> d) - 16) + 15 + sidx(node);
  }
  //  counter k's place of the node, and the rows of s and f
  INLINE sz cofs(int k, int node) const {
    return NIB && node >= 16 ? cb1[k] + (sz)sidx(node) : cb[k] + (sz)node;
  }
  INLINE u32 rs(int node) const { return NIB && node >= 16 ? s1 + sidx(node) : s0 + (u32)node; }
  INLINE u32 rf(int node) const { return NIB && node >= 16 ? f1 + sidx(node) : f0 + (u32)node; }
  //  (a subtree's first node, 16-31, before bit_x() is there: its places,
  //  where known; a slot not yet handed out has none)
  INLINE bool cpeek(int k, int c, sz &o) const {
    if(sb[k]) {
      const u32 e = cix[k][tc_hrow(hc1[k] * 0x2C1B3C6Du + (u32)c * 0x9E3779B9u, sb[k])];
      o = (sz)(e - 1) * 16 + 1;
      return e;
    }
    o = cb[k] + (sz)npos(c);
    return true;
  }
  INLINE bool speek(int c, u32 &o) const {
    if(six) {
      const u32 e = six[sctx * 17 + 1 + (u32)(c - 16)];
      o = (e - 1) * 15 + 1;
      return e;
    }
    o = s0 + npos(c);
    return true;
  }
  INLINE bool fpeek(int c, u32 &o) const {
    if(fix) {
      const u32 e = fix[fctx * 17 + 1 + (u32)(c - 16)];
      o = (e - 1) * 15 + 1;
      return e;
    }
    o = f0 + npos(c);
    return true;
  }
  INLINE void select(const tcx &x) {
    TC_DUMP(rec('S'));
    for(int k = 0; k < NC; k++)
      if(NIB && sb[k])
        hc1[k] = (u32)x.c[k], cb[k] = cslot(k, tc_hrow(hc1[k], sb[k]));
      else
        cb[k] = (sz)(C::hc[k] ? tc_hrow((u32)x.c[k], C::hc[k]) : (u32)x.c[k]) * ND;
    if(C::NMIX > 1 || C::NAPM) {
      sctx = C::hS ? tc_hrow((u32)x.s, C::hS) : (u32)x.s;
      bs = sctx * ND;
      s0 = NIB && six ? sslot(0) : bs;
    }
    if(C::NAPM) {
      fctx = C::hF ? tc_hrow((u32)x.f, C::hF) : (u32)x.f;
      bf = fctx * ND;
      f0 = NIB && fix ? fslot(0) : bf;
    }
    bm = (C::hM ? tc_hrow((u32)x.m, C::hM) : (u32)x.m) * ND;
    if(C::NMIX > 1)
      bw2 = (u32)x.w * ND;
    bz = C::hT ? tc_hrow((u32)x.t, C::hT) : (u32)x.t;
    bt = bz * MND;
    bn = (C::hN ? tc_hrow((u32)x.n, C::hN) : (u32)x.n) * MND;
    bg = (u32)x.g;
    lrc = rlr[x.r ? 1 : 0];
    lfc = rlf[x.r ? 1 : 0];
    if(NIB) {
      //  (likewise, in rows, node 0's row of mixer 3 and the APMs, which a
      //  byte's tree never reads: the page of a new context's first nodes)
      if(C::NMIX > 1 && !six)
        mx3.w[(sz)bs * NIN] = 0;
      if(C::NAPM) {
        if(!six)
          ap.t[(sz)bs * (u32)ap.q] = 0, ap.c[(sz)bs * (u32)ap.q] = 0;
        if(C::bw < 16 && !fix)
          ap2.t[(sz)bf * (u32)ap2.q] = 0, ap2.c[(sz)bf * (u32)ap2.q] = 0;
      }
    }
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
  //  A byte's: the rows of the node's two children (the next decision's),
  //  while the node is coded; for a slotted counter's new slot, either
  INLINE void fetch2(int node) {
    const int c0 = 2 * node, c1 = c0 + 1;
    //  (their places: next to each other, but for the subtrees' first
    //  nodes, 16-31: each in a run of its own, where known)
    if(NIB && c0 >= 16 && c0 < 32) {
      for(int k = 0; k < NC; k++) {
        sz o;
        if(cpeek(k, c0, o))
          CM_PREFETCH(cnt[k] + o);
        if(cpeek(k, c1, o))
          CM_PREFETCH(cnt[k] + o);
      }
      u32 r;
      for(int c = c0; c <= c1; c++) {
        if((C::NMIX > 1 || C::NAPM) && speek(c, r)) {
          if(C::NAPM) {
            CM_PREFETCH(ap.t + (sz)r * (u32)ap.q);
            CM_PREFETCH(ap.t + (sz)(r + 1) * (u32)ap.q - 1);
            CM_PREFETCH(ap.c + (sz)r * (u32)ap.q);
          }
          if(C::NMIX > 1) {
            CM_PREFETCH(mx3.w + (sz)r * NIN);
            CM_PREFETCH(mx3.w + (sz)(r + 1) * NIN - 1);
            CM_PREFETCH(mx3.c + r);
          }
        }
        if(C::NAPM && C::bw < 16 && fpeek(c, r)) {
          CM_PREFETCH(ap2.t + (sz)r * (u32)ap2.q);
          CM_PREFETCH(ap2.t + (sz)(r + 1) * (u32)ap2.q - 1);
          CM_PREFETCH(ap2.c + (sz)r * (u32)ap2.q);
        }
      }
    } else {
      for(int k = 0; k < NC; k++)
        CM_PREFETCH(cnt[k] + cofs(k, c0));
      if(C::NAPM) {
        const u32 r = rs(c0);
        CM_PREFETCH(ap.t + (sz)r * (u32)ap.q);
        CM_PREFETCH(ap.t + (sz)(r + 2) * (u32)ap.q - 1);
        CM_PREFETCH(ap.c + (sz)r * (u32)ap.q);
        if(C::bw < 16) {
          const u32 g = rf(c0);
          CM_PREFETCH(ap2.t + (sz)g * (u32)ap2.q);
          CM_PREFETCH(ap2.t + (sz)(g + 2) * (u32)ap2.q - 1);
          CM_PREFETCH(ap2.c + (sz)g * (u32)ap2.q);
        }
      }
      if(C::NMIX > 1) {
        const i32 *w3 = mx3.w + (sz)rs(c0) * NIN;
        CM_PREFETCH(w3);
        CM_PREFETCH(w3 + NIN);
        CM_PREFETCH(w3 + 2 * NIN - 1);
        CM_PREFETCH(mx3.c + rs(c0));
      }
    }
    //  (mixers 1 and 2: rows, few)
    const u32 p0 = npos(c0), p1 = npos(c1);
    auto rows2 = [&](const i32 *w, u32 b) {
      const i32 *a = w + (sz)(b + p0) * NIN, *e = w + (sz)(b + p1) * NIN;
      CM_PREFETCH(a);
      CM_PREFETCH(a + NIN - 1);
      CM_PREFETCH(e);
      CM_PREFETCH(e + NIN - 1);
    };
    rows2(mx.w, bm);
    CM_PREFETCH(mx.c + bm + p0);
    CM_PREFETCH(mx.c + bm + p1);
    if(C::NMIX > 1) {
      rows2(mx2.w, bw2);
      CM_PREFETCH(mx2.c + bw2 + p0);
      CM_PREFETCH(mx2.c + bw2 + p1);
      CM_PREFETCH(mxf.w + ((sz)c0 * 5 + (u32)hs) * 4);
    }
  }
  //  The rows a decision of the node reads, on their way into the cache
  //  (for the first node from select(), for the next while one is coded)
  INLINE void fetch(int node) {
    const u32 pn = npos(node);
    for(int k = 0; k < NC; k++)
      CM_PREFETCH(cnt[k] + cofs(k, node));
    if(C::NAPM) {
      CM_PREFETCH(ap.t + (sz)rs(node) * (u32)ap.q);
      CM_PREFETCH(ap.c + (sz)rs(node) * (u32)ap.q);
      if(C::bw < 16) {
        CM_PREFETCH(ap2.t + (sz)rf(node) * (u32)ap2.q);
        CM_PREFETCH(ap2.c + (sz)rf(node) * (u32)ap2.q);
      }
    }
    const i32 *w1 = mx.w + (sz)(bm + pn) * NIN;
    CM_PREFETCH(w1);
    CM_PREFETCH(w1 + NIN - 1);
    if(C::NMIX > 1) {
      const i32 *w2 = mx2.w + (sz)(bw2 + pn) * NIN, *w3 = mx3.w + (sz)rs(node) * NIN;
      CM_PREFETCH(w2);
      CM_PREFETCH(w2 + NIN - 1);
      CM_PREFETCH(w3);
      CM_PREFETCH(w3 + NIN - 1);
    }
    CM_PREFETCH(mx.c + bm + pn);
    if(C::NMIX > 1) {
      CM_PREFETCH(mx2.c + bw2 + pn);
      CM_PREFETCH(mx3.c + rs(node));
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
    if(NIB && (unsigned)(node - 16) < 16u) {  // the second runs, by the first nibble
      const u32 j = (u32)(node - 16);
      for(int k = 0; k < NC; k++)
        cb1[k] = sb[k] ? cslot(k, tc_hrow(hc1[k] * 0x2C1B3C6Du + (u32)node * 0x9E3779B9u, sb[k])) : cb[k] + 15 * j + 15;
      if(C::NMIX > 1 || C::NAPM)
        s1 = six ? sslot(1 + j) : s0 + 15 * j + 15;
      if(C::NAPM)
        f1 = fix ? fslot(1 + j) : f0 + 15 * j + 15;
    }
    if(NIB) {
      if(2 * node < ND)
        fetch2(node);
    } else if(node + 1 < ND)
      fetch(node + 1);
    CntRows r;
    for(int k = 0; k < NC; k++)
      r.cp[k] = cnt[k] + cofs(k, node);
    //  The mixers' inputs: the counters' two probabilities each (in the
    //  order of the arrays), the APM's refinement of A's (A's own without
    //  APMs), the outside prediction, the bias and the hint's counter
    //  (stretched), then zeros to a multiple of 8; the mixers' are the same,
    //  packed once
    int pa = cnt_inputs(r);
    int p1 = C::NAPM && !C::fa ? ap.pp(pa, rs(node)) : pa;
    if(p1 > CM_PONE - 1)
      p1 = CM_PONE - 1;
    int pp = prpa ? prpa[node] : prp;
    cm_cnt2 *zc = hs ? &Z[((sz)bz * ND + (u32)node) * 5 + (u32)hs] : nullptr;
    const int x20 = C::NAPM && !C::fa ? cm_stretch(p1) : tc_x20(r.cp[0], p1), x21 = pp >= 0 ? cm_stretch(pp) : pxl ? px_in(node) : 0,
              x23 = zc ? cm_stretch(zc->P()) : 0;
    cm_x16<NIN> xp;
    mix_inputs(r, x20, x21, x23, xp);
    b = mix_code(node, b, xp);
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
#ifdef PJPG_AVX2
    if(cn_v) {
      //  the 32-bit lanes in vectors of 8: the counters', then the four
      //  more (after the last two counters' where their count is not a
      //  multiple of 4), then zeros
      constexpr int NZ = NIN / 8;
      __m256i zz[NZ];
      const __m128i ex = _mm_setr_epi32(x20, x21, 256, x23);
      for(int j = 0; j < NC / 4; j++)
        zz[j] = r.st[j];
      if(NC % 4)
        zz[NC / 4] = _mm256_inserti128_si256(r.st[NC / 4], ex, 1);
      else
        zz[NC / 4] = _mm256_inserti128_si256(_mm256_setzero_si256(), ex, 0);
      for(int j = NC / 4 + 1; j < NZ; j++)
        zz[j] = _mm256_setzero_si256();
      for(int i = 0; i + 16 <= NIN; i += 16)
        xp.v[i / 16] = _mm256_packs_epi32(zz[i / 8], zz[i / 8 + 1]);
      if(NIN % 16)
        xp.t = _mm_packs_epi32(_mm256_castsi256_si128(zz[NZ - 1]), _mm256_extracti128_si256(zz[NZ - 1], 1));
    } else
#endif
    {
      mx.set(2 * NC, x20);
      mx.set(2 * NC + 1, x21);
      mx.set(2 * NC + 2, 256);
      mx.set(2 * NC + 3, x23);
      xp.pack(mx.x);
    }
  }
  //  the mixing, the bit coded with it, and the mixers and APMs trained
  INLINE int mix_code(int node, int b, const cm_x16<NIN> &xp) {
    (void)xp;
#ifdef PJPG_AVX2
    const cm_x16<NIN> *xq = &xp;
#else
    const cm_x16<NIN> *xq = nullptr;
#endif
    const u32 pn = npos(node);
    int pm;
    if(C::NMIX > 1) {
      const int f0 = cm_stretch(mx.mix(bm + pn, mx.x, xq)), f1 = cm_stretch(mx2.mix(bw2 + pn, mx.x, xq)),
                f2 = cm_stretch(mx3.mix(rs(node), mx.x, xq));
#ifdef PJPG_AVX2
      //  (the four by one store, which mxf's load of them reads)
      _mm_storeu_si128((__m128i *)mxf.x, _mm_setr_epi32(f0, f1, f2, 256));
#else
      mxf.set(0, f0);
      mxf.set(1, f1);
      mxf.set(2, f2);
      mxf.set(3, 256);
#endif
      pm = mxf.mix((u32)node * 5 + (u32)hs);  // by node and hint state
    } else {
      pm = mx.mix(bm + pn, mx.x, xq);
    }
    int pf;
    if(C::fa)  // (C::NAPM: famcfg.inc)
      pf = C::bw < 16 ? (C::bw * pm + (16 - C::bw) * ((ap.pp(pm, rs(node)) + ap2.pp(pm, rf(node)) + 1) >> 1) + 8) >> 4 : pm;
    else
      pf = C::NAPM && C::bw < 16 ? (C::bw * pm + (16 - C::bw) * ap2.pp(pm, rf(node)) + 8) >> 4 : pm;
    b = tc_bit(rc, pf < 1 ? 1 : pf > CM_PONE - 1 ? CM_PONE - 1 : pf, b);
    mx.upd(b, lrc, C::mb, mx.x, xq);
    if(C::NMIX > 1) {
      mx2.upd(b, lrc, C::mb, mx.x, xq);
      mx3.upd(b, lrc, C::mb, mx.x, xq);
      mxf.upd(b, lfc, C::mb);
    }
    //  (APM 2 with no share, bw 16, is neither read nor trained: what it
    //  would give goes nowhere)
    if(C::NAPM && (!C::fa || C::bw < 16)) {
      ap.upd(b, C::rS1);
      if(C::bw < 16)
        ap2.upd(b, C::rS2);
    }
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
      mxm.set(0, cm_stretch(t.P()));
      mxm.set(1, cm_stretch(z.P()));
      mxm.set(2, 256);
      int pm = mxm.mix(bn + (u32)node);
      b = tc_bit(rc, pm < 1 ? 1 : pm > CM_PONE - 1 ? CM_PONE - 1 : pm, b);
      mxm.upd(b, C::lrm, C::mbm);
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
