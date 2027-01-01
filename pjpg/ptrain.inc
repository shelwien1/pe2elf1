// pjpg p: the trained start (prior.inc) learnt from the images of a file, in
// rounds. Each image is a sample, compressed by itself (its archive
// dropped) by models that start from what the rounds before learnt (the
// first from prior.inc, or from the plain start); as each of them ends it
// tells what its mixers' and SSEs' rows and its fits' weights have become,
// and the mean over the round's models is the next round's start (ptab.inc).
// Images that one of them may take as its context (sizes of one photograph,
// a burst, a motion JPEG's frames) are then compressed together, from the
// first to the last of them, and only the rows of the planes that take one
// before (the mixers' halves by tm) learnt from it: every image counts once
// for the other rows, alone as most are. The tables do not depend on the
// threads (sums over the samples), but where memory runs short.
struct Trainer {
  const char* fn;  // (in messages)
  int nthr;
  bool quiet;
  const PjSrc* in;
  PriorTrain T;
  bool fits;             // prior.inc's tables are of this model's shape
  bool whole;            // no image found by the index's walk: the input is the sample
  Buf<PjIm> one, grp;    // the samples: each image, each run of related ones
  u64 nb, n1;            // their bytes; the images' alone (what the counters' pass compresses)
  char what[40];         // (the progress line's)
  const Job* jobs;       // (its counters: a pass's, and the bytes of those before and of all)
  u64 before, total;
  Stats st;

  // the start of table t: r (prior.inc's), n values the model's; plain: none
  template <class R>
  void table(PriorTab& t, const char* name, bool u, int bits, u32 keep, R r, sz n, bool plain) {
    t.Init(name, u, bits, keep), t.from(r), t.fix = !t.on;
    const bool ok = t.fix || t.cur.size() == n;
    fits = fits && ok;
    if (!ok && !plain) say("pjpg: prior.inc's %s is not of this model's contexts: learnt from the plain start\n", name);
    if (!t.fix && (plain || !ok)) t.on = false, t.cur.clear();
  }
  // and of the counters' start t, of n counters
  template <class R>
  void cells(PriorCells& t, const char* name, R r, sz n, bool plain) {
    const bool ok = t.Init(name, r, n, plain);
    fits = fits && ok;
    if (!ok && !plain) say("pjpg: prior.inc's %s is not of this model's tables: none until it is learnt\n", name);
  }
  void Init(const char* name, const PjSrc* s, int nt, bool q, bool plain) {
    memset((void*)this, 0, sizeof *this);
    fn = name, in = s, nthr = nt, quiet = q, fits = true;
    T.g.open();
#define H_TAB2(F, f)                                                                                                       \
  table(T.jp[Compressor::kFam_##F], "jp_" #F, false, 8, 0, prior_ref(jp_##F), decltype(Compressor::f)::prior_n(), plain); \
  table(T.jc[Compressor::kFam_##F], "jc_" #F, false, 6, 0, prior_ref(jc_##F), decltype(Compressor::f)::prior_cn(), plain); \
  cells(T.jk[Compressor::kFam_##F], "jk_" #F, prior_ref(jk_##F), prior_ref(jp_##F).p ? decltype(Compressor::f)::cells_n() : 0, plain);
#define H_TAB(F) H_TAB2(F, f_##F)
#define H_VTAB(F)     \
  H_TAB2(F, v_##F)    \
  table(T.ja[Compressor::kFam_##F], "ja_" #F, true, 8, 307, prior_ref(ja_##F), decltype(Compressor::v_##F)::prior_an(), plain);
    PJ_FAMS(H_TAB)
    PJ_VFAMS(H_VTAB)
#undef H_TAB2
#undef H_TAB
#undef H_VTAB
    const PriorRef<i32> f = prior_ref(jp_fits);
    table(T.fits, "jp_fits", false, 0, 0, f, f.n, plain);
  }
  void Quit() {
    for (PriorTab& t : T.jp) t.Quit();
    for (PriorTab& t : T.jc) t.Quit();
    for (PriorTab& t : T.ja) t.Quit();
    for (PriorCells& t : T.jk) t.Quit();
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
      i64 run = 0;
      size_t k = 0, s = 0;
      for (size_t c = 1; c <= np; c++) {
        for (; k <= g[c] && k < g[np]; k++) run += si[k];
        if (c < np && g[c] < g[np] && run > 0) continue;
        if (c - s > 1) grp.push_back(PjIm{one[s].at, one[c - 1].end});
        s = c;
      }
      mem_free(si), mem_free(g);
      for (size_t i = 0; i < np; i++) job_quit(jb[i]);
      mem_free(jb);
    }
    for (const PjIm& m : one) n1 += m.end - m.at;
    nb = n1;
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
  // all samples, from prior.inc's start (null) or T's
  u64 both(PriorTrain* t, bool learn) {
    prior_train = t, T.learn = learn, T.kept = false, st.Init();
    u64 a = pass(one);
    if (T.cells) return prior_train = nullptr, a;
    T.kept = learn;
    a += pass(grp);
    prior_train = nullptr;
    return a;
  }
  void next() {
    if (T.cells) {
      for (PriorCells& t : T.jk) t.next();
      return;
    }
    for (PriorTab& t : T.jp) t.next();
    for (PriorTab& t : T.jc) t.next(true);
    for (PriorTab& t : T.ja) t.next();
    T.fits.next();
  }

  static void put(Buf<u8>& b, const char* s) { b.append((const u8*)s, strlen(s)); }
  // a sparse table (the points', the counters')
  static void stream(Buf<u8>& b, const char* name, const Buf<u16>& o) {
    char s[128];
    snprintf(s, sizeof s, "alignas(32) constexpr u16 %s[%zu] = {\n", name, o.size()), put(b, s);
    int w = 0;
    for (u16 v : o) {
      const int n = snprintf(s, sizeof s, "%u,", v);
      if (w + n > 119) put(b, "\n"), w = 0;
      put(b, s), w += n;
    }
    put(b, "\n};\n");
  }
  static void text(Buf<u8>& b, const PriorTab& t) {
    char s[128];
    if (!t.on) {
      snprintf(s, sizeof s, "constexpr decltype(nullptr) %s = nullptr;\n", t.name), put(b, s);
      return;
    }
    if (t.u) {
      Buf<u16> o;
      o.Init(), points_put(o, t.cur.p, t.cur.size() / 2), stream(b, t.name, o), o.Quit();
      return;
    }
    snprintf(s, sizeof s, "alignas(32) constexpr i32 %s[%zu] = {\n", t.name, t.cur.size()), put(b, s);
    int w = 0;
    for (i32 v : t.cur) {
      const int n = snprintf(s, sizeof s, " %d,", (int)v);
      if (!w) put(b, " "), w = 1;
      if (w + n > 118) put(b, "\n "), w = 1;
      put(b, s), w += n;
    }
    put(b, "\n};\n");
  }
  static void text(Buf<u8>& b, const PriorCells& t) {
    char s[128];
    if (!t.on) {
      snprintf(s, sizeof s, "constexpr decltype(nullptr) %s = nullptr;\n", t.name), put(b, s);
      return;
    }
    stream(b, t.name, t.cur);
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
        "//     + hs) of 8, Q16 (tc_fam::prime())\n"
        "//   jp_FAM, a value family's: mixers 1-4, every row of 24 weights (a\n"
        "//     context's 16 rows, by context), then the final mixer's rows of 8,\n"
        "//     then mixers 1-4's weights of the histogram's input, a row each\n"
        "//     (jv_fam::prime()); ac's, ed's and dc's rows of tm 1, a plane that takes\n"
        "//     a kept part's blocks, from the planes that do\n"
        "//   jc_FAM: the covariance that a row of the first mixers starts with, by\n"
        "//     the node or slot, its lower half by rows, 300 values, Q20; then the\n"
        "//     final mixer's, 36 (kalman.inc)\n"
        "//   ja_FAM, its three SSEs' points that an image moved, of rows of 17, two\n"
        "//     values each, a stretch (Q12 + 32768) and its variance (Q20) (a0's and\n"
        "//     a1's contexts' 16 rows, the third's 32 x 16; ptab.inc: points_each());\n"
        "//     ah, eh and dh take ac's, ed's and dc's\n"
        "//   jp_fits: each fit (ls, els, dls in order) as its inputs n and n weights,\n"
        "//     Q16 (JModel::fits_prime())\n"
        "//   jk_FAM: the counters of its tables that a start is known of (ptab.inc:\n"
        "//     cells_each())\n"
        "// A family without them: nullptr.\n");
#define H_TXT(F) text(b, T.jp[Compressor::kFam_##F]), text(b, T.jc[Compressor::kFam_##F]);
#define H_ATXT(F) text(b, T.ja[Compressor::kFam_##F]);
#define H_KTXT(F) text(b, T.jk[Compressor::kFam_##F]);
    PJ_FAMS(H_TXT)
    PJ_VFAMS(H_TXT)
    PJ_VFAMS(H_ATXT)
    PJ_FAMS(H_KTXT)
    PJ_VFAMS(H_KTXT)
#undef H_KTXT
#undef H_TXT
#undef H_ATXT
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
    total = rounds ? nb * ((u64)rounds + 1 + fits) + n1 : 0, before = 0;
    const u64 t0 = now_ms();
    u64 was = 0;
    int rc = 0;
    if (rounds && fits) show_what("prior.inc's start"), was = both(nullptr, false);
    // (the counters' start first, of models whose counters start plain: what
    // the mixers and SSEs then learn with)
    if (rounds) show_what("the counters' start"), T.cells = true, both(&T, true), next(), T.cells = false;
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
