// exjpeg - choice of the decoder model: the detectors only propose candidates, the size of the result decides

static Analyzer g_an[3]; // for the whole image; for two attempts, one of them the best so far

struct Found {
  Analyzer *a = nullptr;
  size_t cost = ~size_t(0);
  double err = 1;
}; // err = share of wrong samples

class Search {
  struct Hyp {
    int color, ox, oy, hs, vs, ups, idct = -1;
    bool ones[2] = {false, false};
  };
  int W, H, nc;
  const byte *px;
  int effort;
  enum { WIN_W = 4, WIN_H = 3 }; // window for the attempts, in units of 64 pixels
  const byte *win = nullptr;
  int ww = 0, wh = 0, wx = 0, wy = 0;
  bool whole = true;
  Analyzer &D = g_an[0];

  void log(const char *what, const Hyp &h, const Found &f) const { D.log("== %s: %s %dx%d %s, offset %d,%d, idct %s, quality %s: %zu bytes, %.4f%% of the samples wrong\n", what, col_name[h.color], h.hs, h.vs, ups_name[h.ups], h.ox, h.oy, idct_name[f.a->P.idct], QualityText(f.a->P, f.a->quality[0], f.a->quality[1]).s, f.cost, f.err * 100); }

  // solve with fixed parameters, on the window or on the whole image
  Found attempt(Analyzer &A, const Hyp &h, bool full, int eff, bool size, const Analyzer *hint = nullptr) const {
    Found f;
    f.a = &A;
    int ox = h.ox, oy = h.oy;
    if(!full && wx)
      ox = (wx + h.ox) & 31;
    if(!full && wy)
      oy = (wy + h.oy) & 31;
    full ? A.start(W, H, nc, px) : A.start(ww, wh, nc, win);
    A.effort = eff;
    A.want_idct = h.idct;
    if(hint) {
      A.hint_idct = hint->P.idct;
      for(int i = 0; i < 2; i++)
        A.hint_ones[i] = hint->quality[i] == 100, A.hint_quality[i] = hint->quality[i];
    }
    for(int i = 0; i < 2; i++)
      A.want_ones[i] = h.ones[i];
    if(!full && !whole)
      A.P.px = h.ox + wx - ox, A.P.py = h.oy + wy - oy, A.P.pw = h.ox + W, A.P.ph = h.oy + H;
    A.solve_layout(h.color, ox, oy, h.hs, h.vs, h.ups);
    f.err = wrong(A, full || whole ? 0 : 16);
    if(size)
      f.cost = bytes(A);
    return f;
  }
  // share of wrong samples, without a border of m pixels: interpolation can't see past the edges of the window
  static double wrong(const Analyzer &A, int m) {
    size_t n = 0, t = size_t(A.W0 - 2 * m) * (A.H0 - 2 * m) * A.nc;
    if(A.W0 <= 2 * m || A.H0 <= 2 * m)
      return 1;
    for(int y = m; y < A.H0 - m; y++) {
      const byte *a = &A.px[(size_t(y) * A.W0 + m) * A.nc], *b = &A.pred[(size_t(y + A.oy) * A.P.W + A.ox + m) * A.nc];
      for(size_t i = 0; i < size_t(A.W0 - 2 * m) * A.nc; i++)
        n += a[i] != b[i];
    }
    return double(n) / double(t);
  }
  // size of the JPEG + residual
  static size_t bytes(const Analyzer &A) {
    Bytes o;
    o.dry = true;
    Coder C(o);
    // (coding doesn't change the samples)
    MetaCodec(C).plain(const_cast<byte *>(A.px), {&A.pred[(size_t(A.oy) * A.P.W + A.ox) * A.nc], size_t(A.P.W) * A.nc}, A.W0, A.H0, A.nc, A.ox, A.oy);
    C.flush();
    write_jpeg(A.P, A.K, nullptr, 0, o);
    return o.n;
  }
  void cut() {
    int x, y, w, h;
    whole = !D.window(x, y, w, h, WIN_W, WIN_H);
    if(whole) {
      ww = W;
      wh = H;
      wx = wy = 0;
      win = px;
      return;
    }
    wx = max(0, x - D.ox);
    wy = max(0, y - D.oy);
    ww = min(w, W - wx);
    wh = min(h, H - wy);
    static byte mem[WIN_W * 64 * WIN_H * 64 * 3];
    win = mem;
    for(int i = 0; i < wh; i++)
      memcpy(mem + i * ww * nc, &px[(size_t(i + wy) * W + wx) * nc], ww * nc);
  }

public:
  Search(int w, int h, int n, const byte *p, int eff) : W(w), H(h), nc(n), px(p), effort(eff) { D.start(w, h, n, p); }

  Found run() {
    const double good = effort > 1 ? 1e-5 : 1e-3;
    const int maxl = effort < 1 ? 3 : effort < 2 ? 6 : 12;
    Found best;
    Hyp bh{};
    const List<int, 8> col = D.colours();
    int slot = 1;
    auto attempt_ = [&](const char *what, const Hyp &h) {
      Found f = attempt(g_an[slot], h, false, 0, true);
      log(what, h, f);
      bool b = f.cost + (h.idct >= 0 ? f.cost / 500 : 0) < best.cost;
      if(b)
        best = f, bh = h, slot = 3 - slot;
      return b;
    };
    List<Hyp, 256> done;
    auto known = [&](const Hyp &h) {
      for(auto &d : done)
        if(d.color == h.color && d.ox == h.ox && d.oy == h.oy && d.hs == h.hs && d.vs == h.vs && d.ups == h.ups)
          return true;
      done.add(h);
      return false;
    };
    for(int c : col) {
      D.set_colour(c, true);
      cut();
      for(int all = 0; all < 2; all++) { // if nothing fits, try all positions of the chroma grid
        const Analyzer::Layouts L = D.rank_chroma(all != 0);
        int n = 0;
        for(auto &k : L) {
          Hyp h{c, D.ox + k.dx, D.oy + k.dy, k.hs, k.vs, k.ups};
          if(known(h))
            continue;
          if(n++ >= maxl)
            break;
          attempt_("layout", h);
          if(best.err < good || (best.err < 0.01 && n > 1))
            break;
        }
        if(best.err < 0.01 || nc == 1 || c == COL_RGB)
          break;
      }
      if(best.err < 0.1)
        break;
    }
    // ffmpeg's colour conversions can give (almost) the same results
    if(nc == 3 && bh.color > COL_RGB && best.a->P.idct == IDCT_FF) {
      int n = 0;
      for(int c : D.similar)
        if(c != bh.color && c >= COL_FFS && c <= COL_FFC && n++ < 2) {
          Hyp h = bh;
          h.color = c;
          attempt_("colour", h);
        }
    }
    if(best.err >= good / 4 && effort > 0) { // other IDCT flavours and tables
      const List<int, IDCT_N> ids = best.a->idcts;
      int cur = best.a->P.idct, n = 0;
      for(int id : ids)
        if(id != cur && n++ < effort + 1) {
          Hyp h = bh;
          h.idct = id;
          attempt_("idct", h);
        }
      if(best.err >= good * 5)
        for(int i = 0; i < (nc == 3 && bh.color != COL_RGB ? 2 : 1); i++)
          if(best.a->quality[i] != 100 && best.a->P.q[i][0] <= 4) {
            Hyp h = bh;
            h.ones[i] = true;
            attempt_("steps 1", h);
          }
    }
    if(!whole) // (the detector isn't needed any more, its memory has the right size)
      best = attempt(D, bh, true, 0, false, best.a);
    if(effort > 0 && best.a->bad)
      best.a->refine(effort, effort + 2);
    best.err = double(best.a->bad) / (double(W) * H * nc);
    best.cost = bytes(*best.a);
    log("final", bh, best);
    return best;
  }
};
