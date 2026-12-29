// The compressor's index: one walk over the input before any of it is coded
// (STREAMING.md, step S5), which keeps only places in it. A slab of kSlab
// bytes at a time, all of a slab's steps while it is in memory, so that an
// input larger than memory is read once for the index and once to be coded:
// - in threads, a part at a time: the CRC-32 (more than one slab; else the
//   frame that needs it takes it), the hashes of the windows the copies are
//   found by, the places "OggS" and SQLite's magic are at;
// - Ogg pages' headers to take out, or SQLite's chains to move (their pages
//   read where they are): what is left after them has an index of its own;
// - the copies (PjDupOf), and the input less them (rest);
// - of that, the walk from one image or text of one to the next (im), which
//   blocks look random (fl) and, with more than one slab, the images' PjRef.
// Then from these lists alone the segments' cuts (pj_cuts()) and the images
// of each (idx_refs(), which parses those not parsed yet).
// A copy may be found to start before the end of the slab before, in bytes
// taken as left already: rest and its lists are then cut back to there.

struct PjScan {  // the PjRef of im's images from i0 to i1, in order: n at r
  size_t i0, i1, n;
  PjRef* r;
};
struct PjIndex {
  Buf<PjOggRun> run;  // Ogg: the runs and their headers' places (pj_ogg_run())
  Buf<u64> hd;
  Buf<PjSqlDb> db;  // SQLite: the databases, their chains, the chains' pages (pj_sql_db())
  Buf<PjChain> ch;
  Buf<u32> pg;
  Buf<PjCopy> cp;  // the copies, in order
  PjSrc rest;      // the input less them (where there are any)
  // (none of these with -s) what is left's images and texts of one, each
  // from where the one before it ends (pj_starts_at(), pj_image_end(),
  // pj_text_end()); each 65536 bytes at a multiple of 65536: whether they
  // look random (pj_flat()) and none of im holds any of them; the PjRef of
  // the first nsc of im, and which of those may be others where a segment
  // ends soon after them (PjLate)
  Buf<PjIm> im;
  Buf<u8> fl;
  Buf<PjScan> sc;
  Buf<PjLate> late;
  size_t nsc;
  bool has_crc;
  u32 crc;  // (the input's)
  void Init() { memset((void*)this, 0, sizeof *this); }
  // (the lists the cuts and the segments' images are made from)
  void drop() {
    for (PjScan& s : sc) mem_free(s.r);
    im.Quit(), fl.Quit(), sc.Quit(), late.Quit(), nsc = 0;
  }
  void Quit() { run.Quit(), hd.Quit(), db.Quit(), ch.Quit(), pg.Quit(), cp.Quit(), rest.Quit(), drop(); }
};

// The copies of the input of n bytes, in order (version 104): runs of
// kDupMin bytes or more equal to bytes before them, at any distance, of any
// data, found where a window of kDupWin bytes equals one at a multiple of
// kDupWin before it (a rolling hash), then grown both ways; but cut so as
// to leave each image (of the walk from one to the next) whole or out: a
// part of a decodable image taken out would leave the rest of it as bytes
// (since version 109, but a JPEG image's scans whole with segments of its
// headers, those before or after them left as bytes: its metadata changed)
template <class P>
struct PjDupOf {
  static constexpr size_t W = kDupWin, kRuns = (size_t)1 << 12;
  static constexpr u64 K = 0x100000001B3ull, K2 = K * K, K3 = K2 * K, K4 = K2 * K2;
  P p, pa, pb;  // (p: for the threads, and what is compared; pa, pb: this one's cursors)
  size_t n, nb;  // (nb: the windows; 0: none looked for)
  // the windows' hashes (sum of p[k] K^(W-1-k)), and a table of the first of
  // each, by the hash (its high half and index)
  u64 *bh, *tab;
  size_t tm;
  int tb;
  // (and a filter of 8 bits a slot, by other bits of the hash, each window
  // three bits of one word: most windows looked for are in none, and the
  // test of a word is cheaper than the table's)
  u64* flt;
  int fw;
  u64 kw;  // (K^W)
  // the places where find() matches (from W on, a window's length or more
  // before the end), found in threads, a part of the input at a time (8 MB,
  // or a sixteenth of a shorter input, 64 KB at least: the same places
  // whatever the parts' length): each with the end of the bytes equal to
  // those before it there (the walk goes on from there, or from before,
  // where it cuts the copy: the places in between not looked at here, but
  // by the walk where it needs them); a part with more than kRuns of them
  // left to the walk, dense
  struct Part {
    Buf<u64> r;  // (pairs: a place where find() matches, the end of its bytes equal, or the part's end)
    bool dense;
  };
  Part* pt;
  size_t part, npart, npd;  // (npd: those done)
  bool any;                 // (a place in one of them)
  // the walk over them: from where on it looks for the next (i), where the
  // copies so far end (last), the first image that ends after that (ix);
  // and, with grow, the match it is at: from d bytes before, at a, so far to
  // e. The window hashed last
  size_t i, last, ix, a, e, d, hp;
  u64 hv;
  bool grow;

  void Init(P p0, size_t n0) {
    memset((void*)this, 0, sizeof *this);
    p = pa = pb = p0, n = n0, hp = SIZE_MAX, i = W;
    if (n < 2 * kDupMin || (u64)(n / W) >= 0xFFFFFFFFu) return;  // (the windows' numbers in the table's 32 bits)
    nb = n / W, tb = 1, kw = 1;
    for (size_t k = 0; k < W; k++) kw *= K;
    while (((size_t)1 << tb) < 2 * nb) tb++;
    tm = ((size_t)1 << tb) - 1, fw = Max(tb + 3 - 6, 0);
    bh = (u64*)mem_alloc(nb * sizeof(u64));
    tab = (u64*)mem_alloc((tm + 1) * sizeof(u64)), memset(tab, 0, (tm + 1) * sizeof(u64));
    flt = (u64*)mem_alloc(((size_t)1 << fw) * sizeof(u64)), memset(flt, 0, ((size_t)1 << fw) * sizeof(u64));
    part = Min((size_t)8 << 20, Max((size_t)1 << 16, n / 16));
    npart = n - W + 1 > W ? (n - W + 1 - W + part - 1) / part : 0;
    pt = (Part*)mem_alloc(Max(npart, (size_t)1) * sizeof(Part));
    for (size_t k = 0; k < npart; k++) pt[k].r.Init(), pt[k].dense = false;
  }
  void Quit() {
    for (size_t k = 0; k < npart; k++) pt[k].r.Quit();
    mem_free(pt), mem_free(bh), mem_free(tab), mem_free(flt);
    nb = npart = 0, pt = nullptr, bh = tab = flt = nullptr;
  }
  // the hash of the window at q (the sum in four parts, K^4 apart: four
  // chains of products, not one)
  static u64 hash(const u8* q) {
    u64 h0 = 0, h1 = 0, h2 = 0, h3 = 0;
    for (size_t k = 0; k < W; k += 4)
      h0 = h0 * K4 + q[k], h1 = h1 * K4 + q[k + 1], h2 = h2 * K4 + q[k + 2], h3 = h3 * K4 + q[k + 3];
    return h0 * K3 + h1 * K2 + h2 * K + h3;
  }
  u64 hash_of(size_t c) const {
    u8 t[W];
    return hash(pj_span(p, c, W, t));
  }
  size_t slot(u64 h) const { return (size_t)(((h ^ h >> 29) * 0x9E3779B97F4A7C15ull) >> (64 - tb)); }
  u64 fmask(u64 h, size_t& w) const {
    const u64 x = (h ^ h >> 31) * 0xC2B2AE3D27D4EB4Full;
    w = (size_t)(x >> (64 - fw)) & (((size_t)1 << fw) - 1);
    return (u64)1 << (x & 63) | (u64)1 << (x >> 6 & 63) | (u64)1 << (x >> 12 & 63);
  }
  // the windows from w0 to w1, hashed, put in the table in order: one that
  // equals one before it left out
  void insert(size_t w0, size_t w1) {
    for (size_t j = w0; j < w1; j++) {
      const u64 h = bh[j];
      size_t w;
      const u64 fm = fmask(h, w);
      flt[w] |= fm;
      for (size_t s = slot(h);; s = (s + 1) & tm) {
        const u64 t = tab[s];
        if (!t) {
          tab[s] = (h >> 32) << 32 | (u64)(j + 1);
          break;
        }
        const size_t q = (size_t)(t & 0xFFFFFFFFu) - 1;
        if (t >> 32 == h >> 32 && bh[q] == h && pj_same(p, q * W, j * W, W)) break;  // (the first kept)
      }
    }
  }
  // whether the window at c equals one in the table that ends at c or
  // before: the first such one's start (as the table held then those alone:
  // the windows put in it in order, the slots of those before the same)
  size_t find(size_t c, u64 h) const {
    size_t w;
    const u64 fm = fmask(h, w);
    if ((flt[w] & fm) != fm) return SIZE_MAX;
    for (size_t s = slot(h);; s = (s + 1) & tm) {
      const u64 t = tab[s];
      if (!t) return SIZE_MAX;
      const size_t q = (size_t)(t & 0xFFFFFFFFu) - 1;
      if (t >> 32 == h >> 32 && bh[q] == h && (q + 1) * W <= c && pj_same(p, q * W, c, W)) return q * W;
    }
  }
  static void hit(void* x, size_t k) {
    const PjDupOf& j = *(PjDupOf*)x;
    k += j.npd;
    Part& o = j.pt[k];
    const size_t c0 = W + k * j.part, c1 = Min(j.n - W + 1, c0 + j.part), n = j.n;
    const u64 kw = j.kw;
    P p = j.p, pb = j.p;
    u64 h = j.hash_of(c0);
    for (size_t c = c0; c < c1;) {
      const size_t q = j.find(c, h);
      if (q != SIZE_MAX) {
        if (o.r.size() / 2 >= kRuns) {
          o.dense = true, o.r.Quit();
          return;
        }
        const size_t to = c + W < c1 ? pj_same_to(p, c + W, c - q, c1) : c1;
        o.r.push_back(c), o.r.push_back(to);
        if ((c = to) < c1) h = j.hash_of(c);
        continue;
      }
      if (c + W < n) h = h * K - pb[c] * kw + p[c + W];
      c++;
    }
  }
  // the parts whose places are below lim + W (the windows below lim in the
  // table)
  void hits(size_t lim) {
    const size_t k = lim == n ? npart : Min(npart, lim / part);
    if (k <= npd) return;
    par_for(k - npd, hit, this);
    for (; npd < k; npd++) any |= pt[npd].dense || pt[npd].r.size();
  }
  // the window's hash at c (rolled on from the last one's, where that was
  // at c - 1)
  u64 hash_at(size_t c) {
    if (c != hp) hv = hp + 1 == c && hp + W < n ? hv * K - pb[hp] * kw + pa[hp + W] : hash_of(c), hp = c;
    return hv;
  }
  // the first place from c on where find() matches, in the parts done
  // (SIZE_MAX if none); there the window's hash, and as far as its bytes are
  // known to equal those before it
  size_t next_hit(size_t c, u64& h, size_t& to) {
    to = 0;
    for (size_t k = c < W ? 0 : (c - W) / part; k < npd; k++) {
      const size_t c0 = W + k * part, c1 = Min(n - W + 1, c0 + part);
      if (c < c0) c = c0;
      if (c >= c1) continue;
      if (pt[k].dense) {
        for (; c < c1; c++)
          if (find(c, h = hash_at(c)) != SIZE_MAX) return c;
        continue;
      }
      const Buf<u64>& r = pt[k].r;
      size_t lo = 0, hi = r.size() / 2;
      while (lo < hi) {
        const size_t m = (lo + hi) / 2;
        if (r[2 * m + 1] <= c) lo = m + 1;
        else hi = m;
      }
      for (; lo < r.size() / 2; lo++) {
        if (c <= r[2 * lo]) {
          h = hash_at(c = (size_t)r[2 * lo]), to = (size_t)r[2 * lo + 1];
          return c;
        }
        for (const size_t to1 = (size_t)r[2 * lo + 1]; c < to1; c++)  // (places not looked at)
          if (find(c, h = hash_at(c)) != SIZE_MAX) return c;
      }
    }
    return SIZE_MAX;
  }
  // the first image that ends after c (from the k-th on)
  static size_t after(const Buf<PjIm>& im, size_t k, size_t c) {
    size_t lo = k, hi = im.size();
    while (lo < hi) {
      const size_t m = (lo + hi) / 2;
      if (im[m].end <= c) lo = m + 1;
      else hi = m;
    }
    return lo;
  }
  // the copies as far as the bytes before lim say, into cp: from each place
  // where find() matches to the next (those between, it matches at none);
  // images() gives the images that start before lim
  template <class F>
  void step(size_t lim, F images, Buf<PjCopy>& cp) {
    for (;;) {
      if (!grow) {
        u64 h;
        size_t to;
        const size_t c = next_hit(i, h, to);
        if (c == SIZE_MAX) {
          i = Max(i, W + npd * part);
          return;
        }
        i = a = c, d = c - find(c, h), e = Max(c + W, to), grow = true;
        while (a > last && a > d && pa[a - 1] == pb[a - 1 - d]) a--;
      }
      if (e < lim) e = pj_same_to(p, e, d, lim);
      if (e >= lim && lim < n) return;  // (to go on in the next slab)
      grow = false, i = e;
      // (cut to the images: one that starts before it and ends inside, or
      // starts inside and ends after it, left out; but one whose scans it
      // covers taken, from a segment's start: its bytes before then, the
      // copy's headers that differ, a JPEG image's metadata changed, coded
      // as bytes, and the parse of them stops where they end. Not where its
      // copy is of the image just before it and the two are likely coded
      // in one segment: the image takes that one's coefficients there,
      // kCtlSame, its headers and nested images their contexts)
      const Buf<PjIm>& im = images();
      size_t x = after(im, ix, a), a2, cs, ce;
      auto kept = [&](size_t y, size_t src) {
        return y >= 1 && im[y - 1].at <= src && src < im[y - 1].end &&
               (n < 2 * kSegMin || (im[y - 1].end - im[y - 1].at) * 16 < pj_seg_len(n));
      };
      if (x < im.size() && im[x].at < a) {
        const size_t s = (size_t)im[x].at;
        if (pa[s] == 0xFF && pj_image_core(p, n, s, a, a2, cs, ce) && a <= cs && ce <= e && a2 < e && !kept(x, a2 - d))
          a = a2;
        else
          a = (size_t)Min<u64>(e, im[x].end);
        x++;
      }
      for (; x < im.size() && im[x].at < e; x++)
        if (im[x].end > e) {
          const size_t s = (size_t)im[x].at;
          if (pa[s] == 0xFF && pj_image_core(p, n, s, s, a2, cs, ce) && ce <= e && !kept(x, s - d)) break;
          const size_t l = pa[s] == 0xFF ? pj_lead(p, s) : 0;  // (version 114: its text's lead)
          e = s - (s - l > a ? l : 0);
          break;
        }
      if (e > a && e - a >= kDupMin) cp.push_back(PjCopy{a, e - a, a - d}), i = last = e, ix = after(im, ix, last);
    }
  }
};

// The walk (PjIndex): lv, what it looks for (0 all, 1 after Ogg's headers
// are taken out, 2 after SQLite's chains are moved too)
template <class P>
struct PjWalk {
  static constexpr size_t kSlab = (size_t)1 << 26;
  static constexpr size_t kRefAll = 60000;  // (the PjRef kept before the cuts are known, 68 MB)
  PjIndex* ix;
  const PjSrc* in;
  P p, pc;  // (pc: this thread's cursor)
  size_t n;
  int nthr;
  const char* fn;
  // (seg: rest's lists wanted; off: the input has headers to take out or
  // chains to move, and only they are looked for)
  bool seg, ogg, sql, off;
  // the slab [s0, s1), in parts of pl bytes: the places found in each
  size_t s0, s1, pl;
  static constexpr size_t kPart = (size_t)2 << 20;
  struct Look {
    Buf<u64> ogg, sql;
  } lk[kSlab / kPart];
  CrcJoin crc;
  PjOggCrc oc;
  size_t of, sf;  // (where the next Ogg run, the next database, may start)
  PjDupOf<P> dup;
  // the input's images and texts of one (as PjIndex::im), those that start
  // before iw
  PjStartsOf<P> st;
  Buf<PjIm> im;
  size_t iw;
  // rest: the input's bytes before fx less the copies nc of cp; its pieces,
  // each from the input's byte x on at rest's r on
  struct Gap {
    size_t x, r;
  };
  Buf<Gap> gap;
  size_t fx, nc;
  // rest's images: rn of them (im's first, where no copy is taken; else
  // PjIndex::im), the walk that finds them at rw, in the gap rg, waiting
  // for rest to be rl bytes long; fq: those before it have their blocks in
  // fl marked
  size_t rn, rw, rg, rl, fq, nref;
  bool full;  // (kRefAll reached)

  void Init(PjIndex* x, const PjSrc& s, P p0, int lv, bool whole, int nt, const char* name) {
    memset((void*)this, 0, sizeof *this);
    ix = x, in = &s, p = pc = p0, n = s.n, nthr = nt, fn = name;
    ogg = !lv && s.flat(), sql = lv < 2, seg = !whole && n >= 2 * kSegFine;
    ix->has_crc = n > kSlab;
    if (ix->has_crc) crc.Init();
    if (ogg) oc.Init();
    dup.Init(p, n), st.Init(p, n);
    gap.push_back(Gap{0, 0});
  }
  void Quit() {
    for (Look& l : lk) l.ogg.Quit(), l.sql.Quit();
    dup.Quit(), st.Quit(), im.Quit(), gap.Quit();
  }
  static void look(void* c, size_t i) {
    PjWalk& w = *(PjWalk*)c;
    const size_t a = w.s0 + i * w.pl, b = Min(w.s1, a + w.pl);
    if (w.ix->has_crc) {
      u32 v = ~(u32)0;
      w.in->each(a, b - a, [&](const u8* q, size_t k) { v = w.crc.c.upd(v, q, k); });
      __atomic_fetch_xor(&w.ix->crc, w.crc.shift(~v, w.n - b), __ATOMIC_RELAXED);
    }
    if (!w.off)
      for (size_t j = a / kDupWin; j < Min(b / kDupWin, w.dup.nb); j++) w.dup.bh[j] = w.dup.hash_of(j * kDupWin);
    P p = w.p;
    Look& l = w.lk[i];
    l.ogg.clear(), l.sql.clear();
    if (w.ogg)
      for (size_t x = a; (x = pj_next(p, x, b, 'O')) < b; x++)
        if (x + 27 <= w.n && pj_is(p, x, "OggS", 5)) l.ogg.push_back(x);
    if (w.sql)
      for (size_t x = a; (x = pj_next(p, x, b, 'S')) < b; x++)
        if (x + 100 <= w.n && pj_is(p, x, kSqlMagic, 16)) l.sql.push_back(x);
  }
  const Buf<PjIm>& images(size_t lim) {
    while (iw < lim) {
      const size_t c = st.next(iw, lim);
      if (c >= lim) {
        iw = lim;
        break;
      }
      const size_t e = pc[c] == 0xFF ? pj_image_end(p, n, c) : pj_text_end(p, n, c);
      im.push_back(PjIm{c, e}), iw = Max(e, c + 1);
    }
    return im;
  }
  const PjIm* rim() const { return nc ? ix->im.p : im.p; }

  // The first place of the bytes from lo to hi whose being a start
  // (pj_starts_at()) may depend on bytes from hi on: the last kTxRun bytes'
  // (base64's), and those of a C array's three bytes, whose separators may
  // hold any number of blanks but, with the three, 19 other bytes at most
  static size_t zone(PjAt& r, size_t lo, size_t hi) {
    size_t z = hi, k = 0;
    while (z > lo && k < 20) {
      const u8 b = r[--z];
      k += b != ' ' && b != '\t';
    }
    return hi - lo > kTxRun ? Min(z, hi - kTxRun) : lo;
  }
  // rest, the copies found taken out, up to the input's byte to
  void rest_to(size_t to) {
    PjSrc& r = ix->rest;
    for (; nc < ix->cp.size(); nc++) {
      const PjCopy& c = ix->cp[nc];
      if (!nc) ix->im.append(im.p, rn), rw = after_last();
      if (c.at < fx)
        back((size_t)c.at - gap.back().x + gap.back().r);
      else
        r.add(*in, fx, (size_t)c.at - fx);
      fx = (size_t)(c.at + c.len), gap.push_back(Gap{fx, r.n});
    }
    if (to > fx) r.add(*in, fx, to - fx), fx = to;
  }
  // where the walk goes on after the last of rest's images so far
  size_t after_last() const { return rn ? (size_t)Max(rim()[rn - 1].end, rim()[rn - 1].at + 1) : 0; }
  // rest cut back to its first k bytes, and its lists to what those say
  void back(size_t k) {
    PjSrc& r = ix->rest;
    r.cut(k);
    PjAt q;
    q.Init(r);
    const size_t z = zone(q, 0, k);
    Buf<PjIm>& m = ix->im;
    while (m.size() && (m.back().end + 3 > k || m.back().at >= z)) m.resize(m.size() - 1);
    rn = m.size(), rw = 0, rl = 0;
    if (rn) rw = (size_t)Max(m.back().end, m.back().at + 1);
    while (rg && gap[rg].r > rw) rg--;
    if (ix->fl.size() > k >> 16) ix->fl.resize(k >> 16);
    for (fq = Min(fq, rn); fq && m[fq - 1].end > (u64)ix->fl.size() << 16;) fq--;
    while (ix->nsc > rn) {
      PjScan& s = ix->sc.back();
      ix->nsc = s.i0, nref -= s.n, mem_free(s.r), ix->sc.resize(ix->sc.size() - 1);
    }
    while (ix->late.size() && ix->late.back().i >= ix->nsc) ix->late.resize(ix->late.size() - 1);
  }
  // rest's images and texts of one, as far as its bytes say (end: they are
  // all there): the input's (im), but near a copy's ends, where a start, or
  // where an image ends, may be another
  void chain(bool end) {
    const size_t F = ix->rest.n;
    if (!end && F < rl) return;
    PjAt r;
    r.Init(ix->rest);
    const size_t zf = end ? F : zone(r, 0, F);  // (the starts before it known)
    if (!nc) {
      while (rn < im.size() && im[rn].at < zf && (end || im[rn].end + 3 <= F)) rn++;
      return;
    }
    size_t g = SIZE_MAX, z = 0, j = 0;  // (the gap z is of; an image of the input's near)
    while (rw < zf) {
      while (rg + 1 < gap.size() && gap[rg + 1].r <= rw) rg++;
      const Gap& h = gap[rg];
      const bool open = rg + 1 == gap.size();
      const size_t re = open ? F : gap[rg + 1].r;
      if (g != rg) g = rg, z = open && end ? F : zone(r, h.r, re), j = PjDupOf<P>::after(im, 0, h.x + (rw - h.r));
      // (the first of the input's that ends after its byte that is rest's c)
      auto ends = [&](size_t c) {
        for (const size_t x = h.x + (c - h.r); j < im.size() && im[j].end <= x;) j++;
      };
      size_t c = rw;
      ends(c);
      if (c >= z || (c && c == h.r) || (j < im.size() && im[j].at < h.x + (c - h.r))) {
        // (near its end, at its first byte or in one of the input's, now cut:
        // each byte looked at)
        size_t to = c + 1;
        if (c >= z) to = re;
        else if (c != h.r || !c) to = (size_t)Min<u64>(im[j].end - h.x + h.r, z);
        to = Min(to, zf);
        while (c < to && !pj_starts_at(r, F, c)) c++;
        if (c >= to) {
          rw = to;
          continue;
        }
      } else {
        const u64 s = j < im.size() ? im[j].at - h.x + h.r : F;
        if (s >= Min(z, zf)) {
          rw = Min(z, zf);
          continue;
        }
        c = (size_t)s;
      }
      // it starts at c: it ends where the input's does, or a walk says
      ends(c);
      size_t e;
      const bool as = j < im.size() && im[j].at == h.x + (c - h.r) && (c < z || r[c] == 0xFF);
      if (as && ((open && end) || im[j].end + 3 <= h.x + (re - h.r))) {
        e = (size_t)im[j].end - h.x + h.r;
      } else {
        if (as && open) {
          rw = c;
          return;
        }
        e = r[c] == 0xFF ? pj_image_end(r, F, c) : pj_text_end(r, F, c);
        if (!end && e + 3 > F) {  // (looked at again once there are as many bytes more)
          rw = c, rl = F + (F - c);
          return;
        }
      }
      ix->im.push_back(PjIm{c, e}), rn++, rw = Max(e, c + 1);
    }
  }
  // fl, the blocks of rest's that are whole: those that none of its images
  // so far holds any of looked at, in threads (one that an image after them
  // holds is marked so then)
  struct Flat {
    PjWalk* w;
    Buf<u32> b;
    static void run(void* c, size_t i) {
      Flat& f = *(Flat*)c;
      u32 cn[256];
      u64 m[1024];
      u8 t[65536];
      for (size_t k = i * 32, e = Min(f.b.size(), k + 32); k < e; k++)
        f.w->ix->fl[f.b[k]] = pj_flat(f.w->ix->rest.view((size_t)f.b[k] << 16, 65536, t), cn, m);
    }
  };
  void flats() {
    Buf<u8>& fl = ix->fl;
    const size_t b0 = fl.size(), b1 = ix->rest.n >> 16;
    fl.resize(b1);
    if (b1 > b0) memset(fl.p + b0, 1, b1 - b0);
    const PjIm* const m = rim();
    for (; fq < rn; fq++) {
      const size_t k0 = (size_t)(m[fq].at >> 16);
      for (size_t k = k0; k < b1 && (k == k0 || (u64)k << 16 < m[fq].end); k++) fl[k] = 0;
      if (m[fq].end > (u64)b1 << 16) break;  // (it holds bytes of blocks to come)
    }
    Flat f;
    f.w = this, f.b.Init();
    for (size_t k = b0; k < b1; k++)
      if (fl[k]) f.b.push_back((u32)k);
    par_for((f.b.size() + 31) / 32, Flat::run, &f);
    f.b.Quit();
  }
  // the PjRef of rest's images not parsed yet, in threads, about 4 MB of
  // them at a time
  void scan() {
    const PjIm* const m = rim();
    Buf<size_t> to;  // (where each of the jobs' images end)
    to.Init();
    u64 b = 0;
    for (size_t k = ix->nsc; k < rn && !full; k++) {
      full = nref + (k - ix->nsc) >= kRefAll;
      if ((b += m[k].end - m[k].at) >= kPart * 2 || k + 1 == rn || full) to.push_back(k + 1), b = 0;
    }
    if (to.size()) {
      Job* const jb = (Job*)mem_alloc(to.size() * sizeof(Job));
      for (size_t j = 0; j < to.size(); j++) {
        const size_t i = j ? to[j - 1] : ix->nsc;
        job_init(jb[j], (size_t)m[i].at, ix->rest.n, 0, 1, fn), jb[j].im = m + i, jb[j].imn = to[j] - i;
      }
      Pool pl = {jb, to.size(), 0, false, false, false};
      pl.whole = &ix->rest, pl.scan = pl.apart = true;
      pool_run(pl, nthr);
      for (size_t j = 0; j < to.size(); j++) {
        const size_t i = ix->nsc;
        for (const PjLate& l : jb[j].late) ix->late.push_back(PjLate{i + l.i, l.to});
        jb[j].refs.fit();
        ix->sc.push_back(PjScan{i, to[j], jb[j].refs.size(), jb[j].refs.p});
        ix->nsc = to[j], nref += jb[j].refs.size(), jb[j].late.Quit(), jb[j].out.Quit(), jb[j].raw.Quit();
      }
      mem_free(jb);
    }
    to.Quit();
  }

  void go() {
    pl = Min(kPart, Max((size_t)1 << 16, (Min(n, kSlab) / 16 + 65535) & ~(size_t)65535));
    while (s1 < n) {
      s0 = s1, s1 = Min(n, s0 + kSlab);
      const size_t np = (s1 - s0 + pl - 1) / pl;
      const bool end = s1 == n;
      par_for(np, look, this);
      for (size_t i = 0; i < np; i++) {
        for (const u64 x : lk[i].ogg)
          if (x >= of) of = ogg_run(p, (size_t)x);
        if (ix->run.empty())
          for (const u64 x : lk[i].sql)
            if (x >= sf) sf = pj_sql_db(p, n, (size_t)x, ix->db, ix->ch, ix->pg);
      }
      if (ix->run.size() || ix->ch.size()) {
        if (!off) dup.Quit(), im.Quit(), off = true;
        continue;
      }
      if (dup.nb) {
        dup.insert(s0 / kDupWin, s1 / kDupWin), dup.hits(s1);
        if (dup.any) dup.step(s1, [&]() -> const Buf<PjIm>& { return images(s1); }, ix->cp);
      }
      rest_to(dup.grow ? Min(dup.a, s1) : s1);
      if (!seg) continue;
      images(s1), chain(end), flats();
      if (ix->has_crc) scan();
    }
    if (ix->has_crc) ix->crc = crc.whole(ix->crc, n);
    if (off) ix->cp.clear(), ix->drop();
    if (ix->cp.empty()) ix->rest.Quit(), ix->im.swap(im);
  }
  // (Ogg's pages are looked for in an input of one piece alone: ogg)
  size_t ogg_run(const u8* q, size_t x) { return pj_ogg_run(q, n, x, oc, ix->run, ix->hd); }
  size_t ogg_run(const PjAt&, size_t) { return n; }
};
static void index_of(PjIndex& ix, const PjSrc& in, int lv, bool whole, int nthr, const char* fn) {
  ix.Init();
  pj_on(in, [&](auto p, size_t) {
    PjWalk<decltype(p)>& w = *(PjWalk<decltype(p)>*)mem_alloc(sizeof(PjWalk<decltype(p)>));
    w.Init(&ix, in, p, lv, whole, nthr, fn), w.go(), w.Quit();
    mem_free(&w);
  });
}

// Where s, what the index's lists are of, is cut into segments (version
// 14), into cuts: none if it is shorter than 2 kSegMin; else segments of z
// bytes (pj_seg_len(); smin for kSegMin, where given: seg_fine()'s), each
// cut z or more after the one before, at the first image (or text of one)
// that starts within z after that (in the walk from the start, so that one
// inside another is passed over), else there unless an image holds it (then
// at its end); the last segment z / 2 or more; at an image, before the bytes
// of its text before it (pj_lead(), version 114). But a segment's z bytes
// are fewer where they take more work than zw, twice the input's work over
// kSegN (2 kSegMin if more), and the last segment's z / 2 or zw / 2: bytes
// counted by the work they take, each 65536 at a multiple of 65536 that look
// random and that no image or text of the walk holds any of (fl) as 1024,
// others as many as they are (so that no segment takes much more than an
// eighth of the work: its bytes that compress among many that do not; where
// none looks random, the cuts are those of bytes alone). (The cuts are the
// input's alone, whatever the threads that make the segments' archives.)
static void pj_cuts(const PjIndex& ix, const PjSrc& s, Buf<u64>& cuts, size_t smin = kSegMin) {
  cuts.clear();
  const size_t n = s.n;
  if (n < 2 * smin) return;
  const size_t nb = (n + 65535) >> 16;
  auto fl = [&](size_t k) { return k < ix.fl.size() && ix.fl[k]; };
  // the work of the bytes before x (each block's 65536, or 1024 where it
  // looks random: coded as they are, about 100 times as fast as text); the
  // first place whose bytes before take v or more, n if none
  u64* ws = (u64*)mem_alloc((nb + 1) * sizeof(u64));
  ws[0] = 0;
  for (size_t k = 0; k < nb; k++) ws[k + 1] = ws[k] + (fl(k) ? 1024 : Min((size_t)65536, n - (k << 16)));
  auto wk = [&](size_t x) -> u64 {
    const size_t k = x >> 16;
    return k >= nb ? ws[nb] : ws[k] + (fl(k) ? (u64)(x & 65535) >> 6 : (u64)(x & 65535));
  };
  auto at = [&](u64 v) -> size_t {
    if (v >= ws[nb]) return n;
    size_t lo = 0, hi = nb;
    while (hi - lo > 1) {
      const size_t m = (lo + hi) / 2;
      if (ws[m] <= v) lo = m;
      else hi = m;
    }
    const u64 r = v - ws[lo];
    return Min(n, (lo << 16) + (size_t)(fl(lo) ? r << 6 : r));
  };
  const size_t z = pj_seg_len(n, smin);
  const u64 wn = ws[nb], zw = 2 * Max((u64)smin, wn / kSegN);
  size_t last = 0, i = 0, is = 0, ie = 0;  // (i: the next image; [is, ie): the last one before t)
  PjAt p;
  p.Init(s);
  for (;;) {
    const size_t t = Min(last + z, at(wk(last) + zw)), lim = Min(Min(n, t + z), at(wk(t) + zw));
    size_t cut = 0;
    for (; i < ix.im.size() && ix.im[i].at < lim; i++) {
      const size_t c = (size_t)ix.im[i].at;
      if (c >= t) {
        cut = p[c] == 0xFF && c - pj_lead(p, c) > last ? c - pj_lead(p, c) : c;
        break;
      }
      is = c, ie = (size_t)ix.im[i].end;
    }
    if (!cut) cut = is < t && t < ie ? ie : t;
    if (cut + z / 2 > n && wk(cut) + zw / 2 > wn) break;
    cuts.push_back((u64)cut), last = cut;
  }
  mem_free(ws);
}

// The images of each of the nj jobs' bytes of in (PjCoro::ref_scan(), the
// latest kRefN of each) into Job::refs: those the walk parsed, and from the
// first one on that it did not, or that may be another where the job's bytes
// end, parsed now, in threads
static void idx_refs(const PjIndex& ix, const PjSrc& in, Job* jobs, size_t nj, int nthr, const char* fn) {
  constexpr size_t R = Compressor::kRefN;
  const Buf<PjIm>& im = ix.im;
  Job* const jb = (Job*)mem_alloc(nj * sizeof(Job));  // (nb of them, those whose images are to be parsed; whose: of)
  size_t* const of = (size_t*)mem_alloc(nj * sizeof(size_t));
  size_t nb = 0;
  size_t i0 = 0, i1 = 0, l = 0, s = 0;
  for (size_t j = 0; j < nj; j++) {
    const u64 a = jobs[j].base, b = a + jobs[j].n;
    for (i0 = i1; i0 < im.size() && im[i0].at < a;) i0++;
    for (i1 = i0; i1 < im.size() && im[i1].at < b;) i1++;
    size_t k = Min(i1, Max(i0, ix.nsc));  // (the first to be parsed now)
    while (l < ix.late.size() && ix.late[l].i < i0) l++;
    for (size_t q = l; q < ix.late.size() && ix.late[q].i < k; q++)
      if (ix.late[q].to > b) k = ix.late[q].i;
    if (k == i1 && k > i0 && im[k - 1].end > b) k--;  // (cut before the lead of the next)
    // (the latest R of those the walk parsed)
    const u64 to = k < i1 ? im[k].at : b;
    while (s < ix.sc.size() && ix.sc[s].i1 <= i0) s++;
    size_t m = 0;
    auto each = [&](auto f) {
      for (size_t q = s; q < ix.sc.size() && ix.sc[q].i0 < k; q++)
        for (size_t e = 0; e < ix.sc[q].n; e++) {
          const PjRef& r = ix.sc[q].r[e];
          if (r.at >= a && r.at < to) f(r);
        }
    };
    each([&](const PjRef&) { m++; });
    size_t skip = m > R ? m - R : 0;
    jobs[j].refs.clear();
    each([&](const PjRef& r) {
      if (skip) skip--;
      else jobs[j].refs.append(&r, 1);
    });
    if (k < i1) {
      job_init(jb[nb], (size_t)to, (size_t)b, j, nj, fn);
      jb[nb].im = im.p + k, jb[nb].imn = i1 - k, of[nb++] = j;
    }
  }
  if (nb) {
    Pool pl = {jb, nb, 0, false, false, false};
    pl.whole = &in, pl.scan = true;
    pool_run(pl, nthr);
  }
  for (size_t k = 0; k < nb; k++) {
    Buf<PjRef>& r = jobs[of[k]].refs;
    Buf<PjRef>& q = jb[k].refs;
    if (r.size() + q.size() > R) {
      const size_t d = Min(r.size(), r.size() + q.size() - R);
      memmove(r.data(), r.data() + d, (r.size() - d) * sizeof(PjRef)), r.resize(r.size() - d);
    }
    r.append(q.p, q.size());
    q.Quit(), jb[k].out.Quit(), jb[k].raw.Quit();
  }
  mem_free(jb), mem_free(of);
}
