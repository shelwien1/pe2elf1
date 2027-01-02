// pjpg p: the trained start (prior.inc) learnt from the images of a file, in
// rounds. Each image is a sample, compressed by itself (its archive
// dropped) by models that start from what the rounds before learnt (the
// first from prior.inc, or from the plain start); as each of them ends it
// tells what its mixers' and APMs' rows and its fits' weights have become,
// and the mean over the round's models is the next round's start, moved on
// by what the round before changed it by (ptab.inc).
// Images that one of them may take as its context (sizes of one photograph,
// a burst, a motion JPEG's frames) are then compressed together, from the
// first to the last of them, and only the rows of the planes that take one
// before (the mixers' halves by tm) learnt from it: every image counts once
// for the other rows, alone as most are. The tables do not depend on the
// threads (sums over the samples), but where memory runs short.
// The counters' start (cstart.inc) is learnt first, from what the counters of
// each image coded alone see in the pass before the rounds, so that the
// mixers learn what such counters are worth.
struct Trainer {
  const char* fn;  // (in messages)
  int nthr;
  bool quiet;
  const PjSrc* in;
  PriorTrain T;
  bool fits;             // prior.inc's tables are of this model's shape
  bool plain;            // the first round starts from the plain start
  bool whole;            // no image found by the index's walk: the input is the sample
  Buf<PjIm> one, grp;    // the samples: each image, each run of related ones
  u64 nb;                // their bytes
  char what[40];         // (the progress line's)
  const Job* jobs;       // (its counters: a pass's, and the bytes of those before and of all)
  u64 before, total;
  Stats st;

  // the start of table t: r (prior.inc's), n values the model's, within lo and
  // hi; plain: none
  template <class R>
  void table(PriorTab& t, const char* name, int kind, i32 lo, i32 hi, R r, sz n, bool plain) {
    t.Init(name, kind, lo, hi), t.from(r), t.fix = !t.on;
    const bool ok = t.fix || t.cur.size() == n;
    fits = fits && ok;
    if (!ok && !plain) say("pjpg: prior.inc's %s is not of this model's contexts: learnt from the plain start\n", name);
    if (!t.fix && (plain || !ok)) t.on = false, t.cur.clear();
  }
  // the counters' start c: r (prior.inc's), of n rows the model's
  template <class R>
  void counters(PriorCnt& c, const char* name, R r, sz n) {
    c.Init(name), c.from(r);
    const bool ok = c.fix || cs_each(r, n, [](sz, const auto*) {});
    fits = fits && ok;
    if (!ok && !plain) say("pjpg: prior.inc's %s is not of this model's contexts: learnt from the plain start\n", name);
    if (plain || !ok) c.on = false, c.cur.clear();
  }
  void Init(const char* name, const PjSrc* s, int nt, bool q, bool pl) {
    memset((void*)this, 0, sizeof *this);
    fn = name, in = s, nthr = nt, quiet = q, fits = true, plain = pl;
    T.g.open();
#define H_TAB(F) table(T.jp[Compressor::kFam_##F], "jp_" #F, 0, -(1 << 28), 1 << 28, prior_ref(jp_##F), decltype(Compressor::f_##F)::prior_n(), plain);
#define H_VTAB(F)                                                                                                         \
  table(T.jp[Compressor::kFam_##F], "jp_" #F, 0, -JV_WMAX, JV_WMAX, prior_ref(jp_##F), decltype(Compressor::v_##F)::prior_n(), plain); \
  table(T.ja[Compressor::kFam_##F], "ja_" #F, 1, 0, 65535, prior_ref(ja_##F), decltype(Compressor::v_##F)::prior_an(), plain);
#define H_CTAB(F) counters(T.jc[Compressor::kFam_##F], "jc_" #F, prior_ref(jc_##F), decltype(Compressor::f_##F)::cs_rows_n());
#define H_VCTAB(F) counters(T.jc[Compressor::kFam_##F], "jc_" #F, prior_ref(jc_##F), decltype(Compressor::v_##F)::cs_rows_n());
    PJ_FAMS(H_TAB)
    PJ_VFAMS(H_VTAB)
    PJ_FAMS(H_CTAB)
    PJ_VFAMS(H_VCTAB)
#undef H_TAB
#undef H_VTAB
#undef H_CTAB
#undef H_VCTAB
    const PriorRef<i32> f = prior_ref(jp_fits);
    table(T.fits, "jp_fits", 2, -JOLS_WMAX, JOLS_WMAX, f, f.n, plain);
  }
  void Quit() {
    for (PriorTab& t : T.jp) t.Quit();
    for (PriorTab& t : T.ja) t.Quit();
    for (PriorCnt& t : T.jc) t.Quit();
    T.fits.Quit(), one.Quit(), grp.Quit(), T.g.close();
  }

  // the samples, from the index of in: each image from its text's lead on;
  // where the walk found none, all of it
  void samples(const PjIndex& ix) {
    PjAt p;
    p.Init(*in);
    u64 last = 0;
    for (const PjIm& m : ix.im) {
      const u64 l = p[m.at] == 0xFF ? pj_lead(p, m.at) : 0, a = m.at - l >= last ? m.at - l : m.at, e = Min(m.end, in->n);
      if (e > a) one.push_back(PjIm{a, e}), last = e;
    }
    whole = one.empty();
    if (whole && in->n) one.push_back(PjIm{0, in->n});
    const size_t np = one.size();
    if (np > 1) {
      Job* const jb = (Job*)mem_alloc(np * sizeof(Job));
      for (size_t i = 0; i < np; i++) job_init(jb[i], one[i].at, one[i].end, i, np, fn);
      idx_refs(ix, *in, jb, np, nthr, fn);
      size_t* const g = (size_t*)mem_alloc((np + 1) * sizeof(size_t));
      g[0] = 0;
      for (size_t c = 0; c < np; c++) g[c + 1] = g[c] + jb[c].refs.size();
      i32* const si = (i32*)mem_alloc((g[np] + 2) * sizeof(i32));
      memset(si, 0, (g[np] + 2) * sizeof(i32));
      seg_spans(jb, np, nullptr, g, si);
      // (run: how many spans hold the cut before image k of all)
      // (at most kRunMax images: a long run would be one sample, and one
      // thread's for the whole round)
      constexpr size_t kRunMax = 8;
      i64 run = 0;
      size_t k = 0, s = 0;
      for (size_t c = 1; c <= np; c++) {
        for (; k <= g[c] && k < g[np]; k++) run += si[k];
        if (c < np && g[c] < g[np] && run > 0 && c - s < kRunMax) continue;
        if (c - s > 1) grp.push_back(PjIm{one[s].at, one[c - 1].end});
        s = c;
      }
      mem_free(si), mem_free(g);
      for (size_t i = 0; i < np; i++) job_quit(jb[i]);
      mem_free(jb);
    }
    for (const PjIm& m : one) nb += m.end - m.at;
    for (const PjIm& m : grp) nb += m.end - m.at;
  }

  static u64 done(const void* ctx, size_t i) {
    const Trainer& t = *(const Trainer*)ctx;
    return t.jobs[i].pg.done() + (i ? 0 : t.before);
  }
  // the samples s compressed: the bytes of their archives
  u64 pass(const Buf<PjIm>& s) {
    const size_t nj = s.size();
    if (!nj) return 0;
    Job* const jb = (Job*)mem_alloc(nj * sizeof(Job));
    Pool& pl = *(Pool*)mem_alloc(sizeof(Pool));
    memset((void*)&pl, 0, sizeof pl);
    static OutArc oa;
    oa.Init(nullptr, nullptr, nullptr);
    pl.jobs = jb, pl.njobs = nj, pl.whole = in, pl.oa = &oa, pl.fg.open();
    for (size_t i = 0; i < nj; i++) {
      Job& j = jb[i];
      job_init(j, s[i].at, s[i].end, i, nj, fn);
      snprintf(j.name, sizeof j.name, "%.50s (at byte %" PRIu64 ")", fn, s[i].at);
      const size_t m = (size_t)Min<u64>(j.n + j.n / 32 + ((u64)1 << 16), kPiece);
      j.pl = &pl, j.sp.Init(&oa.h, m, Pool::turn, &j), j.rsp.Init(&oa.h, m, Pool::turn, &j);
    }
    jobs = jb;
    show_runs(done, this, &jb[0].pg, nj, sizeof(Job), total);
    pool_run(pl, nthr);
    show_none();
    u64 a = 0;
    for (size_t i = 0; i < nj; i++) a += jb[i].an, before += jb[i].n, st.add(jb[i].st), job_quit(jb[i]);
    pl.fg.close(), oa.h.Quit();
    mem_free(&pl), mem_free(jb);
    return a;
  }
  // all samples, from prior.inc's start (null) or T's; count: the counters'
  // start learnt from the images alone
  u64 both(PriorTrain* t, bool learn, bool count = false) {
    prior_train = t, T.learn = learn, T.kept = false, T.count = count, st.Init();
    u64 a = pass(one);
    T.kept = learn, T.count = false;
    a += pass(grp);
    prior_train = nullptr;
    return a;
  }
  void next() {
    for (PriorTab& t : T.jp) t.next();
    for (PriorTab& t : T.ja) t.next();
    T.fits.next();
  }

  static void put(Buf<u8>& b, const char* s) { b.append((const u8*)s, strlen(s)); }
  static void text(Buf<u8>& b, const PriorTab& t) { text(b, t.name, t.u ? "u16" : "i32", t.on, t.cur); }
  static void text(Buf<u8>& b, const PriorCnt& t) { text(b, t.name, "u8", t.on, t.cur); }
  template <class V>
  static void text(Buf<u8>& b, const char* name, const char* type, bool on, const Buf<V>& cur) {
    char s[128];
    if (!on) {
      snprintf(s, sizeof s, "constexpr decltype(nullptr) %s = nullptr;\n", name), put(b, s);
      return;
    }
    snprintf(s, sizeof s, "alignas(32) constexpr %s %s[%zu] = {\n", type, name, cur.size()), put(b, s);
    int w = 0;
    for (const V v : cur) {
      const int n = snprintf(s, sizeof s, " %d,", (int)v);
      if (!w) put(b, " "), w = 1;
      if (w + n > 118) put(b, "\n "), w = 1;
      put(b, s), w += n;
    }
    put(b, "\n};\n");
  }
  // prior.inc, after r rounds: its length
  u64 write(OutFile& of, int r) {
    Buf<u8> b;
    b.Init();
    put(b, "// pjpg's trained start (Model::start(); PLAN.md section 16), written by\n");
    char s[128];
    snprintf(s, sizeof s, "// pjpg p: %d round%s over %zu image%s.", r, r == 1 ? "" : "s", one.size(), one.size() == 1 ? "" : "s"), put(b, s);
    put(b,
        " Not to be edited: the archives depend on it.\n"
        "//   jp_FAM, a count family's: mixers 1-3, every row of 24 weights (a\n"
        "//     context's ND rows, by context), then the final mixer's rows (node * 5\n"
        "//     + hs) of 4 (tc_fam::prime())\n"
        "//   jp_FAM, a value family's: mixers 1-4, every row of 16 weights (ls's\n"
        "//     24; a context's 16 rows, by context), then the final mixer's rows of 8\n"
        "//     (jv_fam::prime()); ac's, ed's and dc's rows of tm 1, a plane that takes\n"
        "//     a kept part's blocks, from the planes that do\n"
        "//   ja_FAM, its three APMs, every row of 33 points (a0's and a1's contexts'\n"
        "//     16 rows, the third's 32 x 16, by context; jv_fam::prime_apm())\n"
        "//   jc_FAM, the counters that do not start plain (cstart.inc)\n"
        "//   jp_fits: each fit (ls, els, dls in order) as its inputs n and n weights,\n"
        "//     Q16 (JModel::fits_prime())\n"
        "// A family without them: nullptr.\n");
#define H_TXT(F) text(b, T.jp[Compressor::kFam_##F]);
#define H_ATXT(F) text(b, T.ja[Compressor::kFam_##F]);
#define H_CTXT(F) text(b, T.jc[Compressor::kFam_##F]);
    PJ_FAMS(H_TXT)
    PJ_VFAMS(H_TXT)
    PJ_VFAMS(H_ATXT)
    PJ_FAMS(H_CTXT)
    PJ_VFAMS(H_CTXT)
#undef H_TXT
#undef H_ATXT
#undef H_CTXT
    text(b, T.fits);
    const u64 n = b.size();
    of.put(0, b.p, b.size());
    b.Quit();
    return n;
  }

  // the rounds, each one's tables to the file out (of: made) as it ends,
  // before and after them the samples' archives with prior.inc's start and
  // the last's; 0, or the exit code
  int go(int rounds, OutFile& of, const char* out) {
    PjIndex ix;
    show_what("reading");
    index_of(ix, *in, 3, false, nthr, fn);
    if (ix.cp.size()) in = &ix.rest;  // (what repeats counts once)
    samples(ix), ix.drop();
    if (!quiet && whole)
      say("%s: no image found at once, taken whole: %" PRIu64 " bytes a round\n", fn, nb);
    else if (!quiet)
      say("%s: %zu image%s, %zu run%s of related ones: %" PRIu64 " bytes a round\n", fn, one.size(), one.size() == 1 ? "" : "s", grp.size(),
          grp.size() == 1 ? "" : "s", nb);
    // (prior.inc's start is measured by the pass that the counters learn
    // from, where that starts from it)
    const bool own = fits && !plain;
    total = nb * (rounds ? (u64)rounds + 2 + (fits && plain) : 0), before = 0;
    const u64 t0 = now_ms();
    u64 was = 0;
    int rc = 0;
    if (rounds) {
      if (fits && plain) show_what("prior.inc's start"), was = both(nullptr, false);
      show_what("the counters' start");
      const u64 a = both(&T, false, true);
      if (own) was = a;
      for (PriorCnt& t : T.jc) t.learnt();
    }
    for (int r = rounds ? 1 : 0; r <= rounds && !rc; r++) {
      const u64 t1 = now_ms();
      u64 now = 0;
      if (r) {
        snprintf(what, sizeof what, "round %d of %d", r, rounds), show_what(what);
        now = both(&T, true);
        if (!st.jpeg) {
          say("pjpg: %s: no image to learn from\n", fn);
          rc = 1;
          break;
        }
        next();
      }
      const u64 n = write(of, r);
      if (!of.finish(n) || (r < rounds && !of.make(out))) {
        say("pjpg: cannot write %s\n", out);
        rc = 2;
        break;
      }
      const u64 t2 = now_ms(), e = t2 - t1;
      char a[24];
      show_time(a, sizeof a, e * (u64)(rounds - r + 1));  // (the last pass too)
      if (r && !quiet) say("round %d of %d: %" PRIu64 " bytes, %" PRIu64 " ms, %s left\n", r, rounds, now, e, a);
    }
    if (rounds && !rc) {
      show_what("the start learnt");
      const u64 now = both(&T, false);
      char d[32] = "";
      if (was) {
        // (in thousandths of a percent)
        const u64 x = now < was ? was - now : now - was, q = (x * 100000 + was / 2) / was;
        snprintf(d, sizeof d, " (%s%u.%03u %%)", now < was ? "-" : "+", (unsigned)(q / 1000), (unsigned)(q % 1000));
      }
      if (was) say("%s: %" PRIu64 " bytes with prior.inc's start, %" PRIu64 " with %s's%s, %" PRIu64 " ms\n", fn, was, now, out, d, now_ms() - t0);
      else say("%s: %" PRIu64 " bytes with %s's start, %" PRIu64 " ms\n", fn, now, out, now_ms() - t0);
    }
    ix.Quit();
    return rc;
  }
};
